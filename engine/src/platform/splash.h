// -----------------------------------------------------------------------------
// THE VOXELBIT LOADING SCREEN -- in place of Falcor's "Initializing Falcor".
//
// (user 2026-09-28: "make the loading screen using the loading.png ... the
//  voxelbit title ... needs to be seperate from the image so we can showcase
//  the difference biomes underneath the voxelbit title. also make the voxelbit
//  title directly in the middle of the screen. add the golden loading bar.")
//
// THREE LAYERS, NEVER BAKED TOGETHER:
//
//   * the BACKGROUNDS are engine/assets/loading/bg_*.jpg|png, in name order --
//     one shot per biome. With more than one they cross-fade, kHoldS each, so
//     a new biome is a new file in that folder and nothing else;
//   * the TITLE is engine/assets/loading/title.png, the website's wordmark
//     rendered once on a transparent background (the site's own CSS, through
//     headless Chrome), drawn dead centre at kTitleW of the screen's width;
//   * the BAR is drawn here: a gold pill under the title.
//
// ITS OWN THREAD, ITS OWN WINDOW, FROM THE FIRST LINE OF main(). The load it
// covers is the Falcor device, Streamline, the models and the world -- the
// main thread is busy for all of it, so nothing on it could animate a bar.
// The window is borderless over the primary monitor, TOPMOST (Falcor's own
// black window comes up underneath it) and NOACTIVATE, so the game window is
// the one with the focus when this goes.
//
// THE BAR IS A GUESS, AND AN HONEST ONE: nothing here knows how much of the
// load is left. It runs on the clock against the last load's measured length
// (kept in %TEMP%/voxelbit-cache/loadtime.txt), and on the count of loadMark
// milestones against the last load's count, whichever is further; it holds
// short of full until the first frame is up, then fills and the screen goes.
//
// NEVER UNDER --background OR A TEST: main.cpp only starts it for a real,
// visible launch (see NEVER put the game on screen).
// -----------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <windows.h>
#include <objidl.h>
// gdiplus.h uses min and max unqualified, and NOMINMAX (Falcor's) takes the
// macros away.
namespace Gdiplus {
using std::max;
using std::min;
}   // namespace Gdiplus
#include <gdiplus.h>

#include <atomic>
#include <cctype>
#include <memory>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "core/loadtrace.h"

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "msimg32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace v2 {

class Splash {
  public:
    static Splash &get() {
        static Splash s;
        return s;
    }

    // `dir` holds bg_* and title.png. Returns at once; the window is up a few
    // milliseconds later.
    // `windowed` (--loading-window): W x H, centred, and then wherever the
    // game's own window is -- see followGame. Otherwise the whole monitor.
    void start(const std::string &dir, bool windowed = false, int W = 1920, int H = 1080) {
        if (th_.joinable()) return;
        dir_ = dir;
        windowed_ = windowed;
        winW_ = W;
        winH_ = H;
        t0_ = std::chrono::steady_clock::now();
        th_ = std::thread([this] { run(); });
    }

    // The first frame is on screen: fill the bar and go. Does not wait.
    void finish() { done_ = true; }
    // Up and not yet told to go -- the game holds its window back while it is.
    bool active() const { return th_.joinable() && !done_; }

    ~Splash() {
        done_ = true;
        if (th_.joinable()) th_.join();
    }

  private:
    static constexpr float kTitleW = 0.345f;     // of the screen's width (0.46, then 25% smaller -- user 2026-09-28)
    static constexpr float kBarW = 0.30f;        // ditto
    static constexpr float kBarH = 0.028f;       // of the screen's height (2x, user 2026-09-28)
    static constexpr float kBarGap = 0.045f;     // under the title, of the height
    static constexpr double kHoldS = 6.0;        // one background, then the next
    static constexpr double kFadeS = 1.2;        // ...crossing over this long
    static constexpr DWORD kUserSwitchMs = 500;  // input this recent: the user switched away

    std::thread th_;
    std::atomic<bool> done_{false};
    std::string dir_;
    bool windowed_ = false;
    int winW_ = 1920, winH_ = 1080;
    std::chrono::steady_clock::time_point t0_;

