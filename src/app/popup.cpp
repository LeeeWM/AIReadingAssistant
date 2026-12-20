#include "app/popup.h"
#include "app/config.h"
#include "app/log.h"
#include "capture/ocr.h"
#include <dwmapi.h>
#include "core/selection.h"
#include "query/prompt.h"
#include <commctrl.h>
#include <imm.h>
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
constexpr UINT_PTR kHintTimer = 3;
constexpr UINT_PTR kLeaveTimer = 4;
// 迷你查词: how long the window waits for the 划词带入 read before it takes the keyboard
// anyway. The read itself is a UIA call on the worker thread (tens of ms); a provider that
// takes longer simply leaves the input row empty, as if nothing had been selected.
constexpr UINT kMiniFocusDelayMs = 300;
constexpr UINT_PTR kMiniFocusTimer = 5;
constexpr UINT_PTR kRegionTimer = 6;
constexpr UINT kEditTargetId = 101;
constexpr UINT kEditContextId = 102;
constexpr UINT kHintDelayMs = 300;
// Grace period between the cursor leaving the result window and it closing: long enough to
// survive a quick pass across the window, short enough to feel like 欧路's floating lookup.
constexpr UINT kLeaveDelayMs = 400;
// Width of the resize bands of the result window, in logical px (see Popup::resizeEdgeFor).
constexpr int kResizeGrip = 6;
constexpr wchar_t kSavedLabel[] = L"已收藏 ✓";
// 迷你查词 empty input state: the one line of help and the rows of 最近查词 below it.
constexpr wchar_t kMiniPrompt[] = L"输入单词、短语或句子";
constexpr wchar_t kMiniContextLabel[] = L"原句 / 上下文";

int clampInt(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// The label set the answer is rendered with: 中文查外语 answers carry 英文 / 释义 / 例句 whatever
// the mode chips say, every English reading answer keeps the labels of its mode.
ResultLabels labelsFor(const Snapshot& snapshot) {
    return containsHan(snapshot.selected) ? chineseResultLabels() : resultLabels(snapshot.mode);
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
// Mode chips: the two reading modes are "细读" / "概念" and carry a one-line explanation.
const wchar_t* modeChipLabel(int index) {
    switch (index) {
    case 0: return L"单词";
    case 1: return L"短语";
    case 2: return L"句子";
    case 3: return L"细读";
    case 4: return L"概念";
    }
    return L"";
}
std::wstring_view modeChipHint(int cmd) {
    if (cmd == 4) return L"分析语气、反讽和言外之意";
    if (cmd == 5) return L"解释术语在本文中的含义";
    return {};
}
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
std::wstring trimBlanks(const std::wstring& text) {
    auto blank = [](wchar_t c) {
        return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == 0x3000;
    };
    size_t a = 0, b = text.size();
    while (a < b && blank(text[a])) ++a;
    while (b > a && blank(text[b - 1])) --b;
    return text.substr(a, b - a);
}
std::wstring wideOf(const std::string& text) {
    try { return fromUtf8(text); } catch (...) { return {}; }
}
// DrawText drops the character after a lone LF, so model output ("line1\nline2") is turned into
// a real CRLF pair before it is measured or drawn.
std::wstring withCrlf(const std::wstring& text) {
    if (text.find(L'\n') == std::wstring::npos) return text;
    std::wstring out;
    out.reserve(text.size() + 8);
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'\n' && (i == 0 || text[i - 1] != L'\r')) out += L'\r';
        out += text[i];
    }
    return out;
}
} // namespace

Popup::Theme Popup::readTheme() {
    DWORD light = 1, size = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    Theme t{};
    t.dark = light == 0;
    if (light) {
        t.bg = RGB(0xFA, 0xF9, 0xF4); t.ink = RGB(0x1F, 0x2A, 0x26);
        t.muted = RGB(0x63, 0x72, 0x6D); t.subtle = RGB(0x92, 0xA0, 0x9A);
        t.accent = RGB(0x0B, 0x6B, 0x54); t.line = RGB(0xCB, 0xD6, 0xD0);
        t.hover = RGB(0xE7, 0xEE, 0xE9); t.pressed = RGB(0xD4, 0xE1, 0xDA);
        t.error = RGB(0xB3, 0x26, 0x1E); t.warn = RGB(0x8A, 0x5A, 0x00);
        t.accentFill = RGB(0x0B, 0x6B, 0x54); t.accentHover = RGB(0x0D, 0x7D, 0x62);
        t.accentPressed = RGB(0x08, 0x55, 0x3F); t.onAccent = RGB(0xFF, 0xFF, 0xFF);
        t.menuBg = RGB(0xFF, 0xFF, 0xFF);
        t.dictPos = RGB(0x8A, 0x53, 0x2A);
    } else {
        t.bg = RGB(0x1B, 0x24, 0x22); t.ink = RGB(0xE8, 0xED, 0xE8);
        t.muted = RGB(0x9F, 0xB1, 0xAC); t.subtle = RGB(0x6C, 0x7C, 0x77);
        t.accent = RGB(0x7F, 0xD9, 0xBD); t.line = RGB(0x3A, 0x4B, 0x46);
        t.hover = RGB(0x26, 0x33, 0x2F); t.pressed = RGB(0x31, 0x42, 0x3C);
        t.error = RGB(0xF2, 0xB8, 0xB5); t.warn = RGB(0xE8, 0xC0, 0x6A);
        t.accentFill = RGB(0x7F, 0xD9, 0xBD); t.accentHover = RGB(0x93, 0xE3, 0xCA);
        t.accentPressed = RGB(0x69, 0xC3, 0xA6); t.onAccent = RGB(0x0F, 0x16, 0x14);
        t.menuBg = RGB(0x21, 0x2D, 0x2A);
        t.dictPos = RGB(0xD9, 0xA8, 0x6A);
    }
    return t;
}

// The two manual-query fields are native EDIT children whose background comes from
// WM_CTLCOLOREDIT; the frame is drawn by the popup itself (the children carry no border).
Popup::ManualPalette Popup::manualPalette(bool dark) {
    if (dark) {
        return {RGB(0x0F, 0x16, 0x14), RGB(0xE6, 0xEF, 0xEC),
                RGB(0x2C, 0x3A, 0x37), RGB(0x7F, 0xD9, 0xBD)};
    }
    return {RGB(0xFF, 0xFF, 0xFF), RGB(0x14, 0x20, 0x1D),
            RGB(0xCF, 0xDC, 0xD8), RGB(0x2F, 0x8F, 0x78)};
}

bool Popup::manualSubmitKey(UINT vk, bool ctrlDown, bool oneLineField) {
    if (vk != VK_RETURN) return false;
    return ctrlDown || oneLineField;
}

// 迷你查词 submits on the very same keys, except that an open input-method composition keeps
// Enter: 组词 → Enter picks the candidate, a second Enter (composition finished) submits.
bool Popup::miniSubmitKey(UINT vk, bool ctrlDown, bool oneLineField, bool composing) {
    if (composing || vk == VK_PROCESSKEY) return false;
    return manualSubmitKey(vk, ctrlDown, oneLineField);
}

// "Close the window once the cursor leaves it" as a pure transition table (see popup.h).
// The one rule that matters: the window appears next to the selection while the cursor is
// still on the selected text, so being outside is not a leave until the cursor has been inside
// at least once. Everything else is a suppression: 固定, a resize drag, the manual form.
Popup::LeaveResult Popup::leaveEvent(LeaveState* state, LeaveEvent event, bool pinned,
                                     bool resultScreen) {
    if (!state) return LeaveIdle;
    switch (event) {
    case LeaveShown:               // a fresh window: the cursor has not been inside yet
        state->entered = false;
        state->armed = false;
        state->dragging = false;
        return LeaveIdle;
    case LeaveEnter:
        state->entered = true;
        if (!state->armed) return LeaveIdle;
        state->armed = false;
        return LeaveCancelHide;
    case LeaveLeave:
        if (!resultScreen || pinned || state->dragging || !state->entered || state->armed)
            return LeaveIdle;
        state->armed = true;
        return LeaveArmHide;
    case LeaveGrace:
        if (!state->armed) return LeaveIdle;
        state->armed = false;
        if (!resultScreen || pinned || state->dragging) return LeaveIdle;
        return LeaveHide;
    case LeaveDragBegin:
        state->dragging = true;
        state->armed = false;
        return LeaveCancelHide;
    case LeaveDragEnd:
        state->dragging = false;
        return LeaveIdle;
    }
    return LeaveIdle;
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
    // 欧路词典 index (词源 + 综合). No index file = the 词典 area is simply not shown; an index
    // written by an older import tool (schema 1, plain text bodies) is refused the same way and
    // the reason goes to the log, so a rebuild is one line away.
    {
        std::string error;
        if (!dictView_.open(dictionary::EudicIndex::defaultPath(), &error) && !error.empty()) {
            std::wstring message = L"eudic index not used: ";
            try { message += fromUtf8(error); } catch (...) {}
            logEvent(message);
        }
    }
    std::wstring accentKeyValue;
    loadReadAloud(&readAloud_, &voice_, &accentKeyValue);
    if (!accentKeyValue.empty()) speech::parseAccent(accentKeyValue, &accent_);
    speech_ = speech::bestBackend();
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
    destroyFonts();
    if (fieldBrush_) { DeleteObject(fieldBrush_); fieldBrush_ = nullptr; }
    if (editTarget_) DestroyWindow(editTarget_);
    if (editContext_) DestroyWindow(editContext_);
    if (hwnd_) DestroyWindow(hwnd_);
}

int Popup::dpi() const { return dpi_; }
int Popup::sc(int v) const { return MulDiv(v, dpi_, 96); }

