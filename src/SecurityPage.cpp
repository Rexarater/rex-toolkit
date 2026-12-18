#include "SecurityPage.h"
#include "SecurityPaint.h"
#include "SecurityHelper.h"
#include <shellapi.h>
#include <commctrl.h>
#include <wtsapi32.h>
#include <algorithm>
#include <array>

namespace rex::security
{
namespace
{
constexpr const wchar_t* titles[] = {L"Login & access history", L"System protection", L"Startup & persistence",
    L"Security changes", L"Network monitor", L"Away reports", L"PC connections", L"Monitoring coverage", L"Security settings", L"Security Center", L"Items to review"};
constexpr const wchar_t* hints[] = {
    L"Includes Windows Hello and all failed logon types recorded by available Windows sources.",
    L"Select a check for the trade-offs and steps. Rex's Toolkit never changes protection settings.",
    L"Changes since the first successful snapshot. An unfamiliar entry is not proof of a threat.",
    L"Review significant events. Administrators and updates can also cause these changes.",
    L"Passive discovery from the neighbor cache. Some devices may be missing or use randomized addresses.",
    L"Recorded activity between departures and returns. Each report includes known gaps.",
    L"Snapshot by application. Direction is unknown. New listeners are compared with your last refresh.",
    L"Windows controls which events are recorded. You can select and copy the details below.",
    L"Manage enhanced monitoring, alert preferences and local history.",
    L"Local history only",
    L"Select an item to review its details."
};
std::wstring Fold(std::wstring s)
{
    if (!s.empty()) CharLowerBuffW(s.data(),static_cast<DWORD>(s.size()));
    return s;
}
void RectFill(HDC dc, RECT r, COLORREF color, int radius = 0)
{
    auto brush = CreateSolidBrush(color);
    if (radius)
    {
        auto a = SelectObject(dc,brush);
        auto b = SelectObject(dc,GetStockObject(NULL_PEN));
        RoundRect(dc,r.left,r.top,r.right,r.bottom,radius,radius);
        SelectObject(dc,b); SelectObject(dc,a);
    }
    else FillRect(dc,&r,brush);
    DeleteObject(brush);
}
}

PageView::~PageView()
{
    StopTimelineScroll();
    if (setup_) CloseHandle(setup_);
}
void PageView::CreateControls(HWND window)
{
    window_ = window;
    input_ = CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_TABSTOP|ES_AUTOHSCROLL,0,0,0,0,window,nullptr,GetModuleHandleW(nullptr),nullptr);
    SendMessageW(input_,EM_SETLIMITTEXT,96,0);
    detail_ = CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_READONLY|
        ES_NOHIDESEL|ES_AUTOVSCROLL,0,0,0,0,window,nullptr,GetModuleHandleW(nullptr),nullptr);
    SendMessageW(detail_,EM_SETLIMITTEXT,0,0);
}
void PageView::Create(HWND window)
{
    CreateControls(window);
    offered_=SetupDecided();
    monitor.Start(window,WTSRegisterSessionNotification(window,NOTIFY_FOR_THIS_SESSION) != FALSE);
}
void PageView::BeginSetup()
{
    if (setup_ || !window_) return;
    removing_=prompt_==Prompt::Remove;
    prompt_=Prompt::Progress;
    RememberDecision();
    Redraw();
    UpdateWindow(window_);
    wchar_t exe[32768]{};
    DWORD length=GetModuleFileNameW(nullptr,exe,32768);
    if (!length || length>=32768) { FinishSetup(ERROR_BAD_PATHNAME); return; }
    SHELLEXECUTEINFOW request{sizeof(request)};
    request.fMask=SEE_MASK_NOCLOSEPROCESS|SEE_MASK_NOASYNC;
    request.hwnd=window_;
    request.lpVerb=L"runas";
    request.lpFile=exe;
    request.lpParameters=removing_?L"--security-remove":L"--security-install";
    request.nShow=SW_HIDE;
    if (!SetTimer(window_,SetupTimer,250,nullptr)) { FinishSetup(ERROR_NO_SYSTEM_RESOURCES); return; }
    if (!ShellExecuteExW(&request)) { FinishSetup(GetLastError()); return; }
    setup_=request.hProcess;
    if (!setup_) FinishSetup(ERROR_INVALID_HANDLE);
}
void PageView::PollSetup()
{
    if (!setup_ || WaitForSingleObject(setup_,0)==WAIT_TIMEOUT) return;
    DWORD code=0;
    if (!GetExitCodeProcess(setup_,&code)) code=GetLastError();
    FinishSetup(code);
}
void PageView::FinishSetup(DWORD result)
{
    KillTimer(window_,SetupTimer);
    if (setup_) CloseHandle(setup_);
    setup_=nullptr;
    setupFailed_=result!=ERROR_SUCCESS;
    if (result==ERROR_CANCELLED)
        setupMessage_=L"Administrator approval was cancelled. You can try again in Security settings.";
    else if (result)
    {
        wchar_t message[256]{};
        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,result,0,message,256,nullptr);
        setupMessage_=L"Windows error "+std::to_wstring(result)+L". "+message+L"\nCheck monitoring coverage and retry in Security settings.";
    }
    else if (removing_)
        setupMessage_=L"The service was removed. Monitoring continues with your account's permissions. Your local history is unchanged.";
    else
        setupMessage_=L"Enhanced monitoring starts with Windows. You can restart your PC without approving it again. Open Sign-ins & unlocks in Monitoring coverage to see which records are available.";
    if (prompt_==Prompt::Progress) prompt_=Prompt::Result;
    monitor.Send({!result && !removing_ ? Action::EnhancedStart : Action::Refresh});
    Redraw();
}
void PageView::DismissPrompt()
{
    if (prompt_==Prompt::Enable) RememberDecision();
    prompt_=Prompt::None;
    Redraw();
}
void PageView::Redraw() { if (window_) InvalidateRect(window_,nullptr,FALSE); }
void PageView::HideInput()
{
    StopTimelineScroll();
    EndDrag();
    activityKey_.clear();
    timeline_.reset();
    prompt_=Prompt::None;
    if (detail_ && (!detailText_.empty() || (GetWindowLongW(detail_,GWL_STYLE)&WS_VISIBLE)))
    {
        ShowWindow(detail_,SW_HIDE);
        SetWindowTextW(detail_,L"");
        detailText_.clear();
    }
    if (window_ && lastFrame_) KillTimer(window_,HoverTimer);
    lastFrame_ = 0;
    switches_={};
    hoverAmount_.fill(0);
    hover_ = {-1,-1};
    RefreshTooltip({});
    searching_ = renaming_ = false;
    search_.clear();
    if (input_) ShowWindow(input_,SW_HIDE);
}
bool PageView::InputChanged(HWND input)
{
    if (!input || input != input_) return false;
    if (searching_)
    {
        wchar_t buffer[100] {};
        GetWindowTextW(input_,buffer,100);
        search_ = Fold(buffer);
        if (IsCollection()) { ResetCollection(); return true; }
        if (section_==PendingReview) { StopTimelineScroll(); confirmReview_.clear(); }
        if (section_==Access)
        {
            ResetActivityList();
            return true;
        }
        offset_ = 0;
        Redraw();
    }
    return true;
}
void PageView::Edit(bool rename)
{
    if ((section_==Access || IsCollection()) && searching_ && !rename) { SetFocus(input_); SendMessageW(input_,EM_SETSEL,0,-1); return; }
    renaming_ = rename; searching_ = !rename;
    SetWindowTextW(input_,rename && selected_ ? Wide(selected_->title).c_str() : L"");
    SendMessageW(input_,EM_SETCUEBANNER,TRUE,reinterpret_cast<LPARAM>(rename ? L"Device name" : L"Search this view"));
    SendMessageW(input_,EM_SETSEL,0,-1);
    Redraw();
    UpdateWindow(window_);
    SetFocus(input_);
}
void PageView::CommitName()
{
    wchar_t buffer[100] {};
    GetWindowTextW(input_,buffer,100);
    if (selected_) monitor.Send({Action::Rename,selected_->key,Utf8(buffer)});
    if (IsCollection()) { Back(); return; }
    HideInput(); selected_.reset(); offset_=0; Redraw();
}
bool PageView::Key(HWND target, WPARAM code, bool smooth)
{
    if (target != input_ && target != window_ && target != detail_) return false;
    if (code == VK_ESCAPE) return Back();
    if (prompt_!=Prompt::None) return false;
    if (code == 'F' && GetKeyState(VK_CONTROL)<0 && (section_ < Preferences || section_==PendingReview) && !selected_)
    { Edit(false); return true; }
    if (section_==Preferences || ((section_==Access || IsCollection() || (section_==PendingReview && !selected_)) && target==window_) ||
        (IsCheckPage() && !selected_ && (!input_ || target!=input_)))
    {
        if (code==VK_HOME || code==VK_END)
        {
            StopTimelineScroll();
            offset_=code==VK_HOME?0:maximum_;
        }
        else if (code==VK_PRIOR || code==VK_NEXT)
        {
            const int distance=code==VK_PRIOR?-settingsPage_:settingsPage_;
            if (section_==Access || IsCollection() || section_==PendingReview) { ScrollTimelineBy(distance,smooth); return true; }
            offset_=std::clamp(offset_+distance,0,maximum_);
        }
        else if (code==VK_UP || code==VK_DOWN) { Scroll(code==VK_UP?WHEEL_DELTA:-WHEEL_DELTA,smooth); return true; }
        else return false;
        Redraw(); return true;
    }
    if (detail_ && target==detail_)
    {
        if (code=='A' && GetKeyState(VK_CONTROL)<0) { SendMessageW(detail_,EM_SETSEL,0,-1); return true; }
        return false;
    }
    if (code == VK_RETURN && renaming_) { CommitName(); return true; }
    if (code == VK_PRIOR || code == VK_NEXT) { Scroll(code == VK_PRIOR ? WHEEL_DELTA : -WHEEL_DELTA,smooth); return true; }
    return false;
}
void PageView::Update(std::shared_ptr<const Snapshot> next)
{
    if (!next) return;
    data_ = std::move(next);
    timeline_.reset();
    if (data_->policyRevision>=policyRevision_)
    {
        policy_=data_->policy;
        policyRevision_=data_->policyRevision;
    }
    if (exportRevision_ && data_->exportRevision==exportRevision_)
        exportResult_=data_->exportSucceeded?L"History exported. Keep the file private.":L"Export failed. Try another location.";
    summary_ = Summarize(*data_);
    if (selected_ && (section_==Protection || section_==Coverage) && data_->rows.count(section_))
        for (const auto& row : data_->rows.at(section_))
            if (row.key == selected_->key) { selected_ = row; break; }
}
void PageView::Open(Section section)
{
    HideInput();
    section_=section; selected_.reset(); offset_=0; filter_=false;
    entries_.clear(); listData_.reset();
    reportKey_.clear(); returnQuery_.clear();
    tab_=facet_=0;
    discoveryPrompt_=reviewPrompt_=false;
    inboxFilter_=0;
    inboxActivity_=false;
    inboxGroup_.clear();
    confirmReview_.clear();
    activityFilter_=ActivityFilter::All;
    activityDays_=7;
    openChecks_.clear();
    if (section==Protection) openChecks_={"review","unknown"};
    if (window_ && section==Overview && !offered_)
    {
        offered_=true;
        if (!data_->helperInstalled) prompt_=Prompt::Enable;
    }
    if (setup_) prompt_=Prompt::Progress;
    if (section == Connections) monitor.Send({Action::Connections});
    if (section == Access) monitor.Send({Action::CheckLogins});
    Redraw();
}
bool PageView::Back()
{
    if (prompt_!=Prompt::None) { DismissPrompt(); return true; }
    if (IsCollection())
    {
        if (discoveryPrompt_ || reviewPrompt_) { discoveryPrompt_=reviewPrompt_=false; confirmReview_.clear(); Redraw(); return true; }
        if (renaming_)
        {
            renaming_=false; ShowWindow(input_,SW_HIDE);
            if (!search_.empty()) { SetWindowTextW(input_,search_.c_str()); searching_=true; }
            Redraw(); return true;
        }
        if (selected_) { CloseEntry(); Redraw(); return true; }
        if (searching_) { HideInput(); ResetCollection(); return true; }
        if (!reportKey_.empty())
        {
            reportKey_.clear(); tab_=0; facet_=returnFacet_;
            ResetCollection();
            search_=returnQuery_;
            if (!search_.empty()) { searching_=true; SetWindowTextW(input_,search_.c_str()); }
            offset_=returnOffset_;
            return true;
        }
    }
    if (!confirmReview_.empty()) { confirmReview_.clear(); Redraw(); return true; }
    if (!activityKey_.empty()) { CloseActivity(); Redraw(); return true; }
    if (section_==Access && searching_) { HideInput(); offset_=0; Redraw(); return true; }
    if ((IsCheckPage() || section_==PendingReview) && selected_)
    {
        if (detail_) { ShowWindow(detail_,SW_HIDE); SetWindowTextW(detail_,L""); }
        detailText_.clear();
        selected_.reset();
        inboxGroup_.clear();
        Redraw();
        return true;
    }
    if (renaming_ || searching_) { HideInput(); Redraw(); return true; }
    if (selected_) { HideInput(); selected_.reset(); offset_=0; Redraw(); return true; }
    if (section_ != Overview) { Open(); return true; }
    return false;
}
bool PageView::Interactive(POINT point) const
{
    return std::any_of(hits_.begin(),hits_.end(),[&](const auto& h){return PtInRect(&h.rect,point);});
}
void PageView::Click(POINT point)
{
    StopTimelineScroll();
    hover_=point;
    for (const auto& hit : hits_)
        if (PtInRect(&hit.rect,point)) { auto action = hit.invoke; action(); return; }
}
void PageView::EndDrag()
{
    if (dragOffset_<0) return;
    dragOffset_=-1;
    if (window_ && GetCapture()==window_) ReleaseCapture();
}
void PageView::Hover(POINT point)
{
    if (!window_) return;
    if (dragOffset_>=0)
    {
        if (point.x==-1 && point.y==-1) return;
        const int travel=std::max(1L,scrollTrack_.bottom-scrollTrack_.top-thumbHeight_);
        offset_=std::clamp(MulDiv(point.y-scrollTrack_.top-dragOffset_,maximum_,travel),0,maximum_);
        Redraw();
        return;
    }
    if (AtOverview() && !lastFrame_)
    {
        for (const auto& card : layout_.cards)
            if (PtInRect(&card,point) != PtInRect(&card,hover_))
            {
                if (SetTimer(window_,HoverTimer,16,nullptr)) lastFrame_=GetTickCount64();
                break;
            }
    }
    for (const auto& hit : hits_)
        if (PtInRect(&hit.rect,point) != PtInRect(&hit.rect,hover_)) InvalidateRect(window_,&hit.rect,FALSE);
    hover_=point;
}
void PageView::Scroll(int delta, bool smooth)
{
    if (prompt_!=Prompt::None || !delta || dragOffset_>=0) return;
    if (section_==Access || IsCollection() || (section_==PendingReview && !selected_))
    {
        if (!maximum_ || (!timelineTick_ && ((offset_==0 && delta>0) || (offset_==maximum_ && delta<0))))
        {
            wheelRemainder_=0;
            return;
        }
        const int distance=wheelRemainder_-delta*step_;
        ScrollTimelineBy(distance/WHEEL_DELTA,smooth);
        wheelRemainder_=distance%WHEEL_DELTA;
        return;
    }
    if (selected_ && detail_) { SendMessageW(detail_,EM_LINESCROLL,0,delta>0?-3:3); return; }
    offset_ = std::clamp(offset_ + (delta > 0 ? -step_ : step_),0,maximum_);
    Redraw();
}
void PageView::PaintInput(HDC dc, RECT border, HFONT body, UINT dpi, const ui::Palette& p)
{
    if (!input_) return;
    const auto dp = [dpi](int v){ return MulDiv(v,dpi,96); };
    const int left=border.left, y=border.top, end=border.right;
    RectFill(dc,border,p.border,dp(10)); InflateRect(&border,-1,-1);
    RectFill(dc,border,p.inputBackground,dp(10));
    RECT bounds {left+dp(10),y+dp(6),end-dp(10),y+dp(31)};
    RECT previous {};
    GetWindowRect(input_,&previous); MapWindowPoints(nullptr,window_,reinterpret_cast<POINT*>(&previous),2);
    if (!EqualRect(&previous,&bounds))
        SetWindowPos(input_,nullptr,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,SWP_NOACTIVATE|SWP_NOZORDER);
    if (reinterpret_cast<HFONT>(SendMessageW(input_,WM_GETFONT,0,0))!=body)
        SendMessageW(input_,WM_SETFONT,reinterpret_cast<WPARAM>(body),TRUE);
    if (!IsWindowVisible(input_))
    {
        ui::SetThemedEditContextMenu(input_,p);
        ShowWindow(input_,SW_SHOWNOACTIVATE);
    }
}

