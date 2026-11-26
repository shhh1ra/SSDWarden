#include "app/DiskDetails.h"

#include "common/Text.h"

#include <cwchar>
#include <iomanip>
#include <sstream>

namespace ssdw {
namespace {

std::wstring OptionalUnsigned(const std::optional<std::uint64_t>& value) {
    return value.has_value() ? std::to_wstring(*value) : L"Unknown";
}

std::wstring OptionalPercent(const std::optional<unsigned int>& value) {
    return value.has_value() ? std::to_wstring(*value) + L"%" : L"Unknown";
}

std::wstring YesNo(const bool value) {
    return value ? L"Yes" : L"No";
}

std::wstring EstimatedSeconds(const std::optional<std::uint32_t>& value) {
    return value.has_value() ? std::to_wstring(*value) + L" s" : L"Not reported";
}

void AddLine(std::wostringstream& output, const std::wstring_view label, const std::wstring& value) {
    output << std::left << std::setw(31) << label << L"  " << value << L"\r\n";
}

}  // namespace

std::wstring BuildDiskDetails(const DeviceSnapshot& disk, const bool hardwareEraseEnabled) {
    std::wostringstream output;
    output << (disk.identity.model.empty() ? L"Unknown model" : disk.identity.model) << L"\r\n";
    output << L"PhysicalDrive" << disk.diskNumber << L"\r\n\r\n";
    AddLine(output, L"Interface:", DescribeTransport(disk));
    if (!disk.supported) {
        AddLine(output, L"Bus type:", DescribeBusType(disk.busType));
        AddLine(output, L"Removable media:", YesNo(disk.removable));
    }
    AddLine(output, L"Capacity:", disk.identity.capacityBytes == 0
                                      ? L"Unknown"
                                      : FormatCapacity(disk.identity.capacityBytes));
    AddLine(output, L"Firmware:", disk.identity.firmware.empty() ? L"Unknown" : disk.identity.firmware);
    AddLine(output, L"Serial:", disk.identity.serial.empty() ? L"Unknown" : disk.identity.serial);
    AddLine(output, L"Scope:", disk.supported
                                   ? L"Supported SSD"
                                   : (disk.readable
                                          ? L"Read-only device (Linear Read allowed; hardware erase disabled)"
                                          : L"Unsupported device"));

    if (disk.supported) {
        AddLine(output, L"Temperature:", disk.health.temperatureCelsius.has_value()
                                               ? std::to_wstring(*disk.health.temperatureCelsius) + L" C"
                                               : L"Unknown");
        AddLine(output, L"Power-on hours:", OptionalUnsigned(disk.health.powerOnHours));
        AddLine(output, L"Power cycles:", OptionalUnsigned(disk.health.powerCycles));
        AddLine(output, L"Health:", ToString(disk.health.overall));
        if (disk.identity.interfaceType == InterfaceType::Ata) {
            AddLine(output, L"Reallocated:", OptionalUnsigned(disk.health.reallocated));
            AddLine(output, L"Uncorrectable errors:", OptionalUnsigned(disk.health.uncorrectableErrors));
        } else {
            AddLine(output, L"Critical warning:", disk.health.criticalWarning.has_value()
                                                     ? L"0x" + [&] {
                                                           wchar_t value[16]{};
                                                           swprintf_s(value, L"%02X", *disk.health.criticalWarning);
                                                           return std::wstring(value);
                                                       }()
                                                     : L"Unknown");
            AddLine(output, L"Available spare:", OptionalPercent(disk.health.availableSpare));
            AddLine(output, L"Spare threshold:", OptionalPercent(disk.health.availableSpareThreshold));
            AddLine(output, L"Percentage used:", OptionalPercent(disk.health.percentageUsed));
            AddLine(output, L"Data units read:", disk.health.dataUnitsRead.empty()
                                                 ? L"Unknown" : disk.health.dataUnitsRead);
            AddLine(output, L"Data units written:", disk.health.dataUnitsWritten.empty()
                                                    ? L"Unknown" : disk.health.dataUnitsWritten);
            AddLine(output, L"Host read commands:", disk.health.hostReadCommands.empty()
                                                    ? L"Unknown" : disk.health.hostReadCommands);
            AddLine(output, L"Host write commands:", disk.health.hostWriteCommands.empty()
                                                     ? L"Unknown" : disk.health.hostWriteCommands);
            AddLine(output, L"Controller busy (min):", disk.health.controllerBusyMinutes.empty()
                                                        ? L"Unknown" : disk.health.controllerBusyMinutes);
            AddLine(output, L"Unsafe shutdowns:", disk.health.unsafeShutdowns.empty()
                                                  ? L"Unknown" : disk.health.unsafeShutdowns);
            AddLine(output, L"Media errors:", OptionalUnsigned(disk.health.mediaErrors));
            AddLine(output, L"Error log entries:", disk.health.errorLogEntries.empty()
                                                   ? L"Unknown" : disk.health.errorLogEntries);
        }
        AddLine(output, L"Host writes:", disk.health.hostWritesTb.has_value()
                                           ? FormatDecimal(*disk.health.hostWritesTb, 2) + L" TB"
                                           : L"Unknown");
        output << L"\r\nEndurance database\r\n";
        AddLine(output, L"Manufacturer rated TBW:", disk.endurance.ratedTbw.has_value()
                                                        ? FormatDecimal(*disk.endurance.ratedTbw, 1) + L" TBW"
                                                        : L"Unknown");
        AddLine(output, L"Database match:", ToString(disk.endurance.confidence));
        if (disk.endurance.ratedTbw.has_value() && disk.health.hostWritesTb.has_value() &&
            *disk.endurance.ratedTbw > 0) {
            AddLine(output, L"Rated endurance used:",
                    FormatDecimal(*disk.health.hostWritesTb / *disk.endurance.ratedTbw * 100.0L, 1) + L"%");
        } else {
            AddLine(output, L"Rated endurance used:", L"Unknown");
        }

        output << L"\r\nHardware erase capabilities (device reported)\r\n";
        if (disk.identity.interfaceType == InterfaceType::Ata) {
            AddLine(output, L"ATA Sanitize Block Erase:", ToString(disk.eraseCapabilities.ataSanitizeBlockErase));
            AddLine(output, L"ATA Crypto Scramble:", ToString(disk.eraseCapabilities.ataSanitizeCryptoScramble));
            AddLine(output, L"ATA Sanitize Overwrite:", ToString(disk.eraseCapabilities.ataSanitizeOverwrite));
            AddLine(output, L"ATA Secure Erase:", ToString(disk.eraseCapabilities.ataSecurityErase));
            AddLine(output, L"Enhanced Secure Erase:", ToString(disk.eraseCapabilities.ataEnhancedSecurityErase));

            output << L"\r\nATA Security controller state\r\n";
            const auto& security = disk.controllerState.ataSecurity;
            if (security.reported) {
                AddLine(output, L"Security feature supported:", YesNo(security.supported));
                AddLine(output, L"Security enabled:", YesNo(security.enabled));
                AddLine(output, L"Security locked:", YesNo(security.locked));
                AddLine(output, L"Security frozen:", YesNo(security.frozen));
                AddLine(output, L"Password attempts expired:", YesNo(security.countExpired));
                AddLine(output, L"Security level:",
                        security.maximumSecurityLevel ? L"Maximum" : L"High");
            } else {
                AddLine(output, L"Security state:", L"Unknown");
            }
        } else {
            AddLine(output, L"NVMe Sanitize Block Erase:", ToString(disk.eraseCapabilities.nvmeSanitizeBlockErase));
            AddLine(output, L"NVMe Sanitize Crypto Erase:", ToString(disk.eraseCapabilities.nvmeSanitizeCryptoErase));
            AddLine(output, L"NVMe Sanitize Overwrite:", ToString(disk.eraseCapabilities.nvmeSanitizeOverwrite));
            AddLine(output, L"NVMe Format Secure Erase:", ToString(disk.eraseCapabilities.nvmeFormatSecureErase));

            output << L"\r\nNVMe controller scope\r\n";
            const auto& formatScope = disk.controllerState.nvmeFormatScope;
            if (formatScope.reported) {
                AddLine(output, L"Namespaces:", std::to_wstring(formatScope.namespaceCount));
                AddLine(output, L"Format affects all namespaces:",
                        YesNo(formatScope.formatAppliesToAllNamespaces));
                AddLine(output, L"Secure erase affects all NS:",
                        YesNo(formatScope.secureEraseAppliesToAllNamespaces));
                AddLine(output, L"Format crypto erase:",
                        YesNo(formatScope.cryptographicEraseSupported));
                AddLine(output, L"Format NSID FFFFFFFFh:",
                        YesNo(formatScope.formatAllNamespacesIdentifierSupported));
            }

            output << L"\r\nNVMe Sanitize Status Log\r\n";
            const auto& sanitize = disk.controllerState.nvmeSanitize;
            if (sanitize.available) {
                AddLine(output, L"Last/current state:", ToString(sanitize.state));
                AddLine(output, L"Real device progress:", sanitize.progressPercent.has_value()
                                                               ? FormatDecimal(*sanitize.progressPercent, 2) + L"%"
                                                               : L"Not applicable / unavailable");
                AddLine(output, L"Global data erased flag:", YesNo(sanitize.globalDataErased));
                AddLine(output, L"Completed overwrite passes:",
                        std::to_wstring(sanitize.overwritePassesCompleted));
                AddLine(output, L"Estimated overwrite time:",
                        EstimatedSeconds(sanitize.estimatedOverwriteSeconds));
                AddLine(output, L"Estimated block erase time:",
                        EstimatedSeconds(sanitize.estimatedBlockEraseSeconds));
                AddLine(output, L"Estimated crypto erase time:",
                        EstimatedSeconds(sanitize.estimatedCryptoEraseSeconds));
            } else {
                AddLine(output, L"Sanitize status:", L"Unavailable / not supported");
            }
        }
        AddLine(output, L"Recommended:", disk.eraseCapabilities.recommended.has_value()
                                              ? ToString(*disk.eraseCapabilities.recommended)
                                              : (HasSupportedEraseMethod(disk.eraseCapabilities, disk.identity.interfaceType)
                                                  ? L"Crypto erase requires explicit manual selection"
                                                  : L"No supported hardware erase method found"));
    } else {
        if (disk.health.overall != HealthState::Unknown || disk.health.temperatureCelsius.has_value() ||
            disk.health.powerOnHours.has_value() || disk.health.powerCycles.has_value()) {
            AddLine(output, L"Temperature:", disk.health.temperatureCelsius.has_value()
                                                   ? std::to_wstring(*disk.health.temperatureCelsius) + L" C"
                                                   : L"Unknown");
            AddLine(output, L"Power-on hours:", OptionalUnsigned(disk.health.powerOnHours));
            AddLine(output, L"Power cycles:", OptionalUnsigned(disk.health.powerCycles));
            AddLine(output, L"Health:", ToString(disk.health.overall));
            if (disk.health.reallocated.has_value())
                AddLine(output, L"Reallocated:", OptionalUnsigned(disk.health.reallocated));
            if (disk.health.uncorrectableErrors.has_value())
                AddLine(output, L"Uncorrectable errors:", OptionalUnsigned(disk.health.uncorrectableErrors));
        }
        output << L"\r\nHardware erase\r\n";
        AddLine(output, L"Status:", L"Blocked (device is outside SATA/NVMe SSD erase scope)");
        AddLine(output, L"Read access:", disk.readable
                                             ? L"Available (Disk Benchmark / Linear Read allowed)"
                                             : L"Unavailable");
    }

    if (!disk.health.smartAttributes.empty()) {
        output << L"\r\nRaw ATA SMART attributes\r\n";
        output << L"ID   Current   Worst   Threshold   Raw\r\n";
        for (const auto& attribute : disk.health.smartAttributes) {
            output << std::right << std::setw(3) << static_cast<unsigned int>(attribute.id) << L"  "
                   << std::setw(7) << static_cast<unsigned int>(attribute.current) << L"  "
                   << std::setw(6) << static_cast<unsigned int>(attribute.worst) << L"  ";
            if (attribute.threshold.has_value()) output << std::setw(9) << static_cast<unsigned int>(*attribute.threshold);
            else output << std::setw(9) << L"-";
            output << L"   " << attribute.raw << L"\r\n";
        }
    }

    if (!disk.diagnostics.empty()) {
        output << L"\r\nDiagnostics\r\n";
        for (const auto& diagnostic : disk.diagnostics) output << L"- " << diagnostic << L"\r\n";
    }
    output << (hardwareEraseEnabled
        ? L"\r\nHardware erase requires explicit method/target confirmation and safety checks.\r\n"
        : L"\r\nSAFE/TEST MODE: this build cannot submit an erase command.\r\n");
    return output.str();
}

}  // namespace ssdw
