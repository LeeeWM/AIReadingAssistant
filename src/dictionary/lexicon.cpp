#include "dictionary/lexicon.h"
#include "core/json.h"
#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iterator>

namespace reader::dictionary {
namespace {
std::string lowerAscii(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}
std::string trimmedUtf8(View text) {
    try { return utf8(trim(text)); } catch (...) { return {}; }
}
std::string stringOr(const json::Value* v, std::string fallback = {}) {
    return v && v->isString() ? v->string : fallback;
}
std::vector<std::string> strings(const json::Value* v) {
    std::vector<std::string> out;
    if (v && v->isArray()) for (const auto& item : v->array)
        if (item.isString() && !item.string.empty()) out.push_back(item.string);
    return out;
}
bool already(const std::vector<std::string>& items, const std::string& value) {
    return std::find(items.begin(), items.end(), value) != items.end();
}
void appendUnique(std::vector<std::string>& target, const std::vector<std::string>& source) {
    for (const auto& item : source) if (!item.empty() && !already(target, item)) target.push_back(item);
}
} // namespace

bool Lexicon::loadFile(const Text& path, std::string* error) {
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    if (!in) { if (error) *error = "dictionary file not found"; return false; }
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return loadJson(bytes, error);
}

bool Lexicon::loadJson(std::string_view bytes, std::string* error) {
    Lexicon next;
    const auto root = json::parse(bytes);
    const auto* entries = root ? root->find("entries") : nullptr;
    if (!root || !root->isObject() || !entries || !entries->isObject()) {
        if (error) *error = "invalid dictionary JSON";
        return false;
    }
    if (const auto* m = root->find("meta"); m && m->isObject()) {
        next.meta_.name = stringOr(m->find("name"));
        next.meta_.version = stringOr(m->find("version"));
        next.meta_.license = stringOr(m->find("license"));
        next.meta_.source = stringOr(m->find("source"));
    }
    for (const auto& [headword, value] : entries->object) {
        const std::string key = lowerAscii(headword);
        auto add = [&](const json::Value& item) {
            if (!item.isObject()) return;
            Record r;
            r.key = key;
            r.partOfSpeech = stringOr(item.find("pos"));
            r.definition = stringOr(item.find("definition"));
            r.chinese = stringOr(item.find("zh"));
            r.ipa = strings(item.find("ipa"));
            r.forms = strings(item.find("forms"));
            r.collocations = strings(item.find("collocations"));
            if (!r.ipa.empty() || !r.definition.empty() || !r.chinese.empty() || !r.collocations.empty())
                next.entries_.push_back(std::move(r));
        };
        if (value.isArray()) for (const auto& item : value.array) add(item);
        else add(value);
    }
    // Index exactly what lookup() can answer, so knows() never claims a word the entries lost.
    for (const auto& record : next.entries_) {
        next.known_.insert(record.key);
        for (const auto& form : record.forms) next.known_.insert(lowerAscii(form));
    }
    if (error) error->clear();
    *this = std::move(next);
    return true;
}

size_t Lexicon::size() const {
    size_t count = 0;
    std::string last;
    bool have = false;
    for (const auto& record : entries_) {
        if (!have || record.key != last) {
            ++count;
            last = record.key;
            have = true;
        }
    }
    return count;
}

bool Lexicon::knows(View text) const {
    const std::string key = lowerAscii(trimmedUtf8(text));
    return !key.empty() && known_.find(key) != known_.end();
}

Lookup Lexicon::lookup(View text) const {
    Lookup out;
    const std::string shown = trimmedUtf8(text);
    const std::string query = lowerAscii(shown);
    if (query.empty()) return out;
    for (const auto& r : entries_) {
        bool matched = query == r.key;
        if (!matched) for (const auto& form : r.forms)
            if (query == lowerAscii(form)) { matched = true; break; }
        if (!matched) continue;
        if (!out.found) {
            out.found = true;
            out.lemma = r.key;
            out.matchedForm = shown;
        }
        appendUnique(out.ipa, r.ipa);
        appendUnique(out.collocations, r.collocations);
        if (!r.partOfSpeech.empty() || !r.definition.empty() || !r.chinese.empty()) {
            const bool duplicate = std::any_of(out.senses.begin(), out.senses.end(), [&](const Sense& s) {
                return s.partOfSpeech == r.partOfSpeech && s.definition == r.definition && s.chinese == r.chinese;
            });
            if (!duplicate) out.senses.push_back({r.partOfSpeech, r.definition, r.chinese});
        }
    }
    return out;
}

std::string formatBriefUtf8(const Lookup& lookup) {
    if (!lookup.found) return {};
    std::string out;
    for (const auto& ipa : lookup.ipa) {
        if (ipa.empty()) continue;
        if (!out.empty()) out += ' ';
        out += '/'; out += ipa; out += '/';
    }
    for (const auto& sense : lookup.senses) {
        std::string piece;
        if (!sense.partOfSpeech.empty()) piece = sense.partOfSpeech + " ";
        piece += !sense.chinese.empty() ? sense.chinese : sense.definition;
        if (piece.empty()) continue;
        if (!out.empty()) out += "；";
        out += piece;
    }
    if (!lookup.lemma.empty() && lowerAscii(lookup.lemma) != lowerAscii(lookup.matchedForm)) {
        if (!out.empty()) out += " · ";
        out += "原形 " + lookup.lemma;
    }
    return out;
}

Text formatBrief(const Lookup& lookup) {
    try { return fromUtf8(formatBriefUtf8(lookup)); } catch (...) { return {}; }
}
} // namespace reader::dictionary
