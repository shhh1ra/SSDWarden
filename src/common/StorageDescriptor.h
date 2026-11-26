#pragma once

#include <windows.h>
#include <winioctl.h>

#include <cstddef>
#include <span>
#include <string>

namespace ssdw {

struct StorageDescriptorInfo {
    STORAGE_BUS_TYPE busType = BusTypeUnknown;
    bool removable = false;
    std::wstring vendor;
    std::wstring model;
    std::wstring firmware;
    std::wstring serial;
};

// Shared by synchronous inventory and overlapped Linear Read queries. The
// span contains only bytes actually returned by the driver, never spare capacity.
// Failure clears the output instead of exposing partially decoded identity.
bool ParseStorageDescriptor(std::span<const std::byte> bytes, StorageDescriptorInfo& info,
                            std::wstring& error);

}  // namespace ssdw