HFONT Popup::makeFont(int px, int weight, bool italic) const {
    return CreateFontW(-sc(px), 0, 0, 0, weight, italic ? TRUE : FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
}
void Popup::createFonts() {
    destroyFonts();
    fontHeading_ = makeFont(18, 600);
    fontIcon_ = CreateFontW(-sc(15), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH, L"Segoe MDL2 Assets");
    fontBody_ = makeFont(15, 400);
    fontFocus_ = makeFont(17, 400);   // 本句义 / 译文: body colour, one size up
    fontSmall_ = makeFont(12, 400);
    fontChip_ = makeFont(14, 400);
    // Shared dictionary typography and measurements also drive the home search view.
    dictView_.setDpi(int(dpi_));
}
void Popup::destroyFonts() {
    for (HFONT* f : {&fontIcon_, &fontHeading_, &fontBody_, &fontFocus_, &fontSmall_, &fontChip_}) {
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
    // WS_CLIPCHILDREN: the popup paints its whole client with a bitmap blit, and without this
    // style that blit also paints over the two EDIT children of the mini window (their text
    // vanished while the caret still blinked on top).
    hwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, kClass, L"阅读助手",
                            WS_POPUP | WS_CLIPCHILDREN, 0, 0, 40, 20, nullptr, nullptr,
                            instance_, this);
    if (!hwnd_) return false;
    dpi_ = GetDpiForWindow(hwnd_);
    if (!dpi_) dpi_ = 96;
    createFonts();
    // Remember the size the user dragged the window to last time (popupWidth / popupHeight
    // in config.json). A config without those keys keeps the 420x336 default. 迷你查词 has its
    // own pair (miniWidth / miniHeight): it waits in the parked pair until it is opened.
    {
        int width = 0, height = 0;
        loadPopupSize(&width, &height);
        applySize(width, height);
        loadMiniSize(&otherSizeW_, &otherSizeH_);
    }
    // Borderless EDIT children: the frame is drawn by the popup (drawField) and the
    // background comes from WM_CTLCOLOREDIT, so the fields match the dark/light theme
    // instead of the square white system field.
    editTarget_ = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL,
                                  0, 0, 10, 10, hwnd_, reinterpret_cast<HMENU>(INT_PTR(kEditTargetId)),
                                  instance_, nullptr);
    editContext_ = CreateWindowExW(0, L"EDIT", L"",
                                   WS_CHILD | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN,
                                   0, 0, 10, 10, hwnd_, reinterpret_cast<HMENU>(INT_PTR(kEditContextId)),
                                  instance_, nullptr);
    if (!editTarget_ || !editContext_) return false;
    SendMessageW(editTarget_, WM_SETFONT, WPARAM(fontBody_), TRUE);
    SendMessageW(editContext_, WM_SETFONT, WPARAM(fontBody_), TRUE);
    // The fields have no border of their own, so the text needs its own inset.
    for (HWND edit : {editTarget_, editContext_})
        SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                     MAKELPARAM(sc(8), sc(8)));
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
    const std::wstring fixed = withCrlf(text);
    const HGDIOBJ old = SelectObject(dc, font);
    RECT r{0, 0, width, 0};
    DrawTextW(dc, fixed.c_str(), int(fixed.size()), &r,
              DT_CALCRECT | DT_NOPREFIX | (wrap ? DT_WORDBREAK : DT_SINGLELINE));
    SelectObject(dc, old);
    return r.bottom;
}
int Popup::textWidth(HDC dc, HFONT font, const std::wstring& text) const {
    if (text.empty()) return 0;
    const std::wstring fixed = withCrlf(text);
    const HGDIOBJ old = SelectObject(dc, font);
    RECT r{0, 0, 0, 0};
    DrawTextW(dc, fixed.c_str(), int(fixed.size()), &r, DT_CALCRECT | DT_NOPREFIX | DT_SINGLELINE);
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

bool Popup::hasContextExtra() const {
    return haveSnapshot_ &&
           (snapshot_.level == Level::Sentence || snapshot_.level == Level::Full) &&
           snapshot_.context.size() > snapshot_.selected.size();
}

std::wstring Popup::contextPreview() const {
    const Snapshot& s = snapshot_;
    if (editingTitle_ && keepContext_ && s.aligned()) {
        const auto sentence = sentenceView(s);
        const size_t offset = s.level == Level::Full ? s.sentence.start : 0;
        if (s.span.start >= offset && s.span.end <= offset + sentence.size()) {
            const size_t left = s.span.start - offset, right = s.span.end - offset;
            const Text draft = inputText();
            const View term = trim(draft);
            const Text preview = term.empty() ? s.selected : Text(term.substr(0, 48));
            return Text(sentence.substr(left > 32 ? left - 32 : 0, std::min<size_t>(32, left))) +
                   L"【" + preview + L"】" + Text(sentence.substr(right, 45));
        }
    }
    if (s.span.end > s.context.size() || s.span.start > s.span.end) return s.context;
    return s.context.substr(0, s.span.start) + L"【" +
           s.context.substr(s.span.start, s.span.end - s.span.start) + L"】" + s.context.substr(s.span.end);
}

// Splits body_ into the fixed "标签：内容" rows the word / sentence templates ask for. A line
// that starts with one of the mode's labels becomes a labelled row (本句义 / 译文 in body
// colour, one size up); any other line is kept as it is, in grey, so nothing is dropped. An
// answer with no recognised label at all stays one verbatim paragraph.
void Popup::parseRows() {
    rows_.clear();
    if (body_.empty()) return;
    const ResultLabels known = labelsFor(snapshot_);
    if (known.labels.empty()) {
        rows_.push_back({RowPlain, {}, body_});
        return;
    }
    std::vector<Row> parsed;
    bool labelled = false;
    for (size_t pos = 0; pos <= body_.size();) {
        const size_t eol = body_.find(L'\n', pos);
        std::wstring line = body_.substr(pos, eol == std::wstring::npos ? std::wstring::npos : eol - pos);
        pos = eol == std::wstring::npos ? body_.size() + 1 : eol + 1;
        const std::wstring trimmed = trimBlanks(line);
        if (trimmed.empty()) continue;              // blank lines separate, they are not content
        Row row{RowMuted, {}, trimmed};
        // The label ends at the first colon and is only a couple of characters long.
        for (size_t sep = 1; sep <= 4 && sep < trimmed.size(); ++sep) {
            if (trimmed[sep] != L'：' && trimmed[sep] != L':') continue;
            const std::wstring head = trimmed.substr(0, sep);
            for (const auto& label : known.labels) {
                if (label != head) continue;
                row.label = head + L"：";
                row.text = trimBlanks(trimmed.substr(sep + 1));
                row.style = head == known.focus ? RowFocus : RowMuted;
                labelled = true;
                break;
            }
            break;
        }
        parsed.push_back(std::move(row));
    }
    if (!labelled || parsed.empty()) {
        rows_.push_back({RowPlain, {}, body_});
        return;
    }
    if (phase_ == Phase::Done && snapshot_.mode == Mode::Word) {
        for (size_t i = 0; i < parsed.size(); ++i) {
            if (parsed[i].label == L"用法：" && parsed[i].text.empty() &&
                (i + 1 == parsed.size() || !parsed[i + 1].label.empty())) {
                parsed.erase(parsed.begin() + i);
                break;
            }
        }
    }
    rows_ = std::move(parsed);
}

// Phase message shown in the body viewport (empty when the streamed answer speaks for itself).
std::wstring Popup::statusText() const {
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

// Weakest-gray meta line under the body: timing and cache hint, right aligned.
std::wstring Popup::metaText() const {
    std::wstring text;
    if (totalMs_ >= 0) {
        wchar_t timing[32];
        std::swprintf(timing, 32, L"%.2f s", double(totalMs_) / 1000.0);
        text = timing;
    }
    if (cacheHit_) {
        if (!text.empty()) text += L" · ";
        text += L"缓存命中";
    }
    return text;
}

// Four footer slots, always present and always in this order: pin, "…", copy, primary.
std::vector<Popup::Slot> Popup::footerSlots() const {
    const bool busy = phase_ == Phase::Querying || phase_ == Phase::LoadingModel;
    std::vector<Slot> slots;
    slots.push_back({CmdPin, pinned_ ? L"已固定" : L"固定", true});
    slots.push_back({CmdMore, L"⋯", true});
    Slot primary{CmdSave, L"收藏", false};
    if (busy) primary = {CmdStop, L"停止", true};
    else if (phase_ == Phase::NeedsLoad) primary = {CmdLoad, L"加载模型", true};
    else if (phase_ == Phase::Error || phase_ == Phase::Cancelled || phase_ == Phase::Truncated)
        primary = {CmdRetry, L"重试", haveSnapshot_ && controller_ != nullptr};
    else if (saved_) primary = {CmdSave, kSavedLabel, false};
    else if (phase_ == Phase::Done)
        primary = {CmdSave, L"收藏", haveSnapshot_ && store_ != nullptr && !body_.empty() &&
                   !vocabularyTarget(snapshot_, reverseTerm_).empty()};
    slots.push_back({CmdCopy, L"复制", !body_.empty() && !busy});
    slots.push_back(primary);
    return slots;
}

// ---------- layout ----------

// Head of the 迷你查词 window, the same in the input state and under a result: the title row
// (迷你查词 + 设置 / 粘贴 / 收藏 / 固定 / 关闭), the input row (single-line EDIT + magnifier),
// the collapsible 原句 / 上下文 box and the notice line. Returns the y where the content below
// starts. Everything is measured here so the input row never moves while answers come and go.
int Popup::layoutMiniHead(HDC dc, Layout* L, int top) {
    const int PAD = sc(14);
    const int content = L->width - 2 * PAD;
    int y = top;

    // 1. Title row: 迷你查词 on the left, five drawn tool buttons against the right padding.
    const int rowH = sc(34);
    const int iconSize = sc(30);
    const int iconTop = y + (rowH - iconSize) / 2;
    L->miniRow = {0, y, L->width, y + rowH};
    L->titleRow = L->miniRow;                 // the row the window drags by
    miniDragRow_ = L->titleRow;
    int x = L->width - PAD - iconSize;
    const struct { int cmd; const wchar_t* label; } tools[] = {
        {CmdMiniClose, L"关闭"}, {CmdMiniPin, L"固定"}, {CmdMiniSave, L"收藏"},
        {CmdMiniPaste, L"粘贴"}, {CmdMiniSettings, L"设置"}};
    for (const auto& tool : tools) {
        const RECT r{x, iconTop, x + iconSize, iconTop + iconSize};
        L->hits.push_back({r, tool.cmd, tool.label, miniToolEnabled(tool.cmd)});
        x -= iconSize + sc(2);
    }
    y += rowH + sc(6);

    // 2. Input row: the single-line field and the magnifier that submits it.
    const int inputH = sc(42);
    const int searchW = sc(42);
    L->editTarget = {PAD, y, L->width - PAD - searchW - sc(6), y + inputH};
    L->miniSearch = {L->width - PAD - searchW, y, L->width - PAD, y + inputH};
    L->hits.push_back({L->miniSearch, CmdRun, L"搜索", true, true});
    y += inputH + sc(8);

    // 3. 原句 / 上下文: collapsed to one small button. It expands on its own when a sentence
    //    came in with the lookup (划词带入 / a capture issue) and on every click of the button.
    const int toggleH = sc(28);
    const std::wstring toggleLabel(kMiniContextLabel);
    const int toggleW = textWidth(dc, fontSmall_, toggleLabel) + sc(30);
    L->hits.push_back({{PAD, y, PAD + toggleW, y + toggleH}, CmdContextToggle, toggleLabel, true});
    L->editContext = {0, 0, 0, 0};
    const bool busy = screen_ == Screen::Result &&
                      (phase_ == Phase::Querying || phase_ == Phase::LoadingModel);
    L->hits.push_back({{L->width - PAD - sc(94), y, L->width - PAD, y + toggleH},
                       CmdRegion, L"框选识别", !busy});
    y += toggleH;
    if (miniContextOpen_) {
        y += sc(6);
        L->editContext = {PAD, y, L->width - PAD, y + sc(74)};
        y += sc(74);
    }
    y += sc(8);

    // 4. Notice line: a real capture issue or a validation error, nothing else.
    L->manualHint.clear();
    L->miniHint = {0, 0, 0, 0};
    if (!manualHint_.empty()) {
        L->manualHint = manualHint_;
        const int hintH = textHeight(dc, fontSmall_, manualHint_, content, true);
        L->miniHint = {PAD, y, L->width - PAD, y + hintH};
        y += hintH + sc(8);
    }
    return y;
}

// The star (收藏当前词) is the only tool that needs a result: with nothing on screen it stays
// greyed, exactly like the footer's 收藏 slot.
bool Popup::miniToolEnabled(int cmd) const {
    if (cmd != CmdMiniSave) return true;
    return screen_ == Screen::Result && phase_ == Phase::Done && haveSnapshot_ && store_ &&
           !body_.empty() && !vocabularyTarget(snapshot_, reverseTerm_).empty();
}

Popup::Layout Popup::computeLayout(HDC dc) {
    Layout L;
    const int PAD = sc(14);
    hits_.clear();
    if (screen_ == Screen::Toast) {
        const int tw = textWidth(dc, fontBody_, toast_);
        L.width = clampInt(tw + 2 * PAD, sc(120), sc(380));
        L.height = 2 * PAD + lineHeight(dc, fontBody_);
        return L;
    }
    // The idle window is only as tall as its contents. sizeH_ remains the user's
    // result height, so toggling context or reopening cannot shrink future answers.
    if (screen_ == Screen::Mini) {
        L.width = sizeW_ > 0 ? sc(sizeW_) : sc(kMiniWidthDefault);
        int y = layoutMiniHead(dc, &L, PAD);
        if (!recent_.empty()) {
            y += sc(8);
            L.prompt = L"最近查词";
            L.miniPrompt = {PAD, y, L.width - PAD, y + lineHeight(dc, fontSmall_)};
            y = L.miniPrompt.bottom + sc(6);
        }
        // 最近查词 of this run: one clickable row each, the newest first.
        for (size_t i = 0; i < recent_.size() && i < size_t(kMiniRecents); ++i) {
            const RECT r{PAD, y, L.width - PAD, y + sc(30)};
            L.hits.push_back({r, CmdRecent0 + int(i), recent_[i], true});
            y += sc(30) + sc(2);
        }
        hits_ = L.hits;
        L.height = y + (recent_.empty() ? sc(4) : PAD);
        return L;
    }

    // Result: the window is as wide and as tall as the user dragged it (420x336 logical px
    // by default). Every row except the body viewport has a constant height, so the viewport
    // takes whatever is left over: the title row and the mode row stay at the top and the
    // footer stays on the bottom edge at any size. In 迷你查词 the input row is added above all
    // of that, so the result area is the very same layout shifted down by the head.
    const int totalH = sizeH_ > 0 ? sc(sizeH_) : sc(miniMode_ ? kMiniHeightDefault : kPopupHeightDefault);
    L.width = sizeW_ > 0 ? sc(sizeW_) : sc(miniMode_ ? kMiniWidthDefault : kPopupWidthDefault);
    const int content = L.width - 2 * PAD;
    const int btnH = sc(32);
    int y = PAD;
    if (miniMode_) y = layoutMiniHead(dc, &L, y);

    // 1. Title row: the selection on the left and the close button on the right. The IPA and
    //    the two speakers moved to the pronunciation row below (1b), so a long headword gets
    //    the full width and the 英/美 readings always keep room at any window width. 迷你查词
    //    already has ✕ in its own title row, so it never grows a second one.
    const int titleRowH = sc(34);
    L.titleRow = {0, y, L.width, y + titleRowH};
    titleRow_ = L.titleRow;
    const int closeSize = sc(32);
    const int closeTop = y + (titleRowH - closeSize) / 2;
    L.close = {L.width - PAD - closeSize, closeTop, L.width - PAD, closeTop + closeSize};
    if (!miniMode_) L.hits.push_back({L.close, editingTitle_ ? CmdCancelEdit : CmdClose, L"", true});
    L.title = {PAD, y, int(std::max<LONG>(PAD, L.close.left - sc(8))), y + titleRowH};
    if (editingTitle_) {
        L.miniSearch = {L.title.right - sc(36), y, L.title.right, y + titleRowH};
        L.hits.push_back({L.miniSearch, CmdRun, L"搜索", true, true});
        int end = L.miniSearch.left;
        if (hasContextExtra()) {
            RECT toggle{end - sc(64), y + sc(4), end, y + titleRowH - sc(4)};
            L.hits.push_back({toggle, CmdKeepContext, keepContext_ ? L"保留原句" : L"单独查", true});
            end = toggle.left;
        }
        L.editTarget = {PAD, y, end - sc(6), y + titleRowH};
    } else {
        // The unused part of the title bar remains a drag handle.
        const int badge = sc(ocrSource_ ? 76 : 28);
        const HFONT font = snapshot_.mode == Mode::Sentence ? fontBody_ : fontHeading_;
        const int end = std::min<int>(L.title.right, PAD + textWidth(dc, font, snapshot_.selected) + badge);
        L.hits.push_back({{PAD, y, end, y + titleRowH}, CmdEditTitle, L"编辑查词", true});
    }
    y += titleRowH + sc(6);

    // 1b. Pronunciation row (单词 / 短语 modes only): two accent chips 英 /…/ 🔈  美 /…/ 🔈.
    //     Each chip is one hit rect: clicking anywhere on it reads the word in that accent.
    //     The IPA is ellipsized to its share of the row; 英/美 and the speakers never are.
    if (canSpeak()) {
        const int phonH = sc(30);
        L.phonRow = {PAD, y, L.width - PAD, y + phonH};
        const int gap = sc(14);
        const int half = std::max(sc(60), (L.width - 2 * PAD - gap) / 2);
        const std::wstring* ipas[2] = {&ipaUk_, &ipaUs_};
        const wchar_t* labels[2] = {L"英", L"美"};
        int px = PAD;
        for (int i = 0; i < 2; ++i) {
            const bool hasIpa = !ipas[i]->empty();
            const int labelW = textWidth(dc, fontChip_, labels[i]);
            const int speakerW = sc(22);
            const int room = std::max(0, half - labelW - sc(6) - speakerW - sc(8) - (hasIpa ? sc(8) : 0));
            const int ipaW = hasIpa ? std::min(textWidth(dc, fontSmall_, *ipas[i]), room) : 0;
            const int chipW = labelW + sc(6) + (hasIpa ? ipaW + sc(8) : 0) + speakerW + sc(8);
            L.accent[i] = {px, y, px + chipW, y + phonH};
            int cx = px + sc(4);
            L.accentLabel[i] = {cx, y, cx + labelW, y + phonH};
            cx += labelW + sc(6);
            if (ipaW > 0) {
                L.accentIpa[i] = {cx, y, cx + ipaW, y + phonH};
                cx += ipaW + sc(8);
            } else {
                L.accentIpa[i] = {cx, y, cx, y};
            }
            L.accentSpeak[i] = {cx, y + (phonH - sc(20)) / 2, cx + speakerW,
                                y + (phonH - sc(20)) / 2 + sc(20)};
            L.hits.push_back({L.accent[i], CmdSpeakUk + i, i == 0 ? L"英式发音" : L"美式发音", true});
            px += chipW + gap;
        }
        y += phonH + sc(2);
    }

    // 2. Mode row: 单词 短语 句子 │ 细读 概念, the two groups split by a 1px rule.
    const int chipRowH = sc(32);
    const int pillH = sc(26);
    const int pillTop = y + (chipRowH - pillH) / 2;
    L.chipRow = {PAD, y, L.width - PAD, y + chipRowH};
    int x = PAD;
    for (int i = 0; i < 5; ++i) {
        if (i == 3) {
            L.divider = {x + sc(3), y + sc(8), x + sc(4), y + chipRowH - sc(8)};
            x += sc(8);
        }
        const std::wstring label = modeChipLabel(i);
        const int w = textWidth(dc, fontChip_, label) + sc(24);
        L.chips[i] = {x, pillTop, x + w, pillTop + pillH};
        L.hits.push_back({{x, y, x + w, y + chipRowH}, CmdWord + i, label, true});
        x += w + sc(2);
    }
    y += chipRowH + sc(8);

    // 3. Body viewport: the window height minus everything that never changes (title row,
    //    mode row, meta line, footer, padding). Streaming text, an open context preview and
    //    an empty answer (error / loading) all live inside it, so nothing else ever moves.
    const int metaH = lineHeight(dc, fontSmall_);
    const int belowBody = sc(6) + metaH + sc(8) + sc(1) + sc(8) + btnH + PAD;
    const int viewportH = std::max(sc(40), totalH - y - belowBody);
    L.body = {PAD, y, L.width - PAD, y + viewportH};
    int cy = 0;
    if ((editingTitle_ ? keepContext_ : contextOpen_) && hasContextExtra()) {
        const std::wstring preview = contextPreview();
        const int h = std::min(textHeight(dc, fontBody_, preview, content, true), sc(84));
        L.blocks.push_back({{0, cy, content, cy + h}, BlockContext});
        cy += h + sc(8);
        L.blocks.push_back({{0, cy, content, cy + sc(1)}, BlockRule});
        cy += sc(1) + sc(8);
    }
    if (!dictLine_.empty()) {
        const int h = textHeight(dc, fontSmall_, dictLine_, content, true);
        L.blocks.push_back({{0, cy, content, cy + h}, BlockDict});
        cy += h + sc(8);
    }
    const std::wstring status = statusText();
    parseRows();
    if (!body_.empty()) {
        // One row per "标签：内容" line, 6px apart. The label column is as wide as the widest
        // label of the mode, so every value starts at the same x and streaming never shifts it.
        labelIndent_ = 0;
        if (!rows_.empty() && rows_.front().style != RowPlain) {
            for (const auto& label : labelsFor(snapshot_).labels)
                labelIndent_ = std::max(labelIndent_, textWidth(dc, fontBody_, label + L"："));
            labelIndent_ = std::min(labelIndent_ + sc(2), content / 2);
        }
        for (size_t i = 0; i < rows_.size(); ++i) {
            const Row& row = rows_[i];
            const bool plain = row.style == RowPlain;
            const bool focus = row.style == RowFocus;
            const HFONT font = focus ? fontFocus_ : fontBody_;
            const int indent = plain ? 0 : labelIndent_;
            const int h = std::max(textHeight(dc, font, row.text, content - indent, true),
                                   plain ? 0 : lineHeight(dc, fontBody_));
            Block block{{0, cy, content, cy + h}, BlockBody};
            block.style = row.style;
            block.text = row.text;
            block.textR = {indent, cy, content, cy + h};
            if (!row.label.empty()) {
                block.label = row.label;
                // Centre the smaller label against the first line of its value.
                const int labelH = lineHeight(dc, fontBody_);
                const int top = cy + std::max(0, (lineHeight(dc, font) - labelH) / 2);
                block.labelR = {0, top, indent, top + labelH};
            }
            L.blocks.push_back(std::move(block));
            cy += h + (i + 1 < rows_.size() ? sc(6) : 0);
        }
        // 词典 area: the second place of the answer, right below the AI explanation. 词源
        // (优词英语词源词典) first, then the comprehensive book (英汉大词典（第2版）).
        appendDictBlocks(dc, content, &cy, &L);
        if (!status.empty()) {
            cy += sc(6);
            const int sh = textHeight(dc, fontSmall_, status, content, true);
            L.blocks.push_back({{0, cy, content, cy + sh}, BlockTail});
            cy += sh;
        }
    } else if (!status.empty()) {
        const int h = textHeight(dc, fontBody_, status, content, true);
        L.blocks.push_back({{0, cy, content, cy + h}, BlockTail});
        cy += h;
        // Local entries are usable while the model warms up or is unavailable.
        appendDictBlocks(dc, content, &cy, &L);
    }
    bodyContentH_ = cy;
    bodyVisibleH_ = viewportH;
    scrollY_ = clampInt(scrollY_, 0, std::max(0, bodyContentH_ - bodyVisibleH_));
    y += viewportH + sc(6);

    // 4. Meta line: notice on the left, timing / cache hint on the right.
    L.meta = {PAD, y, L.width - PAD, y + metaH};
    y = L.meta.bottom + sc(8);

    // 5. Footer: one constant row, every slot is 32px tall in every mode and phase.
    L.footerDivider = {PAD, y, L.width - PAD, y + sc(1)};
    y += sc(1) + sc(8);
    L.footer = {PAD, y, L.width - PAD, y + btnH};
    const auto slots = footerSlots();
    // Slot widths come from the longest label a slot can ever show, so neither the position
    // nor the width of a button changes when its label changes (no reflow, no wrapping).
    const int pinW = textWidth(dc, fontChip_, L"已固定") + sc(24);
    const int moreW = sc(36);
    const int copyW = textWidth(dc, fontChip_, L"复制") + sc(24);
    const int primaryW = std::max(textWidth(dc, fontChip_, L"加载模型"),
                                  textWidth(dc, fontChip_, kSavedLabel)) + sc(28);
    if (slots.size() == 4) {
        const int left1 = PAD, left2 = PAD + pinW + sc(6);
        L.hits.push_back({{left1, y, left1 + pinW, y + btnH}, slots[0].cmd, slots[0].label, slots[0].enabled});
        L.hits.push_back({{left2, y, left2 + moreW, y + btnH}, slots[1].cmd, slots[1].label, slots[1].enabled});
        const int right1 = L.width - PAD, right2 = right1 - primaryW - sc(6);
        L.hits.push_back({{right2 - copyW, y, right2, y + btnH}, slots[2].cmd, slots[2].label, slots[2].enabled});
        L.hits.push_back({{right1 - primaryW, y, right1, y + btnH}, slots[3].cmd, slots[3].label, slots[3].enabled});
    }

    // 6. "…" menu floats above the footer: the window never resizes for it. A window the user
    //    dragged to another size gets one extra entry that puts the default size back.
    if (menuOpen_) {
        const int itemH = sc(32), padY = sc(6);
        std::vector<std::pair<int, const wchar_t*>> items = {
            {CmdContext, L"查看原句"}, {CmdManual, L"迷你查词"}, {CmdWebSearch, L"网页搜索"},
            {CmdWiki, L"百科"}, {CmdLearning, L"打开生词本"}};
        const bool customSize = (sizeW_ > 0 && sizeW_ != kPopupWidthDefault) ||
                                (sizeH_ > 0 && sizeH_ != kPopupHeightDefault);
        if (customSize) items.push_back({CmdResetSize, L"重置窗口大小"});
        int panelW = 0;
        for (const auto& item : items)
            panelW = std::max(panelW, textWidth(dc, fontChip_, item.second));
        panelW += sc(44);
        const int panelH = padY * 2 + itemH * int(items.size());
        const int bottom = L.footerDivider.top - sc(6);
        L.menu = {PAD, bottom - panelH, PAD + panelW, bottom};
        int iy = L.menu.top + padY;
        for (const auto& [cmd, label] : items) {
            const RECT r{L.menu.left + sc(4), iy, L.menu.right - sc(4), iy + itemH};
            // 查看原句 needs context beyond the selection, 网页搜索 / 百科 need a word to look
            // up: without one there is nothing to search the web for.
            const bool enabled = cmd == CmdContext      ? hasContextExtra()
                                 : cmd == CmdWebSearch || cmd == CmdWiki ? !webQuery().empty()
                                                                        : true;
            L.hits.push_back({r, cmd, label, enabled});
            iy += itemH;
        }
    }

    // 7. Chip explanation (hover): a small panel over the top of the body viewport.
    const std::wstring_view hint = menuOpen_ ? std::wstring_view{} : modeChipHint(hintCmd_);
    if (!hint.empty()) {
        const int top = L.chipRow.bottom + sc(2);
        L.hint = {PAD, top, L.width - PAD, top + lineHeight(dc, fontSmall_) + sc(12)};
    }

    L.height = y + btnH + PAD;
    hits_ = L.hits;
    return L;
}

// Blocks of the 词典 area, in content coordinates: a rule, the book name and then the entry
// as the book itself lays it out. The wrapping, the fonts and the palette come from the shared
// DictView (app/dict_view.h), which parses an entry once per lookup, wraps it once per
// (entry, content width) and is used by the hub window's 查词 page as well; painting here only
// places the blocks at the offsets measured there.
// Nothing is added when neither book knows the word, so the popup looks exactly like before.
void Popup::appendDictBlocks(HDC dc, int content, int* y, Layout* L) {
    dictArea_ = nullptr;
    const DictArea& area = dictView_.layout(dc, content);
    if (area.blocks.empty()) return;
    dictArea_ = &area;
    const int originY = *y;
    for (const auto& block : area.blocks) {
        const RECT r{0, originY + block.top, content, originY + block.bottom};
        switch (block.kind) {
        case DictBlockRule:
            L->blocks.push_back({r, BlockDictRule});
            break;
        case DictBlockTitle: {
            Block title{r, BlockDictTitle};
            title.text = block.text;
            L->blocks.push_back(std::move(title));
            break;
        }
        default: {
            Block line{r, BlockDictLine};
            line.index = block.line;
            L->blocks.push_back(std::move(line));
            break;
        }
        }
    }
    *y = originY + area.height;
}

void Popup::resizeTo(int width, int height, bool placeBesideAnchor) {
    if (placeBesideAnchor && hasAnchor_) { placeBeside(anchor_, width, height); return; }
    clampIntoWorkArea(width, height);
}

void Popup::prepareCapture() {
    // A previous answer must not become part of the next OCR crop.
    if (visible() && !miniMode_ && !pinned_) hide();
}

int Popup::avoidAnchorX(const RECT& anchor, const RECT& work, int x, int width, int margin, int gap) {
    if (anchor.right + gap + width <= work.right - margin) return anchor.right + gap;
    if (anchor.left - gap - width >= work.left + margin) return anchor.left - gap - width;
    return x;
}

void Popup::placeBeside(const RECT& anchor, int width, int height) {
    MONITORINFO mi{sizeof(MONITORINFO)};
    const HMONITOR monitor = MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST);
    GetMonitorInfoW(monitor, &mi);
    const RECT& work = mi.rcWork;
    fitToWorkArea(work, &width, &height);   // a size dragged on a bigger monitor still fits here
    const int margin = sc(8), gap = sc(12);
    int x = clampInt(anchor.left, work.left + margin, std::max(work.left + margin, work.right - width - margin));
    // A short loading panel can grow over the word when streaming finishes.
    const int reserve = std::max(height, sc(sizeH_ > 0 ? sizeH_ : kPopupHeightDefault));
    if (anchor.bottom + gap + reserve > work.bottom - margin)
        x = avoidAnchorX(anchor, work, x, width, margin, gap);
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
    // Leave room below a compact input so Enter need not move it near the screen edge.
    const int reserve = screen_ == Screen::Mini ? std::max(height, sc(sizeH_)) : height;
    int y = clampInt(cursor.y + sc(18), work.top + margin, std::max(work.top + margin, work.bottom - reserve - margin));
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void Popup::fitToWorkArea(const RECT& work, int* width, int* height) {
    // A size the user chose on a bigger monitor (or before a DPI change) never overflows the
    // work area of the monitor the window is on now: it shrinks and stays shrunk.
    const int floorW = miniForm() ? kMiniWidthMin : kPopupWidthMin;
    const int floorH = miniForm() ? kMiniHeightMin : kPopupHeightMin;
    const int capW = miniForm() ? kMiniWidthMax : kPopupWidthMax;
    const int capH = miniForm() ? kMiniHeightMax : kPopupHeightMax;
    const int maxW = std::min(sc(capW), std::max(sc(floorW), int(work.right - work.left)));
    const int maxH = std::min(sc(capH), std::max(sc(floorH), int(work.bottom - work.top)));
    if (*width > maxW) {
        *width = maxW;
        sizeW_ = clampInt(MulDiv(*width, 96, int(dpi_)), floorW, capW);
    }
    if (*height > maxH) {
        *height = maxH;
        sizeH_ = clampInt(MulDiv(*height, 96, int(dpi_)), floorH, capH);
    }
}

void Popup::clampIntoWorkArea(int width, int height) {
    RECT current{};
    GetWindowRect(hwnd_, &current);
    const RECT work = workArea();
    fitToWorkArea(work, &width, &height);
    const int margin = sc(8);
    int x = clampInt(current.left, work.left + margin, std::max(work.left + margin, work.right - width - margin));
    int y = clampInt(current.top, work.top + margin, std::max(work.top + margin, work.bottom - height - margin));
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, width, height, SWP_NOACTIVATE);
}

// ---------- floating window geometry ----------

RECT Popup::workArea() const {
    MONITORINFO mi{sizeof(MONITORINFO)};
    bool ok = false;
    if (hwnd_) {
        ok = GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi) != FALSE;
    } else {
        POINT cursor{};
        GetCursorPos(&cursor);
        ok = GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &mi) != FALSE;
    }
    if (!ok || mi.rcWork.right <= mi.rcWork.left || mi.rcWork.bottom <= mi.rcWork.top) {
        const RECT fallback{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        return fallback;
    }
    return mi.rcWork;
}

