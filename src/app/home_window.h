#pragma once
#include "app/controller.h"
#include "app/dict_view.h"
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
// Overview first (service state + what to do next), then 查词 — the page a learning app opens
// on. The numeric values are the sections the ReadingAssistant.Home test hook can open, so
// 查词 was appended instead of renumbering the four original ones.
enum class HomeSection { Overview = 0, Vocabulary = 1, History = 2, Settings = 3, Search = 4 };

// Callbacks into the tray host; keeps the window free of hotkey/menu logic.
inline constexpr UINT kRecordSideButton = WM_APP + 41;
struct HomeHooks {
    std::function<void(HWND)> recordShortcut;
    std::function<SettingsValues()> loadSettings;
    std::function<bool(const SettingsValues&, std::wstring*)> applySettings;
    std::function<void()> openManual;
    std::function<bool()> hotkeyActive;
    std::function<void()> toggleHotkey;
    // 网页搜索 / 百科 of the 查词 page: opens the query in the default browser.
    std::function<void(const std::wstring&)> openWebSearch;
    std::function<void(const std::wstring&)> openEncyclopedia;
    // 启动与常规 card: a switch is written and applied the moment it is clicked. False (with
    // the reason in *error) leaves the switch where it was — the registry refused the write.
    std::function<bool(StartupSwitch which, bool on, std::wstring* error)> applySwitch;
    // 开机自动启动 comes from the registry, never from config.json: read it whenever the
    // window reloads (opening the settings or overview page shows the truth).
    std::function<bool()> autostartEnabled;
    // ✕ of the main window: hide to the tray (关闭主窗口最小化到托盘 on) or quit the whole app
    // (off). Esc always just hides, so there is still a way back to the tray from the keyboard.
    std::function<void()> closeWindow;
    HICON icon{};
};

// Main window of the assistant: a custom-drawn, DPI-aware hub with five sections (overview,
// 查词, vocabulary, history, settings) and a permanent search box in the header. Opened from
// the tray icon and menu.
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
    // One Controller update addressed to this window (the 查词 answer streams in here).
    void onUpdate(const Update& update);
    // Swaps the text-to-speech backend (tests inject a recorder, the app uses bestBackend()).
    void setSpeechBackend(std::shared_ptr<speech::Backend> backend);
    // Test hook: the hub answers RegisterWindowMessage("ReadingAssistant.HomeCmd") with the
    // command id in wParam and its data in lParam, so an automated run can press 收藏 / a 音标
    // chip / 重新查询 / an engine chip without guessing at pixel coordinates. Only active with
    // READING_ASSISTANT_TEST_HOOK=1.
    void enableTestHook() { testHook_ = true; }
    void testCommand(int cmd, int data = -1);

