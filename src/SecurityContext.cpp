#include "Security.h"
#include <sddl.h>
#include <algorithm>
#include <array>
#include <charconv>

namespace rex::security
{
Text DetailValue(const Text& detail,const Text& field)
{
    const auto prefix="\n"+field+"   ";
    const auto pos=detail.find(prefix);
    if (pos==Text::npos) return {};
    const auto start=pos+prefix.size();
    return detail.substr(start,detail.find('\n',start)-start);
}

void Model::IdentifyOwner()
{
    wchar_t user[512] {};
    DWORD length = 512;
    if (GetUserNameW(user, &length)) owner = Utf8(user);
    HANDLE token=nullptr;
    if (OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))
    {
        alignas(TOKEN_USER) BYTE info[sizeof(TOKEN_USER)+SECURITY_MAX_SID_SIZE]{};
        DWORD bytes=0;
        LPWSTR sid=nullptr;
        if (GetTokenInformation(token,TokenUser,info,sizeof(info),&bytes) &&
            ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(info)->User.Sid,&sid))
        {
            ownerSid=Utf8(sid);
            LocalFree(sid);
        }
        CloseHandle(token);
    }
}

bool Model::LocalAlias(const Text& detail)
{
    // Older helpers had no SID. Only resolve a local, successful interactive
    // target, never the account which initiated the logon.
    if (ownerSid.empty() || detail.find(" /   Event 4624\n")==Text::npos) return false;
    const auto type=DetailValue(detail,"Logon type"), ip=DetailValue(detail,"Source IP");
    const auto sid=DetailValue(detail,"Target SID");
    if ((type!="2" && type!="11" && type!="7" && type!="13") ||
        (!ip.empty() && ip!="127.0.0.1" && ip!="::1")) return false;
    if (!sid.empty()) return sid==ownerSid;
    const auto name=DetailValue(detail,"Account");
    if (name.empty() || name.size()>256 || name.find_first_of("\\/\r\n")!=Text::npos) return false;
    wchar_t host[MAX_COMPUTERNAME_LENGTH+1]{};
    DWORD length=MAX_COMPUTERNAME_LENGTH+1;
    if (!GetComputerNameW(host,&length)) return false;
    auto realm=Wide(DetailValue(detail,"Target domain"));
    if (!realm.empty() && _wcsicmp(realm.c_str(),host) && _wcsicmp(realm.c_str(),L"MicrosoftAccount")) return false;
    if (localAliases.count(name)) return localAliases.at(name);
    const auto local=std::wstring(host)+L"\\"+Wide(name);
    BYTE bytes[SECURITY_MAX_SID_SIZE]{};
    wchar_t domain[256]{};
    DWORD size=sizeof(bytes),chars=256;
    SID_NAME_USE use{};
    LPWSTR resolved=nullptr;
    bool match=false;
    if (LookupAccountNameW(nullptr,local.c_str(),bytes,&size,domain,&chars,&use) &&
        use==SidTypeUser && ConvertSidToStringSidW(bytes,&resolved))
    {
        match=ownerSid==Utf8(resolved);
        LocalFree(resolved);
    }
    if (localAliases.size()<64) localAliases[name]=match;
    return match;
}

void Model::ReassessAccess()
{
    for (auto& event : history)
    {
        auto& r=event.row;
        if (r.level!=Review) continue;
        if (event.section==Access && event.kind=="login" && r.key.find("Security/")==0 && LocalAlias(r.detail))
        {
            r.level=Info;
            r.explanation="Windows maps this local sign-in account to your user SID.";
        }
        if (event.section==Tampering && event.kind=="gap" &&
            (r.title=="Unexpected shutdown reported" || r.title=="Monitoring ended unexpectedly"))
        {
            r.level=Info;
            r.explanation="Monitoring was interrupted. Activity may be missing for this period.";
        }
    }
}

