#include "app/settings.h"
#include "app/config.h"
#include <commctrl.h>
#include <algorithm>
#include <cwctype>
#include <cstdlib>
#include <cwchar>

namespace reader::app {
namespace {
constexpr wchar_t kClass[] = L"ReadingAssistantSettings";
constexpr UINT kEditHotkeyId = 201;
constexpr UINT kEditTempId = 202;
constexpr UINT kSaveId = 203;
constexpr UINT kCancelId = 204;
constexpr UINT kStatusId = 205;
constexpr wchar_t kHint[] = L"快捷键示例：ctrl+alt+q、ctrl+shift+f5、win+space（至少一个修饰键）。";

std::wstring controlText(HWND h) {
    const int n = GetWindowTextLengthW(h);
    if (n <= 0) return {};
    std::wstring text(size_t(n), L'\0');
    GetWindowTextW(h, text.data(), n + 1);
    return text;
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
} // namespace

bool validateSettings(const std::wstring& hotkeyText, const std::wstring& temperatureText,
                      SettingsValues* out, std::wstring* error) {
    std::wstring hotkey;
    for (wchar_t c : hotkeyText) {
        if (!std::iswspace(c)) hotkey += c;
    }
    UINT mods = 0, vk = 0;
    if (!parseHotkey(hotkey, &mods, &vk)) {
        if (error) *error = L"快捷键格式无效：请使用至少一个修饰键加一个按键，例如 ctrl+alt+q。";
        return false;
    }
    bool ok = false;
    const double temp = parseNumber(temperatureText, &ok);
    if (!ok || temp < 0.0 || temp > 2.0) {
        if (error) *error = L"温度需为 0 到 2 之间的数字，例如 0.2。";
        return false;
    }
    if (out) {
        out->hotkey = formatHotkey(mods, vk);
        out->temperature = temp;
    }
    if (error) error->clear();
    return true;
}

SettingsWindow::SettingsWindow(HINSTANCE instance, HWND owner, Apply apply)
    : instance_(instance), owner_(owner), apply_(std::move(apply)) {}

SettingsWindow::~SettingsWindow() {
    if (hwnd_) DestroyWindow(hwnd_);
    if (font_) DeleteObject(font_);
}

int SettingsWindow::sc(int v) const { return MulDiv(v, dpi_, 96); }

bool SettingsWindow::ensureCreated() {
    if (hwnd_) return true;
    WNDCLASSEXW wc{sizeof(WNDCLASSEXW)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &SettingsWindow::proc;
    wc.hInstance = instance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);
    hwnd_ = CreateWindowExW(WS_EX_DLGMODALFRAME, kClass, L"设置 - 阅读助手",
                            WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU,
                            CW_USEDEFAULT, CW_USEDEFAULT, 480, 260, owner_, nullptr, instance_, this);
    if (!hwnd_) return false;
    dpi_ = GetDpiForWindow(hwnd_);
    if (!dpi_) dpi_ = 96;
    const int fontPx = -MulDiv(15, dpi_, 96);
    font_ = CreateFontW(fontPx, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                        DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    const DWORD editStyle = WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | WS_BORDER;
    editHotkey_ = CreateWindowExW(0, L"EDIT", L"", editStyle, 0, 0, 10, 10, hwnd_,
                                  reinterpret_cast<HMENU>(INT_PTR(kEditHotkeyId)), instance_, nullptr);
    editTemp_ = CreateWindowExW(0, L"EDIT", L"", editStyle, 0, 0, 10, 10, hwnd_,
                                reinterpret_cast<HMENU>(INT_PTR(kEditTempId)), instance_, nullptr);
    status_ = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 10, 10, hwnd_,
                              reinterpret_cast<HMENU>(INT_PTR(kStatusId)), instance_, nullptr);
    btnSave_ = CreateWindowExW(0, L"BUTTON", L"保存", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                               0, 0, 10, 10, hwnd_, reinterpret_cast<HMENU>(INT_PTR(kSaveId)), instance_, nullptr);
    btnCancel_ = CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                                 0, 0, 10, 10, hwnd_, reinterpret_cast<HMENU>(INT_PTR(kCancelId)), instance_, nullptr);
    if (!editHotkey_ || !editTemp_ || !status_ || !btnSave_ || !btnCancel_) return false;
    for (HWND child : {editHotkey_, editTemp_, status_, btnSave_, btnCancel_})
        if (font_) SendMessageW(child, WM_SETFONT, WPARAM(font_), TRUE);
    SetWindowSubclass(editHotkey_, &SettingsWindow::editProc, 1, DWORD_PTR(this));
    SetWindowSubclass(editTemp_, &SettingsWindow::editProc, 2, DWORD_PTR(this));
    layout();
    return true;
}

void SettingsWindow::layout() {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int pad = sc(18);
    const int labelW = sc(104);
    const int editW = std::max(sc(160), int(rc.right) - pad * 2 - labelW);
    const int rowH = sc(28);
    int y = pad;
    MoveWindow(editHotkey_, pad + labelW, y, editW, rowH, TRUE);
    y += rowH + sc(14);
    MoveWindow(editTemp_, pad + labelW, y, sc(110), rowH, TRUE);
    y += rowH + sc(36);
    MoveWindow(status_, pad, y, int(rc.right) - pad * 2, sc(44), TRUE);
    y = int(rc.bottom) - pad - sc(30);
    MoveWindow(btnSave_, int(rc.right) - pad - sc(180), y, sc(84), sc(30), TRUE);
    MoveWindow(btnCancel_, int(rc.right) - pad - sc(88), y, sc(84), sc(30), TRUE);
}

void SettingsWindow::save() {
    SettingsValues values;
    std::wstring error;
    if (!validateSettings(controlText(editHotkey_), controlText(editTemp_), &values, &error)) {
        error_ = true;
        SetWindowTextW(status_, error.c_str());
        InvalidateRect(status_, nullptr, TRUE);
        InvalidateRect(hwnd_, nullptr, TRUE);
        return;
    }
    if (apply_ && !apply_(values, &error)) {
        error_ = true;
        SetWindowTextW(status_, error.empty() ? L"保存失败。" : error.c_str());
        InvalidateRect(status_, nullptr, TRUE);
        InvalidateRect(hwnd_, nullptr, TRUE);
        return;
    }
    error_ = false;
    close();
}

bool SettingsWindow::open(const SettingsValues& current) {
    if (!ensureCreated()) return false;
    error_ = false;
    wchar_t temp[32];
    std::swprintf(temp, 32, L"%.2g", current.temperature);
    SetWindowTextW(editHotkey_, current.hotkey.c_str());
    SetWindowTextW(editTemp_, temp);
    SetWindowTextW(status_, L"");
    layout();
    POINT center{};
    RECT o{};
    if (owner_ && IsWindow(owner_) && GetWindowRect(owner_, &o) && o.right > o.left && o.bottom > o.top) {
        center = {o.left + (o.right - o.left) / 2, o.top + (o.bottom - o.top) / 2};
    } else {
        POINT cursor{};
        GetCursorPos(&cursor);
        MONITORINFO mi{sizeof(MONITORINFO)};
        GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &mi);
        center = {(mi.rcWork.left + mi.rcWork.right) / 2, (mi.rcWork.top + mi.rcWork.bottom) / 2};
    }
    const DWORD style = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_STYLE));
    const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtrW(hwnd_, GWL_EXSTYLE));
    RECT frame{0, 0, sc(480), sc(250)};
    AdjustWindowRectEx(&frame, style, FALSE, exStyle);
    SetWindowPos(hwnd_, HWND_TOP, center.x - (frame.right - frame.left) / 2,
                 center.y - (frame.bottom - frame.top) / 2,
                 frame.right - frame.left, frame.bottom - frame.top, SWP_SHOWWINDOW);
    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(editHotkey_);
    SendMessageW(editHotkey_, EM_SETSEL, 0, -1);
    return true;
}