void PageView::PaintDetailText(HDC dc, RECT inner, HFONT body, const ui::Palette& p, const Text& contents)
{
    if (detail_)
    {
        if (detailText_!=contents)
        {
            detailText_=contents;
            std::wstring value;
            for (auto c : Wide(contents))
            {
                if (c==L'\n' && (value.empty() || value.back()!=L'\r')) value+=L'\r';
                value+=c;
            }
            SetWindowTextW(detail_,value.c_str());
            SendMessageW(detail_,EM_SETSEL,0,0);
        }
        RECT previous{};
        GetWindowRect(detail_,&previous);
        MapWindowPoints(nullptr,window_,reinterpret_cast<POINT*>(&previous),2);
        if (!EqualRect(&previous,&inner))
            SetWindowPos(detail_,nullptr,inner.left,inner.top,inner.right-inner.left,std::max(1L,inner.bottom-inner.top),
                SWP_NOACTIVATE|SWP_NOZORDER);
        if (reinterpret_cast<HFONT>(SendMessageW(detail_,WM_GETFONT,0,0))!=body)
            SendMessageW(detail_,WM_SETFONT,reinterpret_cast<WPARAM>(body),TRUE);
        ui::SetThemedEditContextMenu(detail_,p);
        if (!(GetWindowLongW(detail_,GWL_STYLE)&WS_VISIBLE)) ShowWindow(detail_,SW_SHOWNOACTIVATE);
    }
    else
    {
        SelectObject(dc,body); SetTextColor(dc,p.textPrimary);
        DrawTextW(dc,Wide(contents).c_str(),-1,&inner,DT_WORDBREAK|DT_NOPREFIX|DT_EDITCONTROL);
    }
}

