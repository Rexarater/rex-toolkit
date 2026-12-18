#include "MediaAuthenticationDialog.h"
#include "DialogButton.h"
#include "MediaBrowserProfiles.h"
#include "MediaCookieExport.h"
#include "resource.h"

#include <commctrl.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <windowsx.h>
#include <shellapi.h>
#include <algorithm>
#include <array>
#include <chrono>

namespace
{
constexpr int kCloseButton = 3010;
constexpr int kExportHelpButton = 3011;
constexpr int kFirstBrowserButton = 3020;
constexpr UINT_PTR kWaitTimer = 1;
constexpr int kWidth = 580;
constexpr int kHeight = 422;
constexpr std::array<MediaBrowserSession, 4> kBrowsers {
    MediaBrowserSession::Chrome, MediaBrowserSession::Edge, MediaBrowserSession::Firefox, MediaBrowserSession::Brave
};

struct DialogState
{
    MediaAuthentication authentication;
    rex::ui::Palette palette;
    MediaAuthenticationError failure = MediaAuthenticationError::None;
    std::filesystem::path exportSearchFolder;
    UINT dpi = 96;
    HFONT titleFont = nullptr;
    HFONT bodyFont = nullptr;
    HFONT buttonFont = nullptr;
    bool waiting = false;
    HWND hovered = nullptr;

    int Dip(int value) const { return MulDiv(value, static_cast<int>(dpi), 96); }
    RECT Rect(int left, int top, int right, int bottom) const { return { Dip(left), Dip(top), Dip(right), Dip(bottom) }; }
    ~DialogState()
    {
        if (titleFont) DeleteObject(titleFont);
        if (bodyFont) DeleteObject(bodyFont);
        if (buttonFont) DeleteObject(buttonFont);
    }
};

void Text(HDC dc, RECT rect, const std::wstring& text, HFONT font, COLORREF color, UINT flags = DT_LEFT | DT_WORDBREAK)
{
    const auto old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rect, flags | DT_NOPREFIX);
    SelectObject(dc, old);
}