    static std::filesystem::path cachePath() {
        std::error_code ec;
        return std::filesystem::temp_directory_path(ec) / "voxelbit-cache" / "loadtime.txt";
    }
    // Seconds and milestones the last load took; a first launch guesses.
    static void lastLoad(double *secs, int *marks) {
        *secs = 25.0;
        *marks = 40;
        std::ifstream f(cachePath());
        double s = 0.0;
        int m = 0;
        if (f >> s >> m) {
            if (s > 2.0 && s < 600.0) *secs = s;
            if (m > 4 && m < 1000) *marks = m;
        }
    }
    static void saveLoad(double secs, int marks) {
        std::error_code ec;
        std::filesystem::create_directories(cachePath().parent_path(), ec);
        std::ofstream f(cachePath(), std::ios::trunc);
        if (f) f << secs << " " << marks << "\n";
    }

    // One background with the title laid over it, at screen size, as a DIB --
    // so a frame is a BitBlt, not a rescale.
    struct Layer {
        HBITMAP bmp = nullptr;
        HDC dc = nullptr;
        HGDIOBJ old = nullptr;
    };
    static Layer makeLayer(HDC screen, int W, int H) {
        Layer l;
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = W;
        bi.bmiHeader.biHeight = -H;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void *bits = nullptr;
        l.bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        l.dc = CreateCompatibleDC(screen);
        if (l.bmp && l.dc) l.old = SelectObject(l.dc, l.bmp);
        return l;
    }
    static void freeLayer(Layer &l) {
        if (l.dc && l.old) SelectObject(l.dc, l.old);
        if (l.dc) DeleteDC(l.dc);
        if (l.bmp) DeleteObject(l.bmp);
        l = Layer{};
    }

    // WHERE THE LETTERS ARE in the wordmark, in its own pixels: the columns
    // whose alpha passes half. title.png carries a drop shadow and a soft
    // edge past the glyphs (they span 15..2119 of 2178), so sizing the IMAGE
    // to the bar left the word visibly longer than it. False if unreadable.
    static bool glyphSpan(Gdiplus::Bitmap &b, int *x0, int *x1) {
        using namespace Gdiplus;
        const UINT w = b.GetWidth(), h = b.GetHeight();
        Rect r(0, 0, INT(w), INT(h));
        BitmapData d{};
        if (b.LockBits(&r, ImageLockModeRead, PixelFormat32bppARGB, &d) != Ok) return false;
        int lo = int(w), hi = -1;
        for (UINT y = 0; y < h; ++y) {
            const uint8_t *row = static_cast<const uint8_t *>(d.Scan0) + size_t(y) * size_t(d.Stride);
            for (UINT x = 0; x < w; ++x)
                if (row[x * 4 + 3] > 128) {
                    lo = std::min(lo, int(x));
                    hi = std::max(hi, int(x));
                }
        }
        b.UnlockBits(&d);
        if (hi < lo) return false;
        *x0 = lo, *x1 = hi;
        return true;
    }

    // A pill: two half circles joined by a straight run.
    static void pill(Gdiplus::GraphicsPath &p, float x, float y, float w, float h) {
        if (w < h) w = h;
        p.AddArc(x, y, h, h, 90.0f, 180.0f);
        p.AddArc(x + w - h, y, h, h, 270.0f, 180.0f);
        p.CloseFigure();
    }

    // EVERYTHING ONE FRAME IS MADE FROM: a layer per background (covered,
    // scrimmed, titled -- at screen size, so a frame is a BitBlt), the frame
    // being built, and where the bar goes.
    struct Scene {
        int W = 0, H = 0;
        std::vector<Layer> layers;
        Layer frame;
        float bx = 0, by = 0, bw = 0, bh = 0;
    };

