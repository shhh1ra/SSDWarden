#pragma once

#include <windows.h>
#include <winioctl.h>

#include <cstdint>
#include <string>

namespace ssdw {

class UniqueHandle final {
public:
    UniqueHandle() = default;
    explicit UniqueHandle(HANDLE handle) : handle_(handle) {}
    ~UniqueHandle();

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;
    UniqueHandle(UniqueHandle&& other) noexcept;
    UniqueHandle& operator=(UniqueHandle&& other) noexcept;

    HANDLE Get() const noexcept { return handle_; }
    bool IsValid() const noexcept { return handle_ != INVALID_HANDLE_VALUE && handle_ != nullptr; }
    HANDLE Release() noexcept;
    void Reset(HANDLE handle = INVALID_HANDLE_VALUE) noexcept;

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

struct StorageDescriptorInfo {
    STORAGE_BUS_TYPE busType = BusTypeUnknown;
    bool removable = false;
    std::wstring vendor;
    std::wstring model;
    std::wstring firmware;
    std::wstring serial;
};

UniqueHandle OpenPhysicalDrive(unsigned int diskNumber, DWORD access, DWORD& error);
bool QueryStorageDescriptor(HANDLE handle, StorageDescriptorInfo& info, std::wstring& error);
bool QueryDiskLength(HANDLE handle, std::uint64_t& bytes, std::wstring& error);
bool QuerySeekPenalty(HANDLE handle, bool& incursSeekPenalty, std::wstring& error);
bool VerifyPhysicalDeviceNumber(HANDLE handle, unsigned int expectedNumber, std::wstring& error);

}  // namespace ssdw
