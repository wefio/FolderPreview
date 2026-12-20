#pragma once
#include "scan.h"
#include <shlwapi.h>
#include <shellapi.h>
#include <dwmapi.h>

namespace ui {
struct Palette {
    COLORREF bg,line,ink,muted,gold,bar,track,ok;
    bool operator==(const Palette&) const = default;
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
    // DWM frame colorization can be muted by transparency. Prefer the user's accent.
    size=sizeof(color);
    bool hasAccent=RegGetValueW(HKEY_CURRENT_USER,LR"(Software\Microsoft\Windows\DWM)",
        L"AccentColor",RRF_RT_REG_DWORD,nullptr,&color,&size)==ERROR_SUCCESS;
    if(hasAccent || SUCCEEDED(DwmGetColorizationColor(&color,&opaque))) {
        int red=hasAccent?GetRValue(color):GetBValue(color),green=GetGValue(color);
        int blue=hasAccent?GetBValue(color):GetRValue(color);
        // Preserve hue and only adjust accents that would disappear on the background.
        auto brightness=[&]{return (red*3+green*6+blue)/10;};
        while(light?brightness()>145:brightness()<150) {
            auto adjust=[light](int v){ return light?v*4/5:(v*4+255)/5; };
            red=adjust(red);
            green=adjust(green);
            blue=adjust(blue);
        }
        accent=RGB(red,green,blue);
    }
    if(!light) return {RGB(25,25,25),RGB(55,55,55),RGB(248,248,248),
        RGB(185,185,185),RGB(241,187,78),accent,RGB(61,61,61),RGB(108,203,152)};
    return {RGB(255,255,255),RGB(226,226,226),RGB(26,26,26),
        RGB(94,94,94),RGB(157,93,0),accent,RGB(227,227,227),RGB(15,120,61)};
}
inline auto typeColors(const Palette& p) {
    std::array<COLORREF,Counts::typeLimit+1> result{};
    if(p.line==p.ink) {
        result.fill(p.ink);
        return result;
    }
    const bool dark=GetRValue(p.bg)<128;
    const COLORREF candidates[]={
        dark?RGB(82,177,155):RGB(18,135,114),dark?RGB(220,169,78):RGB(174,114,20),
        dark?RGB(166,144,207):RGB(129,95,179),dark?RGB(225,126,133):RGB(184,62,81),
        dark?RGB(141,190,94):RGB(92,132,34),dark?RGB(215,134,193):RGB(169,68,142),
        dark?RGB(231,143,87):RGB(184,81,24),dark?RGB(111,157,223):RGB(53,112,183),
        dark?RGB(85,198,209):RGB(0,132,156),dark?RGB(197,193,113):RGB(125,121,12)};
    result[0]=p.bar;
    result.back()=dark?RGB(143,149,159):RGB(112,119,131);
    auto distance=[](COLORREF a,COLORREF b) {
        int r=GetRValue(a)-GetRValue(b),g=GetGValue(a)-GetGValue(b),bDiff=GetBValue(a)-GetBValue(b);
        return r*r+g*g+bDiff*bDiff;
    };
    if(distance(p.bar,result.back())<2500) result.back()=dark?RGB(211,213,218):RGB(55,58,64);
    size_t next=1;
    for(auto color:candidates) {
        if(distance(color,p.bar)<2500) continue;
        result[next++]=color;
        if(next==Counts::typeLimit) break;
    }
    return result;
}
inline void scanTime(const Counts& c,const wchar_t* unit,wchar_t (&out)[64]) {
    out[0]=0;
    if(c.cached || (!c.done && !c.elapsedMs)) return;
    if(c.elapsedMs<10) swprintf_s(out,L"< 0.01 %s",unit);
    else swprintf_s(out,L"%.2f %s",c.elapsedMs/1000.,unit);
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
struct Chart {
    int named{}, rows{}, stride{};
    uint64_t rest{};
};
inline Chart chartLayout(const Counts& c,int available) {
    // Keep up to four chart rows before distributing extra room to details.
    constexpr int minRow=34;
    int details=int(c.shown)*26;
    for(size_t i=0;i<c.shown;++i)
        if(wcschr(c.excluded[i].path,L'\\')) details+=20;
    int reserve=std::clamp(available-4*minRow,0,details);
    int room=available-reserve;
    if(room<minRow || !c.bytes) return {};
    int capacity=room/minRow;
    int n=0;
    uint64_t rest=c.bytes;
    for(auto& part:c.largest) {
        if(!part.bytes || n==capacity) break;
        // When the last named item accounts for everything, no Other row is needed.
        if(n+1==capacity && part.bytes<rest) break;
        rest-=part.bytes;
        ++n;
    }
    if(!n && rest!=c.direct) return {};
    int rows=n+(rest?1:0);
    return {n,rows,std::clamp(room/rows,minRow,48),rest};
}
inline Chart typeLayout(const Counts& c,int room) {
    constexpr int stride=24;
    int capacity=std::min(Counts::typeLimit+1,(room-36)/stride);
    if(capacity<1 || !c.types[0].files) return {};
    int n=0;
    auto rest=c.bytes,files=c.files;
    for(auto& part:c.types) {
        if(!part.files || n==capacity || (n+1==capacity && part.files<files)) break;
        files-=part.files;
        rest-=part.bytes;
        ++n;
    }
    if(!n) return {};
    return {n,n+int(files!=0),stride,rest};
}
inline Chart visibleTypes(const Counts& c,int room) {
    // Start with two directory rows and up to five legend rows, then alternate.
    int dirs=chartLayout(c,2000).rows;
    int budget=room-int(c.shown)*26;
    int limit=budget-std::min(2,dirs)*34;
    if(limit>156) {
        int rows=5;
        while(rows<Counts::typeLimit+1 &&
              36+(rows+1)*24+std::min(dirs,rows-1)*34<=budget) ++rows;
        limit=36+rows*24;
    }
    return typeLayout(c,limit);
}
// Keep fonts local to one paint so a host theme/DPI change cannot leave stale handles.
struct PaintFonts {
    struct Font { int height{},weight{}; bool symbol{}; HFONT handle{}; };
    std::array<Font,12> used{};
    ~PaintFonts() { for(auto& f:used) if(f.handle) DeleteObject(f.handle); }
    HFONT get(int height,int weight,bool symbol,LPCWSTR face) {
        for(auto& f:used) {
            if(!f.handle) {
                f={height,weight,symbol,CreateFontW(-height,0,0,0,weight,FALSE,FALSE,FALSE,
                    DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,CLEARTYPE_QUALITY,DEFAULT_PITCH,face)};
                return f.handle;
            }
            if(f.height==height && f.weight==weight && f.symbol==symbol) return f.handle;
        }
        return nullptr;
    }
};
inline void render(HDC dc,int width,int height,int dpi,HMODULE mod,const std::wstring& path,
                   const Counts& c, const Palette& p,HFONT base,HICON icon) noexcept {
    auto px=[&](int n){return MulDiv(n,dpi,96);};
    int w=MulDiv(width,96,dpi),h=MulDiv(height,96,dpi);
    auto box=[&](int x,int y,int a,int b,COLORREF color) {
        SetDCBrushColor(dc,color);
        Rectangle(dc,px(x),px(y),px(a)+1,px(b)+1);
    };
    SelectObject(dc,GetStockObject(DC_BRUSH));
    SelectObject(dc,GetStockObject(NULL_PEN));
    SetBkMode(dc,TRANSPARENT);
    box(0,0,w+1,h+1,p.bg);
    if(w<40 || h<32) return;
    LOGFONTW info{};
    if(base) GetObjectW(base,sizeof(info),&info);
    PaintFonts fonts;
    auto text=[&](int x,int y,int end,int sz,COLORREF color,LPCWSTR str,
                  int weight=400,int align=DT_LEFT,bool symbol=false) {
        if(end<=x) return;
        auto face=symbol?L"Segoe MDL2 Assets":(info.lfFaceName[0]?info.lfFaceName:L"Segoe UI");
        auto font=fonts.get(px(sz),weight,symbol,face);
        auto old=SelectObject(dc,font);
        SetTextColor(dc,color);
        RECT r{px(x),px(y),px(end),px(y+sz+7)};
        DrawTextW(dc,str,-1,&r,align|DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS);
        SelectObject(dc,old);
    };
    wchar_t s[29][64]{},value[80]{},files[64]{},dirs[64]{},status[640]{};
    for(int i=1;i<=28;i++) LoadStringW(mod,i,s[i],64);
    StrFormatByteSizeW(c.bytes,value,80);
    number(c.files,files);
    number(c.dirs,dirs);
    int l=std::max(w<270?12:20,(w-560)/2),r=w-l,span=r-l;
    const bool showTypes=span>=190 && c.types[0].files;
    const int mid=l+span/2;
    int extra=std::clamp((h-380)/4,0,15);
    int start=8+extra*2/5;
    int stats=60+extra;
    int divider=stats+57;
    int room=span>=128?h-divider-58:0;
    auto types=showTypes?visibleTypes(c,room):Chart{};
    int typeHeight=types.rows?36+types.rows*types.stride:0;
    const auto [n,rows,stride,rest]=chartLayout(c,room-typeHeight);
    int footer=divider+(rows?19+stride*rows:0);
    auto name=PathFindFileNameW(path.c_str());
    int size=std::clamp((span-12)/int(std::max<size_t>(12,std::max(wcslen(files),wcslen(dirs))+2)),12,20);
    if(span>=180) {
        int offset=icon?21:0;
        if(icon) DrawIconEx(dc,px(l),px(start+2),icon,px(16),px(16),0,nullptr,DI_NORMAL);
        text(l+offset,start,mid-5,14,p.muted,s[6]);
        text(l,start+20,mid-5,size,p.ink,*name?name:path.c_str(),600);
        text(mid+4,start,r,14,p.muted,c.cached?s[1]:s[5]);
        text(mid+4,start+20,r,size,p.ink,value,600);
    } else {
        text(l,start,r,13,p.muted,c.cached?s[1]:(*name?name:path.c_str()));
        text(l,start+20,r,17,p.ink,value,600);
    }
    if(h>=stats+48) {
        text(l,stats,mid-4,14,p.muted,s[2]);
        if(c.emptyDirs) {
            wchar_t empty[64]{},caption[160]{};
            number(c.emptyDirs,empty);
            swprintf_s(caption,L"%s  ·  %s %s",s[3],s[26],empty);
            text(mid+4,stats,r,span<290?12:14,p.muted,caption);
        } else text(mid+4,stats,r,14,p.muted,s[3]);
        text(l,stats+20,mid-3,size,p.ink,files,600);
        text(mid+4,stats+20,r,size,p.ink,dirs,600);
    }
    const auto colors=typeColors(p);
    auto colorFor=[&](int j){return j<types.named?colors[j]:colors.back();};
    auto percentage=[&](int top,uint64_t bytes) {
        if(!c.bytes) return;
        double percent=100.*bytes/c.bytes;
        if(!bytes) wcscpy_s(value,L"0%");
        else if(percent<1) wcscpy_s(value,L"<1%");
        else if(percent>99 && bytes<c.bytes) wcscpy_s(value,L">99%");
        else swprintf_s(value,L"%.0f%%",percent);
        text(r-42,top,r,13,p.muted,value,400,DT_RIGHT);
    };
    auto segments=[&](int y,int height,const auto& parts,uint64_t bytes,int length) {
        uint64_t cumulative=0;
        int left=l;
        for(int j=0;j<=types.named;++j) {
            auto amount=j<types.named?parts[j]:bytes-cumulative;
            if(!amount) continue;
            cumulative+=amount;
            int end=l+int(double(cumulative)/bytes*length+0.5);
            if(end<=left) continue;
            box(left,y,end,y+height,colorFor(j));
            left=end+(height>=8?2:0);
        }
    };
    if(rows) {
        box(l,divider,r,divider+1,p.line);
        Counts::Breakdown remaining{};
        for(int j=0;j<types.named;++j) remaining[j]=c.types[j].bytes;
        for(int i=0;i<rows;i++) {
            auto bytes=i<n?c.largest[i].bytes:rest;
            auto title=i<n?c.largest[i].name:s[c.direct==rest?10:8];
            StrFormatByteSizeW(bytes,value,80);
            int top=divider+10+i*stride;
            int end=span>=190?r-43:r;
            text(l,top,end-82,13,p.ink,title);
            text(end-79,top,end,13,p.ink,value,400,DT_RIGHT);
            if(span>=190) percentage(top,bytes);
            int bar=top+22;
            box(l,bar,r,bar+5,p.track);
            int filled=std::max(2,int(double(bytes)/c.bytes*span+0.5));
            if(types.rows) {
                segments(bar,5,i<n?c.byType[i]:remaining,bytes,filled);
                if(i<n) for(int j=0;j<types.named;++j) remaining[j]-=c.byType[i][j];
            } else box(l,bar,l+filled,bar+5,p.bar);
        }
    }
    if(types.rows) {
        box(l,footer,r,footer+1,p.line);
        Counts::Breakdown totals{};
        for(int j=0;j<types.named;++j) totals[j]=c.types[j].bytes;
        if(c.bytes) segments(footer+12,8,totals,c.bytes,span);
        auto otherFiles=c.files;
        for(int j=0;j<types.named;++j) otherFiles-=c.types[j].files;
        for(int i=0;i<types.rows;i++) {
            bool other=i>=types.named;
            auto bytes=other?types.rest:c.types[i].bytes;
            auto title=other?s[8]:(c.types[i].name[0]?c.types[i].name:s[25]);
            int top=footer+27+i*types.stride;
            box(l,top+8,l+14,top+12,colorFor(i));
            wchar_t count[64]{},quantity[96]{};
            number(other?otherFiles:c.types[i].files,count);
            swprintf_s(quantity,L"%s %s",count,s[27]);
            bool percent=c.bytes && span>=266;
            int right=percent?r-43:r;
            int end=right-80;
            int split=std::max(l+56,end-std::max(58,span/4));
            text(l+21,top,split-3,13,p.ink,title);
            text(split,top,end,12,p.muted,span<245?count:quantity,400,DT_RIGHT);
            StrFormatByteSizeW(bytes,value,80);
            text(end+3,top,right,13,p.ink,value,400,DT_RIGHT);
            if(percent) percentage(top,bytes);
        }
        footer+=typeHeight;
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
    else wcscpy_s(status,s[c.done?9:1]);
    if(c.cached) {
        if(c.skipped()) {
            swprintf_s(detail,s[23],c.skipped());
            swprintf_s(status,L"%s  ·  %s",s[28],detail);
        } else wcscpy_s(status,s[28]);
    }
    auto accent=c.errors?p.gold:(c.done?p.ok:p.bar);
    text(l,footer+6,l+19,14,accent,c.errors?L"\uE7BA":(c.done?L"\uE73E":L"\uE823"),400,DT_LEFT,true);
    wchar_t elapsed[64]{};
    scanTime(c,s[11],elapsed);
    int timeWidth=elapsed[0]?std::max(58,9*int(wcslen(elapsed))):0;
    text(l+22,footer+6,r-timeWidth,13,p.muted,status);
    if(timeWidth) text(std::max(l+20,r-timeWidth),footer+6,r,13,p.muted,elapsed,400,DT_RIGHT);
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
    } else {
        int saved=SaveDC(item.hDC);
        render(item.hDC,w,h,GetDpiForWindow(item.hwndItem),mod,path,c,p,base,icon);
        if(saved) RestoreDC(item.hDC,saved);
    }
    DeleteObject(bitmap);
    DeleteDC(dc);
}
}
