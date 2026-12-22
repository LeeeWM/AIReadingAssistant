#include "app/popup.h"
#include <algorithm>

namespace reader::app {
namespace {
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

// Mode chips: the two reading modes are "细读" / "概念" and carry a one-line explanation.
const wchar_t* Popup::modeChipLabel(int index) {
    switch (index) {
    case 0: return L"单词";
    case 1: return L"短语";
    case 2: return L"句子";
    case 3: return L"细读";
    case 4: return L"概念";
    }
    return L"";
}

std::wstring_view Popup::modeChipHint(int cmd) {
    if (cmd == 4) return L"分析语气、反讽和言外之意";
    if (cmd == 5) return L"解释术语在本文中的含义";
    return {};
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

} // namespace reader::app
