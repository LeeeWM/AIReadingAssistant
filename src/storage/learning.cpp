#include "storage/learning.h"
#include "core/json.h"
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <type_traits>
#include <windows.h>

namespace reader::storage {
namespace {
using sqlite3 = void;
using sqlite3_stmt = void;

using Open16Fn = int (__cdecl *)(const void*, sqlite3**);
using CloseFn = int (__cdecl *)(sqlite3*);
using ExecFn = int (__cdecl *)(sqlite3*, const char*, int (*)(void*, int, char**, char**), void*, char**);
using FreeFn = void (__cdecl *)(void*);
using PrepareFn = int (__cdecl *)(sqlite3*, const char*, int, sqlite3_stmt**, const char**);
using BindTextFn = int (__cdecl *)(sqlite3_stmt*, int, const char*, int, void (*)(void*));
using StepFn = int (__cdecl *)(sqlite3_stmt*);
using FinalizeFn = int (__cdecl *)(sqlite3_stmt*);
using ColumnTextFn = const unsigned char* (__cdecl *)(sqlite3_stmt*, int);
using ChangesFn = int (__cdecl *)(sqlite3*);
using ColumnCountFn = int (__cdecl *)(sqlite3_stmt*);

struct SqliteApi {
    HMODULE module{};
    Open16Fn open16{};
    CloseFn close{};
    ExecFn exec{};
    FreeFn freeText{};
    PrepareFn prepare{};
    BindTextFn bindText{};
    StepFn step{};
    FinalizeFn finalize{};
    ColumnTextFn columnText{};
    ChangesFn changes{};
    ColumnCountFn columnCount{};

