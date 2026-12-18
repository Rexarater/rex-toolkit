#pragma once

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <string>

namespace rex::updates
{
struct DownloadProgress
{
    DownloadProgress();
    ~DownloadProgress();
    DownloadProgress(const DownloadProgress&) = delete;
    DownloadProgress& operator=(const DownloadProgress&) = delete;

    std::atomic<uint64_t> received{0};
    std::atomic<uint64_t> total{0};
    std::atomic_bool verifying{false};
    std::wstring token;
    HANDLE stop = nullptr;

    bool Cancelled() const { return stop && WaitForSingleObject(stop, 0) == WAIT_OBJECT_0; }
    void Cancel() { if (stop) SetEvent(stop); }
};

bool DownloadPackage(const std::wstring& url, const std::filesystem::path& path, DownloadProgress& progress);
}
