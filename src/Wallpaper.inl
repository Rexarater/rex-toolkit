// One compositor for the wallpaper, editing canvas and effect thumbnails.
namespace {
// Gallery tiles share this unadjusted crop. Every effect still starts from
// the same pixels, including transparent edges from fitting or rotation.
std::unique_ptr<Gdiplus::Bitmap> FrameWallpaper(const Wallpaper& appearance,
    Gdiplus::Bitmap* source,int width,int height)
{
    auto imageLayer = std::make_unique<Gdiplus::Bitmap>(width, height, PixelFormat32bppPARGB);
    Gdiplus::Graphics imageGraphics(imageLayer.get());
    imageGraphics.Clear(Gdiplus::Color(0, 0, 0, 0));
    imageGraphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    const int imageWidth = static_cast<int>(source->GetWidth());
    const int imageHeight = static_cast<int>(source->GetHeight());
    const double scale = rex::studio::ImageScale(width,height,imageWidth,imageHeight,appearance);
    const int drawWidth = std::max(1, static_cast<int>(std::round(imageWidth * scale)));
    const int drawHeight = std::max(1, static_cast<int>(std::round(imageHeight * scale)));
    const float centerX = static_cast<float>(width) * 0.5f + static_cast<float>(appearance.offsetX * width) / 200.0f;
    const float centerY = static_cast<float>(height) * 0.5f + static_cast<float>(appearance.offsetY * height) / 200.0f;
    imageGraphics.TranslateTransform(centerX, centerY);
    imageGraphics.RotateTransform(static_cast<Gdiplus::REAL>(appearance.imageRotation));
    imageGraphics.DrawImage(
        source,
        -drawWidth / 2,
        -drawHeight / 2,
        drawWidth,
        drawHeight);
    imageGraphics.ResetTransform();
    return imageLayer;
}

std::unique_ptr<Gdiplus::Bitmap> RenderWallpaper(const Wallpaper& appearance, AppTheme theme,
    Gdiplus::Bitmap* source, int width, int height, int referenceWidth=0,Gdiplus::Bitmap* framed=nullptr)
{
    if(width<=0 || height<=0 || (appearance.backgroundType==BackgroundType::CustomImage && !source)) return {};
    auto cache=std::make_unique<Gdiplus::Bitmap>(width,height,PixelFormat32bppPARGB);
    if(cache->GetLastStatus()!=Gdiplus::Ok) return {};
    const auto palette=PaletteForTheme(theme);
    auto color = [](COLORREF value, BYTE alpha = 255)
    {
        return Gdiplus::Color(alpha, GetRValue(value), GetGValue(value), GetBValue(value));
    };
    Gdiplus::Graphics graphics(cache.get());
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    graphics.Clear(color(palette.appBackground));

    if (appearance.backgroundType == BackgroundType::CustomImage)
    {
        std::unique_ptr<Gdiplus::Bitmap> localFrame;
        if(!framed)
        {
            localFrame=FrameWallpaper(appearance,source,width,height);
            framed=localFrame.get();
        }
        if(!framed)return {};
        Gdiplus::Bitmap* layerToDraw = framed;
        std::unique_ptr<Gdiplus::Bitmap> blurredLayer;
        if (appearance.blur > 0)
        {
            const int factor = 1 + appearance.blur / 4;
            // The blur is a downsample ratio in viewport pixels. Use the same
            // intermediate detail at thumbnail size, capped by its resolution.
            const int logicalWidth=referenceWidth>0?referenceWidth:width;
            const int smallWidth = std::clamp(logicalWidth / factor,1,width);
            const int smallHeight = std::clamp(MulDiv(height,logicalWidth,width) / factor,1,height);
            Gdiplus::Bitmap downsampled(smallWidth, smallHeight, PixelFormat32bppPARGB);
            Gdiplus::Graphics smallGraphics(&downsampled);
            smallGraphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
            smallGraphics.DrawImage(framed, 0, 0, smallWidth, smallHeight);
            blurredLayer = std::make_unique<Gdiplus::Bitmap>(width, height, PixelFormat32bppPARGB);
            Gdiplus::Graphics blurGraphics(blurredLayer.get());
            blurGraphics.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBilinear);
            blurGraphics.DrawImage(&downsampled, 0, 0, width, height);
            layerToDraw = blurredLayer.get();
        }

        const float alpha = static_cast<float>(appearance.opacity) / 100.0f;
        Gdiplus::ColorMatrix alphaMatrix {
            1, 0, 0, 0, 0,
            0, 1, 0, 0, 0,
            0, 0, 1, 0, 0,
            0, 0, 0, alpha, 0,
            0, 0, 0, 0, 1
        };
        if (appearance.brightness || appearance.contrast || appearance.saturation)
        {
            const float sat=1+appearance.saturation/100.f, gain=1+appearance.contrast/100.f;
            const float weights[]={0.2126f,0.7152f,0.0722f};
            for(int i=0;i<3;++i)
            {
                for(int j=0;j<3;++j)
                    alphaMatrix.m[i][j]=gain*((i==j?sat:0)+(1-sat)*weights[i]);
                alphaMatrix.m[4][i]=appearance.brightness/100.f+0.5f*(1-gain);
            }
        }
        Gdiplus::ImageAttributes attributes;
        attributes.SetColorMatrix(&alphaMatrix);
        graphics.DrawImage(layerToDraw, Gdiplus::Rect(0, 0, width, height), 0, 0, width, height, Gdiplus::UnitPixel, &attributes);
    }
    else
    {
        const BYTE alpha = static_cast<BYTE>(std::clamp(appearance.gradientIntensity, 0, 100) * 255 / 100);
        Gdiplus::Color colors[]={color(appearance.gradientColor1,alpha),color(appearance.middleColor,alpha),color(appearance.gradientColor2,alpha)};
        const float positions[]={0,appearance.stop/100.f,1};
        if (appearance.gradientDirection == GradientDirection::Radial)
        {
            Gdiplus::GraphicsPath path;
            path.AddEllipse(0, 0, width, height);
            Gdiplus::PathGradientBrush brush(&path);
            brush.SetCenterColor(color(appearance.gradientColor1, alpha));
            Gdiplus::Color edge = color(appearance.gradientColor2, alpha);
            INT count = 1;
            brush.SetSurroundColors(&edge, &count);
            if(appearance.middle)
            {
                std::swap(colors[0],colors[2]);
                const float reversed[]={0,1-positions[1],1};
                brush.SetInterpolationColors(colors,reversed,3);
            }
            graphics.FillRectangle(&brush, 0, 0, width, height);
        }
        else
        {
            Gdiplus::Point start(0, 0);
            Gdiplus::Point end(width, height);
            if (appearance.gradientDirection == GradientDirection::TopToBottom) end = { 0, height };
            else if (appearance.gradientDirection == GradientDirection::LeftToRight) end = { width, 0 };
            if(appearance.angle>=0)
            {
                double angle=appearance.angle*3.141592653589793/180;
                double dx=std::cos(angle),dy=std::sin(angle);
                double extent=std::abs(width*dx)+std::abs(height*dy);
                start={int(std::floor((width-dx*extent)/2)),int(std::floor((height-dy*extent)/2))};
                end={width-start.X,height-start.Y};
            }
            Gdiplus::LinearGradientBrush brush(start, end, color(appearance.gradientColor1, alpha), color(appearance.gradientColor2, alpha));
            if(appearance.middle) brush.SetInterpolationColors(colors,positions,3);
            graphics.FillRectangle(&brush, 0, 0, width, height);
        }
    }