void SettingsWindow::close() {
    if (hwnd_) ShowWindow(hwnd_, SW_HIDE);
}

LRESULT CALLBACK SettingsWindow::editProc(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR ref) {
    auto* self = reinterpret_cast<SettingsWindow*>(ref);
    if (msg == WM_KEYDOWN) {
        if (w == VK_ESCAPE) { self->close(); return 0; }
        if (w == VK_RETURN) {
            if (id == 1) { SetFocus(self->editTemp_); SendMessageW(self->editTemp_, EM_SETSEL, 0, -1); }
            else self->save();
            return 0;
        }
    }
    if (msg == WM_CHAR && (w == L'\r' || w == L'\n' || w == 27)) return 0;
    return DefSubclassProc(h, msg, w, l);
}

LRESULT CALLBACK SettingsWindow::proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    SettingsWindow* self{};
    if (msg == WM_NCCREATE) {
        self = reinterpret_cast<SettingsWindow*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (!self) return DefWindowProcW(hwnd, msg, w, l);
    return self->handle(msg, w, l);
}

LRESULT SettingsWindow::handle(UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
    case WM_COMMAND: {
        const UINT id = LOWORD(w);
        if (id == kSaveId) { save(); return 0; }
        if (id == kCancelId) { close(); return 0; }
        break;
    }
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd_, &ps);
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        FillRect(dc, &rc, GetSysColorBrush(COLOR_BTNFACE));
        const int pad = sc(18);
        const int labelW = sc(104);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
        HGDIOBJ old = SelectObject(dc, font_ ? font_ : GetStockObject(DEFAULT_GUI_FONT));
        RECT r1{pad, pad + sc(5), pad + labelW, pad + sc(28)};
        DrawTextW(dc, L"全局快捷键", -1, &r1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        RECT r2{pad, pad + sc(28) + sc(14) + sc(5), pad + labelW, pad + sc(28) * 2 + sc(14)};
        DrawTextW(dc, L"温度 (0–2)", -1, &r2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        RECT hint{pad, pad + sc(28) * 2 + sc(14) + sc(10), rc.right - pad, pad + sc(28) * 2 + sc(14) + sc(34)};
        SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
        DrawTextW(dc, kHint, -1, &hint, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(dc, old);
        EndPaint(hwnd_, &ps);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(w);
        if (reinterpret_cast<HWND>(l) == status_) {
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, error_ ? RGB(0xB3, 0x26, 0x1E) : RGB(0x4A, 0x56, 0x52));
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
        }
        break;
    }
    case WM_CLOSE:
        close();
        return 0;
    default: break;
    }
    return DefWindowProcW(hwnd_, msg, w, l);
}

} // namespace reader::app
