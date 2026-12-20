// webpanel.cpp -- see webpanel.h. Everything CEF is here; with no CEF (V2_HAS_CEF unset) the class is empty stubs.
#include "platform/webpanel.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <thread>

#if V2_HAS_CEF
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "include/cef_app.h"
#include "include/cef_browser.h"
#include "include/cef_client.h"
#include "include/cef_display_handler.h"
#include "include/cef_life_span_handler.h"
#include "include/cef_load_handler.h"
#include "include/cef_render_handler.h"
#include "include/cef_request_handler.h"
#include "include/cef_resource_request_handler.h"
#endif

namespace v2 {

#if V2_HAS_CEF
namespace {

// NO ADS (user 2026-12-19: "can you make my youtube have no ads with an addon?"): CEF does not run Chrome extensions, so
// uBlock Origin cannot be installed -- the blocking is built in, in two halves. THIS half refuses the requests that only
// ever carry ads or report on them; the other half (websub.cpp, the renderer) strips the ads out of YouTube's own
// player data before its scripts see them and skips any that still get through. YouTube serves most video ads from its
// own hosts, so a host list alone does not stop them -- it is the paths under youtube.com that matter here.
// (imasdk.googleapis.com is NOT on the list: other sites' players need Google's IMA SDK just to start a video.)
bool isAdRequest(const std::string &u) {
    const size_t s = u.find("://");
    if (s == std::string::npos) return false;
    const size_t h0 = s + 3, h1 = u.find_first_of("/:?#", h0);
    std::string host = u.substr(h0, h1 == std::string::npos ? std::string::npos : h1 - h0);
    std::transform(host.begin(), host.end(), host.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    std::string path;   // (from the first '/' after the host -- a port comes before it)
    if (h1 != std::string::npos && u[h1] != '?' && u[h1] != '#') {
        const size_t p = u.find('/', h1);
        if (p != std::string::npos) path = u.substr(p);
    }
    auto under = [&](const char *d) {   // host is d, or a subdomain of it
        const size_t n = std::strlen(d);
        return host.size() >= n && host.compare(host.size() - n, n, d) == 0 && (host.size() == n || host[host.size() - n - 1] == '.');
    };
    static const char *kAdHosts[] = {"doubleclick.net", "googlesyndication.com", "googleadservices.com", "googletagservices.com",
                                     "adservice.google.com"};
    for (const char *d : kAdHosts)
        if (under(d)) return true;
    if (under("youtube.com")) {
        static const char *kAdPaths[] = {"/pagead/", "/api/stats/ads", "/get_midroll_", "/ptracking"};
        for (const char *p : kAdPaths)
            if (path.compare(0, std::strlen(p), p) == 0) return true;
    }
    return false;
}

class AdBlock : public CefResourceRequestHandler {
  public:
    ReturnValue OnBeforeResourceLoad(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest> req, CefRefPtr<CefCallback>) override {
        return req && isAdRequest(req->GetURL().ToString()) ? RV_CANCEL : RV_CONTINUE;
    }
    IMPLEMENT_REFCOUNTING(AdBlock);
};

// ONE BROWSER, OFF SCREEN: CEF's UI thread paints into `frame` (under `m`); the game's main thread takes it
class Client : public CefClient, public CefRenderHandler, public CefLifeSpanHandler, public CefDisplayHandler, public CefLoadHandler,
               public CefRequestHandler {
  public:
    std::mutex m;
    std::vector<uint8_t> frame;   // the whole view, kept: each paint copies only its dirty rectangles into it
    int fw = 0, fh = 0;
    bool fresh = false, whole = false;
    int dx0 = 0, dy0 = 0, dx1 = 0, dy1 = 0;   // the union of what was painted since the last take
    std::atomic<int> w{1280}, h{720};   // device pixels
    std::atomic<float> scale{1.0f};
    std::string url, title;
    std::atomic<bool> loading{false}, closed{false};
    std::atomic<bool> textField{false};   // (a text field of the page has the keys -- OnVirtualKeyboardRequested)
    CefRefPtr<CefBrowser> browser;

    CefRefPtr<CefRenderHandler> GetRenderHandler() override { return this; }
    CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
    CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }
    CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
    CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
    // (every request of the page asks here first -- on CEF's IO thread; the one AdBlock is stateless, so sharing it is safe)
    CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest>, bool,
                                                                   bool, const CefString &, bool &) override {
        return adBlock_;
    }
    const CefRefPtr<AdBlock> adBlock_ = new AdBlock;

