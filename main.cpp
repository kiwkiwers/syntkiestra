#include <windows.h>
#include <shlobj.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <atomic>
#include <mutex>
using namespace juce;

static File logFile() { return File (SystemStats::getEnvironmentVariable ("TEMP", "C:\\")).getChildFile ("draglab.txt"); }
static void say (const String& s) { static std::mutex m; std::lock_guard<std::mutex> l (m); logFile().appendText (Time::getCurrentTime().formatted ("%H:%M:%S ") + s + "\n"); }
static std::atomic<int> dropped { 0 }, entered { 0 }, method { 0 };

struct Target : Component, FileDragAndDropTarget
{
    bool isInterestedInFileDrag (const StringArray&) override { return true; }
    void fileDragEnter (const StringArray&, int, int) override { ++entered; }
    void filesDropped (const StringArray& f, int, int) override { ++dropped; say ("    dropped " + f.joinIntoString (", ")); }
    void paint (Graphics& g) override { g.fillAll (Colours::darkgreen); }
};

static File midi() { auto f = File::getSpecialLocation (File::tempDirectory).getChildFile ("take.mid"); f.replaceWithText ("MThd"); return f; }

static void shellDrag (HWND hwnd)
{
    PIDLIST_ABSOLUTE pidl = nullptr;
    if (FAILED (SHParseDisplayName (midi().getFullPathName().toWideCharPointer(), nullptr, &pidl, 0, nullptr))) { say ("    no pidl"); return; }
    IShellFolder* folder = nullptr; PCUITEMID_CHILD child = nullptr;
    if (SUCCEEDED (SHBindToParent (pidl, IID_PPV_ARGS (&folder), &child)))
    {
        IDataObject* data = nullptr;
        if (SUCCEEDED (folder->GetUIObjectOf (hwnd, 1, &child, IID_IDataObject, nullptr, (void**) &data)))
        {
            DWORD effect = 0; const auto hr = SHDoDragDrop (hwnd, data, nullptr, DROPEFFECT_COPY, &effect);
            say ("    SHDoDragDrop hr " + String::toHexString ((int) hr) + " effect " + String ((int) effect)); data->Release();
        }
        folder->Release();
    }
    CoTaskMemFree (pidl);
}

struct Handle : Component
{
    bool started = false;
    void paint (Graphics& g) override { g.fillAll (Colours::orange); }
    void mouseDown (const MouseEvent&) override { started = false; }
    void mouseDrag (const MouseEvent& e) override
    {
        if (started || e.getDistanceFromDragStart() < 4) return;
        started = true;
        DragAndDropContainer::performExternalDragDropOfFiles ({ midi().getFullPathName() }, false, this);
    }
};

struct Content : Component
{
    Content() : web (WebBrowserComponent::Options {}.withBackend (WebBrowserComponent::Options::Backend::webview2)
        .withWinWebView2Options (WebBrowserComponent::Options::WinWebView2 {}.withUserDataFolder (File::getSpecialLocation (File::tempDirectory).getChildFile ("labweb")))
        .withNativeIntegrationEnabled()
        .withEventListener ("drag", [this] (const var&) { go(); })
        .withEventListener ("log", [] (const var& v) { say ("    js: " + v.toString()); })
        .withResourceProvider ([] (const String& url) -> std::optional<WebBrowserComponent::Resource>
        {
            if (url != "/" && url != "/index.html") return std::nullopt;
            const String page = R"(<!doctype html><body style="margin:0;background:#224;color:#fff;user-select:none"><div id=a style="position:absolute;left:20px;top:20px;width:200px;height:100px;background:#446">move</div>
<div id=b style="position:absolute;left:20px;top:140px;width:200px;height:80px;background:#644">down</div>
<div id=c draggable=true style="position:absolute;left:20px;top:240px;width:200px;height:80px;background:#464">dragstart</div>
<script>const E=(n,v)=>window.__JUCE__.backend.emitEvent(n,v);let d=0;
a.onpointerdown=e=>{d=1;E('log','down a')};a.onpointermove=e=>{if(d&&e.buttons&1){d=0;E('drag',1)}};onpointerup=()=>{E('log','up');d=0};
b.onpointerdown=()=>E('drag',1);c.ondragstart=e=>{e.preventDefault();E('drag',1)};E('log','ready')</script>)";
            std::vector<std::byte> b (page.getNumBytesAsUTF8()); memcpy (b.data(), page.toRawUTF8(), b.size());
            return WebBrowserComponent::Resource { std::move (b), "text/html" };
        }))
    { addAndMakeVisible (web); web.goToURL (WebBrowserComponent::getResourceProviderRoot()); setSize (480, 420); }
    void resized() override { web.setBounds (getLocalBounds()); }
    void go()
    {
        MessageManager::callAsync ([this]
        {
            say ("    native drag, method " + String (method.load()));
            if (method == 0) DragAndDropContainer::performExternalDragDropOfFiles ({ midi().getFullPathName() }, false, this);
            else shellDrag ((HWND) getPeer()->getNativeHandle());
        });
    }
    WebBrowserComponent web;
};

