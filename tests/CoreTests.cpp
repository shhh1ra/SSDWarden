#include "ata/AtaIdentify.h"
#include "ata/AtaSmart.h"
#include "common/Models.h"
#include "endurance/EnduranceDatabase.h"
#include "endurance/EnduranceMatcher.h"
#include "nvme/NvmeHealth.h"
#include "nvme/NvmeIdentify.h"
#include "nvme/NvmeSanitizeStatus.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string_view>

namespace {

int failures = 0;

void Check(const bool condition, const std::string_view message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

void SetAtaString(std::array<std::uint16_t, 256>& words,
                  const std::size_t firstWord,
                  const std::size_t wordCount,
                  const std::string_view value) {
    for (std::size_t index = 0; index < wordCount; ++index) {
        const std::size_t character = index * 2;
        const auto first = character < value.size() ? static_cast<unsigned char>(value[character]) : ' ';
        const auto second = character + 1 < value.size() ? static_cast<unsigned char>(value[character + 1]) : ' ';
        words[firstWord + index] = static_cast<std::uint16_t>((first << 8) | second);
    }
}

void FinalizeChecksum(std::array<std::byte, 512>& bytes) {
    unsigned int sum = 0;
    for (std::size_t index = 0; index < 511; ++index) {
        sum += std::to_integer<unsigned int>(bytes[index]);
    }
    bytes[511] = static_cast<std::byte>((0x100u - (sum & 0xffu)) & 0xffu);
}

void SetSmartAttribute(std::array<std::byte, 512>& bytes,
                       const std::size_t slot,
                       const std::uint8_t id,
                       const std::uint8_t current,
                       const std::uint8_t worst,
                       const std::uint64_t raw) {
    const std::size_t offset = 2 + slot * 12;
    bytes[offset] = static_cast<std::byte>(id);
    bytes[offset + 3] = static_cast<std::byte>(current);
    bytes[offset + 4] = static_cast<std::byte>(worst);
    for (std::size_t index = 0; index < 6; ++index) {
        bytes[offset + 5 + index] = static_cast<std::byte>((raw >> (index * 8)) & 0xffu);
    }
}

void TestAtaIdentify() {
    std::array<std::uint16_t, 256> words{};
    words[0] = 0x0040;
    words[59] = static_cast<std::uint16_t>((1u << 12) | (1u << 15));
    words[82] = static_cast<std::uint16_t>((1u << 0) | (1u << 1));
    words[83] = static_cast<std::uint16_t>(1u << 14);
    words[128] = static_cast<std::uint16_t>((1u << 0) | (1u << 1) | (1u << 3) |
                                            (1u << 5) | (1u << 8));
    words[217] = 1;
    SetAtaString(words, 10, 10, "SERIAL-ATA-001");
    SetAtaString(words, 23, 4, "FW1");
    SetAtaString(words, 27, 20, "EXAMPLE SATA SSD 500GB");

    const auto result = ssdw::ParseAtaIdentify(words, 500'000'000'000ull);
    Check(result.valid, "ATA IDENTIFY should parse");
    Check(result.solidState, "ATA rotation word should identify SSD");
    Check(result.smartSupported, "ATA SMART support should parse");
    Check(result.identity.model == L"EXAMPLE SATA SSD 500GB", "ATA model byte swapping");
    Check(result.eraseCapabilities.ataSanitizeBlockErase == ssdw::SupportState::Supported,
          "ATA block erase capability");
    Check(result.eraseCapabilities.ataSanitizeCryptoScramble == ssdw::SupportState::Unsupported,
          "ATA crypto capability");
    Check(result.eraseCapabilities.ataEnhancedSecurityErase == ssdw::SupportState::Supported,
          "ATA enhanced security erase capability");
    Check(result.securityState.reported && result.securityState.supported,
          "ATA security state should be reported");
    Check(result.securityState.enabled && result.securityState.frozen,
          "ATA enabled/frozen security state");
    Check(!result.securityState.locked && result.securityState.maximumSecurityLevel,
          "ATA locked/security-level state");
    Check(result.eraseCapabilities.recommended == ssdw::EraseMethod::AtaSanitizeBlockErase,
          "ATA recommendation order");
}

void TestAtaSmart() {
    std::array<std::byte, 512> data{};
    data[0] = std::byte{1};
    SetSmartAttribute(data, 0, 9, 99, 99, 1234);
    SetSmartAttribute(data, 1, 12, 100, 100, 42);
    SetSmartAttribute(data, 2, 194, 70, 65, 33);
    FinalizeChecksum(data);

    std::array<std::byte, 512> thresholds{};
    thresholds[0] = std::byte{1};
    thresholds[2] = std::byte{9};
    thresholds[3] = std::byte{10};
    FinalizeChecksum(thresholds);

    const auto result = ssdw::ParseAtaSmart(data, thresholds, false);
    Check(result.valid, "ATA SMART should parse");
    Check(result.health.overall == ssdw::HealthState::Good, "ATA overall SMART status");
    Check(result.health.powerOnHours == 1234, "ATA power-on hours convenience mapping");
    Check(result.health.powerCycles == 42, "ATA power-cycle convenience mapping");
    Check(result.health.temperatureCelsius == 33, "ATA temperature convenience mapping");
    Check(result.health.smartAttributes.size() == 3, "ATA raw attribute table");
    Check(result.health.smartAttributes[0].threshold == 10, "ATA threshold join");
}

void PutAscii(std::array<std::byte, 4096>& bytes,
              const std::size_t offset,
              const std::size_t width,
              const std::string_view value) {
    for (std::size_t index = 0; index < width; ++index) {
        bytes[offset + index] = static_cast<std::byte>(index < value.size() ? value[index] : ' ');
    }
}

void PutLe16(std::byte* destination, const std::uint16_t value) {
    destination[0] = static_cast<std::byte>(value & 0xffu);
    destination[1] = static_cast<std::byte>((value >> 8) & 0xffu);
}

void PutLe32(std::byte* destination, const std::uint32_t value) {
    PutLe16(destination, static_cast<std::uint16_t>(value & 0xffffu));
    PutLe16(destination + 2, static_cast<std::uint16_t>(value >> 16));
}

void PutLe64(std::byte* destination, const std::uint64_t value) {
    PutLe32(destination, static_cast<std::uint32_t>(value & 0xffffffffu));
    PutLe32(destination + 4, static_cast<std::uint32_t>(value >> 32));
}

void TestNvmeIdentifyAndHealth() {
    std::array<std::byte, 4096> controller{};
    PutLe16(controller.data(), 0x1234);
    PutAscii(controller, 4, 20, "NVME-SERIAL-001");
    PutAscii(controller, 24, 40, "EXAMPLE NVME 1TB");
    PutAscii(controller, 64, 8, "1.0");
    PutLe16(controller.data() + 256, 1u << 1);
    PutLe32(controller.data() + 328, (1u << 0) | (1u << 1));
    PutLe32(controller.data() + 516, 1);
    controller[524] = std::byte{0x0f};

    const auto identify = ssdw::ParseNvmeIdentifyController(controller, 1'000'000'000'000ull);
    Check(identify.valid, "NVMe Identify Controller should parse");
    Check(identify.identity.model == L"EXAMPLE NVME 1TB", "NVMe model parsing");
    Check(identify.eraseCapabilities.nvmeSanitizeBlockErase == ssdw::SupportState::Supported,
          "NVMe block sanitize capability");
    Check(identify.eraseCapabilities.nvmeSanitizeOverwrite == ssdw::SupportState::Unsupported,
          "NVMe overwrite sanitize capability");
    Check(identify.eraseCapabilities.nvmeFormatSecureErase == ssdw::SupportState::Supported,
          "NVMe Format NVM capability");
    Check(identify.eraseCapabilities.recommended == ssdw::EraseMethod::NvmeSanitizeBlockErase,
          "NVMe recommendation order");
    Check(identify.formatScope.reported && identify.formatScope.namespaceCount == 1,
          "NVMe format scope should be reported");
    Check(identify.formatScope.formatAppliesToAllNamespaces &&
              identify.formatScope.secureEraseAppliesToAllNamespaces &&
              identify.formatScope.cryptographicEraseSupported &&
              identify.formatScope.formatAllNamespacesIdentifierSupported,
          "NVMe FNA bits should parse independently");

    std::array<std::byte, 512> health{};
    PutLe16(health.data() + 1, 300);
    health[3] = std::byte{98};
    health[4] = std::byte{10};
    health[5] = std::byte{4};
    PutLe64(health.data() + 48, 2);
    PutLe64(health.data() + 112, 7);
    PutLe64(health.data() + 128, 99);
    PutLe64(health.data() + 160, 0);
    const auto parsedHealth = ssdw::ParseNvmeHealthLog(health);
    Check(parsedHealth.valid, "NVMe Health log should parse");
    Check(parsedHealth.health.temperatureCelsius == 27, "NVMe Kelvin conversion");
    Check(parsedHealth.health.percentageUsed == 4u, "NVMe percentage used");
    Check(parsedHealth.health.powerCycles == 7, "NVMe power cycles");
    Check(parsedHealth.health.powerOnHours == 99, "NVMe power-on hours");
    Check(parsedHealth.health.dataUnitsWritten == L"2", "NVMe 128-bit counter formatting");

    std::array<std::byte, 512> sanitizeLog{};
    PutLe16(sanitizeLog.data(), 32768);
    PutLe16(sanitizeLog.data() + 2, static_cast<std::uint16_t>(2u | (3u << 3)));
    PutLe32(sanitizeLog.data() + 4, 2);
    PutLe32(sanitizeLog.data() + 8, 120);
    PutLe32(sanitizeLog.data() + 12, 60);
    PutLe32(sanitizeLog.data() + 16, 0xffffffffu);
    const auto sanitize = ssdw::ParseNvmeSanitizeStatusLog(sanitizeLog);
    Check(sanitize.valid, "NVMe Sanitize Status log should parse");
    Check(sanitize.status.state == ssdw::NvmeSanitizeState::InProgress,
          "NVMe sanitize in-progress state");
    Check(sanitize.status.progressPercent.has_value() &&
              *sanitize.status.progressPercent == 50.0L,
          "NVMe sanitize progress must use SPROG/65536");
    Check(sanitize.status.overwritePassesCompleted == 3,
          "NVMe completed overwrite pass count");
    Check(sanitize.status.estimatedBlockEraseSeconds == 60 &&
              !sanitize.status.estimatedCryptoEraseSeconds.has_value(),
          "NVMe sanitize estimates and not-reported sentinel");
}

void TestEnduranceMatching() {
    const auto path = std::filesystem::temp_directory_path() / L"ssdw_core_test.db";
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << "SSDWDB1\n";
        output << "Example%20Vendor\tExample%20Family\tnvme\tEXAMPLE%20NVME%201TB\tEX-1TB\tEXAMPLE-ALIAS-1TB\t1000\t999000000000\t1001000000000\t600\t5\tmanufacturer_datasheet\tOfficial%20Data%20Sheet\thttps%3A%2F%2Fexample.invalid%2Fofficial\t2026-10-02\tTest%20fixture\n";
    }

    ssdw::EnduranceDatabase database;
    std::wstring error;
    Check(database.Load(path, error), "Endurance database fixture should load");
    ssdw::DeviceIdentity identity;
    identity.vendor = L"Example Vendor";
    identity.model = L"EXAMPLE NVME 1TB";
    identity.capacityBytes = 1'000'000'000'000ull;
    identity.interfaceType = ssdw::InterfaceType::Nvme;
    const auto match = ssdw::MatchEndurance(identity, database);
    Check(match.confidence == ssdw::MatchConfidence::ExactModel, "Exact model DB match");
    Check(match.ratedTbw.has_value() && *match.ratedTbw == 600, "Rated TBW from DB only");

    identity.model = L"EXAMPLE-ALIAS-1TB";
    const auto alias = ssdw::MatchEndurance(identity, database);
    Check(alias.confidence == ssdw::MatchConfidence::ModelAlias, "Curated alias DB match");

    identity.model = L"UNRELATED MODEL";
    identity.hardwareModelOrSku = L"EX-1TB";
    const auto sku = ssdw::MatchEndurance(identity, database);
    Check(sku.confidence == ssdw::MatchConfidence::ExactModel, "Exact SKU DB match");

    identity.model = L"UNKNOWN MODEL";
    identity.hardwareModelOrSku.clear();
    const auto missing = ssdw::MatchEndurance(identity, database);
    Check(missing.confidence == ssdw::MatchConfidence::NotFound, "Unknown model stays unknown");
    Check(!missing.ratedTbw.has_value(), "Unknown model must not inherit TBW by vendor/capacity");

    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << "SSDWDB1\n";
        output << "Example%20Vendor\tFamily%20A\tnvme\tDUPLICATE%20MODEL\t\t\t1000\t999000000000\t1001000000000\t600\t5\tmanufacturer_datasheet\tSource%20A\thttps%3A%2F%2Fexample.invalid%2Fa\t2026-10-02\t\n";
        output << "Example%20Vendor\tFamily%20B\tnvme\tDUPLICATE%20MODEL\t\t\t1000\t999000000000\t1001000000000\t700\t5\tmanufacturer_datasheet\tSource%20B\thttps%3A%2F%2Fexample.invalid%2Fb\t2026-10-02\t\n";
    }
    Check(database.Load(path, error), "Ambiguous runtime fixture should load safely");
    identity.model = L"DUPLICATE MODEL";
    const auto ambiguous = ssdw::MatchEndurance(identity, database);
    Check(ambiguous.confidence == ssdw::MatchConfidence::Ambiguous,
          "Duplicate best matches must be ambiguous");
    Check(!ambiguous.ratedTbw.has_value(), "Ambiguous match must withhold rated TBW");
    std::error_code removeError;
    std::filesystem::remove(path, removeError);
}

void TestEnduranceDatabaseValidation() {
    const auto path = std::filesystem::temp_directory_path() / L"ssdw_validation_test.db";
    const std::string prefix = "Vendor\tFamily\tnvme\tMODEL\t\t\t1000\t999000000000\t1001000000000\t";
    const std::string suffix = "\t5\tmanufacturer_datasheet\tSource\thttps%3A%2F%2Fexample.invalid\t2026-10-15\t\n";
    const std::string valid = prefix + "600" + suffix;
    auto write = [&](const std::string& contents) {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << contents;
    };
    ssdw::EnduranceDatabase database;
    std::wstring error;
    write("SSDWDB1\n" + valid);
    Check(database.Load(path, error) && database.Entries().size() == 1, "Validation fixture loads");
    write("SSDWDB1\n" + valid + "malformed row\n");
    Check(!database.Load(path, error) && !error.empty() && database.Entries().empty(),
          "Failed load publishes neither previous entries nor a valid prefix of a malformed database");
    for (const auto* invalid : {"nan", "inf", "1e99999", "-1", "0", "600junk"}) {
        write("SSDWDB1\n" + prefix + invalid + suffix);
        Check(!database.Load(path, error) && database.Entries().empty(),
              "Invalid, non-finite or non-positive TBW cannot reach matching");
    }
    write("SSDWDB1\n" + valid);
    Check(database.Load(path, error) && error.empty() && database.Entries().size() == 1,
          "Successful retry clears a prior error");
    write("SSDWDB1\n");
    Check(database.Load(path, error) && error.empty() && database.Entries().empty(),
          "Empty production database remains supported");
    std::error_code removeError;
    std::filesystem::remove(path, removeError);
}

}  // namespace

int main() {
    TestAtaIdentify();
    TestAtaSmart();
    TestNvmeIdentifyAndHealth();
    TestEnduranceMatching();
    TestEnduranceDatabaseValidation();
    if (failures == 0) {
        std::cout << "All SSDWarden core tests passed.\n";
        return 0;
    }
    std::cerr << failures << " test(s) failed.\n";
    return 1;
}
