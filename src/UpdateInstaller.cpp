#include "UpdateInstaller.h"
#include "resource.h"

#include <cstring>
#include <fstream>
#include <memory>
#include <vector>

namespace rex::updates
{
namespace
{
namespace fs = std::filesystem;
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

struct DownloadFolder
{
    fs::path path;
    ~DownloadFolder()
    {
        std::error_code ignored;
        for (const auto* name : { L"release.zip", L"install.ps1", L"error.txt" })
            fs::remove(path / name, ignored);
        fs::remove(path, ignored);
    }
};

std::wstring InstallerError(const fs::path& path)
{
    std::ifstream stream(path, std::ios::binary);
    wchar_t buffer[2048]{};
    stream.read(reinterpret_cast<char*>(buffer), sizeof(buffer));
    if (stream.gcount() > 2 && buffer[0] == 0xfeff)
        return std::wstring(buffer + 1, static_cast<size_t>(stream.gcount()) / sizeof(wchar_t) - 1);
    return L"The update could not be prepared. Check that Windows PowerShell can run and the app folder is writable.";
}

// Hold a read lock on the exact embedded script until the installer has loaded it.
Handle WriteInstaller(const fs::path& path)
{
    HRSRC id = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_UPDATE_INSTALLER), RT_RCDATA);
    DWORD size = id ? SizeofResource(nullptr, id) : 0;
    const auto* bytes = size ? static_cast<const char*>(LockResource(LoadResource(nullptr, id))) : nullptr;
    Handle lock(nullptr, CloseHandle);
    if (!bytes) return lock;
    std::ofstream script(path, std::ios::binary);
    script.write(bytes, size);
    script.close();
    if (!script) return lock;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return lock;
    lock.reset(file);
    std::vector<char> contents(size + 1);
    DWORD count = 0;
    if (!ReadFile(file, contents.data(), size + 1, &count, nullptr) ||
        count != size || memcmp(contents.data(), bytes, size) != 0)
        lock.reset();
    return lock;
}
}

fs::path PendingRecovery(const fs::path& executable)
{
    // A hard shutdown can interrupt even the rollback handler. Never execute or
    // restore untrusted files found by a directory scan.
    const auto directory = executable.parent_path();
    if (directory.empty()) return {};
    WIN32_FIND_DATAW entry{};
    HANDLE search = FindFirstFileW((directory / L".rex-update-{*}").c_str(), &entry);
    if (search == INVALID_HANDLE_VALUE) return {};
    fs::path pending;
    do
    {
        const auto path = directory / entry.cFileName;
        std::error_code ignored;
        if ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            !(entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
            fs::is_regular_file(path / L"pending", ignored))
        {
            pending = path / L"backup";
            break;
        }
    } while (FindNextFileW(search, &entry));
    FindClose(search);
    return pending;
}

PreparedUpdate::~PreparedUpdate()
{
    if (!committed_) progress.Cancel();
    if (process_) CloseHandle(process_);
    if (commit_) CloseHandle(commit_);
}

bool PreparedUpdate::Commit()
{
    committed_ = !progress.Cancelled() && error.empty() && process_ && commit_ &&
        WaitForSingleObject(process_, 0) == WAIT_TIMEOUT && SetEvent(commit_);
    return committed_;
}

void PreparedUpdate::Prepare(const UpdateCheckResult& release, const fs::path& executable)
try
{
    error = L"Invalid release URL or SHA-256 checksum.";
    if (release.status != UpdateCheckStatus::UpdateAvailable || !UpdateChecker::IsReleasePackage(release)) return;
    error = L"The release was not confirmed against the published asset. Check for updates again.";
    if (!release.publishedBytes) return;
    if (_wcsicmp(executable.filename().c_str(), L"RexToolkit.exe") != 0)
    {
        error = L"Please restore the original filename RexToolkit.exe before updating.";
        return;
    }

    error = L"Could not create the temporary update folder.";
    if (!progress.stop || progress.Cancelled()) return;
    const auto& token = progress.token;
    const auto path = fs::temp_directory_path() / (L"RexToolkitUpdate-" + token);
    if (!fs::create_directory(path)) return;
    DownloadFolder folder{path};

    error = L"The update download failed. Check your connection and available disk space.";
    const auto zip = path / L"release.zip";
    if (!DownloadPackage(release.downloadUrl, zip, progress) || progress.Cancelled()) return;
    error = L"The download size differs from the published package. Installation blocked.";
    if (fs::file_size(zip)!=release.publishedBytes) return;
    progress.verifying = true;

    error = L"Could not start the Windows PowerShell update installer.";
    const auto script = path / L"install.ps1";
    auto scriptLock = WriteInstaller(script);
    if (!scriptLock) return;
    Handle ready(CreateEventW(nullptr, TRUE, FALSE, (L"Local\\RexUpdateReady-" + token).c_str()), CloseHandle);
    commit_ = CreateEventW(nullptr, TRUE, FALSE, (L"Local\\RexUpdateCommit-" + token).c_str());
    if (!ready || !commit_) return;

    wchar_t system[MAX_PATH]{};
    const UINT length = GetSystemDirectoryW(system, MAX_PATH);
    if (!length || length >= MAX_PATH) return;
    const auto shell = fs::path(system) / L"WindowsPowerShell\\v1.0\\powershell.exe";
    std::wstring command = L"\"" + shell.wstring() +
        L"\" -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" + script.wstring() +
        L"\" -ParentId " + std::to_wstring(GetCurrentProcessId()) + L" -AppExe \"" + executable.wstring() +
        L"\" -Version " + release.latestVersion + L" -Digest " + release.sha256 + L" -Token " + token;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(shell.c_str(), command.data(), nullptr, nullptr, FALSE,
        CREATE_NO_WINDOW, nullptr, system, &startup, &process)) return;
    CloseHandle(process.hThread);
    process_ = process.hProcess;
    const HANDLE handles[] = { process_, ready.get(), progress.stop };
    const DWORD wait = WaitForMultipleObjects(3, handles, FALSE, 180000);
    if (wait == WAIT_OBJECT_0 + 1) error.clear();
    else if (wait == WAIT_OBJECT_0 + 2) WaitForSingleObject(process_, 2000);
    else if (wait == WAIT_TIMEOUT) error = L"Preparing the update took too long.";
    else error = InstallerError(path / L"error.txt");
}
catch (const std::exception&)
{
    if (error.empty()) error = L"The update could not be prepared.";
}
}
