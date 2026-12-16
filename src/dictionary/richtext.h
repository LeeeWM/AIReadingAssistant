#pragma once
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace reader::dictionary {
// The 词典 area is drawn from the rich text the import tool writes into the index
// (schema 2, see tools/import_eudic_dicts.py), not from plain text: a body is a list of
// **block lines**, one per line of the entry,
//
//     <div class="KIND" lv="N"><span class="num">1</span>text <b>bold</b> <i>italic</i></div>
//
// with KIND in head / pos / sense / eg / etym / note / phrase / deriv / text. The popup turns
// these blocks into wrapped GDI lines, so the books keep the hierarchy they were built with
// (词头 / 词性 / 编号义项 / 例句 / 词根词缀) instead of running together as plain text.
//
// Parsing never loses text: unknown tags are dropped but their content is kept, `<br>` and
// `<div>` both end a line, entities are decoded, and a body with no markup at all (plain
// text, or an entry the importer could not structure) comes out as plain blocks. That is the
// fallback that keeps an index readable even when its markup is not what this file expects.
enum class RichKind { Plain = 0, Head, Pos, Sense, Example, Etym, Note, Phrase, Deriv };

// Only three tones exist inside a body: ordinary text, an aside and a part of speech.
// The popup maps them onto its own palette (ink / muted / the 词性 colour).
enum class RichTone { Ink = 0, Muted, Pos };

struct RichRun {
    std::wstring text;
    bool bold{};
    bool italic{};
    RichTone tone{RichTone::Ink};
};

struct RichBlock {
    RichKind kind{RichKind::Plain};
    int level{};                // indent level 0..3 (phrase / derivative content)
    std::wstring number;        // "1" for a numbered sense, empty otherwise
    std::vector<RichRun> runs;
};

// Blocks of one entry, in reading order. Never throws, never returns an empty run of text
// for a non-empty body.
std::vector<RichBlock> parseRichBody(std::string_view body);
// The text of a block with its styling dropped (tests, copy to clipboard, plain fallback).
std::wstring richBlockText(const RichBlock& block);

// One display line: runs already cut to fit `width`, no leading or trailing blanks.
struct RichLine {
    std::vector<RichRun> runs;
};
// `measure(run, text)` returns the pixel width of `text` drawn with the style of `run`.
// Wrapping breaks between words and between CJK characters, and never breaks a line in
// front of closing punctuation (，。；：）」』】、！？).
using RichMeasure = std::function<int(const RichRun&, std::wstring_view)>;
std::vector<RichLine> wrapRich(const RichBlock& block, int width, const RichMeasure& measure);
} // namespace reader::dictionary
