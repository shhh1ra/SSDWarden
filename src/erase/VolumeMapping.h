#pragma once

#include <windows.h>
#include <winioctl.h>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ssdw {
enum class VolumeKind { Blocked, Physical, PeRamDisk, Optical };
struct VolumeMapping {
    VolumeKind kind = VolumeKind::Blocked;
    std::vector<unsigned> disks;
    std::wstring detail;
    std::vector<std::wstring> trace;
};

// Read-only OS boundary. Tests supply byte responses; no real storage backend
// is linked into the mapping test executable.
class VolumeMappingApi {
public:
    virtual ~VolumeMappingApi() = default;
    virtual bool Query(HANDLE volume, DWORD code, std::span<std::byte> output, DWORD& returned, DWORD& error) = 0;
    virtual bool Layout(unsigned diskNumber, std::span<std::byte> output, DWORD& returned, DWORD& error) = 0;
    virtual std::wstring DosTarget(const std::wstring& alias) = 0;
    virtual std::vector<std::wstring> MountPaths(const std::wstring& volumeName) = 0;
    virtual UINT DriveType(const std::wstring& volumeName) = 0;
};

bool IsPeRamDevice(std::wstring_view target);
VolumeMapping ResolveEraseVolume(HANDLE volume, const std::wstring& volumeName, bool pe, VolumeMappingApi& api);
} // namespace ssdw
