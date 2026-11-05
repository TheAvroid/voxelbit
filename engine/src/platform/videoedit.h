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
// play / time / cut / delete over a dark timeline. The colours below are its
// stylesheet's (style-video-editor.css), hex for hex -- except the timeline's
// accent, which is GOLD (user 2026-10-14: "at the bottom instead of a purple
// slider, make it gold").
//
// -- TRACKS, LIKE DAVINCI RESOLVE (user 2026-10-14: "setup a thing in the video
//    editor to have multiple layers of video and sound like davinci resolve.
//    make it where I can drag in a sound file or a video file and layer the
//    video") ----------------------------------------------------------------
//
// The timeline is a stack of LANES: video tracks V1, V2 ... above the ruler's
// middle, sound tracks A1, A2 ... below it, as Resolve draws them. A clip is a
// range of one MEDIA file laid on one lane:
//
//     start    where it sits on the timeline        (timeline frames)
//     len      how long it is                       (timeline frames)
//     src      how far into its file it begins      (timeline frames)
//
// The take is media 0, on V1 and A1 with its two halves LINKED (a cut, a move,
// a trim or a delete takes both). A file dropped on the window from Explorer --
// or picked with "add file" -- becomes another media: dropped on a lane it goes
// there at the mouse; anywhere else it goes at the playhead. Either way it never
// lands on top of a clip already on that lane: it climbs to the next free track,
// so a video dropped over the take is a LAYER above it. A video file's sound
// comes in linked on a sound track the same way.
//
// THE PICTURE IS A COMPOSITE. Each video track decodes its own clip (one worker
// thread per track, the take's NV12 machinery) into its own float texture, and
// shaders/EditComposite.cs.slang lays them onto one canvas bottom to top -- each
// layer fitted to the frame, times its size, at its position and opacity. The
// higher track wins. The canvas is the preview, the export's source and the
// snapshot, so what is on screen is what is written. The selected layer can be
// dragged about on the preview and sized with the wheel.
//
// THE SOUND IS A MIX. Every unmuted sound clip is summed, at its volume, into
// short blocks that are streamed to one XAudio2 voice while playing -- and the
// picture follows that voice's sample clock, so the two cannot drift. The export
// writes the same mix, block for frame, on the same integer ruler (sampleOf).
//
// THE MACHINERY IS v7's (git show 99703c1:v7/src/render/videoedit.h): frames are
// decoded BY INDEX and the export re-encodes them one slot at a time with no
// clock anywhere, so a slow machine makes a slow export, never a file with a
// frame missing. When the timeline is plain enough -- every visible clip
// full-frame, full size, opaque, at the take's size -- the export takes the fast
// path: the decoder's NV12 straight into the encoder on a thread of its own.
// ---------------------------------------------------------------------------

#include <Falcor.h>
#include "Utils/Image/Bitmap.h"
#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#ifndef _WIN32
#include <climits>
#include <cstdlib>
#include <sys/wait.h>
#include <unistd.h>
#endif
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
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
// A file's sound, as 48 kHz stereo 16-bit PCM laid on the file's own clock.
//
// NOT decodeToPcm48Stereo, deliberately. That one trims up to 100 ms of
// "codec padding" off the front of an mp3, which is right for a looping bed and
// wrong here: a take's first 100 ms of quiet is real time, and trimming it
// would pull every later sound that much ahead of its picture. Samples are
// placed by their TIMESTAMP instead, so a gap the encoder left stays a gap.
//
// False when the file has no audio track, which is normal -- a take made with
// the sound off, or on a machine with no endpoint -- and the editor then simply
// has nothing to play or to write for it.
// ---------------------------------------------------------------------------
#ifndef _WIN32
// LINUX (the native port, 2026-11-04): ffmpeg, as mfvideo.h's reader -- 48 kHz stereo s16 on the file's own clock:
// aresample's async fill puts every sample at its timestamp (a gap the encoder left stays a gap, as above), first_pts
// starts the clock at 0. A file with no audio track gives no bytes and says false, as on Windows.
inline bool decodeTakeAudio(const std::string &path, std::vector<int16_t> *out) {
    out->clear();
    ff::Proc pr;
    if (!pr.start({ff::tool("V2_FFMPEG", "ffmpeg"), "-hide_banner", "-loglevel", "error", "-i", path, "-vn", "-map",
                   "0:a:0", "-af", "aresample=async=1:first_pts=0", "-f", "s16le", "-ar", "48000", "-ac", "2", "pipe:1"},
                  false, false, true))
        return false;
    std::vector<int16_t> buf(48000);
    for (;;) {
        const ssize_t r = ::read(pr.out, buf.data(), buf.size() * sizeof(int16_t));
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        out->insert(out->end(), buf.begin(), buf.begin() + r / ssize_t(sizeof(int16_t)));
    }
    pr.finish();
    if (out->size() & 1) out->pop_back();
    return !out->empty();
}
#else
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
#endif

