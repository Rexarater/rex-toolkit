#include "Security.h"
#include <algorithm>
#include <charconv>

namespace rex::security
{
Text Duration(Time seconds)
{
    if (seconds<0) return "Unknown duration";
    if (seconds<60) return std::to_string(seconds)+"s";
    return (seconds>=3600?std::to_string(seconds/3600)+"h ":"")+std::to_string(seconds/60%60)+"m";
}

bool HealthEvent(const Row& r)
{
    return r.activity=="gap" || r.activity=="health" || r.activity=="boot" ||
        r.activity=="shutdown" || r.activity=="sleep" || r.activity=="hibernate" || r.activity=="wake";
}

Text CompareFields(const Row& row)
{
    if (row.title.find("Modified")!=0) return {};
    auto labels=DetailValue(row.detail,"Changed fields");
    auto divider=row.detail.find("\n\nCurrent\n");
    if (labels.empty() || divider==Text::npos)
        return "This record has no field-level comparison. The previous values cannot be established.";
    const Text before=row.detail.substr(0,divider),after=row.detail.substr(divider+1);
    auto read=[](const Text& text,Text field){
        if (field=="Executable")
        {
            const auto header=text.find("\nPrevious\n")!=Text::npos?text.find("\nPrevious\n"):text.find("\nCurrent\n");
            if (header==Text::npos) return Text{};
            const auto start=text.find('\n',text.find('\n',header+1)+1);
            if (start==Text::npos) return Text{};
            const auto path=text.substr(start+1,text.find('\n',start+1)-start-1);
            return path.find("   /   ")==Text::npos && path.find_first_of("\\/")!=Text::npos?path:Text{};
        }
        if (field=="Launch command" || field=="Legacy task definition") field="Configuration ID";
        return DetailValue(text,field);
    };
    Text result;
    while (!labels.empty())
    {
        auto comma=labels.find(", ");
        auto field=labels.substr(0,comma);
        auto old=read(before,field),current=read(after,field);
        result+=field;
        if (field=="Permissions" || field=="Actions" || field=="Triggers" || field=="Launch command" ||
            field=="Configuration ID" || field=="Legacy task definition") result+=" (fingerprint)";
        if (old.empty() && current.empty()) result+=" changed. Individual values unavailable.\n";
        else result+="\n    Previous    "+(old.empty()?"Unavailable":old)+"\n    Current     "+(current.empty()?"Unavailable":current)+"\n";
        if (comma==Text::npos) break;
        labels.erase(0,comma+2);
    }
    if (!DetailValue(before,"Account").empty() && DetailValue(before,"Account")==DetailValue(after,"Account"))
        result+="Service account unchanged\n";
    return result;
}

namespace
{
Text Category(Section section,const Row& r)
{
    if (r.activity=="failure") return "Failed sign-ins";
    if (r.activity=="remote") return "Remote sign-ins";
    if (r.activity=="lockout") return "Account lockouts";
    if (r.activity=="threat") return "Antivirus detections";
    if (r.activity=="gap") return "Monitoring interruptions";
    if (r.activity=="health" || HealthEvent(r)) return {};
    if (section==Devices) return "New devices";
    if (section==Startup) return r.level>=Review?"Startup changes":
        r.activity=="session-service"?"Routine service activity":"Maintenance and other startup activity";
    if (section==Tampering)
        return r.level==Urgent?"Critical security changes":"Security changes";
    return r.level>=Review?"Unexpected access":"";
}

Time StartOf(const Row& row)
{
    Time start=0;
    if (row.key.find("report/")!=0) return 0;
    const auto end=row.key.data()+row.key.size();
    auto parsed=std::from_chars(row.key.data()+7,end,start);
    return parsed.ec==std::errc{} && parsed.ptr==end && start>0 && start<=row.when?start:0;
}

void SummarizeAbsence(AwayReport& report,Row& row)
{
    std::set<Text> important,pending;
    std::map<Text,int> categories;
    Text only,intervals;
    Time suspended=0;
    Text reason;
    row.level=Info;
    for (const auto& [source,r] : report.timeline)
    {
        if (r.summary.find("Windows history")!=Text::npos) ++report.recovered;
        if (r.activity=="sleep" || r.activity=="hibernate" || r.activity=="shutdown")
        {
            report.limited=true;
            suspended=r.when;
            reason=r.activity=="shutdown"?"Possible shutdown":r.activity=="hibernate"?"Hibernation":"Sleep or hibernation";
        }
        if (suspended && (r.activity=="wake" || r.activity=="boot"))
        {
            intervals+="\n"+reason+" to "+(r.activity=="boot"?"possible startup":"resume")+"   "+
                Stamp(suspended)+" - "+Stamp(r.when)+"   ("+Duration(r.when-suspended)+")";
            suspended=0;
        }
        if (r.activity=="gap" || r.activity=="boot" || r.activity=="logoff") report.limited=true;
        auto category=Category(source,r);
        if (r.level>=Review)
        {
            const auto id=IncidentKey(source,r);
            if (!r.reviewed && !r.recognized && (id.empty() || pending.insert(id).second))
            {
                ++report.pending;
                row.level=std::max(row.level,r.level);
            }
            if (!id.empty() && !important.insert(id).second) continue;
            ++report.incidents;
            only=r.activity=="failure"?"Failed sign-in":r.title;
        }
        if (!category.empty()) ++categories[category];
    }
    report.duration=Duration(report.end-report.start);
    report.summary=report.incidents==1?only+(report.pending?" requires review":" reviewed"):
        report.incidents?std::to_string(report.incidents)+" noteworthy incidents, "+std::to_string(report.pending)+" unresolved":
        report.uncertain || report.limited?"Incomplete coverage. No alerts in retained activity.":"No noteworthy activity recorded.";
    report.coverage=report.limited?"Limited coverage":report.uncertain?"Coverage uncertain":"Monitoring observed";
    if (report.recovered) report.coverage+="   /   "+std::to_string(report.recovered)+" from Windows history";
    for (const auto& [category,count] : categories)
        report.breakdown+=category+"    "+std::to_string(count)+"\n";
    if (report.recovered) report.breakdown+=std::to_string(report.recovered)+
        (report.recovered==1?" record":" records")+" recovered from Windows history\n";
    report.breakdown+=intervals+
        "\nExact time monitored is unknown. Sleep, app exits and unavailable sources can leave gaps."
        "\nCounts reflect retained records. Snapshot changes are timed at discovery.";
    row.title=report.duration+" away";
    row.summary=report.summary;
    row.first=report.start;
}

Text Mechanism(const Text& name)
{
    if (name=="Services" || name=="Drivers" || name=="Scheduled tasks" || name=="WMI subscriptions") return name;
    if (name.find("startup folder")!=Text::npos) return "Folders";
    return "Registry";
}
}

void Model::BuildViews(Snapshot& out) const
{
    if (!inventory)
    {
        auto rows=std::make_shared<std::vector<Row>>();
        for (const auto& [mechanism,items] : baseline)
            for (const auto& [id,e] : items)
            {
                Row row;
                row.key=mechanism+"/"+id;
                row.activity=Mechanism(mechanism);
                row.title=e.name.empty()?id:e.name;
                row.summary=mechanism;
                for (auto field : {"Start mode","Enabled"})
                    if (e.fields.count(field)) row.summary+="   /   "+Text(field)+"   "+e.fields.at(field);
                if (!e.path.empty()) row.summary+="   /   "+e.path;
                row.detail=mechanism+"   /   "+id+"\n"+Describe(e);
                if (e.signature.empty()) row.detail+="\nSignature   Not checked";
                if (e.observed) row.detail+="\nFirst observed   "+Stamp(e.observed);
                if (e.modified) row.detail+="\nLast change detected   "+Stamp(e.modified);
                row.detail+=recognized.count(row.key)?"\nA specific startup transition is recognized.":"\nNo saved recognition rule.";
                row.detail+="\nCommand arguments are not stored.";
                rows->push_back(std::move(row));
            }
        std::stable_sort(rows->begin(),rows->end(),[](const Row& a,const Row& b){return a.title<b.title;});
        inventory=rows;
    }
    out.inventory=inventory;
    out.reports.clear();
    auto& rows=out.rows[Reports];
    std::stable_sort(rows.begin(),rows.end(),[](const Row& a,const Row& b){return a.when>b.when;});
    std::vector<const Event*> ordered;
    for (const auto& e : history) if (e.section!=Reports) ordered.push_back(&e);
    std::stable_sort(ordered.begin(),ordered.end(),[](auto a,auto b){return a->row.when<b->row.when;});
    Time next=0;
    for (auto& row : rows)
    {
        const auto start=StartOf(row);
        if (start && (!next || start<next))
        {
            auto& report=out.reports[row.key];
            report.start=start;
            report.end=next?std::min(row.when,next-1):row.when;
            report.uncertain=row.first!=start || row.when!=report.end || ordered.empty() || ordered.front()->row.when>start;
            report.limited=row.detail.find("Coverage gap")!=Text::npos;
            auto it=std::lower_bound(ordered.begin(),ordered.end(),start,[](auto e,Time value){return e->row.when<value;});
            for (;it!=ordered.end() && (*it)->row.when<=report.end;++it)
            {
                const Event& e=**it;
                Row r=e.row;
                r.activity=e.kind; r.reviewed=e.read; r.count=e.count; r.first=e.first;
                if (e.section==Startup) r.comparison=CompareFields(r);
                report.timeline.emplace_back(e.section,std::move(r));
            }
            SummarizeAbsence(report,row);
            next=start;
        }
        if (!row.reviewed && row.level>=Review) ++out.attention[Reports];
    }
}

void Model::TrackSources(const std::map<Text,Row>& coverage,Time now)
{
    for (const auto& [key,row] : coverage)
    {
        if (key=="neighbors" || key=="connections" || key=="helper") continue;
        const Text state=row.level==Normal?Text{}:row.summary;
        if (!state.empty() && away) blind=true;
        auto [it,first]=sourceState.try_emplace(key,state,now);
        auto& [previous,since]=it->second;
        if (first || previous==state) continue;
        const auto title=key+(state.empty()?" available again":" coverage limited");
        Text detail=state.empty()?"Previous limitation   "+previous+"\nObserved from "+Stamp(since)+" to "+Stamp(now)+
            " ("+Duration(now-since)+"). Full recovery of missed records is unconfirmed.":state+"\n"+row.detail;
        Record(Tampering,{"source/"+key+"/"+std::to_string(now),title,Stamp(now),detail,Info,now},state.empty()?"health":"gap");
        previous=state; since=now;
    }
}
}
