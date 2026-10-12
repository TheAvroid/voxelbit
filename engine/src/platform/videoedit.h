#pragma once
// ---------------------------------------------------------------------------
// videoedit.h -- the video editor that opens when a take ends.
//
// R starts a take, R again stops it, and the moment the encoder has written the
// file this panel opens with the take already in it. That is the original
// game's flow, in its own words (ui/video-editor.js, veLoadBlob, recoverable
// with `git show 0736c0d:src/ui/video-editor.js`):
//
//     pop the editor open so a fresh capture is ready to trim
//
// THE LAYOUT IS THAT ENGINE'S. Three pieces stacked with a gap, "each visually
// its own element (user), rather than one shared card": a header row of pill
// buttons, the video in its own rounded box sized to the clip ("no letterbox
// bars (user)"), and a WHITE scrubber box ("white scrubber box (user)") holding
// play / time / cut / delete over a dark timeline of clips with trim handles.
// The colours below are its stylesheet's (style-video-editor.css), hex for hex.
//
// THE MODEL IS THAT ENGINE'S TOO. Clips are ranges of the SOURCE take laid on a
// timeline that is the whole take's length:
//
//     cut      splits the clip under the playhead in two
//     delete   removes the selected clip and leaves its gap on the timeline
//     handles  trim a clip's edge, clamped inside its neighbours
//     play     plays the kept clips in order and skips the gaps
//     export   writes exactly those frames, back to back
//
// So nothing touches a pixel until export, and every edit is a list operation.
//
// THE MACHINERY IS v7's (git show 99703c1:v7/src/render/videoedit.h), which was
// the Falcor port of the same panel and was measured before it was removed:
// frames are decoded BY INDEX -- the recorder writes constant rate, so frame n
// is at exactly slotPts(n) -- and the export re-encodes them one slot at a time
// with no clock anywhere. v1's own export note is the reason that matters:
//
//     The export replays this recording in real time and captures presented
//     frames, so any frame the decoder cannot present in time is lost from the
//     file for good.
//
// Here the export is not a race: a slow machine makes a slow export, never a
// file with a frame missing. Three of v7's lessons are load-bearing below and
// are marked where they apply: the _Srgb preview texture (decodeTo), textures
// released a tick late (close), and colours pre-linearised (lin).
//
// AND IT KEEPS THE SOUND, which v7's never had -- that recorder had no audio
// track. The take's AAC is decoded to PCM once at load, previewed through its
// own XAudio2 voice, and written into the export frame by frame on the same
// ruler as the picture, so a cut moves both together.
// ---------------------------------------------------------------------------

#include <Falcor.h>
#include "Utils/Image/Bitmap.h"
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <filesystem>
#include <string>
#include <vector>

#include "platform/audio.h"
#include "platform/mfvideo.h"
#include "platform/recorder.h"

namespace vb {

// ---------------------------------------------------------------------------
// The take's sound, as 48 kHz stereo 16-bit PCM laid on the take's own clock.
//
// NOT decodeToPcm48Stereo, deliberately. That one trims up to 100 ms of
// "codec padding" off the front of an mp3, which is right for a looping bed and
// wrong here: a take's first 100 ms of quiet is real time, and trimming it
// would pull every later sound that much ahead of its picture. Samples are
// placed by their TIMESTAMP instead, so a gap the encoder left stays a gap.
//
// False when the take has no audio track, which is normal -- a take made with
// the sound off, or on a machine with no endpoint -- and the editor then simply
// has nothing to play or to write.
// ---------------------------------------------------------------------------
inline bool decodeTakeAudio(const std::string &path, std::vector<int16_t> *out) {
    out->clear();
    if (!mfInit()) return false;
    ComPtr<IMFSourceReader> rd;
    if (FAILED(::MFCreateSourceReaderFromURL(widen(path).c_str(), nullptr, &rd))) return false;
    rd->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if (FAILED(rd->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE)))
        return false;

