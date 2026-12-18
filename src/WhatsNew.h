#pragma once
#include "UiComponents.h"
#include <string>

struct ReleaseNotes;

namespace rex::updates
{
bool IsUpgrade(const std::wstring& previous, const std::wstring& installed);
bool ShowWhatsNew(HWND owner, HINSTANCE instance, const ui::Palette& palette,
    const std::wstring& previous, const std::wstring& installed);
std::wstring PlainReleaseNotes(const ReleaseNotes& notes);
bool ShowReleaseNotes(HWND owner, HINSTANCE instance, const ui::Palette& palette,
    const std::wstring& version, bool installed, const ReleaseNotes& notes,
    bool (*copy)(HWND, const std::wstring&));
}
