// ---------------------------------------------------------------------------
// recorder.cpp -- the BODIES of Recorder's longer methods.
//
// Declared in platform/recorder.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "platform/recorder.h"
#include <chrono>
#include <cstdlib>
#include <cstring>

#include "platform/screengrab.h"

#include <windows.h>
#include <timeapi.h>

#pragma comment(lib, "winmm.lib")

namespace vb {

bool Recorder::start(const std::string &path, int srcW, int srcH, int maxWidth, int fpsNum, int fpsDen,
               double now) {
    if (state_ != State::Idle || srcW <= 0 || srcH <= 0) return false;
    if (!conv_.ready()) return false;

    int w = srcW, h = srcH;
    if (maxWidth > 0 && w > maxWidth) {
        h = int(std::lround(double(h) * double(maxWidth) / double(w)));
        w = maxWidth;
    }
    alignCaptureDims(w, h);

    outW_ = w;
    outH_ = h;
    fpsNum_ = std::max(1, fpsNum);
    fpsDen_ = std::max(1, fpsDen);
    path_ = path;

    const size_t bytes = nv12Bytes(outW_, outH_);
    // DeviceLocal, UAV: the shader's destination. Copied to a read-back
    // buffer rather than written into one directly, because a UAV in
    // read-back memory is either refused or is uncached writes from the
    // GPU, and both are worse than the copy.
    nv12_ = device_->createBuffer(bytes,
                                  Falcor::ResourceBindFlags::UnorderedAccess |
                                      Falcor::ResourceBindFlags::ShaderResource,
                                  Falcor::MemoryType::DeviceLocal);
    nv12_->setName("v2::recorder::nv12");

    for (int i = 0; i < kRing; ++i) {
        Slot &s = ring_[i];
        s.buf = device_->createBuffer(bytes, Falcor::ResourceBindFlags::None,
                                      Falcor::MemoryType::ReadBack);
        s.buf->setName("v2::recorder::readback");
        // MAPPED ONCE AND LEFT MAPPED. Map/unmap per frame is a driver
        // call per frame for a pointer that never moves, and on the render
        // thread. The encoder reads straight out of this pointer; the slot
        // is not reused until it says it is done with it.
        s.mapped = reinterpret_cast<const uint8_t *>(s.buf->map());
        s.inFlight = false;
        s.withEncoder = false;
        if (!s.mapped) {
            stopHard();
            return false;
        }
    }
    fence_ = device_->createFence();
    head_ = tail_ = 0;

    t0_ = now;
    nextSlot_ = 0;
    dropped_ = 0;
    held_ = 0;
    slid_ = 0;
    firstFrame_ = true;

    // The bitrate follows the picture, at ~0.2 bits per pixel -- the same
    // rule and the same constant the WebGPU game settled on for its master
    // recording, which is generous on purpose: this file is the thing the
    // file is the deliverable, so it wants to be near-transparent rather
    // than small. ~25 Mbps at 1080p60, ~44 at 1440p60.
    const double bpp = 0.2;
    const uint32_t rate = uint32_t(std::clamp(
        double(outW_) * double(outH_) * captureFps() * bpp, 8.0e6, 200.0e6));

    // A KEYFRAME EVERY SECOND, not every two. Seek granularity in any
    // player is the GOP, and a take that is about to be scrubbed through
    // in an editor feels sticky at 2 s. A second costs a few percent of
    // bitrate and is worth it for footage meant to be cut.
    VideoWriter::Config cfg;
    cfg.width = outW_;
    cfg.height = outH_;
    cfg.fpsNum = fpsNum_;
    cfg.fpsDen = fpsDen_;
    cfg.bitrate = rate;
    cfg.gopFrames = int(std::lround(captureFps()));
    cfg.path = path_;

    // -- AND THE SOUND, IF THERE IS ANY TO KEEP --------------------------
    //
    // ONE OR TWO CHANNELS ONLY, and a rate the AAC encoder will take. This
    // refuses rather than approximates: a surround endpoint handed straight
    // to a stereo AAC stream, or 44100 samples labelled 48000, both produce
    // a file that plays -- wrongly -- which is the worst way for this to
    // fail. Better a silent take and a line saying why.
    // -- ...AND A SURROUND ENDPOINT IS FOLDED TO STEREO, not refused
    //    (user 2026-09-30: "the sound still is not playing when pressing
    //    tab + record"). Measured on the user's machine with
    //    tests/audio_tap_probe.cpp: the mastering voice was 8 channels at
    //    48 kHz -- Windows' spatial sound / a 7.1 output presents the device
    //    that way -- and this refused every take's sound track outright.
    //    See drainAudio for the fold.
    outCh_ = 0;
    if (audio_) {
        const int ch = audio_->channels(), hz = audio_->rate();
        if (ch >= 1 && ch <= 8 && (hz == 44100 || hz == 48000)) {
            cfg.audioChannels = ch <= 2 ? ch : 2;
            cfg.audioRate = hz;
            outCh_ = cfg.audioChannels;
            if (ch > 2)
                std::printf("v2: the endpoint is %d ch -- this take's sound is folded to stereo\n", ch);
        } else {
            std::fprintf(stderr,
                         "v2: endpoint is %d ch at %d Hz -- not something AAC takes, "
                         "so this take is silent\n",
                         ch, hz);
        }
    }
    // THE TAP OPENS HERE AND NOT BEFORE. It is in the mastering voice's
    // chain for the whole session but writes nothing until armed, so the
    // ring holds this take's sound and not the minute before it.
    // SCREEN OR ENGINE, for the whole take (see screenHwnd; V2_REC_SCREEN=0 turns the screen off)
    {
        const char *e = std::getenv("V2_REC_SCREEN");
        screen_ = (screenHwnd && !neverDrop && !(e && e[0] == '0')) ? screenHwnd : nullptr;
    }
    // SQUARE CORNERS ON THE GAME'S WINDOW (user 2026-11-17: "you seemed to have curved the edges of the video on playback.
    // remove that"): Windows 11 rounds a window's corners, and the screen take is the window as the monitor shows it, so
    // the corners of every take showed the desktop behind them. Asked once a screen take starts, and left (harmless)
    if (screen_) {
        using Fn = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
        static const Fn set = reinterpret_cast<Fn>(GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmSetWindowAttribute"));
        const int square = 1;   // DWMWCP_DONOTROUND
        if (set) set(static_cast<HWND>(screen_), 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &square, sizeof(square));
    }
    screenLive_.store(false, std::memory_order_relaxed);
    fromScreen_ = 0, fromEngine_ = 0, repeats_ = 0;
    screenHeld_ = 0, screenHeldRun_ = 0;
    t0Clock_ = std::chrono::steady_clock::now();
    if (audio_ && cfg.audioChannels > 0) {
        audio_->reset(audio_->channels(), audio_->rate());
        if (armTap_) armTap_(true);
    }

    stopRequested_ = false;
    writerFailed_ = false;
    state_ = State::Recording;
    worker_ = std::thread([this, cfg] { encodeLoop(cfg); });
    return true;
}

void Recorder::tick(Falcor::RenderContext *ctx, const Falcor::ref<Texture> &src, int srcW, int srcH,
              double now) {
    if (state_ != State::Recording || !src || srcW <= 0 || srcH <= 0) return;

    harvest();

    // ── WHICH SLOT IS THE CLOCK IN ────────────────────────────────────
    // Rule 2. This is the only place the wall clock is consulted, and all
    // it ever produces is an integer index.
    int64_t slot = int64_t((now - t0_) * captureFps());
    if (slot < nextSlot_) return;  // not this paint's turn, and free

    int64_t hold = slot - nextSlot_;

    // Rule 3's escape hatch: a hitch longer than kMaxHoldSeconds is cut
    // rather than held. Sliding t0_ keeps every later slot consistent with
    // this decision -- the alternative, clamping `hold` alone, would leave
    // the clock permanently ahead of the file and re-drop the difference
    // on every frame after it.
    const int64_t maxHold = int64_t(kMaxHoldSeconds * captureFps());
    if (hold > maxHold) {
        const int64_t cut = hold - maxHold;
        t0_ += double(cut) / captureFps();
        slot -= cut;
        hold = maxHold;
        slid_ += cut;
    }

    // THE SCREEN IS FEEDING THE TAKE: the engine's picture would only be thrown away -- not converted, not copied (the
    // slot clock still moves, so the first engine frame after the screen stops is due at once)
    if (screen_ && screenLive_.load(std::memory_order_relaxed)) {
        nextSlot_ = slot + 1;
        firstFrame_ = false;
        return;
    }

    Slot *s = acquire();
    if (!s && neverDrop) {   // (see neverDrop: wait for the slot's read-back and the encoder, up to 5 s)
        const auto give = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!s && std::chrono::steady_clock::now() < give) {
            Slot &w = ring_[head_ % kRing];
            if (w.inFlight) fence_->wait(w.fenceValue);
            harvest();
            if (w.withEncoder.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            s = acquire();
        }
    }
    if (!s) {
        // Rule 4: the encoder is behind. Do not wait -- leave nextSlot_
        // where it is so the NEXT successful capture reports these slots
        // as a hold and fills them with the last picture.
        ++dropped_;
        return;
    }

    conv_.run(ctx, src, srcW, srcH, nv12_, outW_, outH_, /*srcIsSrgb*/ false);
    ctx->copyResource(s->buf.get(), nv12_.get());
    // A submit is needed for the fence to mean anything -- Falcor's own
    // submit happens after this function returns, and polling a fence
    // signalled on commands that have not been handed to the queue yet
    // would never complete. Non-blocking: the point is to get the copy
    // moving, not to see it finish.
    ctx->submit(false);
    s->fenceValue = ctx->signal(fence_.get());
    s->slot = slot;
    s->hold = firstFrame_ ? 0 : hold;  // nothing to hold before the first picture
    s->inFlight = true;

    held_ += s->hold;
    firstFrame_ = false;
    nextSlot_ = slot + 1;
}

bool Recorder::poll(Take &out) {
    if (state_ == State::Recording) {
        harvest();
        return false;
    }
    if (state_ != State::Finalizing) return false;
    if (!done_.load(std::memory_order_acquire)) return false;

    if (worker_.joinable()) worker_.join();

    out.path = path_;
    out.width = outW_;
    out.height = outH_;
    out.fpsNum = fpsNum_;
    out.fpsDen = fpsDen_;
    out.frames = written_.load(std::memory_order_relaxed);

    const bool ok = !writerFailed_ && out.frames > 0;
    std::printf("v2: recorded %s -- %dx%d @ %.3g fps, %lld frames (%.2f s)",
                path_.c_str(), outW_, outH_, captureFps(),
                (long long)out.frames, out.seconds());
    if (screen_) {
        // (screen mode: the slots are the encoder's own clock -- what each one showed)
        std::printf(", %lld from the screen, %lld the engine's frame, %lld repeated (behind)", (long long)fromScreen_.load(),
                    (long long)fromEngine_.load(), (long long)repeats_.load());
        // (the honest count -- 2026-11-17: a screen slot whose read-back was not ready holds the picture before it)
        std::printf("; of the screen's, %lld HELD the picture before (longest run %lld)", (long long)screenHeld_.load(),
                    (long long)screenHeldRun_.load());
    } else {
        if (held_) std::printf(", %lld held", (long long)held_);
        if (dropped_) std::printf(", %lld dropped", (long long)dropped_);
    }
    if (slid_ && !screen_) std::printf(", %lld slot(s) cut past the %.1fs hold limit",
                           (long long)slid_, kMaxHoldSeconds);
    std::printf("\n");
    if (!ok) std::fprintf(stderr, "v2: the recording did not produce a usable file\n");
    std::fflush(stdout);

    release();
    state_ = State::Idle;
    return ok;
}

void Recorder::drainAudio(VideoWriter &writer, int64_t &frames) {
    if (!audio_ || !writer.hasAudio() || fbuf_.empty()) return;
    const int ch = audio_->channels();
    for (;;) {
        const int got = audio_->read(fbuf_.data(), int(fbuf_.size()) / ch);
        if (got <= 0) break;
        // FLOAT TO 16-BIT, clamped. XAudio2 mixes in float and can hand
        // back values past unity when several voices land together, and
        // wrapping those instead of clamping is the loudest possible click.
        auto to16 = [](float v) { return int16_t((v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v)) * 32767.0f); };
        const int oc = outCh_ > 0 ? outCh_ : ch;
        if (oc == ch) {
            const int n = got * ch;
            for (int i = 0; i < n; ++i) pcm_[size_t(i)] = to16(fbuf_[size_t(i)]);
        } else {
            // THE FOLD, in the speaker order XAudio2 mixes in (FL FR FC LFE
            // BL BR SL SR): the fronts straight, the centre at -3 dB into
            // both, the rears and sides at -3 dB into their own side, the LFE
            // left out -- the ITU downmix, as a player of the file would do.
            constexpr float k = 0.7071f;
            for (int f = 0; f < got; ++f) {
                const float *sm = &fbuf_[size_t(f) * size_t(ch)];
                float l = sm[0], r = ch > 1 ? sm[1] : sm[0];
                if (ch > 2) l += k * sm[2], r += k * sm[2];
                if (ch > 5) l += k * sm[4], r += k * sm[5];
                if (ch > 7) l += k * sm[6], r += k * sm[7];
                pcm_[size_t(f) * 2] = to16(l);
                pcm_[size_t(f) * 2 + 1] = to16(r);
            }
        }
        writer.writeAudio(pcm_.data(), got, oc, frames);
        frames += got;
    }
}

// THE SCREEN TAKE (screenHwnd -- see the header). Slot n is due at t0Clock_ + n / fps, on this thread's own clock, and
// every slot is written exactly once, so the file's time IS the wall clock and the sound (armed at t0Clock_) stays on
// it. Until a slot is due the engine's converted frames are taken as they come (the newest wins: the fallback picture).
// At the slot: the window as the monitor shows it, if the game is in front and settled; else the engine's newest frame,
// if one came since the screen last fed the take; else the last picture again. BEHIND (more than a slot late -- the
// encoder or the grab took too long): the last picture again without a grab until caught up, NEVER a slot skipped --
// the streamer's rule, and for its reason ("now its playing too fast": a take that drops slots to catch up is short).
void Recorder::screenEncode(VideoWriter &writer, const VideoWriter::Config &cfg, int64_t &written, int64_t &audioFrames) {
    using Clock = std::chrono::steady_clock;
    const auto secs = [this] { return std::chrono::duration<double>(Clock::now() - t0Clock_).count(); };
    const size_t bytes = nv12Bytes(cfg.width, cfg.height);
    std::vector<uint8_t> engine(bytes, 128), shot(bytes, 0);
    std::fill(engine.begin(), engine.begin() + ptrdiff_t(size_t(cfg.width) * size_t(cfg.height)), uint8_t(16));   // (black)
    bool engineNew = false;     // an engine frame came since the last picture written
    const HWND hw = static_cast<HWND>(screen_);
    ScreenGrab grab;
    constexpr double kNoFocus = -1.0e30;   // (not in front)
    double focusSince = kNoFocus;
    const double fps = captureFps();
    timeBeginPeriod(1);   // (Windows' 15.6 ms tick is coarser than a slot: the frames came unevenly -- the streamer's)
    std::vector<Job> jobs;
    int64_t n = 0, heldRun = 0;
    bool firstSaid = false;
    // THE TAKE STARTS ON A PICTURE (user 2026-11-27: "on playback after recording, the starting frame is black. and it lags in
    // the begining"): slot 0 was due the instant the key was pressed, before the screen grab had opened, copied and read back
    // its first picture (~0.1-0.5 s) and before the engine's first converted frame had come back -- so the take began on the
    // fallback buffer's black, then ran the engine's own frames (the RENDERED rate, 13-24 a second, frame generation's left
    // out) held and repeated in clumps until the focus settle (kFocusSettleS, meant for coming BACK to the window) let the
    // screen in. Now the clock waits here, up to kStartWaitS, for the first real picture -- the screen's when the game is in
    // front (it was: the key was pressed in it), else the engine's -- and the take's time and its sound both start on it (the
    // sound heard while waiting is dropped, so they stay together). In front at the start counts as settled.
    {
        constexpr double kStartWaitS = 1.5;
        const auto w0 = Clock::now();
        const bool frontAtStart = GetForegroundWindow() == hw && !IsIconic(hw);
        bool stop = false, got = false;
        for (;;) {
            {
                std::unique_lock<std::mutex> lk(m_);
                cv_.wait_for(lk, std::chrono::milliseconds(4), [this] { return !queue_.empty() || stopRequested_; });
                jobs.assign(queue_.begin(), queue_.end());
                queue_.clear();
                stop = stopRequested_;
            }
            for (const Job &j : jobs) {   // (the engine's frames as they come -- the fallback picture, as below)
                std::memcpy(engine.data(), ring_[j.ring].mapped, bytes);
                ring_[j.ring].withEncoder.store(false, std::memory_order_release);
                engineNew = true;
            }
            jobs.clear();
            if (stop || abandon_) break;
            const double w = std::chrono::duration<double>(Clock::now() - w0).count();
            if ((got = frontAtStart ? grab.grab(hw, cfg.width, cfg.height, shot.data(), w) : engineNew)) break;
            if (w >= kStartWaitS) break;   // (nothing yet: start anyway, on whatever there is)
        }
        t0Clock_ = Clock::now();
        if (audio_ && writer.hasAudio() && !fbuf_.empty()) {   // (the sound heard while waiting: dropped)
            const int ch = audio_->channels();
            while (audio_->read(fbuf_.data(), int(fbuf_.size()) / ch) > 0) {}
        }
        if (frontAtStart) focusSince = -kFocusSettleS;   // (in front when the key was pressed: settled already)
        std::printf("v2: the take starts on %s, %.0f ms after the key\n",
                    !got ? "no picture yet (waited)" : frontAtStart ? "the screen's first picture" : "the engine's first frame",
                    1000.0 * std::chrono::duration<double>(t0Clock_ - w0).count());
        std::fflush(stdout);
    }
    for (;;) {
        const double due = double(n) / fps;
        bool stop = false;
        for (;;) {
            {
                std::unique_lock<std::mutex> lk(m_);
                cv_.wait_until(lk, t0Clock_ + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(due)),
                               [this] { return !queue_.empty() || stopRequested_; });
                jobs.assign(queue_.begin(), queue_.end());
                queue_.clear();
                stop = stopRequested_;
            }
            for (const Job &j : jobs) {
                std::memcpy(engine.data(), ring_[j.ring].mapped, bytes);
                ring_[j.ring].withEncoder.store(false, std::memory_order_release);
                engineNew = true;
            }
            jobs.clear();
            if (stop || abandon_ || secs() >= due) break;
        }
        if (stop || abandon_) break;

        const double t = secs();
        const bool front = GetForegroundWindow() == hw && !IsIconic(hw);
        if (!front) focusSince = kNoFocus;
        else if (focusSince == kNoFocus) focusSince = t;
        const bool late = t - due > 1.0 / fps && writer.hasLastFrame();
        bool shotOk = false;
        if (!late && front && t - focusSince >= kFocusSettleS)
            shotOk = grab.grab(hw, cfg.width, cfg.height, shot.data(), t) && GetForegroundWindow() == hw;
        screenLive_.store(shotOk, std::memory_order_relaxed);
        if (shotOk && !firstSaid) {
            firstSaid = true;
            std::printf("v2: recording the window as the screen shows it -- frame generation's frames and the HUD included\n");
            std::fflush(stdout);
        }
        if (late) {
            writer.repeatLast(n, 1);
            ++repeats_;
        } else if (shotOk) {
            writer.writeFrame(shot.data(), bytes, n);
            ++fromScreen_;
            engineNew = false;
            if (!grab.fresh()) {
                ++screenHeld_;
                if (++heldRun > screenHeldRun_.load()) screenHeldRun_ = heldRun;
            } else {
                heldRun = 0;
            }
        } else if (engineNew || !writer.hasLastFrame()) {
            writer.writeFrame(engine.data(), bytes, n);
            ++fromEngine_;
            engineNew = false;
        } else {
            writer.repeatLast(n, 1);   // (the engine's last frame, held: no new one yet)
            ++fromEngine_;
        }
        ++n;
        written = n;
        written_.store(written, std::memory_order_relaxed);
        drainAudio(writer, audioFrames);
    }
    timeEndPeriod(1);
    screenLive_.store(false, std::memory_order_relaxed);
}

