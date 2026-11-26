#include "app/MainWindow.h"

#include "common/DeviceEnumerator.h"
#include "common/Text.h"
#include "endurance/EnduranceDatabase.h"
#include "logging/Logger.h"
#include "app/EraseDialog.h"
#include "app/DiskDetails.h"
#include "app/ReadBenchmarkDialog.h"
#include "benchmark/LinearRead.h"

#include <algorithm>

namespace ssdw {
namespace {

constexpr wchar_t kWindowClassName[] = L"SSDWarden.MainWindow";
constexpr UINT kRefreshMessage = WM_APP + 1;
constexpr UINT kEraseProgressMessage = WM_APP + 2;
constexpr UINT kEraseFinishedMessage = WM_APP + 3;
constexpr int kDiskListId = 1001;
constexpr int kRefreshButtonId = 1002;
constexpr int kPlanButtonId = 1003;
constexpr int kReadTestButtonId = 1004;


}  // namespace

MainWindow::MainWindow(HINSTANCE instance, EnduranceDatabase& database, Logger& logger)
    : instance_(instance), database_(database), logger_(logger) {}

MainWindow::~MainWindow() {
    if (eraseWorker_.joinable()) eraseWorker_.join();
}

bool MainWindow::RegisterWindowClass() {
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = theme_.backgroundBrush;
    windowClass.lpszClassName = kWindowClassName;
    return RegisterClassExW(&windowClass) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

bool MainWindow::Create(const int showCommand) {
    if (!RegisterWindowClass()) return false;
    const auto title = L"SSDWarden " + Utf8ToWide(SSDW_VERSION) +
        (EraseEngine::Enabled() ? L" — Hardware Erase" : L" — Safe/Test Mode");
    logger_.Write(L"UI build: " + title);
    window_ = CreateWindowExW(0, kWindowClassName, title.c_str(),
                              WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                              1140, 820, nullptr, nullptr, instance_, this);
    if (window_ == nullptr) return false;
    ShowWindow(window_, showCommand);
    UpdateWindow(window_);
    return true;
}

LRESULT CALLBACK MainWindow::WindowProcedure(HWND window, const UINT message,
                                              const WPARAM wParam, const LPARAM lParam) {
    MainWindow* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        self = static_cast<MainWindow*>(create->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self != nullptr ? self->HandleMessage(message, wParam, lParam)
                           : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT MainWindow::HandleMessage(const UINT message, const WPARAM wParam, const LPARAM lParam) {
    switch (message) {
        case WM_CREATE:
            CreateControls();
            theme_.ClientSize(window_, 1120, 760);
            PostMessageW(window_, kRefreshMessage, 0, 0);
            return 0;
        case WM_GETMINMAXINFO: {
            auto* size = reinterpret_cast<MINMAXINFO*>(lParam);
            theme_.MinimumSize(window_, *size, 1000, 720);
            return 0;
        }
        case WM_DPICHANGED: {
            theme_.Initialize(window_);
            theme_.ApplyChildren(window_);
            theme_.Apply(details_, theme_.mono);
            theme_.Apply(status_, theme_.small);
            SendMessageW(diskList_, LB_SETITEMHEIGHT, 0, theme_.S(104));
            SendMessageW(details_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                         MAKELPARAM(theme_.S(16), theme_.S(12)));
            const auto* bounds = reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(window_, nullptr, bounds->left, bounds->top, bounds->right - bounds->left,
                         bounds->bottom - bounds->top, SWP_NOZORDER | SWP_NOACTIVATE);
            InvalidateRect(window_, nullptr, TRUE);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
            return reinterpret_cast<LRESULT>(theme_.ControlColor(reinterpret_cast<HDC>(wParam),
                reinterpret_cast<HWND>(lParam) == details_));
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
            return reinterpret_cast<LRESULT>(theme_.ControlColor(reinterpret_cast<HDC>(wParam), true));
        case WM_MEASUREITEM:
            if (wParam == kDiskListId) {
                reinterpret_cast<MEASUREITEMSTRUCT*>(lParam)->itemHeight = theme_.S(104);
                return TRUE;
            }
            break;
        case WM_DRAWITEM: {
            const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
            if (item.CtlID == kDiskListId) DrawDisk(item);
            else theme_.Button(item, item.CtlID == kPlanButtonId ? ui::red : ui::blue,
                               item.CtlID == kReadTestButtonId);
            return TRUE;
        }
        case WM_PAINT: {
            PAINTSTRUCT paint{}; const auto dc = BeginPaint(window_, &paint);
            Paint(dc); EndPaint(window_, &paint); return 0;
        }
        case WM_SIZE:
            LayoutControls(LOWORD(lParam), HIWORD(lParam));
            return 0;
        case WM_COMMAND:
            if (eraseRunning_ || benchmarkOpen_) return 0;
            if (LOWORD(wParam) == kDiskListId && HIWORD(wParam) == LBN_SELCHANGE) {
                const LRESULT selection = SendMessageW(diskList_, LB_GETCURSEL, 0, 0);
                if (selection != LB_ERR) SelectDisk(static_cast<std::size_t>(selection));
            } else if (LOWORD(wParam) == kRefreshButtonId) {
                Refresh();
            } else if (LOWORD(wParam) == kPlanButtonId) {
                logger_.Write(L"================================================================");
                logger_.Write(L"[UI] Erase button clicked: buildMode=" +
                              std::wstring(EraseEngine::Enabled() ? L"HardwareErase" : L"SafeTest") +
                              L", eraseRunning=" + std::to_wstring(eraseRunning_ ? 1 : 0) +
                              L", benchmarkOpen=" + std::to_wstring(benchmarkOpen_ ? 1 : 0) +
                              L", outcomeUncertain=" + std::to_wstring(outcomeUncertain_ ? 1 : 0) +
                              L", selectedIndex=" + (selectedIndex_ < disks_.size() ? std::to_wstring(selectedIndex_) : L"none") +
                              L", totalDisks=" + std::to_wstring(disks_.size()) +
                              L", logFile=\"" + logger_.Path().wstring() + L"\"");
                if (EraseEngine::Enabled()) StartErase();
                else PlanEraseInTestMode();
            } else if (LOWORD(wParam) == kReadTestButtonId) {
                StartReadBenchmark();
            }
            return 0;
        case kRefreshMessage:
            if (!eraseRunning_ && !benchmarkOpen_) Refresh();
            return 0;
        case kEraseProgressMessage: {
            std::lock_guard lock(operationMutex_);
            SetWindowTextW(status_, operationStatus_.c_str());
            return 0;
        }
        case kEraseFinishedMessage:
            FinishErase();
            return 0;
        case WM_QUERYENDSESSION:
            return (eraseRunning_ || benchmarkOpen_) ? FALSE : TRUE;
        case WM_CLOSE:
            if (benchmarkOpen_) return 0;
            if (eraseRunning_) {
                MessageBoxW(window_, L"A hardware erase is active. Keep power on and wait for its result.",
                            L"SSDWarden", MB_OK | MB_ICONWARNING);
                return 0;
            }
            DestroyWindow(window_);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window_, message, wParam, lParam);
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

void MainWindow::CreateControls() {
    theme_.Initialize(window_);
    diskList_ = CreateWindowExW(0, L"LISTBOX", nullptr,
                                WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | LBS_NOTIFY |
                                    LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
                                0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kDiskListId)), instance_, nullptr);
    details_ = CreateWindowExW(0, L"EDIT", nullptr,
                               WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | WS_TABSTOP | ES_LEFT | ES_MULTILINE |
                                   ES_AUTOVSCROLL | ES_AUTOHSCROLL | ES_READONLY,
                               0, 0, 0, 0, window_, nullptr, instance_, nullptr);
    status_ = CreateWindowExW(0, L"STATIC", L"Starting...", WS_CHILD | WS_VISIBLE | SS_LEFT,
                              0, 0, 0, 0, window_, nullptr, instance_, nullptr);
    refreshButton_ = CreateWindowExW(0, L"BUTTON", L"Refresh", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                     0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kRefreshButtonId)), instance_, nullptr);
    planButton_ = CreateWindowExW(0, L"BUTTON", EraseEngine::Enabled() ? L"Erase SSD..." : L"Plan erase (test mode)",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0,
                                  window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPlanButtonId)), instance_, nullptr);
    readTestButton_ = CreateWindowExW(0, L"BUTTON", L"Disk test / Linear Read",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0,
        window_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kReadTestButtonId)), instance_, nullptr);
    for (const HWND control : {diskList_, details_, status_, refreshButton_, planButton_, readTestButton_}) {
        theme_.Apply(control);
    }
    theme_.Apply(details_, theme_.mono);
    theme_.Apply(status_, theme_.small);
    SendMessageW(details_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(theme_.S(16), theme_.S(12)));
    EnableWindow(planButton_, FALSE);
    EnableWindow(readTestButton_, FALSE);
}

