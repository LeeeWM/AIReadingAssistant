#include "dictionary/eudic.h"
#include <windows.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <type_traits>
#include <unordered_map>

namespace reader::dictionary {
namespace {
using sqlite3 = void;
using sqlite3_stmt = void;

// Same approach as storage/learning.cpp: winsqlite3.dll ships with Windows, so the app keeps
// zero third-party dependencies and never bundles a database engine of its own.
using Open16Fn = int (__cdecl *)(const void*, sqlite3**);
using CloseFn = int (__cdecl *)(sqlite3*);
using PrepareFn = int (__cdecl *)(sqlite3*, const char*, int, sqlite3_stmt**, const char**);
using BindTextFn = int (__cdecl *)(sqlite3_stmt*, int, const char*, int, void (*)(void*));
using StepFn = int (__cdecl *)(sqlite3_stmt*);
using FinalizeFn = int (__cdecl *)(sqlite3_stmt*);
using ColumnTextFn = const unsigned char* (__cdecl *)(sqlite3_stmt*, int);

struct SqliteApi {
    HMODULE module{};
    Open16Fn open16{};
    CloseFn close{};
    PrepareFn prepare{};
    BindTextFn bindText{};
    StepFn step{};
    FinalizeFn finalize{};
    ColumnTextFn columnText{};

    SqliteApi() {
        module = LoadLibraryW(L"winsqlite3.dll");
        if (!module) return;
        auto load = [&](auto& slot, const char* name) {
            slot = reinterpret_cast<std::remove_reference_t<decltype(slot)>>(GetProcAddress(module, name));
        };
        load(open16, "sqlite3_open16");
        load(close, "sqlite3_close");
        load(prepare, "sqlite3_prepare_v2");
        load(bindText, "sqlite3_bind_text");
        load(step, "sqlite3_step");
        load(finalize, "sqlite3_finalize");
        load(columnText, "sqlite3_column_text");
    }
    bool ok() const {
        return module && open16 && close && prepare && bindText && step && finalize && columnText;
    }
};

SqliteApi& sqlite() {
    static SqliteApi api;
    return api;
}

constexpr int kOk = 0;
constexpr int kRow = 100;
constexpr int kBusy = 5;
constexpr int kLocked = 6;
// The only index schema this reader understands: rich text bodies written by
// tools/import_eudic_dicts.py (see "Rich text" there, and dictionary/richtext.h here).
constexpr const char* kEudicSchemaVersion = "2";

void (*transientDestructor())(void*) {
    return reinterpret_cast<void (__cdecl *)(void*)>(static_cast<intptr_t>(-1));
}

std::string toUtf8(View text) {
    try { return utf8(text); } catch (...) { return {}; }
}

std::wstring asciiLower(View text) {
    std::wstring out;
    out.reserve(text.size());
    for (wchar_t c : text) out += (c >= L'A' && c <= L'Z') ? wchar_t(c - L'A' + L'a') : c;
    return out;
}

bool endsWith(const std::wstring& text, std::wstring_view tail) {
    return text.size() >= tail.size() &&
           text.compare(text.size() - tail.size(), tail.size(), tail) == 0;
}
} // namespace

const char* eudicSourceKey(EudicSource source) {
    return source == EudicSource::Etymology ? "etymology" : "comprehensive";
}

std::wstring eudicSourceLabel(EudicSource source) {
    return source == EudicSource::Etymology ? L"优词英语词源词典" : L"英汉大词典（第2版）";
}

std::vector<std::string> EudicLookup::ipa() const {
    std::vector<std::string> out;
    for (const auto& e : entry) {
        if (e.ipa.empty()) continue;
        if (std::find(out.begin(), out.end(), e.ipa) == out.end()) out.push_back(e.ipa);
    }
    return out;
}

namespace {
std::string trimmedAscii(const std::string& text) {
    size_t a = 0, b = text.size();
    while (a < b && (text[a] == ' ' || text[a] == '\t' || text[a] == '\r' || text[a] == '\n')) ++a;
    while (b > a && (text[b - 1] == ' ' || text[b - 1] == '\t' || text[b - 1] == '\r' ||
                     text[b - 1] == '\n'))
        --b;
    return text.substr(a, b - a);
}
std::string withSlashes(std::string value) {
    value = trimmedAscii(value);
    while (!value.empty() && (value.front() == '/' || value.front() == '[')) value.erase(0, 1);
    while (!value.empty() && (value.back() == '/' || value.back() == ']')) value.pop_back();
    value = trimmedAscii(value);
    return value.empty() ? std::string() : "/" + value + "/";
}
} // namespace

PhoneticPair splitIpaPair(const std::string& ipa) {
    PhoneticPair out;
    std::string text = trimmedAscii(ipa);
    if (text.empty()) return out;
    // A legacy vocabulary row joined two readings with spaces ("/ɪnˈdeləbl/ /ɪnˌdelɪˈbɪlətɪ/"):
    // keep the first /…/ group only, never treat the rest as a British/American pair.
    if (text.front() == '/') {
        const size_t close = text.find('/', 1);
        if (close != std::string::npos && !trimmedAscii(text.substr(close + 1)).empty())
            text = text.substr(0, close + 1);
    }
    // One outer pair of slashes may wrap both readings ("/ɡrɑːnt; ɡrænt/").
    const size_t same = text.find(';');
    if (same != std::string::npos) {
        out.uk = withSlashes(text.substr(0, same));
        out.us = withSlashes(text.substr(same + 1));
    } else {
        out.uk = withSlashes(text);
        out.us = out.uk;         // one reading: the accents share it
    }
    out.found = !out.uk.empty() || !out.us.empty();
    return out;
}

std::string normalizeKey(View word) {
    std::string out;
    for (char c : toUtf8(word)) {
        if (c >= 'A' && c <= 'Z') out += char(c - 'A' + 'a');
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (unsigned char)c >= 0x80)
            out += c;
    }
    return out;
}

