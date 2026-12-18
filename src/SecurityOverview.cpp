#include "SecurityPage.h"

#include <commctrl.h>
#include <gdiplus.h>
#include <algorithm>

namespace rex::security
{
OverviewLayout LayoutOverview(RECT content, RECT back, UINT dpi)
{
    const auto dp = [dpi](int n) { return MulDiv(n,dpi,96); };
    const int right = content.right - dp(42);
    const int height = content.bottom - back.bottom;
    const bool compact = height < dp(420);
    const int gap = dp(compact ? 12 : 16);
    const int width = std::min<int>(right - back.left,dp(1480));
    const int left = back.left + (right - back.left - width)/2;
    const int top = back.bottom + dp(compact ? 12 : 22);
    const int statusH = std::clamp(height/6,dp(compact ? 62 : 78),dp(104));
    const int footerH = dp(compact ? 36 : 50);
    const int gridTop = top + statusH + gap;
    const int cardH = std::min<int>(dp(220),(content.bottom - gridTop - gap - footerH)/2);
    const int cardW = (width - 2*gap)/3;
    const int edge = left + 3*cardW + 2*gap;
    OverviewLayout layout;
    const int toolTop=(back.top+back.bottom-dp(34))/2;
    layout.refresh = {right-dp(144),toolTop,right-dp(108),toolTop+dp(35)};
    layout.status = {left,top,edge,top+statusH};
    const int buttonRight = edge - dp(compact ? 16 : 22);
    const int buttonTop = top + (statusH - dp(36))/2;
    layout.review = {buttonRight-dp(164),buttonTop,buttonRight,buttonTop+dp(36)};
    const int coverageRight=layout.review.left-dp(10);
    layout.coverage = {coverageRight-dp(142),buttonTop,coverageRight,buttonTop+dp(36)};
    for (int i=0; i<static_cast<int>(layout.cards.size()); ++i)
    {
        const int x = left + (i%3)*(cardW+gap);
        const int y = gridTop + (i/3)*(cardH+gap);
        layout.cards[i] = {x,y,x+cardW,y+cardH};
    }
    const int end = layout.cards.back().bottom;
    layout.footer = {left,end,edge,end+footerH};
    return layout;
}

namespace
{
std::wstring Amount(int n, const wchar_t* one, const wchar_t* many)
{
    return std::to_wstring(n) + L" " + (n == 1 ? one : many);
}

const std::vector<Row>& Rows(const Snapshot& data, Section section)
{
    static const std::vector<Row> empty;
    auto found = data.rows.find(section);
    return found == data.rows.end() ? empty : found->second;
}

bool Missing(const Snapshot& data, const char* key)
{
    for (const auto& row : Rows(data,Coverage))
        if (row.key == key) return row.level != Normal;
    return false;
}

CardSummary DescribeCard(const Snapshot& data, Section section, int pending)
{
    const auto& rows = Rows(data,section);
    const auto level = data.urgent.count(section) ? Urgent : Review;
    if (!data.busy && !data.checked) return {L"Unavailable",L"Check monitoring coverage.",Info};
    if (data.busy && !data.checked && !pending && rows.empty()) return {L"Checking\u2026",L"Reading Windows sources.",Info};
    switch (section)
    {
    case Access:
        if (pending && data.failureIncidents == pending)
            return {Amount(data.failedAttempts,L"failed sign-in",L"failed sign-ins"),L"Review recorded attempts.",level};
        if (pending) return {Amount(pending,L"access alert",L"access alerts"),L"Review sign-ins and lockouts.",level};
        if (AccessCoverageLimited(data))
            return {L"Limited history",L"Only recorded sessions appear.",Review};
        return {L"No pending alerts",L"Sign-ins, locks and unlocks."};
    case Protection:
    {
        if (pending)
            return {Amount(pending,L"recommendation",L"recommendations"),L"Review your Windows settings.",level};
        if (rows.empty()) return {L"Unavailable",L"No protection data received."};
        const int unknown = static_cast<int>(std::count_if(rows.begin(),rows.end(),[](const Row& r) {
            return r.level == Info && (r.summary == "Unknown" || r.summary == "Unsupported" ||
                r.summary.find("Unavailable") == 0 || r.summary == "Access denied" || r.summary == "Offline check unavailable");
        }));
        if (unknown) return {L"Partial results",Amount(unknown,L"check unavailable.",L"checks unavailable."),Review};
        return {L"No issues flagged",L"Windows protection checks.",
            std::all_of(rows.begin(),rows.end(),[](const auto& r){return r.level==Normal;}) ? Normal : Info};
    }
    case Reports:
        if (rows.empty()) return {L"No reports yet",L"See activity when you return."};
        if (pending) return {Amount(pending,L"unread report",L"unread reports"),L"Includes unresolved incidents.",level};
        if (auto found=data.reports.find(rows.front().key);found!=data.reports.end())
        {
            const auto& recent=found->second;
            if (recent.pending) return {L"Unresolved activity",L"See incidents from your last absence.",Review};
            if (recent.limited || recent.uncertain) return {L"Partial history",L"Latest absence had limited coverage.",Review};
            return {recent.incidents?L"No pending incidents":L"No noteworthy activity",L"Latest absence   "+Wide(recent.duration)};
        }
        return {Amount(static_cast<int>(rows.size()),L"report",L"reports"),L"Latest   " + Wide(Stamp(rows.front().when))};
    case Startup:
        if (pending) return {Amount(pending,L"change to review",L"changes to review"),L"Review what starts with Windows.",level};
        for (const auto& source : Rows(data,Coverage))
            if (source.level != Normal && (source.key == "Scheduled tasks" || source.key == "Drivers" ||
                source.key == "Services" || source.key == "Service templates" || source.key == "WMI subscriptions" || source.key.find("Run") != Text::npos ||
                source.key.find("startup folder") != Text::npos))
                return {L"Partial coverage",L"Some startup sources are hidden.",Review};
        return {L"No pending changes",L"Startup apps, tasks and services."};
    case Tampering:
        if (pending) return {Amount(pending,L"event to review",L"events to review"),L"Audit and protection changes.",level};
        if (Missing(data,"Security audit") || Missing(data,"Defender events") || Missing(data,"Firewall events"))
            return {L"Partial history",L"Some logs are incomplete.",Review};
        return {L"No pending security alerts",L"Audit and protection changes."};
    case Devices:
        if (pending) return {Amount(pending,L"new device to review",L"new devices to review"),L"Unrecognized network neighbors.",level};
        if (data.policy.discovery==Discovery::Manual)
            return {L"Manual discovery",L"Refresh to check nearby devices."};
        if (Missing(data,"neighbors")) return {L"Discovery unavailable",L"View saved devices and PC ports.",Review};
        return {Amount(static_cast<int>(rows.size()),L"device seen",L"devices seen"),L"Local devices and PC connections."};
    default: return {};
    }
}
}

bool AccessCoverageLimited(const Snapshot& data)
{
    return !data.checked || data.helperNeedsUpdate || Missing(data,"Interactive authentication") ||
        Missing(data,"Security audit") || Missing(data,"session") || Missing(data,"Windows Hello failures") ||
        Missing(data,"Failed logons") || Missing(data,"Fingerprint logon failures") ||
        Missing(data,"System and power") || Missing(data,"storage");
}

OverviewSummary Summarize(const Snapshot& data)
{
    OverviewSummary result;
    for (size_t i=0; i<CardOrder.size(); ++i)
    {
        auto section = CardOrder[i];
        const auto found = data.attention.find(section);
        const int pending = found == data.attention.end() ? 0 : found->second;
        result.cards[i] = DescribeCard(data,section,pending);
        if (section != Reports && section != Protection && pending)
        {
            result.count += pending;
            result.attention = std::max(result.attention,result.cards[i].level);
        }
    }
    if (data.busy && !data.checked)
    {
        result.headline = L"Checking Windows sources\u2026";
        result.explanation = L"Results will appear as each check finishes.";
    }
    else if (!data.checked)
    {
        result.headline = L"Monitoring unavailable";
        result.explanation = L"Current activity is unavailable. Open coverage for details.";
        result.status = Urgent;
    }
    else if (data.limited)
    {
        result.headline = L"Limited coverage";
        result.explanation = data.helperNeedsUpdate ? L"Update the helper in Security settings to capture all failed logon types." :
            Missing(data,"Interactive authentication") || Missing(data,"Windows Hello failures") ||
            Missing(data,"Failed logons") || Missing(data,"Fingerprint logon failures") ?
            L"Sign-in records are incomplete. Some attempts may be missing." :
            L"Some Windows sources are unavailable. Activity may be missing.";
        result.status = Review;
    }
    else
    {
        result.headline = L"Monitoring active";
        result.explanation = L"Monitoring the available Windows sources.";
        result.status = Normal;
    }
    return result;
}

namespace
{
using namespace Gdiplus;
Color Ink(COLORREF c, BYTE alpha=255)
{
    return Color(alpha,GetRValue(c),GetGValue(c),GetBValue(c));
}

void Surface(HDC dc, RECT r, int radius, const ui::Palette& p, float hover)
{
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    const float l=r.left+0.5f, t=r.top+0.5f, x=r.right-0.5f, y=r.bottom-0.5f;
    const float d = 2.0f*radius;
    GraphicsPath path;
    path.AddArc(l,t,d,d,180.0f,90.0f);
    path.AddArc(x-d,t,d,d,270.0f,90.0f);
    path.AddArc(x-d,y-d,d,d,0.0f,90.0f);
    path.AddArc(l,y-d,d,d,90.0f,90.0f);
    path.CloseFigure();
    const auto base=ui::BlendColor(p.inputBackground,p.light ? RGB(255,255,255) : RGB(10,10,11),70);
    const auto fill=ui::BlendColor(base,p.textPrimary,static_cast<int>(hover*5));
    const auto border=ui::BlendColor(base,p.textPrimary,static_cast<int>((p.light?16:19)+hover*13));
    SolidBrush brush(Ink(fill,p.light ? 242 : 226));
    Pen pen(Ink(border),1.0f);
    g.FillPath(&brush,&path);
    g.DrawPath(&pen,&path);
}

// Draw all section symbols on the same 24-unit grid at the current DPI.
void Symbol(HDC dc, int x, int y, int size, Section section, COLORREF ink, Level status=Info)
{
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.TranslateTransform(static_cast<float>(x),static_cast<float>(y));
    g.ScaleTransform(size/24.0f,size/24.0f);
    Pen pen(Ink(ink),1.65f);
    pen.SetLineCap(LineCapRound,LineCapRound,DashCapRound);
    pen.SetLineJoin(LineJoinRound);
    auto line=[&](int x1,int y1,int x2,int y2){g.DrawLine(&pen,x1,y1,x2,y2);};
    switch (section)
    {
    case Access:
        g.DrawBezier(&pen,3,10,4,0,19,0,21,10);
        g.DrawBezier(&pen,3,14,3,12,3,12,3,10);
        g.DrawBezier(&pen,5,18,8,14,4,6,12,6);
        g.DrawBezier(&pen,12,6,20,6,16,14,20,17);
        g.DrawBezier(&pen,8,21,11,17,8,10,12,10);
        g.DrawBezier(&pen,12,10,15,10,13,17,17,20);
        g.DrawBezier(&pen,12,14,12,17,12,20,13,22);
        break;
    case Protection:
    case Tampering:
    case Overview:
    {
        GraphicsPath shield;
        shield.AddLine(12,2,21,6);
        shield.AddBezier(21,6,21,16,19,19,12,22);
        shield.AddBezier(12,22,5,19,3,16,3,6);
        shield.CloseFigure();
        g.DrawPath(&pen,&shield);
        if (section==Tampering || status==Review || status==Urgent)
        {
            line(12,8,12,13);
            SolidBrush dot(Ink(ink));
            g.FillEllipse(&dot,11,15,2,2);
        }
        else if (section==Protection || status==Normal)
        {
            line(8,12,11,15); line(11,15,16,9);
        }
        break;
    }
    case Reports:
        g.DrawEllipse(&pen,2,2,20,20);
        line(12,6,12,12); line(12,12,16,14);
        break;
    case Startup:
        g.DrawArc(&pen,3,3,18,18,308.0f,284.0f);
        line(12,2,12,11);
        break;
    case Devices:
        g.DrawEllipse(&pen,9,2,6,6);
        g.DrawEllipse(&pen,2,16,6,6);
        g.DrawEllipse(&pen,16,16,6,6);
        line(12,8,12,12); line(5,12,19,12); line(5,12,5,16); line(19,12,19,16);
        break;
    default: break;
    }
}

struct Font
{
    HFONT handle;
    explicit Font(int h, int weight=FW_SEMIBOLD, const wchar_t* family=L"Segoe UI")
        : handle(CreateFontW(-h,0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,family)) {}
    ~Font() { DeleteObject(handle); }
    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;
};
}

void PageView::RefreshTooltip(RECT rect)
{
    if (!window_ || EqualRect(&tooltipRect_,&rect)) return;
    if (!tooltip_)
    {
        tooltip_=CreateWindowExW(WS_EX_TOPMOST|WS_EX_NOACTIVATE,TOOLTIPS_CLASSW,nullptr,
            WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,
            window_,nullptr,GetModuleHandleW(nullptr),nullptr);
        if (!tooltip_) return;
        TOOLINFOW tool {sizeof(tool)};
        tool.hwnd=window_;
        tool.uId=1;
        tool.uFlags=TTF_SUBCLASS;
        tool.lpszText=const_cast<wchar_t*>(L"Refresh security checks");
        SendMessageW(tooltip_,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool));
    }
    tooltipRect_=rect;
    TOOLINFOW tool {sizeof(tool)};
    tool.hwnd=window_;
    tool.uId=1;
    tool.rect=rect;
    if (IsRectEmpty(&rect)) SendMessageW(tooltip_,TTM_POP,0,0);
    SendMessageW(tooltip_,TTM_NEWTOOLRECTW,0,reinterpret_cast<LPARAM>(&tool));
}

