#pragma once

#include "common/Models.h"

#include <array>
#include <cstddef>
#include <string_view>

namespace ssdw {

// Pure policy and wire encoders; these functions never access a device.
bool IsAtaSecurityErase(EraseMethod method);
SupportState MethodSupport(const EraseCapabilities& caps, EraseMethod method);
std::wstring ValidateEraseTarget(const DeviceSnapshot& selected, const DeviceSnapshot& current,
                                EraseMethod method, std::wstring_view confirmation);
std::wstring DescribeEraseTargetDiagnostics(const DeviceSnapshot& selected, const DeviceSnapshot& current,
                                            EraseMethod method, std::wstring_view confirmation);
bool ValidRecoveryPassword(std::wstring_view password);

struct AtaEraseCommand {
    std::array<unsigned char, 8> current{};
    std::array<unsigned char, 8> previous{};
    bool extended = false;
};

AtaEraseCommand MakeAtaSanitize(EraseMethod method);
AtaEraseCommand MakeAtaSanitizeStatus();
std::wstring FormatAtaCommandWire(std::wstring_view phase, const AtaEraseCommand& command,
                                  unsigned long flags, unsigned long timeoutSeconds, bool hasDataOutPayload);
std::array<std::byte, 512> MakeAtaPassword(std::wstring_view password, bool enhanced);

struct AtaSanitizeStatus {
    bool valid = false;
    bool frozen = false;
    bool inProgress = false;
    bool succeeded = false;
    long double progress = 0;
};
AtaSanitizeStatus DecodeAtaSanitizeStatus(const AtaEraseCommand& response);
std::uint32_t NvmeSanitizeDword10(EraseMethod method);
bool NvmeSanitizeCompleted(const NvmeSanitizeStatus& status, std::uint32_t submittedDword10);

}  // namespace ssdw
