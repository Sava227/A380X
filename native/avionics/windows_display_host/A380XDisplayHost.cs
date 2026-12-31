/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * A380X Windows display host with direct GPU capture.
 *
 * Drop-in replacement for the helper built from a380x_xpkit_host_win.cpp: same command line, same shared
 * memory (protocol 10 and 11), same pages, same page scripts, same log file. What changed is how a finished
 * page reaches the plugin. Before, every frame of every display went through
 *     CapturePreview -> PNG encoder (browser) -> PNG decoder + scaler (this process, one thread)
 * which took about 25 ms a frame, one display after the other: about 5 frames/s for each of seven displays.
 * Now each display window has a Windows.Graphics.Capture session of its own: a new picture arrives as a GPU
 * texture as soon as the browser has drawn it, is copied to memory and handed over on its own thread.
 * CapturePreview remains as the fallback for Windows versions without that API.
 *
 * Build: see build.ps1 (the C# compiler and the metadata that are part of Windows; no SDK needed).
 */
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Imaging;
using System.Globalization;
using System.IO;
using System.Reflection;
using System.Runtime;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.WindowsRuntime;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;
using Windows.Graphics;
using Windows.Graphics.Capture;
using Windows.Graphics.DirectX;
using Windows.Graphics.DirectX.Direct3D11;

[assembly: AssemblyTitle("A380X display host (direct capture)")]
[assembly: AssemblyVersion("1.0.0.0")]

/* ---- shared memory (a380x_xpkit_shared.h) ---------------------------------------------------------- */
static unsafe class Shm
{
    public const int Views = 9, Efb0 = 7, StateCap = 262144, SdCap = 65536, EfbActions = 32, EfbActionLen = 128;
    public const int StateSeq = 8, StateSize = 12, StateTime = 16, State = 24, Ready = 0x40018, FrameSeq = 0x4003c,
        Errors = 0x40060, FrameTime = 0x40068, ZoomDelta = 0x400b0, NdStatus = 0x400b8, Error = 0x400f8,
        Pixels = 0x402f8, NdPixels = 0xdc02f8, MfdPixels = 0x20202f8, Mfd = 0x3bb02f8, MfdStride = 0x51084,
        Sd = 0x3c52400, NdProfile = 0x3c62408, EfbPixels = 0x3c62488, Efb = 0x475ec88;
    public const int SurfacePixels = 3;
    public static byte* P;
    public static int Version, EfbCap, EfbStride, SurfaceFront, NdBtv;

    public static bool Attach(byte* p)
    {
        P = p;
        if (*(uint*)p != 0x58333830u) return false;
        Version = *(int*)(p + 4);
        if (Version != 10 && Version != 11) return false;
        EfbCap = Version == 10 ? 49152 : 98304;            /* v11: a larger flyPad frame, nothing else moved */
        EfbStride = 8 + EfbCap + 12 + EfbActions * EfbActionLen;
        int surfaceId = Efb + 2 * EfbStride;
        SurfaceFront = surfaceId + Views * 3 * 4 + Views * 4;
        NdBtv = (SurfaceFront + Views * 4 + 7) & ~7;
        return true;
    }
    public static int Load(int offset) { return Interlocked.CompareExchange(ref *(int*)(P + offset), 0, 0); }
    public static void Store(int offset, int value) { Interlocked.Exchange(ref *(int*)(P + offset), value); }
    public static int Width(int v) { return v < 2 ? 1152 : v < Efb0 ? 1344 : 1440; }
    public static int Height(int v) { return v < 2 ? 1536 : v < Efb0 ? 1792 : 1000; }
    public static double Scale(int v) { return v < 2 ? 1.5 : v < Efb0 ? 1.75 : 1.0; }
    public static int Bytes(int v) { return Width(v) * Height(v) * 4; }
    public static byte* Frame(int v)
    {
        return P + (v < 2 ? Pixels + v * Bytes(0) : v < 4 ? NdPixels + (v - 2) * Bytes(2) :
                    v < Efb0 ? MfdPixels + (v - 4) * Bytes(4) : EfbPixels + (v - Efb0) * Bytes(Efb0));
    }
}

/* ---- Win32 ----------------------------------------------------------------------------------------- */
static unsafe class Native
{
    public delegate IntPtr WndProc(IntPtr h, uint m, IntPtr w, IntPtr l);
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    public struct WndClass { public uint style; public WndProc proc; public int a, b; public IntPtr inst, icon, cursor, brush; public string menu, name; }
    [StructLayout(LayoutKind.Sequential)] public struct Msg { public IntPtr h; public uint m; public IntPtr w, l; public uint t; public int x, y, p; }
    [StructLayout(LayoutKind.Sequential)] public struct Rect { public int l, t, r, b; }
    [StructLayout(LayoutKind.Sequential)] public struct Mapped { public byte* data; public int row, depth; }
    [StructLayout(LayoutKind.Sequential)] public struct TexDesc { public int w, h, mips, array, format, samples, quality, usage, bind, cpu, misc; }

    [DllImport("kernel32", CharSet = CharSet.Unicode, SetLastError = true)] public static extern IntPtr OpenFileMappingW(uint access, bool inherit, string name);
    [DllImport("kernel32", SetLastError = true)] public static extern IntPtr MapViewOfFile(IntPtr map, uint access, uint hi, uint lo, UIntPtr size);
    [DllImport("kernel32")] public static extern IntPtr OpenProcess(uint access, bool inherit, uint pid);
    [DllImport("kernel32")] public static extern uint WaitForSingleObject(IntPtr h, uint ms);
    [DllImport("kernel32")] public static extern bool QueryPerformanceCounter(out long v);
    [DllImport("kernel32")] public static extern bool QueryPerformanceFrequency(out long v);
    [DllImport("kernel32", CharSet = CharSet.Unicode)] public static extern IntPtr LoadLibraryExW(string name, IntPtr z, uint flags);
    [DllImport("kernel32", CharSet = CharSet.Ansi)] public static extern IntPtr GetProcAddress(IntPtr m, string name);
    [DllImport("kernel32")] public static extern int MultiByteToWideChar(uint cp, uint flags, byte* s, int n, char* d, int dn);
    [DllImport("msvcrt", CallingConvention = CallingConvention.Cdecl)] public static extern void* memcpy(void* d, void* s, UIntPtr n);
    [DllImport("winmm")] public static extern uint timeBeginPeriod(uint ms);
    [DllImport("user32")] public static extern bool SetProcessDpiAwarenessContext(IntPtr c);
    [DllImport("user32", CharSet = CharSet.Unicode)] public static extern ushort RegisterClassW(ref WndClass c);
    [DllImport("user32", CharSet = CharSet.Unicode)] public static extern IntPtr CreateWindowExW(uint ex, string cls, string name, uint style, int x, int y, int w, int h, IntPtr parent, IntPtr menu, IntPtr inst, IntPtr param);
    [DllImport("user32")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32")] public static extern bool DestroyWindow(IntPtr h);
    [DllImport("user32")] public static extern IntPtr DefWindowProcW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32")] public static extern bool PeekMessageW(out Msg m, IntPtr h, uint a, uint b, uint remove);
    [DllImport("user32")] public static extern bool TranslateMessage(ref Msg m);
    [DllImport("user32")] public static extern IntPtr DispatchMessageW(ref Msg m);
    [DllImport("user32")] public static extern uint MsgWaitForMultipleObjectsEx(uint n, IntPtr* handles, uint ms, uint mask, uint flags);
    [DllImport("ole32")] public static extern int CreateStreamOnHGlobal(IntPtr g, bool free, out IntPtr stream);
    [DllImport("ole32")] public static extern int GetHGlobalFromStream(IntPtr stream, out IntPtr g);
    [DllImport("kernel32")] public static extern IntPtr GlobalLock(IntPtr g);
    [DllImport("kernel32")] public static extern bool GlobalUnlock(IntPtr g);
    [DllImport("kernel32")] public static extern UIntPtr GlobalSize(IntPtr g);
    [DllImport("d3d11")] public static extern int D3D11CreateDevice(IntPtr adapter, int type, IntPtr sw, uint flags, IntPtr levels, uint nl, uint sdk, out IntPtr dev, out int level, out IntPtr ctx);
    [DllImport("d3d11")] public static extern int CreateDirect3D11DeviceFromDXGIDevice(IntPtr dxgi, out IntPtr inspectable);

    static readonly double frequency = Freq();
    static double Freq() { long f; QueryPerformanceFrequency(out f); return f; }
    /* The plugin's clock: performance counter in seconds. */
    public static double Now() { long c; QueryPerformanceCounter(out c); return c / frequency; }
}

/* ---- COM by vtable slot: slots and IDs are those of the official WebView2.h -------------------------- */
static unsafe class Com
{
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int F0(IntPtr t);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FP(IntPtr t, IntPtr a);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FI(IntPtr t, int a);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FD(IntPtr t, double a);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FO(IntPtr t, out IntPtr a);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FOI(IntPtr t, out int a);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FPP(IntPtr t, IntPtr a, IntPtr b);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FIP(IntPtr t, int a, IntPtr b);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FIPP(IntPtr t, int a, IntPtr b, IntPtr c);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FS(IntPtr t, [MarshalAs(UnmanagedType.LPWStr)] string a);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FSI(IntPtr t, [MarshalAs(UnmanagedType.LPWStr)] string a, int b);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FSP(IntPtr t, [MarshalAs(UnmanagedType.LPWStr)] string a, IntPtr b);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FSSI(IntPtr t, [MarshalAs(UnmanagedType.LPWStr)] string a, [MarshalAs(UnmanagedType.LPWStr)] string b, int c);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FEvent(IntPtr t, IntPtr handler, out long token);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FQI(IntPtr t, ref Guid id, out IntPtr o);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FRect(IntPtr t, ref Native.Rect r);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FResponse(IntPtr t, IntPtr stream, int code, [MarshalAs(UnmanagedType.LPWStr)] string reason, [MarshalAs(UnmanagedType.LPWStr)] string headers, out IntPtr response);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FTex(IntPtr t, ref Native.TexDesc d, IntPtr init, out IntPtr tex);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate void FCopy(IntPtr t, IntPtr dst, IntPtr src);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FMap(IntPtr t, IntPtr res, int sub, int type, int flags, out Native.Mapped m);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate void FUnmap(IntPtr t, IntPtr res, int sub);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)] public delegate int FCreate([MarshalAs(UnmanagedType.LPWStr)] string folder, [MarshalAs(UnmanagedType.LPWStr)] string data, IntPtr options, IntPtr handler);

    /* A cast delegate is cached per method address: the event handlers run often. */
    static readonly Dictionary<long, Delegate> cache = new Dictionary<long, Delegate>();
    public static T Fn<T>(IntPtr o, int slot) where T : class
    {
        IntPtr p = (*(IntPtr**)o)[slot];
        long key = p.ToInt64() * 31 + typeof(T).GetHashCode();
        lock (cache)
        {
            Delegate d;
            if (!cache.TryGetValue(key, out d) || !(d is T))
                cache[key] = d = Marshal.GetDelegateForFunctionPointer(p, typeof(T));
            return (T)(object)d;
        }
    }
    public static void Release(IntPtr o) { if (o != IntPtr.Zero) Marshal.Release(o); }
    public static IntPtr Query(IntPtr o, string id)
    {
        Guid g = new Guid(id); IntPtr r;
        return Marshal.QueryInterface(o, ref g, out r) >= 0 ? r : IntPtr.Zero;
    }
    /* A COM string result: read and freed. */
    public static string Str(IntPtr o, int slot)
    {
        IntPtr s; if (Fn<FO>(o, slot)(o, out s) < 0 || s == IntPtr.Zero) return null;
        string v = Marshal.PtrToStringUni(s); Marshal.FreeCoTaskMem(s); return v;
    }

    /* A COM object implemented here: IUnknown plus the given methods. It lives as long as the process. */
    static readonly List<object> keep = new List<object>();
    public static IntPtr Make(string iid, params Delegate[] methods)
    {
        Guid own = new Guid(iid), unknown = new Guid("00000000-0000-0000-c000-000000000046");
        IntPtr* vt = (IntPtr*)Marshal.AllocHGlobal(IntPtr.Size * (3 + methods.Length));
        IntPtr* self = (IntPtr*)Marshal.AllocHGlobal(IntPtr.Size); *self = (IntPtr)vt;
        FQI qi = delegate(IntPtr t, ref Guid id, out IntPtr o)
        {
            if (id == own || id == unknown) { o = t; return 0; }
            o = IntPtr.Zero; return unchecked((int)0x80004002);
        };
        F0 count = delegate { return 1; };
        vt[0] = Marshal.GetFunctionPointerForDelegate(qi);
        vt[1] = vt[2] = Marshal.GetFunctionPointerForDelegate(count);
        for (int i = 0; i < methods.Length; ++i) vt[3 + i] = Marshal.GetFunctionPointerForDelegate(methods[i]);
        lock (keep) { keep.Add(qi); keep.Add(count); keep.AddRange(methods); }
        return (IntPtr)self;
    }
}