    SqliteApi() {
        module = LoadLibraryW(L"winsqlite3.dll");
        if (!module) return;
        auto load = [&](auto& slot, const char* name) {
            slot = reinterpret_cast<std::remove_reference_t<decltype(slot)>>(GetProcAddress(module, name));
        };
        load(open16, "sqlite3_open16");
        load(close, "sqlite3_close");
        load(exec, "sqlite3_exec");
        load(freeText, "sqlite3_free");
        load(prepare, "sqlite3_prepare_v2");
        load(bindText, "sqlite3_bind_text");
        load(step, "sqlite3_step");
        load(finalize, "sqlite3_finalize");
        load(columnText, "sqlite3_column_text");
        load(changes, "sqlite3_changes");
        load(columnCount, "sqlite3_column_count");
    }
    bool ok() const {
        return module && open16 && close && exec && freeText && prepare && bindText && step &&
               finalize && columnText && changes && columnCount;
    }
};

SqliteApi& sqlite() {
    static SqliteApi api;
    return api;
}

constexpr int kOk = 0;
constexpr int kRow = 100;
constexpr int kDone = 101;
constexpr int kBusy = 5;
constexpr int kLocked = 6;

void (*transientDestructor())(void*) {
    return reinterpret_cast<void (__cdecl *)(void*)>(static_cast<intptr_t>(-1));
}

bool execSql(sqlite3* db, const char* sql) {
    char* error = nullptr;
    const int rc = sqlite().exec(db, sql, nullptr, nullptr, &error);
    if (error && sqlite().freeText) sqlite().freeText(error);
    return rc == kOk;
}

bool runSql(sqlite3* db, const char* sql, const std::vector<std::string>& params) {
    sqlite3_stmt* stmt = nullptr;
    if (!db || sqlite().prepare(db, sql, -1, &stmt, nullptr) != kOk) {
        if (stmt) sqlite().finalize(stmt);
        return false;
    }
    for (size_t i = 0; i < params.size(); ++i) {
        if (sqlite().bindText(stmt, int(i + 1), params[i].data(), int(params[i].size()),
                              transientDestructor()) != kOk) {
            sqlite().finalize(stmt);
            return false;
        }
    }
    int rc = sqlite().step(stmt);
    while ((rc == kBusy || rc == kLocked)) rc = sqlite().step(stmt);
    sqlite().finalize(stmt);
    return rc == kDone;
}

using Row = std::vector<std::string>;
bool querySql(sqlite3* db, const char* sql, std::vector<Row>* rows) {
    rows->clear();
    sqlite3_stmt* stmt = nullptr;
    if (!db || sqlite().prepare(db, sql, -1, &stmt, nullptr) != kOk) {
        if (stmt) sqlite().finalize(stmt);
        return false;
    }
    for (;;) {
        int rc = sqlite().step(stmt);
        while (rc == kBusy || rc == kLocked) rc = sqlite().step(stmt);
        if (rc == kRow) {
            Row row;
            const int columns = sqlite().columnCount(stmt);
            row.reserve(static_cast<size_t>(columns > 0 ? columns : 0));
            for (int col = 0; col < columns; ++col) {
                const unsigned char* text = sqlite().columnText(stmt, col);
                row.emplace_back(text ? reinterpret_cast<const char*>(text) : "");
            }
            rows->push_back(std::move(row));
        } else {
            sqlite().finalize(stmt);
            return rc == kDone;
        }
    }
}

std::string uriQuote(const std::string& value) {
    std::string out = "\"";
    for (char c : value) {
        if (c == '"') out += "\"\"";
        else out += c;
    }
    return out + "\"";
}

std::string createdNow() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
    localtime_s(&tm, &t);
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%d %H:%M:%S", &tm);
    return buf;
}
std::string makeId(std::string_view prefix) {
    static std::uint64_t sequence = 0;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::system_clock::now().time_since_epoch()).count();
    return std::string(prefix) + "-" + std::to_string(ms) + "-" + std::to_string(++sequence);
}
std::uint64_t fnv1a(std::string_view text, std::uint64_t seed) {
    std::uint64_t h = seed;
    for (unsigned char c : text) { h ^= c; h *= 1099511628211ULL; }
    return h;
}
std::string hex128(std::string_view text) {
    const auto a = fnv1a(text, 1469598103934665603ULL);
    const auto b = fnv1a(text, 1099511628211ULL);
    char buf[33];
    std::snprintf(buf, sizeof buf, "%016llx%016llx", (unsigned long long)a, (unsigned long long)b);
    return buf;
}
std::string csvCell(std::string value) {
    std::string out = "\"";
    for (char c : value) {
        if (c == '"') out += "\"\"";
        else out += c;
    }
    return out + "\"";
}
std::string wideToUtf8(const std::wstring& text) {
    try { return utf8(text); } catch (...) { return {}; }
}
std::string col(const Row& row, size_t index) {
    return index < row.size() ? row[index] : std::string();
}
} // namespace

std::string cacheKey(const CacheFields& f) {
    std::string canonical;
    auto add = [&](std::string_view value) {
        canonical += std::to_string(value.size()) + ":" + std::string(value) + "|";
    };
    add(wideToUtf8(f.selected));
    add(wideToUtf8(f.context));
    add(std::to_string(f.start));
    add(std::to_string(f.end));
    add(std::to_string(f.level));
    add(std::to_string(f.mode));
    add(f.model);
    add(f.quantization);
    add(f.promptVersion);
    add(f.language);
    add(f.dictionaryVersion);
    add(f.generation);
    return hex128(canonical);
}

std::string toCsv(bool vocabulary, const std::vector<HistoryEntry>& history,
                  const std::vector<VocabEntry>& vocab) {
    std::string out = "\xEF\xBB\xBF";
    if (vocabulary) {
        out += "word,ipa,ipa_uk,ipa_us,part_of_speech,definition,sentence,contextual_meaning,note,source,saved_at,id\r\n";
        for (const auto& e : vocab)
            out += csvCell(e.selected) + "," + csvCell(e.ipa) + "," + csvCell(e.ipaUk) + "," +
                   csvCell(e.ipaUs) + "," + csvCell(e.partOfSpeech) + "," +
                   csvCell(e.definition) + "," + csvCell(e.sentence) + "," + csvCell(e.answer) + "," +
                   csvCell(e.note) + "," + csvCell(e.source) + "," + csvCell(e.created) + "," +
                   csvCell(e.id) + "\r\n";
    } else {
        out += "selected,context,answer,mode,queried_at,id\r\n";
        for (const auto& e : history)
            out += csvCell(e.selected) + "," + csvCell(e.context) + "," + csvCell(e.answer) + "," +
                   csvCell(e.mode) + "," + csvCell(e.created) + "," + csvCell(e.id) + "\r\n";
    }
    return out;
}

