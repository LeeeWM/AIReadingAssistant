#pragma once
#include <string_view>
#include "app/controller.h"
#include "app/region_picker.h"
#include "app/dict_view.h"
#include "app/speech.h"
#include "dictionary/eudic.h"
#include "dictionary/lexicon.h"
#include "dictionary/richtext.h"
#include "storage/learning.h"
#include <windows.h>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace reader::app {
// Floating answer window: non-activating near the selected text, custom drawn with GDI.
// Result screen rows, top to bottom: title (selection + close), pronunciation row (英 /.../
// speaker · 美 /.../ speaker, word / phrase modes only), mode row (word/phrase/sentence |
// nuance/concept), the body viewport, weakest-gray meta line (timing / cache hint on the
// right) and a fixed single-row footer: pin + "…" on the left, copy + the only primary
// button on the right. Every row has a constant height so the footer
// never moves or wraps, whatever the mode, phase or label length; only the body viewport
// grows and shrinks, which is what dragging the right / bottom edge of the window changes.
// Like 欧路's floating lookup window the result window is resizable and closes itself when the
// cursor leaves it, unless 固定 (pin) is on, which keeps it on screen.
// The body viewport carries the AI answer first and, below it, the 词典 area: the 词源 book
// (优词英语词源词典) and the comprehensive one (英汉大词典（第2版）) read out of the offline
// Eudic index. The books are drawn as the books themselves structure them (词头 / 词性 / 编号
// 义项 / 例句 / 词根词缀 blocks, see dictionary/richtext.h), not as plain text. No index file,
// no dictionary area: nothing else in the window changes.
// The 英 / 美 chips on the pronunciation row read the word in British / American English
// (Piper neural voices when runtime\piper is present, else Windows SAPI); 一查词就朗读
// additionally starts the configured accent on every new word / phrase answer.
// Also hosts the 迷你查词 window and one-line toasts.
// 迷你查词 (Ctrl+M) is the same window in its mini form (`miniMode_`): a title row with five
// drawn tool buttons (设置 / 粘贴 / 收藏 / 固定 / 关闭), the single-line input row with a
// magnifier, a collapsible 原句 / 上下文 box and — once something was submitted — the very same
// result area the floating window draws (pronunciation row, mode chips, AI answer + 词典 area,
// meta line, copy / save / read / mode footer). The input row stays at the top, so the next
// word is one Enter away: a lookup never closes or reopens the window. Before the first
// submission the window shows one line of help and the lookups of this run (at most 5).
class Popup {
public:
    Popup(HINSTANCE instance, Controller* controller);
    ~Popup();
    bool create();
    HWND hwnd() const { return hwnd_; }
    void onUpdate(const Update& update);   // takes ownership-free copy; caller deletes
    void onForegroundChanged(HWND foreground);
    // 迷你查词 entry: opens the mini window with the given input row / context / notice
    // (划词带入, capture issues, 「手动查询」). openManual() is kept as the entry point and
    // behaves exactly like openMini() with the given fields.
    // `prefillPending` means a MiniPrefill read is on its way for the window that had the
    // focus: the mini window then appears without taking the keyboard, and takes it as soon as
    // the read answers (or after a short fallback delay), because the read needs the focus to
    // still be in that window — taking it any earlier loses the selection.
    void openManual(const std::wstring& selected, const std::wstring& context, const std::wstring& hint);
    void openMini(bool prefillPending = false);
    void hide();
    void prepareCapture();
    static int avoidAnchorX(const RECT& anchor, const RECT& work, int x, int width, int margin, int gap);
    bool visible() const { return screen_ != Screen::Hidden; }
    // True while the 迷你查词 window (input state or result) is the form on screen: the hotkey
    // toggles it, and it is never closed by the mouse, by losing focus or by another window
    // coming to the front.
    bool pickingRegion() const { return choosing_ || regionJob_ != 0; }
    bool miniVisible() const { return visible() && miniMode_; }
    // True when the given window belongs to this popup (main window or edit child).
    bool owns(HWND window) const;
    void enableTestHook() { testHook_ = true; }
    // Hub window hooks: "生词本" opens the library section, saved words refresh it.
    void setLibraryOpener(std::function<void()> open) { openLibrary_ = std::move(open); }
    void setSettingsOpener(std::function<void()> open) { openSettings_ = std::move(open); }
    void setDataChanged(std::function<void()> changed) { dataChanged_ = std::move(changed); }
    // 网页搜索 / 百科 of the "…" menu: `encyclopedia` picks the 百科 engine instead of the 搜索
    // one, `query` is the word under the answer (or the 迷你查词 input line). The host builds
    // the URL from config.json (app/weblink.h) and hands it to the default browser.
    void setWebOpener(std::function<void(bool encyclopedia, const std::wstring& query)> open) {
        webOpener_ = std::move(open);
    }
    // 朗读: 点击朗读 / 一查词就朗读 (`voice` names an installed SAPI voice, empty = best
    // English one; `accent` is what 一查词就朗读 starts on its own). Applied immediately when
    // the settings window saves.
    void setReadAloud(ReadAloud mode, const std::wstring& voice = {},
                      speech::Accent accent = speech::Accent::Us);
    // Swaps the text-to-speech backend (tests inject a recorder, the app uses systemBackend()).
    void setSpeechBackend(std::shared_ptr<speech::Backend> backend);
    // What the speaker button would read right now; empty in the modes that never speak.
    std::wstring spokenText() const;
    bool speaking() const;

