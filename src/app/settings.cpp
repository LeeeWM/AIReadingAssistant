#include "app/settings.h"
#include "app/config.h"
#include <cwctype>
#include <cstdlib>
#include <cwchar>

namespace reader::app {
namespace {
int parseInteger(const std::wstring& text, bool* ok) {
    std::wstring trimmed;
    for (wchar_t c : text) {
        if (!std::iswspace(c)) trimmed += c;
    }
    if (trimmed.empty()) { *ok = false; return 0; }
    wchar_t* end{};
    const long value = std::wcstol(trimmed.c_str(), &end, 10);
    *ok = end && *end == L'\0' && value >= 0 && value <= 100000;
    return static_cast<int>(value);
}

double parseNumber(const std::wstring& text, bool* ok) {
    std::wstring trimmed;
    for (wchar_t c : text) {
        if (!std::iswspace(c)) trimmed += c;
    }
    if (trimmed.empty()) { *ok = false; return 0.0; }
    wchar_t* end{};
    const double value = std::wcstod(trimmed.c_str(), &end);
    *ok = end && *end == L'\0';
    return value;
}

std::wstring withoutSpaces(const std::wstring& text) {
    std::wstring out;
    for (wchar_t c : text) {
        if (!std::iswspace(c)) out += c;
    }
    return out;
}
} // namespace

bool validateSettings(const std::wstring& hotkeyText, const std::wstring& hoverHotkeyText,
                      const std::wstring& temperatureText, SettingsValues* out, std::wstring* error) {
    const LifecycleMode lifecycle = out ? out->lifecycle : LifecycleMode::Resident;
    const int idle = out ? out->idleUnloadMinutes : 10;
    return validateSettings(hotkeyText, hoverHotkeyText, temperatureText, std::to_wstring(idle), lifecycle,
                            out, error);
}

bool validateSettings(const std::wstring& hotkeyText, const std::wstring& hoverHotkeyText,
                      const std::wstring& temperatureText, const std::wstring& idleText,
                      LifecycleMode lifecycle, SettingsValues* out, std::wstring* error) {
    const std::wstring hotkey = withoutSpaces(hotkeyText);
    UINT mods = 0, vk = 0;
    if (!parseHotkey(hotkey, &mods, &vk)) {
        if (error) *error = L"快捷键格式无效：请使用至少一个修饰键加一个按键，例如 ctrl+alt+q 或 ctrl+mbutton。";
        return false;
    }
    // 悬停取词: blank turns the feature off; anything else has to be a shortcut of its own,
    // so the two global hotkeys can never fight over the same combination.
    std::wstring hoverHotkey;
    const std::wstring hoverText = withoutSpaces(hoverHotkeyText);
    if (!hoverText.empty()) {
        UINT hoverMods = 0, hoverVk = 0;
        if (!parseHotkey(hoverText, &hoverMods, &hoverVk)) {
            if (error) *error = L"悬停取词快捷键格式无效：留空与主取词快捷键共用，或使用至少一个修饰键加一个按键，例如 ctrl+alt+h 或 ctrl+mbutton。";
            return false;
        }
        hoverHotkey = formatHotkey(hoverMods, hoverVk);
        if (hoverHotkey == formatHotkey(mods, vk)) {
            if (error) *error = L"悬停取词快捷键不能与取词快捷键相同，请换一个组合，或留空共用主快捷键。";
            return false;
        }
    }
    bool ok = false;
    const double temp = parseNumber(temperatureText, &ok);
    if (!ok || temp < 0.0 || temp > 2.0) {
        if (error) *error = L"温度需为 0 到 2 之间的数字，例如 0.2。";
        return false;
    }
    bool idleOk = false;
    const int idleMinutes = parseInteger(idleText, &idleOk);
    if (!idleOk || idleMinutes < 1 || idleMinutes > 1440) {
        if (error) *error = L"空闲卸载时长需为 1 到 1440 之间的整数分钟。";
        return false;
    }
    if (out) {
        out->hotkey = formatHotkey(mods, vk);
        out->hoverHotkey = hoverHotkey;
        out->temperature = temp;
        out->lifecycle = lifecycle;
        out->idleUnloadMinutes = idleMinutes;
    }
    if (error) error->clear();
    return true;
}
} // namespace reader::app
