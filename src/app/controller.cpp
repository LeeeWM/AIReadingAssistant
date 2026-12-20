#include "app/controller.h"
#include "app/log.h"
#include "capture/automation.h"
#include "capture/hover.h"
#include "capture/ocr.h"
#include "dictionary/eudic.h"
#include "dictionary/lexicon.h"
#include "dictionary/phrase.h"
#include "inference/chat.h"
#include "query/request.h"
#include <objbase.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>

namespace reader::app {
using Clock = std::chrono::steady_clock;
namespace {
std::string narrowPath(const std::wstring& path) {
    try {
        const auto name = std::filesystem::path(path).filename().wstring();
        return utf8(name.empty() ? std::wstring_view(path) : std::wstring_view(name));
    } catch (...) {
        return {};
    }
}
// ASCII name of a lookup mode for the log ("word" / "phrase" / "sentence" / …), so a capture
// log line stays greppable whatever the UI language is.
const wchar_t* modeKey(Mode mode) {
    switch (mode) {
    case Mode::Word: return L"word";
    case Mode::Phrase: return L"phrase";
    case Mode::Sentence: return L"sentence";
    case Mode::Nuance: return L"nuance";
    case Mode::Concept: return L"concept";
    }
    return L"word";
}
std::string quantizationOf(const std::string& model) {
    std::string upper;
    for (unsigned char c : model) upper += static_cast<char>(std::toupper(c));
    size_t i = 0;
    while (i < upper.size()) {
        const size_t start = i;
        while (i < upper.size() && upper[i] != '-' && upper[i] != '.' && upper[i] != ' ' &&
               upper[i] != '/' && upper[i] != '\\') ++i;
        const std::string token = upper.substr(start, i - start);
        const bool q = token.size() >= 2 && token[0] == 'Q' &&
                       std::isdigit(static_cast<unsigned char>(token[1]));
        const bool iq = token.size() >= 3 && token[0] == 'I' && token[1] == 'Q' &&
                        std::isdigit(static_cast<unsigned char>(token[2]));
        const bool f = token == "F16" || token == "BF16" || token == "F32";
        if (q || iq || f) return token;
        ++i;
    }
    return {};
}
} // namespace

Controller::Controller(Config config, PromptSet prompts, HWND notify)
    : config_(std::move(config)), prompts_(std::move(prompts)), notify_(notify), runtime_(config_.runtime) {
    store_ = std::make_unique<storage::LearningStore>(std::filesystem::path(appDataDir()) / L"learning.db");
    if (store_) store_->setCacheLimits(config_.cacheMaxEntries, config_.cacheMaxBytes);
    promptVersion_ = promptVersion(prompts_);
    temperature_.store(config_.temperature);
    lifecycle_.store(config_.lifecycle);
    const int idleMinutes = config_.idleUnloadMinutes >= 1 && config_.idleUnloadMinutes <= 1440
                                ? config_.idleUnloadMinutes : 10;
    ecoIdleTimeoutMs_.store(idleMinutes * 60000);
    if (config_.lifecycle == LifecycleMode::Manual) loadRequired_.store(true);
    lastActivity_ = Clock::now();
    thread_ = std::thread([this] { worker(); });
}

Controller::~Controller() {
    {
        std::lock_guard lock(mutex_);
        quit_ = true;
    }
    abort_.store(true);
    loadAbort_.store(true);
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    runtime_.stop();
}

void Controller::setNotify(HWND hwnd) { notify_ = hwnd; }

void Controller::setHomeNotify(HWND hwnd) {
    std::lock_guard lock(mutex_);
    homeNotify_ = hwnd;
}

void Controller::post(Update* update, HWND target) {
    const HWND to = target ? target : notify_;
    if (!to || !PostMessageW(to, WM_APP_UPDATE, 0, reinterpret_cast<LPARAM>(update))) delete update;
}

std::wstring Controller::lastError() {
    std::lock_guard lock(mutex_);
    return lastError_;
}

long long Controller::modelLoadMs() {
    std::lock_guard lock(mutex_);
    return loadMs_;
}

void Controller::setDictionaryVersion(std::string version) {
    std::lock_guard lock(mutex_);
    dictionaryVersion_ = std::move(version);
}

storage::CacheFields Controller::cacheFields(const Snapshot& snapshot) {
    storage::CacheFields fields;
    fields.selected = snapshot.selected;
    fields.context = snapshot.context;
    fields.start = snapshot.span.start;
    fields.end = snapshot.span.end;
    fields.level = int(snapshot.level);
    fields.mode = int(snapshot.mode);
    fields.model = narrowPath(config_.runtime.model);
    fields.quantization = quantizationOf(fields.model);
    fields.promptVersion = promptVersion_;
    fields.generation = "temperature=" + numberText(temperature_.load());
    {
        std::lock_guard lock(mutex_);
        fields.dictionaryVersion = dictionaryVersion_;
    }
    return fields;
}

uint64_t Controller::beginCapture(HWND source) {
    const uint64_t id = generation_.fetch_add(1) + 1;
    abort_.store(true);
    loadAbort_.store(false);
    {
        std::lock_guard lock(mutex_);
        pendingLoadSnapshot_.reset();
        currentTarget_ = nullptr;                 // the popup owns the capture answers
        Job job;
        job.type = Job::Type::Capture;
        job.hasPoint = GetCursorPos(&job.point) != FALSE;
        job.id = id;
        job.source = source;
        pending_ = job;
    }
    cv_.notify_one();
    return id;
}

uint64_t Controller::beginHoverCapture(HWND source, POINT point) {
    const uint64_t id = generation_.fetch_add(1) + 1;
    abort_.store(true);
    loadAbort_.store(false);
    {
        std::lock_guard lock(mutex_);
        pendingLoadSnapshot_.reset();
        currentTarget_ = nullptr;
        Job job;
        job.type = Job::Type::HoverCapture;
        job.id = id;
        job.source = source;
        job.point = point;
        pending_ = job;
    }
    cv_.notify_one();
    return id;
}

uint64_t Controller::beginSnapshot(const Snapshot& snapshot) {
    const uint64_t id = generation_.fetch_add(1) + 1;
    abort_.store(true);
    loadAbort_.store(false);
    {
        std::lock_guard lock(mutex_);
        pendingLoadSnapshot_.reset();
        currentTarget_ = nullptr;                 // 迷你查词 / 浮窗: answers go to the popup
        Job job;
        job.type = Job::Type::Snapshot;
        job.id = id;
        job.snapshot = snapshot;
        pending_ = job;
    }
    cv_.notify_one();
    return id;
}

uint64_t Controller::beginHomeSnapshot(const Snapshot& snapshot) {
    const uint64_t id = generation_.fetch_add(1) + 1;
    abort_.store(true);
    loadAbort_.store(false);
    {
        std::lock_guard lock(mutex_);
        pendingLoadSnapshot_.reset();
        // The hub window may not have been created yet: without an observer the updates are
        // simply dropped by post(), the query itself still runs (cache, history, log).
        currentTarget_ = homeNotify_;
        Job job;
        job.type = Job::Type::Snapshot;
        job.id = id;
        job.snapshot = snapshot;
        job.target = homeNotify_;
        pending_ = job;
    }
    cv_.notify_one();
    return id;
}

uint64_t Controller::beginMiniPrefill(HWND source) {
    const uint64_t id = generation_.fetch_add(1) + 1;
    abort_.store(true);
    loadAbort_.store(false);
    {
        std::lock_guard lock(mutex_);
        pendingLoadSnapshot_.reset();
        currentTarget_ = nullptr;
        Job job;
        job.type = Job::Type::MiniPrefill;
        job.id = id;
        job.source = source;
        pending_ = job;
    }
    cv_.notify_one();
    return id;
}

uint64_t Controller::beginRegion(HWND source, RECT region) {
    const uint64_t id = generation_.fetch_add(1) + 1;
    abort_.store(true);
    loadAbort_.store(false);
    {
        std::lock_guard lock(mutex_);
        pendingLoadSnapshot_.reset();
        currentTarget_ = nullptr;
        Job job;
        job.type = Job::Type::Region;
        job.id = id;
        job.source = source;
        job.region = region;
        pending_ = job;
    }
    cv_.notify_one();
    return id;
}

void Controller::warmup() {
    if (lifecycle_.load() == LifecycleMode::Manual) return;
    std::lock_guard lock(mutex_);
    if (pending_) return;
    loadAbort_.store(false);
    Job job;
    job.type = Job::Type::Warmup;
    pending_ = job;
    cv_.notify_one();
}

void Controller::cancel() {
    generation_.fetch_add(1);
    abort_.store(true);
    loadAbort_.store(true);
    std::lock_guard lock(mutex_);
    pendingLoadSnapshot_.reset();
    pendingLoadTarget_ = nullptr;
}

void Controller::requestLoad() {
    const uint64_t id = generation_.fetch_add(1) + 1;
    abort_.store(true);
    loadAbort_.store(false);
    {
        std::lock_guard lock(mutex_);
        Job job;
        job.type = Job::Type::Load;
        job.id = id;
        if (pendingLoadSnapshot_) {
            job.snapshot = *pendingLoadSnapshot_;
            job.hasSnapshot = true;
            pendingLoadSnapshot_.reset();
            // 加载模型 continues the query that was waiting, in the window that asked for it.
            job.target = pendingLoadTarget_;
            pendingLoadTarget_ = nullptr;
        }
        currentTarget_ = job.target;
        pending_ = job;
    }
    cv_.notify_one();
}

void Controller::requestUnload() {
    const uint64_t id = generation_.fetch_add(1) + 1;
    abort_.store(true);
    loadAbort_.store(true);
    modelState_.store(ModelState::Stopped);
    HWND target{};
    {
        std::lock_guard lock(mutex_);
        pendingLoadSnapshot_.reset();
        pendingLoadTarget_ = nullptr;
        target = currentTarget_;
        Job job;
        job.type = Job::Type::Unload;
        pending_ = job;
    }
    cv_.notify_one();
    Update u;
    u.kind = UpdateKind::Phase;
    u.id = id;
    u.phase = Phase::Cancelled;
    post(new Update(u), target);
}

void Controller::onResume() {
    generation_.fetch_add(1);
    abort_.store(true);
    loadAbort_.store(true);
    {
        std::lock_guard lock(mutex_);
        pendingLoadSnapshot_.reset();
        pendingLoadTarget_ = nullptr;
        Job job;
        job.type = Job::Type::Resume;
        pending_ = job;
    }
    cv_.notify_one();
}

void Controller::setEcoIdleTimeoutMs(int milliseconds) {
    ecoIdleTimeoutMs_.store(milliseconds < 0 ? 0 : milliseconds);
    cv_.notify_all();
}

void Controller::setLifecycleMode(LifecycleMode mode) {
    const LifecycleMode previous = lifecycle_.exchange(mode);
    if (mode == LifecycleMode::Manual) loadRequired_.store(true);
    if (mode == LifecycleMode::Eco && previous != LifecycleMode::Eco) {
        std::lock_guard lock(mutex_);
        lastActivity_ = Clock::now();
    }
    cv_.notify_all();
}

void Controller::idleUnload() {
    if (lifecycle_.load() != LifecycleMode::Eco) return;
    if (!runtime_.isProcessAlive()) return;
    abort_.store(true);
    loadAbort_.store(true);
    runtime_.stop();
    modelState_.store(ModelState::Stopped);
    loadRequired_.store(true);
    manuallyUnloaded_ = true;
    logEvent(L"runtime idle unloaded");
}

// Opened once per Controller, on the worker thread that also probes it: no lock, no sharing.
struct Controller::HoverDictionary {
    dictionary::Lexicon lexicon;
    dictionary::EudicIndex eudic;
    bool opened{};
    void open() {
        if (opened) return;
        opened = true;
        // Missing dictionary.json or 欧路 index: both simply do not answer and the hovered word
        // stays a word. Nothing here may surface to the user.
        lexicon.loadFile(dictionaryPath());
        eudic.open(dictionary::EudicIndex::defaultPath());
    }
    dictionary::PhraseProbe probe() { return {&lexicon, &eudic}; }
};

void Controller::expandHoverPhrase(Capture& capture) {
    if (!capture.hover || !capture.selection) return;
    const Snapshot& snapshot = capture.selection.snapshot;
    // Only a word with a sentence around it can grow: a Mode::Word snapshot with no context
    // (Level::None) has nothing to extend into.
    if (snapshot.mode != Mode::Word || snapshot.level == Level::None) return;
    if (!hoverDictionary_) hoverDictionary_ = std::make_unique<HoverDictionary>();
    hoverDictionary_->open();
    // A copy of the window the hover captured: the snapshot itself is replaced below.
    const Text context = snapshot.context;
    const auto span = dictionary::phraseSpanAt(context, snapshot.span, hoverDictionary_->probe());
    if (!span) return;
    // The phrase is the same text the user sees under the pointer, only longer: the hovered
    // word is inside it, so the snapshot is rebuilt with the existing locate() rules.
    auto phrase = locate(View(context).substr(span->start, span->end - span->start), context, *span,
                        capture.leftClipped, capture.rightClipped, true, Mode::Phrase);
    // A phrase that cannot be aligned keeps the word snapshot rather than inventing a span.
    if (phrase) capture.selection = std::move(phrase);
}

bool Controller::recentOcr(HWND source) const {
    return source && source == lastOcrWindow_ && Clock::now() - lastOcrTime_ < std::chrono::seconds(8);
}

// 允许不可靠的悬停定位退回 OCR，保留真实选区和跨窗口保护。
void Controller::ocrFallback(HWND source, const POINT* point, Capture& capture_result, const CaptureInfo& info) {
    const Issue issue = capture_result.selection.issue;
    if (issue == Issue::Switched) {
        const wchar_t* reason = !source ? L"no-source" : GetForegroundWindow() != source ? L"foreground" :
            info.cause == SwitchCause::Focus ? L"focus" : info.cause == SwitchCause::Owner ? L"owner" :
            info.cause == SwitchCause::Selection ? L"selection" : L"foreground";
        logEvent(std::wstring(L"capture switch=") + reason + (info.hoverAttempt ? L" hover" : L" selection"));
    }
    if (!allowPointerOcr(issue, info)) return;
    if (!source || GetForegroundWindow() != source) return;
    POINT at{};
    if (point) {
        at = *point;
    } else if (!GetCursorPos(&at)) {
        return;
    }
    const auto start = Clock::now();
    OcrInfo ocr;
    Capture recognized = captureOcrAt(source, at, &ocr, &abort_);
    if (ocr.cancelled) return;
    if (recognized.selection.issue == Issue::Switched)
        logEvent(GetForegroundWindow() == source ? L"ocr switch=point-or-control" : L"ocr switch=foreground");
    const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        Clock::now() - start).count();
    logEvent(L"ocr issue=" + std::to_wstring(int(recognized.selection.issue)) + L" ms=" +
             std::to_wstring(ms) + L" words=" + std::to_wstring(ocr.words) +
             (ocr.doubled ? L" scale=2" : L" scale=1"));
    // Retain tentative candidates without starting a query. Successful OCR already
    // carries the hover flag used for dictionary phrase expansion.
    if (recognized.selection) {
        lastOcrWindow_ = source;
        lastOcrTime_ = Clock::now();
    }
    recognized.ocr = true;
    capture_result = std::move(recognized);
}

