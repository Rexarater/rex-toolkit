#include "MediaBrowserProfiles.h"

#include <windows.h>
#include <algorithm>
#include <array>

namespace
{
std::filesystem::path CookieDatabase(MediaBrowserSession browser, const std::filesystem::path& profile)
{
    if (profile.empty()) return {};
    if (browser == MediaBrowserSession::Firefox) return profile / L"cookies.sqlite";
    std::error_code error;
    const auto network = profile / L"Network" / L"Cookies";
    return std::filesystem::is_regular_file(network, error) ? network : profile / L"Cookies";
}

std::filesystem::path EnvironmentPath(const wchar_t* name)
{
    std::array<wchar_t, 32768> value {};
    const auto length = GetEnvironmentVariableW(name, value.data(), static_cast<DWORD>(value.size()));
    return length > 0 && length < value.size() ? std::filesystem::path(value.data()) : std::filesystem::path {};
}
}

std::optional<std::filesystem::path> FindMediaBrowserProfile(
    MediaBrowserSession browser,
    const std::filesystem::path& localAppData,
    const std::filesystem::path& roamingAppData)
{
    std::vector<std::filesystem::path> roots;
    if (browser == MediaBrowserSession::Firefox && !roamingAppData.empty())
        roots.push_back(roamingAppData / L"Mozilla" / L"Firefox" / L"Profiles");
    else if (!localAppData.empty())
    {
        if (browser == MediaBrowserSession::Chrome) roots.push_back(localAppData / L"Google" / L"Chrome" / L"User Data");
        if (browser == MediaBrowserSession::Edge) roots.push_back(localAppData / L"Microsoft" / L"Edge" / L"User Data");
        if (browser == MediaBrowserSession::Brave) roots.push_back(localAppData / L"BraveSoftware" / L"Brave-Browser" / L"User Data");
    }

    std::vector<std::filesystem::path> profiles;
    for (const auto& root : roots)
    {
        std::error_code error;
        std::filesystem::directory_iterator iterator(root, std::filesystem::directory_options::skip_permission_denied, error);
        for (size_t count = 0; !error && iterator != std::filesystem::directory_iterator {} && count < 256; iterator.increment(error), ++count)
        {
            const auto name = iterator->path().filename().wstring();
            if (browser == MediaBrowserSession::Firefox || name == L"Default" || name.rfind(L"Profile ", 0) == 0)
                profiles.push_back(iterator->path());
        }
    }
    // Firefox also supports profiles outside its default Profiles directory.
    if (browser == MediaBrowserSession::Firefox && !roamingAppData.empty())
    {
        const auto root = roamingAppData / L"Mozilla" / L"Firefox";
        const auto ini = root / L"profiles.ini";
        std::array<wchar_t, 32768> sections {};
        GetPrivateProfileSectionNamesW(sections.data(), static_cast<DWORD>(sections.size()), ini.c_str());
        for (const wchar_t* section = sections.data(); *section; section += wcslen(section) + 1)
        {
            if (wcsncmp(section, L"Profile", 7) != 0) continue;
            std::array<wchar_t, 32768> value {};
            GetPrivateProfileStringW(section, L"Path", L"", value.data(), static_cast<DWORD>(value.size()), ini.c_str());
            if (!*value.data()) continue;
            std::filesystem::path path(value.data());
            if (GetPrivateProfileIntW(section, L"IsRelative", 1, ini.c_str()) != 0) path = root / path;
            if (path.is_absolute()) profiles.push_back(path.lexically_normal());
        }
    }

    std::optional<std::filesystem::path> selected;
    auto newest = std::filesystem::file_time_type::min();
    for (const auto& profile : profiles)
    {
        const auto database = CookieDatabase(browser, profile);
        std::error_code error;
        if (!std::filesystem::is_regular_file(database, error)) continue;
        const auto modified = std::filesystem::last_write_time(database, error);
        if (!selected || (!error && modified > newest))
        {
            selected = profile;
            if (!error) newest = modified;
        }
    }
    return selected;
}

MediaAuthenticationError CheckMediaCookieFileAccess(const std::filesystem::path& path)
{
    if (path.empty()) return MediaAuthenticationError::CookiesMissing;
    // Open and close only: yt-dlp remains responsible for reading the cookies.
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE)
    {
        CloseHandle(file);
        return MediaAuthenticationError::None;
    }
    const DWORD error = GetLastError();
    if (error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION) return MediaAuthenticationError::CookiesLocked;
    if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return MediaAuthenticationError::CookiesMissing;
    return MediaAuthenticationError::CookiesUnavailable;
}

MediaAuthenticationError PrepareMediaBrowserSession(
    MediaAuthentication& authentication,
    const std::filesystem::path& localAppData,
    const std::filesystem::path& roamingAppData)
{
    if (!authentication.AppliesTo(authentication.approvedUrl)) return MediaAuthenticationError::CookiesUnavailable;
    if (!authentication.cookiesFile.empty()) return CheckMediaCookieFileAccess(authentication.cookiesFile);
    if (authentication.browserProfile.empty())
    {
        const auto profile = FindMediaBrowserProfile(authentication.browser, localAppData, roamingAppData);
        if (profile) authentication.browserProfile = *profile;
        // Let yt-dlp try its additional locations (e.g. Firefox's Windows Store install).
        else return MediaAuthenticationError::None;
    }
    return CheckMediaCookieFileAccess(CookieDatabase(authentication.browser, authentication.browserProfile));
}

MediaAuthenticationError PrepareMediaBrowserSession(MediaAuthentication& authentication)
{
    return PrepareMediaBrowserSession(authentication, EnvironmentPath(L"LOCALAPPDATA"), EnvironmentPath(L"APPDATA"));
}
