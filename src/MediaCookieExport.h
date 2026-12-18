#pragma once

#include "MediaAuthentication.h"
#include <cstdint>
#include <optional>

// Search only cookie-named text exports directly in the supplied Downloads folder.
// Browser databases, unrelated files, nested folders, and reparse points are excluded.
std::optional<std::filesystem::path> FindMediaCookieExport(
    const std::wstring& url, const std::filesystem::path& downloads, std::int64_t now);
std::filesystem::path MediaCookieDownloadsFolder();
bool TryUseMediaCookieExport(
    MediaAuthentication& authentication, MediaAuthenticationError failure,
    const std::filesystem::path& downloads, std::int64_t now);
bool TryUseMediaCookieExport(MediaAuthentication& authentication, MediaAuthenticationError failure);
