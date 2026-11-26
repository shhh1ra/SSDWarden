#pragma once

#include "common/Models.h"

#include <string>

namespace ssdw {
// Formatting only; no device access or dependence on a compile-time erase mode.
std::wstring BuildDiskDetails(const DeviceSnapshot& disk, bool hardwareEraseEnabled);
}  // namespace ssdw
