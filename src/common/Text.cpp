#include "common/Text.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <iomanip>
#include <limits>
#include <sstream>

namespace ssdw {
namespace {

bool IsWideSpace(const wchar_t value) {
    return std::iswspace(static_cast<wint_t>(value)) != 0;
}

bool IsNarrowSpace(const char value) {
    return value == ' ' || value == '\t' || value == '\r' || value == '\n';
}

int HexValue(const char value) {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

}  // namespace

std::wstring Trim(const std::wstring_view value) {
    const auto first = std::find_if_not(value.begin(), value.end(), IsWideSpace);
    const auto last = std::find_if_not(value.rbegin(), value.rend(), IsWideSpace).base();
    if (first >= last) return {};
    return std::wstring(first, last);
}

std::string Trim(const std::string_view value) {
    const auto first = std::find_if_not(value.begin(), value.end(), IsNarrowSpace);
    const auto last = std::find_if_not(value.rbegin(), value.rend(), IsNarrowSpace).base();
    if (first >= last) return {};
    return std::string(first, last);
}

std::wstring Utf8ToWide(const std::string_view value) {
    if (value.empty()) return {};
    const int required = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                                             static_cast<int>(value.size()), nullptr, 0);
    if (required <= 0) return {};
    std::wstring result(static_cast<std::size_t>(required), L'\0');
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(),
                            static_cast<int>(value.size()), result.data(), required) <= 0) {
        return {};
    }
    return result;
}

std::string WideToUtf8(const std::wstring_view value) {
    if (value.empty()) return {};
    const int required = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
                                             static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    if (required <= 0) return {};
    std::string result(static_cast<std::size_t>(required), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
                            static_cast<int>(value.size()), result.data(), required, nullptr, nullptr) <= 0) {
        return {};
    }
    return result;
}

std::wstring NormalizeIdentity(const std::wstring_view value) {
    std::wstring normalized;
    normalized.reserve(value.size());
    bool pendingSpace = false;
    for (const wchar_t character : value) {
        if (std::iswalnum(static_cast<wint_t>(character)) != 0) {
            if (pendingSpace && !normalized.empty()) normalized.push_back(L' ');
            normalized.push_back(static_cast<wchar_t>(std::towupper(static_cast<wint_t>(character))));
            pendingSpace = false;
        } else {
            pendingSpace = true;
        }
    }
    return Trim(normalized);
}

std::wstring FormatCapacity(const std::uint64_t bytes) {
    constexpr long double gib = 1024.0L * 1024.0L * 1024.0L;
    constexpr long double tib = gib * 1024.0L;
    std::wostringstream stream;
    if (bytes >= static_cast<std::uint64_t>(tib)) {
        stream << std::fixed << std::setprecision(bytes % static_cast<std::uint64_t>(tib) == 0 ? 0 : 2)
               << static_cast<long double>(bytes) / tib << L" TiB";
    } else {
        stream << std::fixed << std::setprecision(1) << static_cast<long double>(bytes) / gib << L" GiB";
    }
    return stream.str();
}

std::wstring FormatDecimal(const long double value, const int precision) {
    std::wostringstream stream;
    stream << std::fixed << std::setprecision(precision) << value;
    return stream.str();
}

std::wstring FormatWindowsError(const unsigned long error) {
    wchar_t* buffer = nullptr;
    const DWORD length = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                            FORMAT_MESSAGE_IGNORE_INSERTS,
                                        nullptr, error, 0, reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
    if (length == 0 || buffer == nullptr) {
        return L"Windows error " + std::to_wstring(error);
    }
    std::wstring message(buffer, length);
    LocalFree(buffer);
    return Trim(message) + L" (" + std::to_wstring(error) + L")";
}

std::vector<std::string> Split(const std::string_view input, const char delimiter) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    for (std::size_t index = 0; index <= input.size(); ++index) {
        if (index == input.size() || input[index] == delimiter) {
            parts.emplace_back(input.substr(start, index - start));
            start = index + 1;
        }
    }
    return parts;
}

std::string PercentDecode(const std::string_view value) {
    std::string decoded;
    decoded.reserve(value.size());
    for (std::size_t index = 0; index < value.size(); ++index) {
        if (value[index] == '%' && index + 2 < value.size()) {
            const int high = HexValue(value[index + 1]);
            const int low = HexValue(value[index + 2]);
            if (high >= 0 && low >= 0) {
                decoded.push_back(static_cast<char>((high << 4) | low));
                index += 2;
                continue;
            }
        }
        decoded.push_back(value[index]);
    }
    return decoded;
}

std::wstring AtaSwappedString(const std::array<std::uint16_t, 256>& words,
                              const std::size_t firstWord,
                              const std::size_t wordCount) {
    if (firstWord > words.size() || wordCount > words.size() - firstWord) return {};
    std::string text;
    text.reserve(wordCount * 2);
    for (std::size_t index = firstWord; index < firstWord + wordCount; ++index) {
        text.push_back(static_cast<char>((words[index] >> 8) & 0xff));
        text.push_back(static_cast<char>(words[index] & 0xff));
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\0')) text.pop_back();
    const auto first = std::find_if_not(text.begin(), text.end(), [](const char ch) {
        return ch == ' ' || ch == '\0';
    });
    text.erase(text.begin(), first);

    // ATA strings are nominally ASCII. Replacing control bytes keeps UI/log output safe.
    for (char& character : text) {
        const auto byte = static_cast<unsigned char>(character);
        if (byte < 0x20 || byte == 0x7f) character = '?';
    }
    return Utf8ToWide(text);
}

std::uint16_t ReadLe16(const std::byte* data) {
    return static_cast<std::uint16_t>(std::to_integer<unsigned int>(data[0]) |
                                      (std::to_integer<unsigned int>(data[1]) << 8));
}

std::uint32_t ReadLe32(const std::byte* data) {
    return static_cast<std::uint32_t>(ReadLe16(data)) |
           (static_cast<std::uint32_t>(ReadLe16(data + 2)) << 16);
}

std::uint64_t ReadLe64(const std::byte* data) {
    return static_cast<std::uint64_t>(ReadLe32(data)) |
           (static_cast<std::uint64_t>(ReadLe32(data + 4)) << 32);
}

std::wstring UInt128LeToDecimal(const std::byte* data) {
    std::array<std::uint32_t, 4> limbs{
        ReadLe32(data), ReadLe32(data + 4), ReadLe32(data + 8), ReadLe32(data + 12)};
    if (limbs[0] == 0 && limbs[1] == 0 && limbs[2] == 0 && limbs[3] == 0) return L"0";

    std::wstring digits;
    while (limbs[0] != 0 || limbs[1] != 0 || limbs[2] != 0 || limbs[3] != 0) {
        std::uint64_t remainder = 0;
        for (std::size_t index = limbs.size(); index-- > 0;) {
            const std::uint64_t dividend = (remainder << 32) | limbs[index];
            limbs[index] = static_cast<std::uint32_t>(dividend / 10);
            remainder = dividend % 10;
        }
        digits.push_back(static_cast<wchar_t>(L'0' + remainder));
    }
    std::reverse(digits.begin(), digits.end());
    return digits;
}

long double UInt128LeToLongDouble(const std::byte* data) {
    long double result = 0;
    for (std::size_t index = 16; index-- > 0;) {
        result = result * 256.0L + std::to_integer<unsigned int>(data[index]);
    }
    return result;
}

}  // namespace ssdw
