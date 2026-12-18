#include "SecurityHelper.h"
#include "SecurityEvents.h"
#include <objbase.h>

namespace rex::security
{
namespace
{
SERVICE_STATUS_HANDLE registration = nullptr;
SERVICE_STATUS status {SERVICE_WIN32_OWN_PROCESS,SERVICE_START_PENDING};
std::atomic_bool stopping {false};
HANDLE shutdownEvent = nullptr;

void Report(DWORD state, DWORD error = 0)
{
    status.dwCurrentState = state;
    status.dwControlsAccepted = state==SERVICE_RUNNING ? SERVICE_ACCEPT_STOP|SERVICE_ACCEPT_SHUTDOWN : 0;
    status.dwWin32ExitCode = error;
    status.dwWaitHint = state==SERVICE_START_PENDING ? 20000 : 0;
    SetServiceStatus(registration,&status);
}
DWORD WINAPI Control(DWORD code,DWORD,void*,void*)
{
    if (code==SERVICE_CONTROL_INTERROGATE) return NO_ERROR;
    if (code!=SERVICE_CONTROL_STOP && code!=SERVICE_CONTROL_SHUTDOWN) return ERROR_CALL_NOT_IMPLEMENTED;
    stopping = true;
    SetEvent(shutdownEvent);
    return NO_ERROR;
}
DWORD Collect(HKEY live)
{
    Source sources[]{FailureFilter,LogonFilter,AuditFilter,SystemFilter,DefenderFilter,FirewallFilter};
    std::vector<HANDLE> handles{shutdownEvent};
    for (auto& source : sources)
    {
        if (!source.signal) return ERROR_NO_SYSTEM_RESOURCES;
        handles.push_back(source.signal);
    }
    Relay relay;
    relay.pid = GetCurrentProcessId();
    bool first = true;
    while (!stopping)
    {
        std::vector<Observation> batch;
        const auto since = Now()-86400;
        for (auto& source : sources)
            if (!stopping) source.Poll(since,relay.coverage,batch,stopping);
        if (stopping) break;
        relay.Append(batch);
        relay.updated = Now();
        const auto bytes = relay.Encode();
        const auto result = RegSetValueExW(live,L"Snapshot",0,REG_BINARY,
            reinterpret_cast<const BYTE*>(bytes.data()),static_cast<DWORD>(bytes.size()));
        if (result!=ERROR_SUCCESS) return result;
        if (first) { Report(SERVICE_RUNNING); first=false; }
        if (WaitForMultipleObjects(static_cast<DWORD>(handles.size()),handles.data(),FALSE,60000)==WAIT_FAILED)
            return GetLastError();
    }
    return ERROR_SUCCESS;
}
void WINAPI ServiceMain(DWORD,LPWSTR*)
{
    shutdownEvent = CreateEventW(nullptr,TRUE,FALSE,nullptr);
    if (!shutdownEvent) return;
    registration = RegisterServiceCtrlHandlerExW(ServiceName,Control,nullptr);
    if (!registration) { CloseHandle(shutdownEvent); return; }
    Report(SERVICE_START_PENDING);
    const HRESULT com = CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    HKEY live = nullptr;
    DWORD result = RegCreateKeyExW(HKEY_LOCAL_MACHINE,RelayKey,0,nullptr,REG_OPTION_VOLATILE,
        KEY_SET_VALUE,nullptr,&live,nullptr);
    if (!result)
    {
        try { result = Collect(live); }
        catch (...) { result = ERROR_INVALID_DATA; }
        RegDeleteValueW(live,L"Snapshot");
        RegCloseKey(live);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    Report(SERVICE_STOPPED,result);
    CloseHandle(shutdownEvent);
}
}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int)
{
    using namespace rex::security;
    SERVICE_TABLE_ENTRYW table[]{{const_cast<LPWSTR>(ServiceName),ServiceMain},{nullptr,nullptr}};
    return StartServiceCtrlDispatcherW(table) ? 0 : static_cast<int>(GetLastError());
}