std::vector<std::string> lookupCandidates(View word) {
    std::vector<std::string> out;
    auto push = [&out](const std::string& key) {
        if (!key.empty() && std::find(out.begin(), out.end(), key) == out.end()) out.push_back(key);
    };
    const std::wstring lower = asciiLower(word);
    // Drops one inflection ending; `restore` is the vowel the spelling puts back
    // (trying -> try is handled separately, making -> make through the trailing e).
    auto addStem = [&](size_t drop, std::wstring_view restore) {
        std::wstring stem = lower.substr(0, lower.size() - drop);
        if (stem.empty()) return;
        push(toUtf8(stem));
        stem += restore;
        push(toUtf8(stem));
    };
    push(normalizeKey(word));
    // Tried in the order that reaches a real headword most often:
    // -ies / -ied -> -y, -es, -s, -ing, -ed, -d, -ly, plus the bare stem.
    if (endsWith(lower, L"ies") && lower.size() > 3)
        push(toUtf8(lower.substr(0, lower.size() - 3) + L"y"));
    if (endsWith(lower, L"ied") && lower.size() > 3)
        push(toUtf8(lower.substr(0, lower.size() - 3) + L"y"));
    if (endsWith(lower, L"es") && lower.size() > 2) addStem(2, L"");
    if (endsWith(lower, L"s") && lower.size() > 1) addStem(1, L"");
    if (endsWith(lower, L"ing") && lower.size() > 3) addStem(3, L"e");
    if (endsWith(lower, L"ed") && lower.size() > 2) addStem(2, L"e");
    if (endsWith(lower, L"d") && lower.size() > 1) addStem(1, L"");
    if (endsWith(lower, L"ly") && lower.size() > 2) addStem(2, L"");
    return out;
}

struct EudicIndex::Impl {
    sqlite3* db{};
    std::unordered_map<std::string, EudicLookup> cache;
    // Existence answers for the phrase probe, kept apart from the full-entry cache.
    std::unordered_map<std::string, bool> known;
    std::unordered_map<std::string, PhoneticPair> phonCache;
    // -1 unknown, 0 no `phonetics` table (older index), 1 present.
    int hasPhonetics{-1};

