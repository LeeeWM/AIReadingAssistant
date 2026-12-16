#include "app/controller.h"
#include "app/log.h"
#include "capture/automation.h"
#include "inference/chat.h"
#include "query/request.h"
#include <objbase.h>
#include <chrono>

namespace reader::app {
using Clock = std::chrono::steady_clock;

Controller::Controller(Config config, PromptSet prompts, HWND notify)
    : config_(std::move(config)), prompts_(std::move(prompts)), notify_(notify), runtime_(config_.runtime) {
    temperature_.store(config_.temperature);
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

void Controller::post(Update* update) {
    const HWND target = notify_;
    if (!target || !PostMessageW(target, WM_APP_UPDATE, 0, reinterpret_cast<LPARAM>(update))) delete update;
}

std::wstring Controller::lastError() {
    std::lock_guard lock(mutex_);
    return lastError_;
}

long long Controller::modelLoadMs() {
    std::lock_guard lock(mutex_);
    return loadMs_;
}

uint64_t Controller::beginCapture(HWND source) {
    const uint64_t id = generation_.fetch_add(1) + 1;
    abort_.store(true);
    loadAbort_.store(false);
    {
        std::lock_guard lock(mutex_);
        pending_ = Job{Job::Type::Capture, id, source, {}};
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
        pending_ = Job{Job::Type::Snapshot, id, nullptr, snapshot};
    }
    cv_.notify_one();
    return id;
}

void Controller::warmup() {
    std::lock_guard lock(mutex_);
    if (pending_) return;
    loadAbort_.store(false);
    pending_ = Job{Job::Type::Warmup, 0, nullptr, {}};
    cv_.notify_one();
}

void Controller::cancel() {
    generation_.fetch_add(1);
    abort_.store(true);
    loadAbort_.store(true);
}

void Controller::requestUnload() {
    const uint64_t id = generation_.fetch_add(1) + 1;
    abort_.store(true);
    loadAbort_.store(true);
    modelState_.store(ModelState::Stopped);
    {
        std::lock_guard lock(mutex_);
        pending_ = Job{Job::Type::Unload, 0, nullptr, {}};
    }
    cv_.notify_one();
    Update u;
    u.kind = UpdateKind::Phase;
    u.id = id;
    u.phase = Phase::Cancelled;
    post(new Update(u));
}

void Controller::onResume() {
    generation_.fetch_add(1);
    abort_.store(true);
    loadAbort_.store(true);
    {
        std::lock_guard lock(mutex_);
        pending_ = Job{Job::Type::Resume, 0, nullptr, {}};
    }
    cv_.notify_one();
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
        }
        manuallyUnloaded_ = false;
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

void Controller::runQuery(uint64_t id, const Snapshot& snapshot) {
    if (!runtime_.isProcessAlive()) {
        if (runtime_.state() == rt::LlamaRuntime::State::Ready) {
            runtime_.stop();
            modelState_.store(ModelState::Stopped);
            logEvent(L"runtime lost");
        }
        {
            Update u;
            u.kind = UpdateKind::Phase;
            u.id = id;
            u.phase = Phase::LoadingModel;
            post(new Update(u));
        }
        warm();
        if (modelState_.load() == ModelState::Failed) {
            if (id == generation_.load()) {
                Update u;
                u.kind = UpdateKind::Phase;
                u.id = id;
                u.phase = Phase::Error;
                u.message = lastError();
                post(new Update(u));
            }
            return;
        }
    }
    if (id != generation_.load()) return;
    {
        Update u;
        u.kind = UpdateKind::Phase;
        u.id = id;
        u.phase = Phase::Querying;
        post(new Update(u));
    }
    const auto request = buildPayload(snapshot);
    const auto body = buildChatRequest(request, prompts_, {.temperature = temperature_.load()});
    const auto start = Clock::now();
    long long firstMs = -1;
    auto elapsed = [&] {
        return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
    };
    ChatCallbacks callbacks;
    callbacks.onFirstDelta = [&] { firstMs = elapsed(); };
    callbacks.onDelta = [&](const std::string& piece) {
        if (id != generation_.load() || abort_.load()) return;
        Update u;
        u.kind = UpdateKind::Delta;
        u.id = id;
        try { u.text = fromUtf8(piece); } catch (...) { return; }
        post(new Update(u));
    };
    const ChatOutcome outcome = chatStream(runtime_.port(), runtime_.token(), body, abort_, callbacks);
    const long long total = elapsed();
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
    post(new Update(u));
    logEvent(L"query tpl=" + std::wstring(request.templateName.begin(), request.templateName.end()) +
             L" status=" + status + L" total_ms=" + std::to_wstring(total) +
             L" first_ms=" + std::to_wstring(firstMs) + L" tokens=" + std::to_wstring(outcome.outputTokens));
}

void Controller::worker() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;) {
        Job job;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [this] { return quit_ || pending_.has_value(); });
            if (quit_) break;
            job = *pending_;
            pending_.reset();
        }
        if (job.type == Job::Type::Warmup) { warm(); continue; }
        if (job.type == Job::Type::Unload) {
            abort_.store(true);
            loadAbort_.store(true);
            runtime_.stop();
            modelState_.store(ModelState::Stopped);
            manuallyUnloaded_ = true;
            logEvent(L"runtime unloaded");
            continue;
        }
        if (job.type == Job::Type::Resume) {
            abort_.store(false);
            loadAbort_.store(false);
            const ModelState before = modelState_.load();
            if (manuallyUnloaded_) {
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
        if (job.type == Job::Type::Capture) {
            const auto start = Clock::now();
            CaptureInfo info;
            Capture capture_result = capture(job.source, &info);
            const long long ms = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start).count();
            if (job.id != generation_.load()) continue;
            logEvent(L"capture issue=" + std::to_wstring(int(capture_result.selection.issue)) + L" ms=" + std::to_wstring(ms));
            if (!capture_result.selection) {
                Update u;
                u.kind = UpdateKind::Capture;
                u.id = job.id;
                u.issue = capture_result.selection.issue;
                u.snapshot = capture_result.selection.snapshot;
                post(new Update(u));
                continue;
            }
            {
                Update u;
                u.kind = UpdateKind::Begin;
                u.id = job.id;
                u.snapshot = capture_result.selection.snapshot;
                u.hasAnchor = capture_result.hasRect();
                u.anchor = capture_result.rect;
                post(new Update(u));
            }
            runQuery(job.id, capture_result.selection.snapshot);
        } else {
            Update u;
            u.kind = UpdateKind::Begin;
            u.id = job.id;
            u.snapshot = job.snapshot;
            post(new Update(u));
            runQuery(job.id, job.snapshot);
        }
    }
    CoUninitialize();
}
} // namespace reader::app
