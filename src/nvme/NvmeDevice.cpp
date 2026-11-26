#include "nvme/NvmeDevice.h"

#include "common/Text.h"
#include "nvme/NvmeHealth.h"
#include "nvme/NvmeIdentify.h"
#include "nvme/NvmeSanitizeStatus.h"

#include <winioctl.h>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <span>
#include <vector>

namespace ssdw {
namespace {

constexpr ULONG kNvmeIdentifyNamespace = 0;
constexpr ULONG kNvmeIdentifyController = 1;
constexpr ULONG kNvmeHealthLogPage = 2;
constexpr ULONG kNvmeSanitizeStatusLogPage = 0x81;
constexpr ULONG kNvmeIdentifySize = 4096;
constexpr ULONG kNvmeHealthSize = 512;

bool QueryProtocolData(HANDLE handle,
                       const STORAGE_PROPERTY_ID propertyId,
                       const ULONG dataType,
                       const ULONG requestValue,
                       const ULONG requestSubValue,
                       const ULONG dataLength,
                       std::vector<std::byte>& output,
                       std::wstring& error) {
    const ULONG queryOffset = FIELD_OFFSET(STORAGE_PROPERTY_QUERY, AdditionalParameters);
    const ULONG totalLength = queryOffset + sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA) + dataLength;
    std::vector<std::byte> buffer(totalLength);
    auto* query = reinterpret_cast<STORAGE_PROPERTY_QUERY*>(buffer.data());
    auto* protocol = reinterpret_cast<STORAGE_PROTOCOL_SPECIFIC_DATA*>(query->AdditionalParameters);
    query->PropertyId = propertyId;
    query->QueryType = PropertyStandardQuery;
    protocol->ProtocolType = ProtocolTypeNvme;
    protocol->DataType = dataType;
    protocol->ProtocolDataRequestValue = requestValue;
    protocol->ProtocolDataRequestSubValue = requestSubValue;
    protocol->ProtocolDataOffset = sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA);
    protocol->ProtocolDataLength = dataLength;

    DWORD returned = 0;
    if (!DeviceIoControl(handle, IOCTL_STORAGE_QUERY_PROPERTY, buffer.data(), totalLength,
                         buffer.data(), totalLength, &returned, nullptr)) {
        error = FormatWindowsError(GetLastError());
        return false;
    }
    if (returned < sizeof(STORAGE_PROTOCOL_DATA_DESCRIPTOR)) {
        error = L"Protocol query returned a truncated descriptor.";
        return false;
    }

    const auto* descriptor = reinterpret_cast<const STORAGE_PROTOCOL_DATA_DESCRIPTOR*>(buffer.data());
    if (descriptor->Version != sizeof(STORAGE_PROTOCOL_DATA_DESCRIPTOR) ||
        descriptor->Size != sizeof(STORAGE_PROTOCOL_DATA_DESCRIPTOR)) {
        error = L"Protocol query returned an invalid descriptor header.";
        return false;
    }
    protocol = const_cast<STORAGE_PROTOCOL_SPECIFIC_DATA*>(&descriptor->ProtocolSpecificData);
    if (protocol->ProtocolDataOffset < sizeof(STORAGE_PROTOCOL_SPECIFIC_DATA) ||
        protocol->ProtocolDataLength < dataLength) {
        error = L"Protocol query returned an invalid data offset or length.";
        return false;
    }

    const auto* protocolBase = reinterpret_cast<const std::byte*>(protocol);
    const auto* bufferBegin = buffer.data();
    const auto* bufferEnd = buffer.data() + std::min<std::size_t>(returned, buffer.size());
    if (protocolBase < bufferBegin || protocolBase > bufferEnd) {
        error = L"Protocol descriptor lies outside the returned buffer.";
        return false;
    }
    const auto availableAfterProtocol = static_cast<std::size_t>(bufferEnd - protocolBase);
    if (protocol->ProtocolDataOffset > availableAfterProtocol ||
        dataLength > availableAfterProtocol - protocol->ProtocolDataOffset) {
        error = L"Protocol query data lies outside the returned buffer.";
        return false;
    }
    const auto* dataBegin = protocolBase + protocol->ProtocolDataOffset;
    output.assign(dataBegin, dataBegin + dataLength);
    return true;
}

}  // namespace

bool NvmeDevice::ReadSanitizeStatus(HANDLE handle, NvmeSanitizeStatus& status, std::wstring& error) {
    std::vector<std::byte> bytes;
    if (!QueryProtocolData(handle, StorageAdapterProtocolSpecificProperty, NVMeDataTypeLogPage,
                           kNvmeSanitizeStatusLogPage, 0, kNvmeHealthSize, bytes, error)) return false;
    const auto parsed = ParseNvmeSanitizeStatusLog(bytes);
    if (!parsed.valid) { error = parsed.error; return false; }
    status = parsed.status;
    return true;
}

