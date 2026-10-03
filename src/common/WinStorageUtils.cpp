#include "common/WinStorageUtils.h"

#include "common/Text.h"

#include <algorithm>
#include <cstddef>
#include <vector>

namespace ssdw {
namespace {

std::wstring DescriptorString(const std::vector<std::byte>& buffer, const DWORD offset) {
    if (offset == 0 || offset >= buffer.size()) return {};
    const char* begin = reinterpret_cast<const char*>(buffer.data() + offset);
    const char* end = reinterpret_cast<const char*>(buffer.data() + buffer.size());
    const char* terminator = std::find(begin, end, '\0');
    if (terminator == end) return {};
    const std::string_view value(begin, static_cast<std::size_t>(terminator - begin));
    // Windows storage descriptor strings are ANSI. Most device identifiers are ASCII;
    // decode valid UTF-8 first and fall back to the active ANSI code page.
    std::wstring wide = Utf8ToWide(value);
    if (!wide.empty() || value.empty()) return Trim(wide);
    const int required = MultiByteToWideChar(CP_ACP, 0, value.data(), static_cast<int>(value.size()),
                                             nullptr, 0);
    if (required <= 0) return {};
    wide.resize(static_cast<std::size_t>(required));
    MultiByteToWideChar(CP_ACP, 0, value.data(), static_cast<int>(value.size()), wide.data(), required);
    return Trim(wide);
}

}  // namespace

UniqueHandle::~UniqueHandle() {
    Reset();
}

UniqueHandle::UniqueHandle(UniqueHandle&& other) noexcept : handle_(other.Release()) {}

UniqueHandle& UniqueHandle::operator=(UniqueHandle&& other) noexcept {
    if (this != &other) Reset(other.Release());
    return *this;
}

HANDLE UniqueHandle::Release() noexcept {
    const HANDLE value = handle_;
    handle_ = INVALID_HANDLE_VALUE;
    return value;
}

void UniqueHandle::Reset(const HANDLE handle) noexcept {
    if (IsValid()) CloseHandle(handle_);
    handle_ = handle;
}

UniqueHandle OpenPhysicalDrive(const unsigned int diskNumber, const DWORD access, DWORD& error) {
    const std::wstring path = L"\\\\.\\PhysicalDrive" + std::to_wstring(diskNumber);
    const HANDLE handle = CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) error = GetLastError();
    else error = ERROR_SUCCESS;
    return UniqueHandle(handle);
}

bool QueryStorageDescriptor(HANDLE handle, StorageDescriptorInfo& info, std::wstring& error) {
    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceProperty;
    query.QueryType = PropertyStandardQuery;
    STORAGE_DESCRIPTOR_HEADER header{};
    DWORD returned = 0;
    if (!DeviceIoControl(handle, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query),
                         &header, sizeof(header), &returned, nullptr)) {
        error = FormatWindowsError(GetLastError());
        return false;
    }
    if (header.Size < sizeof(STORAGE_DEVICE_DESCRIPTOR) || header.Size > 1024u * 1024u) {
        error = L"Storage descriptor reported an invalid size.";
        return false;
    }

    std::vector<std::byte> buffer(header.Size);
    if (!DeviceIoControl(handle, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query),
                         buffer.data(), static_cast<DWORD>(buffer.size()), &returned, nullptr)) {
        error = FormatWindowsError(GetLastError());
        return false;
    }
    if (returned < sizeof(STORAGE_DEVICE_DESCRIPTOR)) {
        error = L"Storage descriptor response is truncated.";
        return false;
    }
    const auto* descriptor = reinterpret_cast<const STORAGE_DEVICE_DESCRIPTOR*>(buffer.data());
    info.busType = descriptor->BusType;
    info.removable = descriptor->RemovableMedia != FALSE;
    info.vendor = DescriptorString(buffer, descriptor->VendorIdOffset);
    info.model = DescriptorString(buffer, descriptor->ProductIdOffset);
    info.firmware = DescriptorString(buffer, descriptor->ProductRevisionOffset);
    info.serial = DescriptorString(buffer, descriptor->SerialNumberOffset);
    return true;
}

bool QueryDiskLength(HANDLE handle, std::uint64_t& bytes, std::wstring& error) {
    GET_LENGTH_INFORMATION length{};
    DWORD returned = 0;
    if (!DeviceIoControl(handle, IOCTL_DISK_GET_LENGTH_INFO, nullptr, 0, &length, sizeof(length),
                         &returned, nullptr)) {
        error = FormatWindowsError(GetLastError());
        return false;
    }
    if (length.Length.QuadPart <= 0) {
        error = L"Disk reported a non-positive capacity.";
        return false;
    }
    bytes = static_cast<std::uint64_t>(length.Length.QuadPart);
    return true;
}

bool QuerySeekPenalty(HANDLE handle, bool& incursSeekPenalty, std::wstring& error) {
    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceSeekPenaltyProperty;
    query.QueryType = PropertyStandardQuery;
    DEVICE_SEEK_PENALTY_DESCRIPTOR descriptor{};
    DWORD returned = 0;
    if (!DeviceIoControl(handle, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query),
                         &descriptor, sizeof(descriptor), &returned, nullptr)) {
        error = FormatWindowsError(GetLastError());
        return false;
    }
    if (returned < sizeof(descriptor) || descriptor.Size < sizeof(descriptor)) {
        error = L"Seek-penalty descriptor is truncated.";
        return false;
    }
    incursSeekPenalty = descriptor.IncursSeekPenalty != FALSE;
    return true;
}

bool VerifyPhysicalDeviceNumber(HANDLE handle,
                                const unsigned int expectedNumber,
                                std::wstring& error) {
    STORAGE_DEVICE_NUMBER number{};
    DWORD returned = 0;
    if (!DeviceIoControl(handle, IOCTL_STORAGE_GET_DEVICE_NUMBER, nullptr, 0,
                         &number, sizeof(number), &returned, nullptr)) {
        error = FormatWindowsError(GetLastError());
        return false;
    }
    if (number.DeviceType != FILE_DEVICE_DISK || number.DeviceNumber != expectedNumber) {
        error = L"Physical-drive identity changed while opening the device.";
        return false;
    }
    return true;
}

}  // namespace ssdw