    ~Impl() { shutdown(); }
    void shutdown() {
        if (db && sqlite().close) sqlite().close(db);
        db = nullptr;
        cache.clear();
        known.clear();
        phonCache.clear();
        hasPhonetics = -1;
    }
    bool phoneticsTable() {
        if (hasPhonetics >= 0) return hasPhonetics == 1;
        sqlite3_stmt* stmt = nullptr;
        hasPhonetics = 0;
        if (sqlite().prepare(db, "SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = "
                                 "'phonetics' LIMIT 1", -1, &stmt, nullptr) == kOk && stmt) {
            int rc = sqlite().step(stmt);
            while (rc == kBusy || rc == kLocked) rc = sqlite().step(stmt);
            if (rc == kRow) hasPhonetics = 1;
        }
        if (stmt) sqlite().finalize(stmt);
        return hasPhonetics == 1;
    }
    PhoneticPair phoneticRow(const std::string& key) {
        PhoneticPair out;
        sqlite3_stmt* stmt = nullptr;
        if (sqlite().prepare(db, "SELECT uk, us FROM phonetics WHERE norm = ?1 LIMIT 1", -1, &stmt,
                             nullptr) != kOk) {
            if (stmt) sqlite().finalize(stmt);
            return out;
        }
        if (sqlite().bindText(stmt, 1, key.data(), int(key.size()), transientDestructor()) == kOk) {
            int rc = sqlite().step(stmt);
            while (rc == kBusy || rc == kLocked) rc = sqlite().step(stmt);
            if (rc == kRow) {
                auto column = [&](int index) {
                    const unsigned char* text = sqlite().columnText(stmt, index);
                    return text ? std::string(reinterpret_cast<const char*>(text)) : std::string();
                };
                out.uk = column(0);
                out.us = column(1);
                out.found = !out.uk.empty() || !out.us.empty();
            }
        }
        sqlite().finalize(stmt);
        return out;
    }
    bool exists(const std::string& key) {
        if (!db || key.empty()) return false;
        if (const auto it = known.find(key); it != known.end()) return it->second;
        bool found = false;
        sqlite3_stmt* stmt = nullptr;
        const bool prepared = sqlite().prepare(db, "SELECT 1 FROM entries WHERE norm = ?1 LIMIT 1",
                                               -1, &stmt, nullptr) == kOk;
        if (prepared && stmt &&
            sqlite().bindText(stmt, 1, key.data(), int(key.size()), transientDestructor()) == kOk) {
            int rc = sqlite().step(stmt);
            while (rc == kBusy || rc == kLocked) rc = sqlite().step(stmt);
            found = rc == kRow;
        }
        if (stmt) sqlite().finalize(stmt);
        if (known.size() >= 128) known.clear();
        known.emplace(key, found);
        return found;
    }
    // One row per book: prefers the headword exactly as written, then the longest body
    // (a book can carry both `duck` and a stub re-print of the same word).
    EudicEntry query(const std::string& key, EudicSource source, const std::string& exact) {
        EudicEntry out;
        if (!db || key.empty()) return out;
        static const char* kSql =
            "SELECT title, headword, ipa, body FROM entries WHERE norm = ?1 AND source = ?2 "
            "ORDER BY (headword = ?3) DESC, length(body) DESC LIMIT 1";
        sqlite3_stmt* stmt = nullptr;
        if (sqlite().prepare(db, kSql, -1, &stmt, nullptr) != kOk) {
            if (stmt) sqlite().finalize(stmt);
            return out;
        }
        const std::string sourceKey = eudicSourceKey(source);
        const void* params[3] = {&key, &sourceKey, &exact};
        for (int i = 0; i < 3; ++i) {
            const auto& value = *static_cast<const std::string*>(params[i]);
            if (sqlite().bindText(stmt, i + 1, value.data(), int(value.size()), transientDestructor()) != kOk) {
                sqlite().finalize(stmt);
                return out;
            }
        }
        int rc = sqlite().step(stmt);
        while (rc == kBusy || rc == kLocked) rc = sqlite().step(stmt);
        if (rc == kRow) {
            auto column = [&](int index) {
                const unsigned char* text = sqlite().columnText(stmt, index);
                return text ? std::string(reinterpret_cast<const char*>(text)) : std::string();
            };
            out.title = column(0);
            out.headword = column(1);
            out.ipa = column(2);
            out.body = column(3);
            out.found = !out.body.empty();
            if (out.title.empty()) out.title = toUtf8(eudicSourceLabel(source));
        }
        sqlite().finalize(stmt);
        return out;
    }
};

EudicIndex::EudicIndex() : impl_(std::make_unique<Impl>()) {}
EudicIndex::~EudicIndex() = default;

Text EudicIndex::defaultPath() {
    wchar_t overridePath[2048]{};
    const DWORD n = GetEnvironmentVariableW(L"READING_ASSISTANT_EUDIC_DB", overridePath, 2048);
    if (n && n < 2048) return Text(overridePath, n);
    wchar_t appData[MAX_PATH * 4]{};
    const DWORD m = GetEnvironmentVariableW(L"APPDATA", appData, MAX_PATH * 4);
    Text base = m && m < MAX_PATH * 4 ? Text(appData, m) : Text();
    return base + L"\\ReadingAssistant\\eudic-dicts.db";
}

