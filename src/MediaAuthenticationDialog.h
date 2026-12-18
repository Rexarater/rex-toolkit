#pragma once

#include "MediaAuthentication.h"
#include "UiComponents.h"
#include <windows.h>
#include <optional>

std::optional<MediaAuthentication> ShowMediaAuthenticationDialog(
    HWND owner, HINSTANCE instance, const std::wstring& url,
    const rex::ui::Palette& palette,
    const MediaAuthentication& previous = {},
    MediaAuthenticationError failure = MediaAuthenticationError::None);