LearningStore::LearningStore(std::filesystem::path path) : path_(std::move(path)) {
    if (openDatabase()) load();
}

LearningStore::~LearningStore() {
    if (db_ && sqlite().close) sqlite().close(static_cast<sqlite3*>(db_));
    db_ = nullptr;
}

bool LearningStore::openDatabase() {
    if (!sqlite().ok()) return false;
    std::error_code ec;
    if (path_.has_parent_path()) std::filesystem::create_directories(path_.parent_path(), ec);
    sqlite3* handle = nullptr;
    if (sqlite().open16(path_.c_str(), &handle) != kOk || !handle) {
        if (handle && sqlite().close) sqlite().close(handle);
        return false;
    }
    db_ = handle;
    const char* schema =
        "CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT NOT NULL);"
        "CREATE TABLE IF NOT EXISTS history(id TEXT PRIMARY KEY, created TEXT, mode TEXT,"
        " selected TEXT, context TEXT, answer TEXT);"
        "CREATE TABLE IF NOT EXISTS vocabulary(id TEXT PRIMARY KEY, created TEXT, mode TEXT,"
        " selected TEXT, ipa TEXT, ipaUk TEXT, ipaUs TEXT, partOfSpeech TEXT, definition TEXT,"
        " sentence TEXT, answer TEXT, note TEXT, source TEXT);"
        "CREATE TABLE IF NOT EXISTS cache(key TEXT PRIMARY KEY, created TEXT, answer TEXT);";
    if (!execSql(static_cast<sqlite3*>(db_), schema)) {
        sqlite().close(static_cast<sqlite3*>(db_));
        db_ = nullptr;
        return false;
    }
    // Databases written by an older build lack the 英/美 音标 columns: add them in place
    // (SQLite has no ADD COLUMN IF NOT EXISTS, so a failure simply means they are there).
    auto* db = static_cast<sqlite3*>(db_);
    std::vector<Row> columns;
    if (querySql(db, "PRAGMA table_info(vocabulary)", &columns)) {
        bool hasUk = false, hasUs = false;
        for (const auto& column : columns) {
            if (column.size() > 1 && column[1] == "ipaUk") hasUk = true;
            if (column.size() > 1 && column[1] == "ipaUs") hasUs = true;
        }
        if (!hasUk) execSql(db, "ALTER TABLE vocabulary ADD COLUMN ipaUk TEXT");
        if (!hasUs) execSql(db, "ALTER TABLE vocabulary ADD COLUMN ipaUs TEXT");
    }
    return true;
}

