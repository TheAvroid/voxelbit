// ---------------------------------------------------------------------------
// splash_linux.cpp -- the Linux loading screen: the Windows one's look (platform/splash.h, the #else half) drawn by
// hand into an X11 window. Read the Linux note at the top of splash.h first. (The native port, 2026-11-04; the
// v1.5-style still it replaced -- bg_01.jpg, title, a flat white bar -- was the user's "using v1.5 loading screen".)
//
// What maps to what, so the two can be kept in step:
//   Windows                         here
//   SplashVideoFeed (Media Found.)  Feed: ffmpeg -stream_loop -1 decoding to raw BGRA on a pipe, a ring ahead
//   coverBilinear on SplashRowPool  coverBilinear on std::threads (the same fixed-point lerp)
//   drawVoxelBar / voxelCube (GDI+) drawVoxelBar / voxelCube: convex fills with edge coverage, strokes by distance
//   pixelWord                       pixelWord, the same 5 x 6 face (ui/holofont.h)
//   PlaySoundW(tick.wav)            miniaudio's engine (the game's own audio is not up yet either)
//   drawCaption (its own top bar)   the window manager's title bar -- the game's window has the same one
//   lastLoad / saveLoad / cold      the same, in /tmp/voxelbit-cache (temp_directory_path)
// Built on Linux only (CMakeLists).
// ---------------------------------------------------------------------------
#include "platform/splash.h"

#include "core/loadtrace.h"      // loadMarkCount -- the load's milestones, for the bar
#include "platform/mfvideo.h"    // vb::ff::Proc / vb::ff::tool, and VideoReader for the video's size and rate
#include "ui/holofont.h"         // the game's own 5 x 6 face
#include "Utils/Image/Bitmap.h"
#include "miniaudio.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/XShm.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#include <unistd.h>

#include <algorithm>
#include <condition_variable>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>

namespace v2 {

// An image file as RGBA8, top-down; empty when it cannot be read
Splash::Rgba Splash::load(const std::string &path) {
    Rgba out;
    try {
        auto bmp = Falcor::Bitmap::createFromFile(path, true);
        if (!bmp) return out;
        const int w = int(bmp->getWidth()), h = int(bmp->getHeight());
        const auto fmt = bmp->getFormat();
        const uint32_t pitch = bmp->getRowPitch();
        const uint8_t *src = bmp->getData();
        const int bpp = int(pitch / uint32_t(w));
        const bool bgr = fmt == Falcor::ResourceFormat::BGRA8Unorm || fmt == Falcor::ResourceFormat::BGRX8Unorm ||
                         fmt == Falcor::ResourceFormat::BGRA8UnormSrgb || fmt == Falcor::ResourceFormat::BGRX8UnormSrgb;
        if (bpp != 4 && bpp != 3) return out;
        out.w = w, out.h = h, out.px.resize(size_t(w) * size_t(h) * 4);
        const bool hasA = bpp == 4 && fmt != Falcor::ResourceFormat::BGRX8Unorm &&
                          fmt != Falcor::ResourceFormat::BGRX8UnormSrgb;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const uint8_t *p = src + size_t(y) * pitch + size_t(x) * size_t(bpp);
                uint8_t *q = &out.px[(size_t(y) * size_t(w) + size_t(x)) * 4];
                q[0] = bgr ? p[2] : p[0], q[1] = p[1], q[2] = bgr ? p[0] : p[2];
                q[3] = hasA ? p[3] : 255;
            }
    } catch (...) {
        out = {};
    }
    return out;
}

