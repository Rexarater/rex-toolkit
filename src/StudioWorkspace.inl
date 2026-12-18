// The preview shares the UI painters and wallpaper. All scene data is local.
namespace
{
struct StudioMaterialScope
{
    UiSurfaceStyle saved=gUiSurfaceStyle;
    int strength=gUiSurfaceOpacity;
    StudioMaterialScope(UiSurfaceStyle style,int value)
    {
        gUiSurfaceStyle=style;
        gUiSurfaceOpacity=value;
    }
    ~StudioMaterialScope() { gUiSurfaceStyle=saved; gUiSurfaceOpacity=strength; }
};

// A new decoded picture clears both keys in UsePicture. Neither the
// comparison nor an untinted finish depends on the custom control accent.
std::string StudioFrameKey(const Wallpaper& a,AppTheme theme,RECT viewport)
{
    return rex::studio::Json::array({PaletteForTheme(theme).appBackground,viewport.right,viewport.bottom,
        a.imageZoom,a.imageRotation,a.offsetX,a.offsetY,a.fit,a.protectReadability}).dump();
}
}

void ToolkitApp::ExpandStudio(bool expand)
{
    StopSmoothScroll();
    studioExpanded_=expand;
    studioHotSample_=-1;
    if(expand) studioRestoreY_=scrollOffsetY_;
    scrollOffsetY_=smoothScrollTargetOffsetY_=expand?0:studioRestoreY_;
    RecalculateLayout();
    if(settingsFocus_>=0)
    {
        const auto action=expand?L"Close preview":L"Expand preview";
        for(size_t i=0;i<settingsItems_.size();++i)
            if(settingsItems_[i].name==action)
            {
                settingsFocus_=int(i);
                if(i<settingsButtons_.size()) SetFocus(settingsButtons_[i]);
                break;
            }
    }
    InvalidateRect(hwnd_,nullptr,FALSE);
}

void ToolkitApp::HoverStudio(POINT point)
{
    if(currentPage_!=Page::Settings || settingsSection_!=SettingsSection::Appearance) return;
    int hot=-1;
    if(point.y>=studioBodyTop_ && activeDropdown_==DropdownKind::None && IsPointInRect(studioSceneRect_,point))
        for(size_t i=0;i<studioSamples_.size();++i)
            if(IsPointInRect(studioSamples_[i],point)) {hot=int(i);break;}
    if(studioHotSample_==hot)return;
    studioHotSample_=hot;
    InvalidateRect(hwnd_,&studioSceneRect_,FALSE);
}