// ---------------------------------------------------------------------------
// The editor.
// ---------------------------------------------------------------------------
class VideoEditor {
  public:
    // A range of the TAKE, in its frame numbers. Half open. (setClips only.)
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
        // the passes are compiled at load: made on first use the NV12 one cost the editor's first picture ~300 ms
        nv12Pass_ = Falcor::ComputePass::create(device_, "v1/shaders/PreviewNv12.cs.slang", "main");
        compPass_ = Falcor::ComputePass::create(device_, "v1/shaders/EditComposite.cs.slang", "main");
        Falcor::Sampler::Desc sd;
        sd.setFilterMode(Falcor::TextureFilteringMode::Linear, Falcor::TextureFilteringMode::Linear,
                         Falcor::TextureFilteringMode::Point);
        sd.setAddressingMode(Falcor::TextureAddressingMode::Clamp, Falcor::TextureAddressingMode::Clamp,
                             Falcor::TextureAddressingMode::Clamp);
        sampler_ = device_->createSampler(sd);
        const float black[4] = {0, 0, 0, 1};
        dummy_ = device_->createTexture2D(1, 1, Falcor::ResourceFormat::RGBA32Float, 1, 1, black,
                                          Falcor::ResourceBindFlags::ShaderResource);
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
    // snapshot) put a file where the user keeps them. A file brought in by a
    // drop is the user's own and is never touched.
    void setScratchDir(std::string dir) { scratchDir_ = std::move(dir); }
    bool isScratch(const std::string &path) const {
        return !scratchDir_.empty() && path.compare(0, scratchDir_.size(), scratchDir_) == 0;
    }

    bool isOpen() const { return open_; }
    bool exporting() const { return exp_.active; }
    int64_t frameCount() const { return take_.frames; }
    bool wantsClose() const { return closeRequested_; }
    bool importing() const { return !imports_.empty() || !pendingDrops_.empty(); }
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
    // the last reference to a texture from inside a draw frees it while a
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
    void togglePlay();

    void step(int d) {
        if (exp_.active) return;
        pause();
        seek(playhead_ + d);
    }

    // The blade: the selected clip (and what is linked to it) splits at the
    // playhead -- or, with nothing selected under the playhead, every clip the
    // playhead crosses, on every track, as Resolve's Ctrl+B does.
    void cut();
    // Delete: the selected clip goes and the clips after it on its tracks
    // close up the gap (Resolve's ripple delete) -- so cutting a piece out of
    // the take still exports the rest back to back. Backspace is a LIFT: the
    // clip goes and leaves its gap.
    void deleteSelected() { removeSelected(true); }
    void liftSelected() { removeSelected(false); }
    void undo();
    void redo();

    void requestClose() { closeRequested_ = true; }

