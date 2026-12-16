#include "check.h"
#include "app/config.h"
#include "app/settings.h"
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <string>

using namespace reader;
using namespace reader::app;

int main() {
    // --- hotkey parsing ---
    {
        UINT mods = 0, vk = 0;
        CHECK(parseHotkey(L"ctrl+alt+q", &mods, &vk));
        CHECK(mods == (MOD_CONTROL | MOD_ALT) && vk == 'Q');
        CHECK(parseHotkey(L"Ctrl + Shift + F5", &mods, &vk));
        CHECK(mods == (MOD_CONTROL | MOD_SHIFT) && vk == VK_F5);
        CHECK(parseHotkey(L"win+space", &mods, &vk));
        CHECK(mods == MOD_WIN && vk == VK_SPACE);
        CHECK(parseHotkey(L"alt+shift+0", &mods, &vk));
        CHECK(mods == (MOD_ALT | MOD_SHIFT) && vk == '0');
        CHECK(parseHotkey(L"ctrl+alt+f12", &mods, &vk));
        CHECK(mods == (MOD_CONTROL | MOD_ALT) && vk == VK_F12);
        CHECK(!parseHotkey(L"", &mods, &vk));
        CHECK(!parseHotkey(L"q", &mods, &vk));
        CHECK(!parseHotkey(L"ctrl+", &mods, &vk));
        CHECK(!parseHotkey(L"ctrl+alt+ab", &mods, &vk));
        CHECK(!parseHotkey(L"ctrl+alt+f13", &mods, &vk));
        CHECK(!parseHotkey(L"meta+a", &mods, &vk));
        CHECK(!parseHotkey(L"ctrl+alt+?", &mods, &vk));
        CHECK(!parseHotkey(L"ctrl+shift+f0", &mods, &vk));

        // formatHotkey round-trips through parseHotkey.
        const std::wstring formatted = formatHotkey(MOD_CONTROL | MOD_ALT, 'Q');
        CHECK(formatted == L"ctrl+alt+q");
        CHECK(formatHotkey(MOD_WIN, VK_SPACE) == L"win+space");
        CHECK(formatHotkey(MOD_SHIFT | MOD_CONTROL, VK_F10) == L"ctrl+shift+f10");
        CHECK(formatHotkey(MOD_CONTROL, VK_ESCAPE).empty());
        CHECK(formatHotkey(0, 'Q').empty());
        UINT mods2 = 0, vk2 = 0;
        CHECK(parseHotkey(formatted, &mods2, &vk2));
        CHECK(mods2 == (MOD_CONTROL | MOD_ALT) && vk2 == 'Q');
    }

    // --- settings input validation ---
    {
        SettingsValues values;
        std::wstring error;
        CHECK(validateSettings(L" Ctrl + Alt + Q ", L"0.2", &values, &error));
        CHECK(values.hotkey == L"ctrl+alt+q");
        CHECK(values.temperature == 0.2);
        CHECK(error.empty());
        CHECK(validateSettings(L"ctrl+shift+f5", L" 0 ", &values, &error));
        CHECK(values.hotkey == L"ctrl+shift+f5" && values.temperature == 0.0);
        CHECK(validateSettings(L"win+space", L"2", &values, &error));
        CHECK(values.temperature == 2.0);

        CHECK(!validateSettings(L"ctrl+alt+q", L"2.01", &values, &error));
        CHECK(!error.empty());
        CHECK(!validateSettings(L"ctrl+alt+q", L"-0.1", &values, &error));
        CHECK(!validateSettings(L"ctrl+alt+q", L"", &values, &error));
        CHECK(!validateSettings(L"ctrl+alt+q", L"abc", &values, &error));
        CHECK(!validateSettings(L"ctrl+alt", L"0.2", &values, &error));
        CHECK(error.find(L"快捷键") != std::wstring::npos);
        CHECK(!validateSettings(L"ctrl+alt+q", L"0.2x", &values, &error));
    }

    // --- config parsing / serialisation ---
    {
        Config defaults;
        defaults.hotkey = L"ctrl+alt+q";
        defaults.temperature = 0.2;
        defaults.runtime.engine = L"C:/engine/llama-server.exe";
        defaults.runtime.vendor = L"C:/engine/vendor";
        defaults.runtime.model = L"C:/models/qwen.gguf";
        defaults.promptsDir = L"C:/app/prompts";

        Config parsed = parseConfigJson(
            "{\"hotkey\":\"ctrl+shift+f5\",\"temperature\":0.35,\"engine\":\"E:/llama-server.exe\","
            "\"vendor\":\"E:/vendor\",\"model\":\"E:/m.gguf\",\"prompts\":\"E:/prompts\"}",
            defaults);
        CHECK(parsed.hotkey == L"ctrl+shift+f5");
        CHECK(parsed.temperature == 0.35);
        CHECK(parsed.runtime.engine == L"E:/llama-server.exe");
        CHECK(parsed.runtime.vendor == L"E:/vendor");
        CHECK(parsed.runtime.model == L"E:/m.gguf");
        CHECK(parsed.promptsDir == L"E:/prompts");

        // Malformed / out-of-range / empty values keep the defaults.
        Config bad = parseConfigJson("{not json", defaults);
        CHECK(bad.hotkey == defaults.hotkey && bad.temperature == defaults.temperature);
        Config ranged = parseConfigJson(
            "{\"hotkey\":\"\",\"temperature\":3.0,\"engine\":\"\",\"prompts\":\"\"}", defaults);
        CHECK(ranged.hotkey == defaults.hotkey && ranged.temperature == defaults.temperature);
        CHECK(ranged.runtime.engine == defaults.runtime.engine && ranged.promptsDir == defaults.promptsDir);
        Config negative = parseConfigJson("{\"temperature\":-0.5}", defaults);
        CHECK(negative.temperature == defaults.temperature);
        CHECK(parseConfigJson("[1,2]", defaults).hotkey == defaults.hotkey);

        const std::string text = serializeConfig(parsed);
        CHECK(text.find("\"hotkey\": \"ctrl+shift+f5\"") != std::string::npos);
        CHECK(text.find("\"temperature\": 0.35") != std::string::npos);
        CHECK(parseConfigJson(text, defaults).runtime.model == L"E:/m.gguf");
    }

    // --- saveConfig / loadConfig under a temporary APPDATA ---
    {
        wchar_t oldAppData[2048]{};
        const DWORD oldLen = GetEnvironmentVariableW(L"APPDATA", oldAppData, 2048);
        wchar_t tempRoot[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempRoot);
        const std::filesystem::path tempDir =
            std::filesystem::path(tempRoot) / (L"ReadingAssistantSettingsTest-" + std::to_wstring(GetCurrentProcessId()));
        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
        std::filesystem::create_directories(tempDir, ec);
        SetEnvironmentVariableW(L"APPDATA", tempDir.c_str());

        Config saved = parseConfigJson("{}", Config{});
        saved.hotkey = L"ctrl+alt+d";
        saved.temperature = 0.4;
        saved.runtime.engine = L"C:/x/llama-server.exe";
        saved.runtime.vendor = L"C:/x/vendor";
        saved.runtime.model = L"C:/x/model.gguf";
        saved.promptsDir = L"C:/x/prompts";
        CHECK(saveConfig(saved));
        CHECK(std::filesystem::exists(configPath()));

        Config loaded = loadConfig();
        CHECK(loaded.hotkey == L"ctrl+alt+d");
        CHECK(loaded.temperature == 0.4);
        CHECK(loaded.runtime.engine == L"C:/x/llama-server.exe");
        CHECK(loaded.runtime.model == L"C:/x/model.gguf");
        CHECK(loaded.promptsDir == L"C:/x/prompts");

        // A corrupt file falls back to defaults and is rewritten in normalised form.
        {
            std::ofstream out(std::filesystem::path(configPath()), std::ios::binary | std::ios::trunc);
            out << "{ broken";
        }
        Config fallback = loadConfig();
        CHECK(fallback.hotkey == L"ctrl+alt+q");
        CHECK(fallback.temperature == 0.2);
        std::ifstream in(std::filesystem::path(configPath()), std::ios::binary);
        const std::string rewritten((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        CHECK(rewritten.find("\"hotkey\": \"ctrl+alt+q\"") != std::string::npos);

        if (oldLen) {
            std::wstring old(oldAppData, oldLen);
            SetEnvironmentVariableW(L"APPDATA", old.c_str());
        } else {
            SetEnvironmentVariableW(L"APPDATA", nullptr);
        }
        std::filesystem::remove_all(tempDir, ec);
    }

    std::cout << checks << " settings checks passed\n";
    return 0;
}