    ComPtr<IMFMediaType> want;
    if (FAILED(::MFCreateMediaType(&want))) return false;
    want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    want->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    want->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    want->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000);
    want->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    if (FAILED(rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr,
                                       want.Get())))
        return false;

    for (;;) {
        DWORD flags = 0;
        LONGLONG ts = 0;
        ComPtr<IMFSample> sample;
        const HRESULT hr = rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr,
                                          &flags, &ts, &sample);
        // A read that fails halfway keeps what it has: a take whose last
        // second of sound is lost is still a take worth editing.
        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) break;
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) break;
        if (!sample) continue;

        // WHERE THIS BLOCK BELONGS. More than 10 ms past the end of what is
        // already here is a hole in the stream, and it is filled with silence
        // so everything after it stays on the picture's clock. Less than that
        // is rounding between the muxer's timescale and MF's 100 ns units, and
        // padding it would put a click into every block.
        const int64_t at = int64_t(std::llround(double(ts) * 48000.0 / 1.0e7));
        const int64_t have = int64_t(out->size() / 2);
        if (at > have + 480) out->resize(size_t(at) * 2, 0);

        ComPtr<IMFMediaBuffer> buf;
        if (FAILED(sample->ConvertToContiguousBuffer(&buf))) break;
        BYTE *p = nullptr;
        DWORD len = 0;
        if (FAILED(buf->Lock(&p, nullptr, &len))) break;
        const size_t n = size_t(len) / sizeof(int16_t);
        const size_t base = out->size();
        out->resize(base + n);
        std::memcpy(out->data() + base, p, n * sizeof(int16_t));
        buf->Unlock();
    }
    return !out->empty();
}

// ---------------------------------------------------------------------------
// The editor.
// ---------------------------------------------------------------------------
class VideoEditor {
  public:
    // A range of the source take, in source frame numbers. Half open.
    struct Clip {
        int64_t in = 0;
        int64_t out = 0;
        int64_t frames() const { return out > in ? out - in : 0; }
    };

    // `nameFor("mp4")` / `nameFor("png")` returns a free path for an export or
    // a snapshot. The app owns naming so both land in its recordings folder
    // beside the takes, with its numbering.
    void init(Falcor::ref<Falcor::Device> device, Nv12Convert *conv, AudioDevice *audio,
              std::function<std::string(const char *)> nameFor) {
        device_ = device;
        conv_ = conv;
        audio_ = audio;
        nameFor_ = std::move(nameFor);
        // the preview's NV12 pass, compiled at load: made on first use it cost the editor's first picture ~300 ms
        nv12Pass_ = Falcor::ComputePass::create(device_, "v1/shaders/PreviewNv12.cs.slang", "main");
    }

    // -- A TAKE IS NOT A DOWNLOAD --------------------------------------------
    //
    // (user 2026-09-30: "after Im done with recording it seems to download the
    //  video automatically? prevent that from happening. it should only
    //  download the video when the user presses export")
    //
    // A take recorded for the editor is written under `dir` -- the app's
    // scratch folder, out of the recordings folder -- and is the editor's to
    // throw away: close() deletes it, exported or not. Only export (and
    // snapshot) put a file where the user keeps them.
    void setScratchDir(std::string dir) { scratchDir_ = std::move(dir); }
    bool isScratch(const std::string &path) const {
        return !scratchDir_.empty() && path.compare(0, scratchDir_.size(), scratchDir_) == 0;
    }

    bool isOpen() const { return open_; }
    bool exporting() const { return exp_.active; }
    int64_t frameCount() const { return take_.frames; }
    bool wantsClose() const { return closeRequested_; }
    // The last file an export or a snapshot wrote -- --edit-test reads it.
    const std::string &lastSaved() const { return lastSaved_; }

    // -----------------------------------------------------------------------
    // Take a finished recording and open on it.
    // -----------------------------------------------------------------------
    bool load(const Take &take);

    // -----------------------------------------------------------------------
    // Close the panel.
    //
    // THE PANEL GOES NOW; ITS TEXTURES GO NEXT TICK, and that split is v7's
    // crash fix rather than tidiness. onGuiRender only BUILDS a draw list --
    // Falcor renders it after onFrameRender returns and resolves each image
    // through `reinterpret_cast<Texture*>(pCmd->TextureId)->getSRV()`. Dropping
    // the last reference to the preview from inside a draw frees it while a
    // queued command still points at it: in v7 the game fell over the moment
    // the close box was clicked. Parking the references in retire_ keeps them
    // alive until the next tick, by which time that list has been consumed.
    // -----------------------------------------------------------------------
    void close();