    // Palette of the two input fields, painted by the popup itself because the EDIT children
    // carry no border. Pure so both themes can be asserted without a window.
    struct ManualPalette { COLORREF fill, ink, border, focus; };
    static ManualPalette manualPalette(bool dark);
    // Manual form keyboard handling: Ctrl+Enter submits from either field, plain Enter only
    // from the one-line field (the context box keeps its newline).
    static bool manualSubmitKey(UINT vk, bool ctrlDown, bool oneLineField);
    // 迷你查词 submission key: the same rule, except that an input method composing a word
    // owns Enter — `composing` is true while the IME holds a composition (VK_PROCESSKEY or a
    // non-empty GCS_COMPSTR), so 拼音组词 + Enter picks the candidate instead of submitting.
    static bool miniSubmitKey(UINT vk, bool ctrlDown, bool oneLineField, bool composing);

    // ---- floating window: resize + "hide when the mouse leaves" (欧路 style) ----
    // Result screen only. The window is resized by dragging its right edge, its bottom edge or
    // the bottom-right corner. The drag runs in client code on SetCapture instead of through
    // WS_THICKFRAME + HT* hit tests: a thick frame would need a non-client area and a
    // WM_NCLBUTTONDOWN for every grab, which activates the window and breaks the
    // "shows and works without taking focus" contract of this popup. The chosen size is kept
    // in config.json (popupWidth / popupHeight) and is always clamped to the minimum that
    // still fits the title row, the mode row and the footer, and to the monitor work area.
    enum LeaveEvent { LeaveShown, LeaveEnter, LeaveLeave, LeaveGrace, LeaveDragBegin, LeaveDragEnd };
    enum LeaveResult { LeaveIdle, LeaveArmHide, LeaveCancelHide, LeaveHide };
    struct LeaveState { bool entered{}, armed{}, dragging{}; };
    // Pure state machine of "the popup hides when the cursor leaves it". The window pops up
    // next to the selection while the cursor is still over the selected text, so a window the
    // cursor has never entered must not hide on mouse leave (the existing focus / foreground /
    // Esc rules keep working for it). The first LeaveEnter arms the rule from then on: leaving
    // starts a short grace period (LeaveArmHide), coming back cancels it (LeaveCancelHide), the
    // grace timer firing hides the window (LeaveHide). 固定 suppresses it; a resize drag
    // suppresses it while dragging and re-evaluates on release; the manual form (not the
    // result screen) is never closed by the mouse.
    static LeaveResult leaveEvent(LeaveState* state, LeaveEvent event, bool pinned, bool resultScreen);
    // Which resize band of the result window a client point falls in: 0, EdgeRight, EdgeBottom
    // or both (the bottom-right corner). Only those two edges drag, so the window only ever
    // grows away from the selection it was placed against.
    enum ResizeEdge { EdgeNone = 0, EdgeRight = 1, EdgeBottom = 2 };
    static int resizeEdgeFor(POINT client, const RECT& clientRect, int grip);

