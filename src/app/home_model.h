#pragma once
#include "app/config.h"
#include "app/controller.h"
#include "dictionary/lexicon.h"
#include "storage/learning.h"
#include <string>
#include <vector>

namespace reader::app::home {
// Presentation helpers for the hub window. Pure functions so they can be unit-tested
// without creating any window.
enum class Tone { Ok, Busy, Idle, Error };

struct ServiceStatus {
    std::wstring caption;  // small caption above the title
    std::wstring title;    // large status line
    std::wstring detail;   // supporting line
    std::wstring sidebar;  // short line for the sidebar footer
    Tone tone{Tone::Idle};
};

// "ctrl+alt+q" -> "Ctrl + Alt + Q"
std::wstring hotkeyDisplay(const std::wstring& hotkey);
// word/phrase/sentence/nuance/concept -> Chinese label
std::wstring modeLabel(const std::string& mode);
// "2026-12-16 13:44:05" -> "12-16 13:44"
std::wstring shortDate(const std::string& created);
// First non-empty line, trimmed.
std::wstring firstLine(const std::string& text);
ServiceStatus describeService(ModelState state, long long loadMs, LifecycleMode mode,
                              const std::wstring& hotkey, bool hotkeyActive,
                              const std::wstring& lastError);
// Case-insensitive substring filter over selected/answer/note/definition/sentence.
std::vector<size_t> filterVocabulary(const std::vector<storage::VocabEntry>& items,
                                     const std::wstring& query);
// Main line and supporting line for the offline dictionary tile.
std::wstring dictionaryStatus(const dictionary::Lexicon& lexicon, std::wstring* detail);
std::wstring lifecycleHint(LifecycleMode mode);
std::wstring vocabMeta(const storage::VocabEntry& entry);
} // namespace reader::app::home