// The size the user chose is kept in logical px at 96 dpi, so it scales with the DPI. Every
// path that changes it goes through here: the minimum keeps the title row, the mode row and
// the footer usable, the maximum is the work area of the current monitor (capped by the hard
// limits the config file enforces too, so a size that fits the screen can always be stored).
// The saved mini height applies to results only. The idle height follows its contents.
void Popup::sizeLimits(int* minW, int* minH, int* maxW, int* maxH) const {
    const RECT work = workArea();
    const int floorW = miniForm() ? kMiniWidthMin : kPopupWidthMin;
    const int floorH = miniForm() ? kMiniHeightMin : kPopupHeightMin;
    const int capW = miniForm() ? kMiniWidthMax : kPopupWidthMax;
    const int capH = miniForm() ? kMiniHeightMax : kPopupHeightMax;
    if (minW) *minW = floorW;
    if (minH) *minH = floorH;
    if (maxW) *maxW = clampInt(MulDiv(int(work.right - work.left), 96, int(dpi_)), floorW, capW);
    if (maxH) *maxH = clampInt(MulDiv(int(work.bottom - work.top), 96, int(dpi_)), floorH, capH);
}

void Popup::applySize(int logicalWidth, int logicalHeight) {
    int minW = 0, minH = 0, maxW = 0, maxH = 0;
    sizeLimits(&minW, &minH, &maxW, &maxH);
    const int wantW = logicalWidth > 0 ? logicalWidth : (miniForm() ? kMiniWidthDefault : kPopupWidthDefault);
    const int wantH = logicalHeight > 0 ? logicalHeight : (miniForm() ? kMiniHeightDefault : kPopupHeightDefault);
    sizeW_ = clampInt(wantW, minW, maxW);
    sizeH_ = clampInt(wantH, minH, maxH);
}

// Switching between the floating result window and 迷你查词 swaps which remembered pair is
// active, so dragging one form never changes the size of the other.
void Popup::setMiniMode(bool mini) {
    editingTitle_ = false;
    ocrSource_ = false;
    ocrDraft_.reset();
    if (miniMode_ == mini) return;
    miniMode_ = mini;
    std::swap(sizeW_, otherSizeW_);
    std::swap(sizeH_, otherSizeH_);
}

// The pair the user just dragged is written back under the keys of the form that is on screen:
// popupWidth / popupHeight for the floating window, miniWidth / miniHeight for 迷你查词.
void Popup::saveCurrentSize() {
    if (sizeW_ <= 0 || sizeH_ <= 0) return;
    if (miniForm()) saveMiniSize(sizeW_, sizeH_);
    else savePopupSize(sizeW_, sizeH_);
}

int Popup::resizeEdgeFor(POINT client, const RECT& clientRect, int grip) {
    if (grip <= 0) return EdgeNone;
    if (client.x < clientRect.left || client.y < clientRect.top ||
        client.x >= clientRect.right || client.y >= clientRect.bottom)
        return EdgeNone;
    int edge = EdgeNone;
    if (client.x >= clientRect.right - grip) edge |= EdgeRight;
    if (client.y >= clientRect.bottom - grip) edge |= EdgeBottom;
    return edge;
}

int Popup::resizeEdgeAt(POINT client) const {
    // A compact input can change width. Only a result can set the saved height.
    if (!hwnd_ || (screen_ != Screen::Result && screen_ != Screen::Mini)) return EdgeNone;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const int edge = resizeEdgeFor(client, rc, sc(kResizeGrip));
    return screen_ == Screen::Mini ? edge & EdgeRight : edge;
}

// Grabbing an edge takes the capture instead of entering a non-client move loop: no
// WM_NCLBUTTONDOWN, so the window is never activated by a resize (WM_MOUSEACTIVATE answers
// MA_NOACTIVATE for the same band).
void Popup::beginResize(int edge, POINT) {
    if (!hwnd_ || resizing_ || !edge) return;
    resizing_ = true;
    resizeEdge_ = edge;
    GetCursorPos(&resizeStartCursor_);
    GetWindowRect(hwnd_, &resizeStartRect_);
    SetCapture(hwnd_);
    feedLeave(LeaveDragBegin);
}

void Popup::updateResize() {
    if (!resizing_) return;
    POINT cursor{};
    GetCursorPos(&cursor);
    int w = int(resizeStartRect_.right - resizeStartRect_.left);
    int h = int(resizeStartRect_.bottom - resizeStartRect_.top);
    if (resizeEdge_ & EdgeRight) w += cursor.x - resizeStartCursor_.x;
    if (resizeEdge_ & EdgeBottom) h += cursor.y - resizeStartCursor_.y;
    // The drag only ever moves the bottom-right corner: the top-left corner stays where the
    // popup was placed next to the selection. applySize clamps, refresh repaints and resizes.
    applySize(MulDiv(w, 96, int(dpi_)),
              screen_ == Screen::Mini ? sizeH_ : MulDiv(h, 96, int(dpi_)));
    refresh();
}

void Popup::endResize() {
    if (!resizing_) return;
    resizing_ = false;
    if (GetCapture() == hwnd_) ReleaseCapture();
    feedLeave(LeaveDragEnd);
    // Remember the size the user chose; a reset goes back to the defaults. A press on the band
    // that never moved writes nothing, so a stray click on the edge costs no disk write. The
    // mini window writes miniWidth / miniHeight, the floating window popupWidth / popupHeight.
    const bool moved = sc(sizeW_) != int(resizeStartRect_.right - resizeStartRect_.left) ||
                       (screen_ != Screen::Mini && sc(sizeH_) != int(resizeStartRect_.bottom - resizeStartRect_.top));
    if (moved) saveCurrentSize();
    // The capture swallowed the WM_MOUSELEAVE of the drag, so the cursor is evaluated here:
    // releasing the button outside the window closes it like any other leave.
    POINT cursor{};
    GetCursorPos(&cursor);
    RECT window{};
    GetWindowRect(hwnd_, &window);
    if (!PtInRect(&window, cursor)) feedLeave(LeaveLeave);
    refresh();
}

// ---------- mouse-leave auto hide ----------

void Popup::resetLeave() {
    if (hwnd_) KillTimer(hwnd_, kLeaveTimer);
    feedLeave(LeaveShown);
}

Popup::LeaveResult Popup::feedLeave(LeaveEvent event) {
    // Only the floating result window closes itself when the mouse leaves it. 迷你查词 never
    // does: the user keeps typing in it while the pointer is anywhere else.
    const bool closesOnLeave = screen_ == Screen::Result && !miniMode_ && !editingTitle_;
    const LeaveResult result = leaveEvent(&leave_, event, pinned_, closesOnLeave);
    if (hwnd_) {
        if (result == LeaveArmHide) SetTimer(hwnd_, kLeaveTimer, kLeaveDelayMs, nullptr);
        else if (result == LeaveCancelHide) KillTimer(hwnd_, kLeaveTimer);
    }
    return result;
}

void Popup::hideFromLeave() {
    const bool busy = phase_ == Phase::Querying || phase_ == Phase::LoadingModel;
    const bool wasResult = screen_ == Screen::Result;
    hide();
    // Same teardown as losing the focus: a generation in flight is cancelled.
    if (wasResult && busy && controller_) controller_->cancel();
}

// Mini and inline lookup share the target EDIT. Only the mini window has a context field.
void Popup::syncEditVisibility(const Layout& L) {
    const bool showInput = screen_ == Screen::Mini || (screen_ == Screen::Result && (miniMode_ || editingTitle_));
    const bool showContext = miniMode_ && miniContextOpen_ &&
                             L.editContext.bottom > L.editContext.top;
    if (!showInput) {
        ShowWindow(editTarget_, SW_HIDE);
        ShowWindow(editContext_, SW_HIDE);
        return;
    }
    // Inset native, square EDIT children so they cannot overpaint rounded corners.
    HDC dc = GetDC(hwnd_);
    const int textH = lineHeight(dc, fontBody_);
    ReleaseDC(hwnd_, dc);
    const int top = (L.editTarget.top + L.editTarget.bottom - textH) / 2;
    SetWindowPos(editTarget_, nullptr, L.editTarget.left + sc(4), top,
                 L.editTarget.right - L.editTarget.left - sc(4), textH, SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(editTarget_, SW_SHOW);
    // A text longer than the field scrolls itself to the caret, and that offset survives the
    // field being resized (划词带入 fills the row before the window has its size): scroll back
    // so the whole word is on screen again.
    SendMessageW(editTarget_, EM_SCROLLCARET, 0, 0);
    if (!showContext) {
        ShowWindow(editContext_, SW_HIDE);
        return;
    }
    RECT inner = L.editContext;
    InflateRect(&inner, -sc(4), -sc(7));
    SetWindowPos(editContext_, nullptr, inner.left, inner.top,
                 inner.right - inner.left, inner.bottom - inner.top, SWP_NOZORDER | SWP_NOACTIVATE);
    ShowWindow(editContext_, SW_SHOW);
}

void Popup::refresh() {
    if (!hwnd_) return;                 // a probe-only popup has no window to resize or repaint
    HDC dc = GetDC(hwnd_);
    const Layout L = computeLayout(dc);
    ReleaseDC(hwnd_, dc);
    syncEditVisibility(L);
    resizeTo(L.width, L.height, false);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

// ---------- painting ----------

void Popup::drawText(HDC dc, HFONT font, const std::wstring& text, RECT rect, COLORREF color, UINT flags) const {
    const std::wstring fixed = withCrlf(text);
    const HGDIOBJ old = SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, fixed.c_str(), int(fixed.size()), &rect, flags | DT_NOPREFIX);
    SelectObject(dc, old);
}

void Popup::fillRound(HDC dc, const RECT& r, int radius, COLORREF color) const {
    if (r.right <= r.left || r.bottom <= r.top) return;
    HRGN region = CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1, radius * 2, radius * 2);
    if (!region) return;
    HBRUSH brush = CreateSolidBrush(color);
    FillRgn(dc, region, brush);
    DeleteObject(brush);
    DeleteObject(region);
}