    const int protectedMinimum = theme == AppTheme::Light ? 20 : 32;
    const int effectiveDarken = appearance.protectReadability
        ? std::max(appearance.darken, protectedMinimum)
        : appearance.darken;

    if (effectiveDarken > 0)
    {
        Gdiplus::SolidBrush darkenBrush(color(palette.appBackground, static_cast<BYTE>(effectiveDarken * 255 / 100)));
        graphics.FillRectangle(&darkenBrush, 0, 0, width, height);
    }

    const bool blend = appearance.backgroundType == BackgroundType::Gradient
        ? appearance.gradientBlendWithTheme
        : appearance.blendWithTheme;
    if (blend && appearance.tintStrength > 0)
    {
        const BYTE tintAlpha = static_cast<BYTE>(appearance.tintStrength * 110 / 100);
        Gdiplus::SolidBrush tintBrush(color(palette.accent, tintAlpha));
        graphics.FillRectangle(&tintBrush, 0, 0, width, height);
    }

    int vignetteAlpha=appearance.vignetteAlpha;
    if (vignetteAlpha > 0)
    {
        Gdiplus::GraphicsPath path;
        path.AddRectangle(Gdiplus::Rect(0, 0, width, height));
        Gdiplus::PathGradientBrush vignette(&path);
        vignette.SetCenterColor(Gdiplus::Color(0, 0, 0, 0));
        Gdiplus::Color edge(static_cast<BYTE>(vignetteAlpha), 0, 0, 0);
        INT count = 1;
        vignette.SetSurroundColors(&edge, &count);
        graphics.FillRectangle(&vignette, 0, 0, width, height);
    }
    if(graphics.GetLastStatus()!=Gdiplus::Ok) return {};
    return cache;
}
}

