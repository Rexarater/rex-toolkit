#include "SecurityPage.h"
#include "SecurityPaint.h"
#include <gdiplus.h>
#include <algorithm>
#include <cmath>
#include <ctime>

namespace rex::security
{
namespace
{
void DrawIconCircle(HDC dc,int x,int y,int radius,COLORREF color)
{
    Gdiplus::Graphics graphics(dc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    Gdiplus::SolidBrush brush(Gdiplus::Color(255,GetRValue(color),GetGValue(color),GetBValue(color)));
    graphics.FillEllipse(&brush,x-radius,y-radius,2*radius,2*radius);
}

std::tm Local(Time when)
{
    std::tm result{};
    localtime_s(&result,&when);
    return result;
}

Time StartOfDay(Time now,int daysFromToday)
{
    auto date=Local(now);
    date.tm_hour=date.tm_min=date.tm_sec=0;
    date.tm_mday+=daysFromToday;
    date.tm_isdst=-1;
    return std::mktime(&date);
}

std::wstring Clock(Time when)
{
    if (when<=0) return L"\u2014";
    auto date=Local(when);
    wchar_t result[24]{};
    swprintf_s(result,L"%d:%02d %s",date.tm_hour%12?date.tm_hour%12:12,
        date.tm_min,date.tm_hour<12?L"AM":L"PM");
    return result;
}

std::wstring DayLabel(Time when,Time today,Time yesterday)
{
    if (when<=0) return L"Unknown date";
    const auto date=Local(when);
    wchar_t month[24]{};
    std::wcsftime(month,std::size(month),L"%B",&date);
    std::wstring label;
    if (when>=today && when<StartOfDay(today,1)) label=L"Today \u00B7 ";
    else if (when>=yesterday && when<today) label=L"Yesterday \u00B7 ";
    label+=month;
    label+=L" "+std::to_wstring(date.tm_mday);
    if (date.tm_year!=Local(today).tm_year) label+=L", "+std::to_wstring(date.tm_year+1900);
    return label;
}

Text Field(const Row& row,const Text& name)
{
    const Text prefix="\n"+name+"   ";
    const auto pos=row.detail.find(prefix);
    if (pos==Text::npos) return {};
    const auto start=pos+prefix.size();
    return row.detail.substr(start,row.detail.find('\n',start)-start);
}

bool Pending(const Row& row)
{
    return row.level>=Review && !row.reviewed && !row.recognized;
}

bool VerifiedSignIn(const Row& row)
{
    return (row.activity=="login" || row.activity=="remote") &&
        ((row.key.rfind("Security/",0)==0 && row.detail.find(" /   Event 4624")!=Text::npos) ||
         row.key.rfind("session/login",0)==0);
}

bool Matches(const Row& row,ActivityFilter filter)
{
    const auto& kind=row.activity;
    switch (filter)
    {
    case ActivityFilter::Failures: return kind=="failure";
    case ActivityFilter::Sessions:
        return kind=="login" || kind=="remote" || kind=="unlock" || kind=="lock" || kind=="logoff";
    case ActivityFilter::Remote:
        return kind=="remote" || (kind=="failure" && (Field(row,"Origin")=="Remote desktop" ||
            row.title.find("Failed remote")==0));
    case ActivityFilter::System: return kind=="boot" || kind=="shutdown" || kind=="sleep" || kind=="hibernate" || kind=="wake" || kind=="system-login";
    default: return true;
    }
}

ActivityGroup Describe(const Row& row)
{
    ActivityGroup group;
    const auto& kind=row.activity;
    group.title=Wide(row.title);
    group.pending=Pending(row);
    group.icon=L"\uE823";
    const auto account=Wide(Field(row,"Account"));
    if (kind=="failure")
    {
        group.title=row.count>1 ? std::to_wstring(row.count)+L" failed sign-in attempts" : L"Failed sign-in attempt";
        group.description=Wide(Field(row,"Origin"));
        if (group.description==L"Interactive") group.description=L"Interactive authentication";
        if (group.description.empty()) group.description=Wide(row.title.substr(0,row.title.find(" (")));
        group.icon=L"\uE7BA";
        group.tone=Review;
    }
    else if (kind=="lockout")
    {
        group.title=L"Account locked out";
        group.description=L"Windows account lockout";
        group.icon=L"\uE72E";
        group.tone=Urgent;
    }
    else if (kind=="login" || kind=="remote")
    {
        const bool remote=kind=="remote";
        const bool verified=VerifiedSignIn(row);
        group.title=remote?L"Remote sign-in":verified?L"Successful sign-in":L"Sign-in record";
        group.description=!verified?L"Outcome unknown":remote?L"Remote Desktop":L"Interactive authentication";
        group.icon=remote?L"\uE8AF":L"\uE748";
        group.tone=remote?Review:verified?Normal:Info;
    }
    else if (kind=="boot" || kind=="shutdown")
    {
        group.title=kind=="boot"?L"Possible system startup":L"Possible system shutdown";
        group.description=kind=="boot"?L"Windows Event Log started":L"Windows Event Log stopped";
        group.icon=L"\uE7E8";
    }
    else if (kind=="unlock" || kind=="lock")
    {
        group.icon=kind=="unlock"?L"\uE785":L"\uE72E";
        group.tone=kind=="unlock"?Normal:Info;
        group.description=kind=="unlock"?L"Session resumed":L"Session secured";
    }
    else if (kind=="logoff")
    {
        if (row.key.rfind("session/",0)==0) group.title=L"Session ended";
        group.description=L"Windows session ended";
        group.icon=L"\uE8AC";
    }
    else group.description=kind=="sleep" || kind=="wake"?L"Power activity":L"Windows activity";
    if (!account.empty()) group.description+=L"  \u00B7  "+account;
    return group;
}

// Each attempt begins with its own timestamp. A paired Hello record belongs
// to the preceding attempt and must not increment today's count a second time.
int TodaysFailures(const Row& row,Time midnight)
{
    if (row.when<midnight) return 0;
    if (!row.first || row.first>=midnight || row.count<=1) return row.count;
    const auto day=Stamp(midnight);
    const auto prefix="\n\n"+day.substr(0,day.find("  "))+"  ";
    int count=0;
    for (auto pos=row.detail.find(prefix);pos!=Text::npos;pos=row.detail.find(prefix,pos+prefix.size()))
        ++count;
    return std::clamp(count,1,row.count-1);
}
}

AccessTimeline BuildAccessTimeline(const std::vector<Row>& rows,Time now,int days,
    ActivityFilter filter,bool pendingOnly,const std::wstring& search)
{
    AccessTimeline result;
    result.midnight=StartOfDay(now,0);
    result.tomorrow=StartOfDay(now,1);
    const auto yesterday=StartOfDay(now,-1);
    const auto cutoff=days?StartOfDay(now,1-days):0;
    std::map<Text,size_t> related;
    Time current=0;
    for (size_t i=0;i<rows.size();++i)
    {
        const auto& row=rows[i];
        const bool verified=VerifiedSignIn(row);
        if (verified && row.when<=now)
        {
            if (row.when>=result.midnight) ++result.signIns;
            result.lastSignIn=std::max(result.lastSignIn,row.when);
        }
        if (row.activity=="failure" && row.when<=now) result.failures+=TodaysFailures(row,result.midnight);
        if (days && (row.when<cutoff || row.when>=result.tomorrow)) continue;
        if (!Matches(row,filter) || (pendingOnly && !Pending(row))) continue;
        auto group=Describe(row);
        if (!search.empty())
        {
            auto terms=group.title+L" "+group.description+L" "+Wide(row.title+" "+row.summary+" "+row.detail+" "+row.key);
            CharLowerBuffW(terms.data(),static_cast<DWORD>(terms.size()));
            if (terms.find(search)==std::wstring::npos) continue;
        }
        // Only combine equivalent local audit records for an identified account
        // in the same second. The original event IDs stay available in details.
        if (current!=row.when) { current=row.when; related.clear(); }
        if (verified && row.activity=="login" && !Field(row,"Account").empty())
        {
            auto key=IncidentKey(Access,row);
            if (key.empty()) key=row.detail;
            auto [it,inserted]=related.emplace(key,result.groups.size());
            if (!inserted)
            {
                auto& prior=result.groups[it->second];
                prior.records.push_back(i);
                prior.pending|=group.pending;
                continue;
            }
        }
        group.clock=Clock(row.when);
        group.date=DayLabel(row.when,result.midnight,yesterday);
        group.records.push_back(i);
        result.groups.push_back(std::move(group));
    }
    for (auto& group : result.groups)
        if (group.records.size()>1)
            group.description=std::to_wstring(group.records.size())+L" related records  \u00B7  "+
                Wide(Field(rows[group.records.front()],"Account"));
    return result;
}

void PageView::CloseActivity()
{
    activityKey_.clear();
    detailText_.clear();
    if (detail_)
    {
        if (GetFocus()==detail_) SetFocus(window_);
        ShowWindow(detail_,SW_HIDE);
        SetWindowTextW(detail_,L"");
    }
}

void PageView::ResetActivityList()
{
    StopTimelineScroll();
    CloseActivity();
    offset_=0;
    timeline_.reset();
    Redraw();
}

void PageView::StopTimelineScroll()
{
    if (timelineTick_ && window_) KillTimer(window_,TimelineScrollTimer);
    timelineTick_=0;
    wheelRemainder_=0;
}

void PageView::ScrollTimelineBy(int pixels,bool smooth)
{
    if (!pixels) return;
    // Reversing direction should respond at the visible row, even during a long flick.
    const bool continuing=timelineTick_ && ((timelineTarget_>offset_)==(pixels>0));
    const int base=continuing?timelineTarget_:offset_;
    timelineTarget_=std::clamp(base+pixels,0,maximum_);
    if (timelineTarget_==offset_) { StopTimelineScroll(); return; }
    if (smooth && window_)
    {
        if (timelineTick_) return;
        if (SetTimer(window_,TimelineScrollTimer,16,nullptr))
        {
            timelineTick_=GetTickCount64();
            return;
        }
    }
    StopTimelineScroll();
    offset_=timelineTarget_;
    Redraw();
}

void PageView::AnimateTimelineScroll(ULONGLONG now)
{
    if (!timelineTick_ || now<=timelineTick_) return;
    const auto elapsed=now-timelineTick_;
    timelineTick_=now;
    timelineTarget_=std::clamp(timelineTarget_,0,maximum_);
    const int remaining=timelineTarget_-offset_;
    // Use elapsed time so a delayed frame does not prolong the scroll.
    const double fraction=1.0-std::exp(-static_cast<double>(elapsed)/44.0);
    const int amount=std::max(1,static_cast<int>(std::lround(std::abs(remaining)*fraction)));
    if (amount>=std::abs(remaining))
    {
        offset_=timelineTarget_;
        KillTimer(window_,TimelineScrollTimer);
        timelineTick_=0;
    }
    else offset_+=remaining>0?amount:-amount;
    InvalidateRect(window_,&timelineRepaint_,FALSE);
}

void PageView::PaintTimeline(HDC dc,RECT area,UINT dpi,const ui::Palette& p,HFONT body)
{
    using paint::Font;
    using paint::Fill;
    const auto dp=[dpi](int n){return MulDiv(n,dpi,96);};
    const int left=area.left,right=area.right,width=right-left;
    const int height=area.bottom-area.top;
    const bool compact=height<dp(440);
    static const std::vector<Row> empty;
    const auto found=data_->rows.find(Access);
    const auto& rows=found==data_->rows.end()?empty:found->second;
    const auto now=Now();
    if (!timeline_ || now<timeline_->midnight || now>=timeline_->tomorrow)
        timeline_=BuildAccessTimeline(rows,now,activityDays_,activityFilter_,filter_,search_);
    const auto& list=*timeline_;
    const auto& groups=list.groups;
    const ActivityGroup* selected=nullptr;
    if (!activityKey_.empty())
    {
        for (const auto& group : groups)
        {
            if (std::any_of(group.records.begin(),group.records.end(),
                [&](auto index){return rows[index].key==activityKey_;}))
            {
                selected=&group;
                break;
            }
        }
        if (!selected) CloseActivity();
    }
    Font caption(dp(13)),captionBold(dp(13),FW_SEMIBOLD),label(dp(15),FW_SEMIBOLD);
    Font number(dp(compact?20:24),FW_SEMIBOLD),symbol(dp(16),FW_NORMAL,L"Segoe MDL2 Assets");
    const int saved=SaveDC(dc);
    const auto muted=p.light?RGB(83,88,95):RGB(182,185,192);
    const auto surface=p.light?RGB(250,250,252):RGB(15,16,19);
    const auto border=p.light?RGB(204,207,211):RGB(57,59,65);
    const auto amber=p.light?RGB(145,78,4):RGB(239,179,96);
    const auto red=p.light?RGB(174,36,46):RGB(247,137,143);
    const auto green=p.light?RGB(25,112,71):RGB(121,201,163);
    const auto hot=[&](RECT r){return PtInRect(&r,hover_)!=FALSE;};
    auto text=[&](RECT r,const std::wstring& value,const Font& font,COLORREF ink,UINT align=DT_LEFT){
        SelectObject(dc,font.value);
        SetTextColor(dc,ink);
        DrawTextW(dc,value.c_str(),-1,&r,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX|align);
    };
    auto panel=[&](RECT r){
        Fill(dc,r,border,dp(11));
        InflateRect(&r,-1,-1);
        Fill(dc,r,surface,dp(10));
    };
    auto control=[&](RECT r,const std::wstring& name,bool active,std::function<void()> action){
        if (active || hot(r))
            Fill(dc,r,ui::BlendColor(surface,p.textPrimary,active?14:8),dp(12));
        text(r,name,captionBold,active || hot(r)?p.textPrimary:muted,DT_CENTER);
        hits_.push_back({r,std::move(action)});
    };
    const bool limited=AccessCoverageLimited(*data_);
    int y=area.top;
    if (!compact)
    {
        text({left,y,right-dp(192),y+dp(24)},data_->helperNeedsUpdate?
            L"Update the helper to see more types of failed sign-ins.":L"Sign-ins and session activity recorded on this computer.",
            caption,data_->helperNeedsUpdate?amber:muted);
    }
    const auto coverage=!data_->checked?(data_->busy?L"Checking coverage":L"Monitoring unavailable"):
        limited?L"Limited coverage":L"View coverage";
    auto coverageLink=[&](int top){
        RECT link{right-dp(184),top,right,top+dp(26)};
        text(link,std::wstring(coverage)+L"   \u203A",captionBold,hot(link)?p.textPrimary:limited?amber:muted,DT_RIGHT);
        hits_.push_back({link,[this]{Open(Coverage);}});
    };
    if (!compact) { coverageLink(y); y+=dp(36); }
    const int gap=dp(12),cardWidth=(width-2*gap)/3,cardHeight=dp(compact?60:96);
    auto metric=[&](int column,const wchar_t* name,const std::wstring& value,const std::wstring& note,COLORREF ink){
        const int start=left+column*(cardWidth+gap),end=column==2?right:start+cardWidth;
        panel({start,y,end,y+cardHeight});
        const int x=start+dp(16),edge=end-dp(10);
        text({x,y+dp(compact?4:10),edge,y+dp(compact?26:32)},name,caption,muted);
        text({x,y+dp(compact?23:30),edge,y+dp(compact?56:64)},value,number,ink);
        if (!compact) text({x,y+dp(62),edge,y+dp(86)},note,caption,muted);
        else if (column==2 && list.lastSignIn)
            text({x+dp(96),y+dp(23),edge,y+dp(56)},note.substr(0,note.find(L" \u00B7")),caption,muted,DT_RIGHT);
    };
    const bool loading=!data_->checked && rows.empty();
    metric(0,L"Failed sign-ins \u00B7 Today",loading?L"\u2014":std::to_wstring(list.failures),
        list.failures==1?L"Recorded attempt":L"Recorded attempts",list.failures?amber:p.textPrimary);
    metric(1,L"Sign-in records \u00B7 Today",loading?L"\u2014":std::to_wstring(list.signIns),
        L"Successful authentication",p.textPrimary);
    metric(2,L"Last recorded sign-in",Clock(list.lastSignIn),list.lastSignIn?
        DayLabel(list.lastSignIn,list.midnight,StartOfDay(now,-1)):L"No sign-in recorded",p.textPrimary);
    y+=cardHeight+dp(compact?6:18);

    const bool pending=data_->attention.count(Access) && data_->attention.at(Access)>0;
    int edge=right;
    if (pending)
    {
        control({edge-dp(90),y,edge,y+dp(36)},L"Review all",false,[this]{prompt_=Prompt::ReviewAccess;Redraw();});
        edge-=dp(98);
    }
    const int rangeStart=edge-dp(316);
    Fill(dc,{rangeStart,y,edge,y+dp(36)},surface,dp(11));
    int start=rangeStart+dp(3);
    const auto range=[&](int days,int size,const wchar_t* name){
        control({start,y+dp(3),start+dp(size),y+dp(33)},name,activityDays_==days,[this,days]{
            activityDays_=days; ResetActivityList();
        });
        start+=dp(size);
    };
    range(1,64,L"Today");
    range(7,70,L"7 days");
    range(30,78,L"30 days");
    range(0,98,L"All history");
    text({left,y,left+dp(80),y+dp(36)},L"Activity",label,p.textPrimary);
    const int searchLeft=left+dp(90);
    if (searching_)
    {
        const int end=std::min(searchLeft+dp(360),rangeStart-dp(56));
        PaintInput(dc,{searchLeft,y,end,y+dp(36)},body,dpi,p);
        control({end+dp(4),y,end+dp(40),y+dp(36)},L"\u00D7",false,[this]{HideInput();offset_=0;Redraw();});
    }
    else
    {
        RECT search{searchLeft,y,std::min(searchLeft+dp(316),rangeStart-dp(16)),y+dp(36)};
        Fill(dc,search,hot(search)?muted:border,dp(9));
        InflateRect(&search,-1,-1);
        Fill(dc,search,p.inputBackground,dp(8));
        text({search.left,y,search.left+dp(38),search.bottom},L"\uE721",symbol,muted,DT_CENTER);
        text({search.left+dp(38),y,search.right-dp(6),search.bottom},L"Search accounts, events or IPs",caption,muted);
        hits_.push_back({search,[this]{Edit(false);}});
    }
    y+=dp(compact?39:45);
    int x=left;
    const auto tab=[&](ActivityFilter value,int size,const wchar_t* name){
        control({x,y,x+dp(size),y+dp(32)},name,activityFilter_==value,[this,value]{
            activityFilter_=value; ResetActivityList();
        });
        x+=dp(size+4);
    };
    tab(ActivityFilter::All,98,L"All activity");
    tab(ActivityFilter::Failures,120,L"Failed sign-ins");
    tab(ActivityFilter::Sessions,88,L"Sessions");
    tab(ActivityFilter::Remote,122,L"Remote access");
    tab(ActivityFilter::System,80,L"System");
    control({right-dp(138),y,right,y+dp(32)},filter_?L"\u2713  Unreviewed":L"Unreviewed",filter_,
        [this]{filter_=!filter_;ResetActivityList();});
    y+=dp(compact?34:40);
    const int bottom=area.bottom-dp(32);
    if (compact) coverageLink(bottom+dp(5));
    text({left,bottom+dp(4),right-dp(200),area.bottom},!exportResult_.empty()?exportResult_:
        data_->busy?L"Refreshing\u2026":data_->checked?L"Last refreshed  "+Clock(data_->checked):L"Waiting for Windows sources",
        caption,muted);
    if (!compact) text({right-dp(200),bottom+dp(4),right,area.bottom},L"Locally recorded history",caption,muted,DT_RIGHT);

    const int listRight=selected?left+width/2:right;
    const RECT viewport{left,y,listRight,bottom};
    timelineRepaint_={left,y,listRight+dp(23),bottom};
    const int rowHeight=dp(56),stride=rowHeight+dp(5),dayHeight=dp(32);
    int total=0;
    std::wstring previous;
    for (const auto& group : groups)
    {
        if (previous!=group.date) { total+=dayHeight; previous=group.date; }
        total+=stride;
    }
    step_=stride;
    settingsPage_=std::max(stride,bottom-y-rowHeight);
    maximum_=std::max(0,total-(bottom-y));
    offset_=std::clamp(offset_,0,maximum_);
    const int clip=SaveDC(dc);
    IntersectClipRect(dc,left,y,listRight,bottom);
    if (groups.empty())
        text(viewport,data_->busy?L"Checking Windows sources\u2026":
            (filter_ || activityFilter_!=ActivityFilter::All || !search_.empty())?
            L"No matching activity. Try a different filter or date range.":L"No activity recorded in this period.",
            caption,muted,DT_CENTER);
    previous.clear();
    int top=y-offset_;
    for (const auto& group : groups)
    {
        if (top>=bottom) break;
        if (group.date!=previous)
        {
            previous=group.date;
            if (top+dayHeight>y) text({left,top,listRight,top+dayHeight},group.date,captionBold,muted);
            top+=dayHeight;
        }
        RECT row{left,top,listRight,top+rowHeight},visible{};
        top+=stride;
        if (!IntersectRect(&visible,&row,&viewport)) continue;
        const auto tone=group.tone==Urgent?red:group.tone==Review?amber:group.tone==Normal?green:muted;
        const bool warning=group.tone>=Review;
        auto fill=warning?ui::BlendColor(surface,tone,9):surface;
        const bool active=selected==&group;
        if (hot(visible) || active) fill=ui::BlendColor(fill,p.textPrimary,active?13:7);
        Fill(dc,row,fill,dp(8));
        const int center=(row.top+row.bottom)/2;
        const int iconX=left+dp(104);
        text({left+dp(12),row.top,left+dp(86),row.bottom},group.clock,caption,muted);
        DrawIconCircle(dc,iconX,center,dp(16),ui::BlendColor(fill,tone,12));
        text({iconX-dp(16),row.top,iconX+dp(16),row.bottom},group.icon,symbol,tone,DT_CENTER);
        const int titleLeft=left+dp(132),end=listRight-dp(34);
        const bool showStatus=group.pending && !selected;
        text({titleLeft,row.top+dp(6),end-(showStatus?dp(104):0),center},group.title,label,warning?tone:p.textPrimary);
        text({titleLeft,center,end,row.bottom-dp(5)},group.description,caption,muted);
        if (showStatus) text({end-dp(104),row.top,end,row.bottom},L"Unreviewed",caption,muted,DT_RIGHT);
        text({end,row.top,listRight,row.bottom},active?L"\u2039":L"\u203A",label,muted,DT_CENTER);
        hits_.push_back({visible,[this,active,key=rows[group.records.front()].key]{
            if (active) CloseActivity();
            else activityKey_=key;
            Redraw();
        }});
    }
    RestoreDC(dc,clip);
    PaintScrollBar(dc,viewport,dpi,muted);

    if (selected)
    {
        const int pane=listRight+dp(28);
        panel({pane,y,right,bottom});
        int cursor=pane+dp(8);
        auto action=[&](const wchar_t* name,int size,std::function<void()> fn){
            control({cursor,y+dp(6),cursor+dp(size),y+dp(38)},name,false,std::move(fn));
            cursor+=dp(size+4);
        };
        if (selected->pending)
        {
            action(L"Mark recognized",136,[this,snapshot=data_,records=selected->records]{
                for (auto index : records)
                {
                    const auto& row=snapshot->rows.at(Access)[index];
                    if (Pending(row)) monitor.Send({Action::ReviewOne,row.key,row.detail,row.when});
                }
                CloseActivity();
                Redraw();
            });
        }
        action(L"Copy details",106,[this]{
            if (!detail_) return;
            SendMessageW(detail_,EM_SETSEL,0,-1);
            SendMessageW(detail_,WM_COPY,0,0);
            SetFocus(detail_);
        });
        control({right-dp(76),y+dp(6),right-dp(6),y+dp(38)},L"Close",false,[this]{CloseActivity();Redraw();});
        Text details;
        for (auto index : selected->records)
        {
            const auto& row=rows[index];
            if (!details.empty()) details+="\n\n";
            details+=row.title+"\n"+row.summary+"\n";
            if (!row.explanation.empty()) details+=row.explanation+"\n";
            details+=row.detail+"\nRecord   "+row.key;
        }
        PaintDetailText(dc,{pane+dp(12),y+dp(44),right-dp(12),bottom-dp(12)},body,p,details);
    }
    RestoreDC(dc,saved);
}
}
