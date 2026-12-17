#pragma once
#include "app/controller.h"
#include "app/home_model.h"
#include "app/settings.h"
#include "app/speech.h"
#include "dictionary/eudic.h"
#include "dictionary/lexicon.h"
#include "storage/learning.h"
#include <windows.h>
#include <functional>
#include <string>
#include <vector>

namespace reader::app {
enum class HomeSection { Overview = 0, Vocabulary = 1, History = 2, Settings = 3 };

// Callbacks into the tray host; keeps the window free of hotkey/menu logic.
struct HomeHooks {
    std::function<SettingsValues()> loadSettings;
    std::function<bool(const SettingsValues&, std::wstring*)> applySettings;
    std::function<void()> openManual;
    std::function<bool()> hotkeyActive;
    std::function<void()> toggleHotkey;
    HICON icon{};
};

// Main window of the assistant: a custom-drawn, DPI-aware hub with four sections
// (overview, vocabulary, history, settings). Opened from the tray icon and menu.
class HomeWindow {
public:
    HomeWindow(HINSTANCE instance, Controller* controller, HomeHooks hooks);
    ~HomeWindow();
    bool create();
    void show(HomeSection section = HomeSection::Overview);
    void hide();
    void refreshData();
    bool visible() const;
    HWND hwnd() const { return hwnd_; }
    // Swaps the text-to-speech backend (tests inject a recorder, the app uses bestBackend()).
    void setSpeechBackend(std::shared_ptr<speech::Backend> backend);

private:
    struct Theme {
        bool dark{};
        COLORREF bg, sidebar, card, hover, border, ink, muted, faint;
        COLORREF accent, accentSoft, onAccent;
        COLORREF field, fieldBorder;
        COLORREF danger, dangerSoft, warn, ok;
    };
    enum Cmd {
        CmdNone = 0,
        CmdNavOverview, CmdNavVocabulary, CmdNavHistory, CmdNavSettings,
        CmdMinimize, CmdClose,
        CmdManual, CmdLoadModel, CmdUnloadModel,
        CmdExport, CmdClear, CmdDelete, CmdSaveNote,
        CmdToggleHistory, CmdToggleSentence, CmdToggleCache,
        CmdModeResident, CmdModeEco, CmdModeManual,
        CmdTemp02, CmdTemp04, CmdTemp07, CmdToggleAdvanced,
        CmdReadAloudClick, CmdReadAloudAuto,
        CmdSaveSettings, CmdOpenFolder,
        CmdVocabItem, CmdHistoryItem,
        CmdSpeakVocabUk, CmdSpeakVocabUs
    };
    enum ButtonKind { BtnPrimary, BtnSecondary, BtnGhost, BtnDanger };
    enum ScrollArea { ScrollNone = 0, ScrollVocabList, ScrollVocabDetail, ScrollHistoryList, ScrollHistoryDetail, ScrollSettings, ScrollAreaCount };
    struct Hit { RECT r; int cmd; int data; };

    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK editSubclass(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    LRESULT handle(UINT msg, WPARAM w, LPARAM l);

    // scale, fonts, theme
    int sc(int v) const;
    HFONT makeFont(int px, int weight) const;
    void createFonts();
    void destroyFonts();
    static Theme readTheme();
    static COLORREF mix(COLORREF a, COLORREF b, int percent);
    COLORREF toneColor(home::Tone tone) const;
    home::ServiceStatus serviceStatus();

    // GDI helpers
    void fillBox(HDC dc, const RECT& r, COLORREF color) const;
    void roundBox(HDC dc, const RECT& r, int radius, COLORREF fill, COLORREF border) const;
    void circle(HDC dc, int cx, int cy, int radius, COLORREF fill) const;
    void line(HDC dc, int x1, int y1, int x2, int y2, COLORREF color, int width) const;
    void text(HDC dc, HFONT font, const std::wstring& value, const RECT& r, COLORREF color, UINT flags) const;
    int textWidth(HDC dc, HFONT font, const std::wstring& value) const;
    int wrappedHeight(HDC dc, HFONT font, const std::wstring& value, int width) const;
    int drawWrapped(HDC dc, HFONT font, const std::wstring& value, int x, int top, int width, COLORREF color) const;
    void card(HDC dc, const RECT& r) const;
    void fieldBox(HDC dc, const RECT& r, bool focused) const;
    int chip(HDC dc, int x, int y, const std::wstring& label, COLORREF bg, COLORREF fg) const;
    void drawNavIcon(HDC dc, int kind, int cx, int cy, COLORREF color) const;
    void drawEmptyState(HDC dc, const RECT& view, const std::wstring& title, const std::wstring& hint) const;
    // Speaker glyph of the 生词本 pronunciation chips (stop square while that accent reads).
    void drawSpeaker(HDC dc, const RECT& r, COLORREF color, bool reading) const;

    // custom controls
    void addHit(const RECT& r, int cmd, int data = -1);
    int hitIndexAt(POINT pt) const;
    bool button(HDC dc, const RECT& r, const std::wstring& label, int cmd, ButtonKind kind, bool enabled = true, int data = -1);
    void toggleSwitch(HDC dc, const RECT& r, bool on, int cmd);
    void drawScrollbar(HDC dc, int area, const RECT& track, int viewH, int contentH);
    int clampedScroll(int area) const;

    // painting
    void paint(HDC target);
    void drawSidebar(HDC dc, const RECT& side);
    void drawHeader(HDC dc, const RECT& content);
    void drawWindowButtons(HDC dc, const RECT& client);
    void drawOverview(HDC dc, const RECT& area);
    void drawVocabulary(HDC dc, const RECT& area);
    void drawHistory(HDC dc, const RECT& area);
    void drawSettings(HDC dc, const RECT& area);
    void syncEdits();

    // interaction
    void goTo(HomeSection section);
    void execute(int cmd, int data);
    void onMouseMove(LPARAM l);
    void onMouseDown(LPARAM l);
    void onMouseUp(LPARAM l);
    void onWheel(WPARAM w, LPARAM l);
    void onCommand(WPARAM w);
    LRESULT ncHitTest(LPARAM l);
    void toggleMaximize();
    // 生词本详情: read the selected word in 英式 / 美式 (click the reading accent to stop).
    void speakSelectedVocab(speech::Accent accent);
    bool vocabAccentReading(speech::Accent accent) const;
    void scrollTo(int area, int value);
    void loadSettingsFields();
    void saveSettings();
    void applySearchFilter();
    void loadNoteFromSelection();
    void loadSourceFromSelection();
    void saveNote();
    void deleteSelectedVocab();
    void clearCurrent();
    void exportCurrent();
    void openConfigFolder();
    void setHistoryEnabled(bool on);
    void flash(const std::wstring& message, bool error = false);
    std::wstring editText(HWND edit) const;

    HINSTANCE instance_;
    HWND owner_{};
    HWND hwnd_{};
    Controller* controller_{};
    HomeHooks hooks_;
    dictionary::Lexicon lexicon_;

    UINT dpi_{96};
    HFONT fontBrand_{}, fontTitle_{}, fontHero_{}, fontCard_{}, fontBold_{}, fontBody_{}, fontSmall_{}, fontTiny_{};
    HBRUSH fieldBrush_{};
    COLORREF fieldBrushColor_{};
    Theme theme_{};
    HICON icon_{};

    // child edits (real controls so IME / selection / clipboard behave natively)
    HWND editSearch_{}, editNote_{}, editSource_{}, editHotkey_{}, editHover_{}, editMini_{}, editTemp_{}, editIdle_{};
    RECT rSearch_{}, rNote_{}, rSource_{}, rHotkey_{}, rHover_{}, rMini_{}, rTemp_{}, rIdle_{};
    bool showSearch_{}, showNote_{}, showSource_{}, showHotkey_{}, showHover_{}, showMini_{}, showTemp_{}, showIdle_{};
    bool idleEnabled_{};
    int focusedEdit_{};

    // window state
    POINT mouse_{};
    bool mouseInside_{};
    bool trackingMouse_{};
    int hoverHit_{-1};
    bool pressed_{};
    int pressedCmd_{};
    int pressedData_{-1};
    int dragArea_{ScrollNone};
    int dragStartY_{};
    int dragStartScroll_{};
    std::vector<Hit> hits_;

    // section state
    HomeSection section_{HomeSection::Overview};
    storage::Settings storeSettings_{};
    storage::CacheUsage cacheUsage_{};
    std::vector<storage::VocabEntry> vocab_;
    std::vector<storage::HistoryEntry> history_;
    std::vector<size_t> filtered_;
    int vocabSel_{-1};
    int historySel_{-1};
    int scroll_[ScrollAreaCount]{};
    int maxScroll_[ScrollAreaCount]{};
    RECT thumb_[ScrollAreaCount]{};
    RECT track_[ScrollAreaCount]{};
    RECT listView_{};
    RECT detailView_{};

    // settings fields
    SettingsValues settingsCurrent_{};
    LifecycleMode pendingLifecycle_{LifecycleMode::Resident};
    ReadAloud pendingReadAloud_{ReadAloud::Click};
    std::wstring settingsError_;
    // 欧路词典 index (词源 + 综合): entry counts, only for the status line of the settings card.
    dictionary::EudicIndex eudic_;
    int eudicEtymology_{};
    int eudicComprehensive_{};
    // 生词本详情 pronunciation: shared backend (Piper when bundled, else SAPI).
    std::shared_ptr<speech::Backend> speech_;
    speech::Accent vocabActiveAccent_{speech::Accent::Us};
    // 高级 group of the settings page (sampling temperature), collapsed until opened.
    home::SettingsView settingsView_{};
    // A lookup has finished successfully at least once: the 怎么用 card folds away.
    bool lookedUp_{};

    // transient message in the header
    std::wstring flash_;
    bool flashError_{};
    ULONGLONG flashUntil_{};
};
} // namespace reader::app
