// ---------------------------------------------------------------------------
// screengrab.cpp -- the BODIES of ScreenGrab's methods. Read platform/screengrab.h first.
// ---------------------------------------------------------------------------
#include "platform/screengrab.h"

#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")

namespace vb {

using Microsoft::WRL::ComPtr;

struct ScreenGrab::Impl {
    HMONITOR mon = nullptr;
    RECT desk{};   // the output's place on the desktop
    int outW = 0, outH = 0;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGIOutputDuplication> dupl;
    ComPtr<ID3D11Texture2D> copy;      // the client area, cut from the desktop image (the monitor's size: any window fits)
    ComPtr<ID3D11VideoDevice> vdev;
    ComPtr<ID3D11VideoContext> vctx;
    ComPtr<ID3D11VideoProcessorEnumerator> venum;
    ComPtr<ID3D11VideoProcessor> vp;
    ComPtr<ID3D11VideoProcessorInputView> inView;
    ComPtr<ID3D11Texture2D> nv12;      // the converted picture (GPU)
    ComPtr<ID3D11VideoProcessorOutputView> outView;
    // ...READ BACK WITHOUT WAITING (user 2026-11-02: "now its pplaying too fast" -- a Map that waited for the GPU took
    // longer than a frame while the game kept the card busy, the picture thread fell behind, and the stream ran short of
    // real time): a ring of staging copies, each taken once the GPU has finished it, never before
    // (SIX since 2026-11-17, and taken IN ORDER -- see grab's read-back)
    static constexpr int kStage = 6;
    ComPtr<ID3D11Texture2D> staging[kStage];
    uint64_t issued = 0, taken = 0;
    int cutW = 0, cutH = 0;            // what `copy` holds (0: nothing yet)
    bool fresh = false;                // `copy` changed since the last conversion
    bool shown = false;                // a picture has gone to the caller since opening
};

void ScreenGrab::close() {
    delete p_;
    p_ = nullptr;
}

bool ScreenGrab::open(void *hwnd, int outW, int outH) {
    close();
    const HWND hw = static_cast<HWND>(hwnd);
    const HMONITOR mon = MonitorFromWindow(hw, MONITOR_DEFAULTTONEAREST);
    ComPtr<IDXGIFactory1> f;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&f)))) return false;
    // the output that is the window's monitor, on whichever adapter drives it
    ComPtr<IDXGIAdapter1> adapter;
    ComPtr<IDXGIOutput> output;
    DXGI_OUTPUT_DESC od{};
    for (UINT a = 0; !output; ++a) {
        ComPtr<IDXGIAdapter1> ad;
        if (f->EnumAdapters1(a, &ad) == DXGI_ERROR_NOT_FOUND) break;
        for (UINT o = 0;; ++o) {
            ComPtr<IDXGIOutput> out;
            if (ad->EnumOutputs(o, &out) == DXGI_ERROR_NOT_FOUND) break;
            if (SUCCEEDED(out->GetDesc(&od)) && od.Monitor == mon) {
                adapter = ad, output = out;
                break;
            }
        }
    }
    ComPtr<IDXGIOutput1> output1;
    if (!output || FAILED(output.As(&output1))) return false;

    auto *p = new Impl;
    p->mon = mon;
    p->desk = od.DesktopCoordinates;
    p->outW = outW, p->outH = outH;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    bool ok = SUCCEEDED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr,
                                          D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, levels,
                                          UINT(sizeof levels / sizeof levels[0]), D3D11_SDK_VERSION, &p->dev, nullptr, &p->ctx));
    // ITS COPIES GO AHEAD OF THE GAME'S OWN WORK ON THE CARD (user 2026-11-17: "the playback is still lagging. investigate
    // this and fix it"): the read-back never waits (DO_NOT_WAIT, below), so a slot whose copy the card has not finished
    // holds the last picture -- and this device stood at the SAME priority as the path tracer, whose frame keeps the card
    // ~45 ms at a time (the log's "gpu wait"): the copies finished in bursts, and a 60 fps take held one picture for two
    // or three slots and then jumped -- judder at the game's real ~20 frames a second, in a take that counted every one
    // of those slots as "from the screen". The grab's device now asks the card's scheduler for the highest thread
    // priority (its work is a 4K copy and a blit: nothing the game will miss); 5, then the default, if it is refused
    if (ok) {
        ComPtr<IDXGIDevice> dx;
        int got = 0;
        if (SUCCEEDED(p->dev.As(&dx)))
            for (const int pr : {7, 5, 2})
                if (SUCCEEDED(dx->SetGPUThreadPriority(pr))) {
                    got = pr;
                    break;
                }
        std::printf("  screen   grab: its device's GPU thread priority +%d%c", got, 10);
        std::fflush(stdout);
    }
    ok = ok && SUCCEEDED(output1->DuplicateOutput(p->dev.Get(), &p->dupl));
    DXGI_OUTDUPL_DESC dd{};
    if (ok) p->dupl->GetDesc(&dd);
    // (a turned monitor's image comes unturned, and an HDR desktop's as something else: the engine's frame for those)
    ok = ok && dd.ModeDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM &&
         (dd.Rotation == DXGI_MODE_ROTATION_IDENTITY || dd.Rotation == DXGI_MODE_ROTATION_UNSPECIFIED);
    const UINT dw = dd.ModeDesc.Width, dh = dd.ModeDesc.Height;
    if (ok) {
        D3D11_TEXTURE2D_DESC td{};
        td.Width = dw, td.Height = dh, td.MipLevels = 1, td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        ok = SUCCEEDED(p->dev->CreateTexture2D(&td, nullptr, &p->copy));
        td.Width = UINT(outW), td.Height = UINT(outH);
        td.Format = DXGI_FORMAT_NV12;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        ok = ok && SUCCEEDED(p->dev->CreateTexture2D(&td, nullptr, &p->nv12));
        td.Usage = D3D11_USAGE_STAGING;
        td.BindFlags = 0;
        td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        for (int i = 0; ok && i < Impl::kStage; ++i) ok = SUCCEEDED(p->dev->CreateTexture2D(&td, nullptr, &p->staging[i]));
    }
    // THE VIDEO PROCESSOR: the cut scaled to the stream's size and turned to NV12 in one blit
    ok = ok && SUCCEEDED(p->dev.As(&p->vdev)) && SUCCEEDED(p->ctx.As(&p->vctx));
    if (ok) {
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd{};
        cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        cd.InputFrameRate = {60, 1};
        cd.InputWidth = dw, cd.InputHeight = dh;
        cd.OutputFrameRate = {60, 1};
        cd.OutputWidth = UINT(outW), cd.OutputHeight = UINT(outH);
        cd.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        ok = SUCCEEDED(p->vdev->CreateVideoProcessorEnumerator(&cd, &p->venum));
        UINT in = 0, out = 0;
        ok = ok && SUCCEEDED(p->venum->CheckVideoProcessorFormat(DXGI_FORMAT_B8G8R8A8_UNORM, &in)) &&
             (in & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_INPUT) &&
             SUCCEEDED(p->venum->CheckVideoProcessorFormat(DXGI_FORMAT_NV12, &out)) &&
             (out & D3D11_VIDEO_PROCESSOR_FORMAT_SUPPORT_OUTPUT);
        ok = ok && SUCCEEDED(p->vdev->CreateVideoProcessor(p->venum.Get(), 0, &p->vp));
    }
    if (ok) {
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC iv{};
        iv.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        ok = SUCCEEDED(p->vdev->CreateVideoProcessorInputView(p->copy.Get(), p->venum.Get(), &iv, &p->inView));
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ov{};
        ov.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        ok = ok && SUCCEEDED(p->vdev->CreateVideoProcessorOutputView(p->nv12.Get(), p->venum.Get(), &ov, &p->outView));
    }
    if (ok) {
        // full-range RGB in, BT.709 LIMITED out (CaptureNv12's: 16..235 luma, 16..240 chroma)
        ComPtr<ID3D11VideoContext1> v1;
        if (SUCCEEDED(p->vctx.As(&v1))) {
            v1->VideoProcessorSetStreamColorSpace1(p->vp.Get(), 0, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
            v1->VideoProcessorSetOutputColorSpace1(p->vp.Get(), DXGI_COLOR_SPACE_YCBCR_STUDIO_G22_LEFT_P709);
        } else {
            D3D11_VIDEO_PROCESSOR_COLOR_SPACE cin{}, cout{};
            cin.RGB_Range = 0;   // (0-255)
            cout.YCbCr_Matrix = 1;   // (BT.709)
            cout.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
            p->vctx->VideoProcessorSetStreamColorSpace(p->vp.Get(), 0, &cin);
            p->vctx->VideoProcessorSetOutputColorSpace(p->vp.Get(), &cout);
        }
        p->vctx->VideoProcessorSetStreamFrameFormat(p->vp.Get(), 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        p->vctx->VideoProcessorSetStreamAutoProcessingMode(p->vp.Get(), 0, FALSE);
        const RECT dst{0, 0, outW, outH};
        p->vctx->VideoProcessorSetStreamDestRect(p->vp.Get(), 0, TRUE, &dst);
        p->vctx->VideoProcessorSetOutputTargetRect(p->vp.Get(), TRUE, &dst);
    }
    if (!ok) {
        delete p;
        return false;
    }
    p_ = p;
    return true;
}

bool ScreenGrab::grab(void *hwnd, int outW, int outH, uint8_t *nv12, double now) {
    fresh_ = false;
    const HWND hw = static_cast<HWND>(hwnd);
    // THIS THREAD SEES THE SCREEN IN REAL PIXELS (user 2026-11-22: "when in recording... the screen ratio or resolution
    // isnt right... its zoomed in on the corner"): the window's client rect and its corner are answered in the CALLING
    // thread's DPI mode, and this one -- the recorder's / streamer's picture thread -- was not aware: at the user's 175%
    // scaling GetClientRect gave the window 1/1.75 of its size, so the cut was the top-left 57% of the duplicated desktop
    // (which is always in real pixels), stretched to the take. Per-monitor aware here, once for the thread
    {
        static thread_local bool dpiSet = false;
        if (!dpiSet) {
            dpiSet = true;
            SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        }
    }
    // moved to another monitor, or a new size: open again
    if (p_ && (MonitorFromWindow(hw, MONITOR_DEFAULTTONEAREST) != p_->mon || outW != p_->outW || outH != p_->outH)) close();
    if (!p_) {
        if (now < retryAt_) return false;
        if (!open(hwnd, outW, outH)) {
            retryAt_ = now + 1.0;
            return false;
        }
    }
    Impl &p = *p_;

    // -- THE NEWEST DESKTOP IMAGE: nothing new (a still screen) keeps the last cut --
    DXGI_OUTDUPL_FRAME_INFO fi{};
    ComPtr<IDXGIResource> res;
    const HRESULT hr = p.dupl->AcquireNextFrame(0, &fi, &res);
    if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
        // (a still screen: nothing to convert again)
    } else if (FAILED(hr)) {   // (ACCESS_LOST: a mode change, the secure desktop -- open again shortly)
        close();
        retryAt_ = now + 0.25;
        return false;
    } else {
        ComPtr<ID3D11Texture2D> desk;
        RECT rc{};
        POINT tl{0, 0};
        if (SUCCEEDED(res.As(&desk)) && GetClientRect(hw, &rc) && ClientToScreen(hw, &tl)) {
            // the client area on this output, clipped to it
            const LONG l = (std::max)(tl.x, p.desk.left), t = (std::max)(tl.y, p.desk.top);
            const LONG r = (std::min)(tl.x + rc.right, p.desk.right), b = (std::min)(tl.y + rc.bottom, p.desk.bottom);
            if (r - l >= 16 && b - t >= 16) {
                D3D11_BOX box{UINT(l - p.desk.left), UINT(t - p.desk.top), 0, UINT(r - p.desk.left), UINT(b - p.desk.top), 1};
                p.ctx->CopySubresourceRegion(p.copy.Get(), 0, 0, 0, 0, desk.Get(), 0, &box);
                p.cutW = int(r - l), p.cutH = int(b - t);
                p.fresh = true;
            }
        }
        res.Reset();
        p.dupl->ReleaseFrame();
    }

    // -- a new cut: scaled + NV12 on the GPU, into the next staging copy (not while all of them wait on the GPU) --
    if (p.fresh && p.issued - p.taken < uint64_t(Impl::kStage)) {
        const RECT src{0, 0, p.cutW, p.cutH};
        p.vctx->VideoProcessorSetStreamSourceRect(p.vp.Get(), 0, TRUE, &src);
        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable = TRUE;
        stream.pInputSurface = p.inView.Get();
        if (SUCCEEDED(p.vctx->VideoProcessorBlt(p.vp.Get(), p.outView.Get(), 0, 1, &stream))) {
            p.ctx->CopyResource(p.staging[p.issued % Impl::kStage].Get(), p.nv12.Get());
            p.ctx->Flush();
            ++p.issued;
            p.fresh = false;
        }
    }
    // -- the OLDEST the GPU has finished, read back, un-strided; none finished: the caller's last picture stands --
    // IN ORDER, ONE A CALL (user 2026-11-17: "the playback is still lagging"): the card finishes the copies in bursts
    // while the game holds it, and taking only the newest of a burst threw the others away -- the picture held for two
    // or three slots, then jumped. Each call now takes the next one in line, so a burst comes out a picture a slot: the
    // same pictures, evenly, a few slots behind the screen (the sound leads by under 0.1 s). Only when the ring is nearly
    // full and the one behind is finished too is one passed over, so the delay cannot grow past the ring
    bool got = false;
    while (p.taken < p.issued) {
        ID3D11Texture2D *st = p.staging[p.taken % Impl::kStage].Get();
        D3D11_MAPPED_SUBRESOURCE m{};
        if (p.ctx->Map(st, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m) != S_OK) break;   // (still drawing)
        ++p.taken;
        if (p.issued - p.taken >= uint64_t(Impl::kStage - 2)) {   // (crowded: is the next one done too?)
            ID3D11Texture2D *next = p.staging[p.taken % Impl::kStage].Get();
            D3D11_MAPPED_SUBRESOURCE m2{};
            if (p.ctx->Map(next, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m2) == S_OK) {
                p.ctx->Unmap(next, 0);
                p.ctx->Unmap(st, 0);
                continue;   // (mapped again on the next pass, as the one to copy)
            }
        }
        const auto *y = static_cast<const uint8_t *>(m.pData);
        const uint8_t *uv = y + size_t(m.RowPitch) * size_t(outH);   // (the chroma plane follows the luma's rows)
        for (int r = 0; r < outH; ++r) std::memcpy(nv12 + size_t(r) * size_t(outW), y + size_t(r) * m.RowPitch, size_t(outW));
        uint8_t *dstUv = nv12 + size_t(outW) * size_t(outH);
        for (int r = 0; r < outH / 2; ++r)
            std::memcpy(dstUv + size_t(r) * size_t(outW), uv + size_t(r) * m.RowPitch, size_t(outW));
        p.ctx->Unmap(st, 0);
        got = true;
        p.shown = true;
        break;
    }
    fresh_ = got;
    return got || p.shown;   // (true: `nv12` holds a picture of the window -- this call's, or the last one's)
}

}  // namespace vb
