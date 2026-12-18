#include "MediaAuthentication.h"

#include <algorithm>
#include <cwctype>
#include <sstream>

namespace
{
std::wstring Lower(std::wstring text)
{
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return text;
}

const wchar_t* BrowserName(MediaBrowserSession browser)
{
    switch (browser)
    {
    case MediaBrowserSession::Firefox: return L"firefox";
    case MediaBrowserSession::Chrome: return L"chrome";
    case MediaBrowserSession::Edge: return L"edge";
    case MediaBrowserSession::Brave: return L"brave";
    default: return nullptr;
    }
}
}

std::wstring MediaBrowserLabel(MediaBrowserSession browser)
{
    switch (browser)
    {
    case MediaBrowserSession::Firefox: return L"Firefox";
    case MediaBrowserSession::Chrome: return L"Chrome";
    case MediaBrowserSession::Edge: return L"Edge";
    case MediaBrowserSession::Brave: return L"Brave";
    default: return L"Your browser";
    }
}

std::wstring MediaUrlHost(const std::wstring& url)
{
    const std::wstring lower = Lower(url);
    const size_t start = lower.rfind(L"https://", 0) == 0 ? 8 : (lower.rfind(L"http://", 0) == 0 ? 7 : 0);
    if (start == 0) return {};
    const size_t end = lower.find_first_of(L"/?#", start);
    return lower.substr(start, end == std::wstring::npos ? end : end - start);
}

bool MediaAuthentication::AppliesTo(const std::wstring& url) const
{
    if (url != approvedUrl || Lower(url).rfind(L"https://", 0) != 0) return false;
    if (!BrowserName(browser) && cookiesFile.empty()) return false;
    const auto host = MediaUrlHost(url);
    return host == L"youtube.com" || host == L"www.youtube.com" || host == L"m.youtube.com" ||
        host == L"music.youtube.com" || host == L"youtu.be" || host == L"www.youtu.be" ||
        host == L"soundcloud.com" || host == L"www.soundcloud.com" || host == L"m.soundcloud.com" ||
        host == L"on.soundcloud.com";
}

MediaAuthenticationError ClassifyMediaAuthenticationError(const std::wstring& output)
{
    // Classify the actual failure, never titles, metadata, or non-fatal age warnings.
    std::wstring normalized = Lower(output);
    std::replace(normalized.begin(), normalized.end(), L'\r', L'\n');
    std::wistringstream stream(normalized);
    std::wstring line;
    std::wstring error;
    std::wstring diagnostics;
    while (std::getline(stream, line))
    {
        const size_t start = line.find_first_not_of(L" \t");
        if (start == std::wstring::npos) continue;
        line.erase(0, start);
        if (line.rfind(L"error:", 0) == 0) error = line.substr(6);
        if (line.rfind(L"error:", 0) == 0 || line.rfind(L"warning:", 0) == 0) diagnostics += line + L"\n";
    }
    // Cookie decryption warnings may precede an age error or a generic traceback.
    // Preserve the root cause instead of telling the user to sign in again.
    if (diagnostics.find(L"dpapi") != std::wstring::npos || diagnostics.find(L"failed to decrypt") != std::wstring::npos ||
        diagnostics.find(L"cannot decrypt") != std::wstring::npos || diagnostics.find(L"app-bound") != std::wstring::npos ||
        diagnostics.find(L"application-bound") != std::wstring::npos)
        return MediaAuthenticationError::CookiesEncrypted;
    if (diagnostics.find(L"could not copy chrome cookie database") != std::wstring::npos ||
        diagnostics.find(L"sharing violation") != std::wstring::npos || diagnostics.find(L"database is locked") != std::wstring::npos)
        return MediaAuthenticationError::CookiesLocked;
    const bool mentionsCookie = error.find(L"cookie") != std::wstring::npos;
    if (mentionsCookie && (error.find(L"could not find") != std::wstring::npos ||
        error.find(L"no such file") != std::wstring::npos || error.find(L"not found") != std::wstring::npos))
        return MediaAuthenticationError::CookiesMissing;
    if (mentionsCookie && (error.find(L"does not look like") != std::wstring::npos ||
        error.find(L"invalid") != std::wstring::npos || error.find(L"not a valid") != std::wstring::npos))
        return MediaAuthenticationError::CookiesInvalid;
    if (error.find(L"confirm your age") != std::wstring::npos ||
        error.find(L"age-restricted") != std::wstring::npos ||
        error.find(L"age restricted") != std::wstring::npos ||
        error.find(L"age verification") != std::wstring::npos ||
        error.find(L"age-verification") != std::wstring::npos)
    {
        return MediaAuthenticationError::AgeRestricted;
    }
    const bool cookieFailure = error.find(L"cookie") != std::wstring::npos &&
        (error.find(L"could not") != std::wstring::npos || error.find(L"failed") != std::wstring::npos ||
         error.find(L"unable") != std::wstring::npos || error.find(L"does not look like") != std::wstring::npos ||
         error.find(L"permission denied") != std::wstring::npos || error.find(L"no such file") != std::wstring::npos ||
         error.find(L"not found") != std::wstring::npos || error.find(L"invalid") != std::wstring::npos);
    if (cookieFailure)
    {
        return MediaAuthenticationError::CookiesUnavailable;
    }
    return MediaAuthenticationError::None;
}

