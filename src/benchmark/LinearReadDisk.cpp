#include "benchmark/LinearReadDisk.h"

#include "common/Text.h"
#include "common/WinStorageUtils.h"
#include "logging/Logger.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <exception>
#include <vector>

namespace ssdw {
namespace {
constexpr ULONGLONG kReadTimeoutMs = 30000;

ReadBlockResult CompleteIo(HANDLE file, OVERLAPPED& operation, BOOL immediate,
                           DWORD submitError, const std::atomic<bool>& stop) {
    ReadBlockResult result;
    if (!immediate && submitError != ERROR_IO_PENDING) {
        result.stopped = submitError == ERROR_OPERATION_ABORTED && stop.load();
        result.error = FormatWindowsError(submitError);
        return result;
    }
    bool timedOut = false;
    bool waitFailed = false;
    const ULONGLONG started = GetTickCount64();
    if (!immediate) {
        while (true) {
            const DWORD wait = WaitForSingleObject(operation.hEvent, 100);
            if (wait == WAIT_OBJECT_0) break;
            // Query completion rather than assuming an unsignaled event means
            // an outstanding request. This also detects failed wait handles.
            DWORD transferred = 0;
            if (GetOverlappedResult(file, &operation, &transferred, FALSE)) break;
            const DWORD ioError = GetLastError();
            if (ioError != ERROR_IO_INCOMPLETE) break;
            if (wait == WAIT_FAILED) waitFailed = true;
            timedOut = GetTickCount64() - started >= kReadTimeoutMs;
            if (stop.load() || timedOut || waitFailed) {
                CancelIoEx(file, &operation);
                break;
            }
        }
    }
    DWORD transferred = 0;
    // CancelIoEx is not completion. Keep OVERLAPPED/event/buffer/handle alive
    // until the driver returns a terminal result, even after Stop/timeout.
    const BOOL completed = GetOverlappedResult(file, &operation, &transferred, TRUE);
    const DWORD error = completed ? ERROR_SUCCESS : GetLastError();
    result.stopped = stop.load();
    if (timedOut) result.error = L"Read timed out after 30 seconds; pending I/O was cancelled and drained.";
    else if (waitFailed) result.error = L"Failed while waiting for disk read completion.";
    else if (!completed) result.error = FormatWindowsError(error);
    result.ok = completed && !result.stopped && !timedOut && !waitFailed;
    result.bytes = transferred;
    return result;
}

bool ReadControl(HANDLE disk, DWORD code, void* input, DWORD inputSize, void* output,
                  DWORD outputSize, DWORD& returned, const std::atomic<bool>& stop, std::wstring& error) {
    if (stop.load()) { error = L"Stopped by user."; return false; }
    UniqueHandle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event.IsValid()) { error = FormatWindowsError(GetLastError()); return false; }
    OVERLAPPED operation{};
    operation.hEvent = event.Get();
    const BOOL ok = DeviceIoControl(disk, code, input, inputSize, output, outputSize, nullptr, &operation);
    const DWORD submitError = ok ? ERROR_SUCCESS : GetLastError();
    const auto completion = CompleteIo(disk, operation, ok, submitError, stop);
    returned = completion.bytes;
    error = completion.error;
    return completion.ok;
}

bool ReadGeometryAndIdentity(HANDLE disk, const DeviceSnapshot& selected, ReadTestPlan& plan,
                             const std::atomic<bool>& stop, std::wstring& error) {
    DWORD returned = 0;
    STORAGE_DEVICE_NUMBER number{};
    if (!ReadControl(disk, IOCTL_STORAGE_GET_DEVICE_NUMBER, nullptr, 0, &number, sizeof(number), returned, stop, error)) return false;
    if (returned < sizeof(number) || number.DeviceType != FILE_DEVICE_DISK || number.DeviceNumber != selected.diskNumber) {
        error = L"Physical disk number changed or could not be verified."; return false;
    }
    GET_LENGTH_INFORMATION length{};
    if (!ReadControl(disk, IOCTL_DISK_GET_LENGTH_INFO, nullptr, 0, &length, sizeof(length), returned, stop, error)) return false;
    if (returned < sizeof(length) || length.Length.QuadPart <= 0 ||
        static_cast<std::uint64_t>(length.Length.QuadPart) != selected.identity.capacityBytes) {
        error = L"Disk capacity changed. Refresh and select the disk again."; return false;
    }
    plan.totalBytes = static_cast<std::uint64_t>(length.Length.QuadPart);
    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceProperty;
    query.QueryType = PropertyStandardQuery;
    STORAGE_DESCRIPTOR_HEADER header{};
    if (!ReadControl(disk, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), &header, sizeof(header), returned, stop, error)) return false;
    if (returned < sizeof(header) || header.Size < sizeof(STORAGE_DEVICE_DESCRIPTOR) || header.Size > 1024 * 1024) {
        error = L"Invalid storage descriptor size."; return false;
    }
    std::vector<std::byte> bytes(header.Size);
    if (!ReadControl(disk, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), bytes.data(),
                     static_cast<DWORD>(bytes.size()), returned, stop, error)) return false;
    if (returned < sizeof(STORAGE_DEVICE_DESCRIPTOR) || returned > bytes.size()) {
        error = L"Truncated storage descriptor."; return false;
    }
    StorageDescriptorInfo descriptor;
    if (!ParseStorageDescriptor(std::span<const std::byte>(bytes.data(), returned), descriptor, error)) return false;
    DeviceIdentity actualDescriptor;
    actualDescriptor.vendor = descriptor.vendor;
    actualDescriptor.model = descriptor.model;
    actualDescriptor.serial = descriptor.serial;
    actualDescriptor.firmware = descriptor.firmware;
    error = ValidateLinearReadIdentity(selected, number.DeviceNumber, plan.totalBytes,
                                       static_cast<unsigned int>(descriptor.busType),
                                       descriptor.removable, actualDescriptor);
    if (!error.empty()) return false;

    query.PropertyId = StorageAccessAlignmentProperty;
    STORAGE_ACCESS_ALIGNMENT_DESCRIPTOR alignment{};
    if (ReadControl(disk, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), &alignment, sizeof(alignment), returned, stop, error) &&
        returned >= sizeof(alignment) && alignment.Size >= sizeof(alignment) &&
        alignment.BytesPerLogicalSector != 0) {
        plan.logicalSector = alignment.BytesPerLogicalSector;
        plan.bufferAlignment = std::max(alignment.BytesPerPhysicalSector, alignment.BytesPerLogicalSector);
    } else {
        if (stop.load()) return false;
        DISK_GEOMETRY geometry{};
        if (!ReadControl(disk, IOCTL_DISK_GET_DRIVE_GEOMETRY, nullptr, 0, &geometry, sizeof(geometry), returned, stop, error) ||
            returned < sizeof(geometry) || geometry.BytesPerSector == 0) {
            if (error.empty()) error = L"Sector alignment is unavailable.";
            return false;
        }
        plan.logicalSector = geometry.BytesPerSector;
        plan.bufferAlignment = std::max<std::uint32_t>(geometry.BytesPerSector, 4096u);
    }
    error = ValidateReadTestPlan(plan);
    if (!error.empty()) return false;
    // Validate controller DMA alignment as well as physical sector alignment.
    query.PropertyId = StorageAdapterProperty;
    STORAGE_ADAPTER_DESCRIPTOR adapter{};
    if (ReadControl(disk, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query), &adapter, sizeof(adapter), returned, stop, error)) {
        if (returned < offsetof(STORAGE_ADAPTER_DESCRIPTOR, AlignmentMask) + sizeof(adapter.AlignmentMask) ||
            adapter.AlignmentMask == MAXDWORD) { error = L"Invalid storage adapter alignment."; return false; }
        const DWORD dmaAlignment = adapter.AlignmentMask + 1;
        if ((dmaAlignment & (dmaAlignment - 1)) != 0) { error = L"Unsupported storage adapter alignment."; return false; }
        plan.bufferAlignment = std::max(plan.bufferAlignment, static_cast<std::uint32_t>(dmaAlignment));
    } else if (stop.load() || selected.supported) {
        return false;
    } else {
        plan.bufferAlignment = std::max<std::uint32_t>(plan.bufferAlignment, 4096u);
        error.clear();
    }
    error = ValidateReadTestPlan(plan);
    return error.empty();
}
}  // namespace

