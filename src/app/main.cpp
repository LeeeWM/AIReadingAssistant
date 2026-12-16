// ReadingAssistant: tray app with a global hotkey, UIA capture and a streaming popup.
#include "app/config.h"
#include "app/controller.h"
#include "app/home_window.h"
#include "app/log.h"
#include "app/popup.h"
#include "app/resources.h"
#include "app/settings.h"
#include <windows.h>
#include <shellapi.h>
#include <cwchar>

using namespace reader;
using namespace reader::app;

namespace {
constexpr UINT kHotkeyId = 1;
constexpr UINT kTrayMessage = WM_APP + 7;
constexpr UINT kMenuManual = 1001, kMenuToggle = 1002, kMenuUnload = 1003, kMenuExit = 1004, kMenuSettings = 1005;
constexpr UINT kMenuLoad = 1006, kMenuHome = 1007, kMenuModeResident = 1010, kMenuModeEco = 1011, kMenuModeManual = 1012;
constexpr wchar_t kHostClass[] = L"ReadingAssistantHost";

struct App {
    Config config;
    PromptSet prompts;
    Popup* popup{};
    Controller* controller{};
    HomeWindow* home{};
    HWND host{};
    HICON icon{};
    NOTIFYICONDATAW nid{};
    bool hotkeyActive{};
    bool hotkeyPaused{};
    bool hasResumeTick{};
    ULONGLONG lastResumeTick{};
    UINT hotkeyMods{}, hotkeyVk{};
};
App* g_app{};
bool g_testHook{};
UINT g_hookMessage{};
UINT g_homeMessage{};

HICON makeTrayIcon() {
    const int size = 32;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = size;
    info.bmiHeader.biHeight = -size;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits{};
    HDC screen = GetDC(nullptr);
    HBITMAP color = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screen);
    if (!color) return LoadIconW(nullptr, IDI_APPLICATION);
    HDC dc = CreateCompatibleDC(nullptr);
    const HGDIOBJ old = SelectObject(dc, color);
    RECT all{0, 0, size, size};
    HBRUSH accent = CreateSolidBrush(RGB(0x0B, 0x6B, 0x54));
    FillRect(dc, &all, accent);
    DeleteObject(accent);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    HFONT font = CreateFontW(-22, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                             DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    const HGDIOBJ oldFont = SelectObject(dc, font);
    RECT text{0, -1, size, size - 1};
    DrawTextW(dc, L"A", 1, &text, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, oldFont);
    DeleteObject(font);
    SelectObject(dc, old);
    DeleteDC(dc);
    // 1bpp mask: all zeros => the 32bpp colour bitmap is used as-is (fully opaque).
    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO ii{TRUE, 0, 0, mask, color};
    HICON icon = CreateIconIndirect(&ii);
    if (mask) DeleteObject(mask);
    DeleteObject(color);
    return icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}

void notify(App& app, const std::wstring& title, const std::wstring& text) {
    NOTIFYICONDATAW info = app.nid;
    info.uFlags = NIF_INFO;
    info.dwInfoFlags = NIIF_WARNING;
    wcsncpy_s(info.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(info.szInfo, text.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &info);
}
void triggerCapture(App& app) {
    logEvent(L"hotkey fired");
    const HWND foreground = GetForegroundWindow();
    if (foreground && app.popup->owns(foreground)) { app.popup->hide(); return; }
    app.controller->beginCapture(foreground);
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

bool registerStoredHotkey(App& app) {
    if (!RegisterHotKey(app.host, kHotkeyId, app.hotkeyMods | MOD_NOREPEAT, app.hotkeyVk)) return false;
    app.hotkeyActive = true;
    return true;
}

void unregisterHotkey(App& app) {
    if (app.hotkeyActive) UnregisterHotKey(app.host, kHotkeyId);
    app.hotkeyActive = false;
}

void refreshAfterResume(App& app) {
    app.popup->hide();
    app.controller->onResume();
    if (app.hotkeyPaused) {
        logEvent(L"resume hotkey=paused");
        return;
    }
    unregisterHotkey(app);
    if (parseHotkey(app.config.hotkey, &app.hotkeyMods, &app.hotkeyVk) && registerStoredHotkey(app)) {
        logEvent(L"resume hotkey=active");
        return;
    }
    notify(app, L"快捷键未恢复", L"恢复后无法注册全局快捷键 " + app.config.hotkey +
                   L"。可通过托盘菜单「手动查询…」使用，或在「设置…」里更换快捷键。");
    logEvent(L"resume hotkey=inactive");
}

void showHome(App& app, HomeSection section = HomeSection::Overview) {
    if (app.home) app.home->show(section);
}

void toggleHotkey(App& app) {
    if (app.hotkeyActive) {
        unregisterHotkey(app);
        app.hotkeyPaused = true;
    } else {
        app.hotkeyPaused = false;
        if (!registerStoredHotkey(app))
            MessageBoxW(nullptr, L"快捷键仍被其他程序占用，未能启用。", L"阅读助手", MB_OK | MB_ICONWARNING);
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
    AppendMenuW(menu, MF_STRING, kMenuManual, L"手动查询…");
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
        app.popup->openManual(L"", L"", L"");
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
    if (g_testHook && g_homeMessage && msg == g_homeMessage) { showHome(app, HomeSection(w & 3)); return 0; }
    switch (msg) {
    case WM_HOTKEY:
        if (w == kHotkeyId && app.hotkeyActive) { triggerCapture(app); return 0; }
        return 0;
    case kTrayMessage:
        if (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_CONTEXTMENU) showTrayMenu(app);
        else if (LOWORD(l) == WM_LBUTTONUP || LOWORD(l) == WM_LBUTTONDBLCLK) showHome(app);
        return 0;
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

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HANDLE instanceMutex = CreateMutexW(nullptr, TRUE, L"Local\\ReadingAssistant.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(nullptr, L"阅读助手已经在运行，请查看系统托盘里的图标。", L"阅读助手", MB_OK | MB_ICONINFORMATION);
        return 0;
    }

    App app;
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
    RegisterClassExW(&wc);
    app.host = CreateWindowExW(0, kHostClass, L"ReadingAssistant", WS_OVERLAPPED, 0, 0, 0, 0,
                               nullptr, nullptr, instance, nullptr);
    if (!app.host) return 1;
    g_app = &app;

    app.controller = new Controller(app.config, app.prompts, nullptr);
    app.icon = makeTrayIcon();
    HomeHooks hooks;
    hooks.icon = app.icon;
    hooks.loadSettings = [&app]() {
        return SettingsValues{app.config.hotkey, app.config.temperature, app.config.lifecycle,
                              app.config.idleUnloadMinutes};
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
        Config next = app.config;
        next.hotkey = values.hotkey;
        next.temperature = values.temperature;
        next.lifecycle = values.lifecycle;
        next.idleUnloadMinutes = values.idleUnloadMinutes;
        if (!saveConfig(next)) {
            unregisterHotkey(app);
            app.hotkeyMods = oldMods;
            app.hotkeyVk = oldVk;
            if (wasActive) registerStoredHotkey(app);
            if (error) *error = L"无法写入配置文件，请检查磁盘权限。";
            return false;
        }
        app.config = next;
        app.controller->setTemperature(values.temperature);
        app.controller->setLifecycleMode(values.lifecycle);
        app.controller->setEcoIdleTimeoutMs(values.idleUnloadMinutes * 60000);
        logEvent(L"settings saved");
        return true;
    };
    hooks.openManual = [&app]() { if (app.popup) app.popup->openManual(L"", L"", L""); };
    hooks.hotkeyActive = [&app]() { return app.hotkeyActive; };
    hooks.toggleHotkey = [&app]() { toggleHotkey(app); };
    app.popup = new Popup(instance, app.controller);
    app.home = new HomeWindow(instance, app.controller, std::move(hooks));
    if (!app.popup->create()) {
        MessageBoxW(nullptr, L"无法创建浮窗窗口。", L"阅读助手", MB_OK | MB_ICONERROR);
        return 1;
    }
    app.controller->setNotify(app.popup->hwnd());
    app.popup->setLibraryOpener([&app]() { if (app.home) app.home->show(HomeSection::Vocabulary); });
    app.popup->setDataChanged([&app]() { if (app.home) app.home->refreshData(); });

    app.nid.cbSize = sizeof(NOTIFYICONDATAW);
    app.nid.hWnd = app.host;
    app.nid.uID = 1;
    app.nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    app.nid.uCallbackMessage = kTrayMessage;
    app.nid.hIcon = app.icon;
    wcscpy_s(app.nid.szTip, L"本地阅读助手 · 点击打开主界面");
    Shell_NotifyIconW(NIM_ADD, &app.nid);

    if (parseHotkey(app.config.hotkey, &app.hotkeyMods, &app.hotkeyVk)) {
        if (!registerStoredHotkey(app))
            notify(app, L"快捷键被占用", L"全局快捷键 " + app.config.hotkey + L" 已被其他程序占用。可通过托盘菜单「手动查询…」使用，或在托盘菜单「设置…」里修改快捷键。");
    } else {
        notify(app, L"快捷键格式无效", L"config.json 里的 hotkey 无效（示例：ctrl+alt+q）。可在托盘菜单「设置…」里修改。");
    }
    logEvent(std::wstring(L"start version=0.1 hotkey=") +
             (app.hotkeyActive ? std::wstring(app.config.hotkey) : std::wstring(L"inactive")) +
             L" model_state=" + std::to_wstring(int(app.controller->modelState())));
    g_testHook = GetEnvironmentVariableW(L"READING_ASSISTANT_TEST_HOOK", nullptr, 0) > 0;
    g_hookMessage = RegisterWindowMessageW(L"ReadingAssistant.TestHook");
    g_homeMessage = RegisterWindowMessageW(L"ReadingAssistant.Home");
    if (g_testHook) { app.popup->enableTestHook(); logEvent(L"test hook enabled"); }
    const HWINEVENTHOOK fgHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
        foregroundProc, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    app.controller->warmup();

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (fgHook) UnhookWinEvent(fgHook);
    Shell_NotifyIconW(NIM_DELETE, &app.nid);
    if (app.hotkeyActive) UnregisterHotKey(app.host, kHotkeyId);
    delete app.home;
    app.home = nullptr;
    delete app.popup;
    app.popup = nullptr;
    delete app.controller;
    app.controller = nullptr;
    if (app.icon) DestroyIcon(app.icon);
    DestroyWindow(app.host);
    g_app = nullptr;
    if (instanceMutex) CloseHandle(instanceMutex);
    logEvent(L"exit");
    return 0;
}
