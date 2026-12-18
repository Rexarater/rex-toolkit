#include "UpdateDownload.h"

#include <winhttp.h>
#include <array>
#include <fstream>
#include <memory>

namespace rex::updates
{
DownloadProgress::DownloadProgress()
{
    GUID guid{};
    wchar_t id[39]{};
    if (SUCCEEDED(CoCreateGuid(&guid)) && StringFromGUID2(guid, id, 39))
    {
        token = id;
        stop = CreateEventW(nullptr, TRUE, FALSE, (L"Local\\RexUpdateStop-" + token).c_str());
    }
}

DownloadProgress::~DownloadProgress()
{
    if (stop) CloseHandle(stop);
}

namespace
{
using Internet = std::unique_ptr<void, decltype(&WinHttpCloseHandle)>;
using Event = std::unique_ptr<void, decltype(&CloseHandle)>;

// One operation at a time. Async WinHTTP lets the worker also wait for Cancel
// during DNS resolution, redirects and stalled reads.
struct Request
{
    Event complete{CreateEventW(nullptr, FALSE, FALSE, nullptr), CloseHandle};
    Event closed{CreateEventW(nullptr, TRUE, FALSE, nullptr), CloseHandle};
    std::array<char, 65536> buffer{};
    DWORD status = 0;
    DWORD bytes = 0;
    HINTERNET handle = nullptr;

    static void CALLBACK Notify(HINTERNET, DWORD_PTR context, DWORD event, void*, DWORD length)
    {
        if (!context) return;
        auto& request = *reinterpret_cast<Request*>(context);
        if (event == WINHTTP_CALLBACK_STATUS_HANDLE_CLOSING)
        {
            SetEvent(request.closed.get());
            return;
        }
        if (event == WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE ||
            event == WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE ||
            event == WINHTTP_CALLBACK_STATUS_READ_COMPLETE ||
            event == WINHTTP_CALLBACK_STATUS_REQUEST_ERROR)
        {
            request.status = event;
            request.bytes = length;
            SetEvent(request.complete.get());
        }
    }

    bool Wait(HANDLE stop, DWORD expected)
    {
        HANDLE events[] = {stop, complete.get()};
        return WaitForMultipleObjects(2, events, FALSE, 60000) == WAIT_OBJECT_0 + 1 && status == expected;
    }

    ~Request()
    {
        // Pending reads still own the buffer until the final callback.
        if (handle && WinHttpCloseHandle(handle)) WaitForSingleObject(closed.get(), INFINITE);
    }
};

bool ReceivePackage(Internet http, const std::filesystem::path& path, DownloadProgress& progress)
{
    Request request;
    if (!http || !request.complete || !request.closed || progress.Cancelled()) return false;
    DWORD_PTR context = reinterpret_cast<DWORD_PTR>(&request);
    if (!WinHttpSetOption(http.get(), WINHTTP_OPTION_CONTEXT_VALUE, &context, sizeof(context)) ||
        WinHttpSetStatusCallback(http.get(), Request::Notify, WINHTTP_CALLBACK_FLAG_HANDLES |
            WINHTTP_CALLBACK_FLAG_SENDREQUEST_COMPLETE | WINHTTP_CALLBACK_FLAG_HEADERS_AVAILABLE |
            WINHTTP_CALLBACK_FLAG_READ_COMPLETE | WINHTTP_CALLBACK_FLAG_REQUEST_ERROR, 0)
            == WINHTTP_INVALID_STATUS_CALLBACK) return false;

    auto h = request.handle = http.release();
    if (!WinHttpSendRequest(h, nullptr, 0, nullptr, 0, 0, context) ||
        !request.Wait(progress.stop, WINHTTP_CALLBACK_STATUS_SENDREQUEST_COMPLETE) ||
        !WinHttpReceiveResponse(h, nullptr) ||
        !request.Wait(progress.stop, WINHTTP_CALLBACK_STATUS_HEADERS_AVAILABLE)) return false;

    DWORD code = 0, size = sizeof(code);
    if (!WinHttpQueryHeaders(h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        nullptr, &code, &size, nullptr) || code != 200) return false;

    constexpr uint64_t maximum = 2ull * 1024 * 1024 * 1024;
    wchar_t header[32]{};
    size = sizeof(header);
    uint64_t total = 0;
    if (WinHttpQueryHeaders(h, WINHTTP_QUERY_CONTENT_LENGTH, nullptr, header, &size, nullptr))
    {
        wchar_t* end = nullptr;
        total = wcstoull(header, &end, 10);
        if (!total || *end || total > maximum) return false;
    }
    else if (GetLastError() != ERROR_WINHTTP_HEADER_NOT_FOUND) return false;
    progress.total = total;

    std::ofstream file(path, std::ios::binary);
    uint64_t received = 0;
    while (file && !progress.Cancelled())
    {
        if (!WinHttpReadData(h, request.buffer.data(), static_cast<DWORD>(request.buffer.size()), nullptr) ||
            !request.Wait(progress.stop, WINHTTP_CALLBACK_STATUS_READ_COMPLETE)) return false;
        if (!request.bytes)
        {
            file.close();
            return file && received && (!total || total == received);
        }
        received += request.bytes;
        if (received > maximum || (total && received > total)) return false;
        file.write(request.buffer.data(), request.bytes);
        if (file) progress.received = received;
    }
    return false;
}
}

bool DownloadPackage(const std::wstring& url, const std::filesystem::path& path, DownloadProgress& progress)
{
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = parts.dwUrlPathLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || parts.nScheme != INTERNET_SCHEME_HTTPS) return false;
    Internet session(WinHttpOpen(L"RexToolkitUpdater/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        nullptr, nullptr, WINHTTP_FLAG_ASYNC), WinHttpCloseHandle);
    if (!session || !WinHttpSetTimeouts(session.get(), 10000, 10000, 15000, 30000)) return false;
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    const std::wstring resource(parts.lpszUrlPath, parts.dwUrlPathLength);
    Internet connection(WinHttpConnect(session.get(), host.c_str(), parts.nPort, 0), WinHttpCloseHandle);
    if (!connection) return false;
    Internet http(WinHttpOpenRequest(connection.get(), L"GET", resource.c_str(), nullptr, nullptr,
        nullptr, WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH), WinHttpCloseHandle);
    return ReceivePackage(std::move(http), path, progress);
}
}
