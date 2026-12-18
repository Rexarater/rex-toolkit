#include "CacheManager.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string_view>
#include <system_error>
#include <vector>

namespace
{
constexpr std::uintmax_t kAnimeArtworkMaxBytes = 256ull * 1024ull * 1024ull;
constexpr auto kAnimeArtworkMaxAge = std::chrono::hours(24 * 120);

struct CacheFile
{
    std::filesystem::path path;
    std::filesystem::file_time_type modified;
    std::uintmax_t bytes = 0;
};

std::filesystem::path EnvironmentDirectory(const wchar_t* name)
{
    std::array<wchar_t, 32768> buffer {};
    const DWORD length = GetEnvironmentVariableW(name, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= static_cast<DWORD>(buffer.size()))
    {
        return {};
    }
    return std::filesystem::path(buffer.data());
}

std::filesystem::path WindowsTemporaryDirectory()
{
    std::array<wchar_t, 32768> buffer {};
    const DWORD length = GetTempPathW(static_cast<DWORD>(buffer.size()), buffer.data());
    if (length > 0 && length < static_cast<DWORD>(buffer.size()))
    {
        return std::filesystem::path(buffer.data());
    }

    std::error_code error;
    const std::filesystem::path fallback = std::filesystem::temp_directory_path(error);
    return error ? std::filesystem::path {} : fallback;
}

unsigned long long StableHash(const std::wstring& value)
{
    unsigned long long hash = 1469598103934665603ull;
    for (wchar_t character : value)
    {
        hash ^= static_cast<unsigned long long>(character);
        hash *= 1099511628211ull;
    }
    return hash;
}

bool IsLocalDirectory(const std::filesystem::path& directory)
{
    const DWORD attributes = GetFileAttributesW(directory.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) &&
        !(attributes & FILE_ATTRIBUTE_REPARSE_POINT);
}

enum class CleanupScope { Owned, TemporaryRoot, AppRoot, UpdateWorkspace };

bool IsUpdateToken(std::wstring_view token)
{
    if (token.size() != 38 || token.front() != L'{' || token.back() != L'}') return false;
    for (size_t i = 1; i < 37; ++i)
    {
        if (i == 9 || i == 14 || i == 19 || i == 24)
        {
            if (token[i] != L'-') return false;
        }
        else if (std::wstring_view(L"0123456789abcdefABCDEF").find(token[i]) == std::wstring_view::npos)
            return false;
    }
    return true;
}

// Only reclaim abandoned updater workspaces with a known layout. In particular,
// never infer that a backup is disposable just because it is old.
bool StaleUpdateFolder(const std::filesystem::path& path, std::wstring_view name, bool appRoot,
    const std::filesystem::path& appDirectory)
{
    constexpr std::wstring_view appPrefix = L".rex-update-";
    constexpr std::wstring_view tempPrefix = L"RexToolkitUpdate-";
    constexpr std::wstring_view oldPrefix = L"RexToolkitUpdate_";
    constexpr std::wstring_view extractPrefix = L"RexToolkitUpdateExtract_";
    const auto prefix = appRoot ? appPrefix : tempPrefix;
    const bool old = !appRoot && name.rfind(oldPrefix, 0) == 0;
    const bool extract = !appRoot && name.rfind(extractPrefix, 0) == 0;
    if (!old && !extract && name.rfind(prefix, 0) != 0) return false;
    const auto token = name.substr(old ? oldPrefix.size() : extract ? extractPrefix.size() : prefix.size());
    if (old)
    {
        if (token.empty() || token.size() > 10 || token.find_first_not_of(L"0123456789") != token.npos) return false;
    }
    else if (extract)
    {
        if (token.size() != 32 || token.find_first_not_of(L"0123456789abcdefABCDEF") != token.npos) return false;
    }
    else if (!IsUpdateToken(token)) return false;

    if (!IsLocalDirectory(path)) return false;
    std::error_code error;
    const auto modified = std::filesystem::last_write_time(path, error);
    if (error || modified > std::filesystem::file_time_type::clock::now() - std::chrono::hours(24)) return false;
    if (!old && !extract)
    {
        HANDLE active = OpenEventW(SYNCHRONIZE, FALSE, (L"Local\\RexUpdateStop-" + std::wstring(token)).c_str());
        if (active) { CloseHandle(active); return false; }
        if (GetLastError() != ERROR_FILE_NOT_FOUND) return false;
    }

    bool backup = false, disposable = false;
    for (std::filesystem::directory_iterator it(path, error), end; !error && it != end; it.increment(error))
    {
        const auto& child = it->path();
        const auto file = child.filename().wstring();
        const DWORD attributes = GetFileAttributesW(child.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
        const bool directory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (appRoot)
        {
            if (directory && file == L"new") continue;
            if (directory && file == L"backup") { backup = true; continue; }
            if (!directory && file == L"cleanup-ok" && it->file_size(error) == token.size() && !error)
            {
                std::wifstream marker(child);
                std::wstring value;
                if (!(marker >> value) || value != token) return false;
                disposable = true;
                continue;
            }
            return false; // Includes pending recovery and unknown files.
        }
        if (extract)
        {
            constexpr std::wstring_view release = L"RexsToolkit_v";
            if (!directory || file.rfind(release, 0) != 0 || file.size() <= release.size() ||
                file.find_first_not_of(L"0123456789.", release.size()) != file.npos ||
                !std::filesystem::is_regular_file(child / L"RexToolkit.exe", error) || error) return false;
            if (!appDirectory.empty() && (std::filesystem::equivalent(child, appDirectory, error) || error))
                return false;
            for (std::filesystem::directory_iterator part(child, error), last; !error && part != last; part.increment(error))
            {
                const auto item = part->path().filename();
                if (item != L"RexToolkit.exe" && item != L"THIRD_PARTY_LICENSES.md" && item != L"assets" &&
                    item != L"tools" && item != L"docs") return false;
            }
            if (error) return false;
        }
        else if (directory) return false;
        else if (old)
        {
            if (file != L"RexsToolkitUpdate.zip" && file != L"install_rex_toolkit_update.ps1" &&
                file != L"install_rex_toolkit_update.log") return false;
        }
        else if (file != L"release.zip" && file != L"install.ps1" && file != L"error.txt") return false;
    }
    return !error && (!backup || disposable);
}

// Delete and account for each entry in one traversal. A junction or symlink
// inside a scratch folder must never lead cleanup into another directory.
CacheMaintenanceReport RemoveOwnedDirectoryContents(
    const std::filesystem::path& directory, CleanupScope scope = CleanupScope::Owned,
    const std::filesystem::path& appDirectory = {})
{
    CacheMaintenanceReport report;
    if (!IsLocalDirectory(directory)) return report;
    std::error_code error;
    for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
    {
        const auto& path = it->path();
        if (scope == CleanupScope::TemporaryRoot || scope == CleanupScope::AppRoot)
        {
            const auto name = path.filename().wstring();
            const bool legacyScratch = scope == CleanupScope::TemporaryRoot &&
                (name.rfind(L"RexToolkitAudio_", 0) == 0 || name.rfind(L"RexToolkitVideoCompression_", 0) == 0);
            if (!legacyScratch && !StaleUpdateFolder(path, name, scope == CleanupScope::AppRoot, appDirectory)) continue;
        }
        if (scope == CleanupScope::UpdateWorkspace && path.filename() == L"cleanup-ok") continue;
        const DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES)
        {
            ++report.errors;
            continue;
        }
        if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;

        std::error_code entryError;
        if (attributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            const auto contents = RemoveOwnedDirectoryContents(path,
                scope == CleanupScope::AppRoot ? CleanupScope::UpdateWorkspace : CleanupScope::Owned);
            report.Merge(contents);
            if (contents.errors) continue;
            if (scope == CleanupScope::AppRoot)
            {
                const auto marker = path / L"cleanup-ok";
                const auto bytes = std::filesystem::file_size(marker, entryError);
                if (!entryError && std::filesystem::remove(marker, entryError))
                {
                    ++report.examinedFiles;
                    ++report.removedFiles;
                    report.reclaimedBytes += bytes;
                }
            }
            if (std::filesystem::remove(path, entryError)) ++report.removedDirectories;
        }
        else
        {
            ++report.examinedFiles;
            const auto bytes = it->file_size(entryError);
            if (!entryError && std::filesystem::remove(path, entryError))
            {
                ++report.removedFiles;
                report.reclaimedBytes += bytes;
            }
        }
        if (entryError) ++report.errors;
    }
    if (error) ++report.errors;
    return report;
}

CacheMaintenanceReport MigrateLegacyAnimeArtwork()
{
    CacheMaintenanceReport report;
    const std::filesystem::path appData = EnvironmentDirectory(L"APPDATA");
    if (appData.empty())
    {
        return report;
    }

    const std::filesystem::path legacy = appData / L"RexsToolkit" / L"anime_covers";
    std::error_code error;
    if (!IsLocalDirectory(legacy))
    {
        return report;
    }

    const std::filesystem::path destination = CacheManager::AnimeArtworkDirectory();
    std::filesystem::create_directories(destination, error);
    if (error || !IsLocalDirectory(destination))
    {
        ++report.errors;
        return report;
    }

    std::filesystem::directory_iterator iterator(
        legacy,
        std::filesystem::directory_options::skip_permission_denied,
        error);
    const std::filesystem::directory_iterator end;
    while (!error && iterator != end)
    {
        const std::filesystem::file_status status = iterator->symlink_status(error);
        if (!error && std::filesystem::is_regular_file(status))
        {
            ++report.examinedFiles;
            const std::filesystem::path source = iterator->path();
            const std::filesystem::path target = destination / (L"v1-" + source.filename().wstring());
            std::error_code targetError;
            if (std::filesystem::exists(target, targetError))
            {
                std::filesystem::remove(source, targetError);
            }
            else
            {
                std::filesystem::rename(source, target, targetError);
                if (targetError)
                {
                    targetError.clear();
                    std::filesystem::copy_file(source, target, std::filesystem::copy_options::none, targetError);
                    if (!targetError)
                    {
                        std::filesystem::remove(source, targetError);
                    }
                }
            }
            if (targetError)
            {
                ++report.errors;
            }
        }
        error.clear();
        iterator.increment(error);
    }
    if (error)
    {
        ++report.errors;
    }

    error.clear();
    if (std::filesystem::remove(legacy, error))
    {
        ++report.removedDirectories;
    }
    return report;
}
}

