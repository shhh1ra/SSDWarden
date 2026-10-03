#include "nvme/NvmeHealth.h"

#include "common/Text.h"

#include <algorithm>

namespace ssdw {
namespace {

std::optional<std::uint64_t> UInt128ToUint64IfFits(const std::byte* data) {
    for (std::size_t index = 8; index < 16; ++index) {
        if (data[index] != std::byte{0}) return std::nullopt;
    }
    return ReadLe64(data);
}

}  // namespace

NvmeHealthParseResult ParseNvmeHealthLog(const std::span<const std::byte> data) {
    NvmeHealthParseResult result;
    if (data.size() < 512) {
        result.error = L"NVMe SMART/Health log is shorter than 512 bytes.";
        return result;
    }

    const auto warning = std::to_integer<unsigned int>(data[0]);
    result.health.criticalWarning = warning;
    if (warning == 0) {
        result.health.overall = HealthState::Good;
    } else if ((warning & ((1u << 2) | (1u << 3))) != 0) {
        result.health.overall = HealthState::Critical;
    } else {
        result.health.overall = HealthState::Warning;
    }

    const auto temperatureKelvin = ReadLe16(data.data() + 1);
    if (temperatureKelvin != 0 && temperatureKelvin != 0xffffu) {
        const int celsius = static_cast<int>(temperatureKelvin) - 273;
        if (celsius >= -100 && celsius <= 200) result.health.temperatureCelsius = celsius;
    }
    result.health.availableSpare = std::to_integer<unsigned int>(data[3]);
    result.health.availableSpareThreshold = std::to_integer<unsigned int>(data[4]);
    result.health.percentageUsed = std::to_integer<unsigned int>(data[5]);

    result.health.dataUnitsRead = UInt128LeToDecimal(data.data() + 32);
    result.health.dataUnitsWritten = UInt128LeToDecimal(data.data() + 48);
    result.health.hostReadCommands = UInt128LeToDecimal(data.data() + 64);
    result.health.hostWriteCommands = UInt128LeToDecimal(data.data() + 80);
    result.health.controllerBusyMinutes = UInt128LeToDecimal(data.data() + 96);
    result.health.unsafeShutdowns = UInt128LeToDecimal(data.data() + 144);
    result.health.errorLogEntries = UInt128LeToDecimal(data.data() + 176);

    if (const auto value = UInt128ToUint64IfFits(data.data() + 112)) {
        result.health.powerCycles = *value;
    }
    if (const auto value = UInt128ToUint64IfFits(data.data() + 128)) {
        result.health.powerOnHours = *value;
    }
    if (const auto value = UInt128ToUint64IfFits(data.data() + 160)) {
        result.health.mediaErrors = *value;
    }

    const long double dataUnitsWritten = UInt128LeToLongDouble(data.data() + 48);
    result.health.hostWritesTb = dataUnitsWritten * 1000.0L * 512.0L / 1'000'000'000'000.0L;
    result.valid = true;
    return result;
}

}  // namespace ssdw

