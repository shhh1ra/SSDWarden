#include "erase/ErasePolicy.h"

#include "common/Text.h"

#include <cwchar>
#include <sstream>
#include <stdexcept>

namespace ssdw {

bool IsAtaSecurityErase(const EraseMethod method) {
    return method == EraseMethod::AtaSecurityErase || method == EraseMethod::AtaEnhancedSecurityErase;
}

SupportState MethodSupport(const EraseCapabilities& c, const EraseMethod m) {
    switch (m) {
        case EraseMethod::AtaSanitizeBlockErase: return c.ataSanitizeBlockErase;
        case EraseMethod::AtaSanitizeCryptoScramble: return c.ataSanitizeCryptoScramble;
        case EraseMethod::AtaSanitizeOverwrite: return c.ataSanitizeOverwrite;
        case EraseMethod::AtaSecurityErase: return c.ataSecurityErase;
        case EraseMethod::AtaEnhancedSecurityErase: return c.ataEnhancedSecurityErase;
        case EraseMethod::NvmeSanitizeBlockErase: return c.nvmeSanitizeBlockErase;
        case EraseMethod::NvmeSanitizeCryptoErase: return c.nvmeSanitizeCryptoErase;
        case EraseMethod::NvmeSanitizeOverwrite: return c.nvmeSanitizeOverwrite;
        case EraseMethod::NvmeFormatSecureErase: return c.nvmeFormatSecureErase;
    }
    return SupportState::Unsupported;
}

std::wstring ValidateEraseTarget(const DeviceSnapshot& selected, const DeviceSnapshot& current,
                                const EraseMethod method, const std::wstring_view confirmation) {
    if (confirmation != L"ERASE") return L"Type ERASE exactly to confirm data destruction.";
    for (const auto* disk : {&selected, &current}) {
        if (!disk->supported || disk->removable || !disk->solidStateConfirmed ||
            !disk->protocolIdentityConfirmed || disk->identity.model.empty() ||
            disk->identity.serial.empty() || disk->identity.capacityBytes == 0)
            return L"Erase blocked: complete, supported physical SSD identity is required.";
    }
    const auto& a = selected.identity;
    const auto& b = current.identity;
    if (selected.diskNumber != current.diskNumber || a.model != b.model || a.serial != b.serial ||
        a.capacityBytes != b.capacityBytes || a.interfaceType != b.interfaceType || a.firmware != b.firmware)
        return L"Erase blocked: drive identity changed. Refresh and confirm the drive again.";
    const bool ataMethod = method == EraseMethod::AtaSanitizeBlockErase ||
        method == EraseMethod::AtaSanitizeCryptoScramble || method == EraseMethod::AtaSanitizeOverwrite ||
        IsAtaSecurityErase(method);
    if ((ataMethod && b.interfaceType != InterfaceType::Ata) ||
        (!ataMethod && b.interfaceType != InterfaceType::Nvme))
        return L"Erase blocked: method does not match the physical drive protocol.";
    if (MethodSupport(current.eraseCapabilities, method) != SupportState::Supported ||
        MethodSupport(selected.eraseCapabilities, method) != SupportState::Supported)
        return L"The selected hardware erase method is not confirmed as supported.";
    if (ataMethod) {
        const auto& security = current.controllerState.ataSecurity;
        if (!security.reported || security.enabled || security.locked || security.countExpired)
            return L"Erase blocked: ATA security state is unknown, enabled, locked, or exhausted.";
        if (IsAtaSecurityErase(method) && security.frozen)
            return L"Erase blocked: ATA Security is frozen. Use a suitable offline environment.";
    } else {
        // Sanitize is controller-wide. NN=1 is deliberately required until a
        // complete namespace/subsystem topology can be proven and confirmed.
        const auto& scope = current.controllerState.nvmeFormatScope;
        if (!scope.reported || scope.namespaceCount != 1 || scope.sharedController)
            return L"Erase blocked: multi-namespace or unknown NVMe controller scope.";
        const auto& capabilities = current.eraseCapabilities;
        const bool hasSanitize = capabilities.nvmeSanitizeBlockErase == SupportState::Supported ||
            capabilities.nvmeSanitizeCryptoErase == SupportState::Supported ||
            capabilities.nvmeSanitizeOverwrite == SupportState::Supported;
        if (hasSanitize || method != EraseMethod::NvmeFormatSecureErase) {
            const auto& status = current.controllerState.nvmeSanitize;
            if (!status.available || status.state == NvmeSanitizeState::Reserved ||
                status.state == NvmeSanitizeState::Failed || status.state == NvmeSanitizeState::InProgress)
                return L"Erase blocked: sanitize status is unavailable, failed, or already in progress.";
        }
    }
    return {};
}

std::wstring DescribeEraseTargetDiagnostics(const DeviceSnapshot& selected, const DeviceSnapshot& current,
                                            const EraseMethod method, const std::wstring_view confirmation) {
    std::wostringstream out;
    out << L"TargetValidation[method=" << ToString(method)
        << L", confirmMatch=" << (confirmation == L"ERASE" ? 1 : 0)
        << L", confirmLen=" << confirmation.size()
        << L" | selected: disk=" << selected.diskNumber
        << L", bus=" << DescribeBusType(selected.busType) << L"(" << selected.busType << L")"
        << L", supported=" << selected.supported
        << L", readable=" << selected.readable
        << L", removable=" << selected.removable
        << L", ssdConfirmed=" << selected.solidStateConfirmed
        << L", protoIdConfirmed=" << selected.protocolIdentityConfirmed
        << L", iface=" << ToString(selected.identity.interfaceType)
        << L", model=\"" << selected.identity.model << L"\""
        << L", serial=\"" << selected.identity.serial << L"\""
        << L", fw=\"" << selected.identity.firmware << L"\""
        << L", cap=" << selected.identity.capacityBytes
        << L", methodSupport=" << ToString(MethodSupport(selected.eraseCapabilities, method))
        << L" | current: disk=" << current.diskNumber
        << L", bus=" << DescribeBusType(current.busType) << L"(" << current.busType << L")"
        << L", supported=" << current.supported
        << L", readable=" << current.readable
        << L", removable=" << current.removable
        << L", ssdConfirmed=" << current.solidStateConfirmed
        << L", protoIdConfirmed=" << current.protocolIdentityConfirmed
        << L", iface=" << ToString(current.identity.interfaceType)
        << L", model=\"" << current.identity.model << L"\""
        << L", serial=\"" << current.identity.serial << L"\""
        << L", fw=\"" << current.identity.firmware << L"\""
        << L", cap=" << current.identity.capacityBytes
        << L", methodSupport=" << ToString(MethodSupport(current.eraseCapabilities, method));
    if (current.identity.interfaceType == InterfaceType::Ata || selected.identity.interfaceType == InterfaceType::Ata) {
        const auto& s = current.controllerState.ataSecurity;
        out << L" | ataSec: reported=" << s.reported << L", supported=" << s.supported
            << L", enabled=" << s.enabled << L", locked=" << s.locked
            << L", frozen=" << s.frozen << L", countExpired=" << s.countExpired
            << L", enhanced=" << s.enhancedEraseSupported << L", maxLevel=" << s.maximumSecurityLevel;
    }
    if (current.identity.interfaceType == InterfaceType::Nvme || selected.identity.interfaceType == InterfaceType::Nvme) {
        const auto& scope = current.controllerState.nvmeFormatScope;
        const auto& san = current.controllerState.nvmeSanitize;
        wchar_t cdw10Hex[16]{};
        swprintf_s(cdw10Hex, L"0x%08X", static_cast<unsigned int>(san.commandDword10));
        out << L" | nvmeScope: reported=" << scope.reported << L", nsCount=" << scope.namespaceCount
            << L", shared=" << scope.sharedController << L", fmtAllNs=" << scope.formatAppliesToAllNamespaces
            << L", sesAllNs=" << scope.secureEraseAppliesToAllNamespaces
            << L", crypto=" << scope.cryptographicEraseSupported
            << L" | nvmeSanitize: avail=" << san.available << L", state=" << ToString(san.state)
            << L", gde=" << san.globalDataErased << L", cdw10=" << cdw10Hex
            << L", owPasses=" << static_cast<unsigned>(san.overwritePassesCompleted);
        if (san.progressPercent) out << L", progress=" << FormatDecimal(*san.progressPercent, 2) << L"%";
    }
    out << L"]";
    return out.str();
}

std::wstring FormatAtaCommandWire(const std::wstring_view phase, const AtaEraseCommand& command,
                                  const unsigned long flags, const unsigned long timeoutSeconds,
                                  const bool hasDataOutPayload) {
    auto fmtRegs = [](const std::array<unsigned char, 8>& r) {
        wchar_t buf[128]{};
        swprintf_s(buf, L"[0:F/E=%02X 1:SC=%02X 2:LL=%02X 3:LM=%02X 4:LH=%02X 5:DEV=%02X 6:CMD/ST=%02X 7:R=%02X]",
                   static_cast<unsigned int>(r[0]), static_cast<unsigned int>(r[1]),
                   static_cast<unsigned int>(r[2]), static_cast<unsigned int>(r[3]),
                   static_cast<unsigned int>(r[4]), static_cast<unsigned int>(r[5]),
                   static_cast<unsigned int>(r[6]), static_cast<unsigned int>(r[7]));
        return std::wstring(buf);
    };
    wchar_t hdr[128]{};
    swprintf_s(hdr, L" flags=0x%04lX ext48=%d timeout=%lus pioDataOut512=%d ",
               flags, command.extended ? 1 : 0, timeoutSeconds, hasDataOutPayload ? 1 : 0);
    return std::wstring(phase) + hdr + L"cur=" + fmtRegs(command.current) + L" prev=" + fmtRegs(command.previous);
}

bool ValidRecoveryPassword(const std::wstring_view password) {
    if (password.empty() || password.size() > 32) return false;
    for (const wchar_t c : password) if (c < 0x21 || c > 0x7e) return false;
    return true;
}

AtaEraseCommand MakeAtaSanitizeStatus() {
    AtaEraseCommand command;
    command.extended = true;
    command.current[6] = 0xb4; // ACS-4 SANITIZE DEVICE; feature 0000h, no clearing bits.
    return command;
}

AtaEraseCommand MakeAtaSanitize(const EraseMethod method) {
    auto command = MakeAtaSanitizeStatus();
    std::uint64_t lba = 0;
    switch (method) {
        case EraseMethod::AtaSanitizeBlockErase:
            command.current[0] = 0x12;
            lba = 0x426b4572ull; // ACS-4 "BkEr" signature in LBA[31:0].
            break;
        case EraseMethod::AtaSanitizeCryptoScramble:
            command.current[0] = 0x11;
            lba = 0x43727970ull; // ACS-4 "Cryp" signature in LBA[31:0].
            break;
        case EraseMethod::AtaSanitizeOverwrite:
            command.current[0] = 0x14;
            command.current[1] = 1; // One hardware overwrite pass, failure mode policy 0.
            lba = 0x4f5700000000ull; // ACS-4 "OW" in LBA[47:32]; zero pattern.
            break;
        default: throw std::invalid_argument("Not an ATA sanitize method");
    }
    for (unsigned i = 0; i != 3; ++i) {
        command.current[2 + i] = static_cast<unsigned char>(lba >> (8 * i));
        command.previous[2 + i] = static_cast<unsigned char>(lba >> (8 * (i + 3)));
    }
    return command;
}

std::array<std::byte, 512> MakeAtaPassword(const std::wstring_view password, const bool enhanced) {
    if (!ValidRecoveryPassword(password)) throw std::invalid_argument("Invalid ATA recovery password");
    std::array<std::byte, 512> data{};
    data[0] = enhanced ? std::byte{2} : std::byte{0}; // User password; normal/high security.
    for (std::size_t i = 0; i != password.size(); ++i) data[2 + i] = static_cast<std::byte>(password[i]);
    return data;
}

AtaSanitizeStatus DecodeAtaSanitizeStatus(const AtaEraseCommand& response) {
    AtaSanitizeStatus status;
    const unsigned taskStatus = response.current[6];
    const unsigned count = response.current[1] | (static_cast<unsigned>(response.previous[1]) << 8);
    // BSY/DRQ/DF/ERR are never successful command completion.
    status.valid = taskStatus != 0 && taskStatus != 0xff && (taskStatus & 0xa9u) == 0 &&
                   (count & 0x0fffu) == 0;
    status.frozen = (count & 0x2000u) != 0;
    status.inProgress = (count & 0x4000u) != 0;
    status.succeeded = (count & 0x8000u) != 0 && !status.inProgress;
    const unsigned progress = response.current[2] | (static_cast<unsigned>(response.current[3]) << 8);
    status.progress = static_cast<long double>(progress) * 100.0L / 65536.0L;
    return status;
}

std::uint32_t NvmeSanitizeDword10(const EraseMethod method) {
    switch (method) {
        case EraseMethod::NvmeSanitizeBlockErase: return 2;
        case EraseMethod::NvmeSanitizeCryptoErase: return 4;
        case EraseMethod::NvmeSanitizeOverwrite: return 3 | (1u << 4); // OWPASS=1, AUSE/NDAS=0.
        default: throw std::invalid_argument("Not an NVMe sanitize method");
    }
}

bool NvmeSanitizeCompleted(const NvmeSanitizeStatus& status, const std::uint32_t submittedDword10) {
    return status.available && status.commandDword10 == submittedDword10 &&
        (status.state == NvmeSanitizeState::Succeeded ||
         status.state == NvmeSanitizeState::SucceededWithDeallocation) && status.globalDataErased;
}

}  // namespace ssdw
