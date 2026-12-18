#include <windows.h>
#include <thread>
#include <fstream>
#include <iostream>
#include <string>
#include "../src/UpdateDownload.cpp"

// Use a local ZIP in place of the network call. Exercise the embedded installer.
static const wchar_t* fixture;
static bool DownloadFixture(const std::wstring&, const std::filesystem::path& target, rex::updates::DownloadProgress&)
{
    return CopyFileW(fixture, target.c_str(), TRUE) != FALSE;
}
#define DownloadPackage DownloadFixture
#include "../src/UpdateInstaller.cpp"
#undef DownloadPackage

static int TestStream(INTERNET_PORT port, const std::wstring& scenario)
{
    using namespace rex::updates;
    Internet session(WinHttpOpen(L"RexToolkitTests", WINHTTP_ACCESS_TYPE_NO_PROXY, nullptr, nullptr,
        WINHTTP_FLAG_ASYNC), WinHttpCloseHandle);
    Internet connection(WinHttpConnect(session.get(), L"127.0.0.1", port, 0), WinHttpCloseHandle);
    Internet http(WinHttpOpenRequest(connection.get(), L"GET", L"/", nullptr, nullptr, nullptr, 0), WinHttpCloseHandle);
    DownloadProgress progress;
    const bool cancel = scenario == L"cancel";
    std::thread stop;
    if (cancel)
    {
        stop = std::thread([&] {
            for (int i = 0; i < 200 && !progress.received; ++i) Sleep(10);
            Sleep(50);
            progress.Cancel();
        });
    }
    const bool ok = ReceivePackage(std::move(http), L"download.part", progress);
    if (stop.joinable()) stop.join();
    if (scenario == L"short") return !ok ? 0 : 20;
    if (progress.received != 65536 || progress.total !=
        (scenario == L"unknown" ? 0 : cancel ? 131072 : 65536)) return 21;
    if (progress.Cancelled() != cancel || ok == cancel) return 22;
    return 0;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc == 4 && !wcscmp(argv[1], L"--stream"))
        return TestStream(static_cast<INTERNET_PORT>(_wtoi(argv[2])), argv[3]);
    if (argc == 4 && !wcscmp(argv[1], L"--updated"))
    {
        if (wcscmp(argv[2], L"0.10.0")) return 2;
        std::ofstream("booted.txt") << "ready";
        HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, (std::wstring(L"Local\\RexUpdateStarted-") + argv[3]).c_str());
        if (!event || !SetEvent(event)) return 3;
        CloseHandle(event);
        return 0;
    }
    if (argc != 5) return 4;
    UpdateDismissal dismissal;
    dismissal.until = 999999;
    if (dismissal.Suppresses(L"0.10.0", 100)) return 12;
    dismissal.Dismiss(L"0.10.0", 100);
    if (!dismissal.Suppresses(L"0.10.0", 101) || dismissal.Suppresses(L"0.10.1", 101) ||
        dismissal.Suppresses(L"0.10.0", 100 + 3 * 86400)) return 13;
    fixture = argv[1];
    const auto interrupted = std::filesystem::path(argv[3]).parent_path() / L".rex-update-{test}";
    std::filesystem::create_directory(interrupted);
    std::ofstream(interrupted / L"pending") << "0.10.0";
    if (rex::updates::PendingRecovery(argv[3]) != interrupted / L"backup") return 10;
    std::filesystem::remove(interrupted / L"pending");
    std::filesystem::remove(interrupted);
    if (!rex::updates::PendingRecovery(argv[3]).empty()) return 11;
    const std::wstring hash(argv[2]);
    std::string checksum;
    for (wchar_t c : hash) checksum.push_back(static_cast<char>(c));
    const std::string url = "https://github.com/Rexarater/rex-toolkit/releases/download/v0.10.0/RexsToolkit_v0.10.0.zip";
    auto evaluate = [](const std::string& address, const std::string& digest)
    {
        return UpdateChecker::EvaluateManifest(L"0.9.0", "{\"latestVersion\":\"0.10.0\",\"downloadUrl\":\"" +
            address + "\",\"sha256\":\"" + digest + "\"}");
    };
    using Status = UpdateCheckStatus;
    UpdateCheckRetry retry;
    if (retry.NextDelayMs(Status::NetworkError) != 60000 ||
        retry.NextDelayMs(Status::Timeout) != 300000 ||
        retry.NextDelayMs(Status::TemporaryServerError) != 900000 ||
        retry.NextDelayMs(Status::NetworkError) != 3600000 ||
        retry.NextDelayMs(Status::Timeout) != 3600000) return 15;
    for (auto result : {Status::UpToDate, Status::UpdateAvailable, Status::InvalidJson, Status::InvalidChecksum,
                        Status::ServerError, Status::InvalidUrl, Status::VersionComparisonFailed})
    {
        if (retry.NextDelayMs(result) != 0 || retry.NextDelayMs(Status::Timeout) != 60000) return 16;
    }
    retry.Reset();
    if (retry.NextDelayMs(Status::NetworkError) != 60000) return 17;
    if (evaluate(url, "").status != Status::InvalidChecksum ||
        evaluate(url, std::string(64, 'z')).status != Status::InvalidChecksum ||
        evaluate("http" + url.substr(5), checksum).status != Status::InvalidUrl ||
        evaluate(url + ".other", checksum).status != Status::InvalidUrl ||
        UpdateChecker::EvaluateManifest(L"0.9.0", R"({"latestVersion":"0.9.0","downloadUrl":"legacy"})").status != Status::UpToDate)
        return 5;
    auto release = evaluate(url, checksum);
    if (release.status != Status::UpdateAvailable) return 6;
    const std::string published=R"({"tag_name":"v0.10.0","prerelease":false,"draft":false,"assets":[{"state":"uploaded","size":)" +
        std::to_string(std::filesystem::file_size(fixture)) + R"(,"browser_download_url":")" + url +
        R"(","digest":"sha256:)" + checksum + "\"}]}";
    if (UpdateChecker::ConfirmRelease(release,"{}") ||
        UpdateChecker::ConfirmRelease(release,published+"bad") ||
        UpdateChecker::ConfirmRelease(release,std::string(published).replace(published.find(checksum),64,std::string(64,'z'))) ||
        UpdateChecker::ConfirmRelease(release,std::string(published).replace(published.find("false"),5,"true")) ||
        UpdateChecker::ConfirmRelease(release,std::string(published).replace(published.find(url),url.size(),"other")) ||
        !UpdateChecker::ConfirmRelease(release,published)) return 25;

    rex::updates::PreparedUpdate install;
    install.Prepare(release, argv[3]);
    std::wcerr << install.error << L'\n';
    if (!wcscmp(argv[4], L"reject"))
        return install.error.find(L"SHA-256") != std::wstring::npos && !install.Commit() ? 0 : 7;
    if (!install.error.empty()) return 8;
    if (!wcscmp(argv[4], L"cancel"))
    {
        install.progress.Cancel();
        return !install.Commit() ? 0 : 14;
    }
    return install.Commit() ? 0 : 9;
}
