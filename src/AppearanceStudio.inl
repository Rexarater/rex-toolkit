#include <bcrypt.h>

namespace
{
using StudioText = std::wstring;
struct StudioPrompt
{
    StudioText title, value;
    HFONT font;
    HBRUSH input;
};
INT_PTR CALLBACK StudioInputProc(HWND dialog,UINT msg,WPARAM w,LPARAM l)
{
    auto p=reinterpret_cast<StudioPrompt*>(GetWindowLongPtrW(dialog,DWLP_USER));
    if(msg==WM_INITDIALOG)
    {
        p=reinterpret_cast<StudioPrompt*>(l);
        SetWindowLongPtrW(dialog,DWLP_USER,l);
        SetWindowTextW(dialog,p->title.c_str());
        HWND field=GetDlgItem(dialog,IDC_STUDIO_FIELD);
        SendMessageW(field,EM_SETLIMITTEXT,40,0);
        SetWindowTextW(field,p->value.c_str());
        SendMessageW(field,EM_SETSEL,0,-1);
        SetFocus(field);
        return FALSE;
    }
    if(!p) return FALSE;
    switch(msg)
    {
    case WM_ERASEBKGND:return TRUE;
    case WM_PAINT:
    {
        PAINTSTRUCT ps{};
        HDC dc=BeginPaint(dialog,&ps);
        RECT bounds{};
        GetClientRect(dialog,&bounds);
        FillSolidRect(dc,bounds,kPanelBackground);
        StrokeRoundRect(dc,bounds,8,kBorder);
        RECT edit{};
        GetWindowRect(GetDlgItem(dialog,IDC_STUDIO_FIELD),&edit);
        MapWindowPoints(nullptr,dialog,reinterpret_cast<POINT*>(&edit),2);
        SetBkMode(dc,TRANSPARENT);
        DrawTextLine(dc,p->title.c_str(),{edit.left,0,edit.right,edit.top},p->font,kTextPrimary,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
        EndPaint(dialog,&ps);
        return TRUE;
    }
    case WM_CTLCOLOREDIT:
        SetBkColor(reinterpret_cast<HDC>(w),kInputBackground);
        SetTextColor(reinterpret_cast<HDC>(w),kTextPrimary);
        return reinterpret_cast<INT_PTR>(p->input);
    case WM_DRAWITEM:
    {
        auto d=reinterpret_cast<DRAWITEMSTRUCT*>(l);
        FillSolidRect(d->hDC,d->rcItem,kPanelBackground);
        rex::ui::PaintButton(d->hDC,d->rcItem,d->CtlID==IDOK?L"Apply":L"Cancel",p->font,GetDpiForWindow(dialog),
            ComponentPalette(),{(d->itemState&ODS_FOCUS)!=0,(d->itemState&ODS_SELECTED)!=0},
            {d->CtlID==IDOK?rex::ui::ButtonRole::Primary:rex::ui::ButtonRole::Neutral});
        return TRUE;
    }
    case WM_COMMAND:
        if(LOWORD(w)!=IDOK && LOWORD(w)!=IDCANCEL) return FALSE;
        if(LOWORD(w)==IDOK) p->value=GetWindowTextString(GetDlgItem(dialog,IDC_STUDIO_FIELD));
        EndDialog(dialog,LOWORD(w));
        return TRUE;
    }
    return FALSE;
}

std::optional<StudioText> StudioAsk(HWND owner,const StudioText& title,const StudioText& value)
{
    StudioPrompt p{title,value,CreateUiFont(GetDpiForWindow(owner),11,FW_SEMIBOLD),CreateSolidBrush(kInputBackground)};
    auto result=DialogBoxParamW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(IDD_STUDIO_INPUT),owner,StudioInputProc,reinterpret_cast<LPARAM>(&p));
    DeleteObject(p.font);
    DeleteObject(p.input);
    if(result!=IDOK) return {};
    return p.value;
}

AppTheme WindowsPalette(const AppearanceSettings& a,AppTheme fallback)
{
    DWORD light=1,size=sizeof(light);
    if(!a.followWindows || RegGetValueW(HKEY_CURRENT_USER,L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
        L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&size)!=ERROR_SUCCESS) return fallback;
    return AppTheme(light?a.light:a.dark);
}
}

void ToolkitApp::SyncWindowsTheme()
{
    BOOL motion=TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&motion,0);
    systemMotion_=motion!=FALSE;
    auto theme=WindowsPalette(appSettings_.appearance,appSettings_.theme);
    if(theme!=appSettings_.theme)
    {
        appSettings_.theme=theme;
        InvalidateAppearanceBackgroundCache();
        ApplyTheme();
        InvalidateToolCardCache();
        if(bodyFont_) RecalculateLayout();
    }
}

