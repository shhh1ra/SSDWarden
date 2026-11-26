// This executable deliberately does NOT link EraseSafety.cpp,
// WinStorageUtils.cpp, AtaDevice.cpp or NvmeDevice.cpp. All device entry points
// below are fakes. It cannot dispatch a command to a physical drive.
#include "erase/EraseEngine.h"
#include "erase/EraseSafety.h"
#include "logging/Logger.h"
#include "nvme/NvmeDevice.h"

#include <ntddscsi.h>
#include <nvme.h>

#include <cstring>
#include <iostream>
#include <fstream>
#include <vector>

namespace {
struct FakePlatform {
    ssdw::DeviceSnapshot disk;
    int opens = 0;
    int inspections = 0;
    int locks = 0;
    int dispatches = 0;
    int destructive = 0;
    int failOpcode = -1;
    int changeIdentityAt = -1;
    bool denyLocks = false;
    bool frozen = false;
    bool busy = false;
    bool ataStarted = false;
    bool ataCompleted = true;
    bool securityEnabled = false;
    bool setMutatesOnFailure = false;
    bool nvmeStarted = false;
    bool nvmeError = false;
    unsigned nvmeReturnStatus = STORAGE_PROTOCOL_STATUS_SUCCESS;
    bool nvmeProgressFirst = false;
    bool nvmeStatusReadFails = false;
    bool wrongSanitizeCompletion = false;
    bool badNamespace = false;
    bool pe = true;
    unsigned nvmePolls = 0;
    unsigned nvmeDword10 = 0;
    ULONGLONG tick = 0;
    std::vector<unsigned> commands;
    std::vector<unsigned> passwordControlWords;
    std::vector<std::wstring> progress;
} fake;
int failures = 0;
void Check(bool value, const char* message) { if (!value) { ++failures; std::cerr << "FAIL: " << message << '\n'; } }

ssdw::EraseRequest Reset(ssdw::EraseMethod method = ssdw::EraseMethod::AtaSanitizeBlockErase) {
    using namespace ssdw;
    fake = {};
    auto& disk = fake.disk;
    disk.diskNumber = 8;
    disk.supported = disk.solidStateConfirmed = disk.protocolIdentityConfirmed = true;
    disk.identity = {L"fixture", L"fixture model", L"", L"fixture serial", L"1", 1048576, InterfaceType::Ata};
    disk.controllerState.ataSecurity.reported = true;
    auto& c = disk.eraseCapabilities;
    c.ataSanitizeBlockErase = c.ataSanitizeCryptoScramble = c.ataSanitizeOverwrite = SupportState::Supported;
    c.ataSecurityErase = c.ataEnhancedSecurityErase = SupportState::Supported;
    c.nvmeSanitizeBlockErase = c.nvmeSanitizeCryptoErase = c.nvmeSanitizeOverwrite = c.nvmeFormatSecureErase = SupportState::Supported;
    if (method == EraseMethod::NvmeSanitizeBlockErase || method == EraseMethod::NvmeSanitizeCryptoErase ||
        method == EraseMethod::NvmeSanitizeOverwrite || method == EraseMethod::NvmeFormatSecureErase) {
        disk.identity.interfaceType = InterfaceType::Nvme;
        disk.controllerState.nvmeFormatScope.reported = true;
        disk.controllerState.nvmeFormatScope.sharedController = false;
        disk.controllerState.nvmeFormatScope.namespaceCount = 1;
        disk.controllerState.nvmeSanitize.available = true;
    }
    return {disk, method, L"ERASE", L"test-recovery-password"};
}
}

