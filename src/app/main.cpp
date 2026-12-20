// ReadingAssistant: tray app with a global hotkey, UIA capture and a streaming popup.
#include "app/app_icon.h"
#include "app/config.h"
#include "app/controller.h"
#include "app/home_window.h"
#include "app/log.h"
#include "app/popup.h"
#include "app/resources.h"
#include "app/settings.h"
#include "app/startup.h"
#include "app/weblink.h"
#include <windows.h>
#include <shellapi.h>
#include <cwchar>

using namespace reader;
using namespace reader::app;

namespace {
constexpr UINT kHotkeyId = 1;
// 悬停取词: a second global hotkey that confirms the word the pointer rests on.
constexpr UINT kHoverHotkeyId = 2;
// 迷你查词: opens the mini lookup box (default ctrl+m). Independent of 暂停取词.
constexpr UINT kMiniHotkeyId = 3;
constexpr UINT kTrayMessage = WM_APP + 7;
// Ctrl+鼠标中键 hotkeys are not RegisterHotKey combinations: a WH_MOUSE_LL hook posts this
// to the host window, which then runs the same trigger path as WM_HOTKEY.
constexpr UINT kMouseHotkeyMessage = WM_APP + 12;
constexpr UINT kMenuManual = 1001, kMenuToggle = 1002, kMenuUnload = 1003, kMenuExit = 1004, kMenuSettings = 1005;
constexpr UINT kMenuLoad = 1006, kMenuHome = 1007, kMenuModeResident = 1010, kMenuModeEco = 1011, kMenuModeManual = 1012;
constexpr wchar_t kHostClass[] = L"ReadingAssistantHost";

struct App {
    Config config;
    PromptSet prompts;
    Popup* popup{};
    Controller* controller{};
    HomeWindow* home{};
    HWND shortcutEdit{};
    UINT swallowedSides{}; // Keep matching releases even if modifiers change.
    HWND host{};
    HINSTANCE instance{};
    HICON icon{};      // window/taskbar icon, loaded at the system large-icon size
    HICON trayIcon{};  // tray icon, loaded at the system small-icon size
    bool iconOwned{};      // loaded from app.ico (must be destroyed); false for stock fallback
    bool trayIconOwned{};
    UINT iconDpi{};
    NOTIFYICONDATAW nid{};
    bool hotkeyActive{};
    bool hotkeyPaused{};
    // 悬停取词 hotkey: registered on its own, so a failure never affects the main one.
    bool hoverHotkeyActive{};
    // 迷你查词 hotkey: also registered on its own, and not released by 暂停取词 (it only opens
    // the input box and never runs the capture pipeline).
    bool miniHotkeyActive{};
    bool hasResumeTick{};
    ULONGLONG lastResumeTick{};
    UINT hotkeyMods{}, hotkeyVk{};
    UINT hoverHotkeyMods{}, hoverHotkeyVk{};
    UINT miniHotkeyMods{}, miniHotkeyVk{};
    // Installed only while a mouse-button shortcut (e.g. ctrl+mbutton) is active.
    HHOOK mouseHook{};
};
App* g_app{};
bool g_testHook{};
UINT g_hookMessage{};
UINT g_homeMessage{};
UINT g_sideTestMessage{};
UINT g_homeCmdMessage{};   // 查词 page: wParam = the command id (收藏 / 音标 / 重新查询 …)

// Loads the embedded application icon (src/app/app.rc) at an exact pixel size.
// app.ico ships 16..256px frames, so Windows can hand out a native size for the
// tray (SM_CXSMICON: 16/20/24/32 by DPI) and for the window (SM_CXICON: 32/48).
// `owned` reports whether the caller must DestroyIcon the result: the fallback
// is the shared stock icon, which must not be destroyed.
HICON loadAppIcon(HINSTANCE instance, int size, bool& owned) {
    if (size > 0) {
        if (HICON icon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_APP_ICON),
                                                       IMAGE_ICON, size, size, LR_DEFAULTCOLOR))) {
            owned = true;
            return icon;
        }
    }
    owned = false;
    return LoadIconW(nullptr, IDI_APPLICATION);
}

// Reloads the tray (and optionally host-window) icon at the DPI's native pixel size and
// updates the shell notification area in place. Never touches the shared stock fallback.
void reloadIconsForDpi(App& app, UINT dpi, bool includeWindow = true) {
    if (!dpi) dpi = 96;
    if (app.iconDpi == dpi) return;
    app.iconDpi = dpi;
    bool trayOwned = false;
    HICON tray = loadAppIcon(app.instance, appIconSizeForDpi(int(dpi), true), trayOwned);
    if (tray && trayOwned) {
        if (app.trayIconOwned && app.trayIcon) DestroyIcon(app.trayIcon);
        app.trayIcon = tray;
        app.trayIconOwned = true;
        app.nid.hIcon = app.trayIcon;
        if (app.nid.hWnd) {
            NOTIFYICONDATAW info = app.nid;
            info.uFlags = NIF_ICON;
            info.hIcon = app.trayIcon;
            Shell_NotifyIconW(NIM_MODIFY, &info);
        }
    }
    if (!includeWindow) return;
    bool windowOwned = false;
    HICON window = loadAppIcon(app.instance, appIconSizeForDpi(int(dpi), false), windowOwned);
    if (window && windowOwned) {
        if (app.iconOwned && app.icon) DestroyIcon(app.icon);
        app.icon = window;
        app.iconOwned = true;
        if (app.host) {
            SendMessageW(app.host, WM_SETICON, ICON_BIG, LPARAM(app.icon));
            SendMessageW(app.host, WM_SETICON, ICON_SMALL, LPARAM(app.trayIcon));
            SetClassLongPtrW(app.host, GCLP_HICON, reinterpret_cast<LONG_PTR>(app.icon));
            SetClassLongPtrW(app.host, GCLP_HICONSM, reinterpret_cast<LONG_PTR>(app.trayIcon));
        }
        if (app.home && app.home->hwnd()) {
            SendMessageW(app.home->hwnd(), WM_SETICON, ICON_BIG, LPARAM(app.icon));
            SendMessageW(app.home->hwnd(), WM_SETICON, ICON_SMALL, LPARAM(app.trayIcon));
        }
    }
}

