// ---------------------------------------------------------------------------
// videoedit.cpp -- the BODIES of VideoEditor's longer methods.
//
// Declared in platform/videoedit.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"

namespace vb {

bool VideoEditor::load(const Take &take) {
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
    asked_ = -1;
    open_ = true;
    startWorkers();

    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0)
            .count();
    std::printf("v2: editing %s -- %dx%d, %lld frames at %.3g fps, %s (%.0f ms)\n",
                take_.path.c_str(), take_.width, take_.height, (long long)take_.frames, fps(),
                hasAudio_ ? "with sound" : "no sound", ms);
    std::fflush(stdout);
    return true;
}

void VideoEditor::close() {
    cancelExport();
    stopVoice();
    stopWorkers();   // before the file can go -- their readers hold it too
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

void VideoEditor::tick(Falcor::RenderContext *ctx, double now) {
    // V2_EDIT_PROBE=1: what the editor costs the render thread, a line a second -- the worst tick, the mean,
    // and how many pictures the preview got (user 2026-10-12: "the video editor is insanely laggy")
    static const bool kProbe = std::getenv("V2_EDIT_PROBE") != nullptr;
    static double probeAt = 0.0, probeMax = 0.0, probeSum = 0.0;
    static int probeTicks = 0, probeShown = 0;
    static int64_t probeLast = -1;
    const auto probeT0 = std::chrono::steady_clock::now();
    struct ProbeEnd {
        VideoEditor *e;
        std::chrono::steady_clock::time_point t0;
        double now;
        ~ProbeEnd() {
            if (!kProbe || !e->open_) return;
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            probeMax = std::max(probeMax, ms), probeSum += ms, ++probeTicks;
            if (e->shown_ != probeLast) ++probeShown, probeLast = e->shown_;
            if (now - probeAt >= 1.0) {
                std::printf("[edit] tick worst %.1f ms, mean %.2f ms over %d ticks; %d pictures; playhead %lld shown %lld%s%s\n",
                            probeMax, probeSum / std::max(1, probeTicks), probeTicks, probeShown,
                            (long long)e->playhead_, (long long)e->shown_, e->playing_ ? " playing" : "",
                            e->dragging() ? " dragging" : "");
                std::fflush(stdout);
                probeAt = now, probeMax = probeSum = 0.0, probeTicks = probeShown = 0;
            }
        }
    } probeEnd{this, probeT0, now};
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
    if (!workersOn()) {
        // (no worker reader: the old way, decoding here)
        if (want != shown_ && want >= 0 && decodeTo(ctx, want, preview_)) {
            shown_ = want;
            if (!thumb_) makeThumb(ctx);
        }
        return;
    }
    if (want >= 0 && want != asked_) post(want, dragging());
    // ...AND WHAT THE WORKER FINISHED goes up -- the newest only; the buffers trade places, nothing is copied
    int64_t got = -1;
    {
        std::lock_guard<std::mutex> lk(dec_.mu);
        if (dec_.fresh) {
            rgba_.swap(dec_.ready);
            got = dec_.readyIdx;
            dec_.fresh = false;
        }
    }
    if (got >= 0) {
        const auto upT0 = std::chrono::steady_clock::now();
        showNv12(ctx);
        if (std::getenv("V2_EDIT_PROBE"))
            std::printf("[edit] upload %lld: %.1f ms\n", (long long)got,
                        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - upT0).count());
        shown_ = got;
    }
    buildStrip(ctx);   // a finished filmstrip tile, if there is one
}