void ToolkitApp::LayoutPreview(HDC dc, RECT r, const Look& look, bool miniature,int presetIndex)
{
    if(!dc || !RectVisible(dc,&r)) return;
    const auto& a=look.settings;
    const auto p=PaletteForTheme(look.theme);
    const auto accent=a.customHighlightColorEnabled?a.highlightColor:p.accent;
    const int w=r.right-r.left,h=r.bottom-r.top;
    const bool canvas=appearanceTab_==AppearanceTab::BackgroundStudio;
    const bool sample=!miniature && !studioExpanded_ && !canvas && previewPreset_>=0;
    const int saved=SaveDC(dc);
    IntersectClipRect(dc,r.left,r.top,r.right,r.bottom);
    FillOpaqueRoundRect(dc,r,0,p.appBackground);
    if(sample && presetImage_)
    {
        Gdiplus::Graphics g(dc);
        g.DrawImage(presetImage_.get(),int(r.left),int(r.top),w,h);
    }
    else if(!miniature && !sample && a.backgroundEnabled)
    {
        if(canvas && compareOriginal_ && a.backgroundType==BackgroundType::CustomImage && appearanceSourceBitmap_)
        {
            const auto key=StudioFrameKey(a,look.theme,clientRect_);
            if(comparisonKey_!=key || !comparisonImage_)
            {
                const int width=std::min(900,w);
                comparisonImage_=RenderWallpaper(rex::studio::OriginalFrame(a),look.theme,
                    appearanceSourceBitmap_.get(),width,std::max(1,MulDiv(width,h,w)));
                comparisonKey_=key;
            }
            if(comparisonImage_)
            {
                Gdiplus::Graphics g(dc);
                g.DrawImage(comparisonImage_.get(),int(r.left),int(r.top),w,h);
            }
        }
        else if(appearanceBackgroundCacheDc_)
        {
            SetStretchBltMode(dc,COLORONCOLOR);
            StretchBlt(dc,r.left,r.top,w,h,appearanceBackgroundCacheDc_,0,0,nativeSize_.cx,nativeSize_.cy,SRCCOPY);
        }
    }
    if(!miniature && canvas)
    {
        if(studioGuides_ && a.backgroundEnabled && a.backgroundType==BackgroundType::CustomImage)
        {
            for(int j=1;j<=2;++j)
            {
                int x=r.left+w*j/3,y=r.top+h*j/3;
                for(int i=r.top;i<r.bottom;i+=Dips(7)) FillSolidRect(dc,{x,i,x+1,i+Dips(2)},kTextSecondary);
                for(int i=r.left;i<r.right;i+=Dips(7)) FillSolidRect(dc,{i,y,i+Dips(2),y+1},kTextSecondary);
            }
        }
        RestoreDC(dc,saved);
        return;
    }
    const bool expanded=studioExpanded_ && !miniature && !sample;
    const int gap=Dips((expanded?14:6)+2*a.density);
    HFONT caption=CreateUiFont(dpi_,miniature?8:expanded?12:10,FW_SEMIBOLD);
    auto label=[&](RECT rect,const StudioText& s,COLORREF color,UINT align=DT_CENTER){
        DrawTextLine(dc,s.c_str(),rect,caption,color,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|align);
    };
    if(miniature || sample)
    {
        if(presetIndex>=0 && a.backgroundEnabled && a.backgroundType!=BackgroundType::Default)
        {
            auto& backdrop=presetBackdrops_[presetIndex];
            if(!backdrop && (a.backgroundType==BackgroundType::Gradient ||
                a.imageRelativePath==appSettings_.appearance.imageRelativePath))
                backdrop=RenderWallpaper(a,look.theme,draftSource_?draftSource_.get():appearanceSourceBitmap_.get(),
                    216,122,clientRect_.right);
            if(backdrop)
            {
                Gdiplus::Graphics g(dc);
                g.DrawImage(backdrop.get(),int(r.left),int(r.top),w,h);
            }
        }
        StudioMaterialScope scope(a.uiSurfaceStyle,a.uiSurfaceOpacity);
        int bar=std::min(h/3,Dips(sample?42:24));
        FillUiSurfaceRect(dc,{r.left,r.top,r.right,r.top+bar},p.sidebarBackground,UiSurfaceRole::Header);
        int tw=std::min(w/3,Dips(72));
        RECT tab{r.left+(w-tw)/2,r.top+2,r.left+(w+tw)/2,r.top+bar-2};
        FillOpaqueRoundRect(dc,tab,Dips(4),p.dropdownSelected);
        FillOpaqueRoundRect(dc,{tab.left,tab.bottom-2,tab.right,tab.bottom},0,accent);
        const bool named=w>=Dips(160) && h>=Dips(76);
        if(named) label(tab,L"Tools",p.textPrimary);
        for(int i:{1,5})
        {
            int cx=r.left+w*i/6;
            FillOpaqueRoundRect(dc,{cx-tw/4,r.top+bar/2-1,cx+tw/4,r.top+bar/2+1},1,p.textSecondary);
        }
        int count=sample?std::clamp(look.columns,1,6):2;
        const int inset=std::max(3,std::min(w/24,gap));
        for(int i=0;i<count;++i)
        {
            int left=r.left+inset+i*(w-inset)/count;
            RECT card{left,r.top+bar+inset,left+(w-inset)/count-inset,r.bottom-inset};
            FillUiSurfaceRoundRect(dc,card,Dips(5),p.panelBackground,UiSurfaceRole::Panel);
            StrokeRoundRect(dc,card,Dips(5),p.border);
            int mid=(card.left+card.right)/2,half=(card.right-card.left)/3;
            int cy=(card.top+card.bottom)/2;
            if(named && half>Dips(15))
            {
                const wchar_t* names[]={L"Audio",L"Files",L"Macros",L"Clicker",L"Notes",L"Security"};
                label({card.left,card.top,card.right,cy},names[i],p.textPrimary);
            }
            else FillOpaqueRoundRect(dc,{mid-half,(card.top+cy)/2,mid+half,(card.top+cy)/2+2},1,p.textPrimary);
            FillOpaqueRoundRect(dc,{mid-half,cy,mid+half,cy+2},1,p.textSecondary);
            int by=(card.bottom+cy)/2;
            if(sample)
            {
                RECT open{mid-half,by-Dips(14),mid+half,by+Dips(14)};
                COLORREF fill=i?p.buttonHover:accent;
                FillOpaqueRoundRect(dc,open,Dips(5),fill);
                label(open,L"Open",rex::studio::Foreground(fill,p.textPrimary));
            }
            else FillOpaqueRoundRect(dc,{mid-half,by-Dips(3),mid+half,by+Dips(3)},Dips(3),i?p.buttonHover:accent);
        }
        DeleteObject(caption);
        RestoreDC(dc,saved);
        return;
    }
    // Illustrative hit areas never enter the real settings action list.
    studioSamples_.clear();
    auto hover=[&](RECT b){
        studioSamples_.push_back(b);
        return int(studioSamples_.size())-1==studioHotSample_;
    };
    const int y=r.top+Dips(40);
    FillUiSurfaceRect(dc,{r.left,r.top,r.right,y},kSidebarBackground,UiSurfaceRole::Header);
    auto icon=[&](size_t i,int center,int cy,int side){
        Gdiplus::Bitmap* originals[]={logo_.get(),autoClickerIconTinted_.get(),macroRecorderIconTinted_.get(),
            fileConverterIconTinted_.get(),equalizerIconTinted_.get(),remindersIconTinted_.get(),securityIconTinted_.get()};
        if(!originals[i]) return;
        auto& bitmap=previewIcons_[i];
        if(!bitmap || int(bitmap->GetWidth())!=side)
        {
            bitmap=std::make_unique<Gdiplus::Bitmap>(side,side,PixelFormat32bppPARGB);
            Gdiplus::Graphics g(bitmap.get());
            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
            g.DrawImage(originals[i],0,0,side,side);
        }
        Gdiplus::Graphics g(dc);
        g.DrawImage(bitmap.get(),center-side/2,cy-side/2,side,side);
    };
    icon(0,r.left+Dips(20),r.top+Dips(20),Dips(28));
    RECT tab{r.left+Dips(42),r.top+Dips(6),r.left+Dips(134),y-Dips(6)};
    FillRoundRect(dc,tab,Dips(6),kDropdownSelected);
    StrokeRoundRect(dc,tab,Dips(6),kAccent);
    label(tab,studioScene_==1?L"Settings":L"All Tools",kTextPrimary);
    if(w>=Dips(520))label({tab.right+Dips(4),r.top,tab.right+Dips(98),y},L"Favorites",kTextSecondary);
    label({tab.right+Dips(w>=Dips(520)?102:6),r.top,r.right-Dips(8),y},CurrentDateTimeLabel(),kTextSecondary,DT_RIGHT);
    const auto palette=ComponentPalette();
    int left=r.left+gap,right=r.right-gap,top=y+gap,bottom=r.bottom-gap;
    int mid=(left+right)/2;
    if(expanded && studioScene_!=0)
    {
        const int half=std::min((right-left)/2,Dips(408));
        left=mid-half;right=mid+half;
        const int margin=std::max(0,(bottom-top-Dips(372))/2);
        top+=margin;bottom-=margin;
    }
    if(studioScene_==1)
    {
        RECT box{left,top,right,bottom};
        FillRoundRect(dc,box,Dips(9),kPanelBackground);
        StrokeRoundRect(dc,box,Dips(9),kBorder);
        left+=Dips(12);right-=Dips(12);
        int row=(bottom-top)/5;
        label({left,top,mid,top+row},L"Notifications",kTextPrimary,DT_LEFT);
        int cy=top+row/2;
        rex::ui::PaintSwitch(dc,{right-Dips(38),cy-Dips(10),right,cy+Dips(10)},1,dpi_,palette);
        cy+=row;
        FillRoundRect(dc,{left,cy-Dips(16),mid-Dips(5),cy+Dips(16)},Dips(6),kInputBackground);
        StrokeRoundRect(dc,{left,cy-Dips(16),mid-Dips(5),cy+Dips(16)},Dips(6),kAccent);
        label({left+Dips(8),cy-Dips(16),mid,cy+Dips(16)},L"Search tools",kTextSecondary,DT_LEFT);
        rex::ui::PaintDropdownField(dc,{mid+Dips(5),cy-Dips(16),right,cy+Dips(16)},L"Favorites",caption,dpi_,palette,{},false);
        cy+=row;
        label({left,cy-Dips(14),left+Dips(85),cy+Dips(14)},L"Volume",kTextPrimary,DT_LEFT);
        int pos=left+Dips(80)+(right-left-Dips(90))*2/3;
        PaintModernSlider(dc,{left+Dips(84),cy-Dips(3),right-Dips(8),cy+Dips(3)},{pos-Dips(7),cy-Dips(7),pos+Dips(7),cy+Dips(7)});
        cy+=row;
        label({left,cy-Dips(14),right,cy+Dips(14)},L"Advanced options unavailable",kDisabledText,DT_LEFT);
        cy+=row;
        RECT save{left,cy-Dips(16),mid-Dips(4),cy+Dips(16)},cancel{mid+Dips(4),cy-Dips(16),right,cy+Dips(16)};
        rex::ui::PaintButton(dc,save,L"Save",caption,dpi_,palette,{hover(save)},{rex::ui::ButtonRole::Primary});
        rex::ui::PaintButton(dc,cancel,L"Cancel",caption,dpi_,palette,{hover(cancel)});
    }
    else if(studioScene_==3)
    {
        RECT box{left,top,right,bottom};
        FillRoundRect(dc,box,Dips(9),kPanelBackground);
        StrokeRoundRect(dc,box,Dips(9),kBorder);
        left+=Dips(12);right-=Dips(12);
        icon(3,left+Dips(18),top+Dips(32),Dips(32));
        label({left+Dips(45),top,right,top+Dips(64)},L"File Converter",kTextPrimary,DT_LEFT);
        label({left,top+Dips(64),right,top+Dips(96)},L"Choose an image to convert",kTextSecondary,DT_LEFT);
        RECT add{left,bottom-Dips(52),left+Dips(130),bottom-Dips(14)};
        RECT clear{left+Dips(142),bottom-Dips(52),left+Dips(246),bottom-Dips(14)};
        rex::ui::PaintButton(dc,add,L"Add files",caption,dpi_,palette,{hover(add)},{rex::ui::ButtonRole::Primary});
        rex::ui::PaintButton(dc,clear,L"Clear",caption,dpi_,palette,{false,false,false,false});
    }
    else if(studioScene_==2)
    {
        label({left,top,right,top+Dips(28)},L"Security Center   \u00b7   Sample data",kTextPrimary,DT_LEFT);
        top+=Dips(34);
        const wchar_t* titles[]={L"Firewall",L"Monitoring",L"Sign-in attempts"};
        const wchar_t* statuses[]={L"\u2713  Protected",L"!  Limited",L"\u00d7  3 failed"};
        const COLORREF colors[]={palette.light?RGB(20,111,74):RGB(105,218,169),kGold,palette.light?RGB(165,34,51):RGB(255,139,143)};
        int step=(bottom-top+gap)/3;
        for(int i=0;i<3;i++)
        {
            RECT box{left,top+i*step,right,top+(i+1)*step-gap};
            FillRoundRect(dc,box,Dips(7),kPanelBackground);
            StrokeRoundRect(dc,box,Dips(7),kBorder);
            label({left+Dips(12),box.top,mid,box.bottom},titles[i],kTextPrimary,DT_LEFT);
            label({mid,box.top,right-Dips(12),box.bottom},statuses[i],colors[i],DT_RIGHT);
        }
    }
    else
    {
        const int count=std::clamp(toolGrid_.columns,1,6);
        int size=(w-gap*(count+1))/count;
        const wchar_t* names[]={L"Clicker",L"Macros",L"Files",L"Audio",L"Reminders",L"Security"};
        label({left,top,right,top+Dips(28)},L"All Tools",kTextPrimary,DT_LEFT);
        label({left,top,right,top+Dips(28)},std::to_wstring(count)+L" per row",kTextSecondary,DT_RIGHT);
        top+=Dips(35);
        const bool roomy=bottom-top>=Dips(211);
        if(roomy)
        {
            RECT search{left,top,right,top+Dips(30)};
            FillRoundRect(dc,search,Dips(6),kInputBackground);
            StrokeRoundRect(dc,search,Dips(6),kBorder);
            label({left+Dips(10),top,right,search.bottom},L"Search tools",kTextSecondary,DT_LEFT);
            top=search.bottom+gap;
        }
        if(expanded && bottom-top>Dips(410)) bottom=top+Dips(410);
        for(int i=0;i<count;i++)
        {
            int x=left+i*(size+gap),cx=x+size/2;
            RECT card{x,top,x+size,bottom};
            const bool over=hover(card) || (studioHotSample_<0 && i==0);
            FillRoundRect(dc,card,Dips(8),over?kPanelHover:kPanelBackground);
            StrokeRoundRect(dc,card,Dips(8),over?kAccent:kBorder);
            if(over && EdgeLighting())
            {
                POINT pointer{cx,top+Dips(2)};
                PaintToolCardEdgeGlow(dc,card,pointer);
            }
            if(size>Dips(92))
                PaintFavoriteStar(dc,{x+Dips(9),top+Dips(9),x+Dips(22),top+Dips(22)},i==0,kTextSecondary);
            int cy=top+(bottom-top)/3;
            int side=std::min(size-Dips(10),Dips(expanded?56:roomy?42:30));
            icon(i+1,cx,cy,side);
            label({x,cy+side/2+Dips(5),card.right,cy+side/2+Dips(29)},names[i],kTextPrimary);
            if(roomy && bottom-top>=Dips(expanded?206:175) && size>Dips(95))
            {
                const wchar_t* details[]={L"Auto clicks",L"Record input",L"Convert files",L"Equalizer",L"Your tasks",L"Access history"};
                label({x,cy+Dips(expanded?62:50),card.right,cy+Dips(expanded?87:72)},details[i],kTextSecondary);
            }
            int by=bottom-Dips(36);
            FillOpaqueRoundRect(dc,{x+Dips(7),by,card.right-Dips(7),by+1},0,over?kAccent:kBorder);
            label({x,by,card.right,bottom},size>=Dips(87)?L"Open tool  \u203a":L"\u203a",kTextPrimary);
        }
    }
    DeleteObject(caption);
    RestoreDC(dc,saved);
}