void Popup::strokeRound(HDC dc, const RECT& r, int radius, COLORREF color) const {
    if (r.right <= r.left || r.bottom <= r.top) return;
    HRGN region = CreateRoundRectRgn(r.left, r.top, r.right + 1, r.bottom + 1, radius * 2, radius * 2);
    if (!region) return;
    HBRUSH brush = CreateSolidBrush(color);
    FrameRgn(dc, region, brush, 1, 1);
    DeleteObject(brush);
    DeleteObject(region);
}

// The close glyph is drawn, not typed: no font fallback involved.
void Popup::drawCross(HDC dc, const RECT& r, COLORREF color) const {
    const int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    const int h = sc(4) + sc(1);
    HPEN pen = CreatePen(PS_SOLID, std::max(1, sc(1)), color);
    const HGDIOBJ old = SelectObject(dc, pen);
    MoveToEx(dc, cx - h, cy - h, nullptr);
    LineTo(dc, cx + h, cy + h + 1);
    MoveToEx(dc, cx - h, cy + h, nullptr);
    LineTo(dc, cx + h + 1, cy - h);
    SelectObject(dc, old);
    DeleteObject(pen);
}

void Popup::drawEllipsis(HDC dc, const RECT& r, COLORREF color) const {
    const int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    const int gap = sc(6), radius = std::max(2, sc(2));
    for (int i = -1; i <= 1; ++i) {
        const RECT dot{cx + i * gap - radius, cy - radius, cx + i * gap + radius + 1,
                       cy + radius + 1};
        fillRound(dc, dot, radius, color);
    }
}

void Popup::drawCheck(HDC dc, int left, int centerY, COLORREF color) const {
    HPEN pen = CreatePen(PS_SOLID, std::max(1, sc(2)), color);
    const HGDIOBJ old = SelectObject(dc, pen);
    const int w = sc(4);
    MoveToEx(dc, left, centerY, nullptr);
    LineTo(dc, left + w, centerY + sc(4));
    LineTo(dc, left + sc(10), centerY - sc(4));
    SelectObject(dc, old);
    DeleteObject(pen);
}