namespace
{
using Version=std::array<unsigned,4>;
bool ParseVersion(const Text& text,Version& result)
{
    const auto end=text.data()+text.size();
    auto pos=text.data();
    for (unsigned i=0;i<4;++i)
    {
        const auto part=std::from_chars(pos,end,result[i]);
        if (part.ec!=std::errc{} || result[i]>65535) return false;
        if (i==3) return part.ptr==end;
        if (part.ptr==end || *part.ptr!='.') return false;
        pos=part.ptr+1;
    }
    return false;
}

Text Field(const Entry& entry,const Text& key)
{
    const auto it=entry.fields.find(key);
    return it!=entry.fields.end()?it->second:Text{};
}

bool ModeOnly(const Entry& a,const Entry& b,bool allowDelay)
{
    if (a.path!=b.path || a.stamp!=b.stamp || a.name!=b.name || a.fields.size()!=b.fields.size() ||
        a.stamp.size()!=64 || Field(a,"Permissions").empty() || Field(a,"Account").empty()) return false;
    for (const auto& [label,value] : a.fields)
        if (!b.fields.count(label) || (label!="Start mode" && !(allowDelay && label=="DelayedAutoStart") &&
            value!=b.fields.at(label))) return false;
    return true;
}

Text ReplaceVersion(Text value,const Text& from,const Text& to)
{
    const auto at=value.find(from);
    if (at!=Text::npos) value.replace(at,from.size(),to);
    return value;
}

// A retained v1 change contains the executable path, start mode, account
// and a truncated command hash. Never infer fields it didn't capture.
bool LegacySide(const Text& side,const Text& id,Entry& entry)
{
    const auto split=side.find('\n'),next=side.find('\n',split+1);
    if (split==Text::npos || next==Text::npos) return false;
    entry.name=side.substr(0,split);
    entry.path=side.substr(split+1,next-split-1);
    entry.config=side.substr(next+1,side.find('\n',next+1)-next-1);
    entry.stamp=DetailValue(side,"Configuration ID");
    entry.signature=DetailValue(side,"Signature verified offline");
    return entry.config.find(id+"   /   ")==0 && entry.stamp.size()==16;
}

bool UpdateMatch(const Text& oldId,const Entry& a,const Text& newId,const Entry& b,const Entry& live,bool legacy)
{
    auto from=PathVersion(a.path),to=PathVersion(b.path);
    Version previous{},current{};
    if (!ParseVersion(from,previous) || !ParseVersion(to,current) || previous>=current ||
        live.verifiedVersion!=to || live.path!=b.path || live.config!=b.config ||
        live.stamp.size()!=64 || live.stamp.substr(0,legacy?16:64)!=b.stamp ||
        ReplaceVersion(a.path,from,to)!=b.path || ReplaceVersion(oldId,from,to)!=newId ||
        ReplaceVersion(a.config,from,to)!=b.config || ReplaceVersion(a.name,from,to)!=b.name ||
        a.signature.empty() || a.signature!=b.signature || live.signature.find("Signature verified offline   /   ")!=0 ||
        (legacy?"Signature verified offline   "+a.signature:a.signature)!=live.signature ||
        !live.previousCommands.count(from) || live.previousCommands.at(from).substr(0,legacy?16:64)!=a.stamp)
        return false;
    if (!legacy && (a.fields!=b.fields || Field(a,"Permissions").empty() || Field(a,"Account").empty())) return false;
    return true;
}

void MarkUpdate(Row& added,Row* removed,const Entry& a,const Entry& b,bool legacy)
{
    const auto group="update/"+added.key+"/"+std::to_string(added.when);
    for (auto* row : {&added,removed})
        if (row)
        {
            row->level=Info;
            row->correlation=group;
            row->explanation="Software update from "+PathVersion(a.path)+" to "+PathVersion(b.path)+
                ". Publisher, versioned executable, launch arguments, account and start mode match."+
                (legacy?" Older records did not capture permissions or privileges.":"");
        }
}
}