    // A file dropped on the window (onDroppedFile). Placed at the next draw,
    // which knows where the mouse is over the lanes.
    void dropFile(const std::string &path) { pendingDrops_.push_back(path); }
    // ...and the same without a mouse: at the playhead, a layer if anything is
    // under it there. `scale` is the new picture's size (--edit-test's PiP).
    void importFile(const std::string &path, float scale = 1.0f);

    // Scripted: lay these ranges of the take back to back on V1/A1 and export,
    // for --edit-test. Other tracks are left as they are.
    void setClips(const std::vector<Clip> &c);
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
    // THE GOLD (user 2026-10-14): the playhead, the handles, the selection. The
    // pills' own hover gold (0xd2a453 / 0xffd76a) is the same family.
    static constexpr uint32_t kGold = 0xf2b632;
    static constexpr uint32_t kGoldLight = 0xffd76a;
    static constexpr uint32_t kGoldDeep = 0xd2a453;

    // ── the media and the clips ───────────────────────────────────────────
    static constexpr int kMaxTracks = 8;   // of each kind
    static constexpr int kPeakSamples = 480;   // one waveform peak per 10 ms

    // The filmstrip of one video file (user 2026-09-27: "the video is very
    // blurry ... zoom out of the video in the slider"): whole frames at the
    // strip's height, kStripFrames of them spread through the file, box-
    // filtered (not point-sampled) down to kStripH rows on a below-normal
    // thread of their own, and drawn side by side along every clip of it.
    static constexpr int kStripFrames = 24;
    static constexpr int kStripH = 180;
    struct Tile {
        int64_t src = 0;   // the file's frame
        int w = 0, h = 0;
        std::vector<uint8_t> px;   // empty: the frame would not decode (a hole the draw skips)
    };
    struct StripJob {
        std::thread th;
        std::mutex mu;
        std::atomic<bool> stop{false};
        std::vector<Tile> tiles;   // finished, not yet textures
    };
    struct StripFrame {
        int64_t src = 0;
        Falcor::ref<Falcor::Texture> tex;
    };

    struct Media {
        std::string path, name;
        bool video = false;
        int w = 0, h = 0, fpsNum = 0, fpsDen = 1;
        int64_t frames = 0;              // its own pictures
        std::vector<int16_t> pcm;        // 48 kHz stereo; empty: no sound
        std::vector<uint8_t> peaks;      // the waveform, one a kPeakSamples block
        std::unique_ptr<StripJob> job;
        std::vector<StripFrame> strip;
        bool sound() const { return !pcm.empty(); }
    };
    std::vector<std::unique_ptr<Media>> media_;
    static std::unique_ptr<Media> probeMedia(const std::string &path);   // any thread

    struct TClip {
        int id = 0;
        int media = 0;
        bool audio = false;
        int track = 0;                   // V1/A1 = 0
        int64_t start = 0, len = 0, src = 0;   // timeline frames -- see the top of the file
        int link = -1;                   // clips sharing one move, trim, cut and delete
        float scale = 1.0f, x = 0.0f, y = 0.0f, opacity = 1.0f;   // a picture's place (x, y: frame widths)
        float volume = 1.0f;
        int64_t end() const { return start + len; }
        bool covers(int64_t f) const { return f >= start && f < start + len; }
    };
    std::vector<TClip> clips_;
    int nextId_ = 1, nextLink_ = 1;
    std::array<bool, kMaxTracks> vHidden_{}, aMuted_{};
    int selId_ = -1;

