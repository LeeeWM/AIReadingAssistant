#include "check.h"
#include "app/controller.h"
#include "app/log.h"
#include "query/prompt.h"
#include <windows.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <thread>

using namespace reader;
using namespace reader::app;
using Clock = std::chrono::steady_clock;

namespace {
bool waitFor(const std::function<bool()>& predicate, int timeoutMs = 6000) {
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
    while (Clock::now() < deadline) {
        if (predicate()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return predicate();
}

bool waitState(Controller& controller, ModelState state, int timeoutMs = 6000) {
    return waitFor([&] { return controller.modelState() == state; }, timeoutMs);
}

std::string readFromOffset(const std::filesystem::path& path, size_t offset) {
    std::ifstream file(path, std::ios::binary);
    if (!file) return {};
    file.seekg(static_cast<std::streamoff>(offset));
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

size_t fileSize(const std::filesystem::path& path) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    return ec ? 0 : static_cast<size_t>(size);
}

bool waitLog(const std::filesystem::path& path, size_t offset, const std::string& text, int timeoutMs = 6000) {
    return waitFor([&] { return readFromOffset(path, offset).find(text) != std::string::npos; }, timeoutMs);
}

// The two observers of a Controller (the popup and the hub window's 查词 page) as plain
// windows: each collects the updates addressed to it and deletes them, exactly like the UI.
// Only the test thread's message pump touches the counters, so no lock is needed.
struct Collector {
    int begins{};
    int deltas{};
    int phases{};
    Phase lastPhase{};
    std::wstring text;
    bool sawPhase() const { return phases > 0; }
};

Collector* collectorOf(HWND hwnd) {
    return reinterpret_cast<Collector*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
}

LRESULT CALLBACK collectorProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(l);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        return 1;
    }
    if (msg == WM_APP_UPDATE) {
        auto* update = reinterpret_cast<Update*>(l);
        if (Collector* c = collectorOf(hwnd); c && update) {
            switch (update->kind) {
            case UpdateKind::Begin: ++c->begins; break;
            case UpdateKind::Delta: ++c->deltas; c->text += update->text; break;
            case UpdateKind::Phase: ++c->phases; c->lastPhase = update->phase; break;
            default: break;
            }
        }
        delete update;                      // the receiver owns the update
        return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

HWND createCollectorWindow(Collector* collector) {
    static const wchar_t kClass[] = L"ReadingAssistantControllerTestObserver";
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{sizeof(WNDCLASSEXW)};
        wc.lpfnWndProc = &collectorProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kClass;
        RegisterClassExW(&wc);
        registered = true;
    }
    return CreateWindowExW(0, kClass, L"", WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr,
                           GetModuleHandleW(nullptr), collector);
}

// Pumps this thread's queue until `predicate` holds: the Controller answers with posted
// messages, so a wait without a message loop would never see them.
bool pumpUntil(const std::function<bool()>& predicate, int timeoutMs = 8000) {
    const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
    while (Clock::now() < deadline) {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (predicate()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    return predicate();
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) return 2;
    namespace fs = std::filesystem;
    wchar_t tempRoot[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tempRoot);
    const fs::path dir = fs::path(tempRoot) /
        (L"ReadingAssistantControllerTest-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir / L"vendor", ec);
    const fs::path model = dir / L"model.gguf";
    {
        std::ofstream file(model, std::ios::binary);
        file << "fake";
    }
    wchar_t oldLocal[2048]{};
    const DWORD oldLocalLen = GetEnvironmentVariableW(L"LOCALAPPDATA", oldLocal, 2048);
    SetEnvironmentVariableW(L"LOCALAPPDATA", dir.c_str());
    wchar_t oldAppData[2048]{};
    const DWORD oldAppDataLen = GetEnvironmentVariableW(L"APPDATA", oldAppData, 2048);
    SetEnvironmentVariableW(L"APPDATA", dir.c_str());

    Config config;
    config.runtime.engine = argv[1];
    config.runtime.vendor = (dir / L"vendor").wstring();
    config.runtime.model = model.wstring();
    PromptSet prompts;
    prompts.common = "common";
    prompts.word = "word";
    prompts.ambiguous = "ambiguous";
    const Snapshot snapshot = manual(L"trying", L"She found his attitude rather trying.").snapshot;
    const fs::path log = dir / L"ReadingAssistant" / L"app.log";
    auto clearFakeEnv = [] {
        SetEnvironmentVariableW(L"FAKE_LLAMA_HEALTH_DELAY_MS", nullptr);
        SetEnvironmentVariableW(L"FAKE_LLAMA_EXIT_AFTER_MS", nullptr);
        SetEnvironmentVariableW(L"FAKE_LLAMA_FINISH_LENGTH", nullptr);
    };
    {
        // Cache capacity from config.json reaches the learning store and evicts the oldest.
        Config limited = config;
        limited.cacheMaxEntries = 1;
        limited.cacheMaxBytes = 1024u * 1024u;
        Controller controller(limited, prompts, nullptr);
        CHECK(controller.store() && controller.store()->ready());
        storage::CacheUsage usage = controller.store()->cacheUsage();
        CHECK(usage.maxEntries == 1 && usage.maxBytes == 1024u * 1024u);
        CHECK(controller.store()->setCacheEnabled(true));
        CHECK(controller.store()->clearCache());
        storage::CacheFields a;
        a.selected = L"alpha"; a.context = L"First sentence."; a.start = 0; a.end = 5;
        storage::CacheFields b = a;
        b.selected = L"beta";
        CHECK(controller.store()->cachePut(a, "first", true));
        CHECK(controller.store()->cachePut(b, "second", true));
        std::string answer;
        CHECK(!controller.store()->cacheLookup(a, &answer));
        CHECK(controller.store()->cacheLookup(b, &answer) && answer == "second");
        usage = controller.store()->cacheUsage();
        CHECK(usage.entries == 1 && usage.bytes == 6);
        controller.store()->clearCache();
        controller.store()->setCacheEnabled(false);   // leave the default for later blocks
    }

    clearFakeEnv();

    // 迷你查词 划词带入: the prefill job reads a selection and reports it back, and it never
    // starts a query. A window with nothing selected answers with its issue, which is what
    // tells the mini window it may take the keyboard now.
    {
        Controller controller(config, prompts, nullptr);
        const size_t offset = fileSize(log);
        controller.beginMiniPrefill(nullptr);
        CHECK(waitLog(log, offset, "mini prefill issue="));
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        CHECK(readFromOffset(log, offset).find("query tpl=") == std::string::npos);
        CHECK(controller.modelState() == ModelState::Stopped);   // no model was touched
    }

    // Manual unload cancels/unloads, survives resume without reloading, and only an explicit
    // query starts the service again.
    {
        Controller controller(config, prompts, nullptr);
        controller.warmup();
        CHECK(waitState(controller, ModelState::Ready));
        size_t offset = fileSize(log);
        controller.requestUnload();
        CHECK(waitState(controller, ModelState::Stopped, 3000));
        CHECK(waitLog(log, offset, "runtime unloaded"));

        offset = fileSize(log);
        controller.onResume();
        CHECK(waitLog(log, offset, "resume skipped manually_unloaded=1"));
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        CHECK(controller.modelState() == ModelState::Stopped);

        offset = fileSize(log);
        controller.beginSnapshot(snapshot);
        CHECK(waitState(controller, ModelState::Ready));
        CHECK(waitLog(log, offset, "runtime ready"));
        controller.requestUnload();
        CHECK(waitState(controller, ModelState::Stopped, 3000));
    }

    // Resume checks a previously ready service and performs one bounded restart if its process
    // disappeared while the computer was asleep.
    {
        SetEnvironmentVariableW(L"FAKE_LLAMA_EXIT_AFTER_MS", L"450");
        Controller controller(config, prompts, nullptr);
        controller.warmup();
        CHECK(waitState(controller, ModelState::Ready));
        SetEnvironmentVariableW(L"FAKE_LLAMA_EXIT_AFTER_MS", nullptr);
        std::this_thread::sleep_for(std::chrono::milliseconds(650));
        const size_t offset = fileSize(log);
        controller.onResume();
        CHECK(waitLog(log, offset, "resume runtime=recovered"));
        CHECK(waitState(controller, ModelState::Ready));
    }

    // A query after idle service death detects the dead child and restarts it once.
    {
        SetEnvironmentVariableW(L"FAKE_LLAMA_EXIT_AFTER_MS", L"450");
        Controller controller(config, prompts, nullptr);
        controller.warmup();
        CHECK(waitState(controller, ModelState::Ready));
        SetEnvironmentVariableW(L"FAKE_LLAMA_EXIT_AFTER_MS", nullptr);
        std::this_thread::sleep_for(std::chrono::milliseconds(650));
        const size_t offset = fileSize(log);
        controller.beginSnapshot(snapshot);
        CHECK(waitLog(log, offset, "runtime lost"));
        CHECK(waitLog(log, offset, "runtime ready"));
        CHECK(waitState(controller, ModelState::Ready));
    }

    // Stopping during a stuck load interrupts promptly and leaves no failed/loading state.
    {
        SetEnvironmentVariableW(L"FAKE_LLAMA_HEALTH_DELAY_MS", L"5000");
        Controller controller(config, prompts, nullptr);
        const size_t offset = fileSize(log);
        controller.warmup();
        CHECK(waitState(controller, ModelState::Loading));
        const auto started = Clock::now();
        controller.cancel();
        CHECK(waitState(controller, ModelState::Stopped, 3000));
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - started).count();
        CHECK(elapsed < 2000);
        CHECK(waitLog(log, offset, "runtime load cancelled"));
        clearFakeEnv();
    }

    // Manual lifecycle: never auto-loads (startup/query/resume), explicit load prompt and
    // explicit load then replays the pending query.
    {
        Config manualConfig = config;
        manualConfig.lifecycle = LifecycleMode::Manual;
        Controller controller(manualConfig, prompts, nullptr);
        const size_t offset = fileSize(log);
        controller.warmup();
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        CHECK(controller.modelState() == ModelState::Stopped);
        CHECK(controller.runtimeProcessId() == 0);
        CHECK(readFromOffset(log, offset).find("runtime ready") == std::string::npos);

        size_t mark = fileSize(log);
        controller.beginSnapshot(snapshot);
        CHECK(waitLog(log, mark, "query needs_load mode=manual"));
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        CHECK(controller.modelState() == ModelState::Stopped);
        CHECK(readFromOffset(log, mark).find("runtime ready") == std::string::npos);

        mark = fileSize(log);
        controller.requestLoad();
        CHECK(waitLog(log, mark, "runtime ready"));
        CHECK(waitState(controller, ModelState::Ready));
        CHECK(controller.runtimeProcessId() != 0);
        CHECK(waitLog(log, mark, "query tpl="));

        controller.requestUnload();
        CHECK(waitState(controller, ModelState::Stopped, 3000));
        CHECK(waitFor([&] { return controller.runtimeProcessId() == 0; }, 3000));
        mark = fileSize(log);
        controller.onResume();
        CHECK(waitLog(log, mark, "resume skipped manual=1"));
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        CHECK(controller.modelState() == ModelState::Stopped);

        mark = fileSize(log);
        controller.beginSnapshot(snapshot);
        CHECK(waitLog(log, mark, "query needs_load mode=manual"));
        CHECK(controller.modelState() == ModelState::Stopped);
    }

    // Eco lifecycle: unloads after the configured idle timeout with no active query; the next
    // query prompts for an explicit load instead of silently restarting.
    {
        Config ecoConfig = config;
        ecoConfig.lifecycle = LifecycleMode::Eco;
        Controller controller(ecoConfig, prompts, nullptr);
        controller.setEcoIdleTimeoutMs(400);
        controller.warmup();
        CHECK(waitState(controller, ModelState::Ready));
        CHECK(controller.lifecycleMode() == LifecycleMode::Eco);
        size_t mark = fileSize(log);
        CHECK(waitLog(log, mark, "runtime idle unloaded", 5000));
        CHECK(waitState(controller, ModelState::Stopped));
        CHECK(controller.runtimeProcessId() == 0);

        mark = fileSize(log);
        controller.beginSnapshot(snapshot);
        CHECK(waitLog(log, mark, "query needs_load mode=eco"));
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        CHECK(controller.modelState() == ModelState::Stopped);

        mark = fileSize(log);
        controller.requestLoad();
        CHECK(waitLog(log, mark, "runtime ready"));
        CHECK(waitState(controller, ModelState::Ready));
        CHECK(waitLog(log, mark, "query tpl="));
    }

    // Resident lifecycle never unloads just because time passed, even with a short eco timeout.
    {
        Config residentConfig = config;
        residentConfig.lifecycle = LifecycleMode::Resident;
        Controller controller(residentConfig, prompts, nullptr);
        controller.setEcoIdleTimeoutMs(200);
        controller.warmup();
        CHECK(waitState(controller, ModelState::Ready));
        const size_t offset = fileSize(log);
        std::this_thread::sleep_for(std::chrono::milliseconds(700));
        CHECK(controller.modelState() == ModelState::Ready);
        CHECK(readFromOffset(log, offset).find("runtime idle unloaded") == std::string::npos);
    }

    // Result cache integration: default off, opt-in write on complete success, auto-hit
    // without loading the model, invalidation by span/dictionary/generation/model, and
    // truncated answers never enter the cache.
    {
        Config cacheConfig = config;
        Controller controller(cacheConfig, prompts, nullptr);
        CHECK(controller.store() && controller.store()->ready());
        const Snapshot duckFirst = manual(L"duck", L"She saw him duck as a duck flew past.", Span{12, 16}).snapshot;
        const Snapshot duckSecond = manual(L"duck", L"She saw him duck as a duck flew past.", Span{22, 26}).snapshot;

        // Default off: query succeeds but is neither written nor served from cache.
        size_t mark = fileSize(log);
        controller.beginSnapshot(duckFirst);
        CHECK(waitLog(log, mark, "query tpl="));
        CHECK(waitLog(log, mark, "status=ok"));
        CHECK(readFromOffset(log, mark).find("cache=hit") == std::string::npos);
        CHECK(controller.store()->setCacheEnabled(true));

        // First query with cache on writes the complete answer; after unloading, the same
        // query is served from SQLite without restarting the model.
        mark = fileSize(log);
        controller.beginSnapshot(duckFirst);
        CHECK(waitLog(log, mark, "query tpl="));
        CHECK(waitLog(log, mark, "status=ok"));
        CHECK(waitLog(log, mark, "query cache=put"));
        controller.requestUnload();
        CHECK(waitFor([&] { return controller.modelState() == ModelState::Stopped &&
                                  controller.runtimeProcessId() == 0; }, 4000));
        mark = fileSize(log);
        controller.beginSnapshot(duckFirst);
        CHECK(waitLog(log, mark, "query cache=hit"));
        CHECK(controller.modelState() == ModelState::Stopped);
        CHECK(readFromOffset(log, mark).find("runtime ready") == std::string::npos);

        // Same word and sentence at another position must not reuse the first answer.
        mark = fileSize(log);
        controller.beginSnapshot(duckSecond);
        CHECK(waitLog(log, mark, "query tpl="));
        CHECK(waitLog(log, mark, "status=ok"));
        CHECK(readFromOffset(log, mark).find("cache=hit") == std::string::npos);
        CHECK(readFromOffset(log, mark).find("runtime ready") != std::string::npos);

        // Dictionary version and temperature participate in the query-path key.
        controller.requestUnload();
        CHECK(waitFor([&] { return controller.modelState() == ModelState::Stopped &&
                                  controller.runtimeProcessId() == 0; }, 4000));
        controller.setDictionaryVersion("dict-v1");
        mark = fileSize(log);
        controller.beginSnapshot(duckFirst);
        CHECK(waitLog(log, mark, "query tpl="));
        CHECK(readFromOffset(log, mark).find("cache=hit") == std::string::npos);
        controller.requestUnload();
        CHECK(waitFor([&] { return controller.modelState() == ModelState::Stopped &&
                                  controller.runtimeProcessId() == 0; }, 4000));
        mark = fileSize(log);
        controller.beginSnapshot(duckFirst);
        CHECK(waitLog(log, mark, "query cache=hit"));

        controller.requestUnload();
        CHECK(waitFor([&] { return controller.modelState() == ModelState::Stopped &&
                                  controller.runtimeProcessId() == 0; }, 4000));
        controller.setTemperature(0.4);
        mark = fileSize(log);
        controller.beginSnapshot(duckFirst);
        CHECK(waitLog(log, mark, "query tpl="));
        CHECK(readFromOffset(log, mark).find("cache=hit") == std::string::npos);

        // Truncated answers are not cached even with the cache enabled.
        clearFakeEnv();
        SetEnvironmentVariableW(L"FAKE_LLAMA_FINISH_LENGTH", L"1");
        controller.requestUnload();
        CHECK(waitFor([&] { return controller.modelState() == ModelState::Stopped &&
                                  controller.runtimeProcessId() == 0; }, 4000));
        mark = fileSize(log);
        controller.beginSnapshot(duckSecond);
        CHECK(waitLog(log, mark, "status=length"));
        clearFakeEnv();
        controller.requestUnload();
        CHECK(waitFor([&] { return controller.modelState() == ModelState::Stopped &&
                                  controller.runtimeProcessId() == 0; }, 4000));
        mark = fileSize(log);
        controller.beginSnapshot(duckSecond);
        CHECK(waitLog(log, mark, "query tpl="));
        CHECK(waitLog(log, mark, "status=ok"));
        CHECK(readFromOffset(log, mark).find("cache=hit") == std::string::npos);

        // Disabling the checkbox takes effect immediately.
        CHECK(controller.store()->setCacheEnabled(false));
        controller.requestUnload();
        CHECK(waitFor([&] { return controller.modelState() == ModelState::Stopped &&
                                  controller.runtimeProcessId() == 0; }, 4000));
        mark = fileSize(log);
        controller.beginSnapshot(duckSecond);
        CHECK(waitLog(log, mark, "query tpl="));
        CHECK(readFromOffset(log, mark).find("cache=hit") == std::string::npos);
    }
    {
        // A different model/quantization file invalidates the persisted cache key.
        const fs::path model2 = dir / L"model-Q6_K.gguf";
        { std::ofstream file(model2, std::ios::binary); file << "fake"; }
        Config cacheConfig = config;
        cacheConfig.runtime.model = model2.wstring();
        Controller controller(cacheConfig, prompts, nullptr);
        CHECK(controller.store() && controller.store()->ready());
        CHECK(controller.store()->setCacheEnabled(true));
        const Snapshot duckFirst = manual(L"duck", L"She saw him duck as a duck flew past.", Span{12, 16}).snapshot;
        const size_t mark = fileSize(log);
        controller.beginSnapshot(duckFirst);
        CHECK(waitLog(log, mark, "query tpl="));
        CHECK(waitLog(log, mark, "status=ok"));
        CHECK(readFromOffset(log, mark).find("cache=hit") == std::string::npos);
        controller.requestUnload();
        CHECK(waitFor([&] { return controller.modelState() == ModelState::Stopped &&
                                  controller.runtimeProcessId() == 0; }, 4000));
        const size_t mark2 = fileSize(log);
        controller.beginSnapshot(duckFirst);
        CHECK(waitLog(log, mark2, "query cache=hit"));
    }

    {
        // A rewritten template must invalidate the persisted cache: the stored answer was
        // produced for different instructions, so the same selection asks the model again,
        // and only the answer of the new template becomes a cache hit.
        {
            Config cacheConfig = config;
            Controller controller(cacheConfig, prompts, nullptr);
            CHECK(controller.store() && controller.store()->ready());
            CHECK(controller.store()->setCacheEnabled(true));
            const size_t mark = fileSize(log);
            controller.beginSnapshot(snapshot);
            CHECK(waitLog(log, mark, "query tpl="));
            CHECK(waitLog(log, mark, "status=ok"));
            CHECK(waitLog(log, mark, "query cache=put"));
            CHECK(readFromOffset(log, mark).find("cache=hit") == std::string::npos);
            controller.requestUnload();
            CHECK(waitFor([&] { return controller.modelState() == ModelState::Stopped &&
                                      controller.runtimeProcessId() == 0; }, 4000));
        }
        PromptSet revised = prompts;
        revised.word = "word-with-fixed-labels";
        {
            Config cacheConfig = config;
            Controller controller(cacheConfig, revised, nullptr);
            CHECK(controller.store() && controller.store()->ready());
            CHECK(controller.store()->setCacheEnabled(true));
            const size_t mark = fileSize(log);
            controller.beginSnapshot(snapshot);
            CHECK(waitLog(log, mark, "query tpl="));
            CHECK(waitLog(log, mark, "status=ok"));
            CHECK(readFromOffset(log, mark).find("cache=hit") == std::string::npos);
            CHECK(readFromOffset(log, mark).find("runtime ready") != std::string::npos);
            controller.requestUnload();
            CHECK(waitFor([&] { return controller.modelState() == ModelState::Stopped &&
                                      controller.runtimeProcessId() == 0; }, 4000));
            const size_t second = fileSize(log);
            controller.beginSnapshot(snapshot);
            CHECK(waitLog(log, second, "query cache=hit"));
        }
    }

    // 阶段 3: two observers. The popup (notify) and the hub window's 查词 page (setHomeNotify)
    // each receive the updates of the query they asked for, and nothing of the other's.
    {
        Collector popupSide, homeSide;
        const HWND popupWin = createCollectorWindow(&popupSide);
        const HWND homeWin = createCollectorWindow(&homeSide);
        CHECK(popupWin && homeWin);
        Controller controller(config, prompts, popupWin);
        controller.setHomeNotify(homeWin);
        // No result cache here: every lookup must really run and stream, so the update counts
        // below are the stream of this query and not a cached answer.
        CHECK(controller.store() && controller.store()->setCacheEnabled(false));
        controller.warmup();
        CHECK(waitState(controller, ModelState::Ready));
        // Drain whatever the warmup posted, so the counters start clean.
        pumpUntil([] { return false; }, 120);

        // A 查词 lookup answers to the hub window only.
        const size_t homeMark = fileSize(log);
        controller.beginHomeSnapshot(snapshot);
        CHECK(pumpUntil([&] { return homeSide.sawPhase(); }));
        CHECK(homeSide.lastPhase == Phase::Done);
        CHECK(homeSide.begins == 1);
        CHECK(homeSide.deltas >= 1);
        CHECK(!homeSide.text.empty());
        CHECK(waitLog(log, homeMark, "query tpl="));
        CHECK(popupSide.begins == 0 && popupSide.deltas == 0 && popupSide.phases == 0);

        // A popup lookup (迷你查词 / 浮窗) answers to the popup only, and the hub window's
        // counters do not move: a page that is showing its own answer is never overwritten.
        const int homeBegins = homeSide.begins, homeDeltas = homeSide.deltas,
                  homePhases = homeSide.phases;
        controller.beginSnapshot(snapshot);
        CHECK(pumpUntil([&] { return popupSide.sawPhase(); }));
        CHECK(popupSide.lastPhase == Phase::Done);
        CHECK(popupSide.begins == 1 && popupSide.deltas >= 1);
        CHECK(homeSide.begins == homeBegins);
        CHECK(homeSide.deltas == homeDeltas);
        CHECK(homeSide.phases == homePhases);

        // An explicit unload tells the window that owned the last query (the popup here).
        const int popupPhases = popupSide.phases;
        controller.requestUnload();
        CHECK(pumpUntil([&] { return popupSide.phases > popupPhases; }));
        CHECK(popupSide.lastPhase == Phase::Cancelled);
        CHECK(homeSide.phases == homePhases);
        CHECK(waitState(controller, ModelState::Stopped, 3000));

        // … and a hub-window lookup owns the next generation: an unload is addressed to it.
        controller.beginHomeSnapshot(snapshot);
        CHECK(pumpUntil([&] { return homeSide.sawPhase() && homeSide.lastPhase == Phase::Done; }));
        const int homePhasesNow = homeSide.phases;
        const int popupPhasesNow = popupSide.phases;
        controller.requestUnload();
        CHECK(pumpUntil([&] { return homeSide.phases > homePhasesNow; }));
        CHECK(homeSide.lastPhase == Phase::Cancelled);
        CHECK(popupSide.phases == popupPhasesNow);
        CHECK(waitState(controller, ModelState::Stopped, 3000));
    }
    {
        // A hub-window lookup without an observer (the window was never created) still runs:
        // the updates are dropped instead of piling up.
        Controller controller(config, prompts, nullptr);
        CHECK(controller.store() && controller.store()->setCacheEnabled(false));
        const size_t mark = fileSize(log);
        controller.setHomeNotify(nullptr);
        controller.beginHomeSnapshot(snapshot);
        CHECK(waitLog(log, mark, "query tpl="));
        CHECK(waitLog(log, mark, "status=ok"));
    }

    clearFakeEnv();
    if (oldLocalLen) {
        const std::wstring old(oldLocal, oldLocalLen);
        SetEnvironmentVariableW(L"LOCALAPPDATA", old.c_str());
    } else {
        SetEnvironmentVariableW(L"LOCALAPPDATA", nullptr);
    }
    if (oldAppDataLen) {
        const std::wstring old(oldAppData, oldAppDataLen);
        SetEnvironmentVariableW(L"APPDATA", old.c_str());
    } else {
        SetEnvironmentVariableW(L"APPDATA", nullptr);
    }
    fs::remove_all(dir, ec);
    std::cout << checks << " controller checks passed\n";
    return 0;
}
