#include "common/DeviceEnumerator.h"

#include "ata/AtaDevice.h"
#include "common/Text.h"
#include "common/WinStorageUtils.h"
#include "endurance/EnduranceDatabase.h"
#include "endurance/EnduranceMatcher.h"
#include "logging/Logger.h"
#include "nvme/NvmeDevice.h"

#include <windows.h>

namespace ssdw {

std::vector<DeviceSnapshot> DeviceEnumerator::Enumerate(const EnduranceDatabase& database,
                                                        Logger& logger) {
    std::vector<DeviceSnapshot> disks;
    for (unsigned int diskNumber = 0; diskNumber < 64; ++diskNumber) {
        DWORD openError = ERROR_SUCCESS;
        UniqueHandle handle = OpenPhysicalDrive(diskNumber, GENERIC_READ | GENERIC_WRITE, openError);
        bool fullAccess = handle.IsValid();
        if (!fullAccess) {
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
            snapshot.diagnostics.push_back(
                L"The device opened for metadata only; protocol commands require read/write access.");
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
        snapshot.removable = descriptor.removable;
        snapshot.identity.vendor = descriptor.vendor;
        snapshot.identity.model = descriptor.model;
        snapshot.identity.firmware = descriptor.firmware;
        snapshot.identity.serial = descriptor.serial;
        if (!QueryDiskLength(handle.Get(), snapshot.identity.capacityBytes, error)) {
            snapshot.diagnostics.push_back(L"Capacity query failed: " + error);
        }

        bool seekPenalty = true;
        const bool seekPenaltyKnown = QuerySeekPenalty(handle.Get(), seekPenalty, error);
        if (!seekPenaltyKnown) snapshot.diagnostics.push_back(L"SSD seek-penalty query unavailable: " + error);

        if (snapshot.removable) {
            snapshot.diagnostics.push_back(L"Removable storage is outside the project scope.");
        } else if (descriptor.busType == BusTypeSata) {
            snapshot.identity.interfaceType = InterfaceType::Ata;
            if (fullAccess) AtaDevice::Inspect(handle.Get(), snapshot);
            snapshot.solidStateConfirmed = snapshot.solidStateConfirmed || (seekPenaltyKnown && !seekPenalty);
            if (!snapshot.solidStateConfirmed) {
                snapshot.diagnostics.push_back(
                    L"SATA media was not positively identified as solid-state; destructive scope denied.");
            }
        } else if (descriptor.busType == BusTypeNvme) {
            snapshot.identity.interfaceType = InterfaceType::Nvme;
            if (fullAccess) NvmeDevice::Inspect(handle.Get(), snapshot);
            // NVMe protocol Identify is required before support is granted.
            snapshot.solidStateConfirmed = snapshot.solidStateConfirmed && fullAccess;
        } else {
            snapshot.identity.interfaceType = InterfaceType::Unsupported;
            snapshot.diagnostics.push_back(L"Storage bus is outside the SATA SSD / NVMe SSD scope.");
        }

        snapshot.supported = !snapshot.removable && fullAccess && snapshot.solidStateConfirmed &&
                             snapshot.protocolIdentityConfirmed &&
                             snapshot.identity.interfaceType != InterfaceType::Unsupported &&
                             !snapshot.identity.model.empty();
        if (snapshot.supported) snapshot.endurance = MatchEndurance(snapshot.identity, database);
        logger.WriteSnapshot(snapshot);
        disks.push_back(std::move(snapshot));
    }
    return disks;
}

}  // namespace ssdw