bool ShouldOfferMediaAuthentication(
    MediaAuthenticationError error,
    const std::wstring& url,
    const MediaAuthentication& authentication,
    bool cancelled)
{
    if (cancelled || error == MediaAuthenticationError::None) return false;
    // Cookie errors can return to the existing age prompt only after consent.
    // Each subsequent attempt still requires a user click in that dialog.
    if (error != MediaAuthenticationError::AgeRestricted && !authentication.AppliesTo(url)) return false;
    MediaAuthentication candidate;
    candidate.approvedUrl = url;
    candidate.browser = MediaBrowserSession::Firefox;
    return candidate.AppliesTo(url);
}

std::wstring MediaAuthenticationFailureMessage(MediaAuthenticationError error, bool authenticated, MediaBrowserSession browser)
{
    const auto label = MediaBrowserLabel(browser);
    if (error == MediaAuthenticationError::AgeRestricted)
    {
        return authenticated
            ? L"This session still cannot access the video. Check that it plays while signed in, or choose a different session."
            : L"This video requires an age-verified signed-in account.";
    }
    if (error == MediaAuthenticationError::CookiesLocked)
        return label + L" is keeping its sign-in data open. Close its windows and background processes, then retry.";
    if (error == MediaAuthenticationError::CookiesEncrypted)
        return label + L"'s sign-in data is protected by encryption the downloader cannot read. Use another signed-in browser or import a cookies file.";
    if (error == MediaAuthenticationError::CookiesMissing)
        return browser == MediaBrowserSession::None
            ? L"The selected cookies file could not be found. Choose the file again."
            : L"No sign-in data was found for " + label + L". Open it, sign in and play this video, then retry.";
    if (error == MediaAuthenticationError::CookiesInvalid)
        return L"This file is not a valid Netscape cookies file. Choose a browser or import a compatible cookies.txt file.";
    if (error == MediaAuthenticationError::CookiesUnavailable)
    {
        return L"The sign-in data could not be read. Check access to the selected profile or cookies file, or choose another signed-in browser.";
    }
    return {};
}

void AppendMediaAuthenticationArguments(
    std::vector<std::wstring>& arguments,
    const std::wstring& url,
    const MediaAuthentication& authentication)
{
    // External yt-dlp config must not silently enable login or dump credentials.
    arguments.insert(arguments.end(), { L"--ignore-config", L"--no-cookies", L"--no-cookies-from-browser" });
    if (!authentication.AppliesTo(url)) return;
    // Keep authentication warnings so encryption failures can be explained accurately.
    arguments.erase(std::remove(arguments.begin(), arguments.end(), L"--no-warnings"), arguments.end());
    if (!authentication.cookiesFile.empty())
    {
        arguments.insert(arguments.end(), { L"--cookies", authentication.cookiesFile.wstring() });
    }
    else if (const wchar_t* browser = BrowserName(authentication.browser))
    {
        std::wstring session(browser);
        if (!authentication.browserProfile.empty()) session += L":" + authentication.browserProfile.wstring();
        arguments.insert(arguments.end(), { L"--cookies-from-browser", session });
    }
}
