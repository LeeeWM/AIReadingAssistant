#pragma once
#include "dictionary/eudic.h"
#include "dictionary/richtext.h"
#include <windows.h>
#include <string>
#include <string_view>
#include <vector>

namespace reader::app {
// Shared 词典 renderer: the 欧路词典 index (词源 + 综合) of one word, wrapped and measured
// once per (word, content width) and then drawn block per block. The popup's 词典 area and
// the hub window's 查词 page both show this very code, so the two can never drift apart.
//
// Nothing here owns a window or a colour scheme: the host passes its palette (theme) and its
// device pixels (dpi) in, and gets back a flat list of blocks it can place anywhere (inside a
// scrolling viewport, inside a card, …).

// One display line of an entry: the runs of a wrapped rich text block, already measured, so
// painting only has to place them (no measuring per frame).
struct DictLine {
    std::vector<dictionary::RichRun> runs;
    std::vector<int> dx;             // left offset of each run, from the content column
    int x{};                         // indent of the line inside the content column
    int numberX{};                   // where a sense number is drawn (numbered senses only)
    int textX{};                     // where the text starts (after the number column)
    int gapBefore{};                 // blank space above the line
    int height{};                    // line height in device px
    int kind{};                      // dictionary::RichKind of the block it came from
    int level{};                     // indent level of that block
    std::wstring number;             // "1" of a numbered sense, empty otherwise
};

// What one 词典 entry contributes to the area, in reading order: a rule above the book, the
// book's name and its display lines. `top` / `bottom` are heights relative to the top of the
// area, in device px.
enum DictBlockKind { DictBlockRule = 0, DictBlockTitle = 1, DictBlockLine = 2 };

struct DictBlock {
    int kind{};
    int top{}, bottom{};
    std::wstring text;               // DictBlockTitle: the book's name
    int line{-1};                    // DictBlockLine: index into DictArea::lines
};

// The whole 词典 area of the current word: 词源 first, then the comprehensive book.
struct DictArea {
    int width{-1};                   // the content width it was laid out for
    unsigned builtStamp{};           // the word stamp the lines were wrapped for
    int height{};                    // total height of the area
    std::vector<DictLine> lines;     // every display line of both books
    std::vector<DictBlock> blocks;   // rule / title / line, top to bottom
};

class DictView {
public:
    DictView();
    ~DictView();
    DictView(const DictView&) = delete;
    DictView& operator=(const DictView&) = delete;

    // The device pixel ratio the entry fonts and the indents are measured with.
    void setDpi(int dpi);

    // The offline 欧路 index, opened on first use. A missing file, an unreadable file or an
    // index written by an older schema simply answers "not found": the 词典 area is not shown
    // and nothing else changes.
    dictionary::EudicIndex& index();
    // Opens the index explicitly, so a refusal can be logged once at startup. A missing file
    // is not an error: it leaves the index closed and `error` empty.
    bool open(const Text& path, std::string* error = nullptr);

    // Word of the moment: looks it up in both books, parses their rich text and drops the
    // lines wrapped for the previous word. Parsing happens here, never per frame.
    void setWord(const std::wstring& word);
    void clear();
    bool hasEntry() const;
    const dictionary::EudicLookup& entries() const { return lookup_; }
    const std::wstring& word() const { return word_; }

    // Wraps both books at `contentWidth` (cached per word + width) and lays the whole area out.
    // Returns an area with no blocks when neither book knows the word.
    const DictArea& layout(HDC dc, int contentWidth);

    // Draws one display line of an entry at (left, top): every run keeps its own font and tone
    // (bold headword, gray IPA, coloured part of speech, italic example), placed at the offsets
    // measured when the line was wrapped. `clipRight` bounds the text rect.
    void drawLine(HDC dc, const DictLine& line, int left, int top, int clipRight,
                  COLORREF ink, COLORREF muted, COLORREF pos) const;
    // Draws the book's name above its entry (the host's accent colour: it is a source, not
    // text). Measured with the same font layout() reserved the row for.
    void drawTitle(HDC dc, const std::wstring& text, const RECT& r, COLORREF accent) const;

    HFONT font(const dictionary::RichRun& run) const;
    // Colour of a run in the host's palette (词性 / gray aside / ordinary ink).
    static COLORREF runColor(const dictionary::RichRun& run, COLORREF ink, COLORREF muted,
                             COLORREF pos);
    // UTF-8 -> UTF-16 of a book's text without throwing (the caller never handles failures).
    static std::wstring wide(const std::string& text);

private:
    int sc(int v) const;
    void createFonts();
    void destroyFonts();
    int textWidth(HDC dc, HFONT font, std::wstring_view text) const;
    int lineHeight(HDC dc, HFONT font) const;
    // Blank space above the first line of a block: 词性 and phrases separate their group, an
    // example sits closer to the sense it belongs to.
    int gapBefore(dictionary::RichKind kind, bool first, dictionary::RichKind previous) const;
    void drawText(HDC dc, HFONT font, const std::wstring& text, RECT rect, COLORREF color,
                  UINT flags) const;

    dictionary::EudicIndex eudic_;
    dictionary::EudicLookup lookup_{};
    // Parsed rich text of the two books for the current word.
    std::vector<dictionary::RichBlock> blocks_[dictionary::kEudicSourceCount];
    std::wstring word_{};
    unsigned stamp_{1};              // bumped on every new word: the wrapped lines are stale
    DictArea area_{};
    int dpi_{96};
    HFONT fontBody_{}, fontBold_{}, fontItalic_{}, fontBoldItalic_{};
    HFONT fontTitle_{};              // the book's name, one size smaller than the entry
};
} // namespace reader::app
