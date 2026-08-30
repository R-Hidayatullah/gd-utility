// Shared chrome for the owner-drawn viewers: a toolbar strip and a scrollable
// information panel.
//
// Every viewer in this browser has the same three parts -- a toolbar of its own
// controls, a viewport, and a right hand panel of metadata that must stay
// readable however the viewport is zoomed. That layout is worth writing once:
//
//   +---------------------------------------------------------------+
//   | toolbar                                                       |
//   +-----------------------------------+---------------------------+
//   |                                   | Inspector                 |
//   |             viewport              |   headings, key/value     |
//   |                                   |   rows, rules, mono text  |
//   +-----------------------------------+---------------------------+
//
// The Inspector is a *writer*, not a retained widget: a viewer emits its rows
// during WM_PAINT and the writer clips, lays out and scrolls them. That keeps
// the metadata a pure function of the viewer's state, which is what stops the
// panel and the thing it describes drifting apart.

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace gdarc::ui {

// ---------------------------------------------------------------------------
// palette and fonts
// ---------------------------------------------------------------------------

inline constexpr COLORREF kBg      = RGB(28, 28, 32);
inline constexpr COLORREF kPanelBg = RGB(38, 38, 44);
inline constexpr COLORREF kBarBg   = RGB(46, 46, 54);
inline constexpr COLORREF kBtnBg   = RGB(60, 60, 70);
inline constexpr COLORREF kBtnHot  = RGB(80, 80, 94);
inline constexpr COLORREF kBtnOn   = RGB(52, 96, 150);
inline constexpr COLORREF kText    = RGB(206, 214, 228);
inline constexpr COLORREF kTextDim = RGB(140, 148, 162);
inline constexpr COLORREF kTextKey = RGB(150, 190, 240);
inline constexpr COLORREF kRule    = RGB(64, 64, 74);
inline constexpr COLORREF kWarn    = RGB(232, 176, 96);

inline constexpr int kToolbarH = 30;
inline constexpr int kPanelW   = 268;

struct Fonts {
    HFONT ui{nullptr}, bold{nullptr}, mono{nullptr};
    void create();
    void destroy();
};

// ---------------------------------------------------------------------------
// toolbar
// ---------------------------------------------------------------------------

struct Button {
    int cmd{0};
    const wchar_t* label{nullptr};
    const wchar_t* tip{nullptr};
    bool separatorBefore{false};
    RECT rc{};                     // filled by layout_buttons
};

// Measures every label and lays the strip out left to right. Call after the
// font exists and again on every resize.
void layout_buttons(HWND hwnd, HFONT font, std::vector<Button>& buttons);

// The command under a client point, or 0.
[[nodiscard]] int hit_test(const std::vector<Button>& buttons, POINT p);

// `isOn` decides which buttons render as engaged; `rightText` is drawn right
// aligned in whatever room is left, and is skipped when there is none.
void paint_toolbar(HDC dc, const RECT& bar, const std::vector<Button>& buttons,
                   HFONT font, int hot, const std::function<bool(int)>& isOn,
                   std::wstring_view rightText);

// ---------------------------------------------------------------------------
// inspector
// ---------------------------------------------------------------------------

// Emits rows top to bottom inside `area`, clipping and scrolling as it goes.
// Rows past the bottom are still measured, so `content_height()` reports what
// a full render would need and the owner can size a scrollbar from it.
class Inspector {
public:
    Inspector(HDC dc, RECT area, const Fonts& fonts, int scrollY);

    void heading(std::wstring_view text);
    void pair(std::string_view key, std::string_view value);
    // A row whose value is drawn in the warning colour -- for a check that
    // failed, or a field whose meaning is not established.
    void pair_warn(std::string_view key, std::string_view value);
    void mono(std::string_view text);
    void wrapped(std::string_view text);
    void rule();
    void gap(int px = 6);

    [[nodiscard]] int content_height() const noexcept { return y_ - area_.top + scrollY_; }

private:
    [[nodiscard]] bool visible(int h) const noexcept;

    HDC dc_;
    RECT area_;
    const Fonts& fonts_;
    int scrollY_;
    int y_;
    int x0_;
};

// Paints the panel background and its left rule. Call before constructing an
// Inspector over the same rect.
void paint_panel_background(HDC dc, const RECT& area);

// ---------------------------------------------------------------------------
// helpers
// ---------------------------------------------------------------------------

[[nodiscard]] std::wstring widen(std::string_view s);
[[nodiscard]] std::string human_size(std::uint64_t bytes);

}  // namespace gdarc::ui
