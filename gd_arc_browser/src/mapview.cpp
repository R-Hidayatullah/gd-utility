#include "mapview.hpp"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <vector>

namespace gdarc {
namespace {

constexpr int kCaptionH = 22;
constexpr int kFooterH = 20;
constexpr int kLegendW = 150;

// A placement flattened for drawing: the viewer only ever needs the ground
// plane position, the colour and enough to name it again on hover.
struct Dot {
    float x{}, z{}, y{};
    std::uint32_t group{};
    std::uint32_t nameIndex{};
    std::uint8_t kind{};
};

enum class Mode { Placements, Minimap };

struct MapState {
    MapFile map;
    std::string caption;
    std::string status;
    HFONT font{nullptr};
    HFONT bold{nullptr};

    std::vector<Dot> dots;               // for the current group selection
    std::size_t group{0};                // index into map.groups
    bool allGroups{false};
    std::size_t image{0};
    Mode mode{Mode::Placements};
    bool visible[std::size_t(PlacementKind::Count)]{};
    std::size_t kindCount[std::size_t(PlacementKind::Count)]{};

    // view: world units per pixel is 1/scale, centred on (cx, cz)
    double scale{4.0};
    double cx{0}, cz{0};
    bool fitPending{true};

    bool dragging{false};
    POINT dragOrigin{};
    double dragCx{}, dragCz{};

    int hover{-1};
    POINT mouse{-1, -1};

    // back buffer
    HBITMAP dib{nullptr};
    std::uint32_t* bits{nullptr};
    int dibW{0}, dibH{0};
};

MapState* state_of(HWND h)
{
    return reinterpret_cast<MapState*>(::GetWindowLongPtrW(h, GWLP_USERDATA));
}

void release_dib(MapState& st)
{
    if (st.dib) { ::DeleteObject(st.dib); st.dib = nullptr; }
    st.bits = nullptr;
    st.dibW = st.dibH = 0;
}

bool ensure_dib(HWND hwnd, MapState& st, int w, int h)
{
    if (w <= 0 || h <= 0) return false;
    if (st.dib && st.dibW == w && st.dibH == h) return true;
    release_dib(st);

    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;                 // top-down
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    HDC dc = ::GetDC(hwnd);
    void* bits = nullptr;
    st.dib = ::CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ::ReleaseDC(hwnd, dc);
    if (!st.dib || !bits) { release_dib(st); return false; }

    st.bits = static_cast<std::uint32_t*>(bits);
    st.dibW = w;
    st.dibH = h;
    return true;
}

// Rebuilds the flat dot list for whatever group selection is current.
void rebuild_dots(MapState& st)
{
    st.dots.clear();
    for (auto& c : st.kindCount) c = 0;

    if (st.map.groups.empty()) return;
    const std::size_t first = st.allGroups ? 0 : std::min(st.group, st.map.groups.size() - 1);
    const std::size_t last = st.allGroups ? st.map.groups.size() : first + 1;

    std::size_t total = 0;
    for (std::size_t g = first; g < last; ++g) total += st.map.groups[g].instances.size();
    st.dots.reserve(total);

    for (std::size_t g = first; g < last; ++g) {
        const MapGroup& grp = st.map.groups[g];
        for (const MapInstance& in : grp.instances) {
            const std::string& name = grp.names[std::min<std::size_t>(in.nameIndex,
                                                                      grp.names.size() - 1)];
            Dot d;
            d.x = in.pos[0];
            d.y = in.pos[1];
            d.z = in.pos[2];
            d.group = static_cast<std::uint32_t>(g);
            d.nameIndex = in.nameIndex;
            d.kind = static_cast<std::uint8_t>(classify_placement(name));
            st.kindCount[d.kind]++;
            st.dots.push_back(d);
        }
    }
}

void fit(HWND hwnd, MapState& st)
{
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    const int w = rc.right - kLegendW;
    const int h = rc.bottom - kCaptionH - kFooterH;
    if (w <= 8 || h <= 8) return;

    if (st.mode == Mode::Minimap) {
        if (st.map.images.empty()) return;
        const MapImage& img = st.map.images[std::min(st.image, st.map.images.size() - 1)];
        st.scale = std::min(double(w) / img.width, double(h) / img.height);
        st.cx = img.width * 0.5;
        st.cz = img.height * 0.5;
        return;
    }

    if (st.dots.empty()) return;
    float lo[2]{st.dots[0].x, st.dots[0].z}, hi[2]{st.dots[0].x, st.dots[0].z};
    for (const Dot& d : st.dots) {
        lo[0] = std::min(lo[0], d.x); hi[0] = std::max(hi[0], d.x);
        lo[1] = std::min(lo[1], d.z); hi[1] = std::max(hi[1], d.z);
    }
    const double dx = std::max(1.0, double(hi[0] - lo[0]));
    const double dz = std::max(1.0, double(hi[1] - lo[1]));
    st.scale = std::min(w / dx, h / dz) * 0.92;
    st.cx = (lo[0] + hi[0]) * 0.5;
    st.cz = (lo[1] + hi[1]) * 0.5;
}

struct Plot {
    int x0{}, y0{}, w{}, h{};        // the plot rectangle inside the window
    double scale{1};
    double cx{}, cz{};

