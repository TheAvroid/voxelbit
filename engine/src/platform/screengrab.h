#pragma once
// ---------------------------------------------------------------------------
// screengrab.h -- THE GAME'S WINDOW AS THE MONITOR SHOWS IT, for the live stream (platform/streamer.h).
//
// (user 2026-11-02: "pursue bullet point 3" -> "I think the 60 version works. make that the default. also I think when
//  minimzing the screen, the stream stops. prevent this")
//
// DXGI desktop duplication on a D3D11 device of its own (on the adapter that drives the window's monitor): the newest
// desktop image, the window's client area cut from it, scaled and converted to NV12 by the GPU's video processor --
// BT.709, LIMITED range, tightly packed, CaptureNv12.cs.slang's picture to the letter, so the screen's frames and the
// engine's cut together in one stream -- and read back. Whatever the monitor shows is what comes out: DLSS frame
// generation's frames included, which the engine's own frame never has.
//
// One thread only (the streamer's picture thread): the device, its context and the duplication all live there.
// ---------------------------------------------------------------------------

#include <cstdint>

namespace vb {

class ScreenGrab {
  public:
    ScreenGrab() = default;
    ScreenGrab(const ScreenGrab &) = delete;
    ScreenGrab &operator=(const ScreenGrab &) = delete;
    ~ScreenGrab() { close(); }

    // The window's client area now, outW x outH NV12 into `nv12`. False: no picture (the window is on no monitor that
    // can be duplicated, the duplication was lost to a mode change or the secure desktop, ...) -- opening again is
    // tried at most once a second (`now`, in seconds, any clock).
    bool grab(void *hwnd, int outW, int outH, uint8_t *nv12, double now);
    // ...and whether that call put a NEW picture in `nv12` -- false: the last one stands (a still screen, or the card
    // had not finished the next read-back). A take counts these: a held picture in a 60 fps take is its judder
    // (user 2026-11-17: "the playback is still lagging")
    bool fresh() const { return fresh_; }
    void close();

  private:
    bool open(void *hwnd, int outW, int outH);

    struct Impl;
    Impl *p_ = nullptr;
    double retryAt_ = 0.0;
    bool fresh_ = false;
};

}  // namespace vb
