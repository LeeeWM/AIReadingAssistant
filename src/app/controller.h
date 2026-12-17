#pragma once
#include "app/config.h"
#include "core/selection.h"
#include "inference/runtime.h"
#include "query/prompt.h"
#include "storage/learning.h"
#include <windows.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <memory>
#include <optional>
#include <string>
#include <thread>

namespace reader {
struct Capture; // capture/automation.h
}

namespace reader::app {
enum class UpdateKind { Capture, Begin, Delta, Phase, MiniPrefill };
enum class Phase { LoadingModel, Querying, Done, Cancelled, Truncated, Error, NeedsLoad };

// Heap-allocated and posted to the UI window with WM_APP_UPDATE; the UI deletes it.
struct Update {
    UpdateKind kind{};
    uint64_t id{};
    // Capture: capture ended without a usable selection. MiniPrefill: the selection read for
    // the 迷你查词 input row (snapshot.selected / snapshot.context only, no query on its way).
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
    bool cacheHit{};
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
    // Hover lookup: reads the word under `point` with UIA TextPattern.RangeFromPoint only.
    // It never touches the current selection, so an existing selection cannot leak into the result.
    uint64_t beginHoverCapture(HWND source, POINT point);
    uint64_t beginSnapshot(const Snapshot& snapshot);
    // 迷你查词 划词带入: reads the current selection of `source` and posts it back as
    // UpdateKind::MiniPrefill. It never starts a query, never reads the word under the pointer
    // and never runs OCR; an empty selection simply posts nothing at all.
    uint64_t beginMiniPrefill(HWND source);
    void warmup();
    void cancel();
    void requestLoad();
    void requestUnload();
    void onResume();
    void setLifecycleMode(LifecycleMode mode);
    LifecycleMode lifecycleMode() const { return lifecycle_.load(); }
    void setEcoIdleTimeoutMs(int milliseconds);
    uint64_t currentId() const { return generation_.load(); }
    ModelState modelState() const { return modelState_.load(); }
    // Applies to the next query without restarting the worker or reloading the model.
    void setTemperature(double temperature) { temperature_.store(temperature); }
    unsigned long long runtimeProcessId() const { return runtime_.processId(); }
    std::wstring lastError();
    long long modelLoadMs();
    storage::LearningStore* store() const { return store_.get(); }
    // Dictionary identity/version participates in the result cache key.
    void setDictionaryVersion(std::string version);

private:
    struct Job {
        enum class Type { Capture, Snapshot, Warmup, Load, Unload, Resume, HoverCapture, MiniPrefill } type{};
        uint64_t id{};
        HWND source{};
        POINT point{}; // HoverCapture: screen coordinates of the pointer under the hotkey.
        Snapshot snapshot{};
        bool hasSnapshot{};
    };
    void worker();
    void post(Update* update);
    bool warm();
    void runQuery(uint64_t id, const Snapshot& snapshot);
    storage::CacheFields cacheFields(const Snapshot& snapshot);
    void idleUnload();
    // 悬停取词 P2: grow the hovered word into the longest dictionary phrase. Runs on the worker
    // thread only, and leaves the capture untouched when no dictionary knows the words.
    void expandHoverPhrase(Capture& capture);
    // OCR 兜底: UIA 既没有选区也没读到悬停文字（扫描 PDF / 图片 / 白板）时，用指针周围的
    // 屏幕截图 + 本地 Tesseract 识别指针下的单词。point 为空时取当前指针；失败时保持原结果。
    void ocrFallback(HWND source, const POINT* point, Capture& capture_result);
    // Dictionaries are opened the first time a hover needs them; the worker owns them alone.
    struct HoverDictionary;
    std::unique_ptr<HoverDictionary> hoverDictionary_;

    Config config_;
    PromptSet prompts_;
    HWND notify_;
    rt::LlamaRuntime runtime_;
    std::unique_ptr<storage::LearningStore> store_;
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
    std::atomic<LifecycleMode> lifecycle_{LifecycleMode::Resident};
    std::atomic<int> ecoIdleTimeoutMs_{600000};
    std::atomic<bool> loadRequired_{false};
    std::wstring lastError_;
    std::string dictionaryVersion_;
    std::string promptVersion_;
    long long loadMs_{};
    bool manuallyUnloaded_{};
    std::optional<Snapshot> pendingLoadSnapshot_;
    std::chrono::steady_clock::time_point lastActivity_{};
};
} // namespace reader::app
