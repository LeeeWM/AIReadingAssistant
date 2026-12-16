#include "app/popup.h"
#include "app/config.h"
#include "core/selection.h"
#include <commctrl.h>
#include <windowsx.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string_view>

namespace reader::app {
namespace {
constexpr wchar_t kClass[] = L"ReadingAssistantPopup";
constexpr UINT_PTR kToastTimer = 1;
constexpr UINT_PTR kNoticeTimer = 2;
constexpr UINT kEditTargetId = 101;
constexpr UINT kEditContextId = 102;
constexpr wchar_t kManualHintDefault[] =
    L"粘贴原句后点击「查询」。在「原句」里用鼠标选中目标词，可指明同句重复词的位置。";

int clampInt(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
std::string modeKey(Mode mode) {
    switch (mode) {
    case Mode::Word: return "word";
    case Mode::Phrase: return "phrase";
    case Mode::Sentence: return "sentence";
    case Mode::Nuance: return "nuance";
    case Mode::Concept: return "concept";
    }
    return "word";
}
std::string joinList(const std::vector<std::string>& items, const char* separator) {
    std::string out;
    for (const auto& item : items) {
        if (item.empty()) continue;
        if (!out.empty()) out += separator;
        out += item;
    }
    return out;
}
} // namespace

Popup::Theme Popup::readTheme() {
    DWORD light = 1, size = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    if (light) return {RGB(0xFA, 0xF9, 0xF4), RGB(0x1F, 0x2A, 0x26), RGB(0x63, 0x72, 0x6D),
                       RGB(0x0B, 0x6B, 0x54), RGB(0xCB, 0xD6, 0xD0), RGB(0xE7, 0xEE, 0xE9),
                       RGB(0xB3, 0x26, 0x1E), RGB(0x8A, 0x5A, 0x00)};
    return {RGB(0x1B, 0x24, 0x22), RGB(0xE8, 0xED, 0xE8), RGB(0x9F, 0xB1, 0xAC), RGB(0x7F, 0xD9, 0xBD),
            RGB(0x3A, 0x4B, 0x46), RGB(0x26, 0x33, 0x2F), RGB(0xF2, 0xB8, 0xB5), RGB(0xE8, 0xC0, 0x6A)};
}

Popup::Popup(HINSTANCE instance, Controller* controller)
    : instance_(instance), controller_(controller), theme_(readTheme()) {
    store_ = controller_ ? controller_->store() : nullptr;
    lexicon_ = std::make_unique<dictionary::Lexicon>();
    std::wstring dictionaryPath;
    wchar_t overridePath[2048]{};
    const DWORD overrideLength = GetEnvironmentVariableW(L"READING_ASSISTANT_DICTIONARY", overridePath, 2048);
    if (overrideLength && overrideLength < 2048) dictionaryPath.assign(overridePath, overrideLength);
    else dictionaryPath = appDataDir() + L"\\dictionary.json";
    lexicon_->loadFile(dictionaryPath);
    if (controller_) {
        const auto& meta = lexicon_->metadata();
        std::string version;
        if (lexicon_->size() > 0) {
            version = meta.version;
            if (!meta.name.empty()) version = meta.name + (version.empty() ? "" : ":" + version);
        }
        controller_->setDictionaryVersion(version);
    }
}

Popup::~Popup() {
    delete learning_;
    learning_ = nullptr;
    destroyFonts();
    if (editTarget_) DestroyWindow(editTarget_);
    if (editContext_) DestroyWindow(editContext_);
    if (hwnd_) DestroyWindow(hwnd_);
}

int Popup::dpi() const { return dpi_; }
int Popup::sc(int v) const { return MulDiv(v, dpi_, 96); }

HFONT Popup::makeFont(int px, int weight) const {
    return CreateFontW(-sc(px), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
}
void Popup::createFonts() {
    destroyFonts();
    fontHeading_ = makeFont(16, 600);
    fontBody_ = makeFont(15, 400);
    fontSmall_ = makeFont(12, 400);
    fontChip_ = makeFont(14, 400);
}
void Popup::destroyFonts() {
    for (HFONT* f : {&fontHeading_, &fontBody_, &fontSmall_, &fontChip_}) {
        if (*f) { DeleteObject(*f); *f = nullptr; }
    }
}

bool Popup::create() {
    WNDCLASSEXW wc{sizeof(WNDCLASSEXW)};
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &Popup::proc;
    wc.hInstance = instance_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClass;
    RegisterClassExW(&wc);
    hwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kClass, L"阅读助手", WS_POPUP,
                            0, 0, 40, 20, nullptr, nullptr, instance_, this);
    if (!hwnd_) return false;
    dpi_ = GetDpiForWindow(hwnd_);
    if (!dpi_) dpi_ = 96;
    createFonts();
    editTarget_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL,
                                  0, 0, 10, 10, hwnd_, reinterpret_cast<HMENU>(INT_PTR(kEditTargetId)),
                                  instance_, nullptr);
    editContext_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                   WS_CHILD | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN | WS_VSCROLL,
                                   0, 0, 10, 10, hwnd_, reinterpret_cast<HMENU>(INT_PTR(kEditContextId)),
                                   instance_, nullptr);
    if (!editTarget_ || !editContext_) return false;
    SendMessageW(editTarget_, WM_SETFONT, WPARAM(fontBody_), TRUE);
    SendMessageW(editContext_, WM_SETFONT, WPARAM(fontBody_), TRUE);
    SetWindowSubclass(editTarget_, &Popup::editProc, 1, DWORD_PTR(this));
    SetWindowSubclass(editContext_, &Popup::editProc, 2, DWORD_PTR(this));
    return true;
}

