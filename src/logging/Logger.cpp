#include "logging/Logger.h"

#include "common/Text.h"

#include <array>
#include <sstream>

namespace ssdw {
namespace {

std::filesystem::path ExecutableDirectory() {
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) return {};
    buffer.resize(length);
    return std::filesystem::path(buffer).parent_path();
}

std::wstring TimestampForFile() {
    SYSTEMTIME time{};
    GetLocalTime(&time);
    wchar_t buffer[64]{};
    swprintf_s(buffer, L"%04u-%02u-%02u_%02u%02u%02u_%03u.log", time.wYear, time.wMonth,
               time.wDay, time.wHour, time.wMinute, time.wSecond, time.wMilliseconds);
    return buffer;
}

std::wstring TimestampForLine() {
    SYSTEMTIME time{};
    GetLocalTime(&time);
    wchar_t buffer[64]{};
    swprintf_s(buffer, L"%04u-%02u-%02u %02u:%02u:%02u.%03u", time.wYear, time.wMonth,
               time.wDay, time.wHour, time.wMinute, time.wSecond, time.wMilliseconds);
    return buffer;
}

}  // namespace

Logger::~Logger() {
    if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
}

bool Logger::Open(std::wstring& error) {
    std::filesystem::path directory = ExecutableDirectory() / L"logs";
    if (!CreateDirectoryW(directory.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        wchar_t temporary[MAX_PATH]{};
        const DWORD length = GetTempPathW(MAX_PATH, temporary);
        if (length == 0 || length >= MAX_PATH) {
            error = L"Cannot create the log directory: " + FormatWindowsError(GetLastError());
            return false;
        }
        directory = std::filesystem::path(temporary) / L"SSDWarden" / L"logs";
        std::error_code createError;
        std::filesystem::create_directories(directory, createError);
        if (createError) {
            error = L"Cannot create the fallback log directory.";
            return false;
        }
    }

    path_ = directory / TimestampForFile();
    file_ = CreateFileW(path_.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file_ == INVALID_HANDLE_VALUE) {
        error = L"Cannot create the log file: " + FormatWindowsError(GetLastError());
        return false;
    }
    const std::array<unsigned char, 3> bom{0xef, 0xbb, 0xbf};
    DWORD written = 0;
    WriteFile(file_, bom.data(), static_cast<DWORD>(bom.size()), &written, nullptr);
    Write(L"SSDWarden started. SAFE/TEST MODE; destructive commands are not compiled in.");
    return true;
}

void Logger::Write(const std::wstring& message) {
    if (file_ == INVALID_HANDLE_VALUE) return;
    std::lock_guard lock(mutex_);
    const std::string line = WideToUtf8(L"[" + TimestampForLine() + L"] " + message + L"\r\n");
    DWORD written = 0;
    WriteFile(file_, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    FlushFileBuffers(file_);
}

void Logger::WriteSnapshot(const DeviceSnapshot& snapshot) {
    Write(L"PhysicalDrive: " + std::to_wstring(snapshot.diskNumber));
    Write(L"Model: " + (snapshot.identity.model.empty() ? L"Unknown" : snapshot.identity.model));
    Write(L"Serial: " + (snapshot.identity.serial.empty() ? L"Unknown" : snapshot.identity.serial));
    Write(L"Protocol: " + ToString(snapshot.identity.interfaceType));
    Write(L"Classification: " + std::wstring(snapshot.supported ? L"supported" : L"unsupported"));
    if (snapshot.supported) {
        Write(L"Health: " + ToString(snapshot.health.overall));
        Write(L"Database match: " + ToString(snapshot.endurance.confidence));
        Write(L"Selected method: " +
              (snapshot.eraseCapabilities.recommended.has_value()
                   ? ToString(*snapshot.eraseCapabilities.recommended)
                   : L"No supported hardware erase method found"));
        if (snapshot.identity.interfaceType == InterfaceType::Ata &&
            snapshot.controllerState.ataSecurity.reported) {
            const auto& security = snapshot.controllerState.ataSecurity;
            Write(L"ATA Security state: enabled=" + std::to_wstring(security.enabled) +
                  L", locked=" + std::to_wstring(security.locked) +
                  L", frozen=" + std::to_wstring(security.frozen) +
                  L", countExpired=" + std::to_wstring(security.countExpired));
        }
        if (snapshot.identity.interfaceType == InterfaceType::Nvme &&
            snapshot.controllerState.nvmeSanitize.available) {
            const auto& sanitize = snapshot.controllerState.nvmeSanitize;
            Write(L"NVMe Sanitize Status: " + ToString(sanitize.state) +
                  (sanitize.progressPercent.has_value()
                       ? L", deviceProgress=" + FormatDecimal(*sanitize.progressPercent, 2) + L"%"
                       : L""));
        }
    }
    for (const auto& diagnostic : snapshot.diagnostics) Write(L"Diagnostic: " + diagnostic);
}

}  // namespace ssdw
