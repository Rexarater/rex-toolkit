#include <winsock2.h>
#include <iphlpapi.h>
#include "Security.h"
#include "SecurityPage.h"
#include "SecurityHelper.h"
#include "SecurityEvents.h"
#include <gdiplus.h>
#include <iostream>
#include <chrono>
#include <fstream>
#include <psapi.h>
#include <nlohmann/json.hpp>
using namespace rex::security;

static bool PageChecks(bool preview=false)
{
    Gdiplus::GdiplusStartupInput start;
    ULONG_PTR token = 0;
    if (Gdiplus::GdiplusStartup(&token,&start,nullptr)!=Gdiplus::Ok) return false;
    HDC screen=GetDC(nullptr);
    HDC dc=CreateCompatibleDC(screen);
    auto bitmap=CreateCompatibleBitmap(screen,1840,1000);
    ReleaseDC(nullptr,screen);
    auto previous=SelectObject(dc,bitmap);
    HFONT body=static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    PageView page;
    auto state=std::make_shared<Snapshot>();
    state->checked=Now(); state->busy=false;
    state->rows[Access].push_back({"test","Workstation locked","Just now","Local session",Info,Now(),false,"lock"});
    state->rows[Protection].push_back({"av","Antivirus","Protected","",Normal});
    state->limited=true;
    state->rows[Coverage].push_back({"Interactive authentication","Sign-ins","Access denied","",Info});
    page.Update(state);
    const auto limited=Summarize(*state);
    bool ok=limited.status==Review && limited.count==0 && limited.cards[0].level==Review &&
        limited.cards[1].level==Normal && limited.explanation.find(L"Sign-in")!=std::wstring::npos;
    Snapshot incidents=*state;
    incidents.attention={{Access,3},{Protection,1},{Reports,1}};
    incidents.failedAttempts=incidents.failureIncidents=3;
    incidents.urgent.insert(Access);
    incidents.rows[Reports].push_back({"report","Test","Now","",Review});
    const auto flagged=Summarize(incidents);
    ok &= flagged.count==3 && flagged.attention==Urgent && flagged.status==Review &&
        flagged.cards[0].metric==L"3 failed sign-ins" && flagged.cards[0].level==Urgent &&
        flagged.cards[1].level==Review && flagged.cards[2].level==Review;
    Snapshot offline;
    ok &= Summarize(offline).status==Info;
    offline.busy=false;
    ok &= Summarize(offline).status==Urgent;
    DWORD before=0;
    for (int i=0;i<12;++i)
    {
        const int scale=1+i%2;
        const RECT content{0,0,920*scale,380*scale};
        const RECT back{42*scale,16*scale,170*scale,50*scale};
        const auto layout=LayoutOverview(content,back,96*scale);
        auto paint=[&]{
            page.Paint(dc,content,back,96*scale,{},body,body,body);
        };
        page.Open(); paint();
        constexpr Section expected[] = {Access,Protection,Reports,Startup,Tampering,Devices};
        const auto first=layout.cards.front();
        ok &= layout.status.bottom<first.top && layout.footer.bottom<=content.bottom;
        for (size_t n=0;n<layout.cards.size();++n)
        {
            auto r=layout.cards[n];
            ok &= r.right-r.left==first.right-first.left && r.bottom-r.top==first.bottom-first.top;
            ok &= r.left>=back.left && r.right<=content.right && r.bottom<=layout.footer.top;
            if (n%3) ok &= r.left>layout.cards[n-1].right && r.top==layout.cards[n-1].top;
            if (n>=3) ok &= r.top>layout.cards[n-3].bottom && r.left==layout.cards[n-3].left;
            ok &= page.Interactive({r.left+2,r.top+2}) && page.Interactive({r.right-2,r.bottom-2});
            page.Click({r.right-4,r.bottom-4});
            ok &= page.CurrentSection()==expected[n];
            ok &= page.Back();
            paint();
        }
        ok &= !page.Interactive({first.right+1,first.top+10});
        ok &= page.Interactive({layout.refresh.left+4,layout.refresh.top+4});
        page.Click({layout.coverage.left+4,layout.coverage.top+4});
        ok &= page.CurrentSection()==Coverage && page.Back();
        paint();
        page.Click({first.left+30,first.top+30}); paint();
        page.Click({100*scale,258*scale}); paint();
        ok &= page.Back() && !page.AtOverview() && page.Back() && page.AtOverview();
        for (auto s : {Preferences,Protection,Tampering,Startup,Devices,Reports,Coverage,Connections})
        {
            page.Open(s); paint(); page.Scroll(-1); paint();
        }
        if (i==2) before=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
    }
    ok &= GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)<=before+1;
    auto example=std::make_shared<Snapshot>();
    example->busy=false;
    example->helperInstalled=example->helperRunning=true;
    example->rows[Coverage]={
        {"Failed logons","Failed logons","Subscribed (helper)","Security event 4625",Normal},
        {"Windows Hello failures","Windows Hello failures","Subscribed","",Normal},
        {"Defender events","Defender events","Live / history incomplete (helper)","",Info},
        {"Machine 32-bit Run","Machine 32-bit Run","4 entries checked","",Normal},
        {"neighbors","Network neighbors","Passive discovery","",Normal},
        {"helper","Enhanced monitoring","Running","",Normal}
    };
    example->rows[Protection]={
        {"av","Antivirus","Protected","",Normal},
        {"real","Defender real-time protection","Enabled","",Normal},
        {"definitions","Defender intelligence","0 days old","",Info},
        {"firewall","Firewall","Protected","",Normal},
        {"boot","Secure Boot","Enabled","",Normal},
        {"tpm","Trusted Platform Module","Access denied","Details about this check",Info},
        {"disk","System drive encryption","Access denied","",Info},
        {"hvci","Memory integrity","Enabled","",Normal},
        {"uac","User Account Control","Enabled","",Normal},
        {"tamper","Defender tamper protection","Enabled","",Normal},
        {"updates","Windows security updates","Last search 0 days ago","",Info},
        {"rdp","Remote Desktop","Disabled","",Normal}
    };
    const auto covered=SummarizeChecks(*example,Coverage);
    const auto protectedPC=SummarizeChecks(*example,Protection);
    ok &= covered.level==Review && covered.groups.size()==5 && covered.groups[0].level==Normal &&
        covered.groups[1].status==L"History gap" && covered.groups[2].rows.size()==1;
    ok &= protectedPC.groups.size()==3 && protectedPC.groups[0].key=="unknown" &&
        protectedPC.groups[0].rows.size()==2 && protectedPC.groups[1].rows.size()==8;
    Snapshot restricted=*example;
    restricted.rows[Coverage][0].level=Info;
    restricted.rows[Coverage][0].summary="Access denied";
    restricted.rows[Coverage].push_back({"new","Another source","Unavailable","",Info});
    restricted.rows[Protection].push_back({"issue","Firewall","Disabled","",Review});
    auto gaps=SummarizeChecks(restricted,Coverage);
    size_t count=0;
    for (const auto& g : gaps.groups) count+=g.rows.size();
    ok &= count==restricted.rows[Coverage].size() && gaps.title.find(L"missing")!=std::wstring::npos &&
        SummarizeChecks(restricted,Protection).groups.front().key=="review" &&
        SummarizeChecks(offline,Coverage).level!=Normal;
    {
        PageView preferences;
        preferences.Update(state);
        preferences.Open(Preferences);
        bool tested=false;
        preferences.testNotification=[&]{tested=true;return true;};
        const RECT viewport{42,68,1158,927};
        const auto layout=LayoutSettings(viewport,96,0);
        auto draw=[&]{preferences.Paint(dc,{0,0,1200,960},{42,16,170,50},96,{},body,body,body);};
        draw();
        ok &= !layout.stacked && layout.maximum==0 && layout.history.bottom==layout.notifications.bottom;
        auto click=[&](const RECT& r,int dx,int dy){
            POINT point{r.left+dx,r.top+dy};
            ok &= preferences.Interactive(point);
            preferences.Click(point);
        };
        click(layout.notifications,60,80);
        click(layout.notifications,60,142);
        preferences.Update(state); // The worker may still be publishing an earlier scan.
        ok &= !preferences.PreferencesValue().Notify(Failures) && !preferences.PreferencesValue().Notify(Remote);
        click(layout.notifications,60,450);
        click(layout.notifications,60,520);
        click(layout.network,490,76);
        click(layout.authentication,490,100);
        click(layout.authentication,500,145);
        click(layout.history,480,80);
        const auto edited=preferences.PreferencesValue();
        ok &= tested && edited.gaming && edited.discovery==Discovery::Manual &&
            edited.threshold==10 && edited.minutes==15 && edited.days==90;
        draw();
        click(layout.history,470,180);
        draw();
        ok &= preferences.Back() && preferences.CurrentSection()==Preferences;
        draw();
        click(layout.footer,1000,30);
        ok &= preferences.PreferencesValue().days==30 && preferences.PreferencesValue().threshold==3 &&
            preferences.PreferencesValue().Notify(Failures) && !preferences.PreferencesValue().gaming;
        for (int scale : {1,2})
        {
            RECT narrow{42*scale,68*scale,878*scale,347*scale};
            auto stack=LayoutSettings(narrow,96*scale,0);
            ok &= stack.stacked && stack.maximum>0 && stack.notifications.top>stack.authentication.bottom;
            stack=LayoutSettings(narrow,96*scale,stack.maximum);
            ok &= stack.footer.bottom==narrow.bottom && stack.network.bottom<stack.history.top;
        }
        if (!ok) std::cerr<<"Settings control or layout check failed\n";
    }
    if (preview)
    {
        const CLSID png{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0x00,0x00,0xf8,0x1e,0xf3,0x2e}};
        Model previewModel;
        const Time now=Now();
        previewModel.Record(Access,{"unlock","Workstation unlocked",Stamp(now-86400),"Local session",Info,now-86400},"unlock");
        previewModel.Record(Access,{"boot","Event Log started / possible startup",Stamp(now-1100),"System",Info,now-1100},"boot");
        for (int record : {1,2})
            previewModel.Record(Access,{"Security/"+std::to_string(record),"Interactive sign-in",Stamp(now-900),
                "Security   /   Event 4624\nOrigin   Interactive\nAccount   Taylor",Review,now-900},"login");
        previewModel.Record(Access,{"failure","Failed interactive sign-in",Stamp(now),
            "Incorrect password\nOrigin   Interactive\nAccount   Taylor",Review,now},"failure");
        previewModel.Record(Startup,{"task","Added   Backup reminder",Stamp(now-300),"Scheduled tasks",Review,now-300},"startup");
        previewModel.Record(Tampering,{"change","Firewall rule changed",Stamp(now-600),"Firewall events",Review,now-600},"change");
        previewModel.Record(Tampering,{"gap","Monitoring resumed after app restart",Stamp(now-380),"The desktop app was closed for 5 minutes.",Info,now-380},"gap");
        previewModel.baseline["Services"]["example"]={"Backup service","C:\\Program Files\\Example\\Backup.exe","Automatic"};
        previewModel.Record(Reports,{"report/"+std::to_string(now-950),"Earlier report","","Coverage gap",Review,now},"report");
        previewModel.Record(Reports,{"report/"+std::to_string(now-90000),"Earlier report","","",Info,now-86400},"report");
        previewModel.ObserveDevices({{"home",{"192.168.1.1","02-AA-00-00-00-01","","Home router"}}},now-900);
        previewModel.ObserveDevices({{"other",{"192.168.1.2","02-AA-00-00-00-02"}}},now-20);
        previewModel.Populate(*example);
        example->connectionsChecked=now;
        example->rows[Connections]={{"sample","Example browser","5 established TCP   /   1 listening   /   2 UDP endpoints","",Info,now}};
        example->rows[Connections][0].active=5;
        example->rows[Connections][0].listeners=1;
        example->rows[Connections][0].udp=2;
        example->checked=now;
        example->limited=true;
        for (const auto section : {Preferences,Coverage,Protection,Overview,PendingReview,Access,Startup,Reports,Tampering,Devices,Connections})
        for (const int width : {1200,920})
        for (int variant=0;variant<((section==Startup || section==Tampering || section==Reports || section==Devices)?2:1);++variant)
        {
            PageView previewPage;
            previewPage.Update(example);
            previewPage.Open(section);
            const int height=section==Preferences || section==Access?900:640;
            RECT canvas{0,0,width,height};
            FillRect(dc,&canvas,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            HFONT title=CreateFontW(-24,0,0,0,FW_SEMIBOLD,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
            HFONT normal=CreateFontW(-15,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
            RECT back{42,10,186,56};
            rex::ui::PaintButton(dc,back,L"\u2039   Back",normal,96,{},{},{});
            previewPage.Paint(dc,canvas,back,96,{},title,normal,normal);
            if (variant)
            {
                previewPage.Click(section==Reports || section==Devices?POINT{110,260}:POINT{260,165});
                FillRect(dc,&canvas,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
                rex::ui::PaintButton(dc,back,L"\u2039   Back",normal,96,{},{},{});
                previewPage.Paint(dc,canvas,back,96,{},title,normal,normal);
            }
            DeleteObject(normal);
            DeleteObject(title);
            Gdiplus::Bitmap frame(width,height,PixelFormat24bppRGB);
            Gdiplus::Graphics graphics(&frame);
            auto target=graphics.GetHDC();
            BitBlt(target,0,0,width,height,dc,0,0,SRCCOPY);
            graphics.ReleaseHDC(target);
            const std::wstring name=section==Preferences?L"settings":section==Coverage?L"coverage":
                section==Startup?L"startup":section==Reports?L"away":section==Tampering?L"changes":section==Devices?L"devices":
                section==Connections?L"connections":section==Overview?L"security-overview":section==PendingReview?L"security-review":section==Access?L"access":L"protection";
            ok &= frame.Save((name+(variant?L"-detail":L"")+(width==1200?L"-wide.png":L"-narrow.png")).c_str(),&png)==Gdiplus::Ok;
        }
    }
    HWND parent=CreateWindowExW(0,L"STATIC",L"",WS_POPUP,0,0,920,500,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    page.CreateControls(parent);
    state->rows[Startup].push_back({"item","Scheduled task","Changed","Previous\nC:\\Example\r\nCurrent\nAbsent",Review});
    page.Open(Startup);
    auto paintDetail=[&]{page.Paint(dc,{0,0,920,500},{42,16,170,50},96,{},body,body,body);};
    page.Open(); paintDetail();
    // Only inspect the offer. Never approve, persist a choice or invoke UAC.
    ok &= !page.Interactive({800,30}) && page.Interactive({695,365});
    page.HideInput();
    page.Open(); paintDetail();
    ok &= page.Interactive({800,30});
    page.Open(Startup);
    paintDetail();
    page.Click({100,258});
    paintDetail();
    if (!ok) std::cerr<<"Preexisting page layout check failed\n";
    HWND detail=FindWindowExW(parent,nullptr,L"EDIT",nullptr);
    if (!(GetWindowLongW(detail,GWL_STYLE)&ES_MULTILINE)) detail=FindWindowExW(parent,detail,L"EDIT",nullptr);
    wchar_t value[256]{};
    GetWindowTextW(detail,value,256);
    ok &= std::wstring(value).find(L"Previous\r\nC:\\Example\r\nCurrent\r\nAbsent")!=std::wstring::npos;
    const auto style=GetWindowLongW(detail,GWL_STYLE);
    ok &= detail && (style&ES_READONLY) && (style&ES_MULTILINE) && (style&WS_VISIBLE);
    SendMessageW(detail,EM_SETSEL,10,20);
    paintDetail();
    ok &= SendMessageW(detail,EM_GETSEL,0,0)==MAKELONG(10,20);
    if (!ok) std::wcerr<<L"Detail selection failed, style "<<style<<L", selection "<<SendMessageW(detail,EM_GETSEL,0,0)<<L", text "<<value<<L"\n";
    ok &= page.Key(detail,VK_ESCAPE) && !(GetWindowLongW(detail,GWL_STYLE)&WS_VISIBLE);
    {
        Model sample;
        auto view=std::make_shared<Snapshot>();
        const auto now=Now();
        for (int i=0;i<80;++i)
            sample.baseline["Services"][std::to_string(i)]={"Sample "+std::to_string(i),"C:\\Service.exe","Manual"};
        sample.Record(Tampering,{"stop","Closed normally","","Session ended",Info,now-20},"health");
        sample.Record(Reports,{"report/"+std::to_string(now-60),"Prior summary","","",Info,now},"report");
        sample.Populate(*view);
        view->checked=now; view->busy=false;
        page.Update(view); page.Open(Startup); paintDetail();
        ok &= !page.Interactive({100,260});
        page.Click({260,165}); paintDetail();
        ok &= page.Interactive({100,260});
        page.Scroll(-WHEEL_DELTA,false); paintDetail();
        page.Click({100,260}); paintDetail();
        GetWindowTextW(detail,value,256);
        ok &= std::wstring(value).find(L"Sample 1")!=std::wstring::npos && page.Back();
        paintDetail(); page.Click({100,260}); paintDetail();
        GetWindowTextW(detail,value,256);
        ok &= std::wstring(value).find(L"Sample 1")!=std::wstring::npos && page.Back();
        page.Open(Tampering); paintDetail();
        ok &= !page.Interactive({130,289});
        page.Click({250,163}); paintDetail();
        ok &= page.Interactive({130,289});
        page.Open(Reports); paintDetail(); page.Click({120,262}); paintDetail();
        ok &= page.Back() && page.CurrentSection()==Reports;
        page.Open(Devices); paintDetail(); page.Click({805,167}); paintDetail();
        ok &= page.Back() && page.CurrentSection()==Devices;
        if (!ok) std::cerr<<"Security section tabs, inline entries, discovery confirmation or scroll restoration failed\n";
    }
    page.Update(example);
    page.Open(Coverage); paintDetail();
    page.Click({120,200}); paintDetail();
    page.Click({120,260}); paintDetail();
    GetWindowTextW(detail,value,256);
    ok &= std::wstring(value).find(L"Security event 4625")!=std::wstring::npos && page.Back();
    paintDetail();
    ok &= page.CurrentSection()==Coverage && page.Interactive({120,260});
    page.Open(Protection); paintDetail();
    page.Click({120,260}); paintDetail();
    GetWindowTextW(detail,value,256);
    ok &= std::wstring(value).find(L"Trusted Platform Module\r\nAccess denied")!=std::wstring::npos && page.Back();
    page.Open(Coverage); paintDetail();
    page.Click({570,31}); paintDetail();
    auto input=FindWindowExW(parent,nullptr,L"EDIT",nullptr);
    if (input==detail) input=FindWindowExW(parent,input,L"EDIT",nullptr);
    SetWindowTextW(input,L"4625");
    page.InputChanged(input); paintDetail();
    page.Click({120,310}); paintDetail();
    ok &= (GetWindowLongW(detail,GWL_STYLE)&WS_VISIBLE) && page.Back();
    paintDetail();
    GetWindowTextW(input,value,256);
    ok &= std::wstring(value)==L"4625" && page.Back() && page.CurrentSection()==Coverage;
    {
        auto timeline=std::make_shared<Snapshot>();
        Model sessions;
        const Time now=Now();
        for (int n=0;n<10;++n)
            sessions.Record(Access,{"lock"+std::to_string(n),"Workstation locked","","Session",Info,now-100+n},"lock");
        for (int n : {1,2})
            sessions.Record(Access,{"Security/"+std::to_string(n),"Interactive sign-in","Windows history",
                "Security   /   Event 4624\nAccount   Taylor",Review,now},"login");
        sessions.Populate(*timeline);
        page.Update(timeline);
        page.Open(Access);
        paintDetail();
        // The date header occupies y=207..238. A quarter wheel notch moves
        // the first row 15 pixels into that space, not an entire row.
        page.Scroll(-WHEEL_DELTA/4);
        paintDetail();
        ok &= !page.Interactive({150,230});
        page.AnimateTimelineScroll(GetTickCount64()+400);
        paintDetail();
        ok &= page.Interactive({150,230}) && !page.Interactive({150,218});
        page.Scroll(-WHEEL_DELTA);
        page.Key(parent,VK_HOME);
        page.AnimateTimelineScroll(GetTickCount64()+400);
        paintDetail();
        ok &= !page.Interactive({150,230});
        page.Scroll(-WHEEL_DELTA/4,false);
        paintDetail();
        ok &= page.Interactive({150,230}) && !page.Interactive({150,218});
        page.Key(parent,VK_HOME);
        paintDetail();
        if (!ok) std::cerr<<"Timeline wheel movement or animation cancellation failed\n";
        page.Click({170,150}); paintDetail();
        SetWindowTextW(input,L"TaYLoR");
        page.InputChanged(input); paintDetail();
        page.Click({120,260}); paintDetail();
        GetWindowTextW(detail,value,256);
        const std::wstring details=value;
        ok &= details.find(L"Security/1")!=std::wstring::npos && details.find(L"Security/2")!=std::wstring::npos;
        ok &= page.Back() && page.CurrentSection()==Access && !(GetWindowLongW(detail,GWL_STYLE)&WS_VISIBLE);
        GetWindowTextW(input,value,256);
        ok &= std::wstring(value)==L"TaYLoR" && page.Back();
        paintDetail();
        page.Click({720,30}); paintDetail();
        ok &= page.Back() && page.CurrentSection()==Access; // Cancel the export warning.
        paintDetail();
        page.Key(parent,VK_END); paintDetail();
        page.Click({150,405}); paintDetail();
        GetWindowTextW(detail,value,256);
        ok &= std::wstring(value).find(L"lock0")!=std::wstring::npos && page.Back();
        paintDetail();
        page.Click({150,405}); paintDetail();
        GetWindowTextW(detail,value,256);
        ok &= std::wstring(value).find(L"lock0")!=std::wstring::npos && page.Back();
        if (!ok) std::cerr<<"Access timeline details, navigation or search failed\n";
    }
    {
        Model records;
        const Time now=Now();
        records.Record(Access,{"reject","Failed workstation unlock",Stamp(now),"Incorrect password",Urgent,now},"failure");
        records.history.back().count=6;
        for (int i=0;i<220;++i)
            records.Record(Startup,{"task","Modified startup task",Stamp(now-i),"Task details",Review,now-i},"startup");
        for (int i=0;i<2;++i)
            records.Record(Tampering,{"change","Firewall changed",Stamp(now-i),"Rule details",Review,now-i},"change");
        records.Record(Reports,{"report","Away report","","",Review,now},"report");
        auto snap=std::make_shared<Snapshot>();
        snap->checked=now;
        snap->busy=false;
        records.Populate(*snap);
        ok &= Summarize(*snap).count==223 && snap->reviewEntries.size()==223 && snap->attention[Reports]==1;
        page.Update(snap);
        page.Open();
        paintDetail();
        const auto layout=LayoutOverview({0,0,920,500},{42,16,170,50},96);
        ok &= page.Interactive({layout.review.left+4,layout.review.top+4}) && layout.coverage.right<layout.review.left;
        page.Click({layout.review.left+4,layout.review.top+4}); paintDetail();
        ok &= page.CurrentSection()==PendingReview;
        page.Click({250,128}); paintDetail(); // Startup
        page.Click({760,130}); paintDetail(); // Request bulk review
        ok &= page.Back() && page.CurrentSection()==PendingReview;
        paintDetail();
        page.Click({100,185}); paintDetail();
        GetWindowTextW(detail,value,256);
        ok &= std::wstring(value).find(L"Task details")!=std::wstring::npos && page.Back();
        paintDetail();
        page.Click({65,128}); paintDetail(); // All
        page.Click({100,185}); paintDetail();
        GetWindowTextW(detail,value,256);
        ok &= std::wstring(value).find(L"Incorrect password")!=std::wstring::npos;
        ok &= page.Back() && page.CurrentSection()==PendingReview && page.Back() && page.AtOverview();
        paintDetail();
        ok &= !page.Interactive({layout.refresh.left-50,layout.refresh.top+10}) && page.AtOverview();
        records.MarkReviewed("task","Task details",now-10);
        records.MarkReviewed("reject","Incorrect password",now);
        records.Populate(*snap);
        ok &= Summarize(*snap).count==221 && snap->reviewEntries.size()==221 && records.history.size()==224;
        records.Record(Devices,{"device","New network neighbor","192.0.2.1","Test device",Review,now},"device");
        snap->rows[Protection].push_back({"firewall","Firewall","Disabled","Protection details",Review});
        records.Populate(*snap);
        ok &= Summarize(*snap).count==222 && snap->reviewEntries.size()==222;
        records.Record(Tampering,{"System/3","Unexpected shutdown reported","Today","Gap details",Info,now},"gap");
        records.Populate(*snap);
        page.Update(snap);
        page.Open(PendingReview);
        paintDetail();
        page.Click({570,32}); paintDetail(); // Activity
        ok &= !page.Interactive({760,130}); // no bulk review for information
        page.Click({100,185}); paintDetail();
        GetWindowTextW(detail,value,256);
        ok &= std::wstring(value).find(L"Gap details")!=std::wstring::npos && page.Back();
        paintDetail();
        page.Click({570,32}); paintDetail(); // Return to the pending inbox
        ok &= page.Interactive({760,130}) && page.Back();
        records.ClearHistory();
        std::vector<Observation> replay{{"Security/past","change","Earlier event","","",now-60,Review,true}};
        records.IngestBatch(replay,now);
        records.ImportEarlier(replay,now);
        records.Populate(*snap);
        ok &= records.history.empty() && Summarize(*snap).count==0 &&
            snap->reviewEntries.empty() && snap->attention[Protection]==1;
        std::vector<Observation> fresh{{"Security/new","change","New event","","",now+1,Review}};
        records.IngestBatch(fresh,now);
        ok &= records.history.size()==1;
    }
    if (!ok) std::cerr<<"Detail navigation check failed\n";
    DestroyWindow(parent);
    SelectObject(dc,previous);
    DeleteObject(bitmap); DeleteDC(dc);
    Gdiplus::GdiplusShutdown(token);
    return ok;
}

static unsigned long long Cpu()
{
    FILETIME created {}, exited {}, kernel {}, user {};
    GetProcessTimes(GetCurrentProcess(),&created,&exited,&kernel,&user);
    return (static_cast<unsigned long long>(kernel.dwHighDateTime)+user.dwHighDateTime)*4294967296ULL+
        kernel.dwLowDateTime+user.dwLowDateTime;
}
// Read-only diagnostic. Never print user names, addresses or raw event details.
static int SignInCheck()
{
    std::atomic_bool stop=false;
    const auto now=Now();
    Source hello(HelloFilter),security(FailureFilter),fingerprint(FingerprintFilter);
    std::vector<Observation> batch;
    CoverageMap direct,coverage;
    hello.Poll(now-86400,direct,batch,stop);
    fingerprint.Poll(now-86400,direct,batch,stop);
    security.Poll(now-86400,direct,batch,stop);
    HelperReader helper;
    Snapshot out;
    helper.Read(out,batch,now-86400,now);
    helper.Merge(direct,coverage);
    for (const auto& [name,row] : coverage)
        std::cout<<name<<"  "<<row.summary<<"\n";
    Model model;
    model.IngestBatch(batch,now);
    model.Trim(now);
    model.Populate(out);
    std::cout<<out.failedAttempts<<" failed attempts in the last 24 hours\n";
    int printed=0;
    for (const auto& event : model.history)
        if (event.kind=="failure" && printed++<20)
            std::cout<<Stamp(event.first)<<" to "<<Stamp(event.row.when)<<"  "
                <<(event.row.key.rfind("Security/",0)==0?"Security":
                    event.row.key.rfind("Microsoft-Windows-Biometrics/",0)==0?"Fingerprint":"Windows Hello")<<" x"<<event.count<<"\n";
    return hello.handle || security.handle || out.helperRunning ? 0 : 1;
}
static int Smoke()
{
    Monitor monitor;
    const auto scanCpu=Cpu();
    auto begin = GetTickCount64();
    monitor.Start(nullptr);
    monitor.Send({Action::Connections});
    std::vector<Alert> alerts;
    std::shared_ptr<const Snapshot> snapshot;
    bool first = true;
    while ((!snapshot || snapshot->busy) && GetTickCount64()-begin<60000)
    {
        Sleep(100);
        alerts.clear();
        snapshot = monitor.Read(alerts);
        if (first && snapshot) { std::cout << "First publish ms " << GetTickCount64()-begin << '\n'; first=false; }
    }
    if (!snapshot || !snapshot->checked) return 1;
    std::cout << "Snapshot ms " << GetTickCount64()-begin << '\n';
    std::cout<<"Initial CPU ms "<<(Cpu()-scanCpu)/10000.0<<", inventory "<<(snapshot->inventory?snapshot->inventory->size():0)<<"\n";
    int tcp=0,udp=0,listen=0;
    if (snapshot->rows.count(Connections)) for (const auto& row : snapshot->rows.at(Connections))
    {
        tcp+=row.active; udp+=row.udp; listen+=row.listeners;
    }
    std::cout<<"TCP established "<<tcp<<", listeners "<<listen<<", UDP endpoints "<<udp<<"\n";
    for (const auto& row : snapshot->rows.at(Coverage))
        std::cout << row.title << "  " << (row.level==Normal ? "available" : row.summary) << '\n';
    DWORD handles = 0, after = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles);
    const auto cpu = Cpu();
    Sleep(5000);
    GetProcessHandleCount(GetCurrentProcess(), &after);
    PROCESS_MEMORY_COUNTERS stats {};
    GetProcessMemoryInfo(GetCurrentProcess(),&stats,sizeof(stats));
    std::cout << "5 s idle CPU ms " << (Cpu()-cpu)/10000.0 << ", working set KiB " << stats.WorkingSetSize/1024
        << ", handles " << handles << " to " << after << '\n';
    // A synthetic foreground scheduling check. No graphics API or game injection.
    auto pulse=[&](bool refresh){
        using Clock=std::chrono::steady_clock;
        std::vector<double> late;
        auto next=Clock::now();
        if (refresh) monitor.Send({Action::Refresh});
        bool seenBusy=false;
        for (int i=0;i<(refresh?3600:240);++i)
        {
            next+=std::chrono::microseconds(8333);
            std::this_thread::sleep_until(next);
            const auto at=Clock::now();
            late.push_back(std::chrono::duration<double,std::milli>(at-next).count());
            if (at>next+std::chrono::milliseconds(8)) next=at;
            if (refresh && i%12==0)
            {
                auto s=monitor.Read(alerts);
                if (s && s->busy) seenBusy=true;
                else if (seenBusy) break;
            }
        }
        std::sort(late.begin(),late.end());
        std::cout<<(refresh?"Refresh":"Idle")<<" wake lateness ms n "<<late.size()<<" p99 "<<late[late.size()*99/100]
            <<" max "<<late.back()<<"\n";
    };
    pulse(false);
    pulse(true);
    auto shutdown = GetTickCount64();
    monitor.Stop();
    std::cout << "Stop ms " << GetTickCount64()-shutdown << '\n';
    CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    Model passive;
    CoverageMap coverage;
    const auto baseline=Cpu();
    auto started=std::chrono::steady_clock::now();
    InspectNetwork(passive,coverage);
    std::cout<<"Passive check wall ms "<<std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count()
        <<", CPU ms "<<(Cpu()-baseline)/10000.0<<", devices "<<passive.devices.size()<<"\n";
    CoUninitialize();
    return alerts.empty()?0:1;
}

int main(int argc, char** argv)
{
    // Explicit opt-in, aggregate-only diagnostic. Never save or export the input.
    if (argc==3 && std::string(argv[1])=="--review-audit")
    {
        Model model;
        if (!model.Load(argv[2])) return 2;
        const auto original=model.history.size();
        Snapshot before;
        model.Populate(before);
        std::cout<<"Initial groups "<<before.reviewEntries.size()<<"\n";
        model.IdentifyOwner();
        model.ReassessAccess();
        CoInitializeEx(nullptr,COINIT_MULTITHREADED);
        CoverageMap coverage;
        std::atomic_bool stop{false};
        Snapshot snapshot;
        for (int pass=0;pass<2;++pass)
        {
            auto begin=GetTickCount64();
            InspectWindows(model,snapshot,coverage,stop);
            for (size_t i=original;i<model.history.size();++i)
            {
                const auto& row=model.history[i].row;
                std::cout<<"New "<<(row.key=="Services/BITS"?"BITS":row.key.find("RefreshCache")!=Text::npos?
                    "RefreshCache":row.key.find("PITRTask")!=Text::npos?"PITRTask":row.key.substr(0,row.key.find('/')))
                    <<" level "<<row.level<<" fields "<<DetailValue(row.detail,"Changed fields")<<"\n";
            }
            std::cout<<"Scan ms "<<GetTickCount64()-begin<<", new records "<<model.history.size()-original<<"\n";
            for (const auto& [source,row] : coverage)
                if (row.level!=Normal || source=="Services" || source=="Scheduled tasks" || source=="Service templates")
                    std::cout<<source<<" "<<row.summary<<"\n";
            size_t verified=0;
            for (const auto& [id,e] : model.baseline["Services"]) if (!e.instanceOf.empty()) ++verified;
            std::cout<<"Verified instances "<<verified<<"\n";
            if (!pass)
                for (const auto& [key,item] : model.baseline["Scheduled tasks"])
                    if ((item.name=="RefreshCache" || item.name=="PITRTask") &&
                        item.fields.count("Action details") && item.fields.count("Trigger details"))
                        std::cout<<item.name<<" "<<item.fields.at("Action details")<<" "<<item.fields.at("Trigger details")<<"\n";
        }
        CoUninitialize();
        model.history.resize(original);
        size_t routine=0,raw=0;
        for (const auto& e : model.history)
            if (!e.read && !e.row.recognized && e.section!=Reports)
            {
                if (e.kind=="session-service") ++routine;
                if (e.row.level>=Review) raw+=e.count;
            }
        Snapshot inbox;
        const auto begin=std::chrono::steady_clock::now();
        for (int i=0;i<1000;++i) model.Populate(inbox);
        const auto elapsed=std::chrono::steady_clock::now()-begin;
        std::cout<<"Mean snapshot us "<<std::chrono::duration<double,std::micro>(elapsed).count()/1000<<"\nRoutine "<<routine<<", pending records "<<raw
            <<", incidents "<<inbox.reviewEntries.size()<<"\n";
        std::map<Text,int> counts;
        int linked=0,unresolved=0,limited=0,priorCount=0;
        for (const auto& [key,report] : inbox.reports)
        {
            linked+=report.incidents;
            unresolved+=report.pending;
            limited+=report.limited || report.uncertain;
        }
        for (const auto& e : model.history) if (e.section==Reports)
        {
            auto pos=e.row.title.find("away   /   ");
            if (pos!=Text::npos) priorCount+=std::atoi(e.row.title.c_str()+pos+11);
        }
        std::cout<<"Reports "<<inbox.reports.size()<<", original item totals "<<priorCount<<", linked incident appearances "<<linked
            <<", unresolved appearances "<<unresolved<<", limited or uncertain "<<limited<<"\n";
        std::map<Text,int> taskReasons;
        for (const auto& e : model.history) if (e.section==Startup && e.row.key.find("Scheduled tasks/")==0)
        {
            const auto& k=e.row.key;
            Text task=k.find("RefreshCache")!=Text::npos?"RefreshCache":k.find("OfficeBackgroundTaskHandler")!=Text::npos ||
                k.find("Office Automatic Updates")!=Text::npos || k.find("OfficeBackgroundPushMaintenance")!=Text::npos ||
                k.find("Office Background Push Maintenance")!=Text::npos?"Office":"Other tasks";
            ++taskReasons[task+" "+(DetailValue(e.row.detail,"Changed fields").empty()?"no field list":DetailValue(e.row.detail,"Changed fields"))];
        }
        for (const auto& [key,n] : taskReasons) std::cout<<key<<" "<<n<<"\n";
        for (const auto& event : model.history)
            if (!event.row.explanation.empty() && event.row.level<Review)
                ++counts[!event.row.correlation.empty()?"update":event.kind=="login"?"local sign-in":
                    event.row.key=="Services/BITS"?"BITS":event.kind=="gap"?"gap":"other"];
        for (const auto& [name,count] : counts) std::cout<<name<<" "<<count<<"\n";
        for (auto [section,count] : inbox.attention) std::cout<<"Section "<<section<<" "<<count<<"\n";
        for (const auto& group : inbox.reviewEntries)
            if (group.row.correlation.find("task-cycle/")==0) std::cout<<"Matched task lifecycle\n";
        return 0;
    }
    if (argc==2 && std::string(argv[1])=="--smoke") return Smoke();
    if (argc==2 && std::string(argv[1])=="--sign-in-check") return SignInCheck();
    int errors = 0;
    auto check = [&](bool condition, const char* message) {
        if (!condition) { ++errors; std::cerr << message << '\n'; }
    };
    auto xml = [](int id, int type, int record) {
        return L"<Event xmlns=\"http://schemas.microsoft.com/win/2004/08/events/event\"><System><EventID>" +
            std::to_wstring(id) + L"</EventID><TimeCreated SystemTime=\"2026-12-09T04:00:00.000Z\"/><Channel>Security</Channel><EventRecordID>" +
            std::to_wstring(record) + L"</EventRecordID></System><EventData><Data Name=\"LogonType\">" +
            std::to_wstring(type) + L"</Data><Data Name=\"TargetUserName\">Rex</Data><Data Name=\"IpAddress\">192.0.2.5</Data>"
            L"<Data Name=\"SubStatus\">0xc000006a</Data></EventData></Event>";
    };
    auto failed = Decode(xml(4625,2,1),false);
    {
        Model history;
        const auto when=failed.when;
        for (int record : {20,21,22})
        {
            auto signIn=Decode(xml(4624,2,record),true);
            if (record==22) signIn.detail+="\nAccount domain   Another domain";
            history.Ingest(signIn);
        }
        history.Ingest(failed);
        history.Ingest(Decode(xml(4625,10,23),true));
        history.Record(Access,{"boot","Event Log started / possible startup","","",Info,when-10*86400},"boot");
        Snapshot snapshot;
        history.Populate(snapshot);
        const auto& rows=snapshot.rows.at(Access);
        check(rows.back().key=="boot","Recovered older records sort correctly even before history maintenance");
        const auto all=BuildAccessTimeline(rows,when,7,ActivityFilter::All,false,{});
        check(all.failures==2 && all.signIns==3 && all.lastSignIn==when && all.groups.size()==4 &&
            all.groups.back().records.size()==2 && all.groups.back().tone==Normal &&
            all.groups.back().title==L"Successful sign-in","Group matching audit records without losing individual sign-ins");
        const auto remote=BuildAccessTimeline(rows,when,1,ActivityFilter::Remote,true,L"192.0.2.5");
        check(remote.groups.size()==1 && remote.groups.front().tone==Review && remote.failures==2 &&
            remote.signIns==3,"Remote failures match IP and review filters without changing daily totals");
        const auto system=BuildAccessTimeline(rows,when,30,ActivityFilter::System,false,{});
        check(system.groups.size()==1 && system.groups.front().title==L"Possible system startup" &&
            BuildAccessTimeline(rows,when,7,ActivityFilter::System,false,{}).groups.empty(),"Respect local date ranges and uncertain startup evidence");
        history.MarkReviewed(failed.key,failed.detail,failed.when);
        history.Populate(snapshot);
        check(BuildAccessTimeline(rows,when,0,ActivityFilter::Failures,true,L"rex").groups.size()==1 &&
            BuildAccessTimeline(rows,when,0,ActivityFilter::Failures,false,L"rex").groups.size()==2,
            "Recognizing an attempt preserves it in history");
        const Time midnight=all.midnight;
        Model night;
        for (int shift : {-20,5,10})
            night.Ingest({std::to_string(shift),"failure","Failed interactive sign-in",Stamp(midnight+shift),
                "Taylor",midnight+shift,Review});
        night.Populate(snapshot);
        check(BuildAccessTimeline(rows,midnight+20,1,ActivityFilter::All,false,{}).failures==2,
            "Count only today's attempts in an incident across midnight");
    }
    check(failed.kind=="failure" && failed.detail.find("Incorrect password")!=Text::npos,"Interactive failure decode");
    for (int type : {0,1,2,3,4,5,6,7,8,9,10,11,12,13,99})
        check(Decode(xml(4625,type,type),true).kind=="failure","Keep every failed logon type");
    check(Decode(xml(4624,3,2),true).kind.empty() && Decode(xml(4624,5,3),true).kind.empty(),"Ignore routine service and network successes");
    auto systemFailure=xml(4625,5,901);
    systemFailure.replace(systemFailure.find(L"Rex"),3,L"COMPUTER$");
    check(Decode(systemFailure,true).title=="Failed service sign-in","Keep failed machine account logons");
    auto helloXml=[](int id,int record){
        return L"<Event xmlns=\"http://schemas.microsoft.com/win/2004/08/events/event\"><System>"
            L"<Provider Name=\"Microsoft-Windows-HelloForBusiness\"/><EventID>"+std::to_wstring(id)+
            L"</EventID><TimeCreated SystemTime=\"2026-12-09T04:00:00.300Z\"/><EventRecordID>"+std::to_wstring(record)+
            L"</EventRecordID><Channel>Microsoft-Windows-HelloForBusiness/Operational</Channel></System>"
            L"<EventData><Data Name=\"UserName\">PC\\Rex</Data><Data Name=\"AuthenticationErrorStatus\">0xc000006d</Data>"
            L"<Data Name=\"AuthenticationErrorSubStatus\">0xc0000380</Data></EventData></Event>";
    };
    auto helloFailure=Decode(helloXml(7001,90),true);
    auto fingerprintXml=[](int id){
        return L"<Event><System><Provider Name=\"Microsoft-Windows-Biometrics\"/><EventID>"+std::to_wstring(id)+
            L"</EventID><TimeCreated SystemTime=\"2026-12-09T04:00:00Z\"/><EventRecordID>100</EventRecordID>"
            L"<Channel>Microsoft-Windows-Biometrics/Operational</Channel></System>"
            L"<EventData><Data Name=\"Username\">Test</Data></EventData></Event>";
    };
    check(Decode(fingerprintXml(1400),true).kind=="failure" && Decode(fingerprintXml(1402),true).account=="Test" &&
        Decode(fingerprintXml(1002),true).kind.empty(),"Only explicit fingerprint logon rejections count as failed sign-ins");
    check(helloFailure.kind=="failure" && helloFailure.account=="PC\\Rex" &&
        helloFailure.detail.find("0xc0000380")!=Text::npos,"Windows Hello device sign-in rejection");
    check(Decode(helloXml(5001,91),false).kind.empty() && Decode(helloXml(5002,92),false).kind.empty() &&
        Decode(xml(7001,2,93),false).kind.empty(),"Ignore successful, gesture-only and unrelated provider events");
    Model backfill;
    backfill.policy.threshold=1;
    backfill.checkpoint=helloFailure.when+3600;
    auto retry=Decode(helloXml(7001,91),true);
    retry.when++;
    std::vector<Observation> missed{retry,helloFailure,helloFailure};
    backfill.IngestBatch(missed,backfill.checkpoint);
    backfill.IngestBatch(missed,backfill.checkpoint);
    Snapshot recovered;
    backfill.Populate(recovered);
    check(recovered.failedAttempts==2 && recovered.rows[Access].size()==1 && backfill.alerts.empty(),
        "Recover both Hello attempts silently across the old checkpoint, without replay");
    Model correlated;
    correlated.Ingest(helloFailure);
    correlated.Ingest(failed);
    correlated.Ingest(retry);
    correlated.Ingest(Decode(xml(4625,3,99),false));
    correlated.Populate(recovered);
    check(recovered.failedAttempts==3 && recovered.rows[Access].size()==2 &&
        correlated.history.front().row.detail.find("Event 4625")!=Text::npos,"Pair cross-log evidence without hiding retries or network logons");
    auto alias=failed;
    alias.account="different-alias";
    alias.key="Security/100/2026-12-09T04:00:00.3018321Z";
    alias.detail="Event 4625\nStatus   0xc000006d\nSubstatus   0xc0000380";
    Model aliases;
    aliases.Ingest(alias);
    aliases.Ingest(helloFailure);
    check(aliases.history.size()==1 && aliases.history.front().row.detail.find("Related Windows record")!=Text::npos,
        "Pair precise Security and Windows Hello matches despite different account formats");
    aliases.Ingest(Decode(helloXml(7001,93),true));
    alias.key="Security/101/2026-12-09T04:00:00.7018321Z";
    aliases.Ingest(alias);
    aliases.Populate(recovered);
    check(recovered.failedAttempts==3,"Keep distinct retries and distant events with the same status");
    Model separate;
    separate.Ingest({"session/lock","lock","Locked","","",retry.when});
    separate.Ingest(helloFailure);
    separate.Ingest(retry);
    check(separate.history.size()==3,"Replayed attempts on opposite sides of a lock remain separate");
    Model cleared;
    cleared.ClearHistory();
    for (auto& event : missed) event.when=Now()-300;
    cleared.IngestBatch(missed,cleared.checkpoint);
    check(cleared.history.empty(),"History recovery respects clearing");
    check(Decode(xml(4624,10,4),true).kind=="remote","Remote desktop");
    check(Decode(xml(1102,2,5),true).level==Urgent,"Audit clearing");
    check(Decode(L"<broken",false).kind.empty(),"Invalid XML");
    check(PageChecks(argc==2 && std::string(argv[1])=="--settings-preview"),"Security overview, settings, detail navigation, DPI and GDI resource cleanup");
    Policy settings;
    check(settings.Discover(true,false,false) && settings.Discover(false,true,false) && settings.NextDiscovery(100)==400,
        "Automatic discovery includes returns");
    settings.discovery=Discovery::Periodic;
    check(settings.Discover(true,false,false) && !settings.Discover(false,true,false) && settings.NextDiscovery(100)==1900,
        "Periodic discovery avoids additional return scans");
    settings.discovery=Discovery::Manual;
    check(!settings.Discover(true,true,false) && settings.Discover(false,false,true),"Manual discovery is explicit only");
    AlertDelivery delivery;
    std::vector<Alert> notices{{"review","test",Review},{"urgent","test",Urgent},{"info","test",Info}};
    delivery.Prepare(notices,true);
    check(notices.size()==1 && notices.front().level==Urgent && delivery.deferred==2,"Urgent notifications bypass gaming suppression");
    notices.clear();
    delivery.Prepare(notices,true);
    delivery.Prepare(notices,false);
    delivery.Prepare(notices,false);
    check(notices.size()==1 && !delivery.deferred,"Deferred notifications produce a single summary");
    notices={{"single","original message",Review}};
    delivery.Prepare(notices,true);
    delivery.Prepare(notices,false);
    check(notices.size()==1 && notices[0].body=="original message","Keep a single deferred notification intact");
    Model defaults;
    defaults.policy.days=90;
    defaults.policy.gaming=true;
    defaults.Record(Access,{"past","Past","","",Info,Now()-60*86400},"login");
    defaults.policy.RestoreDefaults(Now());
    defaults.Trim(Now());
    check(defaults.history.size()==1 && defaults.policy.days==30 && !defaults.policy.gaming,"Restoring preferences preserves older records");
    defaults.Trim(Now()+31*86400);
    check(defaults.history.empty(),"Preserved records still expire at the original limit");
    check(HasHelperPayload(),"Embedded Windows service executable");
    Model importing;
    importing.away=300;
    importing.policy.threshold=1;
    std::vector<Observation> oldEvents{
        {"Security/1","failure","Failed interactive sign-in","Reason",{},100,Review},
        {"Security/2","login","Interactive sign-in","",{},110},
        {"System/3","change","Other","",{},120,Review},
        {"Security/4","failure","Current","",{},320,Review}};
    importing.ImportEarlier(oldEvents,300);
    importing.ImportEarlier(oldEvents,300);
    check(importing.history.size()==2 && importing.away==300 && !importing.pendingReturn && importing.alerts.empty() &&
        importing.history.front().row.summary.find("Windows history")!=Text::npos,"Silent, deduplicated audit history on enable");
    Relay packet,received;
    packet.updated=Now();
    packet.pid=1234;
    for (auto source : EventFilters)
        packet.coverage[source.label]={source.label,source.label,"Subscribed",{},Normal};
    std::vector<Observation> events;
    for (int i=520; i>0; --i) events.push_back({std::to_string(i),"failure","Failed sign-in","Test",{},i,Review});
    events.push_back(events.front());
    packet.Append(events);
    const auto encoded=packet.Encode();
    auto legacy=nlohmann::json::parse(encoded);
    legacy["sources"].erase(FailureFilter.label);
    check(received.DecodePacket(legacy.dump(),1234,packet.updated) && !received.coverage.count(FailureFilter.label) &&
        received.coverage.count(LogonFilter.label),"Older helper is usable and distinguishable from full failed-logon coverage");
    check(received.DecodePacket(encoded,1234,packet.updated) && received.events.size()==MaxRelayEvents &&
        received.droppedThrough==8 && received.events.front().when==9 && received.events.back().when==520 &&
        received.coverage.at(LogonFilter.label).level==Normal,"Bounded chronological helper history and coverage");
    check(!received.DecodePacket(encoded,4321,packet.updated) && !received.DecodePacket(encoded,1234,packet.updated+200) &&
        !received.DecodePacket("{}",1234,packet.updated) && !received.DecodePacket(Text(MaxRelayBytes+1,'x'),1234,packet.updated),
        "Reject stale, malformed and oversized helper data");
    packet.coverage[LogonFilter.label].level=Info;
    packet.coverage[LogonFilter.label].summary="Access denied";
    check(received.DecodePacket(packet.Encode(),1234,packet.updated) && received.coverage.at(LogonFilter.label).level==Info,
        "Running helper does not guarantee log access");
    HelperReader reader;
    CoverageMap direct=packet.coverage,merged;
    reader.sources=received.coverage;
    reader.sources[LogonFilter.label].summary="Subscribed (helper)";
    reader.sources[LogonFilter.label].level=Normal;
    check(reader.Merge(direct,merged) && merged.at(LogonFilter.label).level==Normal &&
        merged.at(AuditFilter.label).summary=="Subscribed" && !reader.Merge(direct,merged),
        "Prefer healthy direct sources and avoid redundant saves on unchanged service heartbeats");
    reader.sources.clear();
    check(reader.Merge(direct,merged) && merged.at(LogonFilter.label).summary=="Access denied",
        "Restore limited coverage on service shutdown");
    check(ErrorText(ERROR_ACCESS_DENIED)=="Access denied" && ErrorText(ERROR_EVT_CHANNEL_NOT_FOUND)=="Unsupported","Denied and unsupported coverage");
    Model m;
    m.owner="Rex";
    const auto t = failed.when;
    {
        Model away;
        away.owner="Rex";
        away.Ingest({"out","logoff","Signed out","","Rex",t});
        away.Ingest({"power","shutdown","Shutdown","",{},t+5});
        away.Ingest({"restart","boot","Possible startup","",{},t+30});
        away.Ingest({"fail","failure","Failed sign-in","Failure evidence","Rex",t+45,Review,true});
        away.Ingest({"in","login","Return","","Rex",t+60});
        away.Record(Startup,{"Services/late","Added   Later","",{},Review,t+65},"configuration");
        away.EndAway(t+70);
        const auto savedTitle=away.history.back().row.title;
        const auto reportKey=away.history.back().row.key;
        away.Ingest({"delayed","lock","Earlier lock","",{},t+8,Info,true});
        away.Ingest({"oldin","login","Earlier login","","Rex",t+10,Info,true});
        Snapshot snapshot;
        away.Populate(snapshot);
        auto first=snapshot.reports.at(reportKey);
        check(!away.away && away.lastReturn==t+60 && first.start==t && first.end==t+60 &&
            first.pending==1 && first.incidents==1 && first.recovered==3 && first.limited &&
            snapshot.reviewEntries.size()==2 && snapshot.attention[Reports]==1,
            "Only observed in-interval incidents belong in a shutdown report, including recovered events");
        away.MarkReviewed("fail","Failure evidence",t+45);
        away.Populate(snapshot);
        check(snapshot.reports.at(reportKey).pending==0 && !snapshot.attention[Reports] &&
            snapshot.reviewEntries.size()==1 && away.history[6].row.title==savedTitle,"Report counts follow review without altering the saved report");
        away.Record(Tampering,{"threat","Antivirus detection","Windows history","Details",Urgent,t+40},"threat");
        away.Populate(snapshot);
        check(snapshot.reports.at(reportKey).pending==1 && snapshot.reports.at(reportKey).incidents==2 &&
            snapshot.reports.at(reportKey).breakdown.find("Antivirus detections")!=Text::npos,"Late recovery reopens only the actual incident");
        away.MarkReviewed(reportKey,away.history[6].row.detail,t+60);
        away.Populate(snapshot);
        check(!snapshot.attention[Reports] && snapshot.attention[Tampering]==1 && snapshot.reports.at(reportKey).pending==1,
            "Reading the report never acknowledges its incidents");
        away.Ingest({"hib","hibernate","Hibernating","",{},t+90});
        away.Ingest({"resume","wake","Wake","",{},t+110});
        away.EndAway(t+120);
        away.Populate(snapshot);
        check(snapshot.reports.size()==2 && snapshot.reports.at(away.history.back().row.key).breakdown.find("Hibernation")!=Text::npos,
            "Separate hibernation and resume interval");
        Model old;
        for (int i=0;i<18;++i)
            old.Record(Startup,{"Services/Service"+std::to_string(i)+"_abc","Removed   Template","","",Normal,t+2},"session-service");
        old.Record(Reports,{reportKey,"18 old items","","historical",Review,t+60},"report");
        old.Populate(snapshot);
        check(snapshot.reports.at(reportKey).uncertain && snapshot.reports.at(reportKey).incidents==0 &&
            snapshot.activityEntries.size()==1 && snapshot.activityEntries[0].related.size()==17 && snapshot.reviewEntries.empty(),
            "Historical reports retain records without treating a verified session cohort as 18 incidents");
    }
    {
        Model changes;
        Entry e{"Display name","C:\\App.exe","Manual","stamp",{}};
        e.fields={{"Start mode","Manual"},{"Account","Service"}};
        std::map<Text,Entry> many;
        for (int i=0;i<2500;++i) many.emplace(std::to_string(i),e);
        changes.Compare("Services",many,t);
        Snapshot snap;
        changes.Populate(snap);
        auto prior=snap.inventory;
        changes.Populate(snap);
        check(prior==snap.inventory && prior->size()==2500 && snap.reviewEntries.empty(),"Inventory is reused across unrelated publishes");
        many["0"].fields["Start mode"]="Auto";
        many["0"].path="C:\\Replacement.exe";
        changes.Compare("Services",many,t+300);
        changes.Populate(snap);
        const auto diff=snap.rows[Startup].at(0).comparison;
        check(snap.inventory!=prior && diff.find("Manual")!=Text::npos && diff.find("Auto")!=Text::npos &&
            diff.find("C:\\Replacement.exe")!=Text::npos && diff.find("account unchanged")!=Text::npos &&
            changes.baseline.at("Services").at("0").observed==t && changes.baseline.at("Services").at("0").modified==t+300,
            "Current inventory and field comparisons update together");
        check(CompareFields({"key","Modified   Task","","legacy"}).find("no field-level")!=Text::npos,
            "Old records explicitly lack field details");
        CoverageMap health;
        health["Security audit"]={"audit","Audit","Subscribed","",Normal};
        changes.TrackSources(health,t);
        health["Security audit"].summary="Access denied";
        health["Security audit"].level=Info;
        changes.TrackSources(health,t+10);
        changes.TrackSources(health,t+15);
        health["Security audit"].level=Normal;
        changes.TrackSources(health,t+20);
        changes.Populate(snap);
        check(snap.rows[Tampering].size()==2 && HealthEvent(snap.rows[Tampering].front()) && !snap.attention[Tampering],
            "One interruption and one recovery without security alerts");
        check(Decode(xml(4704,0,50),false).level==Review && Decode(xml(4705,0,51),false).kind=="change",
            "Assigned and revoked account rights are security changes");
        Model status;
        status.CheckProtection({{"definitions","Definitions","8 days old","",Review},{"real","Defender","Enabled","",Normal}},t);
        status.CheckProtection({{"definitions","Definitions","9 days old","",Review},{"real","Defender","Disabled","",Review}},t+86400);
        check(status.history.size()==1 && status.history.front().row.level==Urgent && status.alerts.size()==1,
            "Definition age does not create daily alerts while a disabled protection remains critical");
    }
    {
        Model net;
        Device a{"192.168.1.1","02-AA-BB-CC-DD-01"};
        a.network="home"; a.adapter="Ethernet";
        Device b=a; b.network="second"; b.adapter="VPN";
        net.ObserveDevices({{"home/1",a}},t);
        net.Recognize("home/1");
        net.ObserveDevices({{"second/1",b}},t+1);
        check(net.history.empty() && !net.devices.at("second/1").known,"New profile is silent and does not inherit recognition");
        b.address="fe80::42"; b.mac="02-AA-BB-CC-DD-02";
        net.ObserveDevices({{"second/2",b}},t+2);
        net.Recognize("second/2"); net.Recognize("second/2");
        b.address="fe80::43";
        net.ObserveDevices({{"second/2",b}},t+3);
        Snapshot snapshot;
        net.Populate(snapshot);
        const auto& r=snapshot.rows[Devices].front();
        check(snapshot.reviewEntries.empty() && !r.recognized && r.reviewed && r.title=="Unknown device" &&
            r.detail.find("fe80::42")!=Text::npos && r.detail.find("randomized")!=Text::npos,
            "A device can be reviewed and unrecognized, retaining address evidence");
        check(PeerFacet("10.1.2.3")==LocalPeer && PeerFacet("172.31.0.1")==LocalPeer && PeerFacet("fe80::1")==LocalPeer &&
            PeerFacet("::ffff:192.168.7.8")==LocalPeer && PeerFacet("::1")==LocalPeer && PeerFacet("2001:db8::1")==ExternalPeer &&
            PeerFacet("203.0.113.10")==ExternalPeer && !PeerFacet("::") && !PeerFacet(""),
            "IPv4 and IPv6 peer classification does not invent UDP destinations");
        std::set<Text> responses;
        std::atomic_bool cancel{true},stop{false};
        check(PrivateDiscoveryAddress(0xc0a80102,24) && PrivateDiscoveryAddress(0x0a010203,8) &&
            !PrivateDiscoveryAddress(0xc0a80102,12) && !PrivateDiscoveryAddress(0x08080808,24) &&
            !PrivateDiscoveryAddress(0x7f000001,8) && !PrivateDiscoveryAddress(0xac100001,32),
            "Discovery is restricted to appropriate private adapter ranges");
        Row app;
        CountEndpoint(app,0,"");
        CountEndpoint(app,MIB_TCP_STATE_LISTEN,"");
        CountEndpoint(app,MIB_TCP_STATE_TIME_WAIT,"203.0.113.1");
        check(app.udp==1 && app.listeners==1 && !app.active && app.facets==Listening,
            "Neither UDP, listeners nor closing connections imply an active remote peer");
        CountEndpoint(app,MIB_TCP_STATE_ESTAB,"192.168.1.2");
        CountEndpoint(app,MIB_TCP_STATE_ESTAB,"2001:db8::1");
        check(app.active==2 && app.facets==(ActiveTcp|LocalPeer|ExternalPeer|Listening),"Mixed endpoint filters preserve per-app counts");
        check(DiscoverLocal(responses,cancel,stop)=="Discovery cancelled." && responses.empty(),"Cancel discovery before opening any socket");
    }
    m.Ingest({"lock","lock","Locked","",{},t-5});
    m.Ingest(failed);
    m.Ingest(failed);
    check(m.alerts.empty() && m.history.size()==2,"Defer isolated failures and deduplicate");
    for (int i=1;i<=3;++i)
    {
        failed.key=std::to_string(i);
        failed.when=t+i*30;
        m.Ingest(failed);
    }
    check(m.alerts.size()==1 && m.history.back().count==4 && m.history.back().row.level==Urgent,"Group and notify once");
    m.Ingest({"return","unlock","Unlocked","","Rex",t+100});
    m.EndAway(t+100);
    check(m.history.back().section==Reports && m.history.back().row.title.find("1 incident")!=Text::npos &&
        m.alerts.size()==1,"Return report excludes expected unlock and does not repeat the critical notification");
    m.Ingest({"sleep","sleep","Sleep","",{},t+200});
    m.Ingest({"wake","wake","Wake","",{},t+500});
    m.EndAway(t+500);
    check(m.history.back().row.detail.find("Coverage gap")!=Text::npos && m.alerts.size()==1,"Quiet sleep is disclosed without an alert");
    Model session;
    session.owner="Rex";
    session.Ingest({"session/lock","lock","Locked","",{},t});
    session.Ingest({"audit","lock","Locked","Event 4800","Rex",t+1});
    check(session.history.size()==1 && session.history.front().row.detail=="Event 4800","Session and audit deduplication");
    session.Ingest({"sleep","sleep","Asleep","",{},t+10});
    session.Ingest({"wake","wake","Resumed","",{},t+60});
    check(session.away==t && !session.pendingReturn,"Automatic wake must not end a locked absence");
    session.Ingest({"failure","failure","Failed","",{},t+75,Review});
    session.policy.enabled &= ~(1u<<Returns);
    session.Ingest({"unlock","unlock","Returned","","Rex",t+120});
    session.EndAway(t+135);
    check(session.alerts.size()==1 && session.history.back().row.when==t+120,"Delayed failure alert and exact return timestamp");
    session.policy.enabled=0;
    session.Ingest({"remote","remote","Remote sign-in","",{},t+300,Urgent});
    check(session.alerts.size()==1,"Disabled alerts stay silent");
    Model recovery;
    recovery.Ingest({"gap","gap","Log interrupted","",{},t,Review});
    recovery.Ingest({"gap","gap","Log interrupted","",{},t,Review});
    check(recovery.history.size()==1 && recovery.alerts.empty(),"Monitoring interruptions persist once without a security notification");
    for (int n=0;n<1700;++n)
        recovery.Record(Access,{std::to_string(n),"Test","",{},Info,t+n},"login");
    recovery.Trim(t+1700);
    check(recovery.history.size()==1500 && recovery.history.front().row.key=="200","Bounded newest-first retention");
    {
        Model inventory;
        Entry definition{"Sample","C:\\host.exe","Sample",Text(64,'a'),{}};
        definition.fields={{"Type","96"},{"Start mode","3"}};
        Entry instance{"Sample_abc",definition.path,"Sample_abc   /   Manual   ",definition.stamp,{}};
        for (auto field : {"RequiredPrivileges","Service DLL","ServiceSidType","DelayedAutoStart"})
            instance.fields[field]="Absent";
        check(MatchesTemplate("Sample_abc",instance,definition,"224","3") &&
            !MatchesTemplate("Sample_abc",instance,definition,"96","3") &&
            !MatchesTemplate("Sample_abc",instance,definition,"224","2") &&
            !MatchesTemplate("Other_abc",instance,definition,"224","3"),"Session identity requires template, service type and mode");
        auto spoof=instance;
        spoof.fields["Service DLL"]="C:\\other.dll";
        check(!MatchesTemplate("Sample_abc",spoof,definition,"224","3"),"Instance override stays visible");
        inventory.Compare("Services",{},t);
        instance.instanceOf="Sample";
        inventory.Compare("Services",{{instance.name,instance}},t+1);
        inventory.Compare("Services",{},t+2);
        Snapshot view;
        inventory.Populate(view);
        check(view.reviewEntries.empty() && inventory.alerts.empty() && view.rows[Startup].size()==2,
            "Verified login and logout service activity is silent but retained");
        inventory.Compare("Services",{{spoof.name,spoof}},t+3);
        check(inventory.history.back().row.level==Review && inventory.alerts.size()==1,"Hex suffix does not establish trust");
        inventory.Compare("Service templates",{{definition.name,definition}},t);
        definition.path="C:\\new.exe";
        inventory.Compare("Service templates",{{definition.name,definition}},t+4);
        check(inventory.history.back().row.detail.find("Changed fields   Executable")!=Text::npos,
            "A changed template remains actionable");
        Model legacy;
        std::map<Text,Entry> active;
        for (Text base : {"Sample","Second","Altered"})
        {
            auto e=instance;
            e.instanceOf=base;
            e.config=base+"_abc   /   Manual   ";
            active[base+"_abc"]=e;
            auto id=base+"_fff";
            legacy.Record(Startup,{"Services/"+id,"Added   "+id,"","Services\nPrevious\nAbsent\n\nCurrent\n"+
                id+"\n"+e.path+"\n"+id+"   /   Manual   \nConfiguration ID   "+Text(16,base=="Altered"?'b':'a')+"\n",Review,t},"startup");
        }
        legacy.ReassessInstances(active);
        legacy.ReassessInstances(active);
        legacy.Populate(view);
        check(view.reviewEntries.size()==1 && view.reviewEntries[0].row.key=="Services/Altered_fff" &&
            legacy.history.size()==3 && !legacy.history[0].read,"Reassessment needs matching configuration and cohort, preserves originals");
    }
    {
        Model tasks;
        Entry task{"Backup","C:\\backup.exe","\\Backup","raw 1",{}};
        task.fields={{"Run level","0"},{"Actions","a"},{"Triggers","b"},{"Permissions","acl"}};
        auto scan=[&](Time now){tasks.Compare("Scheduled tasks",{{task.config,task}},now);};
        scan(t);
        task.stamp="raw 2";
        task.fields.erase("Permissions");
        scan(t+1);
        check(tasks.history.empty() && tasks.baseline.at("Scheduled tasks").at("\\Backup").fields.at("Permissions")=="acl",
            "Provider output and temporary missing optional fields do not replace configuration");
        task.fields["Run level"]="1";
        scan(t+2);
        check(tasks.history.size()==1 && tasks.history.back().row.detail.find("Changed fields   Run level")!=Text::npos,
            "Task privilege changes explain their cause");
        task.fields["Actions"]="updated";
        scan(t+100);
        scan(t+200);
        auto audit=Decode(L"<Event><System><EventID>4702</EventID><TimeCreated SystemTime=\"2026-12-09T04:00:00.000Z\"/>"
            L"<Channel>Security</Channel><EventRecordID>101</EventRecordID></System><EventData><Data Name=\"TaskName\">\\Backup</Data>"
            L"<Data Name=\"TaskContent\">private</Data></EventData></Event>",false);
        tasks.Ingest(audit);
        tasks.Ingest(audit);
        Snapshot view;
        tasks.Populate(view);
        check(audit.detail.find("private")==Text::npos && tasks.alerts.size()==2 && tasks.history.size()==3 &&
            view.reviewEntries.size()==1 && view.reviewEntries.front().related.size()==2 && view.attention[Startup]==1,
            "One task group, each distinct configuration change alerts once despite additional audit evidence");
        tasks.MarkReviewed(tasks.history[0].row.key,tasks.history[0].row.detail,tasks.history[0].row.when);
        tasks.Populate(view);
        check(view.reviewEntries.size()==1 && view.reviewEntries[0].related.size()==1,"Acknowledge only the displayed occurrence");
        tasks.Compare("Scheduled tasks",{{task.config,task},{"\\Other\\Backup",task}},t+300);
        tasks.Populate(view);
        check(view.attention[Startup]==2,"Same display name in another folder stays separate");
    }
    {
        Model services;
        Entry app{"Example","C:\\app.exe","Example   /   Manual   ",Text(64,'a'),{}};
        auto scan=[&](const Text& mode,Time at){
            app.config="Example   /   "+mode+"   ";
            app.fields["Start mode"]=mode;
            services.Compare("Services",{{"Example",app}},at);
        };
        scan("Manual",t);
        scan("Auto",t+1);
        auto original=services.history.back().row;
        services.Recognize(original.key,original.detail,original.when);
        scan("Manual",t+2);
        scan("Auto",t+3);
        check(services.history.back().row.level==Info && services.history[1].row.level==Review,
            "Only an identical recognized start mode transition can repeat quietly");
        services.Recognize(original.key,original.detail,original.when);
        check(services.recognized.empty() && !services.history[0].read,"Recognition is reversible");
        app.path="C:\\replacement.exe";
        scan("Auto",t+4);
        check(services.history.back().row.level==Review && services.history.back().row.detail.find("replacement")!=Text::npos,
            "Replacement executable is not trusted by service name");
        Model protection;
        Snapshot view;
        protection.CheckProtection({{"real","Protection","Enabled","",Normal}},t);
        view.rows[Protection]={{"real","Protection","Disabled","",Review}};
        protection.CheckProtection(view.rows[Protection],t+1);
        protection.Populate(view);
        check(view.reviewEntries.size()==1 && view.reviewEntries[0].row.level==Urgent && protection.alerts.size()==1,
            "Protection disabled is critical and counted once");
        protection.CheckProtection({{"real","Protection","Enabled","",Normal}},t+2);
        check(protection.history.back().row.level==Info && protection.alerts.size()==1,"Recovery is informational");
        Model login;
        login.owner="local";
        login.ownerSid="S-1-5-21-100";
        login.away=t;
        login.Ingest({"a","login","Sign-in","","alias",t+1,Info,false,login.ownerSid});
        check(login.pendingReturn && login.history.back().row.level==Info,"Own sign-in recognized across account aliases by SID");
        login.Ingest({"b","login","Sign-in","","local",t+2,Info,false,"S-1-5-21-200"});
        check(login.history.back().row.level==Review,"Different SID wins over similar account names");
    }
    {
        Entry manual{"BITS","C:\\Windows\\System32\\svchost.exe","BITS   /   Manual   LocalSystem",Text(64,'a'),{}};
        manual.fields={{"Start mode","Manual"},{"Account","LocalSystem"},{"DelayedAutoStart","0"},
            {"Permissions","acl"},{"RequiredPrivileges","privileges"},{"Service DLL","qmgr.dll"}};
        manual.bitsHost=true;
        auto active=manual;
        active.config="BITS   /   Auto   LocalSystem";
        active.fields["DelayedAutoStart"]="1";
        active.fields["Start mode"]="Auto";
        check(ExpectedBitsTransition(manual,active) && ExpectedBitsTransition(active,manual),"BITS transfer starts and finishes");
        for (auto key : {"Account","Permissions","RequiredPrivileges","Service DLL","Start mode","DelayedAutoStart"})
        {
            auto unexpected=active;
            unexpected.fields[key]="Disabled";
            check(!ExpectedBitsTransition(manual,unexpected),"A second security change prevents BITS classification");
        }
        Model bits;
        bits.Compare("Services",{{"BITS",manual}},t);
        bits.Compare("Services",{{"BITS",active}},t+1);
        check(bits.alerts.empty() && bits.history.back().row.level==Normal,"No transfer notification");
        auto unverified=active;
        unverified.bitsHost=false;
        check(!ExpectedBitsTransition(manual,unverified),"Name and mode do not establish BITS identity");
        manual.path="C:\\Other\\svchost.exe";
        bits.Compare("Services",{{"BITS",manual}},t+2);
        check(bits.history.back().row.level==Review && !bits.alerts.empty(),"Replaced BITS host stays actionable");
    }
    {
        auto binary=[](const Text& version,char digest){
            Entry e{"Example "+version,"C:\\App\\"+version+"\\service.exe","App-"+version+"   /   Auto   LocalSystem",
                Text(64,digest),"Signature verified offline   /   Example Inc"};
            e.fields={{"Permissions","same"},{"Account","LocalSystem"},{"Start mode","Auto"},{"RequiredPrivileges","limited"}};
            e.verifiedVersion=version;
            return e;
        };
        auto prior=binary("1.0.0.0",'a'),current=binary("1.1.0.0",'b');
        current.previousCommands["1.0.0.0"]=prior.stamp;
        auto replace=[&](Entry after){
            Model m;
            m.Compare("Services",{{"App-1.0.0.0",prior}},t);
            m.Compare("Services",{{"App-1.1.0.0",after}},t+1);
            return m;
        };
        Model update=replace(current);
        Snapshot s;
        update.Populate(s);
        check(s.reviewEntries.empty() && s.activityEntries.size()==1 && s.activityEntries[0].related.size()==1 &&
            update.alerts.empty() && update.history.size()==2,"Verified service upgrade becomes one informational group");
        for (int change=0;change<7;++change)
        {
            auto other=current;
            if (change==0) other.signature="Signature verified offline   /   Someone else";
            if (change==1) other.path="C:\\Other\\1.1.0.0\\service.exe";
            if (change==2) other.fields["Permissions"]="different";
            if (change==3) other.fields["Account"]="another";
            if (change==4) other.previousCommands["1.0.0.0"]="different arguments";
            if (change==5) other.verifiedVersion.clear();
            if (change==6) other.fields["RequiredPrivileges"]="higher";
            auto unsafe=replace(other);
            unsafe.Populate(s);
            check(s.reviewEntries.size()==2 && !unsafe.alerts.empty(),"A version match alone cannot clear changed service settings");
        }
    }
    {
        Model tasks;
        Text key="\\Microsoft\\Windows\\Flighting\\OneSettings\\RefreshCache";
        Entry task{"RefreshCache","",key,{},{}};
        task.fields={{"Owner SID","S-1-5-18"},{"Run as","SYSTEM "},{"Run level","0"},{"Permissions",Text(64,'c')},
            {"Action details","ComHandlerAction {E07647F7-AED2-48D9-9720-939BC24A8A3C}"},{"Triggers","first"},
            {"Start boundary","before"},{"Trigger details","timer"}};
        tasks.Compare("Scheduled tasks",{{key,task}},t);
        task.rescheduled=true;
        task.fields["Start boundary"]="later";
        task.fields["Triggers"]="second";
        task.fields["Trigger details"]="timer later";
        tasks.Compare("Scheduled tasks",{{key,task}},t+1);
        check(tasks.history.back().row.level==Info && tasks.alerts.empty(),"Verified timer-only adjustment remains in activity");
        task.fields["Start boundary"]="again";
        task.fields["Triggers"]="third";
        task.fields["Trigger details"]="changed schedule";
        task.fields["Run level"]="1";
        tasks.Compare("Scheduled tasks",{{key,task}},t+2);
        check(tasks.history.back().row.level==Review,"Trigger edits with privilege changes remain visible");
        Model transient;
        transient.Record(Startup,{"Scheduled tasks/Example","Added   Example","","\nConfiguration ID   1234567890123456",Review,t},"startup");
        transient.Record(Startup,{"Scheduled tasks/Example","Removed   Example","","\nConfiguration ID   1234567890123456",Review,t+10},"startup");
        transient.CorrelateTasks();
        Snapshot snap;
        transient.Populate(snap);
        check(snap.reviewEntries.size()==1 && snap.reviewEntries[0].related.size()==1,"Task lifecycle grouped without inferring safety");
    }
    {
        auto asSystem=[&](int event,int type,const std::wstring& sid){
            auto sample=xml(event,type,300+type);
            sample.replace(sample.find(L"192.0.2.5"),9,L"127.0.0.1");
            sample.replace(sample.find(L">Rex<"),5,L">DWM-1<");
            sample.insert(sample.find(L"</EventData>"),L"<Data Name=\"TargetUserSid\">"+sid+
                L"</Data><Data Name=\"TargetLogonId\">0x123</Data><Data Name=\"SubjectUserName\">Local</Data>");
            return Decode(sample,false);
        };
        const auto system=asSystem(4624,2,L"S-1-5-90-0-1");
        check(system.kind=="system-login" && system.account=="DWM-1" && DetailValue(system.detail,"Logon session")=="0x123",
            "Verified Windows desktop session is distinct from the initiating account");
        check(asSystem(4624,2,L"S-1-5-21-111").kind=="login" && asSystem(4624,10,L"S-1-5-90-0-1").kind=="remote" &&
            asSystem(4625,2,L"S-1-5-90-0-1").kind=="failure","A Windows-like name cannot suppress remote or failed authentication");
        Model aliases;
        aliases.ownerSid="S-1-5-21-100";
        aliases.localAliases["alias@example.com"]=true;
        const Text detail="Security   /   Event 4624\nLogon type   11\nSource IP   127.0.0.1\nAccount   alias@example.com";
        Row primary{"Security/1","Sign-in","",detail+"\nTarget SID   S-1-5-21-100\nLogon session   0x10\nLinked session   0x20",Review,t,false,"login"};
        Row linked=primary;
        linked.detail=detail+"\nTarget SID   S-1-5-21-100\nLogon session   0x20\nLinked session   0x10";
        check(IncidentKey(Access,primary)==IncidentKey(Access,linked),"Reciprocal logon sessions share one group");
        linked.detail=detail+"\nTarget SID   S-1-5-21-100\nLogon session   0x30\nLinked session   0x10";
        check(IncidentKey(Access,primary)!=IncidentKey(Access,linked),"Different logon sessions keep distinct identities");
        aliases.Record(Access,{"Security/1","Interactive sign-in","",detail,Review,t},"login");
        aliases.history[0].read=true;
        aliases.Record(Access,{"Security/2","Interactive sign-in","",detail+"\nTarget SID   S-1-5-21-101",Review,t+1},"login");
        aliases.Record(Tampering,{"System/3","Unexpected shutdown reported","","",Review,t+2},"gap");
        aliases.ReassessAccess();
        check(aliases.history[0].read && aliases.history[0].row.level==Info && aliases.history[1].row.level==Review &&
            aliases.history[2].row.level==Info,"Historical identity correction preserves acknowledgments and explicit SID mismatches");
    }
    m.Compare("Services",{{"A",{"Test","a","Auto","1",{}}}},t);
    auto size=m.history.size();
    m.Compare("Services",{{"A",{"Test","a","Auto","1",{}}}},t+1);
    check(m.history.size()==size,"Baseline is silent");
    m.Compare("Services",{{"A",{"Test","b","Auto","2",{}}}},t+2);
    m.Recognize("Services/A");
    check(m.history.back().row.recognized,"Recognized entry");
    m.Compare("Services",{},t+3);
    check(!m.history.back().row.recognized && m.history.back().row.title.find("Removed")!=Text::npos,"Recognition does not hide future changes");
    m.ObserveDevices({{"one",{}}},t);
    m.ObserveDevices({{"one",{}},{"two",{}}},t+1);
    m.Recognize("two");
    m.devices["two"].alias="Test device";
    m.ObserveDevices({},t+2);
    check(m.devices.size()==2 && m.devices.at("two").known,"Device history preserved");
    m.running=true;
    m.policy.days=7;
    m.policy.discovery=Discovery::Manual;
    m.policy.gaming=true;
    auto folder=std::filesystem::temp_directory_path() / (L"RexSecurityTest-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    const auto file=folder / L"test.dat";
    Model restored;
    Entry saved{"Sample","C:\\sample.exe","Sample   /   Manual   ","command",{}};
    saved.fields={{"Start mode","Manual"},{"Permissions","acl"}};
    m.Compare("Services",{{"Sample",saved}},t+1000);
    m.Record(Access,{"session/lock","Locked","Today   /   Rex session","Observed by Rex in this Windows session.",Info,t},"lock");
    check(m.Save(file) && restored.Load(file) && restored.running && restored.policy.days==7 &&
        restored.history.size()==m.history.size() && restored.devices["two"].alias=="Test device","Protected local round trip");
    check(restored.policy.gaming && restored.policy.discovery==Discovery::Manual,"Persist new preferences");
    restored.Compare("Services",{{"Sample",saved}},t+1010);
    check(restored.history.size()==m.history.size() && restored.alerts.empty() &&
        restored.baseline.at("Services").at("Sample").fields==saved.fields,"Restart preserves comparison fields without replay");
    const auto exportFile=folder/L"timeline.json";
    check(m.Export(exportFile) && !m.Export(file),"Export only to JSON files");
    {
        std::ifstream stream(exportFile);
        auto data=nlohmann::json::parse(stream,nullptr,false);
        check(!data.is_discarded() && data.size()==2 && data.contains("exportedAt") && data.at("events").size()==m.history.size() &&
              data.at("events").back().at("section")=="Login & access" && data.at("events").back().at("title")=="Locked" &&
              !data.contains("devices") && !data.contains("baseline"),"Export only events and export timestamp");
    }
    std::filesystem::remove(exportFile);
    check(!restored.history.empty() && restored.history.back().row.summary=="Today   /   Local session" &&
        restored.history.back().row.detail=="Observed in this Windows session.","Migrate saved session text");
    std::ofstream(file,std::ios::binary|std::ios::trunc)<<"corrupt";
    check(!restored.Load(file) && restored.running,"Reject invalid storage without losing live data");
    std::filesystem::remove(file);
    std::filesystem::remove(folder);
    m.Trim(t+9*86400);
    check(m.history.empty() && m.seen.empty() && m.devices.empty(),"Retention");
    return errors ? 1 : 0;
}
