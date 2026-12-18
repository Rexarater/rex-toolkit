#pragma once
#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <fstream>
#include <string>
#include <cwctype>
#include <vector>
#include <wrl/client.h>

inline constexpr UINT settingsStorageDone = WM_APP + 746;
inline constexpr int settingsHotkey = 0x4321;

namespace rex::settings
{
namespace fs = std::filesystem;
inline bool ReadPreferences(const fs::path& path, std::string& data)
{
    data.clear();
    HANDLE file = CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ | FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (file == INVALID_HANDLE_VALUE)
    {
        auto error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
    }
    LARGE_INTEGER size{};
    DWORD read = 0;
    bool ok = GetFileSizeEx(file,&size) && size.QuadPart <= 1024*1024;
    if (ok)
    {
        data.resize(static_cast<size_t>(size.QuadPart));
        ok = ReadFile(file,data.data(),static_cast<DWORD>(data.size()),&read,nullptr) && read == data.size();
    }
    CloseHandle(file);
    return ok;
}

// Only cooperating writers can hold the sibling lock. Refuse stale snapshots.
inline bool WritePreferences(const fs::path& path, const std::string& data, std::string& previous)
{
    if (data.empty() || data.size() > 1024*1024) return false;
    const auto lockName = path.wstring() + L".lock";
    HANDLE lock = CreateFileW(lockName.c_str(),DELETE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,nullptr);
    if (lock==INVALID_HANDLE_VALUE) return false;
    const auto temp = path.wstring() + L".writing-" + std::to_wstring(GetCurrentProcessId()) +
        L"-" + std::to_wstring(GetTickCount64());
    HANDLE file = CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (file == INVALID_HANDLE_VALUE) { CloseHandle(lock); return false; }
    std::string current;
    DWORD written = 0;
    bool ok = ReadPreferences(path,current) && current == previous &&
        WriteFile(file,data.data(),static_cast<DWORD>(data.size()),&written,nullptr) &&
        written == data.size() && FlushFileBuffers(file);
    CloseHandle(file);
    if (ok) ok = MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
    if (!ok) DeleteFileW(temp.c_str());
    else previous = data;
    CloseHandle(lock);
    return ok;
}

inline bool Writable(const fs::path& path)
{
    if (!path.is_absolute() || path.wstring().find_first_of(L"\n\r") != std::wstring::npos) return false;
    GUID guid{};
    wchar_t token[48]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid,token,48)) return false;
    HANDLE file = CreateFileW((path/token).c_str(),GENERIC_WRITE | DELETE,0,nullptr,CREATE_NEW,
        FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    CloseHandle(file);
    return true;
}

enum class LinkState { Missing, Owned, Unavailable };
inline LinkState ShortcutAt(const fs::path& executable, const fs::path& path, bool change)
{
    using Microsoft::WRL::ComPtr;
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> persist;
    if (FAILED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&link))) ||
        FAILED(link.As(&persist))) return LinkState::Unavailable;
    constexpr auto description = L"Rex's Toolkit launcher (RexToolkit)";
    auto attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES)
    {
        if (GetLastError()!=ERROR_FILE_NOT_FOUND) return LinkState::Unavailable;
        if (!change) return LinkState::Missing;
        if (FAILED(link->SetPath(executable.c_str())) || FAILED(link->SetDescription(description)) ||
            FAILED(link->SetWorkingDirectory(executable.parent_path().c_str()))) return LinkState::Unavailable;
        const auto tmp = path.wstring()+L".new.lnk";
        HANDLE file = CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (file == INVALID_HANDLE_VALUE) return LinkState::Unavailable;
        CloseHandle(file);
        if (SUCCEEDED(persist->Save(tmp.c_str(),TRUE)) && MoveFileW(tmp.c_str(),path.c_str()))
            return LinkState::Owned;
        DeleteFileW(tmp.c_str());
        return LinkState::Unavailable;
    }
    wchar_t target[MAX_PATH]{}, desc[256]{}, args[256]{};
    if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) || FAILED(persist->Load(path.c_str(),STGM_READ)) ||
        FAILED(link->GetDescription(desc,256)) || wcscmp(desc,description) ||
        FAILED(link->GetPath(target,MAX_PATH,nullptr,SLGP_RAWPATH)) || _wcsicmp(target,executable.c_str()) ||
        FAILED(link->GetArguments(args,256)) || *args) return LinkState::Unavailable;
    return change && DeleteFileW(path.c_str()) ? LinkState::Missing : LinkState::Owned;
}

inline LinkState Shortcut(const fs::path& executable, bool desktop, bool change=false)
{
    PWSTR root = nullptr;
    if (FAILED(SHGetKnownFolderPath(desktop ? FOLDERID_Desktop : FOLDERID_Programs,0,nullptr,&root)))
        return LinkState::Unavailable;
    const fs::path path = fs::path(root)/L"Rex's Toolkit.lnk";
    CoTaskMemFree(root);
    return ShortcutAt(executable,path,change);
}

inline bool Artwork(const std::wstring& name)
{
    return name.size() >= 8 && name.size() <= 23 && name.substr(0,3)==L"v1-" &&
        name.substr(name.size()-4)==L".img" &&
        name.find_first_not_of(L"0123456789abcdef",3)==name.size()-4;
}

struct Measurement { uintmax_t bytes=0, removable=0, removed=0; bool partial=false; };
inline Measurement Measure(const fs::path& root, const fs::path& artwork={}, uintmax_t allowance=0)
{
    Measurement result;
    if (!root.is_absolute()) { result.partial=true; return result; }
    std::error_code ec;
    auto attrs = GetFileAttributesW(root.c_str());
    if (attrs==INVALID_FILE_ATTRIBUTES)
    {
        auto error=GetLastError();
        result.partial=error!=ERROR_FILE_NOT_FOUND && error!=ERROR_PATH_NOT_FOUND;
        return result;
    }
    if (attrs & FILE_ATTRIBUTE_REPARSE_POINT) { result.partial=true; return result; }
    size_t scanned=0;
    for (fs::recursive_directory_iterator it(root,ec),end; !ec && it!=end; it.increment(ec))
    {
        const auto& path=it->path();
        if (++scanned>50000) { result.partial=true; break; }
        auto attributes=GetFileAttributesW(path.c_str());
        if (attributes & FILE_ATTRIBUTE_REPARSE_POINT)
        {
            it.disable_recursion_pending();
            result.partial=true;
            continue;
        }
        if (!it->is_regular_file(ec)) continue;
        auto bytes=it->file_size(ec);
        if (ec) break;
        if (path.parent_path()==artwork && Artwork(path.filename().wstring()))
        {
            if (allowance && bytes<=allowance)
            {
                HANDLE file=CreateFileW(path.c_str(),DELETE,0,nullptr,OPEN_EXISTING,
                    FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_DELETE_ON_CLOSE,nullptr);
                if (file!=INVALID_HANDLE_VALUE)
                {
                    CloseHandle(file);
                    result.removed+=bytes;
                    allowance-=bytes;
                    continue;
                }
                result.partial=true;
            }
            result.removable+=bytes;
        }
        result.bytes+=bytes;
    }
    result.partial |= bool(ec);
    return result;
}
}