    // ── the edit ──────────────────────────────────────────────────────────
    double fps() const { return take_.fps(); }
    int64_t endFrame() const {
        int64_t e = 0;
        for (const TClip &c : clips_) e = std::max(e, c.end());
        return e;
    }
    // A file's length in timeline frames.
    int64_t mediaLen(int mi) const;
    // The file's own frame showing at timeline frame f of clip c.
    int64_t mediaFrame(const TClip &c, int64_t f) const;
    int clipIndex(int id) const {
        for (size_t i = 0; i < clips_.size(); ++i)
            if (clips_[i].id == id) return int(i);
        return -1;
    }
    // The clip on a lane at frame f, or -1.
    int clipOn(bool audio, int track, int64_t f) const {
        for (size_t i = 0; i < clips_.size(); ++i)
            if (clips_[i].audio == audio && clips_[i].track == track && clips_[i].covers(f)) return int(i);
        return -1;
    }
    bool laneFree(bool audio, int track, int64_t a, int64_t b) const {
        for (const TClip &c : clips_)
            if (c.audio == audio && c.track == track && c.start < b && c.end() > a) return false;
        return true;
    }
    // A clip and everything linked to it, as indices.
    std::vector<int> groupOf(int idx) const {
        std::vector<int> g;
        if (idx < 0 || idx >= int(clips_.size())) return g;
        const int link = clips_[size_t(idx)].link;
        for (size_t i = 0; i < clips_.size(); ++i)
            if (int(i) == idx || (link >= 0 && clips_[i].link == link)) g.push_back(int(i));
        return g;
    }
    bool inSelection(int idx) const {
        const int s = clipIndex(selId_);
        if (s < 0) return false;
        if (s == idx) return true;
        return clips_[size_t(s)].link >= 0 && clips_[size_t(s)].link == clips_[size_t(idx)].link;
    }
    // Overwrite: whatever else is on the lane inside [a, b) goes, is trimmed or
    // is split around it -- what Resolve does to a clip dropped on another.
    void clearRange(bool audio, int track, int64_t a, int64_t b, const std::vector<int> &keepIds);
    void removeSelected(bool ripple);
    int lanesV() const;   // lanes on show: every used track and one empty above
    int lanesA() const;

    // -- undo: the whole clip list, before each edit --------------------------
    struct Snap {
        std::vector<TClip> clips;
        std::array<bool, kMaxTracks> vHidden, aMuted;
        int sel;
    };
    std::vector<Snap> undo_, redo_;
    int undoTag_ = 0;
    double undoAt_ = -1.0;
    // `tag` merges a run of the same small edit (a wheel, a value drag) into one step
    void pushUndo(int tag = 0);
    void dropLastUndo() {
        if (!undo_.empty()) undo_.pop_back();
        undoTag_ = 0;
    }

    void seek(int64_t f) {
        playhead_ = std::clamp<int64_t>(f, 0, std::max<int64_t>(0, endFrame() - 1));
        pos_ = double(playhead_);
    }

    void pause() {
        playing_ = false;
        destroyVoice();
    }

    // Playing: the picture follows the voice's sample clock (or the frame
    // clock with no sound device), and the end of the last clip stops it.
    void advancePlayback(double dt);

    // ── sound ─────────────────────────────────────────────────────────────
    //
    // ONE VOICE, RECREATED ON EVERY START (Stop + FlushSourceBuffers only take
    // effect on the next audio pass, so the old sound could play under the
    // new). While it plays it is kept three 100 ms blocks ahead by feedAudio,
    // each block the mix of every unmuted sound clip at that moment -- so an
    // edit made while playing is heard a few blocks later.
    int64_t sampleOf(int64_t frame) const {
        return take_.fpsNum > 0 ? frame * 48000 * take_.fpsDen / take_.fpsNum : 0;
    }
    double frameOfSample(int64_t s) const {
        return take_.fpsDen > 0 ? double(s) * double(take_.fpsNum) / (48000.0 * double(take_.fpsDen)) : 0.0;
    }
    // The timeline's sound for samples [s0, s0 + n), stereo, summed and clamped.
    void mixRange(int64_t s0, int n, int16_t *out) const;
    bool anySound() const;
    static constexpr int kBlock = 4800;
    void startAudio(int64_t fromFrame);
    void feedAudio();
    void destroyVoice() {
        if (voice_) {
            voice_->DestroyVoice();
            voice_ = nullptr;
        }
    }