bool NvmeDevice::ReadNamespace(HANDLE handle, std::vector<std::byte>& data, std::wstring& error) {
    // Used destructively only after NN=1 and NSID=1 active-list validation.
    std::vector<std::byte> active;
    if (!QueryProtocolData(handle, StorageAdapterProtocolSpecificProperty, NVMeDataTypeIdentify,
                           2, 0, kNvmeIdentifySize, active, error)) return false;
    if (ReadLe32(active.data()) != 1) { error = L"Active NVMe namespace is not NSID 1."; return false; }
    for (std::size_t i = 4; i < active.size(); ++i) {
        if (active[i] != std::byte{0}) { error = L"Multiple NVMe namespaces are active."; return false; }
    }
    return QueryProtocolData(handle, StorageDeviceProtocolSpecificProperty, NVMeDataTypeIdentify,
                             kNvmeIdentifyNamespace, 1, kNvmeIdentifySize, data, error);
}

void NvmeDevice::Inspect(HANDLE handle, DeviceSnapshot& snapshot) {
    std::vector<std::byte> controller;
    std::wstring error;
    if (!QueryProtocolData(handle, StorageAdapterProtocolSpecificProperty, NVMeDataTypeIdentify,
                           kNvmeIdentifyController, 0, kNvmeIdentifySize, controller, error)) {
        snapshot.diagnostics.push_back(L"NVMe Identify Controller failed: " + error);
        return;
    }

    const NvmeIdentifyResult identify =
        ParseNvmeIdentifyController(controller, snapshot.identity.capacityBytes);
    if (!identify.valid) {
        snapshot.diagnostics.push_back(identify.error);
        return;
    }

    const std::wstring descriptorVendor = snapshot.identity.vendor;
    snapshot.identity = identify.identity;
    snapshot.identity.vendor = descriptorVendor;
    snapshot.eraseCapabilities = identify.eraseCapabilities;
    snapshot.controllerState.nvmeFormatScope = identify.formatScope;
    snapshot.solidStateConfirmed = true;
    snapshot.protocolIdentityConfirmed = true;

    // Windows requires an explicit NSID for this query. NSID 1 is attempted as
    // a best-effort inventory supplement; disk length remains the authoritative
    // capacity when the namespace ID is not exposed for this PhysicalDrive path.
    std::vector<std::byte> namespaceData;
    if (QueryProtocolData(handle, StorageDeviceProtocolSpecificProperty, NVMeDataTypeIdentify,
                          kNvmeIdentifyNamespace, 1, kNvmeIdentifySize, namespaceData, error)) {
        if (const auto namespaceCapacity = ParseNvmeNamespaceCapacity(namespaceData);
            namespaceCapacity.has_value() && snapshot.identity.capacityBytes == 0) {
            snapshot.identity.capacityBytes = *namespaceCapacity;
        }
    } else {
        snapshot.diagnostics.push_back(L"NVMe Identify Namespace (NSID 1) unavailable: " + error);
    }

    std::vector<std::byte> healthData;
    if (!QueryProtocolData(handle, StorageDeviceProtocolSpecificProperty, NVMeDataTypeLogPage,
                           kNvmeHealthLogPage, 0, kNvmeHealthSize, healthData, error)) {
        snapshot.diagnostics.push_back(L"NVMe SMART/Health log failed: " + error);
        return;
    }

    const NvmeHealthParseResult health = ParseNvmeHealthLog(healthData);
    if (!health.valid) {
        snapshot.diagnostics.push_back(health.error);
        return;
    }
    snapshot.health = health.health;

    const bool sanitizeSupported =
        snapshot.eraseCapabilities.nvmeSanitizeBlockErase == SupportState::Supported ||
        snapshot.eraseCapabilities.nvmeSanitizeCryptoErase == SupportState::Supported ||
        snapshot.eraseCapabilities.nvmeSanitizeOverwrite == SupportState::Supported;
    if (sanitizeSupported) {
        std::vector<std::byte> sanitizeStatusData;
        if (QueryProtocolData(handle, StorageAdapterProtocolSpecificProperty, NVMeDataTypeLogPage,
                              kNvmeSanitizeStatusLogPage, 0, kNvmeHealthSize,
                              sanitizeStatusData, error)) {
            const auto sanitizeStatus = ParseNvmeSanitizeStatusLog(sanitizeStatusData);
            if (sanitizeStatus.valid) {
                snapshot.controllerState.nvmeSanitize = sanitizeStatus.status;
            } else {
                snapshot.diagnostics.push_back(sanitizeStatus.error);
            }
        } else {
            snapshot.diagnostics.push_back(L"NVMe Sanitize Status log unavailable: " + error);
        }
    }
}

}  // namespace ssdw
