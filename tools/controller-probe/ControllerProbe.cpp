#include "common/DeviceEnumerator.h"
#include "common/Models.h"
#include "common/Text.h"
#include "endurance/EnduranceDatabase.h"
#include "logging/Logger.h"

#include <windows.h>

#include <filesystem>
#include <iostream>
#include <string>

namespace {

bool IsAdministrator() {
    BOOL administrator = FALSE;
    SID_IDENTIFIER_AUTHORITY authority = SECURITY_NT_AUTHORITY;
    PSID group = nullptr;
    if (AllocateAndInitializeSid(&authority, 2, SECURITY_BUILTIN_DOMAIN_RID,
                                 DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &group)) {
        CheckTokenMembership(nullptr, group, &administrator);
        FreeSid(group);
    }
    return administrator != FALSE;
}

std::filesystem::path ExecutableDirectory() {
    std::wstring path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (length == 0 || length >= path.size()) return {};
    path.resize(length);
    return std::filesystem::path(path).parent_path();
}

void Print(const std::wstring& value) {
    std::cout << ssdw::WideToUtf8(value) << '\n';
}

}  // namespace

int main() {
    Print(L"SSDWarden controller probe — SAFE/TEST MODE");
    Print(L"Only device metadata, IDENTIFY, SMART, and NVMe Get Log Page requests are issued.");
    if (!IsAdministrator()) {
        Print(L"ERROR: administrator rights are required.");
        return 2;
    }

    ssdw::Logger logger;
    std::wstring error;
    if (!logger.Open(error)) {
        Print(L"ERROR: " + error);
        return 3;
    }

    ssdw::EnduranceDatabase database;
    const auto databasePath = ExecutableDirectory() / L"data" / L"endurance.db";
    if (!database.Load(databasePath, error)) {
        logger.Write(L"Endurance database unavailable: " + error);
        Print(L"WARNING: " + error);
    }

    const auto disks = ssdw::DeviceEnumerator::Enumerate(database, logger);
    Print(L"Physical disks observed: " + std::to_wstring(disks.size()));
    for (const auto& disk : disks) {
        Print(L"");
        Print(L"PhysicalDrive" + std::to_wstring(disk.diskNumber));
        Print(L"  Model: " + (disk.identity.model.empty() ? L"Unknown" : disk.identity.model));
        Print(L"  Interface: " + ssdw::DescribeTransport(disk));
        Print(L"  Capacity: " + (disk.identity.capacityBytes == 0
                                      ? L"Unknown"
                                      : ssdw::FormatCapacity(disk.identity.capacityBytes)));
        Print(L"  Supported erase scope: " + std::wstring(disk.supported ? L"Yes" : L"No"));
        Print(L"  Readable (Linear Read): " + std::wstring(disk.readable ? L"Yes" : L"No"));
        Print(L"  Health: " + ssdw::ToString(disk.health.overall));
        Print(L"  Recommended method: " +
              (disk.eraseCapabilities.recommended.has_value()
                   ? ssdw::ToString(*disk.eraseCapabilities.recommended)
                   : L"None"));
        if (disk.controllerState.ataSecurity.reported) {
            const auto& state = disk.controllerState.ataSecurity;
            Print(L"  ATA Security: supported=" + std::to_wstring(state.supported) +
                  L", enabled=" + std::to_wstring(state.enabled) +
                  L", locked=" + std::to_wstring(state.locked) +
                  L", frozen=" + std::to_wstring(state.frozen) +
                  L", count-expired=" + std::to_wstring(state.countExpired) +
                  L", enhanced=" + std::to_wstring(state.enhancedEraseSupported) +
                  L", maximum-level=" + std::to_wstring(state.maximumSecurityLevel));
        }
        if (disk.controllerState.nvmeFormatScope.reported) {
            const auto& scope = disk.controllerState.nvmeFormatScope;
            Print(L"  NVMe namespaces: " + std::to_wstring(scope.namespaceCount));
            Print(L"  NVMe format scope: all-namespaces=" +
                  std::to_wstring(scope.formatAppliesToAllNamespaces) +
                  L", secure-erase-all=" +
                  std::to_wstring(scope.secureEraseAppliesToAllNamespaces) +
                  L", crypto-erase=" +
                  std::to_wstring(scope.cryptographicEraseSupported) +
                  L", NSID-FFFFFFFF=" +
                  std::to_wstring(scope.formatAllNamespacesIdentifierSupported));
        }
        if (disk.controllerState.nvmeSanitize.available) {
            const auto& state = disk.controllerState.nvmeSanitize;
            Print(L"  NVMe Sanitize status: " + ssdw::ToString(state.state));
            if (state.progressPercent.has_value()) {
                Print(L"  Device-reported progress: " +
                      ssdw::FormatDecimal(*state.progressPercent, 2) + L"%");
            }
        }
        for (const auto& diagnostic : disk.diagnostics) {
            Print(L"  Diagnostic: " + diagnostic);
        }
    }

    Print(L"");
    Print(L"Log: " + logger.Path().wstring());
    return 0;
}
