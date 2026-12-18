#pragma once

#include "UpdateChecker.h"
#include "UpdateDownload.h"
#include <windows.h>
#include <filesystem>

namespace rex::updates
{
std::filesystem::path PendingRecovery(const std::filesystem::path& executable);

class PreparedUpdate
{
public:
    PreparedUpdate() = default;
    ~PreparedUpdate();
    PreparedUpdate(const PreparedUpdate&) = delete;
    PreparedUpdate& operator=(const PreparedUpdate&) = delete;

    void Prepare(const UpdateCheckResult& release, const std::filesystem::path& executable);
    bool Commit();
    DownloadProgress progress;
    std::wstring error;

private:
    HANDLE commit_ = nullptr;
    HANDLE process_ = nullptr;
    bool committed_ = false;
};
}
