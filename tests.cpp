#include "card.h"
#include <shlobj.h>
#include <wrl/client.h>
#include <filesystem>
#include <fstream>
#include <iostream>
using Microsoft::WRL::ComPtr;
namespace fs=std::filesystem;
#define CHECK(x) do { if(!(x)) { std::cerr<<"Failed at "<<__LINE__<<" "<<#x<<std::endl; return 1; } } while(false)

int wmain(int argc,wchar_t** argv) {
    CHECK(argc==2);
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
    auto mod=LoadLibraryW(argv[1]);
    CHECK(mod);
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
