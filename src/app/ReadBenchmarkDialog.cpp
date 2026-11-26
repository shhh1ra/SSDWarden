#include "app/ReadBenchmarkDialog.h"
#include "app/UiTheme.h"

#include "benchmark/LinearReadDisk.h"
#include "common/Text.h"
#include "logging/Logger.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <thread>
#include <commctrl.h>

namespace ssdw {
namespace {
constexpr UINT kFinished = WM_APP + 31;
constexpr int kStart = 3101, kStop = 3102, kClear = 3103, kBlock = 3104;
constexpr wchar_t kChartClass[] = L"SSDWarden.LinearReadChart";

struct BenchmarkDialog {
    BenchmarkDialog(const DeviceSnapshot& selected, Logger& log) : disk(selected), logger(log) {}
    DeviceSnapshot disk;
    Logger& logger;
    HWND window = nullptr, chart = nullptr, metrics = nullptr, status = nullptr, progress = nullptr;
    ui::Theme theme;
    std::atomic<bool> stop{false};
    std::thread worker;
    std::mutex mutex;
    ReadTestProgress latest, display;
    ReadTestResult result;
    bool running = false, closeWhenDone = false;
    ~BenchmarkDialog() { stop.store(true); if (worker.joinable()) worker.join(); }
};

std::wstring Duration(double seconds) {
    const auto value = static_cast<unsigned long long>(std::max(0.0, seconds));
    wchar_t text[64]{};
    swprintf_s(text, L"%02llu:%02llu:%02llu", value / 3600, (value / 60) % 60, value % 60);
    return text;
}

void PaintChart(HDC dc, RECT bounds, const ReadTestProgress& data, const ui::Theme& theme) {
    const auto background = CreateSolidBrush(ui::navy);
    FillRect(dc, &bounds, background);
    DeleteObject(background);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(205, 216, 226));
    const auto oldFont = SelectObject(dc, theme.small);
    const auto s = [&theme](int v) { return theme.S(v); };
    RECT plot{bounds.left + s(72), bounds.top + s(54), bounds.right - s(28), bounds.bottom - s(50)};
    const double ceiling = std::max(100.0, std::ceil(data.maximumMbps * 1.1 / 100) * 100);
    auto grid = CreatePen(PS_SOLID, 1, RGB(47, 64, 85));
    auto oldPen = SelectObject(dc, grid);
    for (int i = 0; i <= 4; ++i) {
        const int y = plot.bottom - MulDiv(plot.bottom - plot.top, i, 4);
        MoveToEx(dc, plot.left, y, nullptr); LineTo(dc, plot.right, y);
        const auto label = FormatDecimal(ceiling * i / 4, 0);
        RECT area{bounds.left + s(4), y - s(10), plot.left - s(12), y + s(11)};
        DrawTextW(dc, label.c_str(), -1, &area, DT_RIGHT | DT_SINGLELINE);
        const int x = plot.left + MulDiv(plot.right - plot.left, i, 4);
        MoveToEx(dc, x, plot.top, nullptr); LineTo(dc, x, plot.bottom);
        const auto percent = std::to_wstring(i * 25) + L"%";
        RECT bottom{x - s(24), plot.bottom + s(12), x + s(30), plot.bottom + s(34)};
        DrawTextW(dc, percent.c_str(), -1, &bottom, DT_CENTER | DT_SINGLELINE);
    }
    SelectObject(dc, oldPen); DeleteObject(grid);
    theme.Text(dc, {s(24), s(12), bounds.right - s(24), s(36)}, L"TRANSFER RATE  /  MB/s", theme.small, RGB(168, 192, 220));
    // The full 0–100% disk position remains visible throughout the scan.
    theme.Text(dc, {plot.left, plot.bottom + s(32), plot.right, bounds.bottom - s(2)},
        L"PHYSICAL DISK POSITION", theme.small, RGB(136, 160, 188), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (data.points.empty()) theme.Text(dc, {plot.left, plot.top, plot.right, plot.bottom},
        L"Ready to measure sequential read speed", theme.body, RGB(136, 160, 188), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    auto line = CreatePen(PS_SOLID, s(2), RGB(68, 214, 184));
    oldPen = SelectObject(dc, line);
    bool first = true;
    for (const auto& point : data.points) {
        if (data.totalBytes == 0) break;
        const int x = plot.left + static_cast<int>(static_cast<long double>(point.endOffset) /
            data.totalBytes * (plot.right - plot.left));
        const int y = plot.bottom - static_cast<int>(std::min(1.0, point.megabytesPerSecond / ceiling) *
            (plot.bottom - plot.top));
        if (first) { MoveToEx(dc, plot.left, y, nullptr); first = false; }
        LineTo(dc, x, y);
    }
    SelectObject(dc, oldPen); DeleteObject(line);
    SelectObject(dc, oldFont);
}

LRESULT CALLBACK ChartProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<BenchmarkDialog*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        state = static_cast<BenchmarkDialog*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
    }
    if (message == WM_ERASEBKGND) return 1;
    if (message == WM_PAINT && state) {
        PAINTSTRUCT paint{};
        HDC dc = BeginPaint(window, &paint);
        RECT bounds{}; GetClientRect(window, &bounds);
        HDC memory = CreateCompatibleDC(dc);
        HBITMAP bitmap = CreateCompatibleBitmap(dc, bounds.right, bounds.bottom);
        if (memory && bitmap) {
            const auto old = SelectObject(memory, bitmap);
            PaintChart(memory, bounds, state->display, state->theme);
            BitBlt(dc, 0, 0, bounds.right, bounds.bottom, memory, 0, 0, SRCCOPY);
            SelectObject(memory, old);
        } else PaintChart(dc, bounds, state->display, state->theme);
        if (bitmap) DeleteObject(bitmap);
        if (memory) DeleteDC(memory);
        EndPaint(window, &paint);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void UpdateMetrics(BenchmarkDialog& state) {
    const auto& p = state.display;
    const auto percent = p.totalBytes ? static_cast<long double>(p.completedBytes) * 100 / p.totalBytes : 0;
    // A real STATIC window retains the full accessible name, even though its
    // visible representation is owner-drawn metric cards.
    const auto rate = [](double value) { return FormatDecimal(value, 2) + L" MB/s"; };
    const auto text = L"Current: " + rate(p.currentMbps) + L"; Average: " + rate(p.averageMbps) +
        L"; Minimum: " + rate(p.minimumMbps) + L"; Maximum: " + rate(p.maximumMbps) +
        L"; Elapsed: " + Duration(p.elapsedSeconds) + L"; Read: " + FormatCapacity(p.completedBytes) +
        L" / " + FormatCapacity(p.totalBytes);
    SetWindowTextW(state.metrics, text.c_str());
    SendMessageW(state.progress, PBM_SETPOS, static_cast<WPARAM>(percent * 10), 0);
    if (state.running && !state.stop.load()) {
        SetWindowTextW(state.status, (L"Reading: " + FormatDecimal(percent, 2) + L"% — uncached, queue depth 1").c_str());
    }
    InvalidateRect(state.chart, nullptr, FALSE);
    InvalidateRect(state.metrics, nullptr, FALSE);
    InvalidateRect(state.window, nullptr, FALSE);
}

void Layout(BenchmarkDialog& state) {
    RECT bounds{}; GetClientRect(state.window, &bounds);
    const auto s = [&state](int v) { return state.theme.S(v); };
    const int width = bounds.right, height = bounds.bottom, side = width - s(242);
    MoveWindow(state.chart, s(24), s(130), std::max(s(300), side - s(40)), std::max(s(100), height - s(312)), TRUE);
    MoveWindow(state.metrics, side, s(130), s(218), std::max(s(100), height - s(312)), TRUE);
    MoveWindow(state.progress, s(24), height - s(162), width - s(48), s(8), TRUE);
    MoveWindow(state.status, s(24), height - s(141), width - s(48), s(42), TRUE);
    MoveWindow(GetDlgItem(state.window, 3105), s(24), height - s(62), s(80), s(28), TRUE);
    MoveWindow(GetDlgItem(state.window, kBlock), s(106), height - s(66), s(126), s(280), TRUE);
    MoveWindow(GetDlgItem(state.window, kStart), width - s(476), height - s(70), s(104), s(38), TRUE);
    MoveWindow(GetDlgItem(state.window, kStop), width - s(360), height - s(70), s(104), s(38), TRUE);
    MoveWindow(GetDlgItem(state.window, kClear), width - s(244), height - s(70), s(104), s(38), TRUE);
    MoveWindow(GetDlgItem(state.window, IDCANCEL), width - s(128), height - s(70), s(104), s(38), TRUE);
    InvalidateRect(state.window, nullptr, TRUE);
}

void PaintDialog(BenchmarkDialog& state, HDC dc) {
    RECT bounds{}; GetClientRect(state.window, &bounds);
    auto& t = state.theme;
    const auto s = [&t](int v) { return t.S(v); };
    ui::Fill(dc, bounds, ui::background);
    ui::Fill(dc, {0, 0, bounds.right, s(108)}, ui::surface);
    t.Text(dc, t.Rect(24, 12, 250, 20), L"DISK BENCHMARK  /  LINEAR READ", t.small, ui::blue);
    const auto model = state.disk.identity.model.empty()
        ? L"PhysicalDrive" + std::to_wstring(state.disk.diskNumber)
        : state.disk.identity.model;
    t.Text(dc, {s(24), s(35), bounds.right - s(24), s(67)}, model, t.heading);
    const auto serial = state.disk.identity.serial.empty() ? L"Unknown" : state.disk.identity.serial;
    const auto target = L"PhysicalDrive" + std::to_wstring(state.disk.diskNumber) + L"   /   " +
        DescribeTransport(state.disk) + L"   /   " +
        FormatCapacity(state.disk.identity.capacityBytes) + L"   /   Serial: " + serial +
        (state.disk.supported ? L"" : L"   /   Read-only mode");
    t.Text(dc, {s(24), s(74), bounds.right - s(24), s(96)}, target, t.small, ui::muted);
}

void PaintMetrics(BenchmarkDialog& state, HDC dc, RECT bounds) {
    auto& t = state.theme;
    const auto s = [&t](int v) { return t.S(v); };
    const auto& p = state.display;
    const int x = bounds.left, w = bounds.right - bounds.left, y = bounds.top;
    const int available = bounds.bottom - bounds.top, cardHeight = (available - s(24)) / 3;
    const auto rate = [](double v) { return FormatDecimal(v, 2); };
    if (available < s(300)) {
        ui::Panel(dc, bounds, ui::surface, ui::border, s(10));
        const std::wstring labels[]{L"Current", L"Average", L"Minimum", L"Maximum", L"Elapsed", L"Read"};
        const std::wstring values[]{rate(p.currentMbps) + L" MB/s", rate(p.averageMbps) + L" MB/s",
            rate(p.minimumMbps) + L" MB/s", rate(p.maximumMbps) + L" MB/s", Duration(p.elapsedSeconds), FormatCapacity(p.completedBytes)};
        const int row = (available - s(12)) / 6;
        for (int i = 0; i < 6; ++i) {
            t.Text(dc, {x + s(12), y + s(6) + i * row, x + s(80), y + s(6) + (i+1) * row}, labels[i], t.small, ui::muted);
            t.Text(dc, {x + s(82), y + s(6) + i * row, x + w - s(12), y + s(6) + (i+1) * row}, values[i], t.small,
                i == 0 ? ui::blue : ui::ink, DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        }
        return;
    }
    t.Card(dc, {x, y, x + w, y + cardHeight}, L"CURRENT SPEED", rate(p.currentMbps), L"MB/s · sequential read", ui::blue);
    t.Card(dc, {x, y + cardHeight + s(12), x + w, y + cardHeight * 2 + s(12)},
        L"AVERAGE SPEED", rate(p.averageMbps), L"MB/s · whole pass", ui::green);
    const int bottom = y + cardHeight * 2 + s(24);
    ui::Panel(dc, {x, bottom, x + w, bottom + cardHeight}, ui::surface, ui::border, s(10));
    const std::wstring labels[]{L"Minimum", L"Maximum", L"Elapsed", L"Read"};
    const std::wstring values[]{rate(p.minimumMbps) + L" MB/s", rate(p.maximumMbps) + L" MB/s",
        Duration(p.elapsedSeconds), FormatCapacity(p.completedBytes)};
    const int row = std::min(s(26), (cardHeight - s(16)) / 4);
    for (int i = 0; i < 4; ++i) {
        t.Text(dc, {x + s(14), bottom + s(8) + i * row, x + s(86), bottom + s(8) + (i+1) * row}, labels[i], t.small, ui::muted);
        t.Text(dc, {x + s(88), bottom + s(8) + i * row, x + w - s(14), bottom + s(8) + (i+1) * row},
            values[i], t.small, ui::ink, DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
    }
}

void Stop(BenchmarkDialog& state) {
    if (!state.running) return;
    state.stop.store(true);
    EnableWindow(GetDlgItem(state.window, kStop), FALSE);
    SetWindowTextW(state.status, L"Stopping… waiting for the driver to finish/cancel the current read.");
}

void Start(BenchmarkDialog& state) {
    if (state.running) return;
    constexpr std::array<std::uint32_t, 9> sizes{64*1024, 128*1024, 256*1024, 512*1024,
        1024*1024, 2*1024*1024, 4*1024*1024, 8*1024*1024, 16*1024*1024};
    const auto index = SendDlgItemMessageW(state.window, kBlock, CB_GETCURSEL, 0, 0);
    if (index == CB_ERR || static_cast<std::size_t>(index) >= sizes.size()) return;
    state.display = {}; state.display.totalBytes = state.disk.identity.capacityBytes;
    {
        std::lock_guard lock(state.mutex);
        state.latest = state.display;
    }
    state.stop.store(false);
    state.running = true;
    for (const int id : {kStart, kClear, kBlock}) EnableWindow(GetDlgItem(state.window, id), FALSE);
    EnableWindow(GetDlgItem(state.window, kStop), TRUE);
    SetWindowTextW(state.status, L"Opening the physical disk read-only and verifying identity/alignment…");
    try {
        state.worker = std::thread([&state, block = sizes[static_cast<std::size_t>(index)]] {
            auto result = ReadPhysicalDiskLinear(state.disk, block, state.stop, state.logger,
                [&state](const ReadTestProgress& progress) {
                    std::lock_guard lock(state.mutex);
                    state.latest = progress;
                });
            {
                std::lock_guard lock(state.mutex);
                state.result = std::move(result);
            }
            PostMessageW(state.window, kFinished, 0, 0);
        });
        SetTimer(state.window, 1, 200, nullptr);
    } catch (const std::exception&) {
        state.running = false;
        for (const int id : {kStart, kClear, kBlock}) EnableWindow(GetDlgItem(state.window, id), TRUE);
        EnableWindow(GetDlgItem(state.window, kStop), FALSE);
        SetWindowTextW(state.status, L"Could not start the read-test worker.");
    }
}

INT_PTR CALLBACK DialogProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<BenchmarkDialog*>(GetWindowLongPtrW(window, DWLP_USER));
    if (message == WM_INITDIALOG) {
        state = reinterpret_cast<BenchmarkDialog*>(lParam);
        state->window = window;
        SetWindowLongPtrW(window, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        state->theme.Initialize(window);
        auto add = [&](const wchar_t* type, const wchar_t* text, DWORD style, int id) {
            HWND child = CreateWindowExW(0, type, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
            state->theme.Apply(child);
            return child;
        };
        state->chart = CreateWindowExW(0, kChartClass, L"", WS_CHILD | WS_VISIBLE,
            0, 0, 0, 0, window, nullptr, GetModuleHandleW(nullptr), state);
        state->progress = add(PROGRESS_CLASSW, L"", PBS_SMOOTH, 0);
        state->metrics = add(L"STATIC", L"", SS_OWNERDRAW, 3150);
        SendMessageW(state->progress, PBM_SETRANGE32, 0, 1000);
        state->status = add(L"STATIC", L"Ready. Reads the full physical disk, including unallocated space. No drive letter required.", SS_LEFT, 0);
        add(L"STATIC", L"Block size", SS_LEFT, 3105);
        add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP, kBlock);
        for (const auto label : {L"64 KiB", L"128 KiB", L"256 KiB", L"512 KiB", L"1 MiB", L"2 MiB", L"4 MiB", L"8 MiB", L"16 MiB"})
            SendDlgItemMessageW(window, kBlock, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
        SendDlgItemMessageW(window, kBlock, CB_SETCURSEL, 7, 0);
        add(L"BUTTON", L"Start read", BS_OWNERDRAW | WS_TABSTOP, kStart);
        add(L"BUTTON", L"Stop", BS_OWNERDRAW | WS_TABSTOP, kStop);
        add(L"BUTTON", L"Clear", BS_OWNERDRAW | WS_TABSTOP, kClear);
        add(L"BUTTON", L"Close", BS_DEFPUSHBUTTON | WS_TABSTOP, IDCANCEL);
        SendMessageW(window, DM_SETDEFID, IDCANCEL, 0);
        EnableWindow(GetDlgItem(window, kStop), FALSE);
        state->theme.ClientSize(window, 1060, 720);
        Layout(*state);
        state->display.totalBytes = state->disk.identity.capacityBytes;
        UpdateMetrics(*state);
        return TRUE;
    }
    if (!state) return FALSE;
    if (message == WM_SIZE) { if (state->chart) Layout(*state); return TRUE; }
    if (message == WM_GETMINMAXINFO) {
        state->theme.MinimumSize(window, *reinterpret_cast<MINMAXINFO*>(lParam), 960, 700);
        return TRUE;
    }
    if (message == WM_DPICHANGED) {
        state->theme.Initialize(window); state->theme.ApplyChildren(window);
        const auto* bounds = reinterpret_cast<const RECT*>(lParam);
        SetWindowPos(window, nullptr, bounds->left, bounds->top, bounds->right - bounds->left,
            bounds->bottom - bounds->top, SWP_NOZORDER | SWP_NOACTIVATE);
        Layout(*state); return TRUE;
    }
    if (message == WM_CTLCOLORSTATIC || message == WM_CTLCOLORDLG)
        return reinterpret_cast<INT_PTR>(state->theme.ControlColor(reinterpret_cast<HDC>(wParam)));
    if (message == WM_DRAWITEM) {
        const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (item.CtlID == 3150) PaintMetrics(*state, item.hDC, item.rcItem);
        else state->theme.Button(item, item.CtlID == kStop ? ui::red : ui::blue, item.CtlID == kStart);
        return TRUE;
    }
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{}; const auto dc = BeginPaint(window, &paint);
        PaintDialog(*state, dc); EndPaint(window, &paint); return TRUE;
    }
    if (message == WM_TIMER) {
        { std::lock_guard lock(state->mutex); state->display = state->latest; }
        UpdateMetrics(*state);
        return TRUE;
    }
    if (message == kFinished) {
        if (state->worker.joinable()) state->worker.join();
        KillTimer(window, 1);
        state->running = false;
        { std::lock_guard lock(state->mutex); state->display = state->result.progress; }
        UpdateMetrics(*state);
        SetWindowTextW(state->status, state->result.message.c_str());
        state->logger.Write(state->result.message);
        if (state->result.state == ReadTestState::Failed && !state->closeWhenDone)
            MessageBoxW(window, state->result.message.c_str(), L"Linear Read failed", MB_OK | MB_ICONWARNING);
        for (const int id : {kStart, kClear, kBlock}) EnableWindow(GetDlgItem(window, id), TRUE);
        EnableWindow(GetDlgItem(window, kStop), FALSE);
        if (state->closeWhenDone) EndDialog(window, IDCANCEL);
        return TRUE;
    }
    if (message == WM_CLOSE || (message == WM_COMMAND && LOWORD(wParam) == IDCANCEL)) {
        if (state->running) { state->closeWhenDone = true; Stop(*state); }
        else EndDialog(window, IDCANCEL);
        return TRUE;
    }
    if (message == WM_COMMAND) {
        if (LOWORD(wParam) == kStart) Start(*state);
        else if (LOWORD(wParam) == kStop) Stop(*state);
        else if (LOWORD(wParam) == kClear && !state->running) {
            state->display = {}; state->display.totalBytes = state->disk.identity.capacityBytes;
            UpdateMetrics(*state); SetWindowTextW(state->status, L"Ready for a new full-disk Linear Read test.");
        }
        return TRUE;
    }
    return FALSE;
}
}  // namespace

void ShowReadBenchmark(HWND owner, HINSTANCE instance, const DeviceSnapshot& disk, Logger& logger) {
    WNDCLASSW chartClass{};
    chartClass.lpfnWndProc = ChartProcedure;
    chartClass.hInstance = instance;
    chartClass.lpszClassName = kChartClass;
    chartClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&chartClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        MessageBoxW(owner, L"Cannot create the read benchmark chart.", L"SSDWarden", MB_OK | MB_ICONERROR); return;
    }
    struct Template { DLGTEMPLATE dialog; WORD menu; WORD windowClass; wchar_t title[40]; } layout{};
    layout.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_CLIPCHILDREN | DS_MODALFRAME | DS_CENTER;
    layout.dialog.cx = 480; layout.dialog.cy = 320;
    wcscpy_s(layout.title, L"Disk Benchmark — Linear Read");
    BenchmarkDialog state{disk, logger};
    if (DialogBoxIndirectParamW(instance, &layout.dialog, owner, DialogProcedure, reinterpret_cast<LPARAM>(&state)) == -1)
        MessageBoxW(owner, L"Cannot open the read benchmark window.", L"SSDWarden", MB_OK | MB_ICONERROR);
}
}  // namespace ssdw
