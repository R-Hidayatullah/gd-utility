#include "panel.hpp"

#include <algorithm>
#include <cstdint>
#include <format>

namespace gdarc::ui {

// ---------------------------------------------------------------------------
// fonts
// ---------------------------------------------------------------------------

void Fonts::create()
{
    auto make = [](int height, int weight, const wchar_t* face, DWORD pitch) {
        return ::CreateFontW(height, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, pitch, face);
    };
    ui = make(-12, FW_NORMAL, L"Segoe UI", VARIABLE_PITCH | FF_SWISS);
    bold = make(-12, FW_SEMIBOLD, L"Segoe UI", VARIABLE_PITCH | FF_SWISS);
    mono = make(-11, FW_NORMAL, L"Consolas", FIXED_PITCH | FF_MODERN);
}

void Fonts::destroy()
{
    for (HFONT* f : {&ui, &bold, &mono})
        if (*f) { ::DeleteObject(*f); *f = nullptr; }
}

// ---------------------------------------------------------------------------
// helpers
// ---------------------------------------------------------------------------

std::wstring widen(std::string_view s)
{
    if (s.empty()) return {};
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring out(std::size_t(n), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n);
    return out;
}

std::string human_size(std::uint64_t n)
{
    constexpr const char* unit[]{"B", "KB", "MB", "GB"};
    double v = double(n);
    int u = 0;
    while (v >= 1024.0 && u < 3) { v /= 1024.0; ++u; }
    return u == 0 ? std::format("{} B", n) : std::format("{:.1f} {}", v, unit[u]);
}

// ---------------------------------------------------------------------------
// toolbar
// ---------------------------------------------------------------------------

void layout_buttons(HWND hwnd, HFONT font, std::vector<Button>& buttons)
{
    HDC dc = ::GetDC(hwnd);
    HGDIOBJ old = ::SelectObject(dc, font);
    int x = 6;
    for (Button& b : buttons) {
        if (b.separatorBefore) x += 8;
        SIZE sz{};
        ::GetTextExtentPoint32W(dc, b.label, int(wcslen(b.label)), &sz);
        const int w = std::max(26L, sz.cx + 14);
        b.rc = RECT{x, 4, x + w, kToolbarH - 4};
        x += w + 3;
    }
    ::SelectObject(dc, old);
    ::ReleaseDC(hwnd, dc);
}

int hit_test(const std::vector<Button>& buttons, POINT p)
{
    for (const Button& b : buttons)
        if (::PtInRect(&b.rc, p)) return b.cmd;
    return 0;
}

void paint_toolbar(HDC dc, const RECT& bar, const std::vector<Button>& buttons,
                   HFONT font, int hot, const std::function<bool(int)>& isOn,
                   std::wstring_view rightText)
{
    HBRUSH bg = ::CreateSolidBrush(kBarBg);
    ::FillRect(dc, &bar, bg);
    ::DeleteObject(bg);

    HGDIOBJ oldFont = ::SelectObject(dc, font);
    ::SetBkMode(dc, TRANSPARENT);

    int rightmost = bar.left;
    for (const Button& b : buttons) {
        const bool on = isOn && isOn(b.cmd);
        const bool isHot = (hot == b.cmd);
        HBRUSH br = ::CreateSolidBrush(on ? kBtnOn : (isHot ? kBtnHot : kBtnBg));
        ::FillRect(dc, &b.rc, br);
        ::DeleteObject(br);
        ::SetTextColor(dc, on ? RGB(255, 255, 255) : kText);
        RECT r = b.rc;
        ::DrawTextW(dc, b.label, int(wcslen(b.label)), &r,
                    DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        rightmost = std::max<int>(rightmost, b.rc.right);
    }

    if (!rightText.empty()) {
        RECT r{bar.right - 260, bar.top, bar.right - 8, bar.bottom};
        if (r.left > rightmost + 10) {
            ::SetTextColor(dc, kTextDim);
            ::DrawTextW(dc, rightText.data(), int(rightText.size()), &r,
                        DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        }
    }

    HPEN pen = ::CreatePen(PS_SOLID, 1, kRule);
    HGDIOBJ oldPen = ::SelectObject(dc, pen);
    ::MoveToEx(dc, bar.left, bar.bottom - 1, nullptr);
    ::LineTo(dc, bar.right, bar.bottom - 1);
    ::SelectObject(dc, oldPen);
    ::DeleteObject(pen);
    ::SelectObject(dc, oldFont);
}

// ---------------------------------------------------------------------------
// inspector
// ---------------------------------------------------------------------------

void paint_panel_background(HDC dc, const RECT& area)
{
    if (area.left >= area.right) return;
    HBRUSH bg = ::CreateSolidBrush(kPanelBg);
    ::FillRect(dc, &area, bg);
    ::DeleteObject(bg);

    HPEN pen = ::CreatePen(PS_SOLID, 1, kRule);
    HGDIOBJ old = ::SelectObject(dc, pen);
    ::MoveToEx(dc, area.left, area.top, nullptr);
    ::LineTo(dc, area.left, area.bottom);
    ::SelectObject(dc, old);
    ::DeleteObject(pen);
}

Inspector::Inspector(HDC dc, RECT area, const Fonts& fonts, int scrollY)
    : dc_(dc), area_(area), fonts_(fonts), scrollY_(scrollY),
      y_(area.top + 8 - scrollY), x0_(area.left + 10)
{
    ::SetBkMode(dc_, TRANSPARENT);
}

bool Inspector::visible(int h) const noexcept
{
    return y_ + h > area_.top && y_ < area_.bottom;
}

void Inspector::heading(std::wstring_view text)
{
    if (visible(16)) {
        ::SelectObject(dc_, fonts_.bold);
        ::SetTextColor(dc_, kTextKey);
        RECT r{x0_, y_, area_.right - 8, y_ + 16};
        ::DrawTextW(dc_, text.data(), int(text.size()), &r, DT_LEFT | DT_SINGLELINE);
    }
    y_ += 19;
}

void Inspector::pair(std::string_view key, std::string_view value)
{
    if (visible(15)) {
        ::SelectObject(dc_, fonts_.ui);
        ::SetTextColor(dc_, kTextDim);
        const std::wstring wk = widen(key);
        RECT rk{x0_, y_, x0_ + 104, y_ + 15};
        ::DrawTextW(dc_, wk.c_str(), int(wk.size()), &rk,
                    DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        ::SetTextColor(dc_, kText);
        const std::wstring wv = widen(value);
        RECT rv{x0_ + 106, y_, area_.right - 8, y_ + 15};
        ::DrawTextW(dc_, wv.c_str(), int(wv.size()), &rv,
                    DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    y_ += 16;
}

void Inspector::pair_warn(std::string_view key, std::string_view value)
{
    if (visible(15)) {
        ::SelectObject(dc_, fonts_.ui);
        ::SetTextColor(dc_, kTextDim);
        const std::wstring wk = widen(key);
        RECT rk{x0_, y_, x0_ + 104, y_ + 15};
        ::DrawTextW(dc_, wk.c_str(), int(wk.size()), &rk,
                    DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
        ::SetTextColor(dc_, kWarn);
        const std::wstring wv = widen(value);
        RECT rv{x0_ + 106, y_, area_.right - 8, y_ + 15};
        ::DrawTextW(dc_, wv.c_str(), int(wv.size()), &rv,
                    DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    y_ += 16;
}

void Inspector::mono(std::string_view text)
{
    if (visible(14)) {
        ::SelectObject(dc_, fonts_.mono);
        ::SetTextColor(dc_, kText);
        const std::wstring w = widen(text);
        RECT r{x0_, y_, area_.right - 8, y_ + 14};
        ::DrawTextW(dc_, w.c_str(), int(w.size()), &r,
                    DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    y_ += 14;
}

void Inspector::wrapped(std::string_view text)
{
    ::SelectObject(dc_, fonts_.ui);
    const std::wstring w = widen(text);
    RECT measure{x0_, 0, area_.right - 8, 0};
    ::DrawTextW(dc_, w.c_str(), int(w.size()), &measure,
                DT_LEFT | DT_WORDBREAK | DT_CALCRECT);
    const int h = measure.bottom - measure.top;
    if (visible(h)) {
        ::SetTextColor(dc_, kTextDim);
        RECT r{x0_, y_, area_.right - 8, y_ + h};
        ::DrawTextW(dc_, w.c_str(), int(w.size()), &r, DT_LEFT | DT_WORDBREAK);
    }
    y_ += h + 2;
}

void Inspector::rule()
{
    if (visible(4)) {
        HPEN pen = ::CreatePen(PS_SOLID, 1, kRule);
        HGDIOBJ old = ::SelectObject(dc_, pen);
        ::MoveToEx(dc_, x0_, y_ + 3, nullptr);
        ::LineTo(dc_, area_.right - 8, y_ + 3);
        ::SelectObject(dc_, old);
        ::DeleteObject(pen);
    }
    y_ += 10;
}

void Inspector::gap(int px)
{
    y_ += px;
}

}  // namespace gdarc::ui