Text PathVersion(const Text& path)
{
    // Accept a version directory or the version field of a Windows package.
    size_t start=0;
    while ((start=path.find_first_of("\\_",start))!=Text::npos)
    {
        ++start;
        if (start==path.size() || path[start]<'0' || path[start]>'9') continue;
        auto end=path.find_first_of("\\_",start);
        if (end==Text::npos) break;
        auto token=path.substr(start,end-start);
        Version parts{};
        if (ParseVersion(token,parts)) return token;
    }
    return {};
}

bool ExpectedBitsTransition(const Entry& a,const Entry& b)
{
    if (!b.bitsHost || !ModeOnly(a,b,true)) return false;
    const Entry& automatic=Field(a,"Start mode")=="Auto"?a:b;
    const Entry& manual=&automatic==&a?b:a;
    const auto delay=Field(manual,"DelayedAutoStart");
    return automatic.config=="BITS   /   Auto   LocalSystem" && manual.config=="BITS   /   Manual   LocalSystem" &&
        Field(automatic,"Start mode")=="Auto" && Field(manual,"Start mode")=="Manual" &&
        Field(automatic,"DelayedAutoStart")=="1" && (delay=="0" || delay=="Absent" || delay=="1");
}

void Model::CorrelateTasks()
{
    // A short-lived task might still be harmful. Connect both records only
    // when the exact path and configuration agree. Keep the review required.
    std::map<Text,Row*> created;
    for (auto& event : history)
    {
        auto& row=event.row;
        if (event.section!=Startup || row.key.find("Scheduled tasks/")!=0 ||
            (event.kind!="startup" && event.kind!="configuration")) continue;
        if (row.title.find("Added   ")==0) { created[row.key]=&row; continue; }
        auto found=created.find(row.key);
        if (found==created.end()) continue;
        auto& prior=*found->second;
        created.erase(found);
        if (row.title.find("Removed   ")!=0 || row.when<prior.when || row.when-prior.when>86400) continue;
        const auto stamp=DetailValue(prior.detail,"Configuration ID");
        if (stamp.size()!=16 || stamp!=DetailValue(row.detail,"Configuration ID")) continue;
        row.correlation=prior.correlation="task-cycle/"+row.key+"/"+std::to_string(prior.when);
        row.explanation=prior.explanation="Created and removed with the same task definition. Verify which app scheduled it.";
    }
}

