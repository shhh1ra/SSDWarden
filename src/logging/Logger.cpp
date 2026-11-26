#include "logging/Logger.h"

#include "common/Text.h"

#include <array>
#include <cstring>
#include <cwchar>
#include <sstream>

namespace ssdw {
namespace {

std::wstring DescribeRuntimeEnvironment() {
    HKEY miniNt = nullptr;
    const bool isWinPe = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\MiniNT",
                                       0, KEY_READ, &miniNt) == ERROR_SUCCESS;
    if (miniNt) RegCloseKey(miniNt);

    OSVERSIONINFOW ver{};
    ver.dwOSVersionInfoSize = sizeof(ver);
    using RtlGetVersionFn = LONG (WINAPI*)(OSVERSIONINFOW*);
    RtlGetVersionFn rtlGetVersion = nullptr;
    if (const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
        const auto proc = GetProcAddress(ntdll, "RtlGetVersion");
        std::memcpy(&rtlGetVersion, &proc, sizeof(rtlGetVersion));
    }
    const bool verOk = rtlGetVersion && rtlGetVersion(&ver) == 0;

    BOOL elevated = FALSE;
    SID_IDENTIFIER_AUTHORITY ntAuthority = SECURITY_NT_AUTHORITY;
    PSID adminGroup = nullptr;
    if (AllocateAndInitializeSid(&ntAuthority, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                 DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &adminGroup)) {
        CheckTokenMembership(nullptr, adminGroup, &elevated);
        FreeSid(adminGroup);
    }

    std::wostringstream out;
    out << L"Environment: env=" << (isWinPe ? L"WinPE" : L"Windows");
    if (verOk) {
        out << L", osVersion=" << ver.dwMajorVersion << L"." << ver.dwMinorVersion
            << L"." << ver.dwBuildNumber;
    }
    out << L", elevated=" << (elevated ? 1 : 0)
        << L", pid=" << GetCurrentProcessId();
    return out.str();
}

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
    error.clear();
    if (file_ != INVALID_HANDLE_VALUE) {
        error = L"The operation log is already open.";
        return false;
    }
    healthy_.store(true);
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
    healthy_ = WriteFile(file_, bom.data(), static_cast<DWORD>(bom.size()), &written, nullptr) && written == bom.size();
#if SSDW_ENABLE_ERASE
    Write(L"SSDWarden started. Hardware erase build; explicit target confirmation required.");
#else
    Write(L"SSDWarden started. SAFE/TEST MODE; destructive commands are not compiled in.");
#endif
    Write(L"Log path: " + path_.wstring());
    Write(DescribeRuntimeEnvironment());
    if (!healthy_.load()) {
        error = L"Cannot initialize or flush the operation log.";
        CloseHandle(file_);
        file_ = INVALID_HANDLE_VALUE;
        return false;
    }
    return true;
}

void Logger::Write(const std::wstring& message) {
    if (file_ == INVALID_HANDLE_VALUE) return;
    std::lock_guard lock(mutex_);
    const std::string line = WideToUtf8(L"[" + TimestampForLine() + L"] " + message + L"\r\n");
    DWORD written = 0;
    if (!WriteFile(file_, line.data(), static_cast<DWORD>(line.size()), &written, nullptr) ||
        written != line.size() || !FlushFileBuffers(file_)) healthy_ = false;
}