// rgba_ holds the worker's NV12 here (see previewLoop): up it goes as a buffer, and the pass makes the picture
void VideoEditor::showNv12(Falcor::RenderContext *ctx) {
    const uint32_t w = uint32_t(reader_.width()), h = uint32_t(reader_.height() & ~1);
    const size_t bytes = size_t(w) * size_t(h) * 3 / 2;
    if (w == 0 || h == 0 || rgba_.size() < bytes) return;
    if (!nv12Pass_) nv12Pass_ = Falcor::ComputePass::create(device_, "v1/shaders/PreviewNv12.cs.slang", "main");
    const size_t padded = (bytes + 3) & ~size_t(3);   // a ByteAddressBuffer is read a word at a time
    if (!nv12Buf_ || nv12Buf_->getSize() < padded)
        nv12Buf_ = device_->createBuffer(padded, Falcor::ResourceBindFlags::ShaderResource, Falcor::MemoryType::DeviceLocal);
    if (!preview_ || preview_->getWidth() != w || preview_->getHeight() != h ||
        preview_->getFormat() != Falcor::ResourceFormat::RGBA16Float) {
        if (preview_) retire_.push_back(std::move(preview_));
        preview_ = device_->createTexture2D(w, h, Falcor::ResourceFormat::RGBA16Float, 1, 1, nullptr,
                                            Falcor::ResourceBindFlags::ShaderResource |
                                                Falcor::ResourceBindFlags::UnorderedAccess);
        preview_->setName("v2::videoedit::frame");
    }
    ctx->updateBuffer(nv12Buf_.get(), rgba_.data(), 0, bytes);
    auto var = nv12Pass_->getRootVar();
    var["gSrc"] = nv12Buf_;
    var["gDst"] = preview_;
    var["gPreviewCB"]["gDim"] = Falcor::uint2(w, h);
    nv12Pass_->execute(ctx, w, h, 1);
}

void VideoEditor::post(int64_t frame, bool scrub) {
    {
        std::lock_guard<std::mutex> lk(dec_.mu);
        dec_.want = frame;
        dec_.scrub = scrub;
        ++dec_.seq;
    }
    dec_.cv.notify_all();
    asked_ = frame;
}

void VideoEditor::startWorkers() {
    stopWorkers();
    {
        std::lock_guard<std::mutex> lk(dec_.mu);
        dec_.stop = false;
        dec_.want = dec_.readyIdx = -1;
        dec_.fresh = false;
        dec_.tiles.clear();
    }
    dec_.preview = std::thread([this, p = take_.path] { previewLoop(p); });
    dec_.strip = std::thread([this, p = take_.path, n = take_.frames] { stripLoop(p, n); });
}

void VideoEditor::stopWorkers() {
    {
        std::lock_guard<std::mutex> lk(dec_.mu);
        dec_.stop = true;
    }
    dec_.cv.notify_all();
    if (dec_.preview.joinable()) dec_.preview.join();
    if (dec_.strip.joinable()) dec_.strip.join();
    std::lock_guard<std::mutex> lk(dec_.mu);
    dec_.tiles.clear();
    dec_.fresh = false;
}

// THE PREVIEW'S WORKER: the newest frame asked for, on its own reader. A request that cannot be reached by
// reading on from where the decoder is (a step back, a jump) is a seek to the keyframe and a catch-up of up to
// a second of pictures; while a DRAG is on, that keyframe is shown the moment it decodes and the catch-up is
// abandoned the moment the mouse asks for somewhere else -- so a scrub follows the mouse at keyframe rate
// instead of freezing for half a second a step. Let go and the frame under the playhead is decoded exactly.
void VideoEditor::previewLoop(std::string path) {
    VideoReader rd;
    if (!rd.open(path, /*nv12=*/true)) {   // the decoder's own format -- see nv12Buf_
        std::fprintf(stderr, "v2: video editor: the preview worker could not open %s\n", path.c_str());
        return;
    }
    std::vector<uint8_t> px;
    uint64_t seen = 0;
    for (;;) {
        int64_t target;
        bool scrub;
        {
            std::unique_lock<std::mutex> lk(dec_.mu);
            dec_.cv.wait(lk, [&] { return dec_.stop || dec_.seq != seen; });
            if (dec_.stop) return;
            seen = dec_.seq;
            target = dec_.want;
            scrub = dec_.scrub;
        }
        static const bool kProbe = std::getenv("V2_EDIT_PROBE") != nullptr;
        const auto reqT0 = std::chrono::steady_clock::now();
        auto publish = [&](int64_t idx) {
            if (kProbe)
                std::printf("[edit] worker: %lld ready for %lld after %.0f ms\n", (long long)idx, (long long)target,
                            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - reqT0).count());
            std::lock_guard<std::mutex> lk(dec_.mu);
            dec_.ready.swap(px);
            dec_.readyIdx = idx;
            dec_.fresh = true;
        };
        bool seeked = false;
        if (!rd.prepare(target, &seeked)) {
            if (kProbe) std::printf("[edit] worker: %lld -- prepare FAILED\n", (long long)target);
            continue;
        }
        if (kProbe && seeked) std::printf("[edit] worker: seek for %lld (scrub %d)\n", (long long)target, int(scrub));
        bool keyShown = !(seeked && scrub);   // a scrub's seek shows its keyframe first
        for (;;) {
            int64_t got = -1;
            bool copied = false;
            if (!rd.readNext(keyShown ? target : 0, px, &got, &copied)) {
                if (kProbe) std::printf("[edit] worker: readNext FAILED after %lld\n", (long long)got);
                break;
            }
            if (copied) {
                publish(got);
                if (got >= target) break;
                keyShown = true;
            }
            // a newer ask: carry on toward it if it is ahead of here, else drop this one for it
            std::lock_guard<std::mutex> lk(dec_.mu);
            if (dec_.stop) return;
            if (dec_.seq != seen) {
                if (dec_.want > got && rd.reachable(dec_.want)) {
                    seen = dec_.seq;
                    target = dec_.want;
                    scrub = dec_.scrub;
                } else if (scrub) {
                    break;   // a drag: the newest wins at once (the outer wait sees the new seq)
                }
                // ...but a STEP finishes its frame first -- an arrow held down asks for a new one every key
                // repeat, and dropping each catch-up for the next would show nothing until it was let go
            }
        }
    }
}