bool LearningStore::load() {
    auto* db = static_cast<sqlite3*>(db_);
    std::vector<Row> rows;
    if (querySql(db, "SELECT key, value FROM meta", &rows)) {
        for (const auto& row : rows) {
            const std::string key = col(row, 0), value = col(row, 1);
            auto parseBool = [&](bool& slot) {
                if (value == "0") slot = false;
                else if (value == "1") slot = true;
            };
            auto parseSize = [&](size_t& slot) {
                try {
                    const auto parsed = std::stoull(value);
                    if (parsed >= 1) slot = static_cast<size_t>(parsed);
                } catch (...) {}
            };
            if (key == "historyEnabled") parseBool(settings_.historyEnabled);
            else if (key == "saveSentence") parseBool(settings_.saveSentence);
            else if (key == "cacheEnabled") parseBool(settings_.cacheEnabled);
            else if (key == "historyLimit") parseSize(settings_.historyLimit);
            else if (key == "cacheLimit") parseSize(settings_.cacheLimit);
            else if (key == "lookedUp") parseBool(lookedUp_);
        }
    }
    history_.clear();
    if (querySql(db, "SELECT id, created, mode, selected, context, answer FROM history ORDER BY rowid DESC", &rows))
        for (const auto& row : rows)
            history_.push_back({col(row, 0), col(row, 1), col(row, 2), col(row, 3), col(row, 4), col(row, 5)});
    vocab_.clear();
    if (querySql(db, "SELECT id, created, mode, selected, ipa, ipaUk, ipaUs, partOfSpeech, definition,"
                     " sentence, answer, note, source FROM vocabulary ORDER BY rowid DESC", &rows))
        for (const auto& row : rows)
            vocab_.push_back({col(row, 0), col(row, 1), col(row, 2), col(row, 3), col(row, 4),
                              col(row, 5), col(row, 6), col(row, 7), col(row, 8), col(row, 9),
                              col(row, 10), col(row, 11), col(row, 12)});
    cache_.clear();
    if (querySql(db, "SELECT key, created, answer FROM cache ORDER BY rowid DESC", &rows))
        for (const auto& row : rows)
            cache_.push_back({col(row, 0), col(row, 1), col(row, 2)});
    return true;
}

bool LearningStore::writeMeta(const char* key, const std::string& value) {
    return runSql(static_cast<sqlite3*>(db_),
                  "INSERT INTO meta(key, value) VALUES(?, ?) "
                  "ON CONFLICT(key) DO UPDATE SET value=excluded.value",
                  {key, value});
}

bool LearningStore::writeSettings() {
    return writeMeta("historyEnabled", settings_.historyEnabled ? "1" : "0") &&
           writeMeta("saveSentence", settings_.saveSentence ? "1" : "0") &&
           writeMeta("cacheEnabled", settings_.cacheEnabled ? "1" : "0") &&
           writeMeta("historyLimit", std::to_string(settings_.historyLimit)) &&
           writeMeta("cacheLimit", std::to_string(settings_.cacheLimit));
}

Settings LearningStore::settings() const { std::lock_guard lock(mutex_); return settings_; }
std::vector<HistoryEntry> LearningStore::history() const { std::lock_guard lock(mutex_); return history_; }
std::vector<VocabEntry> LearningStore::vocabulary() const { std::lock_guard lock(mutex_); return vocab_; }

bool LearningStore::setHistoryEnabled(bool enabled) {
    std::lock_guard lock(mutex_);
    const bool old = settings_.historyEnabled;
    settings_.historyEnabled = enabled;
    if (!writeSettings()) { settings_.historyEnabled = old; return false; }
    return true;
}
bool LearningStore::setCacheEnabled(bool enabled) {
    std::lock_guard lock(mutex_);
    const bool old = settings_.cacheEnabled;
    settings_.cacheEnabled = enabled;
    if (!writeSettings()) { settings_.cacheEnabled = old; return false; }
    return true;
}
bool LearningStore::setSaveSentence(bool enabled) {
    std::lock_guard lock(mutex_);
    const bool old = settings_.saveSentence;
    settings_.saveSentence = enabled;
    if (!writeSettings()) { settings_.saveSentence = old; return false; }
    return true;
}

bool LearningStore::markLookedUp() {
    std::lock_guard lock(mutex_);
    if (lookedUp_ || !db_) return false;
    if (!writeMeta("lookedUp", "1")) return false;
    lookedUp_ = true;
    return true;
}

