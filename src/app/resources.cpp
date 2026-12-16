#include "app/resources.h"
#include <windows.h>
#include <dxgi1_4.h>
#include <psapi.h>
#include <cstdio>

namespace reader::app {
namespace {
bool readProcessMemory(HANDLE process, unsigned long long* workingSet, unsigned long long* privateBytes) {
    if (!process) return false;
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (!GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters), sizeof(counters)))
        return false;
    if (workingSet) *workingSet = counters.WorkingSetSize;
    if (privateBytes) *privateBytes = counters.PrivateUsage;
    return true;
}
} // namespace

ResourceSnapshot queryResources(unsigned long long runtimePid) {
    ResourceSnapshot result;
    unsigned long long ws = 0, priv = 0;
    if (readProcessMemory(GetCurrentProcess(), &ws, &priv)) {
        result.memoryOk = true;
        result.assistantWorkingSet = ws;
        result.assistantPrivate = priv;
    }
    if (runtimePid) {
        HANDLE process = OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ, FALSE,
                                     static_cast<DWORD>(runtimePid));
        if (!process)
            process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(runtimePid));
        if (process) {
            if (readProcessMemory(process, &ws, &priv)) {
                result.runtimeOk = true;
                result.runtimeWorkingSet = ws;
                result.runtimePrivate = priv;
            }
            CloseHandle(process);
        }
    }
    IDXGIFactory1* factory = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) && factory) {
        IDXGIAdapter1* best = nullptr;
        SIZE_T bestDedicated = 0;
        for (UINT index = 0;; ++index) {
            IDXGIAdapter1* adapter = nullptr;
            if (factory->EnumAdapters1(index, &adapter) == DXGI_ERROR_NOT_FOUND) break;
            if (!adapter) break;
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(adapter->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
                if (!best || desc.DedicatedVideoMemory > bestDedicated) {
                    if (best) best->Release();
                    best = adapter;
                    bestDedicated = desc.DedicatedVideoMemory;
                    continue;
                }
            }
            adapter->Release();
        }
        if (best) {
            IDXGIAdapter3* adapter3 = nullptr;
            if (SUCCEEDED(best->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&adapter3))) && adapter3) {
                DXGI_QUERY_VIDEO_MEMORY_INFO info{};
                if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
                    result.gpuOk = true;
                    result.gpuUsed = info.CurrentUsage;
                    result.gpuBudget = info.Budget ? info.Budget : bestDedicated;
                }
                adapter3->Release();
            }
            best->Release();
        }
        factory->Release();
    }
    return result;
}

std::wstring formatBytes(unsigned long long bytes) {
    wchar_t buffer[64];
    if (bytes >= 1024ull * 1024ull * 1024ull)
        std::swprintf(buffer, 64, L"%.1f GB", double(bytes) / (1024.0 * 1024.0 * 1024.0));
    else
        std::swprintf(buffer, 64, L"%llu MB", bytes / (1024ull * 1024ull));
    return buffer;
}

std::wstring formatResourceSummary(const ResourceSnapshot& s) {
    std::wstring out = L"资源：";
    out += L"助手 " + (s.memoryOk ? formatBytes(s.assistantWorkingSet) : std::wstring(L"-"));
    if (s.runtimeOk)
        out += L" · 推理 " + formatBytes(s.runtimeWorkingSet) + L"（专用 " + formatBytes(s.runtimePrivate) + L"）";
    else
        out += L" · 推理 未运行";
    if (s.gpuOk)
        out += L" · 显存 " + formatBytes(s.gpuUsed) + L" / " + formatBytes(s.gpuBudget) + L"（全机）";
    else
        out += L" · 显存 -";
    return out;
}

int appIconSizeForDpi(int dpi, bool smallIcon) {
    const int safeDpi = dpi > 0 ? dpi : 96;
    const int size = GetSystemMetricsForDpi(smallIcon ? SM_CXSMICON : SM_CXICON, UINT(safeDpi));
    if (size > 0) return nearestIconFrame(size);
    const int fallback = MulDiv(smallIcon ? 16 : 32, safeDpi, 96);
    return nearestIconFrame(fallback > 0 ? fallback : (smallIcon ? 16 : 32));
}

int nearestIconFrame(int pixels) {
    static constexpr int frames[] = {16, 20, 24, 32, 40, 48, 64, 128, 256};
    if (pixels <= frames[0]) return frames[0];
    int best = frames[0];
    int bestDistance = pixels - frames[0];
    for (int frame : frames) {
        const int distance = frame > pixels ? frame - pixels : pixels - frame;
        if (distance < bestDistance) { best = frame; bestDistance = distance; }
        else if (distance == bestDistance && frame < best) best = frame;
    }
    return best;
}
} // namespace reader::app
