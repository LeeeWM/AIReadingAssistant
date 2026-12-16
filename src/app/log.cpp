#include "app/log.h"
#include "core/selection.h"
#include <windows.h>
#include <cwchar>
#include <filesystem>
#include <fstream>

namespace reader::app {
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
    std::ofstream file(std::filesystem::path(path), std::ios::binary | std::ios::app);
    if (file) file << line;
}
} // namespace reader::app
