#include "app/log.h"
#include "core/selection.h"
#include <windows.h>
#include <cwchar>
#include <filesystem>
#include <fstream>

namespace reader::app {
bool rotateLogIfNeeded(const std::wstring& path, unsigned long long maxBytes, int keepBackups) {
    if (path.empty() || maxBytes == 0 || keepBackups < 1) return false;
    std::error_code ec;
    const auto size = std::filesystem::file_size(std::filesystem::path(path), ec);
    if (ec || size < maxBytes) return false;
    const std::filesystem::path current(path);
    auto backup = [&](int index) {
        return std::filesystem::path(path + L"." + std::to_wstring(index));
    };
    std::filesystem::remove(backup(keepBackups), ec);
    for (int i = keepBackups; i > 1; --i) {
        ec.clear();
        std::filesystem::rename(backup(i - 1), backup(i), ec);
    }
    ec.clear();
    std::filesystem::rename(current, backup(1), ec);
    return !ec;
}

std::wstring logPath() {
    wchar_t buffer[2048];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, 2048);
    std::wstring base = n && n < 2048 ? std::wstring(buffer, n) : std::wstring(L".");
    return base + L"\\ReadingAssistant\\app.log";
}

void logEvent(const std::wstring& message) {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t stamp[32];
    std::swprintf(stamp, 32, L"%04d-%02d-%02d %02d:%02d:%02d ", st.wYear, st.wMonth, st.wDay,
                  st.wHour, st.wMinute, st.wSecond);
    std::string line;
    try {
        line = utf8(std::wstring(stamp) + message + L"\n");
    } catch (...) {
        return;
    }
    const std::wstring path = logPath();
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    rotateLogIfNeeded(path);
    std::ofstream file(std::filesystem::path(path), std::ios::binary | std::ios::app);
    if (file) file << line;
}
} // namespace reader::app
