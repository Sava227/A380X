/* SPDX-License-Identifier: GPL-3.0-or-later
 * Aircraft-local Windows WebView2 renderer. Native C still owns all avionics,
 * commands, keyboard capture and flight-plan validation. No localhost server.
 *
 * Pictures: each display window has a Windows.Graphics.Capture session (GPU texture -> staging copy ->
 * RGBA in the shared memory), polled from the main loop. CapturePreview PNG snapshots (about 5 pictures a
 * second, the former only path) remain the fallback when that API is missing or delivers nothing.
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
#include <dxgi.h>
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
#include "a380x_xpkit_wire.hpp"
#include "a380x_xpkit_pace.hpp"

static A380XXpKitShared *shared;
static ICoreWebView2Environment *environment;
static IWICImagingFactory *imaging;
static HANDLE parent_process;
static HWND message_window;
static std::wstring assets,simulator,plugin;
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
static void error(const std::string &text) {
    if(shared){snprintf(shared->error,sizeof(shared->error),"%s",text.c_str());shared->errors.fetch_add(1);}
    static std::mutex log_mutex;static std::string last_error;
    std::lock_guard<std::mutex> lock(log_mutex);
    if(text==last_error)return;
    last_error=text;
    std::wstring log=plugin+L"\\display-host.log";
    FILE *file=_wfopen(log.c_str(),L"ab");if(file){fprintf(file,"A380X Windows display: %s\n",text.c_str());fclose(file);}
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
struct Options final:ICoreWebView2EnvironmentOptions {
    std::atomic<ULONG> refs{1};
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void **out)override{
        if(!out)return E_POINTER;*out=nullptr;
        if(IsEqualIID(id,IID_IUnknown)||IsEqualIID(id,__uuidof(ICoreWebView2EnvironmentOptions))){*out=this;AddRef();return S_OK;}return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef()override{return ++refs;}
    ULONG STDMETHODCALLTYPE Release()override{ULONG n=--refs;if(!n)delete this;return n;}
    HRESULT text(LPCWSTR source,LPWSTR *out){if(!out)return E_POINTER;size_t n=(wcslen(source)+1)*sizeof(wchar_t);*out=(LPWSTR)CoTaskMemAlloc(n);if(!*out)return E_OUTOFMEMORY;memcpy(*out,source,n);return S_OK;}
    HRESULT STDMETHODCALLTYPE get_AdditionalBrowserArguments(LPWSTR *out)override{return text(L"--disable-background-timer-throttling --disable-renderer-backgrounding --disable-backgrounding-occluded-windows --disable-features=CalculateNativeWinOcclusion",out);}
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
static bool force_png;
static ID3D11Device *d3d;static ID3D11DeviceContext *d3d_context;static wdx::Direct3D11::IDirect3DDevice *winrt_device;
static wgc::IDirect3D11CaptureFramePoolStatics2 *pool_factory;static IGraphicsCaptureItemInterop *item_factory;
template<class T>static HRESULT factory(const wchar_t *name,REFIID iid,T **out){
    HSTRING text=nullptr;HRESULT hr=WindowsCreateString(name,(UINT32)wcslen(name),&text);
    if(SUCCEEDED(hr))hr=RoGetActivationFactory(text,iid,(void**)out);
    if(text)WindowsDeleteString(text);return hr;
}
/* One device for all displays (everything runs on this thread). False: PNG snapshots only. */
static bool capture_setup(){
    if(force_png)return false;if(pool_factory)return true;
    wgc::IGraphicsCaptureSessionStatics *statics=nullptr;boolean supported=false;
    if(FAILED(factory(L"Windows.Graphics.Capture.GraphicsCaptureSession",__uuidof(wgc::IGraphicsCaptureSessionStatics),&statics))||
       FAILED(statics->IsSupported(&supported))||!supported){if(statics)statics->Release();return false;}
    statics->Release();
    D3D_FEATURE_LEVEL level;
    if(!okay(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,D3D11_SDK_VERSION,&d3d,&level,&d3d_context),"D3D11CreateDevice"))return false;
    IDXGIDevice *dxgi=nullptr;IInspectable *inspectable=nullptr;
    if(!okay(d3d->QueryInterface(__uuidof(IDXGIDevice),(void**)&dxgi),"DXGI device"))return false;
    dxgi->SetGPUThreadPriority(7);   /* the copy is tiny, but behind a simulator that fills the GPU it would wait a frame */
    HRESULT hr=CreateDirect3D11DeviceFromDXGIDevice(dxgi,&inspectable);dxgi->Release();
    if(!okay(hr,"CreateDirect3D11DeviceFromDXGIDevice"))return false;
    hr=inspectable->QueryInterface(__uuidof(wdx::Direct3D11::IDirect3DDevice),(void**)&winrt_device);inspectable->Release();
    if(!okay(hr,"WinRT Direct3D device"))return false;
    IActivationFactory *items=nullptr;
    if(!okay(factory(L"Windows.Graphics.Capture.GraphicsCaptureItem",__uuidof(IActivationFactory),&items),"Capture item factory"))return false;
    hr=items->QueryInterface(__uuidof(IGraphicsCaptureItemInterop),(void**)&item_factory);items->Release();
    if(!okay(hr,"Capture item interop"))return false;
    return okay(factory(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool",__uuidof(wgc::IDirect3D11CaptureFramePoolStatics2),&pool_factory),"Capture frame pool factory");
}
static void close_winrt(IUnknown *object){
    if(!object)return;ABI::Windows::Foundation::IClosable *c=nullptr;
    if(SUCCEEDED(object->QueryInterface(__uuidof(ABI::Windows::Foundation::IClosable),(void**)&c))){c->Close();c->Release();}
    object->Release();
}
/* One display window's capture: the newest frame is copied to a staging texture, read back on a later poll. */
struct Capture {
    int width,height;wgc::IGraphicsCaptureItem *item=nullptr;wgc::IDirect3D11CaptureFramePool *pool=nullptr;
    wgc::IGraphicsCaptureSession *session=nullptr;ID3D11Texture2D *staging=nullptr;bool pending=false;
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
        return okay(session->StartCapture(),"Start display capture session");
    }
    /* 1: rgba filled, 0: nothing new, -1: failed. */
    int poll(unsigned char *rgba){
        int got=0;
        if(pending){
            D3D11_MAPPED_SUBRESOURCE m{};HRESULT hr=d3d_context->Map(staging,0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
            if(hr==DXGI_ERROR_WAS_STILL_DRAWING)return 0;
            if(!okay(hr,"Read display picture"))return -1;
            /* BGRA rows (the GPU's order) -> RGBA, opaque */
            const size_t pairs=size_t(width)/2;uint64_t *o=(uint64_t*)rgba;
            for(int y=0;y<height;++y){const uint64_t *i=(const uint64_t*)((const unsigned char*)m.pData+size_t(y)*m.RowPitch);
                for(size_t k=0;k<pairs;++k){uint64_t p=i[k];*o++=(p&0x0000ff000000ff00ull)|((p>>16)&0x000000ff000000ffull)|((p<<16)&0x00ff000000ff0000ull)|0xff000000ff000000ull;}}
            d3d_context->Unmap(staging,0);pending=false;got=1;
        }
        wgc::IDirect3D11CaptureFrame *frame=nullptr,*next=nullptr;
        while(SUCCEEDED(pool->TryGetNextFrame(&next))&&next){if(frame)close_winrt(frame);frame=next;next=nullptr;}   /* only the newest */
        if(!frame)return got;
        int result=got;ABI::Windows::Graphics::SizeInt32 size{};frame->get_ContentSize(&size);
        wdx::Direct3D11::IDirect3DSurface *surface=nullptr;IDirect3DDxgiInterfaceAccess *access=nullptr;ID3D11Texture2D *texture=nullptr;
        if(size.Width!=width||size.Height!=height){error("Display window changed its size");result=-1;}
        else if(SUCCEEDED(frame->get_Surface(&surface))&&SUCCEEDED(surface->QueryInterface(iid_dxgi_access,(void**)&access))&&
                SUCCEEDED(access->GetInterface(__uuidof(ID3D11Texture2D),(void**)&texture))){d3d_context->CopyResource(staging,texture);pending=true;}
        else{error("Display capture frame has no texture");result=-1;}
        if(texture)texture->Release();if(access)access->Release();if(surface)surface->Release();close_winrt(frame);
        return result;
    }
};

struct View;
struct AirportResult{View *view;int request;XpJson data;std::string problem;};
static void airport(View *view,int request,const std::string &icao);
struct View {
    int side;HWND window=nullptr;ICoreWebView2Controller *controller=nullptr;ICoreWebView2 *web=nullptr;
    bool loaded=false,busy=false,last_valid=false;uint32_t last_sequence=0;
    std::vector<unsigned char> bitmap;
    /* direct capture; png: the CapturePreview fallback for good */
    std::unique_ptr<Capture> grab;bool png=false,applied=false;uint32_t shown_state=0;int applied_count=0,frames=0;
    double capture_since=0,last_frame=0,last_check=0,last_idle=0;
    /* PFD/ND: captured pictures wait here; pacer hands one over at each new simulator frame. */
    XpkitPace pace;std::thread pacer;std::mutex handing;
    void alive(){shared->frame_time[side]=seconds();}
    bool has_frame(){return shared->frame_seq[side].load()!=0;}
    /* The number changes only when the picture is complete and is never odd: the Windows plugin keeps the copy it took. */
    void publish(const unsigned char *rgba,double began){
        std::lock_guard<std::mutex> lock(handing);
        auto seq=shared->frame_seq[side].load()&~1u;
        memcpy(xpkit_view_pixels(shared,side),rgba,xpkit_view_bytes(side));
        shared->surface_front[side].store(XPKIT_SURFACE_PIXELS,std::memory_order_release);shared->frame_time[side]=seconds();
        shared->frame_seq[side].store(seq+2,std::memory_order_release);
        if(side>=2&&side<4){auto &p=shared->nd_profile[side-2];p.snapshot_count.fetch_add(1);p.snapshot_ns.fetch_add(uint64_t((seconds()-began)*1e9));}
    }
    void run_pacer(){
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_ABOVE_NORMAL);
        while(!closing){
            Sleep(1);unsigned state=shared->state_seq.load(std::memory_order_acquire);if(state==UINT32_MAX)return;
            if(!pace.due(state,seconds()))continue;
            auto ready=pace.take();if(!ready.pixels)continue;
            publish(ready.pixels.get(),ready.began);pace.give_back(std::move(ready.pixels));
        }
    }
    void use_png(){grab.reset();png=true;}
    void start_capture(){
        capture_since=seconds();applied_count=0;frames=0;
        if(!capture_setup()){use_png();return;}
        grab=std::make_unique<Capture>(xpkit_view_width(side),xpkit_view_height(side));
        if(!grab->start(window)){error("Display "+std::to_string(side)+": direct capture unavailable, PNG snapshots in use");use_png();}
    }
    /* After the page took new values: direct capture sends a picture only when the page changes. */
    void after_apply(){
        ++applied_count;applied=true;if(has_frame())alive();
        double now=seconds();
        if(!grab){start_capture();return;}
        if(frames==0&&now-capture_since>3.0&&applied_count>20){error("Display "+std::to_string(side)+": direct capture delivers no picture, PNG snapshots in use");use_png();return;}
        /* No picture for a while: nothing changed, or Windows stopped sending. A snapshot keeps it current; restart the session. */
        if(frames>0&&now-last_frame>(side<4?2.0:5.0)&&now-last_check>(side<4?10.0:60.0)){last_check=now;grab.reset();busy=true;capture(last_sequence,last_valid,now);}
    }
    void poll_capture(){
        if(!grab)return;
        double began=seconds();XpkitPace::Picture picture;if(side<4)picture=pace.buffer();
        int r=grab->poll(side<4?picture.get():bitmap.data());
        if(r<0){error("Display "+std::to_string(side)+": direct capture failed, PNG snapshots in use");use_png();return;}
        if(r>0){++frames;last_frame=seconds();if(side<4){pace.add(std::move(picture),began);return;}publish(bitmap.data(),began);}
        if(picture)pace.give_back(std::move(picture));
    }
    explicit View(int i):side(i),bitmap(xpkit_view_bytes(i)),pace(xpkit_view_bytes(i)){
        if(side<4){pacer=std::thread([this]{run_pacer();});}
    }
    ~View(){if(pacer.joinable())pacer.join();grab.reset();if(controller){controller->Close();controller->Release();}if(web)web->Release();if(window)DestroyWindow(window);}
    HRESULT script(const std::string &source,ICoreWebView2ExecuteScriptCompletedHandler *done=nullptr){return web->ExecuteScript(wide(source).c_str(),done);}
    void message(ICoreWebView2WebMessageReceivedEventArgs *args) {
        LPWSTR source=nullptr,text=nullptr;args->get_Source(&source);
        bool trusted=source&&std::wstring(source).rfind(origin,0)==0;CoTaskMemFree(source);
        if(!trusted||FAILED(args->TryGetWebMessageAsString(&text)))return;
        std::string value=utf8(text);CoTaskMemFree(text);if(value.size()>65536)return;
        XpJson data=XpJson::parse(value);std::string type=data.value("type","");
        if(type=="a380x-loaded"){loaded=data.value("ok",false);shared->ready[side].store(loaded);}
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
    void capture(uint32_t page_sequence,bool valid,double began) {
        IStream *raw=nullptr;if(!okay(CreateStreamOnHGlobal(nullptr,TRUE,&raw),"Create capture stream")){busy=false;return;}
        // Both the callback and this call own a stream reference until capture completes.
        auto stream=std::shared_ptr<IStream>(raw,[](IStream *p){p->Release();});
        auto done=callback<ICoreWebView2CapturePreviewCompletedHandler,HRESULT>([this,stream,page_sequence,valid,began](HRESULT hr){
            if(!okay(hr,"CapturePreview")){busy=false;return S_OK;}
            LARGE_INTEGER zero{};stream->Seek(zero,STREAM_SEEK_SET,nullptr);
            IWICBitmapDecoder *d=nullptr;IWICBitmapFrameDecode *f=nullptr;IWICBitmapScaler *s=nullptr;IWICFormatConverter *c=nullptr;
            hr=imaging->CreateDecoderFromStream(stream.get(),nullptr,WICDecodeMetadataCacheOnLoad,&d);Com<IWICBitmapDecoder> decoder(d);
            if(SUCCEEDED(hr))hr=d->GetFrame(0,&f);Com<IWICBitmapFrameDecode> frame(f);
            if(SUCCEEDED(hr))hr=imaging->CreateBitmapScaler(&s);Com<IWICBitmapScaler> scaler(s);
            int width=xpkit_view_width(side),height=xpkit_view_height(side);size_t bytes=xpkit_view_bytes(side);
            if(SUCCEEDED(hr))hr=s->Initialize(f,width,height,WICBitmapInterpolationModeFant);
            if(SUCCEEDED(hr))hr=imaging->CreateFormatConverter(&c);Com<IWICFormatConverter> converter(c);
            if(SUCCEEDED(hr))hr=c->Initialize(s,GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,0,WICBitmapPaletteTypeCustom);
            if(SUCCEEDED(hr))hr=c->CopyPixels(nullptr,width*4,(UINT)bytes,bitmap.data());
            if(okay(hr,"Decode display pixels")){
                // Protocol v9: Windows frames are always in the pixel arrays (no zero-copy surfaces).
                (void)bytes;publish(bitmap.data(),began);last_frame=seconds();
                last_sequence=page_sequence;last_valid=valid;
            }
            busy=false;return S_OK;
        });
        if(!okay(web->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG,stream.get(),done.get()),"Start display capture"))busy=false;
    }
    void tick() {
        if(!loaded||busy)return;
        auto before=shared->state_seq.load(std::memory_order_acquire);
        if(!before||(before&1)||!shared->state_size||shared->state_size>=XPKIT_JSON_CAP)return;
        double sent=shared->state_time;std::string state(shared->state,shared->state_size);
        std::atomic_thread_fence(std::memory_order_acquire);if(shared->state_seq.load()!=before)return;
        bool valid=seconds()-sent<1.5;uint32_t page_sequence=0;
        if(side>=XPKIT_EFB_VIEW0){tick_efb(valid);return;}
        if(side<4&&!png&&applied&&before==shown_state&&valid==last_valid){if(has_frame())alive();return;}
        if(side>=4){page_sequence=side<6?shared->mfd[side-4].sequence.load():shared->sd.sequence.load();
            if(!page_sequence||(page_sequence&1))return;
            if(page_sequence==last_sequence&&valid==last_valid&&shared->frame_seq[side].load()){
                shared->frame_time[side]=seconds();return;
            }
        }
        std::string source;
        if(side<4){
            auto payload=valid?XpJson::parse(state):XpJson{{"ok",false},{"mode","native"}};
            source="window.__a380xTrial.apply("+payload.dump()+");window.__a380NativeFrame();";
            source+=side>=2?"window.__a380Nd?.needsSnapshot?.()!==false":"true";
        }else if(side<6){
            auto copy=std::make_unique<A380XXpKitMfd>();memcpy(copy.get(),&shared->mfd[side-4],sizeof(*copy));
            std::atomic_thread_fence(std::memory_order_acquire);if(shared->mfd[side-4].sequence.load()!=page_sequence)return;
            source="window.__a380xTrial.apply({ok:"+std::string(valid?"true":"false")+"});window.__a380Mfd.apply("+xpkit_mfd_json(*copy).dump()+");true";
        }else{
            uint32_t count=shared->sd.size;if(!count||count>=XPKIT_SD_CAP)return;
            std::string json(shared->sd.json,count);std::atomic_thread_fence(std::memory_order_acquire);
            if(shared->sd.sequence.load()!=page_sequence)return;
            auto payload=valid?XpJson::parse(json):XpJson{{"powered",false},{"page",0},{"vars",XpJson::object()}};
            source="window.__a380Sd.apply("+payload.dump()+");true";
        }
        busy=true;double began=seconds();
        auto done=callback<ICoreWebView2ExecuteScriptCompletedHandler,HRESULT,LPCWSTR>([this,page_sequence,valid,began,before](HRESULT hr,LPCWSTR result){
            if(!okay(hr,"Apply native display state")){busy=false;return S_OK;}
            if(side>=2&&side<4){auto &p=shared->nd_profile[side-2];p.apply_count.fetch_add(1);p.apply_ns.fetch_add(uint64_t((seconds()-began)*1e9));}
            if(!png){busy=false;shown_state=before;last_sequence=page_sequence;last_valid=valid;after_apply();return S_OK;}
            if(side>=2&&side<4){auto &p=shared->nd_profile[side-2];
                if(result&&wcscmp(result,L"false")==0&&valid==last_valid&&shared->frame_seq[side].load()){
                    shared->frame_time[side]=seconds();p.skipped_count.fetch_add(1);busy=false;return S_OK;
                }
            }
            capture(page_sequence,valid,seconds());return S_OK;
        });
        if(!okay(script(source,done.get()),"Execute display update"))busy=false;
    }
    // EFB tablet: apply a new native frame (or a stale notice) and capture only when the page reports
    // a visual change; otherwise renew the texture heartbeat (as the MFD/SD views do).
    void tick_efb(bool valid) {
        auto &efb=shared->efb[side-XPKIT_EFB_VIEW0];
        uint32_t sequence=efb.sequence.load(std::memory_order_acquire);std::string source;uint32_t applied_seq=0;
        if(sequence&&!(sequence&1)&&(sequence!=last_sequence||valid!=last_valid)&&efb.size>0&&efb.size<XPKIT_EFB_CAP){
            std::string json(efb.json,efb.size);std::atomic_thread_fence(std::memory_order_acquire);
            if(efb.sequence.load()!=sequence)return;
            source="window.__a380Efb.apply("+XpJson::parse(json).dump()+","+(valid?"true":"false")+")";applied_seq=sequence;
        }else{
            double now=seconds();if(!png&&now-last_idle<.05)return;   /* the 2 ms loop: idle at most 20 a second */
            last_idle=now;source="window.__a380Efb.idle()";
        }
        busy=true;
        auto done=callback<ICoreWebView2ExecuteScriptCompletedHandler,HRESULT,LPCWSTR>([this,applied_seq,valid](HRESULT hr,LPCWSTR result){
            if(!okay(hr,"Apply native EFB frame")){busy=false;return S_OK;}
            if(applied_seq){last_sequence=applied_seq;last_valid=valid;}
            if(!png){busy=false;after_apply();return S_OK;}
            if(!(result&&wcscmp(result,L"true")==0)&&shared->frame_seq[side].load()){shared->frame_time[side]=seconds();busy=false;return S_OK;}
            capture(applied_seq?applied_seq:last_sequence,last_valid,seconds());return S_OK;
        });
        if(!okay(script(source,done.get()),"Execute EFB update"))busy=false;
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
        auto failure=callback<ICoreWebView2ProcessFailedEventHandler,ICoreWebView2*,ICoreWebView2ProcessFailedEventArgs*>([this](ICoreWebView2*,auto*){loaded=false;shared->ready[side].store(0);error("WebView2 display process failed");return S_OK;});web->add_ProcessFailed(failure.get(),&token);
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
            const wchar_t *file=side<2?L"pfd.html":side<4?L"nd.html":side<6?L"mfd.html":side<XPKIT_EFB_VIEW0?L"sd.html":L"efb.html";
            const wchar_t *query=side==0?L"?index=1&duID=0":side==1?L"?index=2&duID=3":side==2?L"?index=1&duID=1":side==3?L"?index=2&duID=4":side==4?L"?index=1&duID=2":side<XPKIT_EFB_VIEW0?L"?index=2&duID=5":side==XPKIT_EFB_VIEW0?L"?tablet=0":L"?tablet=1";
            okay(web->Navigate((origin+file+query).c_str()),"Open aircraft display");return S_OK;
        });okay(web->AddScriptToExecuteOnDocumentCreated(shim,injected.get()),"Add native bridge");
    }
};
static std::vector<std::unique_ptr<View>> views;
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
                    CloseHandle(write);write=nullptr;CloseHandle(child.hThread);std::string output;double began=seconds();bool failed=false;
                    while(true){DWORD pending=0;
                        if(PeekNamedPipe(read,nullptr,0,nullptr,&pending,nullptr)&&pending){char buffer[8192];DWORD count=0;if(ReadFile(read,buffer,std::min<DWORD>(pending,sizeof(buffer)),&count,nullptr))output.append(buffer,count);}
                        else if(WaitForSingleObject(child.hProcess,10)!=WAIT_TIMEOUT)break;
                        if(closing||seconds()-began>60||output.size()>16*1024*1024){TerminateProcess(child.hProcess,1);failed=true;break;}
                    }
                    DWORD status=1;GetExitCodeProcess(child.hProcess,&status);CloseHandle(child.hProcess);
                    try{if(failed||status)throw std::runtime_error("Airport reader failed or exceeded its limit");result->data=XpJson::parse(output);
                        std::lock_guard<std::mutex> lock(airport_mutex);if(airports.size()>=4)airports.erase(airports.begin());airports[icao]=result->data;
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
    parent_process=OpenProcess(SYNCHRONIZE,FALSE,wcstoul(argv[4],nullptr,10));
    HANDLE mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,argv[1]);LocalFree(argv);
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
    force_png=_wgetenv(L"A380X_XPKIT_PNG_CAPTURE")!=nullptr;
    timeBeginPeriod(1);
    /* Wake for the browser's messages at once and every 2 ms for a new simulator state and new pictures. */
    MSG msg{};bool quit=false;
    while(!quit){
        MsgWaitForMultipleObjectsEx(0,nullptr,2,QS_ALLINPUT,MWMO_INPUTAVAILABLE);
        for(int i=0;i<64&&PeekMessageW(&msg,nullptr,0,0,PM_REMOVE);++i){if(msg.message==WM_QUIT){quit=true;break;}TranslateMessage(&msg);DispatchMessageW(&msg);}
        if(quit)break;
        if(WaitForSingleObject(parent_process,0)!=WAIT_TIMEOUT||shared->state_seq.load()==UINT32_MAX)break;
        for(auto &view:views)try{view->tick();view->poll_capture();}catch(const std::exception &e){error(e.what());view->busy=false;}
    }
    closing=true;for(auto &worker:workers)if(worker.joinable())worker.join();
    for(int i=0;i<XPKIT_VIEWS;++i)shared->ready[i].store(0);
    views.clear();   /* the captures go before their device */
    if(pool_factory)pool_factory->Release();if(item_factory)item_factory->Release();if(winrt_device)winrt_device->Release();if(d3d_context)d3d_context->Release();if(d3d)d3d->Release();
    if(environment)environment->Release();imaging->Release();CoUninitialize();
    UnmapViewOfFile(shared);CloseHandle(mapping);CloseHandle(parent_process);FreeLibrary(loader);timeEndPeriod(1);return quit?(int)msg.wParam:0;
}