bool Controller::warm() {
    if (runtime_.isProcessAlive()) {
        modelState_.store(ModelState::Ready);
        return true;
    }
    if (runtime_.state() == rt::LlamaRuntime::State::Ready) {
        runtime_.stop();
        modelState_.store(ModelState::Stopped);
        logEvent(L"runtime lost");
    }
    if (loadAbort_.load()) {
        modelState_.store(ModelState::Stopped);
        return false;
    }
    modelState_.store(ModelState::Loading);
    std::wstring error;
    if (runtime_.ensureReady(60000, &error, &loadAbort_)) {
        {
            std::lock_guard lock(mutex_);
            loadMs_ = runtime_.loadMs();
            lastActivity_ = Clock::now();
        }
        manuallyUnloaded_ = false;
        loadRequired_.store(false);
        modelState_.store(ModelState::Ready);
        logEvent(L"runtime ready load_ms=" + std::to_wstring(runtime_.loadMs()));
        return true;
    }
    if (loadAbort_.load()) {
        modelState_.store(ModelState::Stopped);
        logEvent(L"runtime load cancelled");
        return false;
    } else {
        {
            std::lock_guard lock(mutex_);
            lastError_ = error;
        }
        modelState_.store(ModelState::Failed);
        logEvent(L"runtime failed");
        return false;
    }
}

