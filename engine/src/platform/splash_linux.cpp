// ---------------------------------------------------------------------------
// splash_linux.cpp -- the Linux loading screen's window: decoding, composing and the X11 loop. Read the Linux half
// of platform/splash.h first. (The native port, 2026-11-04.) Built on Linux only (CMakeLists).
// ---------------------------------------------------------------------------
#include "platform/splash.h"

#include "Utils/Image/Bitmap.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

#include <algorithm>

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
    // bilinear sample, RGBA
void Splash::sample(const Rgba &img, float u, float v, float o[4]) {
        const float x = std::clamp(u * float(img.w) - 0.5f, 0.0f, float(img.w - 1)),
                    y = std::clamp(v * float(img.h) - 0.5f, 0.0f, float(img.h - 1));
        const int x0 = int(x), y0 = int(y), x1 = std::min(x0 + 1, img.w - 1), y1 = std::min(y0 + 1, img.h - 1);
        const float fx = x - float(x0), fy = y - float(y0);
        auto at = [&](int xx, int yy, int c) { return float(img.px[(size_t(yy) * size_t(img.w) + size_t(xx)) * 4 + size_t(c)]); };
        for (int c = 0; c < 4; ++c)
            o[c] = (at(x0, y0, c) * (1 - fx) + at(x1, y0, c) * fx) * (1 - fy) + (at(x0, y1, c) * (1 - fx) + at(x1, y1, c) * fx) * fy;
    }
    // the still frame: the background covering the window, the title over it -- composed once, as BGRX for X11
void Splash::compose(std::vector<uint32_t> &out, int W, int H) {
        const Rgba bg = load(dir_ + "/bg_01.jpg"), title = load(dir_ + "/title.png");
        out.assign(size_t(W) * size_t(H), 0xFF101418u);
        if (bg.w > 0) {
            const float s = std::max(float(W) / float(bg.w), float(H) / float(bg.h));   // cover, centred
            const float ow = float(bg.w) * s, oh = float(bg.h) * s, ox = (float(W) - ow) * 0.5f, oy = (float(H) - oh) * 0.5f;
            for (int y = 0; y < H; ++y)
                for (int x = 0; x < W; ++x) {
                    float c[4];
                    sample(bg, (float(x) - ox + 0.5f) / ow, (float(y) - oy + 0.5f) / oh, c);
                    out[size_t(y) * size_t(W) + size_t(x)] = 0xFF000000u | uint32_t(c[0]) << 16 | uint32_t(c[1]) << 8 | uint32_t(c[2]);
                }
        }
        if (title.w > 0) {   // 45% of the width, centred a little above the middle
            const float tw = float(W) * 0.45f, th = tw * float(title.h) / float(title.w);
            const float tx = (float(W) - tw) * 0.5f, ty = float(H) * 0.42f - th * 0.5f;
            for (int y = std::max(0, int(ty)); y < std::min(H, int(ty + th)); ++y)
                for (int x = std::max(0, int(tx)); x < std::min(W, int(tx + tw)); ++x) {
                    float c[4];
                    sample(title, (float(x) - tx + 0.5f) / tw, (float(y) - ty + 0.5f) / th, c);
                    const float a = c[3] / 255.0f;
                    uint32_t &d = out[size_t(y) * size_t(W) + size_t(x)];
                    const float dr = float((d >> 16) & 255), dg = float((d >> 8) & 255), db = float(d & 255);
                    d = 0xFF000000u | uint32_t(dr + (c[0] - dr) * a) << 16 | uint32_t(dg + (c[1] - dg) * a) << 8 |
                        uint32_t(db + (c[2] - db) * a);
                }
        }
    }
void Splash::run() {
        Display *dpy = XOpenDisplay(nullptr);
        if (!dpy) return;
        const int scr = DefaultScreen(dpy);
        const int sw = DisplayWidth(dpy, scr), sh = DisplayHeight(dpy, scr);
        const int W = windowed_ ? std::min(reqW_, sw) : sw, H = windowed_ ? std::min(reqH_, sh) : sh;
        Window win = XCreateSimpleWindow(dpy, RootWindow(dpy, scr), (sw - W) / 2, (sh - H) / 2, unsigned(W), unsigned(H),
                                         0, 0, 0x101418);
        XStoreName(dpy, win, "voxelbit");
        Atom type = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE", 0), splash = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_SPLASH", 0);
        XChangeProperty(dpy, win, type, XA_ATOM, 32, PropModeReplace, reinterpret_cast<unsigned char *>(&splash), 1);
        XSizeHints hints{};
        hints.flags = PPosition | PMinSize | PMaxSize;
        hints.x = (sw - W) / 2, hints.y = (sh - H) / 2;
        hints.min_width = hints.max_width = W, hints.min_height = hints.max_height = H;
        XSetWMNormalHints(dpy, win, &hints);
        XSelectInput(dpy, win, ExposureMask);
        XMapRaised(dpy, win);
        GC gc = XCreateGC(dpy, win, 0, nullptr);
        std::vector<uint32_t> still;
        compose(still, W, H);
        std::vector<uint32_t> frame(still.size());
        XImage *img = XCreateImage(dpy, DefaultVisual(dpy, scr), unsigned(DefaultDepth(dpy, scr)), ZPixmap, 0,
                                   reinterpret_cast<char *>(frame.data()), unsigned(W), unsigned(H), 32, W * 4);
        up_ = true;
        const int barY = int(float(H) * 0.88f), barH = std::max(4, H / 160), barX = W / 8, barW = W - 2 * barX;
        while (!done_ && !closeNow_) {
            while (XPending(dpy)) {
                XEvent ev;
                XNextEvent(dpy, &ev);
            }
            // the bar: the load's own word when it gives one, a curve that slows towards 95% otherwise
            const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0_).count();
            float p = extProgress_ > 0.0f ? extProgress_.load() : float(0.95 * (1.0 - std::exp(-t / 14.0)));
            p = std::clamp(p, 0.0f, 1.0f);
            std::memcpy(frame.data(), still.data(), still.size() * 4);
            for (int y = barY; y < barY + barH && y < H; ++y)
                for (int x = barX; x < barX + barW; ++x) {
                    uint32_t &d = frame[size_t(y) * size_t(W) + size_t(x)];
                    d = x < barX + int(float(barW) * p) ? 0xFFF2F2F2u : (d >> 2 & 0x3F3F3Fu) | 0xFF000000u;
                }
            XPutImage(dpy, win, gc, img, 0, 0, 0, 0, unsigned(W), unsigned(H));
            {
                std::lock_guard<std::mutex> lk(wordMu_);
                if (!word_.empty()) {
                    XSetForeground(dpy, gc, 0xF2F2F2);
                    XDrawString(dpy, win, gc, barX, barY + barH + 22, word_.c_str(), int(word_.size()));
                }
            }
            XFlush(dpy);
            std::this_thread::sleep_for(std::chrono::milliseconds(33));
        }
        up_ = false;
        img->data = nullptr;   // (the pixels are frame's, not Xlib's to free)
        XDestroyImage(img);
        XFreeGC(dpy, gc);
        XDestroyWindow(dpy, win);
        XCloseDisplay(dpy);
    }


}  // namespace v2
