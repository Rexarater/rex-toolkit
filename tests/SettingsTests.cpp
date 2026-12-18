#include "SettingsCore.h"
#include "AppearanceModel.h"
#include "SettingsWindows.h"
#include "SettingsButton.h"
#include <iostream>
#define CHECK(expr) do { if (!(expr)) { std::cerr << "Failed at line " << __LINE__ << ": " #expr; return 1; } } while (0)

static int clicks=0, tabs=0;

static LRESULT CALLBACK TestParent(HWND window,UINT message,WPARAM wp,LPARAM lp)
{
    if (message==WM_COMMAND && LOWORD(wp)==12000 && HIWORD(wp)==BN_CLICKED) ++clicks;
    if (message==WM_KEYDOWN && wp==VK_TAB) ++tabs;
    return DefWindowProcW(window,message,wp,lp);
}

static int TestSettingsButton()
{
    HINSTANCE instance=GetModuleHandleW(nullptr);
    WNDCLASSW parentClass{};
    parentClass.hInstance=instance;
    parentClass.lpszClassName=L"SettingsPaintFixture";
    parentClass.lpfnWndProc=TestParent;
    CHECK(RegisterClassW(&parentClass));
    HWND parent=CreateWindowExW(0,parentClass.lpszClassName,L"",WS_POPUP|WS_CLIPCHILDREN,
        0,0,320,160,nullptr,nullptr,instance,nullptr);
    CHECK(parent);
    HWND button=rex::settings::CreateSettingsButton(parent,instance,12000);
    CHECK(button);
    SetWindowPos(button,nullptr,10,10,200,38,SWP_NOACTIVATE|SWP_NOZORDER|SWP_NOREDRAW|SWP_SHOWWINDOW);

    // Replay label and state changes on a reused accessibility button. Windows
    // must leave the host's pixels alone even when explicitly asked to draw.
    HDC screen=GetDC(parent);
    HDC dc=CreateCompatibleDC(screen);
    HBITMAP bitmap=CreateCompatibleBitmap(screen,200,38);
    CHECK(screen && dc && bitmap);
    auto original=SelectObject(dc,bitmap);
    RECT bounds{0,0,200,38};
    const COLORREF background=RGB(29,36,49);
    SetDCBrushColor(dc,background);
    FillRect(dc,&bounds,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    for (const wchar_t* name:{L"General, selected",L"Notifications",L"Show system tray icon, On"})
    {
        CHECK(SetWindowTextW(button,name));
        EnableWindow(button,FALSE);
        EnableWindow(button,TRUE);
        wchar_t text[64]{};
        CHECK(GetWindowTextW(button,text,64) && wcscmp(text,name)==0);
        SendMessageW(button,WM_ERASEBKGND,reinterpret_cast<WPARAM>(dc),0);
        SendMessageW(button,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);
        for (int y=0;y<38;y+=3)
            for (int x=0;x<200;x+=3) CHECK(GetPixel(dc,x,y)==background);
    }
    SendMessageW(button,WM_KEYDOWN,VK_TAB,0);
    SendMessageW(button,BM_CLICK,0,0);
    CHECK(tabs==1 && clicks==1);
    SelectObject(dc,original);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(parent,screen);
    DestroyWindow(parent);
    UnregisterClassW(parentClass.lpszClassName,instance);
    return 0;
}

static int TestAppearance()
{
    using namespace rex::studio;
    Look original;
    original.theme=AppTheme::HighContrast;
    original.settings.imageRelativePath=L"backgrounds\\custom_background_008.jpg";
    original.settings.highlightColor=RGB(255,6,6);
    original.settings.customHighlightColorEnabled=true;
    original.settings.backgroundType=BackgroundType::CustomImage;
    original.settings.offsetX=-70;
    original.settings.vignetteAlpha=130;
    original.settings.scale=110;
    original.settings.middle=true;
    original.settings.angle=135;
    original.clock=ClockFormat::Friendly12;
    original.columns=4;
    // Workspace uses the available width at logical DPI, with desktop gutters.
    CHECK(WorkspaceWidth(920,96)==872);
    CHECK(WorkspaceWidth(1920,96)==1620);
    CHECK(WorkspaceWidth(2560,96)==2073);
    CHECK(WorkspaceWidth(3840,192)==3240);
    History edits;
    CHECK(!edits.Target(-1) && !edits.Target(1));
    for(int n=0;n<40;++n)
    {
        auto snapshot=original;
        snapshot.settings.opacity=n;
        edits.Record(snapshot);
    }
    auto current=original;
    for(int n=39;n>=8;--n)
    {
        CHECK(edits.Target(-1) && edits.Target(-1)->settings.opacity==n);
        auto previous=*edits.Target(-1);
        edits.Record(current,-1);
        current=previous;
    }
    CHECK(!edits.Target(-1) && edits.Target(1)->settings.opacity==9);
    auto redo=*edits.Target(1);
    edits.Record(current,1);
    CHECK(edits.Target(-1)->settings.opacity==8 && edits.Target(1)->settings.opacity==10);
    edits.Record(redo);
    CHECK(!edits.Target(1));
    auto frame=OriginalFrame(original.settings);
    CHECK(frame.offsetX==-70 && frame.opacity==100 && frame.vignetteAlpha==0 &&
        !frame.protectReadability && !frame.tintStrength && !frame.blur && !frame.darken);
    CHECK(original.settings.vignetteAlpha==130);
    for(int index=0;index<3;++index)
    {
        auto style=original.settings;
        ApplyStyle(style,index);
        CHECK(MatchingStyle(style)==index && style.scale==110 && style.offsetX==-70);
        style.glowRadius--;
        CHECK(MatchingStyle(style)==-1);
    }
    auto encoded=Encode(original);
    CHECK(encoded.dump().find("backgrounds")==std::string::npos);
    Look restored;
    CHECK(Decode(Parse(encoded.dump()),restored));
    CHECK(Encode(restored)==encoded && restored.settings.imageRelativePath.empty());
    Look legacy;
    legacy.settings.opacity=92;
    CHECK(Decode(Encode(original,true),legacy,true));
    CHECK(legacy.settings.opacity==92 && legacy.settings.vignetteAlpha==130 && legacy.settings.scale==110);
    CHECK(!SafePath(L"backgrounds\\..\\outside.png") && !SafePath(L"C:\\path.jpg"));
    CHECK(SafePath(original.settings.imageRelativePath));
    for(const auto& bad:std::vector<Json>{{{"version",2}},{{"scale",95}},{{"clock",7}},{{"stop",0}},{{"highlightColor",-1}},
        {{"theme",true}},{{"backgroundType",4}},{{"offsetX",101}},{{"angle",360}},{{"imageRelativePath","../outside"}},
        {{"columns",7}},{{"scale",1e19}},{{"glowRadius",999}},{{"imageZoom","100"}},{{"opacity",1.25}}})
    {
        auto modified=encoded;
        modified.update(bad);
        CHECK(!Decode(modified,restored));
        CHECK(Encode(restored)==encoded);
    }
    CHECK(!Parse("{\"version\":1,\"version\":2}").is_object());
    CHECK(!Parse(std::string(10000,'[')).is_array());
    CHECK(ParseColor(L"#FF0606")==RGB(255,6,6) && Hex(RGB(0,9,20))==L"#000914");
    CHECK(!ParseColor(L"#12") && !ParseColor(L"00000g") && !ParseColor(L"1234567"));
    for(int i=0;i<=255;i+=3)
    {
        auto color=RGB(i,i,i);
        CHECK(Contrast(color,Foreground(color,RGB(245,245,245)))>=4.5);
    }
    Wallpaper w;
    CHECK(ImageScale(1920,1080,800,1600,w)==2.4);
    w.fit=true;
    CHECK(ImageScale(1920,1080,800,1600,w)==0.675);
    w.imageRotation=90;
    CHECK(std::abs(ImageScale(1920,1080,800,1600,w)-1.2)<1e-6);
    // Old preset IDs must still deserialize their own effective adjustments.
    legacy={};
    legacy.settings.preset=BackgroundPreset::Cinematic;
    legacy.settings.opacity=58;
    legacy.settings.tintStrength=62;
    CHECK(Decode(Encode(legacy),restored) && Encode(legacy)==Encode(restored));
    CHECK(int(restored.settings.preset)==3 && int(BackgroundPreset::Minimal)==5);
    std::vector<Wallpaper> finishes;
    for(int i=0;i<=int(BackgroundPreset::Monochrome);++i)
    {
        w.protectReadability=true;
        w.tintStrength=98;
        w.saturation=-22;
        w.offsetX=17;
        Finish(w,BackgroundPreset(i));
        CHECK(w.vignetteAlpha==vignetteLevels[int(w.vignette)]);
        CHECK(w.tintStrength==0 && w.blendWithTheme && w.fit && w.offsetX==17 && w.imageRotation==90);
        CHECK(w.protectReadability==(w.preset!=BackgroundPreset::Original));
        if(w.preset==BackgroundPreset::Original) CHECK(SameFinish(w,OriginalFrame(w)));
        if(w.preset==BackgroundPreset::Monochrome) CHECK(w.saturation==-100);
        for(const auto& other:finishes) CHECK(!SameFinish(w,other));
        finishes.push_back(w);
        static_cast<Wallpaper&>(legacy.settings)=w;
        CHECK(Decode(Encode(legacy),restored) && Encode(legacy)==Encode(restored));
        auto edited=w;
        ++edited.opacity;
        CHECK(!SameFinish(edited,w));
    }
    return 0;
}

int main()
{
    CHECK(TestAppearance()==0);
    CHECK(TestSettingsButton()==0);
    using namespace rex::settings;
    Portable settings;
    settings.columns=6;
    settings.allTools=true;
    settings.prefs.shortcut='B';
    settings.prefs.checked=12345;
    settings.prefs.minimized=false;
    settings.prefs.security=false;
    std::string valid=settings.Encode();
    CHECK(valid.find("shortcut")==std::string::npos && valid.find("checked")==std::string::npos &&
        valid.find("minimized")==std::string::npos);
    Portable other;
    other.prefs.shortcut='X';
    CHECK(other.Decode(valid,6));
    CHECK(other.allTools && other.columns==6 && !other.prefs.security && other.prefs.shortcut=='X' && other.prefs.minimized);
    CHECK(!other.Decode("{\"columns\":2,"+valid.substr(1),6));
    CHECK(!other.Decode(std::string(17000,' ')+valid,6));
    CHECK(!other.Decode(std::string(25000,'['),6));
    CHECK(!other.Decode("{bad",6) && !other.Decode("{}",6));
    using Json=nlohmann::json;
    for (auto bad: {Json{{"version",2}},Json{{"columns",0}},Json{{"columns",7}},Json{{"columns",1.5}},
        Json{{"columns",4294967298ull}},Json{{"format","other"}},Json{{"security",1}},
        Json{{"tray","yes"}},Json{{"automatic",nullptr}},Json{{"settings",Json::object()}},
        Json{{"closeToTray",true},{"ask",true}},Json{{"defaultOutputFolder","C:\\test"}},Json{{"shortcut",33}}})
    {
        auto broken=Json::parse(valid);
        broken.update(bad);
        CHECK(!other.Decode(broken.dump(),6));
        CHECK(other.Encode()==valid);
    }
    Preferences prefs;
    prefs.desktop=false;
    for (int i=0;i<9;++i) CHECK(!prefs.Enabled(Source(i)));
    prefs.desktop=true;
    prefs.downloads=false;
    CHECK(!prefs.Enabled(Source::Downloads) && !prefs.Enabled(Source::Transfer) && prefs.Enabled(Source::Security));
    prefs.tasks=false;
    CHECK(!prefs.Enabled(Source::Conversion) && !prefs.Enabled(Source::Compression));
    History history;
    CHECK(!history.Waiting());
    for (int i=0;i<64;++i) history.Add(Source::Security,i,Delivery::Deferred);
    CHECK(history.Waiting() && history.pending[0]==64 && history.recent.size()==32 && history.recent.back().when==32);

    auto root=fs::current_path()/(L"settings-test-"+std::to_wstring(GetCurrentProcessId()));
    CHECK(fs::create_directory(root));
    CHECK(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)));
    wchar_t executable[MAX_PATH]{};
    CHECK(GetModuleFileNameW(nullptr,executable,MAX_PATH)>0);
    const auto link=root/L"Rex's Toolkit.lnk";
    CHECK(ShortcutAt(executable,link,false)==LinkState::Missing);
    CHECK(ShortcutAt(executable,link,true)==LinkState::Owned);
    CHECK(ShortcutAt(executable,link,false)==LinkState::Owned);
    CHECK(ShortcutAt(root/L"other.exe",link,true)==LinkState::Unavailable && fs::exists(link));
    CHECK(ShortcutAt(executable,link,true)==LinkState::Missing);
    std::ofstream(link)<<"unrelated";
    CHECK(ShortcutAt(executable,link,true)==LinkState::Unavailable && fs::exists(link));
    fs::remove(link);
    CoUninitialize();
    const auto path=root/L"settings.txt";
    std::string previous,read;
    CHECK(Writable(root) && !Writable(root/L"missing") && !Writable(L"relative"));
    CHECK(WritePreferences(path,"first",previous));
    std::string stale=previous;
    CHECK(WritePreferences(path,"second",previous));
    CHECK(!WritePreferences(path,"stale",stale));
    CHECK(ReadPreferences(path,read) && read=="second");
    HANDLE locked=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    CHECK(locked!=INVALID_HANDLE_VALUE);
    CHECK(!WritePreferences(path,"locked",previous));
    CloseHandle(locked);
    CHECK(previous=="second" && ReadPreferences(path,read) && read==previous);

    const auto art=root/L"art";
    fs::create_directory(art);
    std::ofstream(art/L"v1-ff.img")<<"cache";
    std::ofstream(art/L"v1-not-cache.img")<<"keep";
    std::ofstream(root/L"v1-ff.img")<<"user";
    auto sizes=Measure(root,art);
    CHECK(!sizes.partial && sizes.bytes==19 && sizes.removable==5);
    CHECK(Measure(root,art,4).removed==0);
    auto artwork=art/L"v1-ff.img";
    locked=CreateFileW(artwork.c_str(),GENERIC_READ,0,nullptr,OPEN_EXISTING,0,nullptr);
    CHECK(locked!=INVALID_HANDLE_VALUE && Measure(root,art,5).removed==0);
    CloseHandle(locked);
    CHECK(Measure(root,art,5).removed==5 && !fs::exists(artwork));
    CHECK(Measure(root,art).bytes==14);
    fs::remove(art/L"v1-not-cache.img");
    fs::remove(root/L"v1-ff.img");
    fs::remove(path);
    fs::remove(art);
    CHECK(fs::remove(root));
    return 0;
}