    static bool buildScene(const std::string &dir, int W, int H, Scene *sc) {
        using namespace Gdiplus;
        sc->W = W;
        sc->H = H;
        std::vector<std::filesystem::path> bgFiles;
        std::error_code ec;
        for (const auto &e : std::filesystem::directory_iterator(dir, ec)) {
            const std::string n = e.path().filename().string();
            std::string ext = e.path().extension().string();
            for (char &ch : ext) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            if (n.rfind("bg_", 0) == 0 && (ext == ".jpg" || ext == ".jpeg" || ext == ".png"))
                bgFiles.push_back(e.path());
        }
        std::sort(bgFiles.begin(), bgFiles.end());
        std::unique_ptr<Bitmap> title(Bitmap::FromFile((std::filesystem::path(dir) / "title.png").wstring().c_str()));
        if (title && title->GetLastStatus() != Ok) title.reset();

        // THE TITLE, DEAD CENTRE -- AND THE WORD AS LONG AS THE BAR (user
        // 2026-09-28: "shrink the voxelbit text on the loading screen to be the
        // same length as the loading bar"). Scaled so the LETTERS span kBarW
        // (see glyphSpan), and shifted so the letters, not the image with its
        // shadow, sit on the centre line above the bar. kTitleW is the
        // fallback when the image cannot be measured.
        float tw = float(W) * kTitleW, tx = 0.5f * (float(W) - tw);
        if (title) {
            int gx0 = 0, gx1 = 0;
            if (glyphSpan(*title, &gx0, &gx1)) {
                const float s = float(W) * kBarW / float(gx1 - gx0 + 1);
                tw = float(title->GetWidth()) * s;
                tx = 0.5f * float(W) - 0.5f * float(gx0 + gx1 + 1) * s;
            }
        }
        const float th = title ? tw * float(title->GetHeight()) / float(std::max(1u, title->GetWidth())) : 0.0f;
        const float ty = 0.5f * (float(H) - th);
        sc->bw = float(W) * kBarW;
        sc->bh = std::max(6.0f, float(H) * kBarH);
        sc->bx = 0.5f * (float(W) - sc->bw);
        sc->by = ty + th + float(H) * kBarGap;

        HDC screen = GetDC(nullptr);
        for (const auto &f : bgFiles) {
            std::unique_ptr<Bitmap> bg(Bitmap::FromFile(f.wstring().c_str()));
            if (!bg || bg->GetLastStatus() != Ok) continue;
            Layer l = makeLayer(screen, W, H);
            if (!l.dc) continue;
            Graphics g(l.dc);
            g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
            g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
            // COVER: fill the screen, crop the overflow evenly.
            const float s = std::max(float(W) / float(bg->GetWidth()), float(H) / float(bg->GetHeight()));
            const float dw = float(bg->GetWidth()) * s, dh = float(bg->GetHeight()) * s;
            g.DrawImage(bg.get(), RectF(0.5f * (float(W) - dw), 0.5f * (float(H) - dh), dw, dh));
            // THE WEBSITE'S SCRIM: a soft dark well behind the words, the
            // corners left alone, so the title reads over any biome.
            {
                GraphicsPath well;
                const float ew = float(W) * 0.78f, eh = float(H) * 0.62f;
                well.AddEllipse(0.5f * (float(W) - ew), 0.5f * (float(H) - eh), ew, eh);
                PathGradientBrush br(&well);
                br.SetCenterColor(Color(120, 5, 7, 10));
                Color edge(0, 5, 7, 10);
                int n = 1;
                br.SetSurroundColors(&edge, &n);
                g.FillPath(&br, &well);
            }
            if (title) g.DrawImage(title.get(), RectF(tx, ty, tw, th));
            sc->layers.push_back(l);
        }
        if (sc->layers.empty()) {   // no pictures: the title on the site's near-black
            Layer l = makeLayer(screen, W, H);
            if (l.dc) {
                Graphics g(l.dc);
                SolidBrush bk(Color(255, 5, 7, 10));
                g.FillRectangle(&bk, 0, 0, W, H);
                if (title) {
                    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
                    g.DrawImage(title.get(), RectF(tx, ty, tw, th));
                }
                sc->layers.push_back(l);
            }
        }
        sc->frame = makeLayer(screen, W, H);
        ReleaseDC(nullptr, screen);
        return !sc->layers.empty() && sc->frame.dc;
    }

    static void freeScene(Scene *sc) {
        for (Layer &l : sc->layers) freeLayer(l);
        sc->layers.clear();
        freeLayer(sc->frame);
    }

