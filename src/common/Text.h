#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ssdw {

std::wstring Trim(std::wstring_view value);
std::string Trim(std::string_view value);
std::wstring Utf8ToWide(std::string_view value);
std::string WideToUtf8(std::wstring_view value);
std::wstring NormalizeIdentity(std::wstring_view value);
std::wstring FormatCapacity(std::uint64_t bytes);
std::wstring FormatDecimal(long double value, int precision = 1);
std::wstring FormatWindowsError(unsigned long error);
std::vector<std::string> Split(std::string_view input, char delimiter);
std::string PercentDecode(std::string_view value);

std::wstring AtaSwappedString(const std::array<std::uint16_t, 256>& words,
                              std::size_t firstWord,
                              std::size_t wordCount);

std::uint16_t ReadLe16(const std::byte* data);
std::uint32_t ReadLe32(const std::byte* data);
std::uint64_t ReadLe64(const std::byte* data);
std::wstring UInt128LeToDecimal(const std::byte* data);
long double UInt128LeToLongDouble(const std::byte* data);

}  // namespace ssdw

