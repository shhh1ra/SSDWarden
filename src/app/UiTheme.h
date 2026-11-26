#pragma once

#include <windows.h>
#ifdef small
#undef small
#endif
#include <string_view>

namespace ssdw::ui {
inline constexpr COLORREF background = RGB(241, 245, 249);
inline constexpr COLORREF surface = RGB(255, 255, 255);
inline constexpr COLORREF ink = RGB(25, 40, 61);
inline constexpr COLORREF muted = RGB(99, 115, 137);
inline constexpr COLORREF border = RGB(218, 226, 236);
inline constexpr COLORREF navy = RGB(20, 34, 54);
inline constexpr COLORREF blue = RGB(35, 101, 211);
inline constexpr COLORREF green = RGB(24, 131, 91);
inline constexpr COLORREF amber = RGB(167, 104, 17);
inline constexpr COLORREF red = RGB(180, 54, 64);

// Window-owned GDI objects; replaced when DPI changes and freed after controls close.
class Theme final {
public:
    Theme();
    ~Theme();
    Theme(const Theme&) = delete;
    Theme& operator=(const Theme&) = delete;
    void Initialize(HWND window);
    int S(int pixels) const { return MulDiv(pixels, static_cast<int>(dpi_), 96); }
    RECT Rect(int x, int y, int width, int height) const { return {S(x), S(y), S(x + width), S(y + height)}; }
    void Apply(HWND child, HFONT font = nullptr) const;
    void ApplyChildren(HWND parent) const;
    void ClientSize(HWND window, int width, int height) const;
    void MinimumSize(HWND window, MINMAXINFO& info, int width, int height) const;
    HBRUSH ControlColor(HDC dc, bool white = false) const;
    void Text(HDC dc, RECT rect, std::wstring_view text, HFONT font, COLORREF color = ink,
              UINT format = DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS) const;
    void Card(HDC dc, RECT rect, std::wstring_view label, std::wstring_view value,
              std::wstring_view note, COLORREF accent = blue) const;
    void Button(const DRAWITEMSTRUCT& item, COLORREF accent = ink, bool primary = false) const;
    HFONT body = nullptr, small = nullptr, heading = nullptr, value = nullptr, mono = nullptr;
    HBRUSH backgroundBrush = nullptr, surfaceBrush = nullptr;
private:
    void FreeFonts();
    UINT dpi_ = 96;
};

void Fill(HDC dc, RECT rect, COLORREF color);
void Panel(HDC dc, RECT rect, COLORREF color = surface, COLORREF edge = border, int radius = 8);
} // namespace ssdw::ui
