#include "card.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <wrl/client.h>
#include <atomic>
#include <mutex>
#include <new>

using Microsoft::WRL::ComPtr;
#ifdef TEST_HOST
static HMODULE module=GetModuleHandleW(nullptr);
#else
static HMODULE module;
#endif
static std::atomic<long> live{};
static RecentScans recent;
static constexpr CLSID clsid{0xab360fe3,0x8271,0x4691,{0xab,0x9b,0x6a,0xa5,0xf7,0x27,0xf8,0x9b}};
BOOL WINAPI DllMain(HINSTANCE h,DWORD reason,LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) module=h;
    return TRUE;
}

struct Job {
    std::wstring path;
    std::mutex lock;
    Counts counts;
    bool dirty=true;
    std::stop_source cancel;
    void update(const Counts& c) {
        std::lock_guard guard(lock);
        counts=c;
        dirty=true;
    }
};
using Task=std::shared_ptr<Job>;

// Keep the DLL mapped until the callback has returned, even after Unload.
static void CALLBACK run(PTP_CALLBACK_INSTANCE instance,void* context) noexcept {
#ifndef TEST_HOST
    FreeLibraryWhenCallbackReturns(instance,module);
#else
    (void)instance;
#endif
    std::unique_ptr<Task> holder(static_cast<Task*>(context));
    Job& job=**holder;
    try {
        auto stop=job.cancel.get_token();
        if (!stop.stop_requested())
            scan(job.path,stop,[&](const Counts& c){ job.update(c); });
    } catch (...) {
        std::lock_guard guard(job.lock);
        job.counts={};
        job.counts.record(L".",0,ERROR_GEN_FAILURE);
        job.counts.done=true;
        job.dirty=true;
    }
    holder.reset();
    --live;
}
static HRESULT start(const Task& task) {
    auto holder=std::make_unique<Task>(task);
#ifndef TEST_HOST
    HMODULE pin;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
            reinterpret_cast<LPCWSTR>(&module),&pin)) return HRESULT_FROM_WIN32(GetLastError());
#endif
    ++live;
    auto arg=holder.release();
    if (TrySubmitThreadpoolCallback(run,arg,nullptr)) return S_OK;
    auto error=GetLastError();
    delete arg;
    --live;

#ifndef TEST_HOST
    FreeLibrary(pin);
#endif
    return HRESULT_FROM_WIN32(error);
}

