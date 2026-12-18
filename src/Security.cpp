#include "Security.h"
#include <wincrypt.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <ctime>
#include <cwctype>
#include <cctype>
#include <limits>

namespace rex::security
{
Text Utf8(const std::wstring& s)
{
    const int n = static_cast<int>(s.size());
    Text result(WideCharToMultiByte(CP_UTF8, 0, s.data(), n, nullptr, 0, nullptr, nullptr), 0);
    if (!result.empty()) WideCharToMultiByte(CP_UTF8, 0, s.data(), n, result.data(), static_cast<int>(result.size()), nullptr, nullptr);
    return result;
}
std::wstring Wide(const Text& s)
{
    const int n = static_cast<int>(s.size());
    std::wstring result(MultiByteToWideChar(CP_UTF8, 0, s.data(), n, nullptr, 0), 0);
    if (!result.empty()) MultiByteToWideChar(CP_UTF8, 0, s.data(), n, result.data(), static_cast<int>(result.size()));
    return result;
}
Time Now() { return std::time(nullptr); }
Text Stamp(Time time)
{
    std::tm tm {};
    if (time <= 0 || localtime_s(&tm, &time)) return "Unknown time";
    char result[48] {};
    std::strftime(result, sizeof(result), "%b %d, %Y  %H:%M:%S", &tm);
    return result;
}
Text ErrorText(DWORD code)
{
    if (code == ERROR_ACCESS_DENIED || code == 0x80041003 || code == E_ACCESSDENIED) return "Access denied";
    if (code == ERROR_EVT_CHANNEL_NOT_FOUND || code == ERROR_NOT_SUPPORTED ||
        code == 0x8004100e || code == 0x80041010) return "Unsupported";
    return "Unavailable (" + std::to_string(code) + ")";
}

void Model::Signal(Notice type, const Text& message, Level level, Time time)
{
    if (level<Review || initial || !policy.Notify(type) || (away && type != Returns && type != Failures && level != Urgent)) return;
    auto& previous = lastAlerts[static_cast<int>(type) * 4 + level];
    if (time >= previous && time - previous < 60 && previous) return;
    previous = time;
    alerts.push_back({level == Urgent ? "Security alert" : "Security Center", message, level});
}

void Model::Record(Section section, Row row, const Text& kind)
{
    const Time when = row.when;
    history.push_back({section, std::move(row), kind, 1, when, false});
}

void Model::IngestBatch(std::vector<Observation>& batch,Time recoveryBefore)
{
    std::stable_sort(batch.begin(),batch.end(),[](const auto& a,const auto& b){return a.when<b.when;});
    const bool quiet=initial;
    const auto cleared=seen.find("history/cleared");
    for (const auto& e : batch)
    {
        if (seen.count(e.key)) continue;
        if (cleared!=seen.end() && e.when<cleared->second) continue;
        if (e.kind=="failure" && e.historical && e.when<recoveryBefore) initial=true;
        Ingest(e);
        initial=quiet;
    }
}

namespace
{
// The existing helper already sends the event's original UTC timestamp in
// its key and the two Windows status codes in its details.
Time FailureMillis(const Observation& e)
{
    const auto dot=e.key.rfind('.');
    if (dot==Text::npos || e.key.size()-dot<4) return -1;
    Time ms=e.when*1000;
    for (int i=1,scale=100;i<=3;++i,scale/=10)
    {
        const auto digit=e.key[dot+i];
        if (digit<'0' || digit>'9') return -1;
        ms+=(digit-'0')*scale;
    }
    return ms;
}
Text FailureCodes(const Observation& e)
{
    const auto begin=e.detail.find("\nStatus   0x");
    if (begin==Text::npos) return {};
    const auto second=e.detail.find("\nSubstatus   0x",begin);
    if (second==Text::npos) return {};
    auto codes=e.detail.substr(begin,e.detail.find('\n',second+1)-begin);
    if (codes.size()!=sizeof("\nStatus   0x00000000\nSubstatus   0x00000000")-1) return {};
    std::transform(codes.begin(),codes.end(),codes.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});
    return codes;
}
}
bool Model::MatchFailure(const Observation& e)
{
    // Some device sign-ins produce both 7001 and a local 4625. Pair one
    // record from each source, never two retries from the same log.
    const bool hello=e.key.rfind("Microsoft-Windows-HelloForBusiness/Operational/",0)==0;
    if (!hello && (e.key.rfind("Security/",0)!=0 ||
        (e.title!="Failed interactive sign-in" && e.title!="Failed workstation unlock"))) return false;
    auto account=e.account;
    const auto slash=account.rfind('\\');
    if (slash!=Text::npos) account.erase(0,slash+1);
    const auto ms=FailureMillis(e);
    const auto codes=FailureCodes(e);
    auto match=std::find_if(recentFailures.begin(),recentFailures.end(),[&](const RecentFailure& other){
        if (other.hello==hello || std::abs(other.when-e.when)>1) return false;
        // Windows Hello and Security can use different aliases. Only pair
        // those records when both error codes and precise timestamps agree.
        if (!codes.empty() && codes==other.codes && ms>=0 && other.millis>=0 && std::abs(ms-other.millis)<=20)
            return true;
        return !account.empty() && account!="-" && !_wcsicmp(Wide(other.account).c_str(),Wide(account).c_str());
    });
    if (match!=recentFailures.end())
    {
        for (auto it=history.rbegin();it!=history.rend();++it)
            if (it->row.key==match->key)
            {
                it->row.detail+="\n\nRelated Windows record\n"+e.detail;
                recentFailures.erase(match);
                return true;
            }
    }
    if (recentFailures.size()>=64) recentFailures.erase(recentFailures.begin());
    recentFailures.push_back({e.when,account,e.key,hello,ms,codes});
    return false;
}

