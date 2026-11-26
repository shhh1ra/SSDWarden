#include "app/EraseDialog.h"
#include "app/UiTheme.h"

#include "common/Text.h"
#include "erase/ErasePolicy.h"
#include "logging/Logger.h"

#include <array>
#include <algorithm>
#include <vector>

namespace ssdw {
namespace {
constexpr int kMethod = 2101;
constexpr int kConfirmation = 2102;
constexpr int kPassword = 2103;
constexpr int kPasswordSaved = 2104;
constexpr int kSecurityNote = 2105;

struct DialogState {
    struct Control { HWND window; int x, y, width, height; };
    const DeviceSnapshot& disk;
    EraseRequest& request;
    Logger& logger;
    std::vector<EraseMethod> methods;
    ui::Theme theme{};
    std::vector<Control> controls{};
};

void LayoutConfirmation(HWND window, const DialogState& state) {
    RECT client{}; GetClientRect(window, &client);
    const int designHeight = state.theme.S(548);
    const int height = std::min(client.bottom, static_cast<LONG>(designHeight));
    for (const auto& control : state.controls) {
        MoveWindow(control.window, state.theme.S(control.x), MulDiv(state.theme.S(control.y), height, designHeight),
            state.theme.S(control.width), MulDiv(state.theme.S(control.height), height, designHeight), TRUE);
    }
}

std::optional<EraseMethod> SelectedMethod(HWND window, const DialogState& state) {
    const auto index = SendDlgItemMessageW(window, kMethod, CB_GETCURSEL, 0, 0);
    if (index == CB_ERR || static_cast<std::size_t>(index) >= state.methods.size()) return {};
    return state.methods[static_cast<std::size_t>(index)];
}

void UpdateConfirmation(HWND window, const DialogState& state) {
    const auto method = SelectedMethod(window, state);
    const bool security = method && IsAtaSecurityErase(*method);
    for (int id : {kPassword, kPasswordSaved, kSecurityNote}) ShowWindow(GetDlgItem(window, id), security ? SW_SHOW : SW_HIDE);
    std::array<wchar_t, 64> confirmation{}, password{};
    GetDlgItemTextW(window, kConfirmation, confirmation.data(), static_cast<int>(confirmation.size()));
    GetDlgItemTextW(window, kPassword, password.data(), static_cast<int>(password.size()));
    const bool passwordOk = !security || (ValidRecoveryPassword(password.data()) &&
        IsDlgButtonChecked(window, kPasswordSaved) == BST_CHECKED);
    EnableWindow(GetDlgItem(window, IDOK), method && passwordOk && std::wstring_view(confirmation.data()) == L"ERASE");
    SecureZeroMemory(password.data(), sizeof(password));
}

INT_PTR CALLBACK DialogProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(window, DWLP_USER));
    if (message == WM_INITDIALOG) {
        state = reinterpret_cast<DialogState*>(lParam);
        SetWindowLongPtrW(window, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        state->theme.Initialize(window);
        state->theme.ClientSize(window, 660, 548);
        auto control = [&](const wchar_t* type, const wchar_t* text, DWORD style, int x, int y, int width, int height, int id) {
            const auto& theme = state->theme;
            if (id == IDCANCEL) x = 408;
            else if (id == IDOK) x = 528;
            else x += 8;
            if (width == 550) width = 612;
            HWND child = CreateWindowExW(type == std::wstring_view(L"EDIT") ? WS_EX_CLIENTEDGE : 0,
                type, text, WS_CHILD | WS_VISIBLE | style, theme.S(x), theme.S(y + 48), theme.S(width), theme.S(height), window,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
            theme.Apply(child);
            state->controls.push_back({child, x, y + 48, width, height});
            return child;
        };
        const auto& disk = state->disk;
        const std::wstring target = L"PhysicalDrive" + std::to_wstring(disk.diskNumber) + L"\r\n" + disk.identity.model +
            L"\r\nSerial: " + disk.identity.serial + L"\r\nCapacity: " + FormatCapacity(disk.identity.capacityBytes) +
            L" (" + std::to_wstring(disk.identity.capacityBytes) + L" bytes)";
        control(L"STATIC", target.c_str(), SS_LEFT, 16, 12, 550, 85, 0);
        control(L"STATIC", L"ALL DATA ON THIS PHYSICAL SSD WILL BE LOST.", SS_LEFT, 16, 102, 550, 23, 2106);
        control(L"STATIC", L"Hardware method:", SS_LEFT, 16, 132, 550, 20, 0);
        control(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, 16, 154, 550, 220, kMethod);
        constexpr std::array methods{
            EraseMethod::AtaSanitizeBlockErase, EraseMethod::AtaEnhancedSecurityErase,
            EraseMethod::AtaSecurityErase, EraseMethod::AtaSanitizeOverwrite,
            EraseMethod::AtaSanitizeCryptoScramble, EraseMethod::NvmeSanitizeBlockErase,
            EraseMethod::NvmeFormatSecureErase, EraseMethod::NvmeSanitizeOverwrite,
            EraseMethod::NvmeSanitizeCryptoErase};
        int preferred = -1;
        std::wstring availableMethodsLog;
        for (const auto method : methods) {
            if (MethodSupport(disk.eraseCapabilities, method) != SupportState::Supported) continue;
            const int index = static_cast<int>(state->methods.size());
            state->methods.push_back(method);
            SendDlgItemMessageW(window, kMethod, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(ToString(method).c_str()));
            if (!availableMethodsLog.empty()) availableMethodsLog += L", ";
            availableMethodsLog += ToString(method);
            if (disk.eraseCapabilities.recommended == method) preferred = index;
        }
        // Cryptographic sanitize is always an explicit selection, following
        // Parted Magic's per-drive method choice. Avoid defaulting to it.
        if (preferred >= 0) {
            const auto method = state->methods[static_cast<std::size_t>(preferred)];
            if (method == EraseMethod::AtaSanitizeCryptoScramble || method == EraseMethod::NvmeSanitizeCryptoErase)
                preferred = -1;
        }
        SendDlgItemMessageW(window, kMethod, CB_SETCURSEL, static_cast<WPARAM>(preferred), 0);
        state->logger.Write(L"[EraseDialog] Opened confirmation dialog for PhysicalDrive" +
            std::to_wstring(disk.diskNumber) + L" | availableMethods=[" +
            (availableMethodsLog.empty() ? L"<none>" : availableMethodsLog) + L"] | initialSelection=" +
            (preferred >= 0 ? ToString(state->methods[static_cast<std::size_t>(preferred)]) : L"<none / manual required>"));
        control(L"STATIC", L"Type ERASE exactly:", SS_LEFT, 16, 193, 550, 20, 0);
        control(L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 16, 215, 550, 26, kConfirmation);
        SendDlgItemMessageW(window, kConfirmation, EM_SETLIMITTEXT, 32, 0);
        control(L"STATIC", L"ATA recovery password (save it outside this SSD before starting):", SS_LEFT, 16, 255, 550, 22, kSecurityNote);
        control(L"EDIT", L"ssdw-erase", ES_AUTOHSCROLL | WS_TABSTOP, 16, 279, 550, 26, kPassword);
        SendDlgItemMessageW(window, kPassword, EM_SETLIMITTEXT, 32, 0);
        control(L"BUTTON", L"I saved this recovery password outside the target SSD", BS_AUTOCHECKBOX | WS_TABSTOP,
                16, 313, 550, 25, kPasswordSaved);
        control(L"STATIC", L"Keep power connected. Do not reboot or sleep during erasure.\r\n"
            L"NVMe Sanitize affects the controller. Format requires WinPE.\r\n"
            L"System/in-use volumes, changed identities and uncertain scope are blocked.", SS_LEFT, 16, 354, 550, 60, 0);
        control(L"BUTTON", L"Cancel", BS_DEFPUSHBUTTON | WS_TABSTOP, 336, 431, 110, 30, IDCANCEL);
        control(L"BUTTON", L"ERASE SSD", BS_PUSHBUTTON | WS_TABSTOP, 456, 431, 110, 30, IDOK);
        SendMessageW(window, DM_SETDEFID, IDCANCEL, 0);
        LayoutConfirmation(window, *state);
        UpdateConfirmation(window, *state);
        SetFocus(GetDlgItem(window, kConfirmation));
        return FALSE;
    }
    if (!state) return FALSE;
    if (message == WM_DPICHANGED) {
        state->theme.Initialize(window); state->theme.ApplyChildren(window);
        state->theme.ClientSize(window, 660, 548);
        LayoutConfirmation(window, *state);
        InvalidateRect(window, nullptr, TRUE); return TRUE;
    }
    if (message == WM_CTLCOLORSTATIC || message == WM_CTLCOLORDLG) {
        const auto dc = reinterpret_cast<HDC>(wParam);
        const auto brush = state->theme.ControlColor(dc);
        if (GetDlgCtrlID(reinterpret_cast<HWND>(lParam)) == 2106) SetTextColor(dc, ui::red);
        return reinterpret_cast<INT_PTR>(brush);
    }
    if (message == WM_CTLCOLOREDIT)
        return reinterpret_cast<INT_PTR>(state->theme.ControlColor(reinterpret_cast<HDC>(wParam), true));
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{}; const auto dc = BeginPaint(window, &paint);
        RECT bounds{}; GetClientRect(window, &bounds); ui::Fill(dc, bounds, ui::background);
        state->theme.Text(dc, state->theme.Rect(24, 14, 612, 28), L"Hardware erase · confirm target", state->theme.heading);
        EndPaint(window, &paint); return TRUE;
    }
    auto logCancelState = [&](const wchar_t* reason) {
        const auto method = SelectedMethod(window, *state);
        std::array<wchar_t, 64> confirmation{}, password{};
        GetDlgItemTextW(window, kConfirmation, confirmation.data(), static_cast<int>(confirmation.size()));
        GetDlgItemTextW(window, kPassword, password.data(), static_cast<int>(password.size()));
        const bool confirmMatch = std::wstring_view(confirmation.data()) == L"ERASE";
        const std::size_t confirmLen = std::wstring_view(confirmation.data()).size();
        const bool pwValid = ValidRecoveryPassword(password.data());
        const std::size_t pwLen = std::wstring_view(password.data()).size();
        const bool pwSaved = IsDlgButtonChecked(window, kPasswordSaved) == BST_CHECKED;
        SecureZeroMemory(password.data(), sizeof(password));
        state->logger.Write(std::wstring(L"[EraseDialog] Closed without starting (") + reason +
            L"): selectedMethod=" + (method ? ToString(*method) : L"<none>") +
            L", typedConfirmationLen=" + std::to_wstring(confirmLen) +
            L", exactEraseMatch=" + std::to_wstring(confirmMatch ? 1 : 0) +
            L", passwordLen=" + std::to_wstring(pwLen) +
            L", passwordValid=" + std::to_wstring(pwValid ? 1 : 0) +
            L", passwordSavedChecked=" + std::to_wstring(pwSaved ? 1 : 0) +
            L". No command submitted.");
    };
    if (message == WM_CLOSE) { logCancelState(L"WM_CLOSE"); EndDialog(window, IDCANCEL); return TRUE; }
    if (message != WM_COMMAND) return FALSE;
    const int id = LOWORD(wParam);
    if (id == IDCANCEL) { logCancelState(L"Cancel button"); EndDialog(window, IDCANCEL); return TRUE; }
    if (id == kMethod && HIWORD(wParam) == CBN_SELCHANGE) {
        SetDlgItemTextW(window, kConfirmation, L"");
        CheckDlgButton(window, kPasswordSaved, BST_UNCHECKED);
        const auto method = SelectedMethod(window, *state);
        state->logger.Write(L"[EraseDialog] User changed method selection to: " +
                            (method ? ToString(*method) : L"<none>"));
    }
    if (id == kPassword && HIWORD(wParam) == EN_CHANGE)
        CheckDlgButton(window, kPasswordSaved, BST_UNCHECKED);
    UpdateConfirmation(window, *state);
    if (id == IDOK && IsWindowEnabled(GetDlgItem(window, IDOK))) {
        const auto method = SelectedMethod(window, *state);
        if (!method) return TRUE;
        state->request.selected = state->disk;
        state->request.method = *method;
        state->request.confirmation = L"ERASE";
        if (IsAtaSecurityErase(*method)) {
            std::array<wchar_t, 33> password{};
            GetDlgItemTextW(window, kPassword, password.data(), static_cast<int>(password.size()));
            state->request.recoveryPassword = password.data();
            SecureZeroMemory(password.data(), sizeof(password));
            state->logger.Write(L"[EraseDialog] User confirmed ERASE SSD: PhysicalDrive" +
                std::to_wstring(state->disk.diskNumber) + L", method=" + ToString(*method) +
                L", ataRecoveryPasswordLen=" + std::to_wstring(state->request.recoveryPassword.size()) +
                L", savedCheckbox=1 (secret omitted)");
        } else {
            state->logger.Write(L"[EraseDialog] User confirmed ERASE SSD: PhysicalDrive" +
                std::to_wstring(state->disk.diskNumber) + L", method=" + ToString(*method));
        }
        SetDlgItemTextW(window, kPassword, L"");
        EndDialog(window, IDOK);
    }
    return TRUE;
}
}  // namespace

