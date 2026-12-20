#include "card.h"
#include <shlobj.h>
#include <wrl/client.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <chrono>
#ifdef _DEBUG
#include <crtdbg.h>
#endif
using Microsoft::WRL::ComPtr;
namespace fs=std::filesystem;
#define CHECK(x) do { if(!(x)) { std::cerr<<"Failed at "<<__LINE__<<" "<<#x<<std::endl; return 1; } } while(false)

int wmain(int argc,wchar_t** argv) {
    CHECK(argc>=2);
    CHECK(SUCCEEDED(CoInitialize(nullptr)));
    auto dir=fs::temp_directory_path() / (L"FolderPreview-"+std::to_wstring(GetCurrentProcessId()));
    CHECK(fs::create_directory(dir));
    struct Cleanup { fs::path p; ~Cleanup(){std::error_code ec;fs::remove_all(p,ec);} } cleanup{dir};
    fs::create_directory(dir/L"子目录");
    std::ofstream(dir/L"a")<<std::string(1024,'a');
    std::ofstream(dir/L"子目录"/L"b")<<std::string(2048,'b');
    Counts c;
    scan(dir.wstring(),{},[&](Counts v){c=v;});
    CHECK(c.done && c.bytes==3072 && c.files==2 && c.dirs==1 && !c.errors);
    CHECK(c.largest[0].bytes==2048 && c.direct==1024);
    CHECK(std::wstring(c.largest[0].name)==L"子目录");
    scan((dir/L"missing").wstring(),{},[&](Counts v){c=v;});
    CHECK(c.done && c.errors==1);
    CHECK(!c.links && !c.otherReparse);
    CHECK(c.shown==1 && c.excluded[0].error && std::wstring(c.excluded[0].path)==L".");
    c.record(L"junction",IO_REPARSE_TAG_MOUNT_POINT,0);
    c.record(L"symlink",IO_REPARSE_TAG_SYMLINK,0);
    c.record(L"cloud",IO_REPARSE_TAG_CLOUD,0);
    CHECK(c.links==2 && c.otherReparse==1 && c.errors==1);
    CHECK(c.excluded[1].tag==IO_REPARSE_TAG_MOUNT_POINT);
    for(int i=0;i<20;i++) c.record(L"link",IO_REPARSE_TAG_SYMLINK,0);
    c.record(std::wstring(700,L'x')+L"\\denied",0,ERROR_ACCESS_DENIED);
    CHECK(c.skipped()==25 && c.shown==5 && c.excluded[1].error==ERROR_ACCESS_DENIED);
    CHECK(std::wstring_view(c.excluded[1].path).ends_with(L"\\denied"));
    CHECK(std::wstring_view(c.excluded[2].path)==L"junction");
    std::stop_source cancel;
    cancel.request_stop();
    bool called=false;
    scan(dir.wstring(),cancel.get_token(),[&](Counts){called=true;});
    CHECK(!called);
    wchar_t duration[64]{};
    c.elapsedMs=12340;
    ui::scanTime(c,L"秒",duration,L"en-US");
    CHECK(c.skipped() && !wcscmp(duration,L"12.34 秒"));
    c.done=false;
    ui::scanTime(c,L"s",duration,L"en-US");
    CHECK(!wcscmp(duration,L"12.34 s"));
    c.cached=true;
    ui::scanTime(c,L"s",duration,L"en-US");
    CHECK(!duration[0]);
    c={};
    c.done=true;
    ui::scanTime(c,L"s",duration,L"en-US");
    CHECK(!wcscmp(duration,L"< 0.01 s"));
    RecentScans recent;
    Counts snapshot;
    snapshot.done=true;
    snapshot.elapsedMs=2000;
    recent.remember(L"boundary",snapshot,1);
    CHECK(!recent.read(L"boundary",c,2));
    snapshot.elapsedMs=2001;
    recent.remember(L"boundary",snapshot,3);
    CHECK(recent.read(L"boundary",c,4));
    snapshot.elapsedMs=400;
    recent.remember(L"boundary",snapshot,5);
    CHECK(!recent.read(L"boundary",c,6));
    snapshot.elapsedMs=2001;
    for(int i=0;i<12;i++) {
        snapshot.files=i;
        recent.remember(std::to_wstring(i),snapshot,100+i);
    }
    CHECK(!recent.read(L"3",c,120));
    CHECK(recent.read(L"4",c,120) && c.cached && !c.done && c.files==4);
    CHECK(!recent.read(L"04",c,120));
    snapshot.record(L"child",0,ERROR_ACCESS_DENIED);
    recent.remember(L"partial",snapshot,121);
    CHECK(recent.read(L"partial",c,122) && c.cached && c.errors==1 && c.files==11);
    snapshot.record(L".",0,ERROR_ACCESS_DENIED);
    recent.remember(L"partial",snapshot,123);
    CHECK(!recent.read(L"partial",c,124));
    recent.remember(L"4",snapshot,121);
    CHECK(!recent.read(L"4",c,122));
    CHECK(recent.read(L"11",c,111+59999));
    CHECK(!recent.read(L"11",c,111+60000));
    auto mod=LoadLibraryW(argv[1]);
    CHECK(mod);
    for(auto [lang,label]:std::initializer_list<std::pair<int,LPCWSTR>>{
        {0x0804,L"总大小"},{0x1004,L"总大小"},{0x0404,L"總大小"},{0x0c04,L"總大小"},
        {0x1404,L"總大小"},{0x7c04,L"總大小"},{0x0411,L"合計サイズ"},{0x0412,L"전체 크기"},
        {0x0409,L"Total size"},{0x0809,L"Total size"},{0x0407,L"Total size"},{0x040c,L"Total size"}}) {
        ui::Labels strings(mod,LANGID(lang));
        CHECK(!wcscmp(strings[5],label));
        for(int i=1;i<=31;++i) CHECK(strings[i][0]);
    }
    wchar_t local[64]{};
    ui::number(12345678,local,L"de-DE");
    CHECK(!wcscmp(local,L"12.345.678"));
    ui::number(12345678,local,L"hi-IN");
    CHECK(!wcscmp(local,L"1,23,45,678"));
    ui::formattedNumber(L"12345.67",2,local,L"de-DE");
    CHECK(!wcscmp(local,L"12.345,67"));
    auto get=reinterpret_cast<decltype(&DllGetClassObject)>(GetProcAddress(mod,"DllGetClassObject"));
    auto ready=reinterpret_cast<decltype(&DllCanUnloadNow)>(GetProcAddress(mod,"DllCanUnloadNow"));
    CHECK(get && ready);
    CLSID cls{};
    CLSIDFromString(L"{AB360FE3-8271-4691-AB9B-6AA5F727F89B}",&cls);
    ComPtr<IClassFactory> factory;
    CHECK(SUCCEEDED(get(cls,IID_PPV_ARGS(&factory))));
    ComPtr<IPreviewHandler> view;
    CHECK(SUCCEEDED(factory->CreateInstance(nullptr,IID_PPV_ARGS(&view))));
    ComPtr<IInitializeWithFile> init;
    CHECK(SUCCEEDED(view.As(&init)));
    auto parent=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,400,400,nullptr,nullptr,nullptr,nullptr);
    RECT r{0,0,320,300};
    auto originalLanguage=GetThreadUILanguage();
    for(auto lang:{0x0804,0x0404,0x0809,0x0411,0x0412,0x0407}) {
        CHECK(SetThreadUILanguage(LANGID(lang)));
        CHECK(SUCCEEDED(init->Initialize(dir.c_str(),STGM_READ)));
        CHECK(SUCCEEDED(view->SetWindow(parent,&r)));
        CHECK(SUCCEEDED(view->DoPreview()));
        auto panel=GetWindow(parent,GW_CHILD);
        auto label=GetWindow(panel,GW_CHILD);
        wchar_t buf[2048]{};
        ui::Labels expected(mod,LANGID(lang));
        GetWindowTextW(label,buf,2048);
        CHECK(wcsstr(buf,expected[1]));
        SendMessageW(panel,WM_TIMER,1,0);
        for(int j=0;j<200 && !wcsstr(buf,L"子目录");++j) {
            Sleep(5);
            SendMessageW(panel,WM_TIMER,1,0);
            GetWindowTextW(label,buf,2048);
        }
        CHECK(wcsstr(buf,expected[5]) && wcsstr(buf,expected[25]) && wcsstr(buf,expected[24]));
        CHECK(SUCCEEDED(view->Unload()));
    }
    CHECK(SetThreadUILanguage(originalLanguage));
    for(int i=0;i<31;i++) {
        CHECK(SUCCEEDED(init->Initialize(dir.c_str(),STGM_READ)));
        CHECK(SUCCEEDED(view->SetWindow(parent,&r)));
        CHECK(SUCCEEDED(view->DoPreview()));
        if(i==30) {
            auto label=GetWindow(GetWindow(parent,GW_CHILD),GW_CHILD);
            wchar_t buf[1024]{};
            for(int j=0;j<200;j++) {
                MSG m{};
                while(PeekMessageW(&m,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&m);
                GetWindowTextW(label,buf,1024);
                if(wcsstr(buf,L"  2")) break;
                Sleep(10);
            }
            CHECK(wcsstr(buf,L"  2") && wcsstr(buf,L"  1") && wcsstr(buf,L"3") && wcsstr(buf,L"子目录"));
        }
        CHECK(SUCCEEDED(view->Unload()));
        CHECK(!GetWindow(parent,GW_CHILD));
    }
    // A quick scan must never populate the cache, even on immediate reselection.
    auto added=dir/L"added.txt";
    std::ofstream(added)<<"changed";
    CHECK(SUCCEEDED(init->Initialize(dir.c_str(),STGM_READ)));
    CHECK(SUCCEEDED(view->SetWindow(parent,&r)));
    CHECK(SUCCEEDED(view->DoPreview()));
    auto textWindow=GetWindow(GetWindow(parent,GW_CHILD),GW_CHILD);
    wchar_t cachedLabel[64]{},content[2048]{};
    wcscpy_s(cachedLabel,ui::Labels(mod)[28]);
    GetWindowTextW(textWindow,content,2048);
    CHECK(!wcsstr(content,cachedLabel) && !wcsstr(content,L".txt"));
    for(int j=0;j<200 && !wcsstr(content,L".txt");++j) {
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
        GetWindowTextW(textWindow,content,2048);
        Sleep(10);
    }
    CHECK(!wcsstr(content,cachedLabel) && wcsstr(content,L".txt"));
    CHECK(SUCCEEDED(view->Unload()));
    fs::remove(added);
    // A host can retain handlers after a pane closes. Unload must retire UI resources.
    auto retained=[&](bool destroyParent) -> int {
        std::array<ComPtr<IPreviewHandler>,20> handlers;
        const auto gdi=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
        const auto user=GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS);
        for(auto& handler:handlers) {
            CHECK(SUCCEEDED(factory->CreateInstance(nullptr,IID_PPV_ARGS(&handler))));
            ComPtr<IInitializeWithFile> file;
            CHECK(SUCCEEDED(handler.As(&file)));
            CHECK(SUCCEEDED(file->Initialize(dir.c_str(),STGM_READ)));
            CHECK(SUCCEEDED(handler->SetWindow(parent,&r)));
            CHECK(SUCCEEDED(handler->DoPreview()));
            if(destroyParent) {
                CHECK(DestroyWindow(parent));
                parent=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,400,400,nullptr,nullptr,nullptr,nullptr);
                CHECK(parent);
            } else CHECK(SUCCEEDED(handler->Unload()));
        }
        const auto gdiAfter=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
        const auto userAfter=GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS);
        printf("20 retained handlers (%s): GDI %lu -> %lu USER %lu -> %lu\n",
               destroyParent?"parent destroyed":"unloaded",gdi,gdiAfter,user,userAfter);
        CHECK(gdiAfter<=gdi+1 && userAfter<=user+1);
        return 0;
    };
    const int unloadResult=retained(false);
    const int closeResult=retained(true);
    CHECK(unloadResult==0 && closeResult==0);
