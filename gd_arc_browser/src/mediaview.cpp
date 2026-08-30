#include "mediaview.hpp"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace gdarc {
namespace {

// Layout constants, in pixels. The transport is a fixed-height strip pinned to
// the bottom; whatever is left above it belongs to the waveform or the picture.
constexpr int kPad = 10;
constexpr int kCaptionH = 20;
constexpr int kTransportH = 46;
constexpr int kButtonW = 30;
constexpr int kButtonH = 22;
constexpr int kSeekH = 8;
constexpr int kVolumeW = 70;
constexpr UINT_PTR kTimerId = 1;
constexpr UINT kTimerMs = 33;                 // ~30 Hz playhead and video pull

const COLORREF kBack = RGB(28, 28, 30);
const COLORREF kPanel = RGB(42, 42, 46);
const COLORREF kEdge = RGB(70, 70, 76);
const COLORREF kText = RGB(226, 226, 230);
const COLORREF kDim = RGB(150, 150, 158);
const COLORREF kWave = RGB(96, 168, 232);
const COLORREF kWaveDone = RGB(150, 205, 255);
const COLORREF kAccent = RGB(120, 190, 255);
const COLORREF kError = RGB(232, 140, 130);

std::wstring widen(std::string_view s)
{
    if (s.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring out(std::size_t(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n);
    return out;
}

std::string clock_text(double seconds)
{
    if (!(seconds >= 0.0)) seconds = 0.0;
    const int total = int(seconds);
    return std::format("{}:{:02}", total / 60, total % 60);
}

enum class Hit { None, Play, Stop, Loop, Seek, Volume };

struct View {
    std::string caption;
    std::string message;                 // shown instead of a player
    bool isError{false};

    ClipPlayer player;
    std::unique_ptr<VideoStream> video;
    VideoFrame frame;                    // current picture, video only
    std::vector<std::uint32_t> blank;

    Hit dragging{Hit::None};

    // Cached geometry, recomputed on every paint and reused by hit testing.
    RECT playBtn{}, stopBtn{}, loopBtn{}, seekBar{}, volBar{};
};

View* view_of(HWND h)
{
    return reinterpret_cast<View*>(::GetWindowLongPtrW(h, GWLP_USERDATA));
}

// The player owns the timeline in both modes: for a video the soundtrack is the
// clock, so the picture is pulled at whatever time the audio has reached.
double position_seconds(const View& v)
{
    if (v.player.has_clip()) return v.player.position_seconds();
    return 0.0;
}

double duration_seconds(const View& v)
{
    if (v.video) return v.video->duration();
    if (v.player.has_clip()) return v.player.clip().seconds();
    return 0.0;
}

bool has_media(const View& v) { return v.player.has_clip() || v.video != nullptr; }

void compute_layout(HWND hwnd, View& v)
{
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    const int w = int(rc.right), h = int(rc.bottom);

    const int barTop = std::max(0, h - kTransportH);
    int x = kPad;
    const int rowY = barTop + 6;

    v.playBtn = {x, rowY, x + kButtonW, rowY + kButtonH};
    x += kButtonW + 4;
    v.stopBtn = {x, rowY, x + kButtonW, rowY + kButtonH};
    x += kButtonW + 10;

    const int volX = std::max(x, w - kPad - kVolumeW);
    v.volBar = {volX, rowY + (kButtonH - kSeekH) / 2, volX + kVolumeW,
                rowY + (kButtonH + kSeekH) / 2};

    const int loopX = std::max(x, volX - 8 - 44);
    v.loopBtn = {loopX, rowY, loopX + 44, rowY + kButtonH};

    const int seekY = barTop + 6 + kButtonH + 6;
    v.seekBar = {kPad, seekY, std::max(kPad, w - kPad), seekY + kSeekH};
}

void fill_rect(HDC dc, const RECT& r, COLORREF c)
{
    HBRUSH b = ::CreateSolidBrush(c);
    ::FillRect(dc, &r, b);
    ::DeleteObject(b);
}

void frame_rect(HDC dc, const RECT& r, COLORREF c)
{
    HBRUSH b = ::CreateSolidBrush(c);
    ::FrameRect(dc, &r, b);
    ::DeleteObject(b);
}

void draw_text(HDC dc, int x, int y, std::string_view s, COLORREF colour)
{
    const std::wstring w = widen(s);
    ::SetTextColor(dc, colour);
    ::TextOutW(dc, x, y, w.c_str(), int(w.size()));
}

// A rounded-ish slider: a dark trough, a filled portion, and a knob.
void draw_slider(HDC dc, const RECT& r, double t, bool enabled)
{
    fill_rect(dc, r, kPanel);
    frame_rect(dc, r, kEdge);
    if (!enabled) return;

    const int width = r.right - r.left;
    const int fill = int(std::clamp(t, 0.0, 1.0) * width);
    if (fill > 0) {
        RECT f = {r.left, r.top, r.left + fill, r.bottom};
        fill_rect(dc, f, kAccent);
    }
    const int kx = r.left + fill;
    RECT knob = {kx - 3, r.top - 4, kx + 3, r.bottom + 4};
    fill_rect(dc, knob, kText);
}

void draw_button(HDC dc, const RECT& r, std::string_view label, bool active)
{
    fill_rect(dc, r, active ? kAccent : kPanel);
    frame_rect(dc, r, kEdge);
    SIZE sz{};
    const std::wstring w = widen(label);
    ::GetTextExtentPoint32W(dc, w.c_str(), int(w.size()), &sz);
    ::SetTextColor(dc, active ? kBack : kText);
    ::TextOutW(dc, (r.left + r.right - sz.cx) / 2, (r.top + r.bottom - sz.cy) / 2,
               w.c_str(), int(w.size()));
}

void draw_waveform(HDC dc, const RECT& area, const AudioClip& clip, double played)
{
    fill_rect(dc, area, RGB(20, 20, 22));
    const int w = area.right - area.left;
    const int h = area.bottom - area.top;
    if (w <= 2 || h <= 4 || clip.peakMin.empty()) return;

    const int mid = area.top + h / 2;
    const int half = h / 2 - 2;
    const std::size_t buckets = clip.peakMin.size();
    const int playedX = area.left + int(std::clamp(played, 0.0, 1.0) * w);

    // A zero line makes silence readable rather than looking like a gap.
    HPEN zero = ::CreatePen(PS_SOLID, 1, RGB(58, 58, 64));
    HGDIOBJ old = ::SelectObject(dc, zero);
    ::MoveToEx(dc, area.left, mid, nullptr);
    ::LineTo(dc, area.right, mid);
    ::SelectObject(dc, old);
    ::DeleteObject(zero);

    HPEN before = ::CreatePen(PS_SOLID, 1, kWaveDone);
    HPEN after = ::CreatePen(PS_SOLID, 1, kWave);

    for (int px = 0; px < w; ++px) {
        const std::size_t b = std::min(buckets - 1, std::size_t(std::size_t(px) * buckets / std::size_t(w)));
        const int lo = mid - clip.peakMax[b] * half / 32768;
        const int hi = mid - clip.peakMin[b] * half / 32768;
        const int x = area.left + px;
        HGDIOBJ prev = ::SelectObject(dc, x <= playedX ? before : after);
        ::MoveToEx(dc, x, std::min(lo, hi), nullptr);
        ::LineTo(dc, x, std::max(lo, hi) + 1);
        ::SelectObject(dc, prev);
    }
    ::DeleteObject(before);
    ::DeleteObject(after);

    // Playhead.
    HPEN head = ::CreatePen(PS_SOLID, 1, RGB(255, 255, 255));
    old = ::SelectObject(dc, head);
    ::MoveToEx(dc, playedX, area.top, nullptr);
    ::LineTo(dc, playedX, area.bottom);
    ::SelectObject(dc, old);
    ::DeleteObject(head);
}

void draw_frame_image(HDC dc, const RECT& area, const VideoFrame& f)
{
    fill_rect(dc, area, RGB(0, 0, 0));
    if (!f.valid() || f.pixels.empty()) return;

    const int aw = area.right - area.left, ah = area.bottom - area.top;
    if (aw <= 0 || ah <= 0) return;

    // Fit inside the area, preserving the picture's aspect ratio.
    const double scale = std::min(double(aw) / f.width, double(ah) / f.height);
    const int dw = std::max(1, int(f.width * scale));
    const int dh = std::max(1, int(f.height * scale));
    const int dx = area.left + (aw - dw) / 2;
    const int dy = area.top + (ah - dh) / 2;

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = f.width;
    bi.bmiHeader.biHeight = -f.height;        // negative: rows are top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    ::SetStretchBltMode(dc, HALFTONE);
    ::SetBrushOrgEx(dc, 0, 0, nullptr);
    ::StretchDIBits(dc, dx, dy, dw, dh, 0, 0, f.width, f.height,
                    f.pixels.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
}

void paint(HWND hwnd, View& v)
{
    PAINTSTRUCT ps{};
    HDC screen = ::BeginPaint(hwnd, &ps);

    RECT rc{};
    ::GetClientRect(hwnd, &rc);

    // Double buffered: the waveform is a lot of one-pixel lines and would
    // otherwise flicker on every playhead tick.
    HDC dc = ::CreateCompatibleDC(screen);
    HBITMAP bmp = ::CreateCompatibleBitmap(screen, rc.right, rc.bottom);
    HGDIOBJ oldBmp = ::SelectObject(dc, bmp);
    HGDIOBJ oldFont = ::SelectObject(dc, ::GetStockObject(DEFAULT_GUI_FONT));
    ::SetBkMode(dc, TRANSPARENT);

    fill_rect(dc, rc, kBack);
    compute_layout(hwnd, v);

    if (!v.caption.empty()) draw_text(dc, kPad, 4, v.caption, kText);

    const RECT area = {kPad, kCaptionH + 4, std::max(kPad, int(rc.right) - kPad),
                       std::max(kCaptionH + 4, int(rc.bottom) - kTransportH - 6)};

    if (!has_media(v)) {
        draw_text(dc, kPad, kCaptionH + 12, v.message.empty() ? "no media loaded" : v.message,
                  v.isError ? kError : kDim);
    } else if (v.video) {
        draw_frame_image(dc, area, v.frame);
        if (!v.message.empty()) draw_text(dc, kPad + 6, area.top + 6, v.message, kError);
    } else {
        draw_waveform(dc, area, v.player.clip(), v.player.fraction());
    }

    if (has_media(v)) {
        const double pos = position_seconds(v);
        const double dur = duration_seconds(v);

        draw_button(dc, v.playBtn, v.player.playing() ? "||" : ">", false);
        draw_button(dc, v.stopBtn, "[]", false);
        draw_button(dc, v.loopBtn, "loop", v.player.loop());

        const std::string t = std::format("{} / {}", clock_text(pos), clock_text(dur));
        draw_text(dc, v.stopBtn.right + 10, v.playBtn.top + 4, t, kDim);

        draw_slider(dc, v.seekBar, dur > 0 ? pos / dur : 0.0, true);
        draw_slider(dc, v.volBar, double(v.player.volume()), true);
    }

    ::BitBlt(screen, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);

    ::SelectObject(dc, oldFont);
    ::SelectObject(dc, oldBmp);
    ::DeleteObject(bmp);
    ::DeleteDC(dc);
    ::EndPaint(hwnd, &ps);
}

bool in_rect(const RECT& r, POINT p)
{
    return p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom;
}

// The seek bar and volume slider are grabbed a few pixels above and below their
// drawn height, so they are not fiddly to hit.
bool near_rect(const RECT& r, POINT p, int slack)
{
    return p.x >= r.left - slack && p.x < r.right + slack && p.y >= r.top - slack &&
           p.y < r.bottom + slack;
}

double fraction_at(const RECT& r, POINT p)
{
    const int w = r.right - r.left;
    return w > 0 ? std::clamp(double(p.x - r.left) / w, 0.0, 1.0) : 0.0;
}

// Pulls the picture that belongs at the soundtrack's current time.
void refresh_video_frame(View& v)
{
    if (!v.video) return;
    const double t = v.player.has_clip() ? v.player.position_seconds() : 0.0;
    std::string err;
    if (!v.video->frame_at(t, v.frame) && !v.video->warning().empty())
        v.message = v.video->warning();
}

void stop_all(View& v)
{
    v.player.stop();
}

}  // namespace

void mediaview_register(HINSTANCE inst)
{
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) -> LRESULT {
        View* v = view_of(hwnd);
        switch (msg) {
            case WM_NCCREATE: {
                auto* nv = new View();
                ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(nv));
                return TRUE;
            }
            case WM_DESTROY:
                if (v) {
                    ::KillTimer(hwnd, kTimerId);
                    delete v;
                    ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
                }
                return 0;

            case WM_ERASEBKGND: return 1;
            case WM_PAINT:
                if (v) paint(hwnd, *v);
                return 0;

            case WM_TIMER:
                if (v && wp == kTimerId) {
                    refresh_video_frame(*v);
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                    // Nothing is playing and nothing can change: stand down
                    // rather than repainting the window thirty times a second.
                    if (!v->player.playing()) ::KillTimer(hwnd, kTimerId);
                }
                return 0;

            case WM_LBUTTONDOWN: {
                if (!v || !has_media(*v)) return 0;
                ::SetFocus(hwnd);
                const POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                if (in_rect(v->playBtn, p)) {
                    mediaview_toggle(hwnd);
                } else if (in_rect(v->stopBtn, p)) {
                    mediaview_stop(hwnd);
                } else if (in_rect(v->loopBtn, p)) {
                    v->player.set_loop(!v->player.loop());
                } else if (near_rect(v->volBar, p, 6)) {
                    v->dragging = Hit::Volume;
                    ::SetCapture(hwnd);
                    v->player.set_volume(float(fraction_at(v->volBar, p)));
                } else if (near_rect(v->seekBar, p, 6)) {
                    v->dragging = Hit::Seek;
                    ::SetCapture(hwnd);
                    v->player.seek_fraction(fraction_at(v->seekBar, p));
                    refresh_video_frame(*v);
                }
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }

            case WM_MOUSEMOVE: {
                if (!v || v->dragging == Hit::None) return 0;
                const POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
                if (v->dragging == Hit::Volume) {
                    v->player.set_volume(float(fraction_at(v->volBar, p)));
                } else if (v->dragging == Hit::Seek) {
                    v->player.seek_fraction(fraction_at(v->seekBar, p));
                    refresh_video_frame(*v);
                }
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }

            case WM_LBUTTONUP:
                if (v && v->dragging != Hit::None) {
                    v->dragging = Hit::None;
                    ::ReleaseCapture();
                }
                return 0;

            case WM_KEYDOWN: {
                if (!v || !has_media(*v)) return 0;
                const double dur = duration_seconds(*v);
                switch (wp) {
                    case VK_SPACE: mediaview_toggle(hwnd); break;
                    case VK_HOME:  v->player.seek_fraction(0.0); break;
                    case VK_END:   v->player.seek_fraction(0.999); break;
                    case VK_LEFT:
                    case VK_RIGHT: {
                        const double step = (wp == VK_LEFT ? -5.0 : 5.0);
                        if (dur > 0)
                            v->player.seek_fraction((position_seconds(*v) + step) / dur);
                        refresh_video_frame(*v);
                        break;
                    }
                    case VK_UP:
                        v->player.set_volume(std::min(1.0f, v->player.volume() + 0.05f));
                        break;
                    case VK_DOWN:
                        v->player.set_volume(std::max(0.0f, v->player.volume() - 0.05f));
                        break;
                    default: return 0;
                }
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }

            // Without this the pane never receives arrow or space keys.
            case WM_GETDLGCODE: return DLGC_WANTARROWS | DLGC_WANTCHARS;

            case WM_SIZE:
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
        }
        return ::DefWindowProcW(hwnd, msg, wp, lp);
    };
    wc.hInstance = inst;
    wc.hCursor = ::LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = kMediaViewClass;
    ::RegisterClassExW(&wc);
}

HWND mediaview_create(HWND parent, HINSTANCE inst, int id)
{
    return ::CreateWindowExW(WS_EX_CLIENTEDGE, kMediaViewClass, L"", WS_CHILD | WS_TABSTOP,
                             0, 0, 10, 10, parent, reinterpret_cast<HMENU>(INT_PTR(id)),
                             inst, nullptr);
}

void mediaview_set_audio(HWND hwnd, AudioClip clip, std::string caption)
{
    View* v = view_of(hwnd);
    if (!v) return;
    stop_all(*v);
    v->video.reset();
    v->frame = VideoFrame{};
    v->caption = std::move(caption);
    v->message.clear();
    v->isError = false;
    v->player.load(std::move(clip));
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

void mediaview_set_video(HWND hwnd, std::unique_ptr<VideoStream> video, std::string caption)
{
    View* v = view_of(hwnd);
    if (!v) return;
    stop_all(*v);
    v->caption = std::move(caption);
    v->message.clear();
    v->isError = false;
    v->frame = VideoFrame{};
    v->video = std::move(video);
    if (v->video) {
        v->player.load(v->video->audio());
        v->message = v->video->warning();
        v->isError = !v->message.empty();
        refresh_video_frame(*v);
    }
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

void mediaview_set_error(HWND hwnd, std::string caption, std::string message)
{
    View* v = view_of(hwnd);
    if (!v) return;
    stop_all(*v);
    v->player.unload();
    v->video.reset();
    v->frame = VideoFrame{};
    v->caption = std::move(caption);
    v->message = std::move(message);
    v->isError = true;
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

void mediaview_clear(HWND hwnd)
{
    View* v = view_of(hwnd);
    if (!v) return;
    stop_all(*v);
    v->player.unload();
    v->video.reset();
    v->frame = VideoFrame{};
    v->caption.clear();
    v->message.clear();
    v->isError = false;
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

void mediaview_play(HWND hwnd)
{
    View* v = view_of(hwnd);
    if (!v || !has_media(*v)) return;
    v->player.play();
    ::SetTimer(hwnd, kTimerId, kTimerMs, nullptr);
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

void mediaview_pause(HWND hwnd)
{
    View* v = view_of(hwnd);
    if (!v) return;
    v->player.pause();
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

void mediaview_toggle(HWND hwnd)
{
    View* v = view_of(hwnd);
    if (!v || !has_media(*v)) return;
    if (v->player.playing()) mediaview_pause(hwnd); else mediaview_play(hwnd);
}

void mediaview_stop(HWND hwnd)
{
    View* v = view_of(hwnd);
    if (!v) return;
    v->player.stop();
    refresh_video_frame(*v);
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

std::string mediaview_status(HWND hwnd)
{
    View* v = view_of(hwnd);
    if (!v || !has_media(*v)) return {};

    if (v->video) {
        return std::format("{}x{}  {:.2f} fps  {}  {}", v->video->width(), v->video->height(),
                           v->video->fps(), clock_text(v->video->duration()),
                           v->player.has_clip() ? v->player.clip().codec : "no soundtrack");
    }
    const AudioClip& c = v->player.clip();
    return std::format("{}  {} Hz  {}  {}", c.codec, c.sampleRate,
                       c.channels == 1 ? "mono" : (c.channels == 2 ? "stereo"
                                                                   : std::format("{} ch", c.channels)),
                       clock_text(c.seconds()));
}

}  // namespace gdarc
