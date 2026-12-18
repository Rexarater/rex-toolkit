#pragma once
#include <windows.h>
#include <commctrl.h>

namespace rex::ui
{
inline LRESULT CALLBACK DialogButtonProc(HWND button, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR reference)
{
    auto& hovered = *reinterpret_cast<HWND*>(reference);
    // The dialog manager changes default-button styles on focus transitions.
    // Keep all buttons owner-drawn while retaining Enter/Space behavior.
    if (message == BM_SETSTYLE) return 0;
    if (message == WM_GETDLGCODE)
        return DLGC_BUTTON | (GetDlgCtrlID(button) == IDOK ? DLGC_DEFPUSHBUTTON : DLGC_UNDEFPUSHBUTTON);
    if (message == WM_MOUSEMOVE && hovered != button)
    {
        hovered = button;
        TRACKMOUSEEVENT track { sizeof(track), TME_LEAVE, button, 0 };
        TrackMouseEvent(&track);
        InvalidateRect(button, nullptr, FALSE);
    }
    if (message == WM_MOUSELEAVE)
    {
        if (hovered == button) hovered = nullptr;
        InvalidateRect(button, nullptr, FALSE);
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(button, DialogButtonProc, 1);
    return DefSubclassProc(button, message, wParam, lParam);
}

inline void TrackDialogButton(HWND button, HWND& hovered)
{
    SetWindowSubclass(button, DialogButtonProc, 1, reinterpret_cast<DWORD_PTR>(&hovered));
}
}
