#include "erase/VolumeMapping.h"
#include "common/Text.h"

#include <algorithm>
#include <cstring>
#include <cwchar>

namespace ssdw {
namespace {
template<class T>
T Read(const std::span<const std::byte> bytes, std::size_t offset = 0) {
    T value{}; std::memcpy(&value, bytes.data() + offset, sizeof(value)); return value;
}

bool BasicPartitionType(const PARTITION_INFORMATION_EX& p) {
    constexpr GUID ldmData = {0xaf9b60a0,0x1431,0x4f62,{0xbc,0x68,0x33,0x11,0x71,0x4a,0x69,0xad}};
    constexpr GUID ldmMetadata = {0x5808c8aa,0x7e8f,0x42e0,{0x85,0xd2,0xe1,0xe9,0x04,0x34,0xcf,0xb3}};
    if (p.PartitionStyle == PARTITION_STYLE_MBR)
        return p.Mbr.PartitionType != 0 && p.Mbr.PartitionType != 0x42;
    const GUID empty{};
    return p.PartitionStyle == PARTITION_STYLE_GPT && !IsEqualGUID(p.Gpt.PartitionType, empty) &&
           !IsEqualGUID(p.Gpt.PartitionType, ldmData) && !IsEqualGUID(p.Gpt.PartitionType, ldmMetadata);
}

bool BasicPartition(const PARTITION_INFORMATION_EX& p) {
    if (!p.PartitionNumber || p.PartitionNumber == MAXDWORD || p.StartingOffset.QuadPart < 0 ||
        p.PartitionLength.QuadPart <= 0 || !BasicPartitionType(p)) return false;
    return p.PartitionStyle != PARTITION_STYLE_MBR ||
        (p.Mbr.PartitionType != 0x05 && p.Mbr.PartitionType != 0x0f && p.Mbr.PartitionType != 0x85);
}

bool SamePartition(const PARTITION_INFORMATION_EX& a, const PARTITION_INFORMATION_EX& b) {
    if (a.PartitionStyle != b.PartitionStyle || a.PartitionNumber != b.PartitionNumber ||
        a.StartingOffset.QuadPart != b.StartingOffset.QuadPart || a.PartitionLength.QuadPart != b.PartitionLength.QuadPart)
        return false;
    return a.PartitionStyle == PARTITION_STYLE_MBR ? a.Mbr.PartitionType == b.Mbr.PartitionType :
        IsEqualGUID(a.Gpt.PartitionType, b.Gpt.PartitionType) && IsEqualGUID(a.Gpt.PartitionId, b.Gpt.PartitionId);
}

std::wstring FormatGuid(const GUID& g) {
    wchar_t buf[64]{};
    swprintf_s(buf, L"{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
               static_cast<unsigned long>(g.Data1),
               static_cast<unsigned int>(g.Data2),
               static_cast<unsigned int>(g.Data3),
               static_cast<unsigned int>(g.Data4[0]), static_cast<unsigned int>(g.Data4[1]),
               static_cast<unsigned int>(g.Data4[2]), static_cast<unsigned int>(g.Data4[3]),
               static_cast<unsigned int>(g.Data4[4]), static_cast<unsigned int>(g.Data4[5]),
               static_cast<unsigned int>(g.Data4[6]), static_cast<unsigned int>(g.Data4[7]));
    return buf;
}

std::wstring FormatPartitionSummary(const PARTITION_INFORMATION_EX& p) {
    std::wstring out = L"part#" + std::to_wstring(p.PartitionNumber) +
                       L" style=" + std::to_wstring(static_cast<int>(p.PartitionStyle)) +
                       L" offset=" + std::to_wstring(p.StartingOffset.QuadPart) +
                       L" len=" + std::to_wstring(p.PartitionLength.QuadPart);
    if (p.PartitionStyle == PARTITION_STYLE_MBR) {
        wchar_t mbr[64]{};
        swprintf_s(mbr, L" mbrType=0x%02X boot=%d",
                   static_cast<unsigned int>(p.Mbr.PartitionType), p.Mbr.BootIndicator ? 1 : 0);
        out += mbr;
    } else if (p.PartitionStyle == PARTITION_STYLE_GPT) {
        out += L" gptType=" + FormatGuid(p.Gpt.PartitionType) + L" gptId=" + FormatGuid(p.Gpt.PartitionId);
    }
    return out;
}

std::wstring Failure(const std::wstring& volume, const std::wstring& step, DWORD code) {
    return L"Cannot determine volume-to-disk mapping: " + volume + L"; " + step +
           L"; Win32=" + std::to_wstring(code) + L" (" + FormatWindowsError(code) + L"). No erase command submitted.";
}
} // namespace

bool IsPeRamDevice(const std::wstring_view target) {
    constexpr std::wstring_view prefix = L"\\Device\\Ramdisk";
    if (target.size() < prefix.size() || _wcsnicmp(target.data(), prefix.data(), prefix.size()) != 0) return false;
    const auto suffix = target.substr(prefix.size());
    return suffix.empty() || suffix.front() == L'{' || (suffix.front() >= L'0' && suffix.front() <= L'9') ||
        (suffix.size() > 6 && _wcsnicmp(suffix.data(), L"Volume", 6) == 0 && suffix[6] >= L'0' && suffix[6] <= L'9');
}

VolumeMapping ResolveEraseVolume(HANDLE volume, const std::wstring& name, const bool pe, VolumeMappingApi& api) {
    VolumeMapping result;
    std::vector<std::byte> bytes(65536);
    DWORD returned = 0, error = 0;
    if (api.Query(volume, IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS, bytes, returned, error)) {
        result.trace.push_back(L"  [map] extents query OK: returned=" + std::to_wstring(returned) + L" bytes");
        constexpr auto offset = offsetof(VOLUME_DISK_EXTENTS, Extents);
        if (returned > bytes.size() || returned < offset) {
            result.trace.push_back(L"  [map] extents header invalid/truncated");
            result.detail = Failure(name, L"truncated/oversized disk extents", ERROR_INVALID_DATA); return result;
        }
        const auto count = Read<DWORD>(bytes);
        result.trace.push_back(L"  [map] extentCount=" + std::to_wstring(count));
        if (!count || count > (returned - offset) / sizeof(DISK_EXTENT)) {
            result.detail = Failure(name, L"invalid disk extent count", ERROR_INVALID_DATA); return result;
        }
        for (DWORD i = 0; i < count; ++i) {
            const auto extent = Read<DISK_EXTENT>(bytes, offset + i * sizeof(DISK_EXTENT));
            result.trace.push_back(L"  [map] extent[" + std::to_wstring(i) + L"]: disk=" +
                std::to_wstring(extent.DiskNumber) + L", offset=" + std::to_wstring(extent.StartingOffset.QuadPart) +
                L", length=" + std::to_wstring(extent.ExtentLength.QuadPart));
            if (extent.DiskNumber == MAXDWORD || extent.StartingOffset.QuadPart < 0 || extent.ExtentLength.QuadPart <= 0) {
                result.disks.clear(); result.detail = Failure(name, L"invalid disk extent", ERROR_INVALID_DATA); return result;
            }
            result.disks.push_back(extent.DiskNumber);
        }
        result.kind = VolumeKind::Physical; result.detail = L"disk extents"; return result;
    }
    const DWORD extentsError = error;
    result.trace.push_back(L"  [map] extents query failed: Win32=" + std::to_wstring(extentsError) +
                           L" (" + FormatWindowsError(extentsError) + L")");
    // WinPE's X: may have a DOS alias even when QueryDosDevice(Volume{GUID})
    // does not. Only direct root aliases tied to this volume are accepted.
    if (pe) {
        std::wstring alias = name;
        if (alias.starts_with(L"\\\\?\\")) alias.erase(0, 4);
        if (!alias.empty() && alias.back() == L'\\') alias.pop_back();
        const std::wstring directTarget = api.DosTarget(alias);
        bool ram = IsPeRamDevice(directTarget);
        result.trace.push_back(L"  [map] WinPE alias=\"" + alias + L"\" -> dosTarget=\"" + directTarget +
                               L"\" (isRam=" + std::to_wstring(ram ? 1 : 0) + L")");
        if (!ram) for (const auto& path : api.MountPaths(name)) {
            std::wstring mountTarget;
            if (path.size() == 3 && path[1] == L':' && path[2] == L'\\') {
                mountTarget = api.DosTarget(path.substr(0, 2));
                if (IsPeRamDevice(mountTarget)) ram = true;
            }
            result.trace.push_back(L"  [map] WinPE mountPath=\"" + path + L"\" -> dosTarget=\"" + mountTarget +
                                   L"\" (isRam=" + std::to_wstring(ram ? 1 : 0) + L")");
            if (ram) break;
        }
        if (ram) { result.kind = VolumeKind::PeRamDisk; result.detail = L"verified WinPE RAM disk"; return result; }
    }
    STORAGE_DEVICE_NUMBER number{};
    const bool numberQuerySuccess = api.Query(volume, IOCTL_STORAGE_GET_DEVICE_NUMBER,
        std::as_writable_bytes(std::span(&number, 1)), returned, error);
    const bool numberOk = numberQuerySuccess && returned == sizeof(number);
    result.trace.push_back(L"  [map] IOCTL_STORAGE_GET_DEVICE_NUMBER: ok=" + std::to_wstring(numberOk ? 1 : 0) +
                           L", returned=" + std::to_wstring(returned) + L", Win32=" + std::to_wstring(error) +
                           (numberOk ? L", devType=" + std::to_wstring(number.DeviceType) +
                                       L", disk=" + std::to_wstring(number.DeviceNumber) +
                                       L", part=" + std::to_wstring(number.PartitionNumber)
                                     : L""));
    if (numberOk && number.DeviceType == FILE_DEVICE_CD_ROM) {
        const UINT driveType = api.DriveType(name);
        result.trace.push_back(L"  [map] optical check: DriveType=" + std::to_wstring(driveType));
        if (driveType == DRIVE_CDROM) {
            result.kind = VolumeKind::Optical; result.detail = L"verified optical volume"; return result;
        }
    }
    // Unsupported extents may be recovered only by proving an ordinary basic
    // partition against the independently opened physical disk's actual layout.
    // DeviceNumber alone is insufficient for dynamic/spanned volumes.
    if ((extentsError != ERROR_INVALID_FUNCTION && extentsError != ERROR_NOT_SUPPORTED) || !numberOk ||
        number.DeviceType != FILE_DEVICE_DISK || number.DeviceNumber == MAXDWORD ||
        !number.PartitionNumber || number.PartitionNumber == MAXDWORD) {
        result.detail = Failure(name, L"IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS; no verified basic-partition mapping", extentsError);
        return result;
    }
    PARTITION_INFORMATION_EX partition{};
    const bool partQueryOk = api.Query(volume, IOCTL_DISK_GET_PARTITION_INFO_EX,
        std::as_writable_bytes(std::span(&partition, 1)), returned, error);
    result.trace.push_back(L"  [map] IOCTL_DISK_GET_PARTITION_INFO_EX: ok=" + std::to_wstring(partQueryOk ? 1 : 0) +
                           L", returned=" + std::to_wstring(returned) + L", Win32=" + std::to_wstring(error) +
                           (partQueryOk && returned == sizeof(partition) ? L" | " + FormatPartitionSummary(partition) : L""));
    if (!partQueryOk || returned != sizeof(partition) || !BasicPartition(partition) ||
        partition.PartitionNumber != number.PartitionNumber) {
        result.detail = Failure(name, L"basic partition information unavailable/invalid", error ? error : ERROR_INVALID_DATA); return result;
    }
    bytes.resize(1024 * 1024);
    if (!api.Layout(number.DeviceNumber, bytes, returned, error)) {
        result.trace.push_back(L"  [map] physical layout cross-check failed on Disk " +
                               std::to_wstring(number.DeviceNumber) + L": Win32=" + std::to_wstring(error) +
                               L" (" + FormatWindowsError(error) + L")");
        result.detail = Failure(name, L"physical partition-layout cross-check", error); return result;
    }
    constexpr auto offset = offsetof(DRIVE_LAYOUT_INFORMATION_EX, PartitionEntry);
    if (returned > bytes.size() || returned < offset) {
        result.trace.push_back(L"  [map] physical layout truncated: returned=" + std::to_wstring(returned));
        result.detail = Failure(name, L"truncated physical partition layout", ERROR_INVALID_DATA); return result;
    }
    const auto style = Read<PARTITION_STYLE>(bytes);
    const auto count = Read<DWORD>(bytes, offsetof(DRIVE_LAYOUT_INFORMATION_EX, PartitionCount));
    result.trace.push_back(L"  [map] physical layout Disk " + std::to_wstring(number.DeviceNumber) +
                           L": style=" + std::to_wstring(static_cast<int>(style)) + L", entries=" + std::to_wstring(count));
    if (style != partition.PartitionStyle || !count || count > (returned - offset) / sizeof(PARTITION_INFORMATION_EX)) {
        result.detail = Failure(name, L"invalid physical partition layout", ERROR_INVALID_DATA); return result;
    }
    unsigned matches = 0;
    for (DWORD i = 0; i < count; ++i) {
        const auto p = Read<PARTITION_INFORMATION_EX>(bytes, offset + i * sizeof(PARTITION_INFORMATION_EX));
        if (p.PartitionLength.QuadPart <= 0) continue;
        result.trace.push_back(L"  [map]   layout[" + std::to_wstring(i) + L"]: " + FormatPartitionSummary(p));
        // Other foreign/hidden partitions may not have Windows partition
        // numbers. They must still have valid types and cannot be LDM members.
        if (p.PartitionStyle != style || p.StartingOffset.QuadPart < 0 || !BasicPartitionType(p)) {
            result.detail = Failure(name, L"non-basic/ambiguous physical partition layout", ERROR_INVALID_DATA); return result;
        }
        if (p.PartitionNumber == partition.PartitionNumber) {
            if (!SamePartition(p, partition)) {
                result.detail = Failure(name, L"partition identity/offset/length mismatch", ERROR_INVALID_DATA); return result;
            }
            ++matches;
        }
    }
    if (matches != 1) {
        result.detail = Failure(name, L"partition not uniquely present in physical layout", ERROR_INVALID_DATA); return result;
    }
    result.kind = VolumeKind::Physical;
    result.disks = {number.DeviceNumber};
    result.detail = L"verified basic partition (device number + partition identity + physical layout)";
    return result;
}
} // namespace ssdw
