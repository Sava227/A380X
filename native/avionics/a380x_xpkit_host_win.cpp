/* SPDX-License-Identifier: GPL-3.0-or-later
 * Aircraft-local Windows WebView2 renderer. Native C still owns all avionics,
 * commands, keyboard capture and flight-plan validation. No localhost server.
 *
 * Pictures: each display window has a Windows.Graphics.Capture session, polled from the main loop: GPU texture ->
 * texture shared with X-Plane's OpenGL (a380x_xpkit_slots.inc), where the plugin has opened those. Otherwise:
 * GPU texture -> staging copy -> RGBA in the shared memory. CapturePreview PNG snapshots (about 5 pictures a
 * second, the former only path) are the bridge until its first picture and the way back when it is missing,
 * fails, or gives black, wrong or old pictures: a380x_xpkit_picture.h decides, display-host.log says so.
 * Port of the C# helper in windows_display_host/ (docs/SMOOTH_DISPLAYS_WINDOWS.md).
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wincodec.h>
#include <WebView2.h>
#include <timeapi.h>
/* MinGW 14 defines IReference<BYTE> and IReference<boolean> as the same type (both unsigned char); skip the unused one. */
#define ____FIReference_1_BYTE_INTERFACE_DEFINED__
#include <d3d11.h>
#include <d3d10.h>          /* ID3D10Multithread */
#include <dxgi1_2.h>
#include "a380x_xpkit_card.h"
#include <roapi.h>
#include <winstring.h>
#include <windows.graphics.capture.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.h>
#include "webview2_mingw_guids.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <fstream>
#include <ctime>
#include "../a380x_version.h"
#include "a380x_xpkit_wire.hpp"
#include "a380x_xpkit_picture.h"
#include "a380x_xpkit_pace.hpp"

