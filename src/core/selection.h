#pragma once
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace reader {
using Text = std::wstring;
using View = std::wstring_view;
enum class Mode { Word, Phrase, Sentence, Nuance, Concept };
enum class Level { None, Sentence, Full };
enum class Issue { Ok, Empty, Unsupported, Protected, Multiple, Switched, Timeout,
                   TooLong, Ambiguous, Mismatch, InvalidText, UntrustedDocument };
struct Span {
    size_t start{}, end{}; // UTF-16 code units, end exclusive.
    bool operator==(const Span&) const = default;
};
struct Snapshot {
    Text selected, context;
    Span span;
    Level level{Level::None};
    Mode mode{Mode::Word};
    // When level == Full, the current sentence inside context (UTF-16, end exclusive).
    Span sentence{};
    bool aligned() const;
    bool operator==(const Snapshot&) const = default;
};
// The sentence that holds the selection: a slice of context when Full, context itself otherwise.
inline View sentenceView(const Snapshot& s) {
    if (s.level == Level::Full && s.sentence.start <= s.sentence.end &&
        s.sentence.end <= s.context.size())
        return View(s.context).substr(s.sentence.start, s.sentence.end - s.sentence.start);
    return View(s.context);
}
struct Selection {
    Issue issue{Issue::Empty};
    Snapshot snapshot{};
    explicit operator bool() const { return issue == Issue::Ok; }
};

// Conservative UTF-8 budgets leave space for the fixed prompt, tags, and generation.
inline constexpr size_t maxSelectedBytes = 1024;
inline constexpr size_t maxContextBytes = 1280;
// 悬停取词 P2: the longest dictionary phrase a hovered word may grow into ("for granted",
// "take for granted"). Windows never span more words than this.
inline constexpr int maxPhraseWords = 4;
// Consecutive whole-word slices of `context` that contain `word`, longest first (maxWords down
// to 2 words), then by ascending start index. Two words share a window only when nothing but
// spaces or tabs separates them: a line break or punctuation (", . ; : ! ? — … " “ ” ( )" …)
// ends it. A hyphenated ("self-aware") or apostrophe ("don't") token counts as one word.
std::vector<Span> phraseWindows(View context, Span word, int maxWords = maxPhraseWords);
// The whole words inside one window, as slices of `context` (data() points into `context`).
std::vector<View> phraseTokens(View context, Span window);
std::string utf8(View text);
Text fromUtf8(std::string_view text);
View trim(View text);
Mode classify(View selected);
// True when `text` holds at least one Han (CJK ideograph) character. The reader's native
// language is Chinese: such a selection is a Chinese source term looked up the other way
// round (it asks for the English equivalent instead of an English-in-context explanation),
// so every downstream step — template, labels, reading — branches on this one predicate.
bool containsHan(View text);
View describe(Issue issue);
View label(Level level);
View label(Mode mode);
Selection bare(View text);
// Only explicit corrections rewrite the selected occurrence in its original context.
Selection revise(const Snapshot& original, View input, bool keepContext);
// `modeOverride` replaces the mode classify() would pick (悬停取词 turns a word into the phrase
// the dictionary knows); span, context and alignment are computed exactly as without it.
Selection locate(View selected, View context, Span position,
                 bool leftClipped = false, bool rightClipped = false, bool surround = false,
                 std::optional<Mode> modeOverride = std::nullopt);
Selection manual(View selected, View context, std::optional<Span> explicitlyMarked = {});
} // namespace reader