    // Layout probe: needs no window and never touches the screen. Only active when the
    // READING_ASSISTANT_TEST_HOOK hook is enabled.
    struct ProbeHit {
        int cmd{}; RECT rect{}; std::wstring label; bool enabled{true}; bool primary{};
    };
    // One drawn answer row: style 0 = plain paragraph, 1 = grey label row, 2 = focus row.
    struct ProbeRow {
        int style{}; std::wstring label, text;
        int top{}, bottom{}, labelRight{}, textLeft{};
    };
    // One drawn line of the 词典 area. kind 0 = the book name above an entry, 1 = one display
    // line of the entry's rich text; lineKind is its block kind (dictionary::RichKind), level
    // its indent level and left the x offset inside the content column (device px). bold and
    // tone are the style of the line's first run (tone 0 ink, 1 gray, 2 part of speech).
    struct ProbeDict {
        int kind{}; std::wstring text;
        int top{}, bottom{};
        int lineKind{}, level{}, left{};
        int bold{}, tone{};
    };
    struct ProbeLayout {
        int width{}, height{};                 // device px of the probed window
        RECT titleRow{}, chipRow{}, body{}, meta{}, footer{}, divider{};
        RECT editTarget{}, editContext{};      // where the two EDIT children sit
        RECT title{}, phonRow{};               // word text; the 英/美 pronunciation row
        RECT accent[2]{};                      // the two accent chips (0 = 英, 1 = 美), whole hit rect
        RECT ipa[2]{};                         // IPA text inside each chip (empty when unknown)
        std::vector<ProbeHit> hits;
        std::vector<ProbeRow> rows;            // BlockBody rows, top to bottom
        std::vector<ProbeDict> dict;           // 词典 area below the answer, top to bottom
        std::wstring hint;                     // 迷你查词: the one-line notice under the input row
        // 迷你查词: the head (title row with the five tool buttons, input row), the magnifier
        // button, the empty-state prompt line and whether the mini form is on screen.
        RECT miniRow{}, miniSearch{}, miniPrompt{};
        std::wstring prompt;                   // 空输入态: 「输入单词、短语或句子」 (empty otherwise)
        bool mini{};
    };
    void testInject(int scenario);         // representative Result state, 1..12 + 13 (迷你查词 input)
    void testSetAnswer(const std::wstring& body);   // replaces the streamed answer
    void testSetMode(Mode mode);
    void testOpenMenu(bool open);
    // 迷你查词 input state with the given fields and optional notice.
    void testOpenManual(const std::wstring& selected, const std::wstring& context,
                        const std::wstring& hint);
    // Appends one word to the 最近查词 list exactly like a submitted lookup does.
    void testRememberLookup(const std::wstring& word);
    // Layout at the current size, or at the given logical size (96 dpi) without keeping it.
    ProbeLayout testLayout(int logicalWidth = 0, int logicalHeight = 0);
    // Resize through the very clamp the mouse drag uses; the applied size is what
    // savePopupSize() stores. Read it back with testLayout().
    void testResize(int logicalWidth, int logicalHeight);
    void testSetPinned(bool pinned);
    LeaveState testLeaveState() const { return leave_; }
    // Feeds the state machine exactly like the window messages do and returns what it decided;
    // a LeaveHide closes the popup, as the grace timer does in the running app.
    LeaveResult testLeave(LeaveEvent event);
    // Runs the 一查词就朗读 step a new answer does (word / phrase modes only).
    void testAutoSpeak();
    // Runs one popup command exactly like a click does (WM_APP+30 without a window).
    void testCommand(int cmd);

private:
    // Mini = the 迷你查词 input state (input row + prompt + recent lookups); Result with
    // miniMode_ set = the same window showing a 迷你查词 answer below the input row.
    enum class Screen { Hidden, Result, Mini, Toast };
    enum Cmd {
        CmdNone = 0, CmdWord = 1, CmdPhrase = 2, CmdSentence = 3, CmdNuance = 4,
        CmdConcept = 5, CmdContext = 6, CmdCopy = 7, CmdStop = 8, CmdRetry = 9,
        CmdSave = 10, CmdLearning = 11, CmdPin = 12, CmdClose = 13, CmdManual = 14,
        CmdRun = 15, CmdLoad = 17, CmdMore = 18, CmdResetSize = 19,
        CmdSpeakUk = 20, CmdSpeakUs = 21,
        // 迷你查词 title row + input row + recent lookups. The five tool buttons have their
        // own commands, so painting and behaviour never mix with the footer's slots.
        CmdMiniSettings = 22, CmdMiniPaste = 23, CmdContextToggle = 24,
        CmdRecent0 = 25,                 // .. CmdRecent0 + kMiniRecents - 1
        CmdMiniSave = 30, CmdMiniPin = 31, CmdMiniClose = 32,
        // 网页搜索 / 百科 (the "…" menu of both the floating window and 迷你查词).
        CmdWebSearch = 33, CmdWiki = 34, CmdEditTitle = 35, CmdKeepContext = 36, CmdCancelEdit = 37, CmdRegion = 38
    };
    static constexpr int kMiniRecents = 5;   // 最近查词 kept in memory for this run
    struct Hit { RECT r; int cmd; std::wstring label; bool enabled{true}; bool primary{}; };
    // A block of text inside the body viewport, positioned in content coordinates.
    enum BlockKind {
        BlockContext = 0, BlockRule = 1, BlockDict = 2, BlockBody = 3, BlockTail = 4,
        BlockDictTitle = 5, BlockDictLine = 6, BlockDictRule = 7
    };
    struct Block {
        RECT r{}; int kind{};
        // BlockBody only: one "标签：内容" row of the word / sentence answer.
        int style{0};            // RowPlain / RowMuted / RowFocus
        std::wstring text;       // the value column (or the whole paragraph when plain)
        std::wstring label;      // "本句义：" and friends, empty when there is none
        RECT textR{}, labelR{};  // the two columns of the row
        int index{-1};           // BlockDictLine: which display line of the 词典 area
    };
    // One display line of the 词典 area lives in app/dict_view.h: the popup and the hub
    // window's 查词 page draw the very same wrapped lines.
    // Answer rows of the formatted (word / sentence) layout, one per line of body_.
    enum RowStyle { RowPlain = 0, RowMuted = 1, RowFocus = 2 };
    struct Row { int style{RowPlain}; std::wstring label, text; };
    struct Layout {
        int width{}, height{};
        RECT titleRow{}, title{}, close{};
        // Pronunciation row below the title (word / phrase modes only): two accent chips,
        // each = 英/美 label + IPA text (may be empty) + speaker glyph; the whole chip clicks.
        RECT phonRow{};
        RECT accent[2]{};
        RECT accentLabel[2]{}, accentIpa[2]{}, accentSpeak[2]{};
        RECT chips[5]{};
        RECT chipRow{}, divider{};
        RECT body{};
        std::vector<Block> blocks;
        RECT meta{};
        RECT footerDivider{}, footer{};
        RECT menu{};
        RECT hint{};
        std::wstring manualHint{};      // 迷你查词: notice text shown under the input row
        RECT editTarget{}, editContext{};
        // 迷你查词: the title row (迷你查词 + 5 tool buttons), the magnifier button, the
        // notice line and the empty-state prompt line (the recent lookups are hits).
        RECT miniRow{}, miniSearch{}, miniHint{}, miniPrompt{};
        std::wstring prompt{};
        std::vector<Hit> hits;
    };
    // Footer slot: cmd + label + whether it accepts clicks (greyed otherwise).
    struct Slot { int cmd{}; std::wstring label; bool enabled{true}; };
    struct Theme {
        bool dark{};            // drives the manual form palette (see manualPalette)
        COLORREF bg{}, ink{}, muted{}, accent{}, line{}, hover{}, error{}, warn{};
        COLORREF pressed{};     // pressed background for flat buttons
        COLORREF subtle{};      // weakest gray: timing and cache hint
        COLORREF accentFill{}, accentHover{}, accentPressed{}, onAccent{};  // primary button
        COLORREF menuBg{};      // "…" menu panel
        COLORREF dictPos{};     // 词典 area: part of speech (n. / v. / adj.) and sense numbers
    };

    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK editProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    LRESULT handle(UINT msg, WPARAM w, LPARAM l);