    // (the view in CSS pixels -- the device pixels over the scale -- and the scale, so CEF paints w x h device pixels)
    void GetViewRect(CefRefPtr<CefBrowser>, CefRect &rect) override {
        const float s = std::max(0.5f, scale.load());
        rect = CefRect(0, 0, std::max(1, int(float(w.load()) / s)), std::max(1, int(float(h.load()) / s)));
    }
    bool GetScreenInfo(CefRefPtr<CefBrowser>, CefScreenInfo &info) override {
        info.device_scale_factor = std::max(0.5f, scale.load());
        return true;
    }
    // (WHERE THE KEYS GO -- user 2026-11-19: "let me move with the wasds when the internet is open": CEF asks for a
    //  keyboard when an editable thing takes the focus and puts it away when none has; while none has, W A S D walk)
    void OnVirtualKeyboardRequested(CefRefPtr<CefBrowser>, TextInputMode input_mode) override {
        textField = input_mode != CEF_TEXT_INPUT_MODE_NONE;
    }
    void OnPaint(CefRefPtr<CefBrowser>, PaintElementType type, const RectList &dirty, const void *buffer, int width, int height) override {
        if (type != PET_VIEW || !buffer || width <= 0 || height <= 0) return;
        std::lock_guard<std::mutex> g(m);
        const uint8_t *b = static_cast<const uint8_t *>(buffer);
        const size_t pitch = size_t(width) * 4;
        if (width != fw || height != fh || frame.size() != pitch * size_t(height)) {
            frame.assign(b, b + pitch * size_t(height));
            fw = width, fh = height, whole = true, fresh = true;
            dx0 = 0, dy0 = 0, dx1 = width, dy1 = height;
            return;
        }
        for (const CefRect &r : dirty) {
            const int x0 = std::clamp(r.x, 0, width), y0 = std::clamp(r.y, 0, height);
            const int x1 = std::clamp(r.x + r.width, 0, width), y1 = std::clamp(r.y + r.height, 0, height);
            if (x1 <= x0 || y1 <= y0) continue;
            for (int y = y0; y < y1; ++y)
                std::memcpy(frame.data() + size_t(y) * pitch + size_t(x0) * 4, b + size_t(y) * pitch + size_t(x0) * 4, size_t(x1 - x0) * 4);
            if (!fresh) dx0 = x0, dy0 = y0, dx1 = x1, dy1 = y1;
            else dx0 = std::min(dx0, x0), dy0 = std::min(dy0, y0), dx1 = std::max(dx1, x1), dy1 = std::max(dy1, y1);
            fresh = true;
        }
    }
    void OnAfterCreated(CefRefPtr<CefBrowser> b) override {
        std::lock_guard<std::mutex> g(m);
        browser = b;
    }
    void OnBeforeClose(CefRefPtr<CefBrowser>) override {
        std::lock_guard<std::mutex> g(m);
        browser = nullptr;
        closed = true;
    }
    // A NEW WINDOW (a link with target=_blank, window.open): the panel's one page goes there instead
    bool OnBeforePopup(CefRefPtr<CefBrowser> b, CefRefPtr<CefFrame>, int, const CefString &target_url, const CefString &,
                       CefLifeSpanHandler::WindowOpenDisposition /* (CefRequestHandler has one too) */, bool, const CefPopupFeatures &, CefWindowInfo &, CefRefPtr<CefClient> &,
                       CefBrowserSettings &, CefRefPtr<CefDictionaryValue> &, bool *) override {
        if (b && !target_url.empty()) b->GetMainFrame()->LoadURL(target_url);
        return true;
    }
    void OnAddressChange(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> f, const CefString &u) override {
        if (!f || !f->IsMain()) return;
        std::lock_guard<std::mutex> g(m);
        url = u.ToString();
    }
    void OnTitleChange(CefRefPtr<CefBrowser>, const CefString &t) override {
        std::lock_guard<std::mutex> g(m);
        title = t.ToString();
    }
    void OnLoadingStateChange(CefRefPtr<CefBrowser>, bool isLoading, bool, bool) override { loading = isLoading; }

