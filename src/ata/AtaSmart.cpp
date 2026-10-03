#include "ata/AtaSmart.h"

#include "common/Text.h"

#include <algorithm>
#include <map>

namespace ssdw {
namespace {

bool ChecksumValid(const std::array<std::byte, 512>& data) {
    unsigned int sum = 0;
    for (const std::byte value : data) sum += std::to_integer<unsigned int>(value);
    return (sum & 0xffu) == 0;
}

std::uint64_t ReadRaw48(const std::byte* data) {
    std::uint64_t value = 0;
    for (std::size_t index = 0; index < 6; ++index) {
        value |= static_cast<std::uint64_t>(std::to_integer<unsigned int>(data[index])) << (index * 8);
    }
    return value;
}

std::map<std::uint8_t, std::uint8_t> ParseThresholds(
    const std::optional<std::array<std::byte, 512>>& thresholdData) {
    std::map<std::uint8_t, std::uint8_t> result;
    if (!thresholdData.has_value() || !ChecksumValid(*thresholdData)) return result;
    for (std::size_t index = 0; index < 30; ++index) {
        const std::size_t offset = 2 + index * 12;
        const auto id = std::to_integer<std::uint8_t>((*thresholdData)[offset]);
        if (id != 0) result[id] = std::to_integer<std::uint8_t>((*thresholdData)[offset + 1]);
    }
    return result;
}

const SmartAttribute* FindAttribute(const std::vector<SmartAttribute>& attributes,
                                    const std::uint8_t id) {
    const auto iterator = std::find_if(attributes.begin(), attributes.end(), [id](const auto& item) {
        return item.id == id;
    });
    return iterator == attributes.end() ? nullptr : &*iterator;
}

}  // namespace

AtaSmartParseResult ParseAtaSmart(const std::array<std::byte, 512>& data,
                                  const std::optional<std::array<std::byte, 512>>& thresholds,
                                  const std::optional<bool> thresholdExceeded) {
    AtaSmartParseResult result;
    if (!ChecksumValid(data)) {
        result.error = L"SMART READ DATA checksum is invalid.";
        return result;
    }

    const auto thresholdMap = ParseThresholds(thresholds);
    for (std::size_t index = 0; index < 30; ++index) {
        const std::size_t offset = 2 + index * 12;
        SmartAttribute attribute;
        attribute.id = std::to_integer<std::uint8_t>(data[offset]);
        if (attribute.id == 0) continue;
        attribute.current = std::to_integer<std::uint8_t>(data[offset + 3]);
        attribute.worst = std::to_integer<std::uint8_t>(data[offset + 4]);
        attribute.raw = ReadRaw48(data.data() + offset + 5);
        if (const auto iterator = thresholdMap.find(attribute.id); iterator != thresholdMap.end()) {
            attribute.threshold = iterator->second;
        }
        result.health.smartAttributes.push_back(attribute);
    }

    if (thresholdExceeded.has_value()) {
        result.health.overall = *thresholdExceeded ? HealthState::Critical : HealthState::Good;
    }

    // SMART attribute meanings are vendor-defined. These IDs are exposed only as
    // conservative, commonly implemented conveniences; the full raw table remains
    // available to the UI and unknown vendor-specific lifetime/write units are not guessed.
    if (const auto* powerHours = FindAttribute(result.health.smartAttributes, 9)) {
        result.health.powerOnHours = powerHours->raw;
    }
    if (const auto* powerCycles = FindAttribute(result.health.smartAttributes, 12)) {
        result.health.powerCycles = powerCycles->raw;
    }
    const SmartAttribute* temperature = FindAttribute(result.health.smartAttributes, 194);
    if (temperature == nullptr) temperature = FindAttribute(result.health.smartAttributes, 190);
    if (temperature != nullptr) {
        const auto candidate = static_cast<int>(temperature->raw & 0xffu);
        if (candidate >= -40 && candidate <= 125) result.health.temperatureCelsius = candidate;
    }
    if (const auto* reallocated = FindAttribute(result.health.smartAttributes, 5)) {
        result.health.reallocated = reallocated->raw;
    }
    if (const auto* uncorrectable = FindAttribute(result.health.smartAttributes, 198)) {
        result.health.uncorrectableErrors = uncorrectable->raw;
    }

    result.valid = true;
    return result;
}

}  // namespace ssdw