int ToolkitApp::LayoutStudio(HDC dc,int x,int right,int y,HFONT detail,HFONT medium)
{
    using namespace rex::studio;
    using Text=std::wstring;
    using Action=std::function<void()>;
    using Change=std::function<void(Look&)>;
    auto dp=[this](int i){return Dips(i);};
    const auto& a=appSettings_.appearance;
    const auto look=CurrentLook();
    int offset=dc && smoothScrollActive_?smoothScrollVisualOffsetY_:scrollOffsetY_;
    const int top=contentRect_.top-offset;
    const int step=dp((appearanceTab_==AppearanceTab::Interface?50:42)+4*a.density),pad=dp(16),space=dp(16);
    const int tab=int(appearanceTab_);
    const bool canvas=tab==1;
    const int full=right-x;
    const bool expanded=studioExpanded_ && !canvas;
    const bool wide=!expanded && full>=dp(canvas?1030:965) && contentRect_.bottom-contentRect_.top>=dp(canvas?560:510);
    const int aside=std::clamp(full*(canvas?46:tab==2?34:39)/100,dp(canvas?460:414),dp(canvas?858:780));
    const int mainEnd=wide?right-aside-space:right;
    const int mainX=x;
    int end=mainEnd,l=x+pad,r=end-pad;
    bool scrolling=false;
    const int width=r-l;
    adjustments_.clear();
    studioSceneRect_=studioStyleHint_={};
    gradientStrip_={};
    rotationTools_=studioClock_=studioClockLabel_={};
    settingsAppearancePreviewCanvasRect_={};
    auto visible=[&](RECT b){return dc && RectVisible(dc,&b);};
    auto hot=[&](RECT b){return hasHoveredButton_ && EqualRect(&b,&hoveredButtonRect_);};
    auto label=[&](RECT b,const Text& t,HFONT font,COLORREF color,UINT align=DT_LEFT){
        if(visible(b)) DrawTextLine(dc,t.c_str(),b,font,color,align|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
    };
    const COLORREF indicator=Contrast(kAccent,kInputBackground)>=3?kAccent:BlendColor(kAccent,kTextPrimary,62);
    auto panel=[&](RECT b){
        if(!visible(b)) return;
        // Limit wallpaper transmission only behind dense editor labels.
        FillUiSurfaceRoundRect(dc,b,dp(11),kPanelBackground,UiSurfaceRole::Panel,a.backgroundEnabled?86:0);
        StrokeRoundRect(dc,b,dp(11),kBorder);
    };
    auto bind=[&](RECT b,Text name,Action action,bool enabled=true){
        if(dc && enabled && int(settingsItems_.size())==settingsFocus_)
        {
            RECT focus=b;
            InflateRect(&focus,dp(2),dp(2));
            StrokeRoundRect(dc,focus,dp(9),kTextPrimary);
        }
        settingsItems_.push_back({b,std::move(name),enabled,std::move(action),{},scrolling});
    };
    auto refresh=[this]{ RecalculateLayout();InvalidateRect(hwnd_,nullptr,FALSE); };
    auto change=[this](Change edit)->Action{
        return [this,edit]{auto next=CurrentLook();edit(next);CommitLook(next);};
    };
    auto button=[&](RECT b,const Text& name,Action action,bool primary=false,bool enabled=true){
        if(visible(b)) rex::ui::PaintButton(dc,b,name,medium,dpi_,ComponentPalette(),
            {hot(b),hasPressedButton_ && EqualRect(&b,&pressedButtonRect_),false,enabled},
            {primary?rex::ui::ButtonRole::Primary:rex::ui::ButtonRole::Neutral});
        bind(b,name,action,enabled);
    };
    auto segment=[&](int start,int finish,int n,int i,int row,int height){
        int gap=dp(8),cell=(finish-start+gap)/n;
        return RECT{start+i*cell,row,i==n-1?finish:start+(i+1)*cell-gap,row+height};
    };
    auto selectedBox=[&](RECT b,bool selected){
        if(!visible(b))return;
        bool pressed=hasPressedButton_ && EqualRect(&b,&pressedButtonRect_);
        auto base=selected?BlendColor(kInputBackground,kAccent,13):kInputBackground;
        FillOpaqueRoundRect(dc,b,dp(8),pressed?kButtonPressed:hot(b)?BlendColor(base,kTextPrimary,8):base);
        StrokeRoundRect(dc,b,dp(8),selected?indicator:hot(b)?kTextSecondary:kBorder);
    };
    auto group=[&](Text title,int rows,int extra=0){
        panel({x,y,end,y+dp(61+extra)+rows*step});
        label({l,y,r,y+dp(46)},title,navFont_,kTextPrimary);
        y+=dp(46);
    };
    auto close=[&](){y+=dp(15)+space;};
    auto note=[&](Text text){label({l,y,r,y+dp(30)},text,detail,kTextSecondary);y+=dp(30);};
    auto buttons=[&](std::vector<std::pair<Text,Action>> list){
        int i=0;
        for(auto& entry:list)button(segment(l,r,int(list.size()),i++,y+(step-dp(36))/2,dp(36)),entry.first,entry.second);
        y+=step;
    };
    auto rowText=[&](int edge,const Text& title,const Text& hint){
        label({l,y,edge,y+step-(hint.empty()?0:dp(19))},title,bodyFont_,kTextPrimary);
        if(!hint.empty())label({l,y+dp(19),edge,y+step},hint,detail,kTextSecondary);
    };
    auto toggle=[&](Text name,Text hint,bool on,Action action){
        RECT b{r-dp(52),y,r,y+step};
        rowText(b.left-dp(8),name,hint);
        if(visible(b))
        {
            auto palette=ComponentPalette();
            palette.accent=indicator;
            rex::ui::PaintSwitch(dc,{r-dp(40),y+step/2-dp(11),r,y+step/2+dp(11)},float(on),dpi_,palette,hot(b),
                hasPressedButton_ && EqualRect(&b,&pressedButtonRect_));
        }
        bind(b,name+(on?L", on":L", off"),action);
        settingsItems_.back().checked=on;
        y+=step;
    };
    auto choice=[&](Text name,std::vector<Text> names,int index,std::function<void(Look&,int)> edit){
        int cy=y+step/2;
        RECT b{r-std::min(dp(230),(r-l)*55/100),cy-dp(18),r,cy+dp(18)};
        rowText(b.left-dp(8),name,L"");
        if(visible(b)) PaintDropdownButton(dc,b,names[index].c_str());
        bind(b,name+L", "+names[index],[this,names,index,b,edit]{
            std::vector<int> values(names.size());
            std::iota(values.begin(),values.end(),0);
            OpenDropdown(DropdownKind::SettingsChoice,b,names,values,{},index);
            settingsChoice_=[this,edit](int i){auto next=CurrentLook();edit(next,i);CommitLook(next);};
        });
        y+=step;
    };
    auto slider=[&](Text name,auto member,int low,int high,int initial,Text unit=L"%",int display=-999){
        int cy=y+step/2;
        int value=display==-999?std::clamp(a.*member,low,high):display;
        Text number=std::to_wstring(value);
        Text formatted=number+unit;
        if(name==L"Vignette") formatted=std::to_wstring(MulDiv(value,100,255))+L"%";
        RECT track{l+std::min(dp(172),(r-l)*30/100),cy-dp(17),r-dp(144),cy+dp(17)};
        RECT exact{r-dp(121),cy-dp(17),r-dp(44),cy+dp(17)};
        RECT reset{r-dp(36),cy-dp(17),r,cy+dp(17)};
        label({l,y,track.left-dp(6),y+step},name,bodyFont_,kTextPrimary);
        int pos=track.left+MulDiv(value-low,track.right-track.left,high-low);
        if(visible(track))
        {
            auto palette=ComponentPalette();
            palette.accent=indicator;
            palette.border=BlendColor(kBorder,kTextPrimary,13);
            rex::ui::PaintSlider(dc,{track.left,cy-dp(6),track.right,cy+dp(6)},
                {pos-dp(8),cy-dp(8),pos+dp(8),cy+dp(8)},dpi_,palette,true,hot(track)?9:7);
        }
        auto set=[this,member](int v){auto next=CurrentLook();next.settings.*member=v;CommitLook(next);};
        adjustments_.push_back({track,[this,member](int v){appSettings_.appearance.*member=v;},low,high,tab==1});
        auto ask=[this,set,name,number,formatted,low,high]{
            auto result=StudioAsk(hwnd_,(name==L"Vignette"?Text(L"Vignette ")+formatted+L"  \u00b7  Alpha":name)+L"  ("+std::to_wstring(low)+L" to "+std::to_wstring(high)+L")",number);
            if(!result)return;
            wchar_t* last=nullptr;
            auto n=wcstol(result->c_str(),&last,10);
            if(result->empty() || *last || n<low || n>high) {SettingsError(hwnd_,L"Enter a whole number inside the displayed range.");return;}
            set(n);
        };
        bind(track,name+L", "+number+unit,ask);
        settingsItems_.back().adjust=[set,low,high,value](int d){set(std::clamp(value+d,low,high));};
        selectedBox(exact,false);
        label(exact,formatted,medium,kTextPrimary,DT_CENTER);
        bind(exact,L"Edit "+name,ask);
        label(reset,L"\u21BA",navFont_,hot(reset)?kTextPrimary:kTextSecondary,DT_CENTER);
        bind(reset,L"Reset "+name,[=]{set(initial);});
        y+=step;
    };


    // Only the controls below the tab strip scroll. The header, rail and
    // wide preview use absolute coordinates, even during smooth scrolling.
    const Text tabs[]={L"Themes",L"Background Studio",L"Interface"};
    const int barY=y+dp(50);
    for(int i=0;i<3;i++)
    {
        RECT b=segment(x,x+std::min(right-x,dp(568)),3,i,barY,dp(38));
        if(visible(b))
        {
            const bool pressed=hasPressedButton_ && EqualRect(&b,&pressedButtonRect_);
            FillOpaqueRoundRect(dc,b,dp(8),pressed?kButtonPressed:tab==i?
                BlendColor(kInputBackground,kAccent,hot(b)?20:12):hot(b)?kPanelHover:kPanelBackground);
        }
        label(b,tabs[i],medium,tab==i?kTextPrimary:kTextSecondary,DT_CENTER);
        if(i==tab && visible(b))FillOpaqueRoundRect(dc,{b.left+dp(25),b.bottom-dp(3),b.right-dp(25),b.bottom},dp(1),indicator);
        bind(b,tabs[i]+(tab==i?L", selected":L""),[this,i,refresh]{
            CloseDropdown();StopSmoothScroll();
            studioScroll_[int(appearanceTab_)]=studioExpanded_?studioRestoreY_:scrollOffsetY_;
            studioExpanded_=false;studioHotSample_=-1;
            scrollOffsetY_=smoothScrollTargetOffsetY_=studioScroll_[i];
            appearanceTab_=AppearanceTab(i);
            if(settingsFocus_>=0)settingsFocus_=7+i;
            compareOriginal_=false;
            PreviewPreset(-1);
            refresh();
        });
    }
    int actionLeft=right-dp(288);
    if(right-x>=dp(540))
    {
        Text status=assetJob_.valid()?L"Processing\u2026":beforeDraft_?L"Editing\u2026":
            studioSave_==StudioSave::Failed?L"Save failed":
            studioSave_==StudioSave::Saved?(right-x>=dp(685)?L"All changes saved":L"Saved"):L"Auto-save on";
        RECT badge{actionLeft-dp(right-x>=dp(685)?207:92),y+dp(4),actionLeft-dp(10),y+dp(36)};
        if(visible(badge))FillRoundRect(dc,badge,dp(8),kPanelBackground);
        label(badge,status,detail,studioSave_==StudioSave::Failed?kGold:kTextSecondary,DT_CENTER);
    }
    for(int i=0;i<2;++i)
    {
        int dir=i?1:-1,start=actionLeft+i*dp(84);
        button({start,y+dp(2),start+dp(77),y+dp(38)},i?L"Redo":L"Undo",[this,dir]{
            if(auto target=studioHistory_.Target(dir)) CommitLook(*target,dir);
        },false,studioHistory_.Target(dir)!=nullptr);
    }
    RECT reset{actionLeft+dp(168),y+dp(2),right,y+dp(38)};
    if(visible(reset)) PaintDropdownButton(dc,reset,L"Reset");
    bind(reset,L"Reset options",[this,tab,reset]{
        Text current=tab==0?L"Reset theme":tab==1?L"Reset background":L"Reset interface";
        RECT anchor=reset;anchor.left=anchor.right-Dips(248);
        OpenDropdown(DropdownKind::SettingsChoice,anchor,{current,L"Reset all appearance\u2026"},{0,1},{},-1);
        settingsChoice_=[this,tab](int i){
            if(i==1)
            {
                if(SettingsConfirm(hwnd_,L"Restore all Appearance defaults? Your presets and stored pictures will stay."))CommitLook({});
                return;
            }
            if(i!=0) return;
            auto v=CurrentLook();
            if(!tab){v.theme=AppTheme::Dark;static_cast<ThemePreferences&>(v.settings)={};}
            if(tab==1){auto path=v.settings.imageRelativePath;static_cast<Wallpaper&>(v.settings)={};v.settings.imageRelativePath=path;}
            if(tab==2){static_cast<SurfacePreferences&>(v.settings)={};v.clock=ClockFormat::MonthDay24;v.columns=rex::ui::kDefaultToolGridColumns;}
            CommitLook(v);
        };
    });
    studioBodyTop_=barY+dp(50);
    int saved=dc?SaveDC(dc):0;
    if(dc) IntersectClipRect(dc,x-dp(5),studioBodyTop_,right+dp(5),contentRect_.bottom);
    y=studioBodyTop_+dp(4)-offset;
    scrolling=!wide;
    canvasPinned_=wide;
    pinnedAdjustments_=0;
    {
        int px=wide?end+space:x, py=wide?y+offset:y;
        int pw=right-px-2*pad;
        const bool editable=canvas && a.backgroundEnabled && a.backgroundType==BackgroundType::CustomImage;
        int overhead=dp(100)+(editable?3*step:0);
        int limit=wide?int(contentRect_.bottom)-py-overhead-space:dp(340);
        int ph=expanded?std::max(dp(254),int(contentRect_.bottom)-py-overhead-space):canvas?std::min(limit,MulDiv(pw,clientRect_.bottom,std::max(1L,clientRect_.right))):
            std::clamp(pw*9/16,dp(254),std::min(dp(400),limit));
        if(expanded)ph=std::min(ph,std::max(dp(254),MulDiv(pw,clientRect_.bottom,std::max(1L,clientRect_.right))));
        int viewport=(canvas||expanded)?std::min(pw,MulDiv(ph,clientRect_.right,std::max(1L,clientRect_.bottom))):pw;
        int left=px+pad+(pw-viewport)/2;
        RECT picture{left,py+dp(57),left+viewport,py+dp(57)+ph};
        studioPreview_={px,py,right,py+overhead+ph};
        panel(studioPreview_);
        bool viewing=!expanded && previewPreset_>=0 && previewPreset_<int(studioPresets_.size()) && tab==0;
        const auto& shown=viewing?studioPresets_[previewPreset_].look:look;
        const Text heading=viewing?studioPresets_[previewPreset_].name:canvas?L"Wallpaper":pw<dp(460)?L"Preview":L"Live preview";
        int controls=editable?dp(288):canvas?0:viewing?dp(180):std::min(dp(398),pw-dp(pw<dp(460)?70:106));
        int start=right-pad-controls;
        label({px+pad,py,start-dp(4),picture.top},heading,navFont_,kTextPrimary);
        auto option=[&](int i,int count,Text name,bool selected,Action click){
            RECT box=segment(start,right-pad,count,i,py+dp(11),dp(34));
            selectedBox(box,selected);
            label(box,name,detail,selected?kTextPrimary:kTextSecondary,DT_CENTER);
            bind(box,name+(selected?L", selected":L""),click);
        };
        if(editable)
        {
            option(0,3,L"Before",compareOriginal_,[this,refresh]{compareOriginal_=true;refresh();});
            option(1,3,L"After",!compareOriginal_,[this,refresh]{compareOriginal_=false;refresh();});
            option(2,3,studioGuides_?L"Hide guides":L"Guides",studioGuides_,[this,refresh]{studioGuides_=!studioGuides_;refresh();});
            settingsAppearancePreviewCanvasRect_=picture;
        }
        else if(viewing)
        {
            option(0,2,L"Back",false,[this,refresh]{PreviewPreset(-1);refresh();});
            option(1,2,L"Apply",true,[this]{PresetAction(ApplySaved,previewPreset_);});
        }
        else if(!canvas)
        {
            const wchar_t* scenes[]={L"Tools",L"Settings",L"Dashboard",L"File tool"};
            for(int i=0;i<4;++i)option(i,4,scenes[i],studioScene_==i,[this,i,refresh]{studioScene_=i;studioHotSample_=-1;refresh();});
        }
        if(!canvas && !viewing && !a.hideClock)
            studioClock_={picture.left+dp(134),picture.top,picture.right,picture.top+dp(40)};
        if(!canvas && !viewing)studioSceneRect_=picture;
        LayoutPreview(dc,picture,shown,false);
        if(visible(picture)) StrokeRoundRect(dc,picture,dp(5),kBorder);
        Text hint=editable?(compareOriginal_?L"Original  \u00b7  All adjustments off, framing kept":L"Drag to position  \u00b7  Scroll to zoom"):
            canvas?(a.backgroundEnabled?L"Current window proportions":L"Background off  \u00b7  Theme color only"):
            viewing?L"Preset preview  \u00b7  No changes saved":
            Text(themes[int(look.theme)])+L"   \u00b7   "+materials[int(a.uiSurfaceStyle)]+L"   \u00b7   "+Hex(kAccent);
        const bool canExpand=!canvas && !viewing;
        int hintRight=right-pad;
        if(canExpand)
        {
            RECT expand{right-pad-dp(146),picture.bottom+dp(5),right-pad,picture.bottom+dp(37)};
            button(expand,expanded?L"Close preview":L"Expand preview",[this,expanded]{ExpandStudio(!expanded);});
            hintRight=expand.left-dp(6);
            if(expanded)hint=L"Sample controls only   \u00b7   Esc to close";
            else if(pw<dp(422))hint=Text(themes[int(look.theme)])+L"   "+Hex(kAccent);
        }
        label({px+pad,picture.bottom,hintRight,picture.bottom+dp(39)},hint,detail,kTextSecondary,canExpand?DT_LEFT:DT_CENTER);
        if(expanded)
        {
            if(dc)RestoreDC(dc,saved);
            return std::max(dp(426),int(studioPreview_.bottom)-top+space);
        }
        if(editable)
        {
            int oldL=l,oldR=r,oldY=y;
            l=px+pad;r=right-pad;y=picture.bottom+dp(34);
            auto rotate=[&](int deg){return change([deg](Look& v){
                auto& d=v.settings.imageRotation;d+=deg;if(d>180)d-=360;if(d< -180)d+=360;
            });};
            auto fit=[&](bool fit){return change([fit](Look& v){
                auto& b=v.settings;b.fit=fit;b.imageZoom=100;b.offsetX=b.offsetY=0;
            });};
            int middle=y+step/2;
            int last=r-dp(92);
            rotationTools_={last,middle-dp(17),r,middle+dp(17)};
            for(int i=0;i<4;++i)
            {
                RECT b=segment(l,last,4,i,middle-dp(17),dp(34));
                if(i<2)
                {
                    selectedBox(b,a.fit==bool(i));
                    Text title=i?L"Fit":L"Fill";
                    label(b,(a.fit==bool(i)?L"\u2713 ":L"")+title,detail,kTextPrimary,DT_CENTER);
                    bind(b,title,fit(i!=0));
                }
                if(i==2)button(b,L"Center",change([](Look& v){v.settings.offsetX=v.settings.offsetY=0;}));
                if(i==3)button(b,L"Reset",change([](Look& v){auto& b=v.settings;b.fit=false;b.offsetX=b.offsetY=b.imageRotation=0;b.imageZoom=100;}));
            }
            for(int i=0;i<2;++i)
            {
                int sx=last+dp(8+i*46);
                RECT b{sx,middle-dp(17),sx+dp(38),middle+dp(17)};
                selectedBox(b,false);
                label(b,i?L"\u21BB":L"\u21BA",navFont_,kTextPrimary,DT_CENTER);
                if(hot(b))
                {
                    RECT tip{b.right-dp(162),b.top-dp(38),b.right,b.top-dp(4)};
                    if(visible(tip))FillOpaqueRoundRect(dc,tip,dp(6),kInputBackground);
                    label(tip,i?L"Rotate right 90\u00b0":L"Rotate left 90\u00b0",detail,kTextPrimary,DT_CENTER);
                }
                bind(b,i?L"Rotate right":L"Rotate left",rotate(i?90:-90));
            }
            y+=step;
            slider(L"Zoom",&Wallpaper::imageZoom,25,300,100);
            slider(L"Rotation",&Wallpaper::imageRotation,-180,180,0,L"\u00b0");
            l=oldL;r=oldR;y=oldY;
            if(wide)pinnedAdjustments_=int(adjustments_.size());
        }
        if(!wide)y=studioPreview_.bottom+space;
    }
    scrolling=true;

    // Rasterize only visible, static miniatures. The live scene stays dynamic.
    auto cachedTile=[&](StudioTile& tile,RECT b,auto paint){
        if(!visible(b))return;
        const UINT w=b.right-b.left,h=b.bottom-b.top;
        if(!tile.image || tile.dpi!=UINT(dpi_) || tile.image->GetWidth()!=w || tile.image->GetHeight()!=h)
        {
            auto image=std::make_unique<Gdiplus::Bitmap>(w,h,PixelFormat24bppRGB);
            Gdiplus::Graphics graphics(image.get());
            auto buffer=graphics.GetHDC();
            if(!buffer){paint(dc,b);return;}
            SetBkMode(buffer,TRANSPARENT);
            paint(buffer,RECT{0,0,LONG(w),LONG(h)});
            graphics.ReleaseHDC(buffer);
            tile.dpi=dpi_;
            tile.image=std::move(image);
        }
        Gdiplus::Graphics g(dc);
        g.DrawImage(tile.image.get(),int(b.left),int(b.top),int(w),int(h));
    };

    auto tiles=[&](int count,int perRow,int height,int selected,auto text,auto paint,auto action){
        for(int i=0;i<count;i++)
        {
            auto b=segment(l,r,perRow,i%perRow,y+(i/perRow)*dp(height+8),dp(height));
            bool on=i==selected;
            auto name=Text(text(i));
            if(visible(b))
            {
                selectedBox(b,on);
                RECT inside{b.left+dp(7),b.top+dp(7),b.right-dp(7),b.bottom-dp(31)};
                paint(inside,i);
                label({b.left+dp(4),inside.bottom,b.right-dp(4),b.bottom},(on?L"\u2713  ":L"")+name,detail,on?kTextPrimary:kTextSecondary,DT_CENTER);
            }
            bind(b,name+(on?L", selected":L""),[action,i]{action(i);});
        }
        y+=((count+perRow-1)/perRow)*dp(height+8);
    };

    if(tab==0)
    {
        LoadStudioLibrary();
        int per=width>=dp(492)?3:2;
        int tileHeight=std::clamp(width/per*52/100,dp(120),dp(154));
        int tileDip=MulDiv(tileHeight,96,dpi_);
        group(L"Color palettes",1+(a.followWindows?2:0),(6/per)*(tileDip+8)+30);
        tiles(6,per,tileDip,int(look.theme),[](int i){return themes[i];},
            [&](RECT b,int i){
                cachedTile(themeTiles_[i],b,[&](HDC buffer,RECT area){
                    Look sample;sample.theme=AppTheme(i);LayoutPreview(buffer,area,sample,true);
                });
            },
            [this](int i){auto next=CurrentLook();next.theme=AppTheme(i);next.settings.followWindows=false;CommitLook(next);});
        note(a.followWindows?L"Automatic  \u00b7  Selecting a palette switches to manual mode.":L"Manual  \u00b7  Changing the palette keeps your wallpaper and accent.");
        toggle(L"Follow Windows theme",L"Match Windows app mode.",a.followWindows,
            change([](Look& v){v.settings.followWindows=!v.settings.followWindows;}));
        if(a.followWindows)
        {
            std::vector<Text> choices(std::begin(themes),std::end(themes));
            choice(L"Light mode",choices,a.light,[](Look& v,int i){v.settings.light=i;});
            choice(L"Dark mode",choices,a.dark,[](Look& v,int i){v.settings.dark=i;});
        }
        close();
        const bool contrastDefaults=look.theme==AppTheme::HighContrast;
        const bool compactAccent=width<dp(490);
        group(L"Accent color",1+int(contrastDefaults),48+(recentColors_.empty()?0:44)+(contrastDefaults && compactAccent?30:0));
        const auto typed=studioHexEdit_?ParseColor(GetWindowTextString(studioHexEdit_)):std::optional<COLORREF>{kAccent};
        label({l+dp(132),y-dp(46),r,y},!typed?L"Enter #RRGGBB":studioHexEdit_?L"Enter to apply":a.customHighlightColorEnabled?
            L"Custom":L"Theme default",detail,typed?kTextSecondary:kGold,DT_RIGHT);
        auto swatches=[&](std::vector<COLORREF> colors,bool recent){
            int pos=l;
            int stride=std::min(dp(46),(r-l)/10),side=std::min(dp(36),stride-dp(6));
            if(recent) {label({pos,y,pos+dp(78),y+dp(38)},L"Recent",detail,kTextSecondary);pos+=dp(80);}
            for(auto c:colors)
            {
                RECT b{pos,y,pos+side,y+side};
                if(visible(b))
                {
                    FillOpaqueRoundRect(dc,b,dp(9),c);
                    StrokeRoundRect(dc,b,dp(10),hot(b)?kTextPrimary:kBorder);
                    if(kAccent==c){RECT ring=b;InflateRect(&ring,dp(2),dp(2));StrokeRoundRect(dc,ring,dp(10),kTextPrimary);label(b,L"\u2713",navFont_,Foreground(c,kTextPrimary),DT_CENTER);}
                }
                bind(b,Hex(c)+(kAccent==c?L", selected":L""),change([c](Look& v){v.settings.highlightColor=c;v.settings.customHighlightColorEnabled=true;}));
                pos+=stride;
            }
            y+=dp(recent?44:48);
        };
        swatches({RGB(239,53,62),RGB(244,126,51),RGB(245,183,53),RGB(63,185,123),RGB(53,185,188),RGB(83,147,245),
            RGB(120,95,228),RGB(203,104,220),RGB(238,112,166),RGB(180,190,206)},false);
        if(!recentColors_.empty()) swatches(recentColors_,true);
        // The sample and HEX label open the same validated editor used by
        // gradients. The adjacent picker always starts at the effective color.
        int cy=y+step/2;
        RECT field{l,cy-dp(19),std::min(int(l)+dp(302),r-dp(compactAccent?138:180)),cy+dp(19)};
        RECT hex=field;hex.right-=dp(compactAccent?53:88);
        RECT pick{hex.right,field.top,field.right,field.bottom};
        if(visible(field))
        {
            FillOpaqueRoundRect(dc,field,dp(8),kInputBackground);
            StrokeRoundRect(dc,field,dp(8),hot(hex)||hot(pick)?kTextSecondary:kBorder);
            RECT chip{l+dp(8),cy-dp(11),l+dp(30),cy+dp(11)};
            FillOpaqueRoundRect(dc,chip,dp(5),typed.value_or(kAccent));
            StrokeRoundRect(dc,chip,dp(5),kBorder);
            FillOpaqueRoundRect(dc,{pick.left,cy-dp(11),pick.left+1,cy+dp(11)},0,kBorder);
        }
        if(!studioHexEdit_)label({l+dp(38),field.top,hex.right,field.bottom},Hex(kAccent),medium,kTextPrimary);
        label(pick,compactAccent?L"Pick":L"Pick color",detail,hot(pick)?kTextPrimary:kTextSecondary,DT_CENTER);
        bind(hex,L"Edit HEX color "+Hex(kAccent),[this,hex]{EditStudioHex(hex);});
        bind(pick,L"Pick color",[this]{StudioColor(3,false);});
        RECT inherit{field.right+dp(8),field.top,std::min(int(r),int(field.right)+dp(170)),field.bottom};
        label(inherit,L"Use theme accent",detail,hot(inherit)?kTextPrimary:kTextSecondary,DT_CENTER);
        bind(inherit,L"Use theme accent",change([](Look& v){v.settings.customHighlightColorEnabled=false;}));
        y+=step;
        if(contrastDefaults)
        {
            RECT defaults{l,y+dp(4),l+dp(165),y+step-dp(4)};
            label(defaults,L"High Contrast defaults",detail,hot(defaults)?kTextPrimary:kTextSecondary);
            bind(defaults,L"High Contrast defaults",change([](Look& v){
                v.settings.customHighlightColorEnabled=false; v.settings.backgroundEnabled=false;
                v.settings.uiSurfaceStyle=UiSurfaceStyle::Solid;
            }));
            if(compactAccent){y+=step;note(L"Theme accent, solid panels, wallpaper off");}
            else {label({defaults.right+dp(6),y,r,y+step},L"Theme accent, solid panels, wallpaper off",detail,kTextSecondary);y+=step;}
        }
        close();

        const int slots=width>=dp(924)?2:1;
        const int rows=(int(studioPresets_.size())+slots-1)/slots;
        group(L"My appearance presets",1,rows*114+30);
        button({l,y+dp(4),l+dp(156),y+dp(40)},L"Save current",[this]{PresetAction(SaveNew);},true);
        button({l+dp(164),y+dp(4),l+dp(320),y+dp(40)},L"Import preset",[this]{PresetAction(ImportLook);});
        y+=step;
        note(rows?L"Preview a saved look before applying it.":L"Save your current appearance to restore or share it later.");
        for(int i=0;i<int(studioPresets_.size());++i)
        {
            const auto& entry=studioPresets_[i];
            const auto& s=entry.look.settings;
            auto color=s.customHighlightColorEnabled?s.highlightColor:PaletteForTheme(entry.look.theme).accent;
            RECT card=segment(l,r,slots,i%slots,y+(i/slots)*dp(114),dp(104));
            selectedBox(card,i==previewPreset_);
            int tx=card.left+std::clamp(int(card.right-card.left)-dp(276),dp(72),dp(138)),ty=card.top+dp(8),edge=card.right-dp(10);
            cachedTile(presetTiles_[i],{card.left+dp(10),ty,tx-dp(12),card.bottom-dp(8)},[&](HDC buffer,RECT area){
                LayoutPreview(buffer,area,entry.look,true,i);
            });
            label({tx,ty,edge,ty+dp(24)},entry.name,medium,kTextPrimary);
            Text summary=Text(themes[int(entry.look.theme)])+L"  "+Hex(color)+L"  /  "+
                (s.backgroundEnabled?sources[int(s.backgroundType)]:L"Off")+L"  /  "+materials[int(s.uiSurfaceStyle)];
            label({tx,ty+dp(23),edge,ty+dp(48)},summary,detail,kTextSecondary);
            ty+=dp(53);
            button({tx,ty,tx+dp(82),ty+dp(33)},L"Apply",[this,i]{PresetAction(ApplySaved,i);});
            button({tx+dp(90),ty,tx+dp(186),ty+dp(33)},L"Preview",[this,i]{PreviewPreset(i);});
            RECT more{edge-dp(52),ty,edge,ty+dp(33)};
            button(more,L"\u2022\u2022\u2022",[this,i,more]{
                RECT anchor=more;anchor.left=anchor.right-Dips(180);
                OpenDropdown(DropdownKind::SettingsChoice,anchor,{L"Rename",L"Duplicate",L"Update",L"Delete",L"Export"},{0,1,2,3,4},{},-1);
                settingsChoice_=[this,i](int n){if(n>=0 && n<5) PresetAction(RenameSaved+n,i);};
            });
        }
        y+=rows*dp(114);
        close();
    }

    // Flow independent groups down each column, without equal-height gaps.
    int splitStart=0,firstBottom=0;
    auto columns=[&](int column){
        if(column==0)
        {
            splitStart=y;
            end=(mainX+mainEnd-space)/2;
        }
        else if(column==1)
        {
            firstBottom=y;y=splitStart;
            x=end+space;end=mainEnd;
        }
        else
        {
            x=mainX;end=mainEnd;y=std::max(y,firstBottom);
        }
        l=x+pad;r=end-pad;
    };

    if(tab==1)
    {
        using Type=BackgroundType;
        const bool image=a.backgroundType==Type::CustomImage;
        const bool gradient=a.backgroundType==Type::Gradient;
        bool hasImage=!a.imageRelativePath.empty();
        const bool paired=image && width>=dp(794);
        if(paired) columns(0);
        group(L"Background source",1,120);
        tiles(3,3,112,int(a.backgroundType),[](int i){return sources[i];},[&](RECT b,int i){
            if(i==0){Look sample;sample.theme=look.theme;LayoutPreview(dc,b,sample,true);}
            if(i==1)
            {
                if(appearanceSourceBitmap_)
                {
                    Gdiplus::Graphics g(dc);
                    g.SetInterpolationMode(Gdiplus::InterpolationModeBilinear);
                    auto source=draftSource_?draftSource_.get():appearanceSourceBitmap_.get();
                    float scale=std::max(float(b.right-b.left)/source->GetWidth(),float(b.bottom-b.top)/source->GetHeight());
                    int w=int(source->GetWidth()*scale),h=int(source->GetHeight()*scale);
                    g.SetClip(Gdiplus::Rect(b.left,b.top,b.right-b.left,b.bottom-b.top));
                    g.DrawImage(source,(b.left+b.right-w)/2,(b.top+b.bottom-h)/2,w,h);
                }
                else label(b,hasImage?L"Saved picture":L"+  Choose",detail,kTextSecondary,DT_CENTER);
            }
            if(i==2)
            {
                Gdiplus::Graphics g(dc);
                Gdiplus::LinearGradientBrush brush(Gdiplus::Point(b.left,b.top),Gdiplus::Point(b.right,b.bottom),AlphaColor(a.gradientColor1,255),AlphaColor(a.gradientColor2,255));
                g.FillRectangle(&brush,INT(b.left),INT(b.top),INT(b.right-b.left),INT(b.bottom-b.top));
            }
        },[this,hasImage](int i){
            if(i==1 && !hasImage){ChooseAppearanceBackgroundImage();return;}
            auto next=CurrentLook();next.settings.backgroundType=Type(i);next.settings.backgroundEnabled=true;CommitLook(next);
        });
        toggle(L"Background enabled",a.backgroundEnabled?L"Use the selected source.":L"Showing the theme color. Your picture is kept.",a.backgroundEnabled,
            change([](Look& v){v.settings.backgroundEnabled=!v.settings.backgroundEnabled;}));
        close();
        if(image)
        {
            if(paired)columns(1);
            group(L"Custom image",1+(recentImages_.empty()?0:1),60);
            Text imageInfo=L"No image selected";
            if(hasImage)
            {
                std::filesystem::path path(a.imageRelativePath);
                auto stem=path.stem().wstring();
                imageInfo=(stem.size()>28?stem.substr(0,12)+L"\u2026":stem)+path.extension().wstring();
                if(appearanceSourceBitmap_ && pictureDimensions_.cx>0)
                    imageInfo+=L"   \u00b7   "+std::to_wstring(pictureDimensions_.cx)+L" \u00d7 "+std::to_wstring(pictureDimensions_.cy);
            }
            label({l,y,r,y+dp(30)},imageInfo,medium,kTextPrimary);
            y+=dp(30);
            note(a.backgroundEnabled && !appearanceSourceBitmap_ && !appearanceSourceReloadPending_?
                L"Image missing or unreadable. Choose a replacement.":L"Drop a PNG, JPEG, WebP or BMP here.");
            int oldRight=r;r=std::min(r,l+dp(328));
            buttons({{hasImage?L"Replace image":L"Browse",[this]{ChooseAppearanceBackgroundImage();}},
                {L"Remove",change([](Look& v){v.settings.imageRelativePath.clear();v.settings.backgroundType=Type::Default;})}});
            r=oldRight;
            if(!recentImages_.empty())
            {
                std::vector<Text> list;
                for(const auto& path:recentImages_)
                {
                    const std::filesystem::path file(path);
                    auto name=file.stem().wstring();
                    if(name.rfind(L"custom_background_",0)==0) name=L"Picture "+name.substr(18);
                    else if(name.size()>12) name=name.substr(0,8)+L"\u2026";
                    list.push_back(name+file.extension().wstring());
                }
                auto found=std::find(recentImages_.begin(),recentImages_.end(),a.imageRelativePath);
                int index=int(found-recentImages_.begin());
                if(found==recentImages_.end())list.push_back(L"Current image");
                choice(L"Recent pictures",list,index,[this](Look& v,int i){
                    if(i<int(recentImages_.size())) v.settings.imageRelativePath=recentImages_[i];
                });
            }
            close();
            if(paired)columns(2);
        }
        if(a.backgroundEnabled && image)
        {
            if(paired) columns(0);
            const bool expandedColors=showAdjustments_.value_or(paired);
            group(L"Image adjustments",expandedColors?5:2);
            slider(L"Opacity",&Wallpaper::opacity,0,100,30);
            int savedRight=r;r=std::min(r,l+dp(316));
            buttons({{expandedColors?L"Hide color adjustments":L"Brightness, contrast and saturation",
                [this,refresh,expandedColors]{showAdjustments_=!expandedColors;refresh();}}});
            r=savedRight;
            if(expandedColors)
            {
                slider(L"Brightness",&Wallpaper::brightness,-100,100,0);
                slider(L"Contrast",&Wallpaper::contrast,-100,100,0);
                slider(L"Saturation",&Wallpaper::saturation,-100,100,0);
            }
            close();
            if(paired)columns(1);
        }
        if(gradient && a.backgroundEnabled)
        {
            const bool radial=a.gradientDirection==GradientDirection::Radial;
            group(L"Gradient",3+(!radial?2:0)+(a.middle?1:0),202);
            struct Pair{const wchar_t* name;COLORREF start,finish;};
            static const Pair colors[]={
                {L"Midnight",RGB(13,21,49),RGB(85,71,166)},{L"Crimson",RGB(51,8,30),RGB(217,51,40)},
                {L"Aurora",RGB(89,38,160),RGB(36,209,176)},{L"Forest",RGB(9,35,38),RGB(68,152,86)},
                {L"Ocean",RGB(12,59,141),RGB(65,189,214)},{L"Slate",RGB(39,45,64),RGB(162,179,192)}};
            tiles(6,3,66,-1,[](int i){return colors[i].name;},[&](RECT b,int i){
                Gdiplus::Graphics g(dc);
                Gdiplus::LinearGradientBrush brush(Gdiplus::Point(b.left,b.top),Gdiplus::Point(b.right,b.top),
                    AlphaColor(colors[i].start,255),AlphaColor(colors[i].finish,255));
                g.FillRectangle(&brush,INT(b.left),INT(b.top),INT(b.right-b.left),INT(b.bottom-b.top));
            },[this](int i){auto next=CurrentLook();auto& b=next.settings;b.gradientColor1=colors[i].start;b.gradientColor2=colors[i].finish;
                b.middle=false;selectedStop_=0;CommitLook(next);});
            choice(L"Type",{L"Linear",L"Radial"},int(radial),[](Look& v,int i){
                v.settings.gradientDirection=i?GradientDirection::Radial:GradientDirection::Diagonal;
            });
            if(!radial)
            {
                buttons({{L"Horizontal",change([](Look& v){v.settings.angle=0;})},{L"Vertical",change([](Look& v){v.settings.angle=90;})},
                    {L"Diagonal",change([](Look& v){v.settings.angle=-1;v.settings.gradientDirection=GradientDirection::Diagonal;})}});
                if(a.angle<0)
                {
                    int angle=a.gradientDirection==GradientDirection::TopToBottom?90:a.gradientDirection==GradientDirection::LeftToRight?0:
                        int(std::round(std::atan2(clientRect_.bottom,clientRect_.right)*180/3.14159265));
                    slider(L"Angle",&Wallpaper::angle,0,359,45,L"\u00b0",angle);
                }
                else slider(L"Angle",&Wallpaper::angle,0,359,45,L"\u00b0");
            }
            if(selectedStop_==1 && !a.middle) selectedStop_=0;
            RECT strip{l+dp(10),y+dp(9),r-dp(10),y+dp(35)};
            gradientStrip_=strip;
            COLORREF stops[]={a.gradientColor1,a.middleColor,a.gradientColor2};
            if(visible(strip))
            {
                Gdiplus::Graphics g(dc);
                Gdiplus::LinearGradientBrush brush(Gdiplus::Point(strip.left,y),Gdiplus::Point(strip.right,y),AlphaColor(stops[0],255),AlphaColor(stops[2],255));
                Gdiplus::Color ramp[]={AlphaColor(stops[0],255),AlphaColor(stops[1],255),AlphaColor(stops[2],255)};
                const float pos[]={0,a.stop/100.f,1};
                if(a.middle)brush.SetInterpolationColors(ramp,pos,3);
                g.FillRectangle(&brush,INT(strip.left),INT(strip.top),INT(strip.right-strip.left),INT(strip.bottom-strip.top));
            }
            for(int i:{0,2,1})
            {
                if(i==1 && !a.middle)continue;
                int xx=i==0?strip.left:i==2?strip.right:strip.left+MulDiv(strip.right-strip.left,a.stop,100);
                RECT b{xx-dp(9),y+dp(5),xx+dp(9),y+dp(40)};
                if(visible(b))
                {
                    FillRoundRect(dc,b,dp(6),stops[i]);
                    StrokeRoundRect(dc,b,dp(6),kTextPrimary);
                    if(selectedStop_==i)label(b,L"\u2713",detail,Foreground(stops[i],kTextPrimary),DT_CENTER);
                }
                bind(b,Text(i==0?L"Start":i==2?L"End":L"Middle")+L" stop "+Hex(stops[i]),[this,i,refresh]{selectedStop_=i;refresh();});
            }
            y+=dp(54);
            buttons({{L"Pick color",[this]{StudioColor(selectedStop_,false);}},{Hex(stops[selectedStop_]),[this]{StudioColor(selectedStop_,true);}},
                {a.middle?L"Remove stop":L"Add stop",change([this](Look& v){v.settings.middle=!v.settings.middle;selectedStop_=v.settings.middle?1:0;})}});
            if(a.middle) slider(L"Middle stop",&Wallpaper::stop,1,99,50);
            slider(L"Intensity",&Wallpaper::gradientIntensity,0,100,80);
            close();
        }
        if(a.backgroundEnabled && (gradient || image))
        {
            bool blend=gradient?a.gradientBlendWithTheme:a.blendWithTheme;
            group(L"Effects",4+int(image)+int(blend),30);
            if(image) slider(L"Blur level",&Wallpaper::blur,0,40,12,L"");
            slider(L"Theme shade",&Wallpaper::darken,0,90,45);
            note(L"Shade uses the background. Tint uses the palette accent.");
            slider(L"Vignette",&Wallpaper::vignetteAlpha,0,180,45,L"");
            toggle(L"Blend with theme",L"Apply the palette tint.",blend,change([gradient](Look& v){
                auto& b=gradient?v.settings.gradientBlendWithTheme:v.settings.blendWithTheme;b=!b;
            }));
            if(blend) slider(L"Theme tint",&Wallpaper::tintStrength,0,100,50);
            toggle(L"Protect readability",look.theme==AppTheme::Light?L"Keep at least 20% theme shade.":L"Keep at least 32% theme shade.",
                a.protectReadability,change([](Look& v){v.settings.protectReadability=!v.settings.protectReadability;}));
            close();
        }
        if(a.backgroundEnabled && image)
        {
            if(paired)columns(2);
            using Id=BackgroundPreset;
            struct Tile { Id id; const wchar_t* title; };
            constexpr Tile gallery[]={{Id::Original,L"Original"},{Id::Subtle,L"Subtle"},{Id::Blurred,L"Blurred"},
                {Id::DarkGlass,L"Dark Glass"},{Id::Cinematic,L"Cinematic"},{Id::Vibrant,L"Vibrant"},
                {Id::Monochrome,L"Monochrome"},{Id::Minimal,L"Minimal"}};
            constexpr int count=int(std::size(gallery));
            int selected=-1;
            for(int i=0;i<count;++i)
            {
                Wallpaper sample=a;
                Finish(sample,gallery[i].id);
                if(SameFinish(a,sample)) selected=i;
            }
            // Span both columns only when the strip can never scroll over the
            // pinned canvas. Shorter windows keep the gallery in the editor.
            const int stripHeight=std::clamp(MulDiv(full/count,96,dpi_)*9/16+32,120,170);
            const int stripSpace=dp(100)+(showFinishes_?dp(stripHeight+8):0);
            if(wide && full>=dp(1350) && studioPreview_.bottom+space+stripSpace+dp(24)<=contentRect_.bottom)
            {
                end=right;r=end-pad;
                y=std::max(y,int(studioPreview_.bottom)+space-offset);
            }
            const int per=r-l>=dp(1318)?8:r-l>=dp(632)?4:2;
            const int height=per==8?stripHeight:std::clamp(MulDiv((r-l)/per,96,dpi_)*9/16+32,120,172);
            group(L"Image finishes",0,30+(showFinishes_?(count/per)*(height+8):0));
            button({r-dp(116),y-dp(40),r,y-dp(6)},showFinishes_?L"Collapse":L"Show all",
                [this,refresh]{showFinishes_=!showFinishes_;refresh();});
            Text state=selected<0?L"Custom":Text(gallery[selected].title);
            note(state+(a.protectReadability?L"   \u00b7   Original turns off readability shade.":L"   \u00b7   Keeps your framing."));
            if(showFinishes_)
            {
                if(dc && !beforeDraft_)
                {
                    auto key=StudioFrameKey(a,look.theme,clientRect_);
                    if(key!=finishKey_){for(auto& thumb:finishPreviews_)thumb.reset();finishKey_=key;}
                }
                std::unique_ptr<Gdiplus::Bitmap> sharedFrame;
                const int tw=std::clamp(((r-l+dp(8))/per-dp(22))*2,1,480);
                const int th=std::max(1,MulDiv(tw,clientRect_.bottom,std::max(1L,clientRect_.right)));
                auto source=draftSource_?draftSource_.get():appearanceSourceBitmap_.get();
                tiles(count,per,height,selected,[&](int i){return gallery[i].title;},[&](RECT b,int i){
                    auto& thumb=finishPreviews_[i];
                    if(!thumb && appearanceSourceBitmap_ && !beforeDraft_)
                    {
                        Wallpaper frame=a;
                        Finish(frame,gallery[i].id);
                        // Supersample small tiles so soft focus survives reduction.
                        if(!sharedFrame)sharedFrame=FrameWallpaper(frame,source,tw,th);
                        thumb=RenderWallpaper(frame,look.theme,source,tw,th,clientRect_.right,sharedFrame.get());
                    }
                    if(!thumb)return;
                    const double scale=std::min(double(b.right-b.left)/thumb->GetWidth(),double(b.bottom-b.top)/thumb->GetHeight());
                    int drawW=int(thumb->GetWidth()*scale),drawH=int(thumb->GetHeight()*scale);
                    Gdiplus::Graphics g(dc);
                    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
                    g.DrawImage(thumb.get(),int(b.left+b.right-drawW)/2,int(b.top+b.bottom-drawH)/2,drawW,drawH);
                },[this,gallery](int i){auto next=CurrentLook();Finish(next.settings,gallery[i].id);CommitLook(next);});
            }
            close();
        }
    }

    if(tab==2)
    {
        const bool split=width>=dp(832);
        if(split)columns(0);
        const bool solid=a.uiSurfaceStyle==UiSurfaceStyle::Solid;
        group(L"Surface materials",solid?0:1,208);
        tiles(3,3,170,int(a.uiSurfaceStyle),[](int i){return materials[i];},[&](RECT b,int i){
            cachedTile(materialTiles_[i],b,[&](HDC dc,RECT b){
                // The same crop and panel content, using the real material pass.
                const int w=b.right-b.left,h=b.bottom-b.top;
                if(appearanceBackgroundCacheDc_ && a.backgroundEnabled)
                {
                    int crop=std::min(int(nativeSize_.cx),MulDiv(w,nativeSize_.cy,h));
                    StretchBlt(dc,b.left,b.top,w,h,appearanceBackgroundCacheDc_,(nativeSize_.cx-crop)/2,0,crop,nativeSize_.cy,SRCCOPY);
                }
                else FillOpaqueRoundRect(dc,b,0,kAppBackground);
                // A strip of app tiles behind the panel also works with a flat wallpaper.
                for(int j=0;j<3;j++)
                {
                    int sx=b.left+j*w/3;
                    RECT tile{sx+dp(2),b.top+dp(5),sx+w/3-dp(2),b.top+dp(49)};
                    FillOpaqueRoundRect(dc,tile,dp(5),j==1?kAccent:kAccentSoft);
                    FillOpaqueRoundRect(dc,{sx+dp(7),tile.top+dp(6),tile.right-dp(4),tile.top+dp(10)},dp(2),
                        Foreground(j==1?kAccent:kAccentSoft,kTextPrimary));
                }
                RECT surface{b.left+dp(4),b.top+dp(20),b.right-dp(4),b.bottom-dp(4)};
                StudioMaterialScope material(UiSurfaceStyle(i),a.uiSurfaceOpacity);
                FillUiSurfaceRoundRect(dc,surface,dp(8),kPanelBackground,UiSurfaceRole::Panel);
                StrokeRoundRect(dc,surface,dp(8),kBorder);
                int mid=(b.left+b.right)/2;
                DrawTextLine(dc,L"Audio",{surface.left,surface.top+dp(5),surface.right,surface.top+dp(31)},
                    medium,kTextPrimary,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
                DrawTextLine(dc,L"Equalizer",{surface.left,surface.top+dp(31),surface.right,surface.top+dp(55)},
                    detail,kTextSecondary,DT_CENTER|DT_SINGLELINE|DT_VCENTER);
                auto palette=ComponentPalette();
                palette.surfaceStyle=rex::ui::SurfaceStyle(i);
                rex::ui::PaintSwitch(dc,{mid-dp(18),surface.bottom-dp(36),mid+dp(18),surface.bottom-dp(16)},1,dpi_,palette);
            });
        },[this](int i){auto next=CurrentLook();next.settings.uiSurfaceStyle=UiSurfaceStyle(i);CommitLook(next);});
        if(!solid)slider(L"Strength",&SurfacePreferences::uiSurfaceOpacity,35,100,100);
        note(solid?L"Opaque panels and controls.":a.uiSurfaceStyle==UiSurfaceStyle::Glass?
            L"Glass adds a sheen and lighter borders without blur.":L"Strength varies across panels, menus and inputs.");
        close();
        group(L"Clock and date",a.hideClock?1:3);
        toggle(L"Show clock",L"Use the local time on this PC.",!a.hideClock,change([](Look& v){v.settings.hideClock=!v.settings.hideClock;}));
        if(!a.hideClock)
        {
            choice(L"Format",{L"MM/DD \u00b7 24 hour",L"MM/DD \u00b7 12 hour",L"ISO \u00b7 24 hour",L"Weekday \u00b7 12 hour",
                L"Weekday \u00b7 24 hour",L"Time \u00b7 12 hour",L"Time \u00b7 24 hour",L"Short date + time",L"Full date + time"},
                a.clockStyle?a.clockStyle+3:int(look.clock),[](Look& v,int i){v.settings.clockStyle=std::max(0,i-3);if(i<4)v.clock=ClockFormat(i);});
            studioClockLabel_={l,y,r-dp(90),y+step};
            toggle(L"Show seconds",CurrentDateTimeLabel(),a.seconds,change([](Look& v){v.settings.seconds=!v.settings.seconds;}));
        }
        close();
        if (split)columns(1);
        group(L"Layout and scaling",3,30);
        int scale=int(std::find(std::begin(scales),std::end(scales),a.scale)-std::begin(scales));
        choice(L"Interface scale",{L"90%",L"100%",L"110%",L"125%"},scale,[](Look& v,int i){v.settings.scale=scales[i];});
        note(L"Scale adapts to the window. Ctrl+0 resets it.");
        choice(L"Tool cards per row",{L"Auto",L"1",L"2",L"3",L"4",L"5",L"6"},a.automaticColumns?0:look.columns,
            [](Look& v,int i){v.settings.automaticColumns=!i;if(i)v.columns=i;});
        choice(L"Spacing",{L"Compact",L"Comfortable",L"Spacious"},a.density,[](Look& v,int i){v.settings.density=i;});
        close();
        bool glow=a.borderEdgeGlowEnabled && !a.reducedMotion && systemMotion_;
        int match=MatchingStyle(a);
        group(match<0?L"Rendering style   \u00b7   Custom":L"Rendering style",1,30);
        const wchar_t* styles[]={L"Minimal",L"Balanced",L"Enhanced"};
        for(int i=0;i<3;++i)
        {
            RECT b=segment(l,r,3,i,y+(step-dp(36))/2,dp(36));
            selectedBox(b,i==match);
            label(b,Text(i==match?L"\u2713  ":L"")+styles[i],detail,kTextPrimary,DT_CENTER);
            bind(b,Text(styles[i])+(i==match?L", selected":L""),change([i](Look& v){ApplyStyle(v.settings,i);}));
        }
        y+=step;
        const wchar_t* descriptions[]={L"Solid panels, instant scrolling, no glow.",
            L"Translucent panels, smooth scrolling, soft glow.",L"Glass panels, smooth scrolling, full glow."};
        int styleHint=match;
        for(int i=0;i<3;++i)
        {
            const auto& item=settingsItems_[settingsItems_.size()-3+i];
            if(hot(item.bounds) || settingsFocus_==int(settingsItems_.size())-3+i)styleHint=i;
        }
        studioStyleHint_={l,y-(step-dp(36))/2,r,y+dp(30)};
        note(styleHint<0?L"Sets material, strength, scrolling and glow.":descriptions[styleHint]);
        close();
        group(L"Motion and effects",3+(glow?2:0));
        toggle(L"Border edge glow",L"Follow the pointer with the active accent.",a.borderEdgeGlowEnabled,
            change([](Look& v){v.settings.borderEdgeGlowEnabled=!v.settings.borderEdgeGlowEnabled;}));
        if(glow)
        {
            slider(L"Intensity",&SurfacePreferences::glowIntensity,10,100,100);
            slider(L"Radius",&SurfacePreferences::glowRadius,40,140,100);
        }
        toggle(L"Smooth scrolling",L"Ease wheel movement in supported lists.",a.smoothScrollingEnabled,
            change([](Look& v){v.settings.smoothScrollingEnabled=!v.settings.smoothScrollingEnabled;}));
        toggle(L"Reduced motion",systemMotion_?L"Pause smooth scrolling and edge glow.":L"Windows animations are off.",a.reducedMotion,
            change([](Look& v){v.settings.reducedMotion=!v.settings.reducedMotion;}));
        close();
        if(split)columns(2);
    }
    if(dc) RestoreDC(dc,saved);
    return std::max(y-top+dp(6),dp(426));
}
