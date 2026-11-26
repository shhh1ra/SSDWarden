#include "erase/EraseSafety.h"
#include "erase/VolumeMapping.h"

#include "ata/AtaDevice.h"
#include "common/Text.h"
#include "nvme/NvmeDevice.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cwchar>

namespace ssdw {
namespace {

class WindowsVolumeApi final : public VolumeMappingApi {
public:
    bool Query(HANDLE volume, DWORD code, std::span<std::byte> output, DWORD& returned, DWORD& error) override {
        returned = 0; error = ERROR_SUCCESS;
        if (volume == INVALID_HANDLE_VALUE || volume == nullptr) { error = ERROR_INVALID_HANDLE; return false; }
        if (!DeviceIoControl(volume, code, nullptr, 0, output.data(), static_cast<DWORD>(output.size()), &returned, nullptr)) {
            error = GetLastError(); return false;
        }
        return true;
    }
    bool Layout(unsigned number, std::span<std::byte> output, DWORD& returned, DWORD& error) override {
        auto disk = OpenPhysicalDrive(number, GENERIC_READ, error);
        if (!disk.IsValid()) return false;
        std::wstring reason;
        if (!VerifyPhysicalDeviceNumber(disk.Get(), number, reason)) { error = ERROR_INVALID_DATA; return false; }
        return Query(disk.Get(), IOCTL_DISK_GET_DRIVE_LAYOUT_EX, output, returned, error);
    }
    std::wstring DosTarget(const std::wstring& alias) override {
        std::array<wchar_t, 32768> target{};
        const auto length = QueryDosDeviceW(alias.c_str(), target.data(), static_cast<DWORD>(target.size()));
        if (!length || length > target.size()) return {};
        const auto end = std::find(target.begin(), target.begin() + length, L'\0');
        return end == target.begin() + length ? L"" : std::wstring(target.begin(), end);
    }
    std::vector<std::wstring> MountPaths(const std::wstring& name) override {
        std::vector<wchar_t> paths(32768);
        DWORD required = 0;
        if (!GetVolumePathNamesForVolumeNameW(name.c_str(), paths.data(), static_cast<DWORD>(paths.size()), &required) ||
            required > paths.size()) return {};
        std::vector<std::wstring> result;
        std::size_t start = 0;
        while (start < required && paths[start]) {
            const auto end = std::find(paths.begin() + start, paths.begin() + required, L'\0');
            if (end == paths.begin() + required) return {};
            result.emplace_back(paths.begin() + start, end);
            start = static_cast<std::size_t>(end - paths.begin()) + 1;
        }
        return result;
    }
    UINT DriveType(const std::wstring& name) override { return GetDriveTypeW(name.c_str()); }
};

std::wstring VolumeFailure(const std::wstring& name, const std::wstring& phase, DWORD code) {
    return phase + L": " + name + L"; Win32=" + std::to_wstring(code) + L" (" + FormatWindowsError(code) + L").";
}

bool IsPeRamPath(const std::wstring& path) {
    if (!IsWindowsPe() || path.size() < 3 || path[1] != L':') return false;
    wchar_t target[1024]{};
    if (!QueryDosDeviceW(path.substr(0, 2).c_str(), target, 1024)) return false;
    return IsPeRamDevice(target);
}

bool ProtectPath(const std::wstring& path, const unsigned diskNumber, std::wstring& error,
                 WindowsVolumeApi& api, const EraseSafetyReport& report) {
    if (path.empty()) { error = L"Cannot resolve a protected path."; return false; }
    std::array<wchar_t, 32768> root{};
    std::array<wchar_t, 32768> volumeName{};
    if (!GetVolumePathNameW(path.c_str(), root.data(), static_cast<DWORD>(root.size()))) {
        const DWORD code = GetLastError();
        error = L"Cannot resolve protected path root: " + path + L"; Win32=" + std::to_wstring(code) + L" (" + FormatWindowsError(code) + L")";
        if (report) report(L"[Preflight] " + error);
        return false;
    }
    // Resolve mount points before trusting the RAM drive letter: mounted
    // folders may actually refer to a physical target disk.
    if (std::wstring_view(root.data()).size() == 3 && IsPeRamPath(root.data())) {
        if (report) report(L"[Preflight] Protected path is on verified WinPE RAM root (" + std::wstring(root.data()) + L"): " + path);
        return true;
    }
    if (!GetVolumeNameForVolumeMountPointW(root.data(), volumeName.data(), static_cast<DWORD>(volumeName.size()))) {
        const DWORD code = GetLastError();
        error = L"Cannot resolve protected Windows/application/log volume: " + path + L" (root=" + root.data() +
                L"); Win32=" + std::to_wstring(code) + L" (" + FormatWindowsError(code) + L")";
        if (report) report(L"[Preflight] " + error);
        return false;
    }
    std::wstring name(volumeName.data());
    if (!name.empty() && name.back() == L'\\') name.pop_back();
    UniqueHandle volume(CreateFileW(name.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                    nullptr, OPEN_EXISTING, 0, nullptr));
    const DWORD openError = volume.IsValid() ? ERROR_SUCCESS : GetLastError();
    if (report) {
        report(L"[Preflight] Checking protected path: \"" + path + L"\" -> root=\"" + root.data() +
               L"\" -> volume=\"" + name + L"\" (openValid=" + std::to_wstring(volume.IsValid() ? 1 : 0) +
               L", openWin32=" + std::to_wstring(openError) + L")");
    }
    const auto mapping = ResolveEraseVolume(volume.Get(), volumeName.data(), IsWindowsPe(), api);
    if (report) {
        for (const auto& line : mapping.trace) report(line);
    }
    if (mapping.kind == VolumeKind::PeRamDisk) {
        if (report) report(L"[Preflight] Protected path backed by WinPE RAM disk: " + path);
        return true;
    }
    if (mapping.kind != VolumeKind::Physical) {
        error = L"Protected path " + path + L": " + mapping.detail;
        if (openError) error += L"; open Win32=" + std::to_wstring(openError);
        if (report) report(L"[Preflight] " + error);
        return false;
    }
    if (report) {
        std::wstring diskList;
        for (const auto d : mapping.disks) diskList += L" PhysicalDrive" + std::to_wstring(d);
        report(L"[Preflight] Protected path mapped: \"" + path + L"\" ->" + diskList + L" (" + mapping.detail + L")");
    }
    if (std::find(mapping.disks.begin(), mapping.disks.end(), diskNumber) != mapping.disks.end()) {
        error = L"Erase blocked: target contains a protected Windows/application/log path: " + path + L" (" + name + L").";
        if (report) report(L"[Preflight] " + error);
        return false;
    }
    return true;
}

bool CheckBootPartitions(HANDLE disk, std::wstring& error, const EraseSafetyReport& report) {
    if (IsWindowsPe()) {
        if (report) report(L"[Preflight] Boot-partition check skipped: running in WinPE (offline OS/EFI partitions permitted).");
        return true;
    }
    std::vector<std::byte> bytes(1024 * 1024);
    DWORD returned = 0;
    if (!DeviceIoControl(disk, IOCTL_DISK_GET_DRIVE_LAYOUT_EX, nullptr, 0, bytes.data(),
                         static_cast<DWORD>(bytes.size()), &returned, nullptr)) {
        const DWORD code = GetLastError();
        error = L"Cannot prove disk is free of boot/system partitions: Win32=" + std::to_wstring(code) +
                L" (" + FormatWindowsError(code) + L")";
        if (report) report(L"[Preflight] " + error);
        return false;
    }
    constexpr GUID efi = {0xc12a7328, 0xf81f, 0x11d2, {0xba,0x4b,0x00,0xa0,0xc9,0x3e,0xc9,0x3b}};
    if (returned < offsetof(DRIVE_LAYOUT_INFORMATION_EX, PartitionEntry)) {
        error = L"Truncated partition layout.";
        if (report) report(L"[Preflight] " + error);
        return false;
    }
    const auto* layout = reinterpret_cast<const DRIVE_LAYOUT_INFORMATION_EX*>(bytes.data());
    if (layout->PartitionCount > (returned - offsetof(DRIVE_LAYOUT_INFORMATION_EX, PartitionEntry)) /
        sizeof(PARTITION_INFORMATION_EX)) {
        error = L"Invalid partition layout.";
        if (report) report(L"[Preflight] " + error);
        return false;
    }
    if (report) {
        report(L"[Preflight] Target partition layout: style=" + std::to_wstring(static_cast<int>(layout->PartitionStyle)) +
               L", entries=" + std::to_wstring(layout->PartitionCount) + L", bytes=" + std::to_wstring(returned));
    }
    for (DWORD i = 0; i < layout->PartitionCount; ++i) {
        const auto& partition = layout->PartitionEntry[i];
        if (partition.PartitionLength.QuadPart <= 0) continue;
        if (report) {
            wchar_t mbrHex[16]{};
            swprintf_s(mbrHex, L"0x%02X",
                       partition.PartitionStyle == PARTITION_STYLE_MBR
                           ? static_cast<unsigned int>(partition.Mbr.PartitionType) : 0u);
            report(L"[Preflight]   entry[" + std::to_wstring(i) + L"]: part#" +
                   std::to_wstring(partition.PartitionNumber) + L" style=" +
                   std::to_wstring(static_cast<int>(partition.PartitionStyle)) + L" offset=" +
                   std::to_wstring(partition.StartingOffset.QuadPart) + L" len=" +
                   std::to_wstring(partition.PartitionLength.QuadPart) + L" mbrType=" + mbrHex +
                   L" boot=" + std::to_wstring(partition.PartitionStyle == PARTITION_STYLE_MBR && partition.Mbr.BootIndicator ? 1 : 0));
        }
        if ((partition.PartitionStyle == PARTITION_STYLE_GPT && IsEqualGUID(partition.Gpt.PartitionType, efi)) ||
            (partition.PartitionStyle == PARTITION_STYLE_MBR && partition.Mbr.BootIndicator)) {
            error = L"Erase blocked: boot/system partition detected (entry " + std::to_wstring(i) +
                    L", part#" + std::to_wstring(partition.PartitionNumber) + L"). Use WinPE for offline erasure.";
            if (report) report(L"[Preflight] " + error);
            return false;
        }
    }
    return true;
}

}  // namespace

bool IsWindowsPe() {
    HKEY key = nullptr;
    const LSTATUS status = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\MiniNT",
                                        0, KEY_READ, &key);
    if (status == ERROR_SUCCESS) { RegCloseKey(key); return true; }
    return false;
}

