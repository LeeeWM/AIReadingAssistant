#include "app/home_window.h"
#include "app/config.h"
#include "core/selection.h"
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cstdio>
#include <cwchar>
#include <string_view>

namespace reader::app {
namespace {
constexpr wchar_t kClass[] = L"ReadingAssistantHome";
constexpr int kSideW = 212;      // logical px
constexpr int kPad = 26;
constexpr int kGap = 14;
constexpr int kHeaderH = 84;
constexpr int kTitleBarH = 40;
constexpr UINT_PTR kTickTimer = 1;
constexpr UINT_PTR kFlashTimer = 2;
constexpr UINT kEditSearch = 301;
constexpr UINT kEditNote = 302;
constexpr UINT kEditHotkey = 303;
constexpr UINT kEditTemp = 304;
constexpr UINT kEditIdle = 305;
constexpr UINT kEditHover = 306;
constexpr UINT kEditSource = 307;
constexpr UINT kEditMini = 308;
#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
constexpr DWORD DWMWA_WINDOW_CORNER_PREFERENCE = 33;
#endif

int clampInt(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

std::wstring wideText(const std::string& value) {
    try { return fromUtf8(value); } catch (...) { return {}; }
}
std::string narrowText(const std::wstring& value) {
    try { return utf8(value); } catch (...) { return {}; }
}
} // namespace

// ---------- construction ----------

HomeWindow::HomeWindow(HINSTANCE instance, Controller* controller, HomeHooks hooks)
    : instance_(instance), controller_(controller), hooks_(std::move(hooks)), theme_(readTheme()) {
    icon_ = hooks_.icon;
    std::wstring dictionaryPath;
    wchar_t overridePath[2048]{};
    const DWORD overrideLength = GetEnvironmentVariableW(L"READING_ASSISTANT_DICTIONARY", overridePath, 2048);
    if (overrideLength && overrideLength < 2048) dictionaryPath.assign(overridePath, overrideLength);
    else dictionaryPath = appDataDir() + L"\\dictionary.json";
    lexicon_.loadFile(dictionaryPath);
    speech_ = speech::bestBackend();
}

void HomeWindow::setSpeechBackend(std::shared_ptr<speech::Backend> backend) {
    if (speech_ && speech_->speaking()) speech_->stop();
    speech_ = std::move(backend);
}

bool HomeWindow::vocabAccentReading(speech::Accent accent) const {
    return speech_ && speech_->speaking() && vocabActiveAccent_ == accent;
}

void HomeWindow::speakSelectedVocab(speech::Accent accent) {
    if (vocabSel_ < 0 || vocabSel_ >= int(vocab_.size()) || !speech_) return;
    if (vocabAccentReading(accent)) {
        speech_->stop();                 // clicking the reading accent again stops it
        return;
    }
    const std::wstring word = wideText(vocab_[size_t(vocabSel_)].selected);
    if (word.empty()) return;
    vocabActiveAccent_ = accent;
    speech_->speak(word, settingsCurrent_.voice, accent);
}

void HomeWindow::drawSpeaker(HDC dc, const RECT& r, COLORREF color, bool reading) const {
    const int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    if (reading) {
        const RECT stop{cx - sc(4), cy - sc(4), cx + sc(4) + 1, cy + sc(4) + 1};
        roundBox(dc, stop, sc(2), color, color);
        return;
    }
    HBRUSH brush = CreateSolidBrush(color);
    const RECT box{cx - sc(8), cy - sc(3), cx - sc(4), cy + sc(3)};
    fillBox(dc, box, color);
    POINT cone[3] = {{cx - sc(5), cy}, {cx + sc(1), cy - sc(7)}, {cx + sc(1), cy + sc(7)}};
    const HGDIOBJ oldBrush = SelectObject(dc, brush);
    Polygon(dc, cone, 3);
    SelectObject(dc, oldBrush);
    DeleteObject(brush);
    HPEN arcPen = CreatePen(PS_SOLID, std::max(1, sc(1)), color);
    const HGDIOBJ oldArc = SelectObject(dc, arcPen);
    for (int i = 0; i < 2; ++i) {
        const int span = sc(4 + i * 4);
        const RECT box2{cx + sc(1), cy - span, cx + sc(1) + span * 2, cy + span};
        Arc(dc, box2.left, box2.top, box2.right, box2.bottom, box2.left, cy - span / 2,
            box2.left, cy + span / 2);
    }
    SelectObject(dc, oldArc);
    DeleteObject(arcPen);
}

HomeWindow::~HomeWindow() {
    destroyFonts();
    if (fieldBrush_) { DeleteObject(fieldBrush_); fieldBrush_ = nullptr; }
    if (hwnd_) { HWND h = hwnd_; hwnd_ = nullptr; DestroyWindow(h); }
}

int HomeWindow::sc(int v) const { return MulDiv(v, int(dpi_ ? dpi_ : 96), 96); }

HFONT HomeWindow::makeFont(int px, int weight) const {
    return CreateFontW(-sc(px), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
}
void HomeWindow::createFonts() {
    destroyFonts();
    fontBrand_ = makeFont(17, 700);
    fontTitle_ = makeFont(20, 600);
    fontHero_ = makeFont(22, 700);
    fontCard_ = makeFont(15, 600);
    fontBold_ = makeFont(14, 600);
    fontBody_ = makeFont(14, 400);
    fontSmall_ = makeFont(12, 400);
    fontTiny_ = makeFont(11, 400);
    for (HWND edit : {editSearch_, editNote_, editSource_, editHotkey_, editHover_, editMini_, editTemp_, editIdle_})
        if (edit) SendMessageW(edit, WM_SETFONT, WPARAM(fontBody_), TRUE);
}
void HomeWindow::destroyFonts() {
    for (HFONT* f : {&fontBrand_, &fontTitle_, &fontHero_, &fontCard_, &fontBold_, &fontBody_, &fontSmall_, &fontTiny_}) {
        if (*f) { DeleteObject(*f); *f = nullptr; }
    }
}

HomeWindow::Theme HomeWindow::readTheme() {
    DWORD light = 1, size = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    if (light) {
        return {false, RGB(0xF5, 0xF2, 0xEA), RGB(0xEE, 0xEA, 0xE0), RGB(0xFF, 0xFD, 0xF8),
                RGB(0xF4, 0xF0, 0xE6), RGB(0xE3, 0xDE, 0xD2), RGB(0x1F, 0x2A, 0x26),
                RGB(0x63, 0x72, 0x6D), RGB(0x9A, 0xA8, 0xA3), RGB(0x0B, 0x6B, 0x54),
                RGB(0xDF, 0xF0, 0xE9), RGB(0xFF, 0xFF, 0xFF), RGB(0xF4, 0xF1, 0xE8),
                RGB(0xDC, 0xD7, 0xCA), RGB(0xB3, 0x26, 0x1E), RGB(0xF8, 0xE3, 0xE1),
                RGB(0x8A, 0x5A, 0x00), RGB(0x0B, 0x6B, 0x54)};
    }
    return {true, RGB(0x14, 0x1B, 0x19), RGB(0x0F, 0x16, 0x14), RGB(0x1C, 0x26, 0x24),
            RGB(0x24, 0x31, 0x2D), RGB(0x2C, 0x3B, 0x36), RGB(0xE8, 0xED, 0xE8),
            RGB(0x9F, 0xB1, 0xAC), RGB(0x6C, 0x7E, 0x79), RGB(0x7F, 0xD9, 0xBD),
            RGB(0x1E, 0x34, 0x2E), RGB(0x06, 0x23, 0x1B), RGB(0x11, 0x19, 0x17),
            RGB(0x2C, 0x3B, 0x36), RGB(0xF2, 0xB8, 0xB5), RGB(0x3A, 0x24, 0x22),
            RGB(0xE8, 0xC0, 0x6A), RGB(0x7F, 0xD9, 0xBD)};
}

COLORREF HomeWindow::mix(COLORREF a, COLORREF b, int percent) {
    percent = clampInt(percent, 0, 100);
    const int ar = GetRValue(a), ag = GetGValue(a), ab = GetBValue(a);
    const int br = GetRValue(b), bg = GetGValue(b), bb = GetBValue(b);
    return RGB(ar + (br - ar) * percent / 100, ag + (bg - ag) * percent / 100, ab + (bb - ab) * percent / 100);
}

COLORREF HomeWindow::toneColor(home::Tone tone) const {
    switch (tone) {
    case home::Tone::Ok: return theme_.ok;
    case home::Tone::Busy: return theme_.warn;
    case home::Tone::Error: return theme_.danger;
    case home::Tone::Idle:
    default: return theme_.faint;
    }
}

home::ServiceStatus HomeWindow::serviceStatus() {
    if (!controller_) return home::ServiceStatus{L"推理服务", L"未连接", L"", L"未连接", home::Tone::Idle};
    const bool active = hooks_.hotkeyActive ? hooks_.hotkeyActive() : true;
    return home::describeService(controller_->modelState(), controller_->modelLoadMs(),
                                 controller_->lifecycleMode(), settingsCurrent_.hotkey, active,
                                 controller_->lastError());
}

bool HomeWindow::create() {
    if (hwnd_) return true;
    WNDCLASSEXW wc{sizeof(WNDCLASSEXW)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &HomeWindow::proc;
    wc.hInstance = instance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);

    UINT sysDpi = GetDpiForSystem();
    if (!sysDpi) sysDpi = 96;
    const int w = MulDiv(1060, int(sysDpi), 96), h = MulDiv(700, int(sysDpi), 96);
    MONITORINFO mi{sizeof(MONITORINFO)};
    GetMonitorInfoW(MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    const int x = mi.rcWork.left + ((mi.rcWork.right - mi.rcWork.left) - w) / 2;
    const int y = mi.rcWork.top + ((mi.rcWork.bottom - mi.rcWork.top) - h) / 2;
    hwnd_ = CreateWindowExW(WS_EX_APPWINDOW, kClass, L"阅读助手",
                            WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU,
                            x, y, w, h, owner_, nullptr, instance_, this);
    if (!hwnd_) return false;
    dpi_ = GetDpiForWindow(hwnd_);
    if (!dpi_) dpi_ = 96;
    theme_ = readTheme();
    createFonts();
    const DWORD corner = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
    if (icon_) {
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, LPARAM(icon_));
        SendMessageW(hwnd_, WM_SETICON, ICON_BIG, LPARAM(icon_));
    }
    auto makeEdit = [&](int id, DWORD style) {
        HWND e = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL | style, 0, 0, 10, 10, hwnd_,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), instance_, nullptr);
        if (e) SendMessageW(e, WM_SETFONT, WPARAM(fontBody_), TRUE);
        return e;
    };
    editSearch_ = makeEdit(kEditSearch, ES_LEFT);
    editNote_ = makeEdit(kEditNote, ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL);
    editSource_ = makeEdit(kEditSource, ES_LEFT);
    editHotkey_ = makeEdit(kEditHotkey, ES_LEFT);
    editHover_ = makeEdit(kEditHover, ES_LEFT);
    editMini_ = makeEdit(kEditMini, ES_LEFT);
    editTemp_ = makeEdit(kEditTemp, ES_LEFT);
    editIdle_ = makeEdit(kEditIdle, ES_LEFT | ES_NUMBER);
    // Own placeholder painting (no comctl32 v6 manifest needed).
    for (HWND edit : {editSearch_, editNote_, editSource_, editHotkey_, editHover_, editMini_, editTemp_, editIdle_})
        if (edit) SetWindowSubclass(edit, &HomeWindow::editSubclass, 1, DWORD_PTR(this));
    return editSearch_ && editNote_ && editSource_ && editHotkey_ && editHover_ && editMini_ &&
           editTemp_ && editIdle_;
}

LRESULT CALLBACK HomeWindow::editSubclass(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR ref) {
    auto* self = reinterpret_cast<HomeWindow*>(ref);
    if (msg == WM_PAINT) {
        const LRESULT result = DefSubclassProc(h, msg, w, l);
        if (self && GetWindowTextLengthW(h) == 0) {
            const bool search = h == self->editSearch_;
            const bool note = h == self->editNote_;
            const bool source = h == self->editSource_;
            const bool hover = h == self->editHover_;
            const bool mini = h == self->editMini_;
            const wchar_t* hint = search ? L"搜索单词或释义"
                               : note   ? L"写点笔记，例如记忆方法或例句"
                               : source ? L"可选，例如书名、文章或课程名"
                               : hover  ? L"留空即共用主快捷键"
                               : mini   ? L"默认 ctrl+m，留空关闭"
                                        : nullptr;
            if (hint) {
                if (HDC dc = GetDC(h)) {
                    RECT rc{};
                    GetClientRect(h, &rc);
                    rc.left += self->sc(2);
                    if (note) rc.top += self->sc(1);
                    const int saved = SaveDC(dc);
                    SetBkMode(dc, TRANSPARENT);
                    SetTextColor(dc, self->theme_.faint);
                    const HGDIOBJ old = SelectObject(dc, self->fontBody_);
                    DrawTextW(dc, hint, -1, &rc,
                              (note ? (DT_LEFT | DT_TOP | DT_WORDBREAK) : (DT_LEFT | DT_VCENTER | DT_SINGLELINE)) |
                                  DT_NOPREFIX | DT_END_ELLIPSIS);
                    SelectObject(dc, old);
                    RestoreDC(dc, saved);
                    ReleaseDC(h, dc);
                }
            }
        }
        return result;
    }
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(h, &HomeWindow::editSubclass, 1);
    return DefSubclassProc(h, msg, w, l);
}

void HomeWindow::show(HomeSection section) {
    if (!create()) return;
    goTo(section);
    if (!IsWindowVisible(hwnd_)) {
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        SetTimer(hwnd_, kTickTimer, 1000, nullptr);
    } else if (IsIconic(hwnd_)) {
        ShowWindow(hwnd_, SW_RESTORE);
    }
    SetForegroundWindow(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void HomeWindow::hide() {
    if (!hwnd_) return;
    if (speech_ && speech_->speaking()) speech_->stop();   // a hidden window must not keep talking
    KillTimer(hwnd_, kTickTimer);
    KillTimer(hwnd_, kFlashTimer);
    ShowWindow(hwnd_, SW_HIDE);
}

bool HomeWindow::visible() const { return hwnd_ && IsWindowVisible(hwnd_) && !IsIconic(hwnd_); }

void HomeWindow::refreshData() {
    if (controller_) {
        if (auto* store = controller_->store()) {
            storeSettings_ = store->settings();
            cacheUsage_ = store->cacheUsage();
            vocab_ = store->vocabulary();
            history_ = store->history();
            lookedUp_ = store->lookedUp();
        }
    }
    if (hooks_.loadSettings) settingsCurrent_ = hooks_.loadSettings();
    // 欧路词典 index: only its two entry counts are needed here (status line of the card).
    if (!eudic_.loaded()) eudic_.open(dictionary::EudicIndex::defaultPath());
    eudicEtymology_ = eudic_.entryCount(dictionary::EudicSource::Etymology);
    eudicComprehensive_ = eudic_.entryCount(dictionary::EudicSource::Comprehensive);
    applySearchFilter();
    if (vocabSel_ >= int(vocab_.size())) vocabSel_ = vocab_.empty() ? -1 : int(vocab_.size()) - 1;
    if (vocabSel_ < 0 && !vocab_.empty()) vocabSel_ = int(filtered_.empty() ? 0 : filtered_.front());
    if (historySel_ >= int(history_.size())) historySel_ = history_.empty() ? -1 : int(history_.size()) - 1;
    if (historySel_ < 0 && !history_.empty()) historySel_ = 0;
    if (section_ == HomeSection::Vocabulary) { loadNoteFromSelection(); loadSourceFromSelection(); }
    if (hwnd_ && IsWindowVisible(hwnd_)) InvalidateRect(hwnd_, nullptr, FALSE);
}

// ---------- GDI helpers ----------

void HomeWindow::fillBox(HDC dc, const RECT& r, COLORREF color) const {
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &r, brush);
    DeleteObject(brush);
}
void HomeWindow::roundBox(HDC dc, const RECT& r, int radius, COLORREF fill, COLORREF border) const {
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    const HGDIOBJ oldBrush = SelectObject(dc, brush), oldPen = SelectObject(dc, pen);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius * 2, radius * 2);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}
void HomeWindow::circle(HDC dc, int cx, int cy, int radius, COLORREF fill) const {
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, fill);
    const HGDIOBJ oldBrush = SelectObject(dc, brush), oldPen = SelectObject(dc, pen);
    Ellipse(dc, cx - radius, cy - radius, cx + radius + 1, cy + radius + 1);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}