    CefRefPtr<CefBrowser> get() {
        std::lock_guard<std::mutex> g(m);
        return browser;
    }
    IMPLEMENT_REFCOUNTING(Client);
};

// A WINDOW CHROMIUM OPENS ON ITS OWN (a restored session, its start-up window): closed as it opens -- the game's browsers
// all carry their own Client, so anything that falls to this default client is none of ours
class Closer : public CefClient, public CefLifeSpanHandler {
  public:
    CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
    void OnAfterCreated(CefRefPtr<CefBrowser> b) override {
        if (b) b->GetHost()->CloseBrowser(true);
    }
    IMPLEMENT_REFCOUNTING(Closer);
};

class App : public CefApp, public CefBrowserProcessHandler {
  public:
    CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler() override { return this; }
    CefRefPtr<CefClient> GetDefaultClient() override {
        if (!closer_) closer_ = new Closer;
        return closer_;
    }
    CefRefPtr<Closer> closer_;
    void OnBeforeCommandLineProcessing(const CefString &, CefRefPtr<CefCommandLine> cl) override {
        // (ITS GPU ON, user 2026-10-31: "the latency is also really bad" -- painted on the CPU a 5.6 MP page and a playing
        //  video crawled; Chromium's raster and video decode on the 4070, its frames read back to us)
        cl->AppendSwitch("enable-gpu-rasterization");
        cl->AppendSwitch("hide-scrollbars");   // (user 2026-11-19: "remove the scroll slider in the internet")
        cl->AppendSwitchWithValue("autoplay-policy", "no-user-gesture-required");
        // NO WINDOWS OF CHROMIUM'S OWN (user 2026-12-18: "when opening fps.bat its still opening like 6 windows"): CEF runs
        // as Chrome, and Chrome opened its start-up window and RESTORED its last session's -- one more each time the game
        // was ended by force (cef.log: "Creating a chrome browser without a client", 2, then 6). Only the game's browsers
        // now; the saved session is cleared at start too (WebPanel::start)
        cl->AppendSwitch("no-startup-window");
        cl->AppendSwitch("disable-session-crashed-bubble");
        cl->AppendSwitch("hide-crash-restore-bubble");
        cl->AppendSwitch("no-first-run");
        cl->AppendSwitch("no-default-browser-check");
    }
    IMPLEMENT_REFCOUNTING(App);
};

uint32_t cefMods(uint32_t mods, uint32_t buttons) {
    uint32_t f = 0;
    if (mods & WebPanel::kShift) f |= EVENTFLAG_SHIFT_DOWN;
    if (mods & WebPanel::kCtrl) f |= EVENTFLAG_CONTROL_DOWN;
    if (mods & WebPanel::kAlt) f |= EVENTFLAG_ALT_DOWN;
    if (buttons & 1) f |= EVENTFLAG_LEFT_MOUSE_BUTTON;
    if (buttons & 2) f |= EVENTFLAG_MIDDLE_MOUSE_BUTTON;
    if (buttons & 4) f |= EVENTFLAG_RIGHT_MOUSE_BUTTON;
    return f;
}

// how many started panels share the process's CEF (see WebPanel::start)
int &cefUsers() {
    static int n = 0;
    return n;
}

}  // namespace

struct WebPanel::Impl {
    bool started = false;
    int cssOf(int v) const { return client ? int(float(v) / std::max(0.5f, client->scale.load())) : v; }
    std::string err;
    CefRefPtr<Client> client;
    uint32_t buttons = 0;
    CefRefPtr<CefBrowserHost> host() {
        if (!client) return nullptr;
        CefRefPtr<CefBrowser> b = client->get();
        return b ? b->GetHost() : nullptr;
    }
};

WebPanel::WebPanel() : p_(new Impl) {}
WebPanel::~WebPanel() = default;
bool WebPanel::available() { return true; }
bool WebPanel::started() const { return p_->started; }
const std::string &WebPanel::error() const { return p_->err; }