private:
    struct Theme {
        bool dark{};
        COLORREF bg, sidebar, card, hover, border, ink, muted, faint;
        COLORREF accent, accentSoft, onAccent;
        COLORREF field, fieldBorder;
        COLORREF danger, dangerSoft, warn, ok;
        COLORREF dictPos;      // 词典 card: part of speech and sense numbers (same tone as the popup)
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
        CmdSpeakVocabUk, CmdSpeakVocabUs,
        // 查词 page: the nav entry, the header search box, the headword's actions and the
        // AI 详解 card's primary button.
        CmdNavSearch, CmdSearchSubmit, CmdSearchFocus,
        CmdSearchSpeakUk, CmdSearchSpeakUs,
        CmdSearchSave, CmdSearchCopy, CmdSearchWeb, CmdSearchWiki,
        CmdSearchRetry, CmdSearchStop, CmdSearchLoad,
        // 网页搜索 card (engine chips carry the engine list index as data) + the four switches
        // of the 启动与常规 card.
        CmdPickWebEngine, CmdPickWebEncyclopedia,
        CmdToggleAutostart, CmdToggleSilentStart, CmdTogglePreloadModel, CmdToggleCloseToTray
    };
    enum ButtonKind { BtnPrimary, BtnSecondary, BtnGhost, BtnDanger };
    enum ScrollArea { ScrollNone = 0, ScrollVocabList, ScrollVocabDetail, ScrollHistoryList, ScrollHistoryDetail, ScrollSettings, ScrollSearch, ScrollAreaCount };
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
    int lineHeight(HDC dc, HFONT font) const;
    int wrappedHeight(HDC dc, HFONT font, const std::wstring& value, int width) const;
    int drawWrapped(HDC dc, HFONT font, const std::wstring& value, int x, int top, int width, COLORREF color) const;
    void card(HDC dc, const RECT& r) const;
    void fieldBox(HDC dc, const RECT& r, bool focused) const;
    int chip(HDC dc, int x, int y, const std::wstring& label, COLORREF bg, COLORREF fg) const;
    void drawNavIcon(HDC dc, int kind, int cx, int cy, COLORREF color) const;
    void drawEmptyState(HDC dc, const RECT& view, const std::wstring& title, const std::wstring& hint) const;
    // Speaker glyph of the 生词本 pronunciation chips (stop square while that accent reads).
    void drawSpeaker(HDC dc, const RECT& r, COLORREF color, bool reading) const;
    // Magnifier glyph of the header search box (drawn, not typed: no font fallback involved).
    void drawMagnifier(HDC dc, const RECT& r, COLORREF color) const;
    // The one search prompt: a big drawn box that only focuses the real EDIT in the header
    // (there is exactly one input field in the window, so the two can never fight).
    void drawSearchPrompt(HDC dc, const RECT& r);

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
    void drawSearch(HDC dc, const RECT& area);
    void syncEdits();

    // ---- 查词 page ----
    // Runs a lookup on the text of the header box (trimmed, classified, handed to the
    // Controller addressed to this window). Nothing happens on empty / too long input.
    void submitSearch();
    void startSearch(const std::wstring& raw);
    // Puts the page in the state a fresh answer starts in: snapshot, dictionary books, 音标,
    // 收藏 flag, empty body.
    void prepareSearch(const Snapshot& snapshot);
    // 英 / 美 音标 of the searched word: the phonetics table first, then the comprehensive
    // book / dictionary.json (same rules as the popup's pronunciation row).
    void refreshSearchPhonetics();
    // 中文查外语: the query is Chinese, so the answer's 「英文：」 row names the English word the
    // IPA, the reading and the 词典 card follow; the Chinese text is never read aloud.
    bool searchChineseLookup() const;
    std::wstring searchEnglishTerm() const;
    void syncSavedSearch();
    void syncReverseSearch();
    // 收藏 / 朗读 / 复制 / 网页搜索 / 重新查询 of the 查词 page.
    void saveSearchWord();
    void speakSearchWord(speech::Accent accent);
    bool searchSpeaking(speech::Accent accent) const;
    void copySearchAnswer();
    void openSearchUrl(bool encyclopedia);
    // The phase the page shows: a query that another lookup pushed off the worker is told as
    // 已停止 instead of staying on 查询中 forever.
    Phase searchPhaseNow() const;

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
    // 启动与常规 card / overview quick switches: write and apply one switch at once.
    void applyStartupSwitch(StartupSwitch which, bool on);
    void flash(const std::wstring& message, bool error = false);
    std::wstring editText(HWND edit) const;

    HINSTANCE instance_;
    HWND owner_{};
    HWND hwnd_{};
    Controller* controller_{};
    HomeHooks hooks_;
    dictionary::Lexicon lexicon_;
    // 词典 card of the 查词 page: the same renderer the popup's 词典 area uses.
    DictView dictView_;

    UINT dpi_{96};
    HFONT fontBrand_{}, fontTitle_{}, fontHero_{}, fontCard_{}, fontLead_{}, fontBold_{}, fontBody_{}, fontSmall_{}, fontTiny_{};
    HBRUSH fieldBrush_{};
    COLORREF fieldBrushColor_{};
    Theme theme_{};
    HICON icon_{};

    // child edits (real controls so IME / selection / clipboard behave natively)
    HWND editSearch_{}, editNote_{}, editSource_{}, editHotkey_{}, editHover_{}, editMini_{}, editTemp_{}, editIdle_{};
    // 查词: the header search box, on screen in every section (the window's only lookup input).
    HWND editQuery_{};
    // 网页搜索 card: the 自定义 template box (shown only while 自定义 is the chosen engine).
    HWND editWebTemplate_{};
    RECT rSearch_{}, rNote_{}, rSource_{}, rHotkey_{}, rHover_{}, rMini_{}, rTemp_{}, rIdle_{}, rQuery_{}, rWebTemplate_{};
    bool showSearch_{}, showNote_{}, showSource_{}, showHotkey_{}, showHover_{}, showMini_{}, showTemp_{}, showIdle_{};
    bool showQuery_{};
    bool showWebTemplate_{};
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
    // 网页搜索 card: the engine chips of the two buttons. Picked here and written by 保存设置.
    std::wstring pendingWebEngine_{L"bing"};
    std::wstring pendingWebEncyclopedia_{L"wiki_zh"};
    // 开机自动启动: read from the registry, never from config.json.
    bool autostartOn_{};
    std::wstring settingsError_;
    // 欧路词典 index (词源 + 综合): entry counts, only for the status line of the settings card.
    int eudicEtymology_{};
    int eudicComprehensive_{};
    // 生词本详情 pronunciation: shared backend (Piper when bundled, else SAPI).
    std::shared_ptr<speech::Backend> speech_;
    speech::Accent vocabActiveAccent_{speech::Accent::Us};

    // 查词 page. Kept across section switches: leaving the page and coming back shows the
    // very same answer, and the stream keeps arriving while another section is on screen.
    std::wstring searchText_;          // the query as it was cleaned and submitted
    Snapshot searchSnapshot_{};
    uint64_t searchId_{};              // generation of the query this page is showing
    bool searchStarted_{};
    Phase searchPhase_{Phase::Querying};
    std::wstring searchBody_, searchError_;
    long long searchTotalMs_{-1};
    bool searchCacheHit_{};
    bool searchSaved_{};               // already in the 生词本
    std::wstring searchIpa_[2];        // 英 / 美 音标 of the headword
    std::wstring searchReverseTerm_;   // 中文查外语: the English word of the answer
    // 高级 group of the settings page (sampling temperature), collapsed until opened.
    home::SettingsView settingsView_{};
    // A lookup has finished successfully at least once: the 怎么用 card folds away.
    bool lookedUp_{};

    // transient message in the header
    std::wstring flash_;
    bool flashError_{};
    ULONGLONG flashUntil_{};
    bool testHook_{};
};
} // namespace reader::app
