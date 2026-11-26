#pragma once

#include "common/Models.h"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ssdw {

enum class ReadTestState { Running, Completed, Stopped, Failed };

struct ReadTestPlan {
    std::uint64_t totalBytes = 0;
    std::uint32_t blockBytes = 8 * 1024 * 1024;
    std::uint32_t logicalSector = 0;
    std::uint32_t bufferAlignment = 0;
};

struct ReadTestPoint {
    std::uint64_t endOffset = 0;
    double megabytesPerSecond = 0;
};

struct ReadTestProgress {
    std::uint64_t completedBytes = 0;
    std::uint64_t totalBytes = 0;
    double elapsedSeconds = 0;
    double currentMbps = 0;
    double minimumMbps = 0;
    double maximumMbps = 0;
    double averageMbps = 0;
    std::vector<ReadTestPoint> points;
};

struct ReadTestResult {
    ReadTestState state = ReadTestState::Failed;
    ReadTestProgress progress;
    std::wstring message;
};

struct ReadBlockResult {
    bool ok = false;
    bool stopped = false;
    std::uint32_t bytes = 0;
    std::wstring error;
};

using LinearReadBlock = std::function<ReadBlockResult(std::uint64_t offset, std::uint32_t length)>;
using ReadTestObserver = std::function<void(const ReadTestProgress&)>;

bool CanLinearReadDisk(const DeviceSnapshot& disk);
std::wstring ValidateLinearReadIdentity(const DeviceSnapshot& selected,
                                        unsigned int actualDiskNumber,
                                        std::uint64_t actualLength,
                                        unsigned int actualBusType,
                                        bool actualRemovable,
                                        const DeviceIdentity& actualDescriptor);
std::wstring ValidateReadTestPlan(const ReadTestPlan& plan);
// This pure scan/statistics loop knows no device paths and never receives data.
ReadTestResult RunLinearRead(const ReadTestPlan& plan, const std::atomic<bool>& stop,
                             const LinearReadBlock& read, const std::function<double()>& seconds,
                             const ReadTestObserver& observer);

}  // namespace ssdw
