#pragma once
#include "inference/runtime.h"
#include <windows.h>
#include <string>

namespace reader::app {
struct Config {
    std::wstring hotkey{L"ctrl+alt+d"};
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
bool parseHotkey(const std::wstring& text, UINT* modifiers, UINT* vk);
} // namespace reader::app