bool LearningStore::insertHistory(const HistoryEntry& e) {
    return runSql(static_cast<sqlite3*>(db_),
                  "INSERT OR REPLACE INTO history(id, created, mode, selected, context, answer)"
                  " VALUES(?, ?, ?, ?, ?, ?)",
                  {e.id, e.created, e.mode, e.selected, e.context, e.answer});
}
bool LearningStore::deleteHistory(const std::string& id) {
    return runSql(static_cast<sqlite3*>(db_), "DELETE FROM history WHERE id = ?", {id});
}
bool LearningStore::insertVocabulary(const VocabEntry& e) {
    return runSql(static_cast<sqlite3*>(db_),
                  "INSERT OR REPLACE INTO vocabulary(id, created, mode, selected, ipa, ipaUk, ipaUs,"
                  " partOfSpeech, definition, sentence, answer, note, source)"
                  " VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                  {e.id, e.created, e.mode, e.selected, e.ipa, e.ipaUk, e.ipaUs, e.partOfSpeech,
                   e.definition, e.sentence, e.answer, e.note, e.source});
}
bool LearningStore::deleteVocabulary(const std::string& id) {
    return runSql(static_cast<sqlite3*>(db_), "DELETE FROM vocabulary WHERE id = ?", {id});
}
bool LearningStore::updateVocabularyNote(const std::string& id, const std::string& note) {
    return runSql(static_cast<sqlite3*>(db_), "UPDATE vocabulary SET note = ? WHERE id = ?", {note, id}) &&
           sqlite().changes(static_cast<sqlite3*>(db_)) > 0;
}
bool LearningStore::updateVocabularySource(const std::string& id, const std::string& source) {
    return runSql(static_cast<sqlite3*>(db_), "UPDATE vocabulary SET source = ? WHERE id = ?", {source, id}) &&
           sqlite().changes(static_cast<sqlite3*>(db_)) > 0;
}
bool LearningStore::insertCache(const CacheEntry& e) {
    return runSql(static_cast<sqlite3*>(db_),
                  "INSERT OR REPLACE INTO cache(key, created, answer) VALUES(?, ?, ?)",
                  {e.key, e.created, e.answer});
}
bool LearningStore::deleteCache(const std::string& key) {
    return runSql(static_cast<sqlite3*>(db_), "DELETE FROM cache WHERE key = ?", {key});
}

bool LearningStore::recordHistory(HistoryEntry e) {
    std::lock_guard lock(mutex_);
    if (!settings_.historyEnabled || e.selected.empty() || e.answer.empty()) return false;
    if (e.id.empty()) e.id = makeId("h");
    if (e.created.empty()) e.created = createdNow();
    if (!insertHistory(e)) return false;
    history_.insert(history_.begin(), e);
    while (history_.size() > settings_.historyLimit) {
        const std::string oldest = history_.back().id;
        deleteHistory(oldest);
        history_.pop_back();
    }
    return true;
}
bool LearningStore::addVocabulary(VocabEntry e) {
    std::lock_guard lock(mutex_);
    if (e.selected.empty() || e.answer.empty()) return false;
    if (e.id.empty()) e.id = makeId("v");
    if (e.created.empty()) e.created = createdNow();
    if (!settings_.saveSentence) e.sentence.clear();
    if (!insertVocabulary(e)) return false;
    vocab_.insert(vocab_.begin(), std::move(e));
    return true;
}
bool LearningStore::updateNote(std::string_view id, std::string_view note) {
    std::lock_guard lock(mutex_);
    const std::string key(id), text(note);
    for (auto& e : vocab_) {
        if (e.id != key) continue;
        if (!updateVocabularyNote(key, text)) return false;
        e.note = text;
        return true;
    }
    return false;
}
bool LearningStore::updateSource(std::string_view id, std::string_view source) {
    std::lock_guard lock(mutex_);
    const std::string key(id), text(source);
    for (auto& e : vocab_) {
        if (e.id != key) continue;
        if (!updateVocabularySource(key, text)) return false;
        e.source = text;
        return true;
    }
    return false;
}
bool LearningStore::removeVocabulary(std::string_view id) {
    std::lock_guard lock(mutex_);
    const std::string key(id);
    const auto old = vocab_.size();
    auto it = std::find_if(vocab_.begin(), vocab_.end(), [&](const auto& e) { return e.id == key; });
    if (it == vocab_.end()) return false;
    if (!deleteVocabulary(key)) return false;
    vocab_.erase(it);
    return vocab_.size() != old;
}
bool LearningStore::clearHistory() {
    std::lock_guard lock(mutex_);
    if (!execSql(static_cast<sqlite3*>(db_), "DELETE FROM history")) return false;
    history_.clear();
    return true;
}
bool LearningStore::clearVocabulary() {
    std::lock_guard lock(mutex_);
    if (!execSql(static_cast<sqlite3*>(db_), "DELETE FROM vocabulary")) return false;
    vocab_.clear();
    return true;
}
bool LearningStore::clearCache() {
    std::lock_guard lock(mutex_);
    if (!execSql(static_cast<sqlite3*>(db_), "DELETE FROM cache")) return false;
    cache_.clear();
    return true;
}

