#include "core/selection.h"
#include <windows.h>
#include <algorithm>
#include <cwctype>
#include <stdexcept>
#include <utility>
#include <vector>

namespace reader {
static_assert(sizeof(wchar_t) == 2);
std::string utf8(View s) {
    if (s.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(),
        static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    if (!n) throw std::invalid_argument("UTF-16");
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()),
                        out.data(), n, nullptr, nullptr);
    return out;
}
Text fromUtf8(std::string_view s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(),
                                     static_cast<int>(s.size()), nullptr, 0);
    if (!n) throw std::invalid_argument("UTF-8");
    Text out(n, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()),
                        out.data(), n);
    return out;
}

namespace {
bool space(wchar_t c) { return iswspace(c) || c == 0xa0 || c == 0x2028 || c == 0x2029; }
bool contains(View s, wchar_t c) { return s.find(c) != View::npos; }
bool alpha(wchar_t c) { return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z'); }
bool closing(wchar_t c) { return contains(L"\"'”’)]}", c); }

bool shortForm(View s, size_t dot) {
    if (dot == 0) return false;
    if (dot + 1 < s.size() && iswdigit(s[dot - 1]) && iswdigit(s[dot + 1])) return true;
    size_t start = dot;
    while (start && (alpha(s[start - 1]) || s[start - 1] == L'.')) --start;
    Text token(s.substr(start, dot - start));
    if (token.size() == 1 && iswupper(token.front())) return true;
    for (auto& c : token) c = static_cast<wchar_t>(towlower(c));
    for (View a : {L"mr", L"mrs", L"ms", L"dr", L"prof", L"st", L"vs", L"e.g", L"i.e",
                   L"fig", L"no", L"etc", L"u.s", L"u.k"}) {
        if (token == a) return true;
    }
    return token.size() >= 3 && token[token.size()-2] == L'.' &&
           token[1] == L'.' && alpha(token.back());
}

// Return the first offset after the punctuation and any closing quotation marks.
size_t boundary(View text, size_t i) {
    if (i >= text.size()) return 0;
    const auto c = text[i];
    if (c == L'\r' || c == L'\n' || c == 0x2029) {
        size_t j = i + 1;
        if (c == L'\r' && j < text.size() && text[j] == L'\n') ++j;
        if (c == 0x2029 || (j < text.size() && contains(L"\r\n", text[j]))) return j;
        return 0;
    }
    if (!contains(L".!?。！？", c)) return 0;
    if (c == L'.' && (shortForm(text, i) || (i && text[i-1] == L'.') ||
                       (i+1 < text.size() && text[i+1] == L'.'))) return 0;
    size_t j = i + 1;
    while (j < text.size() && closing(text[j])) ++j;
    if (j < text.size() && !space(text[j]) && c < 128) return 0;
    if (j > i + 1) {
        size_t k = j;
        while (k < text.size() && space(text[k])) ++k;
        if (k < text.size() && iswlower(text[k])) return 0;
    }
    return j;
}

std::vector<std::pair<size_t, size_t>> sentences(View text) {
    std::vector<std::pair<size_t, size_t>> out;
    size_t start = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const auto next = boundary(text, i);
        if (!next) continue;
        out.emplace_back(start, next);
        start = next;
    }
    if (start < text.size()) out.emplace_back(start, text.size());
    return out;
}

bool terminated(View text, std::pair<size_t, size_t> span) {
    for (size_t i = span.first; i < span.second; ++i)
        if (boundary(text, i) == span.second) return true;
    return false;
}

std::vector<std::wstring> words(View text) {
    std::vector<std::wstring> out;
    std::wstring current;
    for (wchar_t c : text) {
        if (iswalpha(c) || c == L'\'' || c == L'’') current += static_cast<wchar_t>(towlower(c));
        else if (!current.empty()) {
            out.push_back(std::move(current));
            current.clear();
        }
    }
    if (!current.empty()) out.push_back(std::move(current));
    return out;
}

template <size_t N>
bool anyWord(const std::vector<std::wstring>& words, const wchar_t* (&set)[N]) {
    for (const auto& w : words)
        for (size_t i = 0; i < N; ++i)
            if (w == set[i]) return true;
    return false;
}

bool firstWordLeansBack(View sentence) {
    const auto ws = words(sentence);
    if (ws.empty()) return false;
    static const wchar_t* kAnaphora[] = {
        L"he", L"she", L"it", L"they", L"them", L"their", L"theirs", L"his", L"her", L"hers",
        L"its", L"him", L"this", L"that", L"these", L"those", L"such", L"we", L"us", L"our",
        L"ours"};
    static const wchar_t* kConnectives[] = {
        L"however", L"but", L"yet", L"so", L"therefore", L"thus", L"hence", L"moreover",
        L"furthermore", L"nevertheless", L"nonetheless", L"instead", L"otherwise", L"meanwhile",
        L"besides", L"also", L"consequently", L"accordingly", L"similarly", L"likewise",
        L"still", L"then"};
    const std::wstring& first = ws.front();
    for (View a : kAnaphora) if (first == a) return true;
    for (View a : kConnectives) if (first == a) return true;
    Text lower;
    for (wchar_t c : trim(sentence)) lower += static_cast<wchar_t>(towlower(c));
    for (View m : {L"in contrast", L"on the other hand", L"for example", L"for instance",
                   L"in addition", L"as a result", L"that is", L"in other words",
                   L"at the same time", L"by contrast", L"in short"})
        if (lower.starts_with(m)) return true;
    return false;
}

bool leansBack(View sentence, Mode mode) {
    if (firstWordLeansBack(sentence)) return true;
    if (mode == Mode::Word || mode == Mode::Phrase) return false;
    static const wchar_t* kInside[] = {
        L"he", L"she", L"it", L"they", L"them", L"their", L"theirs", L"his", L"her", L"hers",
        L"its", L"him", L"this", L"that", L"these", L"those", L"such", L"which", L"who",
        L"whom", L"whose", L"however", L"therefore", L"thus", L"moreover", L"nevertheless",
        L"nonetheless", L"instead", L"otherwise", L"consequently", L"accordingly", L"because",
        L"although", L"though", L"whereas", L"unless"};
    return anyWord(words(sentence), kInside);
}

bool continuesNext(View sentence) {
    const View s = trim(sentence);
    if (s.empty()) return false;
    const wchar_t c = s.back();
    if (c == L':' || c == L'：' || c == L'—' || c == L'–' || c == L'…') return true;
    return s.size() >= 2 && s.ends_with(L"..");
}

size_t utf8Size(View text) {
    try { return utf8(text).size(); } catch (const std::invalid_argument&) { return SIZE_MAX; }
}

// --- 悬停取词 P2: whole-word tokens of a context, same character rules as hoverWordAt ---
bool wordChar(wchar_t c) {
    return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') ||
           (c >= L'0' && c <= L'9') || (c >= 0x80 && iswalpha(c));
}
bool wordConnector(wchar_t c) {
    return c == L'\'' || c == L'\u2019' || c == L'-' || c == L'\u2010' || c == L'\u2011';
}
// Only spaces and tabs keep two words in one phrase window: a line break or punctuation ends it.
bool windowGap(View text) {
    for (wchar_t c : text) if (c != L' ' && c != L'\t') return false;
    return true;
}
std::vector<Span> wordTokens(View text) {
    std::vector<Span> out;
    size_t i = 0;
    while (i < text.size()) {
        if (!wordChar(text[i])) { ++i; continue; }
        size_t j = i + 1;
        while (j < text.size()) {
            if (wordChar(text[j])) ++j;
            else if (wordConnector(text[j]) && j + 1 < text.size() && wordChar(text[j + 1])) ++j;
            else break;
        }
        out.push_back({i, j});
        i = j;
    }
    return out;
}
} // namespace