    // ── the pictures ──────────────────────────────────────────────────────
    //
    // -- THE DECODERS, OFF THE RENDER THREAD (user 2026-10-12: "after recording,
    //    the video editor is insanely laggy. investigate and fix") ------------
    // Measured on a 3820x1990 take: one frame forward 14.4 ms, ONE frame back
    // (seek + decode to it) ~450 ms. So each VIDEO TRACK has its own reader on
    // its own thread (trackLoop) that always works on the NEWEST frame asked
    // for and drops a stale one partway; while a drag is on it shows the
    // keyframe at once and only then goes on to the exact frame. The render
    // thread posts what it wants and uploads what is finished -- it never
    // decodes, except for an export or a snapshot, where waiting is free.
    //
    // A track's picture goes up as NV12 and is made a picture on the GPU
    // (shaders/PreviewNv12.cs.slang): 11.5 MB a frame at 3820x1990 instead of
    // 30 MB of BGRA through updateTextureData (10 ms median, 37 worst).
    struct TrackDec {
        std::thread th;
        std::mutex mu;
        std::condition_variable cv;
        bool stop = false;
        int wantMedia = -1;
        std::string wantPath;
        int64_t want = -1;      // the newest frame the panel asked for
        uint64_t seq = 0;       // ...bumped on every ask, so the same frame can be asked again
        bool scrub = false;     // a drag is on: the keyframe now beats the exact frame later
        std::vector<uint8_t> ready;   // the newest finished picture, NV12 at its file's size
        int readyMedia = -1, readyW = 0, readyH = 0;
        int64_t readyIdx = -1;
        bool fresh = false;
        // the render thread's side
        int askedMedia = -1;
        int64_t asked = -1;
        std::vector<uint8_t> up;
        Falcor::ref<Falcor::Buffer> nv12;
        Falcor::ref<Falcor::Texture> tex;   // RGBA16Float, LINEAR -- what an _Srgb sampler would return
    };
    std::array<std::unique_ptr<TrackDec>, kMaxTracks> dec_;
    TrackDec &dec(int track);
    void stopDecoders();
    void post(TrackDec &d, int media, int64_t frame, bool scrub);
    void trackLoop(TrackDec *d);
    void upload(Falcor::RenderContext *ctx, TrackDec &d, const uint8_t *nv12, int w, int h);
    bool dragging() const { return drag_ != Drag::None || stageDrag_; }

    // The canvas: the project's frame (the take's size), every layer on it.
    Falcor::ref<Falcor::Texture> canvas_, snapTex_, dummy_;
    Falcor::ref<Falcor::ComputePass> nv12Pass_, compPass_;
    Falcor::ref<Falcor::Sampler> sampler_;
    // A layer's place on the canvas, in canvas pixels [x0, y0, x1, y1]: the
    // file fitted inside the frame keeping its shape, times its size, moved.
    Falcor::float4 layerRect(const TClip &c) const;
    void composite(Falcor::RenderContext *ctx, int64_t f);
    // The exact frame f of every layer, decoded here and now (export, snapshot).
    void composeExact(Falcor::RenderContext *ctx, int64_t f);
    std::array<std::unique_ptr<VideoReader>, kMaxTracks> exRd_;
    std::array<int, kMaxTracks> exRdMedia_{};
    // ...and the file frame each last decoded: a 24 fps file on a 60 fps timeline asks for each of its frames
    // two or three times running, and a reader asked again for the frame it is on SEEKS -- back to the keyframe
    // and forward again, dearer the further from it (the first layered export's ticks grew 100 -> 245 ms)
    std::array<int64_t, kMaxTracks> exRdFrame_{};
    std::vector<uint8_t> exBuf_;
    void closeExactReaders() {
        for (auto &r : exRd_) r.reset();
        exRdMedia_.fill(-1);
        exRdFrame_.fill(-1);
    }

