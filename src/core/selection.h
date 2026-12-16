#pragma once
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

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
std::string utf8(View text);
Text fromUtf8(std::string_view text);
View trim(View text);
Mode classify(View selected);
View describe(Issue issue);
View label(Level level);
View label(Mode mode);
Selection bare(View text);
Selection locate(View selected, View context, Span position,
                 bool leftClipped = false, bool rightClipped = false, bool surround = false);
Selection manual(View selected, View context, std::optional<Span> explicitlyMarked = {});
} // namespace reader
