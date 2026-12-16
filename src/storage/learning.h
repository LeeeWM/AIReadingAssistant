#pragma once
#include "core/selection.h"
#include <cstddef>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace reader::storage {
// Defaults are private: history and result cache stay off until the user opts in.
// Saving an explicit vocabulary item is always user-triggered; keeping the original
// sentence is an option the user can turn off.
struct Settings {
    bool historyEnabled{false};
    bool saveSentence{true};
    bool cacheEnabled{false};
    size_t historyLimit{200};
    size_t cacheLimit{100};
};
struct HistoryEntry {
    std::string id, created, mode, selected, context, answer;
};
struct VocabEntry {
    // ipa = legacy combined field; ipaUk / ipaUs = 英式 / 美式 音标 (empty on older rows).
    std::string id, created, mode, selected, ipa, ipaUk, ipaUs, partOfSpeech, definition,
                sentence, answer, note, source;
};
struct CacheFields {
    Text selected, context;
    size_t start{}, end{};
    int level{}, mode{};
    std::string model, quantization, promptVersion{"c4d93f90b042"}, language{"zh-Hans"}, dictionaryVersion;
    // Generation parameters that can change the answer (e.g. temperature).
    std::string generation;
};
struct CacheEntry {
    std::string key, created, answer;
};
// Current result-cache occupancy and the limits enforced on every write.
struct CacheUsage {
    size_t entries{};
    size_t bytes{};     // sum of answer UTF-8 sizes
    size_t maxEntries{5000};
    size_t maxBytes{50u * 1024u * 1024u};
};

// Stable key covering every field that changes an answer (requirement 5.2).
std::string cacheKey(const CacheFields& fields);
// UTF-8 CSV with BOM and RFC-4180 quoting for spreadsheet export.
std::string toCsv(bool vocabulary, const std::vector<HistoryEntry>& history,
                  const std::vector<VocabEntry>& vocab);

// Local SQLite store backed by the system winsqlite3.dll (Windows 11), so no
// third-party runtime is bundled. All text columns are stored as UTF-8.
class LearningStore {
public:
    explicit LearningStore(std::filesystem::path path);
    ~LearningStore();
    LearningStore(const LearningStore&) = delete;
    LearningStore& operator=(const LearningStore&) = delete;

    bool ready() const { return db_ != nullptr; }
    Settings settings() const;
    std::vector<HistoryEntry> history() const;
    std::vector<VocabEntry> vocabulary() const;

    bool setHistoryEnabled(bool enabled);
    bool setCacheEnabled(bool enabled);
    bool setSaveSentence(bool enabled);

    // One-time onboarding flag kept in the meta table: true once a lookup has finished
    // successfully, whatever the history / cache settings are. The hub window uses it to
    // fold the 怎么用 card away. Returns true only when the stored value actually changed.
    bool lookedUp() const { std::lock_guard lock(mutex_); return lookedUp_; }
    bool markLookedUp();

    bool recordHistory(HistoryEntry entry);
    bool addVocabulary(VocabEntry entry);
    bool updateNote(std::string_view id, std::string_view note);
    // User-entered reading source (optional); never filled automatically.
    bool updateSource(std::string_view id, std::string_view source);
    bool removeVocabulary(std::string_view id);
    bool clearHistory();
    bool clearVocabulary();

    // Only complete successful answers may enter the cache.
    bool cachePut(const CacheFields& fields, std::string answer, bool completeSuccess);
    bool cacheLookup(const CacheFields& fields, std::string* answer) const;
    bool clearCache();
    // Engine result-cache limits from config.json (defaults 5000 entries / 50 MB).
    // Raises/lowers the limit and evicts the oldest entries immediately if it shrank.
    bool setCacheLimits(size_t maxEntries, size_t maxBytes);
    CacheUsage cacheUsage() const;

    bool exportFile(bool vocabulary, const Text& path, std::string* error = nullptr) const;

private:
    bool openDatabase();
    bool load();
    bool writeSettings();
    bool writeMeta(const char* key, const std::string& value);
    bool insertHistory(const HistoryEntry& entry);
    bool deleteHistory(const std::string& id);
    bool insertVocabulary(const VocabEntry& entry);
    bool deleteVocabulary(const std::string& id);
    bool updateVocabularyNote(const std::string& id, const std::string& note);
    bool updateVocabularySource(const std::string& id, const std::string& source);
    size_t cacheBytesLocked() const;
    bool insertCache(const CacheEntry& entry);
    bool deleteCache(const std::string& key);

    std::filesystem::path path_;
    Settings settings_;
    bool lookedUp_{};
    std::vector<HistoryEntry> history_;
    std::vector<VocabEntry> vocab_;
    std::vector<CacheEntry> cache_;
    size_t cacheMaxEntries_{5000};
    size_t cacheMaxBytes_{50u * 1024u * 1024u};
    void* db_{};
    mutable std::mutex mutex_;
};
} // namespace reader::storage
