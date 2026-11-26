#include "erase/VolumeMapping.h"

#include <cstring>
#include <iostream>
#include <map>

namespace {
int failures = 0;
void Check(bool condition, const char* message) {
    if (!condition) { ++failures; std::cerr << "FAIL: " << message << '\n'; }
}
constexpr GUID linuxType = {0x0fc63daf,0x8483,0x4772,{0x8e,0x79,0x3d,0x69,0xd8,0x47,0x7d,0xe4}};
constexpr GUID efiType = {0xc12a7328,0xf81f,0x11d2,{0xba,0x4b,0x00,0xa0,0xc9,0x3e,0xc9,0x3b}};
const std::wstring volumeName = L"\\\\?\\Volume{fixture}\\";

template<class T> void Put(std::vector<std::byte>& bytes, std::size_t offset, const T& value) {
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

struct Fake final : ssdw::VolumeMappingApi {
    bool useExtents = false, numberOk = true, partitionOk = true, layoutOk = true;
    DWORD extentsError = ERROR_INVALID_FUNCTION;
    STORAGE_DEVICE_NUMBER number{FILE_DEVICE_DISK, 7, 1};
    PARTITION_INFORMATION_EX partition{};
    std::vector<PARTITION_INFORMATION_EX> partitions;
    std::vector<std::byte> extents;
    std::map<std::wstring, std::wstring> aliases;
    std::vector<std::wstring> mountPaths;
    UINT driveType = DRIVE_FIXED;
    DWORD shortNumber = sizeof(STORAGE_DEVICE_NUMBER), shortPartition = sizeof(PARTITION_INFORMATION_EX);
    DWORD layoutLimit = MAXDWORD, extentsLimit = MAXDWORD;
    unsigned layoutReads = 0;

    Fake() {
        partition.PartitionStyle = PARTITION_STYLE_GPT;
        partition.PartitionNumber = 1;
        partition.StartingOffset.QuadPart = 1048576;
        partition.PartitionLength.QuadPart = 500000000;
        partition.Gpt.PartitionType = linuxType;
        partition.Gpt.PartitionId = efiType; // Arbitrary nonzero fixture partition ID.
        partitions = {partition};
        SetExtents({7});
    }
    void SetExtents(std::initializer_list<unsigned> disks) {
        extents.assign(offsetof(VOLUME_DISK_EXTENTS, Extents) + disks.size() * sizeof(DISK_EXTENT), std::byte{0});
        Put(extents, 0, static_cast<DWORD>(disks.size()));
        std::size_t offset = offsetof(VOLUME_DISK_EXTENTS, Extents);
        for (auto disk : disks) {
            DISK_EXTENT extent{}; extent.DiskNumber = disk; extent.StartingOffset.QuadPart = 1048576;
            extent.ExtentLength.QuadPart = 500000000;
            Put(extents, offset, extent); offset += sizeof(extent);
        }
    }
    bool Query(HANDLE, DWORD code, std::span<std::byte> output, DWORD& returned, DWORD& error) override {
        Check(code == IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS || code == IOCTL_STORAGE_GET_DEVICE_NUMBER ||
              code == IOCTL_DISK_GET_PARTITION_INFO_EX, "Resolver issues only the three permitted read-only queries");
        returned = 0; error = ERROR_SUCCESS;
        if (code == IOCTL_VOLUME_GET_VOLUME_DISK_EXTENTS) {
            if (!useExtents) { error = extentsError; return false; }
            std::memcpy(output.data(), extents.data(), extents.size());
            returned = extentsLimit == MAXDWORD ? static_cast<DWORD>(extents.size()) : extentsLimit; return true;
        }
        if (code == IOCTL_STORAGE_GET_DEVICE_NUMBER && numberOk) {
            std::memcpy(output.data(), &number, sizeof(number)); returned = shortNumber; return true;
        }
        if (code == IOCTL_DISK_GET_PARTITION_INFO_EX && partitionOk) {
            std::memcpy(output.data(), &partition, sizeof(partition)); returned = shortPartition; return true;
        }
        error = ERROR_NOT_SUPPORTED; return false;
    }
    bool Layout(unsigned disk, std::span<std::byte> output, DWORD& returned, DWORD& error) override {
        ++layoutReads;
        Check(disk == number.DeviceNumber, "Cross-check uses reported physical disk, not HarddiskVolume suffix");
        returned = 0; error = ERROR_SUCCESS;
        if (!layoutOk) { error = ERROR_ACCESS_DENIED; return false; }
        const auto offset = offsetof(DRIVE_LAYOUT_INFORMATION_EX, PartitionEntry);
        std::vector<std::byte> bytes(offset + partitions.size() * sizeof(PARTITION_INFORMATION_EX));
        Put(bytes, 0, partition.PartitionStyle);
        Put(bytes, offsetof(DRIVE_LAYOUT_INFORMATION_EX, PartitionCount), static_cast<DWORD>(partitions.size()));
        for (std::size_t i = 0; i < partitions.size(); ++i) Put(bytes, offset + i * sizeof(PARTITION_INFORMATION_EX), partitions[i]);
        std::memcpy(output.data(), bytes.data(), bytes.size());
        returned = layoutLimit == MAXDWORD ? static_cast<DWORD>(bytes.size()) : layoutLimit; return true;
    }
    std::wstring DosTarget(const std::wstring& alias) override { return aliases[alias]; }
    std::vector<std::wstring> MountPaths(const std::wstring&) override { return mountPaths; }
    UINT DriveType(const std::wstring&) override { return driveType; }
};

ssdw::VolumeMapping Resolve(Fake& api, bool pe = true) {
    return ssdw::ResolveEraseVolume(reinterpret_cast<HANDLE>(0x1234), volumeName, pe, api);
}
void Blocked(Fake& api, const char* message) {
    const auto result = Resolve(api);
    Check(result.kind == ssdw::VolumeKind::Blocked && result.disks.empty() &&
          result.detail.find(volumeName) != std::wstring::npos && result.detail.find(L"No erase command submitted") != std::wstring::npos,
          message);
}

void TestPhysicalMappings() {
    Fake api;
    auto result = Resolve(api);
    Check(result.kind == ssdw::VolumeKind::Physical && result.disks == std::vector<unsigned>{7} && api.layoutReads == 1 && !result.trace.empty(),
          "Linux GPT partition without drive letter maps through verified basic-partition fallback");
    api.partition.Gpt.PartitionType = efiType; api.partitions = {api.partition};
    Check(Resolve(api).kind == ssdw::VolumeKind::Physical, "Offline EFI partition is mapped, not rejected because of its type");
    auto hiddenLinux = api.partition;
    hiddenLinux.PartitionNumber = 0; hiddenLinux.Gpt.PartitionType = linuxType;
    hiddenLinux.StartingOffset.QuadPart += 1000000000;
    api.partitions.push_back(hiddenLinux);
    Check(Resolve(api).kind == ssdw::VolumeKind::Physical, "Unnumbered offline Linux partition elsewhere in layout is not a system-volume veto");
    api = Fake{};
    api.partition.PartitionStyle = PARTITION_STYLE_MBR; api.partition.Mbr.PartitionType = 0x83;
    api.partitions = {api.partition};
    Check(Resolve(api).kind == ssdw::VolumeKind::Physical, "Linux basic MBR partition fallback");
    api = Fake{}; api.useExtents = true; api.SetExtents({3, 7});
    result = Resolve(api);
    Check(result.kind == ssdw::VolumeKind::Physical && result.disks == std::vector<unsigned>({3, 7}) && !api.layoutReads,
          "Multi-disk extents are retained so the caller blocks a spanning target volume");
    api.SetExtents({}); Blocked(api, "Zero extents never invoke permissive fallback");
    api.SetExtents({7}); api.extentsLimit = 4; Blocked(api, "Truncated extent header is blocked");
    api.extentsLimit = static_cast<DWORD>(api.extents.size() - 1); Blocked(api, "Truncated extent array is blocked");
    api.extentsLimit = 65537; Blocked(api, "Returned bytes beyond extent buffer are blocked");
}

void TestFallbackRefusals() {
    Fake api; api.numberOk = false; Blocked(api, "Unresolved volume is never silently ignored");
    api = Fake{}; api.number.PartitionNumber = MAXDWORD; Blocked(api, "Unpartitioned/ambiguous device number is insufficient");
    api = Fake{}; api.shortNumber -= 1; Blocked(api, "Truncated device-number response blocks fallback");
    api = Fake{}; api.shortPartition -= 1; Blocked(api, "Truncated partition information blocks fallback");
    api = Fake{}; api.partitionOk = false; Blocked(api, "Spanned/dynamic volumes without basic partition info remain blocked");
    api = Fake{}; api.partition.PartitionNumber = 2; Blocked(api, "Partition and storage-device numbers must agree");
    api = Fake{}; api.partitions.front().StartingOffset.QuadPart += 512; Blocked(api, "Physical-layout offset mismatch blocks fallback");
    api = Fake{}; api.partitions.front().PartitionLength.QuadPart -= 512; Blocked(api, "Physical-layout length mismatch blocks fallback");
    api = Fake{}; api.partitions.front().Gpt.PartitionId.Data1 ^= 1; Blocked(api, "Partition GUID mismatch blocks fallback");
    api = Fake{}; api.partitions.push_back(api.partition); Blocked(api, "Duplicate physical partition number is ambiguous");
    api = Fake{}; api.partitions.clear(); Blocked(api, "Partition absent from physical layout blocks fallback");
    api = Fake{}; api.layoutOk = false; Blocked(api, "Unreadable physical layout blocks fallback");
    api = Fake{}; api.layoutLimit = offsetof(DRIVE_LAYOUT_INFORMATION_EX, PartitionEntry) - 1; Blocked(api, "Truncated physical layout blocks fallback");
    api = Fake{}; api.extentsError = ERROR_ACCESS_DENIED; Blocked(api, "Access denial is not treated as unsupported extents");
    Check(api.layoutReads == 0, "No basic-partition fallback after access denial");
    api = Fake{}; api.partition.PartitionStyle = PARTITION_STYLE_MBR; api.partition.Mbr.PartitionType = 0x42;
    api.partitions = {api.partition}; Blocked(api, "MBR LDM cannot masquerade as a basic single-disk volume");
    api = Fake{}; api.partition.Gpt.PartitionType = {0xaf9b60a0,0x1431,0x4f62,{0xbc,0x68,0x33,0x11,0x71,0x4a,0x69,0xad}};
    api.partitions = {api.partition}; Blocked(api, "GPT LDM cannot use basic-partition fallback");
    const auto ldm = api.partition;
    api = Fake{}; auto otherLdm = ldm; otherLdm.PartitionNumber = 2;
    api.partitions.push_back(otherLdm); Blocked(api, "LDM evidence elsewhere on the disk blocks basic-layout fallback");
}

void TestPeAuxiliaryVolumes() {
    Fake api; api.numberOk = false;
    api.aliases[L"X:"] = L"\\Device\\Ramdisk{fixture}";
    api.mountPaths = {L"X:\\"};
    Check(Resolve(api).kind == ssdw::VolumeKind::PeRamDisk,
          "WinPE RAM disk is recognized by root alias when GUID DOS alias is unavailable");
    Check(Resolve(api, false).kind == ssdw::VolumeKind::Blocked, "RAM exception is WinPE-only");
    api.mountPaths = {L"X:\\mounted\\"}; Blocked(api, "Mounted folder on RAM drive is not assumed to be RAM-backed");
    api.mountPaths.clear(); api.aliases[L"Volume{fixture}"] = L"\\Device\\RamdiskVolume1";
    Check(Resolve(api).kind == ssdw::VolumeKind::PeRamDisk, "Direct standard RAM device alias");
    api.aliases[L"Volume{fixture}"] = L"\\Device\\RamdiskBackup";
    Blocked(api, "Similar-looking device name is not proof of RAM backing");
    api.aliases[L"Volume{fixture}"] = L"\\Device\\ImDisk0"; api.driveType = DRIVE_RAMDISK;
    Blocked(api, "Unknown/file-backed virtual drivers are not skipped by drive type alone");
    api = Fake{}; api.number.DeviceType = FILE_DEVICE_CD_ROM; api.driveType = DRIVE_CDROM;
    Check(Resolve(api).kind == ssdw::VolumeKind::Optical, "Optical volume needs matching device and drive types");
    api.driveType = DRIVE_FIXED; Blocked(api, "Contradictory optical evidence stays blocked");
    api = Fake{}; api.driveType = DRIVE_CDROM;
    const auto disk = Resolve(api);
    Check(disk.kind == ssdw::VolumeKind::Physical && disk.disks == std::vector<unsigned>{7},
          "CDROM drive-type hint cannot hide an independently verified physical partition");
    api.useExtents = true;
    Check(Resolve(api).kind == ssdw::VolumeKind::Physical, "Valid physical extents take precedence over drive-type guesses");
}
} // namespace

int main() {
    TestPhysicalMappings(); TestFallbackRefusals(); TestPeAuxiliaryVolumes();
    if (failures) return 1;
    std::cout << "All volume mapping tests passed (synthetic WinPE/Linux/EFI/optical responses only).\n";
    return 0;
}
