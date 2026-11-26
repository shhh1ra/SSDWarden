#include "nvme/NvmeIdentify.h"

#include "common/Text.h"

#include <algorithm>
#include <limits>

namespace ssdw {
namespace {

std::wstring FixedAscii(std::span<const std::byte> data) {
    std::string value;
    value.reserve(data.size());
    for (const std::byte item : data) {
        const auto character = std::to_integer<unsigned char>(item);
        value.push_back(character >= 0x20 && character < 0x7f ? static_cast<char>(character) : '?');
    }
    while (!value.empty() && (value.back() == ' ' || value.back() == '?')) value.pop_back();
    return Trim(Utf8ToWide(value));
}

bool Bit(const std::uint32_t value, const unsigned int bit) {
    return (value & (1u << bit)) != 0;
}

}  // namespace

NvmeIdentifyResult ParseNvmeIdentifyController(const std::span<const std::byte> data,
                                               const std::uint64_t fallbackCapacityBytes) {
    NvmeIdentifyResult result;
    result.identity.interfaceType = InterfaceType::Nvme;
    if (data.size() < 4096) {
        result.error = L"NVMe Identify Controller response is shorter than 4096 bytes.";
        return result;
    }

    const std::uint16_t vendorId = ReadLe16(data.data());
    result.identity.serial = FixedAscii(data.subspan(4, 20));
    result.identity.model = FixedAscii(data.subspan(24, 40));
    result.identity.firmware = FixedAscii(data.subspan(64, 8));
    result.identity.capacityBytes = fallbackCapacityBytes;
    result.namespaceCount = ReadLe32(data.data() + 516);
    if (vendorId == 0 || vendorId == 0xffffu || result.identity.model.empty() || result.namespaceCount == 0 ||
        result.namespaceCount == 0xffffffffu) {
        result.error = L"Malformed NVMe Identify Controller response.";
        return result;
    }

    // NVMe Identify Controller offsets from the public NVMe layout exposed by
    // Windows nvme.h: OACS at 256, SANICAP at 328, FNA at 524.
    const std::uint16_t optionalAdminCommands = ReadLe16(data.data() + 256);
    const std::uint32_t sanitizeCapabilities = ReadLe32(data.data() + 328);
    const std::uint8_t formatAttributes = std::to_integer<std::uint8_t>(data[524]);

    result.formatScope.reported = true;
    result.formatScope.sharedController = data[76] != std::byte{0};
    result.formatScope.formatAppliesToAllNamespaces = Bit(formatAttributes, 0);
    result.formatScope.secureEraseAppliesToAllNamespaces = Bit(formatAttributes, 1);
    result.formatScope.cryptographicEraseSupported = Bit(formatAttributes, 2);
    result.formatScope.formatAllNamespacesIdentifierSupported = Bit(formatAttributes, 3);
    result.formatScope.namespaceCount = result.namespaceCount;

    result.eraseCapabilities.nvmeSanitizeCryptoErase =
        Bit(sanitizeCapabilities, 0) ? SupportState::Supported : SupportState::Unsupported;
    result.eraseCapabilities.nvmeSanitizeBlockErase =
        Bit(sanitizeCapabilities, 1) ? SupportState::Supported : SupportState::Unsupported;
    result.eraseCapabilities.nvmeSanitizeOverwrite =
        Bit(sanitizeCapabilities, 2) ? SupportState::Supported : SupportState::Unsupported;
    const bool formatNvmSupported = Bit(optionalAdminCommands, 1);
    result.eraseCapabilities.nvmeFormatSecureErase =
        formatNvmSupported ? SupportState::Supported : SupportState::Unsupported;

    // FNA bit 2 indicates cryptographic erase support for Format NVM. It is
    // deliberately not merged with Sanitize Crypto Erase: they are distinct paths.
    result.eraseCapabilities.recommended =
        SelectRecommendedEraseMethod(result.eraseCapabilities, InterfaceType::Nvme);
    result.valid = true;
    return result;
}

std::optional<std::uint64_t> ParseNvmeNamespaceCapacity(const std::span<const std::byte> data) {
    if (data.size() < 192) return std::nullopt;
    const std::uint64_t namespaceSize = ReadLe64(data.data());
    const std::uint8_t formattedLba = std::to_integer<std::uint8_t>(data[26]);
    const std::size_t formatIndex = formattedLba & 0x0fu;
    const std::size_t formatOffset = 128 + formatIndex * 4;
    if (formatOffset + 4 > data.size()) return std::nullopt;
    const unsigned int lbaExponent = std::to_integer<unsigned int>(data[formatOffset + 2]);
    if (namespaceSize == 0 || lbaExponent >= 64) return std::nullopt;
    if (namespaceSize > (std::numeric_limits<std::uint64_t>::max() >> lbaExponent)) {
        return std::nullopt;
    }
    return namespaceSize << lbaExponent;
}

}  // namespace ssdw