    void startStrip(int mi);
    static void stripLoop(StripJob *job, std::string path, int64_t frames);
    void buildStrips();   // a finished tile into a texture, one a file a tick
    // The built frame of a file nearest its frame `src`, or null.
    static Falcor::Texture *stripNearest(const Media &m, int64_t src) {
        Falcor::Texture *best = nullptr;
        int64_t bd = -1;
        for (const StripFrame &f : m.strip) {
            if (!f.tex) continue;
            const int64_t d = std::llabs(f.src - src);
            if (bd < 0 || d < bd) { bd = d; best = f.tex.get(); }
        }
        return best;
    }

    // ── bringing files in ─────────────────────────────────────────────────
    // Where a new file goes: on a lane at a frame, or (onLane false) at the
    // playhead on the lowest free track.
    struct DropAt {
        bool onLane = false, audioLane = false;
        int track = 0;
        int64_t frame = 0;
        float scale = 1.0f;
    };
    // Probed and its sound decoded on a thread of its own -- a song is a
    // second of decoding, which is not the render thread's to spend.
    struct Import {
        std::thread th;
        std::atomic<bool> done{false};
        std::string path;
        DropAt at;
        std::unique_ptr<Media> m;
    };
    std::vector<std::unique_ptr<Import>> imports_;
    std::vector<std::string> pendingDrops_;
    void startImport(const std::string &path, const DropAt &at);
    void finishImports();
    void placeMedia(std::unique_ptr<Media> m, const DropAt &at);
    // "add file": the Windows picker, on a thread so the game keeps drawing.
    std::thread picker_;
    std::mutex pickedMu_;
    std::vector<std::string> picked_;
    std::atomic<bool> picking_{false};
    void openPicker();

    // ── the panel ─────────────────────────────────────────────────────────
    //
    // SIZED IN v1's PIXELS, SCALED TO THIS FONT. The stylesheet is written in
    // CSS pixels against a 9 px face; `u` is one of those pixels here, so every
    // radius, pad and gap keeps its proportion to the text whatever the window.
    void drawPanel(float fbW, float fbH, float dt);
    void drawStage(ImDrawList *dl, ImVec2 a, ImVec2 b, float u);
    // The lanes: a header column (V2 V1 A1 A2 -- click to hide or mute), the
    // ruler, and the clips at their place in time.
    void drawTimeline(ImDrawList *dl, ImVec2 o, ImVec2 sz, float u);
    float laneV_ = 38.0f, laneA_ = 28.0f, rulerH_ = 15.0f;   // set by drawPanel, in pixels
    // What the lanes show: [viewStart_, viewStart_ + viewLen) frames. The
    // length fits the timeline (with room after it to drop into) times the
    // wheel's zoom, and holds still while something is being dragged.
    double viewStart_ = 0.0, zoom_ = 1.0, fitLen_ = 0.0;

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
    // A pill that is a number: drag it sideways, roll the wheel on it, or
    // double-click it back to `def`. The gold under its label is how far along
    // [lo, hi] it is. Returns its width.
    float valuePill(const char *id, const char *fmt, float &v, float lo, float hi, float def,
                    float shown, ImVec2 pos, float h, float dt);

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
    // the recording's, bounded as veExportRate bounds it.
    double exportRate(int w, int h) const {
        return std::clamp(double(w) * double(h) * fps() * 0.10, 8.0e6, 100.0e6);
    }

    void startExport();
    // The fast path is open when every picture that can show is a whole frame
    // of a file at the take's size, opaque, unmoved: then the frame at any
    // moment IS the top clip's decoded NV12, with no compositing to do.
    bool fastExportOk() const;
    // The top visible video clip at f, or -1 (a gap: black).
    int topVideo(int64_t f) const {
        int best = -1;
        for (size_t i = 0; i < clips_.size(); ++i) {
            const TClip &c = clips_[i];
            if (c.audio || vHidden_[size_t(c.track)] || !c.covers(f)) continue;
            if (best < 0 || c.track > clips_[size_t(best)].track) best = int(i);
        }
        return best;
    }