void PageView::Paint(HDC dc, RECT content, RECT back, UINT dpi, const ui::Palette& p,
    HFONT heading, HFONT label, HFONT body)
{
    hits_.clear();
    const int saved = SaveDC(dc);
    SetBkMode(dc,TRANSPARENT);
    const auto dp = [dpi](int v){ return MulDiv(v,dpi,96); };
    const auto color = [&](Level level){
        if (level == Normal) return p.light ? RGB(21,112,74) : RGB(103,211,161);
        if (level == Review) return p.light ? RGB(154,85,6) : RGB(255,189,100);
        if (level == Urgent) return p.light ? RGB(177,30,52) : RGB(255,136,141);
        return p.textSecondary;
    };
    const auto text = [&](RECT rect, const std::wstring& s, HFONT font, COLORREF ink, UINT align = DT_LEFT){
        SelectObject(dc,font); SetTextColor(dc,ink);
        DrawTextW(dc,s.c_str(),-1,&rect,align|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
    };
    const auto button = [&](RECT rect, const wchar_t* name, std::function<void()> fn, bool primary = false) {
        ui::ButtonOptions options;
        if (primary) options.role = ui::ButtonRole::Primary;
        ui::PaintButton(dc,rect,name,body,dpi,p,{PtInRect(&rect,hover_)!=FALSE},options);
        hits_.push_back({rect,std::move(fn)});
    };
    const int left = back.left, top = (back.top+back.bottom-dp(34))/2;
    const int right = content.right - (section_==Access || IsCollection() || section_==PendingReview ? left-content.left : dp(42));
    const int bottom = content.bottom - dp(33);
    int x = right;
    auto tool = [&](const wchar_t* name, int width, std::function<void()> fn, bool primary=false) {
        button({x-dp(width),top,x,top+dp(35)},name,std::move(fn),primary);
        x -= dp(width+8);
    };
    if (section_ == Overview && prompt_==Prompt::None)
    {
        tool(L"Settings",100,[this]{Open(Preferences);});
        x-=dp(44);
    }
    else if (section_ != Preferences && (!selected_ || IsCollection()) && prompt_==Prompt::None)
        tool(L"Refresh",94,[this]{monitor.Send({section_==Connections ? Action::Connections :
            section_==Devices ? Action::Discover : Action::Refresh});});
    if (IsCollection()) tool(L"View coverage",132,[this]{Open(Coverage);});
    if (IsCheckPage() && !selected_ && prompt_==Prompt::None)
    {
        if (section_==Coverage) tool(L"Security settings",150,[this]{Open(Preferences);});
        else tool(filter_?L"Show all":L"Needs review",134,[this]{filter_=!filter_;offset_=0;Redraw();},filter_);
        tool(searching_?L"Close search":L"Search",searching_?112:90,[this]{
            if (searching_) { HideInput();offset_=0;Redraw(); }
            else Edit(false);
        });
    }
    if (section_==Access && prompt_==Prompt::None)
    {
        tool(L"Export history",128,[this]{prompt_=Prompt::Export;Redraw();});
        if (data_->helperNeedsUpdate)
            tool(L"Update helper",136,[this]{prompt_=Prompt::Repair;Redraw();});
    }
    if (section_==PendingReview && !selected_ && prompt_==Prompt::None && confirmReview_.empty())
    {
        tool(L"View coverage",136,[this]{Open(Coverage);});
        tool(inboxActivity_?L"Review inbox":L"Activity",126,[this]{
            HideInput();
            inboxActivity_=!inboxActivity_;
            offset_=inboxFilter_=0;
            Redraw();
        });
    }
    text({back.right+dp(18),top-dp(4),x,top+dp(38)},section_==PendingReview && inboxActivity_?
        L"System activity":titles[section_==Connections?Devices:section_],heading,p.textPrimary);
    auto panel = [&](RECT r){
        RectFill(dc,r,p.border,dp(16)); InflateRect(&r,-1,-1);
        RectFill(dc,r,ui::BlendColor(p.inputBackground,p.pageBackground,30),dp(16));
    };
    int y = top + dp(52);
    if (prompt_!=Prompt::None)
    {
        const int width=std::min(right-left,dp(670)), height=std::min(bottom-y,dp(276));
        const int l=left+(right-left-width)/2, t=y+(bottom-y-height)/2;
        const int a=l+dp(24), b=l+width-dp(24), base=t+height-dp(22);
        panel({l,t,l+width,t+height});
        if (section_==Access)
        {
            if (input_) ShowWindow(input_,SW_HIDE);
            if (detail_) ShowWindow(detail_,SW_HIDE);
        }
        if (prompt_==Prompt::Export || prompt_==Prompt::ReviewAccess)
        {
            const bool exporting=prompt_==Prompt::Export;
            text({a,t+dp(17),b,t+dp(55)},exporting?L"Export all security history?":L"Review all access alerts?",heading,p.textPrimary);
            RECT description{a,t+dp(65),b,base-dp(46)};
            SelectObject(dc,body); SetTextColor(dc,p.textSecondary);
            DrawTextW(dc,exporting?
                L"The unencrypted JSON file includes every section and date. It may contain account names, IP addresses and other private details.":
                L"This marks all login and access alerts as reviewed, including those outside the current filters. Your records stay in history.",
                -1,&description,DT_WORDBREAK|DT_NOPREFIX);
            button({b-dp(310),base-dp(38),b-dp(160),base},L"Cancel",[this]{DismissPrompt();});
            button({b-dp(150),base-dp(38),b,base},exporting?L"Export\u2026":L"Review all",[this,exporting]{
                DismissPrompt();
                if (exporting) ExportHistory();
                else monitor.Send({Action::ReviewAll,std::to_string(Access)});
            },true);
            RestoreDC(dc,saved); return;
        }
        if (prompt_==Prompt::Clear)
        {
            text({a,t+dp(17),b,t+dp(55)},L"Clear local history?",heading,color(Urgent));
            RECT description{a,t+dp(65),b,base-dp(46)};
            SelectObject(dc,body); SetTextColor(dc,p.textSecondary);
            DrawTextW(dc,L"This permanently removes saved events, away reports, device names and recognitions. "
                L"Preferences, startup baselines, Windows logs and exported files will stay intact.",-1,&description,DT_WORDBREAK|DT_NOPREFIX);
            button({b-dp(290),base-dp(38),b-dp(170),base},L"Cancel",[this]{DismissPrompt();});
            RECT clear{b-dp(158),base-dp(38),b,base};
            ui::PaintButton(dc,clear,L"Clear history",body,dpi,p,{PtInRect(&clear,hover_)!=FALSE},{ui::ButtonRole::Danger});
            hits_.push_back({clear,[this]{monitor.Send({Action::ClearHistory});DismissPrompt();}});
            RestoreDC(dc,saved);
            return;
        }
        const bool result=prompt_==Prompt::Result, progress=prompt_==Prompt::Progress;
        const bool remove=prompt_==Prompt::Remove, repair=prompt_==Prompt::Repair;
        const bool update=repair && data_->helperNeedsUpdate;
        const wchar_t* title=result ? (setupFailed_?L"Setup incomplete":L"Monitoring updated") :
            progress ? L"Updating enhanced monitoring\u2026" : remove ? L"Remove enhanced monitoring?" :
            update ? L"Update the monitoring helper?" : repair ? L"Repair enhanced monitoring?" : L"Enable enhanced monitoring?";
        text({a,t+dp(17),b,t+dp(55)},title,heading,result&&setupFailed_?color(Review):p.textPrimary);
        const std::wstring message=result ? setupMessage_ : progress ?
            L"Waiting for Windows to finish. You can keep using the other tools." : remove ?
            L"Administrator approval will stop and remove the Windows service and its log access. Some sign-in attempts may no longer be visible. Your saved history will stay on this PC." :
            update ? L"Administrator approval replaces the installed helper with the bundled version. It reads all failed Windows logon types, including network and service attempts, using the existing Event Log Readers permission. Your local history stays intact." :
            L"Windows can restrict access to failed sign-ins and other security events.\n\n"
            L"One administrator approval sets up a service with Event Log Readers access. It starts with Windows and monitors selected events even when the app is closed. Data stays on this PC. You can remove the service in Security settings.";
        RECT description{a,t+dp(65),b,base-dp(46)};
        SelectObject(dc,body); SetTextColor(dc,p.textSecondary);
        DrawTextW(dc,message.c_str(),-1,&description,DT_WORDBREAK|DT_NOPREFIX);
        if (!progress)
        {
            button({b-dp(385),base-dp(38),b-dp(175),base},result?L"Close":remove||repair?L"Cancel":L"Use limited monitoring",
                [this]{DismissPrompt();});
            button({b-dp(165),base-dp(38),b,base},result?L"View coverage":remove?L"Remove":update?L"Update":repair?L"Repair":L"Enable",
                [this,result]{if (result) Open(Coverage); else BeginSetup();},true);
        }
        RestoreDC(dc,saved);
        return;
    }
    if (section_ == Overview)
    {
        maximum_=offset_=0;
        PaintOverview(dc,content,back,dpi,p,label,body);
        RestoreDC(dc,saved);
        return;
    }

    if (section_==Preferences)
    {
        if (data_->busy && data_->rows.empty())
        {
            text({left,y,right,y+dp(64)},L"Loading security preferences\u2026",body,p.textSecondary,DT_CENTER);
            RestoreDC(dc,saved);return;
        }
        PaintSettings(dc,{left,y,right,bottom},dpi,p);
        RestoreDC(dc,saved); return;
    }
    if (section_==Access)
    {
        PaintTimeline(dc,{left,y,right,bottom},dpi,p,body);
        RestoreDC(dc,saved); return;
    }
    if (IsCollection())
    {
        PaintCollection(dc,{left,y,right,bottom},dpi,p,body);
        RestoreDC(dc,saved); return;
    }
    if (section_==PendingReview && !selected_)
    {
        const auto& groups=inboxActivity_?data_->activityEntries:data_->reviewEntries;
        paint::Font glyph(dp(19),FW_NORMAL,L"Segoe MDL2 Assets");
        std::vector<size_t> visible;
        size_t eligible=0;
        for (size_t i=0;i<groups.size();++i)
        {
            const auto& g=groups[i];
            const int category=g.source==Access?1:g.source==Startup?2:g.source==Devices?4:3;
            if (inboxFilter_ && inboxFilter_!=category) continue;
            if (!search_.empty())
            {
                auto matches=[&](const Row& row){
                    return Fold(Wide(row.key+" "+row.title+" "+row.summary+" "+row.detail+" "+ReviewReason(g.source,row))
                        +L" "+titles[g.source]).find(search_)!=std::wstring::npos;
                };
                if (!matches(g.row) && std::none_of(g.related.begin(),g.related.end(),matches)) continue;
            }
            visible.push_back(i);
            if (g.source!=Protection && g.row.level==Review) eligible+=1+g.related.size();
        }
        const bool confirming=!confirmReview_.empty();
        const auto count=std::to_wstring(groups.size())+(inboxActivity_?L" groups":L" pending");
        if (!confirming)
        {
            text({left,y,left+dp(196),y+dp(36)},count+(visible.size()==groups.size()?L"":L"  \u00b7  "+
                std::to_wstring(visible.size())+L" shown"),label,p.textPrimary);
            if (searching_) PaintInput(dc,{left+dp(205),y,right-dp(112),y+dp(36)},body,dpi,p);
            button({right-dp(102),y,right,y+dp(36)},searching_?L"Close":L"Search",[this]{
                if (searching_) { HideInput(); offset_=0; Redraw(); } else Edit(false);
            });
        }
        else
        {
            if (input_) ShowWindow(input_,SW_HIDE);
            auto countText=std::to_wstring(confirmReview_.size());
            text({left,y,right-dp(246),y+dp(36)},L"Mark "+countText+(confirmReview_.size()==1?L" record":L" records")+
                L" reviewed? Critical alerts and checks stay open.",body,p.textPrimary);
            button({right-dp(230),y,right-dp(140),y+dp(36)},L"Cancel",[this]{confirmReview_.clear(); Redraw();});
            button({right-dp(130),y,right,y+dp(36)},L"Confirm",[this]{
                Command command{Action::ReviewGroup};
                command.records=std::move(confirmReview_);
                monitor.Send(std::move(command));
                confirmReview_.clear();
                Redraw();
            },true);
        }
        y+=dp(44);
        int tabX=left,category=0;
        for (auto name : {L"All",L"Access",L"Startup",L"System",L"Network"})
        {
            const int w=dp(category?94:58);
            RECT tab{tabX,y,tabX+w,y+dp(34)};
            const bool active=category==inboxFilter_;
            if (active || PtInRect(&tab,hover_)) RectFill(dc,tab,active?p.border:p.buttonHover,dp(22));
            text(tab,name,label,active?p.textPrimary:p.textSecondary,DT_CENTER);
            if (!confirming) hits_.push_back({tab,[this,category]{inboxFilter_=category; offset_=0; Redraw();}});
            tabX+=w+dp(4);
            ++category;
        }
        if (eligible && !confirming && !inboxActivity_)
            button({right-dp(182),y,right,y+dp(35)},L"Review filtered\u2026",[this,view=data_,visible]{
                for (auto index : visible)
                {
                    const auto& g=view->reviewEntries[index];
                    if (g.source==Protection || g.row.level!=Review) continue;
                    confirmReview_.push_back(g.row);
                    confirmReview_.insert(confirmReview_.end(),g.related.begin(),g.related.end());
                }
                Redraw();
            });
        y+=dp(46);
        timelineRepaint_={left,y,right+dp(22),bottom};
        step_=dp(70);
        settingsPage_=std::max(step_,bottom-y-step_);
        maximum_=std::max(0,static_cast<int>(visible.size())*step_-(bottom-y));
        offset_=std::clamp(offset_,0,maximum_);
        if (visible.empty())
            text({left,y,right,y+dp(82)},groups.empty()?L"Nothing pending. Activity is still available in each section.":
                L"No matching items.",body,p.textSecondary,DT_CENTER);
        auto clip=SaveDC(dc);
        IntersectClipRect(dc,left,y,right,bottom);
        for (int i=offset_/step_;i<static_cast<int>(visible.size());++i)
        {
            const int topRow=y+i*step_-offset_;
            if (topRow>=bottom) break;
            const auto index=visible[i];
            const auto& g=groups[index];
            const auto& row=g.row;
            RECT r{left,topRow,right,topRow+dp(64)};
            RectFill(dc,r,PtInRect(&r,hover_)?p.buttonHover:ui::BlendColor(p.inputBackground,p.pageBackground,35),dp(16));
            const auto ink=row.level>=Review?color(row.level):p.textSecondary;
            const int line=topRow+dp(32);
            const int start=left+dp(144),end=right-dp(222);
            const auto icon=row.level==Urgent || row.activity=="failure"?L"\uE7BA":
                row.activity=="gap"?L"\uE7E8":row.activity=="remote"?L"\uE8AF":
                g.source==Access?L"\uE77B":g.source==Devices?L"\uE839":
                row.correlation.find("update/")==0?L"\uE895":row.key.find("Scheduled tasks/")==0?L"\uE823":
                g.source==Startup?L"\uE713":L"\uEA18";
            text({left+dp(9),topRow,left+dp(45),r.bottom},icon,glyph.value,ink,DT_CENTER);
            const auto categoryLabel=g.source==Startup?L"Startup":g.source==Access?L"Access":
                g.source==Devices?L"Network":row.activity=="gap"?L"Coverage":L"System";
            text({left+dp(50),topRow,start,row.level==Urgent?line:r.bottom},categoryLabel,body,p.textSecondary);
            if (row.level==Urgent) text({left+dp(50),line-dp(3),start,r.bottom},L"Critical",label,ink);
            auto title=row.title;
            if (row.correlation.find("task-cycle/")==0) title="Temporary task   "+title.substr(title.find("   ")+3);
            if (row.correlation.find("update/")==0)
            {
                auto name=title.find("   ");
                title="Updated   "+title.substr(name==Text::npos?0:name+3);
            }
            text({start,topRow+dp(3),end,line},Wide(title),label,p.textPrimary);
            text({start,line-dp(3),end,topRow+dp(58)},Wide(ReviewReason(g.source,row)),body,p.textSecondary);
            const auto total=g.related.size()+1;
            auto stamp=row.when?Wide(Stamp(row.when)):L"Current check";
            if (total>1) text({end,topRow,right-dp(44),line},std::to_wstring(total)+L" records",label,p.textPrimary,DT_RIGHT);
            text({end,total>1?line-dp(4):topRow,right-dp(44),topRow+dp(61)},stamp,body,p.textSecondary,DT_RIGHT);
            text({right-dp(36),topRow,right-dp(8),r.bottom},L"\u203A",label,p.textSecondary,DT_CENTER);
            r.top=std::max<LONG>(r.top,y);
            r.bottom=std::min<LONG>(r.bottom,bottom);
            if (!confirming) hits_.push_back({r,[this,view=data_,index]{
                const auto& chosen=(inboxActivity_?view->activityEntries:view->reviewEntries)[index];
                reviewSource_=chosen.source;
                inboxGroup_={chosen.row};
                inboxGroup_.insert(inboxGroup_.end(),chosen.related.begin(),chosen.related.end());
                member_=0;
                selected_=chosen.row;
                if (input_ && searching_) { ShowWindow(input_,SW_HIDE); SetFocus(window_); }
                Redraw();
            }});
        }
        RestoreDC(dc,clip);
        PaintScrollBar(dc,{left,y,right,bottom},dpi,p.textSecondary);
        RestoreDC(dc,saved);
        return;
    }
    if (!IsCheckPage() || selected_)
    {
        text({left,y,right,y+dp(25)},section_==PendingReview?titles[reviewSource_]:hints[section_],body,p.textSecondary);
        y+=dp(37);
    }
    auto input = [&](int end){
        PaintInput(dc,{left,y,end,y+dp(36)},body,dpi,p);
    };
    if (IsCheckPage() && !selected_)
    {
        if (searching_) { input(right);y+=dp(48); }
        PaintChecks(dc,{left,y,right,bottom},dpi,p);
        RestoreDC(dc,saved);
        return;
    }
    if (selected_)
    {
        auto& row=*selected_;
        x=right;
        if (section_==PendingReview)
        {
            button({x-dp(134),y,x,y+dp(36)},L"Open section",[this]{Open(reviewSource_);});
            x-=dp(144);
            if (!inboxActivity_ && reviewSource_!=Protection)
            {
                button({x-dp(150),y,x,y+dp(36)},L"Mark reviewed",[this]{
                    monitor.Send({Action::ReviewOne,selected_->key,selected_->detail,selected_->when});
                    Back();
                },true);
                x-=dp(160);
            }
            if (!inboxActivity_ && inboxGroup_.size()>1)
            {
                button({x-dp(154),y,x,y+dp(36)},L"Review group",[this]{
                    Command command{Action::ReviewGroup};
                    command.records=std::move(inboxGroup_);
                    monitor.Send(std::move(command));
                    Back();
                });
                x-=dp(164);
            }
        }
        if (section_==Protection && row.key=="updates")
        {
            button({x-dp(188),y,x,y+dp(36)},L"Check local catalog",[this]{
                selected_->summary="Checking cached update metadata...";
                monitor.Send({Action::Updates});
                Redraw();
            });
            x-=dp(198);
        }
        if (section_==PendingReview && row.level==Review && (reviewSource_==Startup || reviewSource_==Devices))
        {
            button({x-dp(152),y,x,y+dp(36)},L"Recognize",[this]{
                monitor.Send({Action::Recognize,selected_->key,selected_->detail,selected_->when}); Back();
            });
            x-=dp(162);
        }
        text({left,y,x,y+dp(36)},Wide(row.title),label,p.textPrimary);
        y+=dp(44);
        const bool grouped=section_==PendingReview && inboxGroup_.size()>1;
        if (grouped)
        {
            const auto position=std::to_wstring(member_+1)+L" of "+std::to_wstring(inboxGroup_.size());
            text({right-dp(230),y,right-dp(135),y+dp(28)},position,body,p.textSecondary,DT_CENTER);
            auto step=[this](int by){
                member_=(member_+inboxGroup_.size()+by)%inboxGroup_.size();
                selected_=inboxGroup_[member_];
                Redraw();
            };
            button({right-dp(133),y,right-dp(71),y+dp(30)},L"Prev",[step]{step(-1);});
            button({right-dp(65),y,right,y+dp(30)},L"Next",[step]{step(1);});
        }
        text({left,y,right-dp(grouped?240:0),y+dp(26)},Wide(row.summary),body,color(row.level));
        y+=dp(38);
        panel({left,y,right,bottom});
        RECT inner{left+dp(18),y+dp(12),right-dp(18),bottom-dp(12)};
        Text contents=(IsCheckPage() || section_==PendingReview)?row.title+"\n"+row.summary+"\n\n":Text{};
        if (section_==PendingReview || section_==Startup)
        {
            contents+=ReviewReason(section_==PendingReview?reviewSource_:section_,row)+"\n\n";
            if (grouped && !inboxActivity_) contents+="Mark reviewed applies to this record. Review group acknowledges all related records.\n\n";
            if (row.key.find("Services/")==0 && row.detail.find("\nChanged fields   Start mode\n")!=Text::npos)
                contents+="Recognize remembers this exact start mode change. Other changes still require review.\n\n";
        }
        if (section_==PendingReview && reviewSource_==Startup)
        {
            auto comparison=CompareFields(row);
            if (!comparison.empty()) contents+=comparison+"\nSource record\n";
        }
        contents+=row.detail;
        const auto task=data_->taskDetails.find(row.key);
        if (task!=data_->taskDetails.end() && row.activity=="startup")
            contents+="\n\nLast successful task inventory (may differ from this record)\n"+task->second;
        PaintDetailText(dc,inner,body,p,contents);
        RestoreDC(dc,saved);
        return;
    }

    RestoreDC(dc,saved);
}
}
