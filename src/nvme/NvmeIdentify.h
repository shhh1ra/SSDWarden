#pragma once

#include "common/Models.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace ssdw {

struct NvmeIdentifyResult {
    bool valid = false;
    DeviceIdentity identity;
    EraseCapabilities eraseCapabilities;
    NvmeFormatScope formatScope;
    std::uint32_t namespaceCount = 0;
    std::wstring error;
};

NvmeIdentifyResult ParseNvmeIdentifyController(std::span<const std::byte> data,
                                               std::uint64_t fallbackCapacityBytes);
std::optional<std::uint64_t> ParseNvmeNamespaceCapacity(std::span<const std::byte> data);

}  // namespace ssdw