void Model::Ingest(const Observation& e)
{
    if (e.kind.empty() || e.when <= 0 || e.key.empty() || !seen.emplace(e.key, e.when).second) return;
    const auto& k = e.kind;
    if (k=="configuration-audit" && !e.startupKey.empty())
    {
        const Text action=e.title.substr(0,e.title.find("   "))+"   ";
        const bool pending=std::any_of(history.begin(),history.end(),[&](const Event& item){
            return item.section==Startup && item.row.key==e.startupKey && item.row.title.find(action)==0 &&
                !item.read && !item.row.recognized && item.row.level>=Review;
        });
        Record(Startup,{e.startupKey,e.title,"Windows audit   /   "+Stamp(e.when),e.detail,Review,e.when},k);
        if (!pending) Signal(Changes,"Windows recorded a startup configuration change.",Review,e.when);
        return;
    }
    bool own = !owner.empty() && !e.account.empty() && !_wcsicmp(Wide(owner).c_str(), Wide(e.account).c_str());
    const bool hasIdentity=!ownerSid.empty() && e.accountSid.find("S-1-")==0 && e.accountSid!="S-1-0-0";
    if (hasIdentity) own=ownerSid==e.accountSid;
    else if ((k=="login" || k=="unlock") && !ownerSid.empty() && e.key.find("Security/")==0)
        own=LocalAlias(e.detail);
    const bool departure = k == "lock" || k == "sleep" || k == "hibernate" || k == "shutdown" || k == "logoff";
    const bool back = k == "unlock" || k == "login" || (k == "wake" && !locked);
    const bool boundary = (!hasIdentity && e.account.empty()) || own;
    const bool tamper = k == "change" || k == "gap" || k == "threat";
    const bool failure = k == "failure";
    Level level = e.level;
    if ((k=="login" || k=="unlock") && !boundary && (away || hasIdentity)) level=Review;
    if (k=="gap" && level==Review) level=Info;
    Text origin = e.historical ? "Windows history" : (e.key.rfind("session/", 0) == 0 ? "Local session" : "Observed");
    Row row {e.key, e.title, Stamp(e.when) + "   /   " + origin, e.detail, level, e.when};
    if ((k=="login" || k=="unlock") && level==Review)
        row.explanation=hasIdentity?"The target SID differs from your account. Check who used this PC.":
            "Windows did not confirm this account as yours. Check the target account and session time.";
    if (k=="gap") row.explanation="Monitoring was interrupted. Activity may be missing for this period.";
    // WTS, the power broadcast and Windows audit channels may all describe
    // the same boundary. Keep the richer audit record when it arrives.
    if ((departure || back) && boundary)
    {
        for (auto it = history.rbegin(); it != history.rend(); ++it)
        {
            if (e.when - it->row.when > 4) break;
            if (it->kind != k || it->row.when > e.when) continue;
            if (k == "login" && !e.account.empty() && it->row.key.rfind("session/",0)!=0) break;
            if (e.key.rfind("session/",0)!=0 && it->row.key.rfind("session/",0)==0) it->row = row;
            return;
        }
    }

    if (failure)
    {
        if (MatchFailure(e)) return;
        const auto group=e.title+"\n"+e.account;
        Time boundaryTime=0;
        for (const auto& item : history)
            if (item.row.when<=e.when && (item.kind=="lock" || item.kind=="login" || item.kind=="unlock"))
                boundaryTime=std::max(boundaryTime,item.row.when);
        // A return separates incidents even when the next failure is seconds later.
        for (auto it = history.rbegin(); it != history.rend(); ++it)
        {
            if (it->row.when>e.when) continue;
            if (it->kind == "unlock" || it->kind == "login" || it->kind == "lock") break;
            if (it->kind!="failure" || it->failureGroup!=group) continue;
            if (it->first<boundaryTime || e.when<it->first || e.when-it->first>policy.minutes*60 || it->row.detail.size()>=6000) break;
            if (!recentFailures.empty() && recentFailures.back().key==e.key) recentFailures.back().key=it->row.key;
            ++it->count;
            it->read = false;
            it->row.title = e.title+" ("+std::to_string(it->count)+" attempts)";
            it->row.when = e.when;
            it->row.summary = row.summary;
            it->row.detail += "\n\n" + e.detail;
            if (it->count >= policy.threshold)
            {
                it->row.level = Urgent;
                if (it->count == policy.threshold)
                    Signal(Failures, it->row.title + ". Open Security Center to review.", Urgent, e.when);
            }
            return;
        }
        if (policy.threshold == 1) row.level = Urgent;
    }
    // A delayed audit replay is still evidence, but cannot reopen a completed absence.
    if (departure && boundary && e.when>lastReturn && (!away || e.when>=away))
    {
        if (pendingReturn) EndAway(pendingReturn);
        if (!away) { away = e.when; awayReason = e.title; }
        if (k == "lock" || k == "logoff" || k == "shutdown") locked = true;
        if (k == "sleep" || k == "hibernate" || k == "shutdown" || k == "logoff") blind = true;
    }
    if (k == "gap" && away) blind = true;
    if (back && boundary && e.when>=lastReturn && (!away || e.when>=away))
    {
        locked = false;
        if (away && e.when >= away && !pendingReturn) pendingReturn = e.when;
        if (!away && k != "wake")
        {
            int missed = 0;
            for (const auto& item : history)
                if (!item.read && item.kind == "failure" && item.row.level!=Urgent && item.row.when > lastReturn && item.row.when <= e.when) missed += item.count;
            if (missed) Signal(Failures, std::to_string(missed) + " failed attempts since the last sign-in.", Review, e.when);
        }
        lastReturn = e.when;
    }
    if (tamper && level >= Review) Signal(Safeguards, e.title, level, e.when);
    if (k == "remote" || k == "lockout") Signal(Remote, e.title, Urgent, e.when);
    if (failure && policy.threshold == 1) Signal(Failures, e.title, Urgent, e.when);
    Record(tamper ? Tampering : Access, std::move(row), k);
    if (failure) history.back().failureGroup=e.title+"\n"+e.account;
}

