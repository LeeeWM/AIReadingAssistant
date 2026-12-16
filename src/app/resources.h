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
} // namespace reader::app
