#include "common/Models.h"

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

std::optional<EraseMethod> SelectRecommendedEraseMethod(const EraseCapabilities& capabilities,
                                                        const InterfaceType interfaceType) {
    if (interfaceType == InterfaceType::Ata) {
        if (capabilities.ataSanitizeBlockErase == SupportState::Supported) {
            return EraseMethod::AtaSanitizeBlockErase;
        }
        if (capabilities.ataSanitizeCryptoScramble == SupportState::Supported) {
            return EraseMethod::AtaSanitizeCryptoScramble;
        }
        if (capabilities.ataEnhancedSecurityErase == SupportState::Supported) {
            return EraseMethod::AtaEnhancedSecurityErase;
        }
        if (capabilities.ataSecurityErase == SupportState::Supported) {
            return EraseMethod::AtaSecurityErase;
        }
        return std::nullopt;
    }

    if (interfaceType == InterfaceType::Nvme) {
        if (capabilities.nvmeSanitizeBlockErase == SupportState::Supported) {
            return EraseMethod::NvmeSanitizeBlockErase;
        }
        if (capabilities.nvmeSanitizeCryptoErase == SupportState::Supported) {
            return EraseMethod::NvmeSanitizeCryptoErase;
        }
        if (capabilities.nvmeFormatSecureErase == SupportState::Supported) {
            return EraseMethod::NvmeFormatSecureErase;
        }
    }
    return std::nullopt;
}

}  // namespace ssdw