    // One frame into sc->frame: the background of the moment (and the next one
    // fading in), then the bar, `shown` of the way full.
    static void drawFrame(Scene &sc, double t, float shown) {
        using namespace Gdiplus;
        const int W = sc.W, H = sc.H;
        const size_t nl = sc.layers.size();
        const double cycle = kHoldS + kFadeS;
        const size_t cur = nl > 1 ? size_t(t / cycle) % nl : 0;
        const double into = nl > 1 ? std::fmod(t, cycle) : 0.0;
        BitBlt(sc.frame.dc, 0, 0, W, H, sc.layers[cur].dc, 0, 0, SRCCOPY);
        if (nl > 1 && into > kHoldS) {
            const double a = (into - kHoldS) / kFadeS;
            BLENDFUNCTION bf = {AC_SRC_OVER, 0, BYTE(std::clamp(a, 0.0, 1.0) * 255.0), 0};
            AlphaBlend(sc.frame.dc, 0, 0, W, H, sc.layers[(cur + 1) % nl].dc, 0, 0, W, H, bf);
        }
        // THE BAR: a dark pill with a gold rim, and a gold pill in it.
        Graphics g(sc.frame.dc);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
        GraphicsPath track;
        pill(track, sc.bx, sc.by, sc.bw, sc.bh);
        SolidBrush trackBr(Color(150, 8, 10, 14));
        g.FillPath(&trackBr, &track);
        Pen rim(Color(110, 255, 215, 106), std::max(1.0f, sc.bh * 0.12f));
        g.DrawPath(&rim, &track);
        const float fw = std::max(sc.bh, sc.bw * std::clamp(shown, 0.0f, 1.0f));
        GraphicsPath fill;
        pill(fill, sc.bx, sc.by, fw, sc.bh);
        LinearGradientBrush gold(PointF(0.0f, sc.by), PointF(0.0f, sc.by + sc.bh), Color(255, 255, 230, 168),
                                 Color(255, 184, 134, 46));
        const Color stops[3] = {Color(255, 255, 238, 194), Color(255, 240, 192, 96), Color(255, 171, 125, 49)};
        const REAL pos[3] = {0.0f, 0.45f, 1.0f};
        gold.SetInterpolationColors(stops, pos, 3);
        g.FillPath(&gold, &fill);
    }

  public:
    // ONE FRAME TO A PNG, WITH NO WINDOW -- how the screen is checked without
    // putting anything on anybody's desktop (tests/splash_probe.cpp).
    static bool renderPreview(const std::string &dir, const std::string &outPng, int W, int H, double t,
                              float shown) {
        using namespace Gdiplus;
        GdiplusStartupInput gsi;
        ULONG_PTR tok = 0;
        if (GdiplusStartup(&tok, &gsi, nullptr) != Ok) return false;
        bool ok = false;
        {
            Scene sc;
            if (buildScene(dir, W, H, &sc)) {
                drawFrame(sc, t, shown);
                Bitmap out(sc.frame.bmp, nullptr);
                UINT num = 0, size = 0;
                GetImageEncodersSize(&num, &size);
                std::vector<BYTE> buf(size);
                ImageCodecInfo *codecs = reinterpret_cast<ImageCodecInfo *>(buf.data());
                GetImageEncoders(num, size, codecs);
                for (UINT k = 0; k < num; ++k)
                    if (std::wstring(codecs[k].MimeType) == L"image/png") {
                        const std::wstring w = std::filesystem::path(outPng).wstring();
                        ok = out.Save(w.c_str(), &codecs[k].Clsid, nullptr) == Ok;
                        break;
                    }
            }
            freeScene(&sc);
        }
        GdiplusShutdown(tok);
        return ok;
    }

  private:
    void run() {
        // PHYSICAL PIXELS: an unaware thread would get a scaled-down screen and
        // a blurry upscaled window on a 150% display.
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        Gdiplus::GdiplusStartupInput gsi;
        ULONG_PTR tok = 0;
        if (Gdiplus::GdiplusStartup(&tok, &gsi, nullptr) != Gdiplus::Ok) return;
        {
            Scene sc;
            const int SW = GetSystemMetrics(SM_CXSCREEN), SH = GetSystemMetrics(SM_CYSCREEN);
            // WINDOWED: the game's size, centred, until the game's window is
            // there to follow. The picture is re-cropped from its middle at
            // whatever size that turns out to be -- see buildScene's COVER.
            const int W = windowed_ ? std::min(winW_, SW) : SW;
            const int H = windowed_ ? std::min(winH_, SH) : SH;
            // IN THE MIDDLE OF THE SCREEN, and it stays there (user 2026-09-29:
            // "it should fit the middle of my screen like it has been"). It
            // opened on the game's SAVED frame for one build and landed off to
            // one side wherever the window was last left; the jump it was
            // meant to fix is fixed by the loop instead -- it does not follow
            // a game window nobody can see.
            const int X = windowed_ ? (SW - W) / 2 : 0, Y = windowed_ ? (SH - H) / 2 : 0;
            if (W > 0 && H > 0 && buildScene(dir_, W, H, &sc)) runWindow(sc, X, Y);
            freeScene(&sc);
        }
        Gdiplus::GdiplusShutdown(tok);
    }

