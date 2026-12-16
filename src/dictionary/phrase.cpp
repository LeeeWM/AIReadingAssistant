#include "dictionary/phrase.h"
#include <algorithm>
#include <stdexcept>

namespace reader::dictionary {
namespace {
// A window may ask for at most this many keys, so an inflected sentence cannot fan out into
// an unbounded number of dictionary probes.
constexpr size_t kMaxWindowKeys = 8;
constexpr size_t kMaxPhraseKeys = kMaxWindowKeys * 2; // spaced form + 欧路 form

std::string utf8Of(View text) {
    try { return utf8(text); } catch (const std::invalid_argument&) { return {}; }
}
Text wideOf(std::string_view text) {
    try { return fromUtf8(text); } catch (const std::invalid_argument&) { return {}; }
}
std::string lowerAscii(std::string text) {
    for (char& c : text) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return text;
}
// The words of a window in the form both dictionaries key on: lowercase, one space between
// words. `replace` swaps the word at that index for an already lowercased candidate key.
std::string joinLower(const std::vector<View>& tokens, size_t replace = SIZE_MAX,
                      std::string_view with = {}) {
    std::string out;
    for (size_t i = 0; i < tokens.size(); ++i) {
        if (i) out += ' ';
        out += i == replace ? std::string(with) : lowerAscii(utf8Of(tokens[i]));
    }
    return out;
}
void addKey(std::vector<std::string>& keys, size_t cap, const std::string& key) {
    if (key.empty() || keys.size() >= cap) return;
    if (std::find(keys.begin(), keys.end(), key) != keys.end()) return;
    keys.push_back(key);
}
// Exact window plus the inflections of one or two words of it (the hovered one and the last),
// which is the whole fallback an English text needs to reach a headword: "takes for granted"
// still finds "take for granted".
std::vector<std::string> windowKeys(const std::vector<View>& tokens, size_t anchor,
                                    size_t cap) {
    std::vector<std::string> keys;
    if (tokens.size() < 2) return keys;
    addKey(keys, cap, joinLower(tokens));
    auto inflect = [&](size_t index) {
        if (index >= tokens.size()) return;
        for (const std::string& candidate : lookupCandidates(tokens[index])) {
            if (keys.size() >= cap) return;
            addKey(keys, cap, joinLower(tokens, index, candidate));
        }
    };
    if (anchor < tokens.size()) inflect(anchor);
    inflect(tokens.size() - 1);
    return keys;
}
} // namespace

bool PhraseProbe::hit(View slice) const {
    if (lexicon && lexicon->knows(slice)) return true;
    if (eudic && eudic->knows(slice)) return true;
    return false;
}

std::vector<std::string> phraseKeys(View context, Span window) {
    std::vector<std::string> out;
    for (const std::string& key : windowKeys(phraseTokens(context, window), SIZE_MAX,
                                             kMaxWindowKeys)) {
        addKey(out, kMaxPhraseKeys, key);
        // 欧路 stores its keys without blanks or punctuation, so the same window has a second
        // spelling there: "take for granted" is `takeforgranted`.
        addKey(out, kMaxPhraseKeys, normalizeKey(wideOf(key)));
    }
    return out;
}

std::optional<Span> phraseSpanAt(View context, Span word, const PhraseProbe& probe,
                                 int maxWords) {
    if (!probe.lexicon && !probe.eudic) return std::nullopt;
    for (const Span& window : phraseWindows(context, word, maxWords)) {
        const auto tokens = phraseTokens(context, window);
        size_t anchor = SIZE_MAX;
        for (size_t i = 0; i < tokens.size(); ++i) {
            // phraseTokens hands out slices of `context`, so the offset is the pointer delta.
            const size_t start = static_cast<size_t>(tokens[i].data() - context.data());
            if (start <= word.start && word.end <= start + tokens[i].size()) {
                anchor = i;
                break;
            }
        }
        for (const std::string& key : windowKeys(tokens, anchor, kMaxWindowKeys))
            if (probe.hit(wideOf(key))) return window;
    }
    return std::nullopt;
}
} // namespace reader::dictionary
