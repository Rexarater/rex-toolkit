#include "MediaDownloadService.h"
#include "MediaBrowserProfiles.h"
#include "MediaCookieExport.h"

#include <algorithm>
#include <iostream>
#include <fstream>
#include <chrono>

namespace
{
bool Require(bool condition, const char* message)
{
    if (!condition) std::cerr << "FAILED: " << message << '\n';
    return condition;
}

bool Contains(const std::vector<std::wstring>& arguments, const std::wstring& value)
{
    return std::find(arguments.begin(), arguments.end(), value) != arguments.end();
}

bool Offline()
{
    return GetEnvironmentVariableW(L"REX_TEST_OFFLINE", nullptr, 0) != 0;
}

// This executable doubles as a fake yt-dlp. No browser, cookies, or network is used.
int FakeExtractor(const std::vector<std::wstring>& arguments)
{
    if (!Contains(arguments, L"--ignore-config") || !Contains(arguments, L"--no-cookies") ||
        !Contains(arguments, L"--no-cookies-from-browser"))
    {
        std::cerr << "ERROR: missing explicit unauthenticated defaults\n";
        return 1;
    }
    if (arguments.back().find(L"v=cache") != std::wstring::npos)
    {
        if (Offline()) return 1;
        const auto& url = arguments.back();
        std::cout << "diagnostic before JSON\n"
            << R"({"thumbnail_info":{"height":4096,"title":"Wrong"},"formats":[{"height":720,"vcodec":"avc1"},{"height":2160,"vcodec":"none"}],)"
            << R"("title":"Caf\u00e9","duration":30,"availability":"public",)"
            << R"("is_live":)" << (url.find(L"live") != std::wstring::npos ? "true" : "false")
            << R"(,"age_limit":)" << (url.find(L"adult") != std::wstring::npos ? "18" : "0") << "}\n";
        return 0;
    }
    if (arguments.back().find(L"v=bot") != std::wstring::npos)
    {
        std::cerr << "ERROR: [youtube] bot: Sign in to confirm you're not a bot. Use --cookies-from-browser or --cookies for authentication.\n";
        return 1;
    }
    if (arguments.back().find(L"v=blocked") != std::wstring::npos && Contains(arguments, L"--cookies-from-browser"))
    {
        std::cerr << "ERROR: Could not copy Chrome cookie database\n";
        return 1;
    }
    if (arguments.back().find(L"v=public") == std::wstring::npos && !Contains(arguments, L"--cookies") &&
        !(Contains(arguments, L"--cookies-from-browser") && Contains(arguments, L"firefox")))
    {
        std::cerr << "ERROR: [youtube] age: Sign in to confirm your age. Use --cookies-from-browser or --cookies for authentication.\n";
        return 1;
    }
    std::cout << R"({"title":"Synthetic video","duration":30,"vcodec":"avc1","uploader":"Test"})" << '\n';
    return 0;
}

int FakeDownload(const std::vector<std::wstring>& args)
{
    auto output = std::find(args.begin(), args.end(), L"-o");
    if (output == args.end() || ++output == args.end()) return 2;
    const auto directory = std::filesystem::path(*output).parent_path();
    if (directory.filename().wstring().find(L".rex-download-") != 0) return 2;
    std::ofstream(directory / L"media.f137.mp4.part") << "fragment";
    if (args.back().find(L"fail") != std::wstring::npos) return 1;
    std::cout << "informational line\n[download] progress unchanged\n";
    std::ofstream(directory / L"media.mp4") << "complete";
    return 0;
}

bool TestMediaEngine(ExternalToolStatus tools, MediaAuthentication approved, const std::filesystem::path& root)
{
    bool ok = true;
    std::atomic_bool cancel { false };
    MediaMetadataService cache;
    std::wstring error;
    MediaAuthenticationError failure {};
    const std::wstring url = L"https://www.youtube.com/watch?v=cache";
    const auto analyze = [&](const MediaMetadataService& service, const std::wstring& link,
                             const MediaAuthentication& auth = MediaAuthentication {}) {
        return service.Analyze(link, tools, cancel, error, auth, failure);
    };
    const auto offline = [](bool value) { SetEnvironmentVariableW(L"REX_TEST_OFFLINE", value ? L"1" : nullptr); };
    offline(false);
    const auto first = analyze(cache, url);
    ok &= Require(first && first->title == L"Caf\u00e9" && first->maxVideoHeight == 720,
        "Only video formats should contribute resolution, and metadata must decode Unicode.");
    MediaMetadataService expired(MediaMetadataService::Clock::duration::zero());
    ok &= Require(analyze(expired, url) && analyze(cache, url + L"live") && analyze(cache, url + L"adult"),
        "Fixtures must produce valid metadata before the extractor goes offline.");
    offline(true);
    ok &= Require(analyze(cache, url).has_value(), "Repeated public previews should work without a new process.");
    ok &= Require(!analyze(expired, url) && !analyze(cache, url + L"live") && !analyze(cache, url + L"adult"),
        "Expired, live and age-restricted previews must be fetched again.");
    cancel = true;
    ok &= Require(!analyze(cache, url), "Cancellation takes precedence over a hit.");
    cancel = false;
    approved.approvedUrl = url;
    ok &= Require(!analyze(cache, url, approved) && !analyze(cache, url), "Session retries bypass and invalidate public hits.");
    offline(false);
    ok &= Require(analyze(cache, url, approved).has_value(), "A session retry can succeed after a failure.");
    offline(true);
    ok &= Require(!analyze(cache, url), "Signed-in metadata must never enter the cache.");
    offline(false);
    ok &= Require(analyze(cache, url).has_value(), "Failed requests should not be cached.");
    cache.ClearCache();
    offline(true);
    ok &= Require(!analyze(cache, url), "Clear must discard all cached previews.");
    offline(false);
    for (int i = 0; i < 16; ++i)
        ok &= Require(analyze(cache, url + std::to_wstring(i)).has_value(), "Cache fill failed.");
    ok &= Require(analyze(cache, url + L"0") && analyze(cache, url + L"16"), "Refresh the oldest hit before eviction.");
    offline(true);
    ok &= Require(analyze(cache, url + L"0") && !analyze(cache, url + L"1") && analyze(cache, url + L"16"),
        "The seventeenth preview should evict only the least recently used item.");
    cache.Invalidate(url + L"0");
    ok &= Require(!analyze(cache, url + L"0") && analyze(cache, url + L"16"), "Invalidation should affect just one URL.");

    ProcessRunner runner;
    tools.ffmpegFound = true;
    tools.ffmpegPath = tools.ytDlpPath;
    offline(false);
    ok &= Require(runner.SelectH264Encoder(tools, cancel) == L"h264_nvenc", "Synthetic GPU probe should succeed.");
    offline(true);
    ok &= Require(ProcessRunner().SelectH264Encoder(tools, cancel) == L"h264_nvenc", "Encoder probes are shared across tools.");
    ProcessRunner::InvalidateH264Encoder(tools, L"h264_nvenc");
    ok &= Require(runner.SelectH264Encoder(tools, cancel) == L"libx264", "Failed hardware must trigger a new probe.");
    offline(false);
    std::wstring streamed;
    const auto log = runner.Run(tools.ytDlpPath, { L"--test-log" }, cancel,
        [&](const std::wstring& chunk) { streamed += chunk; });
    ok &= Require(log.exitCode == 0 && streamed.size() == 200004 && streamed[16383] == L'\u20ac' &&
        log.output == streamed.substr(streamed.size() - ProcessRunner::DiagnosticLimit),
        "Streaming preserves split UTF-8 and keeps only the diagnostic tail.");
    const auto full = runner.Run(tools.ytDlpPath, { L"--test-log" }, cancel, {});
    ok &= Require(full.output == streamed, "Non-streaming metadata must not be truncated.");

    MediaDownloadService downloader;
    MediaDownloadOptions options;
    options.outputFolder = root / L"engine-output";
    std::filesystem::create_directories(options.outputFolder);
    MediaDownloadJob source;
    source.title = L"clip";
    source.url = url + L"fail";
    const auto unrelated = options.outputFolder / L"clip.part-notes.txt";
    std::ofstream(unrelated) << "keep me";
    const auto failed = downloader.Download(source, options, cancel, {}, tools);
    ok &= Require(failed.status == MediaDownloadStatus::Failed && std::filesystem::exists(unrelated) &&
        std::distance(std::filesystem::directory_iterator(options.outputFolder), std::filesystem::directory_iterator{}) == 1,
        "Failure should clean up only the current job's fragments.");
    source.url = url;
    const auto stopped = downloader.Download(source, options, cancel, [&](const auto&) { cancel = true; }, tools);
    ok &= Require(stopped.status == MediaDownloadStatus::Cancelled && std::filesystem::exists(unrelated) &&
        std::distance(std::filesystem::directory_iterator(options.outputFolder), std::filesystem::directory_iterator{}) == 1,
        "Cancelling at launch must leave the output folder untouched.");
    cancel = false;
    const auto existing = options.outputFolder / L"clip.mp4";
    int updates = 0;
    const auto done = downloader.Download(source, options, cancel, [&](const auto&) {
        ++updates;
        std::ofstream(existing) << "original file";
    }, tools);
    ok &= Require(updates == 1, "Diagnostic lines without progress changes must not trigger UI updates.");
    ok &= Require(done.status == MediaDownloadStatus::Complete && done.outputFilePath == options.outputFolder / L"clip_1.mp4" &&
        std::filesystem::file_size(existing) == 13 && std::filesystem::file_size(done.outputFilePath) == 8,
        "Publishing should preserve files created while a download is running.");
    return ok;
}
}