void MainWindow::LayoutControls(const int width, const int height) {
    const auto s = [this](int v) { return theme_.S(v); };
    const int right = s(332), bottom = height - s(110);
    MoveWindow(diskList_, s(16), s(122), s(288), std::max(s(60), height - s(182)), TRUE);
    MoveWindow(details_, right + s(1), s(326), std::max(s(100), width - right - s(25)),
               std::max(s(40), bottom - s(326)), TRUE);
    MoveWindow(status_, s(24), height - s(30), std::max(s(100), width - s(48)), s(22), TRUE);
    MoveWindow(refreshButton_, width - s(520), height - s(86), s(100), s(38), TRUE);
    MoveWindow(readTestButton_, width - s(408), height - s(86), s(196), s(38), TRUE);
    MoveWindow(planButton_, width - s(200), height - s(86), s(176), s(38), TRUE);
    InvalidateRect(window_, nullptr, TRUE);
}

void MainWindow::Paint(HDC dc) {
    RECT bounds{}; GetClientRect(window_, &bounds);
    const auto s = [this](int v) { return theme_.S(v); };
    ui::Fill(dc, bounds, ui::background);
    ui::Fill(dc, {0, 0, bounds.right, s(76)}, ui::navy);
    theme_.Text(dc, theme_.Rect(24, 12, 300, 30), L"SSDWarden", theme_.heading, ui::surface);
    theme_.Text(dc, theme_.Rect(24, 43, 480, 20), L"SSD diagnostics  /  disk benchmark  /  hardware erase", theme_.small, RGB(166, 185, 211));
    RECT badge{bounds.right - s(216), s(23), bounds.right - s(24), s(53)};
    ui::Panel(dc, badge, RGB(35, 54, 77), RGB(65, 85, 109), s(8));
    theme_.Text(dc, badge, EraseEngine::Enabled() ? L"HARDWARE ERASE BUILD" : L"SAFE / TEST MODE", theme_.small,
                RGB(187, 211, 245), DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    ui::Fill(dc, {0, s(76), s(320), bounds.bottom - s(38)}, ui::surface);
    theme_.Text(dc, theme_.Rect(24, 91, 270, 22), L"PHYSICAL DISKS", theme_.small, ui::muted);
    const bool selected = selectedIndex_ < disks_.size();
    const auto* disk = selected ? &disks_[selectedIndex_] : nullptr;
    theme_.Text(dc, {s(332), s(96), bounds.right - s(24), s(129)},
        disk ? (disk->identity.model.empty() ? L"Unknown model" : disk->identity.model) : L"Select a physical disk", theme_.heading);
    const auto subtitle = disk ? L"PhysicalDrive" + std::to_wstring(disk->diskNumber) + L"   /   " +
        DescribeTransport(*disk) + L"   /   " + FormatCapacity(disk->identity.capacityBytes) +
        (disk->supported ? L"" : (disk->readable ? L"   /   Read-only (no erase)" : L"   /   Unsupported")) :
        L"Choose a drive on the left to inspect its health and available tools.";
    theme_.Text(dc, {s(332), s(132), bounds.right - s(24), s(156)}, subtitle, theme_.body, ui::muted);
    const int cardWidth = (bounds.right - s(332 + 24 + 36)) / 4;
    const bool healthAvailable = disk && (disk->supported || disk->health.overall != HealthState::Unknown ||
        disk->health.powerOnHours.has_value() || disk->health.hostWritesTb.has_value());
    const auto healthColor = healthAvailable && disk->health.overall == HealthState::Good ? ui::green :
        (healthAvailable && disk->health.overall == HealthState::Critical ? ui::red :
        (healthAvailable && disk->health.overall == HealthState::Warning ? ui::amber : ui::muted));
    const std::wstring health = healthAvailable ? ToString(disk->health.overall) : L"Unknown";
    const std::wstring writes = healthAvailable && disk->health.hostWritesTb ?
        FormatDecimal(*disk->health.hostWritesTb, 1) + L" TB" : L"—";
    const std::wstring days = healthAvailable && disk->health.powerOnHours ?
        FormatDecimal(static_cast<long double>(*disk->health.powerOnHours) / 24.0L, 1) + L" d" : L"—";
    std::optional<std::uint64_t> errors;
    std::wstring errorSource = L"Not reported";
    if (healthAvailable) {
        if (disk->identity.interfaceType == InterfaceType::Nvme) {
            errors = disk->health.mediaErrors;
            errorSource = L"NVMe media/data integrity";
        } else if (disk->identity.interfaceType == InterfaceType::Ata) {
            errors = disk->health.uncorrectableErrors;
            errorSource = L"SMART 198 · uncorrectable";
        }
    }
    const std::wstring labels[]{L"HEALTH", L"HOST WRITES", L"POWER-ON DAYS", L"MEDIA / DATA ERRORS"};
    const std::wstring values[]{health, writes, days, errors ? std::to_wstring(*errors) : L"—"};
    const std::wstring notes[]{L"Device reported", L"Lifetime total", L"Power-on hours / 24", errorSource};
    const COLORREF errorColor = !errors ? ui::muted : (*errors == 0 ? ui::green : ui::red);
    for (int i = 0; i < 4; ++i) {
        const int x = s(332) + i * (cardWidth + s(12));
        theme_.Card(dc, {x, s(176), x + cardWidth, s(270)}, labels[i], values[i], notes[i],
                    i == 0 ? healthColor : (i == 3 ? errorColor : ui::ink));
    }
    RECT report{s(332), s(290), bounds.right - s(24), bounds.bottom - s(109)};
    ui::Panel(dc, report, ui::surface, ui::border, s(8));
    theme_.Text(dc, {s(348), s(296), bounds.right - s(40), s(320)}, L"DEVICE REPORT  /  SMART, endurance & erase capabilities", theme_.small, ui::muted);
    theme_.Text(dc, {s(332), bounds.bottom - s(86), bounds.right - s(544), bounds.bottom - s(48)},
        L"Physical disk access · no drive letter required", theme_.small, ui::muted);
}

void MainWindow::DrawDisk(const DRAWITEMSTRUCT& item) {
    if (item.itemID == static_cast<UINT>(-1) || item.itemID >= disks_.size()) return;
    const auto& disk = disks_[item.itemID];
    const auto s = [this](int v) { return theme_.S(v); };
    ui::Fill(item.hDC, item.rcItem, ui::surface);
    RECT card = item.rcItem; InflateRect(&card, -s(2), -s(5));
    const bool selected = (item.itemState & ODS_SELECTED) != 0;
    ui::Panel(item.hDC, card, selected ? RGB(235, 242, 255) : ui::surface,
              selected ? RGB(151, 182, 233) : ui::border, s(8));
    const int x = card.left + s(14), right = card.right - s(12), y = card.top;
    theme_.Text(item.hDC, {x, y + s(8), right, y + s(27)},
        L"DISK " + std::to_wstring(disk.diskNumber) + L"   /   " + DescribeTransport(disk), theme_.small,
        selected ? ui::blue : ui::muted);
    theme_.Text(item.hDC, {x, y + s(30), right, y + s(53)},
        disk.identity.model.empty() ? L"Unknown model" : disk.identity.model, theme_.body);
    const std::wstring scopeBadge = disk.supported ? ToString(disk.health.overall)
        : (disk.readable ? L"Read-only (no erase)" : L"Unsupported");
    theme_.Text(item.hDC, {x, y + s(59), right, y + s(81)},
        FormatCapacity(disk.identity.capacityBytes) + L"   ·   " + scopeBadge,
        theme_.small, disk.supported && disk.health.overall == HealthState::Good ? ui::green
            : (disk.readable && !disk.supported ? ui::blue : ui::muted));
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
        InflateRect(&card, -s(4), -s(4)); DrawFocusRect(item.hDC, &card);
    }
}

