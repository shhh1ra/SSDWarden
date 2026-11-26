#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ssdw {

enum class InterfaceType {
    Ata,
    Nvme,
    Unsupported,
};

enum class SupportState {
    Unknown,
    Unsupported,
    Supported,
};

enum class HealthState {
    Unknown,
    Good,
    Warning,
    Critical,
};

enum class EraseMethod {
    AtaSanitizeBlockErase,
    AtaSanitizeCryptoScramble,
    AtaSanitizeOverwrite,
    AtaEnhancedSecurityErase,
    AtaSecurityErase,
    NvmeSanitizeBlockErase,
    NvmeSanitizeCryptoErase,
    NvmeSanitizeOverwrite,
    NvmeFormatSecureErase,
};

enum class MatchConfidence {
    ExactModel,
    ModelAlias,
    FamilyCapacity,
    Ambiguous,
    NotFound,
};

enum class NvmeSanitizeState {
    NeverStarted,
    Succeeded,
    InProgress,
    Failed,
    SucceededWithDeallocation,
    Reserved,
};

struct DeviceIdentity {
    std::wstring vendor;
    std::wstring model;
    std::wstring hardwareModelOrSku;
    std::wstring serial;
    std::wstring firmware;
    std::uint64_t capacityBytes = 0;
    InterfaceType interfaceType = InterfaceType::Unsupported;
};

struct SmartAttribute {
    std::uint8_t id = 0;
    std::uint8_t current = 0;
    std::uint8_t worst = 0;
    std::optional<std::uint8_t> threshold;
    std::uint64_t raw = 0;
};

struct DiskHealth {
    HealthState overall = HealthState::Unknown;
    std::optional<int> temperatureCelsius;
    std::optional<std::uint64_t> powerOnHours;
    std::optional<std::uint64_t> powerCycles;
    std::optional<unsigned int> percentageUsed;
    std::optional<unsigned int> availableSpare;
    std::optional<unsigned int> availableSpareThreshold;
    std::optional<unsigned int> criticalWarning;
    std::optional<long double> hostWritesTb;
    std::optional<std::uint64_t> reallocated;
    std::optional<std::uint64_t> uncorrectableErrors;
    std::optional<std::uint64_t> mediaErrors;
    std::wstring dataUnitsRead;
    std::wstring dataUnitsWritten;
    std::wstring hostReadCommands;
    std::wstring hostWriteCommands;
    std::wstring controllerBusyMinutes;
    std::wstring unsafeShutdowns;
    std::wstring errorLogEntries;
    std::vector<SmartAttribute> smartAttributes;
};

struct EraseCapabilities {
    SupportState ataSanitizeBlockErase = SupportState::Unknown;
    SupportState ataSanitizeCryptoScramble = SupportState::Unknown;
    SupportState ataSanitizeOverwrite = SupportState::Unknown;
    SupportState ataSecurityErase = SupportState::Unknown;
    SupportState ataEnhancedSecurityErase = SupportState::Unknown;
    SupportState nvmeSanitizeBlockErase = SupportState::Unknown;
    SupportState nvmeSanitizeCryptoErase = SupportState::Unknown;
    SupportState nvmeSanitizeOverwrite = SupportState::Unknown;
    SupportState nvmeFormatSecureErase = SupportState::Unknown;
    std::optional<EraseMethod> recommended;
};

struct AtaSecurityState {
    bool reported = false;
    bool supported = false;
    bool enabled = false;
    bool locked = false;
    bool frozen = false;
    bool countExpired = false;
    bool enhancedEraseSupported = false;
    bool maximumSecurityLevel = false;
};

struct NvmeFormatScope {
    bool reported = false;
    bool sharedController = true;
    bool formatAppliesToAllNamespaces = false;
    bool secureEraseAppliesToAllNamespaces = false;
    bool cryptographicEraseSupported = false;
    bool formatAllNamespacesIdentifierSupported = false;
    std::uint32_t namespaceCount = 0;
};

struct NvmeSanitizeStatus {
    bool available = false;
    NvmeSanitizeState state = NvmeSanitizeState::NeverStarted;
    std::optional<long double> progressPercent;
    bool globalDataErased = false;
    std::uint8_t overwritePassesCompleted = 0;
    std::uint32_t commandDword10 = 0;
    std::optional<std::uint32_t> estimatedOverwriteSeconds;
    std::optional<std::uint32_t> estimatedBlockEraseSeconds;
    std::optional<std::uint32_t> estimatedCryptoEraseSeconds;
};

struct ControllerState {
    AtaSecurityState ataSecurity;
    NvmeFormatScope nvmeFormatScope;
    NvmeSanitizeStatus nvmeSanitize;
};

struct EnduranceSource {
    std::wstring type;
    std::wstring title;
    std::wstring url;
    std::wstring checkedDate;
};

struct EnduranceInfo {
    std::optional<long double> ratedTbw;
    std::optional<unsigned int> warrantyYears;
    std::wstring family;
    MatchConfidence confidence = MatchConfidence::NotFound;
    EnduranceSource source;
};

struct DeviceSnapshot {
    unsigned int diskNumber = 0;
    std::wstring devicePath;
    unsigned int busType = 0;
    bool descriptorValid = false;
    bool removable = false;
    bool solidStateConfirmed = false;
    bool protocolIdentityConfirmed = false;
    bool supported = false;
    bool readable = false;
    DeviceIdentity identity;
    DiskHealth health;
    EraseCapabilities eraseCapabilities;
    ControllerState controllerState;
    EnduranceInfo endurance;
    std::vector<std::wstring> diagnostics;
    // Preserve the Windows descriptor before protocol Identify replaces identity.
    // A read-only benchmark handle cannot issue ATA read/write pass-through.
    DeviceIdentity descriptorIdentity;
};

std::wstring ToString(InterfaceType value);
std::wstring ToString(SupportState value);
std::wstring ToString(HealthState value);
std::wstring ToString(EraseMethod value);
std::wstring ToString(MatchConfidence value);
std::wstring ToString(NvmeSanitizeState value);
std::wstring DescribeBusType(unsigned int busType);
std::wstring DescribeTransport(const DeviceSnapshot& disk);
std::optional<EraseMethod> SelectRecommendedEraseMethod(const EraseCapabilities& capabilities,
                                                        InterfaceType interfaceType);
bool HasSupportedEraseMethod(const EraseCapabilities& capabilities, InterfaceType interfaceType);

}  // namespace ssdw
