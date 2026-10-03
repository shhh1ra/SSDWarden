#include "app/MainWindow.h"

#include "common/DeviceEnumerator.h"
#include "common/Text.h"
#include "endurance/EnduranceDatabase.h"
#include "logging/Logger.h"

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace ssdw {
namespace {

constexpr wchar_t kWindowClassName[] = L"SSDWarden.MainWindow";
constexpr UINT kRefreshMessage = WM_APP + 1;
constexpr int kDiskListId = 1001;
constexpr int kRefreshButtonId = 1002;
constexpr int kPlanButtonId = 1003;

std::wstring OptionalUnsigned(const std::optional<std::uint64_t>& value) {
    return value.has_value() ? std::to_wstring(*value) : L"Unknown";
}

std::wstring OptionalPercent(const std::optional<unsigned int>& value) {
    return value.has_value() ? std::to_wstring(*value) + L"%" : L"Unknown";
}

std::wstring YesNo(const bool value) {
    return value ? L"Yes" : L"No";
}

std::wstring EstimatedSeconds(const std::optional<std::uint32_t>& value) {
    return value.has_value() ? std::to_wstring(*value) + L" s" : L"Not reported";
}

void AddLine(std::wostringstream& output, const std::wstring_view label, const std::wstring& value) {
    output << std::left << std::setw(27) << label << value << L"\r\n";
}

std::wstring BuildDetails(const DeviceSnapshot& disk) {
    std::wostringstream output;
    output << (disk.identity.model.empty() ? L"Unknown model" : disk.identity.model) << L"\r\n";
    output << L"PhysicalDrive" << disk.diskNumber << L"\r\n\r\n";
    AddLine(output, L"Interface:", ToString(disk.identity.interfaceType));
    AddLine(output, L"Capacity:", disk.identity.capacityBytes == 0
                                      ? L"Unknown"
                                      : FormatCapacity(disk.identity.capacityBytes));
    AddLine(output, L"Firmware:", disk.identity.firmware.empty() ? L"Unknown" : disk.identity.firmware);
    AddLine(output, L"Serial:", disk.identity.serial.empty() ? L"Unknown" : disk.identity.serial);
    AddLine(output, L"Scope:", disk.supported ? L"Supported SSD" : L"Unsupported device");

    if (disk.supported) {
        AddLine(output, L"Temperature:", disk.health.temperatureCelsius.has_value()
                                               ? std::to_wstring(*disk.health.temperatureCelsius) + L" C"
                                               : L"Unknown");
        AddLine(output, L"Power-on hours:", OptionalUnsigned(disk.health.powerOnHours));
        AddLine(output, L"Power cycles:", OptionalUnsigned(disk.health.powerCycles));
        AddLine(output, L"Health:", ToString(disk.health.overall));
        if (disk.identity.interfaceType == InterfaceType::Ata) {
            AddLine(output, L"Reallocated:", OptionalUnsigned(disk.health.reallocated));
            AddLine(output, L"Uncorrectable errors:", OptionalUnsigned(disk.health.uncorrectableErrors));
        } else {
            AddLine(output, L"Critical warning:", disk.health.criticalWarning.has_value()
                                                     ? L"0x" + [&] {
                                                           wchar_t value[16]{};
                                                           swprintf_s(value, L"%02X", *disk.health.criticalWarning);
                                                           return std::wstring(value);
                                                       }()
                                                     : L"Unknown");
            AddLine(output, L"Available spare:", OptionalPercent(disk.health.availableSpare));
            AddLine(output, L"Spare threshold:", OptionalPercent(disk.health.availableSpareThreshold));
            AddLine(output, L"Percentage used:", OptionalPercent(disk.health.percentageUsed));
            AddLine(output, L"Data units read:", disk.health.dataUnitsRead.empty()
                                                 ? L"Unknown" : disk.health.dataUnitsRead);
            AddLine(output, L"Data units written:", disk.health.dataUnitsWritten.empty()
                                                    ? L"Unknown" : disk.health.dataUnitsWritten);
            AddLine(output, L"Host read commands:", disk.health.hostReadCommands.empty()
                                                    ? L"Unknown" : disk.health.hostReadCommands);
            AddLine(output, L"Host write commands:", disk.health.hostWriteCommands.empty()
                                                     ? L"Unknown" : disk.health.hostWriteCommands);
            AddLine(output, L"Controller busy (min):", disk.health.controllerBusyMinutes.empty()
                                                        ? L"Unknown" : disk.health.controllerBusyMinutes);
            AddLine(output, L"Unsafe shutdowns:", disk.health.unsafeShutdowns.empty()
                                                  ? L"Unknown" : disk.health.unsafeShutdowns);
            AddLine(output, L"Media errors:", OptionalUnsigned(disk.health.mediaErrors));
            AddLine(output, L"Error log entries:", disk.health.errorLogEntries.empty()
                                                   ? L"Unknown" : disk.health.errorLogEntries);
        }
        AddLine(output, L"Host writes:", disk.health.hostWritesTb.has_value()
                                           ? FormatDecimal(*disk.health.hostWritesTb, 2) + L" TB"
                                           : L"Unknown");
        output << L"\r\nEndurance database\r\n";
        AddLine(output, L"Manufacturer rated TBW:", disk.endurance.ratedTbw.has_value()
                                                        ? FormatDecimal(*disk.endurance.ratedTbw, 1) + L" TBW"
                                                        : L"Unknown");
        AddLine(output, L"Database match:", ToString(disk.endurance.confidence));
        if (disk.endurance.ratedTbw.has_value() && disk.health.hostWritesTb.has_value() &&
            *disk.endurance.ratedTbw > 0) {
            AddLine(output, L"Rated endurance used:",
                    FormatDecimal(*disk.health.hostWritesTb / *disk.endurance.ratedTbw * 100.0L, 1) + L"%");
        } else {
            AddLine(output, L"Rated endurance used:", L"Unknown");
        }

        output << L"\r\nHardware erase capabilities (read-only)\r\n";
        if (disk.identity.interfaceType == InterfaceType::Ata) {
            AddLine(output, L"ATA Sanitize Block Erase:", ToString(disk.eraseCapabilities.ataSanitizeBlockErase));
            AddLine(output, L"ATA Crypto Scramble:", ToString(disk.eraseCapabilities.ataSanitizeCryptoScramble));
            AddLine(output, L"ATA Sanitize Overwrite:", ToString(disk.eraseCapabilities.ataSanitizeOverwrite));
            AddLine(output, L"ATA Secure Erase:", ToString(disk.eraseCapabilities.ataSecurityErase));
            AddLine(output, L"Enhanced Secure Erase:", ToString(disk.eraseCapabilities.ataEnhancedSecurityErase));

            output << L"\r\nATA Security controller state\r\n";
            const auto& security = disk.controllerState.ataSecurity;
            if (security.reported) {
                AddLine(output, L"Security feature supported:", YesNo(security.supported));
                AddLine(output, L"Security enabled:", YesNo(security.enabled));
                AddLine(output, L"Security locked:", YesNo(security.locked));
                AddLine(output, L"Security frozen:", YesNo(security.frozen));
                AddLine(output, L"Password attempts expired:", YesNo(security.countExpired));
                AddLine(output, L"Security level:",
                        security.maximumSecurityLevel ? L"Maximum" : L"High");
            } else {
                AddLine(output, L"Security state:", L"Unknown");
            }
        } else {
            AddLine(output, L"NVMe Sanitize Block Erase:", ToString(disk.eraseCapabilities.nvmeSanitizeBlockErase));
            AddLine(output, L"NVMe Sanitize Crypto Erase:", ToString(disk.eraseCapabilities.nvmeSanitizeCryptoErase));
            AddLine(output, L"NVMe Sanitize Overwrite:", ToString(disk.eraseCapabilities.nvmeSanitizeOverwrite));
            AddLine(output, L"NVMe Format Secure Erase:", ToString(disk.eraseCapabilities.nvmeFormatSecureErase));

            output << L"\r\nNVMe controller scope\r\n";
            const auto& formatScope = disk.controllerState.nvmeFormatScope;
            if (formatScope.reported) {
                AddLine(output, L"Namespaces:", std::to_wstring(formatScope.namespaceCount));
                AddLine(output, L"Format affects all namespaces:",
                        YesNo(formatScope.formatAppliesToAllNamespaces));
                AddLine(output, L"Secure erase affects all NS:",
                        YesNo(formatScope.secureEraseAppliesToAllNamespaces));
                AddLine(output, L"Format crypto erase:",
                        YesNo(formatScope.cryptographicEraseSupported));
                AddLine(output, L"Format NSID FFFFFFFFh:",
                        YesNo(formatScope.formatAllNamespacesIdentifierSupported));
            }

            output << L"\r\nNVMe Sanitize Status Log\r\n";
            const auto& sanitize = disk.controllerState.nvmeSanitize;
            if (sanitize.available) {
                AddLine(output, L"Last/current state:", ToString(sanitize.state));
                AddLine(output, L"Real device progress:", sanitize.progressPercent.has_value()
                                                               ? FormatDecimal(*sanitize.progressPercent, 2) + L"%"
                                                               : L"Not applicable / unavailable");
                AddLine(output, L"Global data erased flag:", YesNo(sanitize.globalDataErased));
                AddLine(output, L"Completed overwrite passes:",
                        std::to_wstring(sanitize.overwritePassesCompleted));
                AddLine(output, L"Estimated overwrite time:",
                        EstimatedSeconds(sanitize.estimatedOverwriteSeconds));
                AddLine(output, L"Estimated block erase time:",
                        EstimatedSeconds(sanitize.estimatedBlockEraseSeconds));
                AddLine(output, L"Estimated crypto erase time:",
                        EstimatedSeconds(sanitize.estimatedCryptoEraseSeconds));
            } else {
                AddLine(output, L"Sanitize status:", L"Unavailable / not supported");
            }
        }
        AddLine(output, L"Recommended:", disk.eraseCapabilities.recommended.has_value()
                                              ? ToString(*disk.eraseCapabilities.recommended)
                                              : L"No supported hardware erase method found");
    }

    if (!disk.health.smartAttributes.empty()) {
        output << L"\r\nRaw ATA SMART attributes\r\n";
        output << L"ID   Current   Worst   Threshold   Raw\r\n";
        for (const auto& attribute : disk.health.smartAttributes) {
            output << std::right << std::setw(3) << static_cast<unsigned int>(attribute.id) << L"  "
                   << std::setw(7) << static_cast<unsigned int>(attribute.current) << L"  "
                   << std::setw(6) << static_cast<unsigned int>(attribute.worst) << L"  ";
            if (attribute.threshold.has_value()) output << std::setw(9) << static_cast<unsigned int>(*attribute.threshold);
            else output << std::setw(9) << L"-";
            output << L"   " << attribute.raw << L"\r\n";
        }
    }

    if (!disk.diagnostics.empty()) {
        output << L"\r\nDiagnostics\r\n";
        for (const auto& diagnostic : disk.diagnostics) output << L"- " << diagnostic << L"\r\n";
    }
    output << L"\r\nSAFE/TEST MODE: this build cannot submit an erase command.\r\n";
    return output.str();
}

}  // namespace

MainWindow::MainWindow(HINSTANCE instance, EnduranceDatabase& database, Logger& logger)
    : instance_(instance), database_(database), logger_(logger) {}

bool MainWindow::RegisterWindowClass() {
    WNDCLASSEXW windowClass{};
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW;
    windowClass.lpfnWndProc = WindowProcedure;
    windowClass.hInstance = instance_;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    windowClass.lpszClassName = kWindowClassName;
    return RegisterClassExW(&windowClass) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
}

bool MainWindow::Create(const int showCommand) {
    if (!RegisterWindowClass()) return false;
    window_ = CreateWindowExW(0, kWindowClassName, L"SSDWarden — Read-only MVP",
                              WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
                              1040, 720, nullptr, nullptr, instance_, this);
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
            PostMessageW(window_, kRefreshMessage, 0, 0);
            return 0;
        case WM_SIZE:
            LayoutControls(LOWORD(lParam), HIWORD(lParam));
            return 0;
        case WM_COMMAND:
            if (LOWORD(wParam) == kDiskListId && HIWORD(wParam) == LBN_SELCHANGE) {
                const LRESULT selection = SendMessageW(diskList_, LB_GETCURSEL, 0, 0);
                if (selection != LB_ERR) SelectDisk(static_cast<std::size_t>(selection));
            } else if (LOWORD(wParam) == kRefreshButtonId) {
                Refresh();
            } else if (LOWORD(wParam) == kPlanButtonId) {
                PlanEraseInTestMode();
            }
            return 0;
        case kRefreshMessage:
            Refresh();
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(window_, message, wParam, lParam);
    }
}