View trim(View text) {
    while (!text.empty() && space(text.front())) text.remove_prefix(1);
    while (!text.empty() && space(text.back())) text.remove_suffix(1);
    return text;
}

bool Snapshot::aligned() const {
    return !trim(selected).empty() && span.start <= span.end && span.end <= context.size() &&
           View(context).substr(span.start, span.end - span.start) == selected;
}

bool containsHan(View text) {
    for (size_t i = 0; i < text.size(); ++i) {
        const wchar_t c = text[i];
        // CJK Unified Ideographs (+ Extension A, Compatibility Ideographs); supplementary
        // planes (Extension B and later) arrive as a surrogate pair.
        if ((c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF) ||
            (c >= 0xF900 && c <= 0xFAFF))
            return true;
        if (c >= 0xD840 && c <= 0xD87F && i + 1 < text.size() && text[i + 1] >= 0xDC00 &&
            text[i + 1] <= 0xDFFF)
            return true;
    }
    return false;
}

Mode classify(View s) {
    s = trim(s);
    while (!s.empty() && closing(s.back())) s.remove_suffix(1);
    // Chinese sentences often contain no whitespace. Preserve English abbreviations.
    if (!s.empty() && contains(L"。！？!?", s.back()) && containsHan(s))
        return Mode::Sentence;
    size_t words = 0;
    bool inWord = false;
    Text lower;
    for (auto c : s) {
        const bool isWord = !space(c) && !contains(L"\"“”()[],:;!?", c);
        if (!inWord && isWord) ++words;
        inWord = isWord;
        lower += static_cast<wchar_t>(towlower(c));
    }
    if (words < 2) return Mode::Word;
    if ((!s.empty() && contains(L".!?。！？", s.back()) &&
          !(s.back() == L'.' && shortForm(s, s.size()-1))) ||
        (words >= 4 && s.find_first_of(L";:") != View::npos)) return Mode::Sentence;
    Text padded = L" " + lower + L" ";
    bool subject = false;
    for (View prefix : {L"he ", L"she ", L"we ", L"they ", L"it ", L"i ", L"you "})
        if (lower.starts_with(prefix)) subject = true;
    if (subject && words >= 2) return Mode::Sentence;
    for (View verb : {L" is ", L" are ", L" was ", L" were ", L" has ", L" had ", L" have ",
                      L" did ", L" can ", L" could ", L" should ", L" would ", L" will ",
                      L" may ", L" must ", L" seems ", L" became ", L" went ", L" says "}) {
        auto pos = padded.find(verb);
        if (pos != Text::npos && pos > 0 && words >= 3) return Mode::Sentence;
    }
    if (words >= 5 && lower.find(L", ") != Text::npos) return Mode::Sentence;
    return words >= 10 ? Mode::Sentence : Mode::Phrase;
}

