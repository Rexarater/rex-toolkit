#pragma once
#include <windows.h>
#include <commctrl.h>

namespace rex::settings
{
// These buttons provide names, bounds, keyboard focus and activation to Windows.
// The settings workspace draws every visible pixel in its own back buffer.
inline LRESULT CALLBACK SettingsButtonProc(HWND button, UINT msg, WPARAM key, LPARAM data, UINT_PTR, DWORD_PTR)
{
    switch (msg)
    {
    case WM_SETTEXT:
        // BUTTON can erase its old caption synchronously, outside WM_PAINT.
        // Store the accessible name without invoking the native button painter.
        return DefWindowProcW(button, msg, key, data);
    case WM_PAINT:
        ValidateRect(button, nullptr);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PRINT:
    case WM_PRINTCLIENT:
    case WM_NCPAINT:
        return 0;
    case WM_KEYDOWN:
        if (key == VK_TAB || key == VK_UP || key == VK_DOWN || key == VK_LEFT || key == VK_RIGHT || key == VK_ESCAPE ||
            key == VK_RETURN || key == VK_SPACE || key == VK_NEXT || key == VK_PRIOR ||
            key == VK_HOME || key == VK_END)
            return SendMessageW(GetParent(button), msg, key, data);
        break;
    case WM_CHAR:
    case WM_KEYUP:
        return 0;
    }
    return DefSubclassProc(button, msg, key, data);
}

inline HWND CreateSettingsButton(HWND parent, HINSTANCE instance, UINT_PTR id)
{
    HWND button = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,
        0, 0, 0, 0, parent, reinterpret_cast<HMENU>(id), instance, nullptr);
    if (!button) return nullptr;

    // Keep hit testing and WS_CLIPCHILDREN from cutting holes in the host.
    HRGN empty = CreateRectRgn(0, 0, 0, 0);
    if (!empty || !SetWindowSubclass(button, SettingsButtonProc, 1, 0) ||
        !SetWindowRgn(button, empty, FALSE))
    {
        if (empty) DeleteObject(empty);
        DestroyWindow(button);
        return nullptr;
    }
    return button;
}
}