    // Everything, for the app's shutdown. The voice goes before the device
    // that made it -- see AudioDevice::close.
    void shutdown() {
        close();
        retire_.clear();
        destroyVoice();
    }

    // -----------------------------------------------------------------------
    // Per frame, on the render thread.
    // -----------------------------------------------------------------------
    void tick(Falcor::RenderContext *ctx, double now);

    // -----------------------------------------------------------------------
    // Keys, from the app's onKeyEvent -- see there for which.
    // -----------------------------------------------------------------------
    void togglePlay() {
        if (exp_.active || clips_.empty()) return;
        if (playing_) {
            pause();
            return;
        }
        // v1's vePlay: a playhead sitting in a gap (or at the very end)
        // starts from the first kept frame rather than doing nothing.
        if (clipAt(playhead_) < 0 || playhead_ >= clips_.back().out - 1) seek(clips_[0].in);
        pos_ = double(playhead_);
        playing_ = true;
        playClip_ = -1;  // advancePlayback starts the sound on its first tick
    }

    void step(int d) {
        if (exp_.active) return;
        pause();
        seek(playhead_ + d);
    }

    // v1's veSplit: the clip under the playhead becomes two at the playhead.
    // An edge is not a cut -- it would make a clip of nothing.
    void cut() {
        if (exp_.active) return;
        const int i = clipAt(playhead_);
        if (i < 0) return;
        Clip &c = clips_[size_t(i)];
        if (playhead_ <= c.in || playhead_ >= c.out) return;
        const Clip right{playhead_, c.out};
        c.out = playhead_;
        clips_.insert(clips_.begin() + i + 1, right);
        sel_ = i + 1;
    }

    // v1's veDelete, with one difference: the LAST clip cannot go. v1 allowed
    // it and fell back to "no recording yet", which here would be an editor
    // with nothing to play and an export button that writes an empty file.
    void deleteSelected() {
        if (exp_.active || sel_ < 0 || sel_ >= int(clips_.size()) || clips_.size() <= 1) return;
        clips_.erase(clips_.begin() + sel_);
        sel_ = std::min(sel_, int(clips_.size()) - 1);
        if (clipAt(playhead_) < 0) {
            pause();
            seek(clips_[size_t(sel_)].in);
        }
    }

    void requestClose() { closeRequested_ = true; }

    // Scripted: keep only these ranges and export, for --edit-test.
    void setClips(const std::vector<Clip> &c) {
        if (c.empty()) return;
        clips_ = c;
        sel_ = 0;
        seek(clips_[0].in);
    }
    void startExportNow() { startExport(); }
    // ...and a drag on the timeline, for --edit-test's scrub (the panel's own Drag::Scrub, without a mouse)
    void testScrubTo(int64_t f) {
        if (drag_ == Drag::None) pause();
        drag_ = Drag::Scrub;
        testDrag() = true;   // drawTimeline would end a drag no mouse is holding
        seek(f);
    }
    void testRelease() {
        testDrag() = false;
        drag_ = Drag::None;
    }
    static bool &testDrag() {
        static bool on = false;
        return on;
    }
    bool isPlaying() const { return playing_; }

    // -----------------------------------------------------------------------
    // The panel. `scale` is the window font scale -- 1 with the pixel face,
    // whatever makes Consolas the right size without it.
    // -----------------------------------------------------------------------
    void draw(float fbW, float fbH, float scale);

