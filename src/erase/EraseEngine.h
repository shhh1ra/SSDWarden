#pragma once

#include "common/Models.h"

#include <functional>
#include <string>

namespace ssdw {
class Logger;

struct EraseRequest {
    DeviceSnapshot selected;
    EraseMethod method = EraseMethod::AtaSanitizeBlockErase;
    std::wstring confirmation;
    // User-supplied and saved by the operator; never written to the log.
    std::wstring recoveryPassword;
};

struct EraseResult {
    bool succeeded = false;
    bool commandMayBeRunning = false;
    bool recoveryRequired = false;
    std::wstring message;
};

using EraseProgress = std::function<void(const std::wstring&)>;

class EraseEngine final {
public:
    static constexpr bool Enabled() noexcept {
#if SSDW_ENABLE_ERASE
        return true;
#else
        return false;
#endif
    }
    static EraseResult Run(const EraseRequest& request, Logger& logger, const EraseProgress& progress);
};
}  // namespace ssdw
