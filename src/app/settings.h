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
};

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
} // namespace reader::app
