#pragma once
#include "app/config.h"
#include "core/selection.h"
#include "inference/runtime.h"
#include "query/prompt.h"
#include <windows.h>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>

namespace reader::app {
enum class UpdateKind { Capture, Begin, Delta, Phase };
enum class Phase { LoadingModel, Querying, Done, Cancelled, Truncated, Error };

// Heap-allocated and posted to the UI window with WM_APP_UPDATE; the UI deletes it.
struct Update {
    UpdateKind kind{};
    uint64_t id{};
    // Capture: capture ended without a usable selection.
    Issue issue{Issue::Ok};
    Snapshot snapshot{};
    // Begin: where the window should appear (hotkey capture only).
    bool hasAnchor{};
    RECT anchor{};
    // Delta
    std::wstring text;
    // Phase
    Phase phase{};
    std::wstring message;
    long long totalMs{-1};
    long long firstMs{-1};
    long long outputTokens{-1};
    bool reasoningSeen{};
};

inline constexpr UINT WM_APP_UPDATE = WM_APP + 1;
enum class ModelState { Stopped, Loading, Ready, Failed };

// Single worker that owns capture, model lifecycle and streaming. One active request:
// a newer request bumps the generation, aborts the old stream and replaces the queue.
class Controller {
public:
    Controller(Config config, PromptSet prompts, HWND notify);
    ~Controller();
    void setNotify(HWND hwnd);
    uint64_t beginCapture(HWND source);
    uint64_t beginSnapshot(const Snapshot& snapshot);
    void warmup();
    void cancel();
    void requestUnload();
    void onResume();
    uint64_t currentId() const { return generation_.load(); }
    ModelState modelState() const { return modelState_.load(); }
    // Applies to the next query without restarting the worker or reloading the model.
    void setTemperature(double temperature) { temperature_.store(temperature); }
    std::wstring lastError();
    long long modelLoadMs();

private:
    struct Job {
        enum class Type { Capture, Snapshot, Warmup, Unload, Resume } type{};
        uint64_t id{};
        HWND source{};
        Snapshot snapshot{};
    };
    void worker();
    void post(Update* update);
    bool warm();
    void runQuery(uint64_t id, const Snapshot& snapshot);

    Config config_;
    PromptSet prompts_;
    HWND notify_;
    rt::LlamaRuntime runtime_;
    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::optional<Job> pending_;
    bool quit_{};
    std::atomic<bool> abort_{false};
    std::atomic<bool> loadAbort_{false};
    std::atomic<uint64_t> generation_{0};
    std::atomic<double> temperature_{0.2};
    std::atomic<ModelState> modelState_{ModelState::Stopped};
    std::wstring lastError_;
    long long loadMs_{};
    bool manuallyUnloaded_{};
};
} // namespace reader::app