BOOL EraseDeviceIoControl(HANDLE disk, DWORD code, void* input, DWORD inputSize,
                          void* output, DWORD outputSize, DWORD* returned) {
    return DeviceIoControl(disk, code, input, inputSize, output, outputSize, returned, nullptr);
}

ULONGLONG EraseMonitorTick() { return GetTickCount64(); }
void EraseMonitorWait(DWORD milliseconds) { Sleep(milliseconds); }

bool ReinspectEraseTarget(HANDLE handle, const unsigned diskNumber, DeviceSnapshot& disk, std::wstring& error) {
    disk = {};
    disk.diskNumber = diskNumber;
    disk.devicePath = L"\\\\.\\PhysicalDrive" + std::to_wstring(diskNumber);
    StorageDescriptorInfo descriptor;
    if (!VerifyPhysicalDeviceNumber(handle, diskNumber, error) ||
        !QueryStorageDescriptor(handle, descriptor, error) ||
        !QueryDiskLength(handle, disk.identity.capacityBytes, error)) return false;
    disk.descriptorValid = true;
    disk.busType = static_cast<unsigned int>(descriptor.busType);
    disk.removable = descriptor.removable;
    disk.identity.vendor = descriptor.vendor;
    disk.identity.model = descriptor.model;
    disk.identity.firmware = descriptor.firmware;
    disk.identity.serial = descriptor.serial;
    disk.descriptorIdentity = disk.identity;
    if (descriptor.removable) { error = L"Removable device is outside erase scope."; return false; }
    if (descriptor.busType == BusTypeSata) {
        disk.identity.interfaceType = InterfaceType::Ata;
        AtaDevice::Inspect(handle, disk);
        // Destructive scope requires positive ATA IDENTIFY SSD evidence. The
        // inventory's best-effort seek-penalty fallback is insufficient here.
    } else if (descriptor.busType == BusTypeNvme) {
        disk.identity.interfaceType = InterfaceType::Nvme;
        NvmeDevice::Inspect(handle, disk);
    } else { error = L"Unsupported storage transport (" + DescribeBusType(disk.busType) + L")."; return false; }
    disk.descriptorIdentity.interfaceType = disk.identity.interfaceType;
    disk.supported = disk.solidStateConfirmed && disk.protocolIdentityConfirmed && !disk.identity.model.empty();
    disk.readable = disk.descriptorValid && disk.identity.capacityBytes > 0;
    if (!disk.supported) {
        error = L"Fresh protocol identification did not confirm a supported SSD.";
        for (const auto& d : disk.diagnostics) error += L" [" + d + L"]";
        return false;
    }
    return true;
}

