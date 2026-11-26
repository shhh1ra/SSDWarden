#include "common/WinStorageUtils.h"

#include "common/Text.h"

#include <cstddef>
#include <span>
#include <vector>

namespace ssdw {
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
    if (returned < sizeof(header) || header.Size < sizeof(STORAGE_DEVICE_DESCRIPTOR) || header.Size > 1024u * 1024u) {
        error = L"Storage descriptor reported an invalid size.";
        return false;
    }

    std::vector<std::byte> buffer(header.Size);
    if (!DeviceIoControl(handle, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query),
                         buffer.data(), static_cast<DWORD>(buffer.size()), &returned, nullptr)) {
        error = FormatWindowsError(GetLastError());
        return false;
    }
    if (returned > buffer.size()) {
        error = L"Storage descriptor returned more bytes than its buffer.";
        return false;
    }
    return ParseStorageDescriptor(std::span<const std::byte>(buffer.data(), returned), info, error);
}

bool QueryDiskLength(HANDLE handle, std::uint64_t& bytes, std::wstring& error) {
    GET_LENGTH_INFORMATION length{};
    DWORD returned = 0;
    if (!DeviceIoControl(handle, IOCTL_DISK_GET_LENGTH_INFO, nullptr, 0, &length, sizeof(length),
                         &returned, nullptr)) {
        error = FormatWindowsError(GetLastError());
        return false;
    }
    if (returned < sizeof(length) || length.Length.QuadPart <= 0) {
        error = L"Disk returned a truncated length or non-positive capacity.";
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
    if (returned < sizeof(number) || number.DeviceType != FILE_DEVICE_DISK || number.DeviceNumber != expectedNumber) {
        error = L"Physical-drive identity changed while opening the device.";
        return false;
    }
    return true;
}

}  // namespace ssdw