void notify(App& app, const std::wstring& title, const std::wstring& text) {
    NOTIFYICONDATAW info = app.nid;
    info.uFlags = NIF_INFO;
    info.dwInfoFlags = NIIF_WARNING;
    wcsncpy_s(info.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(info.szInfo, text.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &info);
}
// 取词快捷键: one key, three steps. A non-empty selection in the foreground window wins
// (Controller::beginCapture classifies it as 单词 / 短语 / 句子); with no selection the same job
// falls back to the word under the pointer (with the dictionary phrase expansion) and, when
// that is empty too, to OCR. The branch that answered is logged as capture path=… .
void triggerCapture(App& app) {
    if (app.popup->pickingRegion()) return;
    logEvent(L"hotkey fired");
    const HWND foreground = GetForegroundWindow();
    if (foreground && app.popup->owns(foreground)) { app.popup->hide(); return; }
    app.popup->prepareCapture();
    app.controller->beginCapture(foreground);
}
// 悬停取词: an explicit second shortcut that never looks at a selection — the pointer already
// rests on the word, so the word under it is read with UIA TextPattern.RangeFromPoint. No focus
// change, no clipboard write, no selection touched. When the user configures the same
// combination as the 取词 shortcut, the two are one key (see restoreHoverHotkey) and this
// branch is never registered.
void triggerHoverCapture(App& app) {
    if (app.popup->pickingRegion()) return;
    POINT pt{};
    if (!GetCursorPos(&pt)) return;
    const HWND foreground = GetForegroundWindow();
    if (!foreground) return;
    logEvent(L"hover hotkey fired");
    if (!app.popup->owns(foreground)) app.popup->prepareCapture();
    app.controller->beginHoverCapture(foreground, pt);
}
// 迷你查词: opens the lookup box; pressing the same key again closes it (toggle), the way the
// window's own Esc / ✕ do. It never touches the capture pipeline, so it keeps working while 取词
// is paused. If the window that had the focus has a selection, the selection and its sentence
// are read into the input row, so Enter alone already looks it up.
void triggerMiniLookup(App& app) {
    logEvent(L"mini hotkey fired");
    if (!app.popup) return;
    if (app.popup->miniVisible()) {
        app.popup->hide();
        logEvent(L"mini hotkey closed");
        return;
    }
    const HWND foreground = GetForegroundWindow();
    const bool prefill = foreground && !app.popup->owns(foreground);
    // The window appears without taking the keyboard while the selection is being read: the
    // read needs the focus to still be in the window that owns it. It is taken back as soon
    // as the read answers (see Popup::openMini).
    app.popup->openMini(prefill);
    if (prefill) app.controller->beginMiniPrefill(foreground);
}
void CALLBACK foregroundProc(HWINEVENTHOOK, DWORD, HWND hwnd, LONG idObject, LONG, DWORD, DWORD) {
    if (idObject == OBJID_WINDOW && g_app && g_app->popup) g_app->popup->onForegroundChanged(hwnd);
}
std::wstring modelLabel(const App& app) {
    switch (app.controller->modelState()) {
    case ModelState::Ready: {
        wchar_t buf[64];
        std::swprintf(buf, 64, L"推理服务：就绪 · %.1f s", double(app.controller->modelLoadMs()) / 1000.0);
        return buf;
    }
    case ModelState::Loading: return L"推理服务：正在加载…";
    case ModelState::Failed: return L"推理服务：加载失败";
    default: return L"推理服务：未加载";
    }
}

bool isMouseHotkeyVk(UINT vk) { return vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2; }
LRESULT CALLBACK mouseHookProc(int code, WPARAM w, LPARAM l);

// Modifier state for the low-level mouse hook: GetAsyncKeyState is the API documented for
// WH_MOUSE_LL callbacks (GetKeyState belongs to the calling thread's queue and can lag).
UINT mousePressedModifiers() {
    UINT mods = 0;
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
    if (GetAsyncKeyState(VK_MENU) & 0x8000) mods |= MOD_ALT;
    if (GetAsyncKeyState(VK_SHIFT) & 0x8000) mods |= MOD_SHIFT;
    if ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) mods |= MOD_WIN;
    return mods;
}

bool ensureMouseHook(App& app) {
    if (app.mouseHook) return true;
    app.mouseHook = SetWindowsHookExW(WH_MOUSE_LL, mouseHookProc, app.instance, 0);
    if (!app.mouseHook) {
        logEvent(L"mouse hook=install_failed");
        return false;
    }
    logEvent(L"mouse hook=installed");
    return true;
}

// Unhooks as soon as neither global shortcut uses a mouse button, so the hook never sits in
// the mouse path of the whole desktop unless the user asked for a mouse shortcut.
void maybeReleaseMouseHook(App& app) {
    const bool needed = app.shortcutEdit || app.swallowedSides || (app.hotkeyActive && isMouseHotkeyVk(app.hotkeyVk)) ||
                        (app.hoverHotkeyActive && isMouseHotkeyVk(app.hoverHotkeyVk)) ||
                        (app.miniHotkeyActive && isMouseHotkeyVk(app.miniHotkeyVk));
    if (!needed && app.mouseHook) {
        UnhookWindowsHookEx(app.mouseHook);
        app.mouseHook = nullptr;
        logEvent(L"mouse hook=released");
    }
}

