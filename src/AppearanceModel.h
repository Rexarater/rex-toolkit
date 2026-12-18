#pragma once
#include "Contrast.h"
#include <windows.h>
#include <array>
#include <set>
#include <string>
#include <vector>
#include <algorithm>
#include <optional>
#include <cmath>
#include <nlohmann/json.hpp>

enum class ClockFormat
{
    MonthDay24,
    MonthDay12,
    Iso24,
    Friendly12
};

enum class AppTheme
{
    Dark,
    Light,
    Midnight,
    Forest,
    Rose,
    HighContrast
};

enum class BackgroundType
{
    Default,
    CustomImage,
    Gradient
};

enum class BackgroundScaleMode
{
    Cover,
    Contain,
    Stretch,
    Tile,
    Original
};

enum class BackgroundPosition
{
    Center,
    Top,
    Bottom,
    Left,
    Right,
    TopLeft,
    TopRight,
    BottomLeft,
    BottomRight,
    Custom
};

enum class BackgroundVignette
{
    Off,
    Low,
    Medium,
    High
};

enum class BackgroundPreset
{
    Subtle,
    Blurred,
    DarkGlass,
    Cinematic,
    Vibrant,
    Minimal,
    Original,
    Monochrome
};

enum class GradientDirection
{
    TopToBottom,
    LeftToRight,
    Diagonal,
    Radial
};

enum class UiSurfaceStyle
{
    Solid,
    Translucent,
    Glass
};

struct Wallpaper
{
    BackgroundType backgroundType = BackgroundType::Default;
    bool backgroundEnabled = true;
    std::wstring imageRelativePath;
    int opacity = 30;
    int blur = 12;
    int darken = 45;
    int tintStrength = 50;
    bool blendWithTheme = true;
    BackgroundScaleMode scaleMode = BackgroundScaleMode::Cover;
    BackgroundPosition position = BackgroundPosition::Center;
    int offsetX = 0;
    int offsetY = 0;
    int imageZoom = 100;
    int imageRotation = 0;
    BackgroundVignette vignette = BackgroundVignette::Low;
    BackgroundPreset preset = BackgroundPreset::Subtle;
    bool protectReadability = true;
    COLORREF gradientColor1 = RGB(23, 54, 99);
    COLORREF gradientColor2 = RGB(18, 20, 28);
    GradientDirection gradientDirection = GradientDirection::Diagonal;
    int gradientIntensity = 80;
    bool gradientBlendWithTheme = true;
    bool fit = false;
    int vignetteAlpha = 45;
    int brightness = 0, contrast = 0, saturation = 0;
    int angle = -1; // -1 keeps the original viewport-relative diagonal
    bool middle = false;
    COLORREF middleColor = RGB(87, 74, 158);
    int stop = 50;
};

struct SurfacePreferences
{
    UiSurfaceStyle uiSurfaceStyle = UiSurfaceStyle::Solid;
    int uiSurfaceOpacity = 100;
    bool borderEdgeGlowEnabled = true;
    bool smoothScrollingEnabled = true;
    int scale = 100, density = 1;
    bool automaticColumns = false;
    int clockStyle = 0;
    bool seconds = true, hideClock = false;
    int glowIntensity = 100, glowRadius = 100;
    bool reducedMotion = false;
};

struct ThemePreferences
{
    bool customHighlightColorEnabled = false;
    COLORREF highlightColor = RGB(83, 147, 245);
    bool followWindows = false;
    int light = 1, dark = 0;
};

struct AppearanceSettings : Wallpaper, SurfacePreferences, ThemePreferences {};