void Model::ImportEarlier(const std::vector<Observation>& events,Time before)
{
    // First setup can reveal older audit records. Group them in isolation so
    // past logons cannot end an active absence or trigger a live notification.
    Model replay;
    replay.initial=true;
    replay.owner=owner;
    replay.ownerSid=ownerSid;
    replay.policy=policy;
    const auto cleared=seen.find("history/cleared");
    for (auto event : events)
    {
        if (event.when>=before || event.key.rfind("Security/",0)!=0 || seen.count(event.key)) continue;
        if (cleared!=seen.end() && event.when<cleared->second) continue;
        event.historical=true;
        replay.Ingest(event);
    }
    seen.merge(replay.seen);
    for (auto& event : replay.history)
        if (event.section==Access || event.section==Tampering || event.section==Startup) history.push_back(std::move(event));
}

void Model::EndAway(Time now)
{
    if (!away || now < away) return;
    const auto returned = pendingReturn >= away && pendingReturn <= now ? pendingReturn : now;
    const auto seconds = returned - away;
    Text duration = std::to_string(seconds / 3600) + "h " + std::to_string((seconds / 60) % 60) + "m";
    if (seconds < 60) duration = std::to_string(seconds) + "s";
    Text details = awayReason + "   /   " + Stamp(away) + "\nReturned   /   " + Stamp(returned);
    int count = 0, failures = 0;
    bool needsNotice=false;
    std::set<Text> incidents;
    Level level = Info;
    for (const auto& item : history)
    {
        const auto& r = item.row;
        if (item.read || item.section == Reports || r.when < away || r.when > returned || r.level < Review || r.recognized) continue;
        auto row=r;
        row.activity=item.kind;
        auto key=IncidentKey(item.section,row);
        if (!key.empty() && !incidents.insert(key).second) continue;
        if (item.kind == "failure") failures += item.count;
        const auto category=item.kind=="failure"?Failures:item.kind=="remote" || item.kind=="lockout"?Remote:Safeguards;
        auto sent=lastAlerts.find(static_cast<int>(category)*4+Urgent);
        if (r.level!=Urgent || sent==lastAlerts.end() || sent->second<away) needsNotice=true;
        ++count;
        level = std::max(level, r.level);
        if (details.size() < 6000) details += "\n" + Stamp(r.when) + "   " + r.title;
    }
    if (!count) details += "\nNo noteworthy activity was recorded by the available sources.";
    if (blind) details += "\nCoverage gap. Sleep, shutdown or an interruption limited observation.";
    details += "\nSnapshot changes are timed at discovery. Audit coverage depends on Windows policy and permissions.";
    const auto title = duration + " away   /   " + std::to_string(count) + (count == 1 ? " incident" : " incidents");
    Record(Reports, {"report/" + std::to_string(away), title, Stamp(returned), details, level, returned}, "report");
    history.back().first=away;
    if (needsNotice && policy.Notify(Returns))
        Signal(Returns, title + (failures ? ", including " + std::to_string(failures) + " failed attempts." : ". Review your away report."), level, now);
    else if (needsNotice && failures) Signal(Failures, std::to_string(failures) + " failed attempts while away.", level, now);
    lastReturn = returned;
    locked = false;
    away = pendingReturn = 0;
    blind = false;
}