void Recorder::encodeLoop(VideoWriter::Config cfg) {
    VideoWriter writer;
    if (!writer.open(cfg)) {
        writerFailed_ = true;
        // Still drain the queue, or tick() blocks forever on a full ring.
        for (;;) {
            Job job;
            if (!nextJob(job)) break;
            ring_[job.ring].withEncoder.store(false, std::memory_order_release);
        }
        done_.store(true, std::memory_order_release);
        return;
    }

    const size_t bytes = nv12Bytes(cfg.width, cfg.height);
    int64_t written = 0;
    int64_t audioFrames = 0;
    if (audio_ && writer.hasAudio()) {
        const size_t cap = size_t(audio_->channels()) * 4096u;
        fbuf_.assign(cap, 0.0f);
        pcm_.assign(cap, 0);
    }

    if (screen_) {
        screenEncode(writer, cfg, written, audioFrames);
    } else for (;;) {
        Job job;
        if (!nextJob(job)) break;
        if (abandon_) {
            ring_[job.ring].withEncoder.store(false, std::memory_order_release);
            continue;
        }

        // Rule 3, and this is the whole of it: the slots this frame skipped
        // are filled with the PREVIOUS picture, at their own exact times,
        // before the new picture is written at its own.
        if (job.hold > 0 && writer.hasLastFrame()) {
            writer.repeatLast(job.slot - job.hold, job.hold);
            written += job.hold;
        }
        writer.writeFrame(ring_[job.ring].mapped, bytes, job.slot);
        ++written;
        written_.store(written, std::memory_order_relaxed);

        // The encoder copied the pixels into its own media buffer, so the
        // ring slot is free the moment writeFrame returns.
        ring_[job.ring].withEncoder.store(false, std::memory_order_release);

        drainAudio(writer, audioFrames);
    }

    // WHAT IS STILL IN THE RING WHEN THE PICTURE STOPS. The tap keeps
    // running until stop() disarms it, so the last few frames of sound
    // arrive after the last frame of video -- without this the take ends a
    // few milliseconds early and the last footstep is clipped.
    drainAudio(writer, audioFrames);

    if (!writer.close() && !abandon_) writerFailed_ = true;
    written_.store(written, std::memory_order_relaxed);
    done_.store(true, std::memory_order_release);
}

}  // namespace vb
