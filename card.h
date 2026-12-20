#pragma once
#include "scan.h"
#include <shlwapi.h>

namespace ui {
struct Palette {
    COLORREF bg,card,line,ink,muted,gold,bar,track,ok;
};
inline Palette palette() {
    HIGHCONTRASTW hc{sizeof(hc)};
    if(SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0) && (hc.dwFlags&HCF_HIGHCONTRASTON)) {
        auto b=GetSysColor(COLOR_WINDOW),t=GetSysColor(COLOR_WINDOWTEXT);
        return {b,b,t,t,t,t,GetSysColor(COLOR_HIGHLIGHT),b,t};
    }
    DWORD light=1,size=sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER,LR"(Software\Microsoft\Windows\CurrentVersion\Themes\Personalize)",
                 L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&size);
    if(!light) return {RGB(25,25,25),RGB(33,33,34),RGB(57,57,59),RGB(247,247,248),
        RGB(177,178,183),RGB(241,187,78),RGB(120,166,220),RGB(53,54,57),RGB(84,201,146)};
    return {RGB(245,246,248),RGB(255,255,255),RGB(224,227,231),RGB(27,32,41),
        RGB(93,101,113),RGB(182,118,12),RGB(55,114,185),RGB(231,236,242),RGB(16,129,82)};
}
inline void number(uint64_t n,wchar_t (&out)[64]) {
    wchar_t raw[32]{};
    swprintf_s(raw,L"%llu",n);
    NUMBERFMTW fmt{0,1,3,const_cast<LPWSTR>(L"."),const_cast<LPWSTR>(L","),1};
    if(!GetNumberFormatEx(LOCALE_NAME_USER_DEFAULT,0,raw,&fmt,out,64)) wcscpy_s(out,raw);
}
inline void render(HDC dc,int width,int height,int dpi,HMODULE mod,const std::wstring& path,
                   const Counts& c, const Palette& p,HFONT base) noexcept {
    auto px=[&](int n){return MulDiv(n,dpi,96);};
    int w=MulDiv(width,96,dpi),h=MulDiv(height,96,dpi);
    auto box=[&](int x,int y,int a,int b,int radius,COLORREF color) {
        SetDCBrushColor(dc,color);
        if(radius) RoundRect(dc,px(x),px(y),px(a),px(b),px(radius*2),px(radius*2));
        else Rectangle(dc,px(x),px(y),px(a)+1,px(b)+1);
    };
    SelectObject(dc,GetStockObject(DC_BRUSH));
    SelectObject(dc,GetStockObject(NULL_PEN));
    SetBkMode(dc,TRANSPARENT);
    box(0,0,w+1,h+1,0,p.bg);
    if(w<40 || h<32) return;
    LOGFONTW info{};
    if(base) GetObjectW(base,sizeof(info),&info);
    auto text=[&](int x,int y,int end,int sz,COLORREF color,LPCWSTR str,
                  int weight=400,int align=DT_LEFT,bool symbol=false) {
        if(end<=x) return;
        auto face=symbol?L"Segoe MDL2 Assets":(info.lfFaceName[0]?info.lfFaceName:L"Segoe UI");
        auto font=CreateFontW(-px(sz),0,0,0,weight,FALSE,FALSE,FALSE,DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,face);
        auto old=SelectObject(dc,font);
        SetTextColor(dc,color);
        RECT r{px(x),px(y),px(end),px(y+sz+7)};
        DrawTextW(dc,str,-1,&r,align|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
        SelectObject(dc,old);
        DeleteObject(font);
    };
    wchar_t s[13][64]{},value[80]{},files[64]{},dirs[64]{},status[180]{};
    for(int i=1;i<=12;i++) LoadStringW(mod,i,s[i],64);
    StrFormatByteSizeW(c.bytes,value,80);
    number(c.files,files);
    number(c.dirs,dirs);
    int margin=w<270||h<320?0:14;
    int edge=std::max(margin,(w-480)/2);
    int pad=w<270?12:21;
    int l=edge+pad,r=w-l,span=r-l;
    int n=0;
    uint64_t rest=c.bytes;
    for(auto& part:c.largest) if(part.bytes) { ++n; rest-=part.bytes; }
    int rows=n+(rest?1:0);
    bool compact=h<420||span<230||(rows && h<400+rows*40);
    int start=margin+(compact?10:20);
    bool header=h>=260;
    int y=start+(header?(compact?62:88):0);
    int stats=y+(compact?59:84);
    int divider=stats+(compact?58:78);
    // If space runs out, fold the smallest visible subtrees into Other.
    int available=h-margin-divider-96;
    while(n>0 && available<rows*34) {
        rest+=c.largest[--n].bytes;
        rows=n+1;
    }
    int stride=std::clamp(available/std::max(1,rows),34,56);
    bool chart=rows && available>=stride*rows && span>=128 && (n || rest==c.direct);
    int footer=divider+(chart?51+stride*rows:0);
    int bottom=std::min(h-margin,footer+49);
    if(margin) {
        box(edge,margin,w-edge,bottom,15,p.line);
        box(edge+1,margin+1,w-edge-1,bottom-1,14,p.card);
    } else box(0,0,w+1,h+1,0,p.card);
    if(header) {
        int offset=span<165?0:compact?36:48;
        if(offset) {
            const int top=start+(compact?11:12);
            auto point=[&](int x,int dy) -> POINT {
                return {px(l+2+MulDiv(x,offset,48)),px(top+MulDiv(dy,offset,48))};
            };
            POINT outline[]={point(0,5),point(0,2),point(2,0),point(11,0),
                point(15,4),point(28,4),point(30,6),point(30,24),point(28,26),
                point(2,26),point(0,24),point(0,5)};
            auto pen=CreatePen(PS_SOLID,std::max(2,px(2)),p.gold);
            auto old=SelectObject(dc,pen);
            Polyline(dc,outline,ARRAYSIZE(outline));
            POINT seam[]={point(0,11),point(30,11)};
            Polyline(dc,seam,2);
            SelectObject(dc,old);
            DeleteObject(pen);
        }
        auto name=PathFindFileNameW(path.c_str());
        text(l+offset,start-2,r,compact?18:22,p.ink,*name?name:path.c_str(),600);
        text(l+offset,start+(compact?21:27),r,14,p.muted,s[6]);
        box(l,y-(compact?9:19),r,y-(compact?9:19)+1,0,p.line);
    }
    text(l,y,r,14,p.muted,s[5]);
    text(l,y+19,r,std::clamp(span/6,16,compact?25:34),p.ink,value,600);
    if(h>=stats+50) {
        int mid=l+span/2;
        text(l,stats,mid-4,14,p.muted,s[2]);
        text(mid+4,stats,r,14,p.muted,s[3]);
        int size=std::clamp((span-12)/int(std::max<size_t>(8,std::max(wcslen(files),wcslen(dirs))+2)),12,24);
        text(l,stats+21,mid-3,size,p.ink,files,600);
        text(mid+4,stats+21,r,size,p.ink,dirs,600);
    }
    if(chart) {
        box(l,divider,r,divider+1,0,p.line);
        text(l,divider+12,r,16,p.ink,s[7],600);
        for(int i=0;i<rows;i++) {
            auto bytes=i<n?c.largest[i].bytes:rest;
            auto title=i<n?c.largest[i].name:s[c.direct==rest?10:8];
            StrFormatByteSizeW(bytes,value,80);
            int top=divider+45+i*stride;
            int split=r-(compact?78:94);
            text(l,top,split-3,compact?13:15,p.ink,title);
            text(split,top,r,compact?13:15,p.ink,value,400,DT_RIGHT);
            int bar=top+(stride<44?22:27);
            box(l,bar,r,bar+6,3,p.track);
            int filled=std::max(2,int(double(bytes)/double(c.bytes)*span+0.5));
            box(l,bar,l+filled,bar+6,3,p.bar);
        }
    }
    if(footer+31>bottom) return;
    if(c.skipped) swprintf_s(status,L"%s  ·  %s %llu",s[c.done?9:1],s[4],c.skipped);
    else swprintf_s(status,L"%s  ·  %s%.2f %s%s%s",s[c.done?9:1],c.elapsedMs<10?L"< ":L"",
        std::max(0.01,c.elapsedMs/1000.),s[11],
        span>=260?L"  ·  ":L"",span>=260?s[12]:L"");
    auto accent=c.skipped?p.gold:(c.done?p.ok:p.bar);
    text(l,footer+6,l+19,14,accent,c.skipped?L"\uE7BA":(c.done?L"\uE73E":L"\uE823"),400,DT_LEFT,true);
    text(l+22,footer+6,r,13,p.muted,status);
}
inline void paint(const DRAWITEMSTRUCT& item,HMODULE mod,const std::wstring& path,
                  const Counts& c,const Palette& p,HFONT base) noexcept {
    int w=item.rcItem.right,h=item.rcItem.bottom;
    if(w<=0||h<=0) return;
    auto dc=CreateCompatibleDC(item.hDC);
    auto bitmap=CreateCompatibleBitmap(item.hDC,w,h);
    if(dc && bitmap) {
        auto old=SelectObject(dc,bitmap);
        render(dc,w,h,GetDpiForWindow(item.hwndItem),mod,path,c,p,base);
        BitBlt(item.hDC,0,0,w,h,dc,0,0,SRCCOPY);
        SelectObject(dc,old);
    }
    DeleteObject(bitmap);
    DeleteDC(dc);
}
}
