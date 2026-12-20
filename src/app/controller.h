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
struct CaptureInfo;
struct Capture; // capture/automation.h
}

namespace reader::app {
enum class UpdateKind { Capture, Begin, Delta, Phase, MiniPrefill, Region };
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
    bool ocr{};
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
    // Second observer: the hub window's 查词 page, which shows the AI 详解 streaming next to the
    // dictionary instead of in the floating window. Every update goes to the window that asked
    // for the query (see beginHomeSnapshot), so the two never see each other's answers.
    void setHomeNotify(HWND hwnd);
    void noteWheel() { lastWheel_.store(GetTickCount64()); }
    uint64_t beginCapture(HWND source);
    // Hover lookup: reads the word under `point` with UIA TextPattern.RangeFromPoint only.
    // It never touches the current selection, so an existing selection cannot leak into the result.
    uint64_t beginHoverCapture(HWND source, POINT point);
    uint64_t beginSnapshot(const Snapshot& snapshot);
    // The very same query pipeline (cache, templates, prompts, learning store), addressed to the
    // hub window instead of the popup. It bumps the generation like any other query: a running
    // popup answer is dropped by its own id check and never lands in either window twice.
    uint64_t beginHomeSnapshot(const Snapshot& snapshot);
    // 迷你查词 划词带入: reads the current selection of `source` and posts it back as
    // UpdateKind::MiniPrefill. It never starts a query, never reads the word under the pointer
    // and never runs OCR; an empty selection simply posts nothing at all.
    uint64_t beginMiniPrefill(HWND source);
    // A region only prefills the editor. Its contents never trigger a model request.
    uint64_t beginRegion(HWND source, RECT region);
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
        enum class Type { Capture, Snapshot, Warmup, Load, Unload, Resume, HoverCapture, MiniPrefill, Region } type{};
        uint64_t id{};
        HWND source{};
        POINT point{}; // Freeze the pointer before UIA can delay it.
        bool hasPoint{};
        RECT region{};
        Snapshot snapshot{};
        bool hasSnapshot{};
        // Which window this job answers to (null = the popup). A hub-window lookup answers to
        // the hub window, everything else (capture, hover, prefill) to the popup.
        HWND target{};
    };
    void worker();
    // Posts an update to `target` (null = the popup observer); the receiver deletes it.
    void post(Update* update, HWND target = nullptr);
    bool warm();
    void runQuery(uint64_t id, const Snapshot& snapshot, HWND target);
    storage::CacheFields cacheFields(const Snapshot& snapshot);
    void idleUnload();
    // 悬停取词 P2: grow the hovered word into the longest dictionary phrase. Runs on the worker
    // thread only, and leaves the capture untouched when no dictionary knows the words.
    void expandHoverPhrase(Capture& capture);
    // OCR 兜底: UIA 既没有选区也没读到悬停文字（扫描 PDF / 图片 / 白板）时，用指针周围的
    // 屏幕截图 + 本地 Tesseract 识别指针下的单词。普通失败转为可编辑候选，受保护或切换窗口时停止。
    std::atomic<ULONGLONG> lastWheel_{};
    void ocrFallback(HWND source, const POINT* point, Capture& capture_result, const CaptureInfo& info);
    bool recentOcr(HWND source) const;
    // Worker only. Never cache an image or any recognized text.
    HWND lastOcrWindow_{};
    std::chrono::steady_clock::time_point lastOcrTime_{};
    // Dictionaries are opened the first time a hover needs them; the worker owns them alone.
    struct HoverDictionary;
    std::unique_ptr<HoverDictionary> hoverDictionary_;

    Config config_;
    PromptSet prompts_;
    HWND notify_;
    // The second observer (the hub window). Guarded by mutex_ like the job target below.
    HWND homeNotify_{};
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
    // The query a 加载模型 click continues: the snapshot and the window waiting for it.
    std::optional<Snapshot> pendingLoadSnapshot_;
    HWND pendingLoadTarget_{};
    // The window the current generation answers to (for updates that carry no job, e.g. the
    // Cancelled line an explicit unload posts). Guarded by mutex_.
    HWND currentTarget_{};
    std::chrono::steady_clock::time_point lastActivity_{};
};
} // namespace reader::app