namespace ssdw {
// Fake handle ownership: never closes or opens a real Windows device handle.
UniqueHandle::~UniqueHandle() = default;
UniqueHandle::UniqueHandle(UniqueHandle&& other) noexcept : handle_(other.Release()) {}
UniqueHandle& UniqueHandle::operator=(UniqueHandle&& other) noexcept { handle_ = other.Release(); return *this; }
HANDLE UniqueHandle::Release() noexcept { auto h = handle_; handle_ = INVALID_HANDLE_VALUE; return h; }
void UniqueHandle::Reset(HANDLE h) noexcept { handle_ = h; }
UniqueHandle OpenPhysicalDrive(unsigned, DWORD, DWORD& error) {
    ++fake.opens; error = ERROR_SUCCESS; return UniqueHandle(reinterpret_cast<HANDLE>(0x1234));
}
bool ReinspectEraseTarget(HANDLE, unsigned, DeviceSnapshot& disk, std::wstring&) {
    ++fake.inspections;
    disk = fake.disk;
    disk.controllerState.ataSecurity.enabled = fake.securityEnabled;
    if (fake.inspections == fake.changeIdentityAt) disk.identity.serial += L"SWAPPED";
    return true;
}
bool ProtectAndLockEraseTarget(HANDLE, unsigned, const std::filesystem::path&,
                               std::vector<UniqueHandle>&, std::wstring& error, const EraseSafetyReport&) {
    ++fake.locks;
    if (fake.denyLocks) { error = L"Fixture system/in-use/unknown volume rejected."; return false; }
    return true;
}
bool IsWindowsPe() { return fake.pe; }
ULONGLONG EraseMonitorTick() {
    const auto now = fake.tick;
    fake.tick += fake.wrongSanitizeCompletion ? 86400001ull : 1000ull;
    return now;
}
void EraseMonitorWait(DWORD) {}

BOOL EraseDeviceIoControl(HANDLE, DWORD code, void* input, DWORD, void*, DWORD outputSize, DWORD* returned) {
    ++fake.dispatches;
    *returned = outputSize;
    if (code == IOCTL_ATA_PASS_THROUGH) {
        auto* p = static_cast<ATA_PASS_THROUGH_EX*>(input);
        const unsigned opcode = p->CurrentTaskFile[6];
        const unsigned feature = p->CurrentTaskFile[0];
        fake.commands.push_back(opcode);
        if (p->DataTransferLength) {
            const auto* payload = static_cast<const unsigned char*>(input) + p->DataBufferOffset;
            fake.passwordControlWords.push_back(payload[0]);
            Check((p->AtaFlags & ATA_FLAGS_DATA_OUT) != 0 && p->DataTransferLength == 512 &&
                  p->CurrentTaskFile[1] == 1, "Security password uses one 512-byte PIO data-out payload");
        }
        if (opcode != 0xb4 || feature != 0) ++fake.destructive;
        if (opcode == 0xf1 && fake.setMutatesOnFailure) fake.securityEnabled = true;
        if (static_cast<int>(opcode) == fake.failOpcode && !(opcode == 0xb4 && feature == 0)) {
            SetLastError(ERROR_SEM_TIMEOUT); return FALSE;
        }
        p->CurrentTaskFile[6] = 0x50;
        if (opcode == 0xb4) {
            if (feature != 0) fake.ataStarted = true;
            p->CurrentTaskFile[1] = 0;
            p->PreviousTaskFile[1] = fake.frozen ? 0x20 : (fake.busy ? 0x40 :
                (fake.ataStarted && fake.ataCompleted ? 0x80 : 0));
        } else if (opcode == 0xf1) fake.securityEnabled = true;
        else if (opcode == 0xf4 || opcode == 0xf6) fake.securityEnabled = false;
        return TRUE;
    }
    if (code == IOCTL_STORAGE_PROTOCOL_COMMAND) {
        auto* p = static_cast<STORAGE_PROTOCOL_COMMAND*>(input);
        const auto* command = reinterpret_cast<const NVME_COMMAND*>(p->Command);
        fake.commands.push_back(command->CDW0.OPC);
        ++fake.destructive;
        fake.nvmeStarted = true;
        fake.nvmeDword10 = command->u.GENERAL.CDW10;
        p->ReturnStatus = fake.nvmeReturnStatus;
        p->ErrorCode = fake.nvmeError ? 1 : 0;
        Check(command->NSID == (command->CDW0.OPC == NVME_ADMIN_COMMAND_FORMAT_NVM ? 1u : 0u), "NVMe command scope encoding");
        return TRUE;
    }
    Check(false, "Unexpected device IOCTL");
    return FALSE;
}

bool NvmeDevice::ReadNamespace(HANDLE, std::vector<std::byte>& data, std::wstring& error) {
    if (fake.badNamespace) { error = L"Unproven namespace topology."; return false; }
    data.assign(4096, std::byte{0});
    data[1] = std::byte{8}; // NSZE=2048 sectors * 512 = 1 MiB.
    data[130] = std::byte{9}; // LBAF 0 has 512-byte sectors, no metadata.
    return true;
}
bool NvmeDevice::ReadSanitizeStatus(HANDLE, NvmeSanitizeStatus& status, std::wstring& error) {
    status = {};
    status.available = true;
    if (fake.nvmeStarted) {
        if (fake.nvmeStatusReadFails) { error = L"Fixture device disappeared."; return false; }
        ++fake.nvmePolls;
        status.state = NvmeSanitizeState::Succeeded;
        status.globalDataErased = true;
        status.commandDword10 = fake.wrongSanitizeCompletion ? 999 : fake.nvmeDword10;
        if (fake.nvmeProgressFirst && fake.nvmePolls == 1) {
            status.state = NvmeSanitizeState::InProgress;
            status.progressPercent = 37.0L;
        }
    }
    return true;
}
}

