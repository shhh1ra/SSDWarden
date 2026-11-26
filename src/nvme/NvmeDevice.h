#pragma once

#include "common/Models.h"

#include <windows.h>
#include <vector>

namespace ssdw {

class NvmeDevice final {
public:
    static void Inspect(HANDLE handle, DeviceSnapshot& snapshot);
    static bool ReadSanitizeStatus(HANDLE handle, NvmeSanitizeStatus& status, std::wstring& error);
    static bool ReadNamespace(HANDLE handle, std::vector<std::byte>& data, std::wstring& error);
};

}  // namespace ssdw