Text Describe(const Entry& e)
{
    Text result=e.name + (e.path.empty() ? "" : "\n" + e.path) + "\n" + e.config +
        (e.stamp.empty() ? "" : "\nConfiguration ID   " + e.stamp.substr(0,16)) +
        (e.signature.empty() ? "" : "\n" + e.signature);
    for (const auto& [label,value] : e.fields)
        result+="\n"+label+"   "+(value.size()==64 && value.find_first_not_of("abcdefABCDEF0123456789")==Text::npos?value.substr(0,16):value);
    return result;
}

void Model::Compare(const Text& mechanism, std::map<Text, Entry> entries, Time now)
{
    inventory.reset();
    for (auto& [id,e] : entries) e.observed=now;
    if (mechanism=="Services") ReassessInstances(entries);
    const auto previous = baseline.find(mechanism);
    if (previous != baseline.end())
    {
        const auto& old = previous->second;
        const auto first=history.size();
        const auto change = [&](const Text& id, const Entry* before, Entry* after)
        {
            const auto& entry = after ? *after : *before;
            const auto key = mechanism + "/" + id;
            const Text action = !after ? "Removed" : !before ? "Added" : "Modified";
            Text fields;
            const bool complete=before && after && before->fields.size()==after->fields.size() &&
                std::all_of(before->fields.begin(),before->fields.end(),[&](const auto& field){
                    return after->fields.count(field.first)!=0;
                });
            auto changed=[&](const Text& name){ if (!fields.empty()) fields+=", "; fields+=name; };
            if (before && after)
            {
                after->observed=before->observed;
                after->modified=before->modified;
                if (!complete && mechanism=="Services")
                {
                    after->bitsHost=false;
                    after->servicing=0;
                    after->verifiedVersion.clear();
                }
                if (before->path!=after->path) changed("Executable");
                if (before->config!=after->config && !before->fields.count("Start mode"))
                    changed(mechanism=="Services"?"Start mode or account":"Configuration");
                // New properties seed silently. An inaccessible optional property
                // keeps its last known value until it can be checked again.
                for (const auto& [field,value] : before->fields)
                {
                    if (field=="Start boundary" && !after->fields.count(field)) continue;
                    auto [it,inserted]=after->fields.try_emplace(field,value);
                    if (!inserted && it->second!=value) changed(field);
                }
                if (before->stamp!=after->stamp && (mechanism!="Scheduled tasks" || before->fields.empty()))
                    changed(mechanism=="Scheduled tasks"?"Legacy task definition":mechanism=="Services"?"Launch command":"Configuration ID");
                if (fields.empty()) return;
                after->modified=now;
            }
            const bool routine=mechanism=="Services" && (!before || !after) &&
                !entry.instanceOf.empty() && ServiceBase(id)==entry.instanceOf;
            Text detail = mechanism + "\nPrevious\n" + (before ? Describe(*before) : "Absent") +
                "\n\nCurrent\n" + (after ? Describe(*after) : "Absent");
            if (!fields.empty()) detail+="\n\nChanged fields   "+fields+"\n";
            if (routine) detail+="\nWindows session instance of "+entry.instanceOf+". The service configuration matched its template.";
            else detail+="\n\nCheck the executable and settings. Software updates can also cause changes.";
            const auto title = action + "   " + entry.name;
            // Only an explicitly recognized, identical configuration transition
            // can recur quietly. Never trust an application name or publisher.
            const auto rule=recognized.find(key);
            const bool expected=mechanism=="Services" && complete && rule!=recognized.end() && rule->second==detail &&
                after->fields.count("Start mode") && after->fields.at("Start mode")!="Disabled" &&
                fields=="Start mode" && before->stamp==after->stamp;
            const auto level=routine?Normal:expected?Info:Review;
            Record(Startup, {key,title,mechanism+"   /   "+Stamp(now)+(routine?"   /   Routine session activity":""),
                detail,level,now,expected},routine?"session-service":"configuration");
            if (mechanism=="Scheduled tasks" && complete && after->rescheduled &&
                id=="\\Microsoft\\Windows\\Flighting\\OneSettings\\RefreshCache" &&
                fields=="Start boundary, Trigger details, Triggers" &&
                after->fields.count("Permissions") && after->fields.at("Permissions").size()==64 &&
                after->fields.count("Owner SID") && after->fields.count("Run as") && after->fields.count("Action details") &&
                after->fields.count("Run level") && after->fields.at("Run level")=="0" &&
                after->fields.at("Owner SID")=="S-1-5-18" && after->fields.at("Run as")=="SYSTEM " &&
                after->fields.at("Action details")=="ComHandlerAction {E07647F7-AED2-48D9-9720-939BC24A8A3C}")
            {
                auto& activity=history.back().row;
                activity.level=Info;
                activity.explanation="Only the next start time moved forward. The system task's action, other triggers, account and permissions matched.";
            }
        };
        for (auto& [id, e] : entries)
        {
            auto it = old.find(id);
            change(id,it==old.end()?nullptr:&it->second,&e);
        }
        for (const auto& [id, e] : old) if (!entries.count(id)) change(id, &e, nullptr);
        // Wait for both sides of a version replacement before notifying.
        if (mechanism=="Services") ClassifyServices(entries,first);
        if (mechanism=="Scheduled tasks") CorrelateTasks();
        for (size_t i=first;i<history.size();++i)
        {
            const auto& row=history[i].row;
            if (row.level<Review) continue;
            const auto action=row.title.substr(0,row.title.find("   "));
            const bool pending=std::any_of(history.begin(),history.begin()+first,[&](const Event& e){
                return e.section==Startup && !e.read && !e.row.recognized && e.row.level==row.level &&
                    e.row.key==row.key && e.row.title.find(action+"   ")==0 &&
                    (e.row.detail==row.detail || (e.kind=="configuration-audit" && std::abs(e.row.when-now)<1200));
            });
            if (!pending) Signal(Changes,"Startup configuration changed. Review the changes in Security Center.",row.level,now);
        }
    }
    for (auto& [id,entry] : entries) entry.previousCommands.clear();
    baseline[mechanism] = std::move(entries);
}