// Windows 10+ system icons keep stroke weights consistent across DPI settings.
void Popup::drawIcon(HDC dc, const RECT& r, COLORREF color, const wchar_t* icon) const {
    drawText(dc, fontIcon_, icon, r, color, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

void Popup::drawSpeaker(HDC dc, const RECT& r, COLORREF color, bool reading) const {
    if (!reading) return drawIcon(dc, r, color, L"\uE767");
    const int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    fillRound(dc, {cx - sc(4), cy - sc(4), cx + sc(4), cy + sc(4)}, sc(2), color);
}

// Caret of the 原句 / 上下文 toggle: pointing right while collapsed, down while open.
void Popup::drawCaret(HDC dc, const RECT& r, bool open, COLORREF color) const {
    const int cx = r.left + sc(13), cy = (r.top + r.bottom) / 2;
    const int a = sc(4), b = sc(2);
    POINT points[3]{};
    if (open) points[0] = {cx - a, cy - b}, points[1] = {cx + a, cy - b}, points[2] = {cx, cy + b};
    else points[0] = {cx - b, cy - a}, points[1] = {cx - b, cy + a}, points[2] = {cx + b, cy};
    HBRUSH brush = CreateSolidBrush(color);
    const HGDIOBJ old = SelectObject(dc, brush);
    Polygon(dc, points, 3);
    SelectObject(dc, old);
    DeleteObject(brush);
}

// Three nested diagonal strokes in the bottom-right corner: the only hint that the result
// window can be dragged bigger. Drawn inside the padding, so it never touches a button.
void Popup::drawResizeGrip(HDC dc, const RECT& client) const {
    if (screen_ != Screen::Result) return;
    const int inset = sc(4), step = sc(3);
    HPEN pen = CreatePen(PS_SOLID, 1, theme_.line);
    const HGDIOBJ old = SelectObject(dc, pen);
    for (int i = 0; i < 3; ++i) {
        const int x = int(client.right) - inset - i * step;
        const int y = int(client.bottom) - inset - i * step;
        MoveToEx(dc, x - step, y, nullptr);
        LineTo(dc, x + 1, y - step);
    }
    SelectObject(dc, old);
    DeleteObject(pen);
}

// The EDIT children have no border of their own: their background is painted from
// WM_CTLCOLOREDIT and this 1px frame is drawn by the popup, one logical pixel outside the
// control. The focused field gets the brighter outline.
void Popup::drawField(HDC dc, const RECT& inner, HWND edit) const {
    const ManualPalette palette = manualPalette(theme_.dark);
    RECT frame = inner;
    InflateRect(&frame, sc(1), sc(1));
    const bool focused = edit && GetFocus() == edit;
    fillRound(dc, frame, sc(7), palette.fill);                 // rounded field background
    strokeRound(dc, frame, sc(7), focused ? palette.focus : palette.border);
}

// Footer button: flat pill (hover + pressed background) or the single primary button.
void Popup::drawPill(HDC dc, const Hit& hit, bool primary) {
    const bool hovered = hit.enabled && hit.cmd == hoverCmd_;
    const bool pressed = hit.enabled && hit.cmd == pressedCmd_;
    RECT text = hit.r;
    if (!primary) {
        // 固定 stays highlighted while the popup is pinned.
        const bool active = hit.cmd == CmdPin && pinned_;
        if (pressed) fillRound(dc, hit.r, sc(8), theme_.pressed);
        else if (hovered || active) fillRound(dc, hit.r, sc(8), theme_.hover);
        const COLORREF color = active ? theme_.accent : (hit.enabled ? theme_.ink : theme_.muted);
        drawText(dc, fontChip_, hit.label, text, color, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (active) {
            RECT underline{hit.r.left + sc(8), hit.r.bottom - sc(2), hit.r.right - sc(8), hit.r.bottom};
            fillRound(dc, underline, sc(1), theme_.accent);
        }
        return;
    }
    const bool saved = hit.cmd == CmdSave && saved_;
    COLORREF bg = theme_.accentFill;
    COLORREF fg = theme_.onAccent;
    if (saved) { bg = theme_.hover; fg = theme_.accent; }
    else if (pressed) bg = theme_.accentPressed;
    else if (hovered) bg = theme_.accentHover;
    fillRound(dc, hit.r, sc(8), bg);
    if (saved) {
        // "已收藏" + a drawn check mark, so the glyph never depends on font fallback.
        strokeRound(dc, hit.r, sc(8), theme_.accent);
        const std::wstring base = L"已收藏";
        const int textW = textWidth(dc, fontChip_, base);
        const int total = textW + sc(5) + sc(10);
        const int left = (hit.r.left + hit.r.right) / 2 - total / 2;
        drawText(dc, fontChip_, base, RECT{left, text.top, left + textW, text.bottom}, fg,
                 DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        drawCheck(dc, left + textW + sc(5), (hit.r.top + hit.r.bottom) / 2, fg);
        return;
    }
    drawText(dc, fontChip_, hit.label, text, fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

void Popup::drawChip(HDC dc, const RECT& pill, const std::wstring& label, bool active, int cmd) {
    const bool hovered = cmd == hoverCmd_;
    if (active || cmd == pressedCmd_) fillRound(dc, pill, sc(8), theme_.pressed);
    else if (hovered) fillRound(dc, pill, sc(8), theme_.hover);
    drawText(dc, fontChip_, label, pill, active ? theme_.accent : (hovered ? theme_.ink : theme_.muted),
             DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

void Popup::drawMenuItem(HDC dc, const Hit& hit) {
    const bool hovered = hit.enabled && hit.cmd == hoverCmd_;
    const bool pressed = hit.enabled && hit.cmd == pressedCmd_;
    if (pressed) fillRound(dc, hit.r, sc(6), theme_.pressed);
    else if (hovered) fillRound(dc, hit.r, sc(6), theme_.hover);
    if (hit.cmd == CmdContext && contextOpen_ && hit.enabled) {
        const int cx = hit.r.left + sc(11), cy = (hit.r.top + hit.r.bottom) / 2;
        RECT dot{cx - sc(2), cy - sc(2), cx + sc(2), cy + sc(2)};
        fillRound(dc, dot, sc(2), theme_.accent);
    }
    RECT text = hit.r;
    text.left += sc(22);
    drawText(dc, fontChip_, hit.label, text, hit.enabled ? theme_.ink : theme_.muted,
             DT_LEFT | DT_VCENTER | DT_SINGLELINE);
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
    } else if (screen_ == Screen::Mini) {
        // 空输入态: the head, one line of help and the lookups of this run.
        drawMiniHead(dc, L);
        if (!L.prompt.empty()) {
            const int y = L.miniPrompt.top - sc(8);
            fillRound(dc, {PAD, y, L.width - PAD, y + sc(1)}, 0, theme_.line);
            drawText(dc, fontSmall_, L.prompt, L.miniPrompt, theme_.muted,
                     DT_LEFT | DT_SINGLELINE | DT_VCENTER);
        }
        for (const Hit& hit : L.hits) {
            if (hit.cmd < CmdRecent0 || hit.cmd >= CmdRecent0 + kMiniRecents) continue;
            if (hit.cmd == hoverCmd_) fillRound(dc, hit.r, sc(6), theme_.hover);
            RECT text = hit.r;
            text.left += sc(8);
            text.right -= sc(32);
            RECT arrow{text.right, text.top, hit.r.right, text.bottom};
            drawText(dc, fontChip_, L"↗", arrow, hit.cmd == hoverCmd_ ? theme_.accent : theme_.subtle,
                     DT_CENTER | DT_SINGLELINE | DT_VCENTER);
            drawText(dc, fontBody_, hit.label, text, theme_.ink,
                     DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        }
    } else {
        paintResult(dc, L, rc);
    }
    drawResizeGrip(dc, rc);

    BitBlt(target, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBitmap);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

// Head of the 迷你查词 window: 「迷你查词」, the five tool buttons, the input field (and the
// 原句 / 上下文 box while it is open) and the notice line. The EDIT children themselves are
// native controls moved by syncEditVisibility(); this paints their rounded frame.
void Popup::drawSearchField(HDC dc, const Layout& L) const {
    RECT frame = L.editTarget;
    frame.right = L.miniSearch.right;
    drawField(dc, frame, editTarget_);
    RECT button = L.miniSearch;
    InflateRect(&button, -sc(4), -sc(4));
    fillRound(dc, button, sc(7), pressedCmd_ == CmdRun ? theme_.accentPressed :
              hoverCmd_ == CmdRun ? theme_.accentHover : theme_.accentFill);
    drawIcon(dc, button, theme_.onAccent, L"\uE721");
}

void Popup::drawMiniHead(HDC dc, const Layout& L) const {
    if (L.miniRow.bottom > L.miniRow.top) {
        const RECT label{L.miniRow.left + sc(14), L.miniRow.top,
                         L.miniRow.right - sc(14) - 5 * (sc(30) + sc(2)), L.miniRow.bottom};
        drawText(dc, fontHeading_, L"迷你查词", label, theme_.ink,
                 DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    }
    drawSearchField(dc, L);
    if (miniContextOpen_ && L.editContext.bottom > L.editContext.top)
        drawField(dc, L.editContext, editContext_);
    for (const Hit& hit : L.hits) {
        const bool hover = hit.enabled && hit.cmd == hoverCmd_;
        const bool pressed = hit.enabled && hit.cmd == pressedCmd_;
        const COLORREF color = !hit.enabled ? theme_.subtle : (hover ? theme_.ink : theme_.muted);
        if (hit.cmd == CmdRegion) {
            if (pressed || hover) fillRound(dc, hit.r, sc(7), pressed ? theme_.pressed : theme_.hover);
            const COLORREF ink = hit.enabled ? theme_.accent : theme_.subtle;
            RECT icon = hit.r, label = hit.r;
            icon.left += sc(6); icon.right = icon.left + sc(19);
            icon.top += sc(6); icon.bottom -= sc(6);
            // Four scan corners; do not depend on an optional system glyph.
            HPEN pen = CreatePen(PS_SOLID, sc(1), ink);
            const auto oldPen = SelectObject(dc, pen);
            for (int i : {-1,1}) for (int j : {-1,1}) {
                const int x = i < 0 ? icon.left : icon.right-1;
                const int y = j < 0 ? icon.top : icon.bottom-1;
                MoveToEx(dc, x - i*sc(5), y, nullptr);
                LineTo(dc, x, y);
                LineTo(dc, x, y - j*sc(5));
            }
            const int mid = (icon.top + icon.bottom) / 2;
            MoveToEx(dc, icon.left+sc(3), mid, nullptr);
            LineTo(dc, icon.right-sc(3), mid);
            SelectObject(dc, oldPen);
            DeleteObject(pen);
            label.left = icon.right + sc(7);
            drawText(dc, fontChip_, hit.label, label, ink, DT_SINGLELINE | DT_VCENTER | DT_LEFT);
            continue;
        }
        if (hit.cmd < CmdMiniSettings || hit.cmd > CmdMiniClose) continue;
        if (pressed) fillRound(dc, hit.r, sc(8), theme_.pressed);
        else if (hover) fillRound(dc, hit.r, sc(8), theme_.hover);
        switch (hit.cmd) {
        case CmdMiniSettings: drawIcon(dc, hit.r, color, L"\uE713"); break;
        case CmdMiniPaste: drawIcon(dc, hit.r, color, L"\uE77F"); break;
        case CmdMiniSave:
            drawIcon(dc, hit.r, saved_ ? theme_.accent : color, saved_ ? L"\uE735" : L"\uE734");
            break;
        case CmdMiniPin:
            drawIcon(dc, hit.r, pinned_ ? theme_.accent : color, pinned_ ? L"\uE77A" : L"\uE718");
            break;
        case CmdMiniClose: drawCross(dc, hit.r, color); break;

        case CmdContextToggle: {
            drawCaret(dc, hit.r, miniContextOpen_, color);
            RECT text = hit.r;
            text.left += sc(22);
            drawText(dc, fontSmall_, std::wstring(kMiniContextLabel), text, color,
                     DT_LEFT | DT_SINGLELINE | DT_VCENTER);
            if (screen_ == Screen::Mini) {
                const RECT help{hit.r.right + sc(2), hit.r.top, L.width - sc(112), hit.r.bottom};
                const wchar_t* prompt = miniContextOpen_ && GetFocus() == editContext_ ? L"Ctrl+Enter 查询" :
                    (help.right - help.left >= sc(145) ? L"Enter 查询    Esc 关闭" : L"Enter 查询");
                drawText(dc, fontSmall_, prompt, help, theme_.muted,
                         DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
            }
            break;
        }
        default: break;
        }
    }
    if (!manualHint_.empty() && L.miniHint.bottom > L.miniHint.top)
        drawText(dc, fontSmall_, manualHint_, L.miniHint, manualError_ ? theme_.error : theme_.muted,
                 DT_WORDBREAK);
}

void Popup::paintResult(HDC dc, const Layout& L, const RECT& client) {
    // 迷你查词 keeps its head (title row + input row) above the very same result area, so the
    // next word is one Enter away without closing or reopening the window.
    if (miniMode_) drawMiniHead(dc, L);

    // ---- title row: the selection runs up to the close button ----
    // In sentence mode the title is body-size and gray so the selected passage keeps focus.
    if (editingTitle_) drawSearchField(dc, L);
    // The 英/美 accent chips are painted by the hit loop below (hover / reading states).

    // ---- mode row ----
    for (int i = 0; i < 5; ++i)
        drawChip(dc, L.chips[i], modeChipLabel(i), int(snapshot_.mode) == i, CmdWord + i);
    if (L.divider.right > L.divider.left) {
        HBRUSH brush = CreateSolidBrush(theme_.line);
        FillRect(dc, &L.divider, brush);
        DeleteObject(brush);
    }

    // ---- body viewport with scrolling content ----
    {
        const int saved = SaveDC(dc);
        IntersectClipRect(dc, L.body.left, L.body.top, L.body.right, L.body.bottom);
        const int offsetY = L.body.top - scrollY_;
        for (const auto& block : L.blocks) {
            RECT r{block.r.left + L.body.left, block.r.top + offsetY,
                   block.r.right + L.body.left, block.r.bottom + offsetY};
            if (r.bottom <= L.body.top || r.top >= L.body.bottom) continue;
            switch (block.kind) {
            case BlockContext:
                drawText(dc, fontBody_, contextPreview(), r, theme_.muted, DT_WORDBREAK);
                break;
            case BlockRule: {
                HBRUSH brush = CreateSolidBrush(theme_.line);
                FillRect(dc, &r, brush);
                DeleteObject(brush);
                break;
            }
            case BlockDict:
                drawText(dc, fontSmall_, dictLine_, r, theme_.muted, DT_WORDBREAK);
                break;
            case BlockDictRule: {
                HBRUSH brush = CreateSolidBrush(theme_.line);
                FillRect(dc, &r, brush);
                DeleteObject(brush);
                break;
            }
            case BlockDictTitle:
                // Book name of one 词典 entry, in the accent colour: it is a source, not text.
                dictView_.drawTitle(dc, block.text, r, theme_.accent);
                break;
            case BlockDictLine: {
                // One display line of an entry: every run keeps its own font and tone (bold
                // headword, gray IPA, coloured part of speech, italic example), drawn at the
                // offsets measured when the line was wrapped.
                if (!dictArea_ || block.index < 0 ||
                    block.index >= int(dictArea_->lines.size())) break;
                dictView_.drawLine(dc, dictArea_->lines[block.index], r.left, r.top, L.body.right,
                                   theme_.ink, theme_.muted, theme_.dictPos);
                break;
            }
            case BlockBody:
                if (block.style == RowPlain) {   // no recognised label: the answer as written
                    drawText(dc, fontBody_, block.text, r, theme_.ink, DT_WORDBREAK);
                    break;
                }
                if (!block.label.empty())
                    drawText(dc, fontBody_, block.label,
                             RECT{block.labelR.left + L.body.left, block.labelR.top + offsetY,
                                  block.labelR.right + L.body.left, block.labelR.bottom + offsetY},
                             theme_.muted, DT_SINGLELINE);
                {
                    const bool focus = block.style == RowFocus;
                    drawText(dc, focus ? fontFocus_ : fontBody_, block.text,
                             RECT{block.textR.left + L.body.left, block.textR.top + offsetY,
                                  block.textR.right + L.body.left, block.textR.bottom + offsetY},
                             focus ? theme_.ink : theme_.muted, DT_WORDBREAK);
                }
                break;
            case BlockTail: {
                COLORREF color = theme_.muted;
                if (phase_ == Phase::Error || phase_ == Phase::NeedsLoad) color = theme_.error;
                else if (phase_ == Phase::Cancelled || phase_ == Phase::Truncated) color = theme_.warn;
                drawText(dc, body_.empty() ? fontBody_ : fontSmall_, statusText(), r, color,
                         DT_WORDBREAK);
                break;
            }
            default: break;
            }
        }
        RestoreDC(dc, saved);
        const int maxScroll = bodyContentH_ - bodyVisibleH_;
        if (maxScroll > 0 && bodyContentH_ > 0) {
            const int trackX = L.body.right + sc(4);
            const int trackTop = L.body.top, trackH = bodyVisibleH_;
            const int thumbH = std::max(sc(18), trackH * bodyVisibleH_ / bodyContentH_);
            const int thumbY = trackTop + (trackH - thumbH) * scrollY_ / maxScroll;
            RECT thumb{trackX, thumbY, trackX + sc(3), thumbY + thumbH};
            HBRUSH brush = CreateSolidBrush(theme_.line);
            FillRect(dc, &thumb, brush);
            DeleteObject(brush);
        }
    }

    // ---- meta line: notice on the left, timing / cache hint in the weakest gray ----
    const std::wstring meta = metaText();
    if (!meta.empty())
        drawText(dc, fontSmall_, meta, L.meta, theme_.subtle, DT_RIGHT | DT_SINGLELINE | DT_VCENTER);
    if (editingTitle_ && notice_.empty()) {
        drawText(dc, fontSmall_, L"Enter 查询 · Esc 取消编辑", L.meta, theme_.muted,
                 DT_SINGLELINE | DT_VCENTER);
    }
    if (!notice_.empty()) {
        RECT r = L.meta;
        if (!meta.empty()) r.right -= textWidth(dc, fontSmall_, meta) + sc(10);
        drawText(dc, fontSmall_, notice_, r, theme_.accent,
                 DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_VCENTER);
    }

    // ---- footer: 1px rule, then the fixed single row of buttons ----
    {
        HBRUSH brush = CreateSolidBrush(theme_.line);
        FillRect(dc, &L.footerDivider, brush);
        DeleteObject(brush);
    }
    if (menuOpen_ && L.menu.right > L.menu.left) {
        fillRound(dc, L.menu, sc(8), theme_.menuBg);
        strokeRound(dc, L.menu, sc(8), theme_.line);
    }
    for (const Hit& hit : L.hits) {
        switch (hit.cmd) {
        case CmdWord: case CmdPhrase: case CmdSentence: case CmdNuance: case CmdConcept:
            break;   // chips are drawn above
        case CmdEditTitle: {
            const bool hover = hoverCmd_ == CmdEditTitle;
            const bool sentence = snapshot_.mode == Mode::Sentence;
            RECT title = hit.r;
            title.right -= sc(ocrSource_ ? 76 : 28);
            drawText(dc, sentence ? fontBody_ : fontHeading_, snapshot_.selected, title,
                     hover ? theme_.accent : sentence ? theme_.muted : theme_.ink,
                     DT_SINGLELINE | DT_END_ELLIPSIS | DT_VCENTER);
            RECT badge{title.right + sc(4), title.top + sc(5), hit.r.right, title.bottom - sc(5)};
            if (hover || ocrSource_) fillRound(dc, badge, sc(7), theme_.hover);
            if (ocrSource_) drawText(dc, fontSmall_, L"OCR 纠错", badge, theme_.accent,
                                     DT_SINGLELINE | DT_CENTER | DT_VCENTER);
            else drawIcon(dc, badge, hover ? theme_.accent : theme_.muted, L"\uE70F");
            break;
        }
        case CmdKeepContext:
            if (keepContext_ || hoverCmd_ == CmdKeepContext) fillRound(dc, hit.r, sc(6), theme_.hover);
            else strokeRound(dc, hit.r, sc(6), theme_.line);
            drawText(dc, fontSmall_, hit.label, hit.r, keepContext_ ? theme_.accent : theme_.muted,
                     DT_CENTER | DT_SINGLELINE | DT_VCENTER);
            break;
        case CmdCancelEdit:
        case CmdClose:
            if (hit.cmd == pressedCmd_) fillRound(dc, hit.r, sc(8), theme_.pressed);
            else if (hit.cmd == hoverCmd_) fillRound(dc, hit.r, sc(8), theme_.hover);
            drawCross(dc, hit.r, hoverCmd_ == hit.cmd ? theme_.ink : theme_.muted);
            break;
        case CmdMore:
            if (hit.cmd == pressedCmd_ || menuOpen_) fillRound(dc, hit.r, sc(8), theme_.pressed);
            else if (hit.cmd == hoverCmd_) fillRound(dc, hit.r, sc(8), theme_.hover);
            drawEllipsis(dc, hit.r, menuOpen_ || hoverCmd_ == CmdMore ? theme_.ink : theme_.muted);
            break;
        case CmdCopy: case CmdPin: drawPill(dc, hit, false); break;
        case CmdSpeakUk: case CmdSpeakUs: {
            const int idx = hit.cmd == CmdSpeakUk ? 0 : 1;
            const speech::Accent accent = idx == 0 ? speech::Accent::Uk : speech::Accent::Us;
            const bool reading = accentReading(accent);
            const bool hover = hit.cmd == hoverCmd_;
            if (hit.cmd == pressedCmd_) fillRound(dc, hit.r, sc(8), theme_.pressed);
            else if (hover || reading) fillRound(dc, hit.r, sc(8), theme_.hover);
            // 英 / 美 label (bold small text) + the IPA (muted) + the speaker glyph. The whole
            // chip is the button: the label turns accent-coloured while that accent reads.
            drawText(dc, fontChip_, idx == 0 ? L"英" : L"美", L.accentLabel[idx],
                     reading ? theme_.accent : (hover ? theme_.ink : theme_.muted),
                     DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            const std::wstring& ipa = idx == 0 ? ipaUk_ : ipaUs_;
            if (!ipa.empty() && L.accentIpa[idx].right > L.accentIpa[idx].left)
                drawText(dc, fontSmall_, ipa, L.accentIpa[idx], theme_.muted,
                         DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
            drawSpeaker(dc, L.accentSpeak[idx],
                        reading ? theme_.accent : (hover ? theme_.ink : theme_.muted), reading);
            break;
        }
        case CmdSave: case CmdStop: case CmdRetry: case CmdLoad: drawPill(dc, hit, true); break;
        case CmdContext: case CmdManual: case CmdLearning: case CmdWebSearch: case CmdWiki:
            if (menuOpen_) drawMenuItem(dc, hit);
            break;
        default: break;
        }
    }

    // ---- chip explanation (hover) ----
    if (L.hint.right > L.hint.left) {
        fillRound(dc, L.hint, sc(8), theme_.menuBg);
        strokeRound(dc, L.hint, sc(8), theme_.line);
        drawText(dc, fontSmall_, std::wstring(modeChipHint(hintCmd_)), L.hint, theme_.ink,
                 DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    (void)client;
}

// ---------- interaction ----------

const Popup::Hit* Popup::hitAt(POINT pt) const {
    // Last added wins: the "…" menu is appended after the footer and must stay on top.
    for (auto it = hits_.rbegin(); it != hits_.rend(); ++it)
        if (PtInRect(&it->r, pt)) return &*it;
    return nullptr;
}

void Popup::editTitle() {
    if (screen_ != Screen::Result || !haveSnapshot_) return;
    menuOpen_ = false;
    if (miniMode_) {
        // Clicking the result is a fresh lookup. A previous sentence stays available
        // behind its toggle but must not constrain the new term.
        miniContextOpen_ = false;
    } else {
        editingTitle_ = true;
        stopSpeaking();
        keepContext_ = ocrSource_ && hasContextExtra();
        resetLeave();
    }
    probeInput_ = snapshot_.selected;
    refresh();
    if (!hwnd_) return;
    SetWindowTextW(editTarget_, snapshot_.selected.c_str());
    takeMiniFocus();
    SendMessageW(editTarget_, EM_SETSEL, 0, -1);
}

void Popup::cancelEdit() {
    editingTitle_ = false;
    notice_.clear();
    resetLeave();
    if (hwnd_) SetFocus(hwnd_);
    refresh();
}

void Popup::execute(int cmd) {
    if (editingTitle_ && cmd != CmdRun && cmd != CmdKeepContext && cmd != CmdCancelEdit) {
        // Never apply a result action (especially Save or Speak) to an unsubmitted draft.
        notice_ = L"Enter 查询 · Esc 取消编辑";
        if (hwnd_) SetFocus(editTarget_);
        refresh();
        return;
    }
    switch (cmd) {
    case CmdEditTitle: editTitle(); break;
    case CmdCancelEdit: cancelEdit(); break;
    case CmdKeepContext:
        keepContext_ = !keepContext_;
        if (hwnd_) SetFocus(editTarget_);
        refresh();
        break;
    case CmdWord: switchMode(Mode::Word); break;
    case CmdPhrase: switchMode(Mode::Phrase); break;
    case CmdSentence: switchMode(Mode::Sentence); break;
    case CmdNuance: switchMode(Mode::Nuance); break;
    case CmdConcept: switchMode(Mode::Concept); break;
    case CmdSave:
        if (saved_) break;                       // already in the vocabulary book
        saveVocabulary();
        break;
    case CmdLearning: menuOpen_ = false; openLearning(); break;
    // 网页搜索 / 百科: the default browser opens the configured engine for this word. Nothing
    // is fetched inside the app; the query is the word of the answer, or the 迷你查词 input.
    case CmdWebSearch:
    case CmdWiki: {
        menuOpen_ = false;
        const std::wstring query = webQuery();
        if (!query.empty() && webOpener_) webOpener_(cmd == CmdWiki, query);
        refresh();
        break;
    }
    case CmdContext: menuOpen_ = false; contextOpen_ = !contextOpen_; refresh(); break;
    case CmdMore: menuOpen_ = !menuOpen_; refresh(); break;
    case CmdCopy: {
        // Greyed while generating or before the first token arrives.
        if (body_.empty() || phase_ == Phase::Querying || phase_ == Phase::LoadingModel) break;
        bool copied = false;
        if (OpenClipboard(hwnd_)) {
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
            phase_ = Phase::Querying; scrollY_ = 0; saved_ = false; cacheHit_ = false;
            controller_->beginSnapshot(snapshot_);
            refresh();
        }
        break;
    case CmdSpeakUk:
    case CmdSpeakUs: {
        // Click 英 / 美 to read the word in that accent; clicking the reading accent again
        // stops it, clicking the other accent switches straight to it.
        const speech::Accent accent = cmd == CmdSpeakUk ? speech::Accent::Uk : speech::Accent::Us;
        if (speaking() && activeAccent_ == accent) stopSpeaking();
        else speakWord(accent);
        refresh();
        break;
    }
    case CmdPin: pinned_ = !pinned_; refresh(); break;
    case CmdResetSize:
        menuOpen_ = false;
        applySize(miniForm() ? kMiniWidthDefault : kPopupWidthDefault,
                  miniForm() ? kMiniHeightDefault : kPopupHeightDefault);
        saveCurrentSize();
        refresh();
        break;
    case CmdClose: hide(); break;
    case CmdManual:
        menuOpen_ = false;
        if (haveSnapshot_ && snapshot_.level != Level::None)
            openManual(snapshot_.selected, std::wstring(sentenceView(snapshot_)), L"");
        else openManual(haveSnapshot_ ? snapshot_.selected : L"", L"", L"");
        break;
    case CmdRun: runManual(); break;
    // ---- 迷你查词 ----
    case CmdRegion: beginRegion(); break;
    case CmdMiniSettings: openSettings(); break;
    case CmdMiniPaste: {
        // 编辑 / 粘贴: whatever the clipboard holds goes into the input row and the caret is
        // put at its end, so the user can carry on typing or just press Enter.
        std::wstring text;
        if (readClipboard(hwnd_, &text)) {
            text = trimBlanks(text);
            if (!text.empty()) {
                SetWindowTextW(editTarget_, text.c_str());
                const int end = GetWindowTextLengthW(editTarget_);
                SendMessageW(editTarget_, EM_SETSEL, end, end);
            }
        }
        if (editTarget_) SetFocus(editTarget_);
        refresh();
        break;
    }
    case CmdMiniSave:
        if (saved_) break;
        saveVocabulary();
        break;
    case CmdMiniPin: pinned_ = !pinned_; refresh(); break;
    case CmdMiniClose: hide(); break;
    case CmdContextToggle: miniContextOpen_ = !miniContextOpen_; refresh(); break;
    default:
        if (cmd >= CmdRecent0 && cmd < CmdRecent0 + kMiniRecents) {
            // 最近查词: one click looks the word up again, exactly like typing it.
            const size_t index = size_t(cmd - CmdRecent0);
            if (index < recent_.size()) {
                fillInput(recent_[index], L"");
                runManual();
            }
        }
        break;
    }
}

bool Popup::chineseLookup() const {
    return haveSnapshot_ && containsHan(snapshot_.selected);
}

void Popup::refreshDictionary() {
    lookup_ = {};
    dictLine_.clear();
    ipaUk_.clear();
    ipaUs_.clear();
    dictView_.clear();                 // the wrapped lines of the last word are stale now
    reverseTerm_.clear();
    if (!haveSnapshot_) return;
    // 中文查外语: the English word this lookup is really about is the 英文 row of the answer,
    // not the Chinese selection (which no English dictionary or voice can read).
    if (chineseLookup()) {
        const bool complete = phase_ != Phase::Querying && phase_ != Phase::LoadingModel;
        reverseTerm_ = chineseAnswerEnglish(body_, complete);
    }
    const std::wstring word = chineseLookup() ? reverseTerm_ : trimBlanks(snapshot_.selected);
    if (!word.empty() && lexicon_) {
        lookup_ = lexicon_->lookup(word);
        if (lookup_.found) dictLine_ = dictionary::formatBrief(lookup_);
    }
    // The 词典 area belongs to the word / phrase modes: a sentence has no headword to look up.
    // dictionary.json stays the IPA fallback when the 欧路 books (or their index) say nothing.
    if (canSpeak()) {
        dictView_.setWord(word);
        // 英式 / 美式 音标: the phonetics table (OALD-style book) first; otherwise split the
        // single IPA the comprehensive book / dictionary.json prints ("/ɡrɑːnt; ɡrænt/").
        dictionary::PhoneticPair pair = dictView_.index().phonetics(word);
        if (!pair.found) {
            std::string single;
            const std::vector<std::string> ipa = dictView_.entries().ipa();
            if (!ipa.empty()) single = ipa.front();
            else if (!lookup_.ipa.empty()) single = lookup_.ipa.front();
            pair = dictionary::splitIpaPair(single);
        }
        try {
            if (!pair.uk.empty()) ipaUk_ = fromUtf8(pair.uk);
            if (!pair.us.empty()) ipaUs_ = fromUtf8(pair.us);
        } catch (...) {}
    }
}

void Popup::syncChineseTerm(bool allowAutoSpeak) {
    if (!chineseLookup()) return;
    const bool complete = phase_ != Phase::Querying && phase_ != Phase::LoadingModel;
    normalizeEnglishLabel(body_, snapshot_.selected);
    const std::wstring term = chineseAnswerEnglish(body_, complete);
    if (term == reverseTerm_) return;
    const bool fresh = reverseTerm_.empty() && !term.empty();
    refreshDictionary();
    // 一查词就朗读: the Chinese selection cannot be read by the English voices, so the reading
    // waits for the English word and starts once it is known (never the Chinese text).
    if (!editingTitle_ && allowAutoSpeak && fresh && !reverseTerm_.empty()) maybeAutoSpeak();
}

// ---------- 朗读 ----------

bool Popup::canSpeak() const {
    if (!haveSnapshot_ || (snapshot_.mode != Mode::Word && snapshot_.mode != Mode::Phrase))
        return false;
    // 中文查外语 reads the English equivalent the answer gives, never the Chinese selection.
    if (containsHan(snapshot_.selected)) return !reverseTerm_.empty();
    return !trimBlanks(snapshot_.selected).empty();
}

std::wstring Popup::spokenText() const {
    if (!canSpeak()) return {};
    return containsHan(snapshot_.selected) ? reverseTerm_ : trimBlanks(snapshot_.selected);
}

bool Popup::speaking() const { return speech_ && speech_->speaking(); }

bool Popup::accentReading(speech::Accent accent) const {
    return speaking() && activeAccent_ == accent;
}

void Popup::speakWord(speech::Accent accent) {
    const std::wstring text = spokenText();
    if (text.empty() || !speech_) return;
    activeAccent_ = accent;
    speech_->speak(text, voice_, accent);
}

void Popup::stopSpeaking() {
    if (speech_) speech_->stop();
}

void Popup::setReadAloud(ReadAloud mode, const std::wstring& voice, speech::Accent accent) {
    readAloud_ = mode;
    voice_ = voice;
    accent_ = accent;
}

void Popup::setSpeechBackend(std::shared_ptr<speech::Backend> backend) {
    if (speaking()) stopSpeaking();
    speech_ = std::move(backend);
}

void Popup::maybeAutoSpeak() {
    if (readAloud_ == ReadAloud::Auto) speakWord(accent_);   // only word / phrase answers speak
}

void Popup::saveVocabulary() {
    if (!store_ || !haveSnapshot_ || body_.empty() || phase_ != Phase::Done) return;
    const View target = vocabularyTarget(snapshot_, reverseTerm_);
    if (target.empty()) return;
    storage::VocabEntry entry;
    entry.mode = modeKey(snapshot_.mode);
    try { entry.selected = utf8(target); } catch (...) { return; }
    try { entry.answer = utf8(body_); } catch (...) { return; }
    if (target != snapshot_.selected) entry.definition = utf8(snapshot_.selected);
    entry.ipa = joinList(lookup_.ipa, " / ");
    if (entry.ipa.empty()) entry.ipa = joinList(dictView_.entries().ipa(), " / ");
    // 英式 / 美式 音标 kept apart so the vocabulary book can show and read both accents.
    if (!ipaUk_.empty()) { try { entry.ipaUk = utf8(ipaUk_); } catch (...) {} }
    if (!ipaUs_.empty()) { try { entry.ipaUs = utf8(ipaUs_); } catch (...) {} }
    entry.partOfSpeech = joinList([&] {
        std::vector<std::string> parts;
        for (const auto& sense : lookup_.senses)
            if (!sense.partOfSpeech.empty()) parts.push_back(sense.partOfSpeech);
        return parts;
    }(), " / ");
    if (entry.definition.empty()) entry.definition = joinList([&] {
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
    const bool added = store_->addVocabulary(std::move(entry));
    if (added) saved_ = true;
    notice_ = added ? L"已收藏到生词本" : L"收藏失败";
    SetTimer(hwnd_, kNoticeTimer, 1500, nullptr);
    if (added && dataChanged_) dataChanged_();
    refresh();
}

void Popup::openLearning() {
    // The hub window (vocabulary section) owns the library UI now.
    if (openLibrary_) openLibrary_();
}

void Popup::openSettings() {
    // ⚙ of the mini title row: the hub window's 设置 section, the same one the tray menu opens.
    if (openSettings_) openSettings_();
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
    phase_ = Phase::Querying; scrollY_ = 0; saved_ = false; cacheHit_ = false; menuOpen_ = false;
    // A whole sentence is never read out: leaving the word modes stops a running reading.
    if (mode != Mode::Word && mode != Mode::Phrase) stopSpeaking();
    controller_->beginSnapshot(next);
    refresh();
}

// ---------- 迷你查词 input row ----------

std::wstring Popup::inputText() const {
    // A probe-only popup has no EDIT child: it reports the text the test filled in instead.
    if (!editTarget_) return probeInput_;
    std::wstring text(GetWindowTextLengthW(editTarget_), L'\0');
    if (!text.empty()) GetWindowTextW(editTarget_, text.data(), int(text.size()) + 1);
    return text;
}

std::wstring Popup::contextText() const {
    if (!editContext_) return {};
    std::wstring text(GetWindowTextLengthW(editContext_), L'\0');
    if (!text.empty()) GetWindowTextW(editContext_, text.data(), int(text.size()) + 1);
    return text;
}

bool Popup::inputEmpty() const { return trimBlanks(inputText()).empty(); }

// The word 网页搜索 / 百科 look up: the word the answer is about, and in 迷你查词 — where the
// input row is right above the answer — the word the user has typed there. The floating
// window has no input row, so it never borrows the mini one.
std::wstring Popup::webQuery() const {
    const std::wstring selected = trimBlanks(snapshot_.selected);
    if (!selected.empty()) return selected;
    return miniForm() ? trimBlanks(inputText()) : std::wstring();
}

// Puts the two fields of the mini window in place: the input row and the (optional) 原句 /
// 上下文 box, which opens on its own when a sentence comes with the lookup.
void Popup::fillInput(const std::wstring& selected, const std::wstring& context) {
    ocrDraft_.reset();
    probeInput_ = selected;
    // A single-line field that receives its text while it still has the 10x10 size it is
    // created with scrolls itself to the caret and keeps that offset after it grows up, so the
    // word ends up left of the visible area. Lay the head out first, then fill the row.
    if (hwnd_ && miniForm()) {
        HDC dc = GetDC(hwnd_);
        const Layout L = computeLayout(dc);
        ReleaseDC(hwnd_, dc);
        syncEditVisibility(L);
    }
    SetWindowTextW(editTarget_, selected.c_str());
    SetWindowTextW(editContext_, context.c_str());
    if (editTarget_) {
        const int end = GetWindowTextLengthW(editTarget_);
        SendMessageW(editTarget_, EM_SETSEL, end, end);
    }
    miniContextOpen_ = !trimBlanks(context).empty();
}

void Popup::offerOcrDraft(const Snapshot& candidate, Issue issue) {
    const bool hasWord = !candidate.selected.empty();
    const bool aligned = hasWord && candidate.level != Level::None && candidate.aligned();
    const wchar_t* hint = aligned ? L"OCR 待核对，改词会同步原句。收起原句可单独查" :
        hasWord ? L"OCR 结果不确定，请核对后按 Enter 查询" :
        issue == Issue::Timeout ? L"OCR 超时，可直接输入查词" :
        issue == Issue::Unsupported ? L"OCR 不可用，可直接输入查词" :
        L"未识别到文字，可直接输入或放大原图后重试";
    openManual(candidate.selected, aligned ? candidate.context : L"", hint);
    if (aligned) {
        ocrDraft_ = candidate;
        syncOcrContext();
    }
    if (hasWord) SendMessageW(editTarget_, EM_SETSEL, 0, -1);
}

// Always replace the original span, even if the new spelling already appears in
// the sentence. An explicit edit in the context box ends this automatic link.
void Popup::syncOcrContext() {
    if (!ocrDraft_ || !editContext_) return;
    const auto revised = revise(*ocrDraft_, inputText(), true);
    const auto& draft = revised ? revised.snapshot : *ocrDraft_;
    writingOcrContext_ = true;
    SetWindowTextW(editContext_, draft.level == Level::None ? L"" : draft.context.c_str());
    SendMessageW(editContext_, EM_SETSEL, draft.span.start, draft.span.start);
    SendMessageW(editContext_, EM_SCROLLCARET, 0, 0);
    writingOcrContext_ = false;
}

// 最近查词 of this run: newest first, at most five, memory only.
void Popup::rememberLookup(const std::wstring& word) {
    const std::wstring trimmed = trimBlanks(word);
    if (trimmed.empty()) return;
    recent_.erase(std::remove(recent_.begin(), recent_.end(), trimmed), recent_.end());
    recent_.insert(recent_.begin(), trimmed);
    if (recent_.size() > size_t(kMiniRecents)) recent_.resize(size_t(kMiniRecents));
}

// Submits the input row: the very same validation the old two-field form used (manual()
// reports 空 / 过长 as a notice under the row), then the answer lands in the same window below it.
void Popup::runManual() {
    const std::wstring selected = inputText();
    if (editingTitle_) {
        Selection result = revise(snapshot_, selected, keepContext_);
        if (!result) {
            notice_ = describe(result.issue);
            if (hwnd_) SetFocus(editTarget_);
            refresh();
            return;
        }
        stopSpeaking();
        rememberLookup(result.snapshot.selected);
        cancelEdit();
        if (controller_) controller_->beginSnapshot(result.snapshot);
        return;
    }
    const std::wstring context = miniContextOpen_ ? contextText() : std::wstring();
    DWORD a = 0, b = 0;
    SendMessageW(editContext_, EM_GETSEL, WPARAM(&a), LPARAM(&b));
    std::optional<Span> marked;
    if (b > a && b <= context.size()) marked = Span{a, b};
    Selection result = ocrDraft_ && !marked ? revise(*ocrDraft_, selected, miniContextOpen_)
                                            : manual(selected, context, marked);
    if (!result) {
        manualHint_ = std::wstring(describe(result.issue));
        manualError_ = true;
        refresh();
        return;
    }
    manualError_ = false;
    manualHint_.clear();
    if (ocrDraft_) {
        // Keep the corrected sentence behind its toggle. The next word can be
        // looked up without matching the previous sentence.
        miniContextOpen_ = false;
        ocrDraft_.reset();
    }
    rememberLookup(result.snapshot.selected);
    // The mini window keeps its place and size: only the area below the input row changes.
    logEvent(L"mini lookup mode=" + wideOf(modeKey(result.snapshot.mode)));
    if (!controller_) {
        refresh();
        return;
    }
    controller_->beginSnapshot(result.snapshot);
}

// Called after button and resize hit testing. Keep the top padding available
// even when a long sentence fills the entire editable title.
bool Popup::canMoveAt(POINT pt) const {
    if (editingTitle_ || menuOpen_ || (screen_ != Screen::Mini && screen_ != Screen::Result))
        return false;
    return pt.y < sc(14) || (miniMode_ && PtInRect(&miniDragRow_, pt)) ||
           (screen_ == Screen::Result && PtInRect(&titleRow_, pt));
}

void Popup::endMove() {
    if (!moving_) return;
    moving_ = false;
    feedLeave(LeaveDragEnd);
    if (GetCapture() == hwnd_) ReleaseCapture();
}

void Popup::onClick(POINT pt) {
    HDC dc = GetDC(hwnd_);
    computeLayout(dc);
    ReleaseDC(hwnd_, dc);
    const Hit* hit = hitAt(pt);
    pressedCmd_ = hit ? hit->cmd : CmdNone;
    if (hit) {
        if (!hit->enabled) return;              // greyed slot: pressed look only
        if (menuOpen_ && hit->cmd != CmdMore && hit->cmd != CmdContext &&
            hit->cmd != CmdManual && hit->cmd != CmdLearning)
            menuOpen_ = false;
        execute(hit->cmd);
        return;
    }
    if (editingTitle_) { SetFocus(editTarget_); return; }
    if (screen_ == Screen::Toast) { hide(); return; }
    if (screen_ == Screen::Result || screen_ == Screen::Mini) {
        if (menuOpen_) { closeMenu(); return; }
        if (canMoveAt(pt)) {
            moveGrip_ = pt;
            SetCapture(hwnd_);
            moving_ = GetCapture() == hwnd_;
            if (moving_) feedLeave(LeaveDragBegin);
            return;
        }
        if (!GetForegroundWindow() || GetForegroundWindow() != hwnd_) {
            SetForegroundWindow(hwnd_);
            SetFocus(miniForm() ? editTarget_ : hwnd_);
        } else if (miniForm()) {
            SetFocus(editTarget_);              // a click on the window body keeps typing here
        }
    }
}

void Popup::scrollBy(int delta) {
    scrollY_ += delta;
    refresh();
}

void Popup::beginRegion() {
    if (!controller_ || !hwnd_ || !miniVisible() || pickingRegion()) return;
    if (screen_ == Screen::Result && (phase_ == Phase::LoadingModel || phase_ == Phase::Querying)) return;
    stopSpeaking();
    KillTimer(hwnd_, kMiniFocusTimer);
    choosing_ = true;
    menuOpen_ = false;
    pressedCmd_ = hoverCmd_ = CmdNone;
    // Keep both EDITs, context and the previous result intact until a successful scan.
    if (!picker_.start(instance_, hwnd_)) {
        restoreMini(L"暂时无法框选，请直接输入", true);
        return;
    }
    ShowWindow(hwnd_, SW_HIDE);
}

void Popup::restoreMini(const wchar_t* hint, bool focus) {
    KillTimer(hwnd_, kRegionTimer);
    picker_.dismiss();
    regionJob_ = 0;
    choosing_ = false;
    if (!miniVisible()) return;
    if (hint) {
        manualHint_ = hint;
        manualError_ = true;
    }
    refresh();
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    if (focus) takeMiniFocus();
}

void Popup::finishRegion(RegionPicker::Result result) {
    if (regionJob_ && controller_) {
        if (controller_->currentId() == regionJob_) controller_->cancel();
        restoreMini(nullptr, result != RegionPicker::LostFocus);
        return;
    }
    if (!choosing_ || !miniVisible() || !controller_) return;
    if (result != RegionPicker::Accept) {
        restoreMini(nullptr, result != RegionPicker::LostFocus);
        return;
    }
    const RECT area = picker_.selection();
    if (!validOcrRegion(area)) {
        restoreMini(L"请框住一个词、短语或几行英文", true);
        return;
    }
    // Wait for the composition that removed the tint before inspecting the source.
    DwmFlush();
    const POINT center{(area.left + area.right) / 2, (area.top + area.bottom) / 2};
    const HWND source = GetAncestor(WindowFromPoint(center), GA_ROOT);
    if (!source || owns(source) ||
        (source != GetForegroundWindow() && !SetForegroundWindow(source))) {
        restoreMini(L"请在同一个阅读窗口内框选", true);
        return;
    }
    choosing_ = false;
    regionJob_ = controller_->beginRegion(source, area);
    SetTimer(hwnd_, kRegionTimer, 260, nullptr);
}

void Popup::showToast(const std::wstring& message) {
    ShowWindow(editTarget_, SW_HIDE);
    ShowWindow(editContext_, SW_HIDE);
    toast_ = message;
    screen_ = Screen::Toast;
    resetLeave();
    HDC dc = GetDC(hwnd_);
    const Layout L = computeLayout(dc);
    ReleaseDC(hwnd_, dc);
    placeNearCursor(L.width, L.height);
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetTimer(hwnd_, kToastTimer, 1500, nullptr);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Popup::openManual(const std::wstring& selected, const std::wstring& context,
                       const std::wstring& hint) {
    openMiniWindow(selected, context, hint, false);
}

void Popup::openMini(bool prefillPending) {
    openMiniWindow(L"", L"", L"", prefillPending);
}

// 迷你查词's keyboard: the input row owns it. Called before a key is read, and when the window
// first appears (immediately, or after the 划词带入 read answered — see openMiniWindow).
void Popup::takeMiniFocus() {
    if (!hwnd_) return;
    KillTimer(hwnd_, kMiniFocusTimer);
    if (!owns(GetForegroundWindow())) anchorWindow_ = GetForegroundWindow();
    SetForegroundWindow(hwnd_);
    if (editTarget_) SetFocus(editTarget_);
}

void Popup::openMiniWindow(const std::wstring& selected, const std::wstring& context,
                           const std::wstring& hint, bool deferFocus) {
    if (!hwnd_) return;
    const bool wasMini = visible() && miniMode_;
    KillTimer(hwnd_, kRegionTimer);
    picker_.dismiss();
    choosing_ = false;
    regionJob_ = 0;
    stopSpeaking();
    saved_ = false;
    haveSnapshot_ = false;
    menuOpen_ = false;
    if (screen_ == Screen::Toast) KillTimer(hwnd_, kToastTimer);
    setMiniMode(true);
    screen_ = Screen::Mini;
    resetLeave();
    manualError_ = false;
    // Only a real notice (capture issue / validation error) is shown; an empty hint means no
    // instruction line under the input row.
    manualHint_ = hint;
    if (!wasMini) {
        // The size the user dragged the mini window to last time (miniWidth / miniHeight) —
        // never the floating window's pair. The window first appears near the pointer and is
        // clamped into the work area, so it never covers the screen.
        int width = 0, height = 0;
        loadMiniSize(&width, &height);
        applySize(width, height);
    }
    fillInput(selected, context);
    HDC dc = GetDC(hwnd_);
    const Layout L = computeLayout(dc);
    ReleaseDC(hwnd_, dc);
    syncEditVisibility(L);
    if (!wasMini) {
        placeNearCursor(L.width, L.height);
        if (deferFocus) {
            // The 划词带入 read is still running on the worker thread and needs the focus to
            // still be in the window that owns the selection: show the box without taking the
            // keyboard, and take it when the read answers (or when the fallback fires).
            ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            SetTimer(hwnd_, kMiniFocusTimer, kMiniFocusDelayMs, nullptr);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        ShowWindow(hwnd_, SW_SHOW);
    } else {
        resizeTo(L.width, L.height, false);
    }
    // The mini window is a typing window: it takes the keyboard focus, unlike the result
    // window that shows and works without stealing it.
    takeMiniFocus();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Popup::hide() {
    if (screen_ == Screen::Hidden) return;
    KillTimer(hwnd_, kRegionTimer);
    picker_.dismiss();
    choosing_ = false;
    if (regionJob_ && controller_ && controller_->currentId() == regionJob_) controller_->cancel();
    regionJob_ = 0;
    stopSpeaking();                         // a closed window must not keep talking
    KillTimer(hwnd_, kToastTimer);
    KillTimer(hwnd_, kNoticeTimer);
    KillTimer(hwnd_, kHintTimer);
    KillTimer(hwnd_, kLeaveTimer);
    KillTimer(hwnd_, kMiniFocusTimer);
    endMove();
    if (resizing_) {                        // a hide in the middle of a drag: drop the capture
        resizing_ = false;
        if (GetCapture() == hwnd_) ReleaseCapture();
    }
    notice_.clear();
    screen_ = Screen::Hidden;
    hoverCmd_ = CmdNone;
    pressedCmd_ = CmdNone;
    hintCmd_ = CmdNone;
    menuOpen_ = false;
    scrollY_ = 0;
    manualHint_.clear();
    miniContextOpen_ = false;
    probeInput_.clear();
    setMiniMode(false);                     // the next show picks its own size again
    resetLeave();                           // the next show starts with "the cursor is outside"
    ShowWindow(editTarget_, SW_HIDE);
    ShowWindow(editContext_, SW_HIDE);
    ShowWindow(hwnd_, SW_HIDE);
}

void Popup::onForegroundChanged(HWND foreground) {
    if (screen_ == Screen::Hidden || pinned_) return;
    if (owns(foreground)) return;
    if (foreground == anchorWindow_) return;
    // 迷你查词 is a typing window: another window coming to the front (a browser, the settings
    // page, the model being asked) never closes it. Only Esc, ✕ and the hotkey itself do.
    if (miniForm()) return;
    const bool wasResult = screen_ == Screen::Result;
    const bool busy = phase_ == Phase::Querying || phase_ == Phase::LoadingModel;
    hide();
    if (wasResult && busy && controller_) controller_->cancel();
}
void Popup::onUpdate(const Update& u) {
    if (!controller_ || u.id != controller_->currentId()) return;
    switch (u.kind) {
    case UpdateKind::Capture:
        if (u.ocr && (u.issue == Issue::Empty || u.issue == Issue::Unsupported || u.issue == Issue::Timeout)) {
            offerOcrDraft(u.snapshot, u.issue);
            return;
        }
        if (u.issue == Issue::UntrustedDocument || u.issue == Issue::Unsupported)
            openManual(u.snapshot.selected, u.snapshot.context, std::wstring(describe(u.issue)));
        else showToast(std::wstring(describe(u.issue)));
        return;
    case UpdateKind::Begin: {
        if (screen_ == Screen::Toast) KillTimer(hwnd_, kToastTimer);
        // 迷你查词 keeps a result in its own window (input row on top, answer below); anything
        // that comes with an anchor belongs to the floating window beside the selection.
        const bool mini = miniMode_ && !u.hasAnchor;
        setMiniMode(mini);
        ocrSource_ = u.ocr;
        manualHint_.clear();
        manualError_ = false;
        stopSpeaking();
        snapshot_ = u.snapshot;
        haveSnapshot_ = true;
        lastRecordedKey_.clear();
        body_.clear(); error_.clear(); notice_.clear();
        totalMs_ = -1; firstMs_ = -1; tokens_ = -1;
        scrollY_ = 0; contextOpen_ = false;
        saved_ = false; cacheHit_ = false; menuOpen_ = false; hintCmd_ = CmdNone;
        phase_ = Phase::Querying;
        refreshDictionary();
        screen_ = Screen::Result;
        // A new result window starts with "the cursor has not been inside yet", so it never
        // closes on its own while the cursor is still sitting on the selected text.
        resetLeave();
        anchor_ = u.anchor; hasAnchor_ = u.hasAnchor;
        HDC dc = GetDC(hwnd_);
        const Layout L = computeLayout(dc);
        ReleaseDC(hwnd_, dc);
        syncEditVisibility(L);
        if (u.hasAnchor) {
            placeBeside(anchor_, L.width, L.height);
        } else if (mini) {
            // The mini window stays exactly where the user put it and never jumps.
            resizeTo(L.width, L.height, false);
            InvalidateRect(hwnd_, nullptr, FALSE);
            maybeAutoSpeak();
            return;
        } else {
            resizeTo(L.width, L.height, false);
            ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        }
        if (!owns(GetForegroundWindow())) anchorWindow_ = GetForegroundWindow();
        InvalidateRect(hwnd_, nullptr, FALSE);
        // 一查词就朗读: start reading the word as soon as the answer appears. 点击朗读 never
        // speaks on its own; sentence / reading modes never read a whole passage.
        maybeAutoSpeak();
        return;
    }
    case UpdateKind::Region: {
        if (!regionJob_ || regionJob_ != u.id || !miniVisible()) return;
        regionJob_ = 0;
        if (u.issue == Issue::Ok && !u.snapshot.selected.empty()) {
            openManual(u.snapshot.selected, L"", L"框选结果已填入，核对后按 Enter 查询");
            ShowWindow(hwnd_, SW_SHOW);
            takeMiniFocus();
            SendMessageW(editTarget_, EM_SETSEL, 0, -1);
        } else {
            const wchar_t* hint = u.issue == Issue::Switched ? L"请在同一个阅读窗口内框选" :
                u.issue == Issue::Protected ? L"此区域受保护，未识别" :
                u.issue == Issue::Timeout ? L"识别超时，请缩小选区或直接输入" :
                u.issue == Issue::TooLong ? L"文字过长，请分段框选" :
                u.issue == Issue::Unsupported ? L"无法识别此区域，请直接输入" :
                L"未识别到英文，请重新框选或直接输入";
            restoreMini(hint, u.issue != Issue::Switched);
        }
        return;
    }
    case UpdateKind::MiniPrefill: {
        if (pickingRegion()) return;
        // 划词带入: fills the input row of an empty mini window and nothing else — what the
        // user already typed is never overwritten. Whatever the read found, the window now
        // takes the keyboard, so the very next keystroke lands in the input row.
        if (screen_ != Screen::Mini) return;
        if (u.issue == Issue::Ok && inputEmpty()) {
            std::wstring context = u.snapshot.level == Level::None
                                       ? u.snapshot.context
                                       : std::wstring(sentenceView(u.snapshot));
            // Only a real sentence around the selection is worth the second box: an edit
            // field's "context" is the selection itself.
            if (context.size() <= u.snapshot.selected.size()) context.clear();
            fillInput(u.snapshot.selected, context);
        }
        takeMiniFocus();
        refresh();
        return;
    }
    case UpdateKind::Delta:
        if (phase_ == Phase::LoadingModel) phase_ = Phase::Querying;
        notice_.clear();
        body_ += u.text;
        syncChineseTerm(true);
        // WM_PAINT measures the fixed viewport. Coalesce queued tokens instead of
        // resizing the popup, moving both edits and measuring twice for every token.
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    case UpdateKind::Phase:
        if (u.phase == Phase::LoadingModel || u.phase == Phase::Querying) {
            phase_ = u.phase;
            refresh();
            return;
        }
        phase_ = u.phase;
        syncChineseTerm(true);
        totalMs_ = u.totalMs; firstMs_ = u.firstMs; tokens_ = u.outputTokens;
        if (u.phase == Phase::Error || u.phase == Phase::NeedsLoad) error_ = u.message;
        if (u.phase == Phase::Done) cacheHit_ = u.cacheHit;
        if (u.phase == Phase::Done && haveSnapshot_ && store_ && !body_.empty()) {
            try {
                // One successful lookup is enough to fold the 怎么用 card away, whatever
                // the history / cache switches say.
                if (store_->markLookedUp() && dataChanged_) dataChanged_();
                storage::HistoryEntry entry;
                entry.mode = modeKey(snapshot_.mode);
                entry.selected = utf8(snapshot_.selected);
                entry.context = snapshot_.level == Level::None ? std::string() : utf8(snapshot_.context);
                entry.answer = utf8(body_);
                const std::string key = entry.mode + "\x1f" + entry.selected + "\x1f" +
                                        std::to_string(snapshot_.span.start) + "\x1f" + entry.answer;
                if (key != lastRecordedKey_ && store_->recordHistory(std::move(entry))) {
                    lastRecordedKey_ = key;
                    if (dataChanged_) dataChanged_();
                }
            } catch (...) {}
        }
        refresh();
        return;
    }
}

// ---------- test support (only reachable with READING_ASSISTANT_TEST_HOOK=1) ----------

void Popup::testInject(int scenario) {
    if (!testHook_) return;
    snapshot_ = Snapshot{};
    haveSnapshot_ = false;
    body_.clear(); error_.clear(); notice_.clear();
    totalMs_ = -1; firstMs_ = -1; tokens_ = -1;
    phase_ = Phase::Done;
    saved_ = cacheHit_ = menuOpen_ = contextOpen_ = pinned_ = false;
    miniContextOpen_ = manualError_ = false;
    manualHint_.clear();
    hintCmd_ = hoverCmd_ = pressedCmd_ = CmdNone;
    scrollY_ = 0;
    probeInput_.clear();
    setMiniMode(false);
    screen_ = Screen::Result;
    resetLeave();

    const std::wstring tryingContext = L"The plan looked simple. She found his attitude rather trying. Nobody argued.";
    if (scenario == 15) {
        auto draft = manual(L"ducl", L"She saw him duck as a ducl flew past.");
        offerOcrDraft(draft.snapshot, Issue::Empty);
        return;
    }
    if (scenario == 10) {                  // 迷你查词 input state, filled in (the old form's slot)
        setMiniMode(true);
        screen_ = Screen::Mini;
        manualError_ = false;
        manualHint_.clear();
        snapshot_.selected = L"trying";
        snapshot_.context = tryingContext;
        if (hwnd_) {
            fillInput(L"trying", tryingContext);
            HDC dc = GetDC(hwnd_);
            const Layout L = computeLayout(dc);
            ReleaseDC(hwnd_, dc);
            syncEditVisibility(L);
            resizeTo(L.width, L.height, false);
            clampIntoWorkArea(L.width, L.height);
            ShowWindow(hwnd_, SW_SHOW);
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            SetForegroundWindow(hwnd_);
            SetFocus(editTarget_);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }
    if (scenario == 13) {                  // 迷你查词 empty input state with 最近查词
        setMiniMode(true);
        screen_ = Screen::Mini;
        recent_ = {L"trying", L"posthumous", L"for granted", L"contribution", L"granted"};
        if (hwnd_) {
            SetWindowTextW(editTarget_, L"");
            SetWindowTextW(editContext_, L"");
            HDC dc = GetDC(hwnd_);
            const Layout L = computeLayout(dc);
            ReleaseDC(hwnd_, dc);
            syncEditVisibility(L);
            resizeTo(L.width, L.height, false);
            clampIntoWorkArea(L.width, L.height);
            ShowWindow(hwnd_, SW_SHOW);
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            SetForegroundWindow(hwnd_);
            SetFocus(editTarget_);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }
    const std::wstring handleContext = L"The door was locked. She turned the handle slowly. Nobody answered.";
    const std::wstring posthumousContext =
        L"He is not a historian. He studies the posthumous influence of Marx. That is all.";
    Selection pick{};
    switch (scenario) {
    case 16:  // same answer under the mini input row
        setMiniMode(true);
        [[fallthrough]];
    case 1:   // word, done
        pick = manual(L"trying", tryingContext);
        body_ = L"词性：adj.\n本句义：令人心烦的，难相处的\n"
                L"用法：find sth trying（觉得某事令人心烦）\n"
                L"整句：她发现他的态度相当令人心烦。";
        totalMs_ = 710;
        break;
    case 2:   // sentence, done
        pick = manual(L"She turned the handle slowly.", L"She turned the handle slowly.");
        body_ = L"译文：她慢慢地转动了门把手。\n"
                L"主干：She turned the handle\n"
                L"修饰：- slowly 修饰 turned，写出动作的节奏，暗示迟疑与试探\n"
                L"难点：turned 在这里是及物动词，the handle 是它的宾语";
        totalMs_ = 1180;
        break;
    case 3:   // generating
        pick = manual(L"posthumous", posthumousContext);
        phase_ = Phase::Querying;
        body_ = L"词性：adj.\n本句义：死后产生的，指马克思的思想在作者去世之后";
        break;
    case 4:   // error
        pick = manual(L"bank", L"She sat on the bank and watched the current.");
        phase_ = Phase::Error;
        error_ = L"推理服务响应超时（30 s）。请重试，或先确认模型已加载。";
        break;
    case 5:   // saved
        pick = manual(L"trying", tryingContext);
        body_ = L"词性：adj.\n本句义：令人心烦的，难相处的\n"
                L"用法：find sth trying（觉得某事令人心烦）\n"
                L"整句：她发现他的态度相当令人心烦。";
        totalMs_ = 710;
        saved_ = true;
        break;
    case 6:   // model not loaded
        pick = manual(L"trying", tryingContext);
        phase_ = Phase::NeedsLoad;
        break;
    case 7:   // truncated, long answer
        pick = manual(L"She turned the handle slowly.", L"She turned the handle slowly.");
        phase_ = Phase::Truncated;
        body_ = L"译文：她慢慢地转动了门把手。\n"
                L"主干：She turned the handle\n"
                L"修饰：- slowly 修饰 turned，写出动作的节奏，暗示迟疑与试探";
        totalMs_ = 4200;
        break;
    case 8:   // context preview open + cache hit
        pick = manual(L"trying", tryingContext);
        body_ = L"词性：adj.\n本句义：令人心烦的，难相处的\n"
                L"用法：find sth trying（觉得某事令人心烦）\n"
                L"整句：她发现他的态度相当令人心烦。";
        totalMs_ = 0;
        contextOpen_ = true;
        cacheHit_ = true;
        break;
    case 9:   // pinned + phrase
        pick = manual(L"for granted", L"He took her silence for granted.");
        body_ = L"想当然地认为，把……视为理所当然。这里指他把她的沉默当成默许，语气带责备。";
        totalMs_ = 940;
        pinned_ = true;
        break;
    case 11:  // word with a long 词典 entry (词组 + 派生词), for the dictionary screenshots
        pick = manual(L"contribution",
                      L"Every resident made a contribution to the fund. Nobody refused.");
        body_ = L"词性：n.\n本句义：捐款，捐献\n"
                L"用法：make a contribution to（对……作出贡献）\n"
                L"整句：每个居民都为此项基金捐了款。";
        totalMs_ = 640;
        break;
    case 12:  // 优词 词源 entry with three numbered senses (the word in the user's report)
        pick = manual(L"posthumous", posthumousContext);
        body_ = L"词性：adj.\n本句义：死后产生的，指马克思的思想在作者去世之后\n"
                L"用法：a posthumous award（死后追授的奖）\n"
                L"整句：他研究的是马克思死后产生的影响。";
        totalMs_ = 780;
        break;
    case 14:  // 中文查外语: the Chinese query, the English word in the answer's 英文 row
        pick = manual(L"贡献", L"");
        body_ = L"英文：contribution\n"
                L"释义：贡献；捐款\n"
                L"例句：Every resident made a contribution to the fund.（每个居民都为此项基金捐了款。）";
        totalMs_ = 640;
        break;
    default:
        return;
    }
    if (!pick) return;
    snapshot_ = pick.snapshot;
    haveSnapshot_ = true;
    refreshDictionary();
    if (hwnd_) {
        HDC dc = GetDC(hwnd_);
        const Layout L = computeLayout(dc);
        ReleaseDC(hwnd_, dc);
        syncEditVisibility(L);
        resizeTo(L.width, L.height, false);
        clampIntoWorkArea(L.width, L.height);
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void Popup::testOpenMenu(bool open) {
    if (!testHook_) return;
    menuOpen_ = open;
}

void Popup::testOpenManual(const std::wstring& selected, const std::wstring& context,
                           const std::wstring& hint) {
    if (!testHook_) return;
    snapshot_ = Snapshot{};
    haveSnapshot_ = false;
    body_.clear(); error_.clear(); notice_.clear(); toast_.clear();
    manualError_ = !hint.empty();
    manualHint_ = hint;
    menuOpen_ = contextOpen_ = pinned_ = false;
    hoverCmd_ = pressedCmd_ = hintCmd_ = CmdNone;
    // 迷你查词 input state (the two-field form it replaces is gone): the two fields are the
    // EDIT children, so without a window the probe checks the geometry and the notice only.
    setMiniMode(true);
    screen_ = Screen::Mini;
    miniContextOpen_ = !trimBlanks(context).empty();
    probeInput_ = selected;
    resetLeave();
    snapshot_.selected = selected;
    snapshot_.context = context;
}

void Popup::testRememberLookup(const std::wstring& word) {
    if (!testHook_) return;
    rememberLookup(word);
    if (hwnd_) refresh();
}

void Popup::testSetAnswer(const std::wstring& body) {
    if (!testHook_) return;
    body_ = body;
    phase_ = Phase::Done;
    if (screen_ == Screen::Mini) {
        // An answer arrived in the mini window: same window, input row on top, result below.
        screen_ = Screen::Result;
        haveSnapshot_ = true;
        saved_ = false;
    }
    syncChineseTerm(false);
    if (hwnd_) refresh();
}

void Popup::testSetMode(Mode mode) {
    if (!testHook_) return;
    snapshot_.mode = mode;
    if (hwnd_) refresh();
}

Popup::ProbeLayout Popup::testLayout(int logicalWidth, int logicalHeight) {
    ProbeLayout out;
    if (!testHook_) return out;
    if (!fontBody_) createFonts();
    // A probe can ask for another size without keeping it: the layout is pure geometry.
    const int savedW = sizeW_, savedH = sizeH_;
    if (logicalWidth > 0) sizeW_ = logicalWidth;
    if (logicalHeight > 0) sizeH_ = logicalHeight;
    HDC dc = GetDC(nullptr);
    if (!dc) { sizeW_ = savedW; sizeH_ = savedH; return out; }
    const Layout L = computeLayout(dc);
    ReleaseDC(nullptr, dc);
    sizeW_ = savedW; sizeH_ = savedH;
    out.width = L.width;
    out.height = L.height;
    out.titleRow = L.titleRow;
    out.chipRow = L.chipRow;
    out.body = L.body;
    out.meta = L.meta;
    out.footer = L.footer;
    out.divider = L.footerDivider;
    out.editTarget = L.editTarget;
    out.editContext = L.editContext;
    out.title = L.title;
    out.phonRow = L.phonRow;
    out.miniRow = L.miniRow;
    out.miniSearch = L.miniSearch;
    out.miniPrompt = L.miniPrompt;
    out.prompt = L.prompt;
    out.mini = miniMode_ || screen_ == Screen::Mini;
    for (int i = 0; i < 2; ++i) {
        out.accent[i] = L.accent[i];
        out.ipa[i] = L.accentIpa[i];
    }
    out.hint = L.manualHint;
    for (const auto& hit : L.hits)
        out.hits.push_back({hit.cmd, hit.r, hit.label, hit.enabled, hit.primary});
    for (const auto& block : L.blocks) {
        if (block.kind == BlockBody) {
            out.rows.push_back({block.style, block.label, block.text, block.r.top, block.r.bottom,
                                block.labelR.right, block.textR.left});
        } else if (block.kind == BlockDictTitle) {
            out.dict.push_back({0, block.text, block.r.top, block.r.bottom, 0, 0, 0, 0, 0});
        } else if (block.kind == BlockDictLine && dictArea_ && block.index >= 0 &&
                   block.index < int(dictArea_->lines.size())) {
            // One display line of a 词典 entry: text with the runs joined, the indent it was
            // drawn at, the block kind it came from and the style of its first run.
            const DictLine& line = dictArea_->lines[block.index];
            std::wstring text = line.number.empty() ? std::wstring() : line.number + L" ";
            for (const auto& run : line.runs) text += run.text;
            const bool haveRun = !line.runs.empty();
            out.dict.push_back({1, std::move(text), block.r.top, block.r.bottom, line.kind,
                                line.level, line.textX,
                                haveRun && line.runs.front().bold ? 1 : 0,
                                haveRun ? int(line.runs.front().tone) : 0});
        }
    }
    return out;
}

void Popup::testResize(int logicalWidth, int logicalHeight) {
    if (!testHook_) return;
    applySize(logicalWidth, logicalHeight);
    if (hwnd_) refresh();
}

void Popup::testSetPinned(bool pinned) {
    if (!testHook_) return;
    pinned_ = pinned;
    if (hwnd_) refresh();
}

Popup::LeaveResult Popup::testLeave(LeaveEvent event) {
    if (!testHook_) return LeaveIdle;
    // Mirrors the window path: the grace timer firing is what closes the window.
    const LeaveResult result = feedLeave(event);
    if (result == LeaveHide) hideFromLeave();
    return result;
}

void Popup::testAutoSpeak() {
    if (!testHook_) return;
    maybeAutoSpeak();
}

void Popup::testCommand(int cmd) {
    if (!testHook_) return;
    execute(cmd);
}

// ---------- window procedures ----------

LRESULT CALLBACK Popup::editProc(HWND h, UINT msg, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR ref) {
    auto* self = reinterpret_cast<Popup*>(ref);
    if (msg == WM_PAINT && h == self->editTarget_ && !GetWindowTextLengthW(h) && !imeComposing(h)) {
        const LRESULT result = DefSubclassProc(h, msg, w, l);
        HDC dc = GetDC(h);
        RECT r{};
        GetClientRect(h, &r);
        r.left += self->sc(11);
        self->drawText(dc, self->fontBody_, kMiniPrompt, r, self->theme_.muted,
                       DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        ReleaseDC(h, dc);
        return result;
    }
    if (msg == WM_KEYDOWN) {
        // An asynchronous result can retire this editor while a key is queued.
        if (!IsWindowVisible(h)) return 0;
        if (imeComposing(h)) return DefSubclassProc(h, msg, w, l);
        if (w == VK_ESCAPE) {
            if (self->editingTitle_) self->cancelEdit();
            else self->hide();
            return 0;
        }
        const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        // 迷你查词: Enter submits, except while an input method is composing a word — then the
        // key belongs to the candidate list and is passed on untouched.
        if (ctrl && w == 'A') {
            SendMessageW(h, EM_SETSEL, 0, -1);
            return 0;
        }
        if (miniSubmitKey(UINT(w), ctrl, h == self->editTarget_, false)) {
            if (l & (1LL << 30)) return 0;
            self->execute(CmdRun);      // Ctrl+Enter in either field, plain Enter in the input row
            return 0;
        }
    }
    if (msg == WM_CHAR && (w == 1 || w == 27 || (w == 13 && h == self->editTarget_))) return 0;
    // The field frame belongs to the popup, so focus moving between the two edits repaints it.
    if ((msg == WM_SETFOCUS || msg == WM_KILLFOCUS) && self && self->hwnd_)
        InvalidateRect(self->hwnd_, nullptr, FALSE);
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
    case WM_COMMAND:
        if (LOWORD(w) == kEditContextId && HIWORD(w) == EN_CHANGE && ocrDraft_ && !writingOcrContext_) {
            ocrDraft_.reset();
            manualHint_ = L"已手动编辑原句，改词时不再自动替换";
            manualError_ = false;
            refresh();
        }
        if (LOWORD(w) == kEditTargetId && HIWORD(w) == EN_CHANGE) {
            InvalidateRect(editTarget_, nullptr, TRUE);
            if (ocrDraft_) syncOcrContext();
            if (editingTitle_) {
                notice_.clear();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            if (miniForm() && manualError_) {
                manualHint_.clear();
                manualError_ = false;
                refresh();
            }
        }
        break;
    case WM_CTLCOLOREDIT: {
        // The two manual-query edits are native controls: their background and text colour
        // come from here (no white system field on the dark popup).
        HDC dc = reinterpret_cast<HDC>(w);
        const ManualPalette palette = manualPalette(theme_.dark);
        if (fieldBrush_ && fieldBrushColor_ != palette.fill) {
            DeleteObject(fieldBrush_);
            fieldBrush_ = nullptr;
        }
        if (!fieldBrush_) {
            fieldBrush_ = CreateSolidBrush(palette.fill);
            fieldBrushColor_ = palette.fill;
        }
        SetBkColor(dc, palette.fill);
        SetTextColor(dc, palette.ink);
        return reinterpret_cast<LRESULT>(fieldBrush_);
    }
    case WM_APP + 30:
        if (testHook_) execute(int(w));
        return 0;
    case WM_APP + 31:
        if (testHook_) testInject(int(w));
        return 0;
    // Test hook only: resize to (w, l) logical px through the same clamp a mouse drag uses.
    case WM_APP + 32:
        if (testHook_) testResize(int(w), int(l));
        return 0;
    case RegionPicker::finished:
        finishRegion(static_cast<RegionPicker::Result>(w));
        return 0;
    case WM_APP_UPDATE: {
        const auto* update = reinterpret_cast<Update*>(l);
        if (update) { onUpdate(*update); delete update; }
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (moving_) {
            if (!(w & MK_LBUTTON)) return 0;
            POINT cursor{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ClientToScreen(hwnd_, &cursor);
            SetWindowPos(hwnd_, nullptr, cursor.x - moveGrip_.x, cursor.y - moveGrip_.y,
                         0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        if (resizing_) { updateResize(); return 0; }   // the capture feeds the drag
        POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        const Hit* hit = hitAt(pt);
        const int cmd = hit ? hit->cmd : int(CmdNone);
        if (cmd != hoverCmd_) {
            hoverCmd_ = cmd;
            // The two reading modes explain themselves after a short hover.
            KillTimer(hwnd_, kHintTimer);
            if (hintCmd_ != CmdNone && modeChipHint(cmd).empty()) hintCmd_ = CmdNone;
            if (!modeChipHint(cmd).empty()) SetTimer(hwnd_, kHintTimer, kHintDelayMs, nullptr);
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        if (!trackingMouse_) {
            trackingMouse_ = true;
            TRACKMOUSEEVENT track{sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&track);
        }
        // From here on the window may close when the cursor leaves it (never while pinned).
        feedLeave(LeaveEnter);
        return 0;
    }
    case WM_MOUSELEAVE:
        trackingMouse_ = false;
        KillTimer(hwnd_, kHintTimer);
        if (hoverCmd_ || hintCmd_) {
            hoverCmd_ = CmdNone;
            hintCmd_ = CmdNone;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        // Arms the grace timer: the window closes ~400 ms later unless the cursor comes back.
        feedLeave(LeaveLeave);
        return 0;
    case WM_SETCURSOR:
        if (LOWORD(l) == HTCLIENT) {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(hwnd_, &pt);
            const bool hit = hitAt(pt) != nullptr;
            const int edge = resizing_ ? resizeEdge_ : (hit ? EdgeNone : resizeEdgeAt(pt));
            if (edge) {
                const wchar_t* id = edge == (EdgeRight | EdgeBottom) ? IDC_SIZENWSE
                                  : edge == EdgeRight ? IDC_SIZEWE : IDC_SIZENS;
                SetCursor(LoadCursorW(nullptr, id));
            } else {
                SetCursor(LoadCursorW(nullptr, hit ? IDC_HAND : canMoveAt(pt) ? IDC_SIZEALL : IDC_ARROW));
            }
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN: {
        const POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if (resizing_) return 0;
        if (!hitAt(pt)) {
            // No button lives in the edge bands: this press starts a resize drag instead.
            const int edge = resizeEdgeAt(pt);
            if (edge) { beginResize(edge, pt); return 0; }
        }
        onClick(pt);
        return 0;
    }
    case WM_CANCELMODE:
        endMove();
        break;
    case WM_LBUTTONUP:
        if (moving_) { endMove(); return 0; }
        if (resizing_) { endResize(); return 0; }
        if (pressedCmd_) { pressedCmd_ = CmdNone; InvalidateRect(hwnd_, nullptr, FALSE); }
        return 0;
    case WM_CAPTURECHANGED:
        endMove();
        if (resizing_ && reinterpret_cast<HWND>(l) != hwnd_) endResize();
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
        if (screen_ == Screen::Mini) {
            // The EDIT child has the focus in the mini window; this path only matters while the
            // window itself does.
            if (w == VK_ESCAPE) { hide(); return 0; }
            if (w == VK_RETURN) { execute(CmdRun); return 0; }
            break;
        }
        if (screen_ == Screen::Result) {
            if ((GetKeyState(VK_CONTROL) & 0x8000) && (w == 'C' || w == 'c')) {
                execute(CmdCopy);
                return 0;
            }
            switch (w) {
            case VK_F2: editTitle(); return 0;
            case VK_ESCAPE:
                if (editingTitle_) { cancelEdit(); return 0; }
                if (menuOpen_) { closeMenu(); return 0; }
                hide();
                return 0;
            case VK_UP: scrollBy(-sc(36)); return 0;
            case VK_DOWN: scrollBy(sc(36)); return 0;
            case VK_PRIOR: scrollBy(-bodyVisibleH_ + sc(30)); return 0;
            case VK_NEXT: scrollBy(bodyVisibleH_ - sc(30)); return 0;
            case VK_HOME: scrollBy(-bodyContentH_); return 0;
            case VK_END: scrollBy(bodyContentH_); return 0;
            }
        }
        break;
    case WM_CHAR:
        // Ctrl+C also arrives as 0x03 when the popup itself owns the focus.
        if (screen_ == Screen::Result && w == 3) { execute(CmdCopy); return 0; }
        break;
    case WM_MOUSEACTIVATE: {
        // 迷你查词 is a typing window: a click on it activates it, so the input row keeps the
        // keyboard. The floating result window keeps its "works without stealing focus" rule.
        if (miniForm() || editingTitle_) return MA_ACTIVATE;
        if (screen_ == Screen::Toast) return MA_NOACTIVATE;
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(hwnd_, &pt);
        if (const Hit* hit = hitAt(pt)) return hit->cmd == CmdEditTitle ? MA_ACTIVATE : MA_NOACTIVATE;
        if (resizeEdgeAt(pt)) return MA_NOACTIVATE;   // an edge drag works without focus too
        return MA_ACTIVATE;
    }
    case WM_ACTIVATE: {
        const bool active = LOWORD(w) != WA_INACTIVE;
        if (active) anchorWindow_ = nullptr;
        if (!active) {
            // 迷你查词 closes on Esc, ✕ or the hotkey only: the user keeps typing in it while
            // another window (a browser, the settings page) is in front.
            if (miniForm()) return 0;
            if (screen_ == Screen::Result && !pinned_) {
                hide();
                if (controller_) controller_->cancel();
            }
        }
        return 0;
    }
    case WM_TIMER:
        if (w == kRegionTimer) {
            if (!regionJob_) { KillTimer(hwnd_, kRegionTimer); return 0; }
            if (!controller_ || regionJob_ != controller_->currentId()) {
                // The hub may have replaced this OCR job with a different lookup.
                restoreMini(nullptr, false);
            } else if (!picker_.active()) {
                picker_.showProgress(instance_);
            }
            return 0;
        }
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
        if (w == kHintTimer) {
            KillTimer(hwnd_, kHintTimer);
            if (!modeChipHint(hoverCmd_).empty() && hintCmd_ != hoverCmd_) {
                hintCmd_ = hoverCmd_;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }
        if (w == kLeaveTimer) {
            KillTimer(hwnd_, kLeaveTimer);
            if (feedLeave(LeaveGrace) == LeaveHide) {
                // The cursor can come back between the leave and this tick: only a cursor that
                // really is outside the window closes it.
                POINT cursor{};
                GetCursorPos(&cursor);
                RECT window{};
                GetWindowRect(hwnd_, &window);
                if (!PtInRect(&window, cursor)) hideFromLeave();
            }
            return 0;
        }
        if (w == kMiniFocusTimer) {
            // 划词带入 did not answer in time (no selection, or a provider that took long):
            // the input row takes the keyboard anyway, so typing works from here on.
            KillTimer(hwnd_, kMiniFocusTimer);
            if (screen_ == Screen::Mini) takeMiniFocus();
            return 0;
        }
        break;
    case WM_DPICHANGED: {
        dpi_ = HIWORD(w);
        createFonts();
        SendMessageW(editTarget_, WM_SETFONT, WPARAM(fontBody_), TRUE);
        SendMessageW(editContext_, WM_SETFONT, WPARAM(fontBody_), TRUE);
        for (HWND edit : {editTarget_, editContext_})
            SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                         MAKELPARAM(sc(8), sc(8)));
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
