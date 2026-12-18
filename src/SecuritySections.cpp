#include "SecurityPage.h"
#include "SecurityPaint.h"
#include <algorithm>
#include <array>

namespace rex::security
{
namespace
{
const std::vector<Row>& RowsOf(const Snapshot& data,Section s)
{
    static const std::vector<Row> empty;
    auto it=data.rows.find(s);
    return it==data.rows.end()?empty:it->second;
}
bool Pending(const Row& row) { return !row.reviewed && !row.recognized && row.level>=Review; }
bool Same(const Row& a,const Row& b) { return a.key==b.key && a.when==b.when && a.detail==b.detail; }
Text Range(const AwayReport& report)
{
    const auto from=Stamp(report.start).substr(0,19),to=Stamp(report.end).substr(0,19);
    return from+"  -  "+(to.size()>14 && from.substr(0,12)==to.substr(0,12)?to.substr(14):to);
}
Text FirstLine(const Text& s) { return s.substr(0,s.find('\n')); }
const std::array<Text,8> mechanisms={"All","Apps","Registry","Folders","Services","Scheduled tasks","Drivers","WMI subscriptions"};
}

void PageView::CloseEntry()
{
    if (renaming_)
    {
        renaming_=false;
        if (input_) ShowWindow(input_,SW_HIDE);
    }
    if (selected_)
    {
        CloseActivity();
        offset_=entryOffset_;
        selected_.reset();
    }
    member_=0;
}

void PageView::ResetCollection()
{
    StopTimelineScroll();
    CloseEntry();
    listData_.reset();
    entries_.clear();
    offset_=0;
    confirmReview_.clear();
    reviewPrompt_=discoveryPrompt_=false;
    Redraw();
}

// Keep the immutable snapshot alive alongside the row references. Filtering,
// grouping and local date conversion run only on data or filter changes.
void PageView::BuildCollection()
{
    entries_.clear();
    listData_=data_;
    std::map<Text,size_t> groups;
    const bool inventory=section_==Startup && tab_;
    const bool report=!reportKey_.empty();
    auto add=[&](Section source,const Row& row){
        if (report)
        {
            if (!tab_ && row.level<Review && row.activity!="gap" && row.activity!="threat") return;
            if (facet_ && !Pending(row)) return;
        }
        else if (inventory)
        {
            if (facet_==1 && row.activity!="Registry" && row.activity!="Folders") return;
            if (facet_>1 && row.activity!=mechanisms.at(facet_)) return;
        }
        else if (section_==Startup)
        {
            if (facet_==6 ? row.level!=Normal : facet_==5 ? row.level!=Info : row.level<Review && !row.recognized) return;
            if (facet_==1 && !Pending(row)) return;
            if (facet_>=2 && facet_<=4 && row.title.find(facet_==2?"Added":facet_==3?"Modified":"Removed")!=0) return;
        }
        else if (section_==Tampering)
        {
            if (HealthEvent(row)!=(tab_!=0) || (facet_ && (tab_?row.activity!="gap":!Pending(row)))) return;
        }
        else if (section_==Connections)
        {
            if (facet_ && !(row.facets & (1u<<(facet_-1)))) return;
        }
        else if (section_==Devices)
        {
            if ((facet_==1 && !Pending(row)) || (facet_==2 && row.recognized) || (facet_==3 && !row.recognized)) return;
        }
        else if (section_==Reports && facet_ && row.level<Review) return;
        if (!search_.empty())
        {
            auto text=Wide(row.title+" "+row.summary+" "+row.detail+" "+row.key+" "+row.explanation);
            CharLowerBuffW(text.data(),static_cast<DWORD>(text.size()));
            if (text.find(search_)==std::wstring::npos) return;
        }
        if ((source==Startup || (report && source==Access)) && !inventory && !(report && tab_))
        {
            auto key=IncidentKey(source,row);
            if (!key.empty())
            {
                auto [it,first]=groups.try_emplace(key,entries_.size());
                if (!first) { entries_[it->second].records.push_back(&row); return; }
            }
        }
        ListEntry item{source,{&row}};
        if (!inventory && (report || section_==Startup || section_==Tampering))
        {
            auto stamp=Stamp(row.when);
            if (stamp.size()>14) { item.day=stamp.substr(0,12); item.clock=stamp.substr(14,5); }
        }
        entries_.push_back(std::move(item));
    };
    if (report)
    {
        auto found=data_->reports.find(reportKey_);
        if (found!=data_->reports.end())
            for (const auto& [source,row] : found->second.timeline) add(source,row);
    }
    else if (inventory)
    {
        if (data_->inventory) for (const auto& row : *data_->inventory) add(Startup,row);
    }
    else
    {
        for (const auto& row : RowsOf(*data_,section_)) add(section_,row);
        if (section_==Tampering && tab_)
        {
            for (const auto& row : RowsOf(*data_,Access)) if (HealthEvent(row)) add(Access,row);
            std::stable_sort(entries_.begin(),entries_.end(),[](const auto& a,const auto& b){
                return a.records.front()->when>b.records.front()->when;
            });
        }
    }
    if (selected_)
    {
        for (const auto& entry : entries_)
            if (Same(*selected_,*entry.records.front()))
            {
                selected_=*entry.records.front();
                member_=std::min(member_,entry.records.size()-1);
                return;
            }
        CloseEntry();
    }
}

void PageView::PaintCollection(HDC dc,RECT area,UINT dpi,const ui::Palette& p,HFONT body)
{
    using namespace paint;
    if (data_!=listData_) BuildCollection();
    auto dp=[dpi](int v){return MulDiv(v,dpi,96);};
    const int left=area.left,right=area.right,bottom=area.bottom,width=right-left;
    int y=area.top;
    Font label(dp(16),FW_SEMIBOLD),large(dp(21),FW_SEMIBOLD),caption(dp(14)),glyph(dp(19),FW_NORMAL,L"Segoe MDL2 Assets");
    int saved=SaveDC(dc);
    const auto panel=ui::BlendColor(p.inputBackground,p.pageBackground,35);
    const auto border=ui::BlendColor(panel,p.border,67);
    const auto amber=p.light?RGB(151,84,6):RGB(239,184,112);
    const auto red=p.light?RGB(165,24,42):RGB(245,139,141);
    const auto muted=p.textSecondary;
    auto text=[&](RECT rect,const std::wstring& value,HFONT font,COLORREF color,UINT flags=DT_LEFT){
        if (rect.right<=rect.left) return;
        SetTextColor(dc,color); SelectObject(dc,font);
        DrawTextW(dc,value.c_str(),-1,&rect,flags|DT_NOPREFIX|DT_SINGLELINE|DT_END_ELLIPSIS|DT_VCENTER);
    };
    auto button=[&](RECT r,const std::wstring& name,std::function<void()> fn){
        ui::PaintButton(dc,r,name.c_str(),body,dpi,p,{PtInRect(&r,hover_)!=FALSE},{});
        hits_.push_back({r,std::move(fn)});
    };
    auto segment=[&](int x,int w,const std::wstring& name,bool active,std::function<void()> fn){
        RECT r{x,y,x+w,y+dp(33)};
        if (active || PtInRect(&r,hover_)) Fill(dc,r,active?p.border:p.buttonHover,dp(13));
        text(r,name,active?label.value:body,active?p.textPrimary:muted,DT_CENTER);
        hits_.push_back({r,std::move(fn)});
    };
    const bool reports=section_==Reports,network=section_==Devices || section_==Connections;
    const bool inventory=section_==Startup && tab_,health=section_==Tampering && tab_;
    auto reportIt=data_->reports.find(reportKey_);
    const auto* report=reportIt!=data_->reports.end()?&reportIt->second:nullptr;
    const auto& rows=RowsOf(*data_,section_);
    const int pending=data_->attention.count(section_)?data_->attention.at(section_):0;
    const auto total=std::to_wstring(rows.size());
    const auto number=std::to_wstring(pending);
    std::wstring summary,note;
    bool limited=data_->limited;
    if (reports)
    {
        if (report)
        {
            summary=Wide(report->duration+" away    /    "+Range(*report));
            note=Wide(report->summary);
            limited=report->limited || report->uncertain;
        }
        else
        {
            summary=total+(rows.size()==1?L" saved absence":L" saved absences");
            note=L"Reports share review status with the original incidents. Times are local.";
        }
    }
    else if (section_==Startup)
    {
        const auto count=data_->inventory?data_->inventory->size():0;
        summary=number+L" to review    /    "+std::to_wstring(count)+(count==1?L" inventory entry":L" inventory entries");
        note=inventory?L"Last successful checks by source. Entries may be disabled or out of date.":
            L"Changes since the first successful check. Routine records are available separately.";
    }
    else if (section_==Tampering)
    {
        summary=health?L"Monitoring health":pending?number+(pending==1?L" security alert to review":L" security alerts to review"):L"No pending security alerts";
        note=health?L"App sessions, power events and source interruptions. Recovery may be incomplete.":
            L"Account, audit, antivirus and firewall changes. Select a change to inspect its source.";
        if (health)
            for (const auto& source : RowsOf(*data_,Coverage))
                if (source.level!=Normal && (source.key=="Security audit" || source.key=="Defender events" ||
                        source.key=="System and power" || source.key=="Firewall events"))
                {
                    note=Wide(source.title+"   /   "+source.summary)+L". View coverage for all sources.";
                    break;
                }
    }
    else if (section_==Devices)
    {
        summary=total+(rows.size()==1?L" device seen    /    ":L" devices seen    /    ")+number+L" new to review";
        note=L"Saved neighbors across networks. Neither discovery method finds every device.";
        if (!data_->discoveryResult.empty()) note=Wide(data_->discoveryResult);
        if (data_->discovering) note=L"Listening for local replies\u2026";
    }
    else
    {
        int tcp=0,udp=0,listeners=0;
        for (const auto& r : rows) { tcp+=r.active; udp+=r.udp; listeners+=r.listeners; }
        summary=total+(rows.size()==1?L" app    /    ":L" apps    /    ")+std::to_wstring(tcp)+L" TCP    /    "+std::to_wstring(listeners)+(listeners==1?L" listener    /    ":L" listeners    /    ")+std::to_wstring(udp)+L" UDP";
        note=L"Local includes private and loopback IPs. Direction and UDP peers are unknown.";
        if (!data_->connectionsChecked) summary=L"Reading connection tables\u2026";
        for (const auto& r : RowsOf(*data_,Coverage))
            if (r.key=="connections" && r.level!=Normal)
            {
                summary=L"Connection tables incomplete";
                note=L"Some or all tables were unavailable. Check snapshot times before using these results.";
            }
    }
    if (data_->busy && !data_->checked && rows.empty()) summary=L"Loading local history\u2026";
    Fill(dc,{left,y,right,y+dp(72)},border,dp(11));
    Fill(dc,{left+1,y+1,right-1,y+dp(72)-1},panel,dp(11));
    text({left+dp(16),y+dp(5),right-dp(175),y+dp(39)},summary,large.value,p.textPrimary);
    text({left+dp(16),y+dp(36),right-dp(12),y+dp(67)},note,caption.value,muted);
    if (limited) text({right-dp(180),y+dp(6),right-dp(16),y+dp(38)},L"Limited coverage",body,amber,DT_RIGHT);
    else if (data_->busy) text({right-dp(180),y+dp(6),right-dp(16),y+dp(38)},L"Refreshing\u2026",body,muted,DT_RIGHT);
    y+=dp(83);
    int x=left;
    if (!reports || report)
    {
        const wchar_t* a=network?L"Network devices":reports?L"Highlights":section_==Startup?L"Recent changes":L"Security activity";
        const wchar_t* b=network?L"PC connections":reports?L"Full timeline":section_==Startup?L"Current inventory":L"Monitoring health";
        for (int i=0;i<2;++i)
        {
            int w=std::min(dp(165),width/4);
            segment(x,w,i?b:a,(network?section_==Connections:tab_)==i,[this,network,i]{
                if (network) { Open(i?Connections:Devices); return; }
                tab_=i; facet_=0; ResetCollection();
            });
            x+=w+dp(4);
        }
    }
    else text({left,y,left+dp(158),y+dp(34)},L"Away history",label.value,p.textPrimary);
    int edge=right;
    auto action=[&](int w,const std::wstring& title,std::function<void()> fn){
        button({edge-dp(w),y,edge,y+dp(34)},title,std::move(fn)); edge-=dp(w+8);
    };
    if (section_==Devices)
        action(156,data_->discovering?L"Cancel discovery":L"Discover devices",[this]{
            if (data_->discovering) monitor.Send({Action::CancelDiscovery});
            else { CloseEntry(); discoveryPrompt_=true; Redraw(); }
        });
    else if (report)
    {
        const auto found=std::find_if(rows.begin(),rows.end(),[&](const Row& r){return r.key==reportKey_;});
        if (found!=rows.end() && !found->reviewed)
            action(144,L"Mark report read",[this,r=*found]{monitor.Send({Action::ReviewOne,r.key,r.detail,r.when});});
    }
    else if (pending && !inventory && !health && !reports && std::any_of(entries_.begin(),entries_.end(),[](const auto& item){
        return std::any_of(item.records.begin(),item.records.end(),[](auto r){return r->level==Review && Pending(*r);});
    }))
        action(155,L"Review filtered\u2026",[this]{
            CloseEntry();
            // Keep the exact selection through asynchronous monitor publishes.
            confirmReview_.clear();
            for (const auto& item : entries_) for (auto r : item.records)
                if (Pending(*r) && r->level==Review) confirmReview_.push_back(*r);
            reviewPrompt_=!confirmReview_.empty();
            Redraw();
        });
    action(94,searching_?L"Close":L"Search",[this]{
        CloseEntry();
        if (searching_) { HideInput(); ResetCollection(); }
        else Edit(false);
    });
    y+=dp(42);
    if (searching_)
    {
        PaintInput(dc,{left,y,right,y+dp(35)},body,dpi,p); y+=dp(43);
    }
    if (discoveryPrompt_ || reviewPrompt_)
    {
        const bool find=discoveryPrompt_;
        text({left,y,right,y+dp(26)},find?L"Only continue on a private network you have permission to discover.":
            L"Review "+std::to_wstring(confirmReview_.size())+L" matching records, including those off screen?",label.value,p.textPrimary);
        y+=dp(30); edge=right;
        action(105,L"Continue",[this,find]{
            if (find) monitor.Send({Action::FindDevices});
            else
            {
                Command c{Action::ReviewGroup};
                c.records=std::move(confirmReview_);
                monitor.Send(std::move(c));
            }
            discoveryPrompt_=reviewPrompt_=false; Redraw();
        });
        action(92,L"Cancel",[this]{Back();});
        text({left,y,edge,y+dp(34)},find?L"One multicast request per eligible LAN. Some devices may not reply.":
            L"Critical alerts stay open. This does not remove records.",caption.value,muted);
        RestoreDC(dc,saved);
        return;
    }
    std::vector<std::wstring> filters;
    if (inventory) filters={L"All",L"Apps",L"Registry",L"Folders",L"Services",L"Tasks",L"Drivers",L"WMI"};
    else if (section_==Startup) filters={L"Noteworthy",L"Needs review",L"Added",L"Modified",L"Removed",L"Information",L"Routine"};
    else if (section_==Devices) filters={L"All devices",L"New",L"Unrecognized",L"Recognized"};
    else if (section_==Connections) filters={L"All apps",L"Active TCP",L"Listening",L"Local",L"External"};
    else if (health) filters={L"All activity",L"Interruptions"};
    else if (reports && !report) filters={L"All reports",L"Unresolved"};
    else filters={L"All",L"Needs review"};
    x=left;
    for (int i=0;i<static_cast<int>(filters.size());++i)
    {
        const int w=dp(28+static_cast<int>(filters[i].size())*8);
        if (x+w>right) { x=left; y+=dp(36); }
        segment(x,w,filters[i],facet_==i,[this,i]{facet_=i; ResetCollection();});
        x+=w+dp(3);
    }
    y+=dp(42);
    if (bottom<=y+dp(48))
    {
        if (detail_) ShowWindow(detail_,SW_HIDE);
        RestoreDC(dc,saved); return;
    }
    const RECT viewport{left,y,right,bottom};
    timelineRepaint_={left,y,right+dp(24),bottom};
    step_=dp(68);
    settingsPage_=std::max(step_,bottom-y-step_);
    const int expansion=std::clamp(bottom-y-step_,dp(144),dp(290));
    const bool hero=reports && !report && !entries_.empty() && search_.empty() && !facet_;
    std::vector<Text> lines;
    if (report && !tab_ && !facet_ && search_.empty())
    {
        Text remaining=report->breakdown;
        for (size_t at=0;at<remaining.size();)
        {
            auto end=remaining.find('\n',at);
            if (at!=end) lines.push_back(remaining.substr(at,end-at));
            if (end==Text::npos) break;
            at=end+1;
        }
    }
    const auto paired=width>=dp(710)?std::find_if(lines.begin(),lines.end(),[](const Text& s){
        return s.size()>46 || s.find("    ")==Text::npos;
    })-lines.begin():0;
    const int intro=lines.empty()?0:dp(54)+dp(24)*static_cast<int>(lines.size()-paired/2);
    int height=intro;
    Text last;
    for (const auto& entry : entries_)
    {
        if (entry.day!=last) { height+=dp(31); last=entry.day; }
        height+=step_;
        if (selected_ && Same(*selected_,*entry.records.front())) height+=expansion;
    }
    if (hero) height+=dp(64);
    if (entries_.empty()) height+=dp(65);
    maximum_=std::max(0,height-(bottom-y));
    offset_=std::clamp(offset_,0,maximum_);
    const int clip=SaveDC(dc);
    IntersectClipRect(dc,left,y,right,bottom);
    y-=offset_;
    if (intro)
    {
        Fill(dc,{left,y,right,y+intro-dp(7)},panel,dp(10));
        text({left+dp(16),y+dp(5),right-dp(12),y+dp(37)},L"Recorded activity and coverage",label.value,p.textPrimary);
        int top=y+dp(37);
        for (size_t n=0;n<lines.size();++n)
        {
            const bool pair=n<static_cast<size_t>(paired);
            const int col=pair && n%2?width/2:0;
            text({left+col+dp(16),top,pair && !col?left+width/2:right-dp(12),top+dp(24)},Wide(lines[n]),caption.value,muted);
            if (pair && !col && n+1<static_cast<size_t>(paired)) continue;
            top+=dp(24);
        }
        y+=intro;
    }
    if (entries_.empty())
    {
        auto message=!search_.empty() || facet_?L"No matching items.":data_->busy?L"Loading available records\u2026":
            report?L"No matching activity in retained records.":reports?L"Reports appear after you return.":
            inventory?L"No inventory available. Check monitoring coverage.":section_==Devices?L"No saved devices. Refresh reads the Windows cache.":
            section_==Connections?L"No endpoints available. Check connection table coverage.":
            health?L"No monitoring history available.":limited?L"No matching records. Coverage is incomplete.":
            section_==Startup?L"No noteworthy changes recorded.":L"No security changes recorded.";
        text({left,y,right,y+dp(60)},message,body,muted,DT_CENTER);
    }
    bool showDetails=false;
    last.clear();
    for (size_t i=0;i<entries_.size() && y<bottom;++i)
    {
        const auto& entry=entries_[i];
        const auto& row=*entry.records.front();
        if (entry.day!=last)
        {
            text({left,y,right,y+dp(31)},Wide(entry.day),caption.value,muted);
            y+=dp(31); last=entry.day;
        }
        const bool open=selected_ && Same(*selected_,row);
        const bool latest=hero && i==0;
        const int stride=step_+(latest?dp(64):0);
        if (y+stride+(open?expansion:0)<viewport.top) { y+=stride+(open?expansion:0); continue; }
        RECT r{left,y,right,y+stride-dp(6)};
        const bool todo=std::any_of(entry.records.begin(),entry.records.end(),[](auto v){return Pending(*v);});
        const auto accent=todo?(row.level==Urgent?red:amber):muted;
        Fill(dc,r,PtInRect(&r,hover_)?p.buttonHover:panel,dp(10));
        int start=left+dp(15);
        if (!entry.clock.empty())
        {
            text({start,y,start+dp(58),r.bottom},Wide(entry.clock),caption.value,muted);
            start+=dp(62);
        }
        const auto icon=reports && !report?L"\uE823":entry.source==Devices?(row.activity=="gateway"?L"\uE968":L"\uE839"):
            entry.source==Connections?L"\uE774":HealthEvent(row)?L"\uE7E8":row.activity=="failure" || row.level==Urgent?L"\uE7BA":
            entry.source==Startup?(row.key.find("Scheduled tasks/")==0?L"\uE823":L"\uE713"):entry.source==Access?L"\uE77B":L"\uEA18";
        auto foundIcon=data_->applicationIcons.find(row.key);
        if (section_==Connections && foundIcon!=data_->applicationIcons.end())
            DrawIconEx(dc,start+dp(4),(y+r.bottom-dp(22))/2,foundIcon->second.get(),dp(22),dp(22),0,nullptr,DI_NORMAL);
        else text({start,y,start+dp(30),r.bottom},icon,glyph.value,accent,DT_CENTER);
        start+=dp(42);
        auto title=Wide(row.title);
        auto subtitle=Wide(row.summary);
        std::wstring status;
        if (section_==Devices)
        {
            status=Wide(Stamp(row.when));
            if (width>=dp(1020)) subtitle+=L"    /    "+Wide(row.explanation);
        }
        else if (section_==Connections) status=Wide(Stamp(row.when));
        else if (reports && !report)
        {
            const auto it=data_->reports.find(row.key);
            if (it!=data_->reports.end())
            {
                const auto& value=it->second;
                title=Wide(Range(value)+"    /    "+value.duration+" away");
                status=row.reviewed?L"Read":L"";
                if (latest)
                {
                    status.clear();
                    title=Wide(value.duration+" away    /    "+Range(value));
                    if (value.incidents>1)
                    {
                        Text examples;
                        for (const auto& event : value.timeline)
                        {
                            if (!Pending(event.second)) continue;
                            if (!examples.empty()) { examples+=" and other activity"; break; }
                            examples=event.second.title;
                        }
                        subtitle=Wide(examples);
                    }
                    if (!value.pending && value.incidents>1) subtitle=L"All recorded incidents have been reviewed.";
                    text({start,y+dp(5),right-dp(42),y+dp(32)},L"LATEST ABSENCE",caption.value,muted);
                    text({start,y+dp(88),right-dp(28),y+dp(118)},std::to_wstring(value.incidents)+L" noteworthy    /    "+
                        std::to_wstring(value.pending)+L" unresolved    /    "+Wide(value.coverage),caption.value,muted);
                }
            }
        }
        else if (!inventory)
        {
            if (entry.records.size()>1 && row.activity=="session-service")
                title=std::to_wstring(entry.records.size())+L" routine service instances "+(row.title.find("Added")==0?L"added":L"removed");
            else if (entry.records.size()>1) title+=L"    /    "+std::to_wstring(entry.records.size())+L" records";
            subtitle=Wide(row.activity=="health" || row.activity=="gap"?FirstLine(row.detail):ReviewReason(entry.source,row));
            if (row.activity=="boot") { title=L"Possible system startup"; subtitle=L"Windows Event Log started"; }
            if (row.activity=="shutdown") { title=L"Possible system shutdown"; subtitle=L"Windows Event Log stopped"; }
            status=todo?(row.level==Urgent?L"Critical":L"Needs review"):row.recognized?L"Recognized":
                row.reviewed?L"Reviewed":row.activity=="gap"?L"Interruption":row.level==Normal?L"Routine":L"";
        }
        const int end=right-dp(status.empty()?45:network?207:164);
        const int mid=(r.top+r.bottom)/2;
        text({start,mid-dp(28),end,mid},title,latest?large.value:label.value,p.textPrimary);
        text({start,mid,end,mid+dp(26)},subtitle,caption.value,muted);
        text({end,mid-dp(24),right-dp(37),mid+dp(24)},status,caption.value,accent,DT_RIGHT);
        text({right-dp(34),y,right-dp(6),r.bottom},open?L"\uE70E":L"\uE76C",glyph.value,muted,DT_CENTER);
        r.top=std::max(viewport.top,r.top);
        r.bottom=std::min(viewport.bottom,r.bottom);
        if (r.top<r.bottom) hits_.push_back({r,[this,view=data_,ptr=&row,open,top=y+offset_-viewport.top]{
            CloseEntry();
            if (open) { Redraw(); return; }
            if (section_==Reports && reportKey_.empty() && view->reports.count(ptr->key))
            {
                returnOffset_=offset_; returnQuery_=search_; returnFacet_=facet_;
                reportKey_=ptr->key; facet_=tab_=0;
                HideInput(); ResetCollection(); return;
            }
            selected_=*ptr;
            entryOffset_=offset_;
            offset_=top;
            Redraw();
        }});
        y+=stride;
        if (!open) continue;
        const auto& active=*entry.records[member_];
        Fill(dc,{left,y,right,y+expansion-dp(7)},panel,dp(9));
        edge=right-dp(12);
        y+=dp(8);
        auto detailButton=[&](int w,const std::wstring& name,std::function<void()> fn){
            if (y>=viewport.top && y+dp(34)<=bottom) action(w,name,std::move(fn));
        };
        detailButton(84,L"Close",[this]{CloseEntry(); Redraw();});
        if (renaming_)
        {
            detailButton(83,L"Save",[this]{CommitName();});
            if (y>=viewport.top && y+dp(34)<=bottom) PaintInput(dc,{left+dp(12),y,edge,y+dp(34)},body,dpi,p);
            else ShowWindow(input_,SW_HIDE);
        }
        else
        {
            if (section_==Devices) detailButton(95,L"Rename",[this]{Edit(true);});
            if (section_==Devices || (entry.source==Startup && !inventory && (active.recognized || active.level==Review)))
                detailButton(150,active.recognized?L"Undo recognition":L"Recognize",[this,r=active]{
                    monitor.Send({Action::Recognize,r.key,r.detail,r.when}); CloseEntry(); Redraw();
                });
            if (todo && section_!=Connections && !inventory)
                detailButton(145,entry.records.size()>1?L"Review group":L"Mark reviewed",[this,view=data_,records=entry.records]{
                    Command c{Action::ReviewGroup};
                    for (auto r : records)
                    {
                        if (section_!=Devices) c.records.push_back(*r);
                        else for (const auto& incident : view->reviewEntries)
                            if (incident.source==Devices && incident.row.key==r->key) c.records.push_back(incident.row);
                    }
                    monitor.Send(std::move(c)); CloseEntry(); Redraw();
                });
            if (entry.records.size()>1)
            {
                const auto totalRecords=entry.records.size();
                detailButton(72,L"Next",[this,totalRecords]{member_=(member_+1)%totalRecords; Redraw();});
                detailButton(72,L"Prev",[this,totalRecords]{member_=(member_+totalRecords-1)%totalRecords; Redraw();});
                text({left+dp(15),y,edge,y+dp(34)},std::to_wstring(member_+1)+L" of "+std::to_wstring(totalRecords),body,muted);
            }
            else text({left+dp(15),y,edge,y+dp(34)},L"Details",label.value,p.textPrimary);
        }
        RECT inner{left+dp(14),std::max<LONG>(viewport.top,y+dp(43)),right-dp(14),std::min<LONG>(bottom,y+expansion-dp(28))};
        if (inner.bottom-inner.top>=dp(30))
        {
            Text contents=section_==Devices?Text{}:active.title+"\n"+active.summary+"\n\n";
            if (!inventory && !network && !HealthEvent(active)) contents+=ReviewReason(entry.source,active)+"\n\n";
            if (!active.comparison.empty()) contents+=active.comparison+"\nSource record\n";
            contents+=active.detail;
            if (active.activity=="startup" && data_->taskDetails.count(active.key))
                contents+="\n\nLast successful inventory (may differ)\n"+data_->taskDetails.at(active.key);
            PaintDetailText(dc,inner,body,p,contents);
            showDetails=true;
        }
        y+=expansion-dp(8);
    }
    if (!showDetails && detail_ && (GetWindowLongW(detail_,GWL_STYLE)&WS_VISIBLE)) ShowWindow(detail_,SW_HIDE);
    RestoreDC(dc,clip);
    PaintScrollBar(dc,viewport,dpi,muted);
    RestoreDC(dc,saved);
}
}