    // A slice of TIME per rendered frame, so the label keeps counting and the
    // window keeps answering. Synchronous readback, and only here: an export
    // has no clock to miss, so waiting is free in the only sense that matters.
    void stepExport(Falcor::RenderContext *ctx);

    // THE SOUND FOR OUTPUT FRAME n IS THE MIX AT n. Both ends come from the
    // same integer ruler (sampleOf), so the pieces tile the output exactly --
    // no gap, no overlap -- and a cut moves the sound with the picture.
    // the sound of TIMELINE frame `frame`, written as OUTPUT frame `outFrame`'s (see ExportState::first)
    void writeAudioFor(int64_t frame, int64_t outFrame) {
        if (!exp_.writer.hasAudio()) return;
        const int64_t a0 = sampleOf(frame), a1 = sampleOf(frame + 1);
        const int64_t n = a1 - a0;
        if (n <= 0) return;
        exp_.pcm.resize(size_t(n) * 2);
        mixRange(a0, int(n), exp_.pcm.data());
        exp_.writer.writeAudio(exp_.pcm.data(), int(n), 2, sampleOf(outFrame));
    }

    int64_t exportedFrames() const { return exp_.fast ? exp_.progress.load() : exp_.frame; }
    void runExportThread();   // the fast path's loop (videoedit.cpp)
    void finishExport();
    void cancelExport();

    // v1's veSnapshot: the frame at the playhead at the take's own resolution,
    // saved as a png -- the composite, every layer, decoded exactly. Asked for
    // from the panel and done on the next tick, which has a render context.
    void snapshot() { snapPending_ = !exp_.active; }
    void doSnapshot(Falcor::RenderContext *ctx);
    bool snapPending_ = false;

    static std::string baseName(const std::string &p) {
        const size_t k = p.find_last_of("/\\");
        return k == std::string::npos ? p : p.substr(k + 1);
    }

#ifndef _WIN32
    // LINUX: a program run and waited for (gio, gdbus, xdg-open), its exit status -- -1 when it could not start
    static int runAndWait(const std::vector<std::string> &argv) {
        std::vector<char *> a;
        for (const std::string &s : argv) a.push_back(const_cast<char *>(s.c_str()));
        a.push_back(nullptr);
        const pid_t pid = fork();
        if (pid < 0) return -1;
        if (pid == 0) {
            execvp(a[0], a.data());
            _exit(127);
        }
        int st = 0;
        if (waitpid(pid, &st, 0) < 0) return -1;
        return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    }
    static std::string fullPath(const std::string &path) {
        char full[PATH_MAX];
        return realpath(path.c_str(), full) ? std::string(full) : std::string();
    }
    // To the desktop's Trash (gio trash -- the freedesktop.org trash spec), not gone for good: the Recycle Bin's
    // counterpart, restorable from the file manager
    static void recycle(const std::string &path) {
        const std::string full = fullPath(path);
        if (full.empty()) return;
        const int rc = runAndWait({"gio", "trash", full});
        std::printf("v2: take %s %s\n", full.c_str(), rc == 0 ? "sent to the Trash" : "could NOT be deleted");
        std::fflush(stdout);
    }
    // The file manager, with the take selected (org.freedesktop.FileManager1.ShowItems -- Nemo, Nautilus, Dolphin);
    // the folder alone when nothing answers that
    static void revealInExplorer(const std::string &path) {
        const std::string full = fullPath(path);
        if (full.empty()) return;
        if (runAndWait({"gdbus", "call", "--session", "--dest", "org.freedesktop.FileManager1", "--object-path",
                        "/org/freedesktop/FileManager1", "--method", "org.freedesktop.FileManager1.ShowItems",
                        "['file://" + full + "']", ""}) == 0)
            return;
        const size_t k = full.find_last_of('/');
        if (fork() == 0) {
            setsid();
            execlp("xdg-open", "xdg-open", full.substr(0, k == std::string::npos ? 0 : k).c_str(), static_cast<char *>(nullptr));
            _exit(127);
        }
    }
#else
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
#endif

