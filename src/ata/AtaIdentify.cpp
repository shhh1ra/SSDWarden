#include "ata/AtaIdentify.h"

#include "common/Text.h"

#include <limits>

namespace ssdw {
namespace {

bool Bit(const std::uint16_t value, const unsigned int bit) {
    return (value & (static_cast<std::uint16_t>(1u) << bit)) != 0;
}

bool CommandSetWordsValid(const std::array<std::uint16_t, 256>& words) {
    return Bit(words[83], 14) && !Bit(words[83], 15);
}

bool IntegrityChecksumValidIfPresent(const std::array<std::uint16_t, 256>& words) {
    // Word 255 low byte 0xA5 declares that the byte checksum is present.
    if ((words[255] & 0xffu) != 0xa5u) return true;
    unsigned int sum = 0;
    for (const std::uint16_t word : words) {
        sum += word & 0xffu;
        sum += (word >> 8) & 0xffu;
    }
    return (sum & 0xffu) == 0;
}

std::uint64_t CapacityFromIdentify(const std::array<std::uint16_t, 256>& words) {
    std::uint64_t sectors = 0;
    if (CommandSetWordsValid(words) && Bit(words[83], 10)) {
        sectors = static_cast<std::uint64_t>(words[100]) |
                  (static_cast<std::uint64_t>(words[101]) << 16) |
                  (static_cast<std::uint64_t>(words[102]) << 32) |
                  (static_cast<std::uint64_t>(words[103]) << 48);
    } else {
        sectors = static_cast<std::uint64_t>(words[60]) |
                  (static_cast<std::uint64_t>(words[61]) << 16);
    }
    if (sectors > std::numeric_limits<std::uint64_t>::max() / 512u) return 0;
    return sectors * 512u;
}

}  // namespace

AtaIdentifyResult ParseAtaIdentify(const std::array<std::uint16_t, 256>& words,
                                   const std::uint64_t fallbackCapacityBytes) {
    AtaIdentifyResult result;
    result.identity.interfaceType = InterfaceType::Ata;

    if ((words[0] == 0 || words[0] == 0xffffu) || !IntegrityChecksumValidIfPresent(words)) {
        result.error = L"Malformed ATA IDENTIFY response.";
        return result;
    }

    result.identity.serial = AtaSwappedString(words, 10, 10);
    result.identity.firmware = AtaSwappedString(words, 23, 4);
    result.identity.model = AtaSwappedString(words, 27, 20);
    if (result.identity.model.empty()) {
        result.error = L"ATA IDENTIFY did not contain a model string.";
        return result;
    }

    result.identity.capacityBytes = fallbackCapacityBytes != 0
                                        ? fallbackCapacityBytes
                                        : CapacityFromIdentify(words);
    result.solidState = words[217] == 1;

    const bool commandSetValid = CommandSetWordsValid(words);
    result.smartSupported = commandSetValid && Bit(words[82], 0);

    // Word 59 bits 12..15 are named by the Windows IDENTIFY_DEVICE_DATA
    // definition as SanitizeFeatureSupported, CryptoScrambleExtCommandSupported,
    // OverwriteExtCommandSupported, and BlockEraseExtCommandSupported.
    const bool sanitizeFeature = Bit(words[59], 12);
    result.eraseCapabilities.ataSanitizeCryptoScramble =
        sanitizeFeature ? (Bit(words[59], 13) ? SupportState::Supported : SupportState::Unsupported)
                        : SupportState::Unsupported;
    result.eraseCapabilities.ataSanitizeOverwrite =
        sanitizeFeature ? (Bit(words[59], 14) ? SupportState::Supported : SupportState::Unsupported)
                        : SupportState::Unsupported;
    result.eraseCapabilities.ataSanitizeBlockErase =
        sanitizeFeature ? (Bit(words[59], 15) ? SupportState::Supported : SupportState::Unsupported)
                        : SupportState::Unsupported;

    if (words[59] == 0xffffu) {
        result.eraseCapabilities.ataSanitizeBlockErase = SupportState::Unknown;
        result.eraseCapabilities.ataSanitizeCryptoScramble = SupportState::Unknown;
        result.eraseCapabilities.ataSanitizeOverwrite = SupportState::Unknown;
    }

    if (commandSetValid && words[128] != 0xffffu) {
        const bool securitySupported = Bit(words[82], 1) && Bit(words[128], 0);
        result.securityState.reported = true;
        result.securityState.supported = securitySupported;
        result.securityState.enabled = Bit(words[128], 1);
        result.securityState.locked = Bit(words[128], 2);
        result.securityState.frozen = Bit(words[128], 3);
        result.securityState.countExpired = Bit(words[128], 4);
        result.securityState.enhancedEraseSupported = Bit(words[128], 5);
        result.securityState.maximumSecurityLevel = Bit(words[128], 8);
        result.eraseCapabilities.ataSecurityErase =
            securitySupported ? SupportState::Supported : SupportState::Unsupported;
        result.eraseCapabilities.ataEnhancedSecurityErase =
            securitySupported && Bit(words[128], 5) ? SupportState::Supported
                                                    : SupportState::Unsupported;
    }

    result.eraseCapabilities.recommended =
        SelectRecommendedEraseMethod(result.eraseCapabilities, InterfaceType::Ata);
    result.valid = true;
    return result;
}

}  // namespace ssdw
