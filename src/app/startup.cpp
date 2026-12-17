#include "app/startup.h"
#include <windows.h>
#include <vector>

namespace reader::app {
namespace {
constexpr const wchar_t* kDefaultRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
}

std::wstring autostartKeyPath() {
    wchar_t buffer[1024];
    const DWORD n = GetEnvironmentVariableW(L"READING_ASSISTANT_RUN_KEY", buffer, 1024);
    if (n && n < 1024) {
        const std::wstring overrideKey(buffer, n);
        // Only the path below HKCU is meaningful here; a leading "HKCU\" is tolerated so the
        // value can be pasted from regedit.
        const std::wstring prefix = L"HKCU\\";
        if (overrideKey.rfind(prefix, 0) == 0) return overrideKey.substr(prefix.size());
        if (!overrideKey.empty()) return overrideKey;
    }
    return kDefaultRunKey;
}

std::wstring autostartKeyDisplay() { return L"HKCU\\" + autostartKeyPath(); }

std::wstring autostartCommand(const std::wstring& exePath) {
    if (exePath.empty()) return {};
    return L"\"" + exePath + L"\" --autostart";
}

std::wstring currentExePath() {
    std::vector<wchar_t> buffer(MAX_PATH);
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, buffer.data(), DWORD(buffer.size()));
        if (!n) return {};
        if (n < buffer.size()) return std::wstring(buffer.data(), n);
        buffer.resize(buffer.size() * 2);   // a path longer than the buffer: grow and retry
    }
}

std::wstring autostartStoredCommand() {
    const std::wstring key = autostartKeyPath();
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), kRunValueName, RRF_RT_REG_SZ, nullptr, nullptr, &size) !=
            ERROR_SUCCESS ||
        size == 0)
        return {};
    std::vector<wchar_t> buffer(size / sizeof(wchar_t) + 1, L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), kRunValueName, RRF_RT_REG_SZ, nullptr, buffer.data(),
                     &size) != ERROR_SUCCESS)
        return {};
    return std::wstring(buffer.data());
}

bool isAutostartEnabled() { return !autostartStoredCommand().empty(); }

bool setAutostart(bool on) {
    const std::wstring key = autostartKeyPath();
    HKEY handle{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_QUERY_VALUE | KEY_SET_VALUE,
                        nullptr, &handle, nullptr) != ERROR_SUCCESS)
        return false;
    bool ok = false;
    if (on) {
        const std::wstring command = autostartCommand(currentExePath());
        if (!command.empty()) {
            const DWORD bytes = DWORD((command.size() + 1) * sizeof(wchar_t));
            ok = RegSetValueExW(handle, kRunValueName, 0, REG_SZ,
                                reinterpret_cast<const BYTE*>(command.c_str()), bytes) == ERROR_SUCCESS;
        }
    } else {
        const LSTATUS status = RegDeleteValueW(handle, kRunValueName);
        ok = status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND;   // already off is fine
    }
    RegCloseKey(handle);
    return ok;
}

bool refreshAutostart() {
    const std::wstring stored = autostartStoredCommand();
    if (stored.empty()) return false;                // switched off: nothing to refresh
    const std::wstring command = autostartCommand(currentExePath());
    if (command.empty() || stored == command) return false;
    return setAutostart(true);
}
} // namespace reader::app