void HomeWindow::line(HDC dc, int x1, int y1, int x2, int y2, COLORREF color, int width) const {
    HPEN pen = CreatePen(PS_SOLID, width, color);
    const HGDIOBJ old = SelectObject(dc, pen);
    MoveToEx(dc, x1, y1, nullptr);
    LineTo(dc, x2, y2);
    SelectObject(dc, old);
    DeleteObject(pen);
}
void HomeWindow::text(HDC dc, HFONT font, const std::wstring& value, const RECT& r, COLORREF color, UINT flags) const {
    if (value.empty()) return;
    const HGDIOBJ old = SelectObject(dc, font ? font : GetStockObject(DEFAULT_GUI_FONT));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    RECT rr = r;
    DrawTextW(dc, value.c_str(), int(value.size()), &rr, flags | DT_NOPREFIX);
    SelectObject(dc, old);
}
int HomeWindow::textWidth(HDC dc, HFONT font, const std::wstring& value) const {
    if (value.empty()) return 0;
    const HGDIOBJ old = SelectObject(dc, font);
    SIZE size{};
    GetTextExtentPoint32W(dc, value.c_str(), int(value.size()), &size);
    SelectObject(dc, old);
    return int(size.cx);
}
int HomeWindow::wrappedHeight(HDC dc, HFONT font, const std::wstring& value, int width) const {
    if (value.empty()) return 0;
    const HGDIOBJ old = SelectObject(dc, font);
    RECT r{0, 0, width, 0};
    DrawTextW(dc, value.c_str(), int(value.size()), &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, old);
    return int(r.bottom);
}
int HomeWindow::drawWrapped(HDC dc, HFONT font, const std::wstring& value, int x, int top, int width, COLORREF color) const {
    if (value.empty()) return 0;
    const int h = wrappedHeight(dc, font, value, width);
    if (h <= 0) return 0;
    text(dc, font, value, RECT{x, top, x + width, top + h}, color, DT_WORDBREAK);
    return h;
}
void HomeWindow::card(HDC dc, const RECT& r) const {
    roundBox(dc, r, sc(14), theme_.card, theme_.border);
}
void HomeWindow::fieldBox(HDC dc, const RECT& r, bool focused) const {
    roundBox(dc, r, sc(9), theme_.field, focused ? theme_.accent : theme_.fieldBorder);
}
int HomeWindow::chip(HDC dc, int x, int y, const std::wstring& label, COLORREF bg, COLORREF fg) const {
    const int h = sc(20);
    const int w = textWidth(dc, fontTiny_, label) + sc(14);
    RECT r{x, y, x + w, y + h};
    roundBox(dc, r, h / 2, bg, bg);
    text(dc, fontTiny_, label, r, fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    return w;
}
void HomeWindow::drawNavIcon(HDC dc, int kind, int cx, int cy, COLORREF color) const {
    switch (kind) {
    case 0: { // overview: 2x2 tiles
        const int s = sc(6), g = sc(3);
        for (int i = 0; i < 4; ++i) {
            const int x = cx - s - g / 2 + (i % 2) * (s + g);
            const int y = cy - s - g / 2 + (i / 2) * (s + g);
            roundBox(dc, RECT{x, y, x + s, y + s}, sc(2), color, color);
        }
        break;
    }
    case 1: { // vocabulary: bookmark ribbon
        const int w = sc(5), h = sc(7), notch = sc(3);
        POINT pts[5] = {{cx - w, cy - h}, {cx + w, cy - h}, {cx + w, cy + h},
                        {cx, cy + h - notch}, {cx - w, cy + h}};
        HBRUSH brush = CreateSolidBrush(color);
        HPEN pen = CreatePen(PS_SOLID, 1, color);
        const HGDIOBJ ob = SelectObject(dc, brush), op = SelectObject(dc, pen);
        Polygon(dc, pts, 5);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(brush);
        DeleteObject(pen);
        break;
    }
    case 2: { // history: clock
        const int r = sc(7);
        HPEN pen = CreatePen(PS_SOLID, 2, color);
        const HGDIOBJ op = SelectObject(dc, pen);
        const HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
        Ellipse(dc, cx - r, cy - r, cx + r + 1, cy + r + 1);
        MoveToEx(dc, cx, cy, nullptr);
        LineTo(dc, cx, cy - sc(4));
        MoveToEx(dc, cx, cy, nullptr);
        LineTo(dc, cx + sc(3), cy + sc(1));
        SelectObject(dc, op);
        SelectObject(dc, ob);
        DeleteObject(pen);
        break;
    }
    case 3: { // settings: sliders
        HPEN pen = CreatePen(PS_SOLID, 2, color);
        const HGDIOBJ op = SelectObject(dc, pen);
        MoveToEx(dc, cx - sc(7), cy - sc(4), nullptr);
        LineTo(dc, cx + sc(7), cy - sc(4));
        MoveToEx(dc, cx - sc(7), cy + sc(4), nullptr);
        LineTo(dc, cx + sc(7), cy + sc(4));
        SelectObject(dc, op);
        DeleteObject(pen);
        circle(dc, cx + sc(2), cy - sc(4), sc(3), color);
        circle(dc, cx - sc(2), cy + sc(4), sc(3), color);
        break;
    }
    default: break;
    }
}
void HomeWindow::drawEmptyState(HDC dc, const RECT& view, const std::wstring& title, const std::wstring& hint) const {
    const int cx = (view.left + view.right) / 2;
    const int cy = (view.top + view.bottom) / 2;
    const int width = std::max(sc(80), int(view.right - view.left) - sc(40));
    RECT t{cx - width / 2, cy - sc(34), cx + width / 2, cy - sc(6)};
    text(dc, fontCard_, title, t, theme_.muted, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (!hint.empty()) {
        RECT h{cx - width / 2, cy - sc(2), cx + width / 2, cy + sc(46)};
        text(dc, fontSmall_, hint, h, theme_.faint, DT_CENTER | DT_WORDBREAK);
    }
}

// ---------- custom controls ----------

void HomeWindow::addHit(const RECT& r, int cmd, int data) {
    hits_.push_back(Hit{r, cmd, data});
}
int HomeWindow::hitIndexAt(POINT pt) const {
    for (int i = int(hits_.size()) - 1; i >= 0; --i) {
        if (PtInRect(&hits_[size_t(i)].r, pt)) return i;
    }
    return -1;
}
bool HomeWindow::button(HDC dc, const RECT& r, const std::wstring& label, int cmd, ButtonKind kind, bool enabled, int data) {
    const bool hover = enabled && mouseInside_ && PtInRect(&r, mouse_);
    const bool pressed = hover && pressed_ && pressedCmd_ == cmd && pressedData_ == data;
    COLORREF fill = theme_.card, border = theme_.border, fg = theme_.ink;
    switch (kind) {
    case BtnPrimary: fill = border = theme_.accent; fg = theme_.onAccent; break;
    case BtnSecondary: fill = hover ? theme_.hover : theme_.card;
        border = hover ? mix(theme_.border, theme_.ink, 28) : theme_.border; fg = theme_.ink; break;
    case BtnGhost: fill = hover ? theme_.hover : theme_.card; border = fill; fg = theme_.danger; break;
    case BtnDanger: fill = hover ? theme_.dangerSoft : theme_.card;
        border = hover ? theme_.danger : theme_.border; fg = theme_.danger; break;
    }
    if (!enabled) { fill = theme_.field; border = theme_.fieldBorder; fg = theme_.faint; }
    if (pressed) fill = mix(fill, fg, 24);
    else if (hover) fill = mix(fill, fg, 9);
    roundBox(dc, r, sc(9), fill, border);
    text(dc, fontBold_, label, r, fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (enabled) addHit(r, cmd, data);
    return hover;
}
void HomeWindow::toggleSwitch(HDC dc, const RECT& r, bool on, int cmd) {
    const bool hover = mouseInside_ && PtInRect(&r, mouse_);
    COLORREF fill = on ? theme_.accent : (hover ? theme_.hover : theme_.field);
    if (on && hover) fill = mix(fill, theme_.ink, 12);
    roundBox(dc, r, (r.bottom - r.top) / 2, fill, on ? fill : theme_.fieldBorder);
    const int knobR = (r.bottom - r.top) / 2 - sc(3);
    const int cy = (r.top + r.bottom) / 2;
    const int cx = on ? r.right - sc(1) - sc(3) - knobR : r.left + sc(1) + sc(3) + knobR;
    circle(dc, cx, cy, knobR, on ? theme_.onAccent : (hover ? theme_.muted : theme_.faint));
    addHit(r, cmd, -1);
}
int HomeWindow::clampedScroll(int area) const {
    return clampInt(scroll_[area], 0, std::max(0, maxScroll_[area]));
}
void HomeWindow::drawScrollbar(HDC dc, int area, const RECT& track, int viewH, int contentH) {
    maxScroll_[area] = std::max(0, contentH - viewH);
    if (scroll_[area] > maxScroll_[area]) scroll_[area] = maxScroll_[area];
    if (scroll_[area] < 0) scroll_[area] = 0;
    if (maxScroll_[area] <= 0 || viewH <= 0) return;
    const int trackH = track.bottom - track.top;
    const int maxS = maxScroll_[area];
    const int thumbH = std::max(sc(30), int(static_cast<long long>(trackH) * viewH / contentH));
    const int top = track.top + int(static_cast<long long>(trackH - thumbH) * scroll_[area] / maxS);
    RECT t{track.left, top, track.right, top + thumbH};
    const bool hot = (mouseInside_ && PtInRect(&t, mouse_)) || dragArea_ == area;
    const COLORREF fill = hot ? theme_.muted : mix(theme_.border, theme_.faint, 55);
    roundBox(dc, t, (track.right - track.left) / 2, fill, fill);
    thumb_[area] = t;
    track_[area] = track;
}

// ---------- painting ----------

void HomeWindow::paint(HDC target) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int w = rc.right, h = rc.bottom;
    if (w <= 0 || h <= 0) return;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bmp = CreateCompatibleBitmap(target, w, h);
    if (!dc || !bmp) {
        if (bmp) DeleteObject(bmp);
        if (dc) DeleteDC(dc);
        return;
    }
    const HGDIOBJ oldBmp = SelectObject(dc, bmp);
    theme_ = readTheme();
    if (fieldBrush_ && fieldBrushColor_ != theme_.field) { DeleteObject(fieldBrush_); fieldBrush_ = nullptr; }
    if (!fieldBrush_) { fieldBrush_ = CreateSolidBrush(theme_.field); fieldBrushColor_ = theme_.field; }
    hits_.clear();
    showSearch_ = showNote_ = showSource_ = showHotkey_ = showHover_ = showMini_ = showTemp_ = showIdle_ = false;
    idleEnabled_ = true;
    rSearch_ = rNote_ = rSource_ = rHotkey_ = rHover_ = rMini_ = rTemp_ = rIdle_ = RECT{0, 0, 0, 0};
    listView_ = detailView_ = RECT{0, 0, 0, 0};
    for (int i = 0; i < ScrollAreaCount; ++i) { thumb_[i] = track_[i] = RECT{0, 0, 0, 0}; }

    fillBox(dc, rc, theme_.bg);
    const RECT side{0, 0, sc(kSideW), h};
    fillBox(dc, side, theme_.sidebar);
    drawSidebar(dc, side);
    line(dc, sc(kSideW), 0, sc(kSideW), h, theme_.border, 1);
    const RECT content{sc(kSideW), 0, w, h};
    drawHeader(dc, content);
    switch (section_) {
    case HomeSection::Vocabulary: drawVocabulary(dc, content); break;
    case HomeSection::History: drawHistory(dc, content); break;
    case HomeSection::Settings: drawSettings(dc, content); break;
    case HomeSection::Overview:
    default: drawOverview(dc, content); break;
    }
    drawWindowButtons(dc, rc);
    syncEdits();

    BitBlt(target, 0, 0, w, h, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
}

void HomeWindow::syncEdits() {
    auto sync = [&](HWND edit, const RECT& r, bool show, bool enabled) {
        if (!edit) return;
        if (show) {
            RECT cur{};
            GetWindowRect(edit, &cur);
            MapWindowPoints(nullptr, hwnd_, reinterpret_cast<POINT*>(&cur), 2);
            if (cur.left != r.left || cur.top != r.top || cur.right != r.right || cur.bottom != r.bottom)
                SetWindowPos(edit, nullptr, r.left, r.top, std::max(1, int(r.right - r.left)),
                             std::max(1, int(r.bottom - r.top)), SWP_NOZORDER | SWP_NOACTIVATE);
            EnableWindow(edit, enabled ? TRUE : FALSE);
            if (!IsWindowVisible(edit)) ShowWindow(edit, SW_SHOWNA);
        } else if (IsWindowVisible(edit)) {
            ShowWindow(edit, SW_HIDE);
        }
    };
    sync(editSearch_, rSearch_, showSearch_, true);
    sync(editNote_, rNote_, showNote_, true);
    sync(editSource_, rSource_, showSource_, true);
    sync(editHotkey_, rHotkey_, showHotkey_, true);
    sync(editHover_, rHover_, showHover_, true);
    sync(editMini_, rMini_, showMini_, true);
    sync(editTemp_, rTemp_, showTemp_, true);
    sync(editIdle_, rIdle_, showIdle_, idleEnabled_);
}

void HomeWindow::drawSidebar(HDC dc, const RECT& side) {
    const int w = side.right;
    const RECT mark{sc(18), sc(22), sc(18) + sc(36), sc(22) + sc(36)};
    roundBox(dc, mark, sc(10), theme_.accent, theme_.accent);
    text(dc, fontBrand_, L"A", mark, theme_.onAccent, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    text(dc, fontBrand_, L"阅读助手", RECT{sc(64), sc(20), w - sc(8), sc(42)}, theme_.ink, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    text(dc, fontSmall_, L"本地划词释义", RECT{sc(64), sc(43), w - sc(8), sc(60)}, theme_.muted, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

    struct NavItem { HomeSection section; int cmd; const wchar_t* label; int icon; };
    const NavItem nav[] = {
        {HomeSection::Overview, CmdNavOverview, L"概览", 0},
        {HomeSection::Vocabulary, CmdNavVocabulary, L"生词本", 1},
        {HomeSection::History, CmdNavHistory, L"历史", 2},
        {HomeSection::Settings, CmdNavSettings, L"设置", 3},
    };
    int y = sc(92);
    const int itemH = sc(42);
    for (const auto& item : nav) {
        const RECT r{sc(12), y, w - sc(12), y + itemH};
        const bool active = section_ == item.section;
        const bool hover = mouseInside_ && PtInRect(&r, mouse_);
        if (active) roundBox(dc, r, sc(10), theme_.accentSoft, theme_.accentSoft);
        else if (hover) roundBox(dc, r, sc(10), theme_.hover, theme_.hover);
        const COLORREF fg = active ? theme_.accent : (hover ? theme_.ink : theme_.muted);
        drawNavIcon(dc, item.icon, r.left + sc(22), (r.top + r.bottom) / 2, fg);
        text(dc, active ? fontBold_ : fontBody_, item.label,
             RECT{r.left + sc(42), r.top, r.right - sc(10), r.bottom}, fg, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        if (item.section == HomeSection::Vocabulary && !vocab_.empty()) {
            text(dc, fontSmall_, std::to_wstring(vocab_.size()),
                 RECT{r.left + sc(120), r.top, r.right - sc(14), r.bottom},
                 active ? theme_.accent : theme_.faint, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
        addHit(r, item.cmd);
        y += itemH + sc(4);
    }

    const home::ServiceStatus status = serviceStatus();
    const int cardTop = side.bottom - sc(118);
    const RECT hk{sc(12), cardTop, w - sc(12), cardTop + sc(60)};
    const bool activeHotkey = hooks_.hotkeyActive ? hooks_.hotkeyActive() : true;
    const bool hot = mouseInside_ && PtInRect(&hk, mouse_);
    roundBox(dc, hk, sc(12), hot ? theme_.hover : theme_.card, theme_.border);
    text(dc, fontSmall_, activeHotkey ? L"全局取词" : L"全局取词 · 已暂停",
         RECT{hk.left + sc(14), hk.top + sc(8), hk.right - sc(8), hk.top + sc(26)},
         activeHotkey ? theme_.muted : theme_.warn, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    const std::wstring keyText = home::hotkeyDisplay(settingsCurrent_.hotkey);
    text(dc, fontBold_, keyText.empty() ? std::wstring(L"—") : keyText,
         RECT{hk.left + sc(14), hk.top + sc(28), hk.right - sc(8), hk.top + sc(50)},
         activeHotkey ? theme_.accent : theme_.muted, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    addHit(hk, CmdNavSettings);

    const int sy = cardTop + sc(60) + sc(16);
    circle(dc, sc(24), sy + sc(9), sc(4), toneColor(status.tone));
    text(dc, fontSmall_, status.sidebar, RECT{sc(36), sy, w - sc(10), sy + sc(20)},
         theme_.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

void HomeWindow::drawHeader(HDC dc, const RECT& content) {
    const wchar_t* title = L"概览";
    const wchar_t* subtitle = L"本地推理，不联网、不保存阅读正文";
    switch (section_) {
    case HomeSection::Vocabulary: title = L"生词本"; subtitle = L"收藏过的词与短语，可写备注、导出 CSV"; break;
    case HomeSection::History: title = L"历史"; subtitle = L"按需开启，默认不保存查询历史"; break;
    case HomeSection::Settings: title = L"设置"; subtitle = L"快捷键、生成参数与模型运行方式"; break;
    case HomeSection::Overview:
    default: break;
    }
    const int x = content.left + sc(kPad);
    text(dc, fontTitle_, title, RECT{x, sc(20), content.right - sc(120), sc(52)}, theme_.ink,
         DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    text(dc, fontSmall_, subtitle, RECT{x, sc(52), content.right - sc(120), sc(70)}, theme_.muted,
         DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (section_ != HomeSection::Settings && !flash_.empty() && GetTickCount64() < flashUntil_) {
        text(dc, fontSmall_, flash_, RECT{content.right - sc(400), sc(52), content.right - sc(110), sc(70)},
             flashError_ ? theme_.danger : theme_.accent, DT_RIGHT | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
}

void HomeWindow::drawWindowButtons(HDC dc, const RECT& client) {
    const int bw = sc(46), bh = sc(34);
    const RECT closeR{client.right - bw, 0, client.right, bh};
    const RECT minR{client.right - 2 * bw, 0, client.right - bw, bh};
    const bool hoverClose = mouseInside_ && PtInRect(&closeR, mouse_);
    const bool hoverMin = mouseInside_ && PtInRect(&minR, mouse_);
    if (hoverClose) roundBox(dc, closeR, sc(8), RGB(0xC4, 0x2B, 0x1C), RGB(0xC4, 0x2B, 0x1C));
    else if (hoverMin) roundBox(dc, minR, sc(8), theme_.hover, theme_.hover);
    const COLORREF gClose = hoverClose ? RGB(255, 255, 255) : theme_.muted;
    const COLORREF gMin = hoverMin ? theme_.ink : theme_.muted;
    {
        const int cx = (closeR.left + closeR.right) / 2, cy = (closeR.top + closeR.bottom) / 2, s = sc(5);
        line(dc, cx - s, cy - s, cx + s, cy + s, gClose, sc(1) + 1);
        line(dc, cx + s, cy - s, cx - s, cy + s, gClose, sc(1) + 1);
    }
    {
        const int cx = (minR.left + minR.right) / 2, cy = (minR.top + minR.bottom) / 2, s = sc(5);
        line(dc, cx - s, cy, cx + s, cy, gMin, sc(1) + 1);
    }
    addHit(closeR, CmdClose);
    addHit(minR, CmdMinimize);
}

void HomeWindow::drawOverview(HDC dc, const RECT& area) {
    const int x = area.left + sc(kPad), right = area.right - sc(kPad), cw = right - x;
    int y = area.top + sc(kHeaderH);

    // --- service card ---
    const int cardH = sc(112);
    const RECT c1{x, y, right, y + cardH};
    card(dc, c1);
    const home::ServiceStatus status = serviceStatus();
    circle(dc, x + sc(26), c1.top + sc(30), sc(5), toneColor(status.tone));
    text(dc, fontSmall_, status.caption, RECT{x + sc(42), c1.top + sc(14), right - sc(20), c1.top + sc(32)},
         theme_.muted, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    text(dc, fontTitle_, status.title, RECT{x + sc(42), c1.top + sc(34), x + sc(42) + sc(420), c1.top + sc(68)},
         theme_.ink, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    text(dc, fontSmall_, status.detail, RECT{x + sc(42), c1.top + sc(78), right - sc(22), c1.top + sc(98)},
         status.tone == home::Tone::Error ? theme_.danger : theme_.muted,
         DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

    const int btnH = sc(34), btnY = c1.top + sc(24);
    const int wManual = sc(92), wModel = sc(96);
    const int xManual = right - sc(20) - wManual;
    const int xModel = xManual - sc(10) - wModel;
    const ModelState state = controller_ ? controller_->modelState() : ModelState::Stopped;
    button(dc, RECT{xManual, btnY, xManual + wManual, btnY + btnH}, L"迷你查词", CmdManual, BtnSecondary);
    if (state == ModelState::Ready || state == ModelState::Loading)
        button(dc, RECT{xModel, btnY, xModel + wModel, btnY + btnH},
               state == ModelState::Loading ? L"停止加载" : L"卸载模型", CmdUnloadModel, BtnSecondary);
    else
        button(dc, RECT{xModel, btnY, xModel + wModel, btnY + btnH}, L"加载模型", CmdLoadModel, BtnSecondary);

    // --- stat tiles: three equal widths, 12 px apart ---
    const int tileGap = sc(12);
    y = c1.bottom + tileGap;
    const home::TileRow row = home::overviewTiles(x, right, y, sc(88), tileGap);
    const RECT* tiles = row.tiles;
    auto tile = [&](const RECT& r, const std::wstring& caption, const std::wstring& main,
                    const std::wstring& sub, HFONT mainFont, COLORREF mainColor, int cmd) {
        const bool hover = mouseInside_ && PtInRect(&r, mouse_);
        roundBox(dc, r, sc(14), hover ? theme_.hover : theme_.card, theme_.border);
        text(dc, fontSmall_, caption, RECT{r.left + sc(18), r.top + sc(12), r.right - sc(14), r.top + sc(30)},
             theme_.muted, DT_LEFT | DT_SINGLELINE);
        text(dc, mainFont, main, RECT{r.left + sc(18), r.top + sc(32), r.right - sc(14), r.top + sc(62)},
             mainColor, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        text(dc, fontSmall_, sub, RECT{r.left + sc(18), r.top + sc(62), r.right - sc(14), r.top + sc(80)},
             theme_.faint, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        addHit(r, cmd);
    };
    tile(tiles[0], L"生词本", std::to_wstring(vocab_.size()),
         vocab_.empty() ? std::wstring(L"划词后点「收藏」") : std::wstring(L"查看全部 ›"),
         fontHero_, theme_.ink, CmdNavVocabulary);
    tile(tiles[1], L"查询历史",
         storeSettings_.historyEnabled ? std::to_wstring(history_.size()) : std::wstring(L"—"),
         storeSettings_.historyEnabled ? std::wstring(L"查看记录 ›") : std::wstring(L"未开启 · 点击设置 ›"),
         fontHero_, storeSettings_.historyEnabled ? theme_.ink : theme_.faint, CmdNavHistory);
    std::wstring dictDetail;
    const std::wstring dictMain = home::dictionaryStatus(lexicon_, &dictDetail);
    tile(tiles[2], L"离线词典", dictMain, dictDetail, fontCard_,
         lexicon_.size() > 0 ? theme_.ink : theme_.muted, CmdNavSettings);

    // --- how-to card: only until the first lookup succeeded ---
    int rowBottom = tiles[0].bottom;
    if (home::showHowTo(lookedUp_, history_.size(), vocab_.size())) {
        y = tiles[0].bottom + tileGap;
        const RECT c3{x, y, right, y + sc(158)};
        card(dc, c3);
        text(dc, fontCard_, L"怎么用", RECT{x + sc(22), c3.top + sc(14), right - sc(20), c3.top + sc(36)},
             theme_.ink, DT_LEFT | DT_SINGLELINE);
        text(dc, fontBody_, home::howToHeadline(settingsCurrent_.hotkey),
             RECT{x + sc(22), c3.top + sc(42), right - sc(22), c3.top + sc(66)}, theme_.ink,
             DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        const int colGap = sc(18);
        const int colW = (cw - sc(44) - 2 * colGap) / 3;
        const std::wstring keyLabel = home::hotkeyDisplay(settingsCurrent_.hotkey);
        struct Step { std::wstring title; std::wstring desc; };
        const Step steps[3] = {
            {L"选中文字", L"在网页、PDF 或 EPUB 里划选单词或句子"},
            {keyLabel.empty() ? std::wstring(L"按快捷键") : keyLabel, L"按下全局快捷键，浮窗会出现在选区旁边"},
            {L"查看与收藏", L"切换模式、分析整句，或收藏进生词本"},
        };
        for (int i = 0; i < 3; ++i) {
            const int colX = x + sc(22) + i * (colW + colGap);
            const int ccx = colX + sc(13), ccy = c3.top + sc(96);
            circle(dc, ccx, ccy, sc(13), theme_.accentSoft);
            text(dc, fontBold_, std::to_wstring(i + 1), RECT{ccx - sc(13), ccy - sc(13), ccx + sc(13), ccy + sc(13)},
                 theme_.accent, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            text(dc, fontBold_, steps[i].title, RECT{colX + sc(34), ccy - sc(11), colX + colW, ccy + sc(11)},
                 theme_.ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            text(dc, fontSmall_, steps[i].desc, RECT{colX, c3.top + sc(118), colX + colW, c3.top + sc(152)},
                 theme_.muted, DT_LEFT | DT_WORDBREAK);
        }
        rowBottom = c3.bottom;
    }

    // --- recent vocabulary ---
    const int ry = rowBottom + sc(kGap);
    const int bottom = area.bottom - sc(kPad);
    if (bottom - ry >= sc(92)) {
        const RECT c4{x, ry, right, bottom};
        card(dc, c4);
        text(dc, fontCard_, L"最近收藏", RECT{x + sc(22), c4.top + sc(12), right - sc(20), c4.top + sc(34)},
             theme_.ink, DT_LEFT | DT_SINGLELINE);
        if (vocab_.empty()) {
            text(dc, fontSmall_, L"还没有收藏。划词后在浮窗里点「收藏」，就会出现在这里。",
                 RECT{x + sc(22), c4.top + sc(44), right - sc(22), c4.top + sc(66)},
                 theme_.muted, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        } else {
            int rowY = c4.top + sc(42);
            const int rowH = sc(34);
            for (int i = 0; i < int(vocab_.size()) && i < 4; ++i) {
                if (rowY + rowH > c4.bottom - sc(6)) break;
                const RECT r{x + sc(12), rowY, right - sc(12), rowY + rowH};
                const bool hover = mouseInside_ && PtInRect(&r, mouse_);
                if (hover) roundBox(dc, r, sc(8), theme_.hover, theme_.hover);
                const auto& e = vocab_[size_t(i)];
                text(dc, fontBold_, wideText(e.selected), RECT{r.left + sc(10), r.top, r.left + sc(170), r.bottom},
                     theme_.ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                text(dc, fontSmall_, home::firstLine(e.answer), RECT{r.left + sc(176), r.top, r.right - sc(10), r.bottom},
                     theme_.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                addHit(r, CmdVocabItem, i);
                rowY += rowH;
            }
        }
    }
}

void HomeWindow::drawVocabulary(HDC dc, const RECT& area) {
    const int x = area.left + sc(kPad), right = area.right - sc(kPad), cw = right - x;
    int y = area.top + sc(kHeaderH);
    const int tbH = sc(34);

    // toolbar: search field + count + actions
    const RECT search{x, y, x + sc(280), y + tbH};
    fieldBox(dc, search, focusedEdit_ == kEditSearch);
    rSearch_ = RECT{search.left + sc(10), search.top + sc(7), search.right - sc(10), search.bottom - sc(6)};
    showSearch_ = true;
    const std::wstring query = editText(editSearch_);
    const std::wstring count = query.empty()
        ? L"共 " + std::to_wstring(vocab_.size()) + L" 条"
        : L"筛选出 " + std::to_wstring(filtered_.size()) + L" / " + std::to_wstring(vocab_.size()) + L" 条";
    text(dc, fontSmall_, count, RECT{search.right + sc(14), y, search.right + sc(200), y + tbH},
         theme_.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    const RECT clearR{right - sc(64), y, right, y + tbH};
    const RECT exportR{clearR.left - sc(10) - sc(92), y, clearR.left - sc(10), y + tbH};
    button(dc, exportR, L"导出 CSV", CmdExport, BtnSecondary);
    button(dc, clearR, L"清空", CmdClear, BtnSecondary, !vocab_.empty());

    // panels
    const int panelTop = y + tbH + sc(12);
    const int panelBottom = area.bottom - sc(kPad);
    const int gap = sc(14);
    const int listW = int(static_cast<long long>(cw - gap) * 42 / 100);
    const RECT listCard{x, panelTop, x + listW, panelBottom};
    const RECT detailCard{x + listW + gap, panelTop, right, panelBottom};
    card(dc, listCard);
    card(dc, detailCard);

    // list
    const int listPad = sc(6);
    listView_ = RECT{listCard.left + listPad, listCard.top + listPad, listCard.right - sc(8), listCard.bottom - listPad};
    const int rowH = sc(64);
    const int viewH = listView_.bottom - listView_.top;
    const int contentH = int(filtered_.size()) * rowH + sc(8);
    const int listScroll = clampedScroll(ScrollVocabList);
    if (filtered_.empty()) {
        if (vocab_.empty()) drawEmptyState(dc, listView_, L"还没有收藏的词", L"划词查询后，在浮窗里点「收藏」，就会出现在这里");
        else drawEmptyState(dc, listView_, L"没有匹配的词", L"换个关键词试试");
    } else {
        const int saved = SaveDC(dc);
        IntersectClipRect(dc, listView_.left, listView_.top, listView_.right, listView_.bottom);
        int rowTop = listView_.top + sc(4) - listScroll;
        for (size_t k = 0; k < filtered_.size(); ++k) {
            const RECT r{listView_.left + sc(4), rowTop, listView_.right - sc(4), rowTop + rowH - sc(4)};
            rowTop += rowH;
            if (r.bottom < listView_.top || r.top > listView_.bottom) continue;
            const int src = int(filtered_[k]);
            const auto& e = vocab_[size_t(src)];
            const bool selected = src == vocabSel_;
            const bool hover = mouseInside_ && PtInRect(&r, mouse_);
            if (selected) roundBox(dc, r, sc(10), theme_.accentSoft, theme_.accentSoft);
            else if (hover) roundBox(dc, r, sc(10), theme_.hover, theme_.hover);
            text(dc, fontBold_, wideText(e.selected), RECT{r.left + sc(12), r.top + sc(8), r.right - sc(78), r.top + sc(30)},
                 selected ? theme_.accent : theme_.ink, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            text(dc, fontTiny_, home::shortDate(e.created), RECT{r.right - sc(76), r.top + sc(10), r.right - sc(12), r.top + sc(28)},
                 theme_.faint, DT_RIGHT | DT_SINGLELINE | DT_END_ELLIPSIS);
            text(dc, fontSmall_, home::firstLine(e.answer), RECT{r.left + sc(12), r.top + sc(34), r.right - sc(12), r.top + sc(54)},
                 theme_.muted, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            addHit(r, CmdVocabItem, src);
        }
        RestoreDC(dc, saved);
    }
    drawScrollbar(dc, ScrollVocabList,
                  RECT{listCard.right - sc(12), listCard.top + sc(10), listCard.right - sc(6), listCard.bottom - sc(10)},
                  viewH, contentH);

    // detail
    if (vocabSel_ < 0 || vocabSel_ >= int(vocab_.size())) {
        detailView_ = detailCard;
        drawEmptyState(dc, detailCard, vocab_.empty() ? L"选中一个词后在这里查看" : L"选择左侧的条目查看详情", L"");
        return;
    }
    const auto& e = vocab_[size_t(vocabSel_)];
    const int pad = sc(22);
    const int dx = detailCard.left + pad, dr = detailCard.right - pad, dw = dr - dx;
    const int noteH = sc(76), actionH = sc(32);
    const int actionY = detailCard.bottom - sc(18) - actionH;
    const int noteTop = actionY - sc(10) - noteH;
    const int noteLabelY = noteTop - sc(22);
    // 阅读来源: optional manual field; no window title or clipboard is ever captured into it.
    const int sourceH = sc(30);
    const int sourceTop = noteLabelY - sc(12) - sourceH;
    const int viewTop = detailCard.top + sc(8);
    const int viewBottom = sourceTop - sc(12);
    detailView_ = RECT{detailCard.left, viewTop, detailCard.right - sc(8), viewBottom};
    const int scroll = clampedScroll(ScrollVocabDetail);

    const int saved = SaveDC(dc);
    IntersectClipRect(dc, detailCard.left + sc(2), viewTop, detailCard.right - sc(8), viewBottom);
    const int originY = detailCard.top + sc(18) - scroll;
    int rel = 0;
    {
        const std::wstring word = wideText(e.selected);
        if (textWidth(dc, fontHero_, word) <= dw) {
            text(dc, fontHero_, word, RECT{dx, originY + rel, dr, originY + rel + sc(34)},
                 theme_.ink, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            rel += sc(38);
        } else {
            rel += drawWrapped(dc, fontHero_, word, dx, originY + rel, dw, theme_.ink) + sc(10);
        }
    }
    // 英式 / 美式 音标 + 朗读 chips: 英 /…/ 🔈  美 /…/ 🔈. Clicking a chip reads the word in
    // that accent (clicking the reading accent again stops); a row saved before the two-IPA
    // columns existed splits its legacy `ipa` text the same way the popup does.
    {
        std::string uk = e.ipaUk, us = e.ipaUs;
        if (uk.empty() && us.empty() && !e.ipa.empty()) {
            const auto pair = dictionary::splitIpaPair(e.ipa);
            if (pair.found) { uk = pair.uk; us = pair.us; }
        }
        const std::wstring ipas[2] = {wideText(uk), wideText(us)};
        const wchar_t* labels[2] = {L"英", L"美"};
        const int phonH = sc(30);
        const int chipGap = sc(12);
        const int half = std::max(sc(80), (dw - chipGap) / 2);
        int px = dx;
        for (int i = 0; i < 2; ++i) {
            const speech::Accent accent = i == 0 ? speech::Accent::Uk : speech::Accent::Us;
            const bool reading = vocabAccentReading(accent);
            const bool hasIpa = !ipas[i].empty();
            const int labelW = textWidth(dc, fontBold_, labels[i]);
            const int speakerW = sc(22);
            const int room = std::max(0, half - labelW - sc(6) - speakerW - (hasIpa ? sc(8) : 0) - sc(4));
            const int ipaW = hasIpa ? std::min(textWidth(dc, fontBody_, ipas[i]), room) : 0;
            const int chipW = sc(4) + labelW + sc(6) + (hasIpa ? ipaW + sc(8) : 0) + speakerW + sc(6);
            const RECT chip{px, originY + rel, px + chipW, originY + rel + phonH};
            const bool hover = mouseInside_ && PtInRect(&chip, mouse_);
            if (hover || reading) roundBox(dc, chip, sc(8), theme_.hover, theme_.hover);
            int cx = chip.left + sc(4);
            text(dc, fontBold_, labels[i], RECT{cx, chip.top, cx + labelW, chip.bottom},
                 reading ? theme_.accent : theme_.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            cx += labelW + sc(6);
            if (ipaW > 0) {
                text(dc, fontBody_, ipas[i], RECT{cx, chip.top, cx + ipaW, chip.bottom},
                     theme_.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                cx += ipaW + sc(8);
            }
            const RECT sp{cx, chip.top + (phonH - sc(20)) / 2, cx + speakerW,
                          chip.top + (phonH - sc(20)) / 2 + sc(20)};
            drawSpeaker(dc, sp, reading ? theme_.accent : (hover ? theme_.ink : theme_.muted), reading);
            addHit(chip, i == 0 ? CmdSpeakVocabUk : CmdSpeakVocabUs);
            px += chipW + chipGap;
        }
        rel += phonH + sc(8);
    }
    if (!e.partOfSpeech.empty() || !e.definition.empty()) {
        std::wstring dict = wideText(e.partOfSpeech);
        if (!dict.empty() && !e.definition.empty()) dict += L"  ";
        dict += wideText(e.definition);
        rel += drawWrapped(dc, fontBody_, dict, dx, originY + rel, dw, theme_.ink) + sc(12);
    }
    line(dc, dx, originY + rel, dr, originY + rel, theme_.border, 1);
    rel += sc(14);
    text(dc, fontSmall_, L"语境释义", RECT{dx, originY + rel, dr, originY + rel + sc(18)}, theme_.muted,
         DT_LEFT | DT_SINGLELINE);
    rel += sc(22);
    rel += drawWrapped(dc, fontBody_, wideText(e.answer), dx, originY + rel, dw, theme_.ink) + sc(14);
    if (!e.sentence.empty()) {
        text(dc, fontSmall_, L"原句", RECT{dx, originY + rel, dr, originY + rel + sc(18)}, theme_.muted,
             DT_LEFT | DT_SINGLELINE);
        rel += sc(22);
        rel += drawWrapped(dc, fontBody_, wideText(e.sentence), dx, originY + rel, dw, theme_.muted) + sc(14);
    }
    if (!e.source.empty()) {
        text(dc, fontTiny_, L"来源：" + wideText(e.source),
             RECT{dx, originY + rel, dr, originY + rel + sc(18)}, theme_.faint,
             DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        rel += sc(18);
    }
    text(dc, fontTiny_, home::vocabMeta(e), RECT{dx, originY + rel, dr, originY + rel + sc(18)}, theme_.faint,
         DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    rel += sc(18);
    RestoreDC(dc, saved);
    drawScrollbar(dc, ScrollVocabDetail,
                  RECT{detailCard.right - sc(12), viewTop, detailCard.right - sc(6), viewBottom},
                  viewBottom - viewTop, sc(18) + rel + sc(16));

    // reading source row (manual, optional)
    line(dc, dx, sourceTop - sc(7), dr, sourceTop - sc(7), theme_.border, 1);
    text(dc, fontSmall_, L"来源", RECT{dx, sourceTop, dx + sc(36), sourceTop + sourceH},
         theme_.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    const RECT sourceBox{dx + sc(38), sourceTop, dr, sourceTop + sourceH};
    fieldBox(dc, sourceBox, focusedEdit_ == kEditSource);
    rSource_ = RECT{sourceBox.left + sc(8), sourceBox.top + sc(5), sourceBox.right - sc(6), sourceBox.bottom - sc(5)};
    showSource_ = true;

    // note area
    line(dc, dx, noteLabelY - sc(8), dr, noteLabelY - sc(8), theme_.border, 1);
    text(dc, fontSmall_, L"备注", RECT{dx, noteLabelY, dr, noteLabelY + sc(18)}, theme_.muted, DT_LEFT | DT_SINGLELINE);
    const RECT noteBox{dx, noteTop, dr, noteTop + noteH};
    fieldBox(dc, noteBox, focusedEdit_ == kEditNote);
    rNote_ = RECT{noteBox.left + sc(8), noteBox.top + sc(6), noteBox.right - sc(6), noteBox.bottom - sc(6)};
    showNote_ = true;
    button(dc, RECT{dx, actionY, dx + sc(92), actionY + actionH}, L"保存备注", CmdSaveNote, BtnSecondary);
    button(dc, RECT{dr - sc(64), actionY, dr, actionY + actionH}, L"删除", CmdDelete, BtnGhost);
}

void HomeWindow::drawHistory(HDC dc, const RECT& area) {
    const int x = area.left + sc(kPad), right = area.right - sc(kPad), cw = right - x;
    int y = area.top + sc(kHeaderH);

    // privacy toggles
    const RECT c1{x, y, right, y + sc(124)};
    card(dc, c1);
    struct ToggleCol { const wchar_t* label; const wchar_t* desc; bool on; int cmd; };
    const ToggleCol cols[3] = {
        {L"记录查询历史", L"开启后在本机保存所选词、语境和解释", storeSettings_.historyEnabled, CmdToggleHistory},
        {L"保存原句到生词本", L"收藏时一并保存原句上下文", storeSettings_.saveSentence, CmdToggleSentence},
        {L"启用结果缓存", L"相同查询直接返回上次结果", storeSettings_.cacheEnabled, CmdToggleCache},
    };
    const int colGap = sc(16);
    const int innerX = x + sc(20);
    const int colW = (cw - sc(40) - 2 * colGap) / 3;
    for (int i = 0; i < 3; ++i) {
        const int colX = innerX + i * (colW + colGap);
        toggleSwitch(dc, RECT{colX, c1.top + sc(20), colX + sc(42), c1.top + sc(44)}, cols[i].on, cols[i].cmd);
        text(dc, fontBold_, cols[i].label, RECT{colX + sc(54), c1.top + sc(20), colX + colW, c1.top + sc(44)},
             theme_.ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        text(dc, fontSmall_, cols[i].desc, RECT{colX, c1.top + sc(52), colX + colW - sc(8), c1.top + sc(90)},
             theme_.muted, DT_LEFT | DT_WORDBREAK);
    }
    text(dc, fontTiny_, home::cacheUsageText(cacheUsage_.entries, cacheUsage_.bytes,
                                             cacheUsage_.maxEntries, cacheUsage_.maxBytes),
         RECT{innerX, c1.top + sc(96), right - sc(20), c1.top + sc(114)},
         theme_.faint, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

    // toolbar
    y = c1.bottom + sc(12);
    const int tbH = sc(34);
    text(dc, fontSmall_, L"共 " + std::to_wstring(history_.size()) + L" 条", RECT{x, y, x + sc(200), y + tbH},
         theme_.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    const RECT clearR{right - sc(64), y, right, y + tbH};
    const RECT exportR{clearR.left - sc(10) - sc(92), y, clearR.left - sc(10), y + tbH};
    button(dc, exportR, L"导出 CSV", CmdExport, BtnSecondary);
    button(dc, clearR, L"清空", CmdClear, BtnSecondary, !history_.empty());

    // panels
    const int panelTop = y + tbH + sc(12);
    const int panelBottom = area.bottom - sc(kPad);
    const int gap = sc(14);
    const int listW = int(static_cast<long long>(cw - gap) * 42 / 100);
    const RECT listCard{x, panelTop, x + listW, panelBottom};
    const RECT detailCard{x + listW + gap, panelTop, right, panelBottom};
    card(dc, listCard);
    card(dc, detailCard);

    // list
    const int listPad = sc(6);
    listView_ = RECT{listCard.left + listPad, listCard.top + listPad, listCard.right - sc(8), listCard.bottom - listPad};
    const int rowH = sc(64);
    const int viewH = listView_.bottom - listView_.top;
    const int contentH = int(history_.size()) * rowH + sc(8);
    const int scroll = clampedScroll(ScrollHistoryList);
    if (history_.empty()) {
        if (!storeSettings_.historyEnabled)
            drawEmptyState(dc, listView_, L"查询历史未开启", L"打开上方「记录查询历史」，完成的查询会保存在这里");
        else
            drawEmptyState(dc, listView_, L"还没有历史记录", L"开启后完成的查询会出现在这里");
    } else {
        const int saved = SaveDC(dc);
        IntersectClipRect(dc, listView_.left, listView_.top, listView_.right, listView_.bottom);
        int rowTop = listView_.top + sc(4) - scroll;
        for (size_t k = 0; k < history_.size(); ++k) {
            const RECT r{listView_.left + sc(4), rowTop, listView_.right - sc(4), rowTop + rowH - sc(4)};
            rowTop += rowH;
            if (r.bottom < listView_.top || r.top > listView_.bottom) continue;
            const auto& e = history_[k];
            const bool selected = int(k) == historySel_;
            const bool hover = mouseInside_ && PtInRect(&r, mouse_);
            if (selected) roundBox(dc, r, sc(10), theme_.accentSoft, theme_.accentSoft);
            else if (hover) roundBox(dc, r, sc(10), theme_.hover, theme_.hover);
            text(dc, fontBold_, wideText(e.selected), RECT{r.left + sc(12), r.top + sc(8), r.right - sc(78), r.top + sc(30)},
                 selected ? theme_.accent : theme_.ink, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            text(dc, fontTiny_, home::shortDate(e.created), RECT{r.right - sc(76), r.top + sc(10), r.right - sc(12), r.top + sc(28)},
                 theme_.faint, DT_RIGHT | DT_SINGLELINE | DT_END_ELLIPSIS);
            const int chipW = chip(dc, r.left + sc(12), r.top + sc(35), home::modeLabel(e.mode), theme_.field, theme_.muted);
            text(dc, fontSmall_, home::historySubtitle(e),
                 RECT{r.left + sc(12) + chipW + sc(8), r.top + sc(35), r.right - sc(12), r.top + sc(55)},
                 theme_.muted, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            addHit(r, CmdHistoryItem, int(k));
        }
        RestoreDC(dc, saved);
    }
    drawScrollbar(dc, ScrollHistoryList,
                  RECT{listCard.right - sc(12), listCard.top + sc(10), listCard.right - sc(6), listCard.bottom - sc(10)},
                  viewH, contentH);

    // detail
    if (historySel_ < 0 || historySel_ >= int(history_.size())) {
        detailView_ = detailCard;
        drawEmptyState(dc, detailCard, history_.empty() ? L"暂无内容" : L"选择左侧的记录查看详情", L"");
        return;
    }
    const auto& e = history_[size_t(historySel_)];
    const int pad = sc(22);
    const int dx = detailCard.left + pad, dr = detailCard.right - pad, dw = dr - dx;
    const int viewTop = detailCard.top + sc(8), viewBottom = detailCard.bottom - sc(12);
    detailView_ = RECT{detailCard.left, viewTop, detailCard.right - sc(8), viewBottom};
    const int scroll2 = clampedScroll(ScrollHistoryDetail);
    const int saved = SaveDC(dc);
    IntersectClipRect(dc, detailCard.left + sc(2), viewTop, detailCard.right - sc(8), viewBottom);
    const int originY = detailCard.top + sc(18) - scroll2;
    int rel = 0;
    {
        const std::wstring word = wideText(e.selected);
        if (textWidth(dc, fontHero_, word) <= dw) {
            text(dc, fontHero_, word, RECT{dx, originY + rel, dr, originY + rel + sc(32)},
                 theme_.ink, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            rel += sc(36);
        } else {
            rel += drawWrapped(dc, fontHero_, word, dx, originY + rel, dw, theme_.ink) + sc(10);
        }
    }
    text(dc, fontSmall_, home::modeLabel(e.mode) + L" · " + wideText(e.created),
         RECT{dx, originY + rel, dr, originY + rel + sc(18)}, theme_.muted, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    rel += sc(26);
    line(dc, dx, originY + rel, dr, originY + rel, theme_.border, 1);
    rel += sc(14);
    if (home::showHistoryContext(e)) {
        text(dc, fontSmall_, L"语境", RECT{dx, originY + rel, dr, originY + rel + sc(18)}, theme_.muted,
             DT_LEFT | DT_SINGLELINE);
        rel += sc(22);
        rel += drawWrapped(dc, fontBody_, wideText(e.context), dx, originY + rel, dw, theme_.muted) + sc(14);
    }
    text(dc, fontSmall_, L"解释", RECT{dx, originY + rel, dr, originY + rel + sc(18)}, theme_.muted,
         DT_LEFT | DT_SINGLELINE);
    rel += sc(22);
    rel += drawWrapped(dc, fontBody_, wideText(e.answer), dx, originY + rel, dw, theme_.ink) + sc(14);
    RestoreDC(dc, saved);
    drawScrollbar(dc, ScrollHistoryDetail,
                  RECT{detailCard.right - sc(12), viewTop, detailCard.right - sc(6), viewBottom},
                  viewBottom - viewTop, sc(18) + rel + sc(16));
}

void HomeWindow::drawSettings(HDC dc, const RECT& area) {
    const int x = area.left + sc(kPad), right = area.right - sc(kPad);
    // The card stack scrolls when it does not fit (small window, or 高级 opened): the footer
    // with 保存设置 stays where it is, and the cards are clipped to the band between the
    // header and the footer. `y` carries the scroll offset, so every hit rect is a client rect.
    const int footH = sc(36);
    const int footY = area.bottom - sc(kPad) - footH;
    const int bandTop = area.top + sc(kHeaderH), bandBottom = footY - sc(8);
    const int scroll = clampedScroll(ScrollSettings);
    const int savedDc = SaveDC(dc);
    IntersectClipRect(dc, area.left, bandTop, area.right, bandBottom);
    int y = bandTop - scroll;

    // card 1: hotkeys — 取词 (main) + 悬停取词 (a word the pointer rests on, confirmed by hand)
    // + 迷你查词 (the mini lookup box, default ctrl+m)
    const RECT c1{x, y, right, y + sc(210)};
    card(dc, c1);
    text(dc, fontCard_, L"全局快捷键", RECT{x + sc(22), c1.top + sc(14), x + sc(300), c1.top + sc(36)},
         theme_.ink, DT_LEFT | DT_SINGLELINE);
    text(dc, fontSmall_, L"示例：ctrl+alt+q、win+space、ctrl+m、ctrl+mbutton（至少一个修饰键）",
         RECT{x + sc(22), c1.top + sc(40), right - sc(290), c1.top + sc(72)}, theme_.muted,
         DT_LEFT | DT_WORDBREAK);

    // row 1: 取词快捷键 (unchanged behaviour: selection lookup, default ctrl+alt+q)
    const int labelW = sc(116);
    const int row1 = c1.top + sc(78);
    text(dc, fontBold_, L"取词快捷键", RECT{x + sc(22), row1, x + sc(22) + labelW, row1 + sc(34)},
         theme_.ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    const RECT hkField{right - sc(22) - sc(240), row1, right - sc(22), row1 + sc(34)};
    fieldBox(dc, hkField, focusedEdit_ == kEditHotkey);
    rHotkey_ = RECT{hkField.left + sc(10), hkField.top + sc(7), hkField.right - sc(10), hkField.bottom - sc(6)};
    showHotkey_ = true;

    // row 2: 悬停取词快捷键 (blank disables the feature)
    const int row2 = row1 + sc(42);
    text(dc, fontBold_, home::hoverHotkeyLabel(), RECT{x + sc(22), row2, x + sc(22) + labelW, row2 + sc(34)},
         theme_.ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    const RECT hoverField{right - sc(22) - sc(240), row2, right - sc(22), row2 + sc(34)};
    fieldBox(dc, hoverField, focusedEdit_ == kEditHover);
    rHover_ = RECT{hoverField.left + sc(10), hoverField.top + sc(7), hoverField.right - sc(10), hoverField.bottom - sc(6)};
    showHover_ = true;
    // The hint follows the text in the field, so the user sees 已关闭 the moment it is cleared —
    // and 与取词键相同，已合并 when the field repeats the main shortcut (one key, not two).
    {
        const std::wstring hoverText = editText(editHover_);
        const std::wstring mergeNote = home::hoverHotkeyMergeNote(hoverText, editText(editHotkey_));
        const bool merged = !mergeNote.empty();
        text(dc, merged ? fontBold_ : fontSmall_, merged ? mergeNote : home::hoverHotkeyHint(hoverText),
             RECT{x + sc(22) + labelW + sc(12), row2, hoverField.left - sc(10), row2 + sc(34)},
             merged ? theme_.accent : theme_.muted,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    // row 3: 迷你查词快捷键 (blank turns its shortcut off; the mini box stays in the tray menu)
    const int row3 = row2 + sc(42);
    text(dc, fontBold_, home::miniHotkeyLabel(), RECT{x + sc(22), row3, x + sc(22) + labelW, row3 + sc(34)},
         theme_.ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    const RECT miniField{right - sc(22) - sc(240), row3, right - sc(22), row3 + sc(34)};
    fieldBox(dc, miniField, focusedEdit_ == kEditMini);
    rMini_ = RECT{miniField.left + sc(10), miniField.top + sc(7), miniField.right - sc(10), miniField.bottom - sc(6)};
    showMini_ = true;
    text(dc, fontSmall_, home::miniHotkeyHint(editText(editMini_)),
         RECT{x + sc(22) + labelW + sc(12), row3, miniField.left - sc(10), row3 + sc(34)},
         theme_.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    // card 2: 高级 group — sampling temperature, collapsed by default
    y = c1.bottom + sc(12);
    const bool advanced = settingsView_.advancedOpen;
    const RECT c2{x, y, right, y + (advanced ? sc(132) : sc(60))};
    card(dc, c2);
    text(dc, fontCard_, L"高级", RECT{x + sc(22), c2.top + sc(14), x + sc(300), c2.top + sc(36)},
         theme_.ink, DT_LEFT | DT_SINGLELINE);
    button(dc, RECT{right - sc(22) - sc(84), c2.top + sc(12), right - sc(22), c2.top + sc(44)},
           advanced ? L"收起" : L"展开 ›", CmdToggleAdvanced, BtnSecondary);
    if (!advanced) {
        const std::wstring tempValue = editText(editTemp_);
        text(dc, fontSmall_, L"采样温度 " + (tempValue.empty() ? std::wstring(L"0.2") : tempValue),
             RECT{x + sc(22), c2.top + sc(34), right - sc(120), c2.top + sc(52)}, theme_.muted,
             DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else {
        line(dc, x + sc(22), c2.top + sc(52), right - sc(22), c2.top + sc(52), theme_.border, 1);
        text(dc, fontBold_, L"采样温度", RECT{x + sc(22), c2.top + sc(62), x + sc(300), c2.top + sc(84)},
             theme_.ink, DT_LEFT | DT_SINGLELINE);
        text(dc, fontSmall_, L"越低越稳定，越高越多样。推荐 0.2。",
             RECT{x + sc(22), c2.top + sc(86), right - sc(300), c2.top + sc(108)}, theme_.muted,
             DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        const int rowY = c2.top + sc(62);
        const RECT tempField{right - sc(22) - sc(72), rowY, right - sc(22), rowY + sc(34)};
        fieldBox(dc, tempField, focusedEdit_ == kEditTemp);
        rTemp_ = RECT{tempField.left + sc(10), tempField.top + sc(7), tempField.right - sc(8), tempField.bottom - sc(6)};
        showTemp_ = true;
        const wchar_t* presets[3] = {L"0.2", L"0.4", L"0.7"};
        const int presetCmds[3] = {CmdTemp02, CmdTemp04, CmdTemp07};
        const std::wstring tempText = editText(editTemp_);
        int px = tempField.left - sc(8);
        for (int i = 2; i >= 0; --i) {
            const int w = sc(48);
            const RECT pr{px - w, rowY + sc(3), px, rowY + sc(31)};
            button(dc, pr, presets[i], presetCmds[i], tempText == presets[i] ? BtnPrimary : BtnSecondary);
            px -= w + sc(6);
        }
    }

    // card 3: lifecycle — 始终就绪 / 空闲时释放显存 / 手动加载
    y = c2.bottom + sc(12);
    const bool idleOn = home::showIdleMinutes(pendingLifecycle_);
    const RECT c3{x, y, right, y + (idleOn ? sc(156) : sc(116))};
    card(dc, c3);
    text(dc, fontCard_, L"运行模式", RECT{x + sc(22), c3.top + sc(14), x + sc(300), c3.top + sc(36)},
         theme_.ink, DT_LEFT | DT_SINGLELINE);
    text(dc, fontSmall_, home::lifecycleHint(pendingLifecycle_),
         RECT{x + sc(22), c3.top + sc(40), right - sc(22), c3.top + sc(60)}, theme_.muted,
         DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    const RECT segBox{x + sc(22), c3.top + sc(70), x + sc(22) + sc(420), c3.top + sc(70) + sc(36)};
    roundBox(dc, segBox, sc(10), theme_.field, theme_.fieldBorder);
    struct Seg { LifecycleMode mode; std::wstring label; int cmd; };
    const Seg segs[3] = {{LifecycleMode::Resident, lifecycleModeLabel(LifecycleMode::Resident), CmdModeResident},
                         {LifecycleMode::Eco, lifecycleModeLabel(LifecycleMode::Eco), CmdModeEco},
                         {LifecycleMode::Manual, lifecycleModeLabel(LifecycleMode::Manual), CmdModeManual}};
    const int segW = (segBox.right - segBox.left - sc(6)) / 3;
    for (int i = 0; i < 3; ++i) {
        const RECT sr{segBox.left + sc(3) + i * segW, segBox.top + sc(3),
                      segBox.left + sc(3) + (i + 1) * segW, segBox.bottom - sc(3)};
        const bool active = pendingLifecycle_ == segs[i].mode;
        const bool hover = mouseInside_ && PtInRect(&sr, mouse_);
        if (active) roundBox(dc, sr, sc(8), theme_.accent, theme_.accent);
        else if (hover) roundBox(dc, sr, sc(8), theme_.hover, theme_.hover);
        text(dc, fontBold_, segs[i].label, sr, active ? theme_.onAccent : (hover ? theme_.ink : theme_.muted),
             DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        addHit(sr, segs[i].cmd);
    }
    // Only 空闲时释放显存 needs the idle minutes; the other two modes hide the field.
    if (idleOn) {
        const int idleY = c3.top + sc(116);
        text(dc, fontSmall_, L"空闲卸载", RECT{x + sc(22), idleY, x + sc(22) + sc(64), idleY + sc(32)},
             theme_.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        const RECT idleField{x + sc(22) + sc(64), idleY + sc(1), x + sc(22) + sc(64) + sc(64), idleY + sc(1) + sc(30)};
        fieldBox(dc, idleField, focusedEdit_ == kEditIdle);
        rIdle_ = RECT{idleField.left + sc(10), idleField.top + sc(5), idleField.right - sc(8), idleField.bottom - sc(5)};
        showIdle_ = true;
        idleEnabled_ = true;
        text(dc, fontSmall_, L"分钟无查询后自动卸载模型",
             RECT{idleField.right + sc(10), idleY, right - sc(22), idleY + sc(32)},
             theme_.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    } else {
        showIdle_ = false;
        idleEnabled_ = false;
    }

    // card 4: dictionary & data folder (offline dictionary.json + the 欧路词典 index)
    y = c3.bottom + sc(12);
    const RECT c4{x, y, right, y + sc(112)};
    card(dc, c4);
    text(dc, fontCard_, L"离线词典", RECT{x + sc(22), c4.top + sc(14), x + sc(300), c4.top + sc(36)},
         theme_.ink, DT_LEFT | DT_SINGLELINE);
    std::wstring dictDetail;
    const std::wstring dictMain = home::dictionaryStatus(lexicon_, &dictDetail);
    const std::wstring dictLine = lexicon_.size() > 0
        ? L"dictionary.json：已加载 " + dictMain + L" · " + dictDetail
        : L"dictionary.json：未加载（音标兜底来源，可选）";
    text(dc, fontSmall_, dictLine, RECT{x + sc(22), c4.top + sc(42), right - sc(176), c4.top + sc(62)},
         theme_.muted, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    text(dc, fontSmall_, home::eudicStatus(eudicEtymology_, eudicComprehensive_),
         RECT{x + sc(22), c4.top + sc(66), right - sc(22), c4.top + sc(86)}, theme_.muted,
         DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    button(dc, RECT{right - sc(22) - sc(128), c4.top + sc(36), right - sc(22), c4.top + sc(68)},
           L"打开配置文件夹", CmdOpenFolder, BtnSecondary);

    // card 5: 朗读 — 点击朗读 / 一查词就朗读 (Windows local speech, works offline)
    y = c4.bottom + sc(12);
    const RECT c5{x, y, right, y + sc(136)};
    card(dc, c5);
    text(dc, fontCard_, L"朗读", RECT{x + sc(22), c5.top + sc(14), x + sc(300), c5.top + sc(36)},
         theme_.ink, DT_LEFT | DT_SINGLELINE);
    text(dc, fontSmall_, home::readAloudHint(pendingReadAloud_),
         RECT{x + sc(22), c5.top + sc(40), right - sc(22), c5.top + sc(60)}, theme_.muted,
         DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    const RECT speakBox{x + sc(22), c5.top + sc(68), x + sc(22) + sc(340), c5.top + sc(68) + sc(36)};
    roundBox(dc, speakBox, sc(10), theme_.field, theme_.fieldBorder);
    struct SpeakSeg { ReadAloud mode; std::wstring label; int cmd; };
    const SpeakSeg speaks[2] = {
        {ReadAloud::Click, readAloudLabel(ReadAloud::Click), CmdReadAloudClick},
        {ReadAloud::Auto, readAloudLabel(ReadAloud::Auto), CmdReadAloudAuto}};
    const int speakW = (speakBox.right - speakBox.left - sc(6)) / 2;
    for (int i = 0; i < 2; ++i) {
        const RECT sr{speakBox.left + sc(3) + i * speakW, speakBox.top + sc(3),
                      speakBox.left + sc(3) + (i + 1) * speakW, speakBox.bottom - sc(3)};
        const bool active = pendingReadAloud_ == speaks[i].mode;
        const bool hover = mouseInside_ && PtInRect(&sr, mouse_);
        if (active) roundBox(dc, sr, sc(8), theme_.accent, theme_.accent);
        else if (hover) roundBox(dc, sr, sc(8), theme_.hover, theme_.hover);
        text(dc, fontBold_, speaks[i].label, sr,
             active ? theme_.onAccent : (hover ? theme_.ink : theme_.muted),
             DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        addHit(sr, speaks[i].cmd);
    }
    text(dc, fontSmall_, L"发音用 Windows 本地语音（离线，优先 Microsoft Zira）；config.json 的 voice 可指定其他已装语音。",
         RECT{x + sc(22), c5.top + sc(110), right - sc(22), c5.top + sc(130)}, theme_.faint,
         DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);

    // The scrolling band ends here: clip, then drop the hits that scrolled out of sight.
    const int contentEnd = c5.bottom;
    RestoreDC(dc, savedDc);
    drawScrollbar(dc, ScrollSettings,
                  RECT{right + sc(6), bandTop, right + sc(14), bandBottom}, bandBottom - bandTop,
                  contentEnd - bandTop);
    const int contentTop = bandTop;
    hits_.erase(std::remove_if(hits_.begin(), hits_.end(),
                               [&](const Hit& h) {
                                   if (h.r.top < contentTop || h.r.bottom > contentEnd) return false;
                                   return h.r.bottom <= contentTop + scroll || h.r.top >= bandBottom;
                               }),
                hits_.end());

    // footer: save + status
    const RECT saveR{right - sc(104), footY, right, footY + footH};
    button(dc, saveR, L"保存设置", CmdSaveSettings, BtnPrimary);
    std::wstring statusLine = settingsError_;
    COLORREF statusColor = theme_.danger;
    if (statusLine.empty() && !flash_.empty() && GetTickCount64() < flashUntil_) {
        statusLine = flash_;
        statusColor = flashError_ ? theme_.danger : theme_.accent;
    }
    if (!statusLine.empty())
        text(dc, fontSmall_, statusLine, RECT{x, footY, saveR.left - sc(16), footY + footH}, statusColor,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

// ---------- interaction ----------

std::wstring HomeWindow::editText(HWND edit) const {
    if (!edit) return {};
    const int n = GetWindowTextLengthW(edit);
    if (n <= 0) return {};
    std::wstring value(size_t(n) + 1, L'\0');
    GetWindowTextW(edit, value.data(), n + 1);
    value.resize(size_t(n));
    return value;
}

void HomeWindow::goTo(HomeSection section) {
    section_ = section;
    refreshData();
    if (section_ == HomeSection::Settings) loadSettingsFields();
    hoverHit_ = -1;
    pressed_ = false;
    dragArea_ = ScrollNone;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void HomeWindow::applySearchFilter() {
    const std::wstring query = editText(editSearch_);
    filtered_ = home::filterVocabulary(vocab_, query);
    if (vocabSel_ >= 0 && vocabSel_ < int(vocab_.size())) {
        bool present = query.empty();
        for (size_t i : filtered_) if (int(i) == vocabSel_) { present = true; break; }
        if (!present) vocabSel_ = filtered_.empty() ? -1 : int(filtered_.front());
    } else if (!filtered_.empty()) {
        vocabSel_ = int(filtered_.front());
    }
}

void HomeWindow::loadNoteFromSelection() {
    if (!editNote_) return;
    std::wstring note;
    if (vocabSel_ >= 0 && vocabSel_ < int(vocab_.size())) note = wideText(vocab_[size_t(vocabSel_)].note);
    SetWindowTextW(editNote_, note.c_str());
}

void HomeWindow::loadSourceFromSelection() {
    if (!editSource_) return;
    std::wstring source;
    if (vocabSel_ >= 0 && vocabSel_ < int(vocab_.size())) source = wideText(vocab_[size_t(vocabSel_)].source);
    SetWindowTextW(editSource_, source.c_str());
}

void HomeWindow::loadSettingsFields() {
    if (!editHotkey_) return;
    SettingsValues current = hooks_.loadSettings ? hooks_.loadSettings() : settingsCurrent_;
    settingsCurrent_ = current;
    pendingLifecycle_ = current.lifecycle;
    pendingReadAloud_ = current.readAloud;
    SetWindowTextW(editHotkey_, current.hotkey.c_str());
    // 悬停取词: an empty field is the feature switched off, so an empty value round-trips.
    if (editHover_) SetWindowTextW(editHover_, current.hoverHotkey.c_str());
    // 迷你查词: an empty field turns its shortcut off; the default (ctrl+m) comes back as text.
    if (editMini_) SetWindowTextW(editMini_, current.miniHotkey.c_str());
    wchar_t buf[32];
    std::swprintf(buf, 32, L"%.2g", current.temperature);
    SetWindowTextW(editTemp_, buf);
    SetWindowTextW(editIdle_, std::to_wstring(current.idleUnloadMinutes).c_str());
    settingsError_.clear();
}

void HomeWindow::saveSettings() {
    SettingsValues values;
    std::wstring error;
    if (!validateSettings(editText(editHotkey_), editText(editHover_), editText(editMini_),
                          editText(editTemp_), editText(editIdle_), pendingLifecycle_, &values, &error)) {
        settingsError_ = error;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    // validateSettings only reads the text fields; the 朗读 values are picked here rather than
    // typed, so they are copied over from the segmented control.
    values.readAloud = pendingReadAloud_;
    values.voice = settingsCurrent_.voice;
    if (hooks_.applySettings && !hooks_.applySettings(values, &error)) {
        settingsError_ = error.empty() ? L"保存失败" : error;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    settingsError_.clear();
    settingsCurrent_ = values;
    flash(L"设置已保存");
}

void HomeWindow::flash(const std::wstring& message, bool error) {
    flash_ = message;
    flashError_ = error;
    flashUntil_ = GetTickCount64() + 2500;
    if (hwnd_) {
        SetTimer(hwnd_, kFlashTimer, 2500, nullptr);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void HomeWindow::saveNote() {
    auto* store = controller_ ? controller_->store() : nullptr;
    if (!store || vocabSel_ < 0 || vocabSel_ >= int(vocab_.size())) return;
    const std::string id = vocab_[size_t(vocabSel_)].id;
    if (!store->updateNote(id, narrowText(editText(editNote_))) ||
        !store->updateSource(id, narrowText(editText(editSource_)))) {
        flash(L"保存失败", true);
        return;
    }
    flash(L"已保存");
    refreshData();
}

void HomeWindow::deleteSelectedVocab() {
    auto* store = controller_ ? controller_->store() : nullptr;
    if (!store || vocabSel_ < 0 || vocabSel_ >= int(vocab_.size())) return;
    if (speech_ && speech_->speaking()) speech_->stop();
    store->removeVocabulary(vocab_[size_t(vocabSel_)].id);
    vocabSel_ = -1;
    refreshData();
    flash(L"已删除");
}

void HomeWindow::clearCurrent() {
    auto* store = controller_ ? controller_->store() : nullptr;
    if (!store) return;
    const bool vocabView = section_ == HomeSection::Vocabulary;
    const wchar_t* question = vocabView ? L"清空全部生词本条目？此操作不可撤销。"
                                        : L"清空全部查询历史？此操作不可撤销。";
    if (MessageBoxW(hwnd_, question, L"阅读助手", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    if (vocabView) { store->clearVocabulary(); vocabSel_ = -1; }
    else { store->clearHistory(); historySel_ = -1; }
    refreshData();
}

void HomeWindow::exportCurrent() {
    auto* store = controller_ ? controller_->store() : nullptr;
    if (!store) return;
    const bool vocabView = section_ == HomeSection::Vocabulary;
    wchar_t path[MAX_PATH] = L"";
    wcscpy_s(path, vocabView ? L"vocabulary.csv" : L"history.csv");
    OPENFILENAMEW ofn{sizeof(OPENFILENAMEW)};
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"CSV 文件 (*.csv)\0*.csv\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"csv";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&ofn)) return;
    std::string error;
    if (store->exportFile(vocabView, Text(path), &error))
        MessageBoxW(hwnd_, (L"已导出：" + std::wstring(path)).c_str(), L"阅读助手", MB_OK | MB_ICONINFORMATION);
    else
        MessageBoxW(hwnd_, (L"导出失败：" + wideText(error)).c_str(), L"阅读助手", MB_OK | MB_ICONWARNING);
}

void HomeWindow::openConfigFolder() {
    const std::wstring dir = appDataDir();
    ShellExecuteW(hwnd_, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void HomeWindow::setHistoryEnabled(bool on) {
    auto* store = controller_ ? controller_->store() : nullptr;
    if (!store) return;
    if (on) {
        const wchar_t* notice =
            L"开启历史记录后，所选词、语境、模式和完整解释会保存在本机学习数据库，\n"
            L"便于回看、搜索和导出。可随时在此清空历史或关闭记录。";
        if (MessageBoxW(hwnd_, notice, L"历史记录说明", MB_OKCANCEL | MB_ICONINFORMATION) != IDOK) return;
    }
    if (!store->setHistoryEnabled(on)) {
        flash(L"设置保存失败", true);
        return;
    }
    refreshData();
}

void HomeWindow::scrollTo(int area, int value) {
    const int v = clampInt(value, 0, std::max(0, maxScroll_[area]));
    if (v == scroll_[area]) return;
    scroll_[area] = v;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void HomeWindow::onCommand(WPARAM w) {
    const int id = LOWORD(w);
    const int code = HIWORD(w);
    if (id == kEditSearch && code == EN_CHANGE) {
        scroll_[ScrollVocabList] = 0;
        applySearchFilter();
        if (vocabSel_ >= 0 && vocabSel_ < int(vocab_.size())) loadNoteFromSelection();
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else if ((id == kEditHotkey || id == kEditHover || id == kEditMini) && code == EN_CHANGE) {
        // The hints next to the 悬停取词 / 迷你查词 fields follow what is typed there (the merge
        // note appears the moment the two shortcuts match, whichever field was edited).
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
        if (id == kEditSearch || id == kEditNote || id == kEditSource || id == kEditHotkey ||
            id == kEditHover || id == kEditMini || id == kEditTemp || id == kEditIdle) {
            focusedEdit_ = code == EN_SETFOCUS ? id : 0;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

void HomeWindow::onMouseMove(LPARAM l) {
    const POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    mouse_ = pt;
    mouseInside_ = true;
    if (dragArea_ != ScrollNone) {
        const int a = dragArea_;
        const int trackH = track_[a].bottom - track_[a].top;
        const int thumbH = thumb_[a].bottom - thumb_[a].top;
        const int span = trackH - thumbH;
        if (span > 0 && maxScroll_[a] > 0) {
            const int delta = MulDiv(pt.y - dragStartY_, maxScroll_[a], span);
            scroll_[a] = clampInt(dragStartScroll_ + delta, 0, maxScroll_[a]);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }
    const int hit = hitIndexAt(pt);
    if (hit != hoverHit_) {
        hoverHit_ = hit;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
    if (!trackingMouse_) {
        trackingMouse_ = true;
        TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd_, 0};
        TrackMouseEvent(&track);
    }
}

void HomeWindow::onMouseDown(LPARAM l) {
    const POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    mouse_ = pt;
    mouseInside_ = true;
    SetFocus(hwnd_);
    for (int a = 1; a < ScrollAreaCount; ++a) {
        RECT t = thumb_[a];
        if (IsRectEmpty(&t)) continue;
        InflateRect(&t, sc(4), sc(4));
        if (PtInRect(&t, pt)) {
            dragArea_ = a;
            dragStartY_ = pt.y;
            dragStartScroll_ = scroll_[a];
            SetCapture(hwnd_);
            return;
        }
    }
    const int hit = hitIndexAt(pt);
    if (hit >= 0) {
        pressed_ = true;
        pressedCmd_ = hits_[size_t(hit)].cmd;
        pressedData_ = hits_[size_t(hit)].data;
        SetCapture(hwnd_);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void HomeWindow::onMouseUp(LPARAM l) {
    const POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    if (dragArea_ != ScrollNone) {
        dragArea_ = ScrollNone;
        ReleaseCapture();
        return;
    }
    if (!pressed_) return;
    const int cmd = pressedCmd_, data = pressedData_;
    pressed_ = false;
    pressedCmd_ = CmdNone;
    pressedData_ = -1;
    ReleaseCapture();
    InvalidateRect(hwnd_, nullptr, FALSE);
    const int hit = hitIndexAt(pt);
    if (hit >= 0 && hits_[size_t(hit)].cmd == cmd && hits_[size_t(hit)].data == data) execute(cmd, data);
}

void HomeWindow::onWheel(WPARAM w, LPARAM l) {
    POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    ScreenToClient(hwnd_, &pt);
    const int notches = GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA;
    if (notches == 0) return;
    const int step = sc(60);
    if (section_ == HomeSection::Vocabulary) {
        if (!IsRectEmpty(&detailView_) && PtInRect(&detailView_, pt))
            scrollTo(ScrollVocabDetail, scroll_[ScrollVocabDetail] - notches * step);
        else if (!IsRectEmpty(&listView_) && PtInRect(&listView_, pt))
            scrollTo(ScrollVocabList, scroll_[ScrollVocabList] - notches * step);
    } else if (section_ == HomeSection::History) {
        if (!IsRectEmpty(&detailView_) && PtInRect(&detailView_, pt))
            scrollTo(ScrollHistoryDetail, scroll_[ScrollHistoryDetail] - notches * step);
        else if (!IsRectEmpty(&listView_) && PtInRect(&listView_, pt))
            scrollTo(ScrollHistoryList, scroll_[ScrollHistoryList] - notches * step);
    } else if (section_ == HomeSection::Settings) {
        scrollTo(ScrollSettings, scroll_[ScrollSettings] - notches * step);
    }
}

void HomeWindow::execute(int cmd, int data) {
    switch (cmd) {
    case CmdNavOverview: goTo(HomeSection::Overview); break;
    case CmdNavVocabulary: goTo(HomeSection::Vocabulary); break;
    case CmdNavHistory: goTo(HomeSection::History); break;
    case CmdNavSettings: goTo(HomeSection::Settings); break;
    case CmdMinimize: ShowWindow(hwnd_, SW_MINIMIZE); break;
    case CmdClose: hide(); break;
    case CmdManual: if (hooks_.openManual) hooks_.openManual(); break;
    case CmdLoadModel:
        if (controller_) controller_->requestLoad();
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case CmdUnloadModel:
        if (controller_) controller_->requestUnload();
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case CmdExport: exportCurrent(); break;
    case CmdClear: clearCurrent(); break;
    case CmdDelete: deleteSelectedVocab(); break;
    case CmdSaveNote: saveNote(); break;
    case CmdSpeakVocabUk:
        speakSelectedVocab(speech::Accent::Uk);
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case CmdSpeakVocabUs:
        speakSelectedVocab(speech::Accent::Us);
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case CmdToggleHistory: setHistoryEnabled(!storeSettings_.historyEnabled); break;
    case CmdToggleSentence: {
        auto* store = controller_ ? controller_->store() : nullptr;
        if (store) store->setSaveSentence(!storeSettings_.saveSentence);
        refreshData();
        break;
    }
    case CmdToggleCache: {
        auto* store = controller_ ? controller_->store() : nullptr;
        if (store) store->setCacheEnabled(!storeSettings_.cacheEnabled);
        refreshData();
        break;
    }
    case CmdModeResident: pendingLifecycle_ = LifecycleMode::Resident; InvalidateRect(hwnd_, nullptr, FALSE); break;
    case CmdModeEco: pendingLifecycle_ = LifecycleMode::Eco; InvalidateRect(hwnd_, nullptr, FALSE); break;
    case CmdModeManual: pendingLifecycle_ = LifecycleMode::Manual; InvalidateRect(hwnd_, nullptr, FALSE); break;
    case CmdTemp02: if (editTemp_) SetWindowTextW(editTemp_, L"0.2"); InvalidateRect(hwnd_, nullptr, FALSE); break;
    case CmdTemp04: if (editTemp_) SetWindowTextW(editTemp_, L"0.4"); InvalidateRect(hwnd_, nullptr, FALSE); break;
    case CmdTemp07: if (editTemp_) SetWindowTextW(editTemp_, L"0.7"); InvalidateRect(hwnd_, nullptr, FALSE); break;
    case CmdToggleAdvanced:
        home::toggleAdvanced(settingsView_);
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case CmdReadAloudClick: pendingReadAloud_ = ReadAloud::Click; InvalidateRect(hwnd_, nullptr, FALSE); break;
    case CmdReadAloudAuto: pendingReadAloud_ = ReadAloud::Auto; InvalidateRect(hwnd_, nullptr, FALSE); break;
    case CmdSaveSettings: saveSettings(); break;
    case CmdOpenFolder: openConfigFolder(); break;
    case CmdVocabItem:
        if (data >= 0 && data < int(vocab_.size())) {
            if (section_ != HomeSection::Vocabulary) {
                section_ = HomeSection::Vocabulary;
            }
            if (vocabSel_ != data) {
                if (speech_ && speech_->speaking()) speech_->stop();
                vocabSel_ = data;
                scroll_[ScrollVocabDetail] = 0;
                loadNoteFromSelection();
                loadSourceFromSelection();
            }
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        break;
    case CmdHistoryItem:
        if (data >= 0 && data < int(history_.size())) {
            historySel_ = data;
            scroll_[ScrollHistoryDetail] = 0;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        break;
    default: break;
    }
}

void HomeWindow::toggleMaximize() {
    ShowWindow(hwnd_, IsZoomed(hwnd_) ? SW_RESTORE : SW_MAXIMIZE);
}

LRESULT HomeWindow::ncHitTest(LPARAM l) {
    POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
    ScreenToClient(hwnd_, &pt);
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    if (!IsZoomed(hwnd_)) {
        const int b = sc(6);
        const bool left = pt.x < b, right = pt.x >= rc.right - b;
        const bool top = pt.y < b, bottom = pt.y >= rc.bottom - b;
        if (top && left) return HTTOPLEFT;
        if (top && right) return HTTOPRIGHT;
        if (bottom && left) return HTBOTTOMLEFT;
        if (bottom && right) return HTBOTTOMRIGHT;
        if (left) return HTLEFT;
        if (right) return HTRIGHT;
        if (top) return HTTOP;
        if (bottom) return HTBOTTOM;
    }
    const int bw = sc(46), bh = sc(34);
    const RECT closeR{rc.right - bw, 0, rc.right, bh};
    const RECT minR{rc.right - 2 * bw, 0, rc.right - bw, bh};
    if (PtInRect(&closeR, pt) || PtInRect(&minR, pt)) return HTCLIENT;
    if (pt.y < sc(kTitleBarH)) return HTCAPTION;
    return HTCLIENT;
}

LRESULT CALLBACK HomeWindow::proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    HomeWindow* self{};
    if (msg == WM_NCCREATE) {
        self = reinterpret_cast<HomeWindow*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<HomeWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (!self) return DefWindowProcW(hwnd, msg, w, l);
    return self->handle(msg, w, l);
}

LRESULT HomeWindow::handle(UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd_, &ps);
        if (dc) { paint(dc); EndPaint(hwnd_, &ps); }
        return 0;
    }
    case WM_SIZE:
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(l);
        if (mmi) {
            mmi->ptMinTrackSize.x = sc(940);
            mmi->ptMinTrackSize.y = sc(650);
            MONITORINFO mi{sizeof(MONITORINFO)};
            if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi)) {
                mmi->ptMaxPosition.x = mi.rcWork.left - mi.rcMonitor.left;
                mmi->ptMaxPosition.y = mi.rcWork.top - mi.rcMonitor.top;
                mmi->ptMaxSize.x = mi.rcWork.right - mi.rcWork.left;
                mmi->ptMaxSize.y = mi.rcWork.bottom - mi.rcWork.top;
            }
        }
        return 0;
    }
    case WM_NCCALCSIZE:
        if (w) return 0;
        break;
    case WM_NCHITTEST:
        return ncHitTest(l);
    case WM_NCLBUTTONDBLCLK:
        if (w == HTCAPTION) { toggleMaximize(); return 0; }
        break;
    case WM_MOUSEMOVE:
        onMouseMove(l);
        return 0;
    case WM_MOUSELEAVE:
        trackingMouse_ = false;
        mouseInside_ = false;
        hoverHit_ = -1;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        onMouseDown(l);
        return 0;
    case WM_LBUTTONUP:
        onMouseUp(l);
        return 0;
    case WM_MOUSEWHEEL:
        onWheel(w, l);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(hwnd_, &pt);
            SetCursor(LoadCursorW(nullptr, hitIndexAt(pt) >= 0 ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_COMMAND:
        onCommand(w);
        return 0;
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        // Disabled edits are drawn through WM_CTLCOLORSTATIC; style both the same way.
        HDC dc = reinterpret_cast<HDC>(w);
        const HWND control = reinterpret_cast<HWND>(l);
        SetBkColor(dc, theme_.field);
        SetTextColor(dc, IsWindowEnabled(control) ? theme_.ink : theme_.faint);
        if (!fieldBrush_) { fieldBrush_ = CreateSolidBrush(theme_.field); fieldBrushColor_ = theme_.field; }
        return reinterpret_cast<LRESULT>(fieldBrush_);
    }
    case WM_TIMER:
        if (w == kTickTimer) {
            if (!flash_.empty() && GetTickCount64() >= flashUntil_) flash_.clear();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        if (w == kFlashTimer) {
            KillTimer(hwnd_, kFlashTimer);
            if (GetTickCount64() >= flashUntil_) flash_.clear();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        break;
    case WM_KEYDOWN:
        if (w == VK_ESCAPE) { hide(); return 0; }
        break;
    case WM_DPICHANGED: {
        dpi_ = HIWORD(w);
        if (!dpi_) dpi_ = 96;
        createFonts();
        const RECT* suggested = reinterpret_cast<const RECT*>(l);
        if (suggested)
            SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (l && std::wstring_view(reinterpret_cast<const wchar_t*>(l)) == L"ImmersiveColorSet")
            InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case WM_CLOSE:
        hide();
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd_, kTickTimer);
        KillTimer(hwnd_, kFlashTimer);
        hwnd_ = nullptr;
        return 0;
    default: break;
    }
    return DefWindowProcW(hwnd_, msg, w, l);
}
} // namespace reader::app