void Model::ClassifyServices(const std::map<Text,Entry>& entries,size_t first)
{
    const auto& old=baseline.at("Services");
    std::map<Text,size_t> removed;
    std::vector<size_t> legacyBits;
    bool toAuto=false,toManual=false;
    std::map<Time,std::vector<size_t>> legacyRemoved;
    for (size_t i=0;i<history.size();++i)
    {
        auto& event=history[i];
        auto& row=event.row;
        if (event.section!=Startup || row.level!=Review || row.key.find("Services/")!=0) continue;
        const auto id=row.key.substr(9);
        if (row.title.find("Removed   ")==0)
        {
            if (i>=first) removed[id]=i;
            else if (event.kind=="startup") legacyRemoved[row.when].push_back(i);
        }
        if (!entries.count(id) || row.title.find("Modified   ")!=0) continue;
        const auto& current=entries.at(id);
        if (i>=first && old.count(id))
        {
            const auto& prior=old.at(id);
            if (id=="BITS" && ExpectedBitsTransition(prior,current))
            {
                row.level=Normal;
                row.explanation="BITS switched between demand and delayed automatic startup. Other monitored settings matched.";
            }
            else if (id=="TrustedInstaller" && current.servicing && current.servicing<=row.when &&
                row.when-current.servicing<=1200 && ModeOnly(prior,current,false) &&
                Field(prior,"Start mode")=="Manual" && Field(current,"Start mode")=="Auto")
            {
                row.level=Info;
                row.explanation="Windows servicing recorded a pending restart while the Modules Installer switched to automatic startup.";
            }
            else if (UpdateMatch(id,prior,id,current,current,false)) MarkUpdate(row,nullptr,prior,current,false);
            continue;
        }
        const bool mixed=event.kind=="configuration" &&
            DetailValue(row.detail,"Changed fields")=="Start mode or account";
        if ((id!="BITS" && id!="TrustedInstaller") || (event.kind!="startup" && !mixed)) continue;
        const auto split=row.detail.find("\n\nCurrent\n");
        Entry a,b;
        if (split==Text::npos || row.detail.find("Services\nPrevious\n")!=0 ||
            !LegacySide(row.detail.substr(18,split-18),id,a) || !LegacySide(row.detail.substr(split+10),id,b)) continue;
        if (a.path!=current.path || b.path!=current.path || a.stamp!=current.stamp.substr(0,16) ||
            a.stamp!=b.stamp || a.name!=b.name || a.name!=current.name) continue;
        if (id=="TrustedInstaller")
        {
            if (!mixed && current.servicing>0 && (current.servicingUpdates.count(row.when) ||
                (current.servicing<=row.when && row.when-current.servicing<=1200)) &&
                a.config=="TrustedInstaller   /   Manual   localSystem" && b.config=="TrustedInstaller   /   Auto   localSystem")
            {
                row.level=Info;
                row.explanation="Windows servicing coincided with the switch to automatic startup. "
                    "The command and account matched. Older records did not capture permissions.";
            }
            continue;
        }
        const Text manual="BITS   /   Manual   LocalSystem", automatic="BITS   /   Auto   LocalSystem";
        if (!current.bitsHost) continue;
        if (mixed)
        {
            if (a.config==manual && b.config==automatic &&
                DetailValue(row.detail,"DelayedAutoStart")=="1" && DetailValue(row.detail,"Account")=="LocalSystem" &&
                row.detail.substr(0,split).find("\nStart mode   ")==Text::npos)
            {
                row.level=Info;
                row.explanation="BITS switched from demand to delayed automatic startup with the same command and account. Earlier permissions were not captured.";
            }
        }
        else if ((a.config==manual && b.config==automatic) || (a.config==automatic && b.config==manual))
        {
            toAuto|=b.config==automatic;
            toManual|=b.config==manual;
            legacyBits.push_back(i);
        }
    }
    // Require repeated changes and a corroborating delayed-auto configuration.
    if (toAuto && toManual && Field(entries.at("BITS"),"DelayedAutoStart")=="1")
        for (auto i : legacyBits)
        {
            auto& r=history[i].row;
            r.level=Info;
            r.explanation="Repeated BITS startup changes matched the current Windows service, command and account. "
                "Older records lack the delay flag, permissions and privileges.";
        }

    for (size_t i=0;i<history.size();++i)
    {
        auto& e=history[i];
        auto& added=e.row;
        if (e.section!=Startup || added.level!=Review || added.key.find("Services/")!=0 ||
            added.title.find("Added   ")!=0) continue;
        auto id=added.key.substr(9);
        if (!entries.count(id)) continue;
        const auto& live=entries.at(id);
        if (live.verifiedVersion.empty()) continue;
        if (i>=first)
        {
            for (auto [prior,index] : removed)
                if (UpdateMatch(prior,old.at(prior),id,live,live,false))
                {
                    MarkUpdate(added,&history[index].row,old.at(prior),live,false);
                    break;
                }
        }
        else if (e.kind=="startup" && legacyRemoved.count(added.when))
        {
            Entry b;
            const Text prefix="Services\nPrevious\nAbsent\n\nCurrent\n";
            if (added.detail.find(prefix)!=0 || !LegacySide(added.detail.substr(prefix.size()),id,b)) continue;
            for (auto index : legacyRemoved.at(added.when))
            {
                auto& removal=history[index].row;
                const auto prior=removal.key.substr(9);
                Entry a;
                if (removal.level==Review && removal.detail.find("Services\nPrevious\n")==0 &&
                    removal.detail.find("\n\nCurrent\nAbsent\n")!=Text::npos &&
                    LegacySide(removal.detail.substr(18),prior,a) && UpdateMatch(prior,a,id,b,live,true))
                {
                    MarkUpdate(added,&removal,a,b,true);
                    break;
                }
            }
        }
    }
}
}
