#pragma once

#include "common/Models.h"

#include <windows.h>

#include <filesystem>
#include <atomic>
#include <mutex>
#include <string>

namespace ssdw {

class Logger final {
public:
    Logger() = default;
    ~Logger();

    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    bool Open(std::wstring& error);
    void Write(const std::wstring& message);
    void WriteSnapshot(const DeviceSnapshot& snapshot);
    const std::filesystem::path& Path() const noexcept { return path_; }
    bool Healthy() const noexcept { return file_ != INVALID_HANDLE_VALUE && healthy_.load(); }

private:
    HANDLE file_ = INVALID_HANDLE_VALUE;
    std::filesystem::path path_;
    std::mutex mutex_;
    std::atomic<bool> healthy_{true};
};

}  // namespace ssdw
