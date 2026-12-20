#include <windows.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <cstdio>
using Microsoft::WRL::ComPtr;
int wmain(int argc,wchar_t** argv){
    if(argc!=2) return 2;
    CoInitialize(nullptr);
    ComPtr<IShellItem> item;
    HRESULT hr=SHCreateItemFromParsingName(argv[1],nullptr,IID_PPV_ARGS(&item));
    ComPtr<IQueryAssociations> assoc;
    if(SUCCEEDED(hr)) hr=item->BindToHandler(nullptr,BHID_AssociationArray,IID_PPV_ARGS(&assoc));
    wchar_t id[100]{};
    DWORD n=100;
    if(SUCCEEDED(hr)) hr=assoc->GetString(ASSOCF_NONE,ASSOCSTR_SHELLEXTENSION,L"{8895b1c6-b41f-4c1c-a562-0d564250836f}",id,&n);
    wprintf(L"Shell association %08lX %ls\n",hr,id);
    if(FAILED(hr)) return 1;
    CLSID idc{};
    if(FAILED(CLSIDFromString(id,&idc))) return 2;
    if(idc!=CLSID{0xab360fe3,0x8271,0x4691,{0xab,0x9b,0x6a,0xa5,0xf7,0x27,0xf8,0x9b}}) return 3;
    ComPtr<IUnknown> unknown;
    hr=CoCreateInstance(idc,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&unknown));
    wprintf(L"IUnknown %08lX\n",hr);
    ComPtr<IPreviewHandler> handler;
    hr=CoCreateInstance(idc,nullptr,CLSCTX_LOCAL_SERVER,IID_PPV_ARGS(&handler));
    wprintf(L"Preview handler %08lX\n",hr);
    ComPtr<IInitializeWithItem> init;
    if(SUCCEEDED(hr)) hr=handler.As(&init);
    if(SUCCEEDED(hr)) hr=init->Initialize(item.Get(),STGM_READ);
    wprintf(L"Initialize %08lX\n",hr);
    return FAILED(hr);
}