// Capture side buttons in settings before dispatching any saved shortcut.
LRESULT CALLBACK mouseHookProc(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION && g_app && g_app->controller && (w == WM_MOUSEWHEEL || w == WM_MOUSEHWHEEL))
        g_app->controller->noteWheel();
    if (code == HC_ACTION && g_app &&
        (w == WM_MBUTTONDOWN || w == WM_XBUTTONDOWN || w == WM_XBUTTONUP)) {
        App& app = *g_app;
        const UINT side = w == WM_MBUTTONDOWN ? 0 : HIWORD(reinterpret_cast<MSLLHOOKSTRUCT*>(l)->mouseData);
        const UINT vk = side == XBUTTON1 ? VK_XBUTTON1 : side == XBUTTON2 ? VK_XBUTTON2 : VK_MBUTTON;
        if (w == WM_XBUTTONUP) {
            if (app.swallowedSides & side) {
                app.swallowedSides &= ~side;
                maybeReleaseMouseHook(app);
                return 1;
            }
        } else {
            const UINT mods = mousePressedModifiers();
            bool handled = false;
            if (side && app.shortcutEdit && GetFocus() == app.shortcutEdit && IsWindowVisible(app.shortcutEdit)) {
                handled = PostMessageW(app.shortcutEdit, kRecordSideButton, mods, vk) != FALSE;
            } else {
                UINT id = 0;
                if (app.hotkeyActive && app.hotkeyVk == vk && mods == app.hotkeyMods)
                    id = kHotkeyId;
                else if (!app.hotkeyPaused && app.hoverHotkeyActive && app.hoverHotkeyVk == vk &&
                         mods == app.hoverHotkeyMods)
                    id = kHoverHotkeyId;
                else if (app.miniHotkeyActive && app.miniHotkeyVk == vk && mods == app.miniHotkeyMods)
                    id = kMiniHotkeyId;
                if (id) handled = PostMessageW(app.host, kMouseHotkeyMessage, id, 0) != FALSE;
            }
            if (handled) {
                app.swallowedSides |= side;
                return 1;
            }
        }
    }
    return CallNextHookEx(g_app ? g_app->mouseHook : nullptr, code, w, l);
}

bool registerStoredHotkey(App& app) {
    if (isMouseHotkeyVk(app.hotkeyVk)) {
        if (!ensureMouseHook(app)) return false;
        app.hotkeyActive = true;
        return true;
    }
    if (!RegisterHotKey(app.host, kHotkeyId, app.hotkeyMods | MOD_NOREPEAT, app.hotkeyVk)) return false;
    app.hotkeyActive = true;
    return true;
}

void unregisterHotkey(App& app) {
    if (app.hotkeyActive && !isMouseHotkeyVk(app.hotkeyVk)) UnregisterHotKey(app.host, kHotkeyId);
    app.hotkeyActive = false;
    maybeReleaseMouseHook(app);
}

// 悬停取词 hotkey. An empty config value (the user turned the feature off) or one parseHotkey
// rejects simply means "no hover hotkey"; a registration failure is never fatal either.
bool registerHoverHotkey(App& app) {
    if (app.hoverHotkeyActive) {
        if (!isMouseHotkeyVk(app.hoverHotkeyVk)) UnregisterHotKey(app.host, kHoverHotkeyId);
        app.hoverHotkeyActive = false;
        maybeReleaseMouseHook(app);
    }
    UINT mods = 0, vk = 0;
    if (!parseHotkey(app.config.hoverHotkey, &mods, &vk)) return false;
    app.hoverHotkeyMods = mods;
    app.hoverHotkeyVk = vk;
    if (isMouseHotkeyVk(vk)) {
        if (!ensureMouseHook(app)) return false;
        app.hoverHotkeyActive = true;
        return true;
    }
    if (!RegisterHotKey(app.host, kHoverHotkeyId, mods | MOD_NOREPEAT, vk)) return false;
    app.hoverHotkeyActive = true;
    return true;
}

void unregisterHoverHotkey(App& app) {
    if (app.hoverHotkeyActive && !isMouseHotkeyVk(app.hoverHotkeyVk)) UnregisterHotKey(app.host, kHoverHotkeyId);
    app.hoverHotkeyActive = false;
    maybeReleaseMouseHook(app);
}

// 悬停取词 configured with the same combination as the 取词 shortcut: one key, not two. The
// main hotkey already reads a selection first, then the word under the pointer, then OCR, so
// a second registration could never fire (the 取词 branch wins in mouseHookProc and
// RegisterHotKey would refuse the duplicate anyway).
bool hoverHotkeyMerged(const App& app) {
    UINT hoverMods = 0, hoverVk = 0, mainMods = 0, mainVk = 0;
    return parseHotkey(app.config.hoverHotkey, &hoverMods, &hoverVk) &&
           parseHotkey(app.config.hotkey, &mainMods, &mainVk) && hoverMods == mainMods &&
           hoverVk == mainVk;
}

// (Re)registers 悬停取词 and reports the outcome: a shortcut another program already owns is
// only logged and shown in a tray balloon, it never blocks startup, settings or the main hotkey.
void restoreHoverHotkey(App& app, const wchar_t* context) {
    unregisterHoverHotkey(app);
    if (app.config.hoverHotkey.empty()) {
        logEvent(std::wstring(context) + L" hover=disabled");
        return;
    }
    if (hoverHotkeyMerged(app)) {
        logEvent(std::wstring(context) + L" hover=merged " + app.config.hoverHotkey);
        return;
    }
    if (registerHoverHotkey(app)) {
        logEvent(std::wstring(context) + L" hover=active " + app.config.hoverHotkey);
        return;
    }
    notify(app, L"悬停快捷键未注册", L"悬停取词快捷键 " + app.config.hoverHotkey +
                   L" 无法注册（格式无效或已被其他程序占用）。可在「设置…」里更换，或留空关闭；主取词快捷键不受影响。");
    logEvent(std::wstring(context) + L" hover=inactive");
}

// 迷你查词 hotkey, low level: registers mods+vk under kMiniHotkeyId (a mouse button goes
// through the WH_MOUSE_LL hook instead, exactly like the other two shortcuts).
bool registerMiniHotkeyVk(App& app, UINT mods, UINT vk) {
    if (isMouseHotkeyVk(vk)) {
        if (!ensureMouseHook(app)) return false;
    } else if (!RegisterHotKey(app.host, kMiniHotkeyId, mods | MOD_NOREPEAT, vk)) {
        return false;
    }
    app.miniHotkeyMods = mods;
    app.miniHotkeyVk = vk;
    app.miniHotkeyActive = true;
    return true;
}