    // v1's veFmt: mm:ss.
    static std::string mmss(double s) {
        const int t = int(s < 0.0 ? 0.0 : s);
        char b[16];
        std::snprintf(b, sizeof(b), "%02d:%02d", t / 60, t % 60);
        return b;
    }

    static constexpr int kExportSliceMs = 40;

    enum class Drag { None, Scrub, TrimIn, TrimOut, Move };

    struct ExportState {
        bool active = false;
        // THE FAST PATH (2026-10-11, user: "speed up the export"): readers in NV12, every frame
        // handed to the encoder as the decoder gave it, on its own thread at full speed -- no
        // RGB, no GPU round trip, no 40 ms slices. The slice path below composites (V2_EXPORT_SLOW=1
        // forces it).
        bool fast = false;
        std::vector<std::unique_ptr<VideoReader>> rds;   // the fast path's, one a file
        std::thread th;
        std::atomic<bool> cancel{false}, done{false};
        std::atomic<int64_t> progress{0};
        VideoWriter writer;
        Falcor::ref<Falcor::Buffer> nv12, read;
        Falcor::ref<Falcor::Fence> fence;
        std::vector<int16_t> pcm;
        int w = 0, h = 0;
        int64_t frame = 0, total = 0;   // OUTPUT frames: the file's own, from 0
        // ...STARTING AT THE FIRST CLIP, not at the timeline's 0 (user 2026-10-17: "v2.edit_005.mp4 isnt loading its just
        // a black screen" -- its clips began 20.5 s into the timeline, so the export opened on 20.5 s of black and
        // silence): output frame o is timeline frame first + o
        int64_t first = 0;
        std::string path;
        std::chrono::steady_clock::time_point t0;
        void reset() {
            if (th.joinable()) th.join();
            rds.clear();
            fast = false;
            cancel = false, done = false;
            progress = 0;
            active = false;
            nv12 = read = nullptr;
            fence = nullptr;
            pcm.clear();
            frame = total = first = 0;
            path.clear();
        }
    };

    Falcor::ref<Falcor::Device> device_;
    Nv12Convert *conv_ = nullptr;
    AudioDevice *audio_ = nullptr;
    std::function<std::string(const char *)> nameFor_;

    Take take_;   // the take: the project's size and frame rate
    IXAudio2SourceVoice *voice_ = nullptr;
    std::array<std::vector<int16_t>, 4> abuf_;
    int abufNext_ = 0;
    int64_t aStart_ = 0, aCursor_ = 0;   // timeline samples: where the voice began, what is queued to

    // Textures whose last reference was dropped during a draw. Cleared at the
    // top of the next tick -- see close().
    std::vector<Falcor::ref<Falcor::Texture>> retire_;

    bool open_ = false;
    bool playing_ = false;
    bool closeRequested_ = false;
    std::string pendingDelete_;   // the take to recycle once close() has let go of it
    std::string scratchDir_;      // takes under here are the editor's own -- see setScratchDir
    int64_t playhead_ = 0;  // TIMELINE frame
    double pos_ = 0.0;      // the playhead with its fraction, while playing
    int64_t dragPreview_ = -1;
    double lastNow_ = 0.0;
    Drag drag_ = Drag::None;
    int dragId_ = -1;              // the clip a trim or a move grabbed
    std::vector<TClip> dragOrig_;  // the clips as they were when it was grabbed
    int64_t dragGrab_ = 0;         // the frame under the mouse then
    int dragLane_ = 0;             // the track under the mouse then
    bool dragChanged_ = false;
    bool stageDrag_ = false, stageMoved_ = false;
    ImVec2 stagePress_{0, 0};

    std::string status_;
    std::string lastSaved_;
    ExportState exp_;
};

}  // namespace vb
