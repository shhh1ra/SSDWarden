#pragma once

#include "common/Models.h"

#include <windows.h>

namespace ssdw {

class NvmeDevice final {
public:
    static void Inspect(HANDLE handle, DeviceSnapshot& snapshot);
};

}  // namespace ssdw
