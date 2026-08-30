#include "imageview.hpp"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <vector>

namespace gdarc {
namespace {

using u8 = std::uint8_t;
using u32 = std::uint32_t;

constexpr int kToolbarH   = 30;
constexpr int kInfoW      = 258;      // information panel, fixed width
constexpr int kCheckerPx  = 8;
constexpr double kZoomMin = 1.0 / 64;
constexpr double kZoomMax = 64.0;

// ---------------------------------------------------------------------------
// colours
// ---------------------------------------------------------------------------

constexpr COLORREF kBg        = RGB(28, 28, 32);
constexpr COLORREF kPanelBg   = RGB(38, 38, 44);
constexpr COLORREF kBarBg     = RGB(46, 46, 54);
constexpr COLORREF kBtnBg     = RGB(60, 60, 70);
constexpr COLORREF kBtnHot    = RGB(80, 80, 94);
constexpr COLORREF kBtnOn     = RGB(52, 96, 150);
constexpr COLORREF kText      = RGB(206, 214, 228);
constexpr COLORREF kTextDim   = RGB(140, 148, 162);
constexpr COLORREF kTextKey   = RGB(150, 190, 240);
constexpr COLORREF kRule      = RGB(64, 64, 74);

// ---------------------------------------------------------------------------
// toolbar buttons
//
// Owner drawn and hit tested by rectangle rather than made of child controls:
// the whole window is already painted by hand, and a strip of HWNDs would need
// its own font, colour and z-order handling to look like part of it.
// ---------------------------------------------------------------------------

enum class Cmd {
    None,
    ZoomOut, ZoomIn, Fit, Actual,
    P25, P50, P75, P100, P200, P400, P800,
    RotCCW, RotCW, Rot180, RotReset,
    ModeRGBA, ModeRGB, ModeAlpha,
    Checker, Info, Reset,
};

struct Button {
    Cmd cmd{Cmd::None};
    const wchar_t* label{nullptr};
    const wchar_t* tip{nullptr};
    RECT rc{};
    bool separatorBefore{false};
};

// ---------------------------------------------------------------------------
// state
// ---------------------------------------------------------------------------

// One box-filtered reduction of the display image. Level 0 is the image with
// the channel mode and any quadrant rotation already applied; each further
// level halves it. Minification samples the level nearest the zoom, so panning
// a large texture at a small zoom costs the viewport, not the texture.
struct MipLevel {
    int w{0}, h{0};
    std::vector<u32> px;        // 0xAARRGGBB, top-down, straight (not premultiplied)
};

struct ImgState {
    Image img;
    std::string caption;
    HFONT font{nullptr}, fontBold{nullptr}, fontMono{nullptr};

    std::vector<MipLevel> mips;   // display pyramid; empty when there is no image

    double zoom{1.0};
    bool fit{true};               // recompute zoom to fit on every resize
    double panX{0}, panY{0};      // screen pixels, from the centred position
    int quadrant{0};              // 0..3, applied when building the pyramid
    double freeDeg{0.0};          // extra rotation, applied at composite time
    ChannelMode mode{ChannelMode::RGBA};
    bool checker{true};
    bool infoVisible{true};

    bool dragging{false};
    POINT dragOrigin{};
    double dragPanX{0}, dragPanY{0};

    POINT cursor{-1, -1};         // client coords, for the readout
    bool cursorInImage{false};
    int cursorTexX{0}, cursorTexY{0};
    u32 cursorTexel{0};

    std::vector<Button> buttons;
    Cmd hot{Cmd::None};