void unregisterMiniHotkey(App& app) {
    if (app.miniHotkeyActive && !isMouseHotkeyVk(app.miniHotkeyVk)) UnregisterHotKey(app.host, kMiniHotkeyId);
    app.miniHotkeyActive = false;
    maybeReleaseMouseHook(app);
}

// Registers `text` as the 迷你查词 shortcut, replacing whatever is registered now. An empty
// value turns the shortcut off, which counts as success. False means the combination is
// unusable: malformed, or already owned by another program (or by the 取词 shortcut, which is
// still live while the settings window saves).
bool applyMiniHotkey(App& app, const std::wstring& text) {
    unregisterMiniHotkey(app);
    if (text.empty()) return true;
    UINT mods = 0, vk = 0;
    if (!parseHotkey(text, &mods, &vk)) return false;
    return registerMiniHotkeyVk(app, mods, vk);
}

// (Re)registers 迷你查词 from config.json and reports the outcome: a failure is only logged and
// shown once as a tray balloon, it never blocks startup, settings or the 取词 shortcut.
// 暂停取词 does not touch it — see restoreMiniHotkey callers.
void restoreMiniHotkey(App& app, const wchar_t* context) {
    unregisterMiniHotkey(app);
    if (app.config.miniHotkey.empty()) {
        logEvent(std::wstring(context) + L" mini=disabled");
        return;
    }
    bool conflict = false;
    {
        UINT miniMods = 0, miniVk = 0, mainMods = 0, mainVk = 0;
        conflict = !parseHotkey(app.config.miniHotkey, &miniMods, &miniVk) ||
                   (parseHotkey(app.config.hotkey, &mainMods, &mainVk) && miniMods == mainMods &&
                    miniVk == mainVk);
    }
    if (!conflict && applyMiniHotkey(app, app.config.miniHotkey)) {
        logEvent(std::wstring(context) + L" mini=active " + app.config.miniHotkey);
        return;
    }
    notify(app, L"迷你查词快捷键未注册", L"迷你查词快捷键 " + app.config.miniHotkey +
                   L" 无法注册（格式无效、与取词快捷键重复，或已被其他程序占用）。可在「设置…」里更换，或留空关闭；取词快捷键不受影响。");
    logEvent(std::wstring(context) + L" mini=inactive");
}

void refreshAfterResume(App& app) {
    app.popup->hide();
    app.controller->onResume();
    // 迷你查词 does not go through the capture pipeline and stays available while 取词 is
    // paused, so it is restored on both paths.
    if (app.hotkeyPaused) {
        restoreMiniHotkey(app, L"resume");
        logEvent(L"resume hotkey=paused");
        return;
    }
    unregisterHotkey(app);
    const bool mainRestored =
        parseHotkey(app.config.hotkey, &app.hotkeyMods, &app.hotkeyVk) && registerStoredHotkey(app);
    restoreHoverHotkey(app, L"resume");
    restoreMiniHotkey(app, L"resume");
    if (mainRestored) {
        logEvent(L"resume hotkey=active");
        return;
    }
    notify(app, L"快捷键未恢复", L"恢复后无法注册全局快捷键 " + app.config.hotkey +
                   L"。可通过托盘菜单「迷你查词…」使用，或在「设置…」里更换快捷键。");
    logEvent(L"resume hotkey=inactive");
}

void showHome(App& app, HomeSection section = HomeSection::Overview) {
    if (app.home) app.home->show(section);
}

