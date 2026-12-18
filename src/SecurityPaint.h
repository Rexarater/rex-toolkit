#pragma once
#include <windows.h>

namespace rex::security::paint
{
struct Font
{
    HFONT value;
    Font(int size,int weight=FW_NORMAL,const wchar_t* face=L"Segoe UI")
        : value(CreateFontW(-size,0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,face)) {}
    ~Font() { DeleteObject(value); }
    Font(const Font&)=delete;
    Font& operator=(const Font&)=delete;
};
inline void Fill(HDC dc,RECT r,COLORREF color,int radius=0)
{
    const auto previous=SelectObject(dc,GetStockObject(DC_BRUSH));
    const auto pen=SelectObject(dc,GetStockObject(NULL_PEN));
    SetDCBrushColor(dc,color);
    if (radius) RoundRect(dc,r.left,r.top,r.right+1,r.bottom+1,radius*2,radius*2);
    else PatBlt(dc,r.left,r.top,r.right-r.left,r.bottom-r.top,PATCOPY);
    SelectObject(dc,pen);
    SelectObject(dc,previous);
}
}