bool ToolkitApp::SmoothScrolling() const
{
    const auto& a=appSettings_.appearance;
    return a.smoothScrollingEnabled && !a.reducedMotion && systemMotion_;
}

bool ToolkitApp::EdgeLighting() const
{
    const auto& a=appSettings_.appearance;
    return appActive_ && a.borderEdgeGlowEnabled && !a.reducedMotion && systemMotion_;
}

void ToolkitApp::ConfigureClock(bool visible)
{
    KillTimer(hwnd_,kClockTimerId);
    if(!visible || appSettings_.appearance.hideClock) return;
    SYSTEMTIME now{};
    GetLocalTime(&now);
    int seconds=appSettings_.appearance.seconds ? 1 : 60-now.wSecond;
    SetTimer(hwnd_,kClockTimerId,seconds*1000-now.wMilliseconds+10,nullptr);
    RefreshClockDisplay();
    if(currentPage_==Page::Settings && settingsSection_==SettingsSection::Appearance)
    {
        if(HasArea(studioClock_)) InvalidateRect(hwnd_,&studioClock_,FALSE);
        if(HasArea(studioClockLabel_)) InvalidateRect(hwnd_,&studioClockLabel_,FALSE);
    }
}

UINT ToolkitApp::EffectiveDpi(UINT monitor) const
{
    if(!monitor) monitor=96;
    RECT rc{};
    GetClientRect(hwnd_,&rc);
    int desired=MulDiv(monitor,appSettings_.appearance.scale,100);
    if(desired<=int(monitor) || !rc.right) return desired;
    // Preserve a reachable settings rail and minimum tool workspace.
    return std::max<int>(monitor,std::min({desired,int(rc.right*96/890),int(rc.bottom*96/510)}));
}

void ToolkitApp::ScaleFonts(UINT effective)
{
    if(UINT(dpi_)==effective) return;
    dpi_=effective;
    InvalidateToolCardCache();
    animeSearchCoverCache_.clear();

    DeleteObject(titleFont_);
    DeleteObject(navFont_);
    DeleteObject(headingFont_);
    DeleteObject(bodyFont_);
    DeleteObject(searchInputFont_);
    DeleteObject(monospaceFont_);
    DeleteObject(animeItemFont_);
    DeleteObject(animeBodyFont_);

    titleFont_ = CreateUiFont(dpi_, 17, FW_SEMIBOLD);
    navFont_ = CreateUiFont(dpi_, 12, FW_SEMIBOLD);
    headingFont_ = CreateUiFont(dpi_, 22, FW_SEMIBOLD, L"Bahnschrift SemiBold");
    bodyFont_ = CreateUiFont(dpi_, 11, FW_NORMAL);
    searchInputFont_ = CreateUiFont(dpi_, 12, FW_NORMAL);
    monospaceFont_ = CreateUiFont(dpi_, 10, FW_NORMAL, L"Cascadia Mono");
    animeItemFont_ = CreateUiFont(dpi_, 14, FW_SEMIBOLD);
    animeBodyFont_ = CreateUiFont(dpi_, 12, FW_NORMAL);

    for (HWND edit : { mediaUrlEdit_, mediaFileNameEdit_, videoCompressorTargetEdit_, smartTransferNameEdit_, smartTransferStunEdit_, smartTransferCodeEdit_, allToolsSearchEdit_, reminderTitleEdit_, reminderDateEdit_, reminderTimeEdit_, reminderCategoryEdit_, reminderSearchEdit_, macroNameEdit_ })
    {
        if (!edit)
        {
            continue;
        }
        SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(searchInputFont_), TRUE);
        SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(Dips(8), Dips(6)));
    }
    if (animeSearchEdit_)
    {
        SendMessageW(animeSearchEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(searchInputFont_), TRUE);
        SendMessageW(animeSearchEdit_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(Dips(8), Dips(6)));
    }
    if (animeImportEdit_)
    {
        SendMessageW(animeImportEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(searchInputFont_), TRUE);
        SendMessageW(animeImportEdit_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(Dips(8), Dips(6)));
    }
    if (animeNotesEdit_)
    {
        SendMessageW(animeNotesEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(monospaceFont_), TRUE);
        SendMessageW(animeNotesEdit_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(Dips(4), Dips(4)));
    }
    if (reminderNotesEdit_)
    {
        SendMessageW(reminderNotesEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(monospaceFont_), TRUE);
        SendMessageW(reminderNotesEdit_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(Dips(4), Dips(4)));
    }
}

ToolkitApp::Look ToolkitApp::CurrentLook() const
{
    return {appSettings_.appearance,appSettings_.theme,appSettings_.clockFormat,appSettings_.toolGridColumns};
}