void Logger::WriteSnapshot(const DeviceSnapshot& snapshot) {
    Write(L"--- DeviceSnapshot PhysicalDrive" + std::to_wstring(snapshot.diskNumber) + L" ---");
    Write(L"PhysicalDrive: " + std::to_wstring(snapshot.diskNumber) +
          (snapshot.devicePath.empty() ? L"" : L" (" + snapshot.devicePath + L")"));
    Write(L"Transport: " + DescribeTransport(snapshot) + L" | BusType: " +
          DescribeBusType(snapshot.busType) + L" (" + std::to_wstring(snapshot.busType) + L")");
    Write(L"Flags: supported=" + std::to_wstring(snapshot.supported) +
          L", readable=" + std::to_wstring(snapshot.readable) +
          L", descriptorValid=" + std::to_wstring(snapshot.descriptorValid) +
          L", removable=" + std::to_wstring(snapshot.removable) +
          L", solidStateConfirmed=" + std::to_wstring(snapshot.solidStateConfirmed) +
          L", protocolIdentityConfirmed=" + std::to_wstring(snapshot.protocolIdentityConfirmed));
    Write(L"Vendor: " + (snapshot.identity.vendor.empty() ? L"Unknown" : snapshot.identity.vendor));
    Write(L"Model: " + (snapshot.identity.model.empty() ? L"Unknown" : snapshot.identity.model));
    Write(L"Firmware: " + (snapshot.identity.firmware.empty() ? L"Unknown" : snapshot.identity.firmware));
    Write(L"Serial: " + (snapshot.identity.serial.empty() ? L"Unknown" : snapshot.identity.serial));
    Write(L"Capacity: " + std::to_wstring(snapshot.identity.capacityBytes) + L" bytes (" +
          (snapshot.identity.capacityBytes == 0 ? L"Unknown" : FormatCapacity(snapshot.identity.capacityBytes)) + L")");
    Write(L"DescriptorRaw: vendor=\"" + snapshot.descriptorIdentity.vendor +
          L"\", model=\"" + snapshot.descriptorIdentity.model +
          L"\", fw=\"" + snapshot.descriptorIdentity.firmware +
          L"\", serial=\"" + snapshot.descriptorIdentity.serial + L"\"");
    Write(L"Protocol: " + ToString(snapshot.identity.interfaceType));
    Write(L"Classification: " + std::wstring(snapshot.supported
        ? L"supported (read + hardware erase)"
        : (snapshot.readable ? L"unsupported for erase (read-only mode)" : L"unsupported")));

    const auto& caps = snapshot.eraseCapabilities;
    Write(L"EraseCapabilities: ATA[block=" + ToString(caps.ataSanitizeBlockErase) +
          L", crypto=" + ToString(caps.ataSanitizeCryptoScramble) +
          L", overwrite=" + ToString(caps.ataSanitizeOverwrite) +
          L", sec=" + ToString(caps.ataSecurityErase) +
          L", enhSec=" + ToString(caps.ataEnhancedSecurityErase) +
          L"] NVMe[block=" + ToString(caps.nvmeSanitizeBlockErase) +
          L", crypto=" + ToString(caps.nvmeSanitizeCryptoErase) +
          L", overwrite=" + ToString(caps.nvmeSanitizeOverwrite) +
          L", format=" + ToString(caps.nvmeFormatSecureErase) + L"]");

    if (snapshot.supported || snapshot.health.overall != HealthState::Unknown) {
        Write(L"Health: " + ToString(snapshot.health.overall));
    }
    if (snapshot.supported) {
        Write(L"Database match: " + ToString(snapshot.endurance.confidence));
        Write(L"Selected method: " +
              (snapshot.eraseCapabilities.recommended.has_value()
                   ? ToString(*snapshot.eraseCapabilities.recommended)
                   : (HasSupportedEraseMethod(snapshot.eraseCapabilities, snapshot.identity.interfaceType)
                        ? L"Crypto erase: manual selection only; no default full-clear method"
                        : L"No supported hardware erase method found")));
    }
    if (snapshot.controllerState.ataSecurity.reported) {
        const auto& security = snapshot.controllerState.ataSecurity;
        Write(L"ATA Security state: supported=" + std::to_wstring(security.supported) +
              L", enabled=" + std::to_wstring(security.enabled) +
              L", locked=" + std::to_wstring(security.locked) +
              L", frozen=" + std::to_wstring(security.frozen) +
              L", countExpired=" + std::to_wstring(security.countExpired) +
              L", enhanced=" + std::to_wstring(security.enhancedEraseSupported) +
              L", maxLevel=" + std::to_wstring(security.maximumSecurityLevel));
    }
    if (snapshot.controllerState.nvmeFormatScope.reported) {
        const auto& scope = snapshot.controllerState.nvmeFormatScope;
        Write(L"NVMe Format scope: nsCount=" + std::to_wstring(scope.namespaceCount) +
              L", sharedController=" + std::to_wstring(scope.sharedController) +
              L", formatAllNs=" + std::to_wstring(scope.formatAppliesToAllNamespaces) +
              L", sesAllNs=" + std::to_wstring(scope.secureEraseAppliesToAllNamespaces) +
              L", cryptoSupported=" + std::to_wstring(scope.cryptographicEraseSupported) +
              L", nsFfffffffSupported=" + std::to_wstring(scope.formatAllNamespacesIdentifierSupported));
    }
    if (snapshot.controllerState.nvmeSanitize.available) {
        const auto& sanitize = snapshot.controllerState.nvmeSanitize;
        wchar_t cdw10[16]{};
        swprintf_s(cdw10, L"0x%08X", sanitize.commandDword10);
        Write(L"NVMe Sanitize Status: " + ToString(sanitize.state) +
              L", globalDataErased=" + std::to_wstring(sanitize.globalDataErased) +
              L", cdw10=" + cdw10 +
              L", overwritePasses=" + std::to_wstring(sanitize.overwritePassesCompleted) +
              (sanitize.progressPercent.has_value()
                   ? L", deviceProgress=" + FormatDecimal(*sanitize.progressPercent, 2) + L"%"
                   : L""));
    }
    for (const auto& diagnostic : snapshot.diagnostics) Write(L"Diagnostic: " + diagnostic);
}

}  // namespace ssdw
