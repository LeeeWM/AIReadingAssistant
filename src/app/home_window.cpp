#include "app/home_window.h"
#include "app/config.h"
#include "app/log.h"
#include "core/selection.h"
#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <imm.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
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
// 查词: the header search box.
constexpr UINT kEditQuery = 309;
// 网页搜索 card: the 自定义 template box.
constexpr UINT kEditWebTemplate = 310;
constexpr wchar_t kSearchPrompt[] = L"输入单词、短语或句子";
constexpr wchar_t kWebTemplatePrompt[] = L"https://example.com/search?q={q}";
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
std::wstring trimBlanks(const std::wstring& value) {
    size_t a = 0, b = value.size();
    auto blank = [](wchar_t c) {
        return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == 0x3000;
    };
    while (a < b && blank(value[a])) ++a;
    while (b > a && blank(value[b - 1])) --b;
    return value.substr(a, b - a);
}
// True while an input method owns the keyboard in `edit`: the IME turns every key into
// VK_PROCESSKEY while it is composing, and a composition that is still open (GCS_COMPSTR) means
// Enter belongs to the candidate list, not to the lookup.
bool imeComposing(HWND edit) {
    if (edit && GetKeyState(VK_PROCESSKEY) < 0) return true;
    if (!edit) return false;
    const HIMC context = ImmGetContext(edit);
    if (!context) return false;
    const LONG bytes = ImmGetCompositionStringW(context, GCS_COMPSTR, nullptr, 0);
    ImmReleaseContext(edit, context);
    return bytes > 0;
}
bool readClipboard(HWND owner, std::wstring* out) {
    if (!out || !OpenClipboard(owner)) return false;
    bool ok = false;
    if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto* text = static_cast<const wchar_t*>(GlobalLock(data))) {
            *out = text;
            GlobalUnlock(data);
            ok = true;
        }
    }
    CloseClipboard();
    return ok;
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
    const auto& entry = vocab_[size_t(vocabSel_)];
    std::wstring word = wideText(entry.selected);
    if (containsHan(word)) {
        auto answer = wideText(entry.answer);
        normalizeEnglishLabel(answer, word);
        word = chineseAnswerEnglish(answer, true);
    }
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
    // One size up from the body, in body colour: the focus row (本句义 / 译文) of an answer,
    // exactly like the popup's focus row.
    fontLead_ = makeFont(15, 400);
    fontBold_ = makeFont(14, 600);
    fontBody_ = makeFont(14, 400);
    fontSmall_ = makeFont(12, 400);
    fontTiny_ = makeFont(11, 400);
    for (HWND edit : {editSearch_, editNote_, editSource_, editHotkey_, editHover_, editMini_,
                      editTemp_, editIdle_, editQuery_})
        if (edit) SendMessageW(edit, WM_SETFONT, WPARAM(fontBody_), TRUE);
    // 词典 card: the shared renderer measures and wraps the books with its own fonts, at the
    // same dpi as the window.
    dictView_.setDpi(int(dpi_ ? dpi_ : 96));
}
void HomeWindow::destroyFonts() {
    for (HFONT* f : {&fontBrand_, &fontTitle_, &fontHero_, &fontCard_, &fontLead_, &fontBold_,
                     &fontBody_, &fontSmall_, &fontTiny_}) {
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
                RGB(0x8A, 0x5A, 0x00), RGB(0x0B, 0x6B, 0x54), RGB(0x8A, 0x53, 0x2A)};
    }
    return {true, RGB(0x14, 0x1B, 0x19), RGB(0x0F, 0x16, 0x14), RGB(0x1C, 0x26, 0x24),
            RGB(0x24, 0x31, 0x2D), RGB(0x2C, 0x3B, 0x36), RGB(0xE8, 0xED, 0xE8),
            RGB(0x9F, 0xB1, 0xAC), RGB(0x6C, 0x7E, 0x79), RGB(0x7F, 0xD9, 0xBD),
            RGB(0x1E, 0x34, 0x2E), RGB(0x06, 0x23, 0x1B), RGB(0x11, 0x19, 0x17),
            RGB(0x2C, 0x3B, 0x36), RGB(0xF2, 0xB8, 0xB5), RGB(0x3A, 0x24, 0x22),
            RGB(0xE8, 0xC0, 0x6A), RGB(0x7F, 0xD9, 0xBD), RGB(0xD9, 0xA8, 0x6A)};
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
    // 查词: the header search box, on screen in every section.
    editQuery_ = makeEdit(kEditQuery, ES_LEFT);
    // 网页搜索: the 自定义 template box (only on screen while 自定义 is selected).
    editWebTemplate_ = makeEdit(kEditWebTemplate, ES_LEFT);
    // Own placeholder painting (no comctl32 v6 manifest needed).
    for (HWND edit : {editSearch_, editNote_, editSource_, editHotkey_, editHover_, editMini_,
                      editTemp_, editIdle_, editQuery_, editWebTemplate_})
        if (edit) SetWindowSubclass(edit, &HomeWindow::editSubclass, 1, DWORD_PTR(this));
    // Controller updates of a 查词 lookup come to this window; the popup keeps its own.
    if (controller_) controller_->setHomeNotify(hwnd_);
    return editSearch_ && editNote_ && editSource_ && editHotkey_ && editHover_ && editMini_ &&
           editTemp_ && editIdle_ && editQuery_ && editWebTemplate_;
}