// THE FILMSTRIP'S WORKER: kStripFrames frames spaced through the take, in order, box-filtered down to kStripH
// rows -- the picture work the render thread used to do between the preview's own decodes.
void VideoEditor::stripLoop(std::string path, int64_t frames) {
    ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    VideoReader rd;
    if (!rd.open(path)) return;
    const int w = rd.width(), h = rd.height();
    const int64_t N = std::max<int64_t>(1, frames);
    std::vector<uint8_t> src;
    for (int k = 0; k < kStripFrames; ++k) {
        {
            std::lock_guard<std::mutex> lk(dec_.mu);
            if (dec_.stop) return;
        }
        Worker::Tile t;
        t.src = std::min<int64_t>(N - 1, int64_t((double(k) + 0.5) / kStripFrames * double(N)));
        if (rd.readFrame(t.src, src) && w > 0 && h > 0 && src.size() >= size_t(w) * size_t(h) * 4) {
            t.h = std::min(kStripH, h);
            t.w = std::max(1, int(std::lround(double(w) * t.h / h)));
            t.px.resize(size_t(t.w) * size_t(t.h) * 4);
            for (int y = 0; y < t.h; ++y) {
                const int y0 = int(int64_t(y) * h / t.h), y1 = std::max(y0 + 1, int(int64_t(y + 1) * h / t.h));
                for (int x = 0; x < t.w; ++x) {
                    const int x0 = int(int64_t(x) * w / t.w), x1 = std::max(x0 + 1, int(int64_t(x + 1) * w / t.w));
                    uint32_t acc[3] = {0, 0, 0};
                    for (int yy = y0; yy < y1; ++yy)
                        for (int xx = x0; xx < x1; ++xx) {
                            const uint8_t *s = &src[(size_t(yy) * size_t(w) + size_t(xx)) * 4];
                            acc[0] += s[0]; acc[1] += s[1]; acc[2] += s[2];
                        }
                    const uint32_t n = uint32_t((y1 - y0) * (x1 - x0));
                    uint8_t *d = &t.px[(size_t(y) * size_t(t.w) + size_t(x)) * 4];
                    d[0] = uint8_t(acc[0] / n);
                    d[1] = uint8_t(acc[1] / n);
                    d[2] = uint8_t(acc[2] / n);
                    d[3] = uint8_t(std::lround(255.0f * alin(0.85f)));   // see lin(); brighter than v1's 0.5
                }
            }
        }
        std::lock_guard<std::mutex> lk(dec_.mu);
        dec_.tiles.push_back(std::move(t));
    }
}