std::vector<Span> phraseWindows(View context, Span word, int maxWords) {
    std::vector<Span> out;
    if (maxWords < 2 || word.start >= word.end || word.end > context.size()) return out;
    const auto tokens = wordTokens(context);
    if (tokens.size() < 2) return out;
    size_t anchor = SIZE_MAX;
    for (size_t k = 0; k < tokens.size(); ++k) {
        if (tokens[k].start <= word.start && word.end <= tokens[k].end) { anchor = k; break; }
    }
    if (anchor == SIZE_MAX) return out;
    // Grow while the words are only separated by spaces or tabs.
    size_t left = anchor, right = anchor;
    while (left > 0 && windowGap(context.substr(tokens[left - 1].end,
                                                tokens[left].start - tokens[left - 1].end))) --left;
    while (right + 1 < tokens.size() &&
           windowGap(context.substr(tokens[right].end,
                                    tokens[right + 1].start - tokens[right].end))) ++right;
    const size_t most = std::min(size_t(maxWords), right - left + 1);
    for (size_t count = most; count >= 2; --count) {
        for (size_t first = left; first + count <= right + 1; ++first) {
            const size_t last = first + count - 1;
            if (first > anchor || last < anchor) continue;
            out.push_back({tokens[first].start, tokens[last].end});
        }
    }
    return out;
}

