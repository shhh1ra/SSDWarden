#include "app/UiTheme.h"

#include <algorithm>

namespace ssdw::ui {
void Fill(HDC dc, RECT rect, COLORREF color) {
    const auto brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

void Panel(HDC dc, RECT rect, COLORREF color, COLORREF edge, int radius) {
    const auto brush = CreateSolidBrush(color);
    const auto pen = CreatePen(PS_SOLID, 1, edge);
    const auto oldBrush = SelectObject(dc, brush);
    const auto oldPen = SelectObject(dc, pen);
    RoundRect(dc, rect.left, rect.top, rect.right, rect.bottom, radius, radius);
    SelectObject(dc, oldPen); SelectObject(dc, oldBrush);
    DeleteObject(pen); DeleteObject(brush);
}

Theme::Theme() : backgroundBrush(CreateSolidBrush(background)), surfaceBrush(CreateSolidBrush(surface)) {}
Theme::~Theme() { FreeFonts(); DeleteObject(backgroundBrush); DeleteObject(surfaceBrush); }

void Theme::FreeFonts() {
    for (const auto font : {body, small, heading, value, mono}) if (font) DeleteObject(font);
}

void Theme::Initialize(HWND window) {
    FreeFonts();
    dpi_ = GetDpiForWindow(window);
    if (!dpi_) dpi_ = 96;
    const auto font = [&](int size, int weight, const wchar_t* face) {
        return CreateFontW(-S(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face);
    };
    body = font(14, FW_NORMAL, L"Segoe UI");
    small = font(12, FW_NORMAL, L"Segoe UI");
    heading = font(22, FW_SEMIBOLD, L"Segoe UI");
    value = font(25, FW_SEMIBOLD, L"Segoe UI");
    mono = font(13, FW_NORMAL, L"Consolas");
}

void Theme::Apply(HWND child, HFONT font) const {
    SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font ? font : body), TRUE);
}

void Theme::ApplyChildren(HWND parent) const {
    EnumChildWindows(parent, [](HWND child, LPARAM context) -> BOOL {
        reinterpret_cast<const Theme*>(context)->Apply(child); return TRUE;
    }, reinterpret_cast<LPARAM>(this));
}

void Theme::ClientSize(HWND window, int width, int height) const {
    RECT rect{0, 0, S(width), S(height)};
    AdjustWindowRectExForDpi(&rect, static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE)), FALSE,
        static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE)), dpi_);
    // Keep fixed-size confirmation dialogs on screen even on smaller work areas.
    MONITORINFO monitor{sizeof(MONITORINFO), {}, {}, 0};
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor);
    const int w = std::min(rect.right - rect.left, monitor.rcWork.right - monitor.rcWork.left);
    const int h = std::min(rect.bottom - rect.top, monitor.rcWork.bottom - monitor.rcWork.top);
    const int x = monitor.rcWork.left + std::max(0L, (monitor.rcWork.right - monitor.rcWork.left - w) / 2);
    const int y = monitor.rcWork.top + std::max(0L, (monitor.rcWork.bottom - monitor.rcWork.top - h) / 2);
    SetWindowPos(window, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

void Theme::MinimumSize(HWND window, MINMAXINFO& info, int width, int height) const {
    MONITORINFO monitor{sizeof(MONITORINFO), {}, {}, 0};
    GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor);
    info.ptMinTrackSize = {std::min<LONG>(S(width), monitor.rcWork.right - monitor.rcWork.left),
                          std::min<LONG>(S(height), monitor.rcWork.bottom - monitor.rcWork.top)};
}

HBRUSH Theme::ControlColor(HDC dc, bool white) const {
    SetTextColor(dc, ink); SetBkColor(dc, white ? surface : background);
    return white ? surfaceBrush : backgroundBrush;
}

void Theme::Text(HDC dc, RECT rect, std::wstring_view text, HFONT font, COLORREF color, UINT format) const {
    const auto previous = SelectObject(dc, font ? font : GetStockObject(DEFAULT_GUI_FONT));
    const int mode = SetBkMode(dc, TRANSPARENT);
    const auto oldColor = SetTextColor(dc, color);
    DrawTextW(dc, text.data(), static_cast<int>(text.size()), &rect, format | DT_NOPREFIX);
    SetTextColor(dc, oldColor); SetBkMode(dc, mode); SelectObject(dc, previous);
}

void Theme::Card(HDC dc, RECT rect, std::wstring_view label, std::wstring_view number,
                 std::wstring_view note, COLORREF accent) const {
    Panel(dc, rect, surface, border, S(10));
    const int x = rect.left + S(16), w = rect.right - x - S(12);
    Text(dc, {x, rect.top + S(10), x + w, rect.top + S(28)}, label, small, muted);
    Text(dc, {x, rect.top + S(30), x + w, rect.top + S(62)}, number, value, accent);
    Text(dc, {x, rect.top + S(65), x + w, rect.bottom - S(8)}, note, small, muted);
}

void Theme::Button(const DRAWITEMSTRUCT& item, COLORREF accent, bool primary) const {
    const bool enabled = (item.itemState & ODS_DISABLED) == 0;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const COLORREF fill = !enabled ? background : (primary ? (pressed ? navy : accent) : surface);
    Panel(item.hDC, item.rcItem, fill, enabled && primary ? accent : border, S(8));
    wchar_t label[160]{}; GetWindowTextW(item.hwndItem, label, 160);
    RECT text = item.rcItem; InflateRect(&text, -S(8), 0);
    Text(item.hDC, text, label, body, !enabled ? muted : (primary ? surface : accent), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
        RECT focus = item.rcItem; InflateRect(&focus, -S(4), -S(4)); DrawFocusRect(item.hDC, &focus);
    }
}
} // namespace ssdw::ui
