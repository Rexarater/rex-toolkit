#include "MediaCookieExport.h"

#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cwctype>
#include <fstream>
#include <sstream>

namespace
{
std::string CookieSite(const std::wstring& url)
{
    MediaAuthentication candidate;
    candidate.browser = MediaBrowserSession::Chrome;
    candidate.approvedUrl = url;
    if (!candidate.AppliesTo(url)) return {};
    const auto host = MediaUrlHost(url);
    return host.find(L"soundcloud.com") != std::wstring::npos ? "soundcloud.com" : "youtube.com";
}

bool IsExportName(const std::filesystem::path& file)
{
    auto name = file.filename().wstring();
    std::transform(name.begin(), name.end(), name.begin(), [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return name.size() >= 11 && name.substr(name.size() - 4) == L".txt" && name.find(L"cookies") != std::wstring::npos;
}

bool HasSiteLoginCookies(const std::filesystem::path& file, const std::string& site, std::int64_t now)
{
    const DWORD attributes = GetFileAttributesW(file.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) != 0) return false;
    std::error_code error;
    const auto size = std::filesystem::file_size(file, error);
    constexpr size_t maximumBytes = 2 * 1024 * 1024;
    if (error || size == 0 || size > maximumBytes) return false;
    std::ifstream input(file, std::ios::binary);
    if (!input) return false;
    // Bound the read even if a file grows after the size check. Never log this data.
    std::string contents(static_cast<size_t>(size), '\0');
    input.read(contents.data(), static_cast<std::streamsize>(contents.size()));
    if (input.gcount() != static_cast<std::streamsize>(contents.size()) || input.peek() != EOF || contents.find('\0') != std::string::npos) return false;
    std::istringstream lines(contents);
    std::string line;
    if (!std::getline(lines, line)) return false;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line != "# Netscape HTTP Cookie File" && line != "# HTTP Cookie File") return false;
    bool hasSession = false;
    bool hasLoginInfo = false;
    while (std::getline(lines, line))
    {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("#HttpOnly_", 0) == 0) line.erase(0, 10);
        else if (line.empty() || line[0] == '#') continue;
        std::array<std::string_view, 7> fields;
        size_t start = 0;
        for (size_t index = 0; index < 6; ++index)
        {
            const auto end = line.find('\t', start);
            if (end == std::string::npos) return false;
            fields[index] = std::string_view(line).substr(start, end - start);
            start = end + 1;
        }
        fields[6] = std::string_view(line).substr(start);
        if (fields[6].find('\t') != std::string_view::npos || fields[0].empty() || fields[2].empty() || fields[2][0] != '/' ||
            (fields[1] != "TRUE" && fields[1] != "FALSE") || (fields[3] != "TRUE" && fields[3] != "FALSE")) return false;
        std::int64_t expires = 0;
        if (!fields[4].empty())
        {
            const auto parsed = std::from_chars(fields[4].data(), fields[4].data() + fields[4].size(), expires);
            if (parsed.ec != std::errc {} || parsed.ptr != fields[4].data() + fields[4].size()) return false;
        }
        if ((expires != 0 && expires <= now) || fields[6].empty()) continue;
        auto domain = fields[0];
        if (!domain.empty() && domain.front() == '.') domain.remove_prefix(1);
        if (domain != site && domain != "www." + site) continue;
        if (fields[2] != "/") continue;
        if (site == "youtube.com")
        {
            if (fields[5] == "LOGIN_INFO") hasLoginInfo = true;
            if (fields[5] == "SAPISID" || fields[5] == "__Secure-1PAPISID" || fields[5] == "__Secure-3PAPISID") hasSession = true;
        }
        else if (fields[5] == "oauth_token") hasSession = true;
    }
    return hasSession && (site != "youtube.com" || hasLoginInfo);
}
}

std::optional<std::filesystem::path> FindMediaCookieExport(
    const std::wstring& url, const std::filesystem::path& downloads, std::int64_t now)
{
    const auto site = CookieSite(url);
    if (site.empty() || downloads.empty() || !downloads.is_absolute()) return std::nullopt;
    struct Candidate { std::filesystem::path path; std::filesystem::file_time_type modified; };
    std::vector<Candidate> candidates;
    std::error_code error;
    std::filesystem::directory_iterator iterator(downloads, std::filesystem::directory_options::skip_permission_denied, error);
    for (size_t count = 0; !error && iterator != std::filesystem::directory_iterator {} && count < 4096; iterator.increment(error), ++count)
    {
        const auto file = iterator->path();
        if (!IsExportName(file)) continue;
        std::error_code fileError;
        const auto modified = std::filesystem::last_write_time(file, fileError);
        if (!fileError) candidates.push_back({ file, modified });
    }
    std::sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return a.modified != b.modified ? a.modified > b.modified : a.path < b.path;
    });
    // Inspect at most the 16 newest named exports, with at most 2 MiB per file.
    for (size_t index = 0; index < std::min<size_t>(16, candidates.size()); ++index)
        if (HasSiteLoginCookies(candidates[index].path, site, now)) return candidates[index].path;
    return std::nullopt;
}

bool TryUseMediaCookieExport(MediaAuthentication& authentication, MediaAuthenticationError failure,
    const std::filesystem::path& downloads, std::int64_t now)
{
    if (!authentication.AppliesTo(authentication.approvedUrl) || authentication.browser == MediaBrowserSession::None ||
        !authentication.cookiesFile.empty() || authentication.cookieExportFallbackChecked) return false;
    if (failure != MediaAuthenticationError::CookiesLocked && failure != MediaAuthenticationError::CookiesMissing &&
        failure != MediaAuthenticationError::CookiesEncrypted && failure != MediaAuthenticationError::CookiesUnavailable) return false;
    authentication.cookieExportFallbackChecked = true;
    const auto file = FindMediaCookieExport(authentication.approvedUrl, downloads, now);
    if (!file) return false;
    authentication.cookiesFile = *file;
    authentication.browser = MediaBrowserSession::None;
    authentication.browserProfile.clear();
    return true;
}

std::filesystem::path MediaCookieDownloadsFolder()
{
    PWSTR path = nullptr;
    std::filesystem::path downloads;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, KF_FLAG_DEFAULT, nullptr, &path)) && path) downloads = path;
    CoTaskMemFree(path);
    return downloads;
}

bool TryUseMediaCookieExport(MediaAuthentication& authentication, MediaAuthenticationError failure)
{
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    return TryUseMediaCookieExport(authentication, failure, MediaCookieDownloadsFolder(), now);
}