void MainWindow::CreateControls() {
    font_ = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    diskList_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", nullptr,
                                WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                                0, 0, 0, 0, window_, reinterpret_cast<HMENU>(kDiskListId), instance_, nullptr);
    details_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", nullptr,
                               WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_LEFT | ES_MULTILINE |
                                   ES_AUTOVSCROLL | ES_READONLY,
                               0, 0, 0, 0, window_, nullptr, instance_, nullptr);
    status_ = CreateWindowExW(0, L"STATIC", L"Starting...", WS_CHILD | WS_VISIBLE | SS_LEFT,
                              0, 0, 0, 0, window_, nullptr, instance_, nullptr);
    refreshButton_ = CreateWindowExW(0, L"BUTTON", L"Refresh", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                     0, 0, 0, 0, window_, reinterpret_cast<HMENU>(kRefreshButtonId), instance_, nullptr);
    planButton_ = CreateWindowExW(0, L"BUTTON", L"PLAN ERASE (TEST MODE)",
                                  WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0, 0, 0,
                                  window_, reinterpret_cast<HMENU>(kPlanButtonId), instance_, nullptr);
    for (const HWND control : {diskList_, details_, status_, refreshButton_, planButton_}) {
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    }
}

void MainWindow::LayoutControls(const int width, const int height) {
    constexpr int margin = 12;
    constexpr int gap = 10;
    constexpr int leftWidth = 310;
    constexpr int buttonHeight = 32;
    constexpr int statusHeight = 22;
    const int contentBottom = std::max(margin, height - margin - buttonHeight - gap - statusHeight);
    MoveWindow(diskList_, margin, margin, leftWidth, contentBottom - margin, TRUE);
    MoveWindow(details_, margin + leftWidth + gap, margin,
               std::max(0, width - (margin * 2 + leftWidth + gap)), contentBottom - margin, TRUE);
    MoveWindow(status_, margin, contentBottom + gap,
               std::max(0, width - margin * 2 - 390), statusHeight, TRUE);
    MoveWindow(refreshButton_, std::max(margin, width - margin - 370), contentBottom + gap,
               100, buttonHeight, TRUE);
    MoveWindow(planButton_, std::max(margin, width - margin - 260), contentBottom + gap,
               260, buttonHeight, TRUE);
}