void Fill(HDC dc, const RECT& rect, COLORREF color)
{
    const auto brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

bool NeedsCookieExport(const DialogState& state)
{
    return !state.waiting && state.authentication.cookieExportFallbackChecked && state.authentication.cookiesFile.empty() &&
        (state.failure == MediaAuthenticationError::CookiesEncrypted || state.failure == MediaAuthenticationError::CookiesMissing ||
         state.failure == MediaAuthenticationError::CookiesUnavailable);
}

std::wstring StatusTitle(const DialogState& state)
{
    if (NeedsCookieExport(state)) return L"Cookie export needed";
    if (state.waiting) return L"Waiting for " + MediaBrowserLabel(state.authentication.browser);
    switch (state.failure)
    {
    case MediaAuthenticationError::CookiesLocked: return L"Sign-in data is in use";
    case MediaAuthenticationError::CookiesMissing: return L"Sign-in data not found";
    case MediaAuthenticationError::CookiesEncrypted: return L"Browser encryption blocked access";
    case MediaAuthenticationError::CookiesInvalid: return L"Unsupported cookies file";
    case MediaAuthenticationError::CookiesUnavailable: return L"Unable to read sign-in data";
    case MediaAuthenticationError::AgeRestricted: return L"This session could not access the video";
    default: return state.authentication.cookiesFile.empty() ? L"Automatic browser setup" : L"Cookies file selected";
    }
}

std::wstring StatusText(const DialogState& state)
{
    if (NeedsCookieExport(state))
        return L"No usable export was found in Downloads. Export this site's signed-in cookies there once, then choose Find export and retry.";
    if (state.waiting)
        return L"Close " + MediaBrowserLabel(state.authentication.browser) + L"'s windows and background processes. Rex's Toolkit will continue automatically when its sign-in data is available.";
    if (state.failure != MediaAuthenticationError::None)
        return MediaAuthenticationFailureMessage(state.failure, true, state.authentication.browser);
    if (!state.authentication.cookiesFile.empty())
        return L"The selected file will be used for this video. It may be refreshed when used.";
    return L"Rex's Toolkit finds your browser profile automatically. If access is blocked, it also checks Downloads for an exported cookies file for this site.";
}

void PaintDialog(HDC dc, HWND dialog, const DialogState& state)
{
    RECT client {};
    GetClientRect(dialog, &client);
    Fill(dc, client, state.palette.pageBackground);
    const auto pen = CreatePen(PS_SOLID, state.Dip(1), state.palette.border);
    const auto oldPen = SelectObject(dc, pen);
    const auto oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    RoundRect(dc, 0, 0, client.right, client.bottom, state.Dip(24), state.Dip(24));
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(pen);
    Text(dc, state.Rect(24, 22, 516, 56), L"Age-restricted video", state.titleFont, state.palette.textPrimary);
    Text(dc, state.Rect(24, 66, 556, 106), L"Use a browser where this video already plays while you're signed in.",
        state.bodyFont, state.palette.textSecondary);
    Text(dc, state.Rect(24, 116, 556, 139), L"Choose your browser", state.buttonFont, state.palette.textPrimary);
    const auto box = state.Rect(24, 204, 556, 308);
    const bool problem = state.failure != MediaAuthenticationError::None;
    const COLORREF tint = problem ? state.palette.dangerAccent : state.palette.accent;
    Fill(dc, box, rex::ui::BlendColor(state.palette.pageBackground, tint, state.palette.light ? 7 : 10));
    Fill(dc, state.Rect(24, 204, 27, 308), tint);
    Text(dc, state.Rect(40, 216, 540, 240), StatusTitle(state), state.buttonFont, state.palette.textPrimary);
    Text(dc, state.Rect(40, 244, 540, 300), StatusText(state), state.bodyFont, state.palette.textSecondary);
    Text(dc, state.Rect(24, 326, NeedsCookieExport(state) ? 386 : 556, 352),
        NeedsCookieExport(state) ? L"Used only for this video." : L"Only for this video. Your browser choice is not saved.",
        state.bodyFont, state.palette.textSecondary);
}

void LayoutDialog(HWND dialog, DialogState& state)
{
    for (auto* font : { &state.titleFont, &state.bodyFont, &state.buttonFont })
        if (*font) DeleteObject(*font);
    const auto font = [&](int size, int weight) {
        return CreateFontW(-MulDiv(size, static_cast<int>(state.dpi), 72), 0, 0, 0, weight, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    };
    state.titleFont = font(17, FW_SEMIBOLD);
    state.bodyFont = font(11, FW_NORMAL);
    state.buttonFont = font(11, FW_SEMIBOLD);
    const auto place = [&](int id, int left, int top, int width, int height) {
        HWND control = GetDlgItem(dialog, id);
        SetWindowPos(control, nullptr, state.Dip(left), state.Dip(top), state.Dip(width), state.Dip(height), SWP_NOZORDER | SWP_NOACTIVATE);
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(state.buttonFont), TRUE);
    };
    place(kCloseButton, 524, 20, 32, 32);
    place(kExportHelpButton, 394, 322, 162, 30);
    for (int index = 0; index < static_cast<int>(kBrowsers.size()); ++index)
        place(kFirstBrowserButton + index, 24 + index * 135, 148, 127, 40);
    place(IDC_MEDIA_AUTH_FILE, 24, 366, 180, 36);
    place(IDCANCEL, 258, 366, 96, 36);
    place(IDOK, 364, 366, 192, 36);
    SetWindowRgn(dialog, CreateRoundRectRgn(0, 0, state.Dip(kWidth) + 1, state.Dip(kHeight) + 1, state.Dip(24), state.Dip(24)), TRUE);
}

void UpdateDialog(HWND dialog, DialogState& state)
{
    EnableWindow(GetDlgItem(dialog, IDOK), !state.waiting && state.authentication.AppliesTo(state.authentication.approvedUrl));
    SetDlgItemTextW(dialog, IDOK, state.waiting ? L"Waiting for browser..." : NeedsCookieExport(state) ? L"Find export and retry" : L"Use session and retry");
    ShowWindow(GetDlgItem(dialog, kExportHelpButton), NeedsCookieExport(state) ? SW_SHOW : SW_HIDE);
    InvalidateRect(dialog, nullptr, FALSE);
    for (HWND child = GetWindow(dialog, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT))
        InvalidateRect(child, nullptr, FALSE);
}

void StopWaiting(HWND dialog, DialogState& state)
{
    KillTimer(dialog, kWaitTimer);
    state.waiting = false;
}

void TrySession(HWND dialog, DialogState& state, bool automatic)
{
    if (!state.authentication.AppliesTo(state.authentication.approvedUrl)) return;
    const bool findExportOnly = NeedsCookieExport(state);
    if (!automatic) state.authentication.cookieExportFallbackChecked = false;
    if (!findExportOnly) state.failure = PrepareMediaBrowserSession(state.authentication);
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    if (!automatic && TryUseMediaCookieExport(state.authentication, state.failure, state.exportSearchFolder, now))
        state.failure = MediaAuthenticationError::None;
    if (state.failure == MediaAuthenticationError::None)
    {
        StopWaiting(dialog, state);
        EndDialog(dialog, IDOK);
        return;
    }
    if (state.failure == MediaAuthenticationError::CookiesLocked && state.authentication.cookiesFile.empty())
        state.waiting = SetTimer(dialog, kWaitTimer, 1000, nullptr) != 0;
    else StopWaiting(dialog, state);
    // Timer checks only open/close a file handle and never start repeated downloads.
    if (!automatic || !state.waiting) UpdateDialog(dialog, state);
}

INT_PTR CALLBACK AuthenticationDialogProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* state = reinterpret_cast<DialogState*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG)
    {
        state = reinterpret_cast<DialogState*>(lParam);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        SetWindowLongPtrW(dialog, GWL_STYLE, GetWindowLongPtrW(dialog, GWL_STYLE) & ~(WS_CAPTION | WS_BORDER | DS_MODALFRAME));
        SetWindowLongPtrW(dialog, GWL_EXSTYLE, GetWindowLongPtrW(dialog, GWL_EXSTYLE) & ~WS_EX_DLGMODALFRAME);
        SetWindowTextW(dialog, L"Age-restricted video");
        state->dpi = GetDpiForWindow(GetParent(dialog));
        if (!state->dpi) state->dpi = 96;
        const auto button = [&](int id, const wchar_t* label) {
            HWND control = CreateWindowExW(0, L"BUTTON", label, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                0, 0, 0, 0, dialog, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
            rex::ui::TrackDialogButton(control, state->hovered);
        };
        for (int index = 0; index < static_cast<int>(kBrowsers.size()); ++index)
            button(kFirstBrowserButton + index, MediaBrowserLabel(kBrowsers[index]).c_str());
        button(IDC_MEDIA_AUTH_FILE, L"Use a cookies file...");
        button(IDCANCEL, L"Cancel");
        button(IDOK, L"Use session and retry");
        button(kCloseButton, L"Close");
        button(kExportHelpButton, L"Export instructions");
        SendMessageW(dialog, DM_SETDEFID, IDOK, 0);
        RECT ownerRect {};
        GetWindowRect(GetParent(dialog), &ownerRect);
        MONITORINFO monitor { sizeof(monitor) };
        GetMonitorInfoW(MonitorFromWindow(GetParent(dialog), MONITOR_DEFAULTTONEAREST), &monitor);
        const int width = state->Dip(kWidth);
        const int height = state->Dip(kHeight);
        const int x = std::clamp(static_cast<int>((ownerRect.left + ownerRect.right - width) / 2),
            static_cast<int>(monitor.rcWork.left), std::max(static_cast<int>(monitor.rcWork.left), static_cast<int>(monitor.rcWork.right) - width));
        const int y = std::clamp(static_cast<int>((ownerRect.top + ownerRect.bottom - height) / 2),
            static_cast<int>(monitor.rcWork.top), std::max(static_cast<int>(monitor.rcWork.top), static_cast<int>(monitor.rcWork.bottom) - height));
        SetWindowPos(dialog, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        LayoutDialog(dialog, *state);
        const BOOL dark = !state->palette.light;
        DwmSetWindowAttribute(dialog, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        UpdateDialog(dialog, *state);
        SetFocus(GetDlgItem(dialog, kFirstBrowserButton));
        return FALSE;
    }
    if (!state) return FALSE;
    switch (message)
    {
    case WM_ERASEBKGND: return TRUE;
    case WM_PAINT:
    {
        PAINTSTRUCT paint {};
        HDC dc = BeginPaint(dialog, &paint);
        PaintDialog(dc, dialog, *state);
        EndPaint(dialog, &paint);
        return TRUE;
    }
    case WM_PRINTCLIENT:
        PaintDialog(reinterpret_cast<HDC>(wParam), dialog, *state);
        return TRUE;
    case WM_DRAWITEM:
    {
        const auto* item = reinterpret_cast<DRAWITEMSTRUCT*>(lParam);
        if (!item || item->CtlType != ODT_BUTTON) return FALSE;
        Fill(item->hDC, item->rcItem, state->palette.pageBackground);
        const int id = static_cast<int>(item->CtlID);
        const bool ghost = id == kCloseButton || id == IDC_MEDIA_AUTH_FILE || id == kExportHelpButton;
        const bool hovered = state->hovered == item->hwndItem;
        const bool enabled = (item->itemState & ODS_DISABLED) == 0;
        wchar_t label[128] {};
        GetWindowTextW(item->hwndItem, label, 128);
        if (ghost)
        {
            Text(item->hDC, item->rcItem, id == kCloseButton ? L"\u00d7" : label,
                id == kCloseButton ? state->titleFont : state->bodyFont,
                hovered ? state->palette.textPrimary : state->palette.textSecondary, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        else
        {
            rex::ui::ControlState control;
            control.enabled = enabled;
            control.hovered = hovered;
            control.pressed = (item->itemState & ODS_SELECTED) != 0;
            const int index = id - kFirstBrowserButton;
            control.active = index >= 0 && index < static_cast<int>(kBrowsers.size()) && state->authentication.browser == kBrowsers[index];
            rex::ui::ButtonOptions options;
            options.role = id == IDOK ? rex::ui::ButtonRole::Primary : rex::ui::ButtonRole::Neutral;
            rex::ui::PaintButton(item->hDC, item->rcItem, label, state->buttonFont, state->dpi, state->palette, control, options);
        }
        if ((item->itemState & ODS_FOCUS) != 0 && (item->itemState & ODS_NOFOCUSRECT) == 0)
        {
            RECT focus = item->rcItem;
            InflateRect(&focus, -state->Dip(4), -state->Dip(4));
            DrawFocusRect(item->hDC, &focus);
        }
        return TRUE;
    }
    case WM_DPICHANGED:
    {
        state->dpi = HIWORD(wParam);
        const auto* rect = reinterpret_cast<RECT*>(lParam);
        SetWindowPos(dialog, nullptr, rect->left, rect->top, state->Dip(kWidth), state->Dip(kHeight), SWP_NOZORDER | SWP_NOACTIVATE);
        LayoutDialog(dialog, *state);
        UpdateDialog(dialog, *state);
        return TRUE;
    }
    case WM_LBUTTONDOWN:
        if (GET_Y_LPARAM(lParam) < state->Dip(58))
        {
            ReleaseCapture();
            SendMessageW(dialog, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        }
        return TRUE;
    case WM_TIMER:
        if (wParam == kWaitTimer && state->waiting) TrySession(dialog, *state, true);
        return TRUE;
    case WM_CLOSE:
        StopWaiting(dialog, *state);
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    case WM_DESTROY:
        StopWaiting(dialog, *state);
        return TRUE;
    case WM_COMMAND: break;
    default: return FALSE;
    }
    const int id = LOWORD(wParam);
    if (id == IDCANCEL || id == kCloseButton)
    {
        StopWaiting(dialog, *state);
        EndDialog(dialog, IDCANCEL);
        return TRUE;
    }
    const int index = id - kFirstBrowserButton;
    if (index >= 0 && index < static_cast<int>(kBrowsers.size()))
    {
        StopWaiting(dialog, *state);
        state->authentication.browser = kBrowsers[index];
        state->authentication.browserProfile.clear();
        state->authentication.cookiesFile.clear();
        state->authentication.cookieExportFallbackChecked = false;
        state->failure = MediaAuthenticationError::None;
        UpdateDialog(dialog, *state);
        return TRUE;
    }
    if (id == kExportHelpButton)
    {
        const auto host = MediaUrlHost(state->authentication.approvedUrl);
        const wchar_t* help = host.find(L"soundcloud.com") != std::wstring::npos
            ? L"https://github.com/yt-dlp/yt-dlp/wiki/FAQ#how-do-i-pass-cookies-to-yt-dlp"
            : L"https://github.com/yt-dlp/yt-dlp/wiki/Extractors#exporting-youtube-cookies";
        ShellExecuteW(dialog, L"open", help, nullptr, nullptr, SW_SHOWNORMAL);
        return TRUE;
    }
    if (id == IDC_MEDIA_AUTH_FILE)
    {
        // Pause waiting before a nested picker so it cannot accept in the background.
        StopWaiting(dialog, *state);
        UpdateDialog(dialog, *state);
        std::array<wchar_t, 32768> file {};
        OPENFILENAMEW picker {};
        picker.lStructSize = sizeof(picker);
        picker.hwndOwner = dialog;
        picker.lpstrFilter = L"Cookies text files (*.txt)\0*.txt\0All files\0*.*\0";
        picker.lpstrFile = file.data();
        picker.nMaxFile = static_cast<DWORD>(file.size());
        picker.lpstrTitle = L"Choose a Netscape-format cookies.txt file";
        picker.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (GetOpenFileNameW(&picker))
        {
            state->authentication.browser = MediaBrowserSession::None;
            state->authentication.browserProfile.clear();
            state->authentication.cookiesFile = file.data();
            state->authentication.cookieExportFallbackChecked = false;
            state->failure = MediaAuthenticationError::None;
            UpdateDialog(dialog, *state);
        }
        return TRUE;
    }
    if (id == IDOK && !state->waiting && IsWindowEnabled(GetDlgItem(dialog, IDOK)))
    {
        TrySession(dialog, *state, false);
        return TRUE;
    }
    return FALSE;
}
}

std::optional<MediaAuthentication> ShowMediaAuthenticationDialog(
    HWND owner, HINSTANCE instance, const std::wstring& url, const rex::ui::Palette& palette,
    const MediaAuthentication& previous, MediaAuthenticationError failure)
{
    DialogState state;
    state.palette = palette;
    state.exportSearchFolder = MediaCookieDownloadsFolder();
    if (previous.AppliesTo(url))
    {
        state.authentication = previous;
        state.failure = failure;
    }
    state.authentication.approvedUrl = url;
    if (DialogBoxParamW(instance, MAKEINTRESOURCEW(IDD_MEDIA_AUTH), owner, AuthenticationDialogProc,
        reinterpret_cast<LPARAM>(&state)) != IDOK) return std::nullopt;
    return state.authentication;
}