bool Popup::owns(HWND window) const {
    return window && (window == hwnd_ || window == editTarget_ || window == editContext_);
}

// ---------- text metrics ----------

int Popup::textHeight(HDC dc, HFONT font, const std::wstring& text, int width, bool wrap) const {
    if (text.empty()) return 0;
    const HGDIOBJ old = SelectObject(dc, font);
    RECT r{0, 0, width, 0};
    DrawTextW(dc, text.c_str(), int(text.size()), &r, DT_CALCRECT | DT_NOPREFIX | (wrap ? DT_WORDBREAK : DT_SINGLELINE));
    SelectObject(dc, old);
    return r.bottom;
}
int Popup::textWidth(HDC dc, HFONT font, const std::wstring& text) const {
    if (text.empty()) return 0;
    const HGDIOBJ old = SelectObject(dc, font);
    RECT r{0, 0, 0, 0};
    DrawTextW(dc, text.c_str(), int(text.size()), &r, DT_CALCRECT | DT_NOPREFIX | DT_SINGLELINE);
    SelectObject(dc, old);
    return int(r.right);
}
int Popup::lineHeight(HDC dc, HFONT font) const {
    const HGDIOBJ old = SelectObject(dc, font);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    return tm.tmHeight + tm.tmExternalLeading;
}

// ---------- content helpers ----------

std::wstring Popup::levelText() const {
    if (!haveSnapshot_) return {};
    return snapshot_.level == Level::Sentence ? L"仅原句"
         : snapshot_.level == Level::None ? L"无语境" : L"完整语境";
}

bool Popup::hasContextExtra() const {
    return haveSnapshot_ &&
           (snapshot_.level == Level::Sentence || snapshot_.level == Level::Full) &&
           snapshot_.context.size() > snapshot_.selected.size();
}

std::wstring Popup::contextPreview() const {
    const Snapshot& s = snapshot_;
    if (s.span.end > s.context.size() || s.span.start > s.span.end) return s.context;
    return s.context.substr(0, s.span.start) + L"【" +
           s.context.substr(s.span.start, s.span.end - s.span.start) + L"】" + s.context.substr(s.span.end);
}

std::wstring Popup::statusText() const {
    if (!notice_.empty()) return notice_;
    switch (phase_) {
    case Phase::LoadingModel: return L"正在加载模型…";
    case Phase::Querying: return body_.empty() ? L"查询中…" : L"";
    case Phase::Done: return L"";
    case Phase::Cancelled: return L"已停止";
    case Phase::Truncated: return L"已截断（达到长度上限）";
    case Phase::Error: return error_.empty() ? L"出错了，请重试" : error_;
    case Phase::NeedsLoad: return error_.empty() ? L"模型未加载，请点击「加载模型」" : error_;
    }
    return {};
}

std::vector<std::pair<int, std::wstring>> Popup::footerButtons() const {
    std::vector<std::pair<int, std::wstring>> buttons;
    const bool busy = phase_ == Phase::Querying || phase_ == Phase::LoadingModel;
    if (busy) buttons.emplace_back(int(CmdStop), L"停止");
    else if (phase_ == Phase::NeedsLoad) {
        buttons.emplace_back(int(CmdLoad), L"加载模型");
    } else if (phase_ == Phase::Error || phase_ == Phase::Cancelled) {
        if (haveSnapshot_) buttons.emplace_back(int(CmdRetry), L"重试");
        if (!body_.empty()) buttons.emplace_back(int(CmdCopy), L"复制");
    } else if (!body_.empty()) {
        if (phase_ == Phase::Done) buttons.emplace_back(int(CmdSave), L"收藏");
        buttons.emplace_back(int(CmdCopy), L"复制");
    }
    if (hasContextExtra())
        buttons.emplace_back(int(CmdContext),
                             contextOpen_ ? L"收起"
                                          : (snapshot_.level == Level::Full ? L"上下文" : L"原句"));
    buttons.emplace_back(int(CmdManual), L"手动");
    buttons.emplace_back(int(CmdLearning), L"生词本");
    buttons.emplace_back(int(CmdPin), pinned_ ? L"已固定" : L"固定");
    buttons.emplace_back(int(CmdClose), L"关闭");
    return buttons;
}

// ---------- layout ----------

