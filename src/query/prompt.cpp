#include "query/prompt.h"
#include <cstdint>
#include <cstdio>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>

namespace reader {
namespace {
std::string readTrimmed(const std::filesystem::path& path, bool& ok) {
    std::ifstream in(path, std::ios::binary);
    if (!in) { ok = false; return {}; }
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto isSpace = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    size_t a = 0, b = text.size();
    while (a < b && isSpace(static_cast<unsigned char>(text[a]))) ++a;
    while (b > a && isSpace(static_cast<unsigned char>(text[b - 1]))) --b;
    return text.substr(a, b - a);
}

bool boundaryAt(View hay, size_t k) {
    auto word = [](wchar_t c) { return iswalnum(c) || c == L'_'; };
    const bool before = k < hay.size() ? word(hay[k]) : false;
    const bool prior = k > 0 ? word(hay[k - 1]) : false;
    return before != prior;
}

std::wstring lower(View s) {
    std::wstring out(s);
    for (auto& c : out) c = static_cast<wchar_t>(towlower(c));
    return out;
}

// Same test as re.search(r"\b" + word + r"\b", hay, re.I) for ordinary selections.
bool containsWord(View word, View hay) {
    if (word.empty()) return false;
    const std::wstring needle = lower(word), text = lower(hay);
    for (size_t p = text.find(needle); p != std::wstring::npos; p = text.find(needle, p + 1)) {
        if (boundaryAt(text, p) && boundaryAt(text, p + needle.size())) return true;
    }
    return false;
}

std::vector<View> tokens(View s) {
    std::vector<View> out;
    size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && iswspace(s[i])) ++i;
        const size_t start = i;
        while (i < s.size() && !iswspace(s[i])) ++i;
        if (i > start) out.push_back(s.substr(start, i - start));
    }
    return out;
}

std::string modeName(Mode m) {
    switch (m) {
    case Mode::Word: return "word";
    case Mode::Phrase: return "phrase";
    case Mode::Sentence: return "sentence";
    case Mode::Nuance: return "nuance";
    case Mode::Concept: return "concept";
    }
    return "word";
}

// Neighboring sentences held by a Full snapshot, one line each and outside the 【】 sentence.
std::string neighborSuffix(const Snapshot& snapshot) {
    const View all = snapshot.context;
    const View previous = trim(all.substr(0, snapshot.sentence.start));
    const View following = trim(all.substr(snapshot.sentence.end));
    std::string out;
    if (!previous.empty()) out += "\n前一句：" + escapePayload(previous);
    if (!following.empty()) out += "\n后一句：" + escapePayload(following);
    return out;
}
} // namespace

bool loadPrompts(const Text& dir, PromptSet* out, std::string* error) {
    const std::filesystem::path root(dir);
    std::pair<const wchar_t*, std::string*> fields[] = {
        {L"common", &out->common}, {L"word", &out->word}, {L"phrase", &out->phrase},
        {L"sentence", &out->sentence}, {L"nuance", &out->nuance}, {L"concept", &out->academic},
        {L"ambiguous", &out->ambiguous}, {L"dialogue", &out->dialogue}, {L"idiom", &out->idiom},
        {L"repeated", &out->repeated}, {L"chinese", &out->chinese}};
    for (const auto& [name, slot] : fields) {
        bool ok = true;
        *slot = readTrimmed(root / (std::wstring(name) + L".txt"), ok);
        if (!ok || slot->empty()) {
            if (error) *error = "missing prompt template";
            return false;
        }
    }
    return true;
}

std::string systemPrompt(const PromptSet& set, std::string_view templateName) {
    // 中文查外语 is its own task, not an English reading task: its template carries the whole
    // system prompt (common.txt speaks about 原句/整句 and the English context rules).
    if (templateName == "chinese") return set.chinese;
    const std::string* part = nullptr;
    if (templateName == "word") part = &set.word;
    else if (templateName == "phrase") part = &set.phrase;
    else if (templateName == "sentence") part = &set.sentence;
    else if (templateName == "nuance") part = &set.nuance;
    else if (templateName == "concept") part = &set.academic;
    else if (templateName == "ambiguous") part = &set.ambiguous;
    else if (templateName == "dialogue") part = &set.dialogue;
    else if (templateName == "idiom") part = &set.idiom;
    else if (templateName == "repeated") part = &set.repeated;
    else if (templateName == "common") return set.common;
    if (!part) return {};
    return set.common + "\n" + *part;
}

