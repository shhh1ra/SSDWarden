#pragma once

#include "common/Models.h"

#include <array>
#include <cstdint>
#include <string>

namespace ssdw {

struct AtaIdentifyResult {
    bool valid = false;
    bool solidState = false;
    bool smartSupported = false;
    DeviceIdentity identity;
    EraseCapabilities eraseCapabilities;
    AtaSecurityState securityState;
    std::wstring error;
};

AtaIdentifyResult ParseAtaIdentify(const std::array<std::uint16_t, 256>& words,
                                   std::uint64_t fallbackCapacityBytes);

}  // namespace ssdw
