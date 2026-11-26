#include "common/Models.h"

#include <windows.h>
#include <winioctl.h>

namespace ssdw {

std::wstring ToString(const InterfaceType value) {
    switch (value) {
        case InterfaceType::Ata: return L"SATA SSD";
        case InterfaceType::Nvme: return L"NVMe SSD";
        case InterfaceType::Unsupported: return L"Unsupported device";
    }
    return L"Unsupported device";
}

std::wstring ToString(const SupportState value) {
    switch (value) {
        case SupportState::Supported: return L"Supported";
        case SupportState::Unsupported: return L"Unsupported";
        case SupportState::Unknown: return L"Unknown";
    }
    return L"Unknown";
}

std::wstring ToString(const HealthState value) {
    switch (value) {
        case HealthState::Good: return L"GOOD";
        case HealthState::Warning: return L"WARNING";
        case HealthState::Critical: return L"CRITICAL";
        case HealthState::Unknown: return L"UNKNOWN";
    }
    return L"UNKNOWN";
}

std::wstring ToString(const EraseMethod value) {
    switch (value) {
        case EraseMethod::AtaSanitizeBlockErase: return L"ATA Sanitize Block Erase";
        case EraseMethod::AtaSanitizeCryptoScramble: return L"ATA Sanitize Crypto Scramble";
        case EraseMethod::AtaSanitizeOverwrite: return L"ATA Sanitize Overwrite";
        case EraseMethod::AtaEnhancedSecurityErase: return L"ATA Enhanced Security Erase";
        case EraseMethod::AtaSecurityErase: return L"ATA Security Erase";
        case EraseMethod::NvmeSanitizeBlockErase: return L"NVMe Sanitize Block Erase";
        case EraseMethod::NvmeSanitizeCryptoErase: return L"NVMe Sanitize Crypto Erase";
        case EraseMethod::NvmeSanitizeOverwrite: return L"NVMe Sanitize Overwrite";
        case EraseMethod::NvmeFormatSecureErase: return L"NVMe Format NVM Secure Erase";
    }
    return L"Unknown";
}

std::wstring ToString(const MatchConfidence value) {
    switch (value) {
        case MatchConfidence::ExactModel: return L"Exact model";
        case MatchConfidence::ModelAlias: return L"Model alias";
        case MatchConfidence::FamilyCapacity: return L"Family + capacity";
        case MatchConfidence::Ambiguous: return L"Ambiguous";
        case MatchConfidence::NotFound: return L"Not found";
    }
    return L"Not found";
}

std::wstring ToString(const NvmeSanitizeState value) {
    switch (value) {
        case NvmeSanitizeState::NeverStarted: return L"Never started";
        case NvmeSanitizeState::Succeeded: return L"Completed successfully";
        case NvmeSanitizeState::InProgress: return L"In progress";
        case NvmeSanitizeState::Failed: return L"Failed";
        case NvmeSanitizeState::SucceededWithDeallocation:
            return L"Completed with logical-block deallocation";
        case NvmeSanitizeState::Reserved: return L"Reserved / unknown state";
    }
    return L"Reserved / unknown state";
}

std::wstring DescribeBusType(const unsigned int busType) {
    switch (busType) {
        case 0x00: return L"Unknown";
        case 0x01: return L"SCSI";
        case 0x02: return L"ATAPI";
        case 0x03: return L"ATA";
        case 0x04: return L"IEEE 1394";
        case 0x05: return L"SSA";
        case 0x06: return L"Fibre Channel";
        case 0x07: return L"USB";
        case 0x08: return L"RAID";
        case 0x09: return L"iSCSI";
        case 0x0A: return L"SAS";
        case 0x0B: return L"SATA";
        case 0x0C: return L"SD";
        case 0x0D: return L"MMC";
        case 0x0E: return L"Virtual";
        case 0x0F: return L"File-Backed Virtual";
        case 0x10: return L"Storage Spaces";
        case 0x11: return L"NVMe";
        case 0x12: return L"SCM";
        case 0x13: return L"UFS";
        default: return L"Bus#" + std::to_wstring(busType);
    }
}

std::wstring DescribeTransport(const DeviceSnapshot& disk) {
    if (disk.supported) return ToString(disk.identity.interfaceType);
    const auto bus = static_cast<STORAGE_BUS_TYPE>(disk.busType);
    if (bus == BusTypeSata) {
        if (disk.removable) return L"SATA Removable";
        return disk.solidStateConfirmed ? L"SATA SSD (read-only)" : L"SATA HDD / Non-SSD";
    }
    if (bus == BusTypeNvme) return disk.removable ? L"NVMe Removable" : L"NVMe (read-only)";
    if (bus == BusTypeUsb) return disk.removable ? L"USB Removable" : L"USB Storage";
    if (bus == BusTypeVirtual || bus == BusTypeFileBackedVirtual) return L"Virtual Disk";
    if (bus == BusTypeSd || bus == BusTypeMmc) return L"SD/MMC";
    if (bus != BusTypeUnknown) {
        const auto name = DescribeBusType(disk.busType);
        return disk.removable ? name + L" Removable" : name;
    }
    if (disk.identity.interfaceType == InterfaceType::Ata) return L"SATA (read-only)";
    if (disk.identity.interfaceType == InterfaceType::Nvme) return L"NVMe (read-only)";
    return L"Unsupported device";
}

std::optional<EraseMethod> SelectRecommendedEraseMethod(const EraseCapabilities& capabilities,
                                                        const InterfaceType interfaceType) {
    if (interfaceType == InterfaceType::Ata) {
        if (capabilities.ataSanitizeBlockErase == SupportState::Supported) {
            return EraseMethod::AtaSanitizeBlockErase;
        }
        if (capabilities.ataEnhancedSecurityErase == SupportState::Supported) {
            return EraseMethod::AtaEnhancedSecurityErase;
        }
        if (capabilities.ataSecurityErase == SupportState::Supported) {
            return EraseMethod::AtaSecurityErase;
        }
        if (capabilities.ataSanitizeOverwrite == SupportState::Supported) {
            return EraseMethod::AtaSanitizeOverwrite;
        }
        return std::nullopt;
    }

    if (interfaceType == InterfaceType::Nvme) {
        if (capabilities.nvmeSanitizeBlockErase == SupportState::Supported) {
            return EraseMethod::NvmeSanitizeBlockErase;
        }
        if (capabilities.nvmeFormatSecureErase == SupportState::Supported) {
            return EraseMethod::NvmeFormatSecureErase;
        }
        if (capabilities.nvmeSanitizeOverwrite == SupportState::Supported) {
            return EraseMethod::NvmeSanitizeOverwrite;
        }
    }
    return std::nullopt;
}

bool HasSupportedEraseMethod(const EraseCapabilities& capabilities, const InterfaceType interfaceType) {
    if (SelectRecommendedEraseMethod(capabilities, interfaceType).has_value()) return true;
    // Crypto-only devices remain usable through explicit method selection, but
    // key rotation is not recommended for the full-clear/performance-use case.
    if (interfaceType == InterfaceType::Ata)
        return capabilities.ataSanitizeCryptoScramble == SupportState::Supported;
    if (interfaceType == InterfaceType::Nvme)
        return capabilities.nvmeSanitizeCryptoErase == SupportState::Supported;
    return false;
}

}  // namespace ssdw