void MainWindow::Refresh() {
    EnableWindow(refreshButton_, FALSE);
    EnableWindow(planButton_, FALSE);
    SetWindowTextW(status_, L"Reading physical-drive metadata...");
    SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    disks_ = DeviceEnumerator::Enumerate(database_, logger_);
    selectedIndex_ = 0;
    PopulateDiskList();
    SetCursor(LoadCursorW(nullptr, IDC_ARROW));
    EnableWindow(refreshButton_, TRUE);
    SetWindowTextW(status_, (std::to_wstring(disks_.size()) + L" physical disk(s); SAFE/TEST MODE").c_str());
}

void MainWindow::PopulateDiskList() {
    SendMessageW(diskList_, LB_RESETCONTENT, 0, 0);
    for (const auto& disk : disks_) {
        std::wstring label = L"Disk " + std::to_wstring(disk.diskNumber) + L"  |  " +
                             (disk.identity.model.empty() ? L"Unknown" : disk.identity.model) + L"  |  " +
                             ToString(disk.identity.interfaceType);
        if (disk.identity.capacityBytes != 0) label += L"  |  " + FormatCapacity(disk.identity.capacityBytes);
        if (disk.supported) label += L"  |  " + ToString(disk.health.overall);
        SendMessageW(diskList_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
    }
    if (!disks_.empty()) {
        SendMessageW(diskList_, LB_SETCURSEL, 0, 0);
        SelectDisk(0);
    } else {
        SetWindowTextW(details_, L"No physical disks could be opened.\r\n\r\nRun as administrator and check the log.");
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
    const std::wstring text = BuildDetails(disk);
    SetWindowTextW(details_, text.c_str());
    EnableWindow(planButton_, disk.supported && disk.eraseCapabilities.recommended.has_value());
}

void MainWindow::PlanEraseInTestMode() {
    if (selectedIndex_ >= disks_.size()) return;
    const auto& disk = disks_[selectedIndex_];
    if (!disk.supported || !disk.eraseCapabilities.recommended.has_value()) return;

    logger_.Write(L"TEST MODE");
    logger_.Write(L"Would execute: " + ToString(*disk.eraseCapabilities.recommended));
    logger_.Write(L"Target: PhysicalDrive" + std::to_wstring(disk.diskNumber));
    logger_.Write(L"Model: " + disk.identity.model);
    logger_.Write(L"Serial: " + disk.identity.serial);
    logger_.Write(L"No command submitted.");

    const std::wstring message = L"TEST MODE\r\n\r\nWould execute:\r\n" +
                                 ToString(*disk.eraseCapabilities.recommended) +
                                 L"\r\n\r\nTarget:\r\nPhysicalDrive" +
                                 std::to_wstring(disk.diskNumber) + L"\r\n" + disk.identity.model +
                                 L"\r\nSerial: " + disk.identity.serial +
                                 L"\r\n\r\nNo command was sent and no data was changed.";
    MessageBoxW(window_, message.c_str(), L"SSDWarden Safe/Test Mode", MB_OK | MB_ICONINFORMATION);
}

}  // namespace ssdw
