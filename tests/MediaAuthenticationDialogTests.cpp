// Exercise the real dialog procedure without showing a window or reading real profiles.
#include "../src/MediaAuthenticationDialog.cpp"
#include <gdiplus.h>
#include <fstream>
#include <iostream>

namespace
{
bool passed = true;
int scenario = 0;
HANDLE databaseLock = INVALID_HANDLE_VALUE;
std::filesystem::path syntheticProfile;
std::filesystem::path previewDirectory;

void Require(bool condition, const char* message)
{
    if (!condition) { std::cerr << "FAILED: " << message << '\n'; passed = false; }
}

void CheckLayout(HWND dialog, DialogState& state)
{
    RECT client {};
    GetClientRect(dialog, &client);
    Require(client.right == state.Dip(kWidth) && client.bottom == state.Dip(kHeight), "The popup must have no native title bar or frame reducing the themed content area.");
    HDC dc = GetDC(dialog);
    auto old = SelectObject(dc, state.bodyFont);
    for (const auto failure : { MediaAuthenticationError::None, MediaAuthenticationError::AgeRestricted,
        MediaAuthenticationError::CookiesLocked, MediaAuthenticationError::CookiesEncrypted, MediaAuthenticationError::CookiesMissing,
        MediaAuthenticationError::CookiesInvalid, MediaAuthenticationError::CookiesUnavailable })
    {
        for (bool checked : { false, true })
        {
            state.failure = failure;
            state.authentication.cookieExportFallbackChecked = checked;
            RECT text = state.Rect(40, 244, 540, 300);
            const int available = text.bottom - text.top;
            const auto message = StatusText(state);
            const int height = DrawTextW(dc, message.c_str(), -1, &text, DT_WORDBREAK | DT_CALCRECT | DT_NOPREFIX);
            Require(height <= available, "Each error explanation must fit at every tested DPI.");
        }
    }
    SelectObject(dc, state.buttonFont);
    for (HWND child = GetWindow(dialog, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
    {
        RECT bounds {};
        GetClientRect(child, &bounds);
        RECT position {};
        GetWindowRect(child, &position);
        MapWindowPoints(HWND_DESKTOP, dialog, reinterpret_cast<POINT*>(&position), 2);
        Require(position.left >= 0 && position.top >= 0 && position.right <= client.right && position.bottom <= client.bottom,
            "Every popup control must stay inside the painted panel.");
        Require((GetWindowLongPtrW(child, GWL_STYLE) & BS_TYPEMASK) == BS_OWNERDRAW, "Dialog focus/default handling must preserve themed buttons.");
        if (GetDlgCtrlID(child) == kCloseButton) continue;
        wchar_t label[128] {};
        GetWindowTextW(child, label, 128);
        SIZE size {};
        GetTextExtentPoint32W(dc, label, static_cast<int>(wcslen(label)), &size);
        Require(size.cx + state.Dip(16) <= bounds.right && size.cy < bounds.bottom, "Button labels must fit without clipping.");
    }
    SelectObject(dc, old);
    ReleaseDC(dialog, dc);
    state.failure = MediaAuthenticationError::None;
    state.authentication.cookieExportFallbackChecked = false;
}

void RenderPreview(HWND dialog, DialogState& state, const wchar_t* name)
{
    if (previewDirectory.empty()) return;
    HDC screen = GetDC(dialog);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, state.Dip(kWidth), state.Dip(kHeight));
    auto old = SelectObject(dc, bitmap);
    PaintDialog(dc, dialog, state);
    for (HWND child = GetWindow(dialog, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
    {
        if ((GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE) == 0) continue;
        RECT bounds {};
        GetWindowRect(child, &bounds);
        MapWindowPoints(HWND_DESKTOP, dialog, reinterpret_cast<POINT*>(&bounds), 2);
        SetViewportOrgEx(dc, bounds.left, bounds.top, nullptr);
        DRAWITEMSTRUCT item {};
        item.CtlType = ODT_BUTTON;
        item.CtlID = GetDlgCtrlID(child);
        item.hwndItem = child;
        item.hDC = dc;
        item.itemState = IsWindowEnabled(child) ? 0 : ODS_DISABLED;
        GetClientRect(child, &item.rcItem);
        AuthenticationDialogProc(dialog, WM_DRAWITEM, item.CtlID, reinterpret_cast<LPARAM>(&item));
    }
    SetViewportOrgEx(dc, 0, 0, nullptr);
    CLSID png { 0x557cf406, 0x1a04, 0x11d3, { 0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e } };
    {
        Gdiplus::Bitmap image(bitmap, nullptr);
        Require(image.Save((previewDirectory / name).c_str(), &png, nullptr) == Gdiplus::Ok, "Themed preview must save.");
    }
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(dialog, screen);
}

INT_PTR CALLBACK TestProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam)
{
    const auto result = AuthenticationDialogProc(dialog, message, wParam, lParam);
    if (message != WM_INITDIALOG) return result;
    auto& state = *reinterpret_cast<DialogState*>(lParam);
    Require(!state.waiting, "Opening a recovery popup must never auto-submit.");
    if (scenario == 0)
    {
        Require(!IsWindowEnabled(GetDlgItem(dialog, IDOK)), "No session may be used until the user chooses a browser.");
        for (UINT dpi : { 96U, 144U, 192U })
        {
            state.dpi = dpi;
            SetWindowPos(dialog, nullptr, 0, 0, state.Dip(kWidth), state.Dip(kHeight), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            LayoutDialog(dialog, state);
            CheckLayout(dialog, state);
        }
        state.dpi = 96;
        SetWindowPos(dialog, nullptr, 0, 0, kWidth, kHeight, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
        LayoutDialog(dialog, state);
        for (int index = 0; index < static_cast<int>(kBrowsers.size()); ++index)
        {
            AuthenticationDialogProc(dialog, WM_COMMAND, kFirstBrowserButton + index, 0);
            Require(state.authentication.browser == kBrowsers[index] && IsWindowEnabled(GetDlgItem(dialog, IDOK)), "Browser selection must enable the correct retry.");
            Require(state.authentication.browserProfile.empty(), "Choosing a browser must not read credentials or inspect a profile yet.");
        }
        AuthenticationDialogProc(dialog, WM_COMMAND, kFirstBrowserButton, 0);
        RenderPreview(dialog, state, L"age-restriction-themed-dark.png");
        AuthenticationDialogProc(dialog, WM_COMMAND, IDCANCEL, 0);
    }
    else if (scenario == 4)
    {
        AuthenticationDialogProc(dialog, WM_COMMAND, kFirstBrowserButton, 0);
        state.failure = MediaAuthenticationError::CookiesEncrypted;
        state.authentication.cookieExportFallbackChecked = true;
        UpdateDialog(dialog, state);
        AuthenticationDialogProc(dialog, WM_COMMAND, IDOK, 0);
        Require(NeedsCookieExport(state) && !state.waiting && state.authentication.cookiesFile.empty(),
            "Without an export, retry must explain the missing export instead of repeating browser decryption.");
        std::filesystem::create_directories(state.exportSearchFolder);
        const auto exportFile = state.exportSearchFolder / L"youtube.com_cookies.txt";
        std::ofstream(exportFile) << "# Netscape HTTP Cookie File\n.youtube.com\tTRUE\t/\tTRUE\t4102444800\tSAPISID\tfake\n"
            ".youtube.com\tTRUE\t/\tTRUE\t4102444800\tLOGIN_INFO\tfake\n";
        AuthenticationDialogProc(dialog, WM_COMMAND, IDOK, 0);
        Require(state.authentication.cookiesFile == exportFile && state.failure == MediaAuthenticationError::None,
            "Find export and retry must locate a newly exported file without a file picker.");
    }
    else
    {
        AuthenticationDialogProc(dialog, WM_COMMAND, kFirstBrowserButton, 0);
        state.authentication.browserProfile = syntheticProfile;
        AuthenticationDialogProc(dialog, WM_COMMAND, IDOK, 0);
        Require(state.waiting && state.failure == MediaAuthenticationError::CookiesLocked && !IsWindowEnabled(GetDlgItem(dialog, IDOK)),
            "A locked browser must stay in the popup and wait without duplicate submissions.");
        if (scenario == 1)
        {
            RenderPreview(dialog, state, L"age-restriction-waiting.png");
            AuthenticationDialogProc(dialog, WM_COMMAND, IDCANCEL, 0);
            Require(!state.waiting, "Cancel must stop automatic continuation.");
        }
        if (scenario == 2)
        {
            CloseHandle(databaseLock);
            databaseLock = INVALID_HANDLE_VALUE;
            AuthenticationDialogProc(dialog, WM_TIMER, kWaitTimer, 0);
            Require(!state.waiting && state.failure == MediaAuthenticationError::None, "Releasing the browser lock must complete the consented retry exactly once.");
        }
        if (scenario == 3)
        {
            AuthenticationDialogProc(dialog, WM_COMMAND, kFirstBrowserButton + 2, 0);
            Require(!state.waiting && state.authentication.browser == MediaBrowserSession::Firefox && state.authentication.browserProfile.empty(),
                "Switching browsers must cancel waiting and discard the old profile.");
            AuthenticationDialogProc(dialog, WM_TIMER, kWaitTimer, 0);
            Require(state.failure == MediaAuthenticationError::None, "An old timer must not inspect the newly selected browser.");
            state.authentication.browser = MediaBrowserSession::Chrome;
            state.failure = MediaAuthenticationError::CookiesEncrypted;
            state.authentication.cookieExportFallbackChecked = true;
            UpdateDialog(dialog, state);
            RenderPreview(dialog, state, L"age-restriction-themed-light.png");
            AuthenticationDialogProc(dialog, WM_CLOSE, 0, 0);
        }
    }
    return TRUE;
}
}

int wmain(int argc, wchar_t** argv)
{
    if (argc == 2) previewDirectory = argv[1];
    Gdiplus::GdiplusStartupInput input;
    ULONG_PTR token = 0;
    Gdiplus::GdiplusStartup(&token, &input, nullptr);
    const auto root = std::filesystem::temp_directory_path() / (L"RexMediaDialogTest-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64()));
    syntheticProfile = root / L"Default";
    const auto database = syntheticProfile / L"Network" / L"Cookies";
    std::filesystem::create_directories(database.parent_path());
    std::ofstream(database) << "Synthetic test file. Not a real cookie database.";
    for (scenario = 0; scenario < 5; ++scenario)
    {
        if (scenario > 0 && scenario < 4)
        {
            databaseLock = CreateFileW(database.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            Require(databaseLock != INVALID_HANDLE_VALUE, "Synthetic cookie database must lock.");
        }
        DialogState state;
        state.exportSearchFolder = root / L"Synthetic Downloads";
        state.authentication.approvedUrl = L"https://www.youtube.com/watch?v=synthetic";
        state.palette.pageBackground = RGB(10, 11, 13);
        state.palette.buttonBackground = RGB(28, 27, 27);
        state.palette.accent = RGB(229, 45, 48);
        state.palette.accentSoft = RGB(127, 12, 15);
        if (scenario == 3)
        {
            state.palette.light = true;
            state.palette.pageBackground = RGB(246, 247, 249);
            state.palette.buttonBackground = RGB(255, 255, 255);
            state.palette.textPrimary = RGB(25, 29, 35);
            state.palette.textSecondary = RGB(75, 82, 92);
            state.palette.border = RGB(193, 199, 208);
            state.palette.accentSoft = RGB(218, 231, 253);
            state.palette.accent = RGB(43, 94, 190);
        }
        const auto result = DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_MEDIA_AUTH), nullptr,
            TestProc, reinterpret_cast<LPARAM>(&state));
        Require(result == (scenario == 2 || scenario == 4 ? IDOK : IDCANCEL), "Only an explicitly approved, unlocked session or valid export may return a retry.");
        if (databaseLock != INVALID_HANDLE_VALUE) CloseHandle(databaseLock);
        databaseLock = INVALID_HANDLE_VALUE;
    }
    std::filesystem::remove_all(root);
    Gdiplus::GdiplusShutdown(token);
    if (passed) std::cout << "Themed dialog, DPI layout, lock/resume, cancellation, and browser switching passed.\n";
    return passed ? 0 : 1;
}