void CacheMaintenanceReport::Merge(const CacheMaintenanceReport& other)
{
    examinedFiles += other.examinedFiles;
    removedFiles += other.removedFiles;
    removedDirectories += other.removedDirectories;
    reclaimedBytes += other.reclaimedBytes;
    errors += other.errors;
}

std::wstring CacheMaintenanceReport::Summary() const
{
    std::wostringstream stream;
    stream << L"Rex's Toolkit cache maintenance: examined " << examinedFiles
           << L", removed " << removedFiles << L" file(s) and "
           << removedDirectories << L" director"
           << (removedDirectories == 1 ? L"y" : L"ies")
           << L", reclaimed " << std::fixed << std::setprecision(1)
           << static_cast<double>(reclaimedBytes) / (1024.0 * 1024.0)
           << L" MB, errors " << errors << L".";
    return stream.str();
}

std::filesystem::path CacheManager::PersistentRoot()
{
    std::filesystem::path localAppData = EnvironmentDirectory(L"LOCALAPPDATA");
    if (localAppData.empty())
    {
        localAppData = EnvironmentDirectory(L"APPDATA");
    }
    return localAppData.empty()
        ? std::filesystem::path(L".") / L"cache"
        : localAppData / L"RexToolkit" / L"Cache";
}

std::filesystem::path CacheManager::AnimeArtworkDirectory()
{
    return PersistentRoot() / L"anime-artwork-v1";
}