void Model::ObserveDevices(const std::map<Text, Device>& observed, Time now)
{
    std::set<Text> established;
    for (auto& [id,d] : devices)
    {
        established.insert(d.network);
        d.state="Not recently observed";
    }
    for (const auto& [id,current] : observed)
    {
        auto [it,inserted]=devices.try_emplace(id,current);
        auto& d=it->second;
        if (inserted) d.first=now;
        d.last=now;
        if (!d.address.empty() && d.address!=current.address)
            d.previous=(d.address+"   /   "+d.previous).substr(0,1024);
        d.address=current.address;
        d.adapter=current.adapter;
        d.gateway=current.gateway;
        d.method=current.method;
        if (current.reachable) d.reachable=now;
        d.state=current.state;
        if (!current.manufacturer.empty()) d.manufacturer=current.manufacturer;
        if (!current.name.empty()) d.name=current.name;
        // First observation on a new network is a silent, untrusted baseline.
        if (seeded && inserted && established.count(current.network))
        {
            Record(Devices,{id,"New network neighbor",d.address,d.mac,Review,now},"device");
            Signal(Neighbors,"A new neighbor appeared in the local network cache.",Review,now);
        }
    }
    seeded=true;
}

void Model::CheckProtection(const std::vector<Row>& rows, Time now)
{
    for (const auto& r : rows)
    {
        // A definition age is a standing freshness recommendation. The daily
        // counter advancing does not establish that protection was disabled.
        if (r.level == Info || r.key == "updates" || r.key=="definitions") continue;
        auto& last = protections[r.key];
        if (!last.empty() && last != r.summary)
        {
            const Text message = r.title + " changed";
            auto severity = r.level >= Review ? Urgent : Info;
            Record(Tampering, {"status/" + r.key + "/" + std::to_string(now), message, Stamp(now) + "   /   Local snapshot",
                "Previously   " + last + "\nNow   " + r.summary + "\n" + r.detail, severity, now}, "change");
            Signal(Safeguards, message + ". " + r.summary, severity, now);
        }
        last = r.summary;
    }
}

void Model::Recognize(const Text& key,const Text& detail,Time when)
{
    if (devices.count(key))
    {
        auto& device=devices.at(key);
        device.known=!device.known;
        for (auto& e : history)
            if (e.section==Devices && e.row.key==key)
            {
                e.row.recognized=device.known;
                if (device.known) e.read=true;
            }
        return;
    }
    for (auto it=history.rbegin();it!=history.rend();++it)
    {
        auto& e=*it;
        if (e.section!=Startup || e.row.key!=key || (when && (e.row.when!=when || e.row.detail!=detail))) continue;
        inventory.reset();
        if (e.row.recognized)
        {
            if (recognized.count(key) && recognized.at(key)==e.row.detail) recognized.erase(key);
            e.read=e.row.recognized=false;
            if (e.row.level==Info) e.row.level=Review;
        }
        else if (e.row.level==Review)
        {
            e.read=e.row.recognized=true;
            if (key.find("Services/")==0 && e.row.detail.find("\nChanged fields   Start mode\n")!=Text::npos)
                recognized[key]=e.row.detail;
        }
        return;
    }
}