    // THE GAME'S OWN WINDOW, once Falcor has made it: a visible top-level
    // window of this process that is not the splash and has a caption.
    static HWND findGame(HWND self) {
        struct Q {
            HWND self, found;
            DWORD pid;
        } q{self, nullptr, GetCurrentProcessId()};
        EnumWindows(
            [](HWND w, LPARAM lp) -> BOOL {
                Q &qq = *reinterpret_cast<Q *>(lp);
                DWORD pid = 0;
                GetWindowThreadProcessId(w, &pid);
                if (pid != qq.pid || w == qq.self) return TRUE;
                // FALCOR'S WINDOW IS GLFW'S, AND IT IS HIDDEN WHILE THE GAME
                // LOADS (FALCOR_WINDOW_START_HIDDEN -- see main.cpp): found by
                // its class, visible or not, so the splash already sits where
                // the game will be when it is shown. Anything else has to be a
                // visible window with a caption.
                // ...AND NOT GLFW'S HELPER, which is the same class: a hidden,
                // captionless window a few pixels across at 0,0. The splash
                // followed THAT for a frame at 1.65 s (splash.log, user
                // 2026-09-28: "the screen still dissapears very briefly at the
                // start") and shrank to 232 x 64 in the corner. The game's own
                // window has a caption and a real size, hidden or not.
                char cls[32] = {};
                GetClassNameA(w, cls, int(sizeof(cls)));
                if (std::string(cls) == "GLFW30") {
                    RECT cr = {};
                    GetClientRect(w, &cr);
                    const bool captioned = (GetWindowLongW(w, GWL_STYLE) & WS_CAPTION) == WS_CAPTION;
                    if (captioned && cr.right - cr.left >= 320 && cr.bottom - cr.top >= 200) {
                        qq.found = w;
                        return FALSE;
                    }
                    return TRUE;
                }
                if (!IsWindowVisible(w)) return TRUE;
                if ((GetWindowLongW(w, GWL_STYLE) & WS_CAPTION) != WS_CAPTION) return TRUE;
                qq.found = w;
                return FALSE;
            },
            reinterpret_cast<LPARAM>(&q));
        return q.found;
    }

    void runWindow(Scene &sc, int X, int Y) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"voxelbitSplash";
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        // FULLSCREEN IS TOPMOST (Falcor's black window comes up under it);
        // WINDOWED IS NOT -- once the game's window is up it keeps itself directly
        // above that one in the z-order, and below everything else on the
        // desktop. (NOT by ownership -- see the note in the loop.)
        const DWORD ex = (windowed_ ? 0 : WS_EX_TOPMOST) | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        HWND hwnd = CreateWindowExW(ex, wc.lpszClassName, L"voxelbit", WS_POPUP, X, Y, sc.W, sc.H, nullptr,
                                    nullptr, wc.hInstance, nullptr);
        if (!hwnd) return;
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        int curX = X, curY = Y;
        bool hidden = false;
        bool topmost = !windowed_;
        HWND prevFg = GetForegroundWindow();   // see TOPMOST FOR THE WHOLE LOAD
        bool userAway = false;
        // WHAT IT SAW, twice a second -- %TEMP%/voxelbit-cache/splash.log,
        // rewritten every launch. A loading screen misbehaves on somebody's
        // desktop, where nothing else can watch it; this is the witness.
        std::FILE *log = nullptr;
        {
            std::error_code lec;
            std::filesystem::create_directories(cachePath().parent_path(), lec);
            if (_wfopen_s(&log, (cachePath().parent_path() / "splash.log").wstring().c_str(), L"w") != 0)
                log = nullptr;
        }
        double nextLog = 0.0;
        HWND lastFg = nullptr;   // ...and every change of foreground, the moment it happens
        int frames = 0;

