#include "hexview.hpp"

#include <windowsx.h>

#include <algorithm>
#include <cstdio>

namespace gdarc {
namespace {

constexpr int kBytesPerRow = 16;
constexpr int kPadding = 6;

struct HexState {
    std::span<const std::uint8_t> data;
    std::uint64_t base{0};
    int topRow{0};
    int rowHeight{16};
    int charWidth{8};
    HFONT font{nullptr};

    std::size_t hlOffset{0};
    std::size_t hlLen{0};

    [[nodiscard]] int totalRows() const noexcept {
        return static_cast<int>((data.size() + kBytesPerRow - 1) / kBytesPerRow);
    }
    [[nodiscard]] int visibleRows(int clientHeight) const noexcept {
        return std::max(1, (clientHeight - kPadding * 2) / rowHeight);
    }
};

HexState* state_of(HWND h)
{
    return reinterpret_cast<HexState*>(::GetWindowLongPtrW(h, GWLP_USERDATA));
}

void update_scroll(HWND hwnd, HexState& st)
{
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    const int vis = st.visibleRows(rc.bottom - rc.top);

    SCROLLINFO si{};
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = std::max(0, st.totalRows() - 1);
    si.nPage = static_cast<UINT>(vis);
    si.nPos = st.topRow;
    ::SetScrollInfo(hwnd, SB_VERT, &si, TRUE);
}

void clamp_top(HWND hwnd, HexState& st)
{
    RECT rc{};
    ::GetClientRect(hwnd, &rc);
    const int vis = st.visibleRows(rc.bottom - rc.top);
    st.topRow = std::clamp(st.topRow, 0, std::max(0, st.totalRows() - vis));
}

void paint(HWND hwnd, HexState& st)
{
    PAINTSTRUCT ps{};
    HDC dc = ::BeginPaint(hwnd, &ps);

    RECT rc{};
    ::GetClientRect(hwnd, &rc);

    // Double buffer: the ASCII column repaints on every scroll tick and
    // flickers badly when drawn straight to the window DC.
    HDC mem = ::CreateCompatibleDC(dc);
    HBITMAP bmp = ::CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    HGDIOBJ oldBmp = ::SelectObject(mem, bmp);

    const COLORREF bg = RGB(24, 24, 28);
    const COLORREF fgOffset = RGB(120, 140, 170);
    const COLORREF fgHex = RGB(220, 220, 225);
    const COLORREF fgAscii = RGB(160, 200, 160);
    const COLORREF fgDim = RGB(90, 90, 100);
    const COLORREF hlBg = RGB(60, 70, 110);

    HBRUSH back = ::CreateSolidBrush(bg);
    ::FillRect(mem, &rc, back);
    ::DeleteObject(back);

    HGDIOBJ oldFont = ::SelectObject(mem, st.font);
    ::SetBkMode(mem, TRANSPARENT);

    const int vis = st.visibleRows(rc.bottom - rc.top);
    const int offsetCols = 10;                       // "00000000  "
    const int hexStart = kPadding + offsetCols * st.charWidth;
    const int asciiStart = hexStart + (kBytesPerRow * 3 + 2) * st.charWidth;

    char line[16];

    for (int row = 0; row < vis; ++row) {
        const int abs = st.topRow + row;
        if (abs >= st.totalRows()) break;

        const std::size_t rowOff = static_cast<std::size_t>(abs) * kBytesPerRow;
        const int y = kPadding + row * st.rowHeight;

        // offset column
        std::snprintf(line, sizeof(line), "%08llX",
                      static_cast<unsigned long long>(st.base + rowOff));
        ::SetTextColor(mem, fgOffset);
        ::TextOutA(mem, kPadding, y, line, 8);

        const std::size_t avail =
            std::min<std::size_t>(kBytesPerRow, st.data.size() - rowOff);

        for (std::size_t i = 0; i < kBytesPerRow; ++i) {
            const int gap = (i >= 8) ? st.charWidth / 2 : 0;   // split the row in half
            const int x = hexStart + static_cast<int>(i) * 3 * st.charWidth + gap;

            if (i >= avail) {
                ::SetTextColor(mem, fgDim);
                ::TextOutA(mem, x, y, "  ", 2);
                continue;
            }

            const std::size_t abs_off = rowOff + i;
            const bool hot = st.hlLen && abs_off >= st.hlOffset &&
                             abs_off < st.hlOffset + st.hlLen;
            if (hot) {
                RECT hr{x - 1, y, x + st.charWidth * 2 + 1, y + st.rowHeight};
                HBRUSH hb = ::CreateSolidBrush(hlBg);
                ::FillRect(mem, &hr, hb);
                ::DeleteObject(hb);
            }

            const std::uint8_t b = st.data[abs_off];
            std::snprintf(line, sizeof(line), "%02X", b);
            // Zero bytes are dimmed to make structure pop, but not inside a
            // highlight -- dim-on-highlight is unreadable.
            ::SetTextColor(mem, (b || hot) ? fgHex : fgDim);
            ::TextOutA(mem, x, y, line, 2);
        }

        // ascii column
        char ascii[kBytesPerRow + 1]{};
        for (std::size_t i = 0; i < avail; ++i) {
            const std::uint8_t b = st.data[rowOff + i];
            ascii[i] = (b >= 0x20 && b < 0x7F) ? static_cast<char>(b) : '.';
        }
        ::SetTextColor(mem, fgAscii);
        ::TextOutA(mem, asciiStart, y, ascii, static_cast<int>(avail));
    }

    if (st.data.empty()) {
        ::SetTextColor(mem, fgDim);
        ::TextOutW(mem, kPadding, kPadding, L"(no data)", 9);
    }

    ::SelectObject(mem, oldFont);
    ::BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    ::SelectObject(mem, oldBmp);
    ::DeleteObject(bmp);
    ::DeleteDC(mem);
    ::EndPaint(hwnd, &ps);
}

LRESULT CALLBACK hex_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    HexState* st = state_of(hwnd);

