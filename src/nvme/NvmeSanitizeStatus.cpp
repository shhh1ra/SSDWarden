#include "nvme/NvmeSanitizeStatus.h"

#include "common/Text.h"

#include <cstdint>
#include <optional>

namespace ssdw {
namespace {

std::optional<std::uint32_t> ParseEstimatedSeconds(const std::byte* data) {
    const std::uint32_t value = ReadLe32(data);
    if (value == 0xffffffffu) return std::nullopt;
    return value;
}

NvmeSanitizeState ParseState(const std::uint16_t sanitizeStatus) {
    switch (sanitizeStatus & 0x7u) {
        case 0: return NvmeSanitizeState::NeverStarted;
        case 1: return NvmeSanitizeState::Succeeded;
        case 2: return NvmeSanitizeState::InProgress;
        case 3: return NvmeSanitizeState::Failed;
        case 4: return NvmeSanitizeState::SucceededWithDeallocation;
        default: return NvmeSanitizeState::Reserved;
    }
}

}  // namespace

NvmeSanitizeStatusParseResult ParseNvmeSanitizeStatusLog(
    const std::span<const std::byte> data) {
    NvmeSanitizeStatusParseResult result;
    if (data.size() < 512) {
        result.error = L"NVMe Sanitize Status log is shorter than 512 bytes.";
        return result;
    }

    const std::uint16_t progress = ReadLe16(data.data());
    const std::uint16_t sanitizeStatus = ReadLe16(data.data() + 2);
    result.status.available = true;
    result.status.state = ParseState(sanitizeStatus);
    result.status.globalDataErased = (sanitizeStatus & (1u << 8)) != 0;
    result.status.overwritePassesCompleted =
        static_cast<std::uint8_t>((sanitizeStatus >> 3) & 0x1fu);
    result.status.commandDword10 = ReadLe32(data.data() + 4);
    result.status.estimatedOverwriteSeconds = ParseEstimatedSeconds(data.data() + 8);
    result.status.estimatedBlockEraseSeconds = ParseEstimatedSeconds(data.data() + 12);
    result.status.estimatedCryptoEraseSeconds = ParseEstimatedSeconds(data.data() + 16);

    // SPROG is a numerator with a 65,536 denominator and is meaningful only
    // while SSTAT reports an operation in progress. No elapsed-time estimate is used.
    if (result.status.state == NvmeSanitizeState::InProgress && progress != 0xffffu) {
        result.status.progressPercent =
            static_cast<long double>(progress) * 100.0L / 65536.0L;
    }

    result.valid = true;
    return result;
}

}  // namespace ssdw