        double lastS = 25.0;
        int lastM = 40;
        lastLoad(&lastS, &lastM);
        const int marks0 = loadMarkCount().load();
        float shown = 0.0f;
        double doneAt = -1.0;
        auto prev = std::chrono::steady_clock::now();
        for (;;) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            // A DIALOG OF OURS COMES FIRST: an error box raised during the load
            // would be under a topmost splash, and the load would look hung.
            {
                HWND fg = GetForegroundWindow();
                DWORD pid = 0;
                if (fg && fg != hwnd) GetWindowThreadProcessId(fg, &pid);
                char cls[16] = {};
                if (pid == GetCurrentProcessId() && GetClassNameA(fg, cls, int(sizeof(cls))) &&
                    std::string(cls) == "#32770")
                    break;
            }
            // -- WINDOWED: OVER THE GAME'S CLIENT AREA, WHEREVER IT IS ----------
            // Moved, resized (re-cropped at the new size), hidden while the
            // game is minimised.
            if (windowed_) {
                // -- TOPMOST WHILE THE GAME HAS THE FOCUS, AND ONLY THEN --------
                // The z-order slot below is the polite version; this is the one
                // that cannot lose. While any window of this process is in front
                // the splash is topmost, so nothing of the game's can come up
                // over it; the moment another program is in front it steps down
                // to an ordinary window, and does not cover that program.
                //
                // -- ...AND TOPMOST FOR THE WHOLE LOAD UNLESS THE USER LEAVES --
                // (user 2026-09-28: "the loading screen is still dissapearing
                // briefly".) splash.log: at 5.28 s the foreground went to Chrome
                // with nobody touching anything -- Windows handing the focus on
                // as the launcher's consoles came and went -- and Chrome came up
                // over the splash, which had stepped down because the foreground
                // was not ours. The splash never HAS the focus (it is
                // NOACTIVATE), so "ours" was the wrong test on its own. Now a
                // change of foreground is the USER'S only if a key or a click
                // came in the last kUserSwitchMs; only then does the splash step
                // down, and it goes back up when one of our windows is in front.
                {
                    HWND fg = GetForegroundWindow();
                    DWORD fpid = 0;
                    if (fg) GetWindowThreadProcessId(fg, &fpid);
                    const bool ours = fpid == GetCurrentProcessId();
                    if (fg != prevFg) {
                        prevFg = fg;
                        if (ours) {
                            userAway = false;
                        } else if (fg) {
                            LASTINPUTINFO li = {};
                            li.cbSize = sizeof(li);
                            const bool input = GetLastInputInfo(&li) &&
                                               GetTickCount() - li.dwTime < kUserSwitchMs;
                            userAway = input;
                        }
                    }
                    const bool want = !userAway;
                    // THE WINDOW'S OWN BIT, NOT A VARIABLE ABOUT IT -- the lie
                    // described below is exactly a variable that drifted.
                    topmost = (GetWindowLongW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
                    if (want != topmost) {
                        SetWindowPos(hwnd, want ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                        topmost = want;
                    }
                }
                // ONLY A GAME WINDOW YOU CAN SEE IS FOLLOWED -- it is hidden for
                // the whole load (FALCOR_WINDOW_START_HIDDEN) and gets moved
                // while hidden, and following it there was the jump. Nor once
                // the splash has been told to go.
                HWND game = done_ ? nullptr : findGame(hwnd);
                if (game && !IsWindowVisible(game) && !IsIconic(game)) game = nullptr;
                if (game) {
                    // NOT OWNED BY IT: making the game's window the owner ties
                    // this thread's input queue to the main thread's, which
                    // pumps nothing while it loads.
                    //
                    // AND NOT SLOTTED IN "JUST ABOVE IT" EITHER (user 2026-09-28:
                    // "nope the loading screen is still disspaering"). That was
                    // SetWindowPos(hwnd, <the window above the game>) -- and
                    // inserting a window after an ordinary window STRIPS ITS
                    // TOPMOST, silently: the splash went in under whatever was
                    // above the game (Chrome) while `topmost` still said true,
                    // and splash.log said "topmost" over a screen that was not.
                    // The game's window is hidden for the whole load now, so
                    // there is nothing to sit above; the topmost rule is all of it.
                    if (IsIconic(game)) {
                        if (!hidden) ShowWindow(hwnd, SW_HIDE);
                        hidden = true;
                    } else {
                        RECT rc = {};
                        GetClientRect(game, &rc);
                        POINT o = {0, 0};
                        ClientToScreen(game, &o);
                        const int gw = rc.right - rc.left, gh = rc.bottom - rc.top;
                        if (gw >= 320 && gh >= 200) {   // never shrink to a stray
                            const bool resized = gw != sc.W || gh != sc.H;
                            if (resized) {
                                freeScene(&sc);
                                if (!buildScene(dir_, gw, gh, &sc)) break;
                            }
                            if (resized || hidden || o.x != curX || o.y != curY) {
                                SetWindowPos(hwnd, nullptr, o.x, o.y, gw, gh, SWP_NOACTIVATE | SWP_NOZORDER | SWP_SHOWWINDOW);
                                curX = o.x;
                                curY = o.y;
                                hidden = false;
                            }
                        }
                    }
                }
            }
            const auto now = std::chrono::steady_clock::now();
            const double t = std::chrono::duration<double>(now - t0_).count();
            const float dt = std::min(0.1f, std::chrono::duration<float>(now - prev).count());
            prev = now;

            // WHERE THE BAR IS GOING -- see the note at the top.
            float target;
            if (done_) {
                if (doneAt < 0.0) {
                    doneAt = t;
                    saveLoad(t, loadMarkCount().load() - marks0);
                }
                target = 1.0f;
            } else {
                const float byClock = float(t / lastS);
                const float byMarks = float(loadMarkCount().load() - marks0) / float(lastM);
                target = std::min(0.96f, std::max(byClock, byMarks));
            }
            shown += (target - shown) * std::min(1.0f, dt * (done_ ? 10.0f : 4.0f));

            drawFrame(sc, t, shown);
            HDC wdc = GetDC(hwnd);
            BitBlt(wdc, 0, 0, sc.W, sc.H, sc.frame.dc, 0, 0, SRCCOPY);
            ReleaseDC(hwnd, wdc);
            ++frames;

            if (log) {
                HWND nf = GetForegroundWindow();
                if (nf != lastFg) {
                    lastFg = nf;
                    DWORD np = 0;
                    if (nf) GetWindowThreadProcessId(nf, &np);
                    char ncls[64] = {};
                    if (nf) GetClassNameA(nf, ncls, int(sizeof(ncls)));
                    std::fprintf(log, "%6.2fs FOREGROUND -> %p %s (%s)\n", t, (void *)nf, ncls,
                                 np == GetCurrentProcessId() ? "ours" : "other");
                }
            }
            if (log && t >= nextLog) {
                nextLog = t + 0.5;
                HWND game = findGame(hwnd);
                RECT gr = {}, sr = {};
                if (game) GetWindowRect(game, &gr);
                GetWindowRect(hwnd, &sr);
                HWND fg = GetForegroundWindow();
                DWORD fpid = 0;
                if (fg) GetWindowThreadProcessId(fg, &fpid);
                char fcls[64] = {};
                if (fg) GetClassNameA(fg, fcls, int(sizeof(fcls)));
                std::fprintf(log,
                             "%6.2fs frames %5d bar %.2f  game %p %s%s rect %ld,%ld %ldx%ld  splash %ld,%ld "
                             "%ldx%ld%s%s  above-game %d  fg %p %s (%s)\n",
                             t, frames, double(shown), (void *)game, game && IsWindowVisible(game) ? "visible" : "-",
                             game && IsIconic(game) ? " iconic" : "", gr.left, gr.top, gr.right - gr.left,
                             gr.bottom - gr.top, sr.left, sr.top, sr.right - sr.left, sr.bottom - sr.top,
                             IsWindowVisible(hwnd) ? "" : " HIDDEN", topmost ? " topmost" : "",
                             game ? int(GetWindow(game, GW_HWNDPREV) == hwnd) : -1, (void *)fg, fcls,
                             fpid == GetCurrentProcessId() ? "ours" : "other");
                std::fflush(log);
            }

            // GONE once the bar has filled after the first frame.
            if (done_ && (shown > 0.995f || t - doneAt > 0.6)) break;
            Sleep(16);
        }
        if (log) std::fclose(log);
        DestroyWindow(hwnd);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
    }
};

}   // namespace v2