// Opens a URL in the default browser (the app itself never goes online). The shell's answer
// is logged (> 32 = accepted), so a real click can be told apart from a rejected one.
void openInBrowser(HWND owner, const std::wstring& url) {
    if (url.empty()) return;
    const HINSTANCE result = ShellExecuteW(owner, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    logEvent(L"web open result=" + std::to_wstring(int(reinterpret_cast<intptr_t>(result))));
}

// An automated run proves what was handed to the shell from app.log instead of opening a
// browser window on every click: READING_ASSISTANT_NO_BROWSER=1 keeps ShellExecuteW out of it.
bool skipBrowserLaunch() {
    return GetEnvironmentVariableW(L"READING_ASSISTANT_NO_BROWSER", nullptr, 0) > 0;
}

// 网页搜索 / 百科. The URL comes from the engine configured in config.json (app/weblink.h);
// the query is whatever the entry point had (查词 page text, the word of the answer, 迷你查词
// input). The URL is logged before the shell is asked to open it.
void openWebLink(App& app, bool encyclopedia, const std::wstring& query) {
    const std::wstring& engine = encyclopedia ? app.config.webEncyclopedia : app.config.webSearchEngine;
    const std::wstring url = encyclopedia ? web::encyclopediaUrl(app.config, query)
                                          : web::searchUrl(app.config, query);
    if (url.empty()) return;
    logEvent(std::wstring(L"web open kind=") + (encyclopedia ? L"encyclopedia" : L"search") +
             L" engine=" + engine + L" url=" + url);
    if (skipBrowserLaunch()) {
        logEvent(L"web open browser=skipped");
        return;
    }
    openInBrowser(app.home && app.home->hwnd() ? app.home->hwnd() : nullptr, url);
}

// 启动与常规 card: a switch takes effect and is written at once; Autostart lives in the
// registry (app/startup.h), the other three in config.json.
bool applyStartupSwitch(App& app, StartupSwitch which, bool on, std::wstring* error) {
    if (which == StartupSwitch::Autostart) {
        if (!setAutostart(on)) {
            logEvent(std::wstring(L"autostart write failed on=") + (on ? L"1" : L"0"));
            if (error) *error = L"无法写入开机启动项，注册表访问被拒绝。";
            return false;
        }
        logEvent(std::wstring(L"autostart ") + (on ? L"on " : L"off ") + autostartKeyDisplay() +
                 (on ? L" value=" + autostartCommand(currentExePath()) : std::wstring()));
        return true;
    }
    Config next = app.config;
    adoptPopupSize(&next);
    const wchar_t* key = L"";
    switch (which) {
    case StartupSwitch::SilentStart: next.silentStart = on; key = L"silentStart"; break;
    case StartupSwitch::PreloadModel: next.preloadModel = on; key = L"preloadModel"; break;
    case StartupSwitch::CloseToTray: next.closeToTray = on; key = L"closeToTray"; break;
    default: break;
    }
    if (!saveConfig(next)) {
        if (error) *error = L"无法写入 config.json，请检查磁盘权限。";
        return false;
    }
    app.config = next;
    logEvent(std::wstring(L"startup switch ") + key + (on ? L"=on" : L"=off"));
    return true;
}

void toggleHotkey(App& app) {
    if (app.hotkeyActive) {
        unregisterHotkey(app);
        // 暂停取词 also releases the 悬停取词 hotkey; enabling registers both again.
        // 迷你查词 is released by neither: it only opens the input box, so it keeps working
        // while lookups are paused.
        unregisterHoverHotkey(app);
        app.hotkeyPaused = true;
    } else {
        app.hotkeyPaused = false;
        if (!registerStoredHotkey(app))
            MessageBoxW(nullptr, L"快捷键仍被其他程序占用，未能启用。", L"阅读助手", MB_OK | MB_ICONWARNING);
        else restoreHoverHotkey(app, L"hotkey");
    }
    logEvent(std::wstring(L"hotkey ") + (app.hotkeyActive ? L"enabled" : L"paused"));
}

void showTrayMenu(App& app) {
    HMENU menu = CreatePopupMenu();
    const ResourceSnapshot resources = queryResources(app.controller->runtimeProcessId());
    AppendMenuW(menu, MF_STRING, kMenuHome, L"打开主界面");
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, modelLabel(app).c_str());
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, formatResourceSummary(resources).c_str());
    const LifecycleMode mode = app.controller->lifecycleMode();
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0,
                (L"运行模式：" + lifecycleModeLabel(mode) +
                 (mode == LifecycleMode::Eco
                      ? L"（空闲 " + std::to_wstring(app.config.idleUnloadMinutes) + L" 分钟卸载）"
                      : std::wstring())).c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    if (!app.config.hoverHotkey.empty())
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0,
                    (L"悬停取词：" + app.config.hoverHotkey +
                     (app.hoverHotkeyActive ? L""
                                            : (hoverHotkeyMerged(app) ? L"（与取词键相同）" : L"（未生效）")))
                        .c_str());
    AppendMenuW(menu, MF_STRING, kMenuManual, L"迷你查词…");
    AppendMenuW(menu, MF_STRING, kMenuSettings, L"设置…");
    AppendMenuW(menu, MF_STRING, kMenuToggle, app.hotkeyActive ? L"暂停取词" : L"启用取词");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    const ModelState modelState = app.controller->modelState();
    AppendMenuW(menu, MF_STRING | (modelState == ModelState::Stopped || modelState == ModelState::Failed
                                       ? MF_ENABLED : MF_GRAYED),
                kMenuLoad, L"加载模型");
    AppendMenuW(menu, MF_STRING | (modelState == ModelState::Ready || modelState == ModelState::Loading
                                       ? MF_ENABLED : MF_GRAYED),
                kMenuUnload, L"卸载模型");
    HMENU modeMenu = CreatePopupMenu();
    AppendMenuW(modeMenu, MF_STRING | (mode == LifecycleMode::Resident ? MF_CHECKED : 0),
                kMenuModeResident, L"始终就绪（默认，留在显存）");
    AppendMenuW(modeMenu, MF_STRING | (mode == LifecycleMode::Eco ? MF_CHECKED : 0),
                kMenuModeEco, L"空闲时释放显存（空闲后卸载，下次查询提示加载）");
    AppendMenuW(modeMenu, MF_STRING | (mode == LifecycleMode::Manual ? MF_CHECKED : 0),
                kMenuModeManual, L"手动加载（由读者决定加载和卸载）");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(modeMenu), L"运行模式");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuExit, L"退出");
    SetMenuDefaultItem(menu, kMenuHome, FALSE);
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(app.host);
    const int cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, app.host, nullptr);
    PostMessageW(app.host, WM_NULL, 0, 0);
    DestroyMenu(menu);
    switch (cmd) {
    case kMenuHome:
        showHome(app);
        break;
    case kMenuManual:
        app.popup->openMini();
        break;
    case kMenuSettings:
        showHome(app, HomeSection::Settings);
        break;
    case kMenuToggle:
        toggleHotkey(app);
        break;
    case kMenuLoad:
        app.controller->requestLoad();
        logEvent(L"menu load");
        break;
    case kMenuUnload:
        app.controller->requestUnload();
        break;
    case kMenuModeResident:
    case kMenuModeEco:
    case kMenuModeManual: {
        const LifecycleMode nextMode = cmd == kMenuModeEco ? LifecycleMode::Eco
                                     : cmd == kMenuModeManual ? LifecycleMode::Manual
                                                              : LifecycleMode::Resident;
        Config next = app.config;
        adoptPopupSize(&next);
        next.lifecycle = nextMode;
        if (saveConfig(next)) {
            app.config = next;
            app.controller->setLifecycleMode(nextMode);
            logEvent(L"lifecycle mode=" + std::wstring(lifecycleModeKey(nextMode)));
        } else {
            notify(app, L"保存失败", L"无法写入配置文件，运行模式未修改。");
        }
        break;
    }
    case kMenuExit:
        DestroyWindow(app.host);
        break;
    default: break;
    }
}

