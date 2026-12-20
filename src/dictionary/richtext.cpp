#include "dictionary/richtext.h"
#include "core/selection.h"
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdlib>
#include <cwchar>

namespace reader::dictionary {
namespace {

bool isBlank(wchar_t c) {
    return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == 0x00A0 || c == 0x3000;
}

// Spaces, tabs, &nbsp; and the full-width space all become one blank. A leading blank is kept
// (it separates two runs); trailing ones are trimmed when a block closes.
std::wstring normalize(const std::wstring& text) {
    std::wstring out;
    out.reserve(text.size());
    bool lastBlank = false;
    for (wchar_t c : text) {
        if (isBlank(c)) {
            if (!lastBlank) out += L' ';
            lastBlank = true;
        } else {
            out += c;
            lastBlank = false;
        }
    }
    return out;
}

void trimTrailing(RichBlock& block) {
    while (!block.runs.empty()) {
        std::wstring& last = block.runs.back().text;
        while (!last.empty() && isBlank(last.back())) last.pop_back();
        if (!last.empty()) break;
        block.runs.pop_back();
    }
}

// Entity decoding: the importer escapes &, < and >; the other forms are handled so that a
// body written by hand (or by an older tool) still reads correctly.
std::wstring decodeEntities(const std::wstring& text) {
    if (text.find(L'&') == std::wstring::npos) return text;
    std::wstring out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != L'&') {
            out += text[i];
            continue;
        }
        const size_t semi = text.find(L';', i + 1);
        if (semi == std::wstring::npos || semi - i > 12) {
            out += text[i];
            continue;
        }
        const std::wstring name = text.substr(i + 1, semi - i - 1);
        std::wstring value;
        if (name == L"amp") value = L"&";
        else if (name == L"lt") value = L"<";
        else if (name == L"gt") value = L">";
        else if (name == L"quot") value = L"\"";
        else if (name == L"apos") value = L"'";
        else if (name == L"nbsp") value = L" ";
        else if (name.size() > 1 && name[0] == L'#') {
            wchar_t* end = nullptr;
            const bool hex = name[1] == L'x' || name[1] == L'X';
            const unsigned long code = wcstoul(name.c_str() + (hex ? 2 : 1), &end, hex ? 16 : 10);
            if (end && *end == 0 && code > 0 && code <= 0x10FFFF) value = std::wstring(1, wchar_t(code));
        }
        if (value.empty()) {
            out += text[i];
            continue;
        }
        out += value;
        i = semi;
    }
    return out;
}

struct Attribute {
    std::string name, value;
};

// Attributes of one tag: class="x", lv="1", type=standard …
std::vector<Attribute> parseAttributes(const std::string& raw) {
    std::vector<Attribute> out;
    for (size_t i = 0; i < raw.size();) {
        while (i < raw.size() && (raw[i] == ' ' || raw[i] == '\t' || raw[i] == '\n' || raw[i] == '\r' ||
                                  raw[i] == '/'))
            ++i;
        const size_t start = i;
        while (i < raw.size() && raw[i] != '=' && raw[i] != ' ' && raw[i] != '\t' && raw[i] != '\n' &&
               raw[i] != '\r' && raw[i] != '/')
            ++i;
        if (i == start) {
            ++i;
            continue;
        }
        Attribute attr;
        attr.name = raw.substr(start, i - start);
        std::transform(attr.name.begin(), attr.name.end(), attr.name.begin(),
                       [](unsigned char c) { return char(std::tolower(c)); });
        while (i < raw.size() && (raw[i] == ' ' || raw[i] == '\t')) ++i;
        if (i < raw.size() && raw[i] == '=') {
            ++i;
            while (i < raw.size() && (raw[i] == ' ' || raw[i] == '\t')) ++i;
            if (i < raw.size() && (raw[i] == '"' || raw[i] == '\'')) {
                const char quote = raw[i++];
                const size_t begin = i;
                while (i < raw.size() && raw[i] != quote) ++i;
                attr.value = raw.substr(begin, i - begin);
                if (i < raw.size()) ++i;
            } else {
                const size_t begin = i;
                while (i < raw.size() && raw[i] != ' ' && raw[i] != '\t') ++i;
                attr.value = raw.substr(begin, i - begin);
            }
        }
        out.push_back(std::move(attr));
    }
    return out;
}

const std::string* attribute(const std::vector<Attribute>& attrs, const char* name) {
    for (const auto& attr : attrs)
        if (attr.name == name) return &attr.value;
    return nullptr;
}