bool WebPanel::start(const std::string &exeDir, const std::string &cacheDir) {
    if (p_->started) return true;
    const std::string sub = exeDir + "\\voxelbit-web.exe";
    if (GetFileAttributesA((exeDir + "\\libcef.dll").c_str()) == INVALID_FILE_ATTRIBUTES ||
        GetFileAttributesA(sub.c_str()) == INVALID_FILE_ATTRIBUTES) {
        p_->err = "libcef.dll or voxelbit-web.exe is not beside the game";
        return false;
    }
    // CEF ONCE A PROCESS, SHARED (user 2026-12-18, the fps.bat main menu = voxelbit.net in Chromium -- splash.h): the menu's
    // panel starts it on the main thread before the game's own /web panel may; the second panel only counts itself in, and
    // CEF goes down with the last of them (shutdown) -- both on the main thread, as CEF asks
    if (cefUsers() > 0) {
        ++cefUsers();
        p_->started = true;
        p_->client = new Client;
        return true;
    }
    CreateDirectoryA(cacheDir.c_str(), nullptr);
    // (CHROME'S SAVED SESSION -- the windows it reopens at start -- cleared: the game opens its own pages; cookies and
    //  logins are elsewhere in the profile and stay)
    {
        std::error_code ec;
        std::filesystem::remove_all(std::filesystem::path(cacheDir) / "Default" / "Sessions", ec);   // (Chrome's profile: <root>\Default)
        std::filesystem::remove_all(std::filesystem::path(cacheDir) / "profile" / "Sessions", ec);
    }
    CefMainArgs args(GetModuleHandleA(nullptr));
    CefSettings s;
    s.no_sandbox = 1;
    s.multi_threaded_message_loop = 1;   // (CEF's own UI thread: the game's frame never pumps it)
    s.windowless_rendering_enabled = 1;
    s.persist_session_cookies = 1;
    s.log_severity = LOGSEVERITY_WARNING;
    CefString(&s.browser_subprocess_path) = sub;
    CefString(&s.root_cache_path) = cacheDir;
    CefString(&s.cache_path) = cacheDir + "\\profile";
    CefString(&s.resources_dir_path) = exeDir;
    CefString(&s.locales_dir_path) = exeDir + "\\locales";
    CefString(&s.log_file) = cacheDir + "\\cef.log";
    if (!CefInitialize(args, s, new App, nullptr)) {
        p_->err = "CefInitialize failed (see " + cacheDir + "\\cef.log)";
        return false;
    }
    ++cefUsers();
    p_->started = true;
    p_->client = new Client;
    return true;
}

void WebPanel::open(const std::string &url, int w, int h) {
    if (!p_->started) return;
    p_->client->w = w, p_->client->h = h;
    if (p_->client->get()) {
        navigate(url);
        return;
    }
    CefWindowInfo wi;
    wi.SetAsWindowless(nullptr);
    CefBrowserSettings bs;
    bs.windowless_frame_rate = 120;   // (a change paints within ~8 ms -- the panel's latency, 2026-10-31)
    CefBrowserHost::CreateBrowser(wi, p_->client, url, bs, nullptr, nullptr);
}

bool WebPanel::hasBrowser() const { return p_->client && p_->client->get(); }

void WebPanel::resize(int w, int h) {
    if (!p_->client || (p_->client->w == w && p_->client->h == h)) return;
    p_->client->w = w, p_->client->h = h;
    if (auto hst = p_->host()) hst->WasResized();
}

void WebPanel::setScale(float s) {
    if (!p_->client || std::fabs(p_->client->scale - s) < 0.01f) return;
    p_->client->scale = s;
    if (auto hst = p_->host()) hst->NotifyScreenInfoChanged(), hst->WasResized();
}

