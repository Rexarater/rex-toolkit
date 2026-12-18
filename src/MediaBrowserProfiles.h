#pragma once

#include "MediaAuthentication.h"
#include <optional>

// Discovery reads profile paths and file metadata, never cookie values.
std::optional<std::filesystem::path> FindMediaBrowserProfile(
    MediaBrowserSession browser,
    const std::filesystem::path& localAppData,
    const std::filesystem::path& roamingAppData);
MediaAuthenticationError CheckMediaCookieFileAccess(const std::filesystem::path& path);
MediaAuthenticationError PrepareMediaBrowserSession(
    MediaAuthentication& authentication,
    const std::filesystem::path& localAppData,
    const std::filesystem::path& roamingAppData);
MediaAuthenticationError PrepareMediaBrowserSession(MediaAuthentication& authentication);
