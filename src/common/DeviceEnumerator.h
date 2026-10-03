#pragma once

#include "common/Models.h"

#include <vector>

namespace ssdw {

class EnduranceDatabase;
class Logger;

class DeviceEnumerator final {
public:
    static std::vector<DeviceSnapshot> Enumerate(const EnduranceDatabase& database, Logger& logger);
};

}  // namespace ssdw

