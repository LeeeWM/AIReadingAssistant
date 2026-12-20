#include "app/dict_view.h"
#include <algorithm>
#include <string_view>

namespace reader::app {
DictView::DictView() = default;

DictView::~DictView() { destroyFonts(); }

void DictView::setDpi(int dpi) {
    if (dpi <= 0) dpi = 96;
    if (dpi == dpi_ && fontBody_) return;
    dpi_ = dpi;
    createFonts();
    area_.width = -1;                // the lines were measured at the old dpi
}

int DictView::sc(int v) const { return MulDiv(v, dpi_, 96); }

void DictView::createFonts() {
    destroyFonts();
    const auto make = [&](int px, int weight, bool italic) {
        return CreateFontW(-sc(px), 0, 0, 0, weight, italic ? TRUE : FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Microsoft YaHei UI");
    };
    // 词典 area: one size below the answer, above the meta line. The book's own emphasis is
    // kept: 词头 / 词根词缀 labels in bold, English examples in italic.
    fontBody_ = make(14, 400, false);
    fontBold_ = make(14, 600, false);
    fontItalic_ = make(14, 400, true);
    fontBoldItalic_ = make(14, 600, true);
    fontTitle_ = make(13, 600, false);
}

void DictView::destroyFonts() {
    for (HFONT* f : {&fontBody_, &fontBold_, &fontItalic_, &fontBoldItalic_, &fontTitle_}) {
        if (*f) { DeleteObject(*f); *f = nullptr; }
    }
}

dictionary::EudicIndex& DictView::index() {
    if (!eudic_.loaded()) eudic_.open(dictionary::EudicIndex::defaultPath());
    return eudic_;
}

bool DictView::open(const Text& path, std::string* error) {
    return eudic_.open(path, error);
}

std::wstring DictView::wide(const std::string& text) {
    try { return fromUtf8(text); } catch (...) { return {}; }
}

void DictView::clear() {
    lookup_ = {};
    word_.clear();
    for (auto& blocks : blocks_) blocks.clear();
    ++stamp_;                        // the wrapped lines of the last word are stale now
}

void DictView::setWord(const std::wstring& word) {
    clear();
    word_ = word;
    if (word.empty()) return;
    index();                         // opens the offline index on first use
    lookup_ = eudic_.lookup(word);
    for (int i = 0; i < dictionary::kEudicSourceCount; ++i) {
        if (!lookup_.entry[i].found) continue;
        blocks_[i] = dictionary::parseRichBody(lookup_.entry[i].body);
    }
}

bool DictView::hasEntry() const {
    for (int i = 0; i < dictionary::kEudicSourceCount; ++i) {
        const dictionary::EudicEntry& entry = lookup_.entry[i];
        if (entry.found && !entry.body.empty() && !blocks_[i].empty()) return true;
    }
    return false;
}

int DictView::textWidth(HDC dc, HFONT font, std::wstring_view text) const {
    if (text.empty()) return 0;
    const HGDIOBJ old = SelectObject(dc, font);
    SIZE size{};
    GetTextExtentPoint32W(dc, text.data(), int(text.size()), &size);
    SelectObject(dc, old);
    return int(size.cx);
}

int DictView::lineHeight(HDC dc, HFONT font) const {
    const HGDIOBJ old = SelectObject(dc, font);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    return tm.tmHeight + tm.tmExternalLeading;
}

HFONT DictView::font(const dictionary::RichRun& run) const {
    if (run.bold) return run.italic ? fontBoldItalic_ : fontBold_;
    return run.italic ? fontItalic_ : fontBody_;
}

COLORREF DictView::runColor(const dictionary::RichRun& run, COLORREF ink, COLORREF muted,
                            COLORREF pos) {
    switch (run.tone) {
    case dictionary::RichTone::Pos: return pos;
    case dictionary::RichTone::Muted: return muted;
    default: return ink;
    }
}

int DictView::gapBefore(dictionary::RichKind kind, bool first,
                        dictionary::RichKind previous) const {
    using dictionary::RichKind;
    if (first) return 0;
    switch (kind) {
    case RichKind::Head: return sc(7);
    case RichKind::Pos: return sc(8);
    case RichKind::Phrase: return sc(8);
    case RichKind::Example: return previous == RichKind::Example ? sc(7) : sc(5);
    case RichKind::Etym: return sc(5);
    case RichKind::Note: return sc(5);
    case RichKind::Deriv: return sc(3);
    case RichKind::Sense: return previous == RichKind::Example ? sc(5) : sc(3);
    case RichKind::Plain: break;
    }
    return sc(3);
}

// Wraps both books at `contentWidth` (cached per word + width) and lays the whole area out:
// a 1px rule and the book's name, then the entry as the book itself lays it out.
const DictArea& DictView::layout(HDC dc, int contentWidth) {
    if (!fontBody_) createFonts();
    if (area_.width == contentWidth && area_.builtStamp == stamp_) return area_;
    area_.width = contentWidth;
    area_.builtStamp = stamp_;
    area_.height = 0;
    area_.lines.clear();
    area_.blocks.clear();
    if (!dc) return area_;
    int cy = 0;
    for (int i = 0; i < dictionary::kEudicSourceCount; ++i) {
        const dictionary::EudicEntry& entry = lookup_.entry[i];
        if (!entry.found || entry.body.empty()) continue;
        if (blocks_[i].empty()) continue;
        const auto& blocks = blocks_[i];
        const int lineH = lineHeight(dc, fontBody_) + sc(2);
        // Numbered senses share one number column, so every definition starts at the same x.
        int numberColumn = 0;
        for (const auto& block : blocks)
            if (!block.number.empty())
                numberColumn = std::max(numberColumn,
                                        textWidth(dc, fontBold_, block.number + L"."));
        if (numberColumn > 0) numberColumn += sc(4);
        const auto measure = [&](const dictionary::RichRun& run, std::wstring_view text) {
            return textWidth(dc, font(run), text);
        };
        // Entry header: a 1px rule, then the book's own name. A book whose blocks wrap into
        // nothing at all (a body the importer could not structure) is skipped entirely, so it
        // never leaves a rule and a name with no entry under them.
        const size_t blocksBefore = area_.blocks.size();
        const int linesBefore = int(area_.lines.size());
        const int yBefore = cy;
        cy += sc(11);
        area_.blocks.push_back({DictBlockRule, cy, cy + sc(1), {}, -1});
        cy += sc(1) + sc(6);
        const std::wstring label = entry.title.empty()
            ? dictionary::eudicSourceLabel(static_cast<dictionary::EudicSource>(i))
            : wide(entry.title);
        const int titleH = lineHeight(dc, fontTitle_);
        area_.blocks.push_back({DictBlockTitle, cy, cy + titleH, label, -1});
        cy += titleH + sc(5);

        bool first = true;
        dictionary::RichKind previous = dictionary::RichKind::Plain;
        for (const auto& block : blocks) {
            int base = sc(3) + std::min(block.level, 3) * sc(10);
            if (block.kind == dictionary::RichKind::Example) base += sc(6);
            const bool numbered = block.kind == dictionary::RichKind::Sense && !block.number.empty();
            const int textX = base + (numbered ? numberColumn : 0);
            const int width = std::max(sc(60), contentWidth - textX);
            const int gap = gapBefore(block.kind, first, previous);
            const auto wrapped = dictionary::wrapRich(block, width, measure);
            first = false;
            previous = block.kind;
            bool firstLine = true;
            for (const auto& line : wrapped) {
                DictLine out;
                out.runs = line.runs;
                out.x = base;
                out.textX = textX;
                out.numberX = base;
                out.kind = int(block.kind);
                out.level = block.level;
                out.height = lineH;
                out.gapBefore = firstLine ? gap : 0;
                if (firstLine && numbered) out.number = block.number + L".";
                firstLine = false;
                int x = textX;
                out.dx.reserve(line.runs.size());
                for (const auto& run : line.runs) {
                    out.dx.push_back(x);
                    x += textWidth(dc, font(run), run.text);
                }
                cy += out.gapBefore;
                const int index = int(area_.lines.size());
                const int top = cy;
                cy += out.height;
                area_.lines.push_back(std::move(out));
                area_.blocks.push_back({DictBlockLine, top, cy, {}, index});
            }
        }
        if (int(area_.lines.size()) == linesBefore) {
            area_.blocks.resize(blocksBefore);
            cy = yBefore;
        }
    }
    area_.height = cy;
    return area_;
}

void DictView::drawText(HDC dc, HFONT font, const std::wstring& text, RECT rect, COLORREF color,
                        UINT flags) const {
    if (text.empty()) return;
    const HGDIOBJ old = SelectObject(dc, font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text.c_str(), int(text.size()), &rect, flags | DT_NOPREFIX);
    SelectObject(dc, old);
}

void DictView::drawLine(HDC dc, const DictLine& line, int left, int top, int clipRight,
                        COLORREF ink, COLORREF muted, COLORREF pos) const {
    const int bottom = top + line.height;
    if (line.kind == int(dictionary::RichKind::Example)) {
        const int x = left + line.textX - sc(8);
        const RECT rule{x, top, x + sc(1), bottom};
        const auto old = SetDCBrushColor(dc, muted);
        FillRect(dc, &rule, reinterpret_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        SetDCBrushColor(dc, old);
    }
    if (!line.number.empty())
        drawText(dc, fontBold_, line.number,
                 RECT{left + line.numberX, top, left + line.textX, bottom},
                 pos, DT_SINGLELINE | DT_VCENTER);
    for (size_t i = 0; i < line.runs.size(); ++i) {
        const dictionary::RichRun& run = line.runs[i];
        if (run.text.empty()) continue;
        const int x = left + (i < line.dx.size() ? line.dx[i] : line.textX);
        drawText(dc, font(run), run.text, RECT{x, top, clipRight, bottom},
                 runColor(run, ink, muted, pos), DT_SINGLELINE | DT_VCENTER);
    }
}

void DictView::drawTitle(HDC dc, const std::wstring& text, const RECT& r, COLORREF accent) const {
    if (text.empty()) return;
    drawText(dc, fontTitle_, text, r, accent, DT_SINGLELINE | DT_END_ELLIPSIS | DT_VCENTER);
}
} // namespace reader::app
