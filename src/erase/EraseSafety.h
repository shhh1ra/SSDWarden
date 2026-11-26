#pragma once

#include "common/Models.h"
#include "common/WinStorageUtils.h"

#include <filesystem>
#include <functional>
#include <vector>

namespace ssdw {
using EraseSafetyReport = std::function<void(const std::wstring&)>;

bool ReinspectEraseTarget(HANDLE handle, unsigned diskNumber, DeviceSnapshot& disk, std::wstring& error);
// Lock handles must live until command completion (or explicit unknown outcome).
bool ProtectAndLockEraseTarget(HANDLE disk, unsigned diskNumber, const std::filesystem::path& log,
                               std::vector<UniqueHandle>& volumeLocks, std::wstring& error,
                               const EraseSafetyReport& report = {});
bool IsWindowsPe();
// Narrow OS seam: the offline workflow tests replace these calls and the
// preflight functions above; their executable never opens a physical device.
BOOL EraseDeviceIoControl(HANDLE disk, DWORD code, void* input, DWORD inputSize,
                          void* output, DWORD outputSize, DWORD* returned);
ULONGLONG EraseMonitorTick();
void EraseMonitorWait(DWORD milliseconds);

}  // namespace ssdw