void VideoEditor::draw(float fbW, float fbH, float scale) {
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

void VideoEditor::advancePlayback(double dt) {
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

void VideoEditor::startVoice(int64_t fromFrame, int64_t toFrame) {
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

bool VideoEditor::decodeTo(Falcor::RenderContext *ctx, int64_t srcFrame, Falcor::ref<Falcor::Texture> &tex) {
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

void VideoEditor::makeThumb(Falcor::RenderContext *ctx) {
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

void VideoEditor::buildStrip(Falcor::RenderContext *ctx) {
    if (exp_.active || int(strip_.size()) >= kStripFrames) return;
    Worker::Tile t;
    {
        std::lock_guard<std::mutex> lk(dec_.mu);
        if (dec_.tiles.empty()) return;
        t = std::move(dec_.tiles.front());
        dec_.tiles.erase(dec_.tiles.begin());
    }
    StripFrame f;
    f.src = t.src;
    if (!t.px.empty()) {   // (else a hole; the draw skips it)
        f.tex = device_->createTexture2D(uint32_t(t.w), uint32_t(t.h), Falcor::ResourceFormat::BGRA8UnormSrgb, 1, 1,
                                         t.px.data(), Falcor::ResourceBindFlags::ShaderResource);
        f.tex->setName("v2::videoedit::strip");
    }
    strip_.push_back(std::move(f));
    (void)ctx;
}

void VideoEditor::drawPanel(float fbW, float fbH, float dt) {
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
                                                        ? exportedFrames() * 100 / exp_.total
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

void VideoEditor::drawTimeline(ImDrawList *dl, ImVec2 o, ImVec2 sz, float u) {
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
    } else if (drag_ != Drag::None && !testDrag()) {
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

bool VideoEditor::pill(const char *id, const char *label, ImVec2 pos, ImVec2 size, bool enabled,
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

void VideoEditor::startExport() {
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
    // THE FAST PATH when the take decodes to NV12 at least the export's size (see ExportState)
    static const bool kSlow = std::getenv("V2_EXPORT_SLOW") != nullptr;
    if (!kSlow && exp_.rd.open(reader_.path(), /*nv12=*/true) && exp_.rd.width() >= w && exp_.rd.height() >= h) {
        exp_.fast = true;
        exp_.th = std::thread([this] { runExportThread(); });
    } else {
        exp_.rd.close();
    }
}

void VideoEditor::runExportThread() {
    std::vector<uint8_t> buf(nv12Bytes(exp_.w, exp_.h));
    const auto t0 = std::chrono::steady_clock::now();
    int clip = exp_.clip;
    int64_t src = exp_.src, frame = 0;
    while (!exp_.cancel.load()) {
        while (clip < int(clips_.size()) && src >= clips_[size_t(clip)].out)
            if (++clip < int(clips_.size())) src = clips_[size_t(clip)].in;
        if (clip >= int(clips_.size())) break;
        if (exp_.rd.readFrameNV12(src, buf.data(), exp_.w, exp_.h)) {
            exp_.writer.writeFrame(buf.data(), buf.size(), frame);
        } else if (exp_.writer.hasLastFrame()) {
            exp_.writer.repeatLast(frame, 1);   // as the slice path: one picture doubled, never a frame short
        } else {
            exp_.failed = true;
            break;
        }
        writeAudioFor(frame, src);
        ++frame, ++src;
        exp_.progress.store(frame);
    }
    exp_.frame = frame;
    decodes_ = int(frame);
    decodeMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();   // (the whole loop)
    exp_.done = true;
}

void VideoEditor::stepExport(Falcor::RenderContext *ctx) {
    if (exp_.fast) {   // the thread does the work; this only notices it is done
        if (!exp_.done.load()) return;
        if (exp_.th.joinable()) exp_.th.join();
        if (exp_.failed.load()) {
            status_ = "the take would not decode";
            cancelExport();
            return;
        }
        finishExport();
        return;
    }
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

void VideoEditor::snapshot() {
    // (without the workers, FROM THE BYTES THE PREVIEW WAS MADE FROM: rgba_ holds the picture on screen)
    // ...SINCE 2026-10-12 a decode of its own: the preview is NV12 on the GPU now (see nv12Buf_) and, mid-drag,
    // may be a keyframe rather than the frame. One click, one decode -- a seek at worst.
    const int w = reader_.width(), h = reader_.height();
    if (exp_.active) return;
    if (workersOn() && !reader_.readFrame(dragPreview_ >= 0 ? dragPreview_ : playhead_, rgba_)) return;
    if (rgba_.size() < size_t(w) * size_t(h) * 4) return;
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

}  // namespace vb
