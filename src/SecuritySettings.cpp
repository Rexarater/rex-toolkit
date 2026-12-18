#include "SecurityPage.h"
#include "SecurityPaint.h"
#include <commdlg.h>
#include <algorithm>

namespace rex::security
{
namespace
{
using paint::Font;
using paint::Fill;
const Row* SourceStatus(const Snapshot& data,const char* key)
{
    const auto it=data.rows.find(Coverage);
    if (it!=data.rows.end())
        for (const auto& row : it->second)
            if (row.key==key) return &row;
    return nullptr;
}
}

SettingsLayout LayoutSettings(RECT area,UINT dpi,int scroll)
{
    const auto dp=[dpi](int n){return MulDiv(n,dpi,96);};
    SettingsLayout result;
    const int available=area.right-area.left;
    result.stacked=available<dp(880);
    const int width=std::min(available,dp(result.stacked?760:1140));
    const int left=area.left+(available-width)/2,right=left+width,gap=dp(16);
    const int column=result.stacked?width:(width-gap)/2;
    const int auth=dp(200),network=dp(148),history=dp(206),notice=auth+network+history+gap*2;
    const int height=dp(110)+gap+notice+(result.stacked?notice+gap:0)+dp(60);
    result.maximum=std::max(0,height-static_cast<int>(area.bottom-area.top));
    int y=area.top-std::clamp(scroll,0,result.maximum);
    result.monitoring={left,y,right,y+dp(110)};
    y=result.monitoring.bottom+gap;
    result.authentication={left,y,left+column,y+auth};
    const int top=result.stacked ? y+auth+gap : y;
    result.notifications={right-column,top,right,top+notice};
    y=(result.stacked?result.notifications.bottom:result.authentication.bottom)+gap;
    result.network={left,y,left+column,y+network};
    y+=network+gap;
    result.history={left,y,left+column,y+history};
    y+=history;
    result.footer={left,y,right,y+dp(60)};
    return result;
}

void PageView::SavePolicy(Policy next)
{
    policy_=next;
    monitor.Send({Action::PolicyChange,{},{},0,policy_,++policyRevision_});
    Redraw();
}

void PageView::ExportHistory()
{
    if (!window_ || exportRevision_>data_->exportRevision) return;
    wchar_t file[32768]=L"Security history.json";
    OPENFILENAMEW dialog{sizeof(dialog)};
    dialog.hwndOwner=window_;
    dialog.lpstrTitle=L"Export security history";
    dialog.lpstrFilter=L"JSON files (*.json)\0*.json\0\0";
    dialog.lpstrDefExt=L"json";
    dialog.lpstrFile=file;
    dialog.nMaxFile=static_cast<DWORD>(std::size(file));
    dialog.Flags=OFN_EXPLORER|OFN_NOCHANGEDIR|OFN_OVERWRITEPROMPT|OFN_PATHMUSTEXIST|OFN_DONTADDTORECENT;
    if (GetSaveFileNameW(&dialog))
    {
        exportResult_=L"Exporting history\u2026";
        monitor.Send({Action::Export,{},Utf8(file),0,{},++exportRevision_});
    }
    else if (CommDlgExtendedError()) exportResult_=L"Unable to open the file picker.";
    Redraw();
}

void PageView::PaintSettings(HDC dc,RECT area,UINT dpi,const ui::Palette& p)
{
    const auto dp=[dpi](int n){return MulDiv(n,dpi,96);};
    const auto layout=LayoutSettings(area,dpi,offset_);
    maximum_=layout.maximum;
    offset_=std::clamp(offset_,0,maximum_);
    settingsPage_=std::max(dp(64),static_cast<int>(area.bottom-area.top)-dp(42));
    step_=dp(68);
    Font title(dp(17),FW_SEMIBOLD),label(dp(15),FW_SEMIBOLD),caption(dp(13)),control(dp(14),FW_SEMIBOLD);
    Font glyph(dp(18),FW_NORMAL,L"Segoe MDL2 Assets");
    const auto saved=SaveDC(dc);
    IntersectClipRect(dc,area.left,area.top,area.right,area.bottom);
    const int pad=dp(20);
    const COLORREF surface=p.light?RGB(251,251,252):RGB(13,14,15);
    const COLORREF border=p.light?RGB(207,209,212):RGB(57,59,61);
    const COLORREF divider=ui::BlendColor(surface,border,57);
    const COLORREF muted=p.light?RGB(84,89,95):RGB(177,180,184);
    const COLORREF green=p.light?RGB(26,112,68):RGB(123,199,158);
    const COLORREF amber=p.light?RGB(146,86,15):RGB(230,181,107);
    const COLORREF red=p.light?RGB(165,46,54):RGB(240,135,139);
    auto paint=p;
    paint.buttonBackground=p.light?RGB(241,242,243):RGB(24,25,27);
    paint.buttonHover=p.light?RGB(226,228,231):RGB(40,42,45);
    paint.border=border;
    paint.accent=RGB(52,132,92);
    paint.accentSoft=RGB(41,96,69);
    const auto over=[&](RECT r){return PtInRect(&area,hover_) && PtInRect(&r,hover_);};
    const auto hit=[&](RECT r,std::function<void()> fn){
        RECT visible{};
        if (IntersectRect(&visible,&area,&r)) hits_.push_back({visible,std::move(fn)});
    };
    const auto text=[&](RECT r,const std::wstring& value,HFONT font,COLORREF color,UINT align=DT_LEFT){
        SelectObject(dc,font);
        SetTextColor(dc,color);
        DrawTextW(dc,value.c_str(),-1,&r,align|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
    };
    const auto line=[&](RECT r,int y){
        Fill(dc,{r.left+pad,y,r.right-pad,y+1},divider);
    };
    const auto box=[&](RECT r){
        Fill(dc,r,border,dp(11));
        InflateRect(&r,-1,-1);
        Fill(dc,r,surface,dp(10));
    };
    const auto header=[&](RECT r,const wchar_t* icon,const wchar_t* name){
        box(r);
        const int x=r.left+pad,y=r.top;
        text({x,y,x+dp(20),y+dp(54)},icon,glyph.value,muted,DT_CENTER);
        text({x+dp(30),y,r.right-pad,y+dp(54)},name,title.value,p.textPrimary);
        line(r,y+dp(54));
    };
    const auto button=[&](RECT r,const wchar_t* name,std::function<void()> fn){
        ui::PaintButton(dc,r,name,control.value,dpi,paint,{over(r)},{ui::ButtonRole::Neutral,8});
        hit(r,std::move(fn));
    };
    const auto selector=[&](RECT r,const std::vector<std::wstring>& names,int selected,std::function<void(int)> choose){
        Fill(dc,r,border,dp(8));
        InflateRect(&r,-1,-1);
        Fill(dc,r,p.light?RGB(239,240,242):RGB(21,22,24),dp(7));
        const int width=r.right-r.left, count=static_cast<int>(names.size());
        for (int i=0;i<count;++i)
        {
            RECT cell{r.left+width*i/count,r.top,r.left+width*(i+1)/count,r.bottom};
            const bool active=selected==i;
            if (active || over(cell))
            {
                RECT fill=cell;
                InflateRect(&fill,-dp(2),-dp(2));
                Fill(dc,fill,active?(p.light?RGB(255,255,255):RGB(61,64,68)):paint.buttonHover,dp(6));
            }
            text(cell,names[i],control.value,active?p.textPrimary:muted,DT_CENTER);
            hit(cell,[choose,i]{choose(i);});
        }
    };

    const auto m=layout.monitoring;
    box(m);
    const int left=m.left+pad,right=m.right-pad,top=m.top;
    const auto auth=SourceStatus(*data_,"Interactive authentication");
    const auto audit=SourceStatus(*data_,"Security audit");
    const auto failures=SourceStatus(*data_,"Failed logons");
    const auto hello=SourceStatus(*data_,"Windows Hello failures");
    const auto fingerprint=SourceStatus(*data_,"Fingerprint logon failures");
    const bool complete=auth && audit && failures && hello && auth->level==Normal && audit->level==Normal &&
        failures->level==Normal && hello->level==Normal && fingerprint && fingerprint->level==Normal;
    const bool installed=data_->helperInstalled;
    const auto status=setup_?L"Updating\u2026":!installed?L"Disabled":!data_->helperRunning?L"Unavailable":
        complete?L"Enabled":L"Limited";
    const auto tone=data_->helperRunning && complete?green:amber;
    text({left,top,left+dp(22),top+dp(68)},L"\uEA18",glyph.value,tone,DT_CENTER);
    const int edge=right-dp(installed?206:120);
    text({left+dp(34),top+dp(10),edge-dp(106),top+dp(37)},L"Enhanced monitoring",title.value,p.textPrimary);
    text({left+dp(34),top+dp(36),edge-dp(98),top+dp(58)},installed?
        L"Starts with Windows and works while the app is closed.":L"Approve once to monitor sign-ins across restarts.",caption.value,muted);
    text({edge-dp(100),top,edge-dp(12),top+dp(68)},status,control.value,tone,DT_RIGHT);
    button({edge,top+dp(16),installed?right-dp(108):right,top+dp(52)},data_->helperNeedsUpdate?L"Update":installed?L"Repair":L"Configure",[this]{
        prompt_=setup_?Prompt::Progress:data_->helperInstalled?Prompt::Repair:Prompt::Enable;
        Redraw();
    });
    if (installed) button({right-dp(98),top+dp(16),right,top+dp(52)},L"Remove",[this]{
        prompt_=setup_?Prompt::Progress:Prompt::Remove; Redraw();
    });
    line(m,top+dp(68));
    text({left,top+dp(68),right-dp(134),m.bottom},data_->helperNeedsUpdate?L"Update the helper to include network, service and other failed logons.":
        complete?L"Sign-in and security audit subscriptions are active.":
        !auth && data_->busy?L"Checking Windows event access\u2026":L"Sign-in coverage is limited. Some attempts may be missing.",caption.value,complete?muted:amber);
    RECT coverage{right-dp(128),top+dp(70),right,m.bottom-dp(2)};
    text(coverage,L"View coverage  \u203A",control.value,over(coverage)?p.textPrimary:muted,DT_RIGHT);
    hit(coverage,[this]{Open(Coverage);});

    const auto a=layout.authentication;
    header(a,L"\uE928",L"Authentication");
    int x=a.left+pad,end=a.right-pad,y=a.top;
    text({x,y+dp(59),end,y+dp(86)},L"Failed attempts per incident",label.value,p.textPrimary);
    selector({x,y+dp(88),end,y+dp(122)},{L"1",L"2",L"3",L"4",L"5",L"6",L"7",L"8",L"9",L"10"},
        policy_.threshold-1,[this](int i){auto v=policy_;v.threshold=i+1;SavePolicy(v);});
    text({x,y+dp(132),end,y+dp(166)},L"Incident window",label.value,p.textPrimary);
    static constexpr int minutes[]{1,5,10,15};
    const auto index=[](const auto& values,int value){return static_cast<int>(std::find(std::begin(values),std::end(values),value)-std::begin(values));};
    selector({end-dp(246),y+dp(132),end,y+dp(166)},{L"1 min",L"5 min",L"10 min",L"15 min"},index(minutes,policy_.minutes),
        [this](int i){auto v=policy_;v.minutes=minutes[i];SavePolicy(v);});
    text({x,y+dp(168),end,a.bottom-dp(6)},L"Alert after "+std::to_wstring(policy_.threshold)+
        (policy_.threshold==1?L" failure in ":L" failures in ")+std::to_wstring(policy_.minutes)+
        (policy_.minutes==1?L" minute.":L" minutes."),caption.value,muted);

    const auto n=layout.network;
    header(n,L"\uE701",L"Network discovery");
    x=n.left+pad; end=n.right-pad; y=n.top;
    RECT refresh{end-dp(115),y+dp(9),end,y+dp(45)};
    if (data_->networkChecked)
    {
        const auto neighbors=SourceStatus(*data_,"neighbors");
        const bool failed=neighbors && neighbors->level!=Normal && neighbors->summary!="Manual discovery" &&
            neighbors->summary!="Waiting for next check";
        auto time=Wide(Stamp(data_->networkChecked));
        if (time.size()>8) time.erase(0,time.size()-8);
        text({x+dp(194),y+dp(9),end-dp(103),y+dp(45)},failed?L"Failed":time,caption.value,failed?amber:muted,DT_RIGHT);
    }
    text(refresh,L"Refresh now",control.value,over(refresh)?p.textPrimary:muted,DT_RIGHT);
    hit(refresh,[this]{monitor.Send({Action::Discover});});
    selector({x,y+dp(66),end,y+dp(101)},{L"Automatic",L"Every 30 min",L"Manual"},static_cast<int>(policy_.discovery),
        [this](int i){auto v=policy_;v.discovery=static_cast<Discovery>(i);SavePolicy(v);});
    text({x,y+dp(105),end,n.bottom-dp(9)},policy_.discovery==Discovery::Automatic?
        L"Read the Windows cache every 5 minutes and on return.":policy_.discovery==Discovery::Periodic?
        L"Check the Windows cache twice an hour.":L"Check the Windows cache only when you refresh.",caption.value,muted);

    const auto h=layout.history;
    header(h,L"\uE81C",L"Local history");
    x=h.left+pad; end=h.right-pad; y=h.top;
    text({x,y+dp(66),end,y+dp(100)},L"Keep history for",label.value,p.textPrimary);
    static constexpr int days[]{7,30,90};
    selector({end-dp(246),y+dp(66),end,y+dp(100)},{L"7 days",L"30 days",L"90 days"},index(days,policy_.days),
        [this](int i){auto v=policy_;if (v.days!=days[i]) {v.days=days[i];v.retainedThrough=0;SavePolicy(v);}});
    text({x,y+dp(103),end,y+dp(127)},L"Saved history is encrypted on this PC.",caption.value,muted);
    text({x,y+dp(124),end,y+dp(148)},L"JSON exports are unencrypted and may contain sensitive data.",caption.value,muted);
    line(h,y+dp(153));
    button({x,y+dp(162),x+dp(134),y+dp(196)},L"Export history",[this]{ExportHistory();});
    RECT clear{end-dp(176),y+dp(162),end,y+dp(196)};
    text(clear,L"Clear local history",control.value,over(clear)?ui::BlendColor(red,p.textPrimary,25):red,DT_RIGHT);
    hit(clear,[this]{prompt_=Prompt::Clear;Redraw();});

    const auto r=layout.notifications;
    header(r,L"\uEA8F",L"Notifications");
    x=r.left+pad; end=r.right-pad;
    int count=0;
    for (int i=0;i<NoticeCount;++i) if (policy_.Notify(static_cast<Notice>(i))) ++count;
    text({end-dp(130),r.top,end,r.top+dp(54)},std::to_wstring(count)+L"/6 enabled",control.value,muted,DT_RIGHT);
    static constexpr const wchar_t* names[]={L"Sign-in failures",L"Remote sign-ins and lockouts",L"Startup changes",
        L"Protection and audit alerts",L"New network devices",L"Away reports",L"Suppress notifications while gaming"};
    static constexpr const wchar_t* descriptions[]={L"Repeated failures or missed attempts on return.",
        L"Remote desktop sign-ins and locked accounts.",L"New, changed or removed startup entries.",
        L"Protection changes and significant security events.",L"Devices first seen after the initial check.",
        L"Noteworthy activity while you were away.",L"Hold noncritical alerts until fullscreen use ends."};
    for (int i=0;i<=NoticeCount;++i)
    {
        y=r.top+dp(54+i*62);
        if (i) line(r,y);
        RECT row{x,y,end,y+dp(62)};
        text({x,y+dp(9),end-dp(50),y+dp(31)},names[i],label.value,p.textPrimary);
        text({x,y+dp(30),end-dp(50),y+dp(52)},descriptions[i],caption.value,muted);
        const bool active=i==NoticeCount?policy_.gaming:policy_.Notify(static_cast<Notice>(i));
        RECT track{end-dp(36),y+dp(21),end,y+dp(41)};
        auto& animation=switches_[i];
        if (ui::SetSwitchTarget(animation,active,row) && !lastFrame_)
        {
            if (window_ && SetTimer(window_,HoverTimer,16,nullptr)) lastFrame_=GetTickCount64();
            else animation=ui::MakeSwitchAnimationState(active);
        }
        ui::PaintSwitch(dc,track,animation.position,dpi,paint,over(row));
        hit(row,[this,i]{
            auto v=policy_;
            if (i==NoticeCount) v.gaming=!v.gaming;
            else v.enabled^=1u<<i;
            SavePolicy(v);
        });
    }
    y=r.top+dp(488);
    line(r,y);
    button({x,y+dp(16),x+dp(192),y+dp(52)},L"Send test notification",[this]{
        testResult_=testNotification && testNotification()?L"Sent to Windows. Check Notification Center.":L"Windows did not accept the test notification.";
        Redraw();
    });
    text({x,y+dp(54),end,r.bottom-dp(12)},testResult_.empty()?L"Check whether Windows shows security alerts.":testResult_,caption.value,muted);

    const auto f=layout.footer;
    const bool storage=SourceStatus(*data_,"storage")!=nullptr;
    const bool waiting=policyRevision_>data_->policyRevision;
    text({f.left,f.top,f.right-dp(175),f.bottom},storage?L"Local saving unavailable. See coverage.":waiting?L"Saving changes\u2026":
        !exportResult_.empty()?exportResult_:L"Changes saved automatically",caption.value,storage?amber:muted);
    button({f.right-dp(158),f.top+dp(12),f.right,f.top+dp(48)},L"Restore defaults",[this]{
        auto next=policy_;next.RestoreDefaults(Now());exportResult_.clear();SavePolicy(next);
    });
    RestoreDC(dc,saved);
    PaintScrollBar(dc,area,dpi,muted);
}

void PageView::PaintScrollBar(HDC dc,RECT area,UINT dpi,COLORREF muted)
{
    const auto dp=[dpi](int n){return MulDiv(n,dpi,96);};
    if (maximum_)
    {
        const int height=area.bottom-area.top;
        const int thumb=std::max(dp(30),height*height/(maximum_+height));
        const int pos=area.top+(height-thumb)*offset_/maximum_;
        RECT track{area.right+dp(8),area.top,area.right+dp(22),area.bottom};
        Fill(dc,{track.left+dp(5),pos,track.right-dp(5),pos+thumb},muted,dp(2));
        scrollTrack_=track;
        thumbHeight_=thumb;
        hits_.push_back({track,[this,pos,thumb]{
            if (!window_) return;
            dragOffset_=hover_.y>=pos && hover_.y<pos+thumb?hover_.y-pos:thumb/2;
            SetCapture(window_);
            Hover(hover_);
        }});
    }
}
}