Popup::Layout Popup::computeLayout(HDC dc) {
    Layout L;
    const int PAD = sc(14), GAP = sc(8);
    hits_.clear();
    if (screen_ == Screen::Toast) {
        const int tw = textWidth(dc, fontBody_, toast_);
        L.width = clampInt(tw + 2 * PAD, sc(120), sc(380));
        L.height = 2 * PAD + lineHeight(dc, fontBody_);
        return L;
    }
    if (screen_ == Screen::Manual) {
        L.width = sc(430);
        const int content = L.width - 2 * PAD;
        int y = PAD + lineHeight(dc, fontHeading_) + sc(8);
        y += textHeight(dc, fontSmall_, manualHint_, content, true) + sc(12);
        y += lineHeight(dc, fontSmall_) + sc(4);
        L.editTarget = {PAD, y, L.width - PAD, y + sc(26)};
        y += sc(26) + sc(10);
        y += lineHeight(dc, fontSmall_) + sc(4);
        L.editContext = {PAD, y, L.width - PAD, y + sc(84)};
        y += sc(84) + sc(8);
        y += textHeight(dc, fontSmall_, L"在「原句」里用鼠标选中目标词，可指明同句重复词的位置。", content, true) + sc(10);
        const int btnH = sc(28);
        const int w2 = textWidth(dc, fontChip_, L"关闭") + sc(22);
        const int w1 = textWidth(dc, fontChip_, L"查询") + sc(22);
        const RECT close{PAD, 0, 0, 0};
        (void)close;
        const RECT r2{L.width - PAD - w2, y, L.width - PAD, y + btnH};
        const RECT r1{r2.left - GAP - w1, y, r2.left - GAP, y + btnH};
        L.hits.push_back({r1, CmdRun});
        L.hits.push_back({r2, CmdManualClose});
        hits_ = L.hits;
        L.height = y + btnH + PAD;
        return L;
    }

    // Result
    L.width = sc(420);
    const int content = L.width - 2 * PAD;
    int y = PAD;
    y += lineHeight(dc, fontHeading_) + sc(8);

    // Optional offline-dictionary hint (omitted when no dictionary is loaded)
    if (!dictLine_.empty()) {
        const int dh = textHeight(dc, fontSmall_, dictLine_, content, true);
        L.dict = {PAD, y, L.width - PAD, y + dh};
        y += dh + sc(6);
    }

    // Mode chips
    L.chipsTop = y;
    const wchar_t* labels[5] = {L"单词", L"短语", L"句子", L"文学细读", L"学术概念"};
    const int chipH = lineHeight(dc, fontChip_) + sc(8);
    int x = PAD;
    for (int i = 0; i < 5; ++i) {
        const int w = textWidth(dc, fontChip_, labels[i]) + sc(16);
        L.chips[i] = {x, y, x + w, y + chipH};
        L.hits.push_back({L.chips[i], CmdWord + i});
        x += w + sc(4);
    }
    y += chipH + sc(8);

    // Context preview
    if (contextOpen_ && hasContextExtra()) {
        const std::wstring preview = contextPreview();
        int h = textHeight(dc, fontBody_, preview, content, true);
        h = std::min(h, sc(84));
        L.ctx = {PAD, y, L.width - PAD, y + h};
        y += h + sc(8);
    }

    // Body
    const int bodyH = body_.empty() ? 0 : textHeight(dc, fontBody_, body_, content, true);
    bodyContentH_ = bodyH;
    bodyVisibleH_ = std::min(bodyH, sc(320));
    scrollY_ = clampInt(scrollY_, 0, std::max(0, bodyH - bodyVisibleH_));
    L.body = {PAD, y, L.width - PAD, y + bodyVisibleH_};
    L.bodyVisibleH = bodyVisibleH_;
    L.bodyContentH = bodyH;
    y += bodyVisibleH_ + sc(8);

    // Status line
    L.status = {PAD, y, L.width - PAD, y + lineHeight(dc, fontSmall_)};
    y += lineHeight(dc, fontSmall_) + sc(8);

    // Footer buttons (right aligned, wrap if needed)
    const auto buttons = footerButtons();
    const int btnH = sc(26);
    int rowTop = y, right = L.width - PAD;
    for (const auto& [cmd, label] : buttons) {
        const int w = textWidth(dc, fontChip_, label) + sc(20);
        if (right - w < PAD && right < L.width - PAD) {
            rowTop += btnH + sc(4);
            right = L.width - PAD;
        }
        const RECT r{right - w, rowTop, right, rowTop + btnH};
        L.hits.push_back({r, cmd});
        right -= w + sc(6);
    }
    L.height = rowTop + btnH + PAD;
    hits_ = L.hits;
    return L;
}

void Popup::resizeTo(int width, int height, bool placeBesideAnchor) {
    if (placeBesideAnchor && hasAnchor_) { placeBeside(anchor_, width, height); return; }
    clampIntoWorkArea(width, height);
}