    switch (msg) {
        case WM_NCCREATE: {
            auto* fresh = new HexState{};
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(fresh));
            return TRUE;
        }
        case WM_CREATE: {
            st->font = ::CreateFontW(-14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                     DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                                     CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN, L"Consolas");
            HDC dc = ::GetDC(hwnd);
            HGDIOBJ old = ::SelectObject(dc, st->font);
            TEXTMETRICW tm{};
            ::GetTextMetricsW(dc, &tm);
            st->rowHeight = tm.tmHeight + 2;
            st->charWidth = tm.tmAveCharWidth;
            ::SelectObject(dc, old);
            ::ReleaseDC(hwnd, dc);
            return 0;
        }
        case WM_DESTROY:
            if (st) {
                if (st->font) ::DeleteObject(st->font);
                delete st;
                ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            }
            return 0;

        case WM_ERASEBKGND:
            return 1;                     // paint() fills the whole client area

        case WM_PAINT:
            paint(hwnd, *st);
            return 0;

        case WM_SIZE:
            clamp_top(hwnd, *st);
            update_scroll(hwnd, *st);
            return 0;

        case WM_VSCROLL: {
            RECT rc{};
            ::GetClientRect(hwnd, &rc);
            const int vis = st->visibleRows(rc.bottom - rc.top);
            switch (LOWORD(wp)) {
                case SB_LINEUP:   st->topRow -= 1; break;
                case SB_LINEDOWN: st->topRow += 1; break;
                case SB_PAGEUP:   st->topRow -= vis; break;
                case SB_PAGEDOWN: st->topRow += vis; break;
                case SB_THUMBTRACK:
                case SB_THUMBPOSITION: {
                    SCROLLINFO si{};
                    si.cbSize = sizeof(si);
                    si.fMask = SIF_TRACKPOS;
                    ::GetScrollInfo(hwnd, SB_VERT, &si);
                    st->topRow = si.nTrackPos;
                    break;
                }
                default: return 0;
            }
            clamp_top(hwnd, *st);
            update_scroll(hwnd, *st);
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_MOUSEWHEEL: {
            const int delta = GET_WHEEL_DELTA_WPARAM(wp);
            st->topRow -= (delta / WHEEL_DELTA) * 3;
            clamp_top(hwnd, *st);
            update_scroll(hwnd, *st);
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_KEYDOWN: {
            RECT rc{};
            ::GetClientRect(hwnd, &rc);
            const int vis = st->visibleRows(rc.bottom - rc.top);
            switch (wp) {
                case VK_UP:    st->topRow -= 1; break;
                case VK_DOWN:  st->topRow += 1; break;
                case VK_PRIOR: st->topRow -= vis; break;
                case VK_NEXT:  st->topRow += vis; break;
                case VK_HOME:  st->topRow = 0; break;
                case VK_END:   st->topRow = st->totalRows(); break;
                default: return 0;
            }
            clamp_top(hwnd, *st);
            update_scroll(hwnd, *st);
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }

        case WM_GETDLGCODE:
            return DLGC_WANTARROWS;

        case WM_LBUTTONDOWN:
            ::SetFocus(hwnd);
            return 0;

        default:
            break;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

}  // namespace

void hexview_register(HINSTANCE inst)
{
    static bool done = false;
    if (done) return;
    done = true;

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = hex_proc;
    wc.hInstance = inst;
    wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kHexViewClass;
    ::RegisterClassExW(&wc);
}

HWND hexview_create(HWND parent, HINSTANCE inst, int id)
{
    return ::CreateWindowExW(WS_EX_CLIENTEDGE, kHexViewClass, nullptr,
                             WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP,
                             0, 0, 100, 100, parent,
                             reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), inst, nullptr);
}

void hexview_set_data(HWND hwnd, std::span<const std::uint8_t> data, std::uint64_t base)
{
    HexState* st = state_of(hwnd);
    if (!st) return;
    st->data = data;
    st->base = base;
    st->topRow = 0;
    st->hlLen = 0;
    update_scroll(hwnd, *st);
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

void hexview_set_highlight(HWND hwnd, std::size_t offset, std::size_t len)
{
    HexState* st = state_of(hwnd);
    if (!st) return;
    st->hlOffset = offset;
    st->hlLen = len;
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

void hexview_goto(HWND hwnd, std::size_t offset)
{
    HexState* st = state_of(hwnd);
    if (!st) return;
    st->topRow = static_cast<int>(offset / kBytesPerRow);
    clamp_top(hwnd, *st);
    update_scroll(hwnd, *st);
    ::InvalidateRect(hwnd, nullptr, FALSE);
}

}  // namespace gdarc