[ComImport, Guid("3628E81B-3CAC-4C60-B7F4-23CE0E0C3356"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface ICaptureItemInterop { IntPtr CreateForWindow(IntPtr window, ref Guid iid); IntPtr CreateForMonitor(IntPtr monitor, ref Guid iid); }
[ComImport, Guid("A9B3D012-3DF2-4EE3-B8D1-8695F457D3C1"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IDxgiAccess { IntPtr GetInterface(ref Guid iid); }

/* ---- direct capture of one display window ----------------------------------------------------------- */
sealed unsafe class Capture
{
    readonly View view; readonly int width, height;
    IntPtr device, context, staging;
    Com.FCopy copy; Com.FMap map; Com.FUnmap unmap;
    IDirect3DDevice winrt; GraphicsCaptureItem item; Direct3D11CaptureFramePool pool; GraphicsCaptureSession session;
    readonly object gate = new object();
    bool closed;
    public volatile int Frames; public volatile bool Failed;

    public Capture(View v) { view = v; width = Shm.Width(v.Side); height = Shm.Height(v.Side); }

    static void Check(int hr, string what) { if (hr < 0) throw new Exception(what + " failed (HRESULT 0x" + hr.ToString("x8") + ")"); }

    [MethodImpl(MethodImplOptions.NoInlining)] public static bool Supported() { return GraphicsCaptureSession.IsSupported(); }
    /* Newer Windows only: a missing member throws when the method is compiled, so each is on its own. */
    [MethodImpl(MethodImplOptions.NoInlining)] void NoBorder() { session.IsBorderRequired = false; }
    [MethodImpl(MethodImplOptions.NoInlining)] void NoCursor() { session.IsCursorCaptureEnabled = false; }
    [MethodImpl(MethodImplOptions.NoInlining)] void FullRate() { session.MinUpdateInterval = TimeSpan.FromMilliseconds(1); }

    public void Start(IntPtr window)
    {
        int level;
        Check(Native.D3D11CreateDevice(IntPtr.Zero, 1, IntPtr.Zero, 0x20, IntPtr.Zero, 0, 7, out device, out level, out context), "D3D11CreateDevice");
        IntPtr dxgi = Com.Query(device, "54ec77fa-1377-44e6-8c32-88fd5f44c84c"), inspectable;
        /* The copy is tiny, but behind a simulator that fills the GPU it would wait for a whole frame. */
        Com.Fn<Com.FI>(dxgi, 10)(dxgi, 7);
        Check(Native.CreateDirect3D11DeviceFromDXGIDevice(dxgi, out inspectable), "CreateDirect3D11DeviceFromDXGIDevice");
        Com.Release(dxgi);
        winrt = (IDirect3DDevice)Marshal.GetObjectForIUnknown(inspectable); Com.Release(inspectable);
        Native.TexDesc d = new Native.TexDesc { w = width, h = height, mips = 1, array = 1, format = 87, samples = 1, usage = 3, cpu = 0x20000 };
        Check(Com.Fn<Com.FTex>(device, 5)(device, ref d, IntPtr.Zero, out staging), "CreateTexture2D");
        copy = Com.Fn<Com.FCopy>(context, 47); map = Com.Fn<Com.FMap>(context, 14); unmap = Com.Fn<Com.FUnmap>(context, 15);

        ICaptureItemInterop interop = (ICaptureItemInterop)WindowsRuntimeMarshal.GetActivationFactory(typeof(GraphicsCaptureItem));
        Guid iid = new Guid("79C3F95B-31F7-4EC2-A464-632EF5D30760");   /* IGraphicsCaptureItem */
        IntPtr raw = interop.CreateForWindow(window, ref iid);
        item = (GraphicsCaptureItem)Marshal.GetObjectForIUnknown(raw); Com.Release(raw);
        if (item.Size.Width != width || item.Size.Height != height)
            throw new Exception("display window is " + item.Size.Width + "x" + item.Size.Height + " instead of " + width + "x" + height);
        pool = Direct3D11CaptureFramePool.CreateFreeThreaded(winrt, DirectXPixelFormat.B8G8R8A8UIntNormalized, 2, item.Size);
        pool.FrameArrived += Arrived;
        session = pool.CreateCaptureSession(item);
        try { NoCursor(); } catch (Exception) { }
        try { NoBorder(); } catch (Exception) { }
        try { FullRate(); } catch (Exception) { }
        session.StartCapture();
    }

    void Arrived(Direct3D11CaptureFramePool sender, object args)
    {
        lock (gate)
        {
            if (closed || Failed) return;
            Direct3D11CaptureFrame frame = null;
            try
            {
                for (Direct3D11CaptureFrame next; (next = sender.TryGetNextFrame()) != null; frame = next)   /* only the newest */
                    if (frame != null) frame.Dispose();
                if (frame == null) return;
                if (frame.ContentSize.Width != width || frame.ContentSize.Height != height) throw new Exception("display window changed its size");
                double began = Native.Now();
                object surface = frame.Surface;
                Guid texture2d = new Guid("6f15aaf2-d208-4e89-9ab4-489535d34f9c");
                IntPtr texture = ((IDxgiAccess)surface).GetInterface(ref texture2d);
                copy(context, staging, texture);
                Com.Release(texture); Marshal.ReleaseComObject(surface);
                Native.Mapped m;
                Check(map(context, staging, 0, 1, 0, out m), "Map");
                try { view.Publish(m.data, m.row, began); }
                finally { unmap(context, staging, 0); }
                Frames++;
            }
            catch (Exception e) { Failed = true; Host.Error("Display " + view.Side + " direct capture: " + e.Message); }
            finally { if (frame != null) frame.Dispose(); }
        }
    }

    public void Close()
    {
        lock (gate)
        {
            if (closed) return; closed = true;
            try { if (session != null) session.Dispose(); if (pool != null) pool.Dispose(); } catch (Exception) { }
        }
    }
}

/* ---- one display ------------------------------------------------------------------------------------- */
sealed unsafe class View
{
    public readonly int Side; readonly int width, height, bytes;
    IntPtr window, controller, web;
    volatile bool loaded; bool busy; bool pngMode;
    /* what the page shows (applied) and what is on its way to it */
    uint shownSequence, sentSequence; bool shownValid, sentValid, applied; double sentAt, lastIdle, captureSince; int appliedCount;
    Capture capture; byte* converted; readonly object publishing = new object(), handing = new object();
    /* PFD and ND: finished pictures wait here, and one is handed over at the start of every simulator frame (Pace). */
    struct Ready { public IntPtr picture; public double began; }
    const int MaxWaiting = 3, Watched = 40;
    readonly Queue<Ready> waiting = new Queue<Ready>(); readonly Stack<IntPtr> spare = new Stack<IntPtr>();
    IntPtr held; int leastLeft = int.MaxValue, frames, skipped, empty;   /* held: handed over, but still the newest (converted) */
    /* watching: is the page working, and is the captured picture the one the page shows? */
    string address; int failures, reloads, restarts; double failedSince, checkedAt; bool checking;
    double lastFrame; volatile int published;
    readonly IntPtr scriptDone, previewDone; IntPtr previewStream; double previewBegan;

    public View(int side)
    {
        Side = side; width = Shm.Width(side); height = Shm.Height(side); bytes = Shm.Bytes(side);
        converted = (byte*)Marshal.AllocHGlobal(bytes);
        scriptDone = Com.Make("49511172-cc67-4bca-9923-137112f4c4cc", new Com.FIP(ScriptDone));
        previewDone = Com.Make("697e05e9-3d8f-45fa-96f4-8ffe1ededaf5", new Com.FI(PreviewDone));
    }

    public void Create(IntPtr environment)
    {
        window = Native.CreateWindowExW(0x08000080, Host.WindowClass, "A380X avionics", 0x80000000u, -20000 - Side * 2000, -20000,
                                        width, height, IntPtr.Zero, IntPtr.Zero, Host.Instance, IntPtr.Zero);
        Native.ShowWindow(window, 4);
        IntPtr done = Com.Make("6c4819f3-c9b7-4260-8127-c9f5bde7f68c", new Com.FIP(delegate(IntPtr t, int hr, IntPtr c)
        {
            return Host.Guard(delegate { if (Host.Okay(hr, "Create WebView2 display")) Configure(c); });
        }));
        Host.Okay(Com.Fn<Com.FPP>(environment, 3)(environment, window, done), "Create display controller");
    }

    void On(int slot, string iid, Action<IntPtr> body)
    {
        IntPtr handler = Com.Make(iid, new Com.FPP(delegate(IntPtr t, IntPtr sender, IntPtr args) { return Host.Guard(delegate { body(args); }); }));
        long token; Com.Fn<Com.FEvent>(web, slot)(web, handler, out token);
    }

    void Configure(IntPtr value)
    {
        controller = value; Marshal.AddRef(controller);
        Com.Fn<Com.FO>(controller, 25)(controller, out web);
        IntPtr c3 = Com.Query(controller, "f9614724-5d2b-41dc-aef7-73d62b51543b");
        if (c3 != IntPtr.Zero)
        {
            Com.Fn<Com.FI>(c3, 31)(c3, 0);                      /* ShouldDetectMonitorScaleChanges */
            Com.Fn<Com.FD>(c3, 29)(c3, Shm.Scale(Side));        /* RasterizationScale */
            Com.Release(c3);
        }
        Native.Rect r = new Native.Rect { r = width, b = height };
        Com.Fn<Com.FRect>(controller, 6)(controller, ref r);
        Com.Fn<Com.FD>(controller, 8)(controller, 1.0);
        Com.Fn<Com.FI>(controller, 4)(controller, 1);
        IntPtr w3 = Com.Query(web, "a0d6df20-3b92-416d-aa0c-437a9c727857");
        if (w3 == IntPtr.Zero) { Host.Error("WebView2 local content API failed"); return; }
        int hr = Com.Fn<Com.FSSI>(w3, 71)(w3, "a380x.invalid", Host.Assets, 2); Com.Release(w3);
        if (!Host.Okay(hr, "Map aircraft display assets")) return;
        IntPtr settings;
        if (Com.Fn<Com.FO>(web, 3)(web, out settings) >= 0)
        {
            foreach (int slot in new[] { 10, 14, 12, 18, 8 }) Com.Fn<Com.FI>(settings, slot)(settings, 0);   /* status bar, menus, dev tools, zoom, dialogs */
            Com.Release(settings);
        }
        On(34, "57213f19-00e6-49fa-8e07-898ea01ecbd2", Message);
        On(7, "9adbe429-f36d-432b-9ddc-f8881fbd76e3", delegate(IntPtr a)
        {
            string uri = Com.Str(a, 3);
            Com.Fn<Com.FI>(a, 8)(a, uri == null || !uri.StartsWith(Host.Origin, StringComparison.Ordinal) ? 1 : 0);
        });
        On(15, "d33a35bf-1c49-4f98-93ab-006e0533fe1c", delegate(IntPtr a)
        {
            int ok, status; Com.Fn<Com.FOI>(a, 3)(a, out ok);
            if (ok != 0) return;
            Com.Fn<Com.FOI>(a, 4)(a, out status); loaded = false; Shm.Store(Shm.Ready + 4 * Side, 0);
            Host.Error("Display " + Side + " navigation failed, WebView2 status " + status);
        });
        On(44, "d4c185fe-c81c-4989-97af-2d3fa7ab5651", delegate(IntPtr a) { Com.Fn<Com.FI>(a, 6)(a, 1); });   /* no new windows */
        On(23, "15e1c6a3-c72a-4df3-91d7-d097fbec6bfd", delegate(IntPtr a) { Com.Fn<Com.FI>(a, 7)(a, 2); });   /* permissions: deny */
        On(25, "79e0aea4-990b-42d9-aa1d-0fcc2e5bc7f1", delegate
        {
            loaded = false; Shm.Store(Shm.Ready + 4 * Side, 0); Host.Error("WebView2 display process failed");
        });
        Com.Fn<Com.FSI>(web, 57)(web, "*", 0);
        On(55, "ab00b74c-15f1-4646-80e8-e76341d25d71", delegate(IntPtr a)
        {
            IntPtr request; string uri = null;
            if (Com.Fn<Com.FO>(a, 3)(a, out request) >= 0 && request != IntPtr.Zero) { uri = Com.Str(request, 3); Com.Release(request); }
            uri = uri ?? "";
            if (uri.StartsWith(Host.Origin, StringComparison.Ordinal) || uri.StartsWith("data:", StringComparison.Ordinal) ||
                uri.StartsWith("blob:", StringComparison.Ordinal)) return;
            IntPtr response; Com.Fn<Com.FResponse>(Host.Environment, 4)(Host.Environment, IntPtr.Zero, 403, "Offline aircraft renderer", "", out response);
            if (response != IntPtr.Zero) { Com.Fn<Com.FP>(a, 5)(a, response); Com.Release(response); }
        });
        const string shim = "window.webkit={messageHandlers:{a380:{postMessage:data=>window.chrome.webview.postMessage(JSON.stringify(data))}}};";
        IntPtr injected = Com.Make("b99369f3-9b11-47b5-bc6f-8e7895fcea17", new Com.FIP(delegate(IntPtr t, int result, IntPtr id)
        {
            return Host.Guard(delegate
            {
                if (!Host.Okay(result, "Install native IPC bridge")) return;
                string file = Side < 2 ? "pfd.html" : Side < 4 ? "nd.html" : Side < 6 ? "mfd.html" : Side < Shm.Efb0 ? "sd.html" : "efb.html";
                string query = new[] { "?index=1&duID=0", "?index=2&duID=3", "?index=1&duID=1", "?index=2&duID=4", "?index=1&duID=2",
                                       "?index=2&duID=5", "?index=2&duID=5", "?tablet=0", "?tablet=1" }[Side];
                address = Host.Origin + file + query;
                Host.Okay(Com.Fn<Com.FS>(web, 5)(web, address), "Open aircraft display");
            });
        }));
        Host.Okay(Com.Fn<Com.FSP>(web, 27)(web, shim, injected), "Add native bridge");
    }

    /* ---- messages of the page ---- */
    static double Number(Dictionary<string, object> d, string k)
    {
        object v; if (!d.TryGetValue(k, out v) || v == null || v is string || v is bool || !(v is IConvertible)) return 0;
        return Convert.ToDouble(v, CultureInfo.InvariantCulture);
    }
    static string Text(Dictionary<string, object> d, string k) { object v; return d.TryGetValue(k, out v) ? v as string ?? "" : ""; }
    static bool Printable(string s) { foreach (char c in s) if (c < 32 || c > 126) return false; return true; }
    static void Ascii(byte* p, int size, string s) { for (int i = 0; i < size; ++i) p[i] = i < s.Length ? (byte)s[i] : (byte)0; }

    void Message(IntPtr args)
    {
        string source = Com.Str(args, 3);
        if (source == null || !source.StartsWith(Host.Origin, StringComparison.Ordinal)) return;
        string text = Com.Str(args, 5); if (text == null || text.Length > 65536) return;
        Dictionary<string, object> data = new JavaScriptSerializer().DeserializeObject(text) as Dictionary<string, object>;
        if (data == null) return;
        string type = Text(data, "type"); object value;
        if (type == "a380x-loaded")
        {
            loaded = data.TryGetValue("ok", out value) && value is bool && (bool)value;
            applied = false; Shm.Store(Shm.Ready + 4 * Side, loaded ? 1 : 0);
        }
        else if (type == "a380x-error") Host.Error(data.ContainsKey("text") ? Text(data, "text") : "Display script error");
        else if (type == "a380x-efb-action" && Side >= Shm.Efb0)
        {
            if (!data.TryGetValue("id", out value) || !(value is int || value is long || value is decimal) || Number(data, "id") < 0) return;
            string action = data.TryGetValue("action", out value) ? value as string : null; if (action == null) return;
            string line = Convert.ToUInt64(data["id"], CultureInfo.InvariantCulture).ToString(CultureInfo.InvariantCulture) + " " + action;
            if (line.Length >= Shm.EfbActionLen || !Printable(line)) return;
            int efb = Shm.Efb + (Side - Shm.Efb0) * Shm.EfbStride, h = efb + 8 + Shm.EfbCap;
            uint head = (uint)Shm.Load(h), tail = (uint)Shm.Load(h + 4);
            if (head - tail >= Shm.EfbActions) { Interlocked.Increment(ref *(int*)(Shm.P + h + 8)); return; }
            Ascii(Shm.P + h + 12 + (head % Shm.EfbActions) * Shm.EfbActionLen, Shm.EfbActionLen, line);
            Shm.Store(h, (int)(head + 1));
        }
        else if (Side >= 2 && Side < 4)
        {
            int n = Side - 2;
            if (type == "a380x-nd-command")
            {
                string action = Text(data, "action");
                Interlocked.Add(ref *(int*)(Shm.P + Shm.ZoomDelta + 4 * n), action == "zoom_in" ? -1 : action == "zoom_out" ? 1 : 0);
            }
            else if (type == "a380x-nd-btv")
            {
                string runway = Text(data, "runway"), exit = Text(data, "exit");
                double lat = Number(data, "lat"), lon = Number(data, "lon"), manual = Number(data, "manual");
                if (runway.Length >= 16 || exit.Length >= 16 || !Printable(runway + exit) || double.IsNaN(lat + lon + manual) || double.IsInfinity(lat + lon + manual)) return;
                int b = Shm.NdBtv + 64 * n; int seq = Shm.Load(b) | 1;
                Shm.Store(b, seq);
                Ascii(Shm.P + b + 4, 16, runway); Ascii(Shm.P + b + 20, 16, exit);
                double* d = (double*)(Shm.P + b + 40); d[0] = lat; d[1] = lon; d[2] = manual;
                Shm.Store(b, seq + 1);
            }
            else if (type == "a380x-nd-status")
            {
                object[] values = data.TryGetValue("values", out value) ? value as object[] : null;
                if (values == null || values.Length != 8) return;
                for (int i = 0; i < 8; ++i) Shm.Store(Shm.NdStatus + 32 * n + 4 * i, unchecked((int)(uint)Convert.ToInt64(values[i], CultureInfo.InvariantCulture)));
            }
            else if (type == "a380x-airport" && data.TryGetValue("id", out value) && value is int)
            {
                string code = Text(data, "icao"); if (code.Length < 2 || code.Length > 16) return;
                foreach (char c in code) if (!(c >= 'A' && c <= 'Z' || c >= '0' && c <= '9' || c == '_' || c == '-')) return;
                Host.Airport(this, (int)value, code);
            }
        }
    }

    public void AirportResult(int request, string problem, string json)
    {
        if (web == IntPtr.Zero) return;
        string script = "window.__a380Nd.airportResult(" + request.ToString(CultureInfo.InvariantCulture) + "," +
                        (problem == null ? "null" : new JavaScriptSerializer().Serialize(problem)) + "," + (json ?? "null") + ");true";
        Com.Fn<Com.FSP>(web, 29)(web, script, IntPtr.Zero);
    }

    /* ---- state -> page ---- */
    void Send(IntPtr script, uint sequence, bool valid)
    {
        busy = true; sentSequence = sequence; sentValid = valid; sentAt = Native.Now();
        if (!Host.Okay(Com.Fn<Com.FPP>(web, 29)(web, script, scriptDone), "Execute display update")) busy = false;
    }
    void Send(string script, uint sequence, bool valid)
    {
        fixed (char* p = script) Send((IntPtr)p, sequence, valid);   /* the browser copies the text before it returns */
    }
    void Alive() { *(double*)(Shm.P + Shm.FrameTime + 8 * Side) = Native.Now(); }
    bool HasFrame { get { return Shm.Load(Shm.FrameSeq + 4 * Side) != 0; } }

    public void Tick(bool valid)
    {
        if (!loaded || busy) return;
        if (Side < 4)
        {
            uint sequence = Host.StateSequence;
            if (applied && sequence == shownSequence && valid == shownValid) { if (!valid && HasFrame) Alive(); return; }
            Send(valid ? Host.StateScript : Host.InvalidScript, sequence, valid);
        }
        else if (Side < 6)
        {
            int at = Shm.Mfd + (Side - 4) * Shm.MfdStride; uint sequence = (uint)Shm.Load(at);
            if (Unchanged(sequence, valid)) return;
            byte* local = Host.Scratch; Native.memcpy(local, Shm.P + at, (UIntPtr)Shm.MfdStride);
            if ((uint)Shm.Load(at) != sequence) return;
            Send("window.__a380xTrial.apply({ok:" + (valid ? "true" : "false") + "});window.__a380Mfd.apply(" + MfdJson.Build(local) + ");true", sequence, valid);
        }
        else if (Side == 6)
        {
            uint sequence = (uint)Shm.Load(Shm.Sd);
            if (Unchanged(sequence, valid)) return;
            string json = valid ? Host.Json(Shm.Sd, Shm.SdCap, sequence) : "{\"powered\":false,\"page\":0,\"vars\":{}}";
            if (json != null) Send("window.__a380Sd.apply(" + json + ");true", sequence, valid);
        }
        else
        {
            int at = Shm.Efb + (Side - Shm.Efb0) * Shm.EfbStride; uint sequence = (uint)Shm.Load(at);
            if (sequence != 0 && (sequence & 1) == 0 && (!applied || sequence != shownSequence || valid != shownValid))
            {
                string json = Host.Json(at, Shm.EfbCap, sequence);
                if (json != null) { Send("window.__a380Efb.apply(" + json + "," + (valid ? "true" : "false") + ")", sequence, valid); return; }
            }
            double now = Native.Now(); if (now - lastIdle < .05) return;
            lastIdle = now; Send("window.__a380Efb.idle()", shownSequence, shownValid);
        }
    }
    bool Unchanged(uint sequence, bool valid)
    {
        if (sequence == 0 || (sequence & 1) != 0) return true;
        if (!applied || sequence != shownSequence || valid != shownValid) return false;
        if (HasFrame) Alive();
        return true;
    }

    int ScriptDone(IntPtr self, int hr, IntPtr result)
    {
        return Host.Guard(delegate
        {
            busy = false;
            if (!Host.Okay(hr, Side >= Shm.Efb0 ? "Apply native EFB frame" : "Apply native display state")) return;
            shownSequence = sentSequence; shownValid = sentValid; applied = true; ++appliedCount;
            double now = Native.Now();
            if (Side >= 2 && Side < 4)
            {
                long* profile = (long*)(Shm.P + Shm.NdProfile + 64 * (Side - 2));
                Interlocked.Increment(ref profile[2]); Interlocked.Add(ref profile[3], (long)((now - sentAt) * 1e9));
            }
            string answer = result == IntPtr.Zero ? "null" : Marshal.PtrToStringUni(result);
            if (answer != "null") failures = 0;
            else
            {
                if (failures++ == 0) { failedSince = now; Host.Error("Display " + Side + ": the page did not take over the values"); }
                if (failures > 30 && now - failedSince > 3.0 && reloads < 3)
                {
                    ++reloads; failures = 0; loaded = false; applied = false; Shm.Store(Shm.Ready + 4 * Side, 0);
                    Host.Error("Display " + Side + ": page loaded again (" + reloads + ")");
                    Host.Okay(Com.Fn<Com.FS>(web, 5)(web, address), "Open aircraft display");
                    return;
                }
            }
            if (pngMode)
            {
                bool unchanged = Side >= Shm.Efb0 ? answer != "true" : Side >= 2 && Side < 4 && answer == "false";
                if (unchanged && HasFrame) Alive(); else Preview();
                return;
            }
            /* The page answered, so its last picture is current: Windows sends a new one only when it changes. */
            if (HasFrame) Alive();
            if (capture == null) StartCapture();
            else if (capture.Failed || capture.Frames == 0 && now - captureSince > 3.0 && appliedCount > 20)
            {
                if (!capture.Failed) Host.Error("Display " + Side + " direct capture delivers no picture");
                UsePng();
            }
            else if (capture.Frames > 0 && !checking && now - lastFrame > (Side < 4 ? 2.0 : 5.0) && now - checkedAt > (Side < 4 ? 10.0 : 60.0) && !Host.Checking)
            {
                /* No new picture for a while: nothing changed, or Windows stopped sending them. One ordinary snapshot tells. */
                checking = Host.Checking = true; checkedAt = now; Preview();
            }
        });
    }

    void StartCapture()
    {
        if (Host.ForcePng) { UsePng(); return; }
        captureSince = Native.Now(); appliedCount = 0;
        try { capture = new Capture(this); capture.Start(window); }
        catch (Exception e) { Host.Error("Display " + Side + " direct capture: " + e.Message); UsePng(); }
    }
    void UsePng()
    {
        if (capture != null) capture.Close();
        pngMode = true; applied = false;
    }

    /* ---- page -> plugin ---- */
    /* BGRA rows (the GPU's order) -> RGBA in the shared memory. Runs on the capture's own thread. */
    public void Publish(byte* source, int pitch, double began)
    {
        bool paced = Side < 4 && !pngMode;
        lock (publishing)
        {
            if (paced)
            {
                while (waiting.Count >= MaxWaiting) { spare.Push(waiting.Dequeue().picture); ++skipped; }
                converted = spare.Count > 0 ? (byte*)spare.Pop() : (byte*)Marshal.AllocHGlobal(bytes);
                if (held != IntPtr.Zero) { spare.Push(held); held = IntPtr.Zero; }
            }
            int pairs = width / 2; ulong* o = (ulong*)converted;
            for (int y = 0; y < height; ++y)
            {
                ulong* i = (ulong*)(source + (long)y * pitch), end = i + pairs;
                while (i < end)
                {
                    ulong p = *i++;
                    *o++ = p & 0x0000ff000000ff00ul | (p >> 16) & 0x000000ff000000fful | (p << 16) & 0x00ff000000ff0000ul | 0xff000000ff000000ul;
                }
            }
            /* The number changes only when the picture is complete, and it is never odd ("being written"): at 60 pictures a
             * second the plugin would meet that moment, or its end, again and again and show nothing new. A copy taken in
             * the middle still has the old number, so the plugin fetches the complete picture in its next frame. */
            lastFrame = Native.Now(); ++published;
            if (paced) { waiting.Enqueue(new Ready { picture = (IntPtr)converted, began = began }); return; }
        }
        HandOver(converted, began);
    }
    void HandOver(byte* picture, double began)
    {
        lock (handing)
        {
            int at = Shm.FrameSeq + 4 * Side; uint sequence = (uint)Shm.Load(at) & ~1u;
            Native.memcpy(Shm.Frame(Side), picture, (UIntPtr)bytes);
            Shm.Store(Shm.SurfaceFront + 4 * Side, Shm.SurfacePixels);
            Alive();
            Shm.Store(at, (int)(sequence + 2));
            if (Side >= 2 && Side < 4)
            {
                long* profile = (long*)(Shm.P + Shm.NdProfile + 64 * (Side - 2));
                Interlocked.Increment(ref profile[0]); Interlocked.Add(ref profile[1], (long)((Native.Now() - began) * 1e9));
            }
        }
    }

    /* The capture follows the monitor's 60 Hz, not the simulator: some simulator frames got two pictures (one was lost) and
     * others none, so a moving map stood still and jumped. The plugin publishes a state at the start of each simulator
     * frame and fetches the pictures about 10 ms later; exactly one waiting picture is handed over in between. */
    public void Pace()
    {
        uint seen = 0; double tick = Native.Now();
        while (true)
        {
            Thread.Sleep(1);
            uint now = (uint)Shm.Load(Shm.StateSeq); if (now == 0xffffffff) return;
            bool frame = (now & 1) == 0 && now != seen, late = !frame && Native.Now() - tick > .1;   /* no simulator frames: do not wait */
            if (!frame && !late) continue;
            if (frame) { seen = now; tick = Native.Now(); }
            Ready next = new Ready();
            lock (publishing)
            {
                if (waiting.Count == 0) { if (frame) { ++empty; leastLeft = 0; } }
                else
                {
                    next = waiting.Dequeue();
                    /* one that was waiting at every one of the last frames is only delay */
                    leastLeft = Math.Min(leastLeft, waiting.Count);
                    bool drop = frames >= Watched && leastLeft > 0;
                    while (waiting.Count > 0 && (late || drop)) { spare.Push(next.picture); next = waiting.Dequeue(); ++skipped; drop = false; }
                }
                if (++frames > Watched) { frames = 0; leastLeft = int.MaxValue; }
            }
            if (next.picture == IntPtr.Zero) continue;
            try { HandOver((byte*)next.picture, next.began); }
            finally { lock (publishing) if ((byte*)next.picture != converted) spare.Push(next.picture); else held = next.picture; }
        }
    }

    /* Fallback: the former way, a PNG of the page. */
    void Preview()
    {
        if (!Host.Okay(Native.CreateStreamOnHGlobal(IntPtr.Zero, true, out previewStream), "Create capture stream")) return;
        busy = true; previewBegan = Native.Now();
        if (!Host.Okay(Com.Fn<Com.FIPP>(web, 30)(web, 0, previewStream, previewDone), "Start display capture"))
        { busy = false; Com.Release(previewStream); previewStream = IntPtr.Zero; }
    }
    int PreviewDone(IntPtr self, int hr)
    {
        return Host.Guard(delegate
        {
            busy = false; IntPtr stream = previewStream; previewStream = IntPtr.Zero;
            bool check = checking; byte[] copy = null;
            try
            {
                if (!Host.Okay(hr, "CapturePreview")) return;
                IntPtr global; if (Native.GetHGlobalFromStream(stream, out global) < 0) return;
                byte* p = (byte*)Native.GlobalLock(global);
                try
                {
                    long size = (long)Native.GlobalSize(global);
                    if (check) { copy = new byte[size]; Marshal.Copy((IntPtr)p, copy, 0, copy.Length); return; }
                    using (UnmanagedMemoryStream s = new UnmanagedMemoryStream(p, size))
                    using (Bitmap png = new Bitmap(s))
                    using (Bitmap b = png.Width == width && png.Height == height ? (Bitmap)png.Clone() : new Bitmap(png, width, height))
                    {
                        BitmapData d = b.LockBits(new Rectangle(0, 0, width, height), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
                        try { Publish((byte*)d.Scan0, d.Stride, previewBegan); } finally { b.UnlockBits(d); }
                    }
                }
                finally { Native.GlobalUnlock(global); }
            }
            finally
            {
                Com.Release(stream);
                if (check && copy == null) checking = Host.Checking = false;
                else if (check) { double seen = previewBegan; ThreadPool.QueueUserWorkItem(delegate { Compare(copy, seen); }); }
            }
        });
    }
    /* Off the display thread: does the snapshot differ from the last captured picture? Then the capture is stuck. */
    void Compare(byte[] image, double began)
    {
        try
        {
            using (MemoryStream s = new MemoryStream(image))
            using (Bitmap png = new Bitmap(s))
            using (Bitmap b = png.Width == width && png.Height == height ? (Bitmap)png.Clone() : new Bitmap(png, width, height))
            {
                BitmapData d = b.LockBits(new Rectangle(0, 0, width, height), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
                try
                {
                    int different;
                    lock (publishing)
                    {
                        if (lastFrame > began) return;   /* a new picture came meanwhile: it works */
                        different = Different((byte*)d.Scan0, d.Stride);
                    }
                    if (different < 8) return;           /* the same picture */
                    Publish((byte*)d.Scan0, d.Stride, began);
                }
                finally { b.UnlockBits(d); }
            }
            ++restarts; Host.Error("Display " + Side + ": the captured picture was out of date, capture started again (" + restarts + ")");
            Host.Post(delegate
            {
                if (capture != null) capture.Close();
                capture = null; if (restarts >= 3) UsePng(); else applied = false;
            });
        }
        catch (Exception e) { Host.Error("Display " + Side + " picture check: " + e.Message); }
        finally { checking = Host.Checking = false; }
    }
    /* Squares of 16 x 16 pixels whose mean brightness differs: the snapshot is scaled a little, single edges say nothing. */
    int Different(byte* image, int stride)
    {
        int n = 0;
        for (int y = 0; y + 16 <= height; y += 16)
            for (int x = 0; x + 16 <= width; x += 16)
            {
                int sum = 0;
                for (int j = 0; j < 16; j += 2)
                {
                    byte* a = image + (long)(y + j) * stride + x * 4, c = converted + (long)(y + j) * width * 4 + x * 4;
                    for (int i = 0; i < 16; i += 2, a += 8, c += 8) sum += a[0] + a[1] + a[2] - c[0] - c[1] - c[2];
                }
                if (Math.Abs(sum) > 64 * 3 * 20) ++n;
            }
        return n;
    }
    /* One entry of the state line in display-host.log. */
    public string State()
    {
        int lit = 0; lock (publishing) for (int i = 0; i < bytes; i += 4 * 97) if (converted[i] + converted[i + 1] + converted[i + 2] > 60) ++lit;
        string s = new[] { "PFD-L", "PFD-R", "ND-L", "ND-R", "MFD-L", "MFD-R", "SD", "EFB-L", "EFB-R" }[Side] + (loaded ? "" : " NOT LOADED") + (pngMode ? " png" : "") +
                   " " + published + " pictures" + (Side < 4 ? " (" + skipped + " skipped, " + empty + " frames without)" : "") + ", " + (lit * 97L * 400 / bytes) + " % lit";
        if (Side >= 2 && Side < 4)
        {
            long* profile = (long*)(Shm.P + Shm.NdProfile + 64 * (Side - 2));
            s += " (plugin fetched " + profile[5] + ", drew " + profile[7] + ")";
        }
        return s;
    }

    public void Close()
    {
        loaded = false; Shm.Store(Shm.Ready + 4 * Side, 0);
        if (capture != null) capture.Close();
        if (controller != IntPtr.Zero) { Com.Fn<Com.F0>(controller, 24)(controller); }
        if (window != IntPtr.Zero) Native.DestroyWindow(window);
    }
}

/* ---- the MFD display list as the page's JSON (a380x_xpkit_wire.hpp) ------------------------------------ */
static unsafe class MfdJson
{
    static readonly int[] colors = { 0x000000, 0xffffff, 0x00ffff, 0x00ff00, 0xe68000, 0xffff00, 0xff94ff, 0xc4c6cf, 0x868a9c, 0x272525, 0x0c66f7,
        0xff0000, 0x4f5467, 0x222222, 0x3c3c3c, 0xff9601, 0x717070, 0xd3d3d3, 0x808080, 0x74757b, 0x00abab, 0x4d4dff };
    const int Cmds = 0x48, Points = Cmds + 0x28000, Text = Cmds + 0x48000, Clips = Cmds + 0x50000, Counts = Cmds + 0x51000;
    static readonly StringBuilder b = new StringBuilder(1 << 18);

    static void Num(float v)
    {
        if (float.IsNaN(v) || float.IsInfinity(v)) throw new Exception("Non-finite MFD value");
        b.Append(v.ToString("R", CultureInfo.InvariantCulture)).Append(',');
    }
    static void Str(byte* p, int n)
    {
        b.Append('"');
        foreach (char c in Encoding.UTF8.GetString(p, n))
            if (c == '"' || c == '\\') b.Append('\\').Append(c);
            else if (c < 32) b.Append("\\u").Append(((int)c).ToString("x4"));
            else b.Append(c);
        b.Append('"');
    }
    public static string Build(byte* f)
    {
        uint cmds = *(uint*)(f + Counts), points = *(uint*)(f + Counts + 4), text = *(uint*)(f + Counts + 8), clips = *(uint*)(f + Counts + 12);
        if (*(int*)(f + Cmds + 0x51038) != 0 || cmds > 4096 || points > 16384 || text > 32768 || clips == 0 || clips > 256) throw new Exception("Invalid native MFD list bounds");
        b.Length = 0; int uri = 0; while (uri < 64 && f[8 + uri] != 0) ++uri;
        b.Append("{\"sequence\":").Append(*(uint*)f).Append(",\"powered\":").Append(*(int*)(f + 4) != 0 ? "true" : "false").Append(",\"uri\":");
        Str(f + 8, uri); b.Append(",\"commands\":[");
        for (uint i = 0; i < cmds; ++i)
        {
            byte* c = f + Cmds + i * 40; int kind = c[0], clip = *(ushort*)(c + 6); float* a = (float*)(c + 8);
            uint first = *(uint*)(c + 32), count = *(uint*)(c + 36);
            if (clip >= clips || c[2] >= colors.Length || kind > 6) throw new Exception("Invalid native MFD command");
            if (i > 0) b.Append(',');
            b.Append('[').Append(kind).Append(',').Append(colors[c[2]]).Append(',').Append((int)c[3]).Append(',').Append((int)c[4]).Append(',');
            Num(a[4]); Num(a[5]); Num(a[0]); Num(a[1]); Num(a[2]); Num(a[3]);
            if (kind == 6)
            {
                if (first > text || count > text - first) throw new Exception("MFD text bounds");
                Str(f + Text + first, (int)count);
            }
            else if (kind >= 3)
            {
                if (first > points || count > points - first) throw new Exception("MFD point bounds");
                b.Append('['); float* p = (float*)(f + Points + first * 8);
                for (uint k = 0; k < count * 2; ++k) Num(p[k]);
                if (count > 0) b.Length--; b.Append(']');
            }
            else b.Append("null");
            b.Append(",["); float* q = (float*)(f + Clips + clip * 16); for (int k = 0; k < 4; ++k) Num(q[k]);
            b.Length--; b.Append("],").Append((int)c[1]).Append(',').Append((int)c[5]).Append(']');
        }
        return b.Append("]}").ToString();
    }
}

/* ---- the helper process -------------------------------------------------------------------------------- */
static unsafe class Host
{
    public const string WindowClass = "A380XOfflineDisplays", Origin = "https://a380x.invalid/", VersionText = "direct capture 2 for 0.2.0-alpha.20261224";
    public static IntPtr Instance, Environment, StateScript, InvalidScript;
    public static string Assets; static string simulator, plugin;
    public static uint StateSequence; public static byte* Scratch; public static bool ForcePng;
    static byte* state; static char* script; static double stateTime;
    static bool quit; static int status; static volatile bool closing; public static volatile bool Checking;
    static readonly List<View> views = new List<View>();
    static readonly Queue<Action> posted = new Queue<Action>();
    static readonly object logLock = new object(); static string lastError;
    static Native.WndProc proc = Native.DefWindowProcW;

    public static void Post(Action a) { if (!closing) lock (posted) posted.Enqueue(a); }
    static void Log(string line)
    {
        try { File.AppendAllText(plugin + "\\display-host.log", line + "\n", new UTF8Encoding(false)); } catch (Exception) { }
    }
    public static void Error(string text)
    {
        lock (logLock)
        {
            if (Shm.P != null)
            {
                byte[] raw = Encoding.UTF8.GetBytes(text); int n = Math.Min(raw.Length, 511);
                Marshal.Copy(raw, 0, (IntPtr)(Shm.P + Shm.Error), n); Shm.P[Shm.Error + n] = 0;
                Interlocked.Increment(ref *(int*)(Shm.P + Shm.Errors));
            }
            if (text == lastError) return;
            lastError = text; Log("A380X Windows display: " + text);
        }
    }
    public static bool Okay(int hr, string where)
    {
        if (hr >= 0) return true;
        Error(where + " failed (HRESULT 0x" + hr.ToString("x8") + ")"); return false;
    }
    /* No exception may cross into the browser's code. */
    public static int Guard(Action body)
    {
        try { body(); return 0; } catch (Exception e) { Error(e.Message); return unchecked((int)0x80004005); }
    }

    /* The plugin's JSON of a {sequence, size, json} block, or null while it is being written. */
    public static string Json(int at, int cap, uint sequence)
    {
        int size = *(int*)(Shm.P + at + 4); if (size <= 0 || size >= cap) return null;
        string s = Encoding.UTF8.GetString(Shm.P + at + 8, size);
        return (uint)Shm.Load(at) == sequence ? s : null;
    }

    /* The PFD/ND state once for all four pages, as the script they run. */
    static void ReadState()
    {
        uint before = (uint)Shm.Load(Shm.StateSeq);
        if (before == 0 || (before & 1) != 0 || before == StateSequence) return;
        int size = *(int*)(Shm.P + Shm.StateSize); if (size <= 0 || size >= Shm.StateCap) return;
        double sent = *(double*)(Shm.P + Shm.StateTime);
        Native.memcpy(state, Shm.P + Shm.State, (UIntPtr)size);
        if ((uint)Shm.Load(Shm.StateSeq) != before) return;
        const string head = "window.__a380xTrial.apply(", tail = ");window.__a380NativeFrame();window.__a380Nd?window.__a380Nd.needsSnapshot?.()!==false:true";
        int n = 0; foreach (char c in head) script[n++] = c;
        int wide = Native.MultiByteToWideChar(65001, 8, state, size, script + n, Shm.StateCap);
        if (wide <= 0) { Error("Invalid UTF-8 in native renderer input"); StateSequence = before; return; }
        n += wide; foreach (char c in tail) script[n++] = c; script[n] = '\0';
        stateTime = sent; StateSequence = before;
    }

    /* ---- airport data for the OANS: the bundled reader, off the display thread ---- */
    static readonly Dictionary<string, string> airports = new Dictionary<string, string>();
    static readonly List<string> airportOrder = new List<string>();
    public static void Airport(View view, int request, string icao)
    {
        Thread worker = new Thread(delegate()
        {
            string json = null, problem = null;
            lock (airports) airports.TryGetValue(icao, out json);
            if (json == null)
            {
                try
                {
                    ProcessStartInfo info = new ProcessStartInfo(plugin + "\\python\\python.exe",
                        "-B \"" + Assets + "\\airport_worker.py\" \"" + simulator + "\" \"" + icao + "\"");
                    info.UseShellExecute = false; info.CreateNoWindow = true; info.RedirectStandardOutput = true; info.StandardOutputEncoding = Encoding.UTF8;
                    using (Process p = Process.Start(info))
                    {
                        Timer limit = new Timer(delegate { try { p.Kill(); } catch (Exception) { } }, null, 60000, Timeout.Infinite);
                        string output = p.StandardOutput.ReadToEnd(); p.WaitForExit(); limit.Dispose();
                        if (p.ExitCode != 0 || output.Length > 16 * 1024 * 1024) throw new Exception("Airport reader failed or exceeded its limit");
                        new JavaScriptSerializer { MaxJsonLength = int.MaxValue, RecursionLimit = 200 }.DeserializeObject(output);   /* only valid JSON reaches the page */
                        json = output.Trim();
                    }
                    lock (airports)
                    {
                        if (!airports.ContainsKey(icao)) airportOrder.Add(icao);
                        airports[icao] = json;
                        if (airportOrder.Count > 4) { airports.Remove(airportOrder[0]); airportOrder.RemoveAt(0); }
                    }
                }
                catch (Exception e) { json = null; problem = e.Message; }
            }
            if (!closing) lock (posted) posted.Enqueue(delegate { view.AirportResult(request, problem, json); });
        });
        worker.IsBackground = true; worker.Start();
    }

    /* ---- WebView2 start ---- */
    static int Text(IntPtr o, string s) { *(IntPtr*)o = Marshal.StringToCoTaskMemUni(s); return 0; }
    static bool CreateBrowser()
    {
        string cache = System.Environment.GetFolderPath(System.Environment.SpecialFolder.LocalApplicationData) + "\\A380XDisplayHost";
        Directory.CreateDirectory(cache); cache += "\\session-" + Process.GetCurrentProcess().Id;
        IntPtr loader = Native.LoadLibraryExW(plugin + "\\WebView2Loader.dll", IntPtr.Zero, 0x100 | 0x800);
        IntPtr entry = loader == IntPtr.Zero ? IntPtr.Zero : Native.GetProcAddress(loader, "CreateCoreWebView2EnvironmentWithOptions");
        if (entry == IntPtr.Zero) { Error("WebView2Loader.dll missing; reinstall the complete Windows plugin package"); status = 8; return false; }
        Com.FP ignore = delegate { return 0; };
        IntPtr options = Com.Make("2fde08a8-1e9a-4766-8c05-95a9ceb9d1c5",
            new Com.FP(delegate(IntPtr t, IntPtr o) { return Text(o, "--disable-background-timer-throttling --disable-renderer-backgrounding --disable-backgrounding-occluded-windows --disable-features=CalculateNativeWinOcclusion"); }), ignore,
            new Com.FP(delegate(IntPtr t, IntPtr o) { return Text(o, "en-US"); }), ignore,
            new Com.FP(delegate(IntPtr t, IntPtr o) { return Text(o, "100.0.1185.39"); }), ignore,
            new Com.FP(delegate(IntPtr t, IntPtr o) { *(int*)o = 0; return 0; }), new Com.FI(delegate { return 0; }));
        IntPtr ready = Com.Make("4e8a3389-c9d8-4bd2-b6b5-124fee6cc14d", new Com.FIP(delegate(IntPtr t, int hr, IntPtr environment)
        {
            return Guard(delegate
            {
                if (!Okay(hr, "WebView2 initialization (install Microsoft Evergreen Runtime)")) { status = 9; quit = true; return; }
                Environment = environment; Marshal.AddRef(environment);
                for (int i = 0; i < Shm.Views; ++i) { View v = new View(i); views.Add(v); v.Create(environment); if (i < 4) new Thread(v.Pace) { IsBackground = true, Priority = ThreadPriority.AboveNormal }.Start(); }
            });
        }));
        Com.FCreate create = (Com.FCreate)Marshal.GetDelegateForFunctionPointer(entry, typeof(Com.FCreate));
        if (!Okay(create(null, cache, options, ready), "Locate WebView2 Evergreen Runtime")) { status = 9; return false; }
        return true;
    }

    /* What every display is doing, a few times per flight: the first thing to read when a screen stays dark. */
    static double reportAt; static int reports; static readonly double[] reportWait = { 20, 40, 60, 180, 300, 600 };
    static void Report(bool valid)
    {
        double now = Native.Now();
        if (reportAt == 0) { reportAt = now + reportWait[0]; return; }
        ++reports; reportAt = now + reportWait[Math.Min(reports, reportWait.Length - 1)];
        StringBuilder b = new StringBuilder("State " + DateTime.Now.ToString("HH:mm:ss", CultureInfo.InvariantCulture) + (valid ? "" : " (simulator paused or loading)") + ":");
        foreach (View v in views) b.Append(v.Side == 0 ? " " : "; ").Append(v.State());
        string text = new string(script); foreach (string key in new[] { "du/captain_pfd", "du/captain_nd", "du/first_officer_nd" })
        {
            int i = text.IndexOf(key + "\":", StringComparison.Ordinal); if (i < 0) continue;
            i += key.Length + 2; int e = text.IndexOfAny(new[] { ',', '}' }, i); b.Append("; ").Append(key).Append('=').Append(text.Substring(i, Math.Min(e - i, 12)));
        }
        int c = text.IndexOf("\"controls\":", StringComparison.Ordinal); if (c >= 0) b.Append("; ").Append(text.Substring(c, Math.Min(230, text.Length - c)));
        Log(b.ToString());
    }

    [STAThread]
    static int Main(string[] args)
    {
        if (args.Length != 4) return 2;
        Assets = args[1].Replace('/', '\\'); simulator = args[2]; plugin = Assets.Substring(0, Assets.LastIndexOf('\\'));
        uint pid; if (!uint.TryParse(args[3], out pid)) return 2;
        IntPtr parent = Native.OpenProcess(0x00100000, false, pid), mapping = Native.OpenFileMappingW(0xf001f, false, args[0]);
        if (mapping == IntPtr.Zero || parent == IntPtr.Zero) return 3;
        byte* memory = (byte*)Native.MapViewOfFile(mapping, 0xf001f, 0, 0, UIntPtr.Zero);
        if (memory == null || !Shm.Attach(memory)) return 4;
        Log("A380X version: " + VersionText + " (A380XDisplayHost), started " + DateTime.Now.ToString("yyyy-MM-dd HH:mm", CultureInfo.InvariantCulture));
        Native.SetProcessDpiAwarenessContext((IntPtr)(-4)); Native.timeBeginPeriod(1);
        GCSettings.LatencyMode = GCLatencyMode.SustainedLowLatency;
        state = (byte*)Marshal.AllocHGlobal(Shm.StateCap); script = (char*)Marshal.AllocHGlobal((Shm.StateCap + 512) * 2);
        Scratch = (byte*)Marshal.AllocHGlobal(Shm.MfdStride);
        StateScript = (IntPtr)script;
        InvalidScript = Marshal.StringToHGlobalUni("window.__a380xTrial.apply({\"ok\":false,\"mode\":\"native\"});window.__a380NativeFrame();true");
        try { ForcePng = System.Environment.GetEnvironmentVariable("A380X_XPKIT_PNG_CAPTURE") != null || !Capture.Supported(); }
        catch (Exception) { ForcePng = true; }
        if (ForcePng) Log("A380X Windows display: direct capture is not available here; slower PNG capture in use");
        Instance = Marshal.GetHINSTANCE(typeof(Host).Module);
        Native.WndClass klass = new Native.WndClass { proc = proc, inst = Instance, name = WindowClass };
        Native.RegisterClassW(ref klass);
        if (!CreateBrowser()) return status;

        while (!quit)
        {
            /* Wakes for the browser's messages at once, and every 2 ms to look for a new simulator state. */
            Native.MsgWaitForMultipleObjectsEx(0, null, 2, 0x4ff, 4);
            Native.Msg m;
            for (int i = 0; i < 64 && Native.PeekMessageW(out m, IntPtr.Zero, 0, 0, 1); ++i) { Native.TranslateMessage(ref m); Native.DispatchMessageW(ref m); }
            if (Native.WaitForSingleObject(parent, 0) != 0x102 || Shm.Load(Shm.StateSeq) == -1) break;
            Action next = null; lock (posted) if (posted.Count > 0) next = posted.Dequeue();
            if (next != null) Guard(next);
            ReadState();
            if (StateSequence == 0) continue;
            bool valid = Native.Now() - stateTime < 1.5;
            foreach (View v in views) try { v.Tick(valid); } catch (Exception e) { Error(e.Message); }
            if (Native.Now() >= reportAt) { Report(valid); }
        }
        closing = true;
        foreach (View v in views) try { v.Close(); } catch (Exception) { }
        for (int i = 0; i < 20; ++i) { Native.Msg m; while (Native.PeekMessageW(out m, IntPtr.Zero, 0, 0, 1)) Native.DispatchMessageW(ref m); Thread.Sleep(5); }
        return status;
    }
}
