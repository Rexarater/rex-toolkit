#include "SecurityHelper.h"
#include "SecurityEvents.h"

namespace rex::security
{
HelperReader::~HelperReader()
{
    if (key) RegCloseKey(key);
    if (signal) CloseHandle(signal);
}

bool HelperReader::Merge(const CoverageMap& direct, CoverageMap& coverage) const
{
    bool changed=false;
    const auto assign=[&](const Text& name,const Row& row){
        auto& current=coverage[name];
        if (current.level!=row.level || current.summary!=row.summary || current.detail!=row.detail)
        {
            current=row;
            changed=true;
        }
    };
    auto status=sources.find("helper");
    if (status!=sources.end()) assign(status->first,status->second);
    else changed=coverage.erase("helper")!=0;
    for (const auto& [label,row] : direct)
    {
        const auto service=sources.find(label);
        assign(label,row.level!=Normal && service!=sources.end() ? service->second : row);
    }
    return changed;
}

void HelperReader::Read(Snapshot& out, std::vector<Observation>& batch,
                        Time since, Time started)
{
    out.helperRunning = false;
    out.helperNeedsUpdate = false;
    out.helperInstalled = false;
    sources.clear();
    SERVICE_STATUS_PROCESS status {};
    DWORD size = 0;
    SC_HANDLE manager = OpenSCManagerW(nullptr,nullptr,SC_MANAGER_CONNECT);
    SC_HANDLE service = manager ? OpenServiceW(manager,ServiceName,SERVICE_QUERY_STATUS) : nullptr;
    const DWORD error = service ? ERROR_SUCCESS : GetLastError();
    if (service)
    {
        out.helperInstalled = true;
        QueryServiceStatusEx(service,SC_STATUS_PROCESS_INFO,reinterpret_cast<BYTE*>(&status),sizeof(status),&size);
        CloseServiceHandle(service);
    }
    if (manager) CloseServiceHandle(manager);
    if (status.dwCurrentState!=SERVICE_RUNNING)
    {
        if (key) { RegCloseKey(key); key=nullptr; armed=false; }
        if (error!=ERROR_SERVICE_DOES_NOT_EXIST)
            sources["helper"] = {"helper","Enhanced monitoring",error ? ErrorText(error) : "Service stopped",
                "Using the sources available to your account. Open Security settings to repair monitoring.",Review};
        return;
    }
    auto& row = sources["helper"];
    row = {"helper","Enhanced monitoring","Waiting for data",
        "The service is running, but recent data is unavailable to this account. Check Security settings.",Review};
    if (!key && RegOpenKeyExW(HKEY_LOCAL_MACHINE,ParametersKey,0,KEY_READ,&key)!=ERROR_SUCCESS) return;
    // Arm first so a write racing this read will wake us again.
    if (!armed && signal && RegNotifyChangeKeyValue(key,TRUE,REG_NOTIFY_CHANGE_NAME|REG_NOTIFY_CHANGE_LAST_SET,signal,TRUE)!=ERROR_SUCCESS)
    {
        RegCloseKey(key); key=nullptr;
        return;
    }
    armed = signal!=nullptr;
    Text bytes(MaxRelayBytes,0);
    size = MaxRelayBytes;
    if (RegGetValueW(key,L"Live",L"Snapshot",RRF_RT_REG_BINARY,nullptr,bytes.data(),&size)!=ERROR_SUCCESS) return;
    bytes.resize(size);
    Relay relay;
    if (!relay.DecodePacket(bytes,status.dwProcessId,Now())) return;
    out.helperRunning = true;
    out.helperNeedsUpdate=relay.coverage.count(FailureFilter.label)==0;
    row = {"helper","Enhanced monitoring","Running",
        "The Windows service watches sign-ins and selected Security events even when the app is closed. "
        "See Failed logons, Interactive authentication and Security audit for each subscription.",Normal};
    if (out.helperNeedsUpdate)
    {
        row.summary="Update available";
        row.level=Review;
        row.detail+="\nUpdate the helper in Security settings to include network, service and other failed logons.";
        sources[FailureFilter.label]={FailureFilter.label,FailureFilter.label,"Interactive only (older helper)",
            "Update the helper in Security settings for all Security event 4625 logon types.",Review};
    }
    if (relay.droppedThrough>=since)
    {
        row.summary = "Recent history incomplete";
        row.detail += "\nOlder events exceeded the helper's buffer. Some activity may be missing.";
        row.level = Review;
    }
    for (auto& [label,source] : relay.coverage)
    {
        row.detail+="\n"+label+"   "+source.summary;
        if (source.level!=Normal && (label=="Interactive authentication" || label=="Security audit" || label==FailureFilter.label))
        {
            row.summary="Sign-in coverage limited";
            row.level=Review;
        }
        sources[label]=std::move(source);
    }
    const auto failureSince=std::min<Time>(since,Now()-86400);
    for (auto& e : relay.events)
    {
        if (e.when<(e.kind=="failure" ? failureSince : since)) continue;
        if (e.when<started) e.historical=true;
        batch.push_back(std::move(e));
    }
}
}
