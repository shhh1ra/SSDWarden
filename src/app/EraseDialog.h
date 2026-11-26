#pragma once

#include "erase/EraseEngine.h"

#include <windows.h>

namespace ssdw {
class Logger;
// Returns only a confirmed immutable request. No device access occurs here.
bool ConfirmErase(HWND owner, HINSTANCE instance, const DeviceSnapshot& disk, EraseRequest& request, Logger& logger);
}  // namespace ssdw