std::vector<View> phraseTokens(View context, Span window) {
    std::vector<View> out;
    if (window.start >= window.end || window.end > context.size()) return out;
    const View slice = context.substr(window.start, window.end - window.start);
    for (const Span& token : wordTokens(slice))
        out.push_back(slice.substr(token.start, token.end - token.start));
    return out;
}

Selection bare(View s) {
    if (trim(s).empty()) return {Issue::Empty};
    if (s.size() > maxSelectedBytes) return {Issue::TooLong};
    if (s.find(L'\0') != View::npos) return {Issue::InvalidText};
    try {
        if (utf8(s).size() > maxSelectedBytes) return {Issue::TooLong};
    } catch (const std::invalid_argument&) { return {Issue::InvalidText}; }
    return {Issue::Ok, {Text(s), Text(s), {0, s.size()}, Level::None, classify(s)}};
}

Selection locate(View selected, View context, Span p, bool leftClipped, bool rightClipped,
                 bool surround, std::optional<Mode> modeOverride) {
    auto fallback = bare(selected);
    // An explicit mode survives every degraded path, so a caller that already knows the
    // selection is a dictionary phrase never ends up with a re-classified word.
    if (modeOverride && fallback) fallback.snapshot.mode = *modeOverride;
    if (!fallback) return fallback;
    if (p.start > p.end || p.end > context.size() ||
        context.substr(p.start, p.end-p.start) != selected) return {Issue::Mismatch};
    size_t left = 0, right = context.size();
    bool completeLeft = !leftClipped, completeRight = !rightClipped;
    for (size_t i = 0; i < context.size(); ++i) {
        auto next = boundary(context, i);
        if (!next) continue;
        if (next <= p.start) {
            left = next;
            completeLeft = true;
        } else if (next >= p.end || (next > p.start && trim(context.substr(next, p.end-next)).empty())) {
            right = std::max(next, p.end);
            completeRight = true;
            break;
        }
    }
    if (!completeLeft || !completeRight) return fallback;
    while (left < p.start && space(context[left])) ++left;
    while (right > p.end && space(context[right-1])) --right;
    const size_t sentenceLeft = left, sentenceRight = right;
    const Text sentenceText(context.substr(sentenceLeft, sentenceRight - sentenceLeft));
    const Mode mode = fallback.snapshot.mode;
    if (utf8Size(sentenceText) > maxContextBytes) return fallback;

    // Requirement 3.3: simple text rules decide whether a neighboring sentence is needed.
    const auto spans = sentences(context);
    size_t index = 0;
    bool found = false;
    for (size_t k = 0; k < spans.size(); ++k) {
        if (spans[k].first <= sentenceLeft && sentenceLeft < spans[k].second) {
            index = k;
            found = true;
        }
    }
    View previous, following;
    size_t previousStart = sentenceLeft, followingEnd = sentenceRight;
    bool previousComplete = false, followingComplete = false;
    if (found && index > 0) {
        previousStart = spans[index - 1].first;
        // A clipped window may begin in the middle of the first visible sentence.
        previousComplete = !leftClipped || index >= 2;
        if (previousComplete)
            previous = trim(context.substr(previousStart, spans[index - 1].second - previousStart));
    }
    if (found && index + 1 < spans.size()) {
        const auto next = spans[index + 1];
        followingComplete = terminated(context, next) || !rightClipped;
        followingEnd = next.second;
        if (followingComplete) following = trim(context.substr(next.first, next.second - next.first));
    }
    const bool wantPrevious = found && previousComplete && !previous.empty() &&
                              (surround || leansBack(sentenceText, mode));
    const bool wantNext = found && followingComplete && !following.empty() &&
                          (surround || continuesNext(sentenceText));
    auto fits = [&](size_t from, size_t to) {
        return to <= context.size() && utf8Size(context.substr(from, to - from)) <= maxContextBytes;
    };
    size_t newLeft = sentenceLeft, newRight = sentenceRight;
    bool expanded = false;
    if (wantPrevious && fits(previousStart, sentenceRight)) {
        newLeft = previousStart;
        expanded = true;
        if (wantNext && fits(newLeft, followingEnd)) newRight = followingEnd;
    } else if (wantNext && fits(sentenceLeft, followingEnd)) {
        newRight = followingEnd;
        expanded = true;
    }
    while (newLeft < p.start && space(context[newLeft])) ++newLeft;
    while (newRight > p.end && space(context[newRight-1])) --newRight;
    const auto piece = context.substr(newLeft, newRight - newLeft);
    if (piece.find(L'\0') != View::npos || piece.find(L'\f') != View::npos) return fallback;
    if (utf8Size(piece) > maxContextBytes) return fallback;
    const Span focused{sentenceLeft - newLeft, std::min(sentenceRight, newRight) - newLeft};
    Snapshot result{Text(selected), Text(piece), {p.start - newLeft, p.end - newLeft},
                    expanded ? Level::Full : Level::Sentence, mode, focused};
    if (!result.aligned()) return {Issue::Mismatch};
    if (trim(piece) == trim(selected) && result.mode != Mode::Sentence) return fallback;
    return {Issue::Ok, std::move(result)};
}