    [[nodiscard]] int sx(double x) const { return x0 + w / 2 + int((x - cx) * scale); }
    [[nodiscard]] int sy(double z) const { return y0 + h / 2 + int((z - cz) * scale); }
    [[nodiscard]] double wx(int px) const { return cx + (px - x0 - w / 2) / scale; }
    [[nodiscard]] double wz(int py) const { return cz + (py - y0 - h / 2) / scale; }
};

Plot plot_of(const MapState& st, const RECT& rc)
{
    Plot p;
    p.x0 = 0;
    p.y0 = kCaptionH;
    p.w = std::max(1L, rc.right - kLegendW);
    p.h = std::max(1L, rc.bottom - kCaptionH - kFooterH);
    p.scale = st.scale;
    p.cx = st.cx;
    p.cz = st.cz;
    return p;
}

void fill_rect(MapState& st, int x, int y, int w, int h, std::uint32_t c)
{
    const int x1 = std::clamp(x, 0, st.dibW), x2 = std::clamp(x + w, 0, st.dibW);
    const int y1 = std::clamp(y, 0, st.dibH), y2 = std::clamp(y + h, 0, st.dibH);
    for (int j = y1; j < y2; ++j) {
        std::uint32_t* row = st.bits + std::size_t(j) * st.dibW;
        for (int i = x1; i < x2; ++i) row[i] = c;
    }
}

void draw_grid(MapState& st, const Plot& p)
{
    // One line every power-of-ten-ish world step that lands 40..200 px apart.
    double step = 1.0;
    while (step * p.scale < 40) step *= 2;
    while (step * p.scale > 200) step /= 2;

    const double left = p.wx(p.x0), right = p.wx(p.x0 + p.w);
    const double top = p.wz(p.y0), bottom = p.wz(p.y0 + p.h);

    for (double x = std::floor(left / step) * step; x <= right; x += step) {
        const int sx = p.sx(x);
        if (sx >= p.x0 && sx < p.x0 + p.w)
            fill_rect(st, sx, p.y0, 1, p.h, std::fabs(x) < step * 0.25 ? 0x3A4250u : 0x262A31u);
    }
    for (double z = std::floor(top / step) * step; z <= bottom; z += step) {
        const int sy = p.sy(z);
        if (sy >= p.y0 && sy < p.y0 + p.h)
            fill_rect(st, p.x0, sy, p.w, 1, std::fabs(z) < step * 0.25 ? 0x3A4250u : 0x262A31u);
    }
}

void draw_dots(MapState& st, const Plot& p)
{
    // Dot size grows with zoom so a sparse group stays readable and a dense one
    // does not turn into a solid block.
    const int r = st.scale > 12 ? 3 : (st.scale > 5 ? 2 : 1);
    for (const Dot& d : st.dots) {
        if (!st.visible[d.kind]) continue;
        const int x = p.sx(d.x), y = p.sy(d.z);
        if (x < p.x0 - r || y < p.y0 - r || x >= p.x0 + p.w + r || y >= p.y0 + p.h + r) continue;
        fill_rect(st, x - r / 2, y - r / 2, r + 1, r + 1,
                  placement_kind_colour(PlacementKind(d.kind)));
    }

    if (st.hover >= 0 && st.hover < int(st.dots.size())) {
        const Dot& d = st.dots[std::size_t(st.hover)];
        const int x = p.sx(d.x), y = p.sy(d.z);
        fill_rect(st, x - 5, y - 5, 11, 1, 0xFFFFFFu);
        fill_rect(st, x - 5, y + 5, 11, 1, 0xFFFFFFu);
        fill_rect(st, x - 5, y - 5, 1, 11, 0xFFFFFFu);
        fill_rect(st, x + 5, y - 5, 1, 11, 0xFFFFFFu);
    }
}

void draw_image(MapState& st, const Plot& p)
{
    if (st.map.images.empty()) return;
    const MapImage& img = st.map.images[std::min(st.image, st.map.images.size() - 1)];

    for (int j = 0; j < p.h; ++j) {
        const int py = p.y0 + j;
        if (py < 0 || py >= st.dibH) continue;
        const double wz = p.wz(py);
        const int sy = int(wz);
        if (sy < 0 || sy >= img.height) continue;
        std::uint32_t* row = st.bits + std::size_t(py) * st.dibW;
        for (int i = 0; i < p.w; ++i) {
            const int px = p.x0 + i;
            if (px < 0 || px >= st.dibW) continue;
            const int sx = int(p.wx(px));
            if (sx < 0 || sx >= img.width) continue;
            const std::uint32_t c = img.pixels[std::size_t(sy) * img.width + sx];
            // Minimaps store alpha 0 for "nothing here"; show that as the
            // background rather than as black, so the region shape reads.
            if ((c >> 24) == 0) continue;
            row[px] = c & 0x00FFFFFFu;
        }
    }
}

std::string hover_text(const MapState& st)
{
    if (st.mode == Mode::Minimap) {
        if (st.map.images.empty()) return "no minimap in this file";
        const MapImage& img = st.map.images[std::min(st.image, st.map.images.size() - 1)];
        return std::format("minimap {}/{}   {}x{}   @0x{:X}", st.image + 1,
                           st.map.images.size(), img.width, img.height, img.offset);
    }
    if (st.hover >= 0 && st.hover < int(st.dots.size())) {
        const Dot& d = st.dots[std::size_t(st.hover)];
        const MapGroup& g = st.map.groups[d.group];
        return std::format("{}   ({:.1f}, {:.1f}, {:.1f})   group {}",
                           g.names[std::min<std::size_t>(d.nameIndex, g.names.size() - 1)],
                           d.x, d.y, d.z, d.group);
    }
    if (st.map.groups.empty()) return "no placement groups were recognised in this file";
    return "drag to pan, wheel to zoom, [ ] for the next group, A for all, Tab for the minimap";
}

void paint(HWND hwnd, MapState& st)
{
    PAINTSTRUCT ps{};
    HDC dc = ::BeginPaint(hwnd, &ps);
    RECT rc{};
    ::GetClientRect(hwnd, &rc);

    if (!ensure_dib(hwnd, st, rc.right, rc.bottom)) { ::EndPaint(hwnd, &ps); return; }
    if (st.fitPending) { st.fitPending = false; fit(hwnd, st); }

    fill_rect(st, 0, 0, st.dibW, st.dibH, 0x1B1E23u);
    const Plot p = plot_of(st, rc);

    if (st.mode == Mode::Minimap) {
        draw_image(st, p);
    } else {
        draw_grid(st, p);
        draw_dots(st, p);
    }

    // legend column background
    fill_rect(st, rc.right - kLegendW, kCaptionH, kLegendW, p.h, 0x22262Cu);
    fill_rect(st, rc.right - kLegendW, kCaptionH, 1, p.h, 0x363B44u);

    // Text goes on afterwards through GDI, drawing into the same DIB.
    HDC mem = ::CreateCompatibleDC(dc);
    HGDIOBJ oldBmp = ::SelectObject(mem, st.dib);
    ::SetBkMode(mem, TRANSPARENT);
    HGDIOBJ oldFont = ::SelectObject(mem, st.font);

    auto text = [&](int x, int y, int w, COLORREF colour, const std::string& s) {
        ::SetTextColor(mem, colour);
        RECT r{x, y, x + w, y + 18};
        const std::wstring ws(s.begin(), s.end());
        ::DrawTextW(mem, ws.c_str(), int(ws.size()), &r,
                    DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS | DT_VCENTER);
    };

    ::SelectObject(mem, st.bold);
    text(6, 2, rc.right - 12, RGB(180, 195, 215), st.caption);
    ::SelectObject(mem, st.font);

    // legend
    int ly = kCaptionH + 6;
    const int lx = rc.right - kLegendW + 8;
    text(lx, ly, kLegendW - 12, RGB(150, 160, 175),
         st.mode == Mode::Minimap ? "minimaps" : "placements");
    ly += 20;

    if (st.mode == Mode::Minimap) {
        for (std::size_t i = 0; i < st.map.images.size() && i < 16; ++i) {
            const bool cur = i == st.image;
            text(lx, ly, kLegendW - 12, cur ? RGB(235, 240, 250) : RGB(140, 150, 165),
                 std::format("{}{}x{}", cur ? "> " : "  ", st.map.images[i].width,
                             st.map.images[i].height));
            ly += 17;
        }
    } else {
        for (int k = 0; k < int(PlacementKind::Count); ++k) {
            const std::uint32_t c = placement_kind_colour(PlacementKind(k));
            const bool on = st.visible[k];
            fill_rect(st, lx, ly + 5, 9, 9,
                      on ? c : ((c >> 2) & 0x3F3F3Fu));
            text(lx + 15, ly, kLegendW - 26,
                 on ? RGB(225, 232, 242) : RGB(110, 118, 130),
                 std::format("{} {} {}", k + 1, placement_kind_name(PlacementKind(k)),
                             st.kindCount[k]));
            ly += 17;
        }
        ly += 6;
        if (!st.map.groups.empty()) {
            text(lx, ly, kLegendW - 12, RGB(150, 160, 175),
                 st.allGroups ? std::format("all {} groups", st.map.groups.size())
                              : std::format("group {}/{}", st.group + 1, st.map.groups.size()));
            ly += 17;
            text(lx, ly, kLegendW - 12, RGB(120, 130, 145),
                 std::format("{} placed", st.dots.size()));
        }
    }

    // footer
    fill_rect(st, 0, rc.bottom - kFooterH, rc.right, kFooterH, 0x22262Cu);
    text(6, rc.bottom - kFooterH + 1, rc.right - 12, RGB(190, 200, 215), hover_text(st));

    ::SelectObject(mem, oldFont);
    ::SelectObject(mem, oldBmp);
    ::BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    ::DeleteDC(mem);
    ::EndPaint(hwnd, &ps);
}

void update_hover(HWND hwnd, MapState& st)
{
    if (st.mode != Mode::Placements) { st.hover = -1; return; }
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    const Plot p = plot_of(st, rc);

    int best = -1;
    double bestD = 12 * 12;
    for (std::size_t i = 0; i < st.dots.size(); ++i) {
        const Dot& d = st.dots[i];
        if (!st.visible[d.kind]) continue;
        const double dx = p.sx(d.x) - st.mouse.x;
        const double dy = p.sy(d.z) - st.mouse.y;
        const double dist = dx * dx + dy * dy;
        if (dist < bestD) { bestD = dist; best = int(i); }
    }
    if (best != st.hover) {
        st.hover = best;
        ::InvalidateRect(hwnd, nullptr, FALSE);
    }
}

void zoom_at(HWND hwnd, MapState& st, POINT at, double factor)
{
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    const Plot before = plot_of(st, rc);
    const double wx = before.wx(at.x), wz = before.wz(at.y);

    st.scale = std::clamp(st.scale * factor, 0.02, 4000.0);

    const Plot after = plot_of(st, rc);
    st.cx += wx - after.wx(at.x);
    st.cz += wz - after.wz(at.y);
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

void set_group(HWND hwnd, MapState& st, std::size_t g)
{
    if (st.map.groups.empty()) return;
    st.group = g % st.map.groups.size();
    st.allGroups = false;
    rebuild_dots(st);
    st.hover = -1;
    st.fitPending = true;
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

LRESULT CALLBACK map_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    MapState* st = state_of(hwnd);

    switch (msg) {
        case WM_CREATE: {
            auto* s = new MapState();
            s->font = ::CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                                    CLEARTYPE_QUALITY, VARIABLE_PITCH | FF_SWISS, L"Segoe UI");
            s->bold = ::CreateFontW(-12, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                    DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                                    CLEARTYPE_QUALITY, VARIABLE_PITCH | FF_SWISS, L"Segoe UI");
            for (auto& v : s->visible) v = true;
            s->caption = "no map loaded";
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
            return 0;
        }

        case WM_DESTROY:
            if (st) {
                release_dib(*st);
                if (st->font) ::DeleteObject(st->font);
                if (st->bold) ::DeleteObject(st->bold);
                delete st;
                ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            }
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
            if (st) paint(hwnd, *st);
            return 0;

        case WM_SIZE:
            if (st) ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;

        case WM_LBUTTONDOWN:
            if (!st) return 0;
            ::SetFocus(hwnd);
            st->dragging = true;
            st->dragOrigin = POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            st->dragCx = st->cx;
            st->dragCz = st->cz;
            ::SetCapture(hwnd);
            return 0;

        case WM_MOUSEMOVE:
            if (!st) return 0;
            st->mouse = POINT{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (st->dragging) {
                st->cx = st->dragCx - (st->mouse.x - st->dragOrigin.x) / st->scale;
                st->cz = st->dragCz - (st->mouse.y - st->dragOrigin.y) / st->scale;
                ::InvalidateRect(hwnd, nullptr, FALSE);
            } else {
                update_hover(hwnd, *st);
            }
            return 0;

        case WM_LBUTTONUP:
            if (st && st->dragging) { st->dragging = false; ::ReleaseCapture(); }
            return 0;

        case WM_MOUSEWHEEL: {
            if (!st) return 0;
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ::ScreenToClient(hwnd, &pt);
            zoom_at(hwnd, *st, pt, GET_WHEEL_DELTA_WPARAM(wp) > 0 ? 1.2 : 1.0 / 1.2);
            return 0;
        }

        case WM_KEYDOWN: {
            if (!st) return 0;
            switch (wp) {
                case VK_TAB:
                    st->mode = st->mode == Mode::Placements ? Mode::Minimap : Mode::Placements;
                    st->fitPending = true;
                    st->hover = -1;
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                case 'F':
                    st->fitPending = true;
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                case 'A':
                    if (!st->map.groups.empty()) {
                        st->allGroups = !st->allGroups;
                        rebuild_dots(*st);
                        st->hover = -1;
                        st->fitPending = true;
                        ::InvalidateRect(hwnd, nullptr, FALSE);
                    }
                    return 0;
                case VK_OEM_4:                     // '['
                case VK_PRIOR:
                    if (st->mode == Mode::Minimap) {
                        if (!st->map.images.empty()) {
                            st->image = (st->image + st->map.images.size() - 1) %
                                        st->map.images.size();
                            st->fitPending = true;
                            ::InvalidateRect(hwnd, nullptr, FALSE);
                        }
                    } else if (!st->map.groups.empty()) {
                        set_group(hwnd, *st, st->group + st->map.groups.size() - 1);
                    }
                    return 0;
                case VK_OEM_6:                     // ']'
                case VK_NEXT:
                    if (st->mode == Mode::Minimap) {
                        if (!st->map.images.empty()) {
                            st->image = (st->image + 1) % st->map.images.size();
                            st->fitPending = true;
                            ::InvalidateRect(hwnd, nullptr, FALSE);
                        }
                    } else if (!st->map.groups.empty()) {
                        set_group(hwnd, *st, st->group + 1);
                    }
                    return 0;
                default:
                    if (wp >= '1' && wp < '1' + int(PlacementKind::Count)) {
                        st->visible[wp - '1'] = !st->visible[wp - '1'];
                        st->hover = -1;
                        ::InvalidateRect(hwnd, nullptr, FALSE);
                        return 0;
                    }
                    break;
            }
            return 0;
        }

        case WM_GETDLGCODE:
            return DLGC_WANTARROWS | DLGC_WANTCHARS | DLGC_WANTALLKEYS;

        default:
            break;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

void mapview_register(HINSTANCE inst)
{
    static bool done = false;
    if (done) return;
    done = true;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = map_proc;
    wc.hInstance = inst;
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kMapViewClass;
    ::RegisterClassExW(&wc);
}

HWND mapview_create(HWND parent, HINSTANCE inst, int id)
{
    return ::CreateWindowExW(WS_EX_CLIENTEDGE, kMapViewClass, nullptr,
                             WS_CHILD | WS_TABSTOP, 0, 0, 10, 10, parent,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
}

void mapview_set(HWND hwnd, MapFile map, std::string caption)
{
    MapState* st = state_of(hwnd);
    if (!st) return;
    st->map = std::move(map);
    st->caption = std::move(caption);
    st->group = 0;
    st->image = 0;
    st->allGroups = false;
    st->hover = -1;
    st->mode = st->map.groups.empty() && !st->map.images.empty() ? Mode::Minimap
                                                                 : Mode::Placements;
    rebuild_dots(*st);
    st->fitPending = true;

    st->status = std::format("{} groups  |  {} placements  |  {} minimaps",
                             st->map.groups.size(), st->map.instanceCount,
                             st->map.images.size());
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

void mapview_clear(HWND hwnd)
{
    MapState* st = state_of(hwnd);
    if (!st) return;
    st->map = MapFile{};
    st->dots.clear();
    st->caption = "no map loaded";
    st->status.clear();
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

std::string mapview_status(HWND hwnd)
{
    MapState* st = state_of(hwnd);
    return st ? st->status : std::string{};
}

}  // namespace gdarc