struct Win : DocumentWindow { Win (const String& n, Component* c, int x, int y) : DocumentWindow (n, Colours::black, 0) { setUsingNativeTitleBar (true); setContentOwned (c, true); setTopLeftPosition (x, y); setVisible (true); } void closeButtonPressed() override {} };

static void shot (const String& name)
{
    HDC s = GetDC (nullptr); const int w = GetSystemMetrics (SM_CXSCREEN), h = GetSystemMetrics (SM_CYSCREEN); HDC m = CreateCompatibleDC (s);
    BITMAPINFO bi {}; bi.bmiHeader = { sizeof (BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB }; void* bits = nullptr; HBITMAP b = CreateDIBSection (m, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    SelectObject (m, b); BitBlt (m, 0, 0, w, h, s, 0, 0, SRCCOPY | CAPTUREBLT);
    Image im (Image::RGB, w, h, false, SoftwareImageType()); { Image::BitmapData d (im, Image::BitmapData::writeOnly); for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) { auto p = ((uint32*) bits)[y * w + x]; d.setPixelColour (x, y, Colour (p | 0xff000000)); } }
    File f = File (SystemStats::getEnvironmentVariable ("TEMP", "C:\\")).getChildFile ("lab" + name + ".png"); f.deleteFile(); FileOutputStream o (f); PNGImageFormat().writeImageToStream (im, o);
    DeleteObject (b); DeleteDC (m); ReleaseDC (nullptr, s);
}

struct App : JUCEApplication, Thread
{
    App() : Thread ("robot") {}
    const String getApplicationName() override { return "draglab"; } const String getApplicationVersion() override { return "1"; }
    std::unique_ptr<Win> src, dst; std::unique_ptr<Handle> handle; Content* content = nullptr; Target* target = nullptr;
    void initialise (const String&) override
    {
        logFile().replaceWithText ("start\n");
        content = new Content(); target = new Target(); target->setSize (360, 300);
        src = std::make_unique<Win> ("source", content, 20, 40); dst = std::make_unique<Win> ("target", target, 580, 60);
        startThread();
    }
    void shutdown() override { stopThread (2000); handle.reset(); src.reset(); dst.reset(); }
    void run() override
    {
        std::thread ([] { ::Sleep (150000); say ("watchdog"); ExitProcess (2); }).detach();
        sleep (9000); shot ("0");
        const char* names[] = { "web move", "web down", "web dragstart" };
        const int ys[] = { 70, 180, 280 };
        for (int me = 0; me < 2; ++me) for (int k = 0; k < 3; ++k) for (int r = 0; r < 2; ++r) { method = me; one (String (names[k]) + (me ? " / shell on the message thread" : " / juce"), 100, ys[k]); }
        MessageManager::callAsync ([this] { handle = std::make_unique<Handle>(); handle->setSize (200, 60); handle->setTopLeftPosition (20, 340); handle->setVisible (true); handle->addToDesktop (0, content->getPeer()->getNativeHandle()); handle->toFront (false); });
        sleep (1000); shot ("1");
        for (int r = 0; r < 2; ++r) one ("native child window / juce", 100, 365);
        shot ("2"); say ("done"); MessageManager::callAsync ([] { JUCEApplication::quit(); });
    }
    static void mouse (DWORD f) { INPUT i {}; i.type = INPUT_MOUSE; i.mi.dwFlags = f; SendInput (1, &i, sizeof i); }
    static void moveTo (int x, int y) { INPUT i {}; i.type = INPUT_MOUSE; i.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE; i.mi.dx = (LONG) (x * 65535.0 / (GetSystemMetrics (SM_CXSCREEN) - 1)); i.mi.dy = (LONG) (y * 65535.0 / (GetSystemMetrics (SM_CYSCREEN) - 1)); SendInput (1, &i, sizeof i); }
    void one (const String& name, int x, int y)
    {
        POINT a { x, y }; ClientToScreen ((HWND) content->getPeer()->getNativeHandle(), &a); POINT b { 180, 150 }; ClientToScreen ((HWND) target->getPeer()->getNativeHandle(), &b);
        const int d0 = dropped, e0 = entered; say (name);
        moveTo (a.x, a.y); sleep (200); mouse (MOUSEEVENTF_LEFTDOWN); sleep (120);
        for (int i = 1; i <= 40; ++i) { moveTo (a.x + (b.x - a.x) * i / 40, a.y + (b.y - a.y) * i / 40); sleep (20); }
        sleep (300); if (name.contains ("move")) shot ("d" + String (method.load())); mouse (MOUSEEVENTF_LEFTUP); sleep (900);
        say ("  => " + name + ": entered " + String (entered - e0) + " dropped " + String (dropped - d0));
        mouse (MOUSEEVENTF_LEFTUP); sleep (200);
    }
};
START_JUCE_APPLICATION (App)