void Policy::RestoreDefaults(Time now)
{
    // Give existing records their original lifetime if the default is shorter.
    const auto keep=days>Policy{}.days ? now : retainedThrough;
    *this=Policy{};
    retainedThrough=keep;
}
bool Policy::Expired(Time stamp,Time now) const
{
    const int lifetime=retainedThrough && stamp<=retainedThrough ? 90 : days;
    return stamp<now-lifetime*86400LL;
}
bool Policy::Discover(bool due,bool returning,bool requested) const
{
    return requested || (discovery!=Discovery::Manual && due) || (discovery==Discovery::Automatic && returning);
}
Time Policy::NextDiscovery(Time now) const
{
    if (discovery==Discovery::Manual) return std::numeric_limits<Time>::max();
    return now+(discovery==Discovery::Automatic ? 300 : 1800);
}
void Model::ClearHistory()
{
    seen["history/cleared"]=Now();
    recentFailures.clear();
    history.clear();
    inventory.reset();
    away=pendingReturn=0;
    blind=locked=false;
    devices.clear();
    recognized.clear();
    seeded=false;
}
void Model::MarkReviewed(const Text& key, const Text& detail, Time when)
{
    // A startup entry can change repeatedly. Only acknowledge the occurrence shown.
    for (auto& event : history)
    {
        if (!event.read && !event.row.recognized && (event.row.level>=Review || event.section==Reports) &&
            event.row.key==key && event.row.when==when && event.row.detail==detail)
        {
            event.read=true;
            return;
        }
    }
}
void Model::Trim(Time now)
{
    std::stable_sort(history.begin(), history.end(), [](const auto& a, const auto& b){ return a.row.when < b.row.when; });
    history.erase(std::remove_if(history.begin(),history.end(),
        [&](const auto& e){ return policy.Expired(e.row.when,now); }),history.end());
    if (history.size() > 1500) history.erase(history.begin(), history.end() - 1500);
    for (auto it = seen.begin(); it != seen.end();)
        if (policy.Expired(it->second,now)) it = seen.erase(it); else ++it;
    if (seen.size() > 6000)
    {
        std::vector<std::pair<Time, Text>> ordered;
        for (const auto& [key, at] : seen)
            if (key!="history/cleared") ordered.emplace_back(at, key);
        std::sort(ordered.begin(), ordered.end());
        for (size_t i = 0; i < ordered.size() - 5000; ++i) seen.erase(ordered[i].second);
    }
    for (auto it = devices.begin(); it != devices.end();)
        if (policy.Expired(it->second.last,now)) it = devices.erase(it); else ++it;
    while (devices.size() > 512)
        devices.erase(std::min_element(devices.begin(), devices.end(), [](const auto& a, const auto& b){
            return a.second.last < b.second.last;
        }));
    if (recognized.size() > 1500) recognized.clear();
}

