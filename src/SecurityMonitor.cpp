#include "SecurityEvents.h"

#include "SecurityHelper.h"
#include <wtsapi32.h>
#include <shlobj.h>
#include <algorithm>
#include <array>

namespace rex::security
{
namespace
{
// Wait on changes to the startup locations without scanning their contents
// while idle. The periodic inventory also covers keys that did not exist yet.
struct StartupWatch
{
    struct Watch { HKEY key; HANDLE signal; };
    std::vector<Watch> items;
    StartupWatch()
    {
        for (auto hive : {HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE})
            for (auto leaf : {L"Run",L"RunOnce",L"Policies\\Explorer\\Run"})
                for (bool wow : {false,true})
                {
                    if (wow && hive == HKEY_CURRENT_USER) continue;
                    std::wstring path = wow ? L"SOFTWARE\\WOW6432Node\\" : L"SOFTWARE\\";
                    path += L"Microsoft\\Windows\\CurrentVersion\\";
                    path += leaf;
                    HKEY key = nullptr;
                    if (RegOpenKeyExW(hive,path.c_str(),0,KEY_NOTIFY,&key) != ERROR_SUCCESS) continue;
                    auto event = CreateEventW(nullptr,FALSE,FALSE,nullptr);
                    if (event && RegNotifyChangeKeyValue(key,FALSE,REG_NOTIFY_CHANGE_LAST_SET,event,TRUE)==ERROR_SUCCESS)
                        items.push_back({key,event});
                    else { if (event) CloseHandle(event); RegCloseKey(key); }
                }
        for (auto folder : {FOLDERID_Startup,FOLDERID_CommonStartup})
        {
            PWSTR raw = nullptr;
            if (FAILED(SHGetKnownFolderPath(folder,KF_FLAG_DONT_VERIFY,nullptr,&raw))) continue;
            std::filesystem::path path(raw);
            CoTaskMemFree(raw);
            if (path.wstring().rfind(L"\\\\",0)==0 || GetDriveTypeW(path.root_path().c_str())!=DRIVE_FIXED) continue;
            auto event = FindFirstChangeNotificationW(path.c_str(),FALSE,FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE);
            if (event != INVALID_HANDLE_VALUE) items.push_back({nullptr,event});
        }
    }
    ~StartupWatch()
    {
        for (const auto& watch : items)
            if (watch.key) { RegCloseKey(watch.key); CloseHandle(watch.signal); }
            else FindCloseChangeNotification(watch.signal);
    }
    bool Rearm(size_t index)
    {
        const auto& watch = items[index];
        return watch.key ? RegNotifyChangeKeyValue(watch.key,FALSE,REG_NOTIFY_CHANGE_LAST_SET,watch.signal,TRUE)==ERROR_SUCCESS :
            FindNextChangeNotification(watch.signal)!=FALSE;
    }
};

}

bool FullscreenActive()
{
    QUERY_USER_NOTIFICATION_STATE state{};
    if (SUCCEEDED(SHQueryUserNotificationState(&state)) && state==QUNS_RUNNING_D3D_FULL_SCREEN) return true;
    const HWND active=GetForegroundWindow();
    if (!active || active==GetShellWindow() || active==GetDesktopWindow() || IsIconic(active)) return false;
    DWORD pid=0;
    GetWindowThreadProcessId(active,&pid);
    if (pid==GetCurrentProcessId()) return false;
    // Borderless games can fill a monitor without using exclusive Direct3D.
    RECT client{};
    MONITORINFO info{sizeof(info)};
    if (!GetClientRect(active,&client) || !GetMonitorInfoW(MonitorFromWindow(active,MONITOR_DEFAULTTONULL),&info))
        return false;
    MapWindowPoints(active,nullptr,reinterpret_cast<POINT*>(&client),2);
    return client.left<=info.rcMonitor.left && client.top<=info.rcMonitor.top &&
        client.right>=info.rcMonitor.right && client.bottom>=info.rcMonitor.bottom;
}

void AlertDelivery::Prepare(std::vector<Alert>& notices,bool suppress)
{
    if (suppress)
    {
        auto end=std::remove_if(notices.begin(),notices.end(),[this](const Alert& alert){
            if (alert.level==Urgent) return false;
            if (!deferred++) first=alert;
            return true;
        });
        notices.erase(end,notices.end());
    }
    else if (deferred)
    {
        if (deferred==1) notices.push_back(std::move(first));
        else notices.push_back({"Security activity",std::to_string(deferred)+
            " notifications were held during fullscreen use. Open Security Center to review."});
        first={};
        deferred=0;
    }
}

Monitor::~Monitor() { Stop(); }
void Monitor::Start(HWND window, bool sessionNotifications)
{
    if (worker_.joinable()) return;
    window_ = window;
    sessionNotifications_ = sessionNotifications;
    signal_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!signal_) return;
    stopping_ = false;
    worker_ = std::thread([this] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        const auto result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        try { Run(); }
        catch (...)
        {
            auto failure = std::make_shared<Snapshot>();
            failure->busy = false;
            failure->limited = true;
            failure->rows[Coverage].push_back({"worker","Monitoring stopped","Restart Rex's Toolkit to retry","The worker encountered an unexpected error.",Urgent});
            std::lock_guard<std::mutex> guard(mutex_);
            snapshot_ = failure;
            alerts_.push_back({"Security Center", "Monitoring stopped. Restart Rex's Toolkit to retry.", Urgent});
            PostMessageW(window_, Updated, 0, 0);
        }
        if (SUCCEEDED(result)) CoUninitialize();
    });
}
void Monitor::Stop()
{
    stopping_ = true;
    if (signal_) SetEvent(signal_);
    if (worker_.joinable()) worker_.join();
    if (signal_) CloseHandle(signal_);
    signal_ = nullptr;
}
void Monitor::Send(Command command)
{
    if (!signal_ || stopping_) return;
    std::lock_guard<std::mutex> guard(mutex_);
    if (command.action==Action::CancelDiscovery) { cancelDiscovery_=true; return; }
    if (command.action==Action::FindDevices) cancelDiscovery_=false;
    if (command.action==Action::PolicyChange && !commands_.empty() && commands_.back().action==Action::PolicyChange)
        commands_.back()=std::move(command);
    else if (commands_.size()<128 || command.action==Action::PolicyChange || command.action==Action::Export ||
        command.action==Action::ReviewGroup || command.action==Action::ClearHistory) commands_.push_back(std::move(command));
    SetEvent(signal_);
}
std::shared_ptr<const Snapshot> Monitor::Read(std::vector<Alert>& alerts)
{
    std::lock_guard<std::mutex> guard(mutex_);
    alerts.swap(alerts_);
    return snapshot_;
}

