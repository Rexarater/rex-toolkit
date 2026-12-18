#pragma once

#include <filesystem>
#include <string>
#include <vector>

enum class MediaBrowserSession { None, Firefox, Chrome, Edge, Brave };
enum class MediaAuthenticationError
{
    None, AgeRestricted, CookiesLocked, CookiesMissing, CookiesEncrypted, CookiesInvalid, CookiesUnavailable
};

// Consent is scoped to one exact URL and is never part of saved app settings.
struct MediaAuthentication
{
    MediaBrowserSession browser = MediaBrowserSession::None;
    std::filesystem::path cookiesFile;
    std::filesystem::path browserProfile;
    std::wstring approvedUrl;
    bool cookieExportFallbackChecked = false;

    bool AppliesTo(const std::wstring& url) const;
};

std::wstring MediaUrlHost(const std::wstring& url);
std::wstring MediaBrowserLabel(MediaBrowserSession browser);
MediaAuthenticationError ClassifyMediaAuthenticationError(const std::wstring& output);
bool ShouldOfferMediaAuthentication(
    MediaAuthenticationError error,
    const std::wstring& url,
    const MediaAuthentication& authentication,
    bool cancelled);
std::wstring MediaAuthenticationFailureMessage(
    MediaAuthenticationError error, bool authenticated, MediaBrowserSession browser = MediaBrowserSession::None);
void AppendMediaAuthenticationArguments(
    std::vector<std::wstring>& arguments,
    const std::wstring& url,
    const MediaAuthentication& authentication);