RichKind kindOf(const std::string& cls) {
    if (cls == "head") return RichKind::Head;
    if (cls == "pos") return RichKind::Pos;
    if (cls == "sense") return RichKind::Sense;
    if (cls == "eg") return RichKind::Example;
    if (cls == "etym") return RichKind::Etym;
    if (cls == "note") return RichKind::Note;
    if (cls == "phrase") return RichKind::Phrase;
    if (cls == "deriv") return RichKind::Deriv;
    return RichKind::Plain;
}

// Only the tone matters inside a block; `b`/`i` are handled separately.
bool toneOf(const std::string& cls, RichTone* tone) {
    if (cls == "pos") { *tone = RichTone::Pos; return true; }
    if (cls == "ipa" || cls == "dim" || cls == "lab" || cls == "ex") {
        *tone = RichTone::Muted;
        return true;
    }
    return false;
}

struct Style {
    bool bold{};
    bool italic{};
    RichTone tone{RichTone::Ink};
};

class Parser {
public:
    std::vector<RichBlock> parse(const std::wstring& text) {
        size_t i = 0;
        while (i < text.size()) {
            if (text[i] != L'<') {
                const size_t next = text.find(L'<', i);
                data(text.substr(i, next == std::wstring::npos ? std::wstring::npos : next - i));
                i = next == std::wstring::npos ? text.size() : next;
                continue;
            }
            const size_t end = text.find(L'>', i + 1);
            if (end == std::wstring::npos) {   // a lone '<' is text, not a tag
                data(text.substr(i));
                break;
            }
            tag(text.substr(i + 1, end - i - 1));
            i = end + 1;
        }
        close();
        for (auto& block : blocks_) trimTrailing(block);
        std::vector<RichBlock> out;
        for (auto& block : blocks_)
            if (!block.runs.empty()) out.push_back(std::move(block));
        return out;
    }

private:
    void tag(const std::wstring& raw) {
        // Tag names may only be ASCII; a "<" followed by Chinese text ("出自<圣经>") is data.
        size_t start = 0;
        bool closing = false;
        if (start < raw.size() && raw[start] == L'/') {
            closing = true;
            ++start;
        }
        size_t nameEnd = start;
        while (nameEnd < raw.size() &&
               ((raw[nameEnd] >= L'a' && raw[nameEnd] <= L'z') ||
                (raw[nameEnd] >= L'A' && raw[nameEnd] <= L'Z') ||
                (raw[nameEnd] >= L'0' && raw[nameEnd] <= L'9')))
            ++nameEnd;
        if (nameEnd == start) {
            data(L"<" + raw + L">");         // not a tag at all: keep the characters
            return;
        }
        std::string name;
        for (size_t i = start; i < nameEnd; ++i)
            name += char(std::tolower(wchar_t(raw[i] & 0x7F)));
        std::string attrsRaw;
        for (size_t i = nameEnd; i < raw.size(); ++i) attrsRaw += char(raw[i] & 0x7F);
        const std::vector<Attribute> attrs = parseAttributes(attrsRaw);

        if (name == "div" || name == "p" || name == "li" || name == "dd" || name == "dt" ||
            name == "tr") {
            if (closing) {
                close();
                return;
            }
            close();
            open(kindOf(attribute(attrs, "class") ? *attribute(attrs, "class") : std::string()));
            if (const std::string* lv = attribute(attrs, "lv")) {
                const int level = std::atoi(lv->c_str());
                if (level > 0) blocks_.back().level = std::min(level, 3);
            }
            return;
        }
        if (name == "br" || name == "hr") {
            lineBreak();
            return;
        }
        if (name == "b" || name == "strong") {
            flush();
            bold_ += closing ? -1 : 1;
            if (bold_ < 0) bold_ = 0;
            return;
        }
        if (name == "i" || name == "em") {
            flush();
            italic_ += closing ? -1 : 1;
            if (italic_ < 0) italic_ = 0;
            return;
        }
        if (name == "span" || name == "font") {
            flush();
            if (closing) {
                if (!spans_.empty()) {
                    const SpanFrame frame = spans_.back();
                    spans_.pop_back();
                    if (frame.number) inNumber_ = false;
                    else tone_ = frame.previous;
                }
                return;
            }
            const std::string* cls = attribute(attrs, "class");
            if (cls && *cls == "num") {          // <span class="num">1</span>
                spans_.push_back({tone_, true});
                inNumber_ = true;
                return;
            }
            RichTone tone = tone_;
            const bool known = cls && toneOf(*cls, &tone);
            spans_.push_back({tone_, false});
            if (known) tone_ = tone;
            return;
        }
        // Any other tag (a raw link, a table cell, an unknown element): drop the tag, keep
        // the text. Nothing inside a dictionary entry may be lost over an unknown element.
    }

