#pragma once
#include "app/controller.h"
#include <windows.h>
#include <string>
#include <vector>

namespace reader::app {
// Floating answer window: non-activating near the selected text, custom drawn with GDI.
// Also hosts the manual query form (two EDIT children) and one-line toasts.
class Popup {
public:
    Popup(HINSTANCE instance, Controller* controller);
    ~Popup();
    bool create();
    HWND hwnd() const { return hwnd_; }
    void onUpdate(const Update& update);   // takes ownership-free copy; caller deletes
    void onForegroundChanged(HWND foreground);
    void openManual(const std::wstring& selected, const std::wstring& context, const std::wstring& hint);
    void hide();
    bool visible() const { return screen_ != Screen::Hidden; }
    // True when the given window belongs to this popup (main window or edit child).
    bool owns(HWND window) const;
    void enableTestHook() { testHook_ = true; }

private:
    enum class Screen { Hidden, Result, Manual, Toast };
    enum Cmd {
        CmdNone = 0, CmdWord, CmdPhrase, CmdSentence, CmdContext, CmdCopy, CmdStop,
        CmdRetry, CmdPin, CmdClose, CmdManual, CmdRun, CmdManualClose
    };
    struct Hit { RECT r; int cmd; };
    struct Layout {
        int width{}, height{};
        RECT chips[3]{};
        int chipsTop{};
        RECT body{}, status{}, ctx{};
        int bodyVisibleH{}, bodyContentH{};
        RECT editTarget{}, editContext{};
        std::vector<Hit> hits;
    };
    struct Theme { COLORREF bg, ink, muted, accent, line, hover, error, warn; };

    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    static LRESULT CALLBACK editProc(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    LRESULT handle(UINT msg, WPARAM w, LPARAM l);

    // geometry / metrics
    int sc(int v) const;               // scale logical px by current DPI
    int dpi() const;
    HFONT makeFont(int px, int weight) const;
    void createFonts();
    void destroyFonts();
    int textHeight(HDC dc, HFONT font, const std::wstring& text, int width, bool wrap) const;
    int textWidth(HDC dc, HFONT font, const std::wstring& text) const;
    int lineHeight(HDC dc, HFONT font) const;
    Layout computeLayout(HDC dc);
    void refresh();                    // recompute size, reposition if needed, repaint
    void resizeTo(int width, int height, bool placeBesideAnchor);
    void placeBeside(const RECT& anchor, int width, int height);
    void placeNearCursor(int width, int height);
    void clampIntoWorkArea(int width, int height);

    // painting
    void paint(HDC target);
    Theme theme() const;
    void drawText(HDC dc, HFONT font, const std::wstring& text, RECT rect, COLORREF color, UINT flags) const;
    void drawButton(HDC dc, const Hit& hit, const std::wstring& label, bool active) const;
    std::wstring statusText() const;
    std::wstring contextPreview() const;
    bool hasContextExtra() const;
    std::wstring levelText() const;
    std::vector<std::pair<int, std::wstring>> footerButtons() const;

    // interaction
    int hitAt(POINT pt) const;
    void execute(int cmd);
    void onClick(POINT pt);
    void switchMode(Mode mode);
    void runManual();
    void showToast(const std::wstring& message);
    void syncEditVisibility(const Layout& layout);
    void scrollBy(int delta);

    HINSTANCE instance_;
    Controller* controller_;
    HWND hwnd_{}, editTarget_{}, editContext_{};
    HFONT fontHeading_{}, fontBody_{}, fontSmall_{}, fontChip_{};
    UINT dpi_{96};
    static Theme readTheme();
    Theme theme_{};
    bool manualError_{};

    Screen screen_{Screen::Hidden};
    Snapshot snapshot_{};
    bool haveSnapshot_{};
    Phase phase_{Phase::Querying};
    std::wstring body_, error_, toast_, manualHint_, notice_;
    long long totalMs_{-1}, firstMs_{-1}, tokens_{-1};
    bool pinned_{}, contextOpen_{};
    int scrollY_{};
    int hoverCmd_{};
    RECT anchor_{};
    bool hasAnchor_{};
    int bodyContentH_{}, bodyVisibleH_{};
    std::vector<Hit> hits_;
    bool trackingMouse_{};
    HWND anchorWindow_{};
    bool testHook_{};
};
} // namespace reader::app
