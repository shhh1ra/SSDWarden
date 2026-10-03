#include "ata/AtaDevice.h"

#include "ata/AtaIdentify.h"
#include "ata/AtaSmart.h"
#include "common/Text.h"

#include <winioctl.h>
#include <ntddscsi.h>

#include <array>
#include <algorithm>
#include <cstddef>
#include <cwchar>
#include <cstring>
#include <optional>

namespace ssdw {
namespace {

constexpr UCHAR kAtaIdentifyDevice = 0xec;
constexpr UCHAR kAtaSmart = 0xb0;
constexpr UCHAR kSmartReadData = 0xd0;
constexpr UCHAR kSmartReadThresholds = 0xd1;
constexpr UCHAR kSmartReturnStatus = 0xda;

struct alignas(void*) AtaDataPacket {
    ATA_PASS_THROUGH_EX passThrough{};
    std::array<std::byte, 512> data{};
};

bool AtaDataIn(HANDLE handle,
               const std::array<UCHAR, 8>& taskFile,
               std::array<std::byte, 512>& output,
               std::wstring& error) {
    AtaDataPacket packet{};
    packet.passThrough.Length = sizeof(ATA_PASS_THROUGH_EX);
    packet.passThrough.AtaFlags = ATA_FLAGS_DATA_IN | ATA_FLAGS_DRDY_REQUIRED;
    packet.passThrough.DataTransferLength = static_cast<ULONG>(packet.data.size());
    packet.passThrough.TimeOutValue = 10;
    packet.passThrough.DataBufferOffset = offsetof(AtaDataPacket, data);
    std::copy(taskFile.begin(), taskFile.end(), packet.passThrough.CurrentTaskFile);

    DWORD returned = 0;
    if (!DeviceIoControl(handle, IOCTL_ATA_PASS_THROUGH, &packet, sizeof(ATA_PASS_THROUGH_EX),
                         &packet, sizeof(packet), &returned, nullptr)) {
        error = FormatWindowsError(GetLastError());
        return false;
    }
    const UCHAR status = packet.passThrough.CurrentTaskFile[6];
    if ((status & 0x21u) != 0) {
        error = L"ATA command failed: status=0x";
        wchar_t buffer[16]{};
        swprintf_s(buffer, L"%02X", status);
        error += buffer;
        return false;
    }
    output = packet.data;
    return true;
}

bool ReadIdentify(HANDLE handle, std::array<std::uint16_t, 256>& words, std::wstring& error) {
    std::array<UCHAR, 8> taskFile{};
    taskFile[6] = kAtaIdentifyDevice;
    std::array<std::byte, 512> bytes{};
    if (!AtaDataIn(handle, taskFile, bytes, error)) return false;
    std::memcpy(words.data(), bytes.data(), bytes.size());
    return true;
}

bool ReadSmartPage(HANDLE handle,
                   const UCHAR feature,
                   std::array<std::byte, 512>& output,
                   std::wstring& error) {
    std::array<UCHAR, 8> taskFile{};
    taskFile[0] = feature;
    taskFile[1] = 1;
    taskFile[2] = 1;
    taskFile[3] = 0x4f;
    taskFile[4] = 0xc2;
    taskFile[6] = kAtaSmart;
    return AtaDataIn(handle, taskFile, output, error);
}

std::optional<bool> ReadSmartOverallStatus(HANDLE handle, std::wstring& error) {
    ATA_PASS_THROUGH_EX packet{};
    packet.Length = sizeof(packet);
    packet.AtaFlags = ATA_FLAGS_DRDY_REQUIRED;
    packet.TimeOutValue = 10;
    packet.CurrentTaskFile[0] = kSmartReturnStatus;
    packet.CurrentTaskFile[3] = 0x4f;
    packet.CurrentTaskFile[4] = 0xc2;
    packet.CurrentTaskFile[6] = kAtaSmart;

    DWORD returned = 0;
    if (!DeviceIoControl(handle, IOCTL_ATA_PASS_THROUGH, &packet, sizeof(packet),
                         &packet, sizeof(packet), &returned, nullptr)) {
        error = FormatWindowsError(GetLastError());
        return std::nullopt;
    }
    if ((packet.CurrentTaskFile[6] & 0x21u) != 0) {
        error = L"SMART RETURN STATUS was rejected by the device/controller.";
        return std::nullopt;
    }
    const UCHAR cylinderLow = packet.CurrentTaskFile[3];
    const UCHAR cylinderHigh = packet.CurrentTaskFile[4];
    if (cylinderLow == 0x4f && cylinderHigh == 0xc2) return false;
    if (cylinderLow == 0xf4 && cylinderHigh == 0x2c) return true;
    error = L"SMART RETURN STATUS returned an unrecognized signature.";
    return std::nullopt;
}

}  // namespace

void AtaDevice::Inspect(HANDLE handle, DeviceSnapshot& snapshot) {
    std::array<std::uint16_t, 256> identifyWords{};
    std::wstring error;
    if (!ReadIdentify(handle, identifyWords, error)) {
        snapshot.diagnostics.push_back(L"ATA IDENTIFY failed: " + error);
        return;
    }

    const AtaIdentifyResult identify = ParseAtaIdentify(identifyWords, snapshot.identity.capacityBytes);
    if (!identify.valid) {
        snapshot.diagnostics.push_back(identify.error);
        return;
    }

    const std::wstring descriptorVendor = snapshot.identity.vendor;
    snapshot.identity = identify.identity;
    snapshot.identity.vendor = descriptorVendor;
    snapshot.eraseCapabilities = identify.eraseCapabilities;
    snapshot.controllerState.ataSecurity = identify.securityState;
    snapshot.solidStateConfirmed = identify.solidState;
    snapshot.protocolIdentityConfirmed = true;

    if (!identify.smartSupported) {
        snapshot.diagnostics.push_back(L"ATA IDENTIFY reports SMART as unsupported.");
        return;
    }

    std::array<std::byte, 512> smartData{};
    if (!ReadSmartPage(handle, kSmartReadData, smartData, error)) {
        snapshot.diagnostics.push_back(L"SMART READ DATA failed: " + error);
        return;
    }

    std::optional<std::array<std::byte, 512>> thresholds;
    std::array<std::byte, 512> thresholdData{};
    if (ReadSmartPage(handle, kSmartReadThresholds, thresholdData, error)) {
        thresholds = thresholdData;
    } else {
        snapshot.diagnostics.push_back(L"SMART threshold table unavailable: " + error);
    }

    std::wstring statusError;
    const auto thresholdExceeded = ReadSmartOverallStatus(handle, statusError);
    if (!thresholdExceeded.has_value()) {
        snapshot.diagnostics.push_back(statusError);
    }

    const AtaSmartParseResult smart = ParseAtaSmart(smartData, thresholds, thresholdExceeded);
    if (!smart.valid) {
        snapshot.diagnostics.push_back(smart.error);
        return;
    }
    snapshot.health = smart.health;
}

}  // namespace ssdw