  private:
    // ── colour ────────────────────────────────────────────────────────────
    //
    // PRE-LINEARISED, and v7 measured why: Falcor's ImGui writes vertex colours
    // straight into an sRGB target, so the hardware encodes them a second time
    // and every colour comes out LIFTED -- (14,18,25) rendered as (66,75,88).
    // The rest of this engine's UI was tuned by eye in that lifted space and is
    // left alone; this panel is v1's stylesheet, hex for hex, so each hex is
    // put through the inverse curve on its way in and lands on itself.
    static float s2l(float c) {
        return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    }
    // ...AND SO IS EVERY ALPHA. The blend happens in linear light on an sRGB
    // target, where CSS blends the encoded values, so v1's opacities came out
    // far too weak: the first photograph of this panel had the game barely
    // dimmed behind an 0.82 backdrop and the disabled pills a pale smear on
    // the white box. Over black, CSS leaves (1-a) of the ENCODED value, which
    // is (1-a)^2.2 of the linear one -- so that is what is asked for here.
    static float alin(float a) { return 1.0f - std::pow(std::clamp(1.0f - a, 0.0f, 1.0f), 2.2f); }
    static ImU32 lin(uint32_t hex, float a = 1.0f) {
        return ImGui::ColorConvertFloat4ToU32(ImVec4(s2l(float((hex >> 16) & 255) / 255.0f),
                                                     s2l(float((hex >> 8) & 255) / 255.0f),
                                                     s2l(float(hex & 255) / 255.0f), alin(a)));
    }

    // ── the edit ──────────────────────────────────────────────────────────
    double fps() const { return take_.fps(); }
    int64_t total() const { return take_.frames; }

    int64_t keptFrames() const {
        int64_t n = 0;
        for (const Clip &c : clips_) n += c.frames();
        return n;
    }

    // The clip holding source frame f, or -1 when f is in a gap.
    int clipAt(int64_t f) const {
        for (size_t i = 0; i < clips_.size(); ++i)
            if (f >= clips_[i].in && f < clips_[i].out) return int(i);
        return -1;
    }

    void seek(int64_t f) {
        playhead_ = std::clamp<int64_t>(f, 0, std::max<int64_t>(0, total() - 1));
        pos_ = double(playhead_);
    }

    void pause() {
        playing_ = false;
        stopVoice();
        playClip_ = -1;
    }

    // v1's vePlayLoop: kept clips play in order, a gap is jumped, and the end
    // of the last clip stops and puts the playhead back on the first
    // (veStopAtEnd). The sound is restarted on every jump, which is the only
    // moment the picture moves discontinuously.
    void advancePlayback(double dt);

    // The end of the run of clips that starts at clip i and butts together.
    int64_t runEnd(int i) const {
        size_t k = size_t(i);
        while (k + 1 < clips_.size() && clips_[k].out == clips_[k + 1].in) ++k;
        return clips_[k].out;
    }

    // ── sound ─────────────────────────────────────────────────────────────
    //
    // ONE VOICE, RECREATED ON EVERY START. Stop + FlushSourceBuffers would be
    // the obvious way to reposition it, but Stop only takes effect on the next
    // audio pass, so a flush straight after it can leave the old buffer
    // playing under the new one. DestroyVoice is synchronous, and a source
    // voice costs well under a millisecond to make.
    int64_t sampleOf(int64_t frame) const {
        return take_.fpsNum > 0 ? frame * 48000 * take_.fpsDen / take_.fpsNum : 0;
    }

    void startVoice(int64_t fromFrame, int64_t toFrame);
    void stopVoice() { destroyVoice(); }
    void destroyVoice() {
        if (voice_) {
            voice_->DestroyVoice();
            voice_ = nullptr;
        }
    }

    // ── decode + upload ───────────────────────────────────────────────────
    bool decodeTo(Falcor::RenderContext *ctx, int64_t srcFrame, Falcor::ref<Falcor::Texture> &tex);

    // v1's clip thumbnail: the take's first picture, drawn inside every clip
    // at half opacity (.veClip .veThumb { opacity: 0.5 }). Point-sampled down
    // to ~256 wide on the CPU -- it is a texture behind a gradient, and the
    // opacity has to be in its alpha, see decodeTo.
    void makeThumb(Falcor::RenderContext *ctx);

    // -- THE FILMSTRIP (user 2026-09-27: "in the video editor at the slider,
    //    the video is very blurry. can you maybe zoom out of the video in the
    //    slider to allow for more detail") -------------------------------------
    //
    // WHY IT WAS BLURRY. One thumbnail -- the take's first frame, point-
    // sampled down to 256 wide -- drawn "cover" into a clip that is thousands
    // of pixels wide and 62 tall. Cover crops to the clip's shape, so what
    // showed was a thin horizontal slice of that 256-px picture magnified ten
    // times and more.
    //
    // NOW IT IS ZOOMED OUT: whole frames at the strip's height, side by side
    // along the clip the way an editor's filmstrip is, each one the moment of
    // the take under it. kStripFrames of them, spaced evenly through the take,
    // box-filtered (not point-sampled) down to kStripH rows, built one per
    // quiet tick so opening the editor never stalls.
    static constexpr int kStripFrames = 16;
    static constexpr int kStripH = 180;
    struct StripFrame {
        int64_t src = 0;
        Falcor::ref<Falcor::Texture> tex;
    };
    std::vector<StripFrame> strip_;
    bool dragging() const { return drag_ != Drag::None; }
    void buildStrip(Falcor::RenderContext *ctx);   // a finished tile from stripLoop into a texture, one a tick

