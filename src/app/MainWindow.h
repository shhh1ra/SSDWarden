#pragma once

#include "common/Models.h"

#include <windows.h>

#include <cstddef>
#include <vector>

namespace ssdw {

class EnduranceDatabase;
class Logger;

class MainWindow final {
public:
    MainWindow(HINSTANCE instance, EnduranceDatabase& database, Logger& logger);
    bool Create(int showCommand);
    HWND Handle() const noexcept { return window_; }

private:
    static LRESULT CALLBACK WindowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT HandleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    bool RegisterWindowClass();
    void CreateControls();
    void LayoutControls(int width, int height);
    void Refresh();
    void PopulateDiskList();
    void SelectDisk(std::size_t index);
    void UpdateDetails();
    void PlanEraseInTestMode();

    HINSTANCE instance_ = nullptr;
    HWND window_ = nullptr;
    HWND diskList_ = nullptr;
    HWND details_ = nullptr;
    HWND status_ = nullptr;
    HWND refreshButton_ = nullptr;
    HWND planButton_ = nullptr;
    HFONT font_ = nullptr;
    EnduranceDatabase& database_;
    Logger& logger_;
    std::vector<DeviceSnapshot> disks_;
    std::size_t selectedIndex_ = 0;
};

}  // namespace ssdw