Selection revise(const Snapshot& original, View input, bool keepContext) {
    input = trim(input);
    auto result = bare(input);
    if (!result || !keepContext || original.level == Level::None ||
        containsHan(input) != containsHan(original.selected)) return result;
    if (!original.aligned()) return {Issue::Mismatch};
    Text context = original.context;
    const auto [start, end] = original.span;
    context.replace(start, end - start, input);
    return locate(input, context, {start, start + input.size()}, false, false, true);
}

Selection manual(View s, View context, std::optional<Span> marked) {
    if (marked) {
        if (marked->start >= marked->end || marked->end > context.size()) return {Issue::Mismatch};
        return locate(context.substr(marked->start, marked->end-marked->start), context, *marked);
    }
    s = trim(s);
    if (s.empty() || trim(context).empty()) return bare(s);
    const auto pos = context.find(s);
    if (pos == View::npos) return {Issue::Mismatch};
    if (context.find(s, pos+1) != View::npos) return {Issue::Ambiguous};
    return locate(s, context, {pos, pos+s.size()});
}

View label(Mode m) {
    switch (m) {
    case Mode::Word: return L"单词";
    case Mode::Phrase: return L"短语";
    case Mode::Sentence: return L"句子";
    case Mode::Nuance: return L"细读";
    case Mode::Concept: return L"概念";
    }
    return L"单词";
}
View label(Level l) {
    return l == Level::None ? L"无语境" : l == Level::Sentence ? L"仅原句" : L"完整语境";
}
View describe(Issue i) {
    switch (i) {
    case Issue::Ok: return L"已定位";
    case Issue::Empty: return L"请先选中文字";
    case Issue::Protected: return L"受保护的输入区域，已停止读取";
    case Issue::Multiple: return L"请只选一段连续文字";
    case Issue::Switched: return L"阅读窗口已切换，请重新选中";
    case Issue::Timeout: return L"读取超时，请重试或手动输入";
    case Issue::Unsupported: return L"无法读取选区，请直接输入或粘贴查词";
    case Issue::UntrustedDocument: return L"此文档的选区位置可能偏移，请手动复制并粘贴原句";
    case Issue::TooLong: return L"选区过长，请缩短或分段查询";
    case Issue::Ambiguous: return L"原句里有多处匹配，请在原句中划选目标";
    case Issue::Mismatch: return L"选区与原句不一致，请在原句中重新划选";
    default: return L"无法读取这段文字，请重新选择";
    }
}
} // namespace reader