void WebPanel::navigate(const std::string &url) {
    if (!p_->client) return;
    if (CefRefPtr<CefBrowser> b = p_->client->get()) b->GetMainFrame()->LoadURL(url);
}
void WebPanel::back() {
    if (CefRefPtr<CefBrowser> b = p_->client ? p_->client->get() : nullptr) b->GoBack();
}
void WebPanel::forward() {
    if (CefRefPtr<CefBrowser> b = p_->client ? p_->client->get() : nullptr) b->GoForward();
}
void WebPanel::reload() {
    if (CefRefPtr<CefBrowser> b = p_->client ? p_->client->get() : nullptr) b->Reload();
}
// PUT AWAY / BACK (user 2026-11-19: "when I click off the internet to close it,,, the sound still plays"): away, every video
// and sound on the page paused, the browser muted and told it is hidden; back, unmuted and shown -- the page kept as it was
void WebPanel::setAway(bool away) {
    CefRefPtr<CefBrowser> b = p_->client ? p_->client->get() : nullptr;
    if (!b) return;
    if (away && b->GetMainFrame())
        b->GetMainFrame()->ExecuteJavaScript("document.querySelectorAll('video,audio').forEach(function(m){try{m.pause();}catch(e){}});",
                                             b->GetMainFrame()->GetURL(), 0);
    b->GetHost()->SetAudioMuted(away);
    b->GetHost()->WasHidden(away);
}
std::string WebPanel::url() const {
    if (!p_->client) return std::string();
    std::lock_guard<std::mutex> g(p_->client->m);
    return p_->client->url;
}
std::string WebPanel::title() const {
    if (!p_->client) return std::string();
    std::lock_guard<std::mutex> g(p_->client->m);
    return p_->client->title;
}
bool WebPanel::loading() const { return p_->client && p_->client->loading; }
bool WebPanel::typingField() const { return p_->client && p_->client->textField; }

#define css(v) p_->cssOf(v)
void WebPanel::mouseMove(int x, int y, uint32_t mods) {
    if (auto hst = p_->host()) {
        CefMouseEvent e;
        e.x = css(x), e.y = css(y), e.modifiers = cefMods(mods, p_->buttons);
        hst->SendMouseMoveEvent(e, false);
    }
}
void WebPanel::mouseButton(int x, int y, int button, bool up, uint32_t mods) {
    const uint32_t bit = button == 0 ? 1u : button == 1 ? 2u : 4u;
    p_->buttons = up ? (p_->buttons & ~bit) : (p_->buttons | bit);
    if (auto hst = p_->host()) {
        CefMouseEvent e;
        e.x = css(x), e.y = css(y), e.modifiers = cefMods(mods, p_->buttons);
        hst->SendMouseClickEvent(e, button == 0 ? MBT_LEFT : button == 1 ? MBT_MIDDLE : MBT_RIGHT, up, 1);
    }
}
void WebPanel::mouseWheel(int x, int y, int dx, int dy, uint32_t mods) {
    if (auto hst = p_->host()) {
        CefMouseEvent e;
        e.x = css(x), e.y = css(y), e.modifiers = cefMods(mods, p_->buttons);
        hst->SendMouseWheelEvent(e, dx, dy);
    }
}
#undef css
void WebPanel::mouseLeave() {
    if (auto hst = p_->host()) {
        CefMouseEvent e;
        hst->SendMouseMoveEvent(e, true);
    }
}
void WebPanel::key(int vk, bool up, uint32_t mods) {
    if (auto hst = p_->host()) {
        CefKeyEvent e;
        e.type = up ? KEYEVENT_KEYUP : KEYEVENT_RAWKEYDOWN;
        e.windows_key_code = vk;
        e.native_key_code = int(MapVirtualKeyA(UINT(vk), MAPVK_VK_TO_VSC) << 16);
        e.modifiers = cefMods(mods, 0);
        e.is_system_key = (mods & kAlt) != 0;
        hst->SendKeyEvent(e);
    }
}
void WebPanel::character(uint32_t cp, uint32_t mods) {
    if (cp == 0 || cp > 0xFFFF) return;
    if (auto hst = p_->host()) {
        CefKeyEvent e;
        e.type = KEYEVENT_CHAR;
        e.windows_key_code = int(cp);
        e.character = char16_t(cp);
        e.unmodified_character = char16_t(cp);
        e.modifiers = cefMods(mods, 0);
        hst->SendKeyEvent(e);
    }
}
void WebPanel::focus(bool on) {
    if (auto hst = p_->host()) hst->SetFocus(on);
}

