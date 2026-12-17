#pragma once
#include "app/config.h"
#include <windows.h>
#include <functional>
#include <string>

namespace reader::app {
struct SettingsValues {
    std::wstring hotkey;
    std::wstring hoverHotkey;                 // 悬停取词; empty = shares the main shortcut
    std::wstring miniHotkey;                  // 迷你查词; empty = the shortcut is off
    double temperature{0.2};
    LifecycleMode lifecycle{LifecycleMode::Resident};
    int idleUnloadMinutes{10};
    ReadAloud readAloud{ReadAloud::Click};   // 点击朗读 / 一查词就朗读
    std::wstring voice;                       // SAPI voice name fragment, empty = best English
    // 网页搜索 / 百科 (app/weblink.h owns the engine list). The template only matters while
    // `webSearchEngine` is "custom"; it stays stored otherwise so switching back and forth
    // never loses the user's own URL.
    std::wstring webSearchEngine{L"bing"};
    std::wstring webEncyclopedia{L"wiki_zh"};
    std::wstring webSearchTemplate;
    // 启动与常规. These three are written the moment their switch is clicked (not by 保存设置),
    // so they carry no validation; 开机自动启动 lives in the registry, not in SettingsValues.
    bool silentStart{true};
    bool preloadModel{true};
    bool closeToTray{true};
};

// The four switches of the 启动与常规 card. Each one takes effect and is written to disk as
// soon as it is clicked, so the hub window applies them through its own hook instead of
// waiting for 保存设置.
enum class StartupSwitch { Autostart, SilentStart, PreloadModel, CloseToTray };

// Validates user input before applying. Pure so it can be unit-tested; the hub window
// (home_window.cpp) owns the settings UI that calls it.
// `hoverHotkeyText` may be empty (悬停取词 off) or repeat the main shortcut — the same
// combination is one key: the main shortcut already reads a selection first and the word
// under the pointer otherwise. `miniHotkeyText` may be empty (迷你查词 off) but must be a
// shortcut of its own. Every shortcut comes back in its stored lowercase form.
bool validateSettings(const std::wstring& hotkeyText, const std::wstring& hoverHotkeyText,
                      const std::wstring& miniHotkeyText, const std::wstring& temperatureText,
                      const std::wstring& idleText, LifecycleMode lifecycle,
                      SettingsValues* out, std::wstring* error);
// Overloads for callers that have no 迷你查词 field (older wiring and tests): the mini
// shortcut comes back empty, i.e. switched off.
bool validateSettings(const std::wstring& hotkeyText, const std::wstring& hoverHotkeyText,
                      const std::wstring& temperatureText, SettingsValues* out, std::wstring* error);
bool validateSettings(const std::wstring& hotkeyText, const std::wstring& hoverHotkeyText,
                      const std::wstring& temperatureText, const std::wstring& idleText,
                      LifecycleMode lifecycle, SettingsValues* out, std::wstring* error);

// 网页搜索 / 百科 of the settings page. Pure, so the rules can be unit-tested without a window:
// the 搜索 engine has to be in the 搜索 or 词典 group (or "custom"), the 百科 engine in the 百科
// group, and a 自定义 template has to be a usable URL base (http:// or https://, no blanks).
// The template is stored even while another engine is selected; it is only *checked* while
// "custom" is the choice, so a stale template never blocks saving an unrelated change.
bool validateWebSettings(const std::wstring& searchEngineKey, const std::wstring& encyclopediaKey,
                         const std::wstring& templateText, SettingsValues* out,
                         std::wstring* error);
} // namespace reader::app
