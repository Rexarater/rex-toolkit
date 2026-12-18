#pragma once
#include <windows.h>
#include <algorithm>
#include <cmath>
namespace rex::studio {
inline double Luminance(COLORREF c)
{
    auto linear=[](double x){x/=255;return x<=0.04045?x/12.92:std::pow((x+0.055)/1.055,2.4);};
    return 0.2126*linear(GetRValue(c))+0.7152*linear(GetGValue(c))+0.0722*linear(GetBValue(c));
}
inline double Contrast(COLORREF a,COLORREF b)
{
    double x=Luminance(a)+0.05,y=Luminance(b)+0.05;
    return std::max(x,y)/std::min(x,y);
}
inline COLORREF Foreground(COLORREF bg,COLORREF preferred)
{
    if (Contrast(bg,preferred)>=4.5) return preferred;
    return Luminance(bg)>0.179 ? RGB(0,0,0) : RGB(255,255,255);
}
}