void ToolkitApp::SetLook(const Look& look)
{
    appSettings_.appearance=look.settings;
    appSettings_.theme=WindowsPalette(look.settings,look.theme);
    appSettings_.clockFormat=look.clock;
    appSettings_.toolGridColumns=look.columns;
}

void ToolkitApp::ApplyLook(const Look& previous)
{
    auto& a=appSettings_.appearance;
    materialTiles_={};
    bool changed=previous.settings.imageRelativePath!=a.imageRelativePath;
    if(changed) { InvalidateAppearanceBackgroundCache(true); finishKey_.clear(); }
    // The compositor uses the palette's built-in tint. Changing the control
    // accent alone must not replace a full-resolution wallpaper with a draft.
    if(!changed)
    {
        auto old=previous, now=CurrentLook();
        static_cast<ThemePreferences&>(old.settings)=a;
        static_cast<SurfacePreferences&>(old.settings)=a;
        old.clock=now.clock;
        old.columns=now.columns;
        if(rex::studio::Encode(old)!=rex::studio::Encode(now)) InvalidateAppearanceBackgroundCache();
    }
    if(previous.theme!=appSettings_.theme || a.highlightColor!=previous.settings.highlightColor ||
        a.customHighlightColorEnabled!=previous.settings.customHighlightColorEnabled ||
        (appSettings_.theme==AppTheme::HighContrast && a.backgroundEnabled!=previous.settings.backgroundEnabled))
        ApplyTheme();
    else
        ApplyUiSurfaceAppearance(a);
    if(a.scale!=previous.settings.scale) ScaleFonts(EffectiveDpi(GetDpiForWindow(hwnd_)));
    if(!SmoothScrolling()) StopSmoothScroll();
    InvalidateToolCardCache();
    RecalculateLayout();
    ConfigureClock(IsWindowVisible(hwnd_) && !IsIconic(hwnd_));
    InvalidateRect(hwnd_,nullptr,FALSE);
}

void ToolkitApp::CommitLook(Look next,int historyStep)
{
    auto old=CurrentLook();
    next.settings.vignette=BackgroundVignette(next.settings.vignetteAlpha<23?0:next.settings.vignetteAlpha<65?1:next.settings.vignetteAlpha<108?2:3);
    if(!historyStep && old.settings.imageRelativePath==next.settings.imageRelativePath &&
       rex::studio::Encode(old)==rex::studio::Encode(next))
    {
        if(previewPreset_>=0)
        {
            PreviewPreset(-1);
            RecalculateLayout();
            InvalidateRect(hwnd_,nullptr,FALSE);
        }
        return;
    }
    SetLook(next);
    auto recent=recentColors_;
    auto images=recentImages_;
    auto remember=[](auto& list,const auto& value,size_t limit){
        list.erase(std::remove(list.begin(),list.end(),value),list.end());
        list.insert(list.begin(),value);
        if(list.size()>limit) list.resize(limit);
    };
    if(next.settings.customHighlightColorEnabled && next.settings.highlightColor!=old.settings.highlightColor)
        remember(recentColors_,next.settings.highlightColor,6);
    if(!next.settings.imageRelativePath.empty() && next.settings.imageRelativePath!=old.settings.imageRelativePath)
        remember(recentImages_,next.settings.imageRelativePath,4);
    if(!SaveAppSettings())
    {
        studioSave_=StudioSave::Failed;
        InvalidateRect(hwnd_,nullptr,FALSE);
        recentColors_=recent;
        recentImages_=images;
        SetLook(old);
        SettingsError(hwnd_,L"Could not save Appearance. Your previous settings are still active.");
        return;
    }
    ++appearanceRevision_;
    studioSave_=StudioSave::Saved;
    studioHistory_.Record(old,historyStep);
    PreviewPreset(-1);
    compareOriginal_=false;
    ApplyLook(old);
}

void ToolkitApp::DraftLook()
{
    if(draftWallpaper_) InvalidateAppearanceBackgroundCache();
    ApplyUiSurfaceAppearance(appSettings_.appearance);
    if(!draftWallpaper_) materialTiles_={};
    if(!appearancePreviewRedrawPending_)
    {
        appearancePreviewRedrawPending_=true;
        SetTimer(hwnd_,kAppearancePreviewTimerId,kAppearancePreviewRedrawMs,nullptr);
    }
}

void ToolkitApp::FinishLook()
{
    KillTimer(hwnd_,kAppearanceApplyTimerId);
    KillTimer(hwnd_,kAppearancePreviewTimerId);
    appearancePreviewRedrawPending_=false;
    if(!beforeDraft_) return;
    auto next=CurrentLook();
    SetLook(*beforeDraft_);
    beforeDraft_.reset();
    if(draftWallpaper_) InvalidateAppearanceBackgroundCache();
    draftWallpaper_=false;
    ApplyUiSurfaceAppearance(appSettings_.appearance);
    if(rex::studio::Encode(next)==rex::studio::Encode(CurrentLook()))
    {
        InvalidateRect(hwnd_,nullptr,FALSE);
        return;
    }
    CommitLook(next);
}

