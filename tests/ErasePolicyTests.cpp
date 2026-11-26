#include "erase/ErasePolicy.h"

#include <iostream>
#include <stdexcept>

namespace {
int failures = 0;
void Check(bool condition, const char* name) { if (!condition) { ++failures; std::cerr << "FAIL: " << name << '\n'; } }

ssdw::DeviceSnapshot Ata() {
    ssdw::DeviceSnapshot disk;
    disk.diskNumber = 7;
    disk.supported = disk.protocolIdentityConfirmed = disk.solidStateConfirmed = true;
    disk.identity.model = L"Fixture SSD";
    disk.identity.serial = L"fixture-serial";
    disk.identity.firmware = L"1.0";
    disk.identity.capacityBytes = 1000000000;
    disk.identity.interfaceType = ssdw::InterfaceType::Ata;
    disk.eraseCapabilities.ataSanitizeBlockErase = ssdw::SupportState::Supported;
    disk.eraseCapabilities.ataSecurityErase = ssdw::SupportState::Supported;
    disk.controllerState.ataSecurity.reported = true;
    return disk;
}
}

int main() {
    using namespace ssdw;
    EraseCapabilities recommendations;
    recommendations.ataSanitizeCryptoScramble = SupportState::Supported;
    recommendations.nvmeSanitizeCryptoErase = SupportState::Supported;
    Check(!SelectRecommendedEraseMethod(recommendations, InterfaceType::Ata) &&
          !SelectRecommendedEraseMethod(recommendations, InterfaceType::Nvme),
          "Crypto-only capability is not a default full-clear/performance recommendation");
    Check(HasSupportedEraseMethod(recommendations, InterfaceType::Ata) &&
          HasSupportedEraseMethod(recommendations, InterfaceType::Nvme),
          "Crypto-only devices remain available for explicit manual method selection");
    Check(!HasSupportedEraseMethod(recommendations, InterfaceType::Unsupported), "Unsupported interface cannot expose an erase action");
    recommendations.ataSanitizeOverwrite = recommendations.nvmeSanitizeOverwrite = SupportState::Supported;
    Check(SelectRecommendedEraseMethod(recommendations, InterfaceType::Ata) == EraseMethod::AtaSanitizeOverwrite &&
          SelectRecommendedEraseMethod(recommendations, InterfaceType::Nvme) == EraseMethod::NvmeSanitizeOverwrite,
          "Supported hardware overwrite remains available when other non-crypto methods are absent");
    recommendations.ataSecurityErase = recommendations.nvmeFormatSecureErase = SupportState::Supported;
    Check(SelectRecommendedEraseMethod(recommendations, InterfaceType::Ata) == EraseMethod::AtaSecurityErase &&
          SelectRecommendedEraseMethod(recommendations, InterfaceType::Nvme) == EraseMethod::NvmeFormatSecureErase,
          "ATA Security and NVMe Format User Data Erase precede crypto and hardware overwrite");
    recommendations.ataEnhancedSecurityErase = SupportState::Supported;
    Check(SelectRecommendedEraseMethod(recommendations, InterfaceType::Ata) == EraseMethod::AtaEnhancedSecurityErase,
          "ATA enhanced method preference follows the Parted Magic workflow");
    recommendations.ataSanitizeBlockErase = recommendations.nvmeSanitizeBlockErase = SupportState::Supported;
    Check(SelectRecommendedEraseMethod(recommendations, InterfaceType::Ata) == EraseMethod::AtaSanitizeBlockErase &&
          SelectRecommendedEraseMethod(recommendations, InterfaceType::Nvme) == EraseMethod::NvmeSanitizeBlockErase,
          "Block Erase has first priority for both SSD protocols");
    const auto disk = Ata();
    const auto method = EraseMethod::AtaSanitizeBlockErase;
    auto valid = [&](const DeviceSnapshot& current) { return ValidateEraseTarget(disk, current, method, L"ERASE").empty(); };
    Check(valid(disk), "Confirmed same SSD is eligible");
    for (const auto text : {L"", L"erase", L" ERASE", L"ERASE ", L"ERASE\n", L"ERASEX"})
        Check(!ValidateEraseTarget(disk, disk, method, text).empty(), "Confirmation must be literal ERASE");
    for (unsigned i = 0; i < 15; ++i) {
        auto changed = disk;
        switch (i) {
            case 0: changed.diskNumber++; break;
            case 1: changed.identity.model += L"x"; break;
            case 2: changed.identity.serial += L"x"; break;
            case 3: changed.identity.capacityBytes++; break;
            case 4: changed.identity.interfaceType = InterfaceType::Nvme; break;
            case 5: changed.identity.firmware += L"x"; break;
            case 6: changed.removable = true; break;
            case 7: changed.supported = false; break;
            case 8: changed.solidStateConfirmed = false; break;
            case 9: changed.protocolIdentityConfirmed = false; break;
            case 10: changed.identity.serial.clear(); break;
            case 11: changed.identity.capacityBytes = 0; break;
            case 12: changed.eraseCapabilities.ataSanitizeBlockErase = SupportState::Unknown; break;
            case 13: changed.controllerState.ataSecurity.enabled = true; break;
            case 14: changed.controllerState.ataSecurity.reported = false; break;
        }
        Check(!valid(changed), "Changed/unknown/unsupported identity or state is blocked");
    }
    auto frozen = disk; frozen.controllerState.ataSecurity.frozen = true;
    Check(!ValidateEraseTarget(disk, frozen, EraseMethod::AtaSecurityErase, L"ERASE").empty(), "Frozen Security Erase blocked");
    Check(valid(frozen), "Security frozen does not imply Sanitize frozen; separate status preflight required");
    Check(!ValidateEraseTarget(disk, disk, EraseMethod::NvmeSanitizeBlockErase, L"ERASE").empty(), "Cross-protocol command blocked");
    auto nvme = disk;
    nvme.identity.interfaceType = InterfaceType::Nvme;
    nvme.eraseCapabilities.nvmeSanitizeBlockErase = SupportState::Supported;
    nvme.eraseCapabilities.nvmeFormatSecureErase = SupportState::Supported;
    nvme.controllerState.nvmeFormatScope.reported = true;
    nvme.controllerState.nvmeFormatScope.sharedController = false;
    nvme.controllerState.nvmeFormatScope.namespaceCount = 1;
    nvme.controllerState.nvmeSanitize.available = true;
    Check(ValidateEraseTarget(nvme, nvme, EraseMethod::NvmeSanitizeBlockErase, L"ERASE").empty(), "Exclusive single-namespace NVMe eligible");
    for (unsigned i = 0; i < 7; ++i) {
        auto changed = nvme;
        switch (i) {
            case 0: changed.controllerState.nvmeFormatScope.namespaceCount = 2; break;
            case 1: changed.controllerState.nvmeFormatScope.sharedController = true; break;
            case 2: changed.controllerState.nvmeFormatScope.reported = false; break;
            case 3: changed.controllerState.nvmeSanitize.available = false; break;
            case 4: changed.controllerState.nvmeSanitize.state = NvmeSanitizeState::InProgress; break;
            case 5: changed.controllerState.nvmeSanitize.state = NvmeSanitizeState::Failed; break;
            case 6: changed.controllerState.nvmeSanitize.state = NvmeSanitizeState::Reserved; break;
        }
        Check(!ValidateEraseTarget(nvme, changed, EraseMethod::NvmeSanitizeBlockErase, L"ERASE").empty(), "Unknown/shared/busy NVMe blocked");
        Check(!ValidateEraseTarget(nvme, changed, EraseMethod::NvmeFormatSecureErase, L"ERASE").empty(), "Format cannot bypass sanitize/topology preflight");
    }
    auto block = MakeAtaSanitize(method);
    Check(block.extended && block.current[6] == 0xb4 && block.current[0] == 0x12 &&
          block.current[2] == 0x72 && block.current[3] == 0x45 && block.current[4] == 0x6b &&
          block.previous[2] == 0x42 && block.previous[3] == 0 && block.previous[4] == 0,
          "ATA block erase 48-bit signature and opcode");
    auto crypto = MakeAtaSanitize(EraseMethod::AtaSanitizeCryptoScramble);
    Check(crypto.current[0] == 0x11 && crypto.current[2] == 0x70 && crypto.current[3] == 0x79 &&
          crypto.current[4] == 0x72 && crypto.previous[2] == 0x43, "ATA crypto signature");
    auto overwrite = MakeAtaSanitize(EraseMethod::AtaSanitizeOverwrite);
    Check(overwrite.current[0] == 0x14 && overwrite.current[1] == 1 && overwrite.previous[3] == 0x57 &&
          overwrite.previous[4] == 0x4f && overwrite.current[2] == 0, "ATA hardware overwrite one pass zero pattern");
    auto statusCommand = MakeAtaSanitizeStatus();
    Check(statusCommand.current[0] == 0 && statusCommand.current[1] == 0 && statusCommand.previous[1] == 0,
          "Status query never clears a failure state");
    statusCommand.current[6] = 0x50; statusCommand.previous[1] = 0x40; statusCommand.current[3] = 0x80;
    auto status = DecodeAtaSanitizeStatus(statusCommand);
    Check(status.valid && status.inProgress && !status.succeeded && status.progress == 50.0L, "ATA real hardware progress");
    statusCommand.previous[1] = 0x80;
    Check(DecodeAtaSanitizeStatus(statusCommand).succeeded, "ATA successful completion");
    for (unsigned errorStatus : {0u, 0xffu, 0x51u, 0x70u, 0x58u, 0x80u}) {
        statusCommand.current[6] = static_cast<unsigned char>(errorStatus);
        Check(!DecodeAtaSanitizeStatus(statusCommand).valid, "Malformed/error/busy ATA status never succeeds");
    }
    Check(ValidRecoveryPassword(L"ssdw-erase") && ValidRecoveryPassword(std::wstring(32, L'x')), "Printable ASCII recovery password");
    for (const auto text : {L"", L"has space", L"line\n", L"пароль"})
        Check(!ValidRecoveryPassword(text), "Invalid recovery password blocked");
    Check(!ValidRecoveryPassword(std::wstring(33, L'x')), "ATA password limited to 32 bytes");
    auto password = MakeAtaPassword(L"AB", true);
    Check(password[0] == std::byte{2} && password[1] == std::byte{0} && password[2] == std::byte{'A'} &&
          password[3] == std::byte{'B'} && password[4] == std::byte{0} && password[511] == std::byte{0},
          "Enhanced user password layout and zeroed reserved fields");
    Check(NvmeSanitizeDword10(EraseMethod::NvmeSanitizeBlockErase) == 2 &&
          NvmeSanitizeDword10(EraseMethod::NvmeSanitizeCryptoErase) == 4 &&
          NvmeSanitizeDword10(EraseMethod::NvmeSanitizeOverwrite) == 0x13, "NVMe SANACT/OWPASS; no unrestricted exit");
    NvmeSanitizeStatus done;
    done.available = true; done.commandDword10 = 2; done.state = NvmeSanitizeState::Succeeded;
    Check(!NvmeSanitizeCompleted(done, 2), "Global Data Erased flag required");
    done.globalDataErased = true;
    Check(NvmeSanitizeCompleted(done, 2), "Confirmed matching NVMe completion");
    Check(!NvmeSanitizeCompleted(done, 4), "Different sanitize command cannot complete current request");
    done.state = NvmeSanitizeState::InProgress;
    Check(!NvmeSanitizeCompleted(done, 2), "In-progress is never success");

    // Readable unsupported disks (e.g. SATA HDD or USB drive) must never pass erase target validation,
    // even if capability fields were populated.
    auto readOnlyHdd = disk;
    readOnlyHdd.supported = false;
    readOnlyHdd.readable = true;
    readOnlyHdd.descriptorValid = true;
    readOnlyHdd.solidStateConfirmed = false;
    Check(!ValidateEraseTarget(readOnlyHdd, readOnlyHdd, EraseMethod::AtaSecurityErase, L"ERASE").empty(),
          "Read-only unsupported HDD/USB disk is strictly blocked from hardware erase");
    const auto diag = DescribeEraseTargetDiagnostics(disk, readOnlyHdd, EraseMethod::AtaSanitizeBlockErase, L"ERASE");
    Check(diag.find(L"TargetValidation[") != std::wstring::npos && diag.find(L"Fixture SSD") != std::wstring::npos,
          "Diagnostic target summary formats selected and current fields");
    const auto wire = FormatAtaCommandWire(L"[IOCTL] ATA_SUBMIT", block, 0x04, 30, false);
    Check(wire.find(L"6:CMD/ST=B4") != std::wstring::npos && wire.find(L"0:F/E=12") != std::wstring::npos,
          "Diagnostic ATA wire formatter logs taskfile opcodes and features");

    if (failures) return 1;
    std::cout << "All erase policy and wire-format tests passed.\n";
    return 0;
}
