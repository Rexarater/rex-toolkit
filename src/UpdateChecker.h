#pragma once

#include <string>
#include <vector>

struct SemanticVersion
{
    int major = 0;
    int minor = 0;
    int patch = 0;

    static bool TryParse(const std::wstring& text, SemanticVersion& version);
    int CompareTo(const SemanticVersion& other) const;
};

struct ReleaseNotes
{
    std::vector<std::wstring> entries;
    std::vector<std::wstring> features;
    std::wstring greeting;
    std::wstring signature;
};

struct UpdateInfo
{
    std::wstring latestVersion;
    std::wstring downloadUrl;
    std::wstring sha256;
    ReleaseNotes releaseNotes;
};

struct UpdateDismissal
{
    std::wstring version;
    long long until = 0;

    void Dismiss(const std::wstring& release, long long now)
    {
        version = release;
        until = now + 3LL * 24 * 60 * 60;
    }

    bool Suppresses(const std::wstring& release, long long now) const
    {
        return !version.empty() && version == release && now < until;
    }
};

enum class UpdateCheckStatus
{
    UpToDate,
    UpdateAvailable,
    NetworkError,
    Timeout,
    InvalidUrl,
    InvalidJson,
    MissingLatestVersion,
    MissingDownloadUrl,
    InvalidChecksum,
    UnconfirmedRelease,
    ServerError,
    TemporaryServerError,
    VersionComparisonFailed
};

// One delay per failed check. An offline session eventually checks only hourly.
class UpdateCheckRetry
{
public:
    unsigned NextDelayMs(UpdateCheckStatus status);
    void Reset() { attempt_ = 0; }

private:
    unsigned attempt_ = 0;
};

struct UpdateCheckResult
{
    UpdateCheckStatus status = UpdateCheckStatus::NetworkError;
    std::wstring currentVersion;
    std::wstring latestVersion;
    std::wstring downloadUrl;
    std::wstring sha256;
    ReleaseNotes releaseNotes;
    std::wstring errorMessage;
    unsigned long long publishedBytes = 0;
};

class UpdateChecker
{
public:
    UpdateCheckResult CheckForUpdates(const std::wstring& currentVersion, const std::wstring& manifestUrl) const;
    static UpdateCheckResult EvaluateManifest(const std::wstring& currentVersion, const std::string& json);
    static bool IsReleasePackage(const UpdateCheckResult& result);
    static bool ConfirmRelease(UpdateCheckResult& result, const std::string& published);

private:
    static bool FetchUrl(const std::wstring& url, std::string& responseBody, std::wstring& errorMessage, UpdateCheckStatus& errorStatus);
    static bool ParseUpdateInfo(const std::string& json, UpdateInfo& info, UpdateCheckResult& result);
};