bool ConfirmErase(HWND owner, HINSTANCE instance, const DeviceSnapshot& disk, EraseRequest& request, Logger& logger) {
    if (!disk.supported || disk.removable || !disk.solidStateConfirmed || !disk.protocolIdentityConfirmed) {
        logger.Write(L"[EraseDialog] Blocked before opening dialog: disk is outside supported SSD erase scope (PhysicalDrive" +
                     std::to_wstring(disk.diskNumber) + L", supported=" + std::to_wstring(disk.supported) +
                     L", removable=" + std::to_wstring(disk.removable) + L").");
        return false;
    }
    // No default drive or operation is accepted implicitly; the modal dialog
    // owns a copy of the request only after literal ERASE confirmation.
    struct Template { DLGTEMPLATE dialog; WORD menu; WORD windowClass; wchar_t title[30]; } layout{};
    layout.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN | DS_MODALFRAME | DS_CENTER;
    layout.dialog.cx = 300;
    layout.dialog.cy = 280;
    // Child controls use physical pixel coordinates; size the dialog client
    // area explicitly in WM_INITDIALOG (font-independent).
    wcscpy_s(layout.title, L"Confirm hardware erase");
    DialogState state{disk, request, logger, {}, {}, {}};
    return DialogBoxIndirectParamW(instance, &layout.dialog, owner, DialogProcedure,
                                   reinterpret_cast<LPARAM>(&state)) == IDOK;
}
}  // namespace ssdw
