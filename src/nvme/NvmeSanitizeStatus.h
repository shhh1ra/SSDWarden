#pragma once

#include "common/Models.h"

#include <cstddef>
#include <span>
#include <string>

namespace ssdw {

struct NvmeSanitizeStatusParseResult {
    bool valid = false;
    NvmeSanitizeStatus status;
    std::wstring error;
};

NvmeSanitizeStatusParseResult ParseNvmeSanitizeStatusLog(std::span<const std::byte> data);

}  // namespace ssdw