ReadBlockResult ReadOnlyBlock(HANDLE file, void* buffer, const std::uint64_t offset,
                              const std::uint32_t length, const std::atomic<bool>& stop) {
    if (stop.load()) return {false, true, 0, {}};
    UniqueHandle event(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!event.IsValid()) return {false, false, 0, FormatWindowsError(GetLastError())};
    OVERLAPPED operation{};
    operation.hEvent = event.Get();
    operation.Offset = static_cast<DWORD>(offset);
    operation.OffsetHigh = static_cast<DWORD>(offset >> 32);
    const BOOL ok = ReadFile(file, buffer, length, nullptr, &operation);
    const DWORD submitError = ok ? ERROR_SUCCESS : GetLastError();
    return CompleteIo(file, operation, ok, submitError, stop);
}

ReadTestResult ReadPhysicalDiskLinear(const DeviceSnapshot& selected, const std::uint32_t blockBytes,
                                     const std::atomic<bool>& stop, Logger& logger,
                                     const ReadTestObserver& observer) {
    ReadTestResult result;
    result.progress.totalBytes = selected.identity.capacityBytes;
    try {
        if (stop.load()) { result.state = ReadTestState::Stopped; result.message = L"Stopped before opening the disk."; return result; }
        if (!CanLinearReadDisk(selected)) {
            result.message = L"Linear Read requires a readable physical disk with verified identity and capacity."; return result;
        }
        const std::wstring path = L"\\\\.\\PhysicalDrive" + std::to_wstring(selected.diskNumber);
        // No drive letter, filesystem, mount, write access or erase API is used.
        UniqueHandle disk(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
            OPEN_EXISTING, FILE_FLAG_NO_BUFFERING | FILE_FLAG_OVERLAPPED | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
        if (!disk.IsValid()) {
            const DWORD openErr = GetLastError();
            result.message = L"Cannot open physical disk for reading: " + FormatWindowsError(openErr);
            logger.Write(L"Linear Read open failed: " + path + L"; Win32=" + std::to_wstring(openErr) + L" (" + FormatWindowsError(openErr) + L")");
            return result;
        }
        ReadTestPlan plan;
        plan.blockBytes = blockBytes;
        if (!ReadGeometryAndIdentity(disk.Get(), selected, plan, stop, result.message)) {
            if (stop.load()) {
                result.state = ReadTestState::Stopped;
                result.message = L"Stopped while checking disk identity/alignment. No read scan started.";
            }
            logger.Write(L"Linear Read geometry/identity check failed on " + path + L": " + result.message);
            return result;
        }
        void* allocation = VirtualAlloc(nullptr, static_cast<SIZE_T>(plan.blockBytes) + plan.bufferAlignment,
                                         MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!allocation) { result.message = L"Cannot allocate aligned read buffer."; return result; }
        struct Buffer {
            void* base; SIZE_T size;
            ~Buffer() { SecureZeroMemory(base, size); VirtualFree(base, 0, MEM_RELEASE); }
        } buffer{allocation, static_cast<SIZE_T>(plan.blockBytes) + plan.bufferAlignment};
        const auto aligned = (reinterpret_cast<std::uintptr_t>(allocation) + plan.bufferAlignment - 1) &
                             ~static_cast<std::uintptr_t>(plan.bufferAlignment - 1);
        struct SleepGuard {
            SleepGuard() { SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED); }
            ~SleepGuard() { SetThreadExecutionState(ES_CONTINUOUS); }
        } sleepGuard;
        logger.Write(L"Linear Read start: PhysicalDrive" + std::to_wstring(selected.diskNumber) +
            L"; transport=" + DescribeTransport(selected) + L"; supportedEraseScope=" + std::to_wstring(selected.supported) +
            L"; removable=" + std::to_wstring(selected.removable) + L"; model=" + selected.identity.model +
            L"; serial=" + selected.identity.serial + L"; capacity=" + std::to_wstring(plan.totalBytes) +
            L"; logicalSector=" + std::to_wstring(plan.logicalSector) + L"; bufferAlign=" + std::to_wstring(plan.bufferAlignment) +
            L"; block=" + std::to_wstring(plan.blockBytes) + L"; read-only, uncached, QD1.");
        const auto clock = [] { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); };
        result = RunLinearRead(plan, stop, [&](std::uint64_t offset, std::uint32_t length) {
            return ReadOnlyBlock(disk.Get(), reinterpret_cast<void*>(aligned), offset, length, stop);
        }, clock, observer);
        if (result.state == ReadTestState::Completed) {
            ReadTestPlan after;
            after.blockBytes = blockBytes;
            std::wstring error;
            if (!ReadGeometryAndIdentity(disk.Get(), selected, after, stop, error)) {
                result.state = stop.load() ? ReadTestState::Stopped : ReadTestState::Failed;
                result.message = L"Read pass ended, but final disk identity/alignment could not be verified. " + error;
            }
        }
        logger.Write(result.message + L" Bytes read=" + std::to_wstring(result.progress.completedBytes) +
            L"; average=" + FormatDecimal(result.progress.averageMbps, 2) + L" MB/s.");
        // User data remains solely in the transient buffer, wiped on return.
    } catch (const std::exception&) {
        result.state = ReadTestState::Failed;
        result.message = L"Linear Read stopped because of an application error.";
        logger.Write(result.message);
    }
    return result;
}
}  // namespace ssdw
