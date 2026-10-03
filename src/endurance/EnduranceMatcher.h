#pragma once

#include "common/Models.h"
#include "endurance/EnduranceDatabase.h"

namespace ssdw {

EnduranceInfo MatchEndurance(const DeviceIdentity& identity,
                             const EnduranceDatabase& database);

}  // namespace ssdw

