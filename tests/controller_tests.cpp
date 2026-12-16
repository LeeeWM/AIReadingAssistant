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
    };
    clearFakeEnv();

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

    clearFakeEnv();
    if (oldLocalLen) {
        const std::wstring old(oldLocal, oldLocalLen);
        SetEnvironmentVariableW(L"LOCALAPPDATA", old.c_str());
    } else {
        SetEnvironmentVariableW(L"LOCALAPPDATA", nullptr);
    }
    fs::remove_all(dir, ec);
    std::cout << checks << " controller checks passed\n";
    return 0;
}
