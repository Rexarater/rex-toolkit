#include "Security.h"
#include <algorithm>

namespace rex::security
{
Text ServiceBase(const Text& name)
{
    const auto split=name.rfind('_');
    if (split==Text::npos || !split || split+1==name.size() || name.size()-split>17 ||
        name.find_first_not_of("0123456789abcdefABCDEF",split+1)!=Text::npos) return {};
    return name.substr(0,split);
}

bool MatchesTemplate(const Text& id,const Entry& service,const Entry& definition,const Text& type,const Text& mode)
{
    auto base=ServiceBase(id);
    if (base.empty() || definition.name!=base || !definition.fields.count("Type") ||
        !definition.fields.count("Start mode")) return false;
    auto flags=std::atoi(definition.fields.at("Type").c_str());
    const Text label=mode=="2"?"Auto":mode=="3"?"Manual":mode=="4"?"Disabled":"";
    if ((flags&(SERVICE_USER_SERVICE|SERVICE_USERSERVICE_INSTANCE))!=SERVICE_USER_SERVICE ||
        type!=std::to_string(flags|SERVICE_USERSERVICE_INSTANCE) || mode!=definition.fields.at("Start mode") ||
        label.empty() || service.config!=id+"   /   "+label+"   " || service.stamp.empty() ||
        service.stamp!=definition.stamp || service.path.empty() || service.path!=definition.path) return false;
    for (auto key : {"Service DLL","RequiredPrivileges","ServiceSidType","DelayedAutoStart"})
    {
        auto item=service.fields.find(key);
        if (item==service.fields.end() || (item->second!="Absent" &&
            (!definition.fields.count(key) || item->second!=definition.fields.at(key)))) return false;
    }
    return true;
}

// Older snapshots did not store the service type. Require a live verified
// sibling, matching historical configuration and a cohort of different
// templates appearing/disappearing together under the same session suffix.
void Model::ReassessInstances(const std::map<Text, Entry>& services)
{
    std::map<Text,std::pair<Text,const Entry*>> verified;
    for (const auto& [id,e] : services)
        if (!e.instanceOf.empty() && ServiceBase(id)==e.instanceOf && e.stamp.size()==64 &&
            !e.path.empty() && e.config.find(id+"   /   ")==0)
            verified[e.instanceOf]={id,&e};

    std::map<Text,std::set<Text>> cohorts;
    std::vector<std::pair<Event*,Text>> matches;
    for (auto& event : history)
    {
        auto& r=event.row;
        if (event.section!=Startup || event.kind!="startup" || r.level!=Review || r.key.find("Services/")!=0) continue;
        const bool added=r.title.find("Added   ")==0;
        if (!added && r.title.find("Removed   ")!=0) continue;
        const auto id=r.key.substr(9),base=ServiceBase(id);
        auto live=verified.find(base);
        if (live==verified.end()) continue;
        const auto& [current,entry]=live->second;
        const Text prefix=added?"Services\nPrevious\nAbsent\n\nCurrent\n":"Services\nPrevious\n";
        if (r.detail.find(prefix)!=0) continue;
        const auto newline=r.detail.find('\n',prefix.size());
        const auto expected="\n"+entry->path+"\n"+id+entry->config.substr(current.size())+
            "\nConfiguration ID   "+entry->stamp.substr(0,16)+"\n";
        if (newline==Text::npos || r.detail.compare(newline,expected.size(),expected)!=0 ||
            (!added && r.detail.find("\n\nCurrent\nAbsent\n")==Text::npos)) continue;
        auto group=id.substr(base.size())+(added?"+":"-")+std::to_string(r.when);
        cohorts[group].insert(base);
        matches.emplace_back(&event,group);
    }
    for (const auto& [event,group] : matches)
        if (cohorts[group].size()>=2)
        {
            event->row.level=Normal;
            event->kind="session-service";
            event->row.summary+="   /   Routine session activity";
        }
}

Text IncidentKey(Section source,const Row& row)
{
    if (!row.correlation.empty()) return row.correlation;
    // Never use a display name or a time bucket alone as identity.
    if (source==Startup && row.key.find('/')!=Text::npos)
    {
        auto action=row.title.substr(0,row.title.find("   "));
        if (row.activity=="session-service" && row.level==Normal && row.key.find("Services/")==0 &&
            !ServiceBase(row.key.substr(9)).empty())
            return "session/"+row.key.substr(row.key.rfind('_'))+"/"+action+"/"+std::to_string(row.when);
        if (action=="Added" || action=="Removed" || action=="Modified")
            return "startup/"+row.key+"\n"+action+"\n"+std::to_string(row.level);
    }
    if (source==Access && row.activity=="login" && row.detail.find("Event 4624")!=Text::npos &&
        row.detail.find("\nAccount   ")!=Text::npos)
    {
        auto detail=row.detail;
        const auto session=DetailValue(detail,"Logon session");
        const auto linked=DetailValue(detail,"Linked session");
        // Windows can emit a reciprocal pair of linked tokens. Normalize
        // only their order and retain the target SID and all other evidence.
        if (!DetailValue(detail,"Target SID").empty() && !session.empty() && !linked.empty() &&
            session!="0x0" && linked!="0x0" && session>linked)
        {
            auto fields="\nLogon session   "+session+"\nLinked session   "+linked;
            auto at=detail.find(fields);
            if (at!=Text::npos) detail.replace(at,fields.size(),"\nLogon session   "+linked+"\nLinked session   "+session);
        }
        return "login/"+std::to_string(row.when)+"\n"+detail;
    }
    return {};
}

Text ReviewReason(Section source,const Row& row)
{
    if (!row.explanation.empty()) return row.explanation;
    if (source==Startup)
    {
        if (row.recognized) return "You recognized this configuration.";
        if (row.level==Normal) return "Windows created or removed a session service matching its template.";
        const bool task=row.key.find("Scheduled tasks/")==0;
        const bool service=row.key.find("Services/")==0;
        const auto fields=DetailValue(row.detail,"Changed fields");
        const auto current=row.detail.find("\n\nCurrent\n");
        if (row.activity=="configuration-audit")
            return "Windows audited this change. Check the initiator and the entry it affected.";
        if (task && fields.empty())
        {
            if (row.title.find("Removed")==0)
                return "Task removed. Check whether its app was uninstalled or its schedule expired.";
            if (row.title.find("Added")==0)
                return "A new task can run unattended. Check its action and the account it runs as.";
            return "Task definition changed. The older record lacks field details. Check the action and schedule.";
        }
        if (!fields.empty())
        {
            if (fields.find("Permissions")!=Text::npos || fields.find("Owner")!=Text::npos)
                return "Access rights changed. Check who can modify this entry.";
            if (fields.find("Run level")!=Text::npos || fields.find("RequiredPrivileges")!=Text::npos)
                return "Privileges changed. Check whether this entry now runs with elevated rights.";
            if (fields.find("Account")!=Text::npos || fields.find("Principal")!=Text::npos)
                return "The execution identity changed. Verify the account and its privileges.";
            if (fields.find("Triggers")!=Text::npos) return "Task schedule changed. Check when and how often it can run.";
            if (fields.find("Actions")!=Text::npos) return "Task action changed. Verify the program or handler before trusting it.";
            if (fields.find("Start mode")!=Text::npos)
                return "Startup behavior changed. Check whether the service now starts automatically or is disabled.";
            if (fields.find("Executable")!=Text::npos || fields.find("Launch command")!=Text::npos)
                return "The launch command changed. Confirm the program and its publisher.";
            return "Check the new startup settings. Changed fields include "+fields+".";
        }
        if (row.title.find("Removed")==0)
            return "Removed startup entry. Confirm the app was uninstalled or replaced.";
        if (row.title.find("Added")==0)
        {
            if (row.key.find("Drivers/")==0) return "A driver was added. Verify its source and the hardware or app that installed it.";
            if (service) return "A new service can run in the background. Verify the executable and account.";
            return "A new program can start with Windows. Check whether you installed it.";
        }
        if (current!=Text::npos)
        {
            const auto before=PathVersion(row.detail.substr(0,current)),after=PathVersion(row.detail.substr(current));
            if (!before.empty() && !after.empty() && before!=after)
                return "Possible update from "+before+" to "+after+". Verify the publisher and launch command.";
        }
        if (row.key=="Services/TrustedInstaller")
            return "Installer startup changed. Check Windows Update for a pending restart.";
        return "Check the old and new launch settings. An application update could not be verified.";
    }
    if (source==Access)
    {
        if (row.activity=="system-login") return "Windows opened a local system or virtual account session.";
        if (row.activity=="login" || row.activity=="unlock") return row.level<Review?
            "Local Windows session activity.":"This account could not be matched to yours. Check the target account and time.";
        if (row.activity=="failure")
        {
            auto why=DetailValue(row.detail,"Reason");
            return (why.empty()?"Windows rejected a sign-in.":why+".")+" Check the account and source.";
        }
        if (row.activity=="remote") return "Remote Desktop connected. Check the source address and account.";
        if (row.activity=="lockout") return "Windows locked an account. Check recent failed attempts and their source.";
        return "Windows recorded this session or power event.";
    }
    if (source==Protection) return "Windows reports a protection setting that needs attention.";
    if (source==Devices) return "This device was first seen after the initial network check.";
    if (row.activity=="gap") return "Part of the activity history may be missing.";
    if (row.activity=="threat") return "Windows reported a possible threat. Check Windows Security.";
    if (row.title.find("Firewall")!=Text::npos) return "Check which traffic the firewall now allows or blocks.";
    if (row.title.find("Defender")!=Text::npos) return "Check real-time protection and exclusions in Windows Security.";
    if (row.title=="Security log cleared") return "Audit records were erased. Check who cleared the log.";
    if (row.title=="Audit policy changed") return "Check whether Windows still records the events you rely on.";
    if (row.title=="Member added to Administrators") return "Verify that this account should have administrator rights.";
    if (row.title=="User account created") return "Confirm that you expected this new Windows account.";
    if (row.level<Review) return "Recorded for reference. No review needed.";
    return "Check the previous and current protection settings in Windows Security.";
}
}