void ToolkitApp::StartAdjustment(POINT point)
{
    if(beforeDraft_) FinishLook();
    bool behindHeader=point.y<studioBodyTop_;
    if(!behindHeader && IsPointInRect(gradientStrip_,point) && appSettings_.appearance.middle)
    {
        int x=gradientStrip_.left+MulDiv(gradientStrip_.right-gradientStrip_.left,appSettings_.appearance.stop,100);
        if(std::abs(point.x-x)<=Dips(9))
        {
            selectedStop_=1;
            beforeDraft_=CurrentLook();
            draftWallpaper_=true;
            activeAdjustment_=Adjustment{gradientStrip_,[this](int n){appSettings_.appearance.stop=std::clamp(n,1,99);},0,100,true};
            SetCapture(hwnd_);
            InvalidateRect(hwnd_,nullptr,FALSE);
            return;
        }
    }
    if((canvasPinned_ || !behindHeader) && IsPointInRect(settingsAppearancePreviewCanvasRect_,point) && appearanceSourceBitmap_)
    {
        beforeDraft_=CurrentLook();
        draftWallpaper_=true;
        appearancePreviewDragging_=true;
        appearancePreviewDragStart_=point;
        appearancePreviewDragStartOffsetX_=appSettings_.appearance.offsetX;
        appearancePreviewDragStartOffsetY_=appSettings_.appearance.offsetY;
        SetCapture(hwnd_);
        return;
    }
    for(int i=0;i<int(adjustments_.size());++i)
    {
        auto& adjustment=adjustments_[i];
        if((behindHeader && i>=pinnedAdjustments_) || !IsPointInRect(adjustment.bounds,point)) continue;
        activeAdjustment_=adjustment;
        draftWallpaper_=adjustment.wallpaper;
        beforeDraft_=CurrentLook();
        SetCapture(hwnd_);
        UpdateAppearanceSliderFromPoint(point);
        return;
    }
}

void ToolkitApp::UpdateAppearanceSliderFromPoint(POINT point)
{
    if(!activeAdjustment_) return;
    auto& a=*activeAdjustment_;
    auto w=std::max(1L,a.bounds.right-a.bounds.left);
    a.set(a.low+MulDiv(std::clamp(point.x-a.bounds.left,0L,w),a.high-a.low,w));
    DraftLook();
}

void ToolkitApp::EditStudioHex(RECT bounds)
{
    studioHexEdit_=CreateWindowExW(0,L"EDIT",rex::studio::Hex(kAccent).c_str(),
        WS_CHILD|ES_AUTOHSCROLL,bounds.left+Dips(38),bounds.top+Dips(8),
        bounds.right-bounds.left-Dips(42),Dips(23),hwnd_,nullptr,instance_,nullptr);
    if(!studioHexEdit_){StudioColor(3,true);return;}
    SendMessageW(studioHexEdit_,WM_SETFONT,reinterpret_cast<WPARAM>(bodyFont_),FALSE);
    // Don't truncate an invalid paste to a valid six-digit prefix.
    SendMessageW(studioHexEdit_,EM_SETLIMITTEXT,32,0);
    SendMessageW(studioHexEdit_,EM_SETSEL,0,-1);
    ShowWindow(studioHexEdit_,SW_SHOW);
    SetFocus(studioHexEdit_);
}

bool ToolkitApp::FinishStudioHex(bool apply,bool validate)
{
    if(!studioHexEdit_)return true;
    HWND control=studioHexEdit_;
    auto color=rex::studio::ParseColor(GetWindowTextString(control));
    if(apply && validate && !color)
    {
        MessageBeep(MB_ICONWARNING);
        SendMessageW(control,EM_SETSEL,0,-1);
        return false;
    }
    studioHexEdit_=nullptr;
    if(GetFocus()==control)SetFocus(hwnd_);
    DestroyWindow(control);
    if(apply && color && *color!=kAccent)
    {
        auto next=CurrentLook();
        next.settings.highlightColor=*color;
        next.settings.customHighlightColorEnabled=true;
        CommitLook(next);
    }
    InvalidateRect(hwnd_,nullptr,FALSE);
    return true;
}

