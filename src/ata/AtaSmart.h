#pragma once

#include "common/Models.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string>

namespace ssdw {

struct AtaSmartParseResult {
    bool valid = false;
    DiskHealth health;
    std::wstring error;
};

AtaSmartParseResult ParseAtaSmart(const std::array<std::byte, 512>& data,
                                  const std::optional<std::array<std::byte, 512>>& thresholds,
                                  std::optional<bool> thresholdExceeded);

}  // namespace ssdw

