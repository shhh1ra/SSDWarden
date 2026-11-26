#pragma once

#include "benchmark/LinearRead.h"
#include "common/Models.h"

#include <windows.h>

namespace ssdw {
class Logger;

// Can be exercised on a generated fixture file. The caller owns an aligned
// transient buffer and a GENERIC_READ, FILE_FLAG_OVERLAPPED handle.
ReadBlockResult ReadOnlyBlock(HANDLE file, void* buffer, std::uint64_t offset,
                              std::uint32_t length, const std::atomic<bool>& stop);

ReadTestResult ReadPhysicalDiskLinear(const DeviceSnapshot& selected, std::uint32_t blockBytes,
                                     const std::atomic<bool>& stop, Logger& logger,
                                     const ReadTestObserver& observer);
}  // namespace ssdw
