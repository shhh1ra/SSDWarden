#include "common/StorageDescriptor.h"

#include "common/Text.h"

#include <algorithm>
#include <cstring>

namespace ssdw {
namespace {

bool ReadString(const std::span<const std::byte> bytes, const DWORD offset, std::wstring& output) {
    if (offset == 0) return true; // Optional Windows descriptor string.
    if (offset < offsetof(STORAGE_DEVICE_DESCRIPTOR, RawDeviceProperties) || offset >= bytes.size()) return false;
    const auto* first = reinterpret_cast<const char*>(bytes.data() + offset);
    const auto* end = reinterpret_cast<const char*>(bytes.data() + bytes.size());
    const auto* last = std::find(first, end, '\0');
    if (last == end) return false;
    const std::string_view value(first, static_cast<std::size_t>(last - first));
    output = Utf8ToWide(value);
    if (!output.empty() || value.empty()) { output = Trim(output); return true; }
    // Preserve the existing UTF-8-first / Windows ANSI fallback in both paths.
    const int size = MultiByteToWideChar(CP_ACP, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
    if (size <= 0) return false;
    output.resize(static_cast<std::size_t>(size));
    if (!MultiByteToWideChar(CP_ACP, 0, value.data(), static_cast<int>(value.size()), output.data(), size)) return false;
    output = Trim(output);
    return true;
}

}  // namespace

bool ParseStorageDescriptor(const std::span<const std::byte> bytes, StorageDescriptorInfo& info,
                            std::wstring& error) {
    info = {};
    error.clear();
    if (bytes.size() < sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
        error = L"Storage descriptor response is truncated."; return false;
    }
    // Do not assume arbitrary driver buffers have the C++ structure alignment.
    STORAGE_DEVICE_DESCRIPTOR descriptor{};
    std::memcpy(&descriptor, bytes.data(), sizeof(descriptor));
    if (descriptor.Size < sizeof(descriptor) || descriptor.Size > bytes.size()) {
        error = L"Storage descriptor reported an invalid size."; return false;
    }
    const auto payload = bytes.first(descriptor.Size);
    StorageDescriptorInfo parsed;
    parsed.busType = descriptor.BusType;
    parsed.removable = descriptor.RemovableMedia != FALSE;
    if (!ReadString(payload, descriptor.VendorIdOffset, parsed.vendor) ||
        !ReadString(payload, descriptor.ProductIdOffset, parsed.model) ||
        !ReadString(payload, descriptor.ProductRevisionOffset, parsed.firmware) ||
        !ReadString(payload, descriptor.SerialNumberOffset, parsed.serial)) {
        error = L"Storage descriptor contains an invalid string offset or missing terminator.";
        return false;
    }
    info = std::move(parsed);
    return true;
}

}  // namespace ssdw