void Model::Populate(Snapshot& out) const
{
    out.policy = policy;
    out.attention.clear();
    out.urgent.clear();
    out.reviewEntries.clear();
    out.failedAttempts = out.failureIncidents = 0;
    for (auto section : {Access, Startup, Tampering, Devices, Reports}) out.rows[section].clear();
    out.activityEntries.clear();
    out.taskDetails.clear();
    const auto tasks=baseline.find("Scheduled tasks");
    std::map<Text,size_t> pendingGroups, infoGroups;
    const auto groupRecord = [&](Section source,const Row& row,bool pending){
        auto& list=pending?out.reviewEntries:out.activityEntries;
        auto& groups=pending?pendingGroups:infoGroups;
        auto key=IncidentKey(source,row);
        if (!key.empty())
        {
            auto [it,inserted]=groups.emplace(key,list.size());
            if (!inserted)
            {
                auto& group=list[it->second];
                group.related.push_back(row);
                if (row.when>group.row.when || (row.correlation.find("update/")==0 && row.title.find("Added   ")==0))
                    std::swap(group.row,group.related.back());
                return;
            }
        }
        if (pending)
        {
            if (row.level==Urgent) out.urgent.insert(source);
            ++out.attention[source];
        }
        if (source!=Reports) list.push_back({source,row});
    };
    // A standing recommendation belongs on the protection card. An observed
    // transition (e.g. a disabled firewall) remains a separate, reviewable event.
    for (const auto& row : out.rows[Protection])
        if (row.level>=Review) ++out.attention[Protection];
    for (auto it = history.rbegin(); it != history.rend(); ++it)
    {
        const auto& item = *it;
        auto row = item.row;
        if (item.section==Startup && tasks!=baseline.end() && row.key.find("Scheduled tasks/")==0 &&
            !out.taskDetails.count(row.key))
        {
            auto found=tasks->second.find(row.key.substr(16));
            if (found!=tasks->second.end()) out.taskDetails.emplace(row.key,Describe(found->second));
        }
        row.activity = item.kind;
        row.count = item.count;
        row.reviewed = item.read;
        row.first = item.first;
        if (item.section==Reports) { out.rows[Reports].push_back(std::move(row)); continue; }
        if (item.section==Devices && devices.count(row.key))
        {
            const auto& device=devices.at(row.key);
            auto label=!device.alias.empty()?device.alias:device.name;
            if (!label.empty()) row.title="New device   "+label;
        }
        if (!item.read && row.level >= Review && !row.recognized)
        {
            groupRecord(item.section,row,true);
            if (item.kind == "failure")
            {
                ++out.failureIncidents;
                out.failedAttempts += item.count;
            }
        }
        if (item.section == Devices) continue;
        if (item.section==Startup) row.comparison=CompareFields(row);
        if (item.read) row.summary += "   /   Reviewed";
        if (row.level<Review && item.section!=Reports)
            groupRecord(item.section,row,false);
        if (row.recognized) row.level = Normal;
        out.rows[item.section].push_back(std::move(row));
    }
    // Refresh can publish newly recovered older logons before the next Trim.
    auto& access = out.rows[Access];
    const auto newestFirst = [](const Row& a,const Row& b){ return a.when > b.when; };
    if (!std::is_sorted(access.begin(),access.end(),newestFirst))
        std::stable_sort(access.begin(),access.end(),newestFirst);
    BuildViews(out);
    auto& list = out.rows[Devices];
    std::map<Text,const Event*> discoveries;
    for (const auto& e : history) if (e.section==Devices) discoveries[e.row.key]=&e;
    for (const auto& [id,d] : devices)
    {
        const auto name=!d.alias.empty()?d.alias:!d.name.empty()?d.name:d.gateway?"Network gateway":"Unknown device";
        const bool local=d.mac.size()==17 && (std::strtoul(d.mac.substr(0,2).c_str(),nullptr,16)&2);
        const auto event=discoveries.find(id);
        const bool reviewed=event!=discoveries.end() && event->second->read;
        const bool fresh=event!=discoveries.end() && !reviewed && !d.known;
        const auto address=d.address.substr(0,d.address.find_first_of(", "));
        const Text state=d.state=="Not recently observed"?"Not recently observed":
            d.reachable && d.reachable==d.last?"Reachable at last check":"Reachability unknown";
        const Text status=d.known?"Recognized":fresh?"New - needs review":reviewed?"Reviewed, unrecognized":"Previously seen, unrecognized";
        Text detail=status+"\n"+state+"\nLast observed   "+Stamp(d.last)+"\nFirst observed   "+Stamp(d.first)+
            "\nHostname (cached)   "+(d.name.empty()?"Unknown":d.name)+"\nAddresses   "+d.address+
            "\nPrevious observations   "+(d.previous.empty()?"None saved":d.previous)+
            "\nMAC   "+d.mac+(local?" (locally administered, possibly randomized)":"")+
            "\nOrganization   "+(d.manufacturer.empty()?"Unknown":d.manufacturer+" (local IEEE prefix match)")+
            "\nInterface   "+(d.adapter.empty()?"Unknown":d.adapter)+"\nNetwork   "+(d.network.empty()?"Unknown":d.network)+
            "\nDiscovery   "+(d.method.empty()?"Windows neighbor cache":d.method)+
            (d.gateway?"\nMatches a configured gateway address.":"")+
            "\nA cache entry, name or manufacturer cannot confirm identity, trust or current connectivity.";
        if (d.reachable) detail+="\nLast reachable observation   "+Stamp(d.reachable);
        Row row{id,name,address+"   /   "+status+"   /   "+state,detail,fresh?Review:Info,d.last,d.known};
        row.reviewed=reviewed;
        row.activity=d.gateway?"gateway":"device";
        row.explanation=d.mac+(d.manufacturer.empty()?"":"   /   "+d.manufacturer);
        list.push_back(std::move(row));
    }
    std::stable_sort(list.begin(), list.end(), [](const Row& a, const Row& b){ return a.when > b.when; });
    std::stable_sort(out.activityEntries.begin(),out.activityEntries.end(),[](const ReviewEntry& a,const ReviewEntry& b){
        return a.row.when>b.row.when;
    });
    std::stable_sort(out.reviewEntries.begin(),out.reviewEntries.end(),[](const ReviewEntry& a,const ReviewEntry& b){
        if (a.row.level != b.row.level) return a.row.level > b.row.level;
        return a.row.when > b.row.when;
    });
}

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Row, key, title, summary, detail, level, when, recognized, explanation, correlation)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Event, section, row, kind, count, first, read, failureGroup)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Entry, name, path, config, stamp, signature, fields, instanceOf, observed, modified)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Device, address, mac, state, alias, name, manufacturer, first, last, known,
    network, adapter, previous, method, gateway, reachable)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(Policy, threshold, minutes, days, enabled, discovery, gaming, retainedThrough)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE(Model, policy, history, seen, baseline, recognized, protections, devices, seeded,
    running, checkpoint, away, pendingReturn, lastReturn, awayReason, blind, locked, lastAlerts)
