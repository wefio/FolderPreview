#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#include "card.h"
#include <shlobj.h>
#include <wrl/client.h>
#include <string>
#include <filesystem>
#include <algorithm>
using Microsoft::WRL::ComPtr;
static ComPtr<IPreviewHandler> view;
static LRESULT CALLBACK host(HWND w,UINT msg,WPARAM wp,LPARAM lp) {
    switch(msg) {
    case WM_SIZE:
        if(view) {
            RECT r{};
            GetClientRect(w,&r);
            view->SetRect(&r);
        }
        return 0;
    case WM_DESTROY:
        if(view) view->Unload();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(w,msg,wp,lp);
}
static HRESULT show(HINSTANCE instance) {
    int argc{};
    auto args=CommandLineToArgvW(GetCommandLineW(),&argc);
    if(!args) return E_FAIL;
    ComPtr<IShellItem> item;
    HRESULT hr;
    if(argc>1) {
        auto path=std::filesystem::absolute(args[1]);
        hr=SHCreateItemFromParsingName(path.c_str(),nullptr,IID_PPV_ARGS(&item));
    } else {
        ComPtr<IFileOpenDialog> dialog;
        hr=CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dialog));
        if(SUCCEEDED(hr)) hr=dialog->SetOptions(FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM|FOS_DONTADDTORECENT);
        if(SUCCEEDED(hr)) hr=dialog->Show(nullptr);
        if(SUCCEEDED(hr)) hr=dialog->GetResult(&item);
    }
    LocalFree(args);
    if(FAILED(hr)) return hr;
    SFGAOF attr{};
    if(FAILED(item->GetAttributes(SFGAO_FOLDER,&attr)) || !(attr&SFGAO_FOLDER)) return E_INVALIDARG;
    CLSID cls{};
    CLSIDFromString(L"{AB360FE3-8271-4691-AB9B-6AA5F727F89B}",&cls);
    ComPtr<IClassFactory> factory;
    hr=DllGetClassObject(cls,IID_PPV_ARGS(&factory));
    if(FAILED(hr)) return hr;
    hr=factory->CreateInstance(nullptr,IID_PPV_ARGS(&view));
    if(FAILED(hr)) return hr;
    ComPtr<IInitializeWithItem> init;
    hr=view.As(&init);
    if(SUCCEEDED(hr)) hr=init->Initialize(item.Get(),STGM_READ);
    if(FAILED(hr)) return hr;
    WNDCLASSW wc{};
    wc.lpfnWndProc=host;
    wc.hInstance=instance;
    wc.lpszClassName=L"FolderPreview.Test";
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
    wc.hbrBackground=(HBRUSH)(COLOR_WINDOW+1);
    if(!RegisterClassW(&wc)) return E_FAIL;
    PWSTR name{};
    item->GetDisplayName(SIGDN_FILESYSPATH,&name);
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0);
    const int dpi=GetDpiForSystem();
    auto w=CreateWindowW(wc.lpszClassName,name,WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,
                          MulDiv(410,dpi,96),std::min(MulDiv(680,dpi,96),int(work.bottom-work.top)),nullptr,nullptr,instance,nullptr);
    CoTaskMemFree(name);
    if(!w) return E_FAIL;
    RECT rect{};
    GetClientRect(w,&rect);
    hr=view->SetWindow(w,&rect);
    if(SUCCEEDED(hr)) hr=view->DoPreview();
    if(FAILED(hr)) { DestroyWindow(w); return hr; }
    BOOL dark=GetRValue(ui::palette().bg)<128;
    DwmSetWindowAttribute(w,DWMWA_USE_IMMERSIVE_DARK_MODE,&dark,sizeof(dark));
    ShowWindow(w,SW_SHOWNORMAL);
    MSG msg;
    while(GetMessageW(&msg,nullptr,0,0)>0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return S_OK;
}
int WINAPI wWinMain(HINSTANCE h,HINSTANCE,PWSTR,int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if(FAILED(CoInitialize(nullptr))) return 1;
    HRESULT hr=E_FAIL;
    try { hr=show(h); } catch(...) {}
    view.Reset();
    CoUninitialize();
    if(hr==HRESULT_FROM_WIN32(ERROR_CANCELLED)) return 0;
    if(FAILED(hr)) MessageBoxW(nullptr,L"Cannot preview this folder.",L"FolderPreview",MB_ICONWARNING);
    return FAILED(hr);
}
