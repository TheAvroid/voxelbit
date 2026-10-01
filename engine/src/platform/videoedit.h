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
#include <chrono>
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
    bool load(const Take &take) {
        close();
        if (take.path.empty()) return false;
        if (!reader_.open(take.path)) {
            std::fprintf(stderr, "v2: could not open %s for editing\n", take.path.c_str());
            return false;
        }
        take_ = take;
        // TRUST THE FILE over the recorder's own numbers where they differ:
        // the reader took them out of the container, which is what any player
        // will do too -- and --edit opens files the recorder never saw.
        if (reader_.frames() > 0) take_.frames = reader_.frames();
        take_.fpsNum = reader_.fpsNum();
        take_.fpsDen = reader_.fpsDen();
        take_.width = reader_.width();
        take_.height = reader_.height();
        if (take_.frames <= 0) {
            std::fprintf(stderr, "v2: %s has no frames to edit\n", take.path.c_str());
            reader_.close();
            return false;
        }

        const auto t0 = std::chrono::steady_clock::now();
        hasAudio_ = decodeTakeAudio(take_.path, &pcm_);

        clips_.assign(1, Clip{0, take_.frames});
        sel_ = 0;
        playhead_ = 0;
        pos_ = 0.0;
        shown_ = -1;
        dragPreview_ = -1;
        playing_ = false;
        closeRequested_ = false;
        status_.clear();
        lastSaved_.clear();
        thumb_ = nullptr;  // rebuilt from the first frame decoded, see tick
        for (auto &s : strip_) if (s.tex) retire_.push_back(std::move(s.tex));
        strip_.clear();   // the filmstrip, rebuilt a frame a tick -- see buildStrip
        open_ = true;

        const double ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0)
                .count();
        std::printf("v2: editing %s -- %dx%d, %lld frames at %.3g fps, %s (%.0f ms)\n",
                    take_.path.c_str(), take_.width, take_.height, (long long)take_.frames, fps(),
                    hasAudio_ ? "with sound" : "no sound", ms);
        std::fflush(stdout);
        return true;
    }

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
    void close() {
        cancelExport();
        stopVoice();
        reader_.close();
        // ...AND IF IT WAS DELETED, IT GOES NOW -- the reader has let go of it.
        if (!pendingDelete_.empty()) {
            if (!isScratch(pendingDelete_)) recycle(pendingDelete_);
            pendingDelete_.clear();
        }
        // ...AND A SCRATCH TAKE GOES WHATEVER WAS DONE WITH IT -- see
        // setScratchDir. Not to the Recycle Bin: it was never in a folder
        // anybody saw.
        if (open_ && isScratch(take_.path)) {
            std::error_code ec;
            std::filesystem::remove(take_.path, ec);
            take_ = Take{};
        }
        clips_.clear();
        pcm_.clear();
        pcm_.shrink_to_fit();
        hasAudio_ = false;
        if (preview_) retire_.push_back(std::move(preview_));
        if (srcTex_) retire_.push_back(std::move(srcTex_));
        if (thumb_) retire_.push_back(std::move(thumb_));
        for (auto &s : strip_) if (s.tex) retire_.push_back(std::move(s.tex));
        strip_.clear();
        preview_ = srcTex_ = thumb_ = nullptr;
        shown_ = -1;
        playing_ = false;
        closeRequested_ = false;
        open_ = false;
    }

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
    void tick(Falcor::RenderContext *ctx, double now) {
        retire_.clear();
        const double dt = lastNow_ > 0.0 ? std::clamp(now - lastNow_, 0.0, 0.25) : 0.0;
        lastNow_ = now;
        if (!open_) return;

        if (exp_.active) {
            stepExport(ctx);
            return;
        }

        if (playing_) advancePlayback(dt);

        // The preview follows whichever frame the panel most recently asked
        // for -- the playhead normally, the edge being trimmed while a handle
        // is held, so the cut can be placed by eye.
        const int64_t want = dragPreview_ >= 0 ? dragPreview_ : playhead_;
        if (want != shown_ && want >= 0 && decodeTo(ctx, want, preview_)) {
            shown_ = want;
            if (!thumb_) makeThumb(ctx);
        } else if (!playing_ && !dragging()) {
            buildStrip(ctx);   // one filmstrip frame a quiet tick
        }
    }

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

    // -----------------------------------------------------------------------
    // The panel. `scale` is the window font scale -- 1 with the pixel face,
    // whatever makes Consolas the right size without it.
    // -----------------------------------------------------------------------
    void draw(float fbW, float fbH, float scale) {
        if (!open_) return;
        const float dt = std::clamp(ImGui::GetIO().DeltaTime, 0.0f, 0.1f);

        ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(fbW, fbH), ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
        const ImGuiWindowFlags flags =
            ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
            ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoNav;
        if (ImGui::Begin("##v2video", nullptr, flags)) {
            ImGui::SetWindowFontScale(scale);
            drawPanel(fbW, fbH, dt);
        }
        ImGui::End();
        ImGui::PopStyleVar(3);
    }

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
    void advancePlayback(double dt) {
        pos_ += dt * fps();
        int64_t f = int64_t(pos_);
        int ci = clipAt(f);
        if (ci < 0) {
            // In a gap, or past the last clip: the next clip that ends after
            // here, if there is one.
            int next = -1;
            for (size_t i = 0; i < clips_.size(); ++i)
                if (clips_[i].out > f) {
                    next = int(i);
                    break;
                }
            if (next < 0) {
                pause();
                seek(clips_.empty() ? 0 : clips_[0].in);
                return;
            }
            f = clips_[size_t(next)].in;
            pos_ = double(f);
            ci = next;
        }
        playhead_ = f;
        if (ci != playClip_) {
            // A clip that butts onto the one just played (the two halves of a
            // cut) is the same sound carrying on: the voice was submitted to
            // the end of the whole run, so it is left alone.
            const bool carriesOn = playClip_ >= 0 && ci == playClip_ + 1 && voice_ &&
                                   clips_[size_t(playClip_)].out == clips_[size_t(ci)].in;
            if (!carriesOn) startVoice(f, runEnd(ci));
            playClip_ = ci;
        }
    }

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

    void startVoice(int64_t fromFrame, int64_t toFrame) {
        destroyVoice();
        if (!hasAudio_ || !audio_ || !audio_->ready()) return;
        const int64_t have = int64_t(pcm_.size() / 2);
        const int64_t a = std::min(sampleOf(fromFrame), have);
        const int64_t b = std::min(sampleOf(toFrame), have);
        if (b <= a) return;
        WAVEFORMATEX wfx{};
        wfx.wFormatTag = WAVE_FORMAT_PCM;
        wfx.nChannels = 2;
        wfx.nSamplesPerSec = 48000;
        wfx.wBitsPerSample = 16;
        wfx.nBlockAlign = 4;
        wfx.nAvgBytesPerSec = 48000 * 4;
        if (FAILED(audio_->engine()->CreateSourceVoice(&voice_, &wfx))) {
            voice_ = nullptr;
            return;
        }
        // The buffer points straight into pcm_, which close() clears only
        // after stopVoice has destroyed this.
        XAUDIO2_BUFFER buf{};
        buf.AudioBytes = UINT32(pcm_.size() * sizeof(int16_t));
        buf.pAudioData = reinterpret_cast<const BYTE *>(pcm_.data());
        buf.PlayBegin = UINT32(a);
        buf.PlayLength = UINT32(b - a);
        buf.Flags = XAUDIO2_END_OF_STREAM;
        if (FAILED(voice_->SubmitSourceBuffer(&buf))) {
            destroyVoice();
            return;
        }
        voice_->Start(0);
    }
    void stopVoice() { destroyVoice(); }
    void destroyVoice() {
        if (voice_) {
            voice_->DestroyVoice();
            voice_ = nullptr;
        }
    }

    // ── decode + upload ───────────────────────────────────────────────────
    bool decodeTo(Falcor::RenderContext *ctx, int64_t srcFrame, Falcor::ref<Falcor::Texture> &tex) {
        if (srcFrame < 0) return false;
        const auto t0 = std::chrono::steady_clock::now();
        if (!reader_.readFrame(srcFrame, rgba_)) return false;
        decodeMs_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0)
                         .count();
        ++decodes_;
        const uint32_t w = uint32_t(reader_.width()), h = uint32_t(reader_.height());
        // THE ALPHA BYTE IS THE IMAGE'S OPACITY. Falcor's GUI shader returns
        // the texture sample for an image and ignores the vertex colour
        // entirely (Gui.slang: `useGuiImage ? guiImage.Sample(...)`), and the
        // blend is SrcAlpha -- so an RGB32 frame whose unused byte came back 0
        // would draw as nothing at all. Checked on one pixel and repaired only
        // when it is actually wrong, which it usually is not.
        if (rgba_.size() >= 4 && rgba_[3] != 255)
            for (size_t i = 3; i < rgba_.size(); i += 4) rgba_[i] = 255;
        if (!tex || tex->getWidth() != w || tex->getHeight() != h) {
            if (tex) retire_.push_back(std::move(tex));
            // ── BGRA8UnormSrgb, AND THE _Srgb HALF IS THE WHOLE POINT ──────
            //
            // v7 shipped this as BGRA8Unorm and the preview came out visibly
            // brighter than both the game and the file -- reported as "the
            // recorder adds exposure". ImGui draws into an sRGB target, so
            // the hardware encodes whatever the shader writes; bytes that are
            // already encoded got the curve twice (measured: file luma 63.1,
            // preview 126.0). An _Srgb view linearises on the way in, so the
            // encode on the way out lands back on the original bytes. It also
            // puts the export's box filter in linear light.
            tex = device_->createTexture2D(w, h, Falcor::ResourceFormat::BGRA8UnormSrgb, 1, 1,
                                           nullptr, Falcor::ResourceBindFlags::ShaderResource);
            tex->setName("v2::videoedit::frame");
        }
        ctx->updateTextureData(tex.get(), rgba_.data());
        return true;
    }

    // v1's clip thumbnail: the take's first picture, drawn inside every clip
    // at half opacity (.veClip .veThumb { opacity: 0.5 }). Point-sampled down
    // to ~256 wide on the CPU -- it is a texture behind a gradient, and the
    // opacity has to be in its alpha, see decodeTo.
    void makeThumb(Falcor::RenderContext *ctx) {
        const int w = reader_.width(), h = reader_.height();
        if (w <= 0 || h <= 0 || rgba_.size() < size_t(w) * size_t(h) * 4) return;
        const int step = std::max(1, w / 256);
        const int tw = std::max(1, w / step), th = std::max(1, h / step);
        std::vector<uint8_t> t(size_t(tw) * size_t(th) * 4);
        for (int y = 0; y < th; ++y)
            for (int x = 0; x < tw; ++x) {
                const uint8_t *s = &rgba_[(size_t(y * step) * size_t(w) + size_t(x * step)) * 4];
                uint8_t *d = &t[(size_t(y) * size_t(tw) + size_t(x)) * 4];
                d[0] = s[0];
                d[1] = s[1];
                d[2] = s[2];
                d[3] = uint8_t(std::lround(255.0f * alin(0.5f)));  // see lin()
            }
        thumb_ = device_->createTexture2D(uint32_t(tw), uint32_t(th),
                                          Falcor::ResourceFormat::BGRA8UnormSrgb, 1, 1, t.data(),
                                          Falcor::ResourceBindFlags::ShaderResource);
        thumb_->setName("v2::videoedit::thumb");
        (void)ctx;
    }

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
    std::vector<uint8_t> stripRgba_;
    bool dragging() const { return drag_ != Drag::None; }
    void buildStrip(Falcor::RenderContext *ctx) {
        if (exp_.active || int(strip_.size()) >= kStripFrames) return;
        const int64_t N = std::max<int64_t>(1, take_.frames);
        const int k = int(strip_.size());
        const int64_t src = std::min<int64_t>(N - 1, int64_t((double(k) + 0.5) / kStripFrames * double(N)));
        StripFrame f;
        f.src = src;
        if (!reader_.readFrame(src, stripRgba_)) {
            strip_.push_back(std::move(f));   // a hole; the draw skips it
            return;
        }
        shown_ = -1;   // the reader moved; the preview re-decodes its own frame
        const int w = reader_.width(), h = reader_.height();
        const int th = std::min(kStripH, h), tw = std::max(1, int(std::lround(double(w) * th / h)));
        std::vector<uint8_t> t(size_t(tw) * size_t(th) * 4);
        for (int y = 0; y < th; ++y) {
            const int y0 = int(int64_t(y) * h / th), y1 = std::max(y0 + 1, int(int64_t(y + 1) * h / th));
            for (int x = 0; x < tw; ++x) {
                const int x0 = int(int64_t(x) * w / tw), x1 = std::max(x0 + 1, int(int64_t(x + 1) * w / tw));
                uint32_t acc[3] = {0, 0, 0};
                for (int yy = y0; yy < y1; ++yy)
                    for (int xx = x0; xx < x1; ++xx) {
                        const uint8_t *s = &stripRgba_[(size_t(yy) * size_t(w) + size_t(xx)) * 4];
                        acc[0] += s[0]; acc[1] += s[1]; acc[2] += s[2];
                    }
                const uint32_t n = uint32_t((y1 - y0) * (x1 - x0));
                uint8_t *d = &t[(size_t(y) * size_t(tw) + size_t(x)) * 4];
                d[0] = uint8_t(acc[0] / n);
                d[1] = uint8_t(acc[1] / n);
                d[2] = uint8_t(acc[2] / n);
                d[3] = uint8_t(std::lround(255.0f * alin(0.85f)));   // see lin(); brighter than v1's 0.5
            }
        }
        f.tex = device_->createTexture2D(uint32_t(tw), uint32_t(th),
                                         Falcor::ResourceFormat::BGRA8UnormSrgb, 1, 1, t.data(),
                                         Falcor::ResourceBindFlags::ShaderResource);
        f.tex->setName("v2::videoedit::strip");
        strip_.push_back(std::move(f));
        (void)ctx;
    }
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
    void drawPanel(float fbW, float fbH, float dt) {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float E = ImGui::GetFontSize();
        const float u = E / 12.0f;

        // #vePanel: the game dimmed behind a modal.
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(fbW, fbH), lin(0x06080c, 0.82f));

        // -- the three pieces' sizes --------------------------------------
        const float btnH = E + 13.0f * u;
        const float gap = 12.0f * u;
        const float dockPad = 13.0f * u;
        const float timelineH = 62.0f * u;
        const float dockH = dockPad * 2.0f + btnH + 10.0f * u + timelineH;
        const float aspect =
            take_.height > 0 ? float(take_.width) / float(take_.height) : 16.0f / 9.0f;
        // #veWrap: as wide as v1's min(920px, 94vw) reads on this screen, then
        // narrowed until the whole column fits vertically -- the video box is
        // the one piece with give in it.
        float wrapW = std::min(fbW * 0.94f, std::max(fbW * 0.62f, 820.0f));
        const float availH = fbH * 0.94f - btnH - dockH - gap * 2.0f;
        if (wrapW / aspect > availH) wrapW = std::max(availH * aspect, 320.0f);
        const float videoH = wrapW / aspect;
        const float colH = btnH + gap + videoH + gap + dockH;
        const float x0 = std::floor((fbW - wrapW) * 0.5f);
        float y = std::floor((fbH - colH) * 0.5f);

        // -- #veTop: the title, and the tools ------------------------------
        {
            const char *title = "video editor";
            const ImVec2 ts = ImGui::CalcTextSize(title);
            const float ty = y + (btnH - ts.y) * 0.5f;
            dl->AddText(ImVec2(x0 + 2.0f * u, ty + 2.0f * u), lin(0x000000, 0.5f), title);
            dl->AddText(ImVec2(x0, ty), lin(0xe8edf4), title);

            // Right to left, so the row ends flush with the video box.
            float rx = x0 + wrapW;
            auto tool = [&](const char *id, const char *label, bool enabled) {
                const float w = ImGui::CalcTextSize(label).x + 28.0f * u;
                rx -= w;
                const bool hit = pill(id, label, ImVec2(rx, y), ImVec2(w, btnH), enabled, dt);
                rx -= 8.0f * u;
                return hit;
            };
            const bool busy = exp_.active;
            if (tool("##done", "done", true)) requestClose();
            // (a scratch take is not a file to show -- only what export wrote)
            if (tool("##reveal", "show file", !lastSaved_.empty() || (!take_.path.empty() && !isScratch(take_.path))))
                revealInExplorer(lastSaved_.empty() ? take_.path : lastSaved_);
            char exportLbl[32];
            if (busy)
                std::snprintf(exportLbl, sizeof(exportLbl), "exporting %d%%",
                              int(std::min<int64_t>(99, exp_.total > 0
                                                            ? exp_.frame * 100 / exp_.total
                                                            : 0)));
            else
                std::snprintf(exportLbl, sizeof(exportLbl), "export");
            if (tool("##export", exportLbl, !busy)) startExport();
            if (tool("##snap", "snapshot", !busy)) snapshot();
            // -- DELETE THE TAKE (user 2026-09-29: "add a delete button next to
            //    snapshot to delete the video from the folder and discard it") --
            // ONE CLICK (user: "remove the sure? when clicking delete, just
            // delete it"): it closes the editor and sends the file to the
            // Recycle Bin -- deleted from the folder, and still recoverable from
            // a mis-click. The file goes in close(), after the reader has let
            // go of it.
            if (tool("##delete", "delete", !busy && !take_.path.empty())) {
                pendingDelete_ = take_.path;
                requestClose();
            }

            // #veEst's place: a muted caption between the title and the row.
            if (!status_.empty()) {
                const ImVec2 ss = ImGui::CalcTextSize(status_.c_str());
                const float sx = std::max(x0 + ts.x + 24.0f * u, rx - ss.x - 6.0f * u);
                dl->PushClipRect(ImVec2(x0 + ts.x + 16.0f * u, y), ImVec2(rx, y + btnH), true);
                dl->AddText(ImVec2(sx, y + (btnH - ss.y) * 0.5f), lin(0x7f92ad), status_.c_str());
                dl->PopClipRect();
            }
            y += btnH + gap;
        }

        // -- #veStage: the video box ---------------------------------------
        {
            const ImVec2 a(x0, y), b(x0 + wrapW, y + videoH);
            const float r = 16.0f * u;
            softShadow(dl, a, b, r, 18.0f * u, 44.0f * u, 0.55f);
            dl->AddRectFilled(a, b, lin(0x0a0c11), r);
            if (preview_)
                dl->AddImageRounded(reinterpret_cast<ImTextureID>(preview_.get()), a, b,
                                    ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, r);
            dl->AddRect(a, b, lin(0x2a3342), r, 0, std::max(1.0f, u));
            // A click on the picture plays and pauses, as it does in every
            // player; v1's <video> had no controls of its own to take it.
            ImGui::SetCursorScreenPos(a);
            if (ImGui::InvisibleButton("##stage", ImVec2(wrapW, videoH)) && !exp_.active)
                togglePlay();
            y += videoH + gap;
        }

        // -- #veDock: the white scrubber box -------------------------------
        {
            const ImVec2 a(x0, y), b(x0 + wrapW, y + dockH);
            const float r = 16.0f * u;
            softShadow(dl, a, b, r, 18.0f * u, 44.0f * u, 0.35f);
            dl->AddRectFilled(a, b, lin(0xffffff), r);
            dl->AddRect(a, b, lin(0xd8dce4), r, 0, std::max(1.0f, u));

            const float ix = x0 + dockPad * 1.08f, iw = wrapW - dockPad * 2.16f;
            float cy = y + dockPad;
            const bool busy = exp_.active;

            // #veCtrls: play, the time, a spacer, cut, delete.
            const float playW = 38.0f * u;
            if (pill("##play", "", ImVec2(ix, cy), ImVec2(playW, btnH), !busy, dt)) togglePlay();
            playGlyph(dl, ImVec2(ix, cy - pillLift("##play")), ImVec2(playW, btnH), !busy);
            {
                const std::string t = mmss(double(playhead_) / fps()) + " / " +
                                      mmss(double(keptFrames()) / fps());
                const ImVec2 ts = ImGui::CalcTextSize(t.c_str());
                dl->AddText(ImVec2(ix + playW + 12.0f * u, cy + (btnH - ts.y) * 0.5f),
                            lin(0x4a5568), t.c_str());
            }
            float rx = ix + iw;
            auto ctl = [&](const char *id, const char *label, bool enabled) {
                const float w = ImGui::CalcTextSize(label).x + 28.0f * u;
                rx -= w;
                const bool hit = pill(id, label, ImVec2(rx, cy), ImVec2(w, btnH), enabled, dt);
                rx -= 8.0f * u;
                return hit;
            };
            const bool canDel = !busy && sel_ >= 0 && clips_.size() > 1;
            if (ctl("##del", "delete", canDel)) deleteSelected();
            const int under = clipAt(playhead_);
            const bool canCut = !busy && under >= 0 && playhead_ > clips_[size_t(under)].in;
            if (ctl("##cut", "cut", canCut)) cut();

            cy += btnH + 10.0f * u;
            drawTimeline(dl, ImVec2(ix, cy), ImVec2(iw, timelineH), u);
        }
    }

    // #veTimeline: the dark strip inside the white box. Clips sit at their
    // SOURCE position, so a deleted clip leaves its gap -- v1's model, which
    // is what makes "delete" read as cutting a piece out of the take.
    void drawTimeline(ImDrawList *dl, ImVec2 o, ImVec2 sz, float u) {
        const float r = 12.0f * u;
        dl->AddRectFilled(o, ImVec2(o.x + sz.x, o.y + sz.y), lin(0x0d1017), r);
        dl->AddRect(o, ImVec2(o.x + sz.x, o.y + sz.y), lin(0x232c3a), r, 0, std::max(1.0f, u));

        // #veTrack: inset 8 px on every side.
        const float in = 8.0f * u;
        const float tx = o.x + in, ty = o.y + in, tw = sz.x - 2.0f * in, th = sz.y - 2.0f * in;
        const int64_t N = std::max<int64_t>(1, total());
        auto xOf = [&](int64_t f) { return tx + tw * float(double(f) / double(N)); };
        auto frameAt = [&](float x) {
            return std::clamp<int64_t>(int64_t(std::floor(double((x - tx) / tw) * double(N))), 0,
                                       N - 1);
        };

        // Interaction first, so what is drawn is this frame's state.
        ImGui::SetCursorScreenPos(o);
        ImGui::InvisibleButton("##timeline", sz);
        const bool busy = exp_.active;
        const ImVec2 m = ImGui::GetIO().MousePos;
        const float handleW = 8.0f * u;
        if (ImGui::IsItemActivated() && !busy) {
            drag_ = Drag::Scrub;
            dragClip_ = -1;
            // A handle is an edge of ANY clip, as in v1 (every .veClip has
            // both). Grabbed within a handle's width of it, and the nearer
            // edge wins where two clips butt together.
            float best = handleW * 1.25f;
            for (size_t i = 0; i < clips_.size(); ++i) {
                const float xa = xOf(clips_[i].in), xb = xOf(clips_[i].out);
                if (std::abs(m.x - (xa + handleW * 0.5f)) < best) {
                    best = std::abs(m.x - (xa + handleW * 0.5f));
                    drag_ = Drag::TrimIn;
                    dragClip_ = int(i);
                }
                if (std::abs(m.x - (xb - handleW * 0.5f)) < best) {
                    best = std::abs(m.x - (xb - handleW * 0.5f));
                    drag_ = Drag::TrimOut;
                    dragClip_ = int(i);
                }
            }
            if (drag_ != Drag::Scrub) {
                sel_ = dragClip_;
            } else {
                // v1: a press on a clip's body selects it AND scrubs, because
                // the clip's own mousedown does not stop the timeline's.
                const int hit = clipAt(frameAt(m.x));
                if (hit >= 0) sel_ = hit;
            }
            // Either way playback stops: a playhead running under a trim
            // would be moving through the clip being reshaped.
            pause();
        }
        if (ImGui::IsItemActive() && !busy) {
            const int64_t f = frameAt(m.x);
            const int64_t minLen = std::max<int64_t>(1, int64_t(std::llround(0.05 * fps())));
            if (drag_ == Drag::Scrub) {
                seek(f);
            } else if (dragClip_ >= 0 && dragClip_ < int(clips_.size())) {
                // Clamped inside the neighbours, so clips stay ordered and a
                // gap can be reclaimed by dragging back into it (v1's
                // veHandleMove, and its 0.05 s minimum clip).
                Clip &c = clips_[size_t(dragClip_)];
                const int64_t lo = dragClip_ > 0 ? clips_[size_t(dragClip_ - 1)].out : 0;
                const int64_t hi =
                    dragClip_ + 1 < int(clips_.size()) ? clips_[size_t(dragClip_ + 1)].in : N;
                if (drag_ == Drag::TrimIn) {
                    c.in = std::clamp<int64_t>(f, lo, std::max(lo, c.out - minLen));
                    dragPreview_ = c.in;
                } else {
                    c.out = std::clamp<int64_t>(f + 1, std::min(hi, c.in + minLen), hi);
                    dragPreview_ = c.out - 1;
                }
            }
        } else if (drag_ != Drag::None) {
            // A trim that leaves the playhead in the new gap moves it to the
            // clip, so the next play does not start by jumping.
            if (drag_ != Drag::Scrub && dragClip_ >= 0 && dragClip_ < int(clips_.size()) &&
                clipAt(playhead_) < 0)
                seek(drag_ == Drag::TrimIn ? clips_[size_t(dragClip_)].in
                                           : clips_[size_t(dragClip_)].out - 1);
            drag_ = Drag::None;
            dragClip_ = -1;
            dragPreview_ = -1;
        }
        // An I-beam over the strip (v1: cursor: text), arrows over an edge.
        if (ImGui::IsItemHovered() || ImGui::IsItemActive()) {
            bool edge = drag_ == Drag::TrimIn || drag_ == Drag::TrimOut;
            for (const Clip &c : clips_)
                edge = edge || std::abs(m.x - (xOf(c.in) + handleW * 0.5f)) < handleW * 1.25f ||
                       std::abs(m.x - (xOf(c.out) - handleW * 0.5f)) < handleW * 1.25f;
            ImGui::SetMouseCursor(edge ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_TextInput);
        }

        // .veClip
        const float cr = 8.0f * u;
        for (size_t i = 0; i < clips_.size(); ++i) {
            const bool sel = int(i) == sel_;
            const float xa = xOf(clips_[i].in);
            const float xb = std::max(xa + 6.0f * u, xOf(clips_[i].out));
            const ImVec2 a(xa, ty), b(xb, ty + th);
            gradientRect(dl, a, b, cr, lin(sel ? 0x5a4b8a : 0x3a4b7a),
                         lin(sel ? 0x40356a : 0x2b3860));
            if (!strip_.empty() && strip_.front().tex) {
                // THE FILMSTRIP: whole frames, tiled along the WHOLE timeline
                // at one frame per strip-height of width, drawn only where this
                // clip is -- so a tile keeps its place when a trim moves the
                // clip's edge, and each tile is the moment of the take under it.
                const Falcor::Texture *t0 = strip_.front().tex.get();
                const float tileW = std::max(4.0f * u, th * float(t0->getWidth()) / float(t0->getHeight()));
                dl->PushClipRect(a, b, true);
                const int first = int(std::floor((a.x - tx) / tileW));
                const int last = int(std::floor((b.x - tx) / tileW));
                for (int ti = first; ti <= last; ++ti) {
                    const float x0 = tx + float(ti) * tileW, x1 = x0 + tileW;
                    if (Falcor::Texture *tex = stripNearest(frameAt(0.5f * (x0 + x1))))
                        dl->AddImage(reinterpret_cast<ImTextureID>(tex), ImVec2(x0, a.y), ImVec2(x1, b.y));
                }
                dl->PopClipRect();
            } else if (thumb_) {
                // background-size: cover -- crop the thumbnail to the clip's
                // shape rather than squash it.
                const float ca = (b.x - a.x) / std::max(1.0f, b.y - a.y);
                const float ta = float(thumb_->getWidth()) / float(thumb_->getHeight());
                ImVec2 uv0(0, 0), uv1(1, 1);
                if (ca > ta) {
                    const float k = ta / ca;
                    uv0.y = 0.5f - 0.5f * k;
                    uv1.y = 0.5f + 0.5f * k;
                } else {
                    const float k = ca / ta;
                    uv0.x = 0.5f - 0.5f * k;
                    uv1.x = 0.5f + 0.5f * k;
                }
                dl->AddImageRounded(reinterpret_cast<ImTextureID>(thumb_.get()), a, b, uv0, uv1,
                                    IM_COL32_WHITE, cr);
            }
            dl->AddRect(a, b, lin(sel ? 0xb8a0ff : 0x5468a8), cr, 0, std::max(1.0f, u));
            if (sel)
                dl->AddRect(ImVec2(a.x + u, a.y + u), ImVec2(b.x - u, b.y - u), lin(0xb8a0ff),
                            std::max(0.0f, cr - u), 0, std::max(1.0f, u));
            // .veHandle, both ends.
            const float hw = std::min(handleW, (b.x - a.x) * 0.5f);
            dl->AddRectFilled(a, ImVec2(a.x + hw, b.y), lin(0xb8a0ff, 0.9f), cr,
                              ImDrawFlags_RoundCornersLeft);
            dl->AddRectFilled(ImVec2(b.x - hw, a.y), b, lin(0xb8a0ff, 0.9f), cr,
                              ImDrawFlags_RoundCornersRight);
        }

        // #vePlayhead: 2 px of violet with a glow, over everything.
        const float px = std::floor(xOf(playhead_));
        for (int k = 3; k >= 1; --k)
            dl->AddRectFilled(ImVec2(px - float(k) * 2.0f * u, o.y),
                              ImVec2(px + 2.0f * u + float(k) * 2.0f * u, o.y + sz.y),
                              lin(0x8f6bff, 0.10f), float(k) * 2.0f * u);
        dl->AddRectFilled(ImVec2(px, o.y), ImVec2(px + std::max(2.0f, 2.0f * u), o.y + sz.y),
                          lin(0x8f6bff));
    }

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
              float dt) {
        ImDrawList *dl = ImGui::GetWindowDrawList();
        const float u = ImGui::GetFontSize() / 12.0f;
        ImGui::SetCursorScreenPos(pos);
        if (!enabled) ImGui::BeginDisabled();
        const bool pressed = ImGui::InvisibleButton(id, size);
        const bool hov = enabled && ImGui::IsItemHovered();
        if (!enabled) ImGui::EndDisabled();

        float &t = pillLiftRef(liftId(id));
        const float target = hov ? 1.0f : 0.0f;
        t += (target - t) * std::min(1.0f, dt / 0.05f);  // ~0.15 s to settle
        const float lift = t * 3.0f * u;
        const ImVec2 a(pos.x, pos.y - lift), b(pos.x + size.x, pos.y + size.y - lift);
        const float r = size.y * 0.5f;
        const float alpha = enabled ? 1.0f : 0.4f;
        if (t > 0.01f) softShadow(dl, a, b, r, 6.0f * u, 14.0f * u, 0.5f * t);
        dl->AddRectFilled(a, b, lin(0x1a2331, alpha), r);
        const uint32_t edge = !enabled ? 0x2a3342 : (hov ? 0xd2a453 : 0x33405a);
        dl->AddRect(a, b, lin(edge, alpha), r, 0, std::max(1.0f, u));
        if (label && *label) {
            const ImVec2 ts = ImGui::CalcTextSize(label);
            dl->AddText(ImVec2(std::floor(a.x + (size.x - ts.x) * 0.5f),
                               std::floor(a.y + (size.y - ts.y) * 0.5f)),
                        lin(hov ? 0xffd76a : 0xcfe0f4, alpha), label);
        }
        return pressed && enabled;
    }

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

    void startExport() {
        if (exp_.active || clips_.empty() || keptFrames() <= 0 || !conv_ || !conv_->ready())
            return;
        pause();
        int w = take_.width, h = take_.height;
        alignCaptureDims(w, h);
        const std::string path = nameFor_ ? nameFor_("mp4") : std::string("v2_edit.mp4");

        VideoWriter::Config cfg;
        cfg.path = path;
        cfg.width = w;
        cfg.height = h;
        cfg.fpsNum = take_.fpsNum;
        cfg.fpsDen = take_.fpsDen;
        cfg.bitrate = uint32_t(exportRate(w, h));
        // Two seconds, against the recording's one: nobody scrubs an export,
        // and v1 asked the same of its own ("a keyframe every ~2 s").
        cfg.gopFrames = int(std::lround(fps() * 2.0));
        cfg.audioChannels = hasAudio_ ? 2 : 0;
        cfg.audioRate = 48000;
        if (!exp_.writer.open(cfg)) {
            status_ = "the encoder refused " + std::to_string(w) + "x" + std::to_string(h);
            return;
        }
        const size_t bytes = nv12Bytes(w, h);
        exp_.nv12 = device_->createBuffer(
            bytes, Falcor::ResourceBindFlags::UnorderedAccess | Falcor::ResourceBindFlags::ShaderResource,
            Falcor::MemoryType::DeviceLocal);
        exp_.read = device_->createBuffer(bytes, Falcor::ResourceBindFlags::None,
                                          Falcor::MemoryType::ReadBack);
        exp_.fence = device_->createFence();
        exp_.w = w;
        exp_.h = h;
        exp_.clip = 0;
        exp_.src = clips_[0].in;
        exp_.frame = 0;
        exp_.total = keptFrames();
        exp_.path = path;
        exp_.t0 = std::chrono::steady_clock::now();
        decodeMs_ = 0.0;
        decodes_ = 0;
        exp_.active = true;
        status_.clear();
    }

    // A slice of TIME per rendered frame, so the label keeps counting and the
    // window keeps answering. v7 used a fixed sixteen frames, which is ~25 ms
    // at 1080p -- and several times that at the 3820x1990 the recorder now
    // writes, where a frame count would turn the panel into a slide show.
    // Synchronous readback, and only here: an export has no clock to miss, so
    // waiting is free in the only sense that matters.
    void stepExport(Falcor::RenderContext *ctx) {
        const auto t0 = std::chrono::steady_clock::now();
        while (exp_.active &&
               std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(kExportSliceMs)) {
            // Past the end of this clip: the next one butts on seamlessly.
            while (exp_.clip < int(clips_.size()) && exp_.src >= clips_[size_t(exp_.clip)].out) {
                if (++exp_.clip < int(clips_.size())) exp_.src = clips_[size_t(exp_.clip)].in;
            }
            if (exp_.clip >= int(clips_.size())) {
                finishExport();
                return;
            }

            if (decodeTo(ctx, exp_.src, srcTex_)) {
                // srcIsSrgb false: srcTex_ is an _Srgb view, so the sampler
                // has already linearised. See decodeTo.
                conv_->run(ctx, srcTex_, reader_.width(), reader_.height(), exp_.nv12, exp_.w,
                           exp_.h, /*srcIsSrgb*/ false);
                ctx->copyResource(exp_.read.get(), exp_.nv12.get());
                ctx->submit(false);
                const uint64_t v = ctx->signal(exp_.fence.get());
                exp_.fence->wait(v);
                const uint8_t *p = reinterpret_cast<const uint8_t *>(exp_.read->map());
                if (p) {
                    exp_.writer.writeFrame(p, nv12Bytes(exp_.w, exp_.h), exp_.frame);
                    exp_.read->unmap();
                }
            } else if (exp_.writer.hasLastFrame()) {
                // A frame the decoder will not give up: hold the one before,
                // so the file stays constant rate with one picture doubled
                // rather than coming out a frame short.
                exp_.writer.repeatLast(exp_.frame, 1);
            } else {
                status_ = "the take would not decode";
                cancelExport();
                return;
            }
            writeAudioFor(exp_.frame, exp_.src);
            ++exp_.frame;
            ++exp_.src;
        }
    }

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
        if (!clips_.empty()) seek(clips_[0].in);
    }

    void cancelExport() {
        if (!exp_.active) return;
        exp_.writer.close();
        if (!exp_.path.empty()) std::remove(exp_.path.c_str());
        exp_.reset();
        shown_ = -1;  // see finishExport
        status_ = "export cancelled";
    }

    // v1's veSnapshot: the frame at the playhead at the take's own resolution,
    // saved as a png beside it.
    void snapshot() {
        // FROM THE BYTES THE PREVIEW WAS MADE FROM, not a second decode: rgba_
        // holds exactly the picture on screen, and asking the reader for it
        // again would cost a seek back to its keyframe.
        const int w = reader_.width(), h = reader_.height();
        if (exp_.active || shown_ < 0 || rgba_.size() < size_t(w) * size_t(h) * 4) return;
        std::vector<uint8_t> px(rgba_.begin(), rgba_.begin() + size_t(w) * size_t(h) * 4);
        // BGRA -> RGBA, opaque: see the alpha note in decodeTo.
        for (size_t i = 0; i + 3 < px.size(); i += 4) {
            std::swap(px[i], px[i + 2]);
            px[i + 3] = 255;
        }
        const std::string path = nameFor_ ? nameFor_("png") : std::string("v2_frame.png");
        try {
            Falcor::Bitmap::saveImage(path, uint32_t(w), uint32_t(h),
                                      Falcor::Bitmap::FileFormat::PngFile,
                                      Falcor::Bitmap::ExportFlags::None,
                                      Falcor::ResourceFormat::RGBA8Unorm, true, px.data());
            status_ = "saved " + baseName(path);
            lastSaved_ = path;
            std::printf("v2: snapshot %s\n", path.c_str());
        } catch (const std::exception &e) {
            status_ = "snapshot failed";
            std::fprintf(stderr, "v2: snapshot failed: %s\n", e.what());
        }
        std::fflush(stdout);
    }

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
