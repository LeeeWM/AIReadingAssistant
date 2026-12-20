#include "app/settings.h"
#include "app/config.h"
#include "app/weblink.h"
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
    return validateSettings(hotkeyText, hoverHotkeyText, std::wstring(), temperatureText, idleText,
                            lifecycle, out, error);
}

bool validateSettings(const std::wstring& hotkeyText, const std::wstring& hoverHotkeyText,
                      const std::wstring& miniHotkeyText, const std::wstring& temperatureText,
                      const std::wstring& idleText, LifecycleMode lifecycle,
                      SettingsValues* out, std::wstring* error) {
    const std::wstring hotkey = withoutSpaces(hotkeyText);
    UINT mods = 0, vk = 0;
    if (!parseHotkey(hotkey, &mods, &vk)) {
        if (error) *error = L"快捷键格式无效：请按鼠标侧键，或输入带修饰键的组合，例如 ctrl+alt+q 或 ctrl+mbutton。";
        return false;
    }
    const std::wstring mainKey = formatHotkey(mods, vk);
    // 悬停取词: blank turns the feature off. The same combination as the main shortcut is
    // allowed and means "one key": the main shortcut already reads a selection first and the
    // word under the pointer otherwise, so a second registration would never fire.
    std::wstring hoverHotkey;
    const std::wstring hoverText = withoutSpaces(hoverHotkeyText);
    if (!hoverText.empty()) {
        UINT hoverMods = 0, hoverVk = 0;
        if (!parseHotkey(hoverText, &hoverMods, &hoverVk)) {
            if (error) *error = L"悬停取词快捷键格式无效：留空与主取词快捷键共用，或按鼠标侧键，或输入带修饰键的组合，例如 ctrl+alt+h 或 ctrl+mbutton。";
            return false;
        }
        hoverHotkey = formatHotkey(hoverMods, hoverVk);
    }
    // 迷你查词: blank turns its shortcut off (the mini box stays reachable from the tray menu
    // and the hub window); anything else has to be a shortcut of its own.
    std::wstring miniHotkey;
    const std::wstring miniText = withoutSpaces(miniHotkeyText);
    if (!miniText.empty()) {
        UINT miniMods = 0, miniVk = 0;
        if (!parseHotkey(miniText, &miniMods, &miniVk)) {
            if (error) *error = L"迷你查词快捷键格式无效：留空关闭迷你查词热键，或按鼠标侧键，或输入带修饰键的组合，例如 ctrl+m。";
            return false;
        }
        miniHotkey = formatHotkey(miniMods, miniVk);
        if (miniHotkey == mainKey) {
            if (error) *error = L"迷你查词快捷键与取词快捷键重复，请换一个组合，或留空关闭迷你查词热键。";
            return false;
        }
        if (!hoverHotkey.empty() && miniHotkey == hoverHotkey) {
            if (error) *error = L"迷你查词快捷键与悬停取词快捷键重复，请换一个组合，或留空关闭迷你查词热键。";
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
        out->hotkey = mainKey;
        out->hoverHotkey = hoverHotkey;
        out->miniHotkey = miniHotkey;
        out->temperature = temp;
        out->lifecycle = lifecycle;
        out->idleUnloadMinutes = idleMinutes;
    }
    if (error) error->clear();
    return true;
}

bool validateWebSettings(const std::wstring& searchEngineKey, const std::wstring& encyclopediaKey,
                         const std::wstring& templateText, SettingsValues* out,
                         std::wstring* error) {
    const std::wstring engine = web::webQueryText(searchEngineKey);
    if (!web::isSearchEngineKey(engine)) {
        if (error) *error = L"搜索引擎无效：请从列表里选择（必应、Google、百度、自定义、有道、剑桥）。";
        return false;
    }
    const std::wstring encyclopedia = web::webQueryText(encyclopediaKey);
    if (!web::isEncyclopediaKey(encyclopedia)) {
        if (error) *error = L"百科引擎无效：请从列表里选择（维基中文、维基英文、百度百科）。";
        return false;
    }
    // Trim by hand: the template is a URL, a trailing blank would break it.
    std::wstring templ;
    for (wchar_t c : templateText) {
        if (!std::iswspace(c) || !templ.empty()) templ += c;
    }
    while (!templ.empty() && std::iswspace(templ.back())) templ.pop_back();
    if (engine == L"custom") {
        if (!web::validTemplate(templ)) {
            if (error) *error = L"自定义模板需以 http:// 或 https:// 开头、不含空格，并用 {q} 表示关键词。";
            return false;
        }
    } else if (!web::validTemplate(templ)) {
        // The field is hidden for a built-in engine: a leftover value that is not a URL is
        // dropped instead of being written back, so config.json only ever holds usable text.
        templ.clear();
    }
    if (out) {
        out->webSearchEngine = engine;
        out->webEncyclopedia = encyclopedia;
        out->webSearchTemplate = templ;
    }
    if (error) error->clear();
    return true;
}
} // namespace reader::app