std::filesystem::path CacheManager::TemporaryRoot()
{
    const std::filesystem::path temporary = WindowsTemporaryDirectory();
    return temporary.empty() ? std::filesystem::path {} : temporary / L"RexToolkit";
}

std::filesystem::path CacheManager::MediaEditorTemporaryRoot()
{
    const std::filesystem::path root = TemporaryRoot();
    return root.empty() ? std::filesystem::path {} : root / L"MediaEditor";
}

std::filesystem::path CacheManager::AudioAnalysisTemporaryRoot()
{
    const std::filesystem::path root = TemporaryRoot();
    return root.empty() ? std::filesystem::path {} : root / L"audio-analysis";
}

std::filesystem::path CacheManager::VideoCompressionTemporaryRoot()
{
    const std::filesystem::path root = TemporaryRoot();
    return root.empty() ? std::filesystem::path {} : root / L"video-compression";
}

std::wstring CacheManager::VersionedFileName(
    unsigned int version,
    const std::wstring& identity,
    const std::wstring& extension)
{
    std::wstring normalizedExtension = extension;
    while (!normalizedExtension.empty() && normalizedExtension.front() == L'.')
    {
        normalizedExtension.erase(normalizedExtension.begin());
    }

    std::wostringstream stream;
    stream << L"v" << version << L"-" << std::hex << StableHash(identity);
    if (!normalizedExtension.empty())
    {
        stream << L"." << normalizedExtension;
    }
    return stream.str();
}

