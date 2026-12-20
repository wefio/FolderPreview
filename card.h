#pragma once
#include "scan.h"
#include <shlwapi.h>
#include <shellapi.h>
#include <dwmapi.h>

namespace ui {
struct Palette {
    COLORREF bg,line,ink,muted,gold,bar,track,ok;
};
inline Palette palette() {
    HIGHCONTRASTW hc{sizeof(hc)};
    if(SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(hc),&hc,0) && (hc.dwFlags&HCF_HIGHCONTRASTON)) {
        auto b=GetSysColor(COLOR_WINDOW),t=GetSysColor(COLOR_WINDOWTEXT);
        return {b,t,t,t,t,GetSysColor(COLOR_HIGHLIGHT),b,t};
    }
    DWORD light=1,size=sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER,LR"(Software\Microsoft\Windows\CurrentVersion\Themes\Personalize)",
                 L"AppsUseLightTheme",RRF_RT_REG_DWORD,nullptr,&light,&size);
    DWORD color{};
    BOOL opaque{};
    COLORREF accent=light?RGB(0,103,192):RGB(96,205,255);
    if(SUCCEEDED(DwmGetColorizationColor(&color,&opaque))) {
        auto channel=[&](int shift) {
            int v=(color>>shift)&255;
            return light?v*4/5:(v*2+255)/3;
        };
        COLORREF candidate=RGB(channel(16),channel(8),channel(0));
        int brightness=(GetRValue(candidate)*3+GetGValue(candidate)*6+GetBValue(candidate))/10;
        if(light ? brightness<=135 : brightness>=155) accent=candidate;
    }
    if(!light) return {RGB(25,25,25),RGB(55,55,55),RGB(248,248,248),
        RGB(185,185,185),RGB(241,187,78),accent,RGB(61,61,61),RGB(108,203,152)};
    return {RGB(255,255,255),RGB(226,226,226),RGB(26,26,26),
        RGB(94,94,94),RGB(157,93,0),accent,RGB(227,227,227),RGB(15,120,61)};
}
inline void notes(HMODULE mod,const Counts& c,wchar_t (&out)[320]) {
    out[0]=0;
    auto append=[&](int id,uint64_t count) {
        if(!count) return;
        wchar_t label[64]{},part[96]{};
        LoadStringW(mod,id,label,64);
        swprintf_s(part,L"%s%s %llu",out[0]?L"  ·  ":L"",label,count);
        wcscat_s(out,part);
    };
    append(4,c.errors);
    append(12,c.links);
    append(13,c.otherReparse);
}
inline int reasonId(const Exclusion& item) {
    if(item.error) {
        switch(item.error) {
        case ERROR_ACCESS_DENIED: return 17;
        case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: return 18;
        case ERROR_SHARING_VIOLATION: return 19;
        default: return 4;
        }
    }
    if(item.tag==IO_REPARSE_TAG_MOUNT_POINT) return 14;
    if(item.tag==IO_REPARSE_TAG_SYMLINK) return 15;
    return 16;
}
inline const wchar_t* displayPath(const Exclusion& item,const wchar_t* rootLabel) {
    return wcscmp(item.path,L".")==0?rootLabel:item.path;
}
inline void number(uint64_t n,wchar_t (&out)[64]) {
    wchar_t raw[32]{};
    swprintf_s(raw,L"%llu",n);
    NUMBERFMTW fmt{0,1,3,const_cast<LPWSTR>(L"."),const_cast<LPWSTR>(L","),1};
    if(!GetNumberFormatEx(LOCALE_NAME_USER_DEFAULT,0,raw,&fmt,out,64)) wcscpy_s(out,raw);
}
inline void render(HDC dc,int width,int height,int dpi,HMODULE mod,const std::wstring& path,
                   const Counts& c, const Palette& p,HFONT base,HICON icon) noexcept {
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
    wchar_t s[24][64]{},value[80]{},files[64]{},dirs[64]{},status[460]{};
    for(int i=1;i<=23;i++) LoadStringW(mod,i,s[i],64);
    StrFormatByteSizeW(c.bytes,value,80);
    number(c.files,files);
    number(c.dirs,dirs);
    int l=std::max(w<270?12:20,(w-560)/2),r=w-l,span=r-l;
    int n=0;
    uint64_t rest=c.bytes;
    for(auto& part:c.largest) if(part.bytes) { ++n; rest-=part.bytes; }
    int rows=n+(rest?1:0);
    bool compact=h<420||span<230||(rows && h<400+rows*40);
    int start=compact?10:18;
    bool header=h>=260;
    int y=start+(header?(compact?60:76):0);
    int stats=y+(compact?59:70);
    int divider=stats+(compact?58:68);
    // If space runs out, fold the smallest visible subtrees into Other.
    int available=h-divider-90;
    while(n>0 && available<rows*34) {
        rest+=c.largest[--n].bytes;
        rows=n+1;
    }
    // Tighten bars only if doing so makes room for actual paths.
    int spare=std::max(0,available-rows*34);
    int reserved=std::min(spare,int(c.shown)*26);
    int stride=std::clamp((available-reserved)/std::max(1,rows),34,48);
    bool chart=rows && available>=stride*rows && span>=128 && (n || rest==c.direct);
    int footer=divider+(chart?51+stride*rows:0);
    if(header) {
        int side=compact?30:40;
        int offset=span<165||!icon?0:side+12;
        if(offset) DrawIconEx(dc,px(l),px(start+2),icon,px(side),px(side),0,nullptr,DI_NORMAL);
        auto name=PathFindFileNameW(path.c_str());
        text(l+offset,start-2,r,compact?17:20,p.ink,*name?name:path.c_str(),600);
        text(l+offset,start+(compact?20:25),r,14,p.muted,s[6]);
        box(l,y-(compact?9:15),r,y-(compact?9:15)+1,0,p.line);
    }
    text(l,y,r,14,p.muted,s[5]);
    text(l,y+19,r,std::clamp(span/6,16,compact?24:30),p.ink,value,600);
    if(h>=stats+50) {
        int mid=l+span/2;
        text(l,stats,mid-4,14,p.muted,s[2]);
        text(mid+4,stats,r,14,p.muted,s[3]);
        int size=std::clamp((span-12)/int(std::max<size_t>(8,std::max(wcslen(files),wcslen(dirs))+2)),12,20);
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
            int top=divider+40+i*stride;
            int split=r-(compact?78:94);
            text(l,top,split-3,compact?13:14,p.ink,title);
            text(split,top,r,compact?13:14,p.ink,value,400,DT_RIGHT);
            int bar=top+(stride<44?22:25);
            box(l,bar,r,bar+4,2,p.track);
            int filled=std::max(2,int(double(bytes)/double(c.bytes)*span+0.5));
            box(l,bar,l+filled,bar+4,2,p.bar);
        }
    }
    if(footer+31>h) return;
    const int space=h-footer-38;
    int visible=std::clamp(space/26,0,int(c.shown));
    int nested=0;
    for(int i=0;i<visible;i++) if(wcschr(c.excluded[i].path,L'\\')) ++nested;
    bool parents=space>=visible*26+nested*20;
    wchar_t detail[320]{};
    if(visible) {
        if(c.skipped()>uint64_t(visible)) swprintf_s(status,s[20],c.skipped(),visible);
        else {
            swprintf_s(detail,s[23],c.skipped());
            swprintf_s(status,L"%s  ·  %s",s[c.done?9:1],detail);
        }
    }
    else if(c.shown) {
        const auto& first=c.excluded[0];
        auto leaf=PathFindFileNameW(displayPath(first,s[21]));
        swprintf_s(status,L"%s  ·  %s",s[reasonId(first)],leaf);
    }
    else swprintf_s(status,L"%s  ·  %s%.2f %s",s[c.done?9:1],c.elapsedMs<10?L"< ":L"",
        std::max(0.01,c.elapsedMs/1000.),s[11]);
    auto accent=c.errors?p.gold:(c.done?p.ok:p.bar);
    text(l,footer+6,l+19,14,accent,c.errors?L"\uE7BA":(c.done?L"\uE73E":L"\uE823"),400,DT_LEFT,true);
    text(l+22,footer+6,r,13,p.muted,status);
    int top=footer+34;
    for(int i=0;i<visible;i++) {
        const auto& item=c.excluded[i];
        auto relative=displayPath(item,s[21]);
        const wchar_t* leaf=PathFindFileNameW(relative);
        int split=r-std::min(span/2,106);
        text(split,top,r,13,item.error?p.gold:p.muted,s[reasonId(item)],400,DT_RIGHT);
        if(parents && leaf>relative) {
            text(l,top,split-6,14,p.ink,leaf);
            wchar_t parent[512]{};
            wcsncpy_s(parent,relative,leaf-relative-1);
            top+=20;
            text(l,top,r,12,p.muted,parent,400,DT_PATH_ELLIPSIS);
        } else {
            text(l,top,split-6,13,p.ink,relative,400,DT_PATH_ELLIPSIS);
        }
        top+=26;
    }
}
inline void paint(const DRAWITEMSTRUCT& item,HMODULE mod,const std::wstring& path,
                  const Counts& c,const Palette& p,HFONT base,HICON icon) noexcept {
    int w=item.rcItem.right,h=item.rcItem.bottom;
    if(w<=0||h<=0) return;
    auto dc=CreateCompatibleDC(item.hDC);
    auto bitmap=CreateCompatibleBitmap(item.hDC,w,h);
    if(dc && bitmap) {
        auto old=SelectObject(dc,bitmap);
        render(dc,w,h,GetDpiForWindow(item.hwndItem),mod,path,c,p,base,icon);
        BitBlt(item.hDC,0,0,w,h,dc,0,0,SRCCOPY);
        SelectObject(dc,old);
    }
    DeleteObject(bitmap);
    DeleteDC(dc);
}
}