constexpr size_t MaxFile = 16 * 1024 * 1024;
bool Model::Export(const std::filesystem::path& file) const
{
    // Export only the timeline. Never serialize the entire protected model.
    try
    {
        if (_wcsicmp(file.extension().c_str(),L".json")) return false;
        constexpr const char* sections[]{"Login & access","System protection","Startup & persistence",
            "Security changes","Network monitor","Away reports","PC connections"};
        constexpr const char* levels[]{"Routine","Informational","Needs review","Critical"};
        auto events=nlohmann::json::array();
        for (const auto& event : history)
        {
            const auto& row=event.row;
            events.push_back({
                {"section",static_cast<size_t>(event.section)<std::size(sections)?sections[event.section]:"Other"},
                {"severity",static_cast<size_t>(row.level)<std::size(levels)?levels[row.level]:"Unknown"},
                {"kind",event.kind},{"title",row.title},{"summary",row.summary},{"details",row.detail},
                {"timestamp",row.when},{"localTime",Stamp(row.when)},{"firstTimestamp",event.first},
                {"count",event.count},{"reviewed",event.read},{"recognized",row.recognized},
                {"explanation",row.explanation},{"group",row.correlation}});
        }
        nlohmann::json document;
        document["exportedAt"]=Now();
        document["events"]=std::move(events);
        const auto json=document.dump(2);
        auto temp=file;
        temp+=L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
        HANDLE handle=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if (handle==INVALID_HANDLE_VALUE) return false;
        DWORD bytes=0;
        const bool written=WriteFile(handle,json.data(),static_cast<DWORD>(json.size()),&bytes,nullptr) && bytes==json.size();
        CloseHandle(handle);
        if (written && MoveFileExW(temp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) return true;
        DeleteFileW(temp.c_str());
    }
    catch (...) {}
    return false;
}
bool Model::Save(const std::filesystem::path& file) const
{
    try
    {
        auto data = nlohmann::json(*this).dump();
        if (data.size() > MaxFile - 4096) return false;
        DATA_BLOB raw {static_cast<DWORD>(data.size()), reinterpret_cast<BYTE*>(data.data())}, encrypted {};
        if (!CryptProtectData(&raw, L"Security Center v1", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &encrypted)) return false;
        std::unique_ptr<void, decltype(&LocalFree)> buffer(encrypted.pbData, LocalFree);
        std::filesystem::create_directories(file.parent_path());
        auto temp = file;
        temp += L".new";
        std::ofstream stream(temp, std::ios::binary | std::ios::trunc);
        stream.write(reinterpret_cast<char*>(encrypted.pbData), encrypted.cbData);
        stream.close();
        if (stream && MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return true;
        DeleteFileW(temp.c_str());
    }
    catch (...) {}
    return false;
}
bool Model::Load(const std::filesystem::path& file)
{
    try
    {
        const auto size = std::filesystem::file_size(file);
        if (!size || size > MaxFile) return false;
        std::vector<BYTE> data(static_cast<size_t>(size));
        std::ifstream stream(file, std::ios::binary);
        if (!stream.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(size))) return false;
        DATA_BLOB input {static_cast<DWORD>(size), data.data()}, clear {};
        if (!CryptUnprotectData(&input, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &clear)) return false;
        std::unique_ptr<void, decltype(&LocalFree)> buffer(clear.pbData, LocalFree);
        Model loaded = nlohmann::json::parse(clear.pbData, clear.pbData + clear.cbData).get<Model>();
        if (loaded.policy.discovery<Discovery::Automatic || loaded.policy.discovery>Discovery::Manual)
            loaded.policy.discovery=Discovery::Automatic;
        if (loaded.policy.days < 1 || loaded.policy.days > 90 || loaded.policy.threshold < 1 ||
            loaded.policy.threshold > 20 || loaded.policy.minutes < 1 || loaded.policy.minutes > 60) return false;
        // Only migrate generated labels. Names, paths and user data are literal.
        for (auto& event : loaded.history)
        {
            auto& row=event.row;
            if (row.key.rfind("session/",0)==0)
            {
                if (row.detail=="Observed by Rex in this Windows session.") row.detail="Observed in this Windows session.";
                const auto pos=row.summary.find("   /   Rex session");
                if (pos!=Text::npos) row.summary.replace(pos,Text::npos,"   /   Local session");
            }
            if (row.key.rfind("status/",0)==0)
            {
                const auto pos=row.summary.find("   /   Rex snapshot");
                if (pos!=Text::npos) row.summary.replace(pos,Text::npos,"   /   Local snapshot");
            }
            if (row.key.rfind("offline/",0)==0 && row.detail.rfind("Rex was closed after ",0)==0)
                row.detail.replace(0,3,"The app");
        }
        *this = std::move(loaded);
        return true;
    }
    catch (...) { return false; }
}
}