int main() {
    using namespace ssdw;
    Logger logger;
    std::wstring error;
    if (!logger.Open(error)) { std::cerr << "Cannot open fixture operation log\n"; return 1; }
    const auto originalLogPath = logger.Path();
    Check(!logger.Open(error) && !error.empty() && logger.Healthy() && logger.Path() == originalLogPath,
          "Repeated Open preserves the original healthy operation log");
    logger.Write(L"Repeated-open regression check.");
    auto run = [&](const EraseRequest& request) {
        return EraseEngine::Run(request, logger, [](const std::wstring& text) { fake.progress.push_back(text); });
    };

    auto request = Reset(); request.confirmation = L"erase";
    Check(!run(request).succeeded && fake.opens == 0 && fake.dispatches == 0, "No device open before exact confirmation");
    request = Reset(); fake.changeIdentityAt = 1;
    Check(!run(request).succeeded && fake.locks == 0 && fake.dispatches == 0, "Identity mismatch blocks before volume mutation");
    request = Reset(); fake.denyLocks = true;
    const auto blocked = run(request);
    Check(!blocked.succeeded && fake.dispatches == 0 && !blocked.commandMayBeRunning &&
          blocked.message.find(L"No erase command submitted") != std::wstring::npos,
          "System/in-use/unresolved volumes block all dispatch and explicitly report that no erase was submitted");
    request = Reset(EraseMethod::AtaSecurityErase); fake.securityEnabled = true;
    Check(!run(request).succeeded && fake.dispatches == 0, "Pre-existing ATA password is never changed, guessed or unlocked");
    request = Reset(); fake.changeIdentityAt = 2;
    Check(!run(request).succeeded && fake.dispatches == 0, "Identity checked again after locking, before submission");
    request = Reset(); fake.frozen = true;
    Check(!run(request).succeeded && fake.destructive == 0, "Sanitize-frozen drive gets only a status query");
    request = Reset(); fake.busy = true;
    Check(!run(request).succeeded && fake.destructive == 0, "Running sanitize is never restarted");
    request = Reset();
    auto result = run(request);
    Check(result.succeeded && !result.commandMayBeRunning && fake.destructive == 1 && fake.inspections == 3,
          "ATA sanitize submits once and verifies final device identity");
    request = Reset(); fake.failOpcode = 0xb4;
    result = run(request);
    Check(!result.succeeded && result.commandMayBeRunning && fake.destructive == 1, "ATA timeout is unknown, no automatic retry/fallback");
    request = Reset(); fake.ataCompleted = false;
    Check(!run(request).succeeded, "ATA no longer in-progress without success bit does not succeed");
    request = Reset(); fake.changeIdentityAt = 3;
    result = run(request);
    Check(!result.succeeded && result.commandMayBeRunning, "Final identity mismatch makes outcome uncertain and prevents another erase");

    request = Reset(EraseMethod::AtaSecurityErase); request.recoveryPassword.clear();
    Check(!run(request).succeeded && fake.opens == 0, "ATA password validity checked before opening drive");
    request = Reset(EraseMethod::AtaSecurityErase);
    result = run(request);
    Check(result.succeeded && !result.recoveryRequired && fake.commands == std::vector<unsigned>{0xf1,0xf3,0xf4},
          "ATA password, PREPARE, UNIT sequence; no command inserted between PREPARE and UNIT");
    request = Reset(EraseMethod::AtaEnhancedSecurityErase);
    Check(run(request).succeeded && fake.passwordControlWords == std::vector<unsigned>{0,2},
          "Enhanced Security Erase sets enhanced bit only in ERASE UNIT, never SET PASSWORD");
    request = Reset(EraseMethod::AtaSecurityErase); fake.failOpcode = 0xf3;
    result = run(request);
    Check(!result.succeeded && !result.recoveryRequired && fake.commands == std::vector<unsigned>{0xf1,0xf3,0xf6} && !fake.securityEnabled,
          "Failed PREPARE rolls back newly installed password and verifies security disabled");
    request = Reset(EraseMethod::AtaSecurityErase); fake.failOpcode = 0xf1; fake.setMutatesOnFailure = true;
    result = run(request);
    Check(!result.succeeded && !result.recoveryRequired && fake.commands == std::vector<unsigned>{0xf1,0xf6},
          "Ambiguous SET PASSWORD result rechecked and rolled back; no erase dispatched");
    request = Reset(EraseMethod::AtaSecurityErase); fake.failOpcode = 0xf4;
    result = run(request);
    Check(!result.succeeded && result.commandMayBeRunning && result.recoveryRequired &&
          fake.commands == std::vector<unsigned>{0xf1,0xf3,0xf4}, "UNIT timeout retains recovery instructions and never sends cleanup into possibly active erase");

    for (auto method : {EraseMethod::NvmeSanitizeBlockErase, EraseMethod::NvmeSanitizeCryptoErase, EraseMethod::NvmeSanitizeOverwrite}) {
        request = Reset(method); result = run(request);
        Check(result.succeeded && fake.destructive == 1 && fake.nvmePolls == 1, "NVMe sanitize succeeds only after matching status log and final identity");
    }
    request = Reset(EraseMethod::NvmeSanitizeBlockErase); fake.nvmeError = true;
    result = run(request);
    Check(!result.succeeded && result.commandMayBeRunning && fake.nvmePolls == 0 && fake.destructive == 1,
          "Driver success plus NVMe error is not erase success and does not retry");
    for (const unsigned status : {STORAGE_PROTOCOL_STATUS_PENDING, STORAGE_PROTOCOL_STATUS_ERROR,
                                  STORAGE_PROTOCOL_STATUS_BUSY, STORAGE_PROTOCOL_STATUS_NOT_SUPPORTED}) {
        request = Reset(EraseMethod::NvmeSanitizeBlockErase); fake.nvmeReturnStatus = status;
        result = run(request);
        Check(!result.succeeded && result.commandMayBeRunning && fake.destructive == 1 && fake.nvmePolls == 0,
              "Non-success NVMe protocol status never succeeds or retries");
    }
    request = Reset(EraseMethod::NvmeSanitizeBlockErase); fake.nvmeStatusReadFails = true;
    result = run(request);
    Check(!result.succeeded && result.commandMayBeRunning && fake.destructive == 1,
          "Device disappearance after acceptance is unknown, never success");
    request = Reset(EraseMethod::NvmeSanitizeBlockErase); fake.nvmeProgressFirst = true;
    result = run(request);
    bool sawRealProgress = false;
    for (const auto& text : fake.progress) if (text.find(L"37.00% (device reported)") != std::wstring::npos) sawRealProgress = true;
    Check(result.succeeded && fake.nvmePolls == 2 && sawRealProgress, "Only device progress is reported while monitoring continues");
    request = Reset(EraseMethod::NvmeSanitizeBlockErase); fake.wrongSanitizeCompletion = true;
    result = run(request);
    Check(!result.succeeded && result.commandMayBeRunning && fake.destructive == 1, "Unrelated/stale NVMe status is not accepted as completion");
    request = Reset(EraseMethod::NvmeSanitizeBlockErase); fake.badNamespace = true;
    Check(!run(request).succeeded && fake.dispatches == 0, "Unproven NVMe namespace identity blocks submission");
    request = Reset(EraseMethod::NvmeFormatSecureErase); fake.pe = false;
    Check(!run(request).succeeded && fake.dispatches == 0, "NVMe Format blocked in ordinary Windows");
    request = Reset(EraseMethod::NvmeFormatSecureErase);
    result = run(request);
    Check(result.succeeded && fake.nvmeDword10 == 0x200 && fake.destructive == 1, "WinPE Format retains LBAF and uses SES=1, never filesystem formatting");
    request = Reset();
    Logger unopened;
    Check(!EraseEngine::Run(request, unopened, {}).succeeded && fake.opens == 0, "Missing audit log blocks before device access");
    std::ifstream log(logger.Path(), std::ios::binary);
    const std::string contents((std::istreambuf_iterator<char>(log)), std::istreambuf_iterator<char>());
    Check(!contents.empty() && contents.find("test-recovery-password") == std::string::npos,
          "Operation logs never contain the ATA recovery password");
    Check(contents.find("[EraseEngine]") != std::string::npos &&
          contents.find("[IOCTL] ATA_SUBMIT") != std::string::npos &&
          contents.find("[IOCTL] NVME_SUBMIT") != std::string::npos &&
          contents.find("TargetValidation[") != std::string::npos,
          "Diagnostic log records engine checkpoints, target validation diffs, and ATA/NVMe wire IOCTLs");
    Check(contents.find("Repeated-open regression check.") != std::string::npos,
          "Original log remains writable after a rejected repeated Open");
    if (failures) return 1;
    std::cout << "All hardware erase workflow tests passed (fake devices only).\n";
    return 0;
}
