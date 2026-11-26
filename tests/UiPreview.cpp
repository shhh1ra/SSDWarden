// Visual QA harness. No physical-device backend or EraseEngine implementation
// is linked into this executable. All disks/results are synthetic.
#include "app/MainWindow.h"
#include "app/ReadBenchmarkDialog.h"
#include "app/EraseDialog.h"
#include "common/DeviceEnumerator.h"
#include "endurance/EnduranceDatabase.h"
#include "benchmark/LinearReadDisk.h"
#include "logging/Logger.h"

#include <commctrl.h>
#include <winioctl.h>
#include <algorithm>
#include <cmath>

namespace {
ssdw::DeviceSnapshot Sample(bool sata) {
    using namespace ssdw;
    DeviceSnapshot disk;
    disk.diskNumber = sata ? 0 : 1;
    disk.supported = disk.solidStateConfirmed = disk.protocolIdentityConfirmed = true;
    disk.readable = disk.descriptorValid = true;
    disk.busType = sata ? BusTypeSata : BusTypeNvme;
    disk.identity.model = sata ? L"Sample SATA SSD 500 GB" : L"Sample NVMe SSD 1 TB";
    disk.identity.serial = sata ? L"PREVIEW-SATA-0001" : L"PREVIEW-NVME-0002";
    disk.identity.firmware = L"DEMO1.0";
    disk.identity.capacityBytes = sata ? 500000000000ull : 1000000000000ull;
    disk.identity.interfaceType = sata ? InterfaceType::Ata : InterfaceType::Nvme;
    disk.descriptorIdentity = disk.identity;
    disk.health.overall = HealthState::Good;
    disk.health.temperatureCelsius = sata ? 29 : 34;
    disk.health.powerOnHours = 31713;
    disk.health.powerCycles = 230;
    disk.health.hostWritesTb = 152.98L;
    disk.health.percentageUsed = 20;
    disk.health.mediaErrors = 0;
    disk.health.availableSpare = 100;
    disk.eraseCapabilities.ataSanitizeBlockErase = SupportState::Supported;
    disk.eraseCapabilities.ataSecurityErase = SupportState::Supported;
    disk.eraseCapabilities.nvmeSanitizeBlockErase = SupportState::Supported;
    disk.eraseCapabilities.nvmeFormatSecureErase = SupportState::Supported;
    disk.eraseCapabilities.recommended = sata ? EraseMethod::AtaSanitizeBlockErase : EraseMethod::NvmeSanitizeBlockErase;
    disk.diagnostics.push_back(L"UI PREVIEW — synthetic data; no physical disk access.");
    return disk;
}

ssdw::DeviceSnapshot SampleReadOnlyUsb() {
    using namespace ssdw;
    DeviceSnapshot disk;
    disk.diskNumber = 2;
    disk.supported = false;
    disk.readable = true;
    disk.descriptorValid = true;
    disk.removable = true;
    disk.busType = BusTypeUsb;
    disk.identity.vendor = L"Sample";
    disk.identity.model = L"Sample USB Flash / External Drive 64 GB";
    disk.identity.firmware = L"1.00";
    disk.identity.capacityBytes = 64000000000ull;
    disk.identity.interfaceType = InterfaceType::Unsupported;
    disk.descriptorIdentity = disk.identity;
    disk.diagnostics.push_back(L"UI PREVIEW — unsupported removable drive: Linear Read enabled, Hardware Erase disabled.");
    return disk;
}
}

namespace ssdw {
std::vector<DeviceSnapshot> DeviceEnumerator::Enumerate(const EnduranceDatabase&, Logger&) {
    return {Sample(true), Sample(false), SampleReadOnlyUsb()};
}
EraseResult EraseEngine::Run(const EraseRequest&, Logger&, const EraseProgress&) {
    return {false, false, false, L"UI preview only. No erase backend is linked."};
}
ReadTestResult ReadPhysicalDiskLinear(const DeviceSnapshot& disk, std::uint32_t,
    const std::atomic<bool>& stop, Logger&, const ReadTestObserver& observer) {
    ReadTestResult result;
    auto& p = result.progress;
    p.totalBytes = disk.identity.capacityBytes;
    p.minimumMbps = 10000;
    for (unsigned i = 1; i <= 160; ++i) {
        if (stop.load()) { result.state = ReadTestState::Stopped; result.message = L"Simulated preview stopped."; return result; }
        p.completedBytes = p.totalBytes / 160 * i;
        p.currentMbps = 1450 + 170 * std::sin(i * 0.17) - i * 1.8;
        p.averageMbps = 1380;
        p.minimumMbps = std::min(p.minimumMbps, p.currentMbps);
        p.maximumMbps = std::max(p.maximumMbps, p.currentMbps);
        p.elapsedSeconds = i * 1.2;
        p.points.push_back({p.completedBytes, p.currentMbps});
        observer(p); Sleep(32);
    }
    result.state = ReadTestState::Completed;
    result.message = L"UI PREVIEW — simulated read completed. No disk was opened.";
    return result;
}
}

int APIENTRY wWinMain(HINSTANCE instance, HINSTANCE, wchar_t* command, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    ssdw::Logger logger;
    if (std::wstring_view(command) == L"--benchmark") {
        ssdw::ShowReadBenchmark(nullptr, instance, Sample(false), logger); return 0;
    }
    if (std::wstring_view(command) == L"--erase") {
        ssdw::EraseRequest request;
        ssdw::ConfirmErase(nullptr, instance, Sample(true), request, logger);
        if (!request.recoveryPassword.empty()) SecureZeroMemory(request.recoveryPassword.data(), request.recoveryPassword.size() * sizeof(wchar_t));
        return 0;
    }
    ssdw::EnduranceDatabase database;
    ssdw::MainWindow window(instance, database, logger);
    if (!window.Create(show)) return 1;
    SetWindowTextW(window.Handle(), L"SSDWarden — UI preview / synthetic disks only");
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(window.Handle(), &message)) { TranslateMessage(&message); DispatchMessageW(&message); }
    }
    return static_cast<int>(message.wParam);
}