    // -- THE DECODERS, OFF THE RENDER THREAD (user 2026-10-12: "after recording, the video editor is insanely
    //    laggy. investigate and fix") ------------------------------------------------------------------------
    // Measured on a 3820x1990 take (1870 frames), all of it on the render thread before:
    //
    //     forward, one frame                      14.4 ms   (RGB32 through MF's video processor)
    //     ONE frame back (seek + decode to it)     ~450 ms   (the keyframe is up to a second behind)
    //     the filmstrip, on the preview's reader   9.8 s     (a strip frame, then the preview's seek back,
    //                                                          sixteen times -- every quiet tick after opening)
    //
    // So the preview has its OWN reader on its own thread (previewLoop) that always works on the NEWEST frame
    // asked for and drops a stale one partway, and while a drag is on it shows the keyframe at once and only
    // then goes on to the exact frame. The filmstrip has another (stripLoop), below normal priority. The
    // render thread posts what it wants and uploads what is finished -- it never decodes (the slice export's
    // decodeTo still does, on reader_, where waiting is free).
    struct Worker {
        std::thread preview, strip;
        std::mutex mu;
        std::condition_variable cv;
        bool stop = false;
        int64_t want = -1;     // the newest frame the panel asked for
        uint64_t seq = 0;      // ...bumped on every ask, so the same frame can be asked again
        bool scrub = false;    // a drag is on: the keyframe now beats the exact frame later
        std::vector<uint8_t> ready;   // the newest finished picture, BGRA at the take's size
        int64_t readyIdx = -1;
        bool fresh = false;
        struct Tile {
            int64_t src = 0;
            int w = 0, h = 0;
            std::vector<uint8_t> px;   // empty: the frame would not decode (a hole the draw skips)
        };
        std::vector<Tile> tiles;   // finished filmstrip frames, not yet textures
    };
    Worker dec_;
    int64_t asked_ = -1;   // the frame last posted to dec_
    // THE PREVIEW GOES UP AS NV12 and is turned into a picture on the GPU (shaders/PreviewNv12.cs.slang):
    // 11.5 MB a frame into nv12Buf_ instead of 30 MB of BGRA through updateTextureData, which measured 10 ms
    // median and 37 ms worst of render thread at 3820x1990. preview_ is then RGBA16Float, LINEAR -- what the
    // _Srgb texture's sampler used to return.
    Falcor::ref<Falcor::Buffer> nv12Buf_;
    Falcor::ref<Falcor::ComputePass> nv12Pass_;
    void showNv12(Falcor::RenderContext *ctx);
    bool workersOn() const { return dec_.preview.joinable(); }
    void startWorkers();
    void stopWorkers();
    void post(int64_t frame, bool scrub);
    void previewLoop(std::string path);
    void stripLoop(std::string path, int64_t frames);
    // The built frame nearest a source frame, or null.
    Falcor::Texture *stripNearest(int64_t src) const {
        Falcor::Texture *best = nullptr;
        int64_t bd = -1;
        for (const StripFrame &f : strip_) {
            if (!f.tex) continue;
            const int64_t d = std::llabs(f.src - src);
            if (bd < 0 || d < bd) { bd = d; best = f.tex.get(); }
        }
        return best;
    }

    // ── the panel ─────────────────────────────────────────────────────────
    //
    // SIZED IN v1's PIXELS, SCALED TO THIS FONT. The stylesheet is written in
    // CSS pixels against a 9 px face; `u` is one of those pixels here, so every
    // radius, pad and gap keeps its proportion to the text whatever the window.
    // (v7's note: fixed pixel counts gave a 60 px timeline under 28 px text at
    // 3820x1990 -- a strip too thin to aim a handle at.)
    void drawPanel(float fbW, float fbH, float dt);