    void data(const std::wstring& raw) {
        // The format is one block per line, so a line break ends a block just like <br> and
        // </div> do. That is also what keeps a plain text body readable: one line, one block.
        size_t start = 0;
        while (start <= raw.size()) {
            const size_t nl = raw.find(L'\n', start);
            dataChunk(raw.substr(start, nl == std::wstring::npos ? std::wstring::npos : nl - start));
            if (nl == std::wstring::npos) break;
            lineBreak();
            start = nl + 1;
        }
    }

    void dataChunk(const std::wstring& raw) {
        if (raw.empty()) return;
        std::wstring text = normalize(decodeEntities(raw));
        if (text.empty()) return;
        if (inNumber_) {
            if (open_ && !blocks_.empty()) {
                std::wstring digits;
                for (wchar_t c : text)
                    if (!isBlank(c)) digits += c;
                if (blocks_.back().number.empty()) blocks_.back().number = digits;
            }
            return;
        }
        if (text.find_first_not_of(L' ') == std::wstring::npos) {
            // Blanks only: they separate two runs of the same block, nothing more.
            if (atBlankInsertionPoint()) pending_ += L' ';
            return;
        }
        pending_ += text;
    }

    bool atBlankInsertionPoint() const {
        if (!pending_.empty()) return true;
        if (blocks_.empty() || !open_) return false;
        return !blocks_.back().runs.empty();
    }

    void flush() {
        if (pending_.empty()) return;
        const std::wstring text = std::move(pending_);
        pending_.clear();
        if (blocks_.empty() || !open_) {
            // Text outside any block: after a <br> it continues the block that was open, on a
            // record with no <div> at all it becomes plain text.
            if (text.find_first_not_of(L' ') == std::wstring::npos) return;
            open(reopen_ ? reopenKind_ : RichKind::Plain);
            if (reopen_ && reopenLevel_ > 0) blocks_.back().level = reopenLevel_;
        }
        RichBlock& block = blocks_.back();
        if (text.find_first_not_of(L' ') == std::wstring::npos && block.runs.empty()) return;
        RichRun run;
        run.text = text;
        run.bold = bold_ > 0;
        run.italic = italic_ > 0;
        run.tone = tone_;
        if (!block.runs.empty() && block.runs.back().bold == run.bold &&
            block.runs.back().italic == run.italic && block.runs.back().tone == run.tone) {
            block.runs.back().text += run.text;
        } else {
            block.runs.push_back(std::move(run));
        }
    }

    void open(RichKind kind) {
        RichBlock block;
        block.kind = kind;
        blocks_.push_back(std::move(block));
        open_ = true;
        reopen_ = false;
    }

    // </div>: the block is done, following text starts a fresh one.
    void close() {
        flush();
        open_ = false;
        reopen_ = false;
    }

    // <br> / a newline: the line ends, but a block that is still open continues on the next
    // line with the same kind (and indent), which is what a multi-line sense needs.
    void lineBreak() {
        flush();
        if (open_ && !blocks_.empty()) {
            reopen_ = true;
            reopenKind_ = blocks_.back().kind;
            reopenLevel_ = blocks_.back().level;
        }
        open_ = false;
    }

    std::vector<RichBlock> blocks_;
    std::wstring pending_;
    RichTone tone_{RichTone::Ink};
    struct SpanFrame {
        RichTone previous{RichTone::Ink};
        bool number{};
    };
    std::vector<SpanFrame> spans_;
    int bold_{};
    int italic_{};
    bool open_{};
    bool reopen_{};
    RichKind reopenKind_{RichKind::Plain};
    int reopenLevel_{};
    bool inNumber_{};
};

} // namespace

std::vector<RichBlock> parseRichBody(std::string_view body) {
    if (body.empty()) return {};
    std::wstring text;
    try {
        text = fromUtf8(body);
    } catch (...) {
        return {};
    }
    Parser parser;
    return parser.parse(text);
}

