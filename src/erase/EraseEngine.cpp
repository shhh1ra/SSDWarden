#include "erase/EraseEngine.h"

#include "erase/ErasePolicy.h"
#include "erase/EraseSafety.h"
#include "common/Text.h"
#include "logging/Logger.h"
#include "nvme/NvmeDevice.h"
#include "nvme/NvmeIdentify.h"

#include <ntddscsi.h>
#include <nvme.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <cwchar>
#include <stdexcept>

namespace ssdw {

#if SSDW_ENABLE_ERASE
namespace {

constexpr DWORD kPollMilliseconds = 1000;
constexpr ULONGLONG kMonitorLimitMilliseconds = 24ull * 60 * 60 * 1000;

struct PreventSleep {
    PreventSleep() { SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED); }
    ~PreventSleep() { SetThreadExecutionState(ES_CONTINUOUS); }
};

std::wstring Hex32(const std::uint32_t v) {
    wchar_t buf[16]{};
    swprintf_s(buf, L"0x%08X", static_cast<unsigned int>(v));
    return buf;
}

std::wstring Hex8(const unsigned int v) {
    wchar_t buf[16]{};
    swprintf_s(buf, L"0x%02X", v & 0xffu);
    return buf;
}

bool AtaCommand(HANDLE handle, AtaEraseCommand& command, const DWORD timeout,
                const std::array<std::byte, 512>* data, Logger& logger, std::wstring& error) {
    struct alignas(void*) Packet { ATA_PASS_THROUGH_EX header; std::array<std::byte, 512> data; } packet{};
    auto& header = packet.header;
    header.Length = sizeof(header);
    // Sanitize status is legal while the device is not ready; do not require DRDY.
    header.AtaFlags = command.extended ? ATA_FLAGS_48BIT_COMMAND : ATA_FLAGS_DRDY_REQUIRED;
    header.TimeOutValue = timeout;
    std::copy(command.current.begin(), command.current.end(), header.CurrentTaskFile);
    std::copy(command.previous.begin(), command.previous.end(), header.PreviousTaskFile);
    DWORD size = sizeof(header);
    if (data) {
        packet.data = *data;
        header.AtaFlags |= ATA_FLAGS_DATA_OUT;
        header.DataBufferOffset = offsetof(Packet, data);
        header.DataTransferLength = 512;
        header.CurrentTaskFile[1] = 1; // One 512-byte PIO payload.
        command.current[1] = 1;
        size = sizeof(packet);
    }
    logger.Write(FormatAtaCommandWire(L"[IOCTL] ATA_SUBMIT", command, header.AtaFlags, timeout, data != nullptr));
    DWORD returned = 0;
    const BOOL ok = EraseDeviceIoControl(handle, IOCTL_ATA_PASS_THROUGH, &packet, size, &packet, size, &returned);
    const DWORD ioError = ok ? ERROR_SUCCESS : GetLastError();
    std::copy(std::begin(header.CurrentTaskFile), std::end(header.CurrentTaskFile), command.current.begin());
    std::copy(std::begin(header.PreviousTaskFile), std::end(header.PreviousTaskFile), command.previous.begin());
    SecureZeroMemory(packet.data.data(), packet.data.size());
    logger.Write(FormatAtaCommandWire(L"[IOCTL] ATA_RETURN", command, header.AtaFlags, timeout, data != nullptr) +
                 L" | ok=" + std::to_wstring(ok ? 1 : 0) + L", Win32=" + std::to_wstring(ioError) +
                 L" (" + FormatWindowsError(ioError) + L"), returned=" + std::to_wstring(returned) +
                 L", dataTransferred=" + std::to_wstring(header.DataTransferLength));
    if (!ok) {
        error = L"ATA command could not pass through the storage controller: Win32=" +
                std::to_wstring(ioError) + L" (" + FormatWindowsError(ioError) + L")";
        return false;
    }
    const unsigned status = command.current[6];
    if (returned < sizeof(header) || status == 0 || status == 0xff || (status & 0xa9u) != 0 ||
        (data && header.DataTransferLength != 512)) {
        error = L"ATA command rejected or invalid response: status=" + Hex8(status) +
                L" (" + std::to_wstring(status) + L"), error=" + Hex8(command.current[0]) +
                L" (" + std::to_wstring(command.current[0]) + L"), returned=" + std::to_wstring(returned) +
                L". Completion is not confirmed.";
        return false;
    }
    return true;
}

bool ReadAtaStatus(HANDLE handle, AtaSanitizeStatus& status, Logger& logger, std::wstring& error) {
    auto command = MakeAtaSanitizeStatus();
    if (!AtaCommand(handle, command, 10, nullptr, logger, error)) return false;
    status = DecodeAtaSanitizeStatus(command);
    logger.Write(L"[ATA SanitizeStatus] valid=" + std::to_wstring(status.valid ? 1 : 0) +
                 L", frozen=" + std::to_wstring(status.frozen ? 1 : 0) +
                 L", inProgress=" + std::to_wstring(status.inProgress ? 1 : 0) +
                 L", succeeded=" + std::to_wstring(status.succeeded ? 1 : 0) +
                 L", progress=" + FormatDecimal(status.progress, 2) + L"%");
    if (!status.valid) { error = L"Invalid ATA Sanitize Status response."; return false; }
    return true;
}

bool NvmeCommand(HANDLE handle, const UCHAR opcode, const ULONG nsid, const ULONG dword10,
                 const DWORD timeout, Logger& logger, std::wstring& error) {
    constexpr std::size_t commandOffset = offsetof(STORAGE_PROTOCOL_COMMAND, Command);
    constexpr std::size_t errorOffset = commandOffset + sizeof(NVME_COMMAND);
    alignas(STORAGE_PROTOCOL_COMMAND) std::array<std::byte, errorOffset + sizeof(NVME_ERROR_INFO_LOG)> buffer{};
    auto* protocol = reinterpret_cast<STORAGE_PROTOCOL_COMMAND*>(buffer.data());
    protocol->Version = STORAGE_PROTOCOL_STRUCTURE_VERSION;
    protocol->Length = sizeof(STORAGE_PROTOCOL_COMMAND);
    protocol->ProtocolType = ProtocolTypeNvme;
    protocol->Flags = STORAGE_PROTOCOL_COMMAND_FLAG_ADAPTER_REQUEST;
    protocol->CommandLength = sizeof(NVME_COMMAND);
    protocol->ErrorInfoLength = sizeof(NVME_ERROR_INFO_LOG);
    protocol->ErrorInfoOffset = errorOffset;
    protocol->TimeOutValue = timeout;
    protocol->CommandSpecific = STORAGE_PROTOCOL_SPECIFIC_NVME_ADMIN_COMMAND;
    auto* command = reinterpret_cast<NVME_COMMAND*>(protocol->Command);
    command->CDW0.OPC = opcode;
    command->NSID = nsid;
    command->u.GENERAL.CDW10 = dword10;
    // OVRPAT=0; PRPs, reserved fields and other CDWs are zero.
    logger.Write(L"[IOCTL] NVME_SUBMIT: opcode=" + Hex8(opcode) + L", NSID=" + std::to_wstring(nsid) +
                 L", CDW10=" + Hex32(dword10) + L", flags=" + Hex32(protocol->Flags) +
                 L", timeout=" + std::to_wstring(timeout) + L"s, bufSize=" + std::to_wstring(buffer.size()));
    DWORD returned = 0;
    const BOOL ok = EraseDeviceIoControl(handle, IOCTL_STORAGE_PROTOCOL_COMMAND, buffer.data(), static_cast<DWORD>(buffer.size()),
                                         buffer.data(), static_cast<DWORD>(buffer.size()), &returned);
    const DWORD ioError = ok ? ERROR_SUCCESS : GetLastError();
    std::wstring errorLogSummary = L"none";
    if (ok && returned >= errorOffset + sizeof(NVME_ERROR_INFO_LOG)) {
        const auto* nvmeError = reinterpret_cast<const NVME_ERROR_INFO_LOG*>(buffer.data() + errorOffset);
        USHORT paramLoc = 0;
        static_assert(sizeof(nvmeError->ParameterErrorLocation) == sizeof(paramLoc));
        std::memcpy(&paramLoc, &nvmeError->ParameterErrorLocation, sizeof(paramLoc));
        wchar_t errBuf[128]{};
        swprintf_s(errBuf, L"status=0x%04X sqid=%u cmdid=%u paramLoc=0x%04X",
                   static_cast<unsigned int>(nvmeError->Status.AsUshort),
                   static_cast<unsigned int>(nvmeError->SQID),
                   static_cast<unsigned int>(nvmeError->CMDID),
                   static_cast<unsigned int>(paramLoc));
        errorLogSummary = std::wstring(errBuf) + L" lba=" + std::to_wstring(nvmeError->Lba) +
                          L" ns=" + std::to_wstring(nvmeError->NameSpace);
    }
    logger.Write(L"[IOCTL] NVME_RETURN: ok=" + std::to_wstring(ok ? 1 : 0) +
                 L", Win32=" + std::to_wstring(ioError) + L" (" + FormatWindowsError(ioError) +
                 L"), returned=" + std::to_wstring(returned) +
                 (ok && returned >= commandOffset
                     ? L", returnStatus=" + std::to_wstring(protocol->ReturnStatus) +
                       L", errorCode=" + std::to_wstring(protocol->ErrorCode)
                     : L"") +
                 L", nvmeErrLog=[" + errorLogSummary + L"]");
    if (!ok) {
        error = L"NVMe command could not pass through the storage controller: Win32=" +
                std::to_wstring(ioError) + L" (" + FormatWindowsError(ioError) + L")";
        return false;
    }
    if (returned < commandOffset || protocol->ReturnStatus != STORAGE_PROTOCOL_STATUS_SUCCESS ||
        protocol->ErrorCode != 0) {
        error = L"NVMe command rejected: protocol status=" + std::to_wstring(protocol->ReturnStatus) +
                L", error=" + std::to_wstring(protocol->ErrorCode) + L". Completion is not confirmed.";
        return false;
    }
    // An NVMe error log is optional; if present it must not report a non-zero
    // status (ignore the phase tag). Never turn driver errors into success.
    if (returned >= errorOffset + sizeof(NVME_ERROR_INFO_LOG)) {
        const auto* nvmeError = reinterpret_cast<const NVME_ERROR_INFO_LOG*>(buffer.data() + errorOffset);
        if ((nvmeError->Status.AsUshort & 0xfffeu) != 0) {
            error = L"NVMe controller returned a non-success completion status (" + errorLogSummary + L").";
            return false;
        }
    }
    return true;
}

bool SupportsNvmeSanitizePassThrough(std::wstring* osDiag = nullptr) {
    const bool pe = IsWindowsPe();
    using GetVersion = LONG (WINAPI*)(OSVERSIONINFOW*);
    const auto address = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    GetVersion rtlGetVersion = nullptr;
    static_assert(sizeof(address) == sizeof(rtlGetVersion));
    std::memcpy(&rtlGetVersion, &address, sizeof(address));
    OSVERSIONINFOW version{};
    version.dwOSVersionInfoSize = sizeof(version);
    const bool verOk = rtlGetVersion && rtlGetVersion(&version) == 0;
    if (osDiag) {
        *osDiag = L"isWinPE=" + std::to_wstring(pe ? 1 : 0) +
                  (verOk ? L", osBuild=" + std::to_wstring(version.dwMajorVersion) + L"." +
                           std::to_wstring(version.dwMinorVersion) + L"." + std::to_wstring(version.dwBuildNumber)
                         : L", osBuild=unknown");
    }
    if (pe) return true;
    return verOk && version.dwBuildNumber >= 22000;
}

EraseResult RunAtaSanitize(HANDLE disk, const EraseRequest& request, Logger& logger, const EraseProgress& progress) {
    EraseResult result;
    std::wstring error;
    logger.Write(L"[ATA Sanitize] Querying preflight sanitize status...");
    AtaSanitizeStatus before;
    if (!ReadAtaStatus(disk, before, logger, error)) { result.message = error; return result; }
    if (before.frozen || before.inProgress) {
        result.message = L"ATA Sanitize is frozen or already in progress. No command submitted.";
        logger.Write(L"[ATA Sanitize] Blocked by preflight status: frozen=" + std::to_wstring(before.frozen ? 1 : 0) +
                     L", inProgress=" + std::to_wstring(before.inProgress ? 1 : 0));
        return result;
    }
    auto command = MakeAtaSanitize(request.method);
    result.commandMayBeRunning = true; // Even a timeout may mean the device accepted the command.
    logger.Write(L"Submitting ATA sanitize command (" + ToString(request.method) + L"); no automatic retry or fallback.");
    if (!logger.Healthy()) { result.commandMayBeRunning = false; result.message = L"Cannot persist operation log."; return result; }
    if (!AtaCommand(disk, command, 30, nullptr, logger, error)) { result.message = error; return result; }
    logger.Write(L"ATA sanitize command accepted; monitoring hardware status.");
    const ULONGLONG started = EraseMonitorTick();
    unsigned pollCount = 0;
    do {
        EraseMonitorWait(kPollMilliseconds);
        ++pollCount;
        AtaSanitizeStatus status;
        if (!ReadAtaStatus(disk, status, logger, error)) {
            logger.Write(L"[ATA Sanitize] Poll #" + std::to_wstring(pollCount) + L" failed: " + error);
            result.message = error;
            return result;
        }
        if (!status.inProgress) {
            logger.Write(L"[ATA Sanitize] Poll #" + std::to_wstring(pollCount) + L" terminal: succeeded=" +
                         std::to_wstring(status.succeeded ? 1 : 0) + L", frozen=" + std::to_wstring(status.frozen ? 1 : 0));
            if (!status.succeeded) {
                result.commandMayBeRunning = false;
                result.message = L"ATA sanitize stopped without a confirmed successful completion."; return result;
            }
            result.succeeded = true;
            result.commandMayBeRunning = false;
            return result;
        }
        progress(L"Sanitizing: " + FormatDecimal(status.progress, 2) + L"% (device reported)");
    } while (EraseMonitorTick() - started < kMonitorLimitMilliseconds);
    result.message = L"Monitoring limit reached. Sanitize may still be running; do not restart the operation.";
    return result;
}

EraseResult RunAtaSecurity(HANDLE disk, const EraseRequest& request, Logger& logger, const EraseProgress& progress) {
    EraseResult result;
    if (!ValidRecoveryPassword(request.recoveryPassword)) {
        result.message = L"ATA Secure Erase requires a saved recovery password (1-32 printable ASCII characters, no spaces).";
        logger.Write(L"[ATA Security] Invalid recovery password length=" + std::to_wstring(request.recoveryPassword.size()));
        return result;
    }
    auto password = MakeAtaPassword(request.recoveryPassword, false);
    struct Wipe { std::array<std::byte, 512>& p; ~Wipe() { SecureZeroMemory(p.data(), p.size()); } } wipe{password};
    std::wstring error;
    AtaEraseCommand setPassword;
    setPassword.current[6] = 0xf1; // SECURITY SET PASSWORD, user/high.
    logger.Write(L"[ATA Security] Setting operator-saved temporary ATA user password (len=" +
                 std::to_wstring(request.recoveryPassword.size()) + L", controlWord=0x0000; secret omitted from log).");
    if (!logger.Healthy()) { result.message = L"Cannot persist operation log."; return result; }
    result.recoveryRequired = true; // Includes uncertain SET PASSWORD completion.
    const bool setOk = AtaCommand(disk, setPassword, 30, &password, logger, error);
    DeviceSnapshot state;
    const bool inspected = ReinspectEraseTarget(disk, request.selected.diskNumber, state, result.message);
    logger.Write(L"[ATA Security] Post-SET_PASSWORD reinspect: ok=" + std::to_wstring(inspected ? 1 : 0) +
                 L", setOk=" + std::to_wstring(setOk ? 1 : 0));
    logger.WriteSnapshot(state);
    const bool identityMatches = inspected && state.identity.model == request.selected.identity.model &&
        state.identity.serial == request.selected.identity.serial && state.identity.capacityBytes == request.selected.identity.capacityBytes;
    const auto& security = state.controllerState.ataSecurity;
    if (!setOk || !identityMatches || !security.reported || !security.enabled || security.locked || security.frozen) {
        logger.Write(L"[ATA Security] SET PASSWORD verification failed: setOk=" + std::to_wstring(setOk ? 1 : 0) +
                     L", identityMatches=" + std::to_wstring(identityMatches ? 1 : 0) +
                     L", reported=" + std::to_wstring(security.reported ? 1 : 0) +
                     L", enabled=" + std::to_wstring(security.enabled ? 1 : 0) +
                     L", locked=" + std::to_wstring(security.locked ? 1 : 0) +
                     L", frozen=" + std::to_wstring(security.frozen ? 1 : 0));
        // ERASE UNIT has not been attempted. Only remove a password on this
        // freshly verified same drive; never unlock a pre-existing password.
        if (identityMatches && security.reported && security.enabled && !security.locked && !security.frozen) {
            logger.Write(L"[ATA Security] Rolling back newly set password via SECURITY DISABLE PASSWORD (0xF6)...");
            AtaEraseCommand disable; disable.current[6] = 0xf6;
            std::wstring cleanupError;
            if (AtaCommand(disk, disable, 30, &password, logger, cleanupError)) {
                DeviceSnapshot after;
                if (ReinspectEraseTarget(disk, request.selected.diskNumber, after, cleanupError) &&
                    after.controllerState.ataSecurity.reported && !after.controllerState.ataSecurity.enabled) {
                    result.recoveryRequired = false;
                    logger.Write(L"[ATA Security] Password rollback verified: security disabled.");
                } else {
                    logger.Write(L"[ATA Security] Post-rollback check did not confirm security disabled: " + cleanupError);
                }
            } else {
                logger.Write(L"[ATA Security] Password rollback command failed: " + cleanupError);
            }
        } else if (identityMatches && security.reported && !security.enabled) result.recoveryRequired = false;
        result.message = L"Temporary ATA password setup was not verified. " + error;
        return result;
    }
    AtaEraseCommand prepare; prepare.current[6] = 0xf3; // SECURITY ERASE PREPARE.
    logger.Write(L"[ATA Security] Submitting SECURITY ERASE PREPARE (0xF3)...");
    if (!AtaCommand(disk, prepare, 30, nullptr, logger, error)) {
        logger.Write(L"[ATA Security] PREPARE failed (" + error + L"); rolling back password via 0xF6...");
        AtaEraseCommand disable; disable.current[6] = 0xf6;
        std::wstring cleanupError;
        if (AtaCommand(disk, disable, 30, &password, logger, cleanupError)) {
            DeviceSnapshot after;
            if (ReinspectEraseTarget(disk, request.selected.diskNumber, after, cleanupError) &&
                after.controllerState.ataSecurity.reported && !after.controllerState.ataSecurity.enabled) {
                result.recoveryRequired = false;
                logger.Write(L"[ATA Security] Password rollback after failed PREPARE verified: security disabled.");
            }
        }
        result.message = L"SECURITY ERASE PREPARE failed. " + error; return result;
    }
    const bool enhanced = request.method == EraseMethod::AtaEnhancedSecurityErase;
    password[0] = enhanced ? std::byte{2} : std::byte{0};
    AtaEraseCommand erase; erase.current[6] = 0xf4; // SECURITY ERASE UNIT, PIO data-out, 512-byte password.
    // No device query or other ATA command may occur between PREPARE and UNIT.
    logger.Write(L"[ATA Security] Submitting SECURITY ERASE UNIT (0xF4, mode=" +
                 std::wstring(enhanced ? L"Enhanced/0x0002" : L"Normal/0x0000") + L", timeout=86400s)...");
    progress(L"ATA Secure Erase in progress; the drive does not provide a percentage.");
    result.commandMayBeRunning = true;
    if (!AtaCommand(disk, erase, 86400, &password, logger, error)) { result.message = error; return result; }
    DeviceSnapshot after;
    const bool afterOk = ReinspectEraseTarget(disk, request.selected.diskNumber, after, error);
    logger.Write(L"[ATA Security] Post-ERASE_UNIT reinspect: ok=" + std::to_wstring(afterOk ? 1 : 0));
    logger.WriteSnapshot(after);
    if (!afterOk ||
        after.identity.serial != request.selected.identity.serial || !after.controllerState.ataSecurity.reported ||
        after.controllerState.ataSecurity.enabled || after.controllerState.ataSecurity.locked) {
        result.message = L"Erase command returned, but ATA security reset could not be verified. " + error; return result;
    }
    result.succeeded = true;
    result.commandMayBeRunning = false;
    result.recoveryRequired = false;
    return result;
}

EraseResult RunNvme(HANDLE disk, const EraseRequest& request, Logger& logger, const EraseProgress& progress) {
    EraseResult result;
    std::wstring error;
    std::vector<std::byte> namespaceData;
    logger.Write(L"[NVMe Erase] Querying active namespace list and NSID 1 Identify...");
    if (!NvmeDevice::ReadNamespace(disk, namespaceData, error)) {
        logger.Write(L"[NVMe Erase] ReadNamespace failed: " + error);
        result.message = error;
        return result;
    }
    const auto capacity = ParseNvmeNamespaceCapacity(namespaceData);
    const unsigned flbas = namespaceData.size() > 26 ? std::to_integer<unsigned>(namespaceData[26]) : 0u;
    const unsigned dps = namespaceData.size() > 29 ? std::to_integer<unsigned>(namespaceData[29]) : 0u;
    const unsigned formatIndex = flbas & 15u;
    const std::uint16_t metadataBytes = namespaceData.size() >= 128 + (formatIndex + 1) * 4
        ? ReadLe16(namespaceData.data() + 128 + formatIndex * 4) : 0xffffu;
    const unsigned lbads = namespaceData.size() >= 128 + (formatIndex + 1) * 4
        ? std::to_integer<unsigned>(namespaceData[128 + formatIndex * 4 + 2]) : 0u;
    logger.Write(L"[NVMe Erase] NSID 1 details: parsedCapacity=" +
                 (capacity ? std::to_wstring(*capacity) : L"<invalid>") +
                 L", expectedCapacity=" + std::to_wstring(request.selected.identity.capacityBytes) +
                 L", FLBAS=" + Hex8(flbas) + L", formatIndex=" + std::to_wstring(formatIndex) +
                 L", metadataBytes=" + std::to_wstring(metadataBytes) +
                 L", lbadsExp=" + std::to_wstring(lbads) + L", DPS=" + Hex8(dps));
    if (!capacity || *capacity != request.selected.identity.capacityBytes) {
        result.message = L"NVMe namespace capacity does not match the confirmed physical disk."; return result;
    }
    const bool format = request.method == EraseMethod::NvmeFormatSecureErase;
    std::wstring osDiag;
    const bool sanitizeAllowed = SupportsNvmeSanitizePassThrough(&osDiag);
    logger.Write(L"[NVMe Erase] Platform gate: method=" + ToString(request.method) +
                 L", formatMode=" + std::to_wstring(format ? 1 : 0) + L", " + osDiag +
                 L", sanitizePassThroughAllowed=" + std::to_wstring(sanitizeAllowed ? 1 : 0));
    if ((format && !IsWindowsPe()) || (!format && !sanitizeAllowed)) {
        result.message = format ? L"NVMe Format Secure Erase requires WinPE with the standard StorNVMe driver."
                                : L"NVMe Sanitize pass-through requires Windows 11 or WinPE. No command submitted.";
        logger.Write(L"[NVMe Erase] Blocked by platform gate: " + result.message);
        return result;
    }
    ULONG dword10 = 0;
    if (format) {
        // Preserve current LBA format. Restrict to conventional, unprotected
        // namespaces; do not change metadata/protection or guess format fields.
        if ((flbas & ~15u) != 0 || dps != 0 || metadataBytes != 0) {
            result.message = L"NVMe namespace uses unsupported metadata/protection/extended LBA formatting.";
            logger.Write(L"[NVMe Erase] Format blocked by namespace format flags: FLBAS=" + Hex8(flbas) +
                         L", DPS=" + Hex8(dps) + L", metadataBytes=" + std::to_wstring(metadataBytes));
            return result;
        }
        dword10 = formatIndex | (1u << 9); // SES=1 User Data Erase, NSID=1, original LBAF.
    } else {
        dword10 = NvmeSanitizeDword10(request.method);
        NvmeSanitizeStatus before;
        const bool statusOk = NvmeDevice::ReadSanitizeStatus(disk, before, error);
        logger.Write(L"[NVMe Erase] Preflight sanitize log 81h: readOk=" + std::to_wstring(statusOk ? 1 : 0) +
                     L", available=" + std::to_wstring(before.available ? 1 : 0) +
                     L", state=" + ToString(before.state) +
                     L", globalDataErased=" + std::to_wstring(before.globalDataErased ? 1 : 0) +
                     L", lastCdw10=" + Hex32(before.commandDword10) +
                     (error.empty() ? L"" : L", error=" + error));
        if (!statusOk || !before.available ||
            before.state == NvmeSanitizeState::InProgress || before.state == NvmeSanitizeState::Failed ||
            before.state == NvmeSanitizeState::Reserved) {
            result.message = L"NVMe sanitize preflight status does not permit a new operation. " + error; return result;
        }
    }
    logger.Write(L"Submitting " + ToString(request.method) + L" (CDW10=" + Hex32(dword10) + L"); no automatic retry or fallback.");
    if (!logger.Healthy()) { result.message = L"Cannot persist operation log."; return result; }
    progress(format ? L"NVMe Format Secure Erase in progress; percentage unavailable."
                    : L"Submitting NVMe Sanitize...");
    result.commandMayBeRunning = true;
    if (!NvmeCommand(disk, static_cast<UCHAR>(format ? NVME_ADMIN_COMMAND_FORMAT_NVM : NVME_ADMIN_COMMAND_SANITIZE),
                      format ? 1u : 0u, dword10, format ? 86400u : 30u, logger, error)) {
        result.message = error; return result;
    }
    if (format) {
        // Format is synchronous; success requires a successful driver/controller
        // completion and fresh namespace identity/configuration after it returns.
        std::vector<std::byte> after;
        const bool afterNsOk = NvmeDevice::ReadNamespace(disk, after, error);
        const auto afterCap = afterNsOk ? ParseNvmeNamespaceCapacity(after) : std::nullopt;
        logger.Write(L"[NVMe Erase] Post-Format ReadNamespace: ok=" + std::to_wstring(afterNsOk ? 1 : 0) +
                     L", capacity=" + (afterCap ? std::to_wstring(*afterCap) : L"<invalid>") +
                     (afterNsOk && after.size() > 29
                         ? L", FLBAS=" + Hex8(std::to_integer<unsigned>(after[26])) +
                           L", DPS=" + Hex8(std::to_integer<unsigned>(after[29]))
                         : L"") +
                     (error.empty() ? L"" : L", error=" + error));
        if (!afterNsOk ||
            afterCap != capacity || after[26] != namespaceData[26] || after[29] != namespaceData[29]) {
            result.message = L"Format returned, but namespace state could not be verified. " + error; return result;
        }
        result.succeeded = true; result.commandMayBeRunning = false; return result;
    }
    logger.Write(L"NVMe Sanitize accepted; monitoring log 81h.");
    const ULONGLONG started = EraseMonitorTick();
    unsigned pollCount = 0;
    NvmeSanitizeState lastLoggedState = NvmeSanitizeState::Reserved;
    int lastLoggedPercent = -1;
    do {
        EraseMonitorWait(kPollMilliseconds);
        ++pollCount;
        NvmeSanitizeStatus status;
        if (!NvmeDevice::ReadSanitizeStatus(disk, status, error)) {
            logger.Write(L"[NVMe Sanitize] Poll #" + std::to_wstring(pollCount) + L" ReadSanitizeStatus failed: " + error);
            result.message = error;
            return result;
        }
        const int pctBucket = status.progressPercent ? static_cast<int>(*status.progressPercent) : -1;
        if (pollCount == 1 || status.state != lastLoggedState || pctBucket != lastLoggedPercent) {
            lastLoggedState = status.state;
            lastLoggedPercent = pctBucket;
            logger.Write(L"[NVMe Sanitize] Poll #" + std::to_wstring(pollCount) +
                         L": state=" + ToString(status.state) +
                         L", gde=" + std::to_wstring(status.globalDataErased ? 1 : 0) +
                         L", cdw10=" + Hex32(status.commandDword10) +
                         L", owPasses=" + std::to_wstring(status.overwritePassesCompleted) +
                         (status.progressPercent ? L", progress=" + FormatDecimal(*status.progressPercent, 2) + L"%" : L""));
        }
        if (NvmeSanitizeCompleted(status, dword10)) {
            result.succeeded = true; result.commandMayBeRunning = false; return result;
        }
        if (status.state == NvmeSanitizeState::Failed) {
            result.commandMayBeRunning = false;
            result.message = L"NVMe controller reports sanitize failure. No automatic failure-mode exit or fallback."; return result;
        }
        if (status.state == NvmeSanitizeState::Reserved) {
            result.message = L"Unrecognized NVMe sanitize status; completion is unknown."; return result;
        }
        progress(status.state == NvmeSanitizeState::InProgress && status.progressPercent
            ? L"Sanitizing: " + FormatDecimal(*status.progressPercent, 2) + L"% (device reported)"
            : L"Waiting for device-confirmed sanitize completion...");
    } while (EraseMonitorTick() - started < kMonitorLimitMilliseconds);
    result.message = L"Monitoring limit reached. Sanitize may still be running; do not restart the operation.";
    return result;
}

}  // namespace
#endif

