#pragma once
#include "inference/runtime.h"
#include <windows.h>
#include <string>

namespace reader::app {
struct Config {
    std::wstring hotkey{L"ctrl+alt+q"};
    double temperature{0.2};
    rt::RuntimeConfig runtime;
    std::wstring promptsDir; // empty = auto-detect
};

// %APPDATA%\ReadingAssistant\config.json
std::wstring configPath();
std::wstring appDataDir();
// <exe>\prompts, <exe>\..\..\prompts, <cwd>\prompts — first that has common.txt.
std::wstring defaultPromptsDir();
// Loads config.json, fills missing runtime paths from rt::defaultConfig(), writes the file back.
Config loadConfig();
// Pure helpers shared by loadConfig, the settings window and tests.
Config parseConfigJson(const std::string& text, const Config& defaults);
std::string serializeConfig(const Config& config);
bool saveConfig(const Config& config);
// Parses "ctrl+alt+q" / "ctrl+shift+f5" / "win+space" style text (at least one modifier).
bool parseHotkey(const std::wstring& text, UINT* modifiers, UINT* vk);
// Formats modifiers + key back to the stored lowercase form.
std::wstring formatHotkey(UINT modifiers, UINT vk);
} // namespace reader::app
