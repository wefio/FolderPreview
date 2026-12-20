#include "card.h"
#include <chrono>
#include <filesystem>
#include <cstdio>
#include <shlobj.h>

using Clock=std::chrono::steady_clock;
static double elapsed(Clock::time_point start) {
    return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
}
int wmain(int argc,wchar_t** argv) {
    if(argc!=2) return 2;
    auto path=std::filesystem::absolute(argv[1]).wstring();
    if(!std::filesystem::is_directory(path)) return 2;
    Counts result;
    std::array<double,7> scans{};
    for(auto& ms:scans) {
        auto begin=Clock::now();
        scan(path,{},[&](const Counts& c){ result=c; });
        ms=elapsed(begin);
        printf("scan %.2f ms, %llu files, %llu dirs, %llu bytes, %llu excluded\n",
               ms,result.files,result.dirs,result.bytes,result.skipped());
    }
    std::sort(scans.begin(),scans.end());
    printf("scan median %.2f ms\n",scans[3]);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitialize(nullptr);
    SHSTOCKICONINFO stock{sizeof(stock)};
    SHGetStockIconInfo(SIID_FOLDER,SHGSI_ICON|SHGSI_LARGEICON,&stock);
    auto colors=ui::palette();
    HWND window=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,636,889,nullptr,nullptr,nullptr,nullptr);
    if(!window) return 3;
    auto screen=GetDC(window);
    auto dc=CreateCompatibleDC(screen);
    for(int height:{889,1250}) {
        auto bitmap=CreateCompatibleBitmap(screen,636,height);
        if(!dc || !bitmap) return 4;
        auto old=SelectObject(dc,bitmap);
        DRAWITEMSTRUCT item{};
        item.hDC=dc;
        item.hwndItem=window;
        item.rcItem={0,0,636,height};
        auto render=[&]{
            ui::paint(item,GetModuleHandleW(nullptr),path,result,colors,nullptr,stock.hIcon);
            GdiFlush();
        };
        render();
        DWORD baseline=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
        std::array<double,200> paints{};
        for(auto& ms:paints) {
            auto begin=Clock::now();
            render();
            ms=elapsed(begin);
        }
        std::sort(paints.begin(),paints.end());
        printf("636x%d dpi=%u paint median %.3f ms p95 %.3f ms GDI %lu -> %lu\n",height,
               GetDpiForWindow(window),paints[99],paints[189],baseline,
               GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS));
        SelectObject(dc,old);
        DeleteObject(bitmap);
    }
    DeleteDC(dc);
    ReleaseDC(window,screen);
    DestroyWindow(window);
    if(stock.hIcon) DestroyIcon(stock.hIcon);
    CoUninitialize();
    return 0;
}
