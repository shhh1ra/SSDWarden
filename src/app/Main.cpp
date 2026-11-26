#include "app/MainWindow.h"

#include "common/Text.h"
#include "endurance/EnduranceDatabase.h"
#include "logging/Logger.h"

#include <windows.h>
#include <commctrl.h>

#include <filesystem>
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

}  // namespace

int APIENTRY wWinMain(HINSTANCE instance, HINSTANCE, wchar_t*, const int showCommand) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    if (!IsAdministrator()) {
        MessageBoxW(nullptr, L"SSDWarden requires administrator rights to inspect physical drives.",
                    L"SSDWarden", MB_OK | MB_ICONERROR);
        return 2;
    }

    ssdw::Logger logger;
    std::wstring logError;
    if (!logger.Open(logError)) {
        MessageBoxW(nullptr, logError.c_str(), L"SSDWarden log error", MB_OK | MB_ICONWARNING);
    }

    ssdw::EnduranceDatabase database;
    std::wstring databaseError;
    const auto databasePath = ExecutableDirectory() / L"data" / L"endurance.db";
    if (!database.Load(databasePath, databaseError)) {
        logger.Write(L"Endurance database unavailable: " + databaseError);
    } else {
        logger.Write(L"Endurance database loaded: " + std::to_wstring(database.Entries().size()) +
                     L" record(s).");
    }

    ssdw::MainWindow mainWindow(instance, database, logger);
    if (!mainWindow.Create(showCommand)) {
        const std::wstring error = L"Cannot create the main window: " +
                                   ssdw::FormatWindowsError(GetLastError());
        logger.Write(error);
        MessageBoxW(nullptr, error.c_str(), L"SSDWarden", MB_OK | MB_ICONERROR);
        return 3;
    }

    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(mainWindow.Handle(), &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return static_cast<int>(message.wParam);
}