namespace {

// ---- the canvas: the window's pixels, 0xFFRRGGBB (X11's 24-bit TrueColor, little-endian BGRX) ----------------------
struct Canvas {
    uint32_t *px = nullptr;
    int W = 0, H = 0;
};
struct C {   // a colour with its opacity, 0..255 each -- Gdiplus::Color(a, r, g, b)'s order
    float a, r, g, b;
};
inline void blend(Canvas &c, int x, int y, const C &k, float cov) {
    const float a = k.a / 255.0f * cov;
    if (a <= 0.0f) return;
    uint32_t &d = c.px[size_t(y) * size_t(c.W) + size_t(x)];
    const float dr = float((d >> 16) & 255), dg = float((d >> 8) & 255), db = float(d & 255);
    d = 0xFF000000u | uint32_t(dr + (k.r - dr) * a + 0.5f) << 16 | uint32_t(dg + (k.g - dg) * a + 0.5f) << 8 |
        uint32_t(db + (k.b - db) * a + 0.5f);
}

// A CONVEX polygon's fill, anti-aliased: a pixel well inside every edge is covered, one well outside any is not, and
// only those in between are sampled 4 x 4 -- the bar's ten cubes are thirty small polygons, so this stays cheap.
// `colour(py)` gives the colour at a height (the faces' vertical gradient).
void fillConvex(Canvas &c, const float (*p)[2], int n, const std::function<C(float)> &colour) {
    float area = 0.0f;
    for (int i = 0; i < n; ++i) area += p[i][0] * p[(i + 1) % n][1] - p[(i + 1) % n][0] * p[i][1];
    const float sgn = area >= 0.0f ? 1.0f : -1.0f;
    float nx[8], ny[8], nd[8];   // inward unit normals: dist = nx*x + ny*y + nd
    for (int i = 0; i < n; ++i) {
        const float ex = p[(i + 1) % n][0] - p[i][0], ey = p[(i + 1) % n][1] - p[i][1];
        const float len = std::max(1e-6f, std::sqrt(ex * ex + ey * ey));
        nx[i] = -ey / len * sgn, ny[i] = ex / len * sgn;
        nd[i] = -(nx[i] * p[i][0] + ny[i] * p[i][1]);
    }
    float x0 = p[0][0], x1 = x0, y0 = p[0][1], y1 = y0;
    for (int i = 1; i < n; ++i) x0 = std::min(x0, p[i][0]), x1 = std::max(x1, p[i][0]), y0 = std::min(y0, p[i][1]), y1 = std::max(y1, p[i][1]);
    const int X0 = std::max(0, int(std::floor(x0))), X1 = std::min(c.W - 1, int(std::ceil(x1)));
    const int Y0 = std::max(0, int(std::floor(y0))), Y1 = std::min(c.H - 1, int(std::ceil(y1)));
    auto inside = [&](float x, float y) {
        for (int i = 0; i < n; ++i)
            if (nx[i] * x + ny[i] * y + nd[i] < 0.0f) return false;
        return true;
    };
    for (int y = Y0; y <= Y1; ++y) {
        const C k = colour(float(y) + 0.5f);
        for (int x = X0; x <= X1; ++x) {
            float m = 1e9f;
            for (int i = 0; i < n; ++i) m = std::min(m, nx[i] * (float(x) + 0.5f) + ny[i] * (float(y) + 0.5f) + nd[i]);
            float cov;
            if (m >= 0.71f) cov = 1.0f;
            else if (m <= -0.71f) continue;
            else {
                int hits = 0;
                for (int sy = 0; sy < 4; ++sy)
                    for (int sx = 0; sx < 4; ++sx) hits += inside(float(x) + (float(sx) + 0.5f) / 4.0f, float(y) + (float(sy) + 0.5f) / 4.0f);
                cov = float(hits) / 16.0f;
            }
            blend(c, x, y, k, cov);
        }
    }
}
void fillConvex(Canvas &c, const float (*p)[2], int n, const C &k) {
    fillConvex(c, p, n, [&](float) { return k; });
}
// A closed outline `w` pixels wide, its coverage by distance to the nearest edge (GDI+'s DrawPolygon, near enough)
void strokeClosed(Canvas &c, const float (*p)[2], int n, float w, const C &k) {
    float x0 = p[0][0], x1 = x0, y0 = p[0][1], y1 = y0;
    for (int i = 1; i < n; ++i) x0 = std::min(x0, p[i][0]), x1 = std::max(x1, p[i][0]), y0 = std::min(y0, p[i][1]), y1 = std::max(y1, p[i][1]);
    const float r = 0.5f * w + 1.0f;
    const int X0 = std::max(0, int(std::floor(x0 - r))), X1 = std::min(c.W - 1, int(std::ceil(x1 + r)));
    const int Y0 = std::max(0, int(std::floor(y0 - r))), Y1 = std::min(c.H - 1, int(std::ceil(y1 + r)));
    for (int y = Y0; y <= Y1; ++y)
        for (int x = X0; x <= X1; ++x) {
            const float px = float(x) + 0.5f, py = float(y) + 0.5f;
            float best = 1e9f;
            for (int i = 0; i < n; ++i) {
                const float ax = p[i][0], ay = p[i][1], bx = p[(i + 1) % n][0], by = p[(i + 1) % n][1];
                const float vx = bx - ax, vy = by - ay;
                const float t = std::clamp(((px - ax) * vx + (py - ay) * vy) / std::max(1e-6f, vx * vx + vy * vy), 0.0f, 1.0f);
                const float dx = px - (ax + vx * t), dy = py - (ay + vy * t);
                best = std::min(best, std::sqrt(dx * dx + dy * dy));
            }
            const float cov = std::clamp(0.5f * w + 0.5f - best, 0.0f, 1.0f);
            if (cov > 0.0f) blend(c, x, y, k, cov);
        }
}
// An axis-aligned rectangle with fractional edges (each pixel by the share of it the rectangle covers)
void fillRect(Canvas &c, float x, float y, float w, float h, const C &k) {
    const int X0 = std::max(0, int(std::floor(x))), X1 = std::min(c.W - 1, int(std::ceil(x + w)) - 1);
    const int Y0 = std::max(0, int(std::floor(y))), Y1 = std::min(c.H - 1, int(std::ceil(y + h)) - 1);
    for (int Y = Y0; Y <= Y1; ++Y) {
        const float cy = std::min(float(Y + 1), y + h) - std::max(float(Y), y);
        for (int X = X0; X <= X1; ++X) {
            const float cx = std::min(float(X + 1), x + w) - std::max(float(X), x);
            if (cx > 0.0f && cy > 0.0f) blend(c, X, Y, k, cx * cy);
        }
    }
}

// ---- the game's 3D voxel bar -- splash.h's drawVoxelBar, the same numbers ------------------------------------------
void voxelCube(Canvas &c, float x, float y, float f, float d, const C &top, const C &face, const C &faceLo, const C &side,
               const C &edge) {
    const float tp[4][2] = {{x, y}, {x + d, y - d}, {x + f + d, y - d}, {x + f, y}};
    const float sp[4][2] = {{x + f, y}, {x + f + d, y - d}, {x + f + d, y + f - d}, {x + f, y + f}};
    const float fp[4][2] = {{x, y}, {x + f, y}, {x + f, y + f}, {x, y + f}};
    fillConvex(c, tp, 4, top);
    fillConvex(c, sp, 4, side);
    fillConvex(c, fp, 4, [&](float py) {   // (LinearGradientBrush, top to bottom)
        const float t = std::clamp((py - y) / std::max(1.0f, f), 0.0f, 1.0f);
        return C{face.a + (faceLo.a - face.a) * t, face.r + (faceLo.r - face.r) * t, face.g + (faceLo.g - face.g) * t,
                 face.b + (faceLo.b - face.b) * t};
    });
    const float pw = std::max(1.0f, f * 0.03f);
    strokeClosed(c, tp, 4, pw, edge);
    strokeClosed(c, sp, 4, pw, edge);
    strokeClosed(c, fp, 4, pw, edge);
}
void pixelWord(Canvas &c, const std::string &w, float x, float y, float cell, const C &ink) {
    const C shadow{110, 0, 0, 0};
    for (int pass = 0; pass < 2; ++pass) {
        const float o = pass == 0 ? cell * 0.45f : 0.0f;
        float cx = x;
        for (char ch : w) {
            const HoloGlyph *gl = nullptr;
            for (const HoloGlyph &k : kHoloFont)
                if (k.ch == ch) { gl = &k; break; }
            if (gl)
                for (int r = 0; r < kHoloFontRows; ++r)
                    for (int col = 0; col < kHoloFontCols && gl->row[r][col]; ++col)
                        if (gl->row[r][col] == '#')
                            fillRect(c, cx + float(col) * cell + o, y + float(r) * cell + o, cell * 1.02f, cell * 1.02f,
                                     pass == 0 ? shadow : ink);
            cx += float(kHoloFontAdvance) * cell;
        }
    }
}
constexpr int kBarVox = 10;
int barStop(float shown) {
    return std::clamp(int(std::lround(double(std::clamp(shown, 0.0f, 1.0f)) * double(kBarVox - 1))), 0, kBarVox - 1);
}
struct Layout {
    float bx = 0, by = 0, bw = 0;
};
void drawVoxelBar(Canvas &c, const Layout &L, double t, float shown, const std::string &word) {
    constexpr int kN = kBarVox;
    const float cell = L.bw / float(kN), f = cell * 0.9f, d = f * 0.32f;
    const float gc = cell * 0.17f;
    const float bob = float(c.H) * 0.004f * float(std::sin(1.3 * t));
    const float x0 = L.bx, y0 = L.by + bob + d;
    const int stop = barStop(shown);
    const C edge{70, 0, 0, 0};
    for (int i = 0; i < kN; ++i) {   // left to right: each voxel's face covers the side of the one before
        const float x = x0 + float(i) * cell;
        if (i < stop)
            voxelCube(c, x, y0, f, d, {255, 255, 233, 168}, {255, 249, 201, 102}, {255, 214, 152, 56}, {255, 168, 114, 38}, edge);
        else if (i > stop)
            voxelCube(c, x, y0, f, d, {70, 255, 255, 255}, {150, 16, 19, 25}, {165, 8, 10, 14}, {120, 40, 46, 56}, {90, 255, 255, 255});
        else   // the knob, white, flush with the row
            voxelCube(c, x, y0, f, d, {255, 255, 255, 255}, {255, 244, 244, 244}, {255, 214, 214, 218}, {255, 178, 178, 186}, edge);
    }
    const C ink{255, 255, 196, 82};
    const std::string pct = std::to_string(int(std::clamp(shown, 0.0f, 1.0f) * 100.0f + 0.5f)) + "%";
    const float pc = gc * 0.75f;
    const float pw = float(int(pct.size()) * kHoloFontAdvance - 1) * pc;
    const float rowMid = x0 + 0.5f * (float(kN - 1) * cell + f + d);
    pixelWord(c, pct, rowMid - 0.5f * pw, y0 + f + gc * 3.0f, pc, ink);
    if (!word.empty()) {
        const float ww = float(int(word.size()) * kHoloFontAdvance - 1) * pc;
        pixelWord(c, word, rowMid - 0.5f * ww, y0 + f + gc * 3.0f + pc * float(kHoloFontRows + 3), pc, {255, 96, 224, 96});
    }
}

// ---- a picture COVERING the canvas: splash.h's coverBilinear, the same fixed-point lerp, rows split over threads -----
inline uint32_t lerpPx(uint32_t a, uint32_t b, uint32_t w) {   // w 0..256
    const uint32_t iw = 256u - w;
    const uint32_t rb = ((((a & 0xFF00FFu) * iw) + ((b & 0xFF00FFu) * w)) >> 8) & 0xFF00FFu;
    const uint32_t ag = ((((a >> 8) & 0xFF00FFu) * iw) + (((b >> 8) & 0xFF00FFu) * w)) & 0xFF00FF00u;
    return rb | ag;
}
void coverBilinear(const uint32_t *S, int sw, int sh, Canvas &c) {
    const int W = c.W, H = c.H;
    const float sc = std::max(float(W) / float(sw), float(H) / float(sh));
    const float ox = 0.5f * (float(W) - float(sw) * sc), oy = 0.5f * (float(H) - float(sh) * sc);
    std::vector<int> xi(static_cast<size_t>(W));
    std::vector<uint32_t> xw(static_cast<size_t>(W));
    for (int X = 0; X < W; ++X) {
        const float fx = std::clamp((float(X) + 0.5f - ox) / sc - 0.5f, 0.0f, float(sw) - 1.001f);
        xi[size_t(X)] = int(fx);
        xw[size_t(X)] = uint32_t((fx - float(int(fx))) * 256.0f);
    }
    auto rows = [&](int y0, int y1) {
        std::vector<uint32_t> line(static_cast<size_t>(sw));
        for (int Y = y0; Y < y1; ++Y) {
            const float fy = std::clamp((float(Y) + 0.5f - oy) / sc - 0.5f, 0.0f, float(sh) - 1.001f);
            const int j = int(fy);
            const uint32_t wy = uint32_t((fy - float(j)) * 256.0f);
            const uint32_t *r0 = S + size_t(j) * size_t(sw), *r1 = S + size_t(std::min(j + 1, sh - 1)) * size_t(sw);
            for (int x = 0; x < sw; ++x) line[size_t(x)] = lerpPx(r0[x], r1[x], wy);
            uint32_t *o = c.px + size_t(Y) * size_t(W);
            for (int X = 0; X < W; ++X) {
                const int i = xi[size_t(X)];
                o[X] = lerpPx(line[size_t(i)], line[size_t(std::min(i + 1, sw - 1))], xw[size_t(X)]) | 0xFF000000u;
            }
        }
    };
    const int nt = int(std::max(1u, std::min(8u, std::thread::hardware_concurrency())));
    std::vector<std::thread> ts;
    for (int k = 1; k < nt; ++k) ts.emplace_back(rows, H * k / nt, H * (k + 1) / nt);
    rows(0, H / nt);
    for (auto &th : ts) th.join();
}
std::vector<uint32_t> toBGRX(int w, int h, const std::vector<uint8_t> &rgba) {
    std::vector<uint32_t> o(size_t(w) * size_t(h));
    for (size_t i = 0; i < o.size(); ++i)
        o[i] = 0xFF000000u | uint32_t(rgba[i * 4]) << 16 | uint32_t(rgba[i * 4 + 1]) << 8 | uint32_t(rgba[i * 4 + 2]);
    return o;
}

// ---- the video, decoded ahead (splash.h's SplashVideoFeed): ffmpeg loops the file forever onto a pipe as raw BGRA;
// frames go into a ring by a running count `seq` up to kRing - 1 ahead of the one last taken, so the picture never
// waits on the decoder unless it is genuinely behind -- and then it holds a frame rather than racing to catch up -----
class Feed {
  public:
    ~Feed() { stop(); }
    bool start(const std::string &path) {
        vb::VideoReader probe;   // (its ffprobe: the size and the rate)
        if (!probe.open(path) || probe.width() <= 0) return false;
        w_ = probe.width(), h_ = probe.height(), fps_ = std::clamp(probe.fps(), 24.0, 240.0);
        bytes_ = size_t(w_) * size_t(h_) * 4;
        for (auto &r : ring_) r.resize(bytes_);
        if (!proc_.start({vb::ff::tool("V2_FFMPEG", "ffmpeg"), "-hide_banner", "-loglevel", "error", "-nostdin", "-stream_loop",
                          "-1", "-i", path, "-an", "-f", "rawvideo", "-pix_fmt", "bgra", "-"},
                         false, false, true))
            return false;
        th_ = std::thread([this] { loop(); });
        return true;
    }
    void stop() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            quit_ = true;
        }
        cv_.notify_all();
        if (proc_.pid > 0) ::kill(proc_.pid, SIGKILL);   // (its pipe closes: the reader's read() returns)
        if (th_.joinable()) th_.join();
        proc_.finish();
    }
    int width() const { return w_; }
    int height() const { return h_; }
    double fps() const { return fps_; }
    bool ready(int64_t seq) {
        std::lock_guard<std::mutex> lk(mu_);
        return decoded_ >= seq;
    }
    // the picture for `seq` (must be ready); valid until the next take
    const uint32_t *take(int64_t seq) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            want_ = std::max(want_, seq);
        }
        cv_.notify_all();
        return reinterpret_cast<const uint32_t *>(ring_[size_t(seq % kRing)].data());
    }

  private:
    static constexpr int kRing = 4;
    void loop() {
        for (int64_t seq = 0;; ++seq) {
            {
                std::unique_lock<std::mutex> lk(mu_);
                cv_.wait(lk, [&] { return quit_ || seq <= want_ + kRing - 1; });
                if (quit_) return;
            }
            if (!vb::ff::Proc::readAll(proc_.out, ring_[size_t(seq % kRing)].data(), bytes_)) return;
            {
                std::lock_guard<std::mutex> lk(mu_);
                decoded_ = seq;
            }
        }
    }
    vb::ff::Proc proc_;
    std::thread th_;
    std::mutex mu_;
    std::condition_variable cv_;
    bool quit_ = false;
    int64_t decoded_ = -1, want_ = 0;
    std::vector<uint8_t> ring_[kRing];
    size_t bytes_ = 0;
    int w_ = 0, h_ = 0;
    double fps_ = 30.0;
};