    // Scratch for the composite, kept between paints so a drag does not
    // reallocate a megabyte per mouse move.
    std::vector<u32> scratch;
    int scratchW{0}, scratchH{0};
};

ImgState* state_of(HWND h)
{
    return reinterpret_cast<ImgState*>(::GetWindowLongPtrW(h, GWLP_USERDATA));
}

// ---------------------------------------------------------------------------
// geometry
// ---------------------------------------------------------------------------

RECT toolbar_rect(HWND h)
{
    RECT rc{};
    ::GetClientRect(h, &rc);
    return RECT{0, 0, rc.right, kToolbarH};
}

RECT info_rect(HWND h, const ImgState& st)
{
    RECT rc{};
    ::GetClientRect(h, &rc);
    if (!st.infoVisible) return RECT{rc.right, kToolbarH, rc.right, rc.bottom};
    const int x = std::max(rc.right / 2, rc.right - kInfoW);
    return RECT{x, kToolbarH, rc.right, rc.bottom};
}

// The viewport: what is left after the toolbar and the panel have taken theirs.
// Everything to do with the image is clamped to this, which is what stops a
// zoomed texture painting over the metadata.
RECT viewport_rect(HWND h, const ImgState& st)
{
    RECT rc{};
    ::GetClientRect(h, &rc);
    const RECT info = info_rect(h, st);
    return RECT{0, kToolbarH, std::max(0L, info.left), rc.bottom};
}

// The size of the image after quadrant rotation -- what the composite works in.
void display_size(const ImgState& st, int& w, int& h)
{
    if (st.mips.empty()) { w = h = 0; return; }
    w = st.mips[0].w;
    h = st.mips[0].h;
}

// ---------------------------------------------------------------------------
// display pyramid
// ---------------------------------------------------------------------------

// Level 0: channel mode and quadrant rotation baked in. Doing the rotation
// here rather than in the sampler keeps 100% exact -- a quadrant turn is a
// permutation of texels, so it stays a texel-for-pixel blit afterwards.
void build_level0(const ImgState& st, MipLevel& out)
{
    const int sw = st.img.width, sh = st.img.height;
    const bool swap = (st.quadrant & 1) != 0;
    out.w = swap ? sh : sw;
    out.h = swap ? sw : sh;
    out.px.assign(std::size_t(out.w) * out.h, 0);

    for (int y = 0; y < sh; ++y) {
        for (int x = 0; x < sw; ++x) {
            u32 p = st.img.pixels[std::size_t(y) * sw + x];
            switch (st.mode) {
                case ChannelMode::RGB:
                    p |= 0xFF000000u;
                    break;
                case ChannelMode::AlphaOnly: {
                    const u32 a = (p >> 24) & 0xFF;
                    p = 0xFF000000u | (a << 16) | (a << 8) | a;
                    break;
                }
                case ChannelMode::RGBA:
                default:
                    break;
            }
            int dx = x, dy = y;
            switch (st.quadrant & 3) {
                case 1: dx = sh - 1 - y; dy = x;              break;   // 90 CW
                case 2: dx = sw - 1 - x; dy = sh - 1 - y;     break;   // 180
                case 3: dx = y;          dy = sw - 1 - x;     break;   // 90 CCW
                default: break;
            }
            out.px[std::size_t(dy) * out.w + dx] = p;
        }
    }
}

// A 2x2 box reduction that averages in premultiplied space, so a transparent
// texel's colour does not bleed into its neighbours when minified.
void reduce(const MipLevel& src, MipLevel& dst)
{
    dst.w = std::max(1, src.w / 2);
    dst.h = std::max(1, src.h / 2);
    dst.px.assign(std::size_t(dst.w) * dst.h, 0);

    for (int y = 0; y < dst.h; ++y) {
        for (int x = 0; x < dst.w; ++x) {
            u32 sa = 0, sr = 0, sg = 0, sb = 0, n = 0;
            for (int dy = 0; dy < 2; ++dy) {
                const int sy = std::min(src.h - 1, y * 2 + dy);
                for (int dx = 0; dx < 2; ++dx) {
                    const int sx = std::min(src.w - 1, x * 2 + dx);
                    const u32 p = src.px[std::size_t(sy) * src.w + sx];
                    const u32 a = (p >> 24) & 0xFF;
                    sa += a;
                    sr += (((p >> 16) & 0xFF) * a) / 255;
                    sg += (((p >> 8) & 0xFF) * a) / 255;
                    sb += ((p & 0xFF) * a) / 255;
                    ++n;
                }
            }
            const u32 a = sa / n;
            u32 r = 0, g = 0, b = 0;
            if (sa) {                                  // back to straight alpha
                r = std::min<u32>(255, sr * 255 / sa);
                g = std::min<u32>(255, sg * 255 / sa);
                b = std::min<u32>(255, sb * 255 / sa);
            }
            dst.px[std::size_t(y) * dst.w + x] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
}

void build_pyramid(ImgState& st)
{
    st.mips.clear();
    if (!st.img.valid()) return;

    st.mips.emplace_back();
    build_level0(st, st.mips.front());

    while (st.mips.back().w > 1 || st.mips.back().h > 1) {
        MipLevel next;
        reduce(st.mips.back(), next);
        st.mips.push_back(std::move(next));
        if (st.mips.size() > 16) break;
    }
}

// ---------------------------------------------------------------------------
// view maths
//
// The mapping is: image space -> rotate about the image centre -> scale by
// zoom -> translate so the image centre lands at the viewport centre plus the
// pan. Compositing walks screen pixels and inverts it, which is what makes
// cursor-centred zoom and rotation compose without special cases.
// ---------------------------------------------------------------------------

struct View {
    double cx{0}, cy{0};        // viewport centre, client coords
    double zoom{1.0};
    double cosA{1.0}, sinA{0.0};
    int iw{0}, ih{0};           // display image size
};

View make_view(HWND h, const ImgState& st)
{
    View v;
    const RECT vp = viewport_rect(h, st);
    v.cx = vp.left + (vp.right - vp.left) / 2.0 + st.panX;
    v.cy = vp.top + (vp.bottom - vp.top) / 2.0 + st.panY;
    v.zoom = st.zoom;
    const double a = st.freeDeg * 3.14159265358979323846 / 180.0;
    v.cosA = std::cos(a);
    v.sinA = std::sin(a);
    display_size(st, v.iw, v.ih);
    return v;
}

// Screen -> image. Returns image-space coordinates in the *display* image
// (quadrant rotation already applied), which may be outside its bounds.
void screen_to_image(const View& v, double sx, double sy, double& ix, double& iy)
{
    const double dx = sx - v.cx;
    const double dy = sy - v.cy;
    const double ux = dx * v.cosA + dy * v.sinA;      // inverse rotation
    const double uy = -dx * v.sinA + dy * v.cosA;
    ix = ux / v.zoom + v.iw / 2.0;
    iy = uy / v.zoom + v.ih / 2.0;
}

void image_to_screen(const View& v, double ix, double iy, double& sx, double& sy)
{
    const double ux = (ix - v.iw / 2.0) * v.zoom;
    const double uy = (iy - v.ih / 2.0) * v.zoom;
    sx = v.cx + ux * v.cosA - uy * v.sinA;
    sy = v.cy + ux * v.sinA + uy * v.cosA;
}

// Undoes the quadrant rotation, so the readout names the texel the *file*
// holds rather than the one currently facing up.
void display_to_source(const ImgState& st, int dx, int dy, int& sx, int& sy)
{
    const int sw = st.img.width, sh = st.img.height;
    switch (st.quadrant & 3) {
        case 1: sx = dy;              sy = sh - 1 - dx;      break;
        case 2: sx = sw - 1 - dx;     sy = sh - 1 - dy;      break;
        case 3: sx = sw - 1 - dy;     sy = dx;               break;
        default: sx = dx;             sy = dy;               break;
    }
}

double fit_zoom(HWND h, const ImgState& st)
{
    int iw = 0, ih = 0;
    display_size(st, iw, ih);
    if (iw <= 0 || ih <= 0) return 1.0;
    const RECT vp = viewport_rect(h, st);
    const double aw = double(vp.right - vp.left) - 16;
    const double ah = double(vp.bottom - vp.top) - 16;
    if (aw <= 1 || ah <= 1) return 1.0;

    // A free rotation turns the image inside a larger bounding box; fit that
    // box, or a rotated texture would hang out of the viewport.
    const double a = st.freeDeg * 3.14159265358979323846 / 180.0;
    const double c = std::abs(std::cos(a)), s = std::abs(std::sin(a));
    const double bw = iw * c + ih * s;
    const double bh = iw * s + ih * c;
    return std::clamp(std::min(aw / bw, ah / bh), kZoomMin, kZoomMax);
}

void apply_fit(HWND h, ImgState& st)
{
    if (!st.fit || st.mips.empty()) return;
    st.zoom = fit_zoom(h, st);
    st.panX = st.panY = 0;
}

// Zooms about a fixed client point: the image texel under `ax, ay` is still
// under it afterwards. This is what "zoom centred on the cursor" means, and it
// falls out of solving the forward mapping for the pan.
void zoom_about(HWND h, ImgState& st, double newZoom, double ax, double ay)
{
    newZoom = std::clamp(newZoom, kZoomMin, kZoomMax);
    if (st.mips.empty()) { st.zoom = newZoom; return; }

    const View before = make_view(h, st);
    double ix = 0, iy = 0;
    screen_to_image(before, ax, ay, ix, iy);

    st.fit = false;
    st.zoom = newZoom;

    const View after = make_view(h, st);
    double sx = 0, sy = 0;
    image_to_screen(after, ix, iy, sx, sy);
    st.panX += ax - sx;
    st.panY += ay - sy;
}

void zoom_about_viewport_centre(HWND h, ImgState& st, double newZoom)
{
    const RECT vp = viewport_rect(h, st);
    zoom_about(h, st, newZoom, vp.left + (vp.right - vp.left) / 2.0,
               vp.top + (vp.bottom - vp.top) / 2.0);
}

// ---------------------------------------------------------------------------
// compositing
// ---------------------------------------------------------------------------

u32 checker_at(int x, int y)
{
    return ((x / kCheckerPx + y / kCheckerPx) & 1) ? 0xFF34343A : 0xFF46464C;
}

// Walks the viewport, inverts the view transform per pixel and samples the mip
// level nearest the zoom. Magnification is nearest neighbour on purpose: this
// is a texture inspector, and a blurred texel boundary at 800% hides exactly
// what somebody is zooming in to see.
void composite(const ImgState& st, const View& v, int vpW, int vpH,
               std::vector<u32>& out)
{
    out.assign(std::size_t(vpW) * vpH, 0);
    if (st.mips.empty()) return;

    // Level choice: at zoom >= 1 always level 0, so 100% is exact.
    int level = 0;
    if (v.zoom < 1.0) {
        const double scale = 1.0 / v.zoom;
        while (level + 1 < int(st.mips.size()) && (1 << (level + 1)) <= scale) ++level;
    }
    const MipLevel& mip = st.mips[std::size_t(level)];
    const double lvlScale = double(mip.w) / double(v.iw ? v.iw : 1);

    for (int y = 0; y < vpH; ++y) {
        u32* row = out.data() + std::size_t(y) * vpW;
        for (int x = 0; x < vpW; ++x) {
            // +0.5 samples pixel centres, which is what keeps a 1:1 blit from
            // drifting half a texel as the pan crosses an integer boundary.
            double ix = 0, iy = 0;
            screen_to_image(v, x + 0.5, y + 0.5, ix, iy);

            u32 bg = st.checker ? checker_at(x, y) : 0xFF1C1C20;
            if (ix < 0 || iy < 0 || ix >= v.iw || iy >= v.ih) {
                row[x] = st.checker ? 0xFF1C1C20 : bg;   // outside the image
                continue;
            }

            const int mx = std::clamp(int(ix * lvlScale), 0, mip.w - 1);
            const int my = std::clamp(int(iy * lvlScale), 0, mip.h - 1);
            const u32 p = mip.px[std::size_t(my) * mip.w + mx];
            const u32 a = (p >> 24) & 0xFF;

            if (a == 255) { row[x] = 0xFF000000u | (p & 0x00FFFFFFu); continue; }
            if (a == 0) { row[x] = bg; continue; }

            const u32 ir = (p >> 16) & 0xFF, ig = (p >> 8) & 0xFF, ib = p & 0xFF;
            const u32 br = (bg >> 16) & 0xFF, bgr = (bg >> 8) & 0xFF, bb = bg & 0xFF;
            const u32 r = (ir * a + br * (255 - a)) / 255;
            const u32 g = (ig * a + bgr * (255 - a)) / 255;
            const u32 b = (ib * a + bb * (255 - a)) / 255;
            row[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
}

// ---------------------------------------------------------------------------
// toolbar layout and painting
// ---------------------------------------------------------------------------

void layout_buttons(HWND h, ImgState& st)
{
    static const Button kDefs[]{
        {Cmd::ZoomOut,  L"−",   L"Zoom out",                          {}, false},
        {Cmd::ZoomIn,   L"+",        L"Zoom in",                           {}, false},
        {Cmd::Fit,      L"Fit",      L"Fit to window",                     {}, true},
        {Cmd::P25,      L"25%",      L"25%",                               {}, true},
        {Cmd::P50,      L"50%",      L"50%",                               {}, false},
        {Cmd::P75,      L"75%",      L"75%",                               {}, false},
        {Cmd::P100,     L"100%",     L"100% -- one texel per screen pixel", {}, false},
        {Cmd::P200,     L"200%",     L"200%",                              {}, false},
        {Cmd::P400,     L"400%",     L"400%",                              {}, false},
        {Cmd::P800,     L"800%",     L"800%",                              {}, false},
        {Cmd::RotCCW,   L"↺",   L"Rotate 90° anticlockwise",     {}, true},
        {Cmd::RotCW,    L"↻",   L"Rotate 90° clockwise",         {}, false},
        {Cmd::Rot180,   L"180°",L"Rotate 180°",                  {}, false},
        {Cmd::ModeRGBA, L"RGBA",     L"Composite over the checkerboard",    {}, true},
        {Cmd::ModeRGB,  L"RGB",      L"Ignore alpha -- treat it as opaque", {}, false},
        {Cmd::ModeAlpha,L"Alpha",    L"Alpha channel as greyscale",         {}, false},
        {Cmd::Checker,  L"▦",   L"Checkerboard behind transparency",   {}, true},
        {Cmd::Info,     L"Info",     L"Show the information panel",         {}, false},
        {Cmd::Reset,    L"Reset",    L"Reset zoom, pan and rotation",       {}, true},
    };

    st.buttons.assign(std::begin(kDefs), std::end(kDefs));

    HDC dc = ::GetDC(h);
    HGDIOBJ old = ::SelectObject(dc, st.font);
    int x = 6;
    for (Button& btn : st.buttons) {
        if (btn.separatorBefore) x += 8;
        SIZE sz{};
        ::GetTextExtentPoint32W(dc, btn.label, int(wcslen(btn.label)), &sz);
        const int w = std::max(26L, sz.cx + 14);
        btn.rc = RECT{x, 4, x + w, kToolbarH - 4};
        x += w + 3;
    }
    ::SelectObject(dc, old);
    ::ReleaseDC(h, dc);
}

bool button_is_on(const ImgState& st, Cmd c)
{
    // 'near' is a windef.h macro, hence the name.
    auto at = [&](double v) { return std::abs(st.zoom - v) < 1e-9 && !st.fit; };
    switch (c) {
        case Cmd::Fit:       return st.fit;
        case Cmd::P25:       return at(0.25);
        case Cmd::P50:       return at(0.5);
        case Cmd::P75:       return at(0.75);
        case Cmd::P100:      return at(1.0);
        case Cmd::P200:      return at(2.0);
        case Cmd::P400:      return at(4.0);
        case Cmd::P800:      return at(8.0);
        case Cmd::ModeRGBA:  return st.mode == ChannelMode::RGBA;
        case Cmd::ModeRGB:   return st.mode == ChannelMode::RGB;
        case Cmd::ModeAlpha: return st.mode == ChannelMode::AlphaOnly;
        case Cmd::Checker:   return st.checker;
        case Cmd::Info:      return st.infoVisible;
        default:             return false;
    }
}

void paint_toolbar(HDC dc, HWND h, ImgState& st)
{
    const RECT bar = toolbar_rect(h);
    HBRUSH bg = ::CreateSolidBrush(kBarBg);
    ::FillRect(dc, &bar, bg);
    ::DeleteObject(bg);

    HGDIOBJ oldFont = ::SelectObject(dc, st.font);
    ::SetBkMode(dc, TRANSPARENT);

    for (const Button& btn : st.buttons) {
        const bool on = button_is_on(st, btn.cmd);
        const bool hot = st.hot == btn.cmd;
        HBRUSH b = ::CreateSolidBrush(on ? kBtnOn : (hot ? kBtnHot : kBtnBg));
        ::FillRect(dc, &btn.rc, b);
        ::DeleteObject(b);
        ::SetTextColor(dc, on ? RGB(255, 255, 255) : kText);
        RECT r = btn.rc;
        ::DrawTextW(dc, btn.label, int(wcslen(btn.label)), &r,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // Live zoom readout, right aligned in whatever room is left.
    if (!st.mips.empty()) {
        const std::wstring z = std::format(L"{:.6g}%   {:.0f}°", st.zoom * 100.0,
                                           st.freeDeg + st.quadrant * 90.0);
        RECT r{bar.right - 150, bar.top, bar.right - 8, bar.bottom};
        if (!st.buttons.empty() && r.left > st.buttons.back().rc.right + 8) {
            ::SetTextColor(dc, kTextDim);
            ::DrawTextW(dc, z.c_str(), int(z.size()), &r,
                        DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
    }

    HPEN pen = ::CreatePen(PS_SOLID, 1, kRule);
    HGDIOBJ oldPen = ::SelectObject(dc, pen);
    ::MoveToEx(dc, 0, kToolbarH - 1, nullptr);
    ::LineTo(dc, bar.right, kToolbarH - 1);
    ::SelectObject(dc, oldPen);
    ::DeleteObject(pen);
    ::SelectObject(dc, oldFont);
}

// ---------------------------------------------------------------------------
// information panel
// ---------------------------------------------------------------------------

std::string human(std::uint64_t n)
{
    constexpr const char* unit[]{"B", "KB", "MB", "GB"};
    double v = double(n);
    int u = 0;
    while (v >= 1024.0 && u < 3) { v /= 1024.0; ++u; }
    return u == 0 ? std::format("{} B", n) : std::format("{:.1f} {}", v, unit[u]);
}

std::wstring widen(std::string_view s)
{
    if (s.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring out(std::size_t(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n);
    return out;
}

void paint_info(HDC dc, HWND h, ImgState& st)
{
    const RECT panel = info_rect(h, st);
    if (panel.left >= panel.right) return;

    HBRUSH bg = ::CreateSolidBrush(kPanelBg);
    ::FillRect(dc, &panel, bg);
    ::DeleteObject(bg);

    HPEN pen = ::CreatePen(PS_SOLID, 1, kRule);
    HGDIOBJ oldPen = ::SelectObject(dc, pen);
    ::MoveToEx(dc, panel.left, panel.top, nullptr);
    ::LineTo(dc, panel.left, panel.bottom);
    ::SelectObject(dc, oldPen);
    ::DeleteObject(pen);

    ::SetBkMode(dc, TRANSPARENT);
    int y = panel.top + 8;
    const int x0 = panel.left + 10;
    const int w = panel.right - x0 - 8;

    auto heading = [&](const wchar_t* t) {
        if (y > panel.bottom - 14) return;
        ::SelectObject(dc, st.fontBold);
        ::SetTextColor(dc, kTextKey);
        RECT r{x0, y, panel.right - 8, y + 16};
        ::DrawTextW(dc, t, -1, &r, DT_LEFT | DT_SINGLELINE);
        y += 19;
    };
    auto pair = [&](std::string_view k, std::string_view v) {
        if (y > panel.bottom - 14) return;
        ::SelectObject(dc, st.font);
        ::SetTextColor(dc, kTextDim);
        RECT rk{x0, y, x0 + 96, y + 15};
        const std::wstring wk = widen(k);
        ::DrawTextW(dc, wk.c_str(), int(wk.size()), &rk,
                    DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        ::SetTextColor(dc, kText);
        RECT rv{x0 + 98, y, panel.right - 8, y + 15};
        const std::wstring wv = widen(v);
        ::DrawTextW(dc, wv.c_str(), int(wv.size()), &rv,
                    DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        y += 16;
    };
    auto rule = [&] {
        if (y > panel.bottom - 8) return;
        HPEN p2 = ::CreatePen(PS_SOLID, 1, kRule);
        HGDIOBJ op = ::SelectObject(dc, p2);
        ::MoveToEx(dc, x0, y + 3, nullptr);
        ::LineTo(dc, panel.right - 8, y + 3);
        ::SelectObject(dc, op);
        ::DeleteObject(p2);
        y += 10;
    };
    (void)w;

    if (!st.img.valid()) {
        ::SelectObject(dc, st.font);
        ::SetTextColor(dc, kTextDim);
        RECT r{x0, y, panel.right - 8, y + 40};
        ::DrawTextW(dc, L"No texture loaded.", -1, &r, DT_LEFT | DT_WORDBREAK);
        return;
    }

    heading(L"Texture");
    pair("Width", std::format("{} px", st.img.width));
    pair("Height", std::format("{} px", st.img.height));
    pair("Format", st.img.format);
    pair("Mipmaps", std::format("{}", st.img.mipCount));
    pair("Alpha", st.img.hasAlpha ? "yes" : "no");
    pair("Compression", st.img.compressed
             ? std::format("block, {} B/4x4", st.img.blockBytes)
             : std::string("none (raw)"));
    pair("Bits/texel", st.img.compressed
             ? std::format("{:.1f}", st.img.blockBytes * 8.0 / 16.0)
             : std::format("{}", st.img.rgbBits));
    pair("Top mip", human(st.img.topMipBytes));
    if (st.img.texVersion) {
        pair("TEX version", std::format("{}", st.img.texVersion));
        pair("Mip bias", std::format("{}", st.img.mipBias));
    }

    rule();
    heading(L"View");
    pair("Zoom", std::format("{:.6g}%{}", st.zoom * 100.0, st.fit ? "  (fit)" : ""));
    pair("Rotation", std::format("{:.6g}°", st.freeDeg + st.quadrant * 90.0));
    pair("Channels", st.mode == ChannelMode::RGBA ? "RGBA"
                     : st.mode == ChannelMode::RGB ? "RGB (alpha ignored)"
                                                   : "Alpha only");
    pair("Pan", std::format("{:.0f}, {:.0f}", st.panX, st.panY));

    rule();
    heading(L"Cursor");
    if (st.cursorInImage) {
        const u32 p = st.cursorTexel;
        pair("Texel", std::format("{}, {}", st.cursorTexX, st.cursorTexY));
        pair("RGBA", std::format("{}, {}, {}, {}", (p >> 16) & 0xFF, (p >> 8) & 0xFF,
                                 p & 0xFF, (p >> 24) & 0xFF));
        pair("Hex", std::format("0x{:08X}", p));
    } else {
        pair("Texel", "--");
        pair("RGBA", "--");
        pair("Hex", "--");
    }

    // The header fields, verbatim, with the offset each one was read from.
    // This is the part that makes the panel useful for reversing rather than
    // only for looking at the picture.
    if (!st.img.info.empty()) {
        rule();
        heading(L"File fields");
        ::SelectObject(dc, st.fontMono);
        for (const InfoRow& r : st.img.info) {
            if (y > panel.bottom - 14) break;
            ::SetTextColor(dc, kTextDim);
            const std::wstring off = r.offset == std::size_t(-1)
                ? std::wstring(L"      ")
                : widen(std::format("+{:04X}", r.offset));
            RECT ro{x0, y, x0 + 44, y + 14};
            ::DrawTextW(dc, off.c_str(), int(off.size()), &ro, DT_LEFT | DT_SINGLELINE);
            ::SetTextColor(dc, kText);
            const std::wstring line = widen(std::format("{} = {}", r.label, r.value));
            RECT rl{x0 + 46, y, panel.right - 8, y + 14};
            ::DrawTextW(dc, line.c_str(), int(line.size()), &rl,
                        DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
            y += 14;
        }
    }
}

// ---------------------------------------------------------------------------
// paint
// ---------------------------------------------------------------------------

void paint(HWND hwnd, ImgState& st)
{
    PAINTSTRUCT ps{};
    HDC dc = ::BeginPaint(hwnd, &ps);
    RECT rc{};
    ::GetClientRect(hwnd, &rc);

    HDC mem = ::CreateCompatibleDC(dc);
    HBITMAP back = ::CreateCompatibleBitmap(dc, std::max(1L, rc.right),
                                            std::max(1L, rc.bottom));
    HGDIOBJ oldBack = ::SelectObject(mem, back);

    HBRUSH bg = ::CreateSolidBrush(kBg);
    ::FillRect(mem, &rc, bg);
    ::DeleteObject(bg);

    const RECT vp = viewport_rect(hwnd, st);
    const int vpW = std::max(0L, vp.right - vp.left);
    const int vpH = std::max(0L, vp.bottom - vp.top);

    if (!st.mips.empty() && vpW > 0 && vpH > 0) {
        const View v = make_view(hwnd, st);
        // The composite works in viewport-local coordinates, so shift the view
        // centre into them; that is also what confines every written pixel to
        // the viewport, whatever the zoom.
        View local = v;
        local.cx -= vp.left;
        local.cy -= vp.top;
        composite(st, local, vpW, vpH, st.scratch);
        st.scratchW = vpW;
        st.scratchH = vpH;

        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = vpW;
        bi.bmiHeader.biHeight = -vpH;                 // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        ::SetDIBitsToDevice(mem, vp.left, vp.top, vpW, vpH, 0, 0, 0, vpH,
                            st.scratch.data(), &bi, DIB_RGB_COLORS);
    } else if (vpW > 0 && vpH > 0) {
        HGDIOBJ oldFont = ::SelectObject(mem, st.font);
        ::SetBkMode(mem, TRANSPARENT);
        ::SetTextColor(mem, RGB(110, 110, 120));
        RECT r = vp;
        ::DrawTextW(mem, L"(no image)", -1, &r,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        ::SelectObject(mem, oldFont);
    }

    // The caption goes inside the viewport, but the metadata does not depend on
    // it: the panel carries everything, so a caption clipped by a narrow window
    // costs nothing.
    if (!st.caption.empty() && vpW > 40) {
        HGDIOBJ oldFont = ::SelectObject(mem, st.font);
        ::SetBkMode(mem, TRANSPARENT);
        ::SetTextColor(mem, RGB(120, 128, 142));
        RECT r{vp.left + 8, vp.bottom - 20, vp.right - 8, vp.bottom - 4};
        const std::wstring wc = widen(st.caption);
        ::DrawTextW(mem, wc.c_str(), int(wc.size()), &r,
                    DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        ::SelectObject(mem, oldFont);
    }

    paint_info(mem, hwnd, st);
    paint_toolbar(mem, hwnd, st);

    ::BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    ::SelectObject(mem, oldBack);
    ::DeleteObject(back);
    ::DeleteDC(mem);
    ::EndPaint(hwnd, &ps);
}

// ---------------------------------------------------------------------------
// commands
// ---------------------------------------------------------------------------

void rebuild_and_refit(HWND h, ImgState& st)
{
    build_pyramid(st);
    if (st.fit) apply_fit(h, st);
    ::InvalidateRect(h, nullptr, FALSE);
}

void do_command(HWND h, ImgState& st, Cmd c)
{
    auto preset = [&](double z) { st.fit = false; zoom_about_viewport_centre(h, st, z); };

    switch (c) {
        case Cmd::ZoomOut: st.fit = false; zoom_about_viewport_centre(h, st, st.zoom / 1.25); break;
        case Cmd::ZoomIn:  st.fit = false; zoom_about_viewport_centre(h, st, st.zoom * 1.25); break;
        case Cmd::Fit:     st.fit = true; apply_fit(h, st); break;
        case Cmd::Actual:
        case Cmd::P100:    preset(1.0); break;
        case Cmd::P25:     preset(0.25); break;
        case Cmd::P50:     preset(0.5); break;
        case Cmd::P75:     preset(0.75); break;
        case Cmd::P200:    preset(2.0); break;
        case Cmd::P400:    preset(4.0); break;
        case Cmd::P800:    preset(8.0); break;

        case Cmd::RotCW:   st.quadrant = (st.quadrant + 1) & 3; rebuild_and_refit(h, st); break;
        case Cmd::RotCCW:  st.quadrant = (st.quadrant + 3) & 3; rebuild_and_refit(h, st); break;
        case Cmd::Rot180:  st.quadrant = (st.quadrant + 2) & 3; rebuild_and_refit(h, st); break;
        case Cmd::RotReset: st.quadrant = 0; st.freeDeg = 0; rebuild_and_refit(h, st); break;

        case Cmd::ModeRGBA:  st.mode = ChannelMode::RGBA; rebuild_and_refit(h, st); break;
        case Cmd::ModeRGB:   st.mode = ChannelMode::RGB; rebuild_and_refit(h, st); break;
        case Cmd::ModeAlpha: st.mode = ChannelMode::AlphaOnly; rebuild_and_refit(h, st); break;

        case Cmd::Checker: st.checker = !st.checker; break;
        case Cmd::Info:
            st.infoVisible = !st.infoVisible;
            layout_buttons(h, st);
            if (st.fit) apply_fit(h, st);
            break;
        case Cmd::Reset:
            st.fit = true;
            st.quadrant = 0;
            st.freeDeg = 0;
            st.panX = st.panY = 0;
            rebuild_and_refit(h, st);
            break;
        default: break;
    }
    ::InvalidateRect(h, nullptr, FALSE);
}

Cmd hit_test(const ImgState& st, POINT p)
{
    for (const Button& b : st.buttons)
        if (::PtInRect(&b.rc, p)) return b.cmd;
    return Cmd::None;
}

void update_cursor_readout(HWND h, ImgState& st, POINT p)
{
    st.cursor = p;
    st.cursorInImage = false;
    if (st.mips.empty()) return;
    const RECT vp = viewport_rect(h, st);
    if (!::PtInRect(&vp, p)) return;

    const View v = make_view(h, st);
    double ix = 0, iy = 0;
    screen_to_image(v, p.x + 0.5, p.y + 0.5, ix, iy);
    if (ix < 0 || iy < 0 || ix >= v.iw || iy >= v.ih) return;

    int sx = 0, sy = 0;
    display_to_source(st, int(ix), int(iy), sx, sy);
    if (sx < 0 || sy < 0 || sx >= st.img.width || sy >= st.img.height) return;

    st.cursorInImage = true;
    st.cursorTexX = sx;
    st.cursorTexY = sy;
    st.cursorTexel = st.img.pixels[std::size_t(sy) * st.img.width + sx];
}

// ---------------------------------------------------------------------------
// window procedure
// ---------------------------------------------------------------------------

LRESULT CALLBACK img_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    ImgState* st = state_of(hwnd);

    switch (msg) {
        case WM_NCCREATE:
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                                reinterpret_cast<LONG_PTR>(new ImgState{}));
            return TRUE;

        case WM_CREATE:
            st->font = ::CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                     DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                                     CLEARTYPE_QUALITY, VARIABLE_PITCH | FF_SWISS,
                                     L"Segoe UI");
            st->fontBold = ::CreateFontW(-12, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                         DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                                         CLEARTYPE_QUALITY, VARIABLE_PITCH | FF_SWISS,
                                         L"Segoe UI");
            st->fontMono = ::CreateFontW(-11, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                         DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                                         CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN,
                                         L"Consolas");
            layout_buttons(hwnd, *st);
            return 0;

        case WM_DESTROY:
            if (st) {
                if (st->font) ::DeleteObject(st->font);
                if (st->fontBold) ::DeleteObject(st->fontBold);
                if (st->fontMono) ::DeleteObject(st->fontMono);
                delete st;
                ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            }
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
            paint(hwnd, *st);
            return 0;

        case WM_SIZE:
            layout_buttons(hwnd, *st);
            apply_fit(hwnd, *st);
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case WM_MOUSEWHEEL: {
            if (st->mips.empty()) return 0;
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ::ScreenToClient(hwnd, &p);              // wheel coords are screen coords
            const RECT vp = viewport_rect(hwnd, *st);
            if (!::PtInRect(&vp, p)) return 0;
            const int delta = GET_WHEEL_DELTA_WPARAM(wp);
            const double factor = (delta > 0) ? 1.25 : 1.0 / 1.25;
            zoom_about(hwnd, *st, st->zoom * factor, p.x, p.y);
            update_cursor_readout(hwnd, *st, p);
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_LBUTTONDOWN: {
            ::SetFocus(hwnd);
            const POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            const Cmd c = hit_test(*st, p);
            if (c != Cmd::None) { do_command(hwnd, *st, c); return 0; }
            const RECT vp = viewport_rect(hwnd, *st);
            if (::PtInRect(&vp, p) && !st->mips.empty()) {
                st->dragging = true;
                st->dragOrigin = p;
                st->dragPanX = st->panX;
                st->dragPanY = st->panY;
                ::SetCapture(hwnd);
            }
            return 0;
        }

        case WM_MOUSEMOVE: {
            const POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (st->dragging) {
                // Pan follows the cursor one for one in screen pixels, which is
                // the only mapping that feels like dragging the image itself.
                st->fit = false;
                st->panX = st->dragPanX + (p.x - st->dragOrigin.x);
                st->panY = st->dragPanY + (p.y - st->dragOrigin.y);
                update_cursor_readout(hwnd, *st, p);
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            const Cmd was = st->hot;
            st->hot = hit_test(*st, p);
            update_cursor_readout(hwnd, *st, p);
            if (was != st->hot) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                ::TrackMouseEvent(&tme);
            }
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_MOUSELEAVE:
            st->hot = Cmd::None;
            st->cursorInImage = false;
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case WM_LBUTTONUP:
            if (st->dragging) { st->dragging = false; ::ReleaseCapture(); }
            return 0;

        case WM_MBUTTONDOWN:                          // middle click restores fit
            do_command(hwnd, *st, Cmd::Fit);
            return 0;

        case WM_LBUTTONDBLCLK: {
            const POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            const RECT vp = viewport_rect(hwnd, *st);
            // Double click toggles between fit and 1:1 about the cursor, which
            // is the pair of zooms actually worth switching between.
            if (::PtInRect(&vp, p)) {
                if (st->fit) { st->fit = false; zoom_about(hwnd, *st, 1.0, p.x, p.y); }
                else         { st->fit = true; apply_fit(hwnd, *st); }
                ::InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        case WM_SETCURSOR: {
            POINT p{};
            ::GetCursorPos(&p);
            ::ScreenToClient(hwnd, &p);
            const RECT vp = viewport_rect(hwnd, *st);
            if (::PtInRect(&vp, p) && !st->mips.empty()) {
                ::SetCursor(::LoadCursorW(nullptr, st->dragging ? IDC_SIZEALL : IDC_HAND));
                return TRUE;
            }
            break;
        }

        case WM_GETDLGCODE:
            return DLGC_WANTARROWS | DLGC_WANTCHARS;

        case WM_KEYDOWN:
            switch (wp) {
                case VK_ADD: case VK_OEM_PLUS:  do_command(hwnd, *st, Cmd::ZoomIn); return 0;
                case VK_SUBTRACT: case VK_OEM_MINUS: do_command(hwnd, *st, Cmd::ZoomOut); return 0;
                case '0':                       do_command(hwnd, *st, Cmd::Fit); return 0;
                case '1':                       do_command(hwnd, *st, Cmd::P100); return 0;
                case 'R':                       do_command(hwnd, *st, Cmd::Reset); return 0;
                case 'A':                       do_command(hwnd, *st, Cmd::ModeAlpha); return 0;
                case 'C':                       do_command(hwnd, *st, Cmd::Checker); return 0;
                case 'I':                       do_command(hwnd, *st, Cmd::Info); return 0;
                case VK_OEM_4:                  do_command(hwnd, *st, Cmd::RotCCW); return 0;
                case VK_OEM_6:                  do_command(hwnd, *st, Cmd::RotCW); return 0;
                case VK_LEFT:  st->fit = false; st->panX += 32; ::InvalidateRect(hwnd, nullptr, FALSE); return 0;
                case VK_RIGHT: st->fit = false; st->panX -= 32; ::InvalidateRect(hwnd, nullptr, FALSE); return 0;
                case VK_UP:    st->fit = false; st->panY += 32; ::InvalidateRect(hwnd, nullptr, FALSE); return 0;
                case VK_DOWN:  st->fit = false; st->panY -= 32; ::InvalidateRect(hwnd, nullptr, FALSE); return 0;
                default: break;
            }
            break;

        default:
            break;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

// ---------------------------------------------------------------------------
// public interface
// ---------------------------------------------------------------------------

void imageview_register(HINSTANCE inst)
{
    static bool done = false;
    if (done) return;
    done = true;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = img_proc;
    wc.hInstance = inst;
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kImageViewClass;
    ::RegisterClassExW(&wc);
}

HWND imageview_create(HWND parent, HINSTANCE inst, int id)
{
    return ::CreateWindowExW(WS_EX_CLIENTEDGE, kImageViewClass, nullptr,
                             WS_CHILD | WS_TABSTOP, 0, 0, 100, 100, parent,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst,
                             nullptr);
}

void imageview_set(HWND hwnd, const Image& img, std::string caption)
{
    ImgState* st = state_of(hwnd);
    if (!st) return;
    st->img = img;
    st->caption = std::move(caption);
    // The channel mode, checkerboard and panel visibility are deliberately
    // kept across images: they are how somebody is working, not a property of
    // the file. Zoom, pan and rotation reset, because they are.
    st->fit = true;
    st->panX = st->panY = 0;
    st->quadrant = 0;
    st->freeDeg = 0;
    st->cursorInImage = false;
    build_pyramid(*st);
    layout_buttons(hwnd, *st);
    apply_fit(hwnd, *st);
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

void imageview_clear(HWND hwnd)
{
    ImgState* st = state_of(hwnd);
    if (!st) return;
    st->img = Image{};
    st->caption.clear();
    st->mips.clear();
    st->cursorInImage = false;
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

void imageview_set_zoom(HWND hwnd, double z)
{
    ImgState* st = state_of(hwnd);
    if (!st) return;
    if (z <= 0) { st->fit = true; apply_fit(hwnd, *st); }
    else { st->fit = false; zoom_about_viewport_centre(hwnd, *st, z); }
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

void imageview_zoom_step(HWND hwnd, int direction)
{
    ImgState* st = state_of(hwnd);
    if (!st) return;
    do_command(hwnd, *st, direction > 0 ? Cmd::ZoomIn : Cmd::ZoomOut);
}

void imageview_fit(HWND hwnd)
{
    ImgState* st = state_of(hwnd);
    if (st) do_command(hwnd, *st, Cmd::Fit);
}

void imageview_reset_view(HWND hwnd)
{
    ImgState* st = state_of(hwnd);
    if (st) do_command(hwnd, *st, Cmd::Reset);
}

double imageview_zoom(HWND hwnd)
{
    ImgState* st = state_of(hwnd);
    return st ? st->zoom : 1.0;
}

void imageview_rotate_quadrant(HWND hwnd, int quadrants)
{
    ImgState* st = state_of(hwnd);
    if (!st) return;
    st->quadrant = ((st->quadrant + quadrants) % 4 + 4) % 4;
    rebuild_and_refit(hwnd, *st);
}

void imageview_set_rotation(HWND hwnd, double degrees)
{
    ImgState* st = state_of(hwnd);
    if (!st) return;
    // Whole quadrants go through the pyramid so they stay texel exact; only
    // the remainder is left to the sampler.
    const double norm = std::fmod(std::fmod(degrees, 360.0) + 360.0, 360.0);
    const int q = int(norm / 90.0);
    const double rem = norm - q * 90.0;
    st->quadrant = q & 3;
    st->freeDeg = rem;
    rebuild_and_refit(hwnd, *st);
}

double imageview_rotation(HWND hwnd)
{
    ImgState* st = state_of(hwnd);
    return st ? st->freeDeg + st->quadrant * 90.0 : 0.0;
}

void imageview_set_channel_mode(HWND hwnd, ChannelMode m)
{
    ImgState* st = state_of(hwnd);
    if (!st) return;
    st->mode = m;
    rebuild_and_refit(hwnd, *st);
}

ChannelMode imageview_channel_mode(HWND hwnd)
{
    ImgState* st = state_of(hwnd);
    return st ? st->mode : ChannelMode::RGBA;
}

void imageview_set_checker(HWND hwnd, bool on)
{
    ImgState* st = state_of(hwnd);
    if (!st) return;
    st->checker = on;
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

bool imageview_checker(HWND hwnd)
{
    ImgState* st = state_of(hwnd);
    return st ? st->checker : true;
}

void imageview_set_info_visible(HWND hwnd, bool on)
{
    ImgState* st = state_of(hwnd);
    if (!st || st->infoVisible == on) return;
    do_command(hwnd, *st, Cmd::Info);
}

bool imageview_info_visible(HWND hwnd)
{
    ImgState* st = state_of(hwnd);
    return st ? st->infoVisible : true;
}

std::string imageview_status(HWND hwnd)
{
    ImgState* st = state_of(hwnd);
    if (!st || !st->img.valid()) return {};
    std::string s = std::format("{}  {}x{}  zoom {:.6g}%", st->img.format, st->img.width,
                                st->img.height, st->zoom * 100.0);
    const double rot = st->freeDeg + st->quadrant * 90.0;
    if (rot != 0.0) s += std::format("  rot {:.6g}°", rot);
    if (st->cursorInImage) {
        const u32 p = st->cursorTexel;
        s += std::format("  |  ({}, {}) = {} {} {} a{}", st->cursorTexX, st->cursorTexY,
                         (p >> 16) & 0xFF, (p >> 8) & 0xFF, p & 0xFF, (p >> 24) & 0xFF);
    }
    return s;
}

}  // namespace gdarc
