#include "benchmark/LinearRead.h"

#include <windows.h>
#include <winioctl.h>

#include <cmath>
#include <iostream>
#include <limits>

namespace {
int failures = 0;
void Check(bool ok, const char* message) { if (!ok) { ++failures; std::cerr << "FAIL: " << message << '\n'; } }
bool Near(double a, double b) { return std::abs(a-b) < 0.000001; }
}

int main() {
    using namespace ssdw;
    ReadTestPlan plan{2 * 65536 + 512, 65536, 512, 4096};
    std::atomic<bool> stop{false};
    unsigned calls = 0;
    double clock = 0;
    auto seconds = [&] { return clock; };
    std::uint64_t next = 0;
    auto reader = [&](std::uint64_t offset, std::uint32_t length) {
        Check(offset == next && offset % plan.logicalSector == 0 && length % plan.logicalSector == 0,
              "Sequential reads never skip, overlap or violate logical sector alignment");
        Check(offset + length <= plan.totalBytes, "No request passes physical disk end");
        ++calls; next += length; clock += 0.25;
        return ReadBlockResult{true, false, length, {}};
    };
    auto result = RunLinearRead(plan, stop, reader, seconds, {});
    Check(result.state == ReadTestState::Completed && result.progress.completedBytes == plan.totalBytes && calls == 3,
          "Full-disk scan includes final partial-block sector without drive letters or filesystems");
    Check(result.progress.points.back().endOffset == plan.totalBytes && Near(result.progress.elapsedSeconds, 0.75),
          "Last graph point covers physical disk end");
    Check(Near(result.progress.averageMbps, static_cast<double>(plan.totalBytes) / 1000000 / 0.75),
          "Average uses total bytes / total time, in decimal MB/s");
    Check(Near(result.progress.minimumMbps, 512.0 / 1000000 / 0.25) &&
          Near(result.progress.maximumMbps, 65536.0 / 1000000 / 0.25), "Minimum/maximum use measured intervals");

    stop.store(true); calls = 0;
    result = RunLinearRead(plan, stop, reader, seconds, {});
    Check(result.state == ReadTestState::Stopped && calls == 0 && result.progress.completedBytes == 0,
          "Stop before start performs no read");
    stop.store(false); clock = 0; calls = 0;
    result = RunLinearRead(plan, stop, [&](std::uint64_t, std::uint32_t length) {
        ++calls; clock += 0.1; stop.store(true); return ReadBlockResult{true, false, length, {}};
    }, seconds, {});
    Check(result.state == ReadTestState::Stopped && calls == 1 && result.progress.completedBytes == 65536,
          "Stop between blocks retains partial coverage and never claims completion");
    stop.store(false); clock = 0;
    result = RunLinearRead(plan, stop, [&](std::uint64_t, std::uint32_t) {
        clock += 0.1; return ReadBlockResult{false, true, 0, {}};
    }, seconds, {});
    Check(result.state == ReadTestState::Stopped && result.progress.completedBytes == 0, "Cancelled in-flight read is not counted as completed");
    clock = 0;
    result = RunLinearRead(plan, stop, [&](std::uint64_t offset, std::uint32_t length) {
        clock += 0.5;
        return offset == 0 ? ReadBlockResult{true, false, length, {}} : ReadBlockResult{false, false, 0, L"Device disappeared"};
    }, seconds, {});
    Check(result.state == ReadTestState::Failed && result.progress.completedBytes == 65536 &&
          result.message.find(L"65536 (LBA 128)") != std::wstring::npos,
          "Read error preserves partial coverage and identifies the failing byte/LBA");
    clock = 0;
    result = RunLinearRead(plan, stop, [&](std::uint64_t, std::uint32_t length) {
        clock += 0.1; return ReadBlockResult{true, false, length-512, {}};
    }, seconds, {});
    Check(result.state == ReadTestState::Failed && result.progress.completedBytes == 0, "Short reads fail; no skipped region or automatic retry");

    for (unsigned i = 0; i < 9; ++i) {
        auto bad = plan;
        switch (i) {
            case 0: bad.totalBytes = 0; break;
            case 1: bad.totalBytes++; break;
            case 2: bad.totalBytes = std::numeric_limits<std::uint64_t>::max(); break;
            case 3: bad.blockBytes = 512; break;
            case 4: bad.blockBytes = 32 * 1024 * 1024; break;
            case 5: bad.logicalSector = 520; break;
            case 6: bad.bufferAlignment = 0; break;
            case 7: bad.bufferAlignment = 3000; break;
            case 8: bad.bufferAlignment = 2 * 1024 * 1024; break;
        }
        calls = 0;
        result = RunLinearRead(bad, stop, reader, seconds, {});
        Check(result.state == ReadTestState::Failed && calls == 0, "Malformed plan rejected before any read");
    }
    ReadTestPlan fourKn{16*1024*1024 + 4096, 8*1024*1024, 4096, 4096};
    Check(ValidateReadTestPlan(fourKn).empty(), "4Kn disk geometry is supported");

    plan = {5ull*1024*1024*1024 + 512, 16*1024*1024, 512, 4096};
    next = 0; calls = 0; clock = 0;
    result = RunLinearRead(plan, stop, reader, seconds, {});
    Check(result.state == ReadTestState::Completed && next > 0xffffffffull, "Offsets above 4 GiB retain all high bits");

    plan = {512ull*1024*1024, 65536, 512, 4096};
    next = 0; clock = 0; calls = 0;
    result = RunLinearRead(plan, stop, reader, seconds, {});
    Check(result.state == ReadTestState::Completed && result.progress.points.size() <= 2048 &&
          result.progress.points.back().endOffset == plan.totalBytes, "Long scans keep bounded graph memory and retain final point");

    plan = {65536, 65536, 512, 4096};
    clock = 1;
    result = RunLinearRead(plan, stop, [&](std::uint64_t, std::uint32_t length) {
        clock = 0; return ReadBlockResult{true, false, length, {}};
    }, seconds, {});
    Check(result.state == ReadTestState::Failed, "Backwards clock cannot yield success or negative speed");
    result = RunLinearRead(plan, stop, reader, [] { return std::numeric_limits<double>::quiet_NaN(); }, {});
    Check(result.state == ReadTestState::Failed, "Invalid clock rejected");

    // Unsupported disks (USB/HDD/virtual/removable) can be read when readable & descriptorValid,
    // while still validating identity/bus/removable/capacity against hot-swaps.
    DeviceSnapshot usb;
    usb.diskNumber = 3;
    usb.busType = BusTypeUsb;
    usb.descriptorValid = true;
    usb.removable = true;
    usb.supported = false;
    usb.readable = true;
    usb.identity.vendor = L"SanDisk";
    usb.identity.model = L"SanDisk Ultra";
    usb.identity.capacityBytes = 64000000000ull;
    usb.descriptorIdentity = {L"SanDisk", L"Ultra", L"", L"", L"1.00", usb.identity.capacityBytes, InterfaceType::Unsupported};
    Check(CanLinearReadDisk(usb), "Readable USB removable drive is eligible for Linear Read");
    Check(ValidateLinearReadIdentity(usb, 3, usb.identity.capacityBytes, BusTypeUsb, true, usb.descriptorIdentity).empty(),
          "Unsupported USB drive without serial passes identity verification when descriptor matches");
    Check(!ValidateLinearReadIdentity(usb, 4, usb.identity.capacityBytes, BusTypeUsb, true, usb.descriptorIdentity).empty(),
          "Changed disk number blocks Linear Read");
    Check(!ValidateLinearReadIdentity(usb, 3, usb.identity.capacityBytes + 512, BusTypeUsb, true, usb.descriptorIdentity).empty(),
          "Changed capacity blocks Linear Read");
    Check(!ValidateLinearReadIdentity(usb, 3, usb.identity.capacityBytes, BusTypeSata, true, usb.descriptorIdentity).empty(),
          "Changed bus type blocks Linear Read");
    Check(!ValidateLinearReadIdentity(usb, 3, usb.identity.capacityBytes, BusTypeUsb, false, usb.descriptorIdentity).empty(),
          "Changed removable flag blocks Linear Read");
    auto swappedDesc = usb.descriptorIdentity;
    swappedDesc.model = L"Other USB";
    Check(!ValidateLinearReadIdentity(usb, 3, usb.identity.capacityBytes, BusTypeUsb, true, swappedDesc).empty(),
          "Changed descriptor model blocks Linear Read");
    auto unverified = usb;
    unverified.readable = false;
    Check(!CanLinearReadDisk(unverified), "Unreadable disk cannot run Linear Read");
    auto emptyDesc = usb;
    emptyDesc.descriptorIdentity = {};
    Check(!ValidateLinearReadIdentity(emptyDesc, 3, usb.identity.capacityBytes, BusTypeUsb, true, {}).empty(),
          "Completely empty descriptor strings are rejected");

    if (failures) return 1;
    std::cout << "All Linear Read planning, coverage, statistics and cancellation tests passed.\n";
    return 0;
}
