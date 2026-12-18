#pragma once
#include "Security.h"
#include <winevt.h>

namespace rex::security
{
struct EventFilter { const wchar_t* channel; const wchar_t* filter; const char* label; };
inline constexpr EventFilter LogonFilter {L"Security", L"*[System[EventID=4624] and EventData[(Data[@Name='LogonType']='2' or Data[@Name='LogonType']='7' or Data[@Name='LogonType']='10' or Data[@Name='LogonType']='11' or Data[@Name='LogonType']='12' or Data[@Name='LogonType']='13')]]", "Interactive authentication"};
// Keep failures independent of successful logon filters and their volume limits.
inline constexpr EventFilter FailureFilter {L"Security",L"*[System[EventID=4625]]","Failed logons"};
inline constexpr EventFilter HelloFilter {L"Microsoft-Windows-HelloForBusiness/Operational",
    L"*[System[Provider[@Name='Microsoft-Windows-HelloForBusiness'] and EventID=7001]]","Windows Hello failures"};
inline constexpr EventFilter FingerprintFilter {L"Microsoft-Windows-Biometrics/Operational",
    L"*[System[Provider[@Name='Microsoft-Windows-Biometrics'] and (EventID=1400 or EventID=1402)]]","Fingerprint logon failures"};
inline constexpr EventFilter AuditFilter {L"Security", L"*[System[(EventID=4800 or EventID=4801 or EventID=4647 or EventID=4740 or EventID=1102 or EventID=4697 or EventID=4698 or EventID=4699 or EventID=4700 or EventID=4701 or EventID=4702 or EventID=4704 or EventID=4705 or EventID=4733 or EventID=4719 or EventID=4720 or EventID=4732 or EventID=5025)]]", "Security audit"};

inline constexpr EventFilter SystemFilter {L"System", L"*[System[(EventID=6005 or EventID=6006 or EventID=6008 or EventID=7036 or (EventID=42 and Provider[@Name='Microsoft-Windows-Kernel-Power']) or (EventID=1 and Provider[@Name='Microsoft-Windows-Power-Troubleshooter']))]]", "System and power"};
inline constexpr EventFilter DefenderFilter {L"Microsoft-Windows-Windows Defender/Operational", L"*[System[(EventID=5001 or EventID=5007 or EventID=1116)]]", "Defender events"};
inline constexpr EventFilter FirewallFilter {L"Microsoft-Windows-Windows Firewall With Advanced Security/Firewall", L"*[System[(EventID=2003 or EventID=2004 or EventID=2005 or EventID=2006)]]", "Firewall events"};
inline constexpr EventFilter EventFilters[]{LogonFilter,AuditFilter,SystemFilter,DefenderFilter,FirewallFilter,FailureFilter};

struct Source
{
    Source(EventFilter spec) : Source(spec.channel, spec.filter, spec.label) {}
    Source(const wchar_t* name, const wchar_t* query, const char* title) : channel(name), filter(query), label(title) {}
    Source(const Source&) = delete;
    Source& operator=(const Source&) = delete;
    const wchar_t* channel;
    const wchar_t* filter;
    Text label;
    EVT_HANDLE handle = nullptr;
    DWORD drainError = 0;
    HANDLE signal = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ~Source()
    {
        if (handle) EvtClose(handle);
        if (signal) CloseHandle(signal);
    }
    bool Drain(EVT_HANDLE log, bool historical, Time since, std::vector<Observation>& batch, const std::atomic_bool& stop)
    {
        for (int n = 0; n < 600 && !stop; ++n)
        {
            EVT_HANDLE record = nullptr;
            DWORD returned = 0;
            if (!EvtNext(log, 1, &record, 250, 0, &returned))
            {
                drainError = GetLastError();
                return drainError == ERROR_NO_MORE_ITEMS || drainError == ERROR_TIMEOUT;
            }
            std::unique_ptr<void, decltype(&EvtClose)> guard(record, EvtClose);
            DWORD size = 0, count = 0;
            EvtRender(nullptr, record, EvtRenderEventXml, 0, nullptr, &size, &count);
            if (!size || size > 262144) { drainError = size ? ERROR_MORE_DATA : GetLastError(); return false; }
            std::wstring xml(size / sizeof(wchar_t), 0);
            if (!EvtRender(nullptr, record, EvtRenderEventXml, size, xml.data(), &size, &count)) { drainError = GetLastError(); return false; }
            if (!xml.empty() && !xml.back()) xml.pop_back();
            auto e = Decode(xml, historical);
            if (e.when && e.when < since && historical) return true;
            if (!e.kind.empty() && e.when >= since) batch.push_back(std::move(e));
        }
        drainError = ERROR_MORE_DATA;
        return false;
    }
    void Poll(Time since, CoverageMap& coverage, std::vector<Observation>& batch, const std::atomic_bool& stop,
              bool reconcile=false)
    {
        auto& row = coverage[label];
        if (!handle)
        {
            handle = EvtSubscribe(nullptr, signal, channel, filter, nullptr, nullptr, nullptr, EvtSubscribeToFutureEvents);
            DWORD error = handle ? ERROR_SUCCESS : GetLastError();
            row = {label, label, handle ? "Subscribed" : ErrorText(error),
                Utf8(channel) + "\nOnly events recorded by the current Windows audit policy are visible. Access depends on your account.",
                handle ? Normal : Info};
            if (!handle) return;
            reconcile=true;
        }
        if (reconcile)
        {
            std::unique_ptr<void, decltype(&EvtClose)> query(
                EvtQuery(nullptr, channel, filter, EvtQueryChannelPath | EvtQueryReverseDirection), EvtClose);
            if (!query || !Drain(query.get(), true, since, batch, stop))
            {
                row.summary = "Live / history incomplete";
                row.level = Info;
            }
            else if (row.summary=="Live / history incomplete")
            {
                row.summary = "Subscribed";
                row.level = Normal;
            }
        }
        // A pull subscription may be enumerated only when its own signal fires.
        // Re-arm before draining so that arrivals during enumeration wake us.
        if (WaitForSingleObject(signal, 0) != WAIT_OBJECT_0) return;
        ResetEvent(signal);
        if (!Drain(handle, false, since, batch, stop) && !stop)
        {
            EvtClose(handle); handle = nullptr;
            row.summary = "Interrupted / retry pending (" + std::to_string(drainError) + ")"; row.level = Review;
            batch.push_back({"gap/" + label + std::to_string(Now()), "gap", label + " interrupted",
                "Windows could not deliver the full batch. Recovery is limited to retained records.", {}, Now(), Review});
        }
    }
};
}