std::string escapePayload(View text) {
    std::wstring out;
    out.reserve(text.size());
    for (wchar_t c : text) {
        switch (c) {
        case 0x3010: out += 0xFF3B; break; // 【 -> ［
        case 0x3011: out += 0xFF3D; break; // 】 -> ］
        case 0xFFFC: break;                // UIA object-replacement markers carry no text
        case L'<': out += 0xFF1C; break;
        case L'>': out += 0xFF1E; break;
        default: out += c;
        }
    }
    try {
        return utf8(out);
    } catch (...) {
        return {};
    }
}

int maxTokens(Mode mode) {
    switch (mode) {
    case Mode::Word: return 96;
    case Mode::Phrase: return 128;
    case Mode::Sentence: return 384;
    case Mode::Nuance: return 256;
    case Mode::Concept: return 384;
    }
    return 96;
}

PromptRequest buildPayload(const Snapshot& snapshot) {
    PromptRequest out;
    out.templateName = modeName(snapshot.mode);
    out.mode = snapshot.mode;
    out.start = snapshot.span.start;
    out.end = snapshot.span.end;
    // 中文查外语: the reader's native language is Chinese, so a Chinese selection is a source
    // term looking for its English equivalent — never an English reading task. It skips the
    // context rules entirely: the chinese template wants just the 中文：【…】 line.
    if (containsHan(snapshot.selected)) {
        out.templateName = "chinese";
        // The sentence-sized token budget: the English equivalent, 释义 and 例句 do not fit the
        // 96-token word cap once the Chinese is more than a term (classify() reads a Chinese
        // sentence without spaces as one word, so the mode alone cannot size this budget).
        out.mode = Mode::Sentence;
        out.start = 0;
        out.end = snapshot.selected.size();
        out.payload = "中文：【" + escapePayload(snapshot.selected) + "】";
        return out;
    }
    if (!snapshot.aligned()) {
        out.payload = "无语境，选中内容：" + escapePayload(snapshot.selected);
        if (snapshot.mode == Mode::Word || snapshot.mode == Mode::Phrase) out.templateName = "ambiguous";
        out.start = 0;
        out.end = snapshot.selected.size();
        return out;
    }
    const View context = snapshot.context;
    const View selected = snapshot.selected;
    const bool full = snapshot.level == Level::Full &&
        snapshot.sentence.start <= snapshot.sentence.end &&
        snapshot.sentence.end <= snapshot.context.size() &&
        snapshot.span.start >= snapshot.sentence.start && snapshot.span.end <= snapshot.sentence.end;
    const size_t base = full ? snapshot.sentence.start : 0;
    const View sentence = full
        ? context.substr(snapshot.sentence.start, snapshot.sentence.end - snapshot.sentence.start)
        : context;
    const View left = sentence.substr(0, snapshot.span.start - base);
    const View right = sentence.substr(snapshot.span.end - base);
    const std::string neighbors = full ? neighborSuffix(snapshot) : std::string();
    std::string target = "【" + escapePayload(selected) + "】";

    if (snapshot.mode == Mode::Sentence && left.empty() && right.empty()) {
        out.payload = "整句：" + escapePayload(selected) + neighbors;
    } else if (snapshot.level == Level::None) {
        if (snapshot.mode == Mode::Word || snapshot.mode == Mode::Phrase) out.templateName = "ambiguous";
        out.payload = "无语境，选中内容：" + escapePayload(selected);
    } else {
        out.payload = "原句：" + escapePayload(left) + target + escapePayload(right);
        std::wstring hay(left);
        hay += L' ';
        hay.append(right);
        if (snapshot.mode == Mode::Word && containsWord(selected, hay)) {
            out.templateName = "repeated";
            const auto before = tokens(left), after = tokens(right);
            const std::wstring previous = before.empty() ? std::wstring() : std::wstring(before.back()) + L" ";
            const std::wstring following = after.empty() ? std::wstring() : L" " + std::wstring(after.front());
            out.payload += "\n局部片段：" + escapePayload(previous) + target + escapePayload(following);
        } else if (snapshot.mode == Mode::Phrase &&
                   selected.find_first_of(L"“”\"") != View::npos) {
            out.templateName = "dialogue";
        }
        out.payload += neighbors;
    }
    return out;
}