class Preview final : public IPreviewHandler, public IInitializeWithItem,
                      public IInitializeWithFile, public IObjectWithSite, public IPreviewHandlerVisuals {
    std::atomic<ULONG> refs{1};
    HWND parent{}, panel{}, label{};
    RECT rect{};
    LOGFONTW requestedFont{};
    bool customFont{};
    HFONT font{};
    HICON icon{};
    COLORREF bg=GetSysColor(COLOR_WINDOW),fg=GetSysColor(COLOR_WINDOWTEXT);
    HBRUSH brush{};
    ComPtr<IUnknown> site;
    std::wstring path;
    Task job;
    std::unique_ptr<Counts> shown;
    ui::Palette colors{};
    bool pending{};

    // Explorer can retain the COM object after destroying the preview window.
    // Release per-pane state on either teardown path, keeping only host preferences.
    void releasePane() noexcept {
        if(job) job->cancel.request_stop();
        job.reset();
        pending=false;
        shown.reset();
        if(icon) { DestroyIcon(icon); icon=nullptr; }
        if(brush) { DeleteObject(brush); brush=nullptr; }
        if(font) { DeleteObject(font); font=nullptr; }
    }
    void refresh() noexcept {
        {
            std::lock_guard guard(job->lock);
            if(!job->dirty) return;
            job->dirty=false;
            // Keep the labelled snapshot stable until completion or root failure.
            if(shown->cached && !job->counts.done && !job->counts.rootFailed) return;
            *shown=job->counts;
        }
        const auto& c=*shown;
        if(c.done) {
            KillTimer(panel,1);
            try { recent.remember(path,c); } catch(...) { /* Optional on memory pressure. */ }
        }
        wchar_t s[5][64]{},value[80]{},text[600]{},warning[320]{};
        for(int i=0;i<5;++i) LoadStringW(module,i+1,s[i],64);
        if(c.cached) LoadStringW(module,28,s[0],64);
        StrFormatByteSizeW(c.bytes,value,80);
        ui::notes(module,c,warning);
        swprintf_s(text,L"%s\r\n%s\r\n\r\n%s  %llu\r\n%s  %llu\r\n%s",
                   c.done?s[4]:s[0],value,s[1],c.files,s[2],c.dirs,warning);
        wchar_t accessible[16384+320*Counts::typeLimit]{};
        _snwprintf_s(accessible,_TRUNCATE,L"%s\n%s",PathFindFileNameW(path.c_str()),text);
        wchar_t elapsed[64]{},unit[64]{};
        LoadStringW(module,11,unit,64);
        ui::scanTime(c,unit,elapsed);
        if(elapsed[0]) {
            wcsncat_s(accessible,L"\n",_TRUNCATE);
            wcsncat_s(accessible,elapsed,_TRUNCATE);
        }
        for(const auto& part:c.largest) {
            if(!part.bytes) break;
            StrFormatByteSizeW(part.bytes,value,80);
            wcsncat_s(accessible,L"\n",_TRUNCATE);
            wcsncat_s(accessible,part.name,_TRUNCATE);
            wcsncat_s(accessible,L"  ",_TRUNCATE);
            wcsncat_s(accessible,value,_TRUNCATE);
        }
        wchar_t countLabel[64]{},countText[96]{};
        LoadStringW(module,27,countLabel,64);
        if(c.emptyDirs) {
            wchar_t empty[64]{};
            LoadStringW(module,26,empty,64);
            swprintf_s(countText,L"\n%s · %s %llu",s[2],empty,c.emptyDirs);
            wcsncat_s(accessible,countText,_TRUNCATE);
        }
        if(c.types[0].files) {
            wchar_t heading[64]{},none[64]{},other[64]{};
            LoadStringW(module,24,heading,64);
            LoadStringW(module,25,none,64);
            LoadStringW(module,8,other,64);
            wcsncat_s(accessible,L"\n",_TRUNCATE);
            wcsncat_s(accessible,heading,_TRUNCATE);
            auto remaining=c.bytes,remainingFiles=c.files;
            auto append=[&](const wchar_t* name,uint64_t bytes,uint64_t files) {
                StrFormatByteSizeW(bytes,value,80);
                wcsncat_s(accessible,L"\n",_TRUNCATE);
                wcsncat_s(accessible,name,_TRUNCATE);
                swprintf_s(countText,L"  %llu %s",files,countLabel);
                wcsncat_s(accessible,countText,_TRUNCATE);
                wcsncat_s(accessible,L"  ",_TRUNCATE);
                wcsncat_s(accessible,value,_TRUNCATE);
            };
            for(auto& part:c.types) {
                if(!part.files) break;
                append(part.name[0]?part.name:none,part.bytes,part.files);
                remainingFiles-=part.files;
                remaining-=part.bytes;
            }
            if(remainingFiles) append(other,remaining,remainingFiles);
        }
        wchar_t rootLabel[64]{};
        LoadStringW(module,21,rootLabel,64);
        for(size_t i=0;i<c.shown;++i) {
            const auto& item=c.excluded[i];
            wchar_t reason[64]{};
            LoadStringW(module,ui::reasonId(item),reason,64);
            wcsncat_s(accessible,L"\n",_TRUNCATE);
            wcsncat_s(accessible,ui::displayPath(item,rootLabel),_TRUNCATE);
            wcsncat_s(accessible,L"  ",_TRUNCATE);
            wcsncat_s(accessible,reason,_TRUNCATE);
        }
        SetWindowTextW(label,accessible);
        InvalidateRect(label,nullptr,FALSE);
    }
    static LRESULT CALLBACK window(HWND h,UINT msg,WPARAM wp,LPARAM lp) noexcept {
        auto self=reinterpret_cast<Preview*>(GetWindowLongPtrW(h,GWLP_USERDATA));
        if(msg==WM_NCCREATE) {
            self=static_cast<Preview*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
            SetWindowLongPtrW(h,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(self));
        }
        if(self) switch(msg) {
        case WM_TIMER:
            if(wp==2) {
                // Explorer does not always forward top-level color broadcasts to children.
                if(self->label && IsWindowVisible(h)) {
                    auto current=ui::palette();
                    if(current!=self->colors) {
                        self->colors=current;
                        InvalidateRect(self->label,nullptr,FALSE);
                    }
                }
                return 0;
            }
            if(wp!=1 || !self->job) return 0;
            if(self->pending) {
                self->pending=false;
                HRESULT hr;
                try { hr=start(self->job); } catch(...) { hr=E_OUTOFMEMORY; }
                if(SUCCEEDED(hr)) return 0;
                self->job->counts={};
                self->job->counts.record(L".",0,ERROR_GEN_FAILURE);
                self->job->counts.done=self->job->dirty=true;
            }
            self->refresh();
            return 0;
        case WM_DPICHANGED:
        case WM_DPICHANGED_AFTERPARENT:
        case WM_DWMCOLORIZATIONCOLORCHANGED:
        case WM_SETTINGCHANGE:
        case WM_THEMECHANGED:
        case WM_SYSCOLORCHANGE:
            self->colors=ui::palette();
            if(self->label) InvalidateRect(self->label,nullptr,FALSE);
            return 0;
        case WM_DRAWITEM:
            if(!self->shown) return FALSE;
            ui::paint(*reinterpret_cast<DRAWITEMSTRUCT*>(lp),module,self->path,
                      *self->shown,self->colors,self->font,self->icon);
            return TRUE;
        case WM_SIZE:
            if(self->label) MoveWindow(self->label,0,0,LOWORD(lp),HIWORD(lp),TRUE);
            return 0;
        case WM_CTLCOLORSTATIC:
            SetBkColor(reinterpret_cast<HDC>(wp),self->bg);
            ::SetTextColor(reinterpret_cast<HDC>(wp),self->fg);
            return reinterpret_cast<LRESULT>(self->brush);
        case WM_ERASEBKGND: {
            RECT r;
            GetClientRect(h,&r);
            FillRect(reinterpret_cast<HDC>(wp),&r,self->brush);
            return TRUE;
        }
        case WM_NCDESTROY:
            self->panel=self->label=nullptr;
            self->releasePane();
            SetWindowLongPtrW(h,GWLP_USERDATA,0);
            break;
        }
        return DefWindowProcW(h,msg,wp,lp);
    }
public:
    Preview(){ ++live; }
    ~Preview(){ Unload(); --live; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        static const QITAB table[]={
            QITABENT(Preview,IPreviewHandler),QITABENT(Preview,IInitializeWithItem),
            QITABENT(Preview,IInitializeWithFile),QITABENT(Preview,IObjectWithSite),
            QITABENT(Preview,IPreviewHandlerVisuals),{}};
        return QISearch(this,table,id,out);
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { auto n=--refs; if(!n) delete this; return n; }
    HRESULT STDMETHODCALLTYPE Initialize(LPCWSTR name,DWORD) override {
        if(!name || !*name) return E_INVALIDARG;
        if(!path.empty()) return HRESULT_FROM_WIN32(ERROR_ALREADY_INITIALIZED);
        try { path=name; return S_OK; } catch(...) { return E_OUTOFMEMORY; }
    }
    HRESULT STDMETHODCALLTYPE Initialize(IShellItem* item,DWORD mode) override {
        if(!item) return E_POINTER;
        PWSTR name{};
        HRESULT hr=item->GetDisplayName(SIGDN_FILESYSPATH,&name);
        if(SUCCEEDED(hr)) hr=Initialize(name,mode);
        CoTaskMemFree(name);
        return hr;
    }
    HRESULT STDMETHODCALLTYPE SetSite(IUnknown* p) override { site=p; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetSite(REFIID id,void** p) override {
        return site?site->QueryInterface(id,p):E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE SetWindow(HWND h,const RECT* r) override {
        parent=h;
        if(panel) SetParent(panel,h);
        return SetRect(r);
    }
    HRESULT STDMETHODCALLTYPE SetRect(const RECT* r) override {
        if(!r) return E_POINTER;
        rect=*r;
        if(panel) MoveWindow(panel,r->left,r->top,r->right-r->left,r->bottom-r->top,TRUE);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetBackgroundColor(COLORREF c) override {
        if(!panel) { bg=c; return S_OK; }
        HBRUSH b=CreateSolidBrush(c);
        if(!b) return E_OUTOFMEMORY;
        DeleteObject(brush);
        brush=b;
        bg=c;
        if(panel) RedrawWindow(panel,nullptr,nullptr,RDW_ERASE|RDW_INVALIDATE|RDW_ALLCHILDREN);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetTextColor(COLORREF c) override {
        fg=c;
        if(label) InvalidateRect(label,nullptr,TRUE);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetFont(const LOGFONTW* f) override {
        if(!f) return E_POINTER;
        requestedFont=*f;
        customFont=true;
        if(!panel) return S_OK;
        HFONT replacement=CreateFontIndirectW(f);
        if(!replacement) return E_OUTOFMEMORY;
        if(label) SendMessageW(label,WM_SETFONT,(WPARAM)replacement,TRUE);
        DeleteObject(font);
        font=replacement;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DoPreview() override {
        if(path.empty() || !parent || panel) return E_UNEXPECTED;
        WNDCLASSW wc{};
        wc.hInstance=module;
        wc.lpfnWndProc=window;
        wc.lpszClassName=L"FolderPreview.Panel";
        wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);
        if(!RegisterClassW(&wc) && GetLastError()!=ERROR_CLASS_ALREADY_EXISTS)
            return HRESULT_FROM_WIN32(GetLastError());
        shown.reset(new(std::nothrow) Counts{});
        if(!shown) return E_OUTOFMEMORY;
        colors=ui::palette();
        if(!icon) {
            SHSTOCKICONINFO stock{sizeof(stock)};
            if(SUCCEEDED(SHGetStockIconInfo(SIID_FOLDER,SHGSI_ICON|SHGSI_LARGEICON,&stock)))
                icon=stock.hIcon;
        }
        brush=CreateSolidBrush(bg);
        if(!brush) { releasePane(); return E_OUTOFMEMORY; }
        panel=CreateWindowExW(0,wc.lpszClassName,L"",WS_CHILD|WS_CLIPCHILDREN,
                              0,0,0,0,parent,nullptr,module,this);
        if(!panel) {
            auto error=GetLastError();
            releasePane();
            return HRESULT_FROM_WIN32(error);
        }
        label=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_VISIBLE|SS_OWNERDRAW|SS_NOPREFIX,
                              0,0,0,0,panel,nullptr,module,nullptr);
        if(!label) { Unload(); return E_FAIL; }
        LOGFONTW f=requestedFont;
        if(!customFont) {
            f.lfHeight=-MulDiv(12,GetDpiForWindow(panel),72);
            wcscpy_s(f.lfFaceName,L"Segoe UI");
        }
        font=CreateFontIndirectW(&f);
        if(!font) { Unload(); return E_OUTOFMEMORY; }
        SendMessageW(label,WM_SETFONT,(WPARAM)font,TRUE);
        SetRect(&rect);
        try {
            job=std::make_shared<Job>();
            job->path=path;
            recent.read(path,job->counts);
        } catch(...) { Unload(); return E_OUTOFMEMORY; }
        // Closing the pane before the first tick cancels the scan without queueing work.
        pending=true;
        if(!SetTimer(panel,1,55,nullptr)) {
            Unload();
            return E_FAIL;
        }
        refresh();
        SetCoalescableTimer(panel,2,3000,nullptr,500);
        ShowWindow(panel,SW_SHOWNOACTIVATE);
        RedrawWindow(panel,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Unload() override {
        if(panel) DestroyWindow(panel);
        releasePane();
        path.clear();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetFocus() override { if(panel) ::SetFocus(panel); return S_OK; }
    HRESULT STDMETHODCALLTYPE QueryFocus(HWND* h) override {
        if(!h) return E_POINTER;
        *h=GetFocus();
        return *h?S_OK:E_FAIL;
    }
    HRESULT STDMETHODCALLTYPE TranslateAccelerator(MSG* msg) override {
        ComPtr<IPreviewHandlerFrame> frame;
        return site && SUCCEEDED(site.As(&frame))?frame->TranslateAccelerator(msg):S_FALSE;
    }
};
class Factory final : public IClassFactory {
    std::atomic<ULONG> refs{1};
public:
    Factory(){ ++live; }
    ~Factory(){ --live; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** p) override {
        if(!p) return E_POINTER;
        *p=nullptr;
        if(id!=IID_IUnknown && id!=IID_IClassFactory) return E_NOINTERFACE;
        *p=this;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override { auto n=--refs; if(!n) delete this; return n; }
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer,REFIID id,void** p) override {
        if(outer) return CLASS_E_NOAGGREGATION;
        auto v=new(std::nothrow) Preview;
        if(!v) return E_OUTOFMEMORY;
        auto hr=v->QueryInterface(id,p);
        v->Release();
        return hr;
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL lock) override { live+=lock?1:-1; return S_OK; }
};
STDAPI DllGetClassObject(REFCLSID c,REFIID id,void** p) {
    if(c!=clsid) return CLASS_E_CLASSNOTAVAILABLE;
    auto f=new(std::nothrow) Factory;
    if(!f) return E_OUTOFMEMORY;
    auto hr=f->QueryInterface(id,p);
    f->Release();
    return hr;
}
STDAPI DllCanUnloadNow() {
    if(live) return S_FALSE;
    UnregisterClassW(L"FolderPreview.Panel",module);
    return S_OK;
}