    // #veTimeline: the dark strip inside the white box. Clips sit at their
    // SOURCE position, so a deleted clip leaves its gap -- v1's model, which
    // is what makes "delete" read as cutting a piece out of the take.
    void drawTimeline(ImDrawList *dl, ImVec2 o, ImVec2 sz, float u);

    // ── widgets ───────────────────────────────────────────────────────────
    //
    // .veTool / .veCtl: a dark pill, and on hover v1's "non-toggle -> gold
    // outline + lift (user)": the border and text go gold and the pill rises
    // 3 px with a shadow under it, eased over 0.15 s as the CSS transition is.
    // Kept in the window's storage under the button's id with a salt, so it
    // can never collide with anything ImGui itself files under that id.
    static ImGuiID liftId(const char *id) { return ImGui::GetID(id) ^ 0x5bd1e995u; }
    static float &pillLiftRef(ImGuiID id) {
        return *ImGui::GetStateStorage()->GetFloatRef(id, 0.0f);
    }
    static float pillLift(const char *id) {
        const float u = ImGui::GetFontSize() / 12.0f;
        return pillLiftRef(liftId(id)) * 3.0f * u;
    }

    bool pill(const char *id, const char *label, ImVec2 pos, ImVec2 size, bool enabled,
              float dt);

    // The play pill's glyph, drawn rather than typed: the pixel face has no
    // triangle or bars, and v1's were the unicode ▶ and ❚❚.
    void playGlyph(ImDrawList *dl, ImVec2 a, ImVec2 size, bool enabled) {
        const float u = ImGui::GetFontSize() / 12.0f;
        const ImVec2 c(a.x + size.x * 0.5f, a.y + size.y * 0.5f);
        const float s = size.y * 0.22f;
        const bool hov = enabled && pillLiftRef(liftId("##play")) > 0.5f;
        const ImU32 col = lin(hov ? 0xffd76a : 0xcfe0f4, enabled ? 1.0f : 0.4f);
        if (playing_) {
            const float bw = s * 0.55f, gapw = s * 0.45f;
            dl->AddRectFilled(ImVec2(c.x - gapw * 0.5f - bw, c.y - s),
                              ImVec2(c.x - gapw * 0.5f, c.y + s), col, u);
            dl->AddRectFilled(ImVec2(c.x + gapw * 0.5f, c.y - s),
                              ImVec2(c.x + gapw * 0.5f + bw, c.y + s), col, u);
        } else {
            dl->AddTriangleFilled(ImVec2(c.x - s * 0.7f, c.y - s), ImVec2(c.x - s * 0.7f, c.y + s),
                                  ImVec2(c.x + s * 1.0f, c.y), col);
        }
    }

