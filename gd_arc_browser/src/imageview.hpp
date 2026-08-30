// Owner-drawn texture viewer.
//
//   +---------------------------------------------------------------+
//   | toolbar: zoom presets, fit, rotate, channel mode, checker      |
//   +-------------------------------------+-------------------------+
//   |                                     | Texture information     |
//   |            viewport                 |   width / height        |
//   |   (clipped -- the image can never   |   format / mips / alpha |
//   |    paint over the panel or the      |   compression           |
//   |    toolbar, however far it is       |   every header field    |
//   |    zoomed or panned)                |   with its file offset  |
//   |                                     |   live cursor readout   |
//   +-------------------------------------+-------------------------+
//
// The information panel is a sibling region of the viewport rather than an
// overlay on top of it, which is the point: zooming in used to hide the one
// piece of text saying what you were looking at.
//
// Compositing is done in software rather than through StretchBlt/AlphaBlend,
// so that
//
//   * 100% means exactly one source texel per screen pixel -- no driver
//     dependent filtering, no half-pixel offset, no "fit" masquerading as 1:1,
//   * rotation composes with zoom, pan and the checkerboard instead of
//     fighting them, and
//   * the alpha modes are exact: RGB forces alpha opaque, Alpha-only shows the
//     alpha channel as grey, and neither is approximated by a blend.
//
// Minification samples a box-filtered mip pyramid built once per image, so
// dragging a 4096x4096 texture around at 12% stays responsive.

#pragma once

#include <windows.h>

#include <string>

#include "texture.hpp"

namespace gdarc {

inline constexpr wchar_t kImageViewClass[] = L"GdArcImageView";

// How the decoded pixels are turned into what you see.
enum class ChannelMode {
    RGBA = 0,      // colour composited over the checkerboard by its own alpha
    RGB,           // alpha forced opaque -- shows what the colour data really is
    AlphaOnly,     // alpha channel as greyscale
};

void imageview_register(HINSTANCE inst);
HWND imageview_create(HWND parent, HINSTANCE inst, int id);

// Takes a copy of the image; pass an empty Image to clear.
void imageview_set(HWND hwnd, const Image& img, std::string caption);

// Clears back to the placeholder state.
void imageview_clear(HWND hwnd);

// --- view control, so the menu and accelerators drive the same state the
// --- toolbar buttons do rather than a parallel copy of it.

// `z` is a scale factor: 1.0 is one source texel per screen pixel.
void imageview_set_zoom(HWND hwnd, double z);
void imageview_zoom_step(HWND hwnd, int direction);      // +1 in, -1 out
void imageview_fit(HWND hwnd);                           // fit, and stay fitted on resize
void imageview_reset_view(HWND hwnd);                    // zoom, pan and rotation
[[nodiscard]] double imageview_zoom(HWND hwnd);

// `quadrants` is a delta in 90 degree steps: +1 clockwise, -1 anticlockwise.
void imageview_rotate_quadrant(HWND hwnd, int quadrants);
void imageview_set_rotation(HWND hwnd, double degrees);  // free rotation
[[nodiscard]] double imageview_rotation(HWND hwnd);

void imageview_set_channel_mode(HWND hwnd, ChannelMode m);
[[nodiscard]] ChannelMode imageview_channel_mode(HWND hwnd);

void imageview_set_checker(HWND hwnd, bool on);
[[nodiscard]] bool imageview_checker(HWND hwnd);

void imageview_set_info_visible(HWND hwnd, bool on);
[[nodiscard]] bool imageview_info_visible(HWND hwnd);

// One line for the status bar: zoom, rotation, and the texel under the cursor.
[[nodiscard]] std::string imageview_status(HWND hwnd);

}  // namespace gdarc