#ifdef _DEBUG
    if(argc==3 && !wcscmp(argv[2],L"--leaks")) {
        _CrtSetReportMode(_CRT_WARN,_CRTDBG_MODE_FILE);
        _CrtSetReportFile(_CRT_WARN,_CRTDBG_FILE_STDERR);
        const bool trace=IsDebuggerPresent()!=FALSE;
        auto batch=[&](int count)->int {
            for(int i=0;i<count;i++) {
                ComPtr<IPreviewHandler> handler;
                ComPtr<IInitializeWithFile> file;
                CHECK(SUCCEEDED(factory->CreateInstance(nullptr,IID_PPV_ARGS(&handler))));
                CHECK(SUCCEEDED(handler.As(&file)));
                CHECK(SUCCEEDED(file->Initialize(dir.c_str(),STGM_READ)));
                RECT full{0,0,540,890};
                CHECK(SUCCEEDED(handler->SetWindow(parent,&full)));
                CHECK(SUCCEEDED(handler->DoPreview()));
                auto panel=GetWindow(parent,GW_CHILD);
                auto label=GetWindow(panel,GW_CHILD);
                CHECK(label);
                // Drive the timer explicitly, skipping the debounce delay only in this test.
                SendMessageW(panel,WM_TIMER,1,0);
                wchar_t buf[2048]{};
                for(int j=0;j<1000 && !wcsstr(buf,L"子目录");++j) {
                    Sleep(1);
                    SendMessageW(panel,WM_TIMER,1,0);
                    GetWindowTextW(label,buf,2048);
                }
                CHECK(wcsstr(buf,L"子目录"));
                auto dc=GetDC(label);
                CHECK(dc);
                DRAWITEMSTRUCT draw{};
                draw.hDC=dc;
                draw.hwndItem=label;
                draw.rcItem=full;
                CHECK(SendMessageW(panel,WM_DRAWITEM,0,LPARAM(&draw)));
                ReleaseDC(label,dc);
                if(i%2) {
                    CHECK(DestroyWindow(parent));
                    parent=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,400,400,nullptr,nullptr,nullptr,nullptr);
                    CHECK(parent);
                }
                CHECK(SUCCEEDED(handler->Unload()));
            }
            GdiFlush();
            Sleep(100);
            return 0;
        };
        CHECK(!batch(12));
        _CrtMemState before{},after{},delta{};
        _CrtMemCheckpoint(&before);
        auto allocation=_malloc_dbg(137,_NORMAL_BLOCK,__FILE__,__LINE__);
        _CrtMemCheckpoint(&after);
        CHECK(_CrtMemDifference(&delta,&before,&after));
        CHECK(delta.lSizes[_NORMAL_BLOCK]==137);
        _free_dbg(allocation,_NORMAL_BLOCK);
        printf("CRT positive control: 137 bytes detected and released\n");
        if(trace) {
            DebugBreak();
            HANDLE control=CreateEventW(nullptr,FALSE,FALSE,nullptr);
            CHECK(control);
            printf("handle positive control: %p\n",control);
            DebugBreak();
            CloseHandle(control);
        }
        auto process=GetCurrentProcess();
        const auto gdi=GetGuiResources(process,GR_GDIOBJECTS);
        const auto user=GetGuiResources(process,GR_USEROBJECTS);
        for(int round=1;round<=3;++round) {
            if(trace) DebugBreak();
            _CrtMemCheckpoint(&before);
            CHECK(!batch(100));
            _CrtMemCheckpoint(&after);
            if(trace) DebugBreak();
            DWORD handles{};
            CHECK(GetProcessHandleCount(process,&handles));
            printf("round %d: CRT blocks %zu -> %zu bytes %zu -> %zu, handles %lu GDI %lu -> %lu USER %lu -> %lu\n",
                round,before.lCounts[_NORMAL_BLOCK],after.lCounts[_NORMAL_BLOCK],
                before.lSizes[_NORMAL_BLOCK],after.lSizes[_NORMAL_BLOCK],handles,gdi,
                GetGuiResources(process,GR_GDIOBJECTS),user,GetGuiResources(process,GR_USEROBJECTS));
            if(_CrtMemDifference(&delta,&before,&after)) {
                _CrtMemDumpStatistics(&delta);
                _CrtMemDumpAllObjectsSince(&before);
                return 1;
            }
            CHECK(GetGuiResources(process,GR_GDIOBJECTS)==gdi && GetGuiResources(process,GR_USEROBJECTS)==user);
        }
        puts("Leak regression passed");
        argc=2;
    }
