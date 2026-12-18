#include "SecurityPage.h"
#include "SecurityPaint.h"
#include <algorithm>

namespace rex::security
{
namespace
{
bool HistoryGap(const Row& r)
{
    return r.summary.rfind("Live / history incomplete",0)==0 || r.summary=="Recent history incomplete";
}
bool OnDemand(const Row& r)
{
    return r.key=="neighbors" && (r.summary=="Manual discovery" || r.summary=="Waiting for next check");
}
bool Unverified(const Row& r)
{
    return r.summary=="Access denied" || r.summary=="Unsupported" || r.summary=="Unknown" ||
        r.summary.rfind("Unavailable",0)==0 || r.summary=="Offline check unavailable";
}
size_t SourceGroup(const Text& key)
{
    if (key=="Failed logons" || key=="Interactive authentication" || key=="Windows Hello failures" ||
        key=="Fingerprint logon failures" || key=="session") return 0;
    if (key=="Security audit" || key=="System and power" || key=="Defender events" || key=="Firewall events") return 1;
    if (key=="Scheduled tasks" || key=="Drivers" || key=="Services" || key=="Service templates" || key=="WMI subscriptions" ||
        key.find("Run")!=Text::npos || key.find("startup folder")!=Text::npos) return 2;
    if (key=="neighbors" || key=="connections") return 3;
    return 4;
}
std::wstring Label(const Row& r)
{
    if (r.key=="Failed logons") return L"Failed sign-ins";
    if (r.key=="Interactive authentication") return L"Successful sign-ins and unlocks";
    if (r.key=="Fingerprint logon failures") return L"Failed fingerprint scans";
    if (r.key=="session") return L"Locking and unlocking this PC";
    if (r.key=="definitions") return L"Antivirus definitions";
    if (r.key=="tpm") return L"Security chip (TPM)";
    return Wide(r.title);
}
std::wstring Result(const Row& r)
{
    if (HistoryGap(r)) return L"History may be incomplete";
    if (r.summary.rfind("Subscribed",0)==0) return L"Active";
    if (r.summary.rfind("Access denied",0)==0) return L"Windows restricted access";
    if (r.summary.rfind("Unavailable",0)==0) return L"Unavailable";
    return Wide(r.summary);
}
void DescribeCoverage(CheckSummary& result,const Snapshot& data,const std::vector<Row>& rows)
{
    auto& groups=result.groups;
    groups={
        {"signin",L"Sign-ins & unlocks",L"Passwords, Windows Hello and remote sign-ins.",L"\uE928",L"Active"},
        {"windows",L"Windows security alerts",L"Antivirus, firewall and account changes.",L"\uEA18",L"Active"},
        {"startup",L"Startup changes",L"Apps, services and tasks that start automatically.",L"\uE7E8",L"Checked"},
        {"network",L"Network activity",L"Nearby devices and connections on this PC.",L"\uE701",L"Checked"},
        {"background",L"Background monitoring",L"Windows keeps watching for sign-ins when the app is closed.",L"\uE895",L"Running"}
    };
    bool failedLogons=false,limited=false,gap=false,signInLimited=false;
    for (auto& row : rows)
    {
        auto& g=groups[SourceGroup(row.key)];
        g.rows.push_back(&row);
        if (row.key=="Failed logons") failedLogons=row.level==Normal || HistoryGap(row);
        if (OnDemand(row))
        {
            if (g.level==Normal)
            {
                g.level=Info;
                g.status=row.summary=="Manual discovery"?L"Manual":L"Waiting";
                g.note=row.summary=="Manual discovery"?L"Refresh Network monitor to check nearby devices.":L"Discovery will run at the next scheduled check.";
            }
        }
        else if (row.level!=Normal)
        {
            const bool history=HistoryGap(row);
            gap|=history;
            limited|=!history;
            if (g.key=="signin" && !history) signInLimited=true;
            if (history && g.level>=Review) continue;
            g.level=std::max(g.level,row.level==Urgent?Urgent:Review);
            g.status=history?L"History gap":L"Limited";
            if (history) g.note=row.key=="Defender events"?L"Antivirus alerts are live. Some earlier alerts may be missing.":
                L"Some earlier events may be missing from your history.";
            else if (row.key=="helper") g.note=data.helperNeedsUpdate?L"Update the helper in Security settings to cover more sign-in types.":
                !data.helperRunning?L"Open Security settings to check the monitoring service.":L"Some Windows sign-in records are unavailable.";
            else if (row.key=="storage") g.note=L"New events may be lost when you close the app.";
            else if (row.key=="worker") g.note=L"Restart the app to resume monitoring.";
            else if (g.key=="signin") g.note=L"Some sign-in methods may be missing. Expand to see which ones.";
            else g.note=L"Some checks are unavailable. Expand for details.";
        }
    }
    if (groups[4].level==Normal && !data.helperRunning)
    {
        groups[4].level=Info;
        groups[4].note=L"Expand to see which background checks are available.";
        groups[4].status=L"Details";
    }
    if (!failedLogons || data.helperNeedsUpdate || signInLimited)
    {
        result.title=L"Some failed sign-ins may be missing";
        result.note=data.helperNeedsUpdate?L"Open Security settings and update enhanced monitoring for more sign-in types.":
            !data.helperInstalled && !failedLogons?L"Set up enhanced monitoring in Security settings to read more Windows sign-in records.":
            L"Expand Sign-ins & unlocks to check what Windows is reporting.";
        result.level=Review;
    }
    else
    {
        result.title=limited?L"Some checks are limited":gap?L"Some earlier records may be missing":L"Failed sign-ins are monitored";
        result.note=limited?L"Failed sign-ins are monitored. Expand the sections marked Limited for details.":
            gap?L"Failed sign-ins are monitored. New events are still being recorded.":
            L"Login & access shows the attempts Windows records. Expand a section for details.";
        result.level=limited || gap?Review:Normal;
    }
    if (groups[4].level==Urgent)
    {
        result.title=L"Monitoring stopped";
        result.note=L"Restart Rex's Toolkit to retry. Some recent activity may be missing.";
        result.level=Urgent;
    }
}
void DescribeProtection(CheckSummary& result,const std::vector<Row>& rows)
{
    auto& groups=result.groups;
    groups={
        {"review",L"Needs attention",L"Select a setting to see why it matters and what you can do.",L"\uE7BA"},
        {"unknown",L"Couldn\u2019t verify",L"These settings may still be on. Windows didn\u2019t provide a result.",L"\uE72E"},
        {"good",L"Working as expected",L"Windows confirmed these settings.",L"\uE73E"},
        {"info",L"Other information",L"Update history, other providers and additional checks.",L"\uE946"}
    };
    for (auto& r : rows)
    {
        auto& group=groups[r.level>=Review?0:Unverified(r)?1:r.level==Normal?2:3];
        group.rows.push_back(&r);
        group.level=std::max(group.level,r.level);
    }
    for (auto& g : groups) g.status=std::to_wstring(g.rows.size())+(g.rows.size()==1?L" check":L" checks");
    auto& review=groups[0];
    auto& unknown=groups[1];
    unknown.level=Review;
    if (!review.rows.empty())
    {
        result.title=review.status+(review.rows.size()==1?L" needs attention":L" need attention");
        result.note=L"Select a setting for advice. Rex's Toolkit leaves your Windows settings unchanged.";
        result.level=review.level;
    }
    else if (!unknown.rows.empty())
    {
        result.title=unknown.status+L" couldn\u2019t be verified";
        result.note=L"No issues were found in the checks that Windows could confirm.";
        if (groups[2].rows.empty()) result.note=L"Open a check below to see how to verify it in Windows.";
        result.level=Review;
    }
    else
    {
        result.title=L"No recommendations right now";
        result.note=L"Expand a section to review individual settings and see what they do.";
        result.level=groups[2].rows.empty()?Info:Normal;
    }
}
}

CheckSummary SummarizeChecks(const Snapshot& data,Section section)
{
    CheckSummary result;
    const auto it=data.rows.find(section);
    if (it==data.rows.end() || it->second.empty())
    {
        result.title=data.busy?L"Checking Windows\u2026":L"No results available";
        result.note=data.busy?L"Results will appear here.":L"Select Refresh to try again.";
        return result;
    }
    if (section==Coverage) DescribeCoverage(result,data,it->second);
    else DescribeProtection(result,it->second);
    auto& groups=result.groups;
    groups.erase(std::remove_if(groups.begin(),groups.end(),[](const auto& g){return g.rows.empty();}),groups.end());
    return result;
}

void PageView::PaintChecks(HDC dc,RECT area,UINT dpi,const ui::Palette& p)
{
    using paint::Font;
    using paint::Fill;
    const auto dp=[dpi](int n){return MulDiv(n,dpi,96);};
    auto summary=SummarizeChecks(*data_,section_);
    const bool filtering=filter_ || !search_.empty();
    const auto expanded=[&](const CheckGroup& group){return filtering || openChecks_.count(group.key);};
    const int head=dp(86),gap=dp(14),bar=dp(72),line=dp(46);
    int height=head;
    for (auto& g : summary.groups)
    {
        if (filtering)
        {
            auto skip=[&](const Row* r){
                if (filter_ && r->level<Review) return true;
                if (search_.empty()) return false;
                auto terms=g.title+L" "+Label(*r)+L" "+Result(*r)+L" "+Wide(r->key+" "+r->title+" "+r->summary+" "+r->detail);
                CharLowerBuffW(terms.data(),static_cast<DWORD>(terms.size()));
                return terms.find(search_)==std::wstring::npos;
            };
            g.rows.erase(std::remove_if(g.rows.begin(),g.rows.end(),skip),g.rows.end());
            g.status=std::to_wstring(g.rows.size())+(g.rows.size()==1?L" result":L" results");
        }
        if (!g.rows.empty()) height+=gap+bar+(expanded(g)?line*static_cast<int>(g.rows.size()):0);
    }
    if (filtering && height==head)
    {
        summary.title=search_.empty()?L"No settings need review":L"No matches";
        summary.note=search_.empty()?L"Select Show all to see every check.":L"Try a different search or close the search box.";
        summary.level=Info;
    }
    const int viewport=std::max(1L,area.bottom-area.top);
    maximum_=std::max(0,height-viewport);
    offset_=std::clamp(offset_,0,maximum_);
    step_=dp(64);
    settingsPage_=std::max(step_,viewport-line);
    const int inset=std::max(0L,(area.right-area.left-dp(1120))/2);
    const int left=area.left+inset,right=area.right-inset,indent=left+dp(62);
    int y=area.top-offset_;
    const COLORREF surface=p.light?RGB(251,251,252):RGB(13,14,15);
    const COLORREF border=p.light?RGB(207,209,212):RGB(57,59,61);
    const COLORREF muted=p.light?RGB(84,89,95):RGB(177,180,184);
    const auto tone=[&](Level level){
        if (level==Normal) return p.light?RGB(26,112,68):RGB(123,199,158);
        if (level==Review) return p.light?RGB(144,82,12):RGB(229,181,106);
        if (level==Urgent) return p.light?RGB(177,30,52):RGB(255,139,145);
        return muted;
    };
    Font title(dp(20),FW_SEMIBOLD),label(dp(16),FW_SEMIBOLD),body(dp(14)),value(dp(14),FW_SEMIBOLD);
    Font icon(dp(21),FW_NORMAL,L"Segoe MDL2 Assets");
    const int saved=SaveDC(dc);
    IntersectClipRect(dc,area.left,area.top,area.right,area.bottom);
    auto text=[&](RECT r,const std::wstring& s,const Font& font,COLORREF ink,UINT align=DT_LEFT){
        SelectObject(dc,font.value);
        SetTextColor(dc,ink);
        DrawTextW(dc,s.c_str(),-1,&r,DT_NOPREFIX|DT_SINGLELINE|DT_END_ELLIPSIS|DT_VCENTER|align);
    };
    auto panel=[&](RECT r,bool hot){
        Fill(dc,r,hot?muted:border,dp(12));
        InflateRect(&r,-1,-1);
        Fill(dc,r,hot?ui::BlendColor(surface,border,25):surface,dp(11));
    };
    panel({left,y,right,y+head},false);
    text({left+dp(14),y,indent-dp(2),y+head},summary.level>=Review?L"\uE7BA":summary.level==Normal?L"\uE73E":L"\uE946",
        icon,tone(summary.level),DT_CENTER);
    text({indent,y+dp(12),right-dp(16),y+dp(45)},summary.title,title,p.textPrimary);
    text({indent,y+dp(45),right-dp(16),y+dp(72)},summary.note,body,muted);
    y+=head;
    for (auto& g : summary.groups)
    {
        if (g.rows.empty()) continue;
        y+=gap;
        const bool open=expanded(g);
        const int bottom=y+bar+(open?line*static_cast<int>(g.rows.size()):0);
        if (bottom<=area.top) { y=bottom; continue; }
        if (y>=area.bottom) break;
        RECT header{left,y,right,y+bar},visible{};
        const bool show=IntersectRect(&visible,&header,&area)!=FALSE;
        panel({left,y,right,bottom},!filtering && show && PtInRect(&visible,hover_));
        if (show)
        {
            if (!filtering)
            {
                hits_.push_back({visible,[this,key=g.key]{
                    if (!openChecks_.erase(key)) openChecks_.insert(key);
                    Redraw();
                }});
                ui::PaintDropdownChevron(dc,{right-dp(46),y,right-dp(14),y+bar},open,muted,dpi);
            }
            const int end=right-dp(filtering?22:58);
            text({left+dp(14),y,indent-dp(2),y+bar},g.icon,icon,p.textPrimary,DT_CENTER);
            text({indent,y+dp(9),end-dp(132),y+dp(36)},g.title,label,p.textPrimary);
            text({indent,y+dp(35),end-dp(132),y+dp(61)},g.note,body,muted);
            text({end-dp(130),y,end,y+bar},g.status,value,tone(g.level),DT_RIGHT);
        }
        y+=bar;
        if (!open) continue;
        for (const auto* row : g.rows)
        {
            RECT r{left+1,y,right-1,y+line};
            y+=line;
            if (!IntersectRect(&visible,&r,&area)) continue;
            hits_.push_back({visible,[this,item=*row]{
                selected_=item;
                if (input_ && searching_) { ShowWindow(input_,SW_HIDE); SetFocus(window_); }
                Redraw();
            }});
            if (PtInRect(&visible,hover_))
                Fill(dc,{left+dp(6),r.top+dp(2),right-dp(6),r.bottom-dp(2)},ui::BlendColor(surface,border,38),dp(7));
            Fill(dc,{left+dp(20),r.top,right-dp(20),r.top+1},border);
            const int mid=(left+right)/2;
            text({indent,r.top,mid+dp(68),y},Label(*row),body,p.textPrimary);
            const auto level=Unverified(*row) || HistoryGap(*row)?Review:row->level;
            text({mid+dp(80),r.top,right-dp(58),y},Result(*row),body,tone(level),DT_RIGHT);
            text({right-dp(46),r.top,right-dp(14),y},L"\u203A",label,muted,DT_CENTER);
        }
    }
    RestoreDC(dc,saved);
    PaintScrollBar(dc,area,dpi,muted);
}
}