    // geometry / metrics
    int sc(int v) const;               // scale logical px by current DPI
    int dpi() const;
    HFONT makeFont(int px, int weight, bool italic = false) const;
    void createFonts();
    void destroyFonts();
    static constexpr wchar_t kMiniContextLabel[] = L"原句 / 上下文";
    static std::wstring_view modeChipHint(int cmd);
    static const wchar_t* modeChipLabel(int index);
    int textHeight(HDC dc, HFONT font, const std::wstring& text, int width, bool wrap) const;
    int textWidth(HDC dc, HFONT font, const std::wstring& text) const;
    int lineHeight(HDC dc, HFONT font) const;
    Layout computeLayout(HDC dc);
    // 词典 area of the result screen: rule + book name + the book's own blocks, appended to
    // *L->blocks below the answer rows. `*y` is the running content offset of the body
    // viewport. The wrapping, the fonts and the palette come from the shared DictView
    // (app/dict_view.h), which the hub window's 查词 page uses too.
    void appendDictBlocks(HDC dc, int content, int* y, Layout* L);
    void refresh();                    // recompute size, reposition if needed, repaint
    void resizeTo(int width, int height, bool placeBesideAnchor);
    void placeBeside(const RECT& anchor, int width, int height);
    void placeNearCursor(int width, int height);
    void clampIntoWorkArea(int width, int height);
    // ---- floating window: user size, edge drag, mouse-leave auto hide ----
    RECT workArea() const;                              // work area of the current monitor
    void applySize(int logicalWidth, int logicalHeight); // clamp to min / work area, store
    void fitToWorkArea(const RECT& work, int* width, int* height);   // shrink + remember
    int resizeEdgeAt(POINT client) const;                // 0, or kEdgeRight | kEdgeBottom
    // Size floors / ceilings of the form that is on screen (floating window or 迷你查词).
    void sizeLimits(int* minW, int* minH, int* maxW, int* maxH) const;
    // Switches between the floating window's size (popupWidth / popupHeight) and the mini
    // window's (miniWidth / miniHeight); the pair of the form that is not on screen is kept,
    // so one drag never overwrites the other size.
    void setMiniMode(bool mini);
    bool miniForm() const { return miniMode_ || screen_ == Screen::Mini; }
    void saveCurrentSize();
    // ---- 迷你查词 ----
    // Head of the mini window in both states: title row (迷你查词 + 设置 / 粘贴 / 收藏 / 固定 /
    // 关闭) and the input row (single-line EDIT + magnifier) plus the collapsible 原句 / 上下文
    // box and the notice line. Returns the y where what follows starts.
    int layoutMiniHead(HDC dc, Layout* L, int top);
    void drawMiniHead(HDC dc, const Layout& L) const;
    bool miniToolEnabled(int cmd) const;
    std::wstring inputText() const;          // text of the single-line input row
    // 网页搜索 / 百科 query: the word the answer is about (snapshot selection), else whatever
    // is typed in the 迷你查词 input line. Empty disables the two menu entries.
    std::wstring webQuery() const;
    std::wstring contextText() const;        // text of the 原句 / 上下文 box
    bool inputEmpty() const;
    void fillInput(const std::wstring& selected, const std::wstring& context);
    void offerOcrDraft(const Snapshot& candidate, Issue issue);
    void syncOcrContext();
    void rememberLookup(const std::wstring& word);
    // Opens (or refills) the mini window; `deferFocus` shows it without taking the keyboard.
    void openMiniWindow(const std::wstring& selected, const std::wstring& context,
                        const std::wstring& hint, bool deferFocus);
    void takeMiniFocus();                    // 迷你查词 takes the keyboard for its input row
    void beginResize(int edge, POINT client);
    void updateResize();
    void endResize();
    void drawResizeGrip(HDC dc, const RECT& client) const;
    void resetLeave();                                  // the window was (re)shown
    LeaveResult feedLeave(LeaveEvent event);
    void hideFromLeave();                               // same teardown as a focus loss