LRESULT CALLBACK HomeWindow::editSubclass(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR ref) {
    auto* self = reinterpret_cast<HomeWindow*>(ref);
    if (msg == kRecordSideButton) {
        if (GetFocus() == h) {
            const auto shortcut = formatHotkey(UINT(w), UINT(l));
            SetWindowTextW(h, shortcut.c_str());
            SendMessageW(h, EM_SETSEL, 0, -1);
        }
        return 0;
    }
    // 查词 box: Enter submits, Esc clears (and closes the window once there is nothing to
    // clear). An input method that is still composing a word owns Enter: 组词 → Enter picks
    // the candidate, a second Enter submits — the same rule 迷你查词 follows.
    if (self && h == self->editQuery_ && msg == WM_CHAR && (w == 1 || w == 13 || w == 27)) return 0;
    if (self && h == self->editQuery_ && msg == WM_KEYDOWN) {
        if (imeComposing(h)) return DefSubclassProc(h, msg, w, l);
        if (w == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            SendMessageW(h, EM_SETSEL, 0, -1);
            return 0;
        }
        if (w == VK_RETURN) {
            if (!(l & (1LL << 30))) self->submitSearch();
            return 0;
        }
        if (w == VK_ESCAPE) {
            if (GetWindowTextLengthW(h) > 0) {
                SetWindowTextW(h, L"");
                InvalidateRect(self->hwnd_, nullptr, FALSE);
            } else if (self->hwnd_) {
                PostMessageW(self->hwnd_, WM_KEYDOWN, VK_ESCAPE, 0);
            }
            return 0;
        }
    }
    if (msg == WM_PAINT) {
        const LRESULT result = DefSubclassProc(h, msg, w, l);
        if (self && GetWindowTextLengthW(h) == 0) {
            const bool search = h == self->editSearch_;
            const bool note = h == self->editNote_;
            const bool source = h == self->editSource_;
            const bool hover = h == self->editHover_;
            const bool mini = h == self->editMini_;
            const bool query = h == self->editQuery_;
            const bool webTemplate = h == self->editWebTemplate_;
            const wchar_t* hint = search ? L"搜索单词或释义"
                               : query  ? kSearchPrompt
                               : webTemplate ? kWebTemplatePrompt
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
    // 开机自动启动: the registry is its only source of truth (config.json has no such key), so
    // the overview and settings pages always show what Windows would start.
    autostartOn_ = hooks_.autostartEnabled ? hooks_.autostartEnabled() : false;
    // 欧路词典 index: only its two entry counts are needed here (status line of the card).
    // The index instance is the 查词 page's one (DictView), opened on first use.
    auto& index = dictView_.index();
    eudicEtymology_ = index.entryCount(dictionary::EudicSource::Etymology);
    eudicComprehensive_ = index.entryCount(dictionary::EudicSource::Comprehensive);
    applySearchFilter();
    // 查词 page: a word saved from the popup or deleted here flips the 收藏 button of the page.
    if (searchStarted_) syncSavedSearch();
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
int HomeWindow::lineHeight(HDC dc, HFONT font) const {
    const HGDIOBJ old = SelectObject(dc, font);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    return tm.tmHeight + tm.tmExternalLeading;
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
    case 4: { // 查词: magnifier
        drawMagnifier(dc, RECT{cx - sc(9), cy - sc(9), cx + sc(9), cy + sc(9)}, color);
        break;
    }
    default: break;
    }
}

// Magnifier glyph: one ring and one handle, drawn so no font fallback is involved.
void HomeWindow::drawMagnifier(HDC dc, const RECT& r, COLORREF color) const {
    const int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    const int radius = std::max(sc(3), int(std::min(r.right - r.left, r.bottom - r.top)) / 3);
    HPEN pen = CreatePen(PS_SOLID, std::max(1, sc(2)), color);
    const HGDIOBJ oldPen = SelectObject(dc, pen);
    const HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Ellipse(dc, cx - radius, cy - radius, cx + radius + 1, cy + radius + 1);
    MoveToEx(dc, cx + radius - sc(1), cy + radius - sc(1), nullptr);
    LineTo(dc, cx + radius + sc(4), cy + radius + sc(4));
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(pen);
}

// The one search prompt on the 概览 page (and in the empty 查词 page): it looks like a search
// field but is only a click target that focuses the real EDIT in the header, so the window
// never has two input fields that could disagree.
void HomeWindow::drawSearchPrompt(HDC dc, const RECT& r) {
    const bool hover = mouseInside_ && PtInRect(&r, mouse_);
    roundBox(dc, r, sc(12), hover ? theme_.hover : theme_.field, hover ? theme_.accent : theme_.fieldBorder);
    const RECT glyph{r.left + sc(14), r.top + (r.bottom - r.top) / 2 - sc(10),
                     r.left + sc(14) + sc(20), r.top + (r.bottom - r.top) / 2 + sc(10)};
    drawMagnifier(dc, glyph, hover ? theme_.accent : theme_.muted);
    text(dc, fontBody_, kSearchPrompt, RECT{glyph.right + sc(12), r.top, r.right - sc(96), r.bottom},
         theme_.faint, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    text(dc, fontSmall_, L"回车查词", RECT{r.right - sc(88), r.top, r.right - sc(16), r.bottom},
         hover ? theme_.accent : theme_.muted, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
    addHit(r, CmdSearchFocus);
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
    showQuery_ = false;
    showWebTemplate_ = false;
    idleEnabled_ = true;
    rSearch_ = rNote_ = rSource_ = rHotkey_ = rHover_ = rMini_ = rTemp_ = rIdle_ = rQuery_ = rWebTemplate_ = RECT{0, 0, 0, 0};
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
    case HomeSection::Search: drawSearch(dc, content); break;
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
    sync(editQuery_, rQuery_, showQuery_, true);
    sync(editNote_, rNote_, showNote_, true);
    sync(editSource_, rSource_, showSource_, true);
    sync(editHotkey_, rHotkey_, showHotkey_, true);
    sync(editHover_, rHover_, showHover_, true);
    sync(editMini_, rMini_, showMini_, true);
    sync(editTemp_, rTemp_, showTemp_, true);
    sync(editIdle_, rIdle_, showIdle_, idleEnabled_);
    sync(editWebTemplate_, rWebTemplate_, showWebTemplate_, showWebTemplate_);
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
        {HomeSection::Search, CmdNavSearch, L"查词", 4},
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
    case HomeSection::Search: title = L"查词"; subtitle = L"AI 详解与离线词典同屏显示"; break;
    case HomeSection::Vocabulary: title = L"生词本"; subtitle = L"收藏过的词与短语，可写备注、导出 CSV"; break;
    case HomeSection::History: title = L"历史"; subtitle = L"按需开启，默认不保存查询历史"; break;
    case HomeSection::Settings: title = L"设置"; subtitle = L"快捷键、生成参数与模型运行方式"; break;
    case HomeSection::Overview:
    default: break;
    }
    const int x = content.left + sc(kPad);
    // 查词: one permanent search box in every section. It is a real EDIT child (IME, selection
    // and clipboard behave natively) and the window's only lookup input; the big prompt on the
    // 概览 page only focuses it.
    const int boxTop = sc(32), boxH = sc(40);
    const int boxRight = content.right - sc(kPad);
    const RECT box{boxRight - sc(300), boxTop, boxRight, boxTop + boxH};
    fieldBox(dc, box, focusedEdit_ == kEditQuery);
    const RECT glyph{box.right - sc(36), box.top + sc(4), box.right - sc(4), box.bottom - sc(4)};
    const int editH = lineHeight(dc, fontBody_);
    const int editTop = box.top + (boxH - editH) / 2;
    rQuery_ = RECT{box.left + sc(12), editTop, glyph.left - sc(2), editTop + editH};
    showQuery_ = true;
    const bool glyphHot = mouseInside_ && PtInRect(&glyph, mouse_);
    const COLORREF fill = glyphHot ? mix(theme_.accent, theme_.onAccent, 20) : theme_.accent;
    roundBox(dc, glyph, sc(7), fill, fill);
    drawMagnifier(dc, glyph, theme_.onAccent);
    addHit(glyph, CmdSearchSubmit);

    const int textRight = box.left - sc(16);
    text(dc, fontTitle_, title, RECT{x, sc(20), textRight, sc(52)}, theme_.ink,
         DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    // A transient notice takes the subtitle's place for a moment instead of competing for
    // room with the search box right beside it.
    const bool flashing = section_ != HomeSection::Settings && !flash_.empty() &&
                          GetTickCount64() < flashUntil_;
    text(dc, flashing ? fontBold_ : fontSmall_, flashing ? flash_ : subtitle,
         RECT{x, sc(52), textRight, sc(70)},
         flashing ? (flashError_ ? theme_.danger : theme_.accent) : theme_.muted,
         DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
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

    // --- 查词入口: a search-shaped prompt that focuses the real EDIT in the header ---
    drawSearchPrompt(dc, RECT{x, y, right, y + sc(52)});
    y += sc(52) + sc(kGap);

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
    // --- two quick switches (开机自启 / 静默启动): the very same state and the very same
    //     handler as the 启动与常规 card of the settings page ---
    y = c1.bottom + tileGap;
    {
        const RECT strip{x, y, right, y + sc(48)};
        card(dc, strip);
        const struct { StartupSwitch which; bool on; int cmd; const wchar_t* label; } quicks[2] = {
            {StartupSwitch::Autostart, autostartOn_, CmdToggleAutostart, L"开机自启"},
            {StartupSwitch::SilentStart, settingsCurrent_.silentStart, CmdToggleSilentStart, L"静默启动"},
        };
        const int cellW = sc(196);
        for (int i = 0; i < 2; ++i) {
            const int cx = x + sc(22) + i * cellW;
            toggleSwitch(dc, RECT{cx, strip.top + sc(12), cx + sc(42), strip.top + sc(36)}, quicks[i].on,
                         quicks[i].cmd);
            text(dc, fontBold_, quicks[i].label,
                 RECT{cx + sc(54), strip.top + sc(12), cx + cellW - sc(10), strip.top + sc(36)},
                 theme_.ink, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
        y = strip.bottom + tileGap;
    }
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
         vocab_.empty() ? std::wstring(L"查词或划词后收藏") : std::wstring(L"查看全部 ›"),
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
        // The card is only as tall as what it holds (a single empty-state line, or up to five
        // rows) and never runs past the window: no tall empty box under two saved words.
        const int rowCount = std::min(int(vocab_.size()), 5);
        const int wanted = vocab_.empty() ? sc(96) : sc(40) + rowCount * sc(36) + sc(16);
        const RECT c4{x, ry, right, std::min(bottom, ry + wanted)};
        card(dc, c4);
        text(dc, fontCard_, L"最近收藏", RECT{x + sc(22), c4.top + sc(12), right - sc(120), c4.top + sc(34)},
             theme_.ink, DT_LEFT | DT_SINGLELINE);
        if (!vocab_.empty()) {
            const RECT all{right - sc(104), c4.top + sc(10), right - sc(22), c4.top + sc(36)};
            const bool hot = mouseInside_ && PtInRect(&all, mouse_);
            text(dc, fontSmall_, L"查看全部 ›", all, hot ? theme_.accent : theme_.muted,
                 DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            addHit(all, CmdNavVocabulary);
        }
        if (vocab_.empty()) {
            text(dc, fontSmall_, L"还没有收藏。查词时点「收藏」，就会出现在这里。",
                 RECT{x + sc(22), c4.top + sc(46), right - sc(22), c4.top + sc(68)},
                 theme_.muted, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        } else {
            int rowY = c4.top + sc(40);
            const int rowH = sc(36);
            for (int i = 0; i < int(vocab_.size()) && i < 5; ++i) {
                if (rowY + rowH > c4.bottom - sc(8)) break;
                const RECT r{x + sc(12), rowY, right - sc(12), rowY + rowH};
                const bool hover = mouseInside_ && PtInRect(&r, mouse_);
                if (hover) roundBox(dc, r, sc(8), theme_.hover, theme_.hover);
                const auto& e = vocab_[size_t(i)];
                if (i) line(dc, r.left + sc(10), r.top, r.right - sc(10), r.top, theme_.border, 1);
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
            const int room = std::max(0, half - labelW - sc(6) - speakerW - (hasIpa ? sc(8) : 0) - sc(10));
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
    text(dc, fontSmall_, L"点击输入框后按鼠标侧键（4 / 5），可搭配 Ctrl、Alt 等。键盘示例：ctrl+alt+q",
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

    // card 6: 网页搜索 — the engines of the two buttons on the 查词 page, in three groups
    // (搜索 / 词典 / 百科). 自定义 also shows its template box. Written by 保存设置.
    y = c5.bottom + sc(12);
    const bool customWeb = pendingWebEngine_ == L"custom";
    const int webRowH = sc(40);
    const RECT c6{x, y, right, y + sc(60) + 3 * webRowH + (customWeb ? sc(48) : 0) + sc(12)};
    card(dc, c6);
    text(dc, fontCard_, L"网页搜索", RECT{x + sc(22), c6.top + sc(14), x + sc(300), c6.top + sc(36)},
         theme_.ink, DT_LEFT | DT_SINGLELINE);
    text(dc, fontSmall_, home::webEngineSummary(pendingWebEngine_, pendingWebEncyclopedia_),
         RECT{x + sc(22), c6.top + sc(38), right - sc(22), c6.top + sc(56)}, theme_.muted,
         DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    {
        const int chipH = sc(30);
        const int webGroupW = sc(44);
        const auto& list = web::engines();
        const web::Group groups[3] = {web::Group::Search, web::Group::Dictionary,
                                      web::Group::Encyclopedia};
        for (int g = 0; g < 3; ++g) {
            const int rowY = c6.top + sc(60) + g * webRowH;
            text(dc, fontSmall_, home::webGroupLabel(groups[g]),
                 RECT{x + sc(22), rowY, x + sc(22) + webGroupW, rowY + webRowH}, theme_.muted,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            const bool encyclopedia = groups[g] == web::Group::Encyclopedia;
            const std::wstring& current = encyclopedia ? pendingWebEncyclopedia_ : pendingWebEngine_;
            int cx = x + sc(22) + webGroupW;
            for (int i = 0; i < int(list.size()); ++i) {
                if (list[size_t(i)].group != groups[g]) continue;
                const std::wstring label = list[size_t(i)].label;
                const int w = textWidth(dc, fontBold_, label) + sc(28);
                const RECT r{cx, rowY + (webRowH - chipH) / 2, cx + w, rowY + (webRowH - chipH) / 2 + chipH};
                if (r.right > right - sc(22)) break;   // narrow window: the row just ends earlier
                button(dc, r, label, encyclopedia ? CmdPickWebEncyclopedia : CmdPickWebEngine,
                       current == list[size_t(i)].key ? BtnPrimary : BtnSecondary, true, i);
                cx += w + sc(6);
            }
        }
    }
    if (customWeb) {
        const int ty = c6.top + sc(60) + 3 * webRowH + sc(8);
        text(dc, fontSmall_, L"模板", RECT{x + sc(22), ty, x + sc(22) + sc(44), ty + sc(30)},
             theme_.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        const RECT box{x + sc(22) + sc(44), ty, right - sc(22), ty + sc(30)};
        fieldBox(dc, box, focusedEdit_ == kEditWebTemplate);
        rWebTemplate_ = RECT{box.left + sc(10), box.top + sc(5), box.right - sc(10), box.bottom - sc(5)};
        showWebTemplate_ = true;
    }

    // card 7: 启动与常规 — four switches. Each one is applied and written the moment it is
    // clicked (no 保存设置), so the card says so in one line and has no button of its own.
    y = c6.bottom + sc(12);
    const int swRowH = sc(42);
    const RECT c7{x, y, right, y + sc(60) + 4 * swRowH + sc(10)};
    card(dc, c7);
    text(dc, fontCard_, L"启动与常规", RECT{x + sc(22), c7.top + sc(14), x + sc(300), c7.top + sc(36)},
         theme_.ink, DT_LEFT | DT_SINGLELINE);
    text(dc, fontSmall_, L"点一下立即生效并写入磁盘，不用点「保存设置」",
         RECT{x + sc(22), c7.top + sc(38), right - sc(22), c7.top + sc(56)}, theme_.muted,
         DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    {
        const struct { StartupSwitch which; bool on; int cmd; } rows[4] = {
            {StartupSwitch::Autostart, autostartOn_, CmdToggleAutostart},
            {StartupSwitch::SilentStart, settingsCurrent_.silentStart, CmdToggleSilentStart},
            {StartupSwitch::PreloadModel, settingsCurrent_.preloadModel, CmdTogglePreloadModel},
            {StartupSwitch::CloseToTray, settingsCurrent_.closeToTray, CmdToggleCloseToTray},
        };
        const int labelX = x + sc(22) + sc(42) + sc(12);
        const int swLabelW = sc(232);
        for (int i = 0; i < 4; ++i) {
            const int rowY = c7.top + sc(60) + i * swRowH;
            toggleSwitch(dc, RECT{x + sc(22), rowY + (swRowH - sc(24)) / 2, x + sc(22) + sc(42),
                                  rowY + (swRowH - sc(24)) / 2 + sc(24)},
                         rows[i].on, rows[i].cmd);
            text(dc, fontBold_, home::startupLabel(rows[i].which),
                 RECT{labelX, rowY, labelX + swLabelW, rowY + swRowH}, theme_.ink,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            text(dc, fontSmall_, home::startupHint(rows[i].which, rows[i].on),
                 RECT{labelX + swLabelW + sc(12), rowY, right - sc(22), rowY + swRowH}, theme_.muted,
                 DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
    }

    // The scrolling band ends here: clip, then drop the hits that scrolled out of sight.
    const int contentEnd = c7.bottom;
    RestoreDC(dc, savedDc);
    // `y` already carries the scroll offset, so the content height has to add it back: without
    // it the bar (and the scroll clamp) shrinks by exactly what was scrolled, which stops the
    // page half way down and makes scrolling creep back and forth.
    drawScrollbar(dc, ScrollSettings,
                  RECT{right + sc(6), bandTop, right + sc(14), bandBottom}, bandBottom - bandTop,
                  contentEnd + scroll - bandTop);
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

// 查词 page: 大词头 + 音标/朗读 chips + 收藏/复制/网页搜索/百科, then the AI 详解 card (streaming
// in place) and the 词典 card (the shared DictView of the 欧路 books). The page scrolls as a
// whole; its state lives in members, so leaving the section and coming back shows the same
// answer, and a stream that is still running keeps filling in.
void HomeWindow::drawSearch(HDC dc, const RECT& area) {
    const int x = area.left + sc(kPad), right = area.right - sc(kPad), cw = right - x;
    const int bandTop = area.top + sc(kHeaderH);
    const int bandBottom = area.bottom - sc(8);
    const int searchScroll = clampedScroll(ScrollSearch);
    const size_t hitsBefore = hits_.size();
    const int savedDc = SaveDC(dc);
    IntersectClipRect(dc, area.left, bandTop, area.right, bandBottom);

    // Nothing looked up yet: the same prompt as the 概览 page and one line of help.
    if (!searchStarted_) {
        maxScroll_[ScrollSearch] = 0;
        scroll_[ScrollSearch] = 0;
        drawSearchPrompt(dc, RECT{x, bandTop + sc(14), right, bandTop + sc(14) + sc(52)});
        text(dc, fontBody_, L"在上方输入单词、短语或句子，回车同屏看 AI 详解与离线词典释义。",
             RECT{x, bandTop + sc(82), right, bandTop + sc(106)}, theme_.muted,
             DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        RestoreDC(dc, savedDc);
        return;
    }

    int y = bandTop + sc(4) - searchScroll;

    // ---- 大词头 + 模式 chip ----
    {
        const std::wstring modeName = home::searchModeLabel(searchText_);
        const int chipW = textWidth(dc, fontTiny_, modeName) + sc(14);
        const int headRight = right - chipW - sc(12);
        const int textW = headRight - x;
        const bool singleLine = textWidth(dc, fontHero_, searchText_) <= textW;
        const int headH = singleLine ? sc(36) : std::max(sc(36), wrappedHeight(dc, fontHero_, searchText_, textW));
        text(dc, fontHero_, searchText_, RECT{x, y, headRight, y + headH}, theme_.accent,
             (singleLine ? (DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS) : (DT_LEFT | DT_WORDBREAK)));
        chip(dc, right - chipW, y + sc(8), modeName, theme_.accentSoft, theme_.accent);
        y += headH + sc(8);
    }

    // ---- 英 / 美 音标 chips and the actions of this word ----
    {
        const int phonH = sc(30);
        const int btnH = sc(32);
        const int btnGap = sc(8);
        // A passage is never read out: only 单词 / 短语 get the two accent chips, the same rule
        // the popup's pronunciation row follows. 中文查外语 reads the English equivalent from
        // the answer, so the chips appear once that word is known (never for the Chinese text).
        const bool spoken = (searchSnapshot_.mode == Mode::Word ||
                             searchSnapshot_.mode == Mode::Phrase) &&
                            (!searchChineseLookup() || !searchReverseTerm_.empty());
        const wchar_t* accentLabels[2] = {L"英", L"美"};
        int chipTotal = spoken ? sc(14) : 0;
        if (spoken) {
            for (int i = 0; i < 2; ++i) {
                const bool hasIpa = !searchIpa_[i].empty();
                chipTotal += sc(4) + textWidth(dc, fontBold_, accentLabels[i]) + sc(6) +
                             (hasIpa ? textWidth(dc, fontBody_, searchIpa_[i]) + sc(8) : 0) + sc(20) +
                             sc(6) + sc(12);
            }
        }
        const bool canSave = controller_ && controller_->store() && searchPhaseNow() == Phase::Done &&
                             !searchBody_.empty() && !vocabularyTarget(searchSnapshot_, searchReverseTerm_).empty();
        struct Action { const wchar_t* label; int cmd; bool enabled; bool primary; };
        const Action actions[4] = {
            {searchSaved_ ? L"已收藏" : L"收藏", CmdSearchSave, canSave && !searchSaved_, !searchSaved_ && canSave},
            {L"复制", CmdSearchCopy, !searchBody_.empty(), false},
            {L"网页搜索", CmdSearchWeb, true, false},
            {L"百科", CmdSearchWiki, true, false},
        };
        int actionsW = 0;
        for (const auto& a : actions) actionsW += textWidth(dc, fontBold_, a.label) + sc(28) + btnGap;
        actionsW -= btnGap;
        const bool oneRow = chipTotal + sc(16) + actionsW <= cw;

        const int avail = oneRow ? std::max(sc(120), cw - actionsW - sc(16)) : cw;
        const int half = std::max(sc(80), (avail - sc(12)) / 2);
        int px = x;
        for (int i = 0; spoken && i < 2; ++i) {
            const speech::Accent accent = i == 0 ? speech::Accent::Uk : speech::Accent::Us;
            const bool reading = searchSpeaking(accent);
            const bool hasIpa = !searchIpa_[i].empty();
            const int labelW = textWidth(dc, fontBold_, accentLabels[i]);
            const int speakerW = sc(20);
            const int room = std::max(0, half - labelW - sc(6) - speakerW - (hasIpa ? sc(8) : 0) - sc(10));
            const int ipaW = hasIpa ? std::min(textWidth(dc, fontBody_, searchIpa_[i]), room) : 0;
            const int chipW = sc(4) + labelW + sc(6) + (hasIpa ? ipaW + sc(8) : 0) + speakerW + sc(6);
            const RECT accentRect{px, y, px + chipW, y + phonH};
            const bool hover = mouseInside_ && PtInRect(&accentRect, mouse_);
            if (hover || reading) roundBox(dc, accentRect, sc(8), theme_.hover, theme_.hover);
            int cx = accentRect.left + sc(4);
            text(dc, fontBold_, accentLabels[i], RECT{cx, accentRect.top, cx + labelW, accentRect.bottom},
                 reading ? theme_.accent : theme_.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            cx += labelW + sc(6);
            if (ipaW > 0) {
                text(dc, fontBody_, searchIpa_[i], RECT{cx, accentRect.top, cx + ipaW, accentRect.bottom},
                     theme_.muted, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                cx += ipaW + sc(8);
            }
            const RECT sp{cx, accentRect.top + (phonH - sc(18)) / 2, cx + speakerW,
                          accentRect.top + (phonH - sc(18)) / 2 + sc(18)};
            drawSpeaker(dc, sp, reading ? theme_.accent : (hover ? theme_.ink : theme_.muted), reading);
            addHit(accentRect, i == 0 ? CmdSearchSpeakUk : CmdSearchSpeakUs);
            px += chipW + sc(12);
        }
        const int actionTop = oneRow ? y + (phonH - btnH) / 2 : y + phonH + sc(10);
        int ax = oneRow ? right - actionsW : x;
        for (const auto& a : actions) {
            const int w = textWidth(dc, fontBold_, a.label) + sc(28);
            button(dc, RECT{ax, actionTop, ax + w, actionTop + btnH}, a.label, a.cmd,
                   a.primary ? BtnPrimary : BtnSecondary, a.enabled);
            ax += w + btnGap;
        }
        y = (oneRow ? y + std::max(phonH, btnH) : actionTop + btnH) + sc(14);
    }
    line(dc, x, y, right, y, theme_.border, 1);
    y += sc(16);

    // ---- AI 详解 card ----
    {
        const int cardPad = sc(20);
        const int innerX = x + cardPad, innerR = right - cardPad, innerW = innerR - innerX;
        const int btnH = sc(32), headLineH = sc(22);
        const Phase phase = searchPhaseNow();
        const bool busy = phase == Phase::Querying || phase == Phase::LoadingModel;
        const std::wstring status = home::answerStatusText(phase, !searchBody_.empty(), searchError_);
        const bool chineseAnswer = searchChineseLookup();
        const auto rows = home::answerRows(searchBody_, searchSnapshot_.mode, chineseAnswer);
        // The label column is as wide as the widest label of the mode, so every value starts at
        // the same x and the stream never makes the text jump sideways.
        int labelIndent = 0;
        if (!rows.empty() && !rows.front().label.empty()) {
            const ResultLabels known =
                chineseAnswer ? chineseResultLabels() : resultLabels(searchSnapshot_.mode);
            for (const auto& label : known.labels)
                labelIndent = std::max(labelIndent, textWidth(dc, fontBody_, label + L"："));
            labelIndent = std::min(labelIndent + sc(6), innerW / 3);
        }
        std::vector<int> heights;
        heights.reserve(rows.size());
        int rowsH = 0;
        for (size_t i = 0; i < rows.size(); ++i) {
            const auto& row = rows[i];
            const HFONT font = row.focus ? fontLead_ : fontBody_;
            const int indent = row.label.empty() ? 0 : labelIndent;
            const int h = std::max(wrappedHeight(dc, font, row.text, innerW - indent),
                                   row.label.empty() ? 0 : lineHeight(dc, fontBody_));
            heights.push_back(h);
            rowsH += h + (i + 1 < rows.size() ? sc(9) : 0);
        }
        const int statusH = status.empty() ? 0 : wrappedHeight(dc, fontBody_, status, innerW);
        int contentH = rowsH + (rowsH > 0 && statusH > 0 ? sc(10) : 0) + statusH;
        const wchar_t* fallback = nullptr;
        if (contentH == 0) {
            fallback = L"（没有返回内容）";
            contentH = lineHeight(dc, fontBody_);
        }
        const int cardH = cardPad + headLineH + sc(10) + contentH + sc(14) + btnH + cardPad;
        const RECT cardR{x, y, right, y + cardH};
        card(dc, cardR);
        int cy = y + cardPad;
        text(dc, fontCard_, L"AI 详解", RECT{innerX, cy, innerX + sc(160), cy + headLineH}, theme_.ink,
             DT_LEFT | DT_SINGLELINE);
        const std::wstring meta = home::answerMetaText(searchTotalMs_, searchCacheHit_);
        if (!meta.empty())
            text(dc, fontTiny_, meta, RECT{innerR - sc(220), cy + sc(4), innerR, cy + headLineH},
                 theme_.faint, DT_RIGHT | DT_SINGLELINE | DT_END_ELLIPSIS);
        cy += headLineH + sc(10);
        if (fallback) {
            text(dc, fontBody_, fallback, RECT{innerX, cy, innerR, cy + contentH}, theme_.faint,
                 DT_LEFT | DT_SINGLELINE);
            cy += contentH;
        }
        for (size_t i = 0; i < rows.size(); ++i) {
            const auto& row = rows[i];
            const HFONT font = row.focus ? fontLead_ : fontBody_;
            const COLORREF color = row.label.empty() || row.focus ? theme_.ink : theme_.muted;
            if (!row.label.empty())
                text(dc, fontBody_, row.label, RECT{innerX, cy, innerX + labelIndent, cy + heights[i]},
                     theme_.muted, DT_LEFT | DT_TOP | DT_END_ELLIPSIS);
            const int left = innerX + (row.label.empty() ? 0 : labelIndent);
            text(dc, font, row.text, RECT{left, cy, innerR, cy + heights[i]}, color, DT_WORDBREAK);
            cy += heights[i] + sc(9);
        }
        if (statusH > 0) {
            COLORREF color = theme_.muted;
            if (phase == Phase::Error || phase == Phase::NeedsLoad) color = theme_.danger;
            else if (phase == Phase::Cancelled || phase == Phase::Truncated) color = theme_.warn;
            if (rowsH > 0) cy += sc(1);
            text(dc, fontBody_, status, RECT{innerX, cy, innerR, cy + statusH}, color, DT_WORDBREAK);
        }
        // One primary button per state, always in the same place at the bottom right of the card.
        const wchar_t* primaryLabel = L"重新查询";
        int primaryCmd = CmdSearchRetry;
        if (busy) { primaryLabel = L"停止"; primaryCmd = CmdSearchStop; }
        else if (phase == Phase::NeedsLoad) { primaryLabel = L"加载模型"; primaryCmd = CmdSearchLoad; }
        else if (phase == Phase::Error || phase == Phase::Cancelled || phase == Phase::Truncated) {
            primaryLabel = L"重试";
            primaryCmd = CmdSearchRetry;
        }
        const int pw = textWidth(dc, fontBold_, primaryLabel) + sc(30);
        button(dc, RECT{innerR - pw, cardR.bottom - cardPad - btnH, innerR, cardR.bottom - cardPad},
               primaryLabel, primaryCmd, BtnPrimary, controller_ != nullptr);
        y = cardR.bottom + sc(kGap);
    }

    // ---- 词典 card ----
    {
        const int cardPad = sc(20);
        const int innerX = x + cardPad, innerR = right - cardPad, innerW = innerR - innerX;
        const int headLineH = sc(22);
        // 中文查外语: the 词典 card shows the English counterpart from the answer's 英文 row,
        // not the Chinese query; until that row arrives it carries the one-line hint.
        const bool chinese = searchChineseLookup();
        const bool dictMode = searchSnapshot_.mode == Mode::Word ||
                              searchSnapshot_.mode == Mode::Phrase;
        const bool word = dictMode &&
                          (chinese ? !searchReverseTerm_.empty()
                                   : home::searchLooksUpDictionary(searchText_));
        const DictArea& dictArea = dictView_.layout(dc, innerW);
        const bool haveDict = word && !dictArea.blocks.empty();
        const std::wstring note = chinese ? home::reverseDictionaryNote(searchReverseTerm_)
                                          : home::dictionaryEmptyNote(searchText_, searchSnapshot_.mode);
        const int noteH = haveDict ? 0 : wrappedHeight(dc, fontBody_, note, innerW);
        const int bodyH = haveDict ? dictArea.height : std::max(noteH, lineHeight(dc, fontBody_));
        const int dictH = cardPad + headLineH + sc(10) + bodyH + cardPad;
        const RECT dictR{x, y, right, y + dictH};
        card(dc, dictR);
        int dy = y + cardPad;
        text(dc, fontCard_, L"词典", RECT{innerX, dy, innerX + sc(160), dy + headLineH}, theme_.ink,
             DT_LEFT | DT_SINGLELINE);
        dy += headLineH + sc(10);
        if (haveDict) {
            for (const auto& block : dictArea.blocks) {
                const int top = dy + block.top, bottom = dy + block.bottom;
                switch (block.kind) {
                case DictBlockRule:
                    line(dc, innerX, top, innerR, top, theme_.border, 1);
                    break;
                case DictBlockTitle:
                    dictView_.drawTitle(dc, block.text, RECT{innerX, top, innerR, bottom}, theme_.accent);
                    break;
                default:
                    if (block.line >= 0 && block.line < int(dictArea.lines.size()))
                        dictView_.drawLine(dc, dictArea.lines[size_t(block.line)], innerX, top, innerR,
                                           theme_.ink, theme_.muted, theme_.dictPos);
                    break;
                }
            }
        } else {
            text(dc, fontBody_, note, RECT{innerX, dy, innerR, dy + noteH}, theme_.muted, DT_WORDBREAK);
        }
        y = dictR.bottom + sc(kPad);
    }

    const int contentEnd = y;
    RestoreDC(dc, savedDc);
    // The content height has to add the scroll offset back (see drawSettings): otherwise a
    // long 详解 only scrolls half way down and the clamp creeps back and forth.
    drawScrollbar(dc, ScrollSearch, RECT{right + sc(6), bandTop, right + sc(14), bandBottom},
                  bandBottom - bandTop, contentEnd + searchScroll - bandTop);
    // Buttons that scrolled out of sight are not clickable (everything before hitsBefore — the
    // sidebar, the header, the window buttons — is untouched).
    hits_.erase(std::remove_if(hits_.begin() + std::ptrdiff_t(hitsBefore), hits_.end(),
                               [&](const Hit& h) {
                                   return h.r.bottom <= bandTop || h.r.top >= bandBottom;
                               }),
                hits_.end());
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

// ---------- 查词 ----------

// Enter in the header box / the magnifier: looks the typed text up in the 查词 page.
void HomeWindow::submitSearch() { startSearch(editText(editQuery_)); }

void HomeWindow::startSearch(const std::wstring& raw) {
    const std::wstring query = home::searchQuery(raw);
    if (query.empty()) {
        flash(L"先输入要查的内容", true);
        return;
    }
    // The same validation the 迷你查词 input row uses (空 / 过长 / 非法字符 come back with an
    // issue); a word, a phrase and a whole sentence are classified by classify() alone.
    Selection result = manual(query, L"", {});
    if (!result) {
        flash(std::wstring(describe(result.issue)), true);
        return;
    }
    if (section_ != HomeSection::Search) {
        section_ = HomeSection::Search;
        refreshData();
        hoverHit_ = -1;
        pressed_ = false;
        dragArea_ = ScrollNone;
    }
    scroll_[ScrollSearch] = 0;
    searchText_ = query;
    prepareSearch(result.snapshot);
    logEvent(L"home lookup mode=" + wideText(home::searchModeKey(query)));
    searchId_ = controller_ ? controller_->beginHomeSnapshot(searchSnapshot_) : 0;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// Puts the page in the state a fresh answer starts in. Called when a lookup is submitted and
// again when the Controller answers with Begin, so the two can never disagree.
void HomeWindow::prepareSearch(const Snapshot& snapshot) {
    searchSnapshot_ = snapshot;
    searchStarted_ = true;
    searchPhase_ = Phase::Querying;
    searchBody_.clear();
    searchError_.clear();
    searchTotalMs_ = -1;
    searchCacheHit_ = false;
    searchReverseTerm_.clear();
    // 词典 card: word / phrase only (a sentence has no headword), same rule as the popup.
    // 中文查外语 fills the card once the answer's 英文 row names the English word.
    const bool word = (searchSnapshot_.mode == Mode::Word || searchSnapshot_.mode == Mode::Phrase) &&
                      !containsHan(searchSnapshot_.selected);
    if (word) dictView_.setWord(searchText_);
    else dictView_.clear();
    refreshSearchPhonetics();
    // 收藏 star: is this word already in the 生词本?
    syncSavedSearch();
}

void HomeWindow::syncSavedSearch() {
    searchSaved_ = false;
    const auto target = vocabularyTarget(searchSnapshot_, searchReverseTerm_);
    if (target.empty()) return;
    const std::string selected = narrowText(std::wstring(target));
    for (const auto& entry : vocab_) {
        if (entry.selected == selected) { searchSaved_ = true; break; }
    }
}

bool HomeWindow::searchChineseLookup() const {
    return searchStarted_ && containsHan(searchText_);
}

std::wstring HomeWindow::searchEnglishTerm() const {
    if (!searchChineseLookup()) return {};
    const Phase phase = searchPhaseNow();
    return chineseAnswerEnglish(searchBody_, phase != Phase::Querying && phase != Phase::LoadingModel);
}

void HomeWindow::syncReverseSearch() {
    if (!searchChineseLookup()) return;
    normalizeEnglishLabel(searchBody_, searchText_);
    const std::wstring term = searchEnglishTerm();
    if (term == searchReverseTerm_) return;
    searchReverseTerm_ = term;
    syncSavedSearch();
    const bool wordMode = searchSnapshot_.mode == Mode::Word ||
                          searchSnapshot_.mode == Mode::Phrase;
    if (wordMode && !term.empty()) dictView_.setWord(term);
    else dictView_.clear();
    refreshSearchPhonetics();
}

void HomeWindow::refreshSearchPhonetics() {
    searchIpa_[0].clear();
    searchIpa_[1].clear();
    if (searchText_.empty()) return;
    if (searchSnapshot_.mode != Mode::Word && searchSnapshot_.mode != Mode::Phrase) return;
    // 中文查外语: the IPA belongs to the English word of the answer, not the Chinese query.
    const std::wstring word = searchChineseLookup() ? searchReverseTerm_ : searchText_;
    if (word.empty()) return;
    // 英式 / 美式 音标: the phonetics table first, then the single IPA the comprehensive book
    // (or dictionary.json) prints, split on ';' — the same fallback chain the popup uses.
    dictionary::PhoneticPair pair = dictView_.index().phonetics(word);
    if (!pair.found) {
        std::string single;
        const std::vector<std::string> ipa = dictView_.entries().ipa();
        if (!ipa.empty()) single = ipa.front();
        if (single.empty() && lexicon_.size() > 0) {
            const dictionary::Lookup lookup = lexicon_.lookup(word);
            if (!lookup.ipa.empty()) single = lookup.ipa.front();
        }
        pair = dictionary::splitIpaPair(single);
    }
    if (!pair.uk.empty()) searchIpa_[0] = wideText(pair.uk);
    if (!pair.us.empty()) searchIpa_[1] = wideText(pair.us);
}

// The phase the page shows. A lookup that another query pushed off the single worker never
// gets its own final update (the id moved on), so it is reported as 已停止 instead of staying
// on 查询中 forever.
Phase HomeWindow::searchPhaseNow() const {
    if (!searchStarted_) return searchPhase_;
    const bool busy = searchPhase_ == Phase::Querying || searchPhase_ == Phase::LoadingModel;
    if (busy && controller_ && searchId_ && controller_->currentId() != searchId_)
        return Phase::Cancelled;
    return searchPhase_;
}

void HomeWindow::onUpdate(const Update& update) {
    if (!controller_) return;
    // Only this window's own query: the popup's lookups carry another generation and another
    // observer, so nothing of them can land here.
    if (update.id != controller_->currentId()) return;
    switch (update.kind) {
    case UpdateKind::Begin:
        prepareSearch(update.snapshot);
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case UpdateKind::Delta:
        searchBody_ += update.text;
        if (searchPhase_ == Phase::LoadingModel || searchPhase_ == Phase::Querying)
            searchPhase_ = Phase::Querying;
        syncReverseSearch();
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case UpdateKind::Phase:
        searchPhase_ = update.phase;
        if (update.phase == Phase::Error || update.phase == Phase::NeedsLoad)
            searchError_ = update.message;
        else
            searchError_.clear();
        searchTotalMs_ = update.totalMs;
        searchCacheHit_ = update.cacheHit;
        syncReverseSearch();
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    default: break;   // Capture / MiniPrefill belong to the popup and never come here
    }
}

void HomeWindow::saveSearchWord() {
    auto* store = controller_ ? controller_->store() : nullptr;
    const auto target = vocabularyTarget(searchSnapshot_, searchReverseTerm_);
    if (!store || !searchStarted_ || searchBody_.empty() || target.empty() || searchPhaseNow() != Phase::Done) {
        flash(L"没有可收藏的内容", true);
        return;
    }
    storage::VocabEntry entry;
    entry.mode = home::searchModeKey(searchText_);
    entry.selected = narrowText(std::wstring(target));
    entry.answer = narrowText(searchBody_);
    // 英式 / 美式 音标 kept apart, and the combined field filled for older readers of it.
    if (!searchIpa_[0].empty()) entry.ipaUk = narrowText(searchIpa_[0]);
    if (!searchIpa_[1].empty()) entry.ipaUs = narrowText(searchIpa_[1]);
    if (!searchIpa_[0].empty() && !searchIpa_[1].empty())
        entry.ipa = narrowText(searchIpa_[0] + L" · " + searchIpa_[1]);
    else if (!searchIpa_[0].empty()) entry.ipa = entry.ipaUk;
    else entry.ipa = entry.ipaUs;
    if (searchSnapshot_.level != Level::None)
        entry.sentence = narrowText(std::wstring(sentenceView(searchSnapshot_)));
    // 词性 / 释义 come from dictionary.json when it knows the word, so the 生词本 detail page
    // shows the same brief the popup saves. 中文查外语 looks the English counterpart up.
    std::vector<std::string> parts, defs;
    const std::wstring lookupWord = searchChineseLookup() ? searchReverseTerm_ : searchText_;
    if (lexicon_.size() > 0 && !lookupWord.empty()) {
        const dictionary::Lookup lookup = lexicon_.lookup(lookupWord);
        for (const auto& sense : lookup.senses) {
            if (!sense.partOfSpeech.empty()) parts.push_back(sense.partOfSpeech);
            const std::string& value = !sense.chinese.empty() ? sense.chinese : sense.definition;
            if (!value.empty()) defs.push_back(value);
        }
    }
    for (size_t i = 0; i < parts.size(); ++i)
        entry.partOfSpeech += (i ? " / " : "") + parts[i];
    for (size_t i = 0; i < defs.size(); ++i)
        entry.definition += (i ? "；" : "") + defs[i];
    if (target != searchText_) entry.definition = narrowText(searchText_);
    if (store->addVocabulary(std::move(entry))) {
        searchSaved_ = true;
        flash(L"已收藏到生词本");
    } else {
        flash(L"收藏失败", true);
    }
    refreshData();
}

bool HomeWindow::searchSpeaking(speech::Accent accent) const {
    return speech_ && speech_->speaking() && vocabActiveAccent_ == accent;
}

void HomeWindow::speakSearchWord(speech::Accent accent) {
    if (!speech_ || !searchStarted_) return;
    if (searchSpeaking(accent)) {
        speech_->stop();                 // clicking the reading accent again stops it
        return;
    }
    // 中文查外语 reads the English word of the answer, never the Chinese query.
    const std::wstring word = searchChineseLookup() ? searchReverseTerm_ : searchText_;
    if (word.empty()) return;
    vocabActiveAccent_ = accent;
    speech_->speak(word, settingsCurrent_.voice, accent);
}

void HomeWindow::copySearchAnswer() {
    if (searchBody_.empty()) return;
    if (!OpenClipboard(hwnd_)) {
        flash(L"复制失败", true);
        return;
    }
    bool ok = false;
    if (EmptyClipboard()) {
        const size_t bytes = (searchBody_.size() + 1) * sizeof(wchar_t);
        if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
            if (auto* target = static_cast<wchar_t*>(GlobalLock(memory))) {
                memcpy(target, searchBody_.c_str(), bytes);
                GlobalUnlock(memory);
                ok = SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
            }
            if (!ok) GlobalFree(memory);
        }
    }
    CloseClipboard();
    if (ok) flash(L"已复制解释");
    else flash(L"复制失败", true);
}

void HomeWindow::openSearchUrl(bool encyclopedia) {
    const std::wstring query = searchText_.empty() ? home::searchQuery(editText(editQuery_)) : searchText_;
    if (query.empty()) {
        flash(L"先输入要查的内容", true);
        return;
    }
    const auto& hook = encyclopedia ? hooks_.openEncyclopedia : hooks_.openWebSearch;
    if (hook) hook(query);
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
    // 网页搜索 / 百科: the engine chips and the 自定义 template round-trip through the config.
    pendingWebEngine_ = current.webSearchEngine;
    pendingWebEncyclopedia_ = current.webEncyclopedia;
    if (editWebTemplate_) SetWindowTextW(editWebTemplate_, current.webSearchTemplate.c_str());
    // 开机自动启动 is not in config.json: the registry answers, every time the page opens.
    autostartOn_ = hooks_.autostartEnabled ? hooks_.autostartEnabled() : false;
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
    // 网页搜索 / 百科: the engine chips are picked here (data, not text), the template is typed.
    if (!validateWebSettings(pendingWebEngine_, pendingWebEncyclopedia_, editText(editWebTemplate_),
                             &values, &error)) {
        settingsError_ = error;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    // validateSettings only reads the text fields; the 朗读 values are picked here rather than
    // typed, so they are copied over from the segmented control. The 启动与常规 switches are
    // applied on click and are carried over so a 保存设置 never puts an old value back.
    values.readAloud = pendingReadAloud_;
    values.voice = settingsCurrent_.voice;
    values.silentStart = settingsCurrent_.silentStart;
    values.preloadModel = settingsCurrent_.preloadModel;
    values.closeToTray = settingsCurrent_.closeToTray;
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

// 启动与常规 (and the two overview quick switches): one click, applied and written at once.
// The window only flips its own state when the hook reports success, so a registry write that
// was refused (or a config.json that could not be saved) leaves the switch where it was.
void HomeWindow::applyStartupSwitch(StartupSwitch which, bool on) {
    std::wstring error;
    if (hooks_.applySwitch && !hooks_.applySwitch(which, on, &error)) {
        flash(error.empty() ? L"没能修改这一项，请检查磁盘权限。" : error, true);
        // The checkbox state is whatever is still true: re-read the registry / config.
        refreshData();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    switch (which) {
    case StartupSwitch::Autostart: autostartOn_ = on; break;
    case StartupSwitch::SilentStart: settingsCurrent_.silentStart = on; break;
    case StartupSwitch::PreloadModel: settingsCurrent_.preloadModel = on; break;
    case StartupSwitch::CloseToTray: settingsCurrent_.closeToTray = on; break;
    }
    flash(on ? L"已开启" : L"已关闭");
    InvalidateRect(hwnd_, nullptr, FALSE);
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
    } else if (id == kEditQuery && code == EN_CHANGE) {
        // The rest of the page (including long dictionary entries) is unchanged.
        InvalidateRect(editQuery_, nullptr, TRUE);
    } else if ((id == kEditHotkey || id == kEditHover || id == kEditMini) && code == EN_CHANGE) {
        // The hints next to the 悬停取词 / 迷你查词 fields follow what is typed there (the merge
        // note appears the moment the two shortcuts match, whichever field was edited).
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (code == EN_SETFOCUS || code == EN_KILLFOCUS) {
        if (id == kEditSearch || id == kEditNote || id == kEditSource || id == kEditHotkey ||
            id == kEditHover || id == kEditMini || id == kEditTemp || id == kEditIdle ||
            id == kEditQuery) {
            if ((id == kEditHotkey || id == kEditHover || id == kEditMini) && hooks_.recordShortcut)
                hooks_.recordShortcut(code == EN_SETFOCUS ? GetDlgItem(hwnd_, id) : nullptr);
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
    } else if (section_ == HomeSection::Search) {
        scrollTo(ScrollSearch, scroll_[ScrollSearch] - notches * step);
    }
}

void HomeWindow::execute(int cmd, int data) {
    switch (cmd) {
    case CmdNavOverview: goTo(HomeSection::Overview); break;
    case CmdNavSearch: goTo(HomeSection::Search); break;
    case CmdNavVocabulary: goTo(HomeSection::Vocabulary); break;
    case CmdNavHistory: goTo(HomeSection::History); break;
    case CmdNavSettings: goTo(HomeSection::Settings); break;
    // 查词: the prompt on the 概览 page and the magnifier both work on the header's EDIT.
    case CmdSearchFocus:
        if (editQuery_) {
            SetFocus(editQuery_);
            const int end = GetWindowTextLengthW(editQuery_);
            SendMessageW(editQuery_, EM_SETSEL, 0, end);
        }
        break;
    case CmdSearchSubmit: submitSearch(); break;
    case CmdSearchSpeakUk:
        speakSearchWord(speech::Accent::Uk);
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case CmdSearchSpeakUs:
        speakSearchWord(speech::Accent::Us);
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case CmdSearchSave: saveSearchWord(); break;
    case CmdSearchCopy: copySearchAnswer(); break;
    case CmdSearchWeb: openSearchUrl(false); break;
    case CmdSearchWiki: openSearchUrl(true); break;
    case CmdSearchRetry:
        if (controller_ && searchStarted_) {
            prepareSearch(searchSnapshot_);
            searchId_ = controller_->beginHomeSnapshot(searchSnapshot_);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        break;
    case CmdSearchStop:
        if (controller_) controller_->cancel();
        searchPhase_ = Phase::Cancelled;
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case CmdSearchLoad:
        if (controller_) controller_->requestLoad();
        InvalidateRect(hwnd_, nullptr, FALSE);
        break;
    case CmdMinimize: ShowWindow(hwnd_, SW_MINIMIZE); break;
    // ✕: hide to the tray or quit, whichever 关闭主窗口最小化到托盘 says (Esc always hides).
    case CmdClose: if (hooks_.closeWindow) hooks_.closeWindow(); else hide(); break;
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
    // 网页搜索 card: pick the 搜索 (or 词典) engine and the 百科 engine; 保存设置 writes them.
    case CmdPickWebEngine:
        if (data >= 0 && data < int(web::engines().size()) &&
            web::isSearchEngineKey(web::engines()[size_t(data)].key)) {
            pendingWebEngine_ = web::engines()[size_t(data)].key;
            logEvent(L"web pick engine=" + pendingWebEngine_);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        break;
    case CmdPickWebEncyclopedia:
        if (data >= 0 && data < int(web::engines().size()) &&
            web::isEncyclopediaKey(web::engines()[size_t(data)].key)) {
            pendingWebEncyclopedia_ = web::engines()[size_t(data)].key;
            logEvent(L"web pick encyclopedia=" + pendingWebEncyclopedia_);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        break;
    // 启动与常规: the four switches apply themselves (no 保存设置 involved).
    case CmdToggleAutostart: applyStartupSwitch(StartupSwitch::Autostart, !autostartOn_); break;
    case CmdToggleSilentStart:
        applyStartupSwitch(StartupSwitch::SilentStart, !settingsCurrent_.silentStart);
        break;
    case CmdTogglePreloadModel:
        applyStartupSwitch(StartupSwitch::PreloadModel, !settingsCurrent_.preloadModel);
        break;
    case CmdToggleCloseToTray:
        applyStartupSwitch(StartupSwitch::CloseToTray, !settingsCurrent_.closeToTray);
        break;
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

void HomeWindow::testCommand(int cmd, int data) {
    if (!testHook_) return;
    execute(cmd, data);
    InvalidateRect(hwnd_, nullptr, FALSE);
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
    case WM_APP_UPDATE: {
        // The 查词 answer of this window (the popup receives its own ones); the update was
        // heap-allocated by the Controller and is deleted here, exactly like in the popup.
        auto* update = reinterpret_cast<Update*>(l);
        if (update) {
            onUpdate(*update);
            delete update;
        }
        return 0;
    }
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
        if (controller_) controller_->setHomeNotify(nullptr);
        hwnd_ = nullptr;
        return 0;
    default: break;
    }
    return DefWindowProcW(hwnd_, msg, w, l);
}
} // namespace reader::app
