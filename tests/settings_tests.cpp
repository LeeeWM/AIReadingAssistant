#include "check.h"
#include "app/config.h"
#include "app/log.h"
#include "app/resources.h"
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
        // Mouse buttons: ctrl+mbutton (alias middle) needs a modifier like any other key.
        CHECK(parseHotkey(L"ctrl+mbutton", &mods, &vk));
        CHECK(mods == MOD_CONTROL && vk == VK_MBUTTON);
        CHECK(parseHotkey(L"Ctrl + Middle", &mods, &vk));
        CHECK(mods == MOD_CONTROL && vk == VK_MBUTTON);
        CHECK(parseHotkey(L"ctrl+alt+mbutton", &mods, &vk));
        CHECK(mods == (MOD_CONTROL | MOD_ALT) && vk == VK_MBUTTON);
        CHECK(!parseHotkey(L"mbutton", &mods, &vk));
        CHECK(!parseHotkey(L"ctrl+mbuttonx", &mods, &vk));
        CHECK(!parseHotkey(L"ctrl+lbutton", &mods, &vk));
        CHECK(formatHotkey(MOD_CONTROL, VK_MBUTTON) == L"ctrl+mbutton");
        CHECK(formatHotkey(MOD_SHIFT | MOD_CONTROL, VK_MBUTTON) == L"ctrl+shift+mbutton");
        CHECK(parseHotkey(formatHotkey(MOD_CONTROL, VK_MBUTTON), &mods, &vk));
        CHECK(mods == MOD_CONTROL && vk == VK_MBUTTON);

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
        CHECK(validateSettings(L" Ctrl + Alt + Q ", L"", L"0.2", &values, &error));
        CHECK(values.hotkey == L"ctrl+alt+q");
        CHECK(values.hoverHotkey.empty());          // left blank = 悬停取词 off
        CHECK(values.temperature == 0.2);
        CHECK(error.empty());
        CHECK(validateSettings(L"ctrl+shift+f5", L"", L" 0 ", &values, &error));
        CHECK(values.hotkey == L"ctrl+shift+f5" && values.temperature == 0.0);
        CHECK(validateSettings(L"win+space", L"", L"2", &values, &error));
        CHECK(values.temperature == 2.0);

        CHECK(!validateSettings(L"ctrl+alt+q", L"", L"2.01", &values, &error));
        CHECK(!error.empty());
        CHECK(!validateSettings(L"ctrl+alt+q", L"", L"-0.1", &values, &error));
        CHECK(!validateSettings(L"ctrl+alt+q", L"", L"", &values, &error));
        CHECK(!validateSettings(L"ctrl+alt+q", L"", L"abc", &values, &error));
        CHECK(!validateSettings(L"ctrl+alt", L"", L"0.2", &values, &error));
        CHECK(error.find(L"快捷键") != std::wstring::npos);
        CHECK(!validateSettings(L"ctrl+alt+q", L"", L"0.2x", &values, &error));

        // Lifecycle mode + idle minutes validation.
        CHECK(validateSettings(L"ctrl+alt+q", L"", L"0.2", L"10", LifecycleMode::Eco, &values, &error));
        CHECK(values.lifecycle == LifecycleMode::Eco && values.idleUnloadMinutes == 10);
        CHECK(validateSettings(L"ctrl+alt+q", L"", L"0.2", L"1440", LifecycleMode::Manual, &values, &error));
        CHECK(values.lifecycle == LifecycleMode::Manual && values.idleUnloadMinutes == 1440);
        CHECK(!validateSettings(L"ctrl+alt+q", L"", L"0.2", L"0", LifecycleMode::Eco, &values, &error));
        CHECK(!validateSettings(L"ctrl+alt+q", L"", L"0.2", L"1441", LifecycleMode::Eco, &values, &error));
        CHECK(!validateSettings(L"ctrl+alt+q", L"", L"0.2", L"abc", LifecycleMode::Eco, &values, &error));
        CHECK(!validateSettings(L"ctrl+alt+q", L"", L"0.2", L"1.5", LifecycleMode::Eco, &values, &error));
    }

    // --- 悬停取词快捷键: blank disables it, otherwise a shortcut of its own ---
    {
        SettingsValues values;
        std::wstring error;
        // A valid shortcut is accepted and stored in its normalised lowercase form.
        CHECK(validateSettings(L"ctrl+alt+q", L" Ctrl + Alt + H ", L"0.2", &values, &error));
        CHECK(values.hotkey == L"ctrl+alt+q");
        CHECK(values.hoverHotkey == L"ctrl+alt+h");
        CHECK(error.empty());
        CHECK(validateSettings(L"ctrl+alt+q", L"win+shift+f11", L"0.2", &values, &error));
        CHECK(values.hoverHotkey == L"shift+win+f11");
        CHECK(validateSettings(L"ctrl+alt+q", L"alt+space", L"0.2", &values, &error));
        CHECK(values.hoverHotkey == L"alt+space");

        // Blank (or only spaces) keeps the feature off instead of failing.
        CHECK(validateSettings(L"ctrl+alt+q", L"", L"0.2", &values, &error));
        CHECK(values.hoverHotkey.empty());
        CHECK(error.empty());
        CHECK(validateSettings(L"ctrl+alt+q", L"   ", L"0.2", &values, &error));
        CHECK(values.hoverHotkey.empty());
        // Also through the lifecycle overload the settings page uses.
        CHECK(validateSettings(L"ctrl+alt+q", L"", L"0.2", L"10", LifecycleMode::Eco, &values, &error));
        CHECK(values.hoverHotkey.empty() && values.lifecycle == LifecycleMode::Eco);
        CHECK(validateSettings(L"ctrl+alt+q", L"ctrl+alt+h", L"0.2", L"10", LifecycleMode::Eco, &values, &error));
        CHECK(values.hoverHotkey == L"ctrl+alt+h");

        // A malformed value is rejected with a message naming the field.
        CHECK(!validateSettings(L"ctrl+alt+q", L"ctrl+alt", L"0.2", &values, &error));
        CHECK(error.find(L"悬停取词") != std::wstring::npos);
        CHECK(!validateSettings(L"ctrl+alt+q", L"h", L"0.2", &values, &error));
        CHECK(!validateSettings(L"ctrl+alt+q", L"meta+h", L"0.2", &values, &error));
        CHECK(!validateSettings(L"ctrl+alt+q", L"ctrl+alt+f13", L"0.2", &values, &error));
        // The rejection happens before anything is written to *out.
        values.hoverHotkey = L"untouched";
        CHECK(!validateSettings(L"ctrl+alt+q", L"?", L"0.2", &values, &error));
        CHECK(values.hoverHotkey == L"untouched");

        // 悬停取词 = 取词快捷键 is one key, not two: the unified 取词 semantics already read a
        // selection first and the word under the pointer otherwise, so the value is accepted
        // and stored in its normalised form (whatever case / spacing / modifier order).
        CHECK(validateSettings(L"ctrl+alt+q", L"ctrl+alt+q", L"0.2", &values, &error));
        CHECK(values.hoverHotkey == L"ctrl+alt+q");
        CHECK(error.empty());
        CHECK(validateSettings(L"ctrl+alt+q", L" CTRL + ALT + Q ", L"0.2", &values, &error));
        CHECK(values.hoverHotkey == L"ctrl+alt+q");
        CHECK(validateSettings(L"ctrl+alt+q", L"alt+ctrl+q", L"0.2", &values, &error));
        CHECK(values.hoverHotkey == L"ctrl+alt+q");
        CHECK(validateSettings(L"ctrl+alt+q", L"ctrl+alt+q", L"0.2", L"10", LifecycleMode::Eco,
                               &values, &error));
        CHECK(values.hoverHotkey == L"ctrl+alt+q" && values.lifecycle == LifecycleMode::Eco);
        // A blank hover field never conflicts with the main shortcut.
        CHECK(validateSettings(L"ctrl+alt+q", L"", L"0.2", &values, &error));

        // 鼠标中键: accepted in either field and stored in its canonical form.
        CHECK(validateSettings(L"ctrl+mbutton", L"", L"0.2", &values, &error));
        CHECK(values.hotkey == L"ctrl+mbutton");
        CHECK(validateSettings(L"ctrl+q", L"Ctrl + MButton", L"0.2", &values, &error));
        CHECK(values.hoverHotkey == L"ctrl+mbutton");
        CHECK(validateSettings(L"ctrl+q", L"alt+middle", L"0.2", &values, &error));
        CHECK(values.hoverHotkey == L"alt+mbutton");
        // Same combination in either spelling is the unified 取词 key (one key, not two).
        CHECK(validateSettings(L"ctrl+mbutton", L"ctrl+mbutton", L"0.2", &values, &error));
        CHECK(values.hotkey == L"ctrl+mbutton" && values.hoverHotkey == L"ctrl+mbutton");
        CHECK(error.empty());
        CHECK(validateSettings(L"ctrl+mbutton", L"Ctrl + Middle", L"0.2", &values, &error));
        CHECK(values.hoverHotkey == L"ctrl+mbutton");
    }

    // --- 迷你查词快捷键 (miniHotkey): blank disables it, otherwise a shortcut of its own ---
    {
        SettingsValues values;
        std::wstring error;
        auto validate = [&](const std::wstring& hotkey, const std::wstring& hover,
                            const std::wstring& mini) {
            return validateSettings(hotkey, hover, mini, L"0.2", L"10", LifecycleMode::Resident,
                                    &values, &error);
        };

        // The default ctrl+m is accepted and stored in its normalised lowercase form.
        CHECK(validate(L"ctrl+alt+q", L"", L" Ctrl + M "));
        CHECK(values.miniHotkey == L"ctrl+m");
        CHECK(values.hotkey == L"ctrl+alt+q" && values.hoverHotkey.empty());
        CHECK(error.empty());
        CHECK(validate(L"ctrl+alt+q", L"", L"ctrl+shift+m"));
        CHECK(values.miniHotkey == L"ctrl+shift+m");
        CHECK(validate(L"ctrl+alt+q", L"", L"win+alt+f9"));
        CHECK(values.miniHotkey == L"alt+win+f9");
        // 鼠标中键 is accepted here too, like in the other two fields.
        CHECK(validate(L"ctrl+alt+q", L"", L"Ctrl + Middle"));
        CHECK(values.miniHotkey == L"ctrl+mbutton");

        // Blank (or only spaces) turns the shortcut off instead of failing.
        CHECK(validate(L"ctrl+alt+q", L"", L""));
        CHECK(values.miniHotkey.empty());
        CHECK(error.empty());
        CHECK(validate(L"ctrl+alt+q", L"", L"   "));
        CHECK(values.miniHotkey.empty());
        // The two shorter overloads keep working and report the mini shortcut as off.
        CHECK(validateSettings(L"ctrl+alt+q", L"", L"0.2", &values, &error));
        CHECK(values.miniHotkey.empty());
        CHECK(validateSettings(L"ctrl+alt+q", L"", L"0.2", L"10", LifecycleMode::Eco, &values, &error));
        CHECK(values.miniHotkey.empty() && values.lifecycle == LifecycleMode::Eco);

        // A malformed value is rejected with a message naming the field.
        CHECK(!validate(L"ctrl+alt+q", L"", L"ctrl+alt"));
        CHECK(error.find(L"迷你查词") != std::wstring::npos);
        CHECK(!validate(L"ctrl+alt+q", L"", L"m"));
        CHECK(!validate(L"ctrl+alt+q", L"", L"meta+m"));
        CHECK(!validate(L"ctrl+alt+q", L"", L"ctrl+mbuttonx"));
        // A rejected value writes nothing to *out.
        values.miniHotkey = L"untouched";
        CHECK(!validate(L"ctrl+alt+q", L"", L"?"));
        CHECK(values.miniHotkey == L"untouched");

        // The 迷你查词 shortcut must differ from both other shortcuts, whatever the spelling.
        CHECK(!validate(L"ctrl+m", L"", L"ctrl+m"));
        CHECK(error.find(L"取词快捷键") != std::wstring::npos);
        CHECK(error.find(L"重复") != std::wstring::npos);
        CHECK(!validate(L"ctrl+m", L"", L" CTRL + M "));
        CHECK(!validate(L"ctrl+m", L"", L"m+ctrl"));
        CHECK(!validate(L"ctrl+mbutton", L"", L"Ctrl + Middle"));
        CHECK(error.find(L"重复") != std::wstring::npos);
        // A hover shortcut that repeats the main one is fine, but mini may not repeat it either.
        CHECK(!validate(L"ctrl+alt+q", L"ctrl+alt+q", L"ctrl+alt+q"));
        CHECK(error.find(L"重复") != std::wstring::npos);
        CHECK(!validate(L"ctrl+alt+q", L"ctrl+alt+h", L"ctrl+alt+h"));
        CHECK(error.find(L"悬停取词") != std::wstring::npos);
        CHECK(error.find(L"重复") != std::wstring::npos);
        // Three different shortcuts (or only the ones the user asked for) are accepted.
        CHECK(validate(L"ctrl+alt+q", L"ctrl+alt+h", L"ctrl+m"));
        CHECK(values.miniHotkey == L"ctrl+m" && values.hoverHotkey == L"ctrl+alt+h");
        CHECK(validate(L"ctrl+mbutton", L"ctrl+mbutton", L"ctrl+m"));
        CHECK(values.hotkey == L"ctrl+mbutton" && values.hoverHotkey == L"ctrl+mbutton" &&
              values.miniHotkey == L"ctrl+m");
        // The other fields are still validated after the shortcuts.
        CHECK(validate(L"ctrl+alt+q", L"", L"ctrl+m"));
        CHECK(!validateSettings(L"ctrl+alt+q", L"", L"ctrl+m", L"2.5", L"10",
                                LifecycleMode::Resident, &values, &error));
        CHECK(!validateSettings(L"ctrl+alt+q", L"", L"ctrl+m", L"0.2", L"0",
                                LifecycleMode::Resident, &values, &error));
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
            "\"vendor\":\"E:/vendor\",\"model\":\"E:/m.gguf\",\"prompts\":\"E:/prompts\","
            "\"lifecycle\":\"eco\",\"idle_unload_minutes\":15}",
            defaults);
        CHECK(parsed.hotkey == L"ctrl+shift+f5");
        CHECK(parsed.temperature == 0.35);
        CHECK(parsed.runtime.engine == L"E:/llama-server.exe");
        CHECK(parsed.runtime.vendor == L"E:/vendor");
        CHECK(parsed.runtime.model == L"E:/m.gguf");
        CHECK(parsed.promptsDir == L"E:/prompts");
        CHECK(parsed.lifecycle == LifecycleMode::Eco && parsed.idleUnloadMinutes == 15);

        // Malformed / out-of-range / empty values keep the defaults.
        Config bad = parseConfigJson("{not json", defaults);
        CHECK(bad.hotkey == defaults.hotkey && bad.temperature == defaults.temperature);
        Config ranged = parseConfigJson(
            "{\"hotkey\":\"\",\"temperature\":3.0,\"engine\":\"\",\"prompts\":\"\"}", defaults);
        CHECK(ranged.hotkey == defaults.hotkey && ranged.temperature == defaults.temperature);
        CHECK(ranged.runtime.engine == defaults.runtime.engine && ranged.promptsDir == defaults.promptsDir);
        Config negative = parseConfigJson("{\"temperature\":-0.5}", defaults);
        CHECK(negative.temperature == defaults.temperature);
        Config badMode = parseConfigJson(
            "{\"lifecycle\":\"turbo\",\"idle_unload_minutes\":0}", defaults);
        CHECK(badMode.lifecycle == defaults.lifecycle &&
              badMode.idleUnloadMinutes == defaults.idleUnloadMinutes);
        Config badMode2 = parseConfigJson(
            "{\"lifecycle\":\"manual\",\"idle_unload_minutes\":1441}", defaults);
        CHECK(badMode2.lifecycle == LifecycleMode::Manual &&
              badMode2.idleUnloadMinutes == defaults.idleUnloadMinutes);
        CHECK(std::wstring(lifecycleModeKey(LifecycleMode::Eco)) == L"eco");
        CHECK(lifecycleModeLabel(LifecycleMode::Resident) == L"始终就绪");
        CHECK(lifecycleModeLabel(LifecycleMode::Eco) == L"空闲时释放显存");
        CHECK(lifecycleModeLabel(LifecycleMode::Manual) == L"手动加载");
        LifecycleMode parsedMode{};
        CHECK(parseLifecycleMode(L" Resident ", &parsedMode) && parsedMode == LifecycleMode::Resident);
        CHECK(!parseLifecycleMode(L"nope", &parsedMode));
        CHECK(parseConfigJson("[1,2]", defaults).hotkey == defaults.hotkey);

        const std::string text = serializeConfig(parsed);
        CHECK(text.find("\"hotkey\": \"ctrl+shift+f5\"") != std::string::npos);
        CHECK(text.find("\"temperature\": 0.35") != std::string::npos);
        CHECK(text.find("\"lifecycle\": \"eco\"") != std::string::npos);
        CHECK(text.find("\"idle_unload_minutes\": 15") != std::string::npos);
        Config roundTrip = parseConfigJson(text, defaults);
        CHECK(roundTrip.runtime.model == L"E:/m.gguf" &&
              roundTrip.lifecycle == LifecycleMode::Eco && roundTrip.idleUnloadMinutes == 15);
    }

    // --- floating window geometry (popupWidth / popupHeight) in config.json ---
    {
        Config defaults;
        // The default size the result window is designed for, and the minimum that still fits
        // the title row, the mode row and the footer.
        int defaultW = kPopupWidthDefault, defaultH = kPopupHeightDefault;
        int minW = kPopupWidthMin, minH = kPopupHeightMin;
        CHECK(defaults.popupWidth == 420 && defaults.popupHeight == 336);
        CHECK(defaultW == 420 && defaultH == 336);
        CHECK(minW == 340 && minH == 252);

        // A config from an older build has neither key: the defaults apply.
        const Config legacy = parseConfigJson("{\"hotkey\":\"ctrl+alt+q\"}", defaults);
        CHECK(legacy.popupWidth == 420 && legacy.popupHeight == 336);

        // A stored size is read back and written out again.
        const Config sized = parseConfigJson("{\"popupWidth\":620,\"popupHeight\":480}", defaults);
        CHECK(sized.popupWidth == 620 && sized.popupHeight == 480);
        const std::string text = serializeConfig(sized);
        CHECK(text.find("\"popupWidth\": 620") != std::string::npos);
        CHECK(text.find("\"popupHeight\": 480") != std::string::npos);
        const Config back = parseConfigJson(text, defaults);
        CHECK(back.popupWidth == 620 && back.popupHeight == 480);

        // Out of range, fractional and wrong-typed values keep the default: a hand-edited file
        // can never squeeze the window below the rows it has to draw.
        CHECK(parseConfigJson("{\"popupWidth\":100}", defaults).popupWidth == 420);
        CHECK(parseConfigJson("{\"popupWidth\":0}", defaults).popupWidth == 420);
        CHECK(parseConfigJson("{\"popupWidth\":-500}", defaults).popupWidth == 420);
        CHECK(parseConfigJson("{\"popupWidth\":99999}", defaults).popupWidth == 420);
        CHECK(parseConfigJson("{\"popupWidth\":620.5}", defaults).popupWidth == 420);
        CHECK(parseConfigJson("{\"popupWidth\":\"620\"}", defaults).popupWidth == 420);
        CHECK(parseConfigJson("{\"popupHeight\":50}", defaults).popupHeight == 336);
        CHECK(parseConfigJson("{\"popupHeight\":99999}", defaults).popupHeight == 336);
        // Exactly the bounds is accepted.
        CHECK(parseConfigJson("{\"popupWidth\":340,\"popupHeight\":252}", defaults).popupWidth == 340);
        CHECK(parseConfigJson("{\"popupWidth\":340,\"popupHeight\":252}", defaults).popupHeight == 252);

        // The popup writes only its own two numbers: everything else in the file survives.
        wchar_t oldAppData[2048]{};
        const DWORD oldLen = GetEnvironmentVariableW(L"APPDATA", oldAppData, 2048);
        wchar_t tempRoot[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempRoot);
        const std::filesystem::path tempDir =
            std::filesystem::path(tempRoot) / (L"ReadingAssistantPopupSizeTest-" + std::to_wstring(GetCurrentProcessId()));
        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
        std::filesystem::create_directories(tempDir, ec);
        SetEnvironmentVariableW(L"APPDATA", tempDir.c_str());

        // No file yet: the defaults come back and nothing is created by reading.
        int width = 0, height = 0;
        loadPopupSize(&width, &height);
        CHECK(width == 420 && height == 336);
        CHECK(!std::filesystem::exists(configPath()));
        // Writing creates the file with the whole config, the two numbers included.
        CHECK(savePopupSize(640, 460));
        CHECK(std::filesystem::exists(configPath()));
        loadPopupSize(&width, &height);
        CHECK(width == 640 && height == 460);
        {
            std::ifstream in(std::filesystem::path(configPath()), std::ios::binary);
            const std::string written((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            CHECK(written.find("\"popupWidth\": 640") != std::string::npos);
            CHECK(written.find("\"popupHeight\": 460") != std::string::npos);
            CHECK(written.find("\"hotkey\": \"ctrl+alt+q\"") != std::string::npos);
        }
        // A file with the user's own values: a resize keeps them, only the size changes.
        {
            std::ofstream out(std::filesystem::path(configPath()), std::ios::binary | std::ios::trunc);
            out << "{\"hotkey\":\"ctrl+q\",\"temperature\":0.3,\"engine\":\"C:/x/llama-server.exe\","
                   "\"lifecycle\":\"eco\",\"idle_unload_minutes\":5,\"popupWidth\":700,\"popupHeight\":500}";
        }
        loadPopupSize(&width, &height);
        CHECK(width == 700 && height == 500);
        CHECK(savePopupSize(520, 380));
        const Config afterResize = loadConfig();
        CHECK(afterResize.popupWidth == 520 && afterResize.popupHeight == 380);
        CHECK(afterResize.hotkey == L"ctrl+q" && afterResize.temperature == 0.3);
        CHECK(afterResize.lifecycle == LifecycleMode::Eco && afterResize.idleUnloadMinutes == 5);
        // A size below the minimum is refused rather than stored.
        CHECK(savePopupSize(100, 100));
        loadPopupSize(&width, &height);
        CHECK(width == 520 && height == 380);
        // The settings window and the tray menu save a Config they read at startup: the size
        // it had then must not put a resize done since back to the old value.
        {
            Config stale;                       // what the app loaded before the drag
            stale.hotkey = L"ctrl+q";
            stale.temperature = 0.3;
            CHECK(stale.popupWidth == 420 && stale.popupHeight == 336);
            Config next = stale;
            adoptPopupSize(&next);              // the file owns the two popup keys
            CHECK(next.popupWidth == 520 && next.popupHeight == 380);
            next.lifecycle = LifecycleMode::Eco;
            CHECK(saveConfig(next));
            const Config after = loadConfig();
            CHECK(after.popupWidth == 520 && after.popupHeight == 380);
            CHECK(after.lifecycle == LifecycleMode::Eco && after.temperature == 0.3);
            CHECK(after.hotkey == L"ctrl+q");
        }
        // A file written by an older build (no popup keys) keeps the defaults.
        {
            std::ofstream out(std::filesystem::path(configPath()), std::ios::binary | std::ios::trunc);
            out << "{\"hotkey\":\"ctrl+q\",\"temperature\":0.3}";
        }
        loadPopupSize(&width, &height);
        CHECK(width == 420 && height == 336);
        // A settings save on top of that old file keeps the defaults too, not stale numbers.
        {
            Config stale;
            stale.popupWidth = 900;
            stale.popupHeight = 700;
            adoptPopupSize(&stale);
            CHECK(stale.popupWidth == 420 && stale.popupHeight == 336);
        }

        if (oldLen) {
            std::wstring old(oldAppData, oldLen);
            SetEnvironmentVariableW(L"APPDATA", old.c_str());
        } else {
            SetEnvironmentVariableW(L"APPDATA", nullptr);
        }
        std::filesystem::remove_all(tempDir, ec);
    }

    // --- 迷你查词 size keys (miniWidth / miniHeight) never overwrite the popup pair ---
    {
        wchar_t oldAppData[2048]{};
        const DWORD oldLen = GetEnvironmentVariableW(L"APPDATA", oldAppData, 2048);
        wchar_t tempRoot[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempRoot);
        const std::filesystem::path tempDir =
            std::filesystem::path(tempRoot) / (L"ReadingAssistantMiniSizeTest-" + std::to_wstring(GetCurrentProcessId()));
        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
        std::filesystem::create_directories(tempDir, ec);
        SetEnvironmentVariableW(L"APPDATA", tempDir.c_str());

        // No file yet: the mini defaults come back and reading creates nothing.
        int width = 0, height = 0;
        loadMiniSize(&width, &height);
        CHECK(width == kMiniWidthDefault && height == kMiniHeightDefault);
        CHECK(!std::filesystem::exists(configPath()));
        // Writing creates the file with both pairs: the popup keeps its own numbers.
        CHECK(savePopupSize(640, 460));
        CHECK(saveMiniSize(560, 520));
        loadPopupSize(&width, &height);
        CHECK(width == 640 && height == 460);              // untouched by the mini write
        loadMiniSize(&width, &height);
        CHECK(width == 560 && height == 520);
        {
            std::ifstream in(std::filesystem::path(configPath()), std::ios::binary);
            const std::string written((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            CHECK(written.find("\"miniWidth\": 560") != std::string::npos);
            CHECK(written.find("\"miniHeight\": 520") != std::string::npos);
            CHECK(written.find("\"popupWidth\": 640") != std::string::npos);
            CHECK(written.find("\"popupHeight\": 460") != std::string::npos);
        }
        // …and the other way round: a popup resize leaves the mini size alone.
        CHECK(savePopupSize(700, 500));
        loadMiniSize(&width, &height);
        CHECK(width == 560 && height == 520);
        loadPopupSize(&width, &height);
        CHECK(width == 700 && height == 500);
        // A size below the mini minimum is refused rather than stored (and never falls back to
        // the popup's keys).
        CHECK(saveMiniSize(100, 100));
        loadMiniSize(&width, &height);
        CHECK(width == 560 && height == 520);
        CHECK(saveMiniSize(339, 379));
        loadMiniSize(&width, &height);
        CHECK(width == 560 && height == 520);
        // A settings save adopts both pairs, so the sizes a drag already changed survive it.
        {
            Config stale;                                   // what the app read at startup
            stale.miniWidth = kMiniWidthDefault;
            stale.miniHeight = kMiniHeightDefault;
            stale.popupWidth = kPopupWidthDefault;
            stale.popupHeight = kPopupHeightDefault;
            Config next = stale;
            adoptPopupSize(&next);
            CHECK(next.miniWidth == 560 && next.miniHeight == 520);
            CHECK(next.popupWidth == 700 && next.popupHeight == 500);
            next.temperature = 0.4;
            CHECK(saveConfig(next));
            const Config after = loadConfig();
            CHECK(after.miniWidth == 560 && after.miniHeight == 520);
            CHECK(after.popupWidth == 700 && after.popupHeight == 500);
            CHECK(after.temperature == 0.4);
        }
        // A file written by an older build (no size keys at all) keeps both defaults.
        {
            std::ofstream out(std::filesystem::path(configPath()), std::ios::binary | std::ios::trunc);
            out << "{\"hotkey\":\"ctrl+q\"}";
        }
        loadMiniSize(&width, &height);
        CHECK(width == kMiniWidthDefault && height == kMiniHeightDefault);
        loadPopupSize(&width, &height);
        CHECK(width == kPopupWidthDefault && height == kPopupHeightDefault);
        {
            Config stale;
            stale.miniWidth = 900;
            stale.miniHeight = 700;
            adoptPopupSize(&stale);
            CHECK(stale.miniWidth == kMiniWidthDefault && stale.miniHeight == kMiniHeightDefault);
        }
        // An invalid mini size in the file is ignored, not written back over the popup pair.
        {
            std::ofstream out(std::filesystem::path(configPath()), std::ios::binary | std::ios::trunc);
            out << "{\"popupWidth\":600,\"popupHeight\":440,\"miniWidth\":10,\"miniHeight\":99999}";
        }
        loadMiniSize(&width, &height);
        CHECK(width == kMiniWidthDefault && height == kMiniHeightDefault);
        loadPopupSize(&width, &height);
        CHECK(width == 600 && height == 440);

        if (oldLen) {
            std::wstring old(oldAppData, oldLen);
            SetEnvironmentVariableW(L"APPDATA", old.c_str());
        } else {
            SetEnvironmentVariableW(L"APPDATA", nullptr);
        }
        std::filesystem::remove_all(tempDir, ec);
    }

    // --- 朗读: readAloud (click / auto) + voice in config.json ---
    {
        Config defaults;
        // 点击朗读 is the default: a fresh install never starts talking on its own.
        CHECK(defaults.readAloud == ReadAloud::Click);
        CHECK(defaults.voice.empty());
        CHECK(std::string(readAloudKeyUtf8(ReadAloud::Click)) == "click");
        CHECK(std::string(readAloudKeyUtf8(ReadAloud::Auto)) == "auto");
        CHECK(readAloudLabel(ReadAloud::Click) == L"点击朗读");
        CHECK(readAloudLabel(ReadAloud::Auto) == L"一查词就朗读");
        ReadAloud mode{};
        CHECK(parseReadAloud(L"auto", &mode) && mode == ReadAloud::Auto);
        CHECK(parseReadAloud(L" Auto ", &mode) && mode == ReadAloud::Auto);
        CHECK(parseReadAloud(L"click", &mode) && mode == ReadAloud::Click);
        CHECK(!parseReadAloud(L"shout", &mode));            // unknown value: nothing changes

        // A config from an older build has neither key: 点击朗读 + the default voice.
        const Config legacy = parseConfigJson("{\"hotkey\":\"ctrl+alt+q\"}", defaults);
        CHECK(legacy.readAloud == ReadAloud::Click);
        CHECK(legacy.voice.empty());
        // Stored values are read back, written out and read back again.
        const Config autoRead =
            parseConfigJson("{\"readAloud\":\"auto\",\"voice\":\"Microsoft David Desktop\"}", defaults);
        CHECK(autoRead.readAloud == ReadAloud::Auto);
        CHECK(autoRead.voice == L"Microsoft David Desktop");
        const std::string text = serializeConfig(autoRead);
        CHECK(text.find("\"readAloud\": \"auto\"") != std::string::npos);
        CHECK(text.find("\"voice\": \"Microsoft David Desktop\"") != std::string::npos);
        const Config back = parseConfigJson(text, defaults);
        CHECK(back.readAloud == ReadAloud::Auto);
        CHECK(back.voice == L"Microsoft David Desktop");
        // Wrong types and unknown values keep the defaults instead of breaking the popup.
        CHECK(parseConfigJson("{\"readAloud\":\"shout\"}", defaults).readAloud == ReadAloud::Click);
        CHECK(parseConfigJson("{\"readAloud\":5}", defaults).readAloud == ReadAloud::Click);
        CHECK(parseConfigJson("{\"voice\":7}", defaults).voice.empty());
        CHECK(serializeConfig(defaults).find("\"readAloud\": \"click\"") != std::string::npos);

        // 自动朗读口音: "us" by default; "uk"/"en-GB" select British; junk keeps the default.
        CHECK(defaults.accent == L"us");
        CHECK(legacy.accent == L"us");
        CHECK(parseConfigJson("{\"accent\":\"uk\"}", defaults).accent == L"uk");
        CHECK(parseConfigJson("{\"accent\":\"en-GB\"}", defaults).accent == L"uk");
        CHECK(parseConfigJson("{\"accent\":\"en-US\"}", defaults).accent == L"us");
        CHECK(parseConfigJson("{\"accent\":\"klingon\"}", defaults).accent == L"us");
        CHECK(parseConfigJson("{\"accent\":7}", defaults).accent == L"us");
        CHECK(serializeConfig(parseConfigJson("{\"accent\":\"uk\"}", defaults))
                  .find("\"accent\": \"uk\"") != std::string::npos);
        CHECK(parseConfigJson(serializeConfig(autoRead), defaults).accent == L"us");
    }

    // --- 悬停取词: hoverHotkey in config.json ---
    {
        const Config defaults;
        CHECK(defaults.hoverHotkey.empty());               // 默认共用主快捷键，不额外占热键
        CHECK(defaults.hotkey == L"ctrl+alt+q");
        CHECK(serializeConfig(defaults).find("\"hoverHotkey\": \"\"") != std::string::npos);

        // A config written by an older build has no hoverHotkey key: the default applies.
        const Config legacy = parseConfigJson("{\"hotkey\":\"ctrl+alt+q\"}", defaults);
        CHECK(legacy.hoverHotkey.empty());
        CHECK(parseConfigJson("{}", defaults).hoverHotkey.empty());
        CHECK(parseConfigJson("{broken", defaults).hoverHotkey.empty());

        // A valid shortcut is adopted (normalised) and round-trips through the file.
        const Config custom = parseConfigJson("{\"hoverHotkey\":\"ctrl+shift+h\"}", defaults);
        CHECK(custom.hoverHotkey == L"ctrl+shift+h");
        const std::string text = serializeConfig(custom);
        CHECK(text.find("\"hoverHotkey\": \"ctrl+shift+h\"") != std::string::npos);
        CHECK(parseConfigJson(text, defaults).hoverHotkey == L"ctrl+shift+h");
        CHECK(parseConfigJson("{\"hoverHotkey\":\"Ctrl + Alt + H\"}", defaults).hoverHotkey == L"ctrl+alt+h");
        CHECK(parseConfigJson("{\"hoverHotkey\":\"alt+ctrl+h\"}", defaults).hoverHotkey == L"ctrl+alt+h");

        // An empty string is the user switching 悬停取词 off: it is kept, not replaced by the default.
        const Config off = parseConfigJson("{\"hoverHotkey\":\"\"}", defaults);
        CHECK(off.hoverHotkey.empty());
        const std::string offText = serializeConfig(off);
        CHECK(offText.find("\"hoverHotkey\": \"\"") != std::string::npos);
        CHECK(parseConfigJson(offText, defaults).hoverHotkey.empty());
        CHECK(parseConfigJson("{\"hoverHotkey\":\"   \"}", defaults).hoverHotkey.empty());

        // Missing, wrong-typed and unparsable values fall back to the default instead of
        // leaving the app with a shortcut it could never register.
        CHECK(parseConfigJson("{\"hoverHotkey\":\"ctrl+alt\"}", defaults).hoverHotkey.empty());
        CHECK(parseConfigJson("{\"hoverHotkey\":\"meta+h\"}", defaults).hoverHotkey.empty());
        CHECK(parseConfigJson("{\"hoverHotkey\":\"h\"}", defaults).hoverHotkey.empty());
        CHECK(parseConfigJson("{\"hoverHotkey\":5}", defaults).hoverHotkey.empty());
        CHECK(parseConfigJson("{\"hoverHotkey\":null}", defaults).hoverHotkey.empty());

        // The two keys are independent: writing one never drops the other.
        const Config both = parseConfigJson("{\"hotkey\":\"ctrl+q\",\"hoverHotkey\":\"\"}", defaults);
        CHECK(both.hotkey == L"ctrl+q" && both.hoverHotkey.empty());
        const std::string bothText = serializeConfig(both);
        CHECK(bothText.find("\"hotkey\": \"ctrl+q\"") != std::string::npos);
        const Config backBoth = parseConfigJson(bothText, defaults);
        CHECK(backBoth.hotkey == L"ctrl+q" && backBoth.hoverHotkey.empty());

        // 鼠标中键快捷键 round-trips through config.json (main and hover).
        const Config mouse = parseConfigJson(
            "{\"hotkey\":\"ctrl+mbutton\",\"hoverHotkey\":\"ctrl+alt+middle\"}", defaults);
        CHECK(mouse.hotkey == L"ctrl+mbutton");
        CHECK(mouse.hoverHotkey == L"ctrl+alt+mbutton");
        UINT mouseMods = 0, mouseVk = 0;
        CHECK(parseHotkey(mouse.hotkey, &mouseMods, &mouseVk));
        CHECK(mouseMods == MOD_CONTROL && mouseVk == VK_MBUTTON);
        const std::string mouseText = serializeConfig(mouse);
        CHECK(mouseText.find("\"hotkey\": \"ctrl+mbutton\"") != std::string::npos);
        CHECK(mouseText.find("\"hoverHotkey\": \"ctrl+alt+mbutton\"") != std::string::npos);
        const Config mouseBack = parseConfigJson(mouseText, defaults);
        CHECK(mouseBack.hotkey == L"ctrl+mbutton" && mouseBack.hoverHotkey == L"ctrl+alt+mbutton");
    }

    // --- 迷你查词: miniHotkey + miniWidth / miniHeight in config.json ---
    {
        const Config defaults;
        // Defaults: ctrl+m opens the mini lookup box, 470x460 is the size it is designed for.
        CHECK(defaults.miniHotkey == L"ctrl+m");
        CHECK(defaults.miniWidth == 470 && defaults.miniHeight == 460);
        const std::string defaultText = serializeConfig(defaults);
        CHECK(defaultText.find("\"miniHotkey\": \"ctrl+m\"") != std::string::npos);
        CHECK(defaultText.find("\"miniWidth\": 470") != std::string::npos);
        CHECK(defaultText.find("\"miniHeight\": 460") != std::string::npos);

        // A config written by an older build has none of the three keys: the defaults apply.
        const Config legacy = parseConfigJson("{\"hotkey\":\"ctrl+alt+q\"}", defaults);
        CHECK(legacy.miniHotkey == L"ctrl+m");
        CHECK(legacy.miniWidth == 470 && legacy.miniHeight == 460);
        CHECK(parseConfigJson("{}", defaults).miniHotkey == L"ctrl+m");
        CHECK(parseConfigJson("{broken", defaults).miniHotkey == L"ctrl+m");

        // A stored shortcut is adopted normalised and round-trips through the file.
        CHECK(parseConfigJson("{\"miniHotkey\":\"ctrl+shift+m\"}", defaults).miniHotkey ==
              L"ctrl+shift+m");
        CHECK(parseConfigJson("{\"miniHotkey\":\" Ctrl + M \"}", defaults).miniHotkey == L"ctrl+m");
        CHECK(parseConfigJson("{\"miniHotkey\":\"m+ctrl\"}", defaults).miniHotkey == L"ctrl+m");
        CHECK(parseConfigJson("{\"miniHotkey\":\"Ctrl + Middle\"}", defaults).miniHotkey ==
              L"ctrl+mbutton");
        // An empty value is the user switching the shortcut off: it is kept, not replaced.
        CHECK(parseConfigJson("{\"miniHotkey\":\"\"}", defaults).miniHotkey.empty());
        CHECK(parseConfigJson("{\"miniHotkey\":\"   \"}", defaults).miniHotkey.empty());
        // Missing, wrong-typed and unparsable values keep the default instead of leaving the
        // app with a shortcut it could never register.
        CHECK(parseConfigJson("{\"miniHotkey\":\"ctrl+alt\"}", defaults).miniHotkey == L"ctrl+m");
        CHECK(parseConfigJson("{\"miniHotkey\":\"meta+m\"}", defaults).miniHotkey == L"ctrl+m");
        CHECK(parseConfigJson("{\"miniHotkey\":\"m\"}", defaults).miniHotkey == L"ctrl+m");
        CHECK(parseConfigJson("{\"miniHotkey\":7}", defaults).miniHotkey == L"ctrl+m");
        CHECK(parseConfigJson("{\"miniHotkey\":null}", defaults).miniHotkey == L"ctrl+m");

        // The three shortcut keys are independent: writing one never drops the others.
        const Config all = parseConfigJson(
            "{\"hotkey\":\"ctrl+mbutton\",\"hoverHotkey\":\"ctrl+mbutton\",\"miniHotkey\":\"\"}",
            defaults);
        CHECK(all.hotkey == L"ctrl+mbutton" && all.hoverHotkey == L"ctrl+mbutton" &&
              all.miniHotkey.empty());
        const std::string allText = serializeConfig(all);
        const Config allBack = parseConfigJson(allText, defaults);
        CHECK(allBack.hotkey == L"ctrl+mbutton" && allBack.hoverHotkey == L"ctrl+mbutton" &&
              allBack.miniHotkey.empty());
        // Round trip of a custom shortcut.
        const Config custom = parseConfigJson("{\"miniHotkey\":\"ctrl+shift+m\"}", defaults);
        CHECK(parseConfigJson(serializeConfig(custom), defaults).miniHotkey == L"ctrl+shift+m");

        // The remembered mini window size is read back and written out again.
        const Config sized = parseConfigJson("{\"miniWidth\":620,\"miniHeight\":520}", defaults);
        CHECK(sized.miniWidth == 620 && sized.miniHeight == 520);
        const std::string sizeText = serializeConfig(sized);
        CHECK(sizeText.find("\"miniWidth\": 620") != std::string::npos);
        CHECK(sizeText.find("\"miniHeight\": 520") != std::string::npos);
        const Config sizeBack = parseConfigJson(sizeText, defaults);
        CHECK(sizeBack.miniWidth == 620 && sizeBack.miniHeight == 520);
        // Exactly the bounds is accepted; anything outside, fractional or wrong-typed keeps the
        // default, so a hand-edited file can never squeeze the mini window below its rows.
        // 340 = the floating window's minimum width (five mode chips + footer still fit) and
        // 380 = the head (title row, input row, 原句 toggle) plus a word result's fixed rows.
        CHECK(kMiniWidthMin == 340 && kMiniHeightMin == 380);
        CHECK(parseConfigJson("{\"miniWidth\":340,\"miniHeight\":380}", defaults).miniWidth == 340);
        CHECK(parseConfigJson("{\"miniWidth\":340,\"miniHeight\":380}", defaults).miniHeight == 380);
        CHECK(parseConfigJson("{\"miniWidth\":339}", defaults).miniWidth == 470);
        CHECK(parseConfigJson("{\"miniHeight\":379}", defaults).miniHeight == 460);
        CHECK(parseConfigJson("{\"miniWidth\":4000,\"miniHeight\":3000}", defaults).miniWidth == 4000);
        CHECK(parseConfigJson("{\"miniWidth\":4000,\"miniHeight\":3000}", defaults).miniHeight == 3000);
        CHECK(parseConfigJson("{\"miniWidth\":100}", defaults).miniWidth == 470);
        CHECK(parseConfigJson("{\"miniWidth\":0}", defaults).miniWidth == 470);
        CHECK(parseConfigJson("{\"miniWidth\":-300}", defaults).miniWidth == 470);
        CHECK(parseConfigJson("{\"miniWidth\":99999}", defaults).miniWidth == 470);
        CHECK(parseConfigJson("{\"miniWidth\":620.5}", defaults).miniWidth == 470);
        CHECK(parseConfigJson("{\"miniWidth\":\"620\"}", defaults).miniWidth == 470);
        CHECK(parseConfigJson("{\"miniHeight\":50}", defaults).miniHeight == 460);
        CHECK(parseConfigJson("{\"miniHeight\":99999}", defaults).miniHeight == 460);
        // The popup size keys are untouched by the mini ones.
        CHECK(parseConfigJson("{\"miniWidth\":620}", defaults).popupWidth == 420);
        CHECK(parseConfigJson("{\"popupWidth\":620}", defaults).miniWidth == 470);
    }

    // --- result-cache capacity in config.json (defaults 5000 entries / 50 MB) ---
    {
        const Config defaults;
        CHECK(defaults.cacheMaxEntries == 5000);
        CHECK(defaults.cacheMaxBytes == 50u * 1024u * 1024u);
        const Config legacy = parseConfigJson("{\"hotkey\":\"ctrl+q\"}", defaults);
        CHECK(legacy.cacheMaxEntries == 5000 && legacy.cacheMaxBytes == 50u * 1024u * 1024u);
        const Config custom = parseConfigJson(
            "{\"cacheMaxEntries\":1200,\"cacheMaxBytes\":1048576}", defaults);
        CHECK(custom.cacheMaxEntries == 1200 && custom.cacheMaxBytes == 1048576u);
        const std::string text = serializeConfig(custom);
        CHECK(text.find("\"cacheMaxEntries\": 1200") != std::string::npos);
        CHECK(text.find("\"cacheMaxBytes\": 1048576") != std::string::npos);
        const Config back = parseConfigJson(text, defaults);
        CHECK(back.cacheMaxEntries == 1200 && back.cacheMaxBytes == 1048576u);
        // Out-of-range, fractional or wrong-type values fall back to the defaults.
        CHECK(parseConfigJson("{\"cacheMaxEntries\":0}", defaults).cacheMaxEntries == 5000);
        CHECK(parseConfigJson("{\"cacheMaxEntries\":-5}", defaults).cacheMaxEntries == 5000);
        CHECK(parseConfigJson("{\"cacheMaxEntries\":12.5}", defaults).cacheMaxEntries == 5000);
        CHECK(parseConfigJson("{\"cacheMaxEntries\":\"bad\"}", defaults).cacheMaxEntries == 5000);
        CHECK(parseConfigJson("{\"cacheMaxBytes\":10}", defaults).cacheMaxBytes == 50u * 1024u * 1024u);
        CHECK(parseConfigJson("{\"cacheMaxBytes\":999999999999}", defaults).cacheMaxBytes ==
              50u * 1024u * 1024u);
        CHECK(parseConfigJson("{\"cacheMaxBytes\":1024.5}", defaults).cacheMaxBytes == 50u * 1024u * 1024u);
        CHECK(serializeConfig(defaults).find("\"cacheMaxEntries\": 5000") != std::string::npos);
        CHECK(serializeConfig(defaults).find("\"cacheMaxBytes\": 52428800") != std::string::npos);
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
        saved.lifecycle = LifecycleMode::Manual;
        saved.idleUnloadMinutes = 25;
        CHECK(saveConfig(saved));
        CHECK(std::filesystem::exists(configPath()));

        Config loaded = loadConfig();
        CHECK(loaded.hotkey == L"ctrl+alt+d");
        CHECK(loaded.temperature == 0.4);
        CHECK(loaded.runtime.engine == L"C:/x/llama-server.exe");
        CHECK(loaded.runtime.model == L"C:/x/model.gguf");
        CHECK(loaded.promptsDir == L"C:/x/prompts");
        // A file written by an older build (its own hotkey and an old lifecycle key) is
        // read back as it is: the new default Ctrl+Alt+Q never overwrites a stored choice.
        {
            std::ofstream out(std::filesystem::path(configPath()), std::ios::binary | std::ios::trunc);
            out << "{\"hotkey\":\"ctrl+q\",\"temperature\":0.3,\"engine\":\"C:/x/llama-server.exe\","
                   "\"vendor\":\"C:/x/vendor\",\"model\":\"C:/x/model.gguf\",\"prompts\":\"C:/x/prompts\","
                   "\"lifecycle\":\"eco\",\"idle_unload_minutes\":5}";
        }
        const Config legacy = loadConfig();
        CHECK(legacy.hotkey == L"ctrl+q");
        CHECK(legacy.temperature == 0.3);
        CHECK(legacy.lifecycle == LifecycleMode::Eco && legacy.idleUnloadMinutes == 5);
        // No hoverHotkey key in that file: the default (shared main hotkey) is written back.
        CHECK(legacy.hoverHotkey.empty());
        UINT legacyMods = 0, legacyVk = 0;
        CHECK(parseHotkey(legacy.hotkey, &legacyMods, &legacyVk));
        CHECK(legacyMods == MOD_CONTROL && legacyVk == 'Q');
        // The rewritten file keeps the user's hotkey too.
        {
            std::ifstream in(std::filesystem::path(configPath()), std::ios::binary);
            const std::string rewritten((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            CHECK(rewritten.find("\"hotkey\": \"ctrl+q\"") != std::string::npos);
            CHECK(rewritten.find("\"lifecycle\": \"eco\"") != std::string::npos);
            CHECK(rewritten.find("\"hoverHotkey\": \"\"") != std::string::npos);
        }
        // A saved 悬停取词 (on or off) survives the loadConfig write-back.
        {
            Config withHover = legacy;
            withHover.hoverHotkey = L"ctrl+shift+h";
            CHECK(saveConfig(withHover));
            CHECK(loadConfig().hoverHotkey == L"ctrl+shift+h");
            withHover.hoverHotkey.clear();
            CHECK(saveConfig(withHover));
            CHECK(loadConfig().hoverHotkey.empty());
            CHECK(loadConfig().hotkey == L"ctrl+q");     // the main shortcut is untouched
        }
        // 迷你查词: the shortcut (on, changed, off) and the remembered size survive a save.
        {
            Config withMini = legacy;
            withMini.miniHotkey = L"ctrl+shift+m";
            withMini.miniWidth = 640;
            withMini.miniHeight = 540;
            CHECK(saveConfig(withMini));
            const Config back = loadConfig();
            CHECK(back.miniHotkey == L"ctrl+shift+m");
            CHECK(back.miniWidth == 640 && back.miniHeight == 540);
            CHECK(back.hotkey == L"ctrl+q" && back.hoverHotkey.empty());
            withMini.miniHotkey.clear();
            CHECK(saveConfig(withMini));
            const Config off = loadConfig();
            CHECK(off.miniHotkey.empty());
            CHECK(off.miniWidth == 640 && off.miniHeight == 540);   // the size stays
        }
        // With no stored hotkey the new default applies.
        {
            std::ofstream out(std::filesystem::path(configPath()), std::ios::binary | std::ios::trunc);
            out << "{\"temperature\":0.2}";
        }
        const Config fresh = loadConfig();
        CHECK(fresh.hotkey == L"ctrl+alt+q");
        UINT mods3 = 0, vk3 = 0;
        CHECK(parseHotkey(fresh.hotkey, &mods3, &vk3));
        CHECK(mods3 == (MOD_CONTROL | MOD_ALT) && vk3 == 'Q');
        CHECK(Config{}.hotkey == L"ctrl+alt+q");

        // A corrupt file falls back to defaults and is rewritten in normalised form.
        {
            std::ofstream out(std::filesystem::path(configPath()), std::ios::binary | std::ios::trunc);
            out << "{ broken";
        }
        Config fallback = loadConfig();
        CHECK(fallback.hotkey == L"ctrl+alt+q");
        CHECK(fallback.temperature == 0.2);
        CHECK(fallback.lifecycle == LifecycleMode::Resident && fallback.idleUnloadMinutes == 10);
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

    // --- resource monitor snapshot (own process + missing service + GPU best effort) ---
    {
        const ResourceSnapshot self = queryResources(GetCurrentProcessId());
        CHECK(self.memoryOk);
        CHECK(self.assistantWorkingSet > 0 && self.assistantPrivate > 0);
        CHECK(self.runtimeOk);
        const ResourceSnapshot none = queryResources(0);
        CHECK(!none.runtimeOk);
        const std::wstring summary = formatResourceSummary(self);
        CHECK(summary.find(L"助手") != std::wstring::npos);
        CHECK(summary.find(L"推理") != std::wstring::npos);
        CHECK(formatBytes(1024ull * 1024ull) == L"1 MB");
        CHECK(formatBytes(2ull * 1024ull * 1024ull * 1024ull) == L"2.0 GB");
    }

    // --- tray / window icon sizes follow the monitor DPI and embedded icon frames ---
    {
        CHECK(nearestIconFrame(16) == 16);
        CHECK(nearestIconFrame(20) == 20);
        CHECK(nearestIconFrame(24) == 24);
        CHECK(nearestIconFrame(32) == 32);
        CHECK(nearestIconFrame(40) == 40);
        CHECK(nearestIconFrame(48) == 48);
        CHECK(nearestIconFrame(64) == 64);
        CHECK(nearestIconFrame(128) == 128);
        CHECK(nearestIconFrame(256) == 256);
        CHECK(nearestIconFrame(1) == 16);
        CHECK(nearestIconFrame(500) == 256);
        CHECK(nearestIconFrame(18) == 16);   // ties pick the smaller frame
        CHECK(nearestIconFrame(22) == 20);
        CHECK(nearestIconFrame(36) == 32);
        CHECK(appIconSizeForDpi(96, true) == 16);
        CHECK(appIconSizeForDpi(120, true) == 20);
        CHECK(appIconSizeForDpi(144, true) == 24);
        CHECK(appIconSizeForDpi(192, true) == 32);
        CHECK(appIconSizeForDpi(96, false) == 32);
        CHECK(appIconSizeForDpi(144, false) == 48);
        CHECK(appIconSizeForDpi(0, true) == 16);   // invalid DPI falls back to 96 dpi
    }

    // --- app.log size rotation (1 MB default; keep app.log.1, oldest dropped) ---
    {
        wchar_t tempRoot[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tempRoot);
        const std::filesystem::path tempDir =
            std::filesystem::path(tempRoot) / (L"ReadingAssistantLogTest-" + std::to_wstring(GetCurrentProcessId()));
        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
        std::filesystem::create_directories(tempDir, ec);
        const std::wstring path = (tempDir / L"app.log").wstring();
        auto writeFile = [](const std::filesystem::path& p, size_t bytes, char fill) {
            std::ofstream out(p, std::ios::binary | std::ios::trunc);
            out << std::string(bytes, fill);
        };
        CHECK(!rotateLogIfNeeded(path, 1000, 1));                 // missing file: nothing to do
        writeFile(tempDir / L"app.log", 999, 'a');
        CHECK(!rotateLogIfNeeded(path, 1000, 1));                 // still below the cap
        CHECK(std::filesystem::exists(tempDir / L"app.log"));
        CHECK(!std::filesystem::exists(tempDir / L"app.log.1"));
        writeFile(tempDir / L"app.log", 1000, 'a');
        CHECK(rotateLogIfNeeded(path, 1000, 1));                  // reached cap: rotate once
        CHECK(!std::filesystem::exists(tempDir / L"app.log"));
        CHECK(std::filesystem::exists(tempDir / L"app.log.1"));
        CHECK(std::filesystem::file_size(tempDir / L"app.log.1") == 1000);
        // The next rotated file replaces the single backup; nothing accumulates.
        writeFile(tempDir / L"app.log", 1200, 'b');
        CHECK(rotateLogIfNeeded(path, 1000, 1));
        CHECK(std::filesystem::file_size(tempDir / L"app.log.1") == 1200);
        CHECK(!std::filesystem::exists(tempDir / L"app.log.2"));
        // With two backups the previous .1 shifts to .2 and the oldest is dropped.
        writeFile(tempDir / L"app.log", 1100, 'c');
        CHECK(rotateLogIfNeeded(path, 1000, 2));
        CHECK(std::filesystem::file_size(tempDir / L"app.log.1") == 1100);
        CHECK(std::filesystem::file_size(tempDir / L"app.log.2") == 1200);
        writeFile(tempDir / L"app.log", 1300, 'd');
        CHECK(rotateLogIfNeeded(path, 1000, 2));
        CHECK(std::filesystem::file_size(tempDir / L"app.log.1") == 1300);
        CHECK(std::filesystem::file_size(tempDir / L"app.log.2") == 1100);
        // Invalid arguments never touch the file.
        CHECK(!rotateLogIfNeeded(L"", 1000, 1));
        writeFile(tempDir / L"app.log", 2000, 'e');
        CHECK(!rotateLogIfNeeded(path, 0, 1));
        CHECK(!rotateLogIfNeeded(path, 1000, 0));
        CHECK(std::filesystem::exists(tempDir / L"app.log"));

        // logEvent applies the default rotation through logPath() (%LOCALAPPDATA%).
        wchar_t oldLocal[2048]{};
        const DWORD oldLen = GetEnvironmentVariableW(L"LOCALAPPDATA", oldLocal, 2048);
        SetEnvironmentVariableW(L"LOCALAPPDATA", tempDir.c_str());
        std::filesystem::create_directories(tempDir / L"ReadingAssistant", ec);
        writeFile(tempDir / L"ReadingAssistant" / L"app.log", size_t(kLogMaxBytes) + 10, 'x');
        logEvent(L"rotation probe");
        CHECK(std::filesystem::exists(tempDir / L"ReadingAssistant" / L"app.log.1"));
        CHECK(std::filesystem::file_size(tempDir / L"ReadingAssistant" / L"app.log.1") ==
              kLogMaxBytes + 10);
        CHECK(std::filesystem::file_size(tempDir / L"ReadingAssistant" / L"app.log") < 100);
        if (oldLen) {
            const std::wstring old(oldLocal, oldLen);
            SetEnvironmentVariableW(L"LOCALAPPDATA", old.c_str());
        } else {
            SetEnvironmentVariableW(L"LOCALAPPDATA", nullptr);
        }
        std::filesystem::remove_all(tempDir, ec);
    }

    std::cout << checks << " settings checks passed\n";
    return 0;
}