void ToolkitApp::StudioColor(int target,bool hex)
{
    auto look=CurrentLook();
    auto& a=look.settings;
    auto& value=target==0?a.gradientColor1:target==1?a.middleColor:target==2?a.gradientColor2:a.highlightColor;
    if(target==3 && !a.customHighlightColorEnabled) value=kAccent;
    if(hex)
    {
        auto input=StudioAsk(hwnd_,L"HEX color (#RRGGBB)",rex::studio::Hex(value));
        if(!input) return;
        auto color=rex::studio::ParseColor(*input);
        if(!color) { SettingsError(hwnd_,L"Use six hexadecimal digits, for example #479FED.");return; }
        value=*color;
    }
    else
    {
        static COLORREF custom[16]{};
        CHOOSECOLORW chooser{sizeof(chooser)};
        chooser.hwndOwner=hwnd_;
        chooser.lpCustColors=custom;
        chooser.rgbResult=value;
        chooser.Flags=CC_FULLOPEN|CC_RGBINIT;
        if(!ChooseColorW(&chooser)) return;
        value=chooser.rgbResult;
    }
    if(target==3) a.customHighlightColorEnabled=true;
    CommitLook(look);
}

// A portable preset is one bounded JSON line and optionally one raster image.
// No archive, external filename, shell command or path from the sender.
namespace rex::studio
{
namespace fs=std::filesystem;
constexpr size_t imageLimit=64*1024*1024, headerLimit=16384;
inline bool ReadBounded(const fs::path& path,std::string& bytes,size_t limit)
{
    std::ifstream stream(path,std::ios::binary|std::ios::ate);
    if(!stream || stream.tellg()<=0 || uint64_t(stream.tellg())>limit) return false;
    bytes.resize(size_t(stream.tellg()));
    stream.seekg(0);
    return bool(stream.read(bytes.data(),bytes.size()));
}
inline bool ValidName(const std::wstring& s)
{
    return !s.empty() && s.size()<=40 && s.find_first_not_of(L" ")!=s.npos &&
        std::none_of(s.begin(),s.end(),[](wchar_t c){return c<32 || (c>=0x202a && c<=0x202e);});
}
inline std::wstring RasterType(std::string& bytes)
{
    if(bytes.size()<16 || bytes.size()>imageLimit) return {};
    auto starts=[&](const char* signature,size_t n){return !memcmp(bytes.data(),signature,n);};
    std::wstring ext;
    if(starts("\x89PNG\r\n\x1a\n",8)) ext=L".png";
    else if(starts("\xff\xd8\xff",3)) ext=L".jpg";
    else if(starts("BM",2)) ext=L".bmp";
    else if(starts("RIFF",4) && !memcmp(bytes.data()+8,"WEBP",4)) ext=L".webp";
    else return {};
    struct Apartment {
        HRESULT result=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        ~Apartment(){ if(SUCCEEDED(result)) CoUninitialize(); }
    } apartment;
    using Microsoft::WRL::ComPtr;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> converted;
    UINT w=0,h=0;
    if(FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&factory))) ||
       FAILED(factory->CreateStream(&stream)) || FAILED(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(bytes.data()),DWORD(bytes.size()))) ||
       FAILED(factory->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnDemand,&decoder)) ||
       FAILED(decoder->GetFrame(0,&frame)) || FAILED(frame->GetSize(&w,&h)) || !w || !h ||
       w>16384 || h>16384 || uint64_t(w)*h>64000000 ||
       FAILED(factory->CreateFormatConverter(&converted)) ||
       FAILED(converted->Initialize(frame.Get(),GUID_WICPixelFormat32bppPBGRA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom))) return {};
    std::vector<BYTE> data(4*w*64);
    for(UINT y=0;y<h;y+=64)
    {
        WICRect rect{0,INT(y),INT(w),INT(std::min(64u,h-y))};
        if(FAILED(converted->CopyPixels(&rect,w*4,UINT(data.size()),data.data()))) return {};
    }
    return ext;
}

inline bool StoreRaster(const fs::path& folder,std::string& bytes,std::wstring& relative)
{
    auto ext=RasterType(bytes);
    if(ext.empty()) return false;
    BCRYPT_ALG_HANDLE provider=nullptr;
    BYTE digest[32]{};
    if(BCryptOpenAlgorithmProvider(&provider,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0) return false;
    auto result=BCryptHash(provider,nullptr,0,reinterpret_cast<PUCHAR>(bytes.data()),ULONG(bytes.size()),digest,32);
    BCryptCloseAlgorithmProvider(provider,0);
    if(result<0) return false;
    std::wstring filename;
    for(BYTE b:digest)
    {
        constexpr auto alphabet=L"0123456789abcdef";
        filename+=alphabet[b>>4];
        filename+=alphabet[b&15];
    }
    filename+=ext;
    fs::create_directories(folder);
    if(GetFileAttributesW(folder.c_str())&FILE_ATTRIBUTE_REPARSE_POINT) return false;
    auto path=folder/filename;
    if(fs::exists(path))
    {
        std::string existing;
        if((GetFileAttributesW(path.c_str())&FILE_ATTRIBUTE_REPARSE_POINT) || !ReadBounded(path,existing,imageLimit) || existing!=bytes) return false;
    }
    else
    {
        uint64_t total=bytes.size();
        for(const auto& f:fs::directory_iterator(folder)) if(f.is_regular_file()) total+=f.file_size();
        if(total>512ull*1024*1024) return false;
        HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE) return false;
        DWORD written=0;
        bool ok=WriteFile(file,bytes.data(),DWORD(bytes.size()),&written,nullptr) && written==bytes.size() && FlushFileBuffers(file);
        CloseHandle(file);
        if(!ok) {DeleteFileW(path.c_str());return false;}
    }
    relative=(fs::path(L"backgrounds")/filename).wstring();
    return true;
}