int wmain(int argc, wchar_t** argv)
{
    const std::vector<std::wstring> arguments(argv + 1, argv + argc);
    if (Contains(arguments, L"--dump-single-json")) return FakeExtractor(arguments);
    if (Contains(arguments, L"--newline")) return FakeDownload(arguments);
    if (Contains(arguments, L"lavfi")) return Offline() ? 1 : 0;
    if (Contains(arguments, L"--test-log"))
    {
        std::cout << std::string(16383, 'x') << "\xe2" << std::flush;
        Sleep(70);
        std::cout << "\x82\xac" << std::string(183617, 'y') << "end";
        return 0;
    }

    bool ok = true;
    using Error = MediaAuthenticationError;
    const std::wstring url = L"https://www.youtube.com/watch?v=age";
    const std::wstring otherUrl = L"https://www.youtube.com/watch?v=another";
    const MediaAuthentication none;
    MediaAuthentication approved;
    approved.browser = MediaBrowserSession::Firefox;
    approved.approvedUrl = url;

    for (const wchar_t* output : {
        L"ERROR: [youtube] abc: Sign in to confirm your age. Use --cookies-from-browser or --cookies",
        L"ERROR: This video is age-restricted.",
        L"ERROR: Age verification is required.\r\nSee the FAQ for details." })
    {
        ok &= Require(ClassifyMediaAuthenticationError(output) == Error::AgeRestricted, "Explicit age failures must be recognized.");
    }
    for (const wchar_t* output : {
        L"WARNING: age-restricted video\nERROR: Network timeout",
        L"WARNING: This video is age-restricted",
        L"{\"title\":\"age-restricted\"}",
        L"ERROR: Sign in to confirm you're not a bot. Use --cookies-from-browser or --cookies",
        L"ERROR: Private video. Sign in if you've been granted access.",
        L"ERROR: Video unavailable" })
    {
        ok &= Require(ClassifyMediaAuthenticationError(output) == Error::None, "Unrelated errors and warnings must not ask for an age session.");
    }
    struct FailureCase { const wchar_t* output; Error expected; };
    for (const FailureCase& test : {
        FailureCase { L"ERROR: Could not copy Chrome cookie database", Error::CookiesLocked },
        { L"ERROR: Failed to decrypt with DPAPI", Error::CookiesEncrypted },
        { L"WARNING: failed to decrypt with DPAPI\nERROR: Sign in to confirm your age.", Error::CookiesEncrypted },
        { L"WARNING: failed to decrypt with DPAPI\nERROR: 'NoneType' object has no attribute 'decode'", Error::CookiesEncrypted },
        { L"ERROR: could not find chrome cookies database in C:/Synthetic", Error::CookiesMissing },
        { L"ERROR: 'test.txt' does not look like a Netscape format cookies file", Error::CookiesInvalid },
        { L"ERROR: Cookies permission denied", Error::CookiesUnavailable } })
    {
        ok &= Require(ClassifyMediaAuthenticationError(test.output) == test.expected, "Cookie access failures must identify their actual cause.");
    }
    ok &= Require(ShouldOfferMediaAuthentication(Error::AgeRestricted, url, none, false), "Initial age failure must offer a session.");
    ok &= Require(ShouldOfferMediaAuthentication(Error::AgeRestricted, url, approved, false), "A failed session must return to the prompt for a manual choice.");
    ok &= Require(!ShouldOfferMediaAuthentication(Error::AgeRestricted, url, none, true), "Cancellation must suppress the popup.");
    ok &= Require(!ShouldOfferMediaAuthentication(Error::None, url, none, false), "Unrelated errors must not offer a session.");
    ok &= Require(ShouldOfferMediaAuthentication(Error::CookiesUnavailable, url, approved, false), "Cookie failures within the age flow must offer recovery.");
    ok &= Require(!ShouldOfferMediaAuthentication(Error::CookiesLocked, url, none, false), "An unrelated cookie error must not start the age flow.");
    ok &= Require(approved.AppliesTo(url) && !approved.AppliesTo(otherUrl), "Consent must apply to only the exact video URL.");

    std::vector<std::wstring> args;
    AppendMediaAuthenticationArguments(args, url, none);
    ok &= Require(!Contains(args, L"--cookies-from-browser") && !Contains(args, L"--cookies") &&
        Contains(args, L"--ignore-config"), "Public downloads must not read login cookies, including from user config.");
    args.clear();
    AppendMediaAuthenticationArguments(args, url, approved);
    ok &= Require(Contains(args, L"--cookies-from-browser") && args.back() == L"firefox", "Approved browser must be forwarded to yt-dlp.");
    args.clear();
    AppendMediaAuthenticationArguments(args, otherUrl, approved);
    ok &= Require(!Contains(args, L"--cookies-from-browser"), "A different video must not inherit browser access.");
    approved.cookiesFile = L"C:\\Synthetic folder\\cookies.txt";
    args.clear();
    AppendMediaAuthenticationArguments(args, url, approved);
    ok &= Require(Contains(args, L"--cookies") && !Contains(args, L"--cookies-from-browser") &&
        args.back() == approved.cookiesFile.wstring(), "Cookie file must remain one process argument and replace browser extraction.");
    approved.cookiesFile.clear();

    for (const wchar_t* invalid : {
        L"https://youtube.com.evil.invalid/watch?v=x", L"https://evilyoutube.com/watch?v=x",
        L"https://evil.invalid/?next=https://youtube.com/watch?v=x", L"https://youtube.com@evil.invalid/watch?v=x",
        L"https://youtube.com:443@evil.invalid/watch?v=x", L"file://youtube.com/watch?v=x" })
    {
        MediaAuthentication unsafe = approved;
        unsafe.approvedUrl = invalid;
        args.clear();
        AppendMediaAuthenticationArguments(args, invalid, unsafe);
        ok &= Require(SupportedPlatformRegistry::DetectPlatform(invalid) == MediaPlatform::Unknown &&
            !unsafe.AppliesTo(invalid) && !Contains(args, L"--cookies-from-browser") &&
            !ShouldOfferMediaAuthentication(Error::AgeRestricted, invalid, none, false), "Lookalike and embedded hosts must never receive session access.");
    }
    for (const wchar_t* supported : { L"https://youtu.be/abc", L"HTTPS://WWW.YOUTUBE.COM/watch?v=abc",
        L"https://music.youtube.com/watch?v=abc", L"https://soundcloud.com/artist/track" })
    {
        ok &= Require(SupportedPlatformRegistry::IsSupportedUrl(supported), "Supported YouTube/SoundCloud hosts must still work.");
    }
    MediaAuthentication insecure = approved;
    insecure.approvedUrl = L"http://youtube.com/watch?v=x";
    ok &= Require(!insecure.AppliesTo(insecure.approvedUrl), "Authenticated requests must use HTTPS.");

    wchar_t executable[MAX_PATH] {};
    GetModuleFileNameW(nullptr, executable, MAX_PATH);
    ExternalToolStatus tools;
    tools.ytDlpFound = true;
    tools.ytDlpPath = executable;
    MediaMetadataService metadata;
    std::atomic_bool cancelled { false };
    std::wstring error;
    Error failure = Error::None;
    auto job = metadata.Analyze(url, tools, cancelled, error, none, failure);
    ok &= Require(!job && failure == Error::AgeRestricted && ShouldOfferMediaAuthentication(failure, url, none, false),
        "Unauthenticated age error must reach the UI as a structured failure.");
    job = metadata.Analyze(url, tools, cancelled, error, approved, failure);
    ok &= Require(job && job->status == MediaDownloadStatus::Ready && job->authentication.AppliesTo(url) &&
        failure == Error::None && error.empty(), "Consented retry must recover metadata and retain the session for Download.");
    job = metadata.Analyze(otherUrl, tools, cancelled, error, approved, failure);
    ok &= Require(!job && failure == Error::AgeRestricted, "Service must not forward consent to another video.");
    job = metadata.Analyze(L"https://www.youtube.com/watch?v=public", tools, cancelled, error, none, failure);
    ok &= Require(job && !job->authentication.AppliesTo(job->url) && failure == Error::None, "Public metadata must succeed without cookies.");
    job = metadata.Analyze(L"https://www.youtube.com/watch?v=bot", tools, cancelled, error, none, failure);
    ok &= Require(!job && failure == Error::None && error.find(L"bot") != std::wstring::npos, "Bot errors must retain their original explanation without an age popup.");
    MediaAuthentication blocked = approved;
    blocked.approvedUrl = L"https://www.youtube.com/watch?v=blocked";
    job = metadata.Analyze(blocked.approvedUrl, tools, cancelled, error, blocked, failure);
    ok &= Require(!job && failure == Error::CookiesLocked && error.find(L"Firefox") != std::wstring::npos &&
        ShouldOfferMediaAuthentication(failure, blocked.approvedUrl, blocked, false), "Cookie locks need browser-specific guidance and manual recovery.");
    cancelled = true;
    job = metadata.Analyze(url, tools, cancelled, error, none, failure);
    ok &= Require(!job && failure == Error::None, "Cancelled processes must not be treated as age failures.");

    const auto root = std::filesystem::temp_directory_path() / (L"RexMediaProfilesTest-" + std::to_wstring(GetCurrentProcessId()) +
        L"-" + std::to_wstring(GetTickCount64()));
    const auto local = root / L"Local";
    const auto roaming = root / L"Roaming";
    const auto chrome = local / L"Google" / L"Chrome" / L"User Data";
    const auto first = chrome / L"Default";
    const auto recent = chrome / L"Profile 2";
    const auto makeDatabase = [&](const std::filesystem::path& path) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path) << "Synthetic file. No real cookies.";
    };
    makeDatabase(first / L"Cookies");
    makeDatabase(recent / L"Network" / L"Cookies");
    std::filesystem::last_write_time(first / L"Cookies", std::filesystem::file_time_type::clock::now() - std::chrono::hours(1));
    ok &= Require(FindMediaBrowserProfile(MediaBrowserSession::Chrome, local, roaming) == recent, "Discovery must find the most recently used Chrome profile.");
    MediaAuthentication detected = approved;
    detected.browser = MediaBrowserSession::Chrome;
    ok &= Require(PrepareMediaBrowserSession(detected, local, roaming) == Error::None && detected.browserProfile == recent,
        "Choosing a browser must resolve its cookie database without a file picker.");
    args = { L"--no-warnings" };
    AppendMediaAuthenticationArguments(args, url, detected);
    ok &= Require(args.back() == L"chrome:" + recent.wstring() && !Contains(args, L"--no-warnings"),
        "yt-dlp must receive the exact discovered profile and keep decryption warnings.");
    const auto database = recent / L"Network" / L"Cookies";
    HANDLE lock = CreateFileW(database.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    ok &= Require(lock != INVALID_HANDLE_VALUE && CheckMediaCookieFileAccess(database) == Error::CookiesLocked,
        "Sharing violations must be distinguished from missing cookie files.");
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    ok &= Require(PrepareMediaBrowserSession(detected, local, roaming) == Error::None, "Closing the locking handle must allow the same session to continue.");
    ok &= Require(CheckMediaCookieFileAccess(root / L"missing") == Error::CookiesMissing, "Missing databases must have their own explanation.");
    const auto customFirefox = root / L"Custom Firefox Profile";
    makeDatabase(customFirefox / L"cookies.sqlite");
    const auto firefoxIni = roaming / L"Mozilla" / L"Firefox" / L"profiles.ini";
    std::filesystem::create_directories(firefoxIni.parent_path());
    WritePrivateProfileStringW(L"Profile0", L"Path", customFirefox.c_str(), firefoxIni.c_str());
    WritePrivateProfileStringW(L"Profile0", L"IsRelative", L"0", firefoxIni.c_str());
    ok &= Require(FindMediaBrowserProfile(MediaBrowserSession::Firefox, local, roaming) == customFirefox,
        "Firefox profiles configured outside the standard folder must be discovered.");
    for (const auto browser : { MediaBrowserSession::Edge, MediaBrowserSession::Brave })
    {
        const auto profile = browser == MediaBrowserSession::Edge ? local / L"Microsoft/Edge/User Data/Default" :
            local / L"BraveSoftware/Brave-Browser/User Data/Default";
        makeDatabase(profile / L"Network/Cookies");
        ok &= Require(FindMediaBrowserProfile(browser, local, roaming) == profile, "Edge and Brave must use their own profile roots.");
    }

    const auto exports = root / L"Downloads";
    std::filesystem::create_directories(exports);
    const std::string validExport = "# Netscape HTTP Cookie File\r\n.youtube.com\tTRUE\t/\tTRUE\t4102444800\tSAPISID\tsynthetic-session\r\n"
        "#HttpOnly_.youtube.com\tTRUE\t/\tTRUE\t4102444800\tLOGIN_INFO\tsynthetic-login\r\n";
    const auto writeExport = [&](const std::filesystem::path& path, const std::string& value, int order) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << value;
        std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now() + std::chrono::hours(order));
    };
    constexpr std::int64_t now = 1800000000;
    writeExport(exports / L"cookies.txt", validExport, -1);
    const auto newestExport = exports / L"www.youtube.com_cookies (2).txt";
    writeExport(newestExport, validExport, 0);
    writeExport(exports / L"broken-cookies.txt", "not a Netscape export", 3);
    writeExport(exports / L"wrong-site-cookies.txt", "# Netscape HTTP Cookie File\n.youtube.com.evil.invalid\tTRUE\t/\tTRUE\t4102444800\tSAPISID\tfake\n", 4);
    writeExport(exports / L"expired-cookies.txt", "# Netscape HTTP Cookie File\n.youtube.com\tTRUE\t/\tTRUE\t1\tSAPISID\tfake\n"
        ".youtube.com\tTRUE\t/\tTRUE\t4102444800\tLOGIN_INFO\tfake\n", 5);
    writeExport(exports / L"anonymous-cookies.txt", "# Netscape HTTP Cookie File\n.youtube.com\tTRUE\t/\tTRUE\t4102444800\tPREF\tfake\n", 6);
    writeExport(exports / L"not-an-export.dat", validExport, 7);
    writeExport(exports / L"nested" / L"cookies.txt", validExport, 8);
    ok &= Require(FindMediaCookieExport(url, exports, now) == newestExport,
        "Automatic fallback must pick the newest valid site login export, ignoring unrelated, expired, anonymous, malformed, or nested files.");
    ok &= Require(!FindMediaCookieExport(L"https://evil.invalid/watch?v=x", exports, now), "Export discovery must reject unsupported sites.");
    ok &= Require(!FindMediaCookieExport(L"https://soundcloud.com/artist/track", exports, now), "YouTube exports must not authenticate SoundCloud.");
    writeExport(exports / L"soundcloud.com_cookies.txt", "# HTTP Cookie File\n.soundcloud.com\tTRUE\t/\tTRUE\t0\toauth_token\tsynthetic-token\n", 0);
    ok &= Require(FindMediaCookieExport(L"https://soundcloud.com/artist/track", exports, now) == exports / L"soundcloud.com_cookies.txt",
        "SoundCloud must find only its own login export, including session cookies.");
    MediaAuthentication fallback = approved;
    fallback.browser = MediaBrowserSession::Chrome;
    ok &= Require(TryUseMediaCookieExport(fallback, Error::CookiesEncrypted, exports, now) && fallback.cookiesFile == newestExport &&
        fallback.browser == MediaBrowserSession::None && fallback.cookieExportFallbackChecked, "An approved blocked browser must automatically switch to the matching export.");
    ok &= Require(!TryUseMediaCookieExport(fallback, Error::CookiesEncrypted, exports, now), "An export failure must not trigger an automatic retry loop.");
    args.clear();
    AppendMediaAuthenticationArguments(args, url, fallback);
    ok &= Require(Contains(args, L"--cookies") && !Contains(args, L"--cookies-from-browser"), "Fallback must use the export without attempting the blocked browser again.");
    args.clear();
    AppendMediaAuthenticationArguments(args, otherUrl, fallback);
    ok &= Require(!Contains(args, L"--cookies"), "Automatically found exports must remain scoped to the approved video.");
    auto unauthenticated = none;
    ok &= Require(!TryUseMediaCookieExport(unauthenticated, Error::CookiesEncrypted, exports, now), "Public downloads must never scan cookie exports.");
    auto unrelated = approved;
    ok &= Require(!TryUseMediaCookieExport(unrelated, Error::None, exports, now) && !unrelated.cookieExportFallbackChecked,
        "Unrelated errors must not invoke cookie fallback.");
    auto missingExport = approved;
    ok &= Require(!TryUseMediaCookieExport(missingExport, Error::CookiesEncrypted, root / L"empty", now) &&
        missingExport.cookieExportFallbackChecked && missingExport.cookiesFile.empty(), "No export must produce an honest, non-retrying recovery state.");
    cancelled = false;
    job = metadata.Analyze(url, tools, cancelled, error, fallback, failure);
    ok &= Require(job && job->authentication.cookiesFile == newestExport && failure == Error::None,
        "The service retry must accept an automatically selected export and preserve it for Download.");
    ok &= TestMediaEngine(tools, approved, root);
    std::filesystem::remove_all(root);

    if (ok) std::cout << "Media authentication and isolated extractor tests passed.\n";
    return ok ? 0 : 1;
}