size_t LearningStore::cacheBytesLocked() const {
    size_t total = 0;
    for (const auto& e : cache_) total += e.answer.size();
    return total;
}

bool LearningStore::setCacheLimits(size_t maxEntries, size_t maxBytes) {
    std::lock_guard lock(mutex_);
    cacheMaxEntries_ = maxEntries ? maxEntries : 1;
    cacheMaxBytes_ = maxBytes ? maxBytes : 1;
    while (!cache_.empty() && (cache_.size() > cacheMaxEntries_ ||
                               cacheBytesLocked() > cacheMaxBytes_)) {
        const std::string oldest = cache_.back().key;
        deleteCache(oldest);
        cache_.pop_back();
    }
    return true;
}

CacheUsage LearningStore::cacheUsage() const {
    std::lock_guard lock(mutex_);
    CacheUsage usage;
    usage.entries = cache_.size();
    usage.bytes = cacheBytesLocked();
    usage.maxEntries = cacheMaxEntries_;
    usage.maxBytes = cacheMaxBytes_;
    return usage;
}

bool LearningStore::cachePut(const CacheFields& fields, std::string answer, bool completeSuccess) {
    std::lock_guard lock(mutex_);
    if (!settings_.cacheEnabled || !completeSuccess || answer.empty()) return false;
    // A single answer above the byte cap can never fit the cache: skip it instead of writing
    // then immediately evicting it (which would leave the cache empty and report a write).
    if (answer.size() > cacheMaxBytes_) return false;
    CacheEntry entry{cacheKey(fields), createdNow(), std::move(answer)};
    if (!insertCache(entry)) return false;
    const std::string key = entry.key;
    std::erase_if(cache_, [&](const auto& e) { return e.key == key; });
    cache_.insert(cache_.begin(), std::move(entry));
    // Newest first: the oldest entries sit at the back and are evicted until both the entry
    // count and the byte budget fit.
    while (!cache_.empty() && (cache_.size() > cacheMaxEntries_ ||
                               cacheBytesLocked() > cacheMaxBytes_)) {
        const std::string oldest = cache_.back().key;
        deleteCache(oldest);
        cache_.pop_back();
    }
    return true;
}
bool LearningStore::cacheLookup(const CacheFields& fields, std::string* answer) const {
    std::lock_guard lock(mutex_);
    if (!settings_.cacheEnabled) return false;
    const std::string key = cacheKey(fields);
    for (const auto& e : cache_) {
        if (e.key == key) {
            if (answer) *answer = e.answer;
            return true;
        }
    }
    return false;
}
bool LearningStore::exportFile(bool vocabulary, const Text& path, std::string* error) const {
    std::vector<HistoryEntry> historyCopy;
    std::vector<VocabEntry> vocabCopy;
    if (vocabulary) vocabCopy = this->vocabulary();
    else historyCopy = this->history();
    const auto csv = toCsv(vocabulary, historyCopy, vocabCopy);
    std::ofstream out(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
    if (!out) { if (error) *error = "cannot open export file"; return false; }
    out.write(csv.data(), static_cast<std::streamsize>(csv.size()));
    if (!out) { if (error) *error = "cannot write export file"; return false; }
    if (error) error->clear();
    return true;
}
} // namespace reader::storage