void PageView::AnimateHover()
{
    if (!window_ || !lastFrame_) return;
    const auto now=GetTickCount64();
    const auto elapsed=static_cast<float>(now-lastFrame_)/150.0f;
    lastFrame_=now;
    bool moving=false;
    if (section_==Preferences)
    {
        for (auto& item : switches_)
        {
            if (!item.animating) continue;
            item.position+=std::clamp(item.target-item.position,-elapsed,elapsed);
            item.animating=item.position!=item.target;
            moving |= item.animating;
            InvalidateRect(window_,&item.bounds,FALSE);
        }
    }
    else for (size_t i=0; i<layout_.cards.size(); ++i)
    {
        const auto& card=layout_.cards[i];
        const float target=PtInRect(&card,hover_) ? 1.0f : 0.0f;
        auto& current=hoverAmount_[i];
        if (current==target) continue;
        current+=std::clamp(target-current,-elapsed,elapsed);
        moving |= current!=target;
        InvalidateRect(window_,&card,FALSE);
    }
    if (!moving)
    {
        KillTimer(window_,HoverTimer);
        lastFrame_=0;
    }
}

void PageView::PaintOverview(HDC dc, RECT content, RECT back, UINT dpi, const ui::Palette& p,
    HFONT label, HFONT body)
{
    const auto dp=[dpi](int v){return MulDiv(v,dpi,96);};
    layout_=LayoutOverview(content,back,dpi);
    const auto& layout=layout_;
    const auto& panel=layout.status;
    const int width=layout.cards.front().right-layout.cards.front().left;
    const int height=layout.cards.front().bottom-layout.cards.front().top;
    const bool compact=height<dp(130);
    const bool narrow=width<dp(330);
    const int pad=dp(compact ? 14 : narrow ? 18 : 23);
    const int icon=dp(compact ? 21 : 24);
    const int fontSize=compact || narrow ? 19 : width<dp(410) ? 22 : 25;
    Font metric(dp(fontSize)), statusText(dp(compact ? 20 : 24));
    Font caption(dp(13),FW_NORMAL), glyph(dp(17),FW_NORMAL,L"Segoe MDL2 Assets");
    const int saved=SaveDC(dc);
    const auto tone=[&](Level level){
        if (level==Review) return p.light ? RGB(145,80,8) : RGB(235,182,104);
        if (level==Urgent) return p.light ? RGB(166,37,54) : RGB(246,130,137);
        if (level==Normal) return p.light ? RGB(25,110,76) : RGB(126,203,163);
        return p.textPrimary;
    };
    auto line=[&](int l,int r,int cy,int h,const std::wstring& value,HFONT font,COLORREF color,UINT align=DT_LEFT) {
        RECT rect{l,cy-h/2,r,cy-h/2+h};
        SelectObject(dc,font);
        SetTextColor(dc,color);
        DrawTextW(dc,value.c_str(),-1,&rect,DT_SINGLELINE|DT_NOPREFIX|DT_VCENTER|DT_END_ELLIPSIS|align);
    };
    auto button=[&](RECT r,const wchar_t* value,HFONT font,std::function<void()> click,bool enabled=true){
        ui::ControlState state;
        state.hovered=PtInRect(&r,hover_)!=FALSE;
        state.enabled=enabled;
        ui::PaintButton(dc,r,value,font,dpi,p,state);
        if (enabled) hits_.push_back({r,std::move(click)});
    };
    button(layout.refresh,L"\uE72C",glyph.handle,[this]{monitor.Send({Action::Refresh});},!data_->busy);
    RefreshTooltip(layout.refresh);
    Surface(dc,panel,dp(12),p,0);
    const int cy=(panel.top+panel.bottom)/2;
    const int emblem=dp(compact ? 29 : 35);
    const int start=panel.left+pad;
    const int labelLeft=start+emblem+dp(16);
    const int labelRight=layout.coverage.left-dp(narrow?15:25);
    Symbol(dc,start,cy-emblem/2,emblem,Overview,tone(summary_.status),summary_.status);
    line(labelLeft,labelRight,cy-dp(compact ? 11 : 13),dp(31),summary_.headline,
        statusText.handle,tone(summary_.status));
    line(labelLeft,labelRight,cy+dp(compact ? 12 : 15),dp(22),summary_.explanation,
        narrow || compact ? caption.handle : body,p.textSecondary);
    button(layout.coverage,L"View coverage",body,[this]{Open(Coverage);});
    if (summary_.count)
    {
        const auto action=L"Review "+Amount(summary_.count,L"item",L"items");
        button(layout.review,action.c_str(),label,[this]{Open(PendingReview);});
    }
    else if (data_->checked)
        button(layout.review,L"View activity",body,[this]{Open(PendingReview); inboxActivity_=true;});

    constexpr const wchar_t* names[] = {L"Login & access",L"System protection",L"Away reports",
        L"Startup & persistence",L"Security changes",L"Network monitor"};
    for (size_t i=0;i<CardOrder.size();++i)
    {
        const auto& rect=layout.cards[i];
        const auto& card=summary_.cards[i];
        hits_.push_back({rect,[this,i]{Open(CardOrder[i]);}});
        if (!RectVisible(dc,&rect)) continue;
        const float hover=lastFrame_ ? hoverAmount_[i] : (PtInRect(&rect,hover_) ? 1.0f : 0.0f);
        Surface(dc,rect,dp(12),p,hover);
        int l=rect.left+pad, r=rect.right-pad;
        const int titleY=rect.top+(compact ? height/4 : pad+icon/2);
        const int metricY=rect.top+(compact ? height/2+dp(3) : height*55/100);
        const int bodyY=compact ? rect.bottom-height/5 : metricY+dp(fontSize+7);
        Symbol(dc,l,titleY-icon/2,icon,CardOrder[i],p.textPrimary);
        line(l+icon+dp(10),r-dp(16),titleY,dp(27),names[i],narrow ? body : label,p.textPrimary);
        line(r-dp(16),r+dp(3),titleY,dp(26),L"\u203A",metric.handle,
            ui::BlendColor(p.textSecondary,p.textPrimary,static_cast<int>(hover*75)),DT_CENTER);
        line(l,r,metricY,dp(fontSize+9),card.metric,metric.handle,tone(card.level));
        line(l,r,bodyY,dp(22),card.description,narrow || compact ? caption.handle : body,p.textSecondary);
    }
    const auto footer=data_->busy ? std::wstring(L"Refreshing security checks\u2026") :
        data_->checked ? L"Last refreshed   " + Wide(Stamp(data_->checked)) : L"Waiting for a successful refresh";
    line(layout.footer.left,layout.footer.right,(layout.footer.top+layout.footer.bottom)/2,
        dp(22),footer,caption.handle,p.textSecondary,DT_CENTER);
    RestoreDC(dc,saved);
}
}