bool EudicIndex::open(const Text& path, std::string* error) {
    close();
    path_ = path;
    if (path.empty()) {
        if (error) *error = "no index path";
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::exists(std::filesystem::path(path), ec)) {
        if (error) *error = "index file not found (run tools/import_eudic_dicts.py)";
        return false;
    }
    if (!sqlite().ok()) {
        if (error) *error = "winsqlite3.dll is not available";
        return false;
    }
    sqlite3* db = nullptr;
    if (sqlite().open16(path.c_str(), &db) != kOk || !db) {
        if (db) sqlite().close(db);
        if (error) *error = "cannot open the index file";
        return false;
    }
    impl_->db = db;
    // The index may be half written or from another schema: check before trusting it. Schema
    // 2 stores the entry's rich text (词头 / 词性 / 义项 / 例句 / 词根词缀); an index written by
    // an older tool holds plain text only, which would lose the layout the popup now draws, so
    // it is refused and the 词典 area simply stays away until the index is rebuilt.
    sqlite3_stmt* stmt = nullptr;
    bool ok = false;
    std::string found;
    if (sqlite().prepare(db, "SELECT value FROM meta WHERE key = 'schema'", -1, &stmt, nullptr) == kOk) {
        int rc = sqlite().step(stmt);
        while (rc == kBusy || rc == kLocked) rc = sqlite().step(stmt);
        if (rc == kRow) {
            const unsigned char* text = sqlite().columnText(stmt, 0);
            if (text) found = reinterpret_cast<const char*>(text);
            ok = found == kEudicSchemaVersion;
        }
        sqlite().finalize(stmt);
    }
    if (!ok) {
        close();
        if (error)
            *error = "index schema " + (found.empty() ? std::string("?") : found) +
                     " is not supported, need " + kEudicSchemaVersion +
                     " (rebuild it with tools/import_eudic_dicts.py)";
        return false;
    }
    return true;
}

void EudicIndex::close() {
    if (impl_) impl_->shutdown();
}

bool EudicIndex::loaded() const { return impl_ && impl_->db != nullptr; }

int EudicIndex::entryCount(EudicSource source) const {
    if (!loaded()) return 0;
    sqlite3_stmt* stmt = nullptr;
    int count = 0;
    if (sqlite().prepare(impl_->db, "SELECT COUNT(*) FROM entries WHERE source = ?1", -1, &stmt,
                         nullptr) != kOk) {
        if (stmt) sqlite().finalize(stmt);
        return 0;
    }
    const std::string key = eudicSourceKey(source);
    sqlite().bindText(stmt, 1, key.data(), int(key.size()), transientDestructor());
    int rc = sqlite().step(stmt);
    while (rc == kBusy || rc == kLocked) rc = sqlite().step(stmt);
    if (rc == kRow) {
        const unsigned char* text = sqlite().columnText(stmt, 0);
        if (text) count = std::atoi(reinterpret_cast<const char*>(text));
    }
    sqlite().finalize(stmt);
    return count;
}

EudicLookup EudicIndex::lookup(View word) {
    EudicLookup result;
    if (!loaded() || word.empty()) return result;
    const std::string cacheKey = toUtf8(word);
    if (const auto it = impl_->cache.find(cacheKey); it != impl_->cache.end()) return it->second;
    const std::string exact = cacheKey;
    for (const std::string& candidate : lookupCandidates(word)) {
        for (int i = 0; i < kEudicSourceCount; ++i) {
            const EudicSource source = static_cast<EudicSource>(i);
            if (result[source].found) continue;
            EudicEntry entry = impl_->query(candidate, source, exact);
            if (entry.found) result[source] = std::move(entry);
        }
        if (result[EudicSource::Etymology].found && result[EudicSource::Comprehensive].found) break;
    }
    if (impl_->cache.size() >= 64) impl_->cache.clear();
    impl_->cache.emplace(cacheKey, result);
    return result;
}

bool EudicIndex::knows(View word) {
    if (!loaded() || word.empty()) return false;
    // The spread of the phrase probe is unknown words, so the key is normalised once and the
    // answer cached; no body, no ordering, no per-book work.
    return impl_->exists(normalizeKey(word));
}

PhoneticPair EudicIndex::phonetics(View word) {
    PhoneticPair result;
    if (!loaded() || word.empty() || !impl_->phoneticsTable()) return result;
    const std::string cacheKey = toUtf8(word);
    if (const auto it = impl_->phonCache.find(cacheKey); it != impl_->phonCache.end())
        return it->second;
    for (const std::string& candidate : lookupCandidates(word)) {
        result = impl_->phoneticRow(candidate);
        if (result.found) break;
    }
    if (impl_->phonCache.size() >= 64) impl_->phonCache.clear();
    impl_->phonCache.emplace(cacheKey, result);
    return result;
}
} // namespace reader::dictionary