static A380XXpKitShared *shared;
static ICoreWebView2Environment *environment;
static IWICImagingFactory *imaging;
static HANDLE parent_process;
static HWND message_window;
static std::wstring assets,simulator,plugin,mapping_name;
static std::atomic<bool> closing{false};
static std::vector<std::thread> workers;
static std::mutex airport_mutex;
static std::map<std::string,XpJson> airports;
static const std::wstring origin=L"https://a380x.invalid/";
static double seconds() {LARGE_INTEGER a,b;QueryPerformanceCounter(&a);QueryPerformanceFrequency(&b);return double(a.QuadPart)/double(b.QuadPart);}
static std::wstring wide(const std::string &s) {
    if(s.empty())return {};
    int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),(int)s.size(),nullptr,0);
    if(!n)throw std::runtime_error("Invalid UTF-8 in native renderer input");
    std::wstring out(n,0);MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),(int)s.size(),out.data(),n);return out;
}
static std::string utf8(const wchar_t *s) {
    if(!s)return {};
    int n=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s,-1,nullptr,0,nullptr,nullptr);
    if(!n)throw std::runtime_error("Invalid Windows text");
    std::string out(n,0);WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,s,-1,out.data(),n,nullptr,nullptr);out.pop_back();return out;
}
/* display-host.log beside this program: every start with the version, and the errors of this start. */
static void own_log(const std::string &line,const wchar_t *mode) {
    std::wstring log=plugin+L"\\display-host.log";
    FILE *file=_wfopen(log.c_str(),mode);   /* a folder nobody may write to is no reason to stop */
    if(file){fprintf(file,"%s\n",line.c_str());fclose(file);}
}
static void own_log_start() {
    char when[32]="";time_t now=time(nullptr);WIN32_FILE_ATTRIBUTE_DATA had{};
    strftime(when,sizeof(when),"%Y-%m-%d %H:%M",localtime(&now));
    bool full=GetFileAttributesExW((plugin+L"\\display-host.log").c_str(),GetFileExInfoStandard,&had)&&(had.nFileSizeHigh||had.nFileSizeLow>65536);
    own_log(std::string(a380x_version_text)+" (A380XDisplayHost), started "+when,full?L"wb":L"ab");   /* never larger than a few weeks of starts */
}
static bool quiet;   /* another attempt at what has failed three times: said often enough */
static void error(const std::string &text) {
    if(quiet)return;
    if(shared){snprintf(shared->error,sizeof(shared->error),"%s",text.c_str());shared->errors.fetch_add(1);}
    static std::mutex log_mutex;static std::string last_error;static int logged;
    std::lock_guard<std::mutex> lock(log_mutex);
    if(text==last_error||++logged>200)return;
    last_error=text;
    own_log("A380X Windows display: "+text,L"ab");
}
static bool okay(HRESULT hr,const char *where) {
    if(SUCCEEDED(hr))return true;
    char text[256];snprintf(text,sizeof(text),"%s failed (HRESULT 0x%08lx)",where,(unsigned long)hr);error(text);return false;
}
template<class T>struct Release {void operator()(T *p)const{if(p)p->Release();}};
template<class T>using Com=std::unique_ptr<T,Release<T>>;
template<class I,class...Args>struct Handler final:I {
    std::atomic<ULONG> refs{1};std::function<HRESULT(Args...)> fn;
    explicit Handler(std::function<HRESULT(Args...)> f):fn(std::move(f)){}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void **out) override {
        if(!out)return E_POINTER;*out=nullptr;
        if(IsEqualIID(id,IID_IUnknown)||IsEqualIID(id,__uuidof(I))){*out=static_cast<I*>(this);AddRef();return S_OK;}return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override{return ++refs;}
    ULONG STDMETHODCALLTYPE Release() override{ULONG n=--refs;if(!n)delete this;return n;}
    HRESULT STDMETHODCALLTYPE Invoke(Args... args) override{
        try{return fn(args...);}catch(const std::exception &e){error(e.what());return E_FAIL;}
    }
};
template<class I,class...Args,class F>Com<I> callback(F fn){return Com<I>(new Handler<I,Args...>(fn));}
/* X-Plane's graphics card, if the plugin could tell (a380x_xpkit_card.h). Pictures on another one cannot be shared with it. */
static uint32_t wanted_card[2];static std::wstring wanted_text;   /* empty: not known */
static IDXGIAdapter1 *find_card(){   /* nullptr: the one that Windows chooses */
    IDXGIFactory1 *cards=nullptr;IDXGIAdapter1 *found=nullptr;
    if(wanted_text.empty()||FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1),(void**)&cards)))return nullptr;
    for(UINT i=0;!found&&cards->EnumAdapters1(i,&found)==S_OK;++i){
        DXGI_ADAPTER_DESC1 d{};static_assert(sizeof(d.AdapterLuid)==sizeof(wanted_card),"LUID");
        if(FAILED(found->GetDesc1(&d))||memcmp(&d.AdapterLuid,wanted_card,sizeof(wanted_card))){found->Release();found=nullptr;}}
    cards->Release();return found;
}
struct Options final:ICoreWebView2EnvironmentOptions {
    std::atomic<ULONG> refs{1};
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void **out)override{
        if(!out)return E_POINTER;*out=nullptr;
        if(IsEqualIID(id,IID_IUnknown)||IsEqualIID(id,__uuidof(ICoreWebView2EnvironmentOptions))){*out=this;AddRef();return S_OK;}return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef()override{return ++refs;}
    ULONG STDMETHODCALLTYPE Release()override{ULONG n=--refs;if(!n)delete this;return n;}
    HRESULT text(LPCWSTR source,LPWSTR *out){if(!out)return E_POINTER;size_t n=(wcslen(source)+1)*sizeof(wchar_t);*out=(LPWSTR)CoTaskMemAlloc(n);if(!*out)return E_OUTOFMEMORY;memcpy(*out,source,n);return S_OK;}
    HRESULT STDMETHODCALLTYPE get_AdditionalBrowserArguments(LPWSTR *out)override{
        /* Memory: no empty spare page processes, and the nine pages share three. (Without SkiaGraphite it would be 200 MB less, but the
         * airport map then costs 0.8 of a processor core more, and PFD and ND miss every tenth frame.) */
        static const std::wstring all=[]{std::wstring a=L"--disable-background-timer-throttling --disable-renderer-backgrounding --disable-backgrounding-occluded-windows --disable-features=CalculateNativeWinOcclusion,SpareRendererForSitePerProcess --renderer-process-limit=3";
#ifdef XPKIT_TRY_ARGS
            if(const wchar_t *more=_wgetenv(L"A380X_TRY_ARGS"))a=more;
#endif
            if(!wanted_text.empty())a+=L" --use-adapter-luid="+wanted_text;   /* the pages too: they are drawn and captured on one card */
            return a;}();
        return text(all.c_str(),out);}
    HRESULT STDMETHODCALLTYPE put_AdditionalBrowserArguments(LPCWSTR)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE get_Language(LPWSTR *out)override{return text(L"en-US",out);}
    HRESULT STDMETHODCALLTYPE put_Language(LPCWSTR)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE get_TargetCompatibleBrowserVersion(LPWSTR *out)override{return text(L"100.0.1185.39",out);}
    HRESULT STDMETHODCALLTYPE put_TargetCompatibleBrowserVersion(LPCWSTR)override{return S_OK;}
    HRESULT STDMETHODCALLTYPE get_AllowSingleSignOnUsingOSPrimaryAccount(BOOL *out)override{if(!out)return E_POINTER;*out=FALSE;return S_OK;}
    HRESULT STDMETHODCALLTYPE put_AllowSingleSignOnUsingOSPrimaryAccount(BOOL)override{return S_OK;}
};
/* ---- Windows.Graphics.Capture (ABI) ---- */
namespace wgc=ABI::Windows::Graphics::Capture;
namespace wdx=ABI::Windows::Graphics::DirectX;
extern "C" HRESULT WINAPI CreateDirect3D11DeviceFromDXGIDevice(IDXGIDevice *dxgi,IInspectable **out);
struct IDirect3DDxgiInterfaceAccess:IUnknown{virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID iid,void **out)=0;};
static const IID iid_dxgi_access={0xa9b3d012,0x3df2,0x4ee3,{0xb8,0xd1,0x86,0x95,0xf4,0x57,0xd3,0xc1}};
/* Windows 11 24H2: without it no more than 60 pictures a second. Not in MinGW's headers; a TimeSpan is one 64-bit number of 100 ns. */
struct ICaptureInterval:IInspectable{virtual HRESULT STDMETHODCALLTYPE get_MinUpdateInterval(INT64 *value)=0;virtual HRESULT STDMETHODCALLTYPE put_MinUpdateInterval(INT64 value)=0;};
static const IID iid_capture_interval={0x67c0ea62,0x1f85,0x5061,{0x92,0x5a,0x23,0x9b,0xe0,0xac,0x09,0xcb}};
static bool no_sharing;         /* pictures through main memory */
static const char *no_direct;   /* why there can be no direct pictures on this PC */
static ID3D11Device *d3d;static ID3D11DeviceContext *d3d_context;static wdx::Direct3D11::IDirect3DDevice *winrt_device;
static wgc::IDirect3D11CaptureFramePoolStatics2 *pool_factory;static IGraphicsCaptureItemInterop *item_factory;
template<class T>static HRESULT factory(const wchar_t *name,REFIID iid,T **out){
    HSTRING text=nullptr;HRESULT hr=WindowsCreateString(name,(UINT32)wcslen(name),&text);
    if(SUCCEEDED(hr))hr=RoGetActivationFactory(text,iid,(void**)out);
    if(text)WindowsDeleteString(text);return hr;
}
/* For display-host.log: which Windows, which graphics card. */
static std::string pc_text(IDXGIDevice *dxgi){
    OSVERSIONINFOW v{};v.dwOSVersionInfoSize=sizeof(v);HMODULE nt=GetModuleHandleW(L"ntdll.dll");
    auto version=nt?(LONG(WINAPI*)(OSVERSIONINFOW*))GetProcAddress(nt,"RtlGetVersion"):nullptr;if(version)version(&v);
    std::string text="Windows build "+std::to_string(v.dwBuildNumber);
    IDXGIAdapter *adapter=nullptr;DXGI_ADAPTER_DESC d{};
    if(dxgi&&SUCCEEDED(dxgi->GetAdapter(&adapter))){if(SUCCEEDED(adapter->GetDesc(&d))){d.Description[127]=0;text+=", "+utf8(d.Description);}adapter->Release();}
    return text;
}
template<class T>static void drop(T *&object){if(object)object->Release();object=nullptr;}
static void capture_close(){drop(pool_factory);drop(item_factory);drop(winrt_device);drop(d3d_context);drop(d3d);}
/* One device for all displays; its pictures are fetched on this thread only. False: no direct pictures, now or (no_direct) ever. */
static bool capture_setup(){
    if(no_direct)return false;if(pool_factory)return true;
    capture_close();   /* what an attempt before left half done */
    wgc::IGraphicsCaptureSessionStatics *statics=nullptr;boolean supported=false;
    if(FAILED(factory(L"Windows.Graphics.Capture.GraphicsCaptureSession",__uuidof(wgc::IGraphicsCaptureSessionStatics),&statics))||
       FAILED(statics->IsSupported(&supported)))supported=false;
    drop(statics);
    if(!supported){no_direct="this Windows cannot hand over the pictures of a window";own_log("Pictures: snapshots, "+std::string(no_direct)+" ("+pc_text(nullptr)+")",L"ab");return false;}
    D3D_FEATURE_LEVEL level;IDXGIAdapter1 *card=find_card();
    if(card){
        if(FAILED(D3D11CreateDevice(card,D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&d3d,&level,&d3d_context))){drop(d3d_context);drop(d3d);}
        card->Release();}
    if(!d3d&&!okay(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&d3d,&level,&d3d_context),"D3D11CreateDevice"))return false;
    /* The capture works with the same device on threads of its own. */
    ID3D10Multithread *threads=nullptr;if(SUCCEEDED(d3d->QueryInterface(__uuidof(ID3D10Multithread),(void**)&threads))){threads->SetMultithreadProtected(TRUE);threads->Release();}
    IDXGIDevice *dxgi=nullptr;IInspectable *inspectable=nullptr;
    if(!okay(d3d->QueryInterface(__uuidof(IDXGIDevice),(void**)&dxgi),"DXGI device"))return false;
    dxgi->SetGPUThreadPriority(7);   /* the copy is tiny, but behind a simulator that fills the GPU it would wait a frame */
    std::string pc;try{pc=pc_text(dxgi);}catch(const std::exception &){}   /* the name of a graphics card is no reason to fail */
    HRESULT hr=CreateDirect3D11DeviceFromDXGIDevice(dxgi,&inspectable);dxgi->Release();
    if(!okay(hr,"CreateDirect3D11DeviceFromDXGIDevice"))return false;
    hr=inspectable->QueryInterface(__uuidof(wdx::Direct3D11::IDirect3DDevice),(void**)&winrt_device);inspectable->Release();
    if(!okay(hr,"WinRT Direct3D device"))return false;
    IActivationFactory *items=nullptr;
    if(!okay(factory(L"Windows.Graphics.Capture.GraphicsCaptureItem",__uuidof(IActivationFactory),&items),"Capture item factory"))return false;
    hr=items->QueryInterface(__uuidof(IGraphicsCaptureItemInterop),(void**)&item_factory);items->Release();
    if(!okay(hr,"Capture item interop"))return false;
    if(!okay(factory(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool",__uuidof(wgc::IDirect3D11CaptureFramePoolStatics2),&pool_factory),"Capture frame pool factory"))return false;
    if(!quiet)own_log("Pictures: direct from Windows, where they pass the comparison with a snapshot ("+pc+")",L"ab");
    return true;
}
static void close_winrt(IUnknown *object){
    if(!object)return;ABI::Windows::Foundation::IClosable *c=nullptr;
    if(SUCCEEDED(object->QueryInterface(__uuidof(ABI::Windows::Foundation::IClosable),(void**)&c))){c->Close();c->Release();}
    object->Release();
}
/* The textures of a display that the plugin samples: see a380x_xpkit_slots.inc. Made once, and again only with a new device. */
struct Slots {
    int side;unsigned set=0;ID3D11Texture2D *texture[XPKIT_SLOTS]{};IDXGIKeyedMutex *key[XPKIT_SLOTS]{};HANDLE handle[XPKIT_SLOTS]{};
    explicit Slots(int view):side(view){}
    ~Slots(){
        shared->surface_id[side][0].store(0,std::memory_order_release);
        for(int i=0;i<XPKIT_SLOTS;++i){drop(key[i]);drop(texture[i]);if(handle[i])CloseHandle(handle[i]);}
    }
    bool make(){
        static unsigned number=GetTickCount();   /* another helper of the same simulator never makes the same names */
        IDXGIDevice *dxgi=nullptr;IDXGIAdapter *adapter=nullptr;DXGI_ADAPTER_DESC card{};
        bool ok=SUCCEEDED(d3d->QueryInterface(__uuidof(IDXGIDevice),(void**)&dxgi))&&SUCCEEDED(dxgi->GetAdapter(&adapter))&&SUCCEEDED(adapter->GetDesc(&card));
        drop(adapter);drop(dxgi);if(!ok)return false;
        const int width=xpkit_view_width(side),height=xpkit_view_height(side);
        static const unsigned char top[3]=XPKIT_SLOT_TOP,bottom[3]=XPKIT_SLOT_BOTTOM;
        std::vector<unsigned char> pattern((size_t)width*(size_t)height*4);
        for(int y=0;y<height;++y)for(int x=0;x<width;++x){
            const unsigned char *c=y<height/2?top:bottom;unsigned char *p=&pattern[((size_t)y*(size_t)width+(size_t)x)*4];p[0]=c[2];p[1]=c[1];p[2]=c[0];p[3]=255;}
        if(!++number)++number;
        D3D11_TEXTURE2D_DESC d{};d.Width=width;d.Height=height;d.MipLevels=1;d.ArraySize=1;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;d.MiscFlags=D3D11_RESOURCE_MISC_SHARED_NTHANDLE|D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
        for(int i=0;i<XPKIT_SLOT_COUNT(side);++i){
            wchar_t name[192];if(swprintf(name,192,XPKIT_SLOT_NAME,mapping_name.c_str(),number,side,i)<0)return false;
            IDXGIResource1 *resource=nullptr;
            ok=okay(d3d->CreateTexture2D(&d,nullptr,&texture[i]),"Shared display texture")&&
               okay(texture[i]->QueryInterface(__uuidof(IDXGIKeyedMutex),(void**)&key[i]),"Keyed mutex")&&
               okay(texture[i]->QueryInterface(__uuidof(IDXGIResource1),(void**)&resource),"Shared resource")&&
               okay(resource->CreateSharedHandle(nullptr,DXGI_SHARED_RESOURCE_READ|DXGI_SHARED_RESOURCE_WRITE,name,&handle[i]),"Shared texture name")&&
               key[i]->AcquireSync(0,1000)==S_OK;
            drop(resource);if(!ok)return false;
            d3d_context->UpdateSubresource(texture[i],0,nullptr,pattern.data(),(UINT)width*4,0);key[i]->ReleaseSync(0);
        }
        d3d_context->Flush();
        uint32_t luid[2];static_assert(sizeof(luid)==sizeof(card.AdapterLuid),"LUID");memcpy(luid,&card.AdapterLuid,sizeof(luid));
        shared->surface_id[side][1].store(luid[0]);shared->surface_id[side][2].store(luid[1]);
        set=number;shared->surface_id[side][0].store(set,std::memory_order_release);return true;
    }
    /* The plugin has opened this set and found the pattern. */
    bool opened()const{return set&&shared->surface_mode[side].load(std::memory_order_acquire)==set;}
};
/* One display window's capture: the newest frame is copied to a staging texture, fetched on a later round. */
struct Capture {
    int width,height;wgc::IGraphicsCaptureItem *item=nullptr;wgc::IDirect3D11CaptureFramePool *pool=nullptr;
    wgc::IGraphicsCaptureSession *session=nullptr;ID3D11Texture2D *staging=nullptr;bool pending=false;
    bool full=false;   /* the copied frame was the last that Windows had room for: a later one may be lost */
    Capture(int w,int h):width(w),height(h){}
    ~Capture(){close_winrt(session);close_winrt(pool);if(item)item->Release();if(staging)staging->Release();}
    bool start(HWND window){
        if(!okay(item_factory->CreateForWindow(window,__uuidof(wgc::IGraphicsCaptureItem),(void**)&item),"Capture item for display window"))return false;
        ABI::Windows::Graphics::SizeInt32 size{};item->get_Size(&size);
        if(size.Width!=width||size.Height!=height){error("Display window is "+std::to_string(size.Width)+"x"+std::to_string(size.Height)+", not the display size");return false;}
        D3D11_TEXTURE2D_DESC d{};d.Width=width;d.Height=height;d.MipLevels=1;d.ArraySize=1;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        d.SampleDesc.Count=1;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if(!okay(d3d->CreateTexture2D(&d,nullptr,&staging),"Staging texture"))return false;
        if(!okay(pool_factory->CreateFreeThreaded(winrt_device,wdx::DirectXPixelFormat_B8G8R8A8UIntNormalized,2,size,&pool),"Capture frame pool"))return false;
        if(!okay(pool->CreateCaptureSession(item,&session),"Capture session"))return false;
        wgc::IGraphicsCaptureSession2 *s2=nullptr;if(SUCCEEDED(session->QueryInterface(__uuidof(wgc::IGraphicsCaptureSession2),(void**)&s2))){s2->put_IsCursorCaptureEnabled(false);s2->Release();}
        wgc::IGraphicsCaptureSession3 *s3=nullptr;if(SUCCEEDED(session->QueryInterface(__uuidof(wgc::IGraphicsCaptureSession3),(void**)&s3))){s3->put_IsBorderRequired(false);s3->Release();}
        ICaptureInterval *s5=nullptr;if(SUCCEEDED(session->QueryInterface(iid_capture_interval,(void**)&s5))){s5->put_MinUpdateInterval(10000);s5->Release();}
        return okay(session->StartCapture(),"Start display capture session");
    }
    bool sampling=false;   /* a shared picture is also on its way to the staging texture, for a look at it */
    /* The staging texture as RGBA. wait: at once, however long the graphics card needs. 1: done, 0: not yet, -1: failed. */
    int read(unsigned char *to,bool wait){
        D3D11_MAPPED_SUBRESOURCE m{};HRESULT hr=d3d_context->Map(staging,0,D3D11_MAP_READ,wait?0:D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING)return 0;
        if(!okay(hr,"Read display picture"))return -1;
        if(to)xpkit_picture_rgba(to,(const unsigned char*)m.pData,m.RowPitch,width,height);
        d3d_context->Unmap(staging,0);return 1;
    }
    /* A shared picture as RGBA, now (for a comparison). */
    bool fetch(Slots &slots,int slot,unsigned char *to){
        pending=sampling=false;if(slots.key[slot]->AcquireSync(0,300)!=S_OK)return false;
        d3d_context->CopyResource(staging,slots.texture[slot]);slots.key[slot]->ReleaseSync(0);return read(to,true)>0;
    }
    /* 1: a picture (in <to>, if there is one), 0: nothing new, -1: failed. slots: the newest goes straight into texture <slot>, without
     * a detour or a wait; sample: and to the staging texture too, for read(). */
    int poll(unsigned char *to,Slots *slots=nullptr,int slot=0,bool sample=false){
        int got=0;if(slots)pending=false;
        if(pending){
            int r=read(to,false);if(r<=0)return r;
            pending=false;got=1;
        }
        wgc::IDirect3D11CaptureFrame *frame=nullptr,*next=nullptr;int waiting=0;HRESULT hr;
        while(SUCCEEDED(hr=pool->TryGetNextFrame(&next))&&next){if(frame)close_winrt(frame);frame=next;next=nullptr;++waiting;}   /* only the newest */
        if(!okay(hr,"Next display picture")){if(frame)close_winrt(frame);return -1;}
        if(!frame)return got;
        int result=got;ABI::Windows::Graphics::SizeInt32 size{};frame->get_ContentSize(&size);
        wdx::Direct3D11::IDirect3DSurface *surface=nullptr;IDirect3DDxgiInterfaceAccess *access=nullptr;ID3D11Texture2D *texture=nullptr;
        if(size.Width!=width||size.Height!=height){error("Display window changed its size");result=-1;}
        else if(SUCCEEDED(frame->get_Surface(&surface))&&SUCCEEDED(surface->QueryInterface(iid_dxgi_access,(void**)&access))&&
                SUCCEEDED(access->GetInterface(__uuidof(ID3D11Texture2D),(void**)&texture))){
            if(slots){
                HRESULT lock=slots->key[slot]->AcquireSync(0,5);   /* the plugin still draws this old one: seldom, and not for long */
                if(lock==S_OK){
                    d3d_context->CopyResource(slots->texture[slot],texture);slots->key[slot]->ReleaseSync(0);result=1;full=waiting>=2;
                    if(sample&&!sampling){d3d_context->CopyResource(staging,texture);sampling=true;}
                }
                else if(lock==(HRESULT)WAIT_TIMEOUT)full=true;   /* this picture is lost: look again soon */
                else{okay(FAILED(lock)?lock:E_FAIL,"Shared display texture lock");result=-1;}
            }
            else{d3d_context->CopyResource(staging,texture);pending=true;sampling=false;full=waiting>=2;}
            d3d_context->Flush();   /* Map never waits, so nothing else would send the copy to the graphics card */
        }
        else{error("Display capture frame has no texture");result=-1;}
        if(texture)texture->Release();if(access)access->Release();if(surface)surface->Release();close_winrt(frame);
        return result;
    }
};
/* The values of PFD and ND: read once for their four pages, as the script these run. */
static struct{uint32_t sequence=0;uint64_t hash=0;double sent=0;std::wstring script;}values;
static const std::string values_head="window.__a380xTrial.apply(",values_tail=");window.__a380NativeFrame();window.__a380Nd?window.__a380Nd.needsSnapshot?.()!==false:true";
static void read_values(){
    auto before=shared->state_seq.load(std::memory_order_acquire);
    if(!before||(before&1)||before==values.sequence||!shared->state_size||shared->state_size>=XPKIT_JSON_CAP)return;
    double sent=shared->state_time;std::string text(shared->state,shared->state_size);
    std::atomic_thread_fence(std::memory_order_acquire);if(shared->state_seq.load()!=before)return;
    values.sequence=before;values.sent=sent;
    uint64_t hash=xpkit_state_hash(text);if(hash==values.hash)return;
    values.script=wide(values_head+text+values_tail);values.hash=hash;   // our own JSON, as it is
}

struct View;
struct AirportResult{View *view;int request;XpJson data;std::string problem;};
static void airport(View *view,int request,const std::string &icao);
struct View {
    int side;HWND window=nullptr;ICoreWebView2Controller *controller=nullptr;ICoreWebView2 *web=nullptr;
    std::string address;
    bool loaded=false,busy=false,last_valid=false,taken=false;   /* the page: ready; a script or snapshot on its way; what it shows; has shown anything */
    uint32_t last_sequence=0;uint64_t last_hash=0;double applied=0,last_idle=0;
    bool fresh=true;                                             /* values and a snapshot are due, whatever the page says */
    int failures=0,reloads=0;double failed_since=0,retry_at=0;
    /* its pictures */
    XpKitWatch watch{};std::unique_ptr<Capture> grab;
    int pictures=0,seen=0;bool patched=false,doubt=false,dark=false,comparing=false;
    double last_picture=0,dark_looked=0,held=0;                  /* held: the page stands still for a comparison since then */
    unsigned direct_total=0,snapshot_total=0,shared_total=0;
    /* PFD and ND: direct pictures wait here, and the pacer hands one over at each new simulator frame. Whoever writes the picture in
     * the shared memory holds `handing`, from taking it out of the queue to its number: an older one never follows a newer one. */
    XpkitPace pace;
    /* The same with pictures on the graphics card: a "picture" is then the number of a texture of <slots>, on_screen the one shown. */
    std::unique_ptr<Slots> slots;XpkitPace cards{sizeof(int)};XpkitPace::Picture on_screen;
    static int slot_of(const XpkitPace::Picture &p){int slot;memcpy(&slot,p.get(),sizeof(slot));return slot;}
    bool sharing()const{return slots&&slots->opened();}
    std::mutex handing;std::atomic<bool> ending{false};std::thread pacer;
    static double comparing_until;                               /* one display at a time */
    std::string name()const{static const char *names[XPKIT_VIEWS]={"PFD-L","PFD-R","ND-L","ND-R","MFD-L","MFD-R","SD","EFB-L","EFB-R"};return names[side];}
    void alive(){if(direct_total||snapshot_total)shared->frame_time[side]=seconds();}
    /* The number changes only when the picture is complete and is never odd: the Windows plugin keeps the copy it took. */
    void published(double began,unsigned front=XPKIT_SURFACE_PIXELS){
        auto seq=shared->frame_seq[side].load()&~1u;
        shared->surface_front[side].store(front,std::memory_order_release);shared->frame_time[side]=seconds();
        shared->frame_seq[side].store(seq+2,std::memory_order_release);
        if(side>=2&&side<4){auto &p=shared->nd_profile[side-2];p.snapshot_count.fetch_add(1);p.snapshot_ns.fetch_add(uint64_t((seconds()-began)*1e9));}
    }
    void hand_over(XpkitPace::Ready ready){   /* with `handing` held */
        if(!ready.pixels)return;
        memcpy(xpkit_view_pixels(shared,side),ready.pixels.get(),xpkit_view_bytes(side));published(ready.began);pace.give_back(std::move(ready.pixels));
    }
    void hand_card(XpkitPace::Ready ready){   /* with `handing` held */
        if(!ready.pixels)return;
        published(ready.began,XPKIT_SLOT0+(unsigned)slot_of(ready.pixels));if(on_screen)cards.give_back(std::move(on_screen));on_screen=std::move(ready.pixels);
    }
    void run_pacer(){
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_ABOVE_NORMAL);
        while(!closing&&!ending){
            Sleep(1);unsigned state=shared->state_seq.load(std::memory_order_acquire);if(state==UINT32_MAX)return;
            bool pixels=pace.due(state,seconds()),card=cards.due(state,seconds());if(!pixels&&!card)continue;
            std::lock_guard<std::mutex> lock(handing);if(pixels)hand_over(pace.take());if(card)hand_card(cards.take());
        }
    }
    /* The picture in the shared memory is the newest one, and the pacer has nothing left that could change it. */
    void settle(){if(side<4){std::lock_guard<std::mutex> lock(handing);hand_over(pace.newest());hand_card(cards.newest());}}
    void show_snapshot(const std::vector<unsigned char> &rgba,double began){
        std::lock_guard<std::mutex> lock(handing);pace.clear();cards.clear();
        memcpy(xpkit_view_pixels(shared,side),rgba.data(),rgba.size());++snapshot_total;published(began);
    }
    void release_page(){if(held>0){held=0;comparing=false;comparing_until=0;}}
    void forget_pictures(){grab.reset();pace.clear();cards.clear();pictures=0;patched=doubt=dark=false;}
    void use_snapshots(){
        forget_pictures();release_page();fresh=true;
        if(watch.lost<=3&&!no_direct)error(name()+": "+watch.why+"; snapshots, about 5 pictures a second, "+(watch.final?"from now on":"until Windows' own pictures work again"));
    }
    void capture_failed(const char *why){if(watch.running){xpkit_watch_lost(&watch,seconds(),why,0);use_snapshots();}}
    void start_capture(){
        forget_pictures();quiet=watch.lost>3;bool ok=false;
        try{ok=capture_setup();if(ok){grab=std::make_unique<Capture>(xpkit_view_width(side),xpkit_view_height(side));ok=grab->start(window);if(ok)share();}}
        catch(const std::exception &e){error(e.what());ok=false;}
        quiet=false;
        if(!ok){xpkit_watch_lost(&watch,seconds(),no_direct?no_direct:"direct pictures did not start",no_direct!=nullptr);use_snapshots();}
    }
    /* Textures for the plugin to open; for a tablet only once it is in use. Without them everything goes on as before. */
    void share(){
        if(slots||no_sharing||(side>=XPKIT_EFB_VIEW0&&pictures<20))return;
        slots=std::make_unique<Slots>(side);
        if(!slots->make()){slots.reset();no_sharing=true;own_log("Pictures: through main memory, no shared textures",L"ab");return;}
        for(int i=0;i<XPKIT_SLOT_COUNT(side);++i){auto p=XpkitPace::Picture(new unsigned char[sizeof(int)]);memcpy(p.get(),&i,sizeof(i));cards.give_back(std::move(p));}
    }
    /* The device is dead, and its textures with it. */
    void unshare(){std::lock_guard<std::mutex> lock(handing);slots.reset();on_screen.reset();cards.clear();while(cards.reuse()){}}
    /* Every round, before the page gets new values: fetch a picture, and is it to be trusted? */
    void watch_capture(){
        if(!taken)return;
        if(grab){
            bool here=xpkit_watch_shown(&watch,pictures);XpkitPace::Picture picture;const bool card=here&&sharing();
            if(card)picture=cards.reuse();else if(here&&side<4)picture=pace.buffer();
            if(card){pace.clear();pace.trim();}   /* older than any that comes now, and not needed while textures are shared */
            if(card&&!picture)return;   /* cannot happen: one is shown, one is written here, the others wait or are free */
            unsigned char *to=side<4?picture.get():xpkit_view_pixels(shared,side);
            double began=seconds();int r;
            if(card){
                /* A look at one of them a second: is it black? Nobody else uses the pixels while a texture is shown. */
                if(grab->sampling&&shared->surface_front[side].load()>=XPKIT_SLOT0){
                    int looked=grab->read(xpkit_view_pixels(shared,side),false);
                    if(looked)grab->sampling=false;
                    if(looked>0)dark=!xpkit_picture_lit(xpkit_view_pixels(shared,side),xpkit_view_bytes(side));
                }
                r=grab->poll(nullptr,slots.get(),slot_of(picture),began-dark_looked>1);
            }
            else r=grab->poll(here?to:nullptr);
            auto back=[&]{if(picture)(card?cards:pace).give_back(std::move(picture));};
            if(r<0){back();capture_failed("direct pictures failed");return;}
            if(r>0){
                ++pictures;last_picture=seconds();doubt=grab->full;if(side>=XPKIT_EFB_VIEW0&&pictures==20)share();
                if(here){
                    patched=false;++direct_total;
                    if(last_picture-dark_looked>1){dark_looked=last_picture;if(!card)dark=!xpkit_picture_lit(to,xpkit_view_bytes(side));}
                    if(card){
                        ++shared_total;if(side<4)cards.add(std::move(picture),began);
                        else{std::lock_guard<std::mutex> lock(handing);XpkitPace::Ready now{};now.pixels=std::move(picture);now.began=began;hand_card(std::move(now));}
                    }else if(picture)pace.add(std::move(picture),began);else published(began);
                }
            }
            back();
        }
        double now=seconds();
        if(held>0){
            if(!busy&&(now-std::max(held,last_picture)>XPKIT_SETTLED||now-held>XPKIT_HELD)){comparing=true;seen=pictures;busy=true;snapshot(now);}
            else if(now-held>15){busy=false;release_page();watch.due=now+600;}   /* the browser owes the snapshot: the pictures go on without it */
            return;
        }
        switch(xpkit_watch_step(&watch,now,pictures,last_picture,doubt,dark,side>=4)){
        case XPKIT_START:start_capture();break;
        case XPKIT_COMPARE:if(loaded&&now>comparing_until){held=now;comparing_until=now+20;}break;
        case XPKIT_STOP:use_snapshots();break;
        }
    }
    void compared(const std::vector<unsigned char> *rgba,double began){
        settle();
        if(rgba&&grab&&on_screen&&shared->surface_front[side].load()>=XPKIT_SLOT0&&!grab->fetch(*slots,slot_of(on_screen),xpkit_view_pixels(shared,side)))rgba=nullptr;
        XpKitCompared c{};c.known=rgba!=nullptr;c.moved=pictures!=seen;c.patched=patched;
        if(rgba)xpkit_picture_compare(&c,xpkit_view_pixels(shared,side),rgba->data(),xpkit_view_width(side),xpkit_view_height(side));
        release_page();doubt=false;
        int answer=xpkit_watch_compared(&watch,seconds(),&c,side>=4);
        if(answer==XPKIT_KEEP)return;
        show_snapshot(*rgba,began);patched=true;dark=false;
        if(answer==XPKIT_STOP)use_snapshots();
    }
    /* One entry of the State line in display-host.log. */
    std::string state(){
        int lit=xpkit_picture_lit(xpkit_view_pixels(shared,side),xpkit_view_bytes(side));
        std::string text=name()+(loaded?"":" page not loaded,")+(watch.direct?(shared_total?" direct, "+std::to_string(shared_total)+" on the graphics card":std::string(" direct")):std::string(" snapshots"))+
            (watch.why&&!watch.direct?std::string(" (")+watch.why+")":std::string())+", "+std::to_string(direct_total)+"+"+std::to_string(snapshot_total)+" pictures, "+
            std::to_string(lit/10)+"."+std::to_string(lit%10)+" % lit";
        if(side>=2&&side<4){auto &p=shared->nd_profile[side-2];text+=" (plugin fetched "+std::to_string(p.upload_count.load())+", drew "+std::to_string(p.draw_count.load())+")";}
        return text;
    }
    explicit View(int i):side(i),pace(xpkit_view_bytes(i)){if(side<4)pacer=std::thread([this]{run_pacer();});}
    ~View(){ending=true;if(pacer.joinable())pacer.join();grab.reset();if(controller){controller->Close();controller->Release();}if(web)web->Release();if(window)DestroyWindow(window);}
    void open(){okay(web->Navigate(wide(address).c_str()),"Open aircraft display");}
    /* A page that failed: three times it is opened again. A PFD or ND must not stand still for good: after that the plugin starts all anew. */
    void open_again(const char *why){
        loaded=busy=false;release_page();shared->ready[side].store(0);
        if(reloads>=3){error(name()+": "+why+(side<4?"; the display helper ends to start again":"; the plugin draws it"));if(side<4)PostQuitMessage(1);return;}
        ++reloads;failures=0;error(name()+": "+why+", page opened again ("+std::to_string(reloads)+")");open();
    }
    /* The page did not take over the values. The picture is the old one: it must not get a new time, so that the plugin draws the display itself. */
    void refused(){
        double now=seconds();busy=false;retry_at=now+.1;
        if(!failures++){failed_since=now;error(name()+": the page did not take over the values");}
        if(failures>30&&now-failed_since>3)open_again("it does not take over the values");
    }
    HRESULT script(const std::string &source,ICoreWebView2ExecuteScriptCompletedHandler *done=nullptr){return web->ExecuteScript(wide(source).c_str(),done);}
    void message(ICoreWebView2WebMessageReceivedEventArgs *args) {
        LPWSTR source=nullptr,text=nullptr;args->get_Source(&source);
        bool trusted=source&&std::wstring(source).rfind(origin,0)==0;CoTaskMemFree(source);
        if(!trusted||FAILED(args->TryGetWebMessageAsString(&text)))return;
        std::string value=utf8(text);CoTaskMemFree(text);if(value.size()>65536)return;
        XpJson data=XpJson::parse(value);std::string type=data.value("type","");
        if(type=="a380x-loaded"){loaded=data.value("ok",false);fresh=true;last_sequence=0;last_hash=0;retry_at=0;shared->ready[side].store(loaded);}
        else if(type=="a380x-error")error(data.value("text","Display script error"));
        else if(type=="a380x-efb-action"&&side>=XPKIT_EFB_VIEW0&&data.contains("id")&&data["id"].is_number_unsigned()&&data.contains("action")&&data["action"].is_string()){
            // Page -> plugin ring (single producer: this UI thread). The native EFB validates again.
            std::string line=std::to_string(data["id"].get<unsigned long long>())+" "+data["action"].get<std::string>();
            if(line.size()>=XPKIT_EFB_ACTION_LEN)return;
            for(unsigned char c:line)if(c<32||c>126)return;
            auto &efb=shared->efb[side-XPKIT_EFB_VIEW0];
            uint32_t head=efb.action_head.load(std::memory_order_relaxed),tail=efb.action_tail.load(std::memory_order_acquire);
            if(head-tail>=XPKIT_EFB_ACTIONS){efb.actions_dropped.fetch_add(1);return;}
            memset(efb.action[head%XPKIT_EFB_ACTIONS],0,XPKIT_EFB_ACTION_LEN);memcpy(efb.action[head%XPKIT_EFB_ACTIONS],line.data(),line.size());
            efb.action_head.store(head+1,std::memory_order_release);
        }
        else if(side>=2&&side<4){
            if(type=="a380x-nd-command"){auto action=data.value("action","");shared->zoom_delta[side-2].fetch_add(action=="zoom_in"?-1:action=="zoom_out"?1:0);}
            else if(type=="a380x-nd-btv"){
                // v10: the page's OANS brake-to-vacate selection; bounded printable strings, finite numbers.
                auto text=[&](const char *k){return data.contains(k)&&data[k].is_string()?data[k].get<std::string>():std::string();};
                auto number=[&](const char *k){return data.contains(k)&&data[k].is_number()?data[k].get<double>():0.0;};
                std::string runway=text("runway"),exit=text("exit");double lat=number("lat"),lon=number("lon"),manual=number("manual");
                auto &btv=shared->nd_btv[side-2];
                if(runway.size()>=sizeof(btv.runway)||exit.size()>=sizeof(btv.exit)||!std::isfinite(lat)||!std::isfinite(lon)||!std::isfinite(manual))return;
                for(unsigned char c:runway+exit)if(c<32||c>126)return;
                uint32_t seq=btv.sequence.load(std::memory_order_relaxed);
                btv.sequence.store(seq|1u,std::memory_order_release);std::atomic_thread_fence(std::memory_order_release);
                memset(btv.runway,0,sizeof(btv.runway));memcpy(btv.runway,runway.data(),runway.size());
                memset(btv.exit,0,sizeof(btv.exit));memcpy(btv.exit,exit.data(),exit.size());
                btv.exit_lat=lat;btv.exit_lon=lon;btv.manual_m=manual;
                btv.sequence.store((seq|1u)+1u,std::memory_order_release);
            }
            else if(type=="a380x-nd-status"&&data.contains("values")&&data["values"].is_array()&&data["values"].size()==8)
                for(int n=0;n<8;++n)shared->nd_status[side-2][n].store(data["values"][n].get<uint32_t>());
            else if(type=="a380x-airport"&&data.contains("id")&&data["id"].is_number_integer()){
                std::string code=data.value("icao","");
                if(code.size()>=2&&code.size()<=16&&code.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==std::string::npos)airport(this,data["id"].get<int>(),code);
            }
        }
    }
    /* The page as a PNG of the browser: to be shown, or to compare the direct pictures with. */
    void snapshot(double began) {
        IStream *raw=nullptr;if(!okay(CreateStreamOnHGlobal(nullptr,TRUE,&raw),"Create capture stream")){snapshot_failed(began);return;}
        // Both the callback and this call own a stream reference until capture completes.
        auto stream=std::shared_ptr<IStream>(raw,[](IStream *p){p->Release();});
        auto done=callback<ICoreWebView2CapturePreviewCompletedHandler,HRESULT>([this,stream,began](HRESULT hr){
            std::vector<unsigned char> rgba;
            if(!okay(hr,"CapturePreview")||!decode(stream.get(),rgba)){snapshot_failed(began);return S_OK;}
            busy=false;
            if(comparing)compared(&rgba,began);
            else if(!watch.direct){show_snapshot(rgba,began);fresh=false;}
            return S_OK;
        });
        if(!okay(web->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG,stream.get(),done.get()),"Start display capture"))snapshot_failed(began);
    }
    void snapshot_failed(double began){busy=false;fresh=true;retry_at=seconds()+.1;if(comparing)compared(nullptr,began);}
    bool decode(IStream *stream,std::vector<unsigned char> &rgba) {
        LARGE_INTEGER zero{};stream->Seek(zero,STREAM_SEEK_SET,nullptr);
        IWICBitmapDecoder *d=nullptr;IWICBitmapFrameDecode *f=nullptr;IWICBitmapScaler *s=nullptr;IWICFormatConverter *c=nullptr;
        HRESULT hr=imaging->CreateDecoderFromStream(stream,nullptr,WICDecodeMetadataCacheOnLoad,&d);Com<IWICBitmapDecoder> decoder(d);
        if(SUCCEEDED(hr))hr=d->GetFrame(0,&f);Com<IWICBitmapFrameDecode> frame(f);
        if(SUCCEEDED(hr))hr=imaging->CreateBitmapScaler(&s);Com<IWICBitmapScaler> scaler(s);
        int width=xpkit_view_width(side),height=xpkit_view_height(side);
        if(SUCCEEDED(hr))hr=s->Initialize(f,width,height,WICBitmapInterpolationModeFant);
        if(SUCCEEDED(hr))hr=imaging->CreateFormatConverter(&c);Com<IWICFormatConverter> converter(c);
        if(SUCCEEDED(hr))hr=c->Initialize(s,GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom);
        if(SUCCEEDED(hr)){try{rgba.resize(xpkit_view_bytes(side));}catch(const std::exception &){hr=E_OUTOFMEMORY;}}
        if(SUCCEEDED(hr))hr=c->CopyPixels(nullptr,width*4,(UINT)rgba.size(),rgba.data());
        return okay(hr,"Decode display pixels");
    }
    void tick() {
        if(!loaded||!values.sequence)return;
        double now=seconds();
        if(held>0){if(!busy)alive();return;}
        if(busy||now<retry_at)return;
        bool valid=now-values.sent<1.5;uint32_t page_sequence=0;uint64_t hash=0;std::wstring other;const std::wstring *source=&other;
        if(side>=XPKIT_EFB_VIEW0){tick_efb(valid,now);return;}
        if(side<4){
            // The same values (the simulator is paused) keep the finished picture. Twice a second the page is asked in any case: an
            // airport map may have finished loading meanwhile.
            hash=valid?values.hash:0;
            if(!fresh&&hash==last_hash&&valid==last_valid&&now-applied<.5){alive();return;}
            applied=now;
            static const std::wstring none=wide(values_head+"{\"ok\":false,\"mode\":\"native\"}"+values_tail);
            source=valid?&values.script:&none;
        }else{
            page_sequence=side<6?shared->mfd[side-4].sequence.load():shared->sd.sequence.load();
            if(!page_sequence||(page_sequence&1))return;
            if(!fresh&&page_sequence==last_sequence&&valid==last_valid){alive();return;}
            if(side<6){
                auto copy=std::make_unique<A380XXpKitMfd>();memcpy(copy.get(),&shared->mfd[side-4],sizeof(*copy));
                std::atomic_thread_fence(std::memory_order_acquire);if(shared->mfd[side-4].sequence.load()!=page_sequence)return;
                other=wide("window.__a380xTrial.apply({ok:"+std::string(valid?"true":"false")+"});window.__a380Mfd.apply("+xpkit_mfd_json(*copy).dump()+");true");
            }else{
                uint32_t count=shared->sd.size;if(!count||count>=XPKIT_SD_CAP)return;
                std::string json(shared->sd.json,count);std::atomic_thread_fence(std::memory_order_acquire);
                if(shared->sd.sequence.load()!=page_sequence)return;
                auto payload=valid?XpJson::parse(json):XpJson{{"powered",false},{"page",0},{"vars",XpJson::object()}};
                other=wide("window.__a380Sd.apply("+payload.dump()+");true");
            }
        }
        busy=true;double began=now;
        auto done=callback<ICoreWebView2ExecuteScriptCompletedHandler,HRESULT,LPCWSTR>([this,page_sequence,valid,hash,began](HRESULT hr,LPCWSTR result){
            // WebView2 says S_OK to a script that fails too; its last word is missing then.
            if(!okay(hr,"Apply native display state")||!(result&&(!wcscmp(result,L"true")||!wcscmp(result,L"false")))){refused();return S_OK;}
            bool same=side>=2&&side<4&&!wcscmp(result,L"false")&&valid==last_valid;
            if(side>=2&&side<4){auto &p=shared->nd_profile[side-2];p.apply_count.fetch_add(1);p.apply_ns.fetch_add(uint64_t((seconds()-began)*1e9));if(same&&!watch.direct)p.skipped_count.fetch_add(1);}
            last_sequence=page_sequence;last_valid=valid;last_hash=hash;took_over(same);return S_OK;
        });
        if(!okay(web->ExecuteScript(source->c_str(),done.get()),"Execute display update")){busy=false;retry_at=now+.1;}
    }
    /* The page shows its values. Windows sends a picture of it by itself, else a snapshot is taken, if there is anything new to see. */
    void took_over(bool same){
        busy=false;taken=true;failures=0;
        if(watch.direct){fresh=false;alive();return;}
        if(same&&!fresh){alive();return;}
        busy=true;snapshot(seconds());
    }
    // EFB tablet: apply a new native frame (or a stale notice); the page reports whether it changed. Otherwise it is asked 20 times a
    // second for what moves by itself, which also renews the texture heartbeat (as the MFD/SD views do).
    void tick_efb(bool valid,double now) {
        auto &efb=shared->efb[side-XPKIT_EFB_VIEW0];
        uint32_t sequence=efb.sequence.load(std::memory_order_acquire);std::string source;uint32_t applied_seq=0;
        if(sequence&&!(sequence&1)&&(sequence!=last_sequence||valid!=last_valid)&&efb.size>0&&efb.size<XPKIT_EFB_CAP){
            std::string json(efb.json,efb.size);std::atomic_thread_fence(std::memory_order_acquire);
            if(efb.sequence.load()!=sequence)return;
            source="window.__a380Efb.apply("+XpJson::parse(json).dump()+","+(valid?"true":"false")+")";applied_seq=sequence;
        }else{
            if(now-last_idle<.05)return;
            last_idle=now;source="window.__a380Efb.idle()";
        }
        busy=true;
        auto done=callback<ICoreWebView2ExecuteScriptCompletedHandler,HRESULT,LPCWSTR>([this,applied_seq,valid](HRESULT hr,LPCWSTR result){
            if(!okay(hr,"Apply native EFB frame")||!result||!wcscmp(result,L"null")){refused();return S_OK;}
            if(applied_seq){last_sequence=applied_seq;last_valid=valid;}
            took_over(wcscmp(result,L"true")!=0);return S_OK;
        });
        if(!okay(script(source,done.get()),"Execute EFB update")){busy=false;retry_at=now+.1;}
    }
    void configure(ICoreWebView2Controller *value) {
        controller=value;controller->AddRef();controller->get_CoreWebView2(&web);
        ICoreWebView2Controller3 *c3=nullptr;
        if(SUCCEEDED(controller->QueryInterface(__uuidof(ICoreWebView2Controller3),(void**)&c3))){c3->put_ShouldDetectMonitorScaleChanges(FALSE);c3->put_RasterizationScale(xpkit_view_scale(side));c3->Release();}
        controller->put_Bounds(RECT{0,0,xpkit_view_width(side),xpkit_view_height(side)});controller->put_ZoomFactor(1);controller->put_IsVisible(TRUE);
        ICoreWebView2_3 *w3=nullptr;
        if(!okay(web->QueryInterface(__uuidof(ICoreWebView2_3),(void**)&w3),"WebView2 local content API"))return;
        HRESULT hr=w3->SetVirtualHostNameToFolderMapping(L"a380x.invalid",assets.c_str(),COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY_CORS);w3->Release();
        if(!okay(hr,"Map aircraft display assets"))return;
        ICoreWebView2Settings *settings=nullptr;if(SUCCEEDED(web->get_Settings(&settings))){settings->put_IsStatusBarEnabled(FALSE);settings->put_AreDefaultContextMenusEnabled(FALSE);settings->put_AreDevToolsEnabled(FALSE);settings->put_IsZoomControlEnabled(FALSE);settings->put_AreDefaultScriptDialogsEnabled(FALSE);settings->Release();}
        EventRegistrationToken token{};
        auto msg=callback<ICoreWebView2WebMessageReceivedEventHandler,ICoreWebView2*,ICoreWebView2WebMessageReceivedEventArgs*>([this](ICoreWebView2*,auto *args){message(args);return S_OK;});web->add_WebMessageReceived(msg.get(),&token);
        auto nav=callback<ICoreWebView2NavigationStartingEventHandler,ICoreWebView2*,ICoreWebView2NavigationStartingEventArgs*>([](ICoreWebView2*,auto *args){LPWSTR uri=nullptr;args->get_Uri(&uri);args->put_Cancel(!uri||std::wstring(uri).rfind(origin,0)!=0);CoTaskMemFree(uri);return S_OK;});web->add_NavigationStarting(nav.get(),&token);
        auto navigated=callback<ICoreWebView2NavigationCompletedEventHandler,ICoreWebView2*,ICoreWebView2NavigationCompletedEventArgs*>([this](ICoreWebView2*,auto *args){
            BOOL success=FALSE;args->get_IsSuccess(&success);
            if(!success){COREWEBVIEW2_WEB_ERROR_STATUS status;args->get_WebErrorStatus(&status);loaded=false;shared->ready[side].store(0);error("Display "+std::to_string(side)+" navigation failed, WebView2 status "+std::to_string((int)status));}
            return S_OK;
        });web->add_NavigationCompleted(navigated.get(),&token);
        auto popup=callback<ICoreWebView2NewWindowRequestedEventHandler,ICoreWebView2*,ICoreWebView2NewWindowRequestedEventArgs*>([](ICoreWebView2*,auto *args){args->put_Handled(TRUE);return S_OK;});web->add_NewWindowRequested(popup.get(),&token);
        auto permission=callback<ICoreWebView2PermissionRequestedEventHandler,ICoreWebView2*,ICoreWebView2PermissionRequestedEventArgs*>([](ICoreWebView2*,auto *args){args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);return S_OK;});web->add_PermissionRequested(permission.get(),&token);
        auto failure=callback<ICoreWebView2ProcessFailedEventHandler,ICoreWebView2*,ICoreWebView2ProcessFailedEventArgs*>([this](ICoreWebView2*,auto *args){
            COREWEBVIEW2_PROCESS_FAILED_KIND kind=COREWEBVIEW2_PROCESS_FAILED_KIND_UNKNOWN_PROCESS_EXITED;args->get_ProcessFailedKind(&kind);
            // With the browser all displays are gone: the plugin starts this helper again. A page alone is opened again. The others
            // (the graphics process above all) come back by themselves.
            if(kind==COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED){error("The browser of the displays has ended");PostQuitMessage(1);}
            else if(kind==COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED)open_again("its process has ended");
            else error("A process of the browser failed, kind "+std::to_string((int)kind));
            return S_OK;
        });web->add_ProcessFailed(failure.get(),&token);
        web->AddWebResourceRequestedFilter(L"*",COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
        auto resource=callback<ICoreWebView2WebResourceRequestedEventHandler,ICoreWebView2*,ICoreWebView2WebResourceRequestedEventArgs*>([](ICoreWebView2*,auto *args){
            ICoreWebView2WebResourceRequest *r=nullptr;LPWSTR uri=nullptr;args->get_Request(&r);if(r){r->get_Uri(&uri);r->Release();}
            const std::wstring address=uri?uri:L"";CoTaskMemFree(uri);   // data: and blob: are pictures the page holds itself (flyPad charts)
            bool allowed=address.rfind(origin,0)==0||address.rfind(L"data:",0)==0||address.rfind(L"blob:",0)==0;
            if(!allowed){ICoreWebView2WebResourceResponse *response=nullptr;environment->CreateWebResourceResponse(nullptr,403,L"Offline aircraft renderer",L"",&response);if(response){args->put_Response(response);response->Release();}}
            return S_OK;
        });web->add_WebResourceRequested(resource.get(),&token);
        const wchar_t *shim=L"window.webkit={messageHandlers:{a380:{postMessage:data=>window.chrome.webview.postMessage(JSON.stringify(data))}}};";
        auto injected=callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler,HRESULT,LPCWSTR>([this](HRESULT result,LPCWSTR){
            if(!okay(result,"Install native IPC bridge"))return S_OK;
            static const char *pages[XPKIT_VIEWS]={"pfd.html?index=1&duID=0","pfd.html?index=2&duID=3","nd.html?index=1&duID=1","nd.html?index=2&duID=4",
                "mfd.html?index=1&duID=2","mfd.html?index=2&duID=5","sd.html?index=2&duID=5","efb.html?tablet=0","efb.html?tablet=1"};
            address=utf8(origin.c_str())+pages[side];open();return S_OK;
        });okay(web->AddScriptToExecuteOnDocumentCreated(shim,injected.get()),"Add native bridge");
    }
};
double View::comparing_until;
static std::vector<std::unique_ptr<View>> views;
/* What every display is doing: the first thing to read in display-host.log when a screen stays dark or is slow. Pictures: direct+snapshots. */
static void report(const char *when) {
    char clock[16]="";time_t now=time(nullptr);strftime(clock,sizeof(clock),"%H:%M:%S",localtime(&now));
    std::string line=std::string("State ")+clock+when+(seconds()-values.sent<1.5?":":" (simulator paused or loading):");
    for(auto &view:views)line+=(view->side?"; ":" ")+view->state();
    own_log(line,L"ab");
}
static std::wstring quote(const std::wstring &value) {
    std::wstring out=L"\"";unsigned slashes=0;
    for(wchar_t c:value){if(c==L'\\'){++slashes;continue;}out.append(slashes*(c==L'"'?2:1),L'\\');slashes=0;if(c==L'"')out+=L'\\';out+=c;}
    out.append(slashes*2,L'\\');return out+L'"';
}
static void airport(View *view,int request,const std::string &icao) {
    workers.emplace_back([view,request,icao]{
        auto result=std::make_unique<AirportResult>();result->view=view;result->request=request;
        {std::lock_guard<std::mutex> lock(airport_mutex);auto found=airports.find(icao);if(found!=airports.end())result->data=found->second;}
        if(result->data.is_null()){
            HANDLE read=nullptr,write=nullptr;SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};
            if(CreatePipe(&read,&write,&security,0)){
                SetHandleInformation(read,HANDLE_FLAG_INHERIT,0);
                auto exe=plugin+L"\\python\\python.exe";
                auto command=quote(exe)+L" -B "+quote(assets+L"\\airport_worker.py")+L" "+quote(simulator)+L" "+quote(wide(icao));
                STARTUPINFOW start{};start.cb=sizeof(start);start.dwFlags=STARTF_USESTDHANDLES;start.hStdOutput=write;start.hStdError=write;
                PROCESS_INFORMATION child{};
                if(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,nullptr,&start,&child)){
                    CloseHandle(write);write=nullptr;CloseHandle(child.hThread);std::string output;double began=seconds();bool failed=false,ended=false;
                    while(true){DWORD pending=0;
                        if(PeekNamedPipe(read,nullptr,0,nullptr,&pending,nullptr)&&pending){char buffer[8192];DWORD count=0;if(ReadFile(read,buffer,std::min<DWORD>(pending,sizeof(buffer)),&count,nullptr))output.append(buffer,count);}
                        else if(ended)break;   // not before one more look: Python's last words come just before its end
                        else ended=WaitForSingleObject(child.hProcess,10)!=WAIT_TIMEOUT;
                        if(closing||seconds()-began>60||output.size()>16*1024*1024){TerminateProcess(child.hProcess,1);failed=true;break;}
                    }
                    DWORD status=1;GetExitCodeProcess(child.hProcess,&status);CloseHandle(child.hProcess);
                    try{if(failed||status)throw std::runtime_error("Airport reader failed or exceeded its limit");result->data=XpJson::parse(output);
                        if(!result->data.contains("problem")){   // a failure is not kept: DISPLAY AIRPORT reads it once more
                            std::lock_guard<std::mutex> lock(airport_mutex);if(airports.size()>=4)airports.erase(airports.begin());airports[icao]=result->data;}
                    }catch(const std::exception &e){result->problem=e.what();}
                }else result->problem="Bundled airport reader could not start";
                if(write)CloseHandle(write);CloseHandle(read);
            }else result->problem="Airport reader pipe unavailable";
        }
        if(!closing&&PostMessageW(message_window,WM_APP+1,0,(LPARAM)result.get()))result.release();
    });
}
static LRESULT CALLBACK window_proc(HWND window,UINT msg,WPARAM w,LPARAM l) {
    if(msg==WM_APP+1){std::unique_ptr<AirportResult> r((AirportResult*)l);
        if(r->view->web)r->view->script("window.__a380Nd.airportResult("+std::to_string(r->request)+","+(r->problem.empty()?std::string("null"):XpJson(r->problem).dump())+","+r->data.dump()+");true");return 0;
    }
    return DefWindowProcW(window,msg,w,l);
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int) {
    int argc=0;LPWSTR *argv=CommandLineToArgvW(GetCommandLineW(),&argc);if(!argv||argc!=5)return 2;
    assets=argv[2];simulator=argv[3];plugin=assets.substr(0,assets.find_last_of(L"/\\"));
    own_log_start();
    if(const wchar_t *card=_wgetenv(XPKIT_CARD_ENV))if(xpkit_card_read(card,wanted_card))wanted_text=card;
    parent_process=OpenProcess(SYNCHRONIZE,FALSE,wcstoul(argv[4],nullptr,10));
    HANDLE mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,argv[1]);mapping_name=argv[1];LocalFree(argv);
    if(!mapping||!parent_process)return 3;
    shared=(A380XXpKitShared*)MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(*shared));
    if(!shared||shared->magic!=XPKIT_MAGIC||shared->version!=XPKIT_VERSION)return 4;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    if(!okay(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED),"COM initialization"))return 5;
    if(!okay(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&imaging)),"Windows image decoder"))return 6;
    WNDCLASSW klass{};klass.lpfnWndProc=window_proc;klass.hInstance=instance;klass.lpszClassName=L"A380XOfflineDisplays";RegisterClassW(&klass);
    message_window=CreateWindowExW(0,klass.lpszClassName,L"A380X display IPC",0,0,0,0,0,HWND_MESSAGE,nullptr,instance,nullptr);
    PWSTR local=nullptr;if(FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData,0,nullptr,&local)))return 7;
    std::wstring cache=std::wstring(local)+L"\\A380XDisplayHost";CoTaskMemFree(local);CreateDirectoryW(cache.c_str(),nullptr);
    cache+=L"\\session-"+std::to_wstring(GetCurrentProcessId());
    HMODULE loader=LoadLibraryExW((plugin+L"\\WebView2Loader.dll").c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    using Create=HRESULT(STDMETHODCALLTYPE*)(PCWSTR,PCWSTR,ICoreWebView2EnvironmentOptions*,ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);
    auto create=loader?(Create)GetProcAddress(loader,"CreateCoreWebView2EnvironmentWithOptions"):nullptr;
    if(!create){error("WebView2Loader.dll missing; reinstall the complete Windows plugin package");return 8;}
    auto ready=callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,HRESULT,ICoreWebView2Environment*>([instance](HRESULT hr,ICoreWebView2Environment *env){
        if(!okay(hr,"WebView2 initialization (install Microsoft Evergreen Runtime)")){PostQuitMessage(9);return S_OK;}
        environment=env;environment->AddRef();
        for(int i=0;i<XPKIT_VIEWS;++i){auto view=std::make_unique<View>(i);View *raw=view.get();
            view->window=CreateWindowExW(WS_EX_TOOLWINDOW|WS_EX_NOACTIVATE,L"A380XOfflineDisplays",L"A380X avionics",WS_POPUP,-20000-i*2000,-20000,xpkit_view_width(i),xpkit_view_height(i),nullptr,nullptr,instance,nullptr);
            ShowWindow(view->window,SW_SHOWNOACTIVATE);views.push_back(std::move(view));
            auto done=callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,HRESULT,ICoreWebView2Controller*>([raw](HRESULT status,ICoreWebView2Controller *controller){if(okay(status,"Create WebView2 display"))raw->configure(controller);return S_OK;});
            okay(environment->CreateCoreWebView2Controller(raw->window,done.get()),"Create display controller");
        }return S_OK;
    });
    Com<ICoreWebView2EnvironmentOptions> options(new Options());
    if(!okay(create(nullptr,cache.c_str(),options.get(),ready.get()),"Locate WebView2 Evergreen Runtime"))return 9;
    if(_wgetenv(L"A380X_XPKIT_PNG_CAPTURE")){no_direct="asked for with A380X_XPKIT_PNG_CAPTURE";own_log("Pictures: snapshots, "+std::string(no_direct)+" ("+pc_text(nullptr)+")",L"ab");}
    if(_wgetenv(L"A380X_XPKIT_NO_SHARING")){no_sharing=true;own_log("Pictures: through main memory, asked for with A380X_XPKIT_NO_SHARING",L"ab");}
    timeBeginPeriod(1);
    /* Wake for the browser's messages at once and every 2 ms for a new simulator state and new pictures. */
    MSG msg{};bool quit=false;double report_at=seconds()+30;
    while(!quit){
        MsgWaitForMultipleObjectsEx(0,nullptr,2,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        for(int i=0;i<64&&PeekMessageW(&msg,nullptr,0,0,PM_REMOVE);++i){if(msg.message==WM_QUIT){quit=true;break;}TranslateMessage(&msg);DispatchMessageW(&msg);}
        if(quit)break;
        if(WaitForSingleObject(parent_process,0)!=WAIT_TIMEOUT||shared->state_seq.load()==UINT32_MAX)break;
        try{read_values();}catch(const std::exception &e){error(e.what());}
        if(d3d&&FAILED(d3d->GetDeviceRemovedReason())){   /* the driver was updated or has crashed: everything made with the device is dead */
            for(auto &view:views){view->capture_failed("the graphics driver started again");view->unshare();}
            capture_close();
        }
        for(auto &view:views){
            try{view->watch_capture();}catch(const std::exception &e){error(e.what());view->capture_failed("direct pictures failed");}
            try{view->tick();}catch(const std::exception &e){error(e.what());view->busy=false;view->retry_at=seconds()+.1;}
        }
        if(seconds()>=report_at){report("");report_at=seconds()+300;}
    }
    report(", end");
    closing=true;for(auto &worker:workers)if(worker.joinable())worker.join();
    for(int i=0;i<XPKIT_VIEWS;++i)shared->ready[i].store(0);
    views.clear();   /* the captures go before their device */
    capture_close();
    if(environment)environment->Release();imaging->Release();CoUninitialize();
    UnmapViewOfFile(shared);CloseHandle(mapping);CloseHandle(parent_process);FreeLibrary(loader);timeEndPeriod(1);return quit?(int)msg.wParam:0;
}
