#pragma once
#include "common/Models.h"
#include <windows.h>

namespace ssdw {
class Logger;
void ShowReadBenchmark(HWND owner, HINSTANCE instance, const DeviceSnapshot& disk, Logger& logger);
}
