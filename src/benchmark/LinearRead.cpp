#include "benchmark/LinearRead.h"

#include <windows.h>
#include <winioctl.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace ssdw {
namespace {
bool PowerOfTwo(std::uint32_t n) { return n != 0 && (n & (n - 1)) == 0; }
}

bool CanLinearReadDisk(const DeviceSnapshot& disk) {
    return (disk.readable || disk.supported) &&
           (disk.descriptorValid || disk.supported) &&
           disk.identity.capacityBytes > 0;
}

std::wstring ValidateLinearReadIdentity(const DeviceSnapshot& selected,
                                        const unsigned int actualDiskNumber,
                                        const std::uint64_t actualLength,
                                        const unsigned int actualBusType,
                                        const bool actualRemovable,
                                        const DeviceIdentity& actualDescriptor) {
    if (!CanLinearReadDisk(selected)) {
        return L"Selected disk cannot be opened for Linear Read (missing descriptor or capacity).";
    }
    if (actualDiskNumber != selected.diskNumber) {
        return L"Physical disk number changed or could not be verified.";
    }
    if (actualLength == 0 || actualLength != selected.identity.capacityBytes) {
        return L"Disk capacity changed. Refresh and select the disk again.";
    }
    unsigned int expectedBus = selected.busType;
    if (expectedBus == BusTypeUnknown && selected.supported) {
        if (selected.identity.interfaceType == InterfaceType::Ata) expectedBus = BusTypeSata;
        else if (selected.identity.interfaceType == InterfaceType::Nvme) expectedBus = BusTypeNvme;
    }
    if (expectedBus != BusTypeUnknown && actualBusType != expectedBus) {
        return L"Disk transport/bus changed. Refresh and select the disk again.";
    }
    if (actualRemovable != selected.removable || (selected.supported && actualRemovable)) {
        return L"Disk removable-media state changed. Refresh and select the disk again.";
    }
    const auto& saved = selected.descriptorIdentity;
    if (saved.vendor.empty() && saved.model.empty() && saved.serial.empty() && saved.firmware.empty()) {
        return L"Disk descriptor identity is empty. Refresh and select the disk again.";
    }
    if (actualDescriptor.vendor != saved.vendor || actualDescriptor.model != saved.model ||
        actualDescriptor.serial != saved.serial || actualDescriptor.firmware != saved.firmware) {
        return L"Disk identity changed. Refresh and select it again.";
    }
    return {};
}

std::wstring ValidateReadTestPlan(const ReadTestPlan& plan) {
    if (plan.logicalSector < 512 || plan.logicalSector > 65536 || !PowerOfTwo(plan.logicalSector) ||
        plan.bufferAlignment < plan.logicalSector || plan.bufferAlignment > 1024 * 1024 ||
        !PowerOfTwo(plan.bufferAlignment)) return L"Invalid or unsupported disk sector alignment.";
    if (plan.totalBytes == 0 || plan.totalBytes > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()) ||
        plan.totalBytes % plan.logicalSector != 0) return L"Invalid or unaligned physical disk length.";
    if (plan.blockBytes < 64 * 1024 || plan.blockBytes > 16 * 1024 * 1024 ||
        !PowerOfTwo(plan.blockBytes) || plan.blockBytes % plan.logicalSector != 0)
        return L"Read block size must be a sector-aligned power of two from 64 KiB to 16 MiB.";
    return {};
}

ReadTestResult RunLinearRead(const ReadTestPlan& plan, const std::atomic<bool>& stop,
                             const LinearReadBlock& read, const std::function<double()>& seconds,
                             const ReadTestObserver& observer) {
    ReadTestResult result;
    result.progress.totalBytes = plan.totalBytes;
    result.message = ValidateReadTestPlan(plan);
    if (!result.message.empty()) return result;
    auto& progress = result.progress;
    const double started = seconds();
    if (!std::isfinite(started)) { result.message = L"Invalid benchmark clock."; return result; }
    double previous = started;
    double sampleStart = started;
    std::uint64_t sampleBytes = 0;
    bool haveSample = false;
    auto publish = [&](double now, bool force) {
        progress.elapsedSeconds = now - started;
        if (progress.elapsedSeconds > 0)
            progress.averageMbps = static_cast<double>(progress.completedBytes) / 1000000.0 / progress.elapsedSeconds;
        const double duration = now - sampleStart;
        if (sampleBytes != 0 && duration > 0 && (duration >= 0.25 || force)) {
            progress.currentMbps = static_cast<double>(sampleBytes) / 1000000.0 / duration;
            if (!haveSample) progress.minimumMbps = progress.currentMbps;
            else progress.minimumMbps = std::min(progress.minimumMbps, progress.currentMbps);
            progress.maximumMbps = std::max(progress.maximumMbps, progress.currentMbps);
            haveSample = true;
            // Bounded chart memory even for multi-hour tests. Statistics retain
            // every sample; only older graph points are downsampled.
            if (progress.points.size() == 2048) {
                for (std::size_t i = 0; i < 1024; ++i) progress.points[i] = progress.points[i * 2 + 1];
                progress.points.resize(1024);
            }
            progress.points.push_back({progress.completedBytes, progress.currentMbps});
            sampleStart = now;
            sampleBytes = 0;
            if (observer) observer(progress);
        } else if (force && observer) observer(progress);
    };
    if (observer) observer(progress);
    while (progress.completedBytes < plan.totalBytes) {
        if (stop.load()) {
            result.state = ReadTestState::Stopped;
            result.message = L"Stopped by user. The disk was not fully read.";
            publish(previous, true);
            return result;
        }
        const auto length = static_cast<std::uint32_t>(std::min<std::uint64_t>(plan.blockBytes,
            plan.totalBytes - progress.completedBytes));
        const auto block = read(progress.completedBytes, length);
        const double now = seconds();
        if (!std::isfinite(now) || now < previous) {
            result.message = L"Benchmark clock is invalid or moved backwards."; return result;
        }
        previous = now;
        if (!block.ok || block.bytes != length) {
            result.state = block.stopped ? ReadTestState::Stopped : ReadTestState::Failed;
            result.message = block.stopped ? L"Stopped by user. The disk was not fully read."
                : L"Read failed at byte " + std::to_wstring(progress.completedBytes) + L" (LBA " +
                  std::to_wstring(progress.completedBytes / plan.logicalSector) + L"). " +
                  (block.error.empty() ? L"Short or invalid read response." : block.error);
            publish(now, true);
            return result;
        }
        progress.completedBytes += length;
        sampleBytes += length;
        publish(now, progress.completedBytes == plan.totalBytes);
    }
    if (progress.elapsedSeconds <= 0) { result.message = L"Benchmark clock did not advance."; return result; }
    result.state = ReadTestState::Completed;
    result.message = L"Linear Read completed: the entire physical disk was read without a read error.";
    return result;
}

}  // namespace ssdw
