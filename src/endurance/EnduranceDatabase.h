#pragma once

#include "common/Models.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ssdw {

struct EnduranceEntry {
    std::wstring vendor;
    std::wstring family;
    InterfaceType interfaceType = InterfaceType::Unsupported;
    std::vector<std::wstring> exactModels;
    std::vector<std::wstring> skus;
    std::vector<std::wstring> aliases;
    unsigned int nominalCapacityGb = 0;
    std::uint64_t capacityMinBytes = 0;
    std::uint64_t capacityMaxBytes = 0;
    long double ratedTbw = 0;
    unsigned int warrantyYears = 0;
    EnduranceSource source;
    std::wstring notes;
};

class EnduranceDatabase final {
public:
    bool Load(const std::filesystem::path& path, std::wstring& error);
    const std::vector<EnduranceEntry>& Entries() const noexcept { return entries_; }

private:
    std::vector<EnduranceEntry> entries_;
};

}  // namespace ssdw

