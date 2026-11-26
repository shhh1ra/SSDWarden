#include "endurance/EnduranceDatabase.h"

#include "common/Text.h"

#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <locale>
#include <sstream>

namespace ssdw {
namespace {

constexpr std::size_t kFieldCount = 16;

std::wstring DecodeWide(const std::string_view encoded) {
    return Utf8ToWide(PercentDecode(encoded));
}

std::vector<std::wstring> DecodeList(const std::string_view encoded) {
    const std::string decoded = PercentDecode(encoded);
    std::vector<std::wstring> values;
    for (const auto& value : Split(decoded, '\x1f')) {
        if (!value.empty()) values.push_back(Utf8ToWide(value));
    }
    return values;
}

template <typename Integer>
bool ParseInteger(const std::string& value, Integer& output) {
    if (value.empty()) {
        output = 0;
        return true;
    }
    const auto [pointer, error] = std::from_chars(value.data(), value.data() + value.size(), output);
    return error == std::errc{} && pointer == value.data() + value.size();
}

bool ParseDecimal(const std::string& value, long double& output) {
    if (value.empty()) return false;
    std::istringstream stream(value);
    stream.imbue(std::locale::classic());
    stream >> output;
    return stream && stream.peek() == std::char_traits<char>::eof();
}

InterfaceType ParseInterface(const std::wstring& value) {
    const std::wstring normalized = NormalizeIdentity(value);
    if (normalized == L"ATA" || normalized == L"SATA") return InterfaceType::Ata;
    if (normalized == L"NVME") return InterfaceType::Nvme;
    return InterfaceType::Unsupported;
}

}  // namespace

bool EnduranceDatabase::Load(const std::filesystem::path& path, std::wstring& error) {
    entries_.clear();
    error.clear();
    std::vector<EnduranceEntry> parsedEntries;
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        error = L"Cannot open endurance database: " + path.wstring();
        return false;
    }

    std::string line;
    if (!std::getline(input, line)) {
        error = L"Endurance database is empty.";
        return false;
    }
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line != "SSDWDB1") {
        error = L"Unsupported endurance database format.";
        return false;
    }

    std::size_t lineNumber = 1;
    while (std::getline(input, line)) {
        ++lineNumber;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        const auto fields = Split(line, '\t');
        if (fields.size() != kFieldCount) {
            error = L"Malformed endurance database row at line " + std::to_wstring(lineNumber) + L".";
            return false;
        }

        EnduranceEntry entry;
        entry.vendor = DecodeWide(fields[0]);
        entry.family = DecodeWide(fields[1]);
        entry.interfaceType = ParseInterface(DecodeWide(fields[2]));
        entry.exactModels = DecodeList(fields[3]);
        entry.skus = DecodeList(fields[4]);
        entry.aliases = DecodeList(fields[5]);
        if (!ParseInteger(PercentDecode(fields[6]), entry.nominalCapacityGb) ||
            !ParseInteger(PercentDecode(fields[7]), entry.capacityMinBytes) ||
            !ParseInteger(PercentDecode(fields[8]), entry.capacityMaxBytes) ||
            !ParseDecimal(PercentDecode(fields[9]), entry.ratedTbw) ||
            !ParseInteger(PercentDecode(fields[10]), entry.warrantyYears)) {
            error = L"Invalid numeric endurance database field at line " +
                    std::to_wstring(lineNumber) + L".";
            return false;
        }
        entry.source.type = DecodeWide(fields[11]);
        entry.source.title = DecodeWide(fields[12]);
        entry.source.url = DecodeWide(fields[13]);
        entry.source.checkedDate = DecodeWide(fields[14]);
        entry.notes = DecodeWide(fields[15]);

        if (entry.interfaceType == InterfaceType::Unsupported || !std::isfinite(entry.ratedTbw) || entry.ratedTbw <= 0 ||
            entry.capacityMinBytes == 0 || entry.capacityMinBytes > entry.capacityMaxBytes ||
            entry.source.type.empty() || entry.source.title.empty() || entry.source.url.empty() ||
            entry.source.checkedDate.empty() ||
            (entry.exactModels.empty() && entry.skus.empty() && entry.aliases.empty())) {
            error = L"Incomplete endurance database record at line " + std::to_wstring(lineNumber) + L".";
            return false;
        }
        parsedEntries.push_back(std::move(entry));
    }
    if (input.bad()) {
        error = L"Failed while reading the endurance database.";
        return false;
    }
    entries_ = std::move(parsedEntries);
    return true;
}

}  // namespace ssdw