inline bool Unpack(const std::string& bytes,Preset& entry,std::string& image)
{
    auto split=bytes.find('\n');
    if(split>headerLimit || bytes.size()-split-1>imageLimit) return false;
    auto meta=Parse(bytes.substr(0,split));
    if(!meta.is_object() || meta.size()!=3 || !meta.contains("name") || !meta["name"].is_string() ||
        !meta.contains("look") || !meta.contains("format") || meta["format"]!="RexToolkit.Appearance.1") return false;
    entry={};
    entry.name=security::Wide(meta["name"].get<std::string>());
    if(!ValidName(entry.name) || !Decode(meta["look"],entry.look)) return false;
    image=bytes.substr(split+1);
    return !image.empty()==(entry.look.settings.backgroundType==BackgroundType::CustomImage);
}
}

void ToolkitApp::RunAssetJob(std::function<bool()> work,std::function<void(bool)> complete)
{
    if(assetJob_.valid())
    {
        SettingsError(hwnd_,L"Another picture or preset is still loading. Try again in a moment.");
        return;
    }
    try {assetJob_=std::async(std::launch::async,std::move(work));}
    catch (...) {complete(false);return;}
    assetComplete_=std::move(complete);
    SetTimer(hwnd_,kAssetTimer,30,nullptr);
    InvalidateRect(hwnd_,nullptr,FALSE);
}

void ToolkitApp::FinishAssetJob()
{
    if(!assetJob_.valid() || assetJob_.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready) return;
    KillTimer(hwnd_,kAssetTimer);
    bool ok=false;
    try {ok=assetJob_.get();} catch(...) {}
    auto callback=std::move(assetComplete_);
    try {callback(ok);} catch(...) {SettingsError(hwnd_,L"Could not finish the picture or preset operation.");}
    if(appearanceSourceReloadPending_) InvalidateAppearanceBackgroundCache();
    InvalidateRect(hwnd_,nullptr,FALSE);
}

void ToolkitApp::SelectWallpaper(std::filesystem::path file)
{
    using namespace rex::studio;
    if(file.empty()) {ChooseAppearanceBackgroundImage();return;}
    auto path=std::make_shared<std::wstring>();
    auto image=std::make_shared<Picture>();
    auto folder=AppearanceBackgroundsDirectory();
    auto revision=appearanceRevision_;
    RunAssetJob([file,folder,path,image]{
        std::string bytes;
        return ReadBounded(file,bytes,imageLimit) && StoreRaster(folder,bytes,*path) &&
            DecodePicture(folder.parent_path()/ *path,*image);
    },[this,path,image,revision](bool ok){
        if(!ok)
        {
            SettingsError(hwnd_,L"Choose a valid PNG, JPEG, BMP or supported WebP up to 64 MB and 64 megapixels. The local library holds up to 512 MB.");
            return;
        }
        if(appearanceRevision_!=revision || beforeDraft_) return;
        auto next=CurrentLook();
        auto& a=next.settings;
        a.imageRelativePath=*path;
        a.backgroundEnabled=true;
        a.backgroundType=BackgroundType::CustomImage;
        a.fit=false;
        a.offsetX=a.offsetY=a.imageRotation=0;
        a.imageZoom=100;
        CommitLook(next);
        if(appSettings_.appearance.imageRelativePath==*path) UsePicture(*image);
    });
}