void Controller::runQuery(uint64_t id, const Snapshot& snapshot, HWND target) {
    if (id != generation_.load() || abort_.load()) return;
    const storage::CacheFields fields = cacheFields(snapshot);
    std::string cached;
    if (store_ && store_->cacheLookup(fields, &cached)) {
        const auto start = Clock::now();
        Update delta;
        delta.kind = UpdateKind::Delta;
        delta.id = id;
        try { delta.text = fromUtf8(cached); } catch (...) { delta.text.clear(); }
        if (!delta.text.empty()) post(new Update(delta), target);
        const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(
            Clock::now() - start).count();
        Update done;
        done.kind = UpdateKind::Phase;
        done.id = id;
        done.phase = Phase::Done;
        done.totalMs = ms;
        done.firstMs = ms;
        done.outputTokens = 0;
        done.cacheHit = true;
        post(new Update(done), target);
        logEvent(L"query cache=hit total_ms=" + std::to_wstring(ms));
        return;
    }
    if (!runtime_.isProcessAlive()) {
        if (runtime_.state() == rt::LlamaRuntime::State::Ready) {
            runtime_.stop();
            modelState_.store(ModelState::Stopped);
            logEvent(L"runtime lost");
        }
        const LifecycleMode mode = lifecycle_.load();
        const bool needsDecision = mode == LifecycleMode::Manual ||
            (mode == LifecycleMode::Eco && loadRequired_.load());
        if (needsDecision) {
            {
                std::lock_guard lock(mutex_);
                pendingLoadSnapshot_ = snapshot;
                // 加载模型 replays this very query, and it answers to the same window again.
                pendingLoadTarget_ = target;
            }
            Update u;
            u.kind = UpdateKind::Phase;
            u.id = id;
            u.phase = Phase::NeedsLoad;
            u.message = mode == LifecycleMode::Manual
                ? L"手动模式：模型未加载，点击「加载模型」后继续。"
                : L"节能在空闲后已卸载模型，点击「加载模型」后继续。";
            post(new Update(u), target);
            logEvent(std::wstring(L"query needs_load mode=") +
                     (mode == LifecycleMode::Manual ? L"manual" : L"eco"));
            return;
        }
        {
            Update u;
            u.kind = UpdateKind::Phase;
            u.id = id;
            u.phase = Phase::LoadingModel;
            post(new Update(u), target);
        }
        warm();
        if (modelState_.load() == ModelState::Failed) {
            if (id == generation_.load()) {
                Update u;
                u.kind = UpdateKind::Phase;
                u.id = id;
                u.phase = Phase::Error;
                u.message = lastError();
                post(new Update(u), target);
            }
            return;
        }
    }
    if (id != generation_.load()) return;
    if (modelState_.load() != ModelState::Ready) return;
    {
        Update u;
        u.kind = UpdateKind::Phase;
        u.id = id;
        u.phase = Phase::Querying;
        post(new Update(u), target);
    }
    const auto request = buildPayload(snapshot);
    const auto body = buildChatRequest(request, prompts_, {.temperature = temperature_.load()});
    const auto start = Clock::now();
    long long firstMs = -1;
    auto elapsed = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
    };
    ChatCallbacks callbacks;
    std::string answer;
    callbacks.onFirstDelta = [&] { firstMs = elapsed(); };
    callbacks.onDelta = [&](const std::string& piece) {
        if (id != generation_.load() || abort_.load()) return;
        answer += piece;
        Update u;
        u.kind = UpdateKind::Delta;
        u.id = id;
        try { u.text = fromUtf8(piece); } catch (...) { return; }
        post(new Update(u), target);
    };
    const ChatOutcome outcome = chatStream(runtime_.port(), runtime_.token(), body, abort_, callbacks);
    const long long total = elapsed();
    {
        std::lock_guard lock(mutex_);
        lastActivity_ = Clock::now();
    }
    if (id != generation_.load() || abort_.load()) return;
    if (outcome.status == ChatOutcome::Status::NetworkError ||
        outcome.status == ChatOutcome::Status::HttpError ||
        outcome.status == ChatOutcome::Status::ServerError) {
        if (!runtime_.isHealthy()) {
            runtime_.stop();
            modelState_.store(ModelState::Stopped);
            logEvent(L"runtime lost status=" + std::to_wstring(int(outcome.status)));
        }
    }
    if (outcome.status == ChatOutcome::Status::Ok && store_ &&
        id == generation_.load() && !abort_.load() && store_->cachePut(fields, answer, true)) {
        logEvent(L"query cache=put");
    }
    Update u;
    u.kind = UpdateKind::Phase;
    u.id = id;
    u.totalMs = total;
    u.firstMs = firstMs;
    u.outputTokens = outcome.outputTokens;
    u.reasoningSeen = outcome.reasoningSeen;
    const wchar_t* status = L"ok";
    switch (outcome.status) {
    case ChatOutcome::Status::Ok: u.phase = Phase::Done; break;
    case ChatOutcome::Status::Length: u.phase = Phase::Truncated; status = L"length"; break;
    case ChatOutcome::Status::Cancelled: u.phase = Phase::Cancelled; status = L"cancelled"; break;
    case ChatOutcome::Status::HttpError:
        u.phase = Phase::Error;
        u.message = L"推理服务返回错误（HTTP " + std::to_wstring(outcome.httpStatus) + L"）";
        status = L"http";
        break;
    case ChatOutcome::Status::ServerError:
        u.phase = Phase::Error;
        u.message = L"推理服务报错，请重试";
        status = L"server";
        break;
    case ChatOutcome::Status::NetworkError:
    default:
        u.phase = Phase::Error;
        u.message = L"与推理服务的连接中断，请重试";
        status = L"network";
        break;
    }
    post(new Update(u), target);
    logEvent(L"query tpl=" + std::wstring(request.templateName.begin(), request.templateName.end()) +
             L" status=" + status + L" total_ms=" + std::to_wstring(total) +
             L" first_ms=" + std::to_wstring(firstMs) + L" tokens=" + std::to_wstring(outcome.outputTokens));
}