ResultLabels resultLabels(Mode mode) {
    switch (mode) {
    case Mode::Word: return {{L"词性", L"本句义", L"用法", L"整句"}, L"本句义"};
    case Mode::Sentence: return {{L"译文", L"主干", L"修饰", L"难点"}, L"译文"};
    case Mode::Phrase:
    case Mode::Nuance:
    case Mode::Concept:
        break;
    }
    return {};
}

ResultLabels chineseResultLabels() {
    return {{L"英文", L"释义", L"例句"}, L"英文"};
}

// The local model sometimes echoes the exact source term as its first label.
// Never guess from an example or an unrelated label in the rest of the answer.
void normalizeEnglishLabel(Text& body, View query) {
    query = trim(query);
    if (query.empty() || !containsHan(query) || query.find_first_of(L"\r\n：:") != View::npos) return;
    const View line = trim(body);
    if (!line.starts_with(query) || line.size() <= query.size()) return;
    const wchar_t sep = line[query.size()];
    if (sep != L'：' && sep != L':') return;
    body.replace(0, size_t(line.data() - body.data()) + query.size() + 1, L"英文：");
}

View vocabularyTarget(const Snapshot& snapshot, View english) {
    const bool term = snapshot.mode == Mode::Word || snapshot.mode == Mode::Phrase;
    return term && containsHan(snapshot.selected) ? trim(english) : trim(snapshot.selected);
}

std::wstring chineseAnswerEnglish(View body, bool complete) {
    size_t pos = 0;
    while (pos < body.size()) {
        const size_t eol = body.find(L'\n', pos);
        const bool last = eol == View::npos;
        const View raw = body.substr(pos, last ? View::npos : eol - pos);
        if (last && !complete) return {};     // the 英文 line is still being written
        pos = last ? body.size() : eol + 1;
        View line = trim(raw);
        if (!line.starts_with(L"英文：") && !line.starts_with(L"英文:")) continue;
        line.remove_prefix(3);
        line = trim(line);
        // Only an English word / phrase is usable: keep ASCII letters, digits, blanks, the
        // hyphen, an apostrophe and the inner dot ("take ... for granted") and stop at the
        // first thing that is not — brackets, Chinese notes, slashes, quotes, emphasis marks.
        const wchar_t* marks = L"*`";
        while (!line.empty() && (line.front() == marks[0] || line.front() == marks[1] ||
                                 line.front() == L' ' || line.front() == L'\t'))
            line.remove_prefix(1);
        std::wstring term;
        for (wchar_t c : line) {
            const bool asciiLetter = (c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z');
            const bool ok = asciiLetter || (c >= L'0' && c <= L'9') || c == L' ' || c == L'\t' ||
                            c == L'-' || c == L'\'' || c == 0x2019 || c == L'.' || c == L',';
            if (!ok) break;
            term += c;
        }
        while (!term.empty() && (term.back() == L' ' || term.back() == L'\t' || term.back() == L'.' ||
                                 term.back() == L'-' || term.back() == L',' ||
                                 term.back() == L'\'' || term.back() == 0x2019))
            term.pop_back();
        bool letter = false;
        for (wchar_t c : term) {
            if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z')) { letter = true; break; }
        }
        if (letter) return term;
        return {};
    }
    return {};
}

bool templateHasLabels(std::string_view text, Mode mode) {
    const ResultLabels known = resultLabels(mode);
    if (known.labels.empty()) return false;
    for (const auto& label : known.labels) {
        std::string needle;
        try { needle = utf8(label + L"："); } catch (...) { return false; }
        if (needle.empty() || text.find(needle) == std::string_view::npos) return false;
    }
    return true;
}

std::string promptVersion(const PromptSet& set) {
    std::uint64_t h = 1469598103934665603ULL;
    auto add = [&](std::string_view value) {
        for (unsigned char c : std::to_string(value.size())) { h ^= c; h *= 1099511628211ULL; }
        h ^= 0xff; h *= 1099511628211ULL;
        for (unsigned char c : value) { h ^= c; h *= 1099511628211ULL; }
        h ^= 0xfe; h *= 1099511628211ULL;
    };
    add(set.common); add(set.word); add(set.phrase); add(set.sentence); add(set.nuance);
    add(set.academic); add(set.ambiguous); add(set.dialogue); add(set.idiom); add(set.repeated);
    add(set.chinese);
    char buf[13];
    std::snprintf(buf, sizeof buf, "%012llx", static_cast<unsigned long long>(h));
    return buf;
}
} // namespace reader