void ToolkitApp::LoadStudioLibrary()
{
    if(studioLoaded_) return;
    studioLoaded_=true;
    auto path=std::filesystem::path(SettingsDirectory())/L"appearances.json";
    if(!rex::settings::ReadPreferences(path,studioBytes_) || studioBytes_.empty()) return;
    auto data=rex::studio::Parse(studioBytes_);
    if(!data.is_array() || data.size()>32) return;
    for(const auto& item:data)
    {
        rex::studio::Preset entry;
        if(!item.is_object() || !item.contains("name") || !item["name"].is_string() ||
            !item.contains("image") || !item["image"].is_string() || !item.contains("look") ||
            !rex::studio::Decode(item["look"],entry.look)) return;
        entry.name=rex::security::Wide(item["name"].get<std::string>());
        auto& image=entry.look.settings.imageRelativePath;
        image=rex::security::Wide(item["image"].get<std::string>());
        if(!rex::studio::ValidName(entry.name) || (!image.empty() && !rex::studio::SafePath(image))) return;
        studioPresets_.push_back(entry);
    }
}

namespace {
enum StudioAction {SaveNew,ImportLook,ApplySaved,RenameSaved,DuplicateSaved,UpdateSaved,DeleteSaved,ExportSaved};
}
// Preview one preset at a time, without applying settings or saving a draft.
void ToolkitApp::PreviewPreset(int index)
{
    const auto request=++previewRequest_;
    previewPreset_=-1;
    presetImage_.reset();
    if(index<0 || index>=int(studioPresets_.size())) return;
    const auto look=studioPresets_[index].look;
    auto finish=[this,request,index,look](Gdiplus::Bitmap* source){
        if(request!=previewRequest_) return;
        if(look.settings.backgroundEnabled && look.settings.backgroundType!=BackgroundType::Default)
            presetImage_=RenderWallpaper(look.settings,look.theme,source,480,270,clientRect_.right);
        if(presetImage_ && !presetBackdrops_[index])
        {
            auto backdrop=std::make_unique<Gdiplus::Bitmap>(216,122,PixelFormat24bppRGB);
            Gdiplus::Graphics g(backdrop.get());
            g.DrawImage(presetImage_.get(),0,0,216,122);
            presetBackdrops_[index]=std::move(backdrop);
            presetTiles_[index]={};
        }
        previewPreset_=index;
        if(!canvasPinned_) ScrollToOffset(0,false);
        RecalculateLayout();
        InvalidateRect(hwnd_,nullptr,FALSE);
    };
    if(look.settings.backgroundEnabled && look.settings.backgroundType==BackgroundType::CustomImage &&
        (!appearanceSourceBitmap_ || look.settings.imageRelativePath!=appSettings_.appearance.imageRelativePath))
    {
        auto picture=std::make_shared<Picture>();
        auto path=std::filesystem::path(SettingsDirectory())/look.settings.imageRelativePath;
        RunAssetJob([picture,path]{return DecodePicture(path,*picture);},[this,request,picture,finish](bool ok){
            if(request!=previewRequest_) return;
            if(ok) finish(picture->draft?picture->draft.get():picture->full.get());
            else SettingsError(hwnd_,L"Cannot preview this picture. Choose a replacement and update the preset.");
        });
    }
    else finish(draftSource_?draftSource_.get():appearanceSourceBitmap_.get());
}