void ToolkitApp::InstallWallpaper(std::unique_ptr<Gdiplus::Bitmap> cache)
{
    if (!cache) return;
    materialTiles_={};
    ReleaseAppearanceBackgroundNativeCache();
    nativeSize_={LONG(cache->GetWidth()),LONG(cache->GetHeight())};
    HBITMAP nativeBitmap = nullptr;
    if (cache->GetHBITMAP(Gdiplus::Color(255, 0, 0, 0), &nativeBitmap) == Gdiplus::Ok && nativeBitmap)
    {
        HDC nativeDc = CreateCompatibleDC(nullptr);
        if (nativeDc)
        {
            appearanceBackgroundCacheBitmap_ = nativeBitmap;
            appearanceBackgroundCacheDc_ = nativeDc;
            appearanceBackgroundCachePreviousBitmap_ = static_cast<HBITMAP>(SelectObject(nativeDc, nativeBitmap));
        }
        else
        {
            DeleteObject(nativeBitmap);
        }
    }
    if (!appearanceBackgroundCacheDc_) appearanceBackgroundCache_=std::move(cache);
    else appearanceBackgroundCache_.reset();
}

void ToolkitApp::CompleteWallpaper()
{
    if(!wallpaperJob_.valid() || wallpaperJob_.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready) return;
    KillTimer(hwnd_,kWallpaperTimer);
    std::unique_ptr<Gdiplus::Bitmap> full;
    try { full=wallpaperJob_.get(); } catch (...) {}
    if(jobVersion_==wallpaperVersion_ && full)
    {
        InstallWallpaper(std::move(full));
        InvalidateToolCardCache();
        InvalidateRect(hwnd_,nullptr,FALSE);
    }
    if(renderAgain_)
    {
        renderAgain_=false;
        appearanceBackgroundCacheDirty_=true;
        InvalidateRect(hwnd_,nullptr,FALSE);
    }
}

void ToolkitApp::EnsureAppearanceBackgroundCache()
{
    const auto& a=appSettings_.appearance;
    const int w=std::max(1L,clientRect_.right), h=std::max(1L,clientRect_.bottom);
    if (!appearanceBackgroundCacheDirty_ && appearanceBackgroundCacheSize_.cx==w && appearanceBackgroundCacheSize_.cy==h) return;
    ++wallpaperVersion_;
    appearanceBackgroundCacheDirty_=false;
    appearanceBackgroundCacheSize_={w,h};
    renderAgain_=false;
    if(a.backgroundType==BackgroundType::CustomImage && appearanceSourceReloadPending_ && a.backgroundEnabled)
    {
        if(!assetJob_.valid())
        {
            auto path=AppearanceImagePath();
            auto image=std::make_shared<Picture>();
            RunAssetJob([path,image]{return DecodePicture(path,*image);},[this,path,image](bool){
                if(path==AppearanceImagePath()) UsePicture(*image);
            });
        }
    }
    if(!a.backgroundEnabled || a.backgroundType==BackgroundType::Default ||
        (a.backgroundType==BackgroundType::CustomImage && !appearanceSourceBitmap_))
    {
        ReleaseAppearanceBackgroundNativeCache();
        appearanceBackgroundCache_.reset();
        return;
    }

    // Keep the UI responsive while editing. Only one full render is allowed
    // in flight. Its private bitmap is never accessed by the UI thread.
    int draftWidth=std::min(w,560);
    InstallWallpaper(RenderWallpaper(a,appSettings_.theme,draftSource_?draftSource_.get():appearanceSourceBitmap_.get(),draftWidth,std::max(1,MulDiv(draftWidth,h,w))));
    if(beforeDraft_ || w==draftWidth) return;
    if(wallpaperJob_.valid()) {renderAgain_=true;return;}
    try
    {
        std::unique_ptr<Gdiplus::Bitmap> source;
        if(a.backgroundType==BackgroundType::CustomImage)
            source.reset(appearanceSourceBitmap_->Clone(0,0,int(appearanceSourceBitmap_->GetWidth()),int(appearanceSourceBitmap_->GetHeight()),PixelFormat32bppPARGB));
        jobVersion_=wallpaperVersion_;
        wallpaperJob_=std::async(std::launch::async,[source=std::move(source),a,theme=appSettings_.theme,w,h]{
            return RenderWallpaper(a,theme,source.get(),w,h);
        });
        SetTimer(hwnd_,kWallpaperTimer,25,nullptr);
    }
    catch (...) { appearanceStatusMessage_=L"Using a smaller preview to conserve memory."; }
}