std::wstring richBlockText(const RichBlock& block) {
    std::wstring out = block.number.empty() ? std::wstring() : block.number + L" ";
    for (const auto& run : block.runs) out += run.text;
    return out;
}

namespace {

bool isCjk(wchar_t c) {
    return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) ||
           (c >= 0xFF00 && c <= 0xFF60) || (c >= 0xFFE0 && c <= 0xFFE6) ||
           (c >= 0x20000 && c <= 0x2FA1F);
}

// Punctuation that may not open a line: it stays with the word before it.
bool isClosing(wchar_t c) {
    switch (c) {
    case L'，': case L'。': case L'、': case L'；': case L'：': case L'！': case L'？':
    case L'）': case L'」': case L'』': case L'】': case L'》': case L'”': case L'’':
    case L',': case L'.': case L';': case L':': case L'!': case L'?': case L')': case L']':
        return true;
    }
    return false;
}

struct Token {
    std::wstring text;
    bool space{};
};

// Break opportunities: between words, before and after every CJK character, and never in
// front of closing punctuation (which is glued to the token it follows).
std::vector<Token> tokenize(const std::wstring& text) {
    std::vector<Token> tokens;
    std::wstring word;
    auto pushWord = [&]() {
        if (word.empty()) return;
        tokens.push_back({word, false});
        word.clear();
    };
    for (wchar_t c : text) {
        if (isBlank(c)) {
            pushWord();
            if (tokens.empty() || !tokens.back().space) tokens.push_back({L" ", true});
            continue;
        }
        if (!isCjk(c)) {
            word += c;
            continue;
        }
        if (isClosing(c) && !tokens.empty() && !tokens.back().space) {
            tokens.back().text += c;
            continue;
        }
        pushWord();
        tokens.push_back({std::wstring(1, c), false});
    }
    pushWord();
    return tokens;
}

void appendRun(RichLine& line, const RichRun& style, const std::wstring& text) {
    if (text.empty()) return;
    if (!line.runs.empty() && line.runs.back().bold == style.bold &&
        line.runs.back().italic == style.italic && line.runs.back().tone == style.tone) {
        line.runs.back().text += text;
        return;
    }
    RichRun run = style;
    run.text = text;
    line.runs.push_back(std::move(run));
}

void trimLine(RichLine& line) {
    while (!line.runs.empty()) {
        std::wstring& last = line.runs.back().text;
        while (!last.empty() && isBlank(last.back())) last.pop_back();
        if (!last.empty()) break;
        line.runs.pop_back();
    }
}

} // namespace

std::vector<RichLine> wrapRich(const RichBlock& block, int width, const RichMeasure& measure) {
    std::vector<RichLine> lines;
    if (block.runs.empty()) return lines;
    if (width <= 0) width = 1;
    RichLine current;
    int used = 0;
    auto flushLine = [&]() {
        trimLine(current);
        if (!current.runs.empty()) lines.push_back(std::move(current));
        current = RichLine{};
        used = 0;
    };
    for (const RichRun& run : block.runs) {
        // The books often put the English example and its translation in
        // adjacent spans without a space. Keep short translations together
        // and account for the separator when deciding where to wrap.
        if (block.kind == RichKind::Example && !current.runs.empty() && !run.text.empty() &&
            current.runs.back().tone == RichTone::Muted && run.tone == RichTone::Ink) {
            const auto first = std::find_if_not(run.text.begin(), run.text.end(), isBlank);
            if (first != run.text.end() && isCjk(*first) && !isClosing(*first)) {
                const bool gap = first == run.text.begin() && !isBlank(current.runs.back().text.back());
                const int gapWidth = gap ? (measure ? measure(run, L" ") : 8) : 0;
                const int translation = measure ? measure(run, run.text) : int(run.text.size()) * 8;
                if (used + gapWidth + translation > width) {
                    flushLine();
                } else if (gap) {
                    appendRun(current, run, L" ");
                    used += gapWidth;
                }
            }
        }
        for (const Token& token : tokenize(run.text)) {
            const int w = measure ? measure(run, token.text) : int(token.text.size()) * 8;
            if (token.space) {
                if (current.runs.empty()) continue;    // no line starts with a blank
                appendRun(current, run, token.text);
                used += w;
                continue;
            }
            if (!current.runs.empty() && used + w > width) flushLine();
            appendRun(current, run, token.text);
            used += w;
        }
    }
    flushLine();
    return lines;
}

} // namespace reader::dictionary