    // painting
    void paint(HDC target);
    void paintResult(HDC dc, const Layout& layout, const RECT& client);
    Theme theme() const;
    void drawText(HDC dc, HFONT font, const std::wstring& text, RECT rect, COLORREF color, UINT flags) const;
    void fillRound(HDC dc, const RECT& r, int radius, COLORREF color) const;
    void strokeRound(HDC dc, const RECT& r, int radius, COLORREF color) const;
    void drawCross(HDC dc, const RECT& r, COLORREF color) const;
    // Speaker glyph of the 朗读 button; a small filled square while it is reading.
    void drawSpeaker(HDC dc, const RECT& r, COLORREF color, bool reading) const;
    void drawEllipsis(HDC dc, const RECT& r, COLORREF color) const;
    void drawIcon(HDC dc, const RECT& r, COLORREF color, const wchar_t* icon) const;
    void drawCaret(HDC dc, const RECT& r, bool open, COLORREF color) const;
    void drawCheck(HDC dc, int left, int centerY, COLORREF color) const;
    void drawPill(HDC dc, const Hit& hit, bool primary);
    // Hand-drawn frame of a manual input field (the EDIT child itself has no border).
    void drawField(HDC dc, const RECT& inner, HWND edit) const;
    void drawChip(HDC dc, const RECT& pill, const std::wstring& label, bool active, int cmd);
    void drawMenuItem(HDC dc, const Hit& hit);
    std::wstring statusText() const;
    std::wstring contextPreview() const;
    bool hasContextExtra() const;
    // Splits body_ into the fixed "标签：内容" rows of the word / sentence templates; any
    // answer without a recognised label stays one verbatim paragraph.
    void parseRows();
    std::wstring metaText() const;
    std::vector<Slot> footerSlots() const;