bool WebPanel::takeDirty(std::vector<uint8_t> *bgra, int *x, int *y, int *rw, int *rh, int *fw, int *fh) {
    if (!p_->client) return false;
    Client &c = *p_->client;
    std::lock_guard<std::mutex> g(c.m);
    if (!c.fresh || c.fw <= 0 || c.fh <= 0) return false;
    if (c.whole) c.dx0 = 0, c.dy0 = 0, c.dx1 = c.fw, c.dy1 = c.fh;
    *x = c.dx0, *y = c.dy0, *rw = c.dx1 - c.dx0, *rh = c.dy1 - c.dy0, *fw = c.fw, *fh = c.fh;
    const size_t pitch = size_t(c.fw) * 4, row = size_t(*rw) * 4;
    bgra->resize(row * size_t(*rh));
    for (int r = 0; r < *rh; ++r)
        std::memcpy(bgra->data() + size_t(r) * row, c.frame.data() + size_t(c.dy0 + r) * pitch + size_t(c.dx0) * 4, row);
    c.fresh = false, c.whole = false;
    return true;
}

void WebPanel::shutdown() {
    if (!p_->started) return;
    if (auto hst = p_->host()) {
        hst->CloseBrowser(true);
        for (int i = 0; i < 200 && !p_->client->closed; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    p_->client = nullptr;
    if (--cefUsers() <= 0) {
        cefUsers() = 0;
        CefShutdown();
    }
    p_->started = false;
}

void WebPanel::openChild(void *parent, const std::string &url, int x, int y, int w, int h) {
    if (!p_->started || p_->client->get()) return;
    CefWindowInfo wi;
    wi.SetAsChild(static_cast<HWND>(parent), CefRect(x, y, std::max(1, w), std::max(1, h)));
    wi.style &= ~DWORD(WS_VISIBLE);   // (shown by the caller once the page is ready)
    CefBrowserSettings bs;
    bs.background_color = CefColorSetARGB(255, 0, 0, 0);
    CefBrowserHost::CreateBrowser(wi, p_->client, url, bs, nullptr, nullptr);
}

void WebPanel::close() {
    if (auto hst = p_->host()) hst->CloseBrowser(true);
}

void WebPanel::exec(const std::string &js) {
    if (!p_->client) return;
    if (CefRefPtr<CefBrowser> b = p_->client->get()) {
        CefRefPtr<CefFrame> f = b->GetMainFrame();
        if (f) f->ExecuteJavaScript(js, f->GetURL(), 0);
    }
}

void WebPanel::setFrameRate(int fps) {
    if (auto hst = p_->host()) hst->SetWindowlessFrameRate(std::clamp(fps, 1, 240));
}

#else   // -- no CEF: a browser that never opens ------------------------------------------------------------------------

struct WebPanel::Impl {
    std::string err = "built without Chromium (external/cef)";
};
WebPanel::WebPanel() : p_(new Impl) {}
WebPanel::~WebPanel() = default;
bool WebPanel::available() { return false; }
bool WebPanel::start(const std::string &, const std::string &) { return false; }
bool WebPanel::started() const { return false; }
const std::string &WebPanel::error() const { return p_->err; }
void WebPanel::open(const std::string &, int, int) {}
bool WebPanel::hasBrowser() const { return false; }
void WebPanel::resize(int, int) {}
void WebPanel::setScale(float) {}
void WebPanel::navigate(const std::string &) {}
void WebPanel::back() {}
void WebPanel::forward() {}
void WebPanel::reload() {}
std::string WebPanel::url() const { return std::string(); }
std::string WebPanel::title() const { return std::string(); }
bool WebPanel::loading() const { return false; }
bool WebPanel::typingField() const { return false; }
void WebPanel::setAway(bool) {}
void WebPanel::mouseMove(int, int, uint32_t) {}
void WebPanel::mouseButton(int, int, int, bool, uint32_t) {}
void WebPanel::mouseWheel(int, int, int, int, uint32_t) {}
void WebPanel::mouseLeave() {}
void WebPanel::key(int, bool, uint32_t) {}
void WebPanel::character(uint32_t, uint32_t) {}
void WebPanel::focus(bool) {}
bool WebPanel::takeDirty(std::vector<uint8_t> *, int *, int *, int *, int *, int *, int *) { return false; }
void WebPanel::shutdown() {}
void WebPanel::openChild(void *, const std::string &, int, int, int, int) {}
void WebPanel::close() {}
void WebPanel::exec(const std::string &) {}
void WebPanel::setFrameRate(int) {}

#endif

}  // namespace v2
