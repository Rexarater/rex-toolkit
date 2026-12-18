#include "CacheManager.h"

#include <windows.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>

namespace
{
bool Check(bool condition, const wchar_t* message)
{
    if (!condition)
    {
        std::wcerr << L"FAILED: " << message << L'\n';
    }
    return condition;
}

void WriteFile(const std::filesystem::path& path, std::size_t bytes)
{
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    const std::string data(bytes, 'x');
    stream.write(data.data(), static_cast<std::streamsize>(data.size()));
}
}

int wmain()
{
    bool passed = true;
    const std::filesystem::path root = std::filesystem::temp_directory_path() /
        (L"RexToolkitCacheTests-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
            std::to_wstring(GetTickCount64()));
    std::error_code error;
    std::filesystem::create_directories(root, error);
    if (!Check(!error, L"temporary test directory should be created"))
    {
        return 1;
    }

    const std::wstring firstName = CacheManager::VersionedFileName(1, L"https://example.test/a", L".img");
    const std::wstring repeatedName = CacheManager::VersionedFileName(1, L"https://example.test/a", L"img");
    const std::wstring nextVersionName = CacheManager::VersionedFileName(2, L"https://example.test/a", L"img");
    passed &= Check(firstName == repeatedName, L"cache file names should be deterministic");
    passed &= Check(firstName != nextVersionName, L"cache versions should produce distinct file names");

    const std::filesystem::path ageDirectory = root / L"age";
    std::filesystem::create_directories(ageDirectory, error);
    const std::filesystem::path oldFile = ageDirectory / L"old.bin";
    const std::filesystem::path newFile = ageDirectory / L"new.bin";
    WriteFile(oldFile, 16);
    WriteFile(newFile, 16);
    std::filesystem::last_write_time(
        oldFile,
        std::filesystem::file_time_type::clock::now() - std::chrono::hours(72),
        error);

    CachePrunePolicy agePolicy;
    agePolicy.maxAge = std::chrono::hours(24);
    agePolicy.maxBytes = std::numeric_limits<std::uintmax_t>::max();
    const CacheMaintenanceReport ageReport = CacheManager::PruneDirectory(ageDirectory, agePolicy);
    passed &= Check(!std::filesystem::exists(oldFile), L"expired cache files should be removed");
    passed &= Check(std::filesystem::exists(newFile), L"fresh cache files should be kept");
    passed &= Check(ageReport.removedFiles == 1, L"age pruning should report one removed file");
    WriteFile(oldFile, 16);
    std::filesystem::last_write_time(oldFile, std::filesystem::file_time_type::clock::now() -
        std::chrono::hours(72), error);
    const HANDLE locked = CreateFileW(oldFile.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    passed &= Check(locked != INVALID_HANDLE_VALUE, L"test file should be locked against deletion");
    agePolicy.maxBytes = 16;
    const auto lockedReport = CacheManager::PruneDirectory(ageDirectory, agePolicy);
    if (locked != INVALID_HANDLE_VALUE) CloseHandle(locked);
    passed &= Check(lockedReport.errors == 1 && lockedReport.removedFiles == 1 &&
        lockedReport.reclaimedBytes == 16 && std::filesystem::exists(oldFile) && !std::filesystem::exists(newFile),
        L"locked expired files count toward the budget and are only attempted once");
    CacheManager::Touch(oldFile);
    const auto touched = CacheManager::PruneDirectory(ageDirectory, agePolicy);
    passed &= Check(touched.removedFiles == 0 && touched.errors == 0 && std::filesystem::exists(oldFile),
        L"touch should renew an entry at the size limit");

    const std::filesystem::path sizeDirectory = root / L"size";
    std::filesystem::create_directories(sizeDirectory, error);
    const std::filesystem::path olderFile = sizeDirectory / L"older.bin";
    const std::filesystem::path newerFile = sizeDirectory / L"newer.bin";
    WriteFile(olderFile, 40);
    WriteFile(newerFile, 40);
    std::filesystem::last_write_time(
        olderFile,
        std::filesystem::file_time_type::clock::now() - std::chrono::hours(2),
        error);
    std::filesystem::last_write_time(
        newerFile,
        std::filesystem::file_time_type::clock::now() - std::chrono::hours(1),
        error);

    CachePrunePolicy sizePolicy;
    sizePolicy.maxAge = std::chrono::hours(24 * 365);
    sizePolicy.maxBytes = 40;
    const CacheMaintenanceReport sizeReport = CacheManager::PruneDirectory(sizeDirectory, sizePolicy);
    passed &= Check(!std::filesystem::exists(olderFile), L"size pruning should remove the oldest file first");
    passed &= Check(std::filesystem::exists(newerFile), L"size pruning should retain the newest file");
    passed &= Check(sizeReport.reclaimedBytes == 40, L"size pruning should report reclaimed bytes");
    const std::filesystem::path isolatedLocalAppData = root / L"local";
    const std::filesystem::path isolatedAppData = root / L"roaming";
    const std::filesystem::path isolatedTemp = root / L"temp";
    std::filesystem::create_directories(isolatedLocalAppData, error);
    std::filesystem::create_directories(isolatedAppData, error);
    std::filesystem::create_directories(isolatedTemp, error);
    const std::wstring localAppDataText = isolatedLocalAppData.wstring();
    const std::wstring appDataText = isolatedAppData.wstring();
    const std::wstring tempText = isolatedTemp.wstring();
    passed &= Check(SetEnvironmentVariableW(L"LOCALAPPDATA", localAppDataText.c_str()) != FALSE,
        L"isolated LOCALAPPDATA should be configured");
    passed &= Check(SetEnvironmentVariableW(L"APPDATA", appDataText.c_str()) != FALSE,
        L"isolated APPDATA should be configured");
    passed &= Check(SetEnvironmentVariableW(L"TEMP", tempText.c_str()) != FALSE,
        L"isolated TEMP should be configured");
    passed &= Check(SetEnvironmentVariableW(L"TMP", tempText.c_str()) != FALSE,
        L"isolated TMP should be configured");

    const std::wstring artworkIdentity = L"https://example.test/legacy-cover";
    const std::wstring artworkName = CacheManager::VersionedFileName(1, artworkIdentity, L"img");
    const std::filesystem::path legacyArtworkDirectory =
        isolatedAppData / L"RexsToolkit" / L"anime_covers";
    std::filesystem::create_directories(legacyArtworkDirectory, error);
    const std::filesystem::path legacyArtwork =
        legacyArtworkDirectory / artworkName.substr(std::wstring(L"v1-").size());
    WriteFile(legacyArtwork, 24);

    const std::filesystem::path previewScratch =
        CacheManager::MediaEditorTemporaryRoot() / L"preview-stale" / L"preview.mp4";
    const std::filesystem::path audioScratch =
        CacheManager::AudioAnalysisTemporaryRoot() / L"analysis-stale.wav";
    const std::filesystem::path compressionScratch =
        CacheManager::VideoCompressionTemporaryRoot() / L"job-stale" / L"pass.log";
    std::filesystem::create_directories(previewScratch.parent_path(), error);
    std::filesystem::create_directories(audioScratch.parent_path(), error);
    std::filesystem::create_directories(compressionScratch.parent_path(), error);
    WriteFile(previewScratch, 8);
    WriteFile(audioScratch, 8);
    WriteFile(compressionScratch, 8);
    WriteFile(isolatedTemp / L"keep-me.tmp", 8);

    const CacheMaintenanceReport startupReport = CacheManager::PerformStartupMaintenance();
    const std::filesystem::path migratedArtwork = CacheManager::AnimeArtworkDirectory() / artworkName;
    passed &= Check(std::filesystem::exists(migratedArtwork),
        L"legacy anime artwork should migrate into the versioned cache");
    passed &= Check(!std::filesystem::exists(legacyArtwork),
        L"legacy anime artwork should leave the old cache");
    passed &= Check(!std::filesystem::exists(previewScratch),
        L"stale media preview files should be removed at startup");
    passed &= Check(!std::filesystem::exists(audioScratch),
        L"stale audio-analysis files should be removed at startup");
    passed &= Check(!std::filesystem::exists(compressionScratch),
        L"stale video-compression files should be removed at startup");
    passed &= Check(startupReport.errors == 0, L"startup cache maintenance should finish without errors");
    passed &= Check(startupReport.removedFiles == 3 && startupReport.removedDirectories == 3 &&
        startupReport.reclaimedBytes == 24, L"maintenance counts nested files, scratch folders and legacy migration");
    passed &= Check(std::filesystem::exists(isolatedTemp / L"keep-me.tmp"), L"unrelated temporary files should survive");
    const auto secondRun = CacheManager::PerformStartupMaintenance();
    passed &= Check(secondRun.removedFiles == 0 && secondRun.reclaimedBytes == 0 && secondRun.errors == 0,
        L"running maintenance again should be a no-op");


    const auto app = root / L"app";
    const std::wstring id = L"{EAF4D167-32A9-4E8C-AB30-BC61486CE392}";
    const auto download = isolatedTemp / (L"RexToolkitUpdate-" + id);
    const auto workspace = app / (L".rex-update-" + id);
    const auto markOld = [&](const auto& folder) {
        std::filesystem::last_write_time(folder,
            std::filesystem::file_time_type::clock::now() - std::chrono::hours(48));
    };
    std::filesystem::create_directories(download);
    std::filesystem::create_directories(workspace / L"backup");
    std::filesystem::create_directories(workspace / L"new" / L"tools");
    const auto backup = workspace / L"backup" / L"RexToolkit.exe";
    const auto package = download / L"release.zip";
    WriteFile(backup, 27);
    WriteFile(workspace / L"new" / L"tools" / L"ffmpeg.exe", 45);
    WriteFile(package, 42);
    std::wofstream(workspace / L"cleanup-ok") << id;
    CacheManager::PerformStartupMaintenance(app);
    passed &= Check(std::filesystem::exists(package) && std::filesystem::exists(backup), L"fresh update files survive");
    markOld(workspace);
    markOld(download);
    HANDLE active = CreateEventW(nullptr, TRUE, FALSE, (L"Local\\RexUpdateStop-" + id).c_str());
    CacheManager::PerformStartupMaintenance(app);
    passed &= Check(active && std::filesystem::exists(package) && std::filesystem::exists(backup),
        L"active updates survive regardless of age");
    if (active) CloseHandle(active);
    WriteFile(workspace / L"pending", 4);
    markOld(workspace);
    CacheManager::PerformStartupMaintenance(app);
    passed &= Check(!std::filesystem::exists(download) && std::filesystem::exists(backup),
        L"orphaned downloads are removed but pending recovery always wins");
    std::filesystem::remove(workspace / L"pending");
    std::filesystem::remove(workspace / L"cleanup-ok");
    markOld(workspace);
    CacheManager::PerformStartupMaintenance(app);
    passed &= Check(std::filesystem::exists(backup), L"unmarked backups are retained");
    std::wofstream(workspace / L"cleanup-ok") << id;
    markOld(workspace);
    const HANDLE busy = CreateFileW(backup.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CacheManager::PerformStartupMaintenance(app);
    passed &= Check(busy != INVALID_HANDLE_VALUE && std::filesystem::exists(backup) &&
        std::filesystem::exists(workspace / L"cleanup-ok"), L"locked backup remains eligible for a later pass");
    if (busy != INVALID_HANDLE_VALUE) CloseHandle(busy);
    markOld(workspace);
    const auto legacy = isolatedTemp / L"RexToolkitUpdate_10243";
    const auto extracted = isolatedTemp / L"RexToolkitUpdateExtract_1234567890abcdef1234567890abcdef";
    const auto unrelated = isolatedTemp / L"RexToolkitUpdate-{not-a-guid}";
    for (const auto& folder : {legacy, unrelated, download}) std::filesystem::create_directories(folder);
    WriteFile(legacy / L"RexsToolkitUpdate.zip", 32);
    WriteFile(unrelated / L"release.zip", 8);
    WriteFile(download / L"personal.txt", 13);
    std::filesystem::create_directories(extracted / L"RexsToolkit_v0.9.0");
    WriteFile(extracted / L"RexsToolkit_v0.9.0" / L"RexToolkit.exe", 40);
    for (const auto& folder : {legacy, extracted, unrelated, download}) markOld(folder);
    CacheManager::PerformStartupMaintenance(extracted / L"RexsToolkit_v0.9.0");
    passed &= Check(std::filesystem::exists(extracted / L"RexsToolkit_v0.9.0" / L"RexToolkit.exe"),
        L"never remove the running toolkit from a legacy extraction folder");
    CacheManager::PerformStartupMaintenance(app);
    passed &= Check(!std::filesystem::exists(workspace) && !std::filesystem::exists(legacy) &&
        !std::filesystem::exists(extracted), L"abandoned installer files and unlocked leftovers are removed");
    passed &= Check(std::filesystem::exists(unrelated / L"release.zip") &&
        std::filesystem::exists(download / L"personal.txt"), L"unknown files and lookalike directories survive");

    std::filesystem::remove_all(root, error);
    if (passed)
    {
        std::wcout << L"Cache manager tests passed.\n";
        return 0;
    }
    return 1;
}