    // interaction
    const Hit* hitAt(POINT pt) const;
    void execute(int cmd);
    void onClick(POINT pt);
    void switchMode(Mode mode);
    void saveVocabulary();
    void openLearning();
    void openSettings();
    void refreshDictionary();
    // 中文查外语: the selection is Chinese, so the answer's 「英文：」 row names the English word
    // this lookup is really about — it owns the 英/美 chips, the IPA, the 词典 area and the
    // reading; the Chinese text itself is never handed to the English voices.
    bool chineseLookup() const;
    // Re-reads the 英文 row while the answer streams and refreshes the pronunciation / 词典
    // area when it changed; in 一查词就朗读 mode the new word is read out once it is known.
    void syncChineseTerm(bool allowAutoSpeak);
    // 朗读 (英/美 chips + 一查词就朗读): the two actions behind spokenText().
    bool canSpeak() const;                    // the modes that own a word to read out
    void speakWord(speech::Accent accent);
    void stopSpeaking();
    bool accentReading(speech::Accent accent) const;  // that chip is the one reading now
    void maybeAutoSpeak();                    // 一查词就朗读: speaks on a new word / phrase answer
    void runManual();
    void showToast(const std::wstring& message);
    void syncEditVisibility(const Layout& layout);
    void scrollBy(int delta);
    void closeMenu() { if (menuOpen_) { menuOpen_ = false; refresh(); } }