namespace rex::studio
{
using Json = nlohmann::json;
inline bool SafePath(const std::wstring& path)
{
    const std::wstring prefix=L"backgrounds\\";
    return path.size()>prefix.size() && path.size()<128 && path.compare(0,prefix.size(),prefix)==0 &&
        path.find_first_not_of(L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-",prefix.size())==path.npos &&
        path.find(L"..")==path.npos;
}
struct Look
{
    AppearanceSettings settings;
    AppTheme theme = AppTheme::Dark;
    ClockFormat clock = ClockFormat::MonthDay24;
    int columns = 3;
};

class History
{
    std::vector<Look> undo_, redo_;
public:
    const Look* Target(int direction) const
    {
        const auto& entries=direction<0?undo_:redo_;
        return entries.empty()?nullptr:&entries.back();
    }
    // Called once after a successful settings write. Assets stay on disk.
    void Record(const Look& previous,int direction=0)
    {
        if(direction<0) undo_.pop_back();
        else if(direction>0) redo_.pop_back();
        else redo_.clear();
        auto& entries=direction<0?redo_:undo_;
        if(entries.size()==32) entries.erase(entries.begin());
        entries.push_back(previous);
    }
};

inline void ApplyStyle(SurfacePreferences& pref,int index)
{
    pref.uiSurfaceStyle=UiSurfaceStyle(index);
    pref.uiSurfaceOpacity=index==0?100:index==1?85:95;
    pref.smoothScrollingEnabled=pref.borderEdgeGlowEnabled=index!=0;
    pref.glowIntensity=index==1?65:100;
    pref.glowRadius=index==1?85:100;
}

inline int MatchingStyle(const SurfacePreferences& pref)
{
    int index=int(pref.uiSurfaceStyle);
    SurfacePreferences sample;
    ApplyStyle(sample,index);
    return pref.uiSurfaceOpacity==sample.uiSurfaceOpacity &&
        pref.smoothScrollingEnabled==sample.smoothScrollingEnabled &&
        pref.borderEdgeGlowEnabled==sample.borderEdgeGlowEnabled &&
        pref.glowIntensity==sample.glowIntensity && pref.glowRadius==sample.glowRadius ? index : -1;
}

inline Wallpaper OriginalFrame(Wallpaper frame)
{
    frame.opacity=100;
    frame.brightness=frame.contrast=frame.saturation=0;
    frame.blur=frame.darken=frame.tintStrength=frame.vignetteAlpha=0;
    frame.protectReadability=false;
    return frame;
}

inline int WorkspaceWidth(int width, int dpi)
{
    // Use most of a laptop window, then transition to wider desktop gutters.
    return std::min(std::max(MulDiv(1620,dpi,96),width*81/100),std::max(0,width-MulDiv(48,dpi,96)));
}

struct Preset { std::wstring name; Look look; };
constexpr int vignetteLevels[] = {0,45,85,130};
constexpr int scales[] = {90,100,110,125};
constexpr const wchar_t* themes[] = {L"Dark",L"Light",L"Midnight",L"Forest",L"Rose",L"High Contrast"};
constexpr const wchar_t* materials[] = {L"Solid",L"Translucent",L"Glass"};
constexpr const wchar_t* sources[] = {L"Default",L"Custom image",L"Gradient"};

// Same field definitions for reading and writing. No paths, names or unrelated preferences.
template<class Visit>
void Fields(Look& v, bool extensionsOnly, Visit field)
{
    auto& a = v.settings;
    if (!extensionsOnly)
    {
        field("theme",v.theme,0,5);
        field("clock",v.clock,0,3);
        field("columns",v.columns,1,6);
        field("backgroundType",a.backgroundType,0,2);
        field("backgroundEnabled",a.backgroundEnabled,0,1);
        field("opacity",a.opacity,0,100);
        field("blur",a.blur,0,40);
        field("darken",a.darken,0,90);
        field("tintStrength",a.tintStrength,0,100);
        field("blendWithTheme",a.blendWithTheme,0,1);
        field("scaleMode",a.scaleMode,0,4);
        field("position",a.position,0,9);
        field("offsetX",a.offsetX,-100,100);
        field("offsetY",a.offsetY,-100,100);
        field("imageZoom",a.imageZoom,25,300);
        field("imageRotation",a.imageRotation,-180,180);
        field("vignette",a.vignette,0,3);
        field("preset",a.preset,0,int(BackgroundPreset::Monochrome));
        field("protectReadability",a.protectReadability,0,1);
        field("gradientColor1",a.gradientColor1,0,16777215);
        field("gradientColor2",a.gradientColor2,0,16777215);
        field("gradientDirection",a.gradientDirection,0,3);
        field("gradientIntensity",a.gradientIntensity,0,100);
        field("gradientBlendWithTheme",a.gradientBlendWithTheme,0,1);
        field("uiSurfaceStyle",a.uiSurfaceStyle,0,2);
        field("uiSurfaceOpacity",a.uiSurfaceOpacity,35,100);
        field("customHighlightColorEnabled",a.customHighlightColorEnabled,0,1);
        field("highlightColor",a.highlightColor,0,16777215);
        field("borderEdgeGlowEnabled",a.borderEdgeGlowEnabled,0,1);
        field("smoothScrollingEnabled",a.smoothScrollingEnabled,0,1);
    }
    field("fit",a.fit,0,1);
    field("vignetteAlpha",a.vignetteAlpha,0,180);
    field("brightness",a.brightness,-100,100);
    field("contrast",a.contrast,-100,100);
    field("saturation",a.saturation,-100,100);
    field("angle",a.angle,-1,359);
    field("middle",a.middle,0,1);
    field("middleColor",a.middleColor,0,16777215);
    field("stop",a.stop,1,99);
    field("scale",a.scale,90,125);
    field("density",a.density,0,2);
    field("automaticColumns",a.automaticColumns,0,1);
    field("clockStyle",a.clockStyle,0,5);
    field("seconds",a.seconds,0,1);
    field("hideClock",a.hideClock,0,1);
    field("glowIntensity",a.glowIntensity,10,100);
    field("glowRadius",a.glowRadius,40,140);
    field("reducedMotion",a.reducedMotion,0,1);
    field("followWindows",a.followWindows,0,1);
    field("light",a.light,0,5);
    field("dark",a.dark,0,5);
}

inline Json Encode(Look look, bool extensionsOnly=false)
{
    Json data={{"version",1}};
    Fields(look,extensionsOnly,[&](const char* name, auto value, int, int){data[name]=static_cast<int>(value);});
    return data;
}
inline bool Decode(const Json& data, Look& result, bool extensionsOnly=false)
{
    if (!data.is_object() || !data.contains("version") || !data["version"].is_number_integer() || data["version"]!=1) return false;
    Look candidate = result;
    size_t size=1;
    bool valid=true;
    Fields(candidate,extensionsOnly,[&](const char* name, auto& value,int low,int high){
        ++size;
        auto it=data.find(name);
        if (it==data.end() || !it->is_number_integer() ||
            (it->is_number_unsigned() && it->get<uint64_t>()>static_cast<uint64_t>(high)) ||
            it->get<int64_t>()<low || it->get<int64_t>()>high) valid=false;
        else value=static_cast<std::decay_t<decltype(value)>>(it->get<int>());
    });
    if (!valid || size!=data.size() ||
        std::find(std::begin(scales),std::end(scales),candidate.settings.scale)==std::end(scales)) return false;
    result=std::move(candidate);
    return true;
}

inline Json Parse(const std::string& text)
{
    if (text.size()>1024*1024) return {};
    try
    {
        std::array<std::set<std::string>,9> keys;
        return Json::parse(text,[&](int d,Json::parse_event_t e,Json& val){
            if (d<0 || d>=8) throw std::invalid_argument("depth");
            if (e==Json::parse_event_t::object_start) keys[d+1].clear();
            if (e==Json::parse_event_t::key && !keys[d].insert(val.get<std::string>()).second)
                throw std::invalid_argument("duplicate");
            return true;
        });
    }
    catch (...) {return {};}
}

inline std::wstring Hex(COLORREF c)
{
    wchar_t buf[8];
    swprintf_s(buf,L"#%02X%02X%02X",GetRValue(c),GetGValue(c),GetBValue(c));
    return buf;
}
inline std::optional<COLORREF> ParseColor(std::wstring text)
{
    if (!text.empty() && text.front()==L'#') text.erase(0,1);
    if (text.size()!=6 || text.find_first_not_of(L"abcdefABCDEF0123456789")!=std::wstring::npos) return {};
    auto v=wcstoul(text.c_str(),nullptr,16);
    return RGB(v>>16,(v>>8)&255,v&255);
}

inline double ImageScale(int w,int h,int iw,int ih,const Wallpaper& a)
{
    if (!a.fit) return std::max(double(w)/iw,double(h)/ih)*a.imageZoom/100.0;
    const double angle=a.imageRotation*3.141592653589793/180;
    double x=std::abs(std::cos(angle)),y=std::abs(std::sin(angle));
    return std::min(w/(iw*x+ih*y),h/(ih*x+iw*y))*a.imageZoom/100.0;
}
inline bool SameFinish(const Wallpaper& a,const Wallpaper& b)
{
    return a.opacity==b.opacity && a.blur==b.blur && a.darken==b.darken && a.tintStrength==b.tintStrength &&
        a.vignetteAlpha==b.vignetteAlpha && a.brightness==b.brightness && a.saturation==b.saturation && a.contrast==b.contrast &&
        a.protectReadability==b.protectReadability;
}
inline void Finish(Wallpaper& value,BackgroundPreset preset)
{
    // Preset numbers are persisted. Only an explicit gallery choice replaces
    // adjustment values, never loading settings or a saved appearance.
    value.preset=preset;
    value.opacity=100;
    value.brightness=value.contrast=value.saturation=0;
    value.blur=value.darken=value.tintStrength=0;
    value.vignette=BackgroundVignette::Off;
    switch(preset)
    {
    case BackgroundPreset::Original:
        value.protectReadability=false; // The shade floor would obscure the original.
        break;
    case BackgroundPreset::Subtle:
        value.darken=14;
        break;
    case BackgroundPreset::Blurred:
        value.blur=40; value.darken=20; value.saturation=8;
        break;
    case BackgroundPreset::DarkGlass:
        value.opacity=56; value.darken=36; value.blur=8;
        value.vignette=BackgroundVignette::Low;
        break;
    case BackgroundPreset::Cinematic:
        value.darken=22; value.contrast=18; value.brightness=3;
        value.vignette=BackgroundVignette::High;
        break;
    case BackgroundPreset::Vibrant:
        value.darken=6; value.saturation=30; value.brightness=4; value.contrast=6;
        break;
    case BackgroundPreset::Monochrome:
        value.darken=12; value.saturation=-100; value.contrast=10;
        break;
    case BackgroundPreset::Minimal:
        value.opacity=24; value.darken=40; value.blur=24; value.saturation=-48;
        break;
    }
    value.vignetteAlpha=vignetteLevels[int(value.vignette)];
}
}
