#pragma once

#include "common/Models.h"

#include <cstddef>
#include <span>
#include <string>

namespace ssdw {

struct NvmeHealthParseResult {
    bool valid = false;
    DiskHealth health;
    std::wstring error;
};

NvmeHealthParseResult ParseNvmeHealthLog(std::span<const std::byte> data);

}  // namespace ssdw