void Monitor::Run()
{
    Source sources[] {
        HelloFilter, FingerprintFilter, FailureFilter, LogonFilter, AuditFilter, SystemFilter, DefenderFilter, FirewallFilter
    };
    Model model;
    Snapshot out;
    CoverageMap coverage;
    if (window_) coverage["session"] = {"session","Workstation session",sessionNotifications_ ? "Subscribed" : "Unavailable",
        "Lock and unlock messages apply only to this desktop session. Windows may reject credentials before generating an audit event.",
        sessionNotifications_ ? Normal : Info};
    PWSTR local = nullptr;
    std::filesystem::path file;
    // Headless diagnostics have no UI owner and never touch the user's history.
    if (window_ && SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)))
    {
        file = std::filesystem::path(local) / L"RexToolkit" / L"Security" / L"history-v1.dat";
        CoTaskMemFree(local);
    }
    std::error_code ec;
    bool exists = !file.empty() && std::filesystem::exists(file, ec);
    bool loaded = exists && model.Load(file);
    bool writable = !file.empty() && !ec && (!exists || loaded);
    model.initial = !loaded;
    model.IdentifyOwner();
    model.ReassessAccess();
    Time start = Now();
    if (loaded && model.running)
    {
        model.Ingest({"gap/" + std::to_string(start),"gap","Monitoring ended unexpectedly",
            "Last checkpoint   " + Stamp(model.checkpoint) + "\nWindows history may only cover part of this interval.",{},start,Info});
    }
    if (loaded && model.away) model.blind = true;
    if (loaded && !model.running && start>model.checkpoint)
        model.Record(Tampering,{"offline/" + std::to_string(start),"Monitoring resumed after app restart",Stamp(start),
            "Closed at   "+Stamp(model.checkpoint)+"\nReopened at   "+Stamp(start)+"\nTime between sessions   "+
            Duration(start-model.checkpoint)+"\nRetained Windows logs may cover part of this interval.",Info,start},"gap");
    if (!loaded) model.Record(Tampering,{"monitor/"+std::to_string(start),"Monitoring started",Stamp(start),
        "The desktop worker started a new history.",Info,start},"health");
    if (window_ && !writable) coverage["storage"] = {"storage","Local history","Unavailable","Protected history could not be opened. Existing data is preserved. New events are in memory only.",Review};
    model.running = true;
    const Time earliest = std::max<Time>(start - 86400LL * model.policy.days, loaded ? model.checkpoint - 60 : start - 86400LL);
    std::set<Text> listeners;
    Time nextFull = 0, nextNetwork = 0, nextSave = 0;
    std::vector<HANDLE> waits {signal_};
    for (const auto& source : sources)
    {
        if (!source.signal) throw std::runtime_error("Event subscription signal unavailable");
        waits.push_back(source.signal);
    }
    StartupWatch startup;
    HelperReader helper;
    const auto helperIndex = waits.size();
    if (helper.signal) waits.push_back(helper.signal);
    bool helperChanged = true;
    Time helperDue = 0;
    CoverageMap direct;
    const auto watchBase = waits.size();
    std::vector<size_t> watchIndices;
    for (size_t i=0;i<startup.items.size();++i) watchIndices.push_back(i);
    for (const auto& item : startup.items) waits.push_back(item.signal);
    Time startupDue = 0;
    bool first = true;
    auto publish = [&] {
        model.Populate(out);
        out.limited = false;
        out.rows[Coverage].clear();
        for (const auto& [key, row] : coverage)
        {
            out.rows[Coverage].push_back(row);
            if (row.level != Normal) out.limited = true;
        }
        auto next = std::make_shared<Snapshot>(out);
        {
            std::lock_guard<std::mutex> guard(mutex_);
            snapshot_ = next;
            alerts_.insert(alerts_.end(), model.alerts.begin(), model.alerts.end());
            model.alerts.clear();
        }
        if (window_) PostMessageW(window_, Updated, 0, 0);
    };
    bool dirty = true;
    while (!stopping_)
    {
        Time now = Now();
        bool full = now >= nextFull;
        bool networkRequested=false, returning=false, discover=false;
        bool checkLogins=false;
        bool refreshConnections = false;
        bool enhancedStart = false;
        bool updates = false;
        bool changed = first;
        std::vector<Observation> batch;
        std::vector<Command> work;
        {
            std::lock_guard<std::mutex> guard(mutex_);
            work.swap(commands_);
        }
        for (const auto& command : work)
        {
            if (command.action!=Action::CheckLogins) changed=true;
            switch (command.action)
            {
            case Action::CheckLogins: checkLogins=true; break;
            case Action::Refresh: full = returning = true; break;
            case Action::EnhancedStart: enhancedStart = full = returning = true; break;
            case Action::Discover: networkRequested=true; break;
            case Action::FindDevices: discover=true; break;
            case Action::CancelDiscovery: break;
            case Action::Export:
                out.exportSucceeded=model.Export(Wide(command.value));
                out.exportRevision=command.revision;
                break;
            case Action::Connections: refreshConnections = true; break;
            case Action::Updates: updates = true; break;
            case Action::Session:
                batch.push_back({"session/" + command.key + std::to_string(command.time), command.key,
                    command.value, "Observed in this Windows session.", {}, command.time});
                if (command.key == "unlock" || command.key == "wake" || command.key == "login") full = returning = true;
                break;
            case Action::ReviewAll:
                for (auto& item : model.history) if (command.key == std::to_string(item.section)) item.read = true;
                break;
            case Action::ReviewOne:
                model.MarkReviewed(command.key,command.value,command.time);
                break;
            case Action::ReviewGroup:
                for (const auto& row : command.records) model.MarkReviewed(row.key,row.detail,row.when);
                break;
            case Action::Recognize: model.Recognize(command.key,command.value,command.time); break;
            case Action::Rename:
                if (model.devices.count(command.key)) model.devices[command.key].alias = command.value;
                break;
            case Action::PolicyChange:
                if (model.policy.discovery!=command.policy.discovery)
                    nextNetwork=command.policy.NextDiscovery(now);
                model.policy=command.policy;
                out.policyRevision=command.revision;
                break;
            case Action::ClearHistory:
                enhancedStart = false;
                model.ClearHistory();
                break;
            }
        }
        // Re-read a short overlap on unlock and when opening the timeline.
        // A missed subscription signal must never require reinstalling the helper.
        checkLogins |= returning;
        for (auto& source : sources)
        {
            const bool failures=source.label==HelloFilter.label || source.label==FailureFilter.label ||
                source.label==FingerprintFilter.label;
            if (stopping_ || (!source.handle && !full && !(checkLogins && failures))) continue;
            auto since=first ? earliest : std::max(earliest,model.checkpoint-60);
            if (failures) since=std::min<Time>(since,source.handle?now-600:now-86400);
            source.Poll(since,direct,batch,stopping_,failures && checkLogins);
        }
        if (full || checkLogins || helperChanged || now>=helperDue)
        {
            const Time since=first ? earliest : std::max(earliest,model.checkpoint-60);
            if (enhancedStart)
            {
                std::vector<Observation> recent;
                helper.Read(out,recent,now-86400,start);
                std::vector<Observation> earlier;
                for (auto& event : recent)
                    if (event.kind=="failure" || event.when>=since) batch.push_back(std::move(event));
                    else earlier.push_back(std::move(event));
                model.ImportEarlier(earlier,since);
            }
            else helper.Read(out,batch,since,start);
            // The desktop can start while the automatic service is still starting.
            helperDue=now+(out.helperInstalled && !out.helperRunning && now-start<120 ? 5 : 90);
            helperChanged=false;
        }
        if (helper.Merge(direct,coverage)) changed=true;
        const auto seenBefore=model.seen.size();
        if (changed) model.TrackSources(coverage,now);
        model.IngestBatch(batch,start);
        if (model.seen.size()!=seenBefore) changed=true;
        if (first && loaded)
        {
            const auto recovered=std::count_if(model.history.begin(),model.history.end(),[&](const auto& e){
                return e.row.when>model.checkpoint && e.row.when<start && e.row.summary.find("Windows history")!=Text::npos;
            });
            if (recovered)
                model.Record(Tampering,{"recovery/"+std::to_string(start),"Windows history recovered",Stamp(start),
                    std::to_string(recovered)+" records available since the last checkpoint. Other activity may be missing.",Info,start},"health");
        }
        if (first && model.away && !model.pendingReturn)
        {
            LPWSTR raw = nullptr;
            DWORD size = 0;
            if (WTSQuerySessionInformationW(WTS_CURRENT_SERVER_HANDLE, WTS_CURRENT_SESSION,
                WTSSessionInfoEx, &raw, &size))
            {
                auto* info = reinterpret_cast<WTSINFOEXW*>(raw);
                if (size >= sizeof(WTSINFOEXW) && info->Level == 1 &&
                    info->Data.WTSInfoExLevel1.SessionFlags == WTS_SESSIONSTATE_UNLOCK)
                {
                    model.pendingReturn = now;
                    model.blind = true;
                }
                WTSFreeMemory(raw);
            }
        }
        if (stopping_) break;
        if (first)
        {
            model.Trim(now);
            publish();
        }
        else if (full || model.pendingReturn)
        {
            out.busy = true;
            publish();
        }
        if (full || model.pendingReturn)
        {
            InspectWindows(model, out, coverage, stopping_);
            startupDue = 0;
            nextFull = Now() + 900;
            out.checked = Now();
            changed = true;
        }
        else if (startupDue && now >= startupDue)
        {
            InspectWindows(model,out,coverage,stopping_,true);
            startupDue = 0;
            changed = true;
        }
        std::set<Text> responses;
        if (discover)
        {
            out.discovering=true;
            publish();
            out.discoveryResult=DiscoverLocal(responses,cancelDiscovery_,stopping_);
            out.discovering=false;
            if (stopping_) break;
            networkRequested=!cancelDiscovery_;
        }
        if (model.policy.Discover(now>=nextNetwork,returning || model.pendingReturn,networkRequested))
        {
            InspectNetwork(model, coverage,responses);
            out.networkChecked=Now();
            nextNetwork=model.policy.NextDiscovery(out.networkChecked);
            changed = true;
        }
        if (model.policy.discovery==Discovery::Manual)
        {
            nextNetwork=model.policy.NextDiscovery(now);
            if (!out.networkChecked || coverage["neighbors"].level==Normal || coverage["neighbors"].summary=="Waiting for next check")
                coverage["neighbors"]={"neighbors","Network neighbors","Manual discovery",
                    "Choose Refresh in Network monitor to read the Windows neighbor cache. Background discovery is off.",Info};
        }
        else if (coverage.count("neighbors") && coverage["neighbors"].summary=="Manual discovery")
            coverage["neighbors"]={"neighbors","Network neighbors","Waiting for next check",
                "Choose Refresh in Network monitor to check the Windows neighbor cache now.",Info};
        if (refreshConnections) InspectConnections(out, coverage, listeners);
        if (updates && !stopping_) InspectUpdateCache(out);
        if (changed) model.TrackSources(coverage,Now());
        if (model.pendingReturn) model.EndAway(Now());
        if (first)
        {
            model.initial = false;
            if (!loaded) model.lastReturn = now;
        }
        now = Now();
        if (changed) { model.Trim(now); dirty = true; }
        if (dirty && (first || !work.empty() || now >= nextSave))
        {
            model.checkpoint = now;
            if (writable)
            {
                if (!model.Save(file))
                    coverage["storage"] = {"storage","Local history","Save failed","Storage may be full or the encrypted file may exceed 16 MiB. Earlier history is preserved.",Review};
                else coverage.erase("storage");
            }
            nextSave = now + 15;
            dirty = false;
            changed = true;
        }
        if (changed)
        {
            out.busy = false;
            publish();
        }
        first = false;
        Time next = std::min({nextFull, nextNetwork, helperDue});
        if (startupDue) next = std::min(next,startupDue);
        if (dirty) next = std::min(next, nextSave);
        const DWORD ms = static_cast<DWORD>(std::clamp<Time>(next - Now(), 1, 300) * 1000);
        const DWORD result = WaitForMultipleObjects(static_cast<DWORD>(waits.size()), waits.data(), FALSE, ms);
        if (result == WAIT_FAILED) throw std::runtime_error("Monitor wait failed");
        if (helper.signal && result==WAIT_OBJECT_0+helperIndex)
        {
            helperChanged = true;
            helper.armed = false;
        }
        if (result >= WAIT_OBJECT_0 + watchBase && result < WAIT_OBJECT_0 + waits.size())
        {
            const size_t index = result - WAIT_OBJECT_0;
            if (!startup.Rearm(watchIndices[index-watchBase]))
            {
                waits.erase(waits.begin()+index);
                watchIndices.erase(watchIndices.begin()+(index-watchBase));
            }
            if (!startupDue) startupDue = Now()+2;
        }
    }
    if (writable)
    {
        // WM_ENDSESSION may queue the departure just before Stop wakes us.
        std::vector<Command> finalWork;
        {
            std::lock_guard<std::mutex> guard(mutex_);
            finalWork.swap(commands_);
        }
        for (const auto& command : finalWork)
        {
            if (command.action == Action::Session)
                model.Ingest({"session/" + command.key + std::to_string(command.time), command.key,
                    command.value, "Observed in this Windows session.", {}, command.time});
            if (command.action==Action::PolicyChange) model.policy=command.policy;
            if (command.action==Action::ClearHistory) model.ClearHistory();
            if (command.action==Action::ReviewOne) model.MarkReviewed(command.key,command.value,command.time);
            if (command.action==Action::ReviewGroup)
                for (const auto& row : command.records) model.MarkReviewed(row.key,row.detail,row.when);
            if (command.action==Action::Recognize) model.Recognize(command.key,command.value,command.time);
            if (command.action==Action::Rename && model.devices.count(command.key)) model.devices[command.key].alias=command.value;
            if (command.action==Action::ReviewAll)
                for (auto& item : model.history) if (command.key==std::to_string(item.section)) item.read=true;
            if (command.action==Action::Export) model.Export(Wide(command.value));
        }
        model.Record(Tampering,{"stop/"+std::to_string(Now()),"Monitoring stopped",Stamp(Now()),
            "The desktop worker closed normally. Windows logs may still be available later.",Info,Now()},"health");
        model.Trim(Now());
        model.running = false;
        model.checkpoint = Now();
        model.Save(file);
    }
}
}