void Controller::worker() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;) {
        Job job;
        bool haveJob = false;
        {
            std::unique_lock lock(mutex_);
            for (;;) {
                if (quit_) break;
                if (pending_) {
                    job = *pending_;
                    pending_.reset();
                    haveJob = true;
                    lastActivity_ = Clock::now();
                    break;
                }
                if (lifecycle_.load() == LifecycleMode::Eco && ecoIdleTimeoutMs_.load() > 0 &&
                    runtime_.isProcessAlive()) {
                    const auto deadline = lastActivity_ +
                        std::chrono::milliseconds(ecoIdleTimeoutMs_.load());
                    const auto now = Clock::now();
                    if (now >= deadline) {
                        lock.unlock();
                        idleUnload();
                        lock.lock();
                        continue;
                    }
                    cv_.wait_until(lock, deadline);
                } else {
                    cv_.wait(lock);
                }
            }
            if (quit_) break;
        }
        if (!haveJob) break;
        if (job.type == Job::Type::Warmup) { warm(); continue; }
        if (job.type == Job::Type::Load) {
            if (job.id != generation_.load()) continue;
            abort_.store(false);
            loadAbort_.store(false);
            if (warm()) {
                if (job.hasSnapshot && job.id == generation_.load())
                    runQuery(job.id, job.snapshot, job.target);
            } else if (job.id == generation_.load()) {
                Update u;
                u.kind = UpdateKind::Phase;
                u.id = job.id;
                u.phase = Phase::Error;
                u.message = lastError();
                post(new Update(u), job.target);
            }
            continue;
        }
        if (job.type == Job::Type::Unload) {
            abort_.store(true);
            loadAbort_.store(true);
            runtime_.stop();
            modelState_.store(ModelState::Stopped);
            manuallyUnloaded_ = true;
            if (lifecycle_.load() != LifecycleMode::Resident) loadRequired_.store(true);
            logEvent(L"runtime unloaded");
            continue;
        }
        if (job.type == Job::Type::Resume) {
            abort_.store(false);
            loadAbort_.store(false);
            const ModelState before = modelState_.load();
            const LifecycleMode mode = lifecycle_.load();
            if (mode == LifecycleMode::Manual) {
                runtime_.stop();
                modelState_.store(ModelState::Stopped);
                loadRequired_.store(true);
                logEvent(L"resume skipped manual=1");
                continue;
            }
            if (manuallyUnloaded_ || loadRequired_.load()) {
                runtime_.stop();
                modelState_.store(ModelState::Stopped);
                logEvent(L"resume skipped manually_unloaded=1");
                continue;
            }
            if (before == ModelState::Ready && runtime_.isHealthy()) {
                modelState_.store(ModelState::Ready);
                logEvent(L"resume runtime=ready");
                continue;
            }
            runtime_.stop();
            if (before == ModelState::Ready) {
                modelState_.store(ModelState::Stopped);
                if (warm()) logEvent(L"resume runtime=recovered");
                else if (!loadAbort_.load()) logEvent(L"resume runtime=recovery_failed");
            } else {
                if (before == ModelState::Loading) modelState_.store(ModelState::Stopped);
                logEvent(L"resume runtime=stopped");
            }
            continue;
        }
        if (job.id != generation_.load()) continue;
        abort_.store(false);
        // Let Chromium finish smooth scrolling before UIA maps the saved screen point.
        // Reuse the existing mouse shortcut hook. Never block the UI or install another hook.
        if (job.type == Job::Type::Capture || job.type == Job::Type::HoverCapture) {
            const auto start = GetTickCount64();
            while (GetTickCount64() - lastWheel_.load() < 320 && GetForegroundWindow() == job.source) {
                if (abort_.load() || GetTickCount64() - start >= 650) break;
                Sleep(16);
            }
            if (job.id != generation_.load()) continue;
        }
        if (job.type == Job::Type::Region) {
            const auto start = Clock::now();
            OcrInfo info;
            auto selected = captureOcrRegion(job.source, job.region, &info, &abort_);
            if (job.id != generation_.load()) continue;
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start);
            logEvent(L"ocr region issue=" + std::to_wstring(int(selected.issue)) +
                     L" ms=" + std::to_wstring(ms.count()) + L" words=" + std::to_wstring(info.words));
            auto* result = new Update{};
            result->kind = UpdateKind::Region;
            result->id = job.id;
            result->issue = selected.issue;
            result->snapshot = std::move(selected.snapshot);
            post(result);
            continue;
        }
        if (job.type == Job::Type::MiniPrefill) {
            // 迷你查词 划词带入: read the selection of the window that had the focus when the
            // hotkey was pressed. Nothing is queried, OCR is not involved and the pointer is
            // never consulted. The outcome is always posted back (with its issue), because the
            // mini window waits for it before it takes the keyboard: an empty read simply
            // leaves the input row empty.
            const auto start = Clock::now();
            CaptureInfo info;
            Capture capture_result = captureSelection(job.source, &info);
            const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
            if (job.id != generation_.load()) continue;
            logEvent(L"mini prefill issue=" + std::to_wstring(int(capture_result.selection.issue)) +
                     L" ms=" + std::to_wstring(ms));
            Update u;
            u.kind = UpdateKind::MiniPrefill;
            u.id = job.id;
            u.issue = capture_result.selection.issue;
            u.snapshot = capture_result.selection.snapshot;
            post(new Update(u));
            continue;
        }
        if (job.type == Job::Type::Capture) {
            const auto start = Clock::now();
            CaptureInfo info;
            const POINT* at = job.hasPoint ? &job.point : nullptr;
            Capture capture_result = capture(job.source, &info, at, recentOcr(job.source));
            const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
            if (job.id != generation_.load()) continue;
            logEvent(L"capture issue=" + std::to_wstring(int(capture_result.selection.issue)) + L" ms=" + std::to_wstring(ms));
            // 选区与悬停都取不到文字时，用指针周围的屏幕截图 + 本地 OCR 兜底。
            if (!capture_result.selection) ocrFallback(job.source, at, capture_result, info);
            if (job.id != generation_.load()) continue;
            if (!capture_result.selection) {
                Update u;
                u.kind = UpdateKind::Capture;
                u.id = job.id;
                u.issue = capture_result.selection.issue;
                u.snapshot = capture_result.selection.snapshot;
                u.ocr = capture_result.ocr;
                post(new Update(u));
                continue;
            }
            // Unified 取词 path (one key): a selection wins, otherwise the word under the
            // pointer, otherwise the OCR fallback above. Which branch answered and what the
            // text classified as is logged, so a real-machine check can tell 单词 / 短语 /
            // 句子 apart without guessing from the popup.
            logEvent(std::wstring(L"capture path=") +
                     (capture_result.ocr ? L"ocr"
                                         : (capture_result.hover ? L"hover" : L"selection")) +
                     L" mode=" + modeKey(capture_result.selection.snapshot.mode));
            // capture() falls back to the pointer when there is no selection; that word grows
            // into a phrase exactly like an explicit hover hotkey does.
            if (capture_result.hover) expandHoverPhrase(capture_result);
            {
                Update u;
                u.kind = UpdateKind::Begin;
                u.id = job.id;
                u.snapshot = capture_result.selection.snapshot;
                u.ocr = capture_result.ocr;
                u.hasAnchor = capture_result.hasRect();
                u.anchor = capture_result.rect;
                post(new Update(u));
            }
            runQuery(job.id, capture_result.selection.snapshot, nullptr);
        } else if (job.type == Job::Type::HoverCapture) {
            // Hover hotkey: RangeFromPoint only. No selection path and no selection fallback,
            // so a highlighted passage on the page never contaminates the word lookup.
            const auto start = Clock::now();
            CaptureInfo info;
            Capture capture_result = captureHoverAt(job.source, job.point, &info, recentOcr(job.source));
            const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
            if (job.id != generation_.load()) continue;
            logEvent(L"hover capture issue=" + std::to_wstring(int(capture_result.selection.issue)) + L" ms=" + std::to_wstring(ms));
            // RangeFromPoint 也没读到词时，同样用 OCR 兜底；指针位置用热键时刻的 job.point。
            if (capture_result.selection.issue != Issue::Ok)
                ocrFallback(job.source, &job.point, capture_result, info);
            if (job.id != generation_.load()) continue;
            if (capture_result.selection.issue != Issue::Ok) {
                Update u;
                u.kind = UpdateKind::Capture;
                u.id = job.id;
                u.issue = capture_result.selection.issue;
                u.snapshot = capture_result.selection.snapshot;
                u.ocr = capture_result.ocr;
                post(new Update(u));
                continue;
            }
            // The word under the pointer becomes the longest phrase the dictionaries know;
            // an unmatched word, or no dictionary at all, keeps the word snapshot as it is.
            expandHoverPhrase(capture_result);
            {
                Update u;
                u.kind = UpdateKind::Begin;
                u.id = job.id;
                u.snapshot = capture_result.selection.snapshot;
                u.ocr = capture_result.ocr;
                u.hasAnchor = capture_result.hasRect();
                u.anchor = capture_result.rect;
                post(new Update(u));
            }
            runQuery(job.id, capture_result.selection.snapshot, nullptr);
        } else {
            // Snapshot job: a 迷你查词 / 浮窗 lookup answers to the popup, a hub-window lookup
            // answers to the hub window (job.target). Each observer sees only its own query.
            Update u;
            u.kind = UpdateKind::Begin;
            u.id = job.id;
            u.snapshot = job.snapshot;
            post(new Update(u), job.target);
            runQuery(job.id, job.snapshot, job.target);
        }
    }
    CoUninitialize();
}
} // namespace reader::app