    HINSTANCE instance_;
    Controller* controller_;
    storage::LearningStore* store_{};
    std::unique_ptr<dictionary::Lexicon> lexicon_;
    // 词典 area: the shared renderer of the offline 欧路 index (词源 + 综合).
    DictView dictView_;
    // The area the current layout was built from (valid until the next layout call).
    const DictArea* dictArea_{};
    std::function<void()> openLibrary_;
    std::function<void()> openSettings_;
    std::function<void()> dataChanged_;
    std::function<void(bool encyclopedia, const std::wstring& query)> webOpener_;
    dictionary::Lookup lookup_{};
    std::wstring dictLine_{};
    std::wstring ipaUk_{}, ipaUs_{};               // 英 / 美 IPA shown on the pronunciation row
    std::wstring reverseTerm_;                     // 中文查外语: the English word of the answer
    ReadAloud readAloud_{ReadAloud::Click};
    std::wstring voice_;
    speech::Accent accent_{speech::Accent::Us};    // 一查词就朗读 speaks this one
    speech::Accent activeAccent_{speech::Accent::Us};   // accent of the reading in flight
    std::shared_ptr<speech::Backend> speech_;
    std::string lastRecordedKey_;
    HWND hwnd_{}, editTarget_{}, editContext_{};
    HFONT fontIcon_{}, fontHeading_{}, fontBody_{}, fontFocus_{}, fontSmall_{}, fontChip_{};
    HBRUSH fieldBrush_{};              // WM_CTLCOLOREDIT background of the manual fields
    COLORREF fieldBrushColor_{};
    UINT dpi_{96};
    static Theme readTheme();
    Theme theme_{};
    RegionPicker picker_;
    uint64_t regionJob_{};
    bool choosing_{};
    void beginRegion();
    void finishRegion(RegionPicker::Result result);
    void restoreMini(const wchar_t* hint, bool focus);
    bool manualError_{};
    bool editingTitle_{}, keepContext_{}, ocrSource_{};
    std::optional<Snapshot> ocrDraft_;
    bool writingOcrContext_{};
    void editTitle();
    void cancelEdit();
    void drawSearchField(HDC dc, const Layout& layout) const;

    Screen screen_{Screen::Hidden};
    Snapshot snapshot_{};
    bool haveSnapshot_{};
    Phase phase_{Phase::Querying};
    std::wstring body_, error_, toast_, manualHint_, notice_;
    long long totalMs_{-1}, firstMs_{-1}, tokens_{-1};
    bool pinned_{}, contextOpen_{};
    bool saved_{};          // the current answer is already in the vocabulary book
    bool cacheHit_{};       // the current answer came from the result cache
    bool menuOpen_{};       // the "…" menu is expanded
    // 迷你查词: the window is in its mini form (input row on top, result below), the 原句 /
    // 上下文 box is expanded, and the lookups of this run (newest first, at most 5, memory only).
    bool miniMode_{};
    bool miniContextOpen_{};
    std::vector<std::wstring> recent_;
    // Probe-only popups have no EDIT child; this is the text the test put in the input row.
    std::wstring probeInput_;
    int scrollY_{};
    int hoverCmd_{};
    int pressedCmd_{};
    int hintCmd_{};         // chip whose one-line explanation is showing
    RECT anchor_{};
    bool hasAnchor_{};
    int bodyContentH_{}, bodyVisibleH_{};
    std::vector<Row> rows_;         // body_ split into labelled rows (see parseRows)
    int labelIndent_{0};            // width of the label column, one value for all rows
    RECT titleRow_{};
    RECT miniDragRow_{};
    bool moving_{};
    POINT moveGrip_{};
    bool canMoveAt(POINT pt) const;
    void endMove();
    std::vector<Hit> hits_;
    bool trackingMouse_{};
    // User chosen window size in logical px at 96 dpi; 0 means the default 420x336. sizeW_ /
    // sizeH_ belong to the form that is on screen (floating window or 迷你查词); the pair of the
    // other form is parked in otherSizeW_ / otherSizeH_ by setMiniMode().
    int sizeW_{}, sizeH_{};
    int otherSizeW_{}, otherSizeH_{};
    bool resizing_{};                  // an edge drag is in progress (SetCapture held)
    int resizeEdge_{};                 // kEdgeRight / kEdgeBottom bit mask of that drag
    POINT resizeStartCursor_{};
    RECT resizeStartRect_{};
    LeaveState leave_{};               // mouse-leave state machine (see leaveEvent)
    HWND anchorWindow_{};
    bool testHook_{};
};
} // namespace reader::app
