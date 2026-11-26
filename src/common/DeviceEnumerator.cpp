#include "common/DeviceEnumerator.h"

#include "ata/AtaDevice.h"
#include "common/Text.h"
#include "common/WinStorageUtils.h"
#include "endurance/EnduranceDatabase.h"
#include "endurance/EnduranceMatcher.h"
#include "logging/Logger.h"
#include "nvme/NvmeDevice.h"

#include <cwchar>
#include <windows.h>

namespace ssdw {

std::vector<DeviceSnapshot> DeviceEnumerator::Enumerate(const EnduranceDatabase& database,
                                                        Logger& logger) {
    std::vector<DeviceSnapshot> disks;
    for (unsigned int diskNumber = 0; diskNumber < 64; ++diskNumber) {
        DWORD openError = ERROR_SUCCESS;
        UniqueHandle handle = OpenPhysicalDrive(diskNumber, GENERIC_READ | GENERIC_WRITE, openError);
        const bool fullAccess = handle.IsValid();
        bool readAccess = fullAccess;
        if (!handle.IsValid()) {
            handle = OpenPhysicalDrive(diskNumber, GENERIC_READ, openError);
            readAccess = handle.IsValid();
        }
        if (!handle.IsValid()) {
            handle = OpenPhysicalDrive(diskNumber, 0, openError);
        }
        if (!handle.IsValid()) {
            if (openError != ERROR_FILE_NOT_FOUND && openError != ERROR_PATH_NOT_FOUND &&
                openError != ERROR_INVALID_NAME) {
                logger.Write(L"PhysicalDrive" + std::to_wstring(diskNumber) +
                             L" could not be opened: " + FormatWindowsError(openError));
            }
            continue;
        }

        DeviceSnapshot snapshot;
        snapshot.diskNumber = diskNumber;
        snapshot.devicePath = L"\\\\.\\PhysicalDrive" + std::to_wstring(diskNumber);
        if (!fullAccess) {
            snapshot.diagnostics.push_back(readAccess
                ? L"Opened read-only (GENERIC_WRITE unavailable); protocol pass-through and hardware erase are disabled."
                : L"Opened for metadata only; read/write access is unavailable.");
        }

        std::wstring error;
        if (!VerifyPhysicalDeviceNumber(handle.Get(), diskNumber, error)) {
            snapshot.diagnostics.push_back(error);
            logger.WriteSnapshot(snapshot);
            disks.push_back(std::move(snapshot));
            continue;
        }

        StorageDescriptorInfo descriptor;
        if (!QueryStorageDescriptor(handle.Get(), descriptor, error)) {
            snapshot.diagnostics.push_back(L"Storage descriptor failed: " + error);
            logger.WriteSnapshot(snapshot);
            disks.push_back(std::move(snapshot));
            continue;
        }
        snapshot.descriptorValid = true;
        snapshot.busType = static_cast<unsigned int>(descriptor.busType);
        snapshot.removable = descriptor.removable;
        snapshot.identity.vendor = descriptor.vendor;
        snapshot.identity.model = descriptor.model;
        snapshot.identity.firmware = descriptor.firmware;
        snapshot.identity.serial = descriptor.serial;
        if (!QueryDiskLength(handle.Get(), snapshot.identity.capacityBytes, error)) {
            snapshot.diagnostics.push_back(L"Capacity query failed: " + error);
        }
        snapshot.descriptorIdentity = snapshot.identity;

        bool seekPenalty = true;
        const bool seekPenaltyKnown = QuerySeekPenalty(handle.Get(), seekPenalty, error);
        if (!seekPenaltyKnown) snapshot.diagnostics.push_back(L"SSD seek-penalty query unavailable: " + error);

        if (snapshot.removable) {
            snapshot.diagnostics.push_back(L"Removable storage is read-only in SSDWarden; hardware erase is disabled.");
        } else if (descriptor.busType == BusTypeSata) {
            snapshot.identity.interfaceType = InterfaceType::Ata;
            if (fullAccess) AtaDevice::Inspect(handle.Get(), snapshot);
            snapshot.solidStateConfirmed = snapshot.solidStateConfirmed || (seekPenaltyKnown && !seekPenalty);
            if (!snapshot.solidStateConfirmed) {
                snapshot.diagnostics.push_back(
                    L"SATA media was not positively identified as solid-state; read-only mode enabled, hardware erase disabled.");
            }
        } else if (descriptor.busType == BusTypeNvme) {
            snapshot.identity.interfaceType = InterfaceType::Nvme;
            if (fullAccess) NvmeDevice::Inspect(handle.Get(), snapshot);
            // NVMe protocol Identify is required before erase support is granted.
            snapshot.solidStateConfirmed = snapshot.solidStateConfirmed && fullAccess;
        } else {
            snapshot.identity.interfaceType = InterfaceType::Unsupported;
            snapshot.diagnostics.push_back(L"Bus type (" + DescribeBusType(snapshot.busType) +
                L") is outside the SATA/NVMe SSD erase scope; read-only access and Linear Read remain available.");
        }

        if (!snapshot.protocolIdentityConfirmed) {
            if (descriptor.model.empty() && !descriptor.vendor.empty()) {
                snapshot.identity.model = descriptor.vendor;
            } else if (!descriptor.vendor.empty() && !descriptor.model.empty() &&
                       _wcsnicmp(descriptor.model.c_str(), descriptor.vendor.c_str(), descriptor.vendor.size()) != 0) {
                snapshot.identity.model = descriptor.vendor + L" " + descriptor.model;
            }
        }

        snapshot.supported = !snapshot.removable && fullAccess && snapshot.solidStateConfirmed &&
                             snapshot.protocolIdentityConfirmed &&
                             snapshot.identity.interfaceType != InterfaceType::Unsupported &&
                             !snapshot.identity.model.empty();
        snapshot.readable = readAccess && snapshot.descriptorValid && snapshot.identity.capacityBytes > 0;
        if (!snapshot.supported) {
            // Never expose or recommend hardware erase methods on unsupported/read-only disks.
            snapshot.eraseCapabilities = {};
        }
        snapshot.descriptorIdentity.interfaceType = snapshot.identity.interfaceType;
        if (snapshot.supported) snapshot.endurance = MatchEndurance(snapshot.identity, database);
        logger.WriteSnapshot(snapshot);
        disks.push_back(std::move(snapshot));
    }
    return disks;
}

}  // namespace ssdw
