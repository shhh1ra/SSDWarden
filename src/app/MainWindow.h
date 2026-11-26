#pragma once

#include "common/Models.h"
#include "app/UiTheme.h"

#include <windows.h>

#include <cstddef>
#include <vector>
#include <mutex>
#include <thread>
#include <limits>
#include "erase/EraseEngine.h"

namespace ssdw {

class EnduranceDatabase;
class Logger;

class MainWindow final {
public:
    MainWindow(HINSTANCE instance, EnduranceDatabase& database, Logger& logger);
    ~MainWindow();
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
    void StartErase();
    void FinishErase();
    void StartReadBenchmark();
    void Paint(HDC dc);
    void DrawDisk(const DRAWITEMSTRUCT& item);

    HINSTANCE instance_ = nullptr;
    HWND window_ = nullptr;
    HWND diskList_ = nullptr;
    HWND details_ = nullptr;
    HWND status_ = nullptr;
    HWND refreshButton_ = nullptr;
    HWND planButton_ = nullptr;
    HWND readTestButton_ = nullptr;
    ui::Theme theme_;
    EnduranceDatabase& database_;
    Logger& logger_;
    std::vector<DeviceSnapshot> disks_;
    std::size_t selectedIndex_ = std::numeric_limits<std::size_t>::max();
    bool eraseRunning_ = false;
    bool benchmarkOpen_ = false;
    bool outcomeUncertain_ = false;
    std::thread eraseWorker_;
    std::mutex operationMutex_;
    std::wstring operationStatus_;
    EraseResult operationResult_;
};

}  // namespace ssdw