#endif
    if(argc>=3) {
        auto slow=fs::absolute(argv[2]);
        CHECK(fs::is_directory(slow));
        DWORD beforeGdi=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
        DWORD beforeUser=GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS);
        ULONGLONG worst=0;
        for(int i=0;i<1000;i++) {
            const auto& target=i%2?dir:slow;
            CHECK(SUCCEEDED(init->Initialize(target.c_str(),STGM_READ)));
            RECT initial{};
            CHECK(SUCCEEDED(view->SetWindow(parent,&initial)));
            CHECK(SUCCEEDED(view->DoPreview()));
            CHECK(SUCCEEDED(view->SetRect(&r)));
            auto panel=GetWindow(parent,GW_CHILD);
            auto label=GetWindow(panel,GW_CHILD);
            RECT bounds{};
            CHECK(label && GetClientRect(label,&bounds) && bounds.right==320 && bounds.bottom==300);
            if(i%100<=1) {
                Sleep(80);
                MSG tick{};
                while(PeekMessageW(&tick,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&tick);
                Sleep(150);
            }
            if(i%100==1) {
                MSG msg{};
                while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
                wchar_t buf[2048]{};
                GetWindowTextW(label,buf,2048);
                CHECK(!wcsstr(buf,cachedLabel) && wcsstr(buf,L"子目录") && wcsstr(buf,L"  2"));
            }
            auto begin=GetTickCount64();
            if(i%10==0) CHECK(DestroyWindow(parent));
            CHECK(SUCCEEDED(view->Unload()));
            worst=std::max(worst,GetTickCount64()-begin);
            if(i%10==0) parent=CreateWindowW(L"STATIC",L"",WS_POPUP,0,0,400,400,nullptr,nullptr,nullptr,nullptr);
            CHECK(parent && !GetWindow(parent,GW_CHILD));
        }
        printf("1000 cycles, max close/unload %llu ms (tick clock), GDI %lu -> %lu USER %lu -> %lu\n",
            worst,beforeGdi,GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS),
            beforeUser,GetGuiResources(GetCurrentProcess(),GR_USEROBJECTS));
        // Measure the first available result separately from completion of the rescan.
        using Clock=std::chrono::steady_clock;
        wchar_t complete[64]{};
        wcscpy_s(complete,ui::Labels(mod)[5]);
        for(int pass=0;pass<2;pass++) {
            auto begin=Clock::now();
            CHECK(SUCCEEDED(init->Initialize(slow.c_str(),STGM_READ)));
            CHECK(SUCCEEDED(view->SetWindow(parent,&r)));
            CHECK(SUCCEEDED(view->DoPreview()));
            auto label=GetWindow(GetWindow(parent,GW_CHILD),GW_CHILD);
            wchar_t buf[16384]{};
            GetWindowTextW(label,buf,16384);
            auto ms=[&](){return std::chrono::duration<double,std::milli>(Clock::now()-begin).count();};
            auto first=ms();
            bool hit=wcsstr(buf,cachedLabel)!=nullptr;
            CHECK(pass || !hit);
            while(!wcsstr(buf,complete) && ms()<120000) {
                MSG msg{};
                while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
                GetWindowTextW(label,buf,16384);
                Sleep(2);
            }
            CHECK(wcsstr(buf,complete) && !wcsstr(buf,cachedLabel));
            printf("large folder pass=%d initial label %.2f ms, cached=%d refreshed %.2f ms\n",pass,first,int(hit),ms());
            CHECK(SUCCEEDED(view->Unload()));
        }
        std::stop_source during;
        int reports=0;
        scan(slow.wstring(),during.get_token(),[&](const Counts& progress){
            ++reports;
            if(!progress.done) during.request_stop();
        });
        CHECK(during.stop_requested() && reports==1);
        for(int i=3;i<argc;++i) {
            scan(argv[i],{},[&](const Counts& v){ c=v; });
            CHECK(c.done);
            printf("case %d: files=%llu dirs=%llu links=%llu other=%llu errors=%llu firstError=%lu tag=%08lX\n",
                i-2,c.files,c.dirs,c.links,c.otherReparse,c.errors,c.excluded[0].error,c.excluded[0].tag);
        }
    }
    DestroyWindow(parent);
    fs::create_directories(dir/L"deep"/L"level");
    std::ofstream(dir/L"deep"/L"level"/L"c")<<std::string(9000,'c');
    for(int i=1;i<=4;i++) {
        auto sub=dir/std::to_wstring(i);
        fs::create_directory(sub);
        std::ofstream(sub/L"file")<<std::string(i*1000,'d');
    }
    scan(dir.wstring(),{},[&](Counts v){c=v;});
    CHECK(c.done && c.bytes==22072 && c.files==7 && c.dirs==7 && c.direct==1024);
    CHECK(c.largest[0].bytes==9000 && std::wstring(c.largest[0].name)==L"deep");
    CHECK(c.largest[1].bytes==4000 && c.largest[2].bytes==3000);
    auto shortPane=ui::chartLayout(c,136);
    auto tallPane=ui::chartLayout(c,300);
    CHECK(shortPane.named==3 && shortPane.rows==4 && shortPane.rest==6072);
    CHECK(tallPane.named==6 && tallPane.rows==7 && tallPane.rest==1024);
    CHECK(ui::chartLayout(c,30).rows==0);
    c.record(L"junction",IO_REPARSE_TAG_MOUNT_POINT,0);
    CHECK(ui::chartLayout(c,196).rows==5);
    auto sample=dir/L"extensions";
    fs::create_directories(sample/L"inner");
    std::ofstream(sample/L"a.JPG")<<"1234";
    std::ofstream(sample/L"inner"/L"b.jpg")<<"123";
    std::ofstream(sample/L".gitignore")<<"12";
    std::ofstream(sample/L"README")<<"12";
    std::ofstream(sample/L"archive.tar.GZ")<<"12345";
    std::ofstream(sample/L"file.c")<<"12";
    std::ofstream(sample/L"file.b")<<"12";
    std::ofstream(sample/L"empty.zip");
    scan(sample.wstring(),{},[&](Counts v){c=v;});
    CHECK(c.bytes==20 && c.files==8 && !c.emptyDirs);
    CHECK(c.types[0].files==2 && c.types[1].files==1 && c.types[2].files==2);
    CHECK(c.types[3].files==1);
    CHECK(c.types[0].bytes==7 && std::wstring_view(c.types[0].name)==L".jpg");
    CHECK(c.types[1].bytes==5 && std::wstring_view(c.types[1].name)==L".gz");
    CHECK(c.types[2].bytes==4 && !c.types[2].name[0]);
    CHECK(c.types[3].bytes==2 && std::wstring_view(c.types[3].name)==L".b");
    CHECK(ui::typeLayout(c,156).rest==2 && ui::typeLayout(c,84).rest==13);
    CHECK(!ui::typeLayout(c,83).rows);
    CHECK(c.byType[0][0]==3 && c.byType[0][1]==0);
    for(int i=1;i<=40;i++) {
        auto folder=sample/std::to_wstring(i);
        fs::create_directory(folder);
        std::ofstream(folder/L"a.json")<<std::string(i,'a');
        std::ofstream(folder/L"b.JPG")<<"123";
    }
    scan(sample.wstring(),{},[&](Counts v){c=v;});
    CHECK(c.types[0].bytes==820 && c.types[1].bytes==127);
    for(int i=0;i<32;i++) {
        CHECK(c.largest[i].bytes==43-i);
        CHECK(c.byType[i][0]==40-i && c.byType[i][1]==3);
    }
    auto empty=sample/L"nested";
    fs::create_directories(empty/L"leaf");
    fs::create_directory(empty/L"contains");
    std::ofstream(empty/L"contains"/L"zero.txt");
    scan(empty.wstring(),{},[&](Counts v){c=v;});
    CHECK(c.emptyDirs==1 && c.dirs==2 && c.files==1 && !c.bytes);
    CHECK(c.types[0].files==1 && ui::typeLayout(c,100).rows==1);
    scan((empty/L"leaf").wstring(),{},[&](Counts v){c=v;});
    CHECK(!c.emptyDirs && !c.files && !c.dirs);
    auto matrix=dir/L"matrix";
    for(int i=1;i<=10;++i) {
        auto branch=matrix/(L"folder-"+std::to_wstring(i));
        fs::create_directories(branch);
        std::ofstream(branch/(L"data.ext"+std::to_wstring(i)))<<std::string(100*i,'x');
    }
    scan(matrix.wstring(),{},[&](const Counts& v){ c=v; });
    for(int i=0;i<8;++i) {
        CHECK(c.types[i].bytes==100*(10-i) && c.byType[i][i]==c.types[i].bytes);
    }
    int last=0;
    for(int room=0;room<=1200;room++) {
        auto types=ui::visibleTypes(c,room);
        CHECK(types.named>=last);
        last=types.named;
        if(!types.rows) continue;
        CHECK(36+types.rows*types.stride<=room);
        uint64_t sum=types.rest;
        for(int j=0;j<types.named;j++) sum+=c.types[j].bytes;
        CHECK(sum==c.bytes);
    }
    CHECK(last==8 && ui::visibleTypes(c,900).rest==300);
    ui::Palette theme{RGB(25,25,25),RGB(55,55,55),RGB(250,250,250),RGB(190,190,190),
                      RGB(220,155,30),RGB(82,177,155),RGB(60,60,60),RGB(110,200,140)};
    auto colors=ui::typeColors(theme);
    CHECK(colors[0]==theme.bar);
    for(size_t i=0;i<colors.size();i++){
        CHECK(colors[i]!=0);
        for(size_t j=0;j<i;j++) CHECK(colors[i]!=colors[j]);
    }
    auto contrast=theme;
    contrast.line=contrast.ink;
    for(auto color:ui::typeColors(contrast)) CHECK(color==theme.ink);
    auto dc=CreateCompatibleDC(nullptr);
    CHECK(dc);
    for(int dpi:{96,120,144,168,192,216,240,288}) {
        if(dpi==120) CHECK(SetThreadUILanguage(0x0412));
        if(dpi==144) CHECK(SetThreadUILanguage(0x0411));
        if(dpi==168) CHECK(SetThreadUILanguage(0x0404));
        if(dpi==192) CHECK(SetThreadUILanguage(0x0809));
        if(dpi==216) CHECK(SetThreadUILanguage(originalLanguage));
        auto px=[&](int n){return MulDiv(n,dpi,96);};
        for(int width:{240,348}) {
            int height=width==240?500:800;
            BITMAPINFO info{};
            auto& bi=info.bmiHeader;
            bi.biSize=sizeof(bi);
            bi.biWidth=px(width);
            bi.biHeight=-px(height);
            bi.biPlanes=1;
            bi.biBitCount=32;
            void* bits{};
            auto bmp=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
            CHECK(bmp);
            auto old=SelectObject(dc,bmp);
            ui::render(dc,px(width),px(height),dpi,mod,L"Projects",c,theme,nullptr,nullptr);
            GdiFlush();
            int left=width==240?12:20;
            CHECK(GetPixel(dc,px(left+5),px(166))==theme.bar);
            CHECK(GetPixel(dc,px(width-left-5),px(166))==theme.track);
            auto types=ui::visibleTypes(c,height-190);
            auto chart=ui::chartLayout(c,height-190-36-types.rows*24);
            auto legend=132+19+chart.stride*chart.rows+27;
            for(int j=0;j<types.rows;j++) {
                CHECK(GetPixel(dc,px(left+6),px(legend+10+j*24))==colors[j<types.named?j:8]);
            }
            if(GetEnvironmentVariableW(L"FOLDERPREVIEW_DPI_DUMP",nullptr,0)) {
                BITMAPFILEHEADER file{};
                file.bfType=0x4d42;
                file.bfOffBits=sizeof(file)+sizeof(bi);
                file.bfSize=file.bfOffBits+px(width)*px(height)*4;
                std::ofstream output("dpi-"+std::to_string(dpi)+"-"+std::to_string(width)+".bmp",std::ios::binary);
                output.write(reinterpret_cast<char*>(&file),sizeof(file));
                output.write(reinterpret_cast<char*>(&bi),sizeof(bi));
                output.write(static_cast<char*>(bits),file.bfSize-file.bfOffBits);
                CHECK(output);
            }
            SelectObject(dc,old);
            DeleteObject(bmp);
        }
    }
    DeleteDC(dc);
    Counts many;
    for(int i=1;i<=100;i++) {
        many.include(Share{uint64_t(i),L"entry"});
        many.bytes+=i;
    }
    for(int h=0;h<2000;h+=7) {
        auto layout=ui::chartLayout(many,h);
        CHECK(layout.rows*layout.stride<=h);
        if(layout.rows) {
            uint64_t sum=layout.rest;
            for(int i=0;i<layout.named;i++) sum+=many.largest[i].bytes;
            CHECK(sum==many.bytes);
        }
    }
    CHECK(ui::chartLayout(many,1800).named==32);
    many.record(L"subdir\\link",IO_REPARSE_TAG_MOUNT_POINT,0);
    auto standard=ui::chartLayout(many,271);
    CHECK(standard.named==5 && standard.rest>0 && standard.rows*standard.stride+46<=271);
    CHECK(ui::chartLayout(many,510).named>standard.named);
    init.Reset();view.Reset();factory.Reset();
    for(int j=0;j<200 && ready()!=S_OK;j++) Sleep(10);
    CHECK(ready()==S_OK);
    FreeLibrary(mod);
    CoUninitialize();
    return 0;
}