void ToolkitApp::PresetAction(int action,int index)
{
    using namespace rex::studio;
    try
    {
        LoadStudioLibrary();
        auto entries=studioPresets_;
        if(index>=int(entries.size())) return;
        auto data=Parse(studioBytes_);
        if(!studioBytes_.empty() && (!data.is_array() || data.size()!=entries.size()))
        {SettingsError(hwnd_,L"The preset library could not be read. No presets were changed.");return;}
        Preset entry=index<0 ? Preset{L"My appearance",CurrentLook()} : entries[index];
        auto& a=entry.look.settings;
        if(action==ApplySaved)
        {
            if(a.backgroundType==BackgroundType::CustomImage)
            {
                auto path=fs::path(SettingsDirectory())/a.imageRelativePath;
                auto picture=std::make_shared<Picture>();
                auto revision=appearanceRevision_;
                RunAssetJob([path,picture]{return DecodePicture(path,*picture);},[this,picture,entry,revision](bool ok){
                    if(!ok) {SettingsError(hwnd_,L"The picture is unavailable. Choose it again in Background Studio and update this preset.");return;}
                    if(appearanceRevision_!=revision || beforeDraft_) return;
                    CommitLook(entry.look);
                    if(appSettings_.appearance.imageRelativePath==entry.look.settings.imageRelativePath) UsePicture(*picture);
                });
                return;
            }
            CommitLook(entry.look);
            return;
        }
        if(action==ImportLook || action==ExportSaved)
        {
            wchar_t name[MAX_PATH]{};
            OPENFILENAMEW file{sizeof(file)};
            file.hwndOwner=hwnd_;
            file.lpstrFilter=L"Toolkit appearance (*.rxtheme)\0*.rxtheme\0";
            file.lpstrDefExt=L"rxtheme";
            file.lpstrFile=name;
            file.nMaxFile=MAX_PATH;
            file.Flags=OFN_NOCHANGEDIR|OFN_PATHMUSTEXIST|OFN_EXPLORER;
            if(action==ExportSaved)
            {
                if(a.backgroundType==BackgroundType::CustomImage)
                {
                    if(!SettingsConfirm(hwnd_,L"Include the original picture in this export? It may contain private details and metadata.")) return;
                }
                file.Flags|=OFN_OVERWRITEPROMPT;
                if(!GetSaveFileNameW(&file)) return;
                if(_wcsicmp(fs::path(name).extension().c_str(),L".rxtheme")) {SettingsError(hwnd_,L"Choose a .rxtheme file.");return;}
                Json meta={{"format","RexToolkit.Appearance.1"},{"name",rex::security::Utf8(entry.name)},{"look",Encode(entry.look)}};
                auto source=fs::path(SettingsDirectory())/a.imageRelativePath;
                bool include=a.backgroundType==BackgroundType::CustomImage;
                RunAssetJob([source,include,header=meta.dump(),target=fs::path(name)]{
                    std::string image;
                    if(include && (!ReadBounded(source,image,imageLimit) || RasterType(image).empty()))return false;
                    std::ofstream output(target,std::ios::binary);
                    output<<header<<'\n'<<image;
                    output.close();
                    return bool(output);
                },[this](bool ok){if(!ok)SettingsError(hwnd_,L"Export failed. Check the destination and the 64 MB picture limit.");});
                return;
            }
            file.Flags|=OFN_FILEMUSTEXIST;
            if(!GetOpenFileNameW(&file)) return;
            if(entries.size()>=32){SettingsError(hwnd_,L"Delete a preset to make space.");return;}
            auto imported=std::make_shared<Preset>();
            RunAssetJob([imported,filePath=fs::path(name),folder=AppearanceBackgroundsDirectory()]{
                std::string bytes,image;
                return ReadBounded(filePath,bytes,imageLimit+headerLimit+1) && Unpack(bytes,*imported,image) &&
                    (image.empty() || StoreRaster(folder,image,imported->look.settings.imageRelativePath));
            },[this,imported](bool ok){
                if(!ok || studioPresets_.size()>=32)
                {SettingsError(hwnd_,L"Unsupported preset, invalid picture or full library. Your appearance is unchanged.");return;}
                auto updated=studioPresets_;
                updated.insert(updated.begin(),*imported);
                SaveStudioLibrary(std::move(updated));
            });
            return;
        }
        if(action==SaveNew || action==DuplicateSaved || action==RenameSaved)
        {
            auto name=StudioAsk(hwnd_,L"Preset name",entry.name+(action==DuplicateSaved?L" copy":L""));
            if(!name) return;
            if(!ValidName(*name)) {SettingsError(hwnd_,L"Enter a name up to 40 characters.");return;}
            entry.name=*name;
        }
        if(action==DeleteSaved)
        {
            if(!SettingsConfirm(hwnd_,L"Delete \u201c"+entry.name+L"\u201d? Your current appearance and pictures will stay.")) return;
            entries.erase(entries.begin()+index);
        }
        else if(action==UpdateSaved)
        {
            if(!SettingsConfirm(hwnd_,L"Replace \u201c"+entry.name+L"\u201d with your current appearance?")) return;
            entries[index].look=CurrentLook();
        }
        else if(action==RenameSaved) entries[index]=entry;
        else
        {
            if(entries.size()>=32){SettingsError(hwnd_,L"Keep up to 32 presets. Delete one to make space.");return;}
            entries.insert(entries.begin(),entry);
        }
        SaveStudioLibrary(std::move(entries));
    }
    catch (...) {SettingsError(hwnd_,L"Could not complete the preset operation.");}
}


void ToolkitApp::SaveStudioLibrary(std::vector<rex::studio::Preset> entries)
{
    using namespace rex::studio;
    Json library=Json::array();
    for(auto& p:entries) library.push_back({{"name",rex::security::Utf8(p.name)},{"look",Encode(p.look)},
        {"image",rex::security::Utf8(p.look.settings.imageRelativePath)}});
    fs::create_directories(SettingsDirectory());
    if(!rex::settings::WritePreferences(fs::path(SettingsDirectory())/L"appearances.json",library.dump(),studioBytes_))
    {
        studioSave_=StudioSave::Failed;
        InvalidateRect(hwnd_,nullptr,FALSE);
        SettingsError(hwnd_,L"Could not save the preset library. Check folder access and reopen Settings.");
        return;
    }
    studioSave_=StudioSave::Saved;
    presetTiles_={};
    presetBackdrops_={};
    PreviewPreset(-1);
    studioPresets_=std::move(entries);
    RecalculateLayout();
    InvalidateRect(hwnd_,nullptr,FALSE);
}