EraseResult EraseEngine::Run(const EraseRequest& request, Logger& logger, const EraseProgress& progress) {
#if !SSDW_ENABLE_ERASE
    (void)request; (void)logger; (void)progress;
    return {false, false, false, L"SAFE/TEST build: hardware erase submission is not compiled in."};
#else
    EraseResult result;
    try {
        const auto report = [&](const std::wstring& message) { logger.Write(message); if (progress) progress(message); };
        const auto diagLog = [&](const std::wstring& message) { logger.Write(message); };
        std::wstring osDiag;
        const bool nvmePt = SupportsNvmeSanitizePassThrough(&osDiag);
        logger.Write(L"=== EraseEngine::Run START ===");
        logger.Write(L"[EraseEngine] Request: PhysicalDrive" + std::to_wstring(request.selected.diskNumber) +
                     L", method=" + ToString(request.method) +
                     L", confirmationLen=" + std::to_wstring(request.confirmation.size()) +
                     L", hasRecoveryPw=" + std::to_wstring(request.recoveryPassword.empty() ? 0 : 1) +
                     L", recoveryPwLen=" + std::to_wstring(request.recoveryPassword.size()) +
                     L" | " + osDiag + L", nvmeSanitizePt=" + std::to_wstring(nvmePt ? 1 : 0));
        logger.Write(L"[EraseEngine] Initial check: " +
                     DescribeEraseTargetDiagnostics(request.selected, request.selected, request.method, request.confirmation));
        result.message = ValidateEraseTarget(request.selected, request.selected, request.method, request.confirmation);
        if (!result.message.empty()) {
            logger.Write(L"[EraseEngine] Rejected at initial validation: " + result.message);
            logger.Write(L"=== EraseEngine::Run END (blocked before open) ===");
            return result;
        }
        if (!logger.Healthy() || logger.Path().empty()) { result.message = L"Erase requires a working operation log."; return result; }
        if (IsAtaSecurityErase(request.method) && !ValidRecoveryPassword(request.recoveryPassword)) {
            result.message = L"A valid operator-saved ATA recovery password is required.";
            logger.Write(L"[EraseEngine] Rejected: invalid ATA recovery password (len=" +
                         std::to_wstring(request.recoveryPassword.size()) + L").");
            logger.Write(L"=== EraseEngine::Run END (blocked before open) ===");
            return result;
        }
        PreventSleep preventSleep;
        DWORD openError = 0;
        logger.Write(L"[EraseEngine] Opening \\\\.\\PhysicalDrive" + std::to_wstring(request.selected.diskNumber) +
                     L" with GENERIC_READ | GENERIC_WRITE...");
        auto disk = OpenPhysicalDrive(request.selected.diskNumber, GENERIC_READ | GENERIC_WRITE, openError);
        if (!disk.IsValid()) {
            result.message = L"Cannot reopen selected disk: " + FormatWindowsError(openError);
            logger.Write(L"[EraseEngine] OpenPhysicalDrive failed: Win32=" + std::to_wstring(openError) +
                         L" (" + FormatWindowsError(openError) + L")");
            logger.Write(L"=== EraseEngine::Run END (open failed) ===");
            return result;
        }
        logger.Write(L"[EraseEngine] Handle opened; running ReinspectEraseTarget #1 (pre-lock)...");
        DeviceSnapshot current;
        if (!ReinspectEraseTarget(disk.Get(), request.selected.diskNumber, current, result.message)) {
            logger.Write(L"[EraseEngine] ReinspectEraseTarget #1 failed: " + result.message);
            logger.WriteSnapshot(current);
            logger.Write(L"=== EraseEngine::Run END (reinspect #1 failed) ===");
            return result;
        }
        logger.WriteSnapshot(current);
        logger.Write(L"[EraseEngine] Post-open check: " +
                     DescribeEraseTargetDiagnostics(request.selected, current, request.method, request.confirmation));
        result.message = ValidateEraseTarget(request.selected, current, request.method, request.confirmation);
        if (!result.message.empty()) {
            logger.Write(L"[EraseEngine] Rejected at post-open validation: " + result.message);
            logger.Write(L"=== EraseEngine::Run END (post-open validation failed) ===");
            return result;
        }
        report(L"Preflight: " + ToString(request.method) + L"; PhysicalDrive" + std::to_wstring(current.diskNumber) +
               L"; model=" + current.identity.model + L"; serial=" + current.identity.serial +
               L"; capacity=" + std::to_wstring(current.identity.capacityBytes));
        std::vector<UniqueHandle> volumeLocks;
        if (progress) progress(L"Checking protected paths and locking target volumes...");
        if (!ProtectAndLockEraseTarget(disk.Get(), current.diskNumber, logger.Path(), volumeLocks, result.message, diagLog)) {
            result.message = L"Preflight blocked. No erase command submitted.\r\n" + result.message;
            report(result.message);
            logger.Write(L"=== EraseEngine::Run END (volume preflight blocked) ===");
            return result;
        }
        // Same retained handle, fresh protocol identity and capabilities after
        // volume locks; the original user selection remains immutable.
        logger.Write(L"[EraseEngine] Running ReinspectEraseTarget #2 (post-volume-lock)...");
        if (!ReinspectEraseTarget(disk.Get(), current.diskNumber, current, result.message)) {
            logger.Write(L"[EraseEngine] ReinspectEraseTarget #2 failed: " + result.message);
            logger.WriteSnapshot(current);
            logger.Write(L"=== EraseEngine::Run END (reinspect #2 failed) ===");
            return result;
        }
        logger.WriteSnapshot(current);
        logger.Write(L"[EraseEngine] Post-lock check: " +
                     DescribeEraseTargetDiagnostics(request.selected, current, request.method, request.confirmation));
        result.message = ValidateEraseTarget(request.selected, current, request.method, request.confirmation);
        if (!result.message.empty()) {
            logger.Write(L"[EraseEngine] Rejected at post-lock validation: " + result.message);
            logger.Write(L"=== EraseEngine::Run END (post-lock validation failed) ===");
            return result;
        }
        report(L"Target revalidated; all target volumes locked. Starting confirmed hardware operation.");
        if (!logger.Healthy()) { result.message = L"Cannot persist operation log."; return result; }
        if (current.identity.interfaceType == InterfaceType::Ata) {
            result = IsAtaSecurityErase(request.method)
                ? RunAtaSecurity(disk.Get(), request, logger, report)
                : RunAtaSanitize(disk.Get(), request, logger, report);
        } else result = RunNvme(disk.Get(), request, logger, report);
        if (result.succeeded) {
            DeviceSnapshot after;
            std::wstring error;
            logger.Write(L"[EraseEngine] Running ReinspectEraseTarget #3 (post-completion verification)...");
            const bool afterOk = ReinspectEraseTarget(disk.Get(), current.diskNumber, after, error);
            logger.WriteSnapshot(after);
            if (!afterOk ||
                after.identity.model != request.selected.identity.model || after.identity.serial != request.selected.identity.serial ||
                after.identity.capacityBytes != request.selected.identity.capacityBytes) {
                result.succeeded = false;
                result.commandMayBeRunning = true;
                result.message = L"Command completed, but final device identity/state could not be verified. " + error;
            } else {
                result.message = L"Erase completed successfully. Hardware completion and device identity confirmed.";
            }
        }
        if (result.commandMayBeRunning)
            result.message += L"\r\nCompletion is UNKNOWN. The drive may still be erasing. Do not retry, reboot, sleep, or disconnect power.";
        if (result.recoveryRequired)
            result.message += L"\r\nATA security may remain enabled. Keep your saved recovery password; recovery from a Linux live environment may be required.";
        report(result.message);
        logger.Write(L"[EraseEngine] Outcome summary: succeeded=" + std::to_wstring(result.succeeded ? 1 : 0) +
                     L", commandMayBeRunning=" + std::to_wstring(result.commandMayBeRunning ? 1 : 0) +
                     L", recoveryRequired=" + std::to_wstring(result.recoveryRequired ? 1 : 0));
        logger.Write(L"=== EraseEngine::Run END ===");
    } catch (const std::exception& ex) {
        // Exception after dispatch has an uncertain outcome, never success.
        result.succeeded = false;
        result.commandMayBeRunning = true;
        result.recoveryRequired = IsAtaSecurityErase(request.method);
        result.message = L"Operation interrupted by an application error. Completion is UNKNOWN; keep power on and check device status before any retry.";
        logger.Write(result.message + L" [std::exception: " + Utf8ToWide(ex.what()) + L"]");
        logger.Write(L"=== EraseEngine::Run END (exception) ===");
    }
    return result;
#endif
}

}  // namespace ssdw