bool ProtectAndLockEraseTarget(HANDLE disk, const unsigned diskNumber, const std::filesystem::path& log,
                               std::vector<UniqueHandle>& volumeLocks, std::wstring& error, const EraseSafetyReport& report) {
    error.clear();
    WindowsVolumeApi api;
    const bool pe = IsWindowsPe();
    if (report) report(pe ? L"[Preflight] Volume preflight start: WinPE (offline Linux/EFI partitions are permitted)."
                          : L"[Preflight] Volume preflight start: installed Windows (boot/system partitions are protected).");
    std::array<wchar_t, 32768> path{};
    const UINT windowsLength = GetWindowsDirectoryW(path.data(), static_cast<UINT>(path.size()));
    if (windowsLength == 0 || windowsLength >= path.size()) { error = L"Cannot resolve Windows directory."; return false; }
    const std::wstring winDir(path.data());
    if (!ProtectPath(winDir, diskNumber, error, api, report)) return false;
    const DWORD moduleLength = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (moduleLength == 0 || moduleLength >= path.size()) { error = L"Cannot resolve application path."; return false; }
    const std::wstring exePath(path.data());
    if (!ProtectPath(exePath, diskNumber, error, api, report) ||
        !ProtectPath(log.wstring(), diskNumber, error, api, report) ||
        !CheckBootPartitions(disk, error, report)) return false;

    std::array<wchar_t, 1024> name{};
    const HANDLE search = FindFirstVolumeW(name.data(), static_cast<DWORD>(name.size()));
    if (search == INVALID_HANDLE_VALUE) {
        const DWORD code = GetLastError();
        error = L"Cannot enumerate volumes: Win32=" + std::to_wstring(code) + L" (" + FormatWindowsError(code) + L")";
        if (report) report(L"[Preflight] " + error);
        return false;
    }
    struct SearchGuard { HANDLE h; ~SearchGuard() { FindVolumeClose(h); } } guard{search};
    unsigned volumeIndex = 0;
    do {
        ++volumeIndex;
        std::wstring volumeName(name.data());
        if (volumeName.empty() || volumeName.back() != L'\\') { error = L"Invalid volume name."; return false; }
        volumeName.pop_back();
        UniqueHandle volume(CreateFileW(volumeName.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                        nullptr, OPEN_EXISTING, 0, nullptr));
        const DWORD openError = volume.IsValid() ? ERROR_SUCCESS : GetLastError();
        if (report) {
            std::wstring mountsText;
            for (const auto& mp : api.MountPaths(name.data())) {
                if (!mountsText.empty()) mountsText += L", ";
                mountsText += mp;
            }
            if (mountsText.empty()) mountsText = L"<none>";
            report(L"[Preflight] Volume #" + std::to_wstring(volumeIndex) + L": " + volumeName +
                   L" | driveType=" + std::to_wstring(api.DriveType(name.data())) +
                   L" | mountPaths=[" + mountsText + L"]" +
                   L" | openValid=" + std::to_wstring(volume.IsValid() ? 1 : 0) +
                   L", openWin32=" + std::to_wstring(openError));
        }
        const auto mapping = ResolveEraseVolume(volume.Get(), name.data(), pe, api);
        if (report) {
            for (const auto& line : mapping.trace) report(line);
        }
        if (mapping.kind == VolumeKind::PeRamDisk || mapping.kind == VolumeKind::Optical) {
            if (report) report(L"[Preflight] Non-physical volume skipped: " + volumeName + L"; " + mapping.detail);
            continue;
        }
        if (mapping.kind != VolumeKind::Physical) {
            error = mapping.detail;
            if (openError) error += L"; open Win32=" + std::to_wstring(openError);
            if (report) report(L"[Preflight] Volume mapping blocked: " + error);
            return false;
        }
        const auto& disks = mapping.disks;
        if (report) {
            std::wstring numbers;
            for (const auto number : disks) numbers += L" PhysicalDrive" + std::to_wstring(number);
            report(L"[Preflight] Volume " + volumeName + L" ->" + numbers + L"; " + mapping.detail);
        }
        if (std::find(disks.begin(), disks.end(), diskNumber) == disks.end()) continue;
        if (std::any_of(disks.begin(), disks.end(), [diskNumber](unsigned n) { return n != diskNumber; })) {
            error = L"Erase blocked: target participates in a volume spanning multiple disks (" + volumeName + L").";
            if (report) report(L"[Preflight] " + error);
            return false;
        }
        if (report) report(L"[Preflight] Target volume matched PhysicalDrive" + std::to_wstring(diskNumber) +
                           L": opening RW to lock & dismount " + volumeName);
        const HANDLE writable = CreateFileW(volumeName.c_str(), GENERIC_READ | GENERIC_WRITE,
                                            FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
        if (writable == INVALID_HANDLE_VALUE) {
            const DWORD rwErr = GetLastError();
            error = VolumeFailure(volumeName, L"Cannot open target volume for locking", rwErr);
            if (report) report(L"[Preflight] " + error);
            return false;
        }
        volume.Reset(writable);
        DWORD returned = 0;
        if (!DeviceIoControl(volume.Get(), FSCTL_LOCK_VOLUME, nullptr, 0, nullptr, 0, &returned, nullptr)) {
            const DWORD lockError = GetLastError();
            error = VolumeFailure(volumeName, L"Cannot lock target volume (in use, system/pagefile or unsupported filesystem)", lockError);
            if (report) report(L"[Preflight] " + error);
            return false;
        }
        if (report) report(L"[Preflight] FSCTL_LOCK_VOLUME succeeded on " + volumeName + L"; re-verifying locked mapping...");
        const auto locked = ResolveEraseVolume(volume.Get(), name.data(), pe, api);
        if (report) {
            for (const auto& line : locked.trace) report(line);
        }
        if (locked.kind != VolumeKind::Physical || locked.disks.empty() ||
            std::any_of(locked.disks.begin(), locked.disks.end(), [diskNumber](unsigned n) { return n != diskNumber; })) {
            error = L"Locked target volume mapping changed or became unknown: " + volumeName + L"; " + locked.detail;
            if (report) report(L"[Preflight] " + error);
            return false;
        }
        if (!DeviceIoControl(volume.Get(), FSCTL_DISMOUNT_VOLUME, nullptr, 0, nullptr, 0, &returned, nullptr)) {
            const DWORD dismountErr = GetLastError();
            error = VolumeFailure(volumeName, L"Cannot dismount locked target volume", dismountErr);
            if (report) report(L"[Preflight] " + error);
            return false;
        }
        if (report) report(L"[Preflight] Target volume locked and dismounted: " + volumeName);
        volumeLocks.push_back(std::move(volume));
    } while (FindNextVolumeW(search, name.data(), static_cast<DWORD>(name.size())));
    const DWORD enumEndError = GetLastError();
    if (enumEndError != ERROR_NO_MORE_FILES) {
        error = L"Volume enumeration was interrupted: Win32=" + std::to_wstring(enumEndError) +
                L" (" + FormatWindowsError(enumEndError) + L")";
        if (report) report(L"[Preflight] " + error);
        return false;
    }
    if (report) {
        report(L"[Preflight] Volume preflight complete: inspectedVolumes=" + std::to_wstring(volumeIndex) +
               L", targetVolumesLocked=" + std::to_wstring(volumeLocks.size()));
    }
    return true;
}

}  // namespace ssdw