void MainWindow::Refresh() {
    EnableWindow(refreshButton_, FALSE);
    EnableWindow(planButton_, FALSE);
    EnableWindow(readTestButton_, FALSE);
    SetWindowTextW(status_, L"Reading physical-drive metadata...");
    SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    disks_ = DeviceEnumerator::Enumerate(database_, logger_);
    selectedIndex_ = std::numeric_limits<std::size_t>::max();
    PopulateDiskList();
    InvalidateRect(window_, nullptr, TRUE);
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    EnableWindow(refreshButton_, TRUE);
    SetWindowTextW(status_, (std::to_wstring(disks_.size()) + L" physical disk(s); " +
        (EraseEngine::Enabled() ? L"select a drive explicitly" : L"SAFE/TEST MODE")).c_str());
}

void MainWindow::PopulateDiskList() {
    SendMessageW(diskList_, LB_RESETCONTENT, 0, 0);
    for (const auto& disk : disks_) {
        std::wstring label = L"Disk " + std::to_wstring(disk.diskNumber) + L"  |  " +
                             (disk.identity.model.empty() ? L"Unknown" : disk.identity.model) + L"  |  " +
                             DescribeTransport(disk);
        if (disk.identity.capacityBytes != 0) label += L"  |  " + FormatCapacity(disk.identity.capacityBytes);
        if (disk.supported) label += L"  |  " + ToString(disk.health.overall);
        else if (disk.readable) label += L"  |  Read-only";
        SendMessageW(diskList_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
    }
    if (disks_.empty()) {
        SetWindowTextW(details_, L"No physical disks could be opened.\r\n\r\nRun as administrator and check the log.");
        EnableWindow(planButton_, FALSE);
    } else {
        SetWindowTextW(details_, L"Select a physical disk from the list. No drive is selected automatically.\r\n\r\n"
                                 L"Supported SATA/NVMe SSDs allow full diagnostics, Linear Read, and Hardware Erase.\r\n"
                                 L"Other disks (USB, HDD, RAID, virtual) open in read-only mode: Linear Read is available, Hardware Erase is disabled.");
        EnableWindow(planButton_, FALSE);
    }
}

void MainWindow::SelectDisk(const std::size_t index) {
    if (index >= disks_.size()) return;
    selectedIndex_ = index;
    UpdateDetails();
}

void MainWindow::UpdateDetails() {
    if (selectedIndex_ >= disks_.size()) return;
    const auto& disk = disks_[selectedIndex_];
    const std::wstring text = BuildDiskDetails(disk, EraseEngine::Enabled());
    SetWindowTextW(details_, text.c_str());
    InvalidateRect(window_, nullptr, FALSE);
    const auto& caps = disk.eraseCapabilities;
    const bool anyMethod = HasSupportedEraseMethod(caps, disk.identity.interfaceType);
    const bool canErase = !eraseRunning_ && !outcomeUncertain_ && disk.supported &&
                          !disk.removable && disk.solidStateConfirmed &&
                          disk.protocolIdentityConfirmed && anyMethod;
    EnableWindow(planButton_, canErase);
    EnableWindow(readTestButton_, !eraseRunning_ && !benchmarkOpen_ && !outcomeUncertain_ &&
        CanLinearReadDisk(disk));
}

void MainWindow::StartReadBenchmark() {
    if (eraseRunning_ || benchmarkOpen_ || outcomeUncertain_ || selectedIndex_ >= disks_.size()) return;
    if (!CanLinearReadDisk(disks_[selectedIndex_])) return;
    benchmarkOpen_ = true;
    ShowReadBenchmark(window_, instance_, disks_[selectedIndex_], logger_);
    benchmarkOpen_ = false;
    UpdateDetails();
}

void MainWindow::StartErase() {
    if (eraseRunning_ || benchmarkOpen_ || outcomeUncertain_ || selectedIndex_ >= disks_.size()) {
        logger_.Write(L"[UI] StartErase ignored due to UI state guard.");
        logger_.Write(L"================================================================");
        return;
    }
    const auto& selectedDisk = disks_[selectedIndex_];
    logger_.Write(L"[UI] Selected disk snapshot at Erase button press:");
    logger_.WriteSnapshot(selectedDisk);
    if (!selectedDisk.supported || selectedDisk.removable || !selectedDisk.solidStateConfirmed ||
        !selectedDisk.protocolIdentityConfirmed) {
        logger_.Write(L"[UI] StartErase blocked: selected disk is read-only / unsupported for hardware erase.");
        logger_.Write(L"================================================================");
        return;
    }
    EraseRequest request;
    if (!ConfirmErase(window_, instance_, selectedDisk, request, logger_)) {
        logger_.Write(L"[UI] StartErase ended without launching worker (confirmation not completed).");
        logger_.Write(L"================================================================");
        return;
    }
    eraseRunning_ = true;
    for (const HWND control : {diskList_, refreshButton_, planButton_, readTestButton_}) EnableWindow(control, FALSE);
    SetWindowTextW(status_, L"Checking drive identity and protected volumes...");
    logger_.Write(L"[UI] Launching erase worker thread for PhysicalDrive" + std::to_wstring(request.selected.diskNumber) +
                  L", method=" + ToString(request.method));
    try {
        eraseWorker_ = std::thread([this, request = std::move(request)]() mutable {
            auto result = EraseEngine::Run(request, logger_, [this](const std::wstring& status) {
                {
                    std::lock_guard lock(operationMutex_);
                    operationStatus_ = status;
                }
                PostMessageW(window_, kEraseProgressMessage, 0, 0);
            });
            if (!request.recoveryPassword.empty())
                SecureZeroMemory(request.recoveryPassword.data(), request.recoveryPassword.size() * sizeof(wchar_t));
            {
                std::lock_guard lock(operationMutex_);
                operationResult_ = std::move(result);
            }
            PostMessageW(window_, kEraseFinishedMessage, 0, 0);
        });
    } catch (const std::exception& ex) {
        eraseRunning_ = false;
        for (const HWND control : {diskList_, refreshButton_}) EnableWindow(control, TRUE);
        UpdateDetails();
        SetWindowTextW(status_, L"Cannot start erase worker. No command submitted.");
        logger_.Write(L"[UI] Failed to start erase worker thread (" + Utf8ToWide(ex.what()) + L"). No command submitted.");
        logger_.Write(L"================================================================");
    }
}

void MainWindow::FinishErase() {
    if (eraseWorker_.joinable()) eraseWorker_.join();
    EraseResult result;
    {
        std::lock_guard lock(operationMutex_);
        result = operationResult_;
    }
    eraseRunning_ = false;
    outcomeUncertain_ = result.commandMayBeRunning || result.recoveryRequired;
    EnableWindow(diskList_, TRUE);
    EnableWindow(refreshButton_, TRUE);
    logger_.Write(L"[UI] FinishErase: succeeded=" + std::to_wstring(result.succeeded ? 1 : 0) +
                  L", commandMayBeRunning=" + std::to_wstring(result.commandMayBeRunning ? 1 : 0) +
                  L", recoveryRequired=" + std::to_wstring(result.recoveryRequired ? 1 : 0) +
                  L", outcomeUncertain=" + std::to_wstring(outcomeUncertain_ ? 1 : 0));
    logger_.Write(L"[UI] Final erase message: " + result.message);
    logger_.Write(L"================================================================");
    std::wstring dialogText = result.message;
    if (!logger_.Path().empty()) {
        dialogText += L"\r\n\r\nDiagnostic log:\r\n" + logger_.Path().wstring();
    }
    MessageBoxW(window_, dialogText.c_str(), L"SSDWarden hardware erase result",
                MB_OK | (result.succeeded ? MB_ICONINFORMATION : MB_ICONWARNING));
    if (outcomeUncertain_) {
        EnableWindow(planButton_, FALSE);
        EnableWindow(readTestButton_, FALSE);
        SetWindowTextW(status_, L"Completion/recovery requires attention. Further erase operations are blocked in this session.");
    } else {
        Refresh();
        SetWindowTextW(status_, result.succeeded ? L"Hardware erase completed; select a drive to inspect."
                                               : L"Erase was blocked or failed. See the diagnostic log.");
    }
}

void MainWindow::PlanEraseInTestMode() {
    if (selectedIndex_ >= disks_.size()) {
        logger_.Write(L"[UI] PlanEraseInTestMode ignored: no disk selected.");
        logger_.Write(L"================================================================");
        return;
    }
    const auto& disk = disks_[selectedIndex_];
    logger_.WriteSnapshot(disk);
    if (!disk.supported) {
        logger_.Write(L"[UI] PlanEraseInTestMode blocked: disk is read-only / unsupported.");
        logger_.Write(L"================================================================");
        return;
    }
    if (!disk.eraseCapabilities.recommended.has_value()) {
        const std::wstring message = L"No default full-clear method is advertised. Crypto erase is a manual option "
            L"in the erase-enabled build; it does not guarantee performance recovery. No command submitted.";
        logger_.Write(message);
        logger_.Write(L"================================================================");
        MessageBoxW(window_, message.c_str(), L"SSDWarden Safe/Test Mode", MB_OK | MB_ICONINFORMATION);
        return;
    }

    logger_.Write(L"TEST MODE");
    logger_.Write(L"Would execute: " + ToString(*disk.eraseCapabilities.recommended));
    logger_.Write(L"Target: PhysicalDrive" + std::to_wstring(disk.diskNumber));
    logger_.Write(L"Model: " + disk.identity.model);
    logger_.Write(L"Serial: " + disk.identity.serial);
    logger_.Write(L"No command submitted.");
    logger_.Write(L"================================================================");

    const std::wstring message = L"TEST MODE\r\n\r\nWould execute:\r\n" +
                                 ToString(*disk.eraseCapabilities.recommended) +
                                 L"\r\n\r\nTarget:\r\nPhysicalDrive" +
                                 std::to_wstring(disk.diskNumber) + L"\r\n" + disk.identity.model +
                                 L"\r\nSerial: " + disk.identity.serial +
                                 L"\r\n\r\nNo command was sent and no data was changed.";
    MessageBoxW(window_, message.c_str(), L"SSDWarden Safe/Test Mode", MB_OK | MB_ICONINFORMATION);
}

}  // namespace ssdw
