#pragma once
#include <string>

namespace reader::app {
struct ResourceSnapshot {
    bool memoryOk{};
    unsigned long long assistantWorkingSet{};
    unsigned long long assistantPrivate{};
    bool runtimeOk{};
    unsigned long long runtimeWorkingSet{};
    unsigned long long runtimePrivate{};
    bool gpuOk{};
    unsigned long long gpuUsed{};
    unsigned long long gpuBudget{};
};

// Lightweight resource snapshot for the tray menu: own process, managed llama-server
// process (when pid != 0) and DXGI local video memory (whole system on the main adapter).
ResourceSnapshot queryResources(unsigned long long runtimePid);
std::wstring formatBytes(unsigned long long bytes);
std::wstring formatResourceSummary(const ResourceSnapshot& snapshot);

// Icon size in pixels the shell asks for at a monitor's DPI: SM_CXSMICON for the tray,
// SM_CXICON for the window/taskbar. Falls back to 96-dpi scaling if the API returns 0.
int appIconSizeForDpi(int dpi, bool smallIcon);
// Nearest frame actually shipped in app.ico (16/20/24/32/40/48/64/128/256); ties pick the
// smaller frame. Keeps LoadImageW requests within the embedded icon sizes.
int nearestIconFrame(int pixels);
} // namespace reader::app