void Popup::placeBeside(const RECT& anchor, int width, int height) {
    MONITORINFO mi{sizeof(MONITORINFO)};
    const HMONITOR monitor = MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST);
    GetMonitorInfoW(monitor, &mi);
    const RECT& work = mi.rcWork;
    const int margin = sc(8), gap = sc(12);
    int x = clampInt(anchor.left, work.left + margin, std::max(work.left + margin, work.right - width - margin));
    int y = anchor.bottom + gap;
    if (y + height > work.bottom - margin) y = anchor.top - gap - height;
    if (y < work.top + margin) y = work.top + margin;
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void Popup::placeNearCursor(int width, int height) {
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO mi{sizeof(MONITORINFO)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT& work = mi.rcWork;
    const int margin = sc(8);
    int x = clampInt(cursor.x + sc(14), work.left + margin, std::max(work.left + margin, work.right - width - margin));
    int y = clampInt(cursor.y + sc(18), work.top + margin, std::max(work.top + margin, work.bottom - height - margin));
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void Popup::clampIntoWorkArea(int width, int height) {
    RECT current{};
    GetWindowRect(hwnd_, &current);
    MONITORINFO mi{sizeof(MONITORINFO)};
    GetMonitorInfoW(MonitorFromRect(&current, MONITOR_DEFAULTTONEAREST), &mi);
    const RECT& work = mi.rcWork;
    const int margin = sc(8);
    int x = clampInt(current.left, work.left + margin, std::max(work.left + margin, work.right - width - margin));
    int y = clampInt(current.top, work.top + margin, std::max(work.top + margin, work.bottom - height - margin));
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE);
}

void Popup::syncEditVisibility(const Layout& L) {
    const bool manual = screen_ == Screen::Manual;
    if (!manual) {
        ShowWindow(editTarget_, SW_HIDE);
        ShowWindow(editContext_, SW_HIDE);
        return;
    }
    SetWindowPos(editTarget_, nullptr, L.editTarget.left, L.editTarget.top,
                 L.editTarget.right - L.editTarget.left, L.editTarget.bottom - L.editTarget.top, SWP_NOZORDER | SWP_NOACTIVATE);
    SetWindowPos(editContext_, nullptr, L.editContext.left, L.editContext.top,
                 L.editContext.right - L.editContext.left, L.editContext.bottom - L.editContext.top, SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(editTarget_, SW_SHOW);
    ShowWindow(editContext_, SW_SHOW);
}

void Popup::refresh() {
    HDC dc = GetDC(hwnd_);
    const Layout L = computeLayout(dc);
    ReleaseDC(hwnd_, dc);
    syncEditVisibility(L);
    resizeTo(L.width, L.height, false);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// ---------- painting ----------

void Popup::drawText(HDC dc, HFONT font, const std::wstring& text, RECT rect, COLORREF color, UINT flags) const {
    const HGDIOBJ old = SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text.c_str(), int(text.size()), &rect, flags | DT_NOPREFIX);
    SelectObject(dc, old);
}

void Popup::drawButton(HDC dc, const Hit& hit, const std::wstring& label, bool active) const {
    if (active || hit.cmd == hoverCmd_) {
        HBRUSH brush = CreateSolidBrush(theme_.hover);
        FillRect(dc, &hit.r, brush);
        DeleteObject(brush);
    }
    RECT text = hit.r;
    drawText(dc, fontChip_, label, text, active ? theme_.accent : theme_.ink,
             DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (active) {
        RECT underline{hit.r.left + sc(4), hit.r.bottom - sc(2), hit.r.right - sc(4), hit.r.bottom};
        HBRUSH brush = CreateSolidBrush(theme_.accent);
        FillRect(dc, &underline, brush);
        DeleteObject(brush);
    }
}

void Popup::paint(HDC target) {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    if (rc.right <= 0 || rc.bottom <= 0) return;
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, rc.right, rc.bottom);
    const HGDIOBJ oldBitmap = SelectObject(dc, bitmap);

    HBRUSH bg = CreateSolidBrush(theme_.bg);
    FillRect(dc, &rc, bg);
    DeleteObject(bg);
    HBRUSH border = CreateSolidBrush(theme_.line);
    FrameRect(dc, &rc, border);
    DeleteObject(border);

    const Layout L = computeLayout(dc);
    const int PAD = sc(14);

    if (screen_ == Screen::Toast) {
        RECT r{PAD, PAD, rc.right - PAD, rc.bottom - PAD};
        drawText(dc, fontBody_, toast_, r, theme_.ink, DT_SINGLELINE | DT_END_ELLIPSIS | DT_VCENTER);
    } else if (screen_ == Screen::Manual) {
        RECT title{PAD, PAD, rc.right - PAD, PAD + lineHeight(dc, fontHeading_)};
        drawText(dc, fontHeading_, L"手动查询", title, theme_.ink, DT_SINGLELINE);
        int y = title.bottom + sc(8);
        const int content = L.width - 2 * PAD;
        const int hintH = textHeight(dc, fontSmall_, manualHint_, content, true);
        RECT hint{PAD, y, L.width - PAD, y + hintH};
        drawText(dc, fontSmall_, manualHint_, hint, manualError_ ? theme_.error : theme_.muted, DT_WORDBREAK);
        y += hintH + sc(12);
        RECT label1{PAD, y, L.width - PAD, y + lineHeight(dc, fontSmall_)};
        drawText(dc, fontSmall_, L"所选文字", label1, theme_.muted, DT_SINGLELINE);
        RECT label2{PAD, L.editContext.top - sc(4) - lineHeight(dc, fontSmall_), L.width - PAD,
                    L.editContext.top - sc(4)};
        drawText(dc, fontSmall_, L"原句 / 上下文（可留空）", label2, theme_.muted, DT_SINGLELINE);
        RECT hint2{PAD, L.editContext.bottom + sc(8), L.width - PAD,
                   L.editContext.bottom + sc(8) + sc(18)};
        drawText(dc, fontSmall_, L"在「原句」里用鼠标选中目标词，可指明同句重复词的位置。", hint2,
                 theme_.muted, DT_WORDBREAK);
        for (const auto& hit : L.hits)
            drawButton(dc, hit, hit.cmd == CmdRun ? L"查询" : L"关闭", false);
    } else {
        // Heading + context-level tag
        const int headH = lineHeight(dc, fontHeading_);
        const std::wstring tag = levelText();
        const int tagW = textWidth(dc, fontSmall_, tag) + sc(10);
        RECT tagRect{rc.right - PAD - tagW, PAD + sc(3), rc.right - PAD, PAD + headH + sc(3)};
        drawText(dc, fontSmall_, tag, tagRect, theme_.muted, DT_RIGHT | DT_SINGLELINE);
        RECT headRect{PAD, PAD, rc.right - PAD - tagW, PAD + headH};
        drawText(dc, fontHeading_, snapshot_.selected, headRect, theme_.ink,
                 DT_SINGLELINE | DT_END_ELLIPSIS);

        // Optional dictionary hint
        if (!dictLine_.empty())
            drawText(dc, fontSmall_, dictLine_, L.dict, theme_.muted, DT_WORDBREAK);

        // Mode chips
        const wchar_t* labels[5] = {L"单词", L"短语", L"句子", L"文学细读", L"学术概念"};
        for (int i = 0; i < 5; ++i) {
            const bool active = int(snapshot_.mode) == i;
            RECT r = L.chips[i];
            drawText(dc, fontChip_, labels[i], r, active ? theme_.accent : theme_.muted,
                     DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            if (active) {
                RECT underline{r.left + sc(8), r.bottom - sc(2), r.right - sc(8), r.bottom};
                HBRUSH brush = CreateSolidBrush(theme_.accent);
                FillRect(dc, &underline, brush);
                DeleteObject(brush);
            }
        }

        // Context preview
        if (contextOpen_ && hasContextExtra()) {
            drawText(dc, fontBody_, contextPreview(), L.ctx, theme_.muted, DT_WORDBREAK);
        }

        // Body with scrolling
        if (bodyContentH_ > 0) {
            const int saved = SaveDC(dc);
            IntersectClipRect(dc, L.body.left, L.body.top, L.body.right, L.body.bottom);
            RECT r{L.body.left, L.body.top - scrollY_, L.body.right, L.body.top - scrollY_ + bodyContentH_};
            drawText(dc, fontBody_, body_, r, theme_.ink, DT_WORDBREAK);
            RestoreDC(dc, saved);
            const int maxScroll = bodyContentH_ - bodyVisibleH_;
            if (maxScroll > 0) {
                const int trackX = L.width - sc(7);
                const int trackTop = L.body.top, trackH = bodyVisibleH_;
                const int thumbH = std::max(sc(18), trackH * bodyVisibleH_ / bodyContentH_);
                const int thumbY = trackTop + (trackH - thumbH) * scrollY_ / maxScroll;
                RECT thumb{trackX, thumbY, trackX + sc(3), thumbY + thumbH};
                HBRUSH brush = CreateSolidBrush(theme_.line);
                FillRect(dc, &thumb, brush);
                DeleteObject(brush);
            }
        }

        // Status line + timing
        const std::wstring status = statusText();
        COLORREF statusColor = theme_.muted;
        if (!notice_.empty()) statusColor = theme_.accent;
        else if (phase_ == Phase::Error) statusColor = theme_.error;
        else if (phase_ == Phase::Cancelled || phase_ == Phase::Truncated) statusColor = theme_.warn;
        drawText(dc, fontSmall_, status, L.status, statusColor, DT_SINGLELINE | DT_END_ELLIPSIS);
        if (totalMs_ >= 0) {
            wchar_t timing[32];
            std::swprintf(timing, 32, L"%.2f s", double(totalMs_) / 1000.0);
            RECT tr = L.status;
            drawText(dc, fontSmall_, timing, tr, theme_.muted, DT_RIGHT | DT_SINGLELINE);
        }

        // Footer buttons (hits_ includes chips first: skip those)
        for (int i = 3; i < int(L.hits.size()); ++i) {
            const int cmd = L.hits[i].cmd;
            std::wstring label;
            switch (cmd) {
            case CmdContext:
                label = contextOpen_ ? L"收起"
                                     : (snapshot_.level == Level::Full ? L"上下文" : L"原句");
                break;
            case CmdCopy: label = L"复制"; break;
            case CmdSave: label = L"收藏"; break;
            case CmdLearning: label = L"生词本"; break;
            case CmdStop: label = L"停止"; break;
            case CmdRetry: label = L"重试"; break;
            case CmdLoad: label = L"加载模型"; break;
            case CmdPin: label = pinned_ ? L"已固定" : L"固定"; break;
            case CmdClose: label = L"关闭"; break;
            case CmdManual: label = L"手动"; break;
            default: break;
            }
            drawButton(dc, L.hits[i], label, false);
        }
    }

    BitBlt(target, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

// ---------- interaction ----------

int Popup::hitAt(POINT pt) const {
    for (const auto& hit : hits_)
        if (PtInRect(&hit.r, pt)) return hit.cmd;
    return CmdNone;
}

void Popup::execute(int cmd) {
    switch (cmd) {
    case CmdWord: switchMode(Mode::Word); break;
    case CmdPhrase: switchMode(Mode::Phrase); break;
    case CmdSentence: switchMode(Mode::Sentence); break;
    case CmdNuance: switchMode(Mode::Nuance); break;
    case CmdConcept: switchMode(Mode::Concept); break;
    case CmdSave: saveVocabulary(); break;
    case CmdLearning: openLearning(); break;
    case CmdContext: contextOpen_ = !contextOpen_; refresh(); break;
    case CmdCopy: {
        bool copied = false;
        if (!body_.empty() && OpenClipboard(hwnd_)) {
            EmptyClipboard();
            const size_t bytes = (body_.size() + 1) * sizeof(wchar_t);
            if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
                if (void* data = GlobalLock(memory)) {
                    memcpy(data, body_.c_str(), bytes);
                    GlobalUnlock(memory);
                    if (SetClipboardData(CF_UNICODETEXT, memory)) copied = true;
                    else GlobalFree(memory);
                } else GlobalFree(memory);
            }
            CloseClipboard();
        }
        notice_ = copied ? L"已复制解释" : L"复制失败";
        SetTimer(hwnd_, kNoticeTimer, 1500, nullptr);
        refresh();
        break;
    }
    case CmdLoad:
        if (controller_) {
            phase_ = Phase::LoadingModel;
            error_.clear();
            notice_.clear();
            controller_->requestLoad();
            refresh();
        }
        break;
    case CmdStop:
        if (controller_) controller_->cancel();
        notice_.clear();
        phase_ = Phase::Cancelled;
        totalMs_ = -1;
        refresh();
        break;
    case CmdRetry:
        if (haveSnapshot_ && controller_) {
            body_.clear(); error_.clear(); notice_.clear(); totalMs_ = -1; firstMs_ = -1; tokens_ = -1;
            phase_ = Phase::Querying; scrollY_ = 0;
            controller_->beginSnapshot(snapshot_);
            refresh();
        }
        break;
    case CmdPin: pinned_ = !pinned_; refresh(); break;
    case CmdClose: hide(); break;
    case CmdManual:
        if (haveSnapshot_ && snapshot_.level != Level::None)
            openManual(snapshot_.selected, std::wstring(sentenceView(snapshot_)), L"");
        else openManual(L"", L"", L"");
        break;
    case CmdRun: runManual(); break;
    case CmdManualClose: hide(); break;
    default: break;
    }
}

void Popup::refreshDictionary() {
    lookup_ = {};
    dictLine_.clear();
    if (lexicon_ && haveSnapshot_) {
        lookup_ = lexicon_->lookup(snapshot_.selected);
        if (lookup_.found) dictLine_ = dictionary::formatBrief(lookup_);
    }
}

void Popup::saveVocabulary() {
    if (!store_ || !haveSnapshot_ || body_.empty()) return;
    storage::VocabEntry entry;
    entry.mode = modeKey(snapshot_.mode);
    try { entry.selected = utf8(snapshot_.selected); } catch (...) { return; }
    try { entry.answer = utf8(body_); } catch (...) { return; }
    entry.ipa = joinList(lookup_.ipa, " / ");
    entry.partOfSpeech = joinList([&] {
        std::vector<std::string> parts;
        for (const auto& sense : lookup_.senses)
            if (!sense.partOfSpeech.empty()) parts.push_back(sense.partOfSpeech);
        return parts;
    }(), " / ");
    entry.definition = joinList([&] {
        std::vector<std::string> defs;
        for (const auto& sense : lookup_.senses) {
            const std::string& value = !sense.chinese.empty() ? sense.chinese : sense.definition;
            if (!value.empty()) defs.push_back(value);
        }
        return defs;
    }(), "；");
    if (snapshot_.level != Level::None) {
        try { entry.sentence = utf8(sentenceView(snapshot_)); } catch (...) {}
    }
    const bool saved = store_->addVocabulary(std::move(entry));
    notice_ = saved ? L"已收藏到生词本" : L"收藏失败";
    SetTimer(hwnd_, kNoticeTimer, 1500, nullptr);
    if (saved && learning_) learning_->refresh();
    refresh();
}

void Popup::openLearning() {
    if (!store_) return;
    if (!learning_) learning_ = new LearningWindow(instance_, hwnd_, store_, lexicon_.get());
    learning_->show();
}

void Popup::switchMode(Mode mode) {
    if (!haveSnapshot_ || !controller_) return;
    Snapshot next = snapshot_;
    const bool located = snapshot_.level == Level::Sentence || snapshot_.level == Level::Full;
    const std::wstring sentence(sentenceView(snapshot_));
    if (mode == Mode::Sentence && located && snapshot_.selected != sentence) {
        // "Analyse the whole sentence": the target becomes the captured sentence itself.
        next.selected = sentence;
        if (snapshot_.level == Level::Full) {
            next.span = snapshot_.sentence;   // keep the neighbor sentences as context
        } else {
            next.context = sentence;
            next.span = {0, sentence.size()};
            next.sentence = {0, sentence.size()};
        }
        next.mode = Mode::Sentence;
    } else {
        next.mode = mode;
    }
    body_.clear(); error_.clear(); notice_.clear(); totalMs_ = -1; firstMs_ = -1; tokens_ = -1;
    phase_ = Phase::Querying; scrollY_ = 0;
    controller_->beginSnapshot(next);
    refresh();
}

void Popup::runManual() {
    std::wstring selected(GetWindowTextLengthW(editTarget_), L'\0');
    if (!selected.empty()) GetWindowTextW(editTarget_, selected.data(), int(selected.size()) + 1);
    std::wstring context(GetWindowTextLengthW(editContext_), L'\0');
    if (!context.empty()) GetWindowTextW(editContext_, context.data(), int(context.size()) + 1);
    DWORD a = 0, b = 0;
    SendMessageW(editContext_, EM_GETSEL, WPARAM(&a), LPARAM(&b));
    std::optional<Span> marked;
    if (b > a && b <= context.size()) marked = Span{a, b};
    Selection result = manual(selected, context, marked);
    if (!result) {
        manualHint_ = std::wstring(describe(result.issue));
        manualError_ = true;
        refresh();
        return;
    }
    if (!controller_) return;
    manualError_ = false;
    controller_->beginSnapshot(result.snapshot);
}

void Popup::onClick(POINT pt) {
    HDC dc = GetDC(hwnd_);
    computeLayout(dc);
    ReleaseDC(hwnd_, dc);
    const int cmd = hitAt(pt);
    if (cmd != CmdNone) { execute(cmd); return; }
    if (screen_ == Screen::Toast) { hide(); return; }
    if (screen_ == Screen::Result) {
        if (hits_.size() > 0 && pt.y < hits_[0].r.top) {
            ReleaseCapture();
            SendMessageW(hwnd_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            return;
        }
        if (!GetForegroundWindow() || GetForegroundWindow() != hwnd_) {
            SetForegroundWindow(hwnd_);
            SetFocus(hwnd_);
        }
    }
}

void Popup::scrollBy(int delta) {
    scrollY_ += delta;
    refresh();
}

void Popup::showToast(const std::wstring& message) {
    ShowWindow(editTarget_, SW_HIDE);
    ShowWindow(editContext_, SW_HIDE);
    toast_ = message;
    screen_ = Screen::Toast;
    HDC dc = GetDC(hwnd_);
    const Layout L = computeLayout(dc);
    ReleaseDC(hwnd_, dc);
    placeNearCursor(L.width, L.height);
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetTimer(hwnd_, kToastTimer, 1500, nullptr);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Popup::openManual(const std::wstring& selected, const std::wstring& context, const std::wstring& hint) {
    const bool wasVisible = screen_ != Screen::Hidden;
    if (screen_ == Screen::Toast) KillTimer(hwnd_, kToastTimer);
    screen_ = Screen::Manual;
    manualError_ = false;
    manualHint_ = hint.empty() ? std::wstring(kManualHintDefault) : hint;
    SetWindowTextW(editTarget_, selected.c_str());
    SetWindowTextW(editContext_, context.c_str());
    HDC dc = GetDC(hwnd_);
    const Layout L = computeLayout(dc);
    ReleaseDC(hwnd_, dc);
    syncEditVisibility(L);
    if (!wasVisible) {
        placeNearCursor(L.width, L.height);
        ShowWindow(hwnd_, SW_SHOW);
    } else {
        resizeTo(L.width, L.height, false);
    }
    if (!owns(GetForegroundWindow())) anchorWindow_ = GetForegroundWindow();
    SetForegroundWindow(hwnd_);
    SetFocus(context.empty() ? editTarget_ : editContext_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Popup::hide() {
    if (screen_ == Screen::Hidden) return;
    KillTimer(hwnd_, kToastTimer);
    KillTimer(hwnd_, kNoticeTimer);
    notice_.clear();
    screen_ = Screen::Hidden;
    hoverCmd_ = CmdNone;
    scrollY_ = 0;
    ShowWindow(editTarget_, SW_HIDE);
    ShowWindow(editContext_, SW_HIDE);
    ShowWindow(hwnd_, SW_HIDE);
}

void Popup::onForegroundChanged(HWND foreground) {
    if (screen_ == Screen::Hidden || pinned_) return;
    if (owns(foreground)) return;
    if (foreground == anchorWindow_) return;
    const bool wasResult = screen_ == Screen::Result;
    const bool busy = phase_ == Phase::Querying || phase_ == Phase::LoadingModel;
    hide();
    if (wasResult && busy && controller_) controller_->cancel();
}
void Popup::onUpdate(const Update& u) {
    if (!controller_ || u.id != controller_->currentId()) return;
    switch (u.kind) {
    case UpdateKind::Capture:
        if (u.issue == Issue::UntrustedDocument || u.issue == Issue::Unsupported)
            openManual(u.snapshot.selected, u.snapshot.context, std::wstring(describe(u.issue)));
        else showToast(std::wstring(describe(u.issue)));
        return;
    case UpdateKind::Begin: {
        if (screen_ == Screen::Toast) KillTimer(hwnd_, kToastTimer);
        snapshot_ = u.snapshot;
        haveSnapshot_ = true;
        refreshDictionary();
        lastRecordedKey_.clear();
        body_.clear(); error_.clear(); notice_.clear();
        totalMs_ = -1; firstMs_ = -1; tokens_ = -1;
        scrollY_ = 0; contextOpen_ = false;
        phase_ = Phase::Querying;
        screen_ = Screen::Result;
        anchor_ = u.anchor; hasAnchor_ = u.hasAnchor;
        HDC dc = GetDC(hwnd_);
        const Layout L = computeLayout(dc);
        ReleaseDC(hwnd_, dc);
        syncEditVisibility(L);
        if (u.hasAnchor) {
            placeBeside(anchor_, L.width, L.height);
        } else {
            resizeTo(L.width, L.height, false);
            ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        if (!owns(GetForegroundWindow())) anchorWindow_ = GetForegroundWindow();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    case UpdateKind::Delta:
        if (phase_ == Phase::LoadingModel) phase_ = Phase::Querying;
        notice_.clear();
        body_ += u.text;
        refresh();
        return;
    case UpdateKind::Phase:
        if (u.phase == Phase::LoadingModel || u.phase == Phase::Querying) {
            phase_ = u.phase;
            refresh();
            return;
        }
        phase_ = u.phase;
        totalMs_ = u.totalMs; firstMs_ = u.firstMs; tokens_ = u.outputTokens;
        if (u.phase == Phase::Error || u.phase == Phase::NeedsLoad) error_ = u.message;
        if (u.phase == Phase::Done && u.cacheHit) notice_ = L"缓存命中";
        if (u.phase == Phase::Done && haveSnapshot_ && store_ && !body_.empty()) {
            try {
                storage::HistoryEntry entry;
                entry.mode = modeKey(snapshot_.mode);
                entry.selected = utf8(snapshot_.selected);
                entry.context = snapshot_.level == Level::None ? std::string() : utf8(snapshot_.context);
                entry.answer = utf8(body_);
                const std::string key = entry.mode + "\x1f" + entry.selected + "\x1f" +
                                        std::to_string(snapshot_.span.start) + "\x1f" + entry.answer;
                if (key != lastRecordedKey_ && store_->recordHistory(std::move(entry))) {
                    lastRecordedKey_ = key;
                    if (learning_) learning_->refresh();
                }
            } catch (...) {}
        }
        refresh();
        return;
    }
}

// ---------- window procedures ----------

LRESULT CALLBACK Popup::editProc(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR ref) {
    auto* self = reinterpret_cast<Popup*>(ref);
    if (msg == WM_KEYDOWN) {
        if (w == VK_ESCAPE) { self->hide(); return 0; }
        if (w == VK_RETURN && h == self->editTarget_) { self->execute(CmdRun); return 0; }
    }
    if (msg == WM_CHAR && w == 27) return 0;
    return DefSubclassProc(h, msg, w, l);
}

LRESULT CALLBACK Popup::proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    Popup* self{};
    if (msg == WM_NCCREATE) {
        self = reinterpret_cast<Popup*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<Popup*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (!self) return DefWindowProcW(hwnd, msg, w, l);
    return self->handle(msg, w, l);
}

LRESULT Popup::handle(UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd_, &ps);
        if (dc) { paint(dc); EndPaint(hwnd_, &ps); }
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_APP + 30:
        if (testHook_) execute(int(w));
        return 0;
    case WM_APP_UPDATE: {
        const auto* update = reinterpret_cast<Update*>(l);
        if (update) { onUpdate(*update); delete update; }
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        const int hit = hitAt(pt);
        if (hit != hoverCmd_) { hoverCmd_ = hit; InvalidateRect(hwnd_, nullptr, FALSE); }
        if (!trackingMouse_) {
            trackingMouse_ = true;
            TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&track);
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        trackingMouse_ = false;
        if (hoverCmd_) { hoverCmd_ = CmdNone; InvalidateRect(hwnd_, nullptr, FALSE); }
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(hwnd_, &pt);
            SetCursor(LoadCursorW(nullptr, hitAt(pt) ? IDC_HAND : IDC_ARROW));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN:
        onClick(POINT{GET_X_LPARAM(l), GET_Y_LPARAM(l)});
        return 0;
    case WM_MOUSEWHEEL: {
        if (screen_ == Screen::Result) {
            const int notches = GET_WHEEL_DELTA_WPARAM(w) / WHEEL_DELTA;
            scrollBy(-notches * sc(48));
            return 0;
        }
        return 0;
    }
    case WM_KEYDOWN:
        if (screen_ == Screen::Result) {
            switch (w) {
            case VK_ESCAPE: hide(); return 0;
            case VK_UP: scrollBy(-sc(36)); return 0;
            case VK_DOWN: scrollBy(sc(36)); return 0;
            case VK_PRIOR: scrollBy(-bodyVisibleH_ + sc(30)); return 0;
            case VK_NEXT: scrollBy(bodyVisibleH_ - sc(30)); return 0;
            case VK_HOME: scrollBy(-bodyContentH_); return 0;
            case VK_END: scrollBy(bodyContentH_); return 0;
            }
        }
        break;
    case WM_MOUSEACTIVATE: {
        if (screen_ == Screen::Manual) return MA_ACTIVATE;
        if (screen_ == Screen::Toast) return MA_NOACTIVATE;
        POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if (hitAt(pt)) return MA_NOACTIVATE;   // buttons work without stealing focus
        return MA_ACTIVATE;
    }
    case WM_ACTIVATE: {
        const bool active = LOWORD(w) != WA_INACTIVE;
        if (active) anchorWindow_ = nullptr;
        if (!active) {
            if (screen_ == Screen::Result && !pinned_) {
                hide();
                if (controller_) controller_->cancel();
            } else if (screen_ == Screen::Manual) {
                hide();
            }
        }
        return 0;
    }
    case WM_TIMER:
        if (w == kToastTimer) {
            KillTimer(hwnd_, kToastTimer);
            if (screen_ == Screen::Toast) hide();
            return 0;
        }
        if (w == kNoticeTimer) {
            KillTimer(hwnd_, kNoticeTimer);
            notice_.clear();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }
        break;
    case WM_DPICHANGED: {
        dpi_ = HIWORD(w);
        createFonts();
        SendMessageW(editTarget_, WM_SETFONT, WPARAM(fontBody_), TRUE);
        SendMessageW(editContext_, WM_SETFONT, WPARAM(fontBody_), TRUE);
        const RECT* suggested = reinterpret_cast<const RECT*>(l);
        SetWindowPos(hwnd_, HWND_TOPMOST, suggested->left, suggested->top,
                     suggested->right - suggested->left, suggested->bottom - suggested->top,
                     SWP_NOACTIVATE | SWP_NOZORDER);
        refresh();
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (l && std::wstring_view(reinterpret_cast<const wchar_t*>(l)) == L"ImmersiveColorSet") {
            theme_ = readTheme();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        break;
    case WM_CLOSE: hide(); return 0;
    default: break;
    }
    return DefWindowProcW(hwnd_, msg, w, l);
}
} // namespace reader::app