void CacheManager::Touch(const std::filesystem::path& path)
{
    std::error_code error;
    std::filesystem::last_write_time(path, std::filesystem::file_time_type::clock::now(), error);
}

CacheMaintenanceReport CacheManager::PruneDirectory(
    const std::filesystem::path& directory,
    const CachePrunePolicy& policy)
{
    CacheMaintenanceReport report;
    std::error_code error;
    if (!IsLocalDirectory(directory))
    {
        return report;
    }

    std::vector<CacheFile> files;
    std::uintmax_t totalBytes = 0;
    const auto now = std::filesystem::file_time_type::clock::now();
    const auto evict = [&](const CacheFile& file)
    {
        std::error_code removeError;
        if (std::filesystem::remove(file.path, removeError))
        {
            ++report.removedFiles;
            report.reclaimedBytes += file.bytes;
        }
        if (removeError) ++report.errors;
        return !removeError; // A file removed concurrently also frees space.
    };

    for (std::filesystem::directory_iterator it(directory, error), end; !error && it != end; it.increment(error))
    {
        std::error_code entryError;
        if (std::filesystem::is_regular_file(it->symlink_status(entryError)))
        {
            CacheFile file;
            file.path = it->path();
            file.bytes = it->file_size(entryError);
            if (!entryError) file.modified = it->last_write_time(entryError);
            if (!entryError)
            {
                ++report.examinedFiles;
                const bool expired = now - file.modified > policy.maxAge;
                if (expired && evict(file)) continue;
                totalBytes += std::min(file.bytes, std::numeric_limits<std::uintmax_t>::max() - totalBytes);
                // Count locked expired files against the budget, but don't retry them.
                if (!expired && file.bytes) files.push_back(std::move(file));
            }
        }
        if (entryError) ++report.errors;
    }
    if (error) ++report.errors;
    if (totalBytes <= policy.maxBytes) return report;

    std::sort(files.begin(), files.end(), [](const CacheFile& left, const CacheFile& right)
    {
        if (left.modified == right.modified) return left.path < right.path;
        return left.modified < right.modified;
    });
    for (const auto& file : files)
    {
        if (totalBytes <= policy.maxBytes) break;
        if (evict(file)) totalBytes -= file.bytes;
    }
    return report;
}

CacheMaintenanceReport CacheManager::PerformStartupMaintenance(const std::filesystem::path& appDirectory)
{
    CacheMaintenanceReport report;
    report.Merge(MigrateLegacyAnimeArtwork());

    CachePrunePolicy artworkPolicy;
    artworkPolicy.maxAge = kAnimeArtworkMaxAge;
    artworkPolicy.maxBytes = kAnimeArtworkMaxBytes;
    report.Merge(PruneDirectory(AnimeArtworkDirectory(), artworkPolicy));

    report.Merge(RemoveOwnedDirectoryContents(MediaEditorTemporaryRoot()));
    report.Merge(RemoveOwnedDirectoryContents(AudioAnalysisTemporaryRoot()));
    report.Merge(RemoveOwnedDirectoryContents(VideoCompressionTemporaryRoot()));

    const std::filesystem::path windowsTemp = WindowsTemporaryDirectory();
    if (!windowsTemp.empty())
    {
        report.Merge(RemoveOwnedDirectoryContents(windowsTemp, CleanupScope::TemporaryRoot, appDirectory));
    }
    if (!appDirectory.empty())
        report.Merge(RemoveOwnedDirectoryContents(appDirectory, CleanupScope::AppRoot));
    return report;
}