LRESULT CALLBACK hostProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    App& app = *g_app;
    if (g_testHook && g_hookMessage && msg == g_hookMessage) { triggerCapture(app); return 0; }
    if (g_testHook && g_homeMessage && msg == g_homeMessage) {
        // Sections 0..4 (概览 / 生词本 / 历史 / 设置 / 查词) are what the screenshots open.
        const int section = int(w & 7);
        showHome(app, HomeSection(section <= int(HomeSection::Search) ? section : 0));
        return 0;
    }
    // Exercise the real hook in an isolated test instance without injecting desktop input.
    if (g_testHook && g_sideTestMessage && msg == g_sideTestMessage &&
        (w == XBUTTON1 || w == XBUTTON2) && app.mouseHook) {
        MSLLHOOKSTRUCT event{};
        event.mouseData = DWORD(w << 16);
        return mouseHookProc(HC_ACTION, l ? WM_XBUTTONUP : WM_XBUTTONDOWN, LPARAM(&event));
    }
    if (g_testHook && g_homeCmdMessage && msg == g_homeCmdMessage) {
        // wParam = the command id, lParam = its data (an engine chip's list index), so an
        // automated run never has to guess at pixel coordinates.
        if (app.home) app.home->testCommand(int(w), int(l));
        return 0;
    }
    switch (msg) {
    case WM_HOTKEY:
    case kMouseHotkeyMessage:
        if (w == kHotkeyId && app.hotkeyActive) { triggerCapture(app); return 0; }
        if (w == kHoverHotkeyId && app.hoverHotkeyActive && !app.hotkeyPaused) { triggerHoverCapture(app); return 0; }
        // 迷你查词 keeps working while 取词 is paused (it never runs the capture pipeline).
        if (w == kMiniHotkeyId && app.miniHotkeyActive) { triggerMiniLookup(app); return 0; }
        return 0;
    case kTrayMessage:
        if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_CONTEXTMENU) showTrayMenu(app);
        else if (LOWORD(l) == WM_LBUTTONUP || LOWORD(l) == WM_LBUTTONDBLCLK) showHome(app);
        return 0;
    case WM_DPICHANGED: {
        UINT dpi = HIWORD(w);
        if (!dpi) dpi = 96;
        reloadIconsForDpi(app, dpi);
        return 0;
    }
    case WM_DISPLAYCHANGE: {
        UINT dpi = GetDpiForWindow(hwnd);
        if (!dpi) dpi = GetDpiForSystem();
        reloadIconsForDpi(app, dpi);
        return 0;
    }
    case WM_SETTINGCHANGE: {
        // DPI changes also arrive as a setting change; reloadIconsForDpi is a no-op while the
        // DPI is unchanged, so every setting broadcast is safe to check.
        UINT dpi = GetDpiForWindow(hwnd);
        if (!dpi) dpi = GetDpiForSystem();
        reloadIconsForDpi(app, dpi);
        break;
    }
    case WM_POWERBROADCAST:
        if (w == PBT_APMRESUMEAUTOMATIC || w == PBT_APMRESUMESUSPEND) {
            const ULONGLONG now = GetTickCount64();
            if (!app.hasResumeTick || now - app.lastResumeTick > 1500) {
                app.hasResumeTick = true;
                app.lastResumeTick = now;
                refreshAfterResume(app);
            }
            return TRUE;
        }
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default: break;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}
} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    // A test-hook instance (READING_ASSISTANT_TEST_HOOK=1) uses its own mutex so automated
    // checks can run alongside the user's real tray instance.
    const bool testHook = GetEnvironmentVariableW(L"READING_ASSISTANT_TEST_HOOK", nullptr, 0) > 0;
    // 开机自动启动 starts the app as "… --autostart": at login there is nobody to show a window
    // to, so the argument means 静默启动 whatever silentStart says. It is never an error.
    const bool autostartLaunch = commandLine && wcsstr(commandLine, L"--autostart") != nullptr;
    HANDLE instanceMutex = CreateMutexW(nullptr, TRUE, testHook ? L"Local\\ReadingAssistant.SingleInstance.Test"
                                                                : L"Local\\ReadingAssistant.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(nullptr, L"阅读助手已经在运行，请查看系统托盘里的图标。", L"阅读助手", MB_OK | MB_ICONINFORMATION);
        return 0;
    }

    App app;
    app.instance = instance;
    app.config = loadConfig();
    std::string promptError;
    if (!loadPrompts(app.config.promptsDir, &app.prompts, &promptError)) {
        MessageBoxW(nullptr, (L"找不到提示词模板（prompts\\common.txt 等）。\n目录：" + app.config.promptsDir).c_str(),
                    L"阅读助手", MB_OK | MB_ICONERROR);
        return 1;
    }
    WNDCLASSEXW wc{sizeof(WNDCLASSEXW)};
    wc.lpfnWndProc = hostProc;
    wc.hInstance = instance;
    wc.lpszClassName = kHostClass;
    const UINT systemDpi = GetDpiForSystem();
    app.iconDpi = systemDpi ? systemDpi : 96;
    app.icon = loadAppIcon(instance, appIconSizeForDpi(int(app.iconDpi), false), app.iconOwned);
    app.trayIcon = loadAppIcon(instance, appIconSizeForDpi(int(app.iconDpi), true), app.trayIconOwned);
    // The stock IDI_APPLICATION fallback is a shared icon and must not be freed.
    const auto releaseIcons = [&]() {
        if (app.trayIconOwned && app.trayIcon) DestroyIcon(app.trayIcon);
        if (app.iconOwned && app.icon) DestroyIcon(app.icon);
        app.trayIcon = nullptr;
        app.icon = nullptr;
    };
    wc.hIcon = app.icon;
    wc.hIconSm = app.trayIcon;
    RegisterClassExW(&wc);
    app.host = CreateWindowExW(0, kHostClass, L"ReadingAssistant", WS_OVERLAPPED, 0, 0, 0, 0,
                               nullptr, nullptr, instance, nullptr);
    if (!app.host) {
        releaseIcons();
        return 1;
    }
    g_app = &app;

    app.controller = new Controller(app.config, app.prompts, nullptr);
    HomeHooks hooks;
    hooks.icon = app.icon;
    hooks.recordShortcut = [&app](HWND edit) {
        app.shortcutEdit = edit;
        if (edit) ensureMouseHook(app);
        else maybeReleaseMouseHook(app);
    };
    hooks.loadSettings = [&app]() {
        SettingsValues values;
        values.hotkey = app.config.hotkey;
        values.hoverHotkey = app.config.hoverHotkey;
        values.miniHotkey = app.config.miniHotkey;
        values.temperature = app.config.temperature;
        values.lifecycle = app.config.lifecycle;
        values.idleUnloadMinutes = app.config.idleUnloadMinutes;
        values.readAloud = app.config.readAloud;
        values.voice = app.config.voice;
        values.webSearchEngine = app.config.webSearchEngine;
        values.webEncyclopedia = app.config.webEncyclopedia;
        values.webSearchTemplate = app.config.webSearchTemplate;
        values.silentStart = app.config.silentStart;
        values.preloadModel = app.config.preloadModel;
        values.closeToTray = app.config.closeToTray;
        return values;
    };
    hooks.applySettings = [&app](const SettingsValues& values, std::wstring* error) {
        UINT mods = 0, vk = 0;
        if (!parseHotkey(values.hotkey, &mods, &vk)) {
            if (error) *error = L"快捷键格式无效。";
            return false;
        }
        const bool wasActive = app.hotkeyActive;
        const UINT oldMods = app.hotkeyMods, oldVk = app.hotkeyVk;
        unregisterHotkey(app);
        if (!app.hotkeyPaused) {
            app.hotkeyMods = mods;
            app.hotkeyVk = vk;
            if (!registerStoredHotkey(app)) {
                app.hotkeyMods = oldMods;
                app.hotkeyVk = oldVk;
                if (wasActive) registerStoredHotkey(app);
                if (error) *error = L"快捷键 " + values.hotkey + L" 已被其他程序占用，未保存。";
                return false;
            }
        } else {
            app.hotkeyMods = mods;
            app.hotkeyVk = vk;
        }
        // 迷你查词 is registered before the file is written, so a combination another program
        // owns refuses the save the same way a busy 取词 shortcut does.
        const std::wstring oldMini = app.config.miniHotkey;
        if (!applyMiniHotkey(app, values.miniHotkey)) {
            unregisterHotkey(app);
            app.hotkeyMods = oldMods;
            app.hotkeyVk = oldVk;
            if (wasActive) registerStoredHotkey(app);
            applyMiniHotkey(app, oldMini);
            if (error) *error = L"迷你查词快捷键 " + values.miniHotkey + L" 已被其他程序占用，未保存。";
            return false;
        }
        Config next = app.config;
        adoptPopupSize(&next);
        next.hotkey = values.hotkey;
        next.hoverHotkey = values.hoverHotkey;
        next.miniHotkey = values.miniHotkey;
        next.temperature = values.temperature;
        next.lifecycle = values.lifecycle;
        next.idleUnloadMinutes = values.idleUnloadMinutes;
        next.readAloud = values.readAloud;
        next.voice = values.voice;
        // 网页搜索 / 百科 (stage 4): the chosen engines and the 自定义 template take effect on
        // the next click of 网页搜索 / 百科 — no restart, no re-registration.
        next.webSearchEngine = values.webSearchEngine;
        next.webEncyclopedia = values.webEncyclopedia;
        next.webSearchTemplate = values.webSearchTemplate;
        next.silentStart = values.silentStart;
        next.preloadModel = values.preloadModel;
        next.closeToTray = values.closeToTray;
        if (!saveConfig(next)) {
            unregisterHotkey(app);
            app.hotkeyMods = oldMods;
            app.hotkeyVk = oldVk;
            if (wasActive) registerStoredHotkey(app);
            applyMiniHotkey(app, oldMini);
            if (error) *error = L"无法写入配置文件，请检查磁盘权限。";
            return false;
        }
        app.config = next;
        // 悬停取词 is re-registered next to the main shortcut. 暂停取词 keeps both released;
        // a hover shortcut another program owns is reported but never blocks the save.
        // 迷你查词 was registered above and stays live while 取词 is paused.
        if (app.hotkeyPaused) logEvent(L"settings hover=paused");
        else restoreHoverHotkey(app, L"settings");
        logEvent(std::wstring(L"settings mini=") +
                 (app.miniHotkeyActive ? L"active " + app.config.miniHotkey : L"disabled"));
        app.controller->setTemperature(values.temperature);
        app.controller->setLifecycleMode(values.lifecycle);
        app.controller->setEcoIdleTimeoutMs(values.idleUnloadMinutes * 60000);
        // 朗读 takes effect at once: the popup switches between 点击朗读 and 一查词就朗读 without
        // a restart.
        {
            speech::Accent accent = speech::Accent::Us;
            speech::parseAccent(app.config.accent, &accent);
            if (app.popup) app.popup->setReadAloud(values.readAloud, values.voice, accent);
        }
        logEvent(L"settings saved");
        return true;
    };
    hooks.openManual = [&app]() { if (app.popup) app.popup->openMini(); };
    hooks.hotkeyActive = [&app]() { return app.hotkeyActive; };
    hooks.toggleHotkey = [&app]() { toggleHotkey(app); };
    // 查词 page: 网页搜索 / 百科 of the page and of the popup "…" menu all go through the same
    // engine table, so a switch in the settings page changes every entry point at once.
    hooks.openWebSearch = [&app](const std::wstring& query) { openWebLink(app, false, query); };
    hooks.openEncyclopedia = [&app](const std::wstring& query) { openWebLink(app, true, query); };
    // 启动与常规 card + the two overview quick switches (applied the moment they are clicked).
    hooks.applySwitch = [&app](StartupSwitch which, bool on, std::wstring* error) {
        return applyStartupSwitch(app, which, on, error);
    };
    hooks.autostartEnabled = [&app]() {
        (void)app;
        return isAutostartEnabled();
    };
    // ✕ of the main window: 关闭主窗口最小化到托盘 (closeToTray) decides between hiding to the
    // tray and quitting the very same way the tray's 退出 does.
    hooks.closeWindow = [&app]() {
        if (app.config.closeToTray) {
            logEvent(L"home close action=tray");
            if (app.home) app.home->hide();
        } else {
            logEvent(L"home close action=exit");
            DestroyWindow(app.host);
        }
    };
    app.popup = new Popup(instance, app.controller);
    app.home = new HomeWindow(instance, app.controller, std::move(hooks));
    if (!app.popup->create()) {
        MessageBoxW(nullptr, L"无法创建浮窗窗口。", L"阅读助手", MB_OK | MB_ICONERROR);
        releaseIcons();
        return 1;
    }
    app.controller->setNotify(app.popup->hwnd());
    app.popup->setLibraryOpener([&app]() { if (app.home) app.home->show(HomeSection::Vocabulary); });
    // ⚙ of the 迷你查词 title row opens the hub window on its 设置 section.
    app.popup->setSettingsOpener([&app]() { if (app.home) app.home->show(HomeSection::Settings); });
    app.popup->setDataChanged([&app]() { if (app.home) app.home->refreshData(); });
    // "…" menu 网页搜索 / 百科: the same engine table and the same opener as the 查词 page.
    app.popup->setWebOpener([&app](bool encyclopedia, const std::wstring& query) {
        openWebLink(app, encyclopedia, query);
    });

    app.nid.cbSize = sizeof(NOTIFYICONDATAW);
    app.nid.hWnd = app.host;
    app.nid.uID = 1;
    app.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    app.nid.uCallbackMessage = kTrayMessage;
    app.nid.hIcon = app.trayIcon;
    wcscpy_s(app.nid.szTip, L"本地阅读助手 · 点击打开主界面");
    Shell_NotifyIconW(NIM_ADD, &app.nid);

    if (parseHotkey(app.config.hotkey, &app.hotkeyMods, &app.hotkeyVk)) {
        if (!registerStoredHotkey(app))
            notify(app, L"快捷键被占用", L"全局快捷键 " + app.config.hotkey + L" 已被其他程序占用。可通过托盘菜单「迷你查词…」使用，或在托盘菜单「设置…」里修改快捷键。");
    } else {
        notify(app, L"快捷键格式无效", L"config.json 里的 hotkey 无效（示例：ctrl+alt+q）。可在托盘菜单「设置…」里修改。");
    }
    // 悬停取词 and 迷你查词 are registered on their own: whatever happens there, the main
    // hotkey and the rest of the app keep working.
    restoreHoverHotkey(app, L"start");
    restoreMiniHotkey(app, L"start");
    logEvent(std::wstring(L"start version=0.1 hotkey=") +
             (app.hotkeyActive ? std::wstring(app.config.hotkey) : std::wstring(L"inactive")) +
             L" mini=" +
             (app.miniHotkeyActive ? app.config.miniHotkey
                                   : (app.config.miniHotkey.empty() ? std::wstring(L"off")
                                                                    : std::wstring(L"inactive"))) +
             L" model_state=" + std::to_wstring(int(app.controller->modelState())));
    // 启动与常规 (stage 5). 开机自动启动: while it is on, the stored command line is refreshed,
    // so a portable package that was moved to another folder still starts (a test-hook
    // instance never writes to the user's registry).
    if (!testHook && refreshAutostart()) logEvent(L"autostart refreshed");
    // silentStart / --autostart: a normal launch shows the hub window unless 静默启动 is on; a
    // test-hook instance only opens it when a script asks (ReadingAssistant.Home), so the
    // screenshots of other stages keep starting from an empty desktop.
    const bool showHub = !app.config.silentStart && !autostartLaunch && !testHook;
    logEvent(std::wstring(L"start silent=") + (app.config.silentStart ? L"on" : L"off") +
             L" autostart_arg=" + (autostartLaunch ? L"1" : L"0") +
             L" preload=" + (app.config.preloadModel ? L"on" : L"off") +
             L" close_to_tray=" + (app.config.closeToTray ? L"on" : L"off"));
    g_testHook = testHook;
    g_hookMessage = RegisterWindowMessageW(L"ReadingAssistant.TestHook");
    g_homeMessage = RegisterWindowMessageW(L"ReadingAssistant.Home");
    if (g_testHook) g_sideTestMessage = RegisterWindowMessageW(L"ReadingAssistant.TestSideButton");
    g_homeCmdMessage = RegisterWindowMessageW(L"ReadingAssistant.HomeCmd");
    if (g_testHook) {
        app.popup->enableTestHook();
        if (app.home) app.home->enableTestHook();
        logEvent(L"test hook enabled");
    }
    const HWINEVENTHOOK fgHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
        foregroundProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    // preloadModel: warm the model up at start, or wait for the first lookup. 手动加载 keeps
    // its own behaviour (warmup() is a no-op in that mode).
    if (app.config.preloadModel) {
        app.controller->warmup();
    } else {
        logEvent(L"start warmup=off");
    }
    if (showHub) showHome(app, HomeSection::Overview);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (fgHook) UnhookWinEvent(fgHook);
    Shell_NotifyIconW(NIM_DELETE, &app.nid);
    if (app.hotkeyActive && !isMouseHotkeyVk(app.hotkeyVk)) UnregisterHotKey(app.host, kHotkeyId);
    if (app.hoverHotkeyActive && !isMouseHotkeyVk(app.hoverHotkeyVk)) UnregisterHotKey(app.host, kHoverHotkeyId);
    if (app.miniHotkeyActive && !isMouseHotkeyVk(app.miniHotkeyVk)) UnregisterHotKey(app.host, kMiniHotkeyId);
    if (app.mouseHook) { UnhookWindowsHookEx(app.mouseHook); app.mouseHook = nullptr; }
    delete app.home;
    app.home = nullptr;
    delete app.popup;
    app.popup = nullptr;
    delete app.controller;
    app.controller = nullptr;
    releaseIcons();
    DestroyWindow(app.host);
    g_app = nullptr;
    if (instanceMutex) CloseHandle(instanceMutex);
    logEvent(L"exit");
    return 0;
}