    // A vertical two-stop gradient with rounded corners. AddRectFilledMultiColor
    // cannot round, so the corners come from AddRectFilled and the colours are
    // rewritten over the vertices it just emitted (v7's softui trick).
    static void gradientRect(ImDrawList *dl, ImVec2 a, ImVec2 b, float r, ImU32 top, ImU32 bot) {
        const int v0 = dl->VtxBuffer.Size;
        dl->AddRectFilled(a, b, IM_COL32_WHITE, r);
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, a,
                                                      ImVec2(a.x, b.y), top, bot);
    }

    // box-shadow: 0 <dy> <blur> rgba(0,0,0,<alpha>) -- as concentric rounded
    // rects of rising alpha, which is what a blur looks like at this size.
    static void softShadow(ImDrawList *dl, ImVec2 a, ImVec2 b, float r, float dy, float blur,
                           float alpha) {
        const int n = 6;
        for (int i = n; i >= 1; --i) {
            const float k = float(i) / float(n);
            const float grow = blur * 0.5f * k;
            dl->AddRectFilled(ImVec2(a.x - grow, a.y + dy - grow), ImVec2(b.x + grow, b.y + dy + grow),
                              ImGui::ColorConvertFloat4ToU32(
                                  ImVec4(0, 0, 0, alin(alpha * (1.0f - k) * 0.35f + 0.01f))),
                              r + grow);
        }
    }

    // ── export ────────────────────────────────────────────────────────────
    //
    // v1's quality target: the export only has to preserve an already
    // compressed master, so it runs at VE_EXPORT_BPP = 0.10 bits a pixel, half
    // the recording's, bounded as veExportRate bounds it. v1 also carried a
    // measured overshoot factor for MediaRecorder; the MF encoder lands close
    // to its request (v7 measured it), so there is nothing to calibrate.
    double exportRate(int w, int h) const {
        return std::clamp(double(w) * double(h) * fps() * 0.10, 8.0e6, 100.0e6);
    }

    void startExport();

    // A slice of TIME per rendered frame, so the label keeps counting and the
    // window keeps answering. v7 used a fixed sixteen frames, which is ~25 ms
    // at 1080p -- and several times that at the 3820x1990 the recorder now
    // writes, where a frame count would turn the panel into a slide show.
    // Synchronous readback, and only here: an export has no clock to miss, so
    // waiting is free in the only sense that matters.
    void stepExport(Falcor::RenderContext *ctx);

    // THE SOUND FOR OUTPUT FRAME n IS THE SOUND OF SOURCE FRAME m, written at
    // n's place. Both ends come from the same integer ruler (sampleOf), so the
    // pieces tile the output exactly -- no gap, no overlap -- and a cut moves
    // the sound with the picture to the sample.
    void writeAudioFor(int64_t outFrame, int64_t srcFrame) {
        if (!hasAudio_ || !exp_.writer.hasAudio()) return;
        const int64_t a0 = sampleOf(outFrame), a1 = sampleOf(outFrame + 1);
        const int64_t n = a1 - a0;
        if (n <= 0) return;
        const int64_t s0 = sampleOf(srcFrame);
        const int64_t have = int64_t(pcm_.size() / 2);
        exp_.pcm.assign(size_t(n) * 2, 0);
        const int64_t take = std::clamp<int64_t>(have - s0, 0, n);
        if (take > 0) std::memcpy(exp_.pcm.data(), pcm_.data() + s0 * 2, size_t(take) * 4);
        exp_.writer.writeAudio(exp_.pcm.data(), int(n), 2, a0);
    }

    int64_t exportedFrames() const { return exp_.fast ? exp_.progress.load() : exp_.frame; }
    void runExportThread();   // the fast path's loop (videoedit.cpp)

    void finishExport() {
        const bool ok = exp_.writer.close();
        const double secs =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - exp_.t0).count();
        const std::string name = baseName(exp_.path);
        status_ = ok ? "saved " + name : "failed writing " + name;
        if (ok) lastSaved_ = exp_.path;
        std::printf("v2: %s %s -- %lld frames at %dx%d%s in %.1f s (decode %.1f ms a frame)\n",
                    ok ? "exported" : "FAILED", exp_.path.c_str(), (long long)exp_.frame, exp_.w,
                    exp_.h, hasAudio_ ? " with sound" : "", secs,
                    decodes_ ? decodeMs_ / double(decodes_) : 0.0);
        std::fflush(stdout);
        exp_.reset();
        // The export decoded through the same reader and the same rgba_ the
        // preview uses, so the picture on screen is no longer what those
        // bytes hold -- and a snapshot reads them. Ask again.
        shown_ = -1;
        asked_ = -1;
        if (!clips_.empty()) seek(clips_[0].in);
    }

    void cancelExport() {
        if (!exp_.active) return;
        if (exp_.fast) {   // the thread lets go of the writer first
            exp_.cancel = true;
            if (exp_.th.joinable()) exp_.th.join();
        }
        exp_.writer.close();
        if (!exp_.path.empty()) std::remove(exp_.path.c_str());
        exp_.reset();
        shown_ = -1;  // see finishExport
        asked_ = -1;
        status_ = "export cancelled";
    }

    // v1's veSnapshot: the frame at the playhead at the take's own resolution,
    // saved as a png beside it.
    void snapshot();

    static std::string baseName(const std::string &p) {
        const size_t k = p.find_last_of("/\\");
        return k == std::string::npos ? p : p.substr(k + 1);
    }

    // To the Recycle Bin, not gone for good -- see the delete button.
    static void recycle(const std::string &path) {
        char full[MAX_PATH];
        if (!::GetFullPathNameA(path.c_str(), MAX_PATH, full, nullptr)) return;
        std::string from(full);
        from.push_back('\0');   // SHFileOperation wants a double-NUL-terminated list
        SHFILEOPSTRUCTA op{};
        op.wFunc = FO_DELETE;
        op.pFrom = from.c_str();
        op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
        const int rc = ::SHFileOperationA(&op);
        std::printf("v2: take %s %s\n", full, rc == 0 && !op.fAnyOperationsAborted ? "sent to the Recycle Bin" : "could NOT be deleted");
        std::fflush(stdout);
    }

    static void revealInExplorer(const std::string &path) {
        if (path.empty()) return;
        char full[MAX_PATH];
        if (!::GetFullPathNameA(path.c_str(), MAX_PATH, full, nullptr)) return;
        const std::string arg = std::string("/select,\"") + full + "\"";
        ::ShellExecuteA(nullptr, "open", "explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
    }

    // v1's veFmt: mm:ss.
    static std::string mmss(double s) {
        const int t = int(s < 0.0 ? 0.0 : s);
        char b[16];
        std::snprintf(b, sizeof(b), "%02d:%02d", t / 60, t % 60);
        return b;
    }

    static constexpr int kExportSliceMs = 40;

    enum class Drag { None, Scrub, TrimIn, TrimOut };

    struct ExportState {
        bool active = false;
        // THE FAST PATH (2026-10-11, user: "speed up the export"): its own reader in NV12, every
        // frame handed to the encoder as the decoder gave it, on its own thread at full speed --
        // no RGB, no GPU round trip and wait a frame, no 40 ms slices. The slice path below stays
        // for a take the NV12 reader will not open (V2_EXPORT_SLOW=1 forces it).
        bool fast = false;
        VideoReader rd;
        std::thread th;
        std::atomic<bool> cancel{false}, done{false}, failed{false};
        std::atomic<int64_t> progress{0};
        VideoWriter writer;
        Falcor::ref<Falcor::Buffer> nv12, read;
        Falcor::ref<Falcor::Fence> fence;
        std::vector<int16_t> pcm;
        int w = 0, h = 0;
        int clip = 0;
        int64_t src = 0, frame = 0, total = 0;
        std::string path;
        std::chrono::steady_clock::time_point t0;
        void reset() {
            if (th.joinable()) th.join();
            rd.close();
            fast = false;
            cancel = false, done = false, failed = false;
            progress = 0;
            active = false;
            nv12 = read = nullptr;
            fence = nullptr;
            pcm.clear();
            clip = 0;
            src = frame = total = 0;
            path.clear();
        }
    };

    Falcor::ref<Falcor::Device> device_;
    Nv12Convert *conv_ = nullptr;
    AudioDevice *audio_ = nullptr;
    std::function<std::string(const char *)> nameFor_;

    VideoReader reader_;
    Take take_;
    std::vector<Clip> clips_;
    std::vector<uint8_t> rgba_;
    std::vector<int16_t> pcm_;
    bool hasAudio_ = false;
    IXAudio2SourceVoice *voice_ = nullptr;
    int playClip_ = -1;

    Falcor::ref<Falcor::Texture> preview_, srcTex_, thumb_;
    // Textures whose last reference was dropped during a draw. Cleared at the
    // top of the next tick -- see close().
    std::vector<Falcor::ref<Falcor::Texture>> retire_;

    bool open_ = false;
    bool playing_ = false;
    bool closeRequested_ = false;
    std::string pendingDelete_;
    std::string scratchDir_;       // takes under here are the editor's own -- see setScratchDir    // the take to recycle once close() has let go of it
    int sel_ = 0;
    int64_t playhead_ = 0;  // SOURCE frame
    double pos_ = 0.0;      // the playhead with its fraction, while playing
    int64_t shown_ = -1;
    int64_t dragPreview_ = -1;
    double lastNow_ = 0.0;
    double decodeMs_ = 0.0;  // readFrame time, summed over an export
    int64_t decodes_ = 0;
    Drag drag_ = Drag::None;
    int dragClip_ = -1;

    std::string status_;
    std::string lastSaved_;
    ExportState exp_;
};

}  // namespace vb