// ---- the bar's pace (splash.h's lastLoad / saveLoad / shadersCold) ---------------------------------------------------
std::filesystem::path cacheDir() {
    std::error_code ec;
    return std::filesystem::temp_directory_path(ec) / "voxelbit-cache";
}
void lastLoad(double *secs, int *marks, double *coldExtra) {
    *secs = 25.0, *marks = 40, *coldExtra = 25.0;
    std::ifstream f(cacheDir() / "loadtime.txt");
    double s = 0.0, c = 0.0;
    int m = 0;
    if (f >> s >> m) {
        if (s > 2.0 && s < 600.0) *secs = s;
        if (m > 4 && m < 1000) *marks = m;
        if (f >> c && c > 1.0 && c < 600.0) *coldExtra = c;
    }
}
void saveLoad(double secs, int marks, double coldExtra) {
    std::error_code ec;
    std::filesystem::create_directories(cacheDir(), ec);
    std::ofstream f(cacheDir() / "loadtime.txt", std::ios::trunc);
    if (f) f << secs << " " << marks << " " << coldExtra << "\n";
}
// a shader beside the exe newer than the newest file in the shader cache: this launch compiles
bool shadersCold() {
    std::error_code ec;
    const std::filesystem::path dir = std::filesystem::read_symlink("/proc/self/exe", ec).parent_path();
    if (ec) return false;
    const auto cache = dir / ".shadercache";
    if (!std::filesystem::exists(cache, ec)) return true;
    auto ct = std::filesystem::last_write_time(cache, ec);
    if (ec) return false;
    for (auto it = std::filesystem::recursive_directory_iterator(cache, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code fe;
        if (it->is_regular_file(fe)) {
            const auto t = it->last_write_time(fe);
            if (!fe && t > ct) ct = t;
        }
    }
    for (auto it = std::filesystem::recursive_directory_iterator(dir / "shaders", ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        std::error_code fe;
        if (it->is_regular_file(fe) && it->last_write_time(fe) > ct) return true;
    }
    return false;
}

// ---- the window's pixels: shared memory with the X server when it has MIT-SHM (a 4K frame is 30 MB -- through the
// socket that is most of a frame's time), an ordinary XImage otherwise -----------------------------------------------
struct Surface {
    Display *dpy = nullptr;
    XImage *img = nullptr;
    XShmSegmentInfo shm{};
    bool useShm = false;
    std::vector<uint32_t> own;   // (the plain XImage's pixels)
    Canvas canvas() const { return {reinterpret_cast<uint32_t *>(img->data), img->width, img->height}; }
    bool make(Display *d, int scr, int W, int H) {
        dpy = d;
        Visual *vis = DefaultVisual(d, scr);
        const unsigned depth = unsigned(DefaultDepth(d, scr));
        if (XShmQueryExtension(d)) {
            img = XShmCreateImage(d, vis, depth, ZPixmap, nullptr, &shm, unsigned(W), unsigned(H));
            if (img) {
                shm.shmid = shmget(IPC_PRIVATE, size_t(img->bytes_per_line) * size_t(img->height), IPC_CREAT | 0600);
                if (shm.shmid >= 0) {
                    shm.shmaddr = img->data = static_cast<char *>(shmat(shm.shmid, nullptr, 0));
                    shm.readOnly = False;
                    if (shm.shmaddr != reinterpret_cast<char *>(-1) && XShmAttach(d, &shm)) {
                        XSync(d, False);
                        shmctl(shm.shmid, IPC_RMID, nullptr);   // (gone when both sides detach)
                        useShm = true;
                        return true;
                    }
                }
                XDestroyImage(img), img = nullptr;
            }
        }
        own.assign(size_t(W) * size_t(H), 0xFF050709u);
        img = XCreateImage(d, vis, depth, ZPixmap, 0, reinterpret_cast<char *>(own.data()), unsigned(W), unsigned(H), 32, W * 4);
        return img != nullptr;
    }
    void put(Window win, GC gc) {
        if (useShm) XShmPutImage(dpy, win, gc, img, 0, 0, 0, 0, unsigned(img->width), unsigned(img->height), False);
        else XPutImage(dpy, win, gc, img, 0, 0, 0, 0, unsigned(img->width), unsigned(img->height));
        XSync(dpy, False);   // (the server is done with the pixels before the next frame is drawn into them)
    }
    void free() {
        if (!img) return;
        if (useShm) {
            XShmDetach(dpy, &shm);
            XSync(dpy, False);
            XDestroyImage(img);
            shmdt(shm.shmaddr);
        } else {
            img->data = nullptr;   // (own's, not Xlib's to free)
            XDestroyImage(img);
        }
        img = nullptr, useShm = false, own.clear();
    }
};

}  // namespace

void Splash::run() {
    Display *dpy = XOpenDisplay(nullptr);
    if (!dpy) return;
    const int scr = DefaultScreen(dpy);
    const int sw = DisplayWidth(dpy, scr), sh = DisplayHeight(dpy, scr);
    int W = windowed_ ? std::min(reqW_, sw) : sw, H = windowed_ ? std::min(reqH_, sh) : sh;

    // ---- the window: an ordinary one, named and classed as the game's (GLFW makes WM_CLASS from the title), so the
    // taskbar shows the same entry the game's window will take over
    XSetWindowAttributes wa{};
    wa.background_pixel = 0x050709;
    wa.event_mask = ExposureMask | StructureNotifyMask;
    Window win = XCreateWindow(dpy, RootWindow(dpy, scr), (sw - W) / 2, (sh - H) / 2, unsigned(W), unsigned(H), 0,
                               CopyFromParent, InputOutput, CopyFromParent, CWBackPixel | CWEventMask, &wa);
    static const char kTitle[] = "voxelbit v1.8";   // (main.cpp's windowDesc.title)
    XStoreName(dpy, win, kTitle);
    XChangeProperty(dpy, win, XInternAtom(dpy, "_NET_WM_NAME", False), XInternAtom(dpy, "UTF8_STRING", False), 8,
                    PropModeReplace, reinterpret_cast<const unsigned char *>(kTitle), int(sizeof(kTitle) - 1));
    XClassHint cls{const_cast<char *>(kTitle), const_cast<char *>(kTitle)};
    XSetClassHint(dpy, win, &cls);
    const long pid = long(getpid());
    XChangeProperty(dpy, win, XInternAtom(dpy, "_NET_WM_PID", False), XA_CARDINAL, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char *>(&pid), 1);
    Atom wmDelete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(dpy, win, &wmDelete, 1);
    if (!windowed_) {   // the whole monitor: no title bar
        Atom st = XInternAtom(dpy, "_NET_WM_STATE", False), fs = XInternAtom(dpy, "_NET_WM_STATE_FULLSCREEN", False);
        XChangeProperty(dpy, win, st, XA_ATOM, 32, PropModeReplace, reinterpret_cast<unsigned char *>(&fs), 1);
    }
    XSizeHints hints{};
    hints.flags = PPosition | USPosition;
    hints.x = (sw - W) / 2, hints.y = (sh - H) / 2;
    XSetWMNormalHints(dpy, win, &hints);
    XMapRaised(dpy, win);
    GC gc = XCreateGC(dpy, win, 0, nullptr);

    // ---- what a frame is made from
    std::unique_ptr<Feed> feed;
    {
        const std::string vp = dir_ + "/bg_video.mp4";
        std::error_code ec;
        if (std::filesystem::exists(vp, ec)) {
            feed = std::make_unique<Feed>();
            if (!feed->start(vp)) feed.reset();
        }
    }
    const Rgba posterImg = feed ? load(dir_ + "/poster.jpg") : Rgba{};
    Rgba stillImg, titleImg;
    if (!feed) {   // NO VIDEO: the first bg_* still, title.png over it (splash.h's stills)
        std::vector<std::filesystem::path> bgs;
        std::error_code ec;
        for (const auto &e : std::filesystem::directory_iterator(dir_, ec)) {
            const std::string n = e.path().filename().string();
            if (n.rfind("bg_", 0) == 0 && (e.path().extension() == ".jpg" || e.path().extension() == ".png")) bgs.push_back(e.path());
        }
        std::sort(bgs.begin(), bgs.end());
        if (!bgs.empty()) stillImg = load(bgs.front().string());
        titleImg = load(dir_ + "/title.png");
    }
    std::vector<uint32_t> posterPx = posterImg.w ? toBGRX(posterImg.w, posterImg.h, posterImg.px) : std::vector<uint32_t>{};

    Surface surf;
    std::vector<uint32_t> base;   // (no video: the still, scrimmed and titled, at the window's size)
    Layout L;
    // (re)made for the window's size: the surface, the still, and where the bar goes
    auto layout = [&](int w, int h) {
        surf.free();
        if (!surf.make(dpy, scr, w, h)) return false;
        W = w, H = h;
        if (feed) {
            // UNDER THE APPLE'S FOOT, HALF THE BAR (splash.h buildScene): its lowest voxel is 36 px under the middle of
            // the 2048 x 1152 picture, which COVERS the window
            L.bw = float(W) * 0.30f * 0.5f;
            const float s = std::max(float(W) / 2048.0f, float(H) / 1152.0f);
            L.by = 0.5f * float(H) + 36.0f * s + 0.035f * float(H);
        } else {
            L.bw = float(W) * 0.30f;
            base.assign(size_t(W) * size_t(H), 0xFF050709u);
            Canvas bc{base.data(), W, H};
            if (stillImg.w) {
                const auto px = toBGRX(stillImg.w, stillImg.h, stillImg.px);
                coverBilinear(px.data(), stillImg.w, stillImg.h, bc);
                // the website's scrim: a soft dark well behind the words, the corners left alone
                const float ew = float(W) * 0.78f, eh = float(H) * 0.62f;
                for (int y = 0; y < H; ++y)
                    for (int x = 0; x < W; ++x) {
                        const float u = (float(x) + 0.5f - 0.5f * float(W)) / (0.5f * ew), v = (float(y) + 0.5f - 0.5f * float(H)) / (0.5f * eh);
                        const float r = std::sqrt(u * u + v * v);
                        if (r < 1.0f) blend(bc, x, y, {120.0f * (1.0f - r), 5, 7, 10}, 1.0f);
                    }
            }
            float th = 0.0f, ty = 0.5f * float(H);
            if (titleImg.w) {   // the LETTERS as long as the bar (alpha columns past half), dead centre
                int lo = titleImg.w, hi = -1;
                for (int y = 0; y < titleImg.h; ++y)
                    for (int x = 0; x < titleImg.w; ++x)
                        if (titleImg.px[(size_t(y) * size_t(titleImg.w) + size_t(x)) * 4 + 3] > 128) lo = std::min(lo, x), hi = std::max(hi, x);
                float tw = float(W) * 0.345f, tx = 0.5f * (float(W) - tw);
                if (hi >= lo) {
                    const float s = float(W) * 0.30f / float(hi - lo + 1);
                    tw = float(titleImg.w) * s;
                    tx = 0.5f * float(W) - 0.5f * float(lo + hi + 1) * s;
                }
                th = tw * float(titleImg.h) / float(titleImg.w);
                ty = 0.5f * (float(H) - th);
                for (int y = std::max(0, int(ty)); y < std::min(H, int(ty + th) + 1); ++y)
                    for (int x = std::max(0, int(tx)); x < std::min(W, int(tx + tw) + 1); ++x) {
                        const float u = (float(x) + 0.5f - tx) / tw * float(titleImg.w) - 0.5f, v = (float(y) + 0.5f - ty) / th * float(titleImg.h) - 0.5f;
                        const int x0 = std::clamp(int(std::floor(u)), 0, titleImg.w - 1), y0 = std::clamp(int(std::floor(v)), 0, titleImg.h - 1);
                        const int x1 = std::min(x0 + 1, titleImg.w - 1), y1 = std::min(y0 + 1, titleImg.h - 1);
                        const float fx = std::clamp(u - float(x0), 0.0f, 1.0f), fy = std::clamp(v - float(y0), 0.0f, 1.0f);
                        float k[4];
                        for (int ch = 0; ch < 4; ++ch) {
                            auto at = [&](int xx, int yy) { return float(titleImg.px[(size_t(yy) * size_t(titleImg.w) + size_t(xx)) * 4 + size_t(ch)]); };
                            k[ch] = (at(x0, y0) * (1 - fx) + at(x1, y0) * fx) * (1 - fy) + (at(x0, y1) * (1 - fx) + at(x1, y1) * fx) * fy;
                        }
                        blend(bc, x, y, {k[3], k[0], k[1], k[2]}, 1.0f);
                    }
            }
            L.by = ty + th + float(H) * 0.045f;
        }
        L.bx = 0.5f * (float(W) - L.bw);
        return true;
    };
    if (!layout(W, H)) {
        XFreeGC(dpy, gc);
        XDestroyWindow(dpy, win);
        XCloseDisplay(dpy);
        return;
    }
    up_ = true;

    // ---- the tick (splash.h: a tick for every voxel the bar gains), through miniaudio's engine
    ma_engine eng;
    // (V2_SPLASH_SILENT=1: none -- the off-screen test, tests/splash_xvfb.cpp, must not tick on the desktop's speakers)
    const bool sound = !std::getenv("V2_SPLASH_SILENT") && ma_engine_init(nullptr, &eng) == MA_SUCCESS;
    const std::string tickPath = dir_ + "/tick.wav";
    int lastStop = barStop(0.0f);

    // ---- the witness: twice a second, rewritten every launch (splash.h's splash.log)
    std::FILE *log = nullptr;
    {
        std::error_code ec;
        std::filesystem::create_directories(cacheDir(), ec);
        log = std::fopen((cacheDir() / "splash.log").c_str(), "w");
    }
    double nextLog = 0.0;
    int frames = 0;

    double lastS = 25.0, coldExtra = 25.0;
    int lastM = 40;
    lastLoad(&lastS, &lastM, &coldExtra);
    const bool cold = shadersCold();
    const double expectS = lastS + (cold ? coldExtra : 0.0);
    const int marks0 = loadMarkCount().load();
    float shown = 0.0f;
    double doneAt = -1.0, marksDoneAt = -1.0;
    const double fpsV = feed ? feed->fps() : 60.0;
    const auto period = std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(1.0 / fpsV));
    const auto tick0 = std::chrono::steady_clock::now();
    auto prev = tick0;
    int64_t tick = -1, seq = -1;
    bool haveVideo = false;
    const uint32_t *vpx = nullptr;

    for (;;) {
        while (XPending(dpy)) {
            XEvent ev;
            XNextEvent(dpy, &ev);
            if (ev.type == ClientMessage && Atom(ev.xclient.data.l[0]) == wmDelete) {
                // CLOSE: the game, now -- nothing is saved during a load (splash.h: TerminateProcess)
                XUnmapWindow(dpy, win);
                XFlush(dpy);
                std::_Exit(0);
            }
            if (ev.type == ConfigureNotify && (ev.xconfigure.width != W || ev.xconfigure.height != H) &&
                ev.xconfigure.width >= 64 && ev.xconfigure.height >= 64) {
                if (!layout(ev.xconfigure.width, ev.xconfigure.height)) break;   // (resized or maximised by its bar)
            }
        }
        const auto now = std::chrono::steady_clock::now();
        const double t = std::chrono::duration<double>(now - t0_).count();
        const float dt = std::min(0.1f, std::chrono::duration<float>(now - prev).count());
        prev = now;

        // WHERE THE BAR IS GOING -- splash.h's model, line for line
        float target;
        if (done_) {
            if (doneAt < 0.0) {
                doneAt = t;
                const int marks = loadMarkCount().load() - marks0;
                if (marks > 4) {
                    if (cold) saveLoad(lastS, lastM, std::clamp(t - lastS, 5.0, 300.0));
                    else saveLoad(t, marks, coldExtra);
                }
            }
            target = 1.0f;
        } else {
            const float byMarks = std::min(1.0f, float(loadMarkCount().load() - marks0) / float(lastM));
            const float est0 = std::max(float(t / expectS), byMarks * 0.85f);
            if (byMarks >= 1.0f && marksDoneAt < 0.0) marksDoneAt = t;
            const float est = marksDoneAt >= 0.0 ? std::max(est0, 0.85f + 0.12f * float(1.0 - std::exp(-(t - marksDoneAt) / 6.0)))
                                                 : est0;
            target = est < 0.9f ? est : 0.9f + 0.09f * (1.0f - std::exp(-(est - 0.9f) * 4.0f));
        }
        shown += (target - shown) * std::min(1.0f, dt * (done_ ? 10.0f : 4.0f));

        // this tick's picture: the video moves ONE frame a tick at most, and only onto a decoded one (never races)
        tick = std::max(tick + 1, int64_t(std::chrono::duration<double>(now - tick0).count() * fpsV));
        if (feed && feed->ready(seq + 1)) {
            ++seq;
            vpx = feed->take(seq);
            haveVideo = true;
        }
        Canvas c = surf.canvas();
        if (feed) {
            if (haveVideo) coverBilinear(vpx, feed->width(), feed->height(), c);
            else if (!posterPx.empty()) coverBilinear(posterPx.data(), posterImg.w, posterImg.h, c);
            else std::fill(c.px, c.px + size_t(W) * size_t(H), 0xFF050709u);
        } else {
            std::memcpy(c.px, base.data(), base.size() * 4);
        }
        std::string word;
        {
            std::lock_guard<std::mutex> lk(wordMu_);
            word = word_;
        }
        drawVoxelBar(c, L, t, shown, word);
        {
            const int stop = barStop(shown);
            if (stop > lastStop && sound) ma_engine_play_sound(&eng, tickPath.c_str(), nullptr);
            lastStop = std::max(lastStop, stop);
        }
        surf.put(win, gc);
        ++frames;
        if (log && t >= nextLog) {
            nextLog = t + 0.5;
            std::fprintf(log, "%6.2fs frames %5d bar %.2f target %.2f marks %d/%d video %s seq %lld %dx%d%s\n", t, frames,
                         double(shown), double(target), loadMarkCount().load() - marks0, lastM,
                         feed ? (haveVideo ? "on" : "poster") : "none", (long long)seq, W, H, surf.useShm ? " shm" : "");
            std::fflush(log);
        }
        if (done_ && (shown > 0.995f || t - doneAt > 0.6)) break;
        if (closeNow_) break;
        const auto due = tick0 + period * (tick + 1);
        const auto left = due - std::chrono::steady_clock::now();
        if (left > std::chrono::steady_clock::duration::zero()) std::this_thread::sleep_for(left);
    }
    up_ = false;
    if (log) std::fclose(log);
    if (sound) ma_engine_uninit(&eng);
    if (feed) feed->stop();
    surf.free();
    XFreeGC(dpy, gc);
    XDestroyWindow(dpy, win);
    XCloseDisplay(dpy);
}

}  // namespace v2
