#pragma once
#include "dictionary/lexicon.h"
#include "storage/learning.h"
#include <windows.h>
#include <string>
#include <vector>

namespace reader::app {
// Modeless native window for the vocabulary book and optional query history:
// search, inspect, edit notes, delete/clear, toggle privacy settings and export CSV.
class LearningWindow {
public:
    LearningWindow(HINSTANCE instance, HWND owner, storage::LearningStore* store,
                   const dictionary::Lexicon* lexicon);
    ~LearningWindow();
    bool create();
    void show();
    void refresh();
    HWND hwnd() const { return hwnd_; }

private:
    enum class View { Vocab, History };
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT handle(UINT msg, WPARAM w, LPARAM l);
    int sc(int v) const;
    void layout();
    void refreshList();
    void refreshDetail();
    void refreshSettings();
    void saveNote();
    void removeSelected();
    void clearCurrent();
    void exportCurrent();
    void applySearch();
    void setStatus(const std::wstring& text);
    int selectedSourceIndex() const;

    HINSTANCE instance_;
    HWND owner_{};
    HWND hwnd_{};
    HFONT font_{}, fontSmall_{};
    storage::LearningStore* store_;
    const dictionary::Lexicon* lexicon_;
    View view_{View::Vocab};
    std::vector<storage::VocabEntry> vocab_;
    std::vector<storage::HistoryEntry> history_;
    std::vector<size_t> filtered_;
    bool filling_{};
};
} // namespace reader::app
