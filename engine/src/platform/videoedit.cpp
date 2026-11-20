// ---------------------------------------------------------------------------
// videoedit.cpp -- the BODIES of VideoEditor's longer methods.
//
// Declared in platform/videoedit.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"

#include <commdlg.h>
#pragma comment(lib, "comdlg32.lib")

namespace vb {

// ===========================================================================
// media
// ===========================================================================

std::unique_ptr<VideoEditor::Media> VideoEditor::probeMedia(const std::string &path) {
    auto m = std::make_unique<Media>();
    m->path = path;
    m->name = baseName(path);
    {
        VideoReader rd;
        if (rd.open(path, /*nv12=*/true) && rd.frames() > 0 && rd.width() > 1 && rd.height() > 1) {
            m->video = true;
            m->w = rd.width();
            m->h = rd.height();
            m->fpsNum = rd.fpsNum();
            m->fpsDen = rd.fpsDen();
            m->frames = rd.frames();
        }
    }
    decodeTakeAudio(path, &m->pcm);
    if (!m->video && m->pcm.empty()) return nullptr;
    // the waveform: the loudest sample of either side in each 10 ms
    const size_t n = m->pcm.size() / 2;
    m->peaks.resize((n + kPeakSamples - 1) / kPeakSamples);
    for (size_t b = 0; b < m->peaks.size(); ++b) {
        int mx = 0;
        const size_t s1 = std::min(n, (b + 1) * size_t(kPeakSamples));
        for (size_t s = b * kPeakSamples; s < s1; ++s)
            mx = std::max({mx, std::abs(int(m->pcm[s * 2])), std::abs(int(m->pcm[s * 2 + 1]))});
        m->peaks[b] = uint8_t(std::min(255, mx >> 7));
    }
    return m;
}

int64_t VideoEditor::mediaLen(int mi) const {
    if (mi < 0 || mi >= int(media_.size()) || take_.fpsNum <= 0) return 0;
    const Media &m = *media_[size_t(mi)];
    if (m.video && m.fpsNum > 0) {
        // its pictures, on the timeline's clock
        const int64_t num = m.frames * int64_t(take_.fpsNum) * int64_t(m.fpsDen);
        const int64_t den = int64_t(take_.fpsDen) * int64_t(m.fpsNum);
        return std::max<int64_t>(1, (num + den - 1) / den);
    }
    const int64_t samples = int64_t(m.pcm.size() / 2);
    const int64_t num = samples * int64_t(take_.fpsNum);
    const int64_t den = 48000 * int64_t(take_.fpsDen);
    return std::max<int64_t>(1, (num + den - 1) / den);
}

int64_t VideoEditor::mediaFrame(const TClip &c, int64_t f) const {
    const Media &m = *media_[size_t(c.media)];
    const int64_t t = c.src + (f - c.start);   // timeline frames into the file
    if (!m.video || m.fpsNum <= 0) return t;
    if (m.fpsNum == take_.fpsNum && m.fpsDen == take_.fpsDen) return std::clamp<int64_t>(t, 0, m.frames - 1);
    const int64_t num = t * int64_t(m.fpsNum) * int64_t(take_.fpsDen);
    const int64_t den = int64_t(m.fpsDen) * int64_t(take_.fpsNum);
    return std::clamp<int64_t>(den > 0 ? num / den : 0, 0, m.frames - 1);
}

bool VideoEditor::load(const Take &take) {
    close();
    if (take.path.empty()) return false;
    const auto t0 = std::chrono::steady_clock::now();
    std::unique_ptr<Media> m = probeMedia(take.path);
    if (!m || !m->video) {
        std::fprintf(stderr, "v2: could not open %s for editing\n", take.path.c_str());
        return false;
    }
    take_ = take;
    // TRUST THE FILE over the recorder's own numbers where they differ:
    // the reader took them out of the container, which is what any player
    // will do too -- and --edit opens files the recorder never saw.
    take_.frames = m->frames;
    take_.fpsNum = m->fpsNum;
    take_.fpsDen = m->fpsDen;
    take_.width = m->w;
    take_.height = m->h;
    const bool sound = m->sound();
    media_.push_back(std::move(m));

    clips_.clear();
    nextId_ = nextLink_ = 1;
    TClip v;
    v.id = nextId_++;
    v.media = 0;
    v.len = take_.frames;
    v.link = sound ? nextLink_++ : -1;
    clips_.push_back(v);
    if (sound) {
        TClip a = v;
        a.id = nextId_++;
        a.audio = true;
        clips_.push_back(a);
    }
    vHidden_.fill(false);
    aMuted_.fill(false);
    selId_ = v.id;
    undo_.clear();
    redo_.clear();
    playhead_ = 0;
    pos_ = 0.0;
    dragPreview_ = -1;
    drag_ = Drag::None;
    playing_ = false;
    closeRequested_ = false;
    status_.clear();
    lastSaved_.clear();
    viewStart_ = 0.0;
    zoom_ = 1.0;
    fitLen_ = 0.0;
    exRdMedia_.fill(-1);
    open_ = true;
    startStrip(0);

    const double ms =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("v2: editing %s -- %dx%d, %lld frames at %.3g fps, %s (%.0f ms)\n",
                take_.path.c_str(), take_.width, take_.height, (long long)take_.frames, fps(),
                sound ? "with sound" : "no sound", ms);
    std::fflush(stdout);
    return true;
}

void VideoEditor::close() {
    cancelExport();
    destroyVoice();
    stopDecoders();   // before the file can go -- their readers hold it too
    closeExactReaders();
    for (auto &im : imports_)
        if (im->th.joinable()) im->th.join();
    imports_.clear();
    pendingDrops_.clear();
    // a picker still up is the user's to close: let it go rather than wait on it (it only ever touches
    // picked_, which this object outlives -- it is the app's for the app's life)
    if (picker_.joinable()) {
        if (picking_) picker_.detach();
        else picker_.join();
    }
    {
        std::lock_guard<std::mutex> lk(pickedMu_);
        picked_.clear();
    }
    for (auto &m : media_) {
        if (m->job) {
            m->job->stop = true;
            if (m->job->th.joinable()) m->job->th.join();
        }
        for (auto &s : m->strip)
            if (s.tex) retire_.push_back(std::move(s.tex));
    }
    media_.clear();
    // ...AND IF IT WAS DELETED, IT GOES NOW -- every reader has let go of it.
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
    undo_.clear();
    redo_.clear();
    selId_ = -1;
    for (auto &d : dec_) d.reset();
    if (canvas_) retire_.push_back(std::move(canvas_));
    if (snapTex_) retire_.push_back(std::move(snapTex_));
    canvas_ = snapTex_ = nullptr;
    snapPending_ = false;
    playing_ = false;
    closeRequested_ = false;
    drag_ = Drag::None;
    stageDrag_ = false;
    open_ = false;
}

// ===========================================================================
// the clip list
// ===========================================================================

int VideoEditor::lanesV() const {
    int used = 0;
    for (const TClip &c : clips_)
        if (!c.audio) used = std::max(used, c.track + 1);
    return std::clamp(used + 1, 2, kMaxTracks);
}

int VideoEditor::lanesA() const {
    int used = 0;
    for (const TClip &c : clips_)
        if (c.audio) used = std::max(used, c.track + 1);
    return std::clamp(used + 1, 2, kMaxTracks);
}

void VideoEditor::clearRange(bool audio, int track, int64_t a, int64_t b, const std::vector<int> &keepIds) {
    if (b <= a) return;
    std::vector<TClip> add;
    for (size_t i = 0; i < clips_.size();) {
        TClip &k = clips_[i];
        const bool kept = std::find(keepIds.begin(), keepIds.end(), k.id) != keepIds.end();
        if (kept || k.audio != audio || k.track != track || k.end() <= a || k.start >= b) {
            ++i;
            continue;
        }
        if (k.start >= a && k.end() <= b) {   // inside: gone
            clips_.erase(clips_.begin() + i);
            continue;
        }
        if (k.start < a && k.end() > b) {     // around it: split, the right half on its own
            TClip r = k;
            r.id = nextId_++;
            r.link = -1;
            r.src += b - k.start;
            r.len = k.end() - b;
            r.start = b;
            k.len = a - k.start;
            add.push_back(r);
        } else if (k.start < a) {             // its tail
            k.len = a - k.start;
        } else {                              // its head
            const int64_t cut = b - k.start;
            k.src += cut;
            k.len -= cut;
            k.start = b;
        }
        ++i;
    }
    clips_.insert(clips_.end(), add.begin(), add.end());
}

void VideoEditor::pushUndo(int tag) {
    const double now = ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0;
    if (tag != 0 && tag == undoTag_ && now - undoAt_ < 1.0) {
        undoAt_ = now;
        return;
    }
    undoTag_ = tag;
    undoAt_ = now;
    undo_.push_back(Snap{clips_, vHidden_, aMuted_, selId_});
    if (undo_.size() > 200) undo_.erase(undo_.begin());
    redo_.clear();
}

void VideoEditor::undo() {
    if (exp_.active || undo_.empty() || drag_ != Drag::None) return;
    pause();
    redo_.push_back(Snap{clips_, vHidden_, aMuted_, selId_});
    const Snap &s = undo_.back();
    clips_ = s.clips;
    vHidden_ = s.vHidden;
    aMuted_ = s.aMuted;
    selId_ = s.sel;
    undo_.pop_back();
    undoTag_ = 0;
    seek(playhead_);
    status_ = "undo";
}

void VideoEditor::redo() {
    if (exp_.active || redo_.empty() || drag_ != Drag::None) return;
    pause();
    undo_.push_back(Snap{clips_, vHidden_, aMuted_, selId_});
    const Snap &s = redo_.back();
    clips_ = s.clips;
    vHidden_ = s.vHidden;
    aMuted_ = s.aMuted;
    selId_ = s.sel;
    redo_.pop_back();
    undoTag_ = 0;
    seek(playhead_);
    status_ = "redo";
}

void VideoEditor::cut() {
    if (exp_.active || drag_ != Drag::None) return;
    const int64_t p = playhead_;
    std::vector<int> targets;
    const int si = clipIndex(selId_);
    if (si >= 0 && clips_[size_t(si)].start < p && clips_[size_t(si)].end() > p) {
        for (int g : groupOf(si))
            if (clips_[size_t(g)].start < p && clips_[size_t(g)].end() > p) targets.push_back(g);
    } else {
        for (size_t i = 0; i < clips_.size(); ++i)
            if (clips_[i].start < p && clips_[i].end() > p) targets.push_back(int(i));
    }
    if (targets.empty()) return;
    pushUndo();
    // the right halves of one linked group stay linked to each other
    std::vector<std::pair<int, int>> relink;
    const int selBefore = selId_;
    for (int i : targets) {
        TClip r = clips_[size_t(i)];
        TClip &l = clips_[size_t(i)];
        r.id = nextId_++;
        r.src += p - l.start;
        r.len = l.end() - p;
        r.start = p;
        l.len = p - l.start;
        if (r.link >= 0) {
            int nl = -1;
            for (auto &pr : relink)
                if (pr.first == r.link) nl = pr.second;
            if (nl < 0) {
                nl = nextLink_++;
                relink.push_back({r.link, nl});
            }
            r.link = nl;
        }
        if (l.id == selBefore) selId_ = r.id;
        clips_.push_back(r);
    }
}

void VideoEditor::removeSelected(bool ripple) {
    if (exp_.active || drag_ != Drag::None) return;
    const int si = clipIndex(selId_);
    if (si < 0) return;
    pushUndo();
    pause();
    std::vector<TClip> gone;
    for (int g : groupOf(si)) gone.push_back(clips_[size_t(g)]);
    clips_.erase(std::remove_if(clips_.begin(), clips_.end(),
                                [&](const TClip &c) {
                                    for (const TClip &g : gone)
                                        if (g.id == c.id) return true;
                                    return false;
                                }),
                 clips_.end());
    if (ripple) {
        // latest first, so one lane's two removals shift by both
        std::sort(gone.begin(), gone.end(), [](const TClip &a, const TClip &b) { return a.start > b.start; });
        for (const TClip &g : gone)
            for (TClip &c : clips_)
                if (c.audio == g.audio && c.track == g.track && c.start >= g.end()) c.start -= g.len;
    }
    // the playhead closes up with the gap; the clip that now sits where the removed one began is selected
    const TClip &g0 = *std::min_element(gone.begin(), gone.end(),
                                        [](const TClip &a, const TClip &b) { return a.start < b.start; });
    int64_t here = playhead_;
    if (ripple) here = here >= g0.end() ? here - g0.len : std::min(here, g0.start);
    selId_ = -1;
    for (const TClip &c : clips_)
        if (c.covers(g0.start) && c.audio == g0.audio && c.track == g0.track) selId_ = c.id;
    seek(here);
}

void VideoEditor::setClips(const std::vector<Clip> &cs) {
    if (cs.empty() || media_.empty()) return;
    pause();
    const bool sound = media_[0]->sound();
    clips_.erase(std::remove_if(clips_.begin(), clips_.end(),
                                [](const TClip &c) { return c.media == 0 && c.track == 0; }),
                 clips_.end());
    int64_t at = 0;
    for (const Clip &r : cs) {
        if (r.frames() <= 0) continue;
        TClip v;
        v.id = nextId_++;
        v.media = 0;
        v.start = at;
        v.len = r.frames();
        v.src = r.in;
        v.link = sound ? nextLink_++ : -1;
        clips_.push_back(v);
        if (sound) {
            TClip a = v;
            a.id = nextId_++;
            a.audio = true;
            clips_.push_back(a);
        }
        at += r.frames();
    }
    selId_ = -1;
    seek(0);
}

// ===========================================================================
// bringing files in
// ===========================================================================

void VideoEditor::importFile(const std::string &path, float scale) {
    DropAt at;
    at.scale = scale;
    startImport(path, at);
}

void VideoEditor::startImport(const std::string &path, const DropAt &at) {
    if (!open_ || path.empty()) return;
    auto im = std::make_unique<Import>();
    im->path = path;
    im->at = at;
    Import *p = im.get();
    im->th = std::thread([p] {
        p->m = probeMedia(p->path);
        p->done = true;
    });
    imports_.push_back(std::move(im));
    status_ = "adding " + baseName(path) + "...";
}

void VideoEditor::finishImports() {
    // the picker's answers are drops at the playhead
    {
        std::lock_guard<std::mutex> lk(pickedMu_);
        for (const std::string &p : picked_) startImport(p, DropAt{});
        picked_.clear();
    }
    if (!picking_ && picker_.joinable()) picker_.join();
    if (exp_.active) return;   // the export thread reads the clip list: nothing lands until it is done
    for (size_t i = 0; i < imports_.size();) {
        Import &im = *imports_[i];
        if (!im.done) {
            ++i;
            continue;
        }
        if (im.th.joinable()) im.th.join();
        if (im.m) {
            placeMedia(std::move(im.m), im.at);
        } else {
            status_ = "can't open " + baseName(im.path);
            std::fprintf(stderr, "v2: video editor: %s has no picture or sound this can read\n", im.path.c_str());
        }
        imports_.erase(imports_.begin() + i);
    }
}

void VideoEditor::placeMedia(std::unique_ptr<Media> m, const DropAt &at) {
    pushUndo();
    const int mi = int(media_.size());
    const bool hasV = m->video, hasA = m->sound();
    const std::string name = m->name;
    std::printf("v2: video editor: added %s -- %s%s%s\n", m->path.c_str(), hasV ? "picture" : "",
                hasV && hasA ? " + " : "", hasA ? "sound" : "");
    std::fflush(stdout);
    media_.push_back(std::move(m));
    if (hasV) startStrip(mi);
    const int64_t len = mediaLen(mi);
    const int64_t start = std::max<int64_t>(0, at.onLane ? at.frame : playhead_);
    const int link = hasV && hasA ? nextLink_++ : -1;
    // the lane asked for, or the lowest one -- and up from there to the first
    // that is free for the whole length: a LAYER, never an overwrite
    auto place = [&](bool audio) {
        int t = at.onLane && at.audioLane == audio ? at.track : 0;
        while (t < kMaxTracks - 1 && !laneFree(audio, t, start, start + len)) ++t;
        TClip c;
        c.id = nextId_++;
        c.media = mi;
        c.audio = audio;
        c.track = t;
        c.start = start;
        c.len = len;
        c.link = link;
        c.scale = at.scale;
        clearRange(audio, t, start, start + len, {});   // (only when every track was full)
        clips_.push_back(c);
        return c.id;
    };
    int sel = -1;
    if (hasV) sel = place(false);
    if (hasA) {
        const int a = place(true);
        if (sel < 0) sel = a;
    }
    selId_ = sel;
    status_ = "added " + name;
}

void VideoEditor::openPicker() {
    if (picking_) return;
    if (picker_.joinable()) picker_.join();
    picking_ = true;
    HWND owner = ::GetActiveWindow();
    picker_ = std::thread([this, owner] {
        ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        std::vector<wchar_t> buf(32768, L'\0');
        OPENFILENAMEW ofn{};
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = owner;
        ofn.lpstrFilter =
            L"Video and sound\0*.mp4;*.mov;*.m4v;*.mkv;*.wmv;*.avi;*.mp3;*.wav;*.m4a;*.aac;*.wma;*.flac\0"
            L"Video\0*.mp4;*.mov;*.m4v;*.mkv;*.wmv;*.avi\0Sound\0*.mp3;*.wav;*.m4a;*.aac;*.wma;*.flac\0All files\0*.*\0";
        ofn.lpstrFile = buf.data();
        ofn.nMaxFile = DWORD(buf.size());
        ofn.lpstrTitle = L"Add video or sound";
        ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_ALLOWMULTISELECT | OFN_NOCHANGEDIR;
        std::vector<std::string> got;
        auto narrow = [](const std::wstring &w) {
            const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), nullptr, 0, nullptr, nullptr);
            std::string s(size_t(n), '\0');
            ::WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), s.data(), n, nullptr, nullptr);
            return s;
        };
        if (::GetOpenFileNameW(&ofn)) {
            // one file: its whole path; several: the folder, then each name, NUL between, NUL NUL at the end
            const std::wstring first(buf.data());
            const wchar_t *p = buf.data() + first.size() + 1;
            if (*p == L'\0') {
                got.push_back(narrow(first));
            } else {
                while (*p) {
                    const std::wstring name(p);
                    got.push_back(narrow(first + L"\\" + name));
                    p += name.size() + 1;
                }
            }
        }
        ::CoUninitialize();
        {
            std::lock_guard<std::mutex> lk(pickedMu_);
            picked_.insert(picked_.end(), got.begin(), got.end());
        }
        picking_ = false;
    });
}

// ===========================================================================
// per frame
// ===========================================================================

// (V2_EDIT_PROBE's playback counters -- 2026-11-17, "the playback is still lagging": the pictures that reached the screen
//  this second, the frames the playhead passed without one, the longest run of those, the pictures shown behind the
//  playhead; and the worker's decode times)
static std::atomic<int> gEditProbeShown{0}, gEditProbeSkipped{0}, gEditProbeRun{0}, gEditProbeLate{0}, gEditProbeDecN{0};
static std::atomic<long long> gEditProbeDecUs{0}, gEditProbeDecWorstUs{0};

void VideoEditor::tick(Falcor::RenderContext *ctx, double now) {
    // V2_EDIT_PROBE=1: what the editor costs the render thread, a line a second -- the worst tick and the mean
    // (user 2026-10-12: "the video editor is insanely laggy")
    static const bool kProbe = std::getenv("V2_EDIT_PROBE") != nullptr;
    static double probeAt = 0.0, probeMax = 0.0, probeSum = 0.0;
    static int probeTicks = 0;
    const auto probeT0 = std::chrono::steady_clock::now();
    struct ProbeEnd {
        VideoEditor *e;
        std::chrono::steady_clock::time_point t0;
        double now;
        ~ProbeEnd() {
            if (!kProbe || !e->open_) return;
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            probeMax = std::max(probeMax, ms), probeSum += ms, ++probeTicks;
            if (now - probeAt >= 1.0) {
                std::printf("[edit] tick worst %.1f ms, mean %.2f ms over %d ticks; playhead %lld, %zu clips%s%s\n",
                            probeMax, probeSum / std::max(1, probeTicks), probeTicks, (long long)e->playhead_,
                            e->clips_.size(), e->playing_ ? " playing" : "", e->dragging() ? " dragging" : "");
                const int dn = gEditProbeDecN.exchange(0);
                std::printf("[edit] shown %d pictures, skipped %d (longest run %d), late %d; decoded %d, mean %.1f ms, worst %.1f ms\n",
                            gEditProbeShown.exchange(0), gEditProbeSkipped.exchange(0), gEditProbeRun.exchange(0),
                            gEditProbeLate.exchange(0), dn, double(gEditProbeDecUs.exchange(0)) / 1000.0 / double(std::max(1, dn)),
                            double(gEditProbeDecWorstUs.exchange(0)) / 1000.0);
                std::fflush(stdout);
                probeAt = now, probeMax = probeSum = 0.0, probeTicks = 0;
            }
        }
    } probeEnd{this, probeT0, now};
    retire_.clear();
    const double dt = lastNow_ > 0.0 ? std::clamp(now - lastNow_, 0.0, 0.25) : 0.0;
    lastNow_ = now;
    if (!open_) return;

    finishImports();
    if (exp_.active) {
        stepExport(ctx);
        return;
    }
    if (snapPending_) {
        snapPending_ = false;
        doSnapshot(ctx);
    }

    if (playing_) advancePlayback(dt);

    // Every video track under the frame on show asks its worker for its
    // picture -- the playhead normally, the edge being trimmed while a handle
    // is held, so the cut can be placed by eye.
    const int64_t f = dragPreview_ >= 0 ? dragPreview_ : playhead_;
    static const bool kNoAhead = std::getenv("V2_EDIT_NO_AHEAD") != nullptr;
    const bool playAhead = playing_ && !dragging() && dragPreview_ < 0 && !kNoAhead;
    for (int t = 0; t < kMaxTracks; ++t) {
        if (vHidden_[size_t(t)]) continue;
        const int ci = clipOn(false, t, f);
        if (ci < 0) continue;
        const TClip &c = clips_[size_t(ci)];
        TrackDec &d = dec(t);
        const int64_t mf = mediaFrame(c, f);
        // PLAYING: THE PICTURES COME OUT OF THE WORKER'S READ-AHEAD (TrackDec::ahead) -- the newest not past the playhead
        // goes up, the older ones go back; the worker is asked again only when it is not reading ahead here (the first
        // tick of a play, a jump, a cut to another file, the playhead far off what it holds)
        // (PAUSED ON THE PICTURE ON SHOW, the ring is kept and the worker idles on it full -- play again and the next
        //  pictures are already there; the reader has run ahead of the playhead, so asking it for this frame again would
        //  be a seek back to the keyframe at every pause and every play)
        bool served = false, force = false;
        const bool ringOn = playAhead || (!playing_ && !dragging() && dragPreview_ < 0 && !kNoAhead && d.playWas &&
                                          d.askedMedia == c.media && d.shownIdx == mf);
        if (ringOn) {
            int w = 0, h = 0;
            bool took = false;
            {
                std::lock_guard<std::mutex> lk(d.mu);
                d.play = true, d.playAt = mf;
                while (d.ahead.size() >= 2 && d.ahead[1].idx <= mf) {
                    d.spare.push_back(std::move(d.ahead.front().px));
                    d.ahead.pop_front();
                    if (kProbe) ++gEditProbeSkipped;
                }
                if (!d.ahead.empty() && d.ahead.front().idx <= mf) {
                    if (kProbe) {
                        ++gEditProbeShown;
                        if (d.ahead.front().idx < mf) ++gEditProbeLate;
                    }
                    d.shownIdx = d.ahead.front().idx;
                    d.up.swap(d.ahead.front().px);
                    d.spare.push_back(std::move(d.ahead.front().px));
                    d.ahead.pop_front();
                    w = d.readyW, h = d.readyH;
                    took = true;
                }
                served = d.aheadMedia == c.media && mf >= d.aheadNext - int64_t(TrackDec::kAheadPics) - 2 && mf <= d.aheadNext + 45;
            }
            d.cv.notify_all();   // (room in the ring)
            if (took) upload(ctx, d, d.up.data(), w, h);
            force = !d.playWas;
            d.playWas = true;
        } else if (d.playWas) {
            std::lock_guard<std::mutex> lk(d.mu);
            d.play = false;
            d.playWas = false;
        }
        // (the first tick of a play on the frame already asked for and shown asks for the NEXT one: the reader stands on
        //  this one, and asking for it again would be a seek)
        // (...and while the ring is on, an ask one frame ahead of the playhead -- that kick -- is not stale: asking again
        //  for the frame behind it would be the seek it was made to avoid)
        const bool askStale = ringOn ? (d.asked < mf || d.asked > mf + 1) : d.asked != mf;
        if (!served && (force || d.askedMedia != c.media || askStale))
            post(d, c.media, (force && d.askedMedia == c.media && d.asked == mf) ? mf + 1 : mf, dragging());
    }
    // ...AND WHAT THE WORKERS FINISHED goes up -- the newest only; the buffers trade places, nothing is copied
    for (auto &dp : dec_) {
        if (!dp) continue;
        TrackDec &d = *dp;
        int w = 0, h = 0;
        bool got = false;
        {
            std::lock_guard<std::mutex> lk(d.mu);
            if (d.fresh) {
                d.fresh = false;
                // (playing ahead, a picture older than the one on show stays down -- the ring is past it)
                if (!(d.play && d.readyIdx < d.shownIdx)) {
                    d.up.swap(d.ready);
                    w = d.readyW, h = d.readyH;
                    got = true;
                    if (kProbe) {
                        ++gEditProbeShown;
                        if (playing_ && d.shownIdx >= 0 && d.readyIdx > d.shownIdx + 1) {
                            const int gap = int(d.readyIdx - d.shownIdx - 1);
                            gEditProbeSkipped += gap;
                            int r = gEditProbeRun.load();
                            while (gap > r && !gEditProbeRun.compare_exchange_weak(r, gap)) {}
                        }
                    }
                    d.shownIdx = d.readyIdx;
                }
            }
        }
        if (got) upload(ctx, d, d.up.data(), w, h);
    }
    composite(ctx, f);
    buildStrips();
}

VideoEditor::TrackDec &VideoEditor::dec(int track) {
    auto &p = dec_[size_t(track)];
    if (!p) {
        p = std::make_unique<TrackDec>();
        TrackDec *d = p.get();
        d->th = std::thread([this, d] { trackLoop(d); });
    }
    return *p;
}

void VideoEditor::stopDecoders() {
    for (auto &p : dec_) {
        if (!p) continue;
        {
            std::lock_guard<std::mutex> lk(p->mu);
            p->stop = true;
        }
        p->cv.notify_all();
        if (p->th.joinable()) p->th.join();
        if (p->tex) retire_.push_back(std::move(p->tex));
    }
}

void VideoEditor::post(TrackDec &d, int media, int64_t frame, bool scrub) {
    {
        std::lock_guard<std::mutex> lk(d.mu);
        d.wantMedia = media;
        d.wantPath = media_[size_t(media)]->path;
        d.want = frame;
        d.scrub = scrub;
        ++d.seq;
        // (a new ask is a new place: what was read ahead of the old one goes back -- see TrackDec::ahead)
        for (TrackDec::Pic &p : d.ahead) d.spare.push_back(std::move(p.px));
        d.ahead.clear();
        d.aheadMedia = -1;
    }
    d.cv.notify_all();
    d.askedMedia = media;
    d.asked = frame;
}

// A TRACK'S WORKER: the newest frame asked for, on its own reader -- reopened when the track moves on to a
// clip of another file. A request that cannot be reached by reading on from where the decoder is (a step back,
// a jump) is a seek to the keyframe and a catch-up of up to a second of pictures; while a DRAG is on, that
// keyframe is shown the moment it decodes and the catch-up is abandoned the moment the mouse asks for somewhere
// else -- so a scrub follows the mouse at keyframe rate instead of freezing for half a second a step.
void VideoEditor::trackLoop(TrackDec *d) {
    VideoReader rd;
    int open = -1;
    std::vector<uint8_t> px;
    uint64_t seen = 0;
    static const bool kProbe = std::getenv("V2_EDIT_PROBE") != nullptr;
    for (;;) {
        int64_t target;
        bool scrub;
        int media;
        std::string path;
        {
            std::unique_lock<std::mutex> lk(d->mu);
            d->cv.wait(lk, [&] { return d->stop || d->seq != seen; });
            if (d->stop) return;
            seen = d->seq;
            target = d->want;
            scrub = d->scrub;
            media = d->wantMedia;
            path = d->wantPath;
        }
        if (media != open) {
            // (IN SOFTWARE STILL -- 2026-11-17, "the playback is still lagging": decoding on the card, as the export's
            //  reader does, was tried here and MEASURED on a 3820x1990 take, 15 s of play: 6.5 ms a picture against
            //  software's 4.1 (the copy back off the card), and one stall the software path did not have -- 39 of 60
            //  pictures in a second. V2_EDIT_HWDEC=1 decodes on the card, for a file software cannot keep up with)
            static const bool kHwDec = std::getenv("V2_EDIT_HWDEC") != nullptr;
            open = rd.open(path, /*nv12=*/true, /*hw=*/kHwDec) ? media : -1;   // the decoder's own format -- see upload
            if (kProbe && open >= 0) std::printf("[edit] worker: %s decodes %s%c", path.c_str(), rd.hardware() ? "on the card" : "in software", 10);
            if (open < 0) {
                std::fprintf(stderr, "v2: video editor: a track worker could not open %s\n", path.c_str());
                continue;
            }
        }
        auto publish = [&](int64_t idx) {
            std::lock_guard<std::mutex> lk(d->mu);
            d->ready.swap(px);
            d->readyIdx = idx;
            d->readyMedia = media;
            d->readyW = rd.width();
            d->readyH = rd.height() & ~1;
            d->fresh = true;
        };
        bool seeked = false;
        if (!rd.prepare(target, &seeked)) {
            if (kProbe) std::printf("[edit] worker: %lld -- prepare FAILED\n", (long long)target);
            continue;
        }
        bool keyShown = !(seeked && scrub);   // a scrub's seek shows its keyframe first
        int64_t lastGot = -1;
        bool reached = false;
        auto timedRead = [&](int64_t from, int64_t *got, bool *copied) {
            const auto t0 = std::chrono::steady_clock::now();
            const bool ok = rd.readNext(from, px, got, copied);
            if (kProbe) {
                const long long us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
                gEditProbeDecUs += us, ++gEditProbeDecN;
                long long w = gEditProbeDecWorstUs.load();
                while (us > w && !gEditProbeDecWorstUs.compare_exchange_weak(w, us)) {}
            }
            return ok;
        };
        for (;;) {
            int64_t got = -1;
            bool copied = false;
            if (!timedRead(keyShown ? target : 0, &got, &copied)) break;
            lastGot = got;
            if (copied && got >= target) reached = true;
            if (copied) {
                publish(got);
                if (got >= target) break;
                keyShown = true;
            }
            // a newer ask: carry on toward it if it is ahead of here in this file, else drop this one for it
            std::lock_guard<std::mutex> lk(d->mu);
            if (d->stop) return;
            if (d->seq != seen) {
                if (d->wantMedia == media && d->want > got && rd.reachable(d->want)) {
                    seen = d->seq;
                    target = d->want;
                    scrub = d->scrub;
                } else if (scrub || d->wantMedia != media) {
                    break;   // a drag: the newest wins at once (the outer wait sees the new seq)
                }
                // ...but a STEP finishes its frame first -- an arrow held down asks for a new one every key
                // repeat, and dropping each catch-up for the next would show nothing until it was let go
            }
        }
        // PLAYING: IT READS ON AHEAD (see TrackDec::ahead) -- the pictures after the one asked for, into the ring, until
        // the panel asks for somewhere else, stops playing, or the file ends. A picture the playhead has passed is
        // decoded and not copied; a full ring waits for the panel to take one
        static const bool kNoAhead = std::getenv("V2_EDIT_NO_AHEAD") != nullptr;
        while (reached && !kNoAhead) {
            int64_t from;
            {
                std::unique_lock<std::mutex> lk(d->mu);
                if (d->stop) return;
                if (!d->play || d->scrub || d->wantMedia != media || d->seq != seen) {
                    d->aheadMedia = -1;
                    break;
                }
                d->aheadMedia = media, d->aheadNext = lastGot + 1;
                if (int(d->ahead.size()) >= TrackDec::kAheadPics) {
                    d->cv.wait_for(lk, std::chrono::milliseconds(2));
                    continue;
                }
                from = std::max(lastGot + 1, d->playAt);
                if (px.empty() && !d->spare.empty()) px = std::move(d->spare.back()), d->spare.pop_back();
            }
            int64_t got = -1;
            bool copied = false;
            if (!timedRead(from, &got, &copied)) {
                std::lock_guard<std::mutex> lk(d->mu);
                d->aheadMedia = -1;
                break;   // the file's end
            }
            lastGot = got;
            if (copied) {
                std::lock_guard<std::mutex> lk(d->mu);
                if (d->seq == seen && d->play) {   // (not after a new ask: that emptied the ring -- post)
                    d->ahead.push_back(TrackDec::Pic{got, std::move(px)});
                    px.clear();
                }
            }
        }
    }
}

// A picture as NV12 goes up as a buffer, and the pass makes it the track's float texture
void VideoEditor::upload(Falcor::RenderContext *ctx, TrackDec &d, const uint8_t *nv12, int w, int h) {
    h &= ~1;
    if (w <= 0 || h <= 0 || !nv12) return;
    const size_t bytes = size_t(w) * size_t(h) * 3 / 2;
    if (!nv12Pass_) nv12Pass_ = Falcor::ComputePass::create(device_, "v1/shaders/PreviewNv12.cs.slang", "main");
    const size_t padded = (bytes + 3) & ~size_t(3);   // a ByteAddressBuffer is read a word at a time
    if (!d.nv12 || d.nv12->getSize() < padded)
        d.nv12 = device_->createBuffer(padded, Falcor::ResourceBindFlags::ShaderResource, Falcor::MemoryType::DeviceLocal);
    if (!d.tex || d.tex->getWidth() != uint32_t(w) || d.tex->getHeight() != uint32_t(h)) {
        if (d.tex) retire_.push_back(std::move(d.tex));
        d.tex = device_->createTexture2D(uint32_t(w), uint32_t(h), Falcor::ResourceFormat::RGBA16Float, 1, 1, nullptr,
                                         Falcor::ResourceBindFlags::ShaderResource |
                                             Falcor::ResourceBindFlags::UnorderedAccess);
        d.tex->setName("v2::videoedit::track");
    }
    ctx->updateBuffer(d.nv12.get(), nv12, 0, bytes);
    auto var = nv12Pass_->getRootVar();
    var["gSrc"] = d.nv12;
    var["gDst"] = d.tex;
    var["gPreviewCB"]["gDim"] = Falcor::uint2(uint32_t(w), uint32_t(h));
    nv12Pass_->execute(ctx, uint32_t(w), uint32_t(h), 1);
}

Falcor::float4 VideoEditor::layerRect(const TClip &c) const {
    const float cw = float(take_.width), ch = float(take_.height);
    const Media &m = *media_[size_t(c.media)];
    const float lw = float(std::max(1, m.w)), lh = float(std::max(2, m.h & ~1));
    const float s = std::min(cw / lw, ch / lh) * c.scale;
    const float rw = lw * s, rh = lh * s;
    const float cx = cw * 0.5f + c.x * cw, cy = ch * 0.5f + c.y * ch;
    return Falcor::float4(cx - rw * 0.5f, cy - rh * 0.5f, cx + rw * 0.5f, cy + rh * 0.5f);
}

void VideoEditor::composite(Falcor::RenderContext *ctx, int64_t f) {
    const uint32_t cw = uint32_t(std::max(2, take_.width)), ch = uint32_t(std::max(2, take_.height));
    if (!compPass_) compPass_ = Falcor::ComputePass::create(device_, "v1/shaders/EditComposite.cs.slang", "main");
    if (!canvas_ || canvas_->getWidth() != cw || canvas_->getHeight() != ch) {
        if (canvas_) retire_.push_back(std::move(canvas_));
        canvas_ = device_->createTexture2D(cw, ch, Falcor::ResourceFormat::RGBA16Float, 1, 1, nullptr,
                                           Falcor::ResourceBindFlags::ShaderResource |
                                               Falcor::ResourceBindFlags::UnorderedAccess);
        canvas_->setName("v2::videoedit::canvas");
    }
    bool first = true;
    auto layer = [&](const Falcor::ref<Falcor::Texture> &tex, Falcor::float4 rect, float opacity) {
        auto var = compPass_->getRootVar();
        var["gLayer"] = tex;
        var["gSamp"] = sampler_;
        var["gCanvas"] = canvas_;
        var["gCompCB"]["gDim"] = Falcor::uint2(cw, ch);
        var["gCompCB"]["gRect"] = rect;
        var["gCompCB"]["gOpacity"] = opacity;
        var["gCompCB"]["gClear"] = uint32_t(first ? 1 : 0);
        compPass_->execute(ctx, cw, ch, 1);
        first = false;
    };
    // V1 first, so each track above is laid over the ones below
    for (int t = 0; t < kMaxTracks; ++t) {
        if (vHidden_[size_t(t)] || !dec_[size_t(t)] || !dec_[size_t(t)]->tex) continue;
        const int ci = clipOn(false, t, f);
        if (ci < 0) continue;
        const TClip &c = clips_[size_t(ci)];
        layer(dec_[size_t(t)]->tex, layerRect(c), c.opacity);
    }
    if (first) layer(dummy_, Falcor::float4(0, 0, 0, 0), 0.0f);   // nothing under the playhead: black
}

void VideoEditor::composeExact(Falcor::RenderContext *ctx, int64_t f) {
    for (int t = 0; t < kMaxTracks; ++t) {
        if (vHidden_[size_t(t)]) continue;
        const int ci = clipOn(false, t, f);
        if (ci < 0) continue;
        const TClip &c = clips_[size_t(ci)];
        const Media &m = *media_[size_t(c.media)];
        auto &rd = exRd_[size_t(t)];
        if (!rd) rd = std::make_unique<VideoReader>();
        if (exRdMedia_[size_t(t)] != c.media) {
            exRdMedia_[size_t(t)] = rd->open(m.path, /*nv12=*/true) ? c.media : -1;
            exRdFrame_[size_t(t)] = -1;
        }
        if (exRdMedia_[size_t(t)] < 0) continue;
        TrackDec &d = dec(t);
        d.asked = -1;   // the preview's picture is not the one in the texture now
        const int64_t mf = mediaFrame(c, f);
        if (mf == exRdFrame_[size_t(t)] && d.tex) continue;   // the texture holds it already -- see exRdFrame_
        const int w = rd->width(), h = rd->height() & ~1;
        exBuf_.resize(size_t(w) * size_t(h) * 3 / 2);
        // a frame the decoder will not give up keeps the track's last picture: one doubled, never a hole
        if (rd->readFrameNV12(mf, exBuf_.data(), w, h)) {
            upload(ctx, d, exBuf_.data(), w, h);
            exRdFrame_[size_t(t)] = mf;
        }
    }
    composite(ctx, f);
}

// ===========================================================================
// the filmstrips
// ===========================================================================

void VideoEditor::startStrip(int mi) {
    Media &m = *media_[size_t(mi)];
    if (!m.video || m.job) return;
    m.job = std::make_unique<StripJob>();
    StripJob *j = m.job.get();
    j->th = std::thread([j, p = m.path, n = m.frames] { stripLoop(j, p, n); });
}

// kStripFrames frames spaced through the file, in order, box-filtered down to kStripH rows
void VideoEditor::stripLoop(StripJob *job, std::string path, int64_t frames) {
    ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    VideoReader rd;
    if (!rd.open(path)) return;
    const int w = rd.width(), h = rd.height();
    const int64_t N = std::max<int64_t>(1, frames);
    std::vector<uint8_t> src;
    for (int k = 0; k < kStripFrames; ++k) {
        if (job->stop) return;
        Tile t;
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
                    d[3] = uint8_t(std::lround(255.0f * alin(0.85f)));   // see lin(); the image's alpha is its opacity
                }
            }
        }
        std::lock_guard<std::mutex> lk(job->mu);
        job->tiles.push_back(std::move(t));
    }
}

void VideoEditor::buildStrips() {
    for (auto &mp : media_) {
        Media &m = *mp;
        if (!m.job || int(m.strip.size()) >= kStripFrames) continue;
        Tile t;
        {
            std::lock_guard<std::mutex> lk(m.job->mu);
            if (m.job->tiles.empty()) continue;
            t = std::move(m.job->tiles.front());
            m.job->tiles.erase(m.job->tiles.begin());
        }
        StripFrame f;
        f.src = t.src;
        if (!t.px.empty()) {   // (else a hole; the draw skips it)
            f.tex = device_->createTexture2D(uint32_t(t.w), uint32_t(t.h), Falcor::ResourceFormat::BGRA8UnormSrgb, 1, 1,
                                             t.px.data(), Falcor::ResourceBindFlags::ShaderResource);
            f.tex->setName("v2::videoedit::strip");
        }
        m.strip.push_back(std::move(f));
    }
}

// ===========================================================================
// sound
// ===========================================================================

bool VideoEditor::anySound() const {
    for (const TClip &c : clips_)
        if (c.audio && !aMuted_[size_t(c.track)] && media_[size_t(c.media)]->sound()) return true;
    return false;
}

void VideoEditor::mixRange(int64_t s0, int n, int16_t *out) const {
    // (a plain local -- a thread_local vector needs per-thread dynamic initialisation, which blink cannot patch into a
    //  running game: see mfvideo.h's perThread, 2026-11-20)
    std::vector<int32_t> acc(size_t(n) * 2, 0);
    for (const TClip &c : clips_) {
        if (!c.audio || aMuted_[size_t(c.track)] || c.volume <= 0.0f) continue;
        const Media &m = *media_[size_t(c.media)];
        if (m.pcm.empty()) continue;
        const int64_t a = sampleOf(c.start), b = sampleOf(c.end());
        const int64_t lo = std::max(a, s0), hi = std::min(b, s0 + n);
        if (lo >= hi) continue;
        const int64_t off = sampleOf(c.src) - a;   // timeline sample + off = the file's sample
        const int64_t have = int64_t(m.pcm.size() / 2);
        const int32_t vol = int32_t(std::lround(c.volume * 1024.0f));
        for (int64_t s = std::max(lo, -off); s < hi; ++s) {
            const int64_t ms = s + off;
            if (ms >= have) break;
            int32_t *d = &acc[size_t(s - s0) * 2];
            d[0] += int32_t(m.pcm[size_t(ms) * 2]) * vol / 1024;
            d[1] += int32_t(m.pcm[size_t(ms) * 2 + 1]) * vol / 1024;
        }
    }
    for (size_t i = 0; i < size_t(n) * 2; ++i) out[i] = int16_t(std::clamp(acc[i], -32768, 32767));
}

void VideoEditor::startAudio(int64_t fromFrame) {
    destroyVoice();
    if (!audio_ || !audio_->ready()) return;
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
    aStart_ = aCursor_ = sampleOf(fromFrame);
    abufNext_ = 0;
    feedAudio();
    voice_->Start(0);
}

// Three blocks queued, four to write into: the one being filled is never one the voice still holds.
void VideoEditor::feedAudio() {
    if (!voice_) return;
    XAUDIO2_VOICE_STATE st{};
    voice_->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
    for (UINT32 q = st.BuffersQueued; q < 3; ++q) {
        std::vector<int16_t> &b = abuf_[size_t(abufNext_)];
        b.resize(size_t(kBlock) * 2);
        mixRange(aCursor_, kBlock, b.data());
        XAUDIO2_BUFFER xb{};
        xb.AudioBytes = UINT32(kBlock * 4);
        xb.pAudioData = reinterpret_cast<const BYTE *>(b.data());
        if (FAILED(voice_->SubmitSourceBuffer(&xb))) return;
        aCursor_ += kBlock;
        abufNext_ = (abufNext_ + 1) % int(abuf_.size());
    }
}

void VideoEditor::togglePlay() {
    if (exp_.active || clips_.empty()) return;
    if (playing_) {
        pause();
        return;
    }
    // a playhead at the very end starts again from the beginning
    if (playhead_ >= endFrame() - 1) seek(0);
    pos_ = double(playhead_);
    playing_ = true;
    startAudio(playhead_);
}

void VideoEditor::advancePlayback(double dt) {
    if (voice_) {
        XAUDIO2_VOICE_STATE st{};
        voice_->GetState(&st, 0);
        pos_ = frameOfSample(aStart_ + int64_t(st.SamplesPlayed));
        feedAudio();
    } else {
        pos_ += dt * fps();
    }
    const int64_t end = endFrame();
    if (int64_t(pos_) >= end) {
        pause();
        seek(end - 1);
        return;
    }
    playhead_ = std::max<int64_t>(0, int64_t(pos_));
}

// ===========================================================================
// the panel
// ===========================================================================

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
    // the lanes: as many as there are tracks, squeezed if they would take
    // more than a third of the screen from the picture
    const int nV = lanesV(), nA = lanesA();
    float laneV = 38.0f * u, laneA = 28.0f * u;
    const float maxLanes = fbH * 0.34f;
    if (float(nV) * laneV + float(nA) * laneA > maxLanes) {
        const float k = std::max(0.45f, maxLanes / (float(nV) * laneV + float(nA) * laneA));
        laneV *= k;
        laneA *= k;
    }
    laneV_ = laneV;
    laneA_ = laneA;
    rulerH_ = std::max(E + 4.0f * u, 15.0f * u);
    const float timelineH = 12.0f * u + rulerH_ + float(nV) * laneV + float(nA) * laneA;
    const float dockH = dockPad * 2.0f + btnH + 10.0f * u + timelineH;
    const float aspect =
        take_.height > 0 ? float(take_.width) / float(take_.height) : 16.0f / 9.0f;
    // #veWrap: as wide as v1's min(920px, 94vw) reads on this screen, then
    // narrowed until the whole column fits vertically -- the video box is
    // the one piece with give in it. The dock keeps the full width: the
    // lanes want all the room they can get.
    const float dockW = std::min(fbW * 0.94f, std::max(fbW * 0.62f, 820.0f));
    float wrapW = dockW;
    const float availH = fbH * 0.95f - btnH - dockH - gap * 2.0f;
    if (wrapW / aspect > availH) wrapW = std::max(availH * aspect, 320.0f);
    const float videoH = wrapW / aspect;
    const float colH = btnH + gap + videoH + gap + dockH;
    const float dx0 = std::floor((fbW - dockW) * 0.5f);
    const float x0 = std::floor((fbW - wrapW) * 0.5f);
    float y = std::floor((fbH - colH) * 0.5f);
    const bool busy = exp_.active;

    // -- #veTop: the title, and the tools ------------------------------
    {
        const char *title = "video editor";
        const ImVec2 ts = ImGui::CalcTextSize(title);
        const float ty = y + (btnH - ts.y) * 0.5f;
        dl->AddText(ImVec2(dx0 + 2.0f * u, ty + 2.0f * u), lin(0x000000, 0.5f), title);
        dl->AddText(ImVec2(dx0, ty), lin(0xe8edf4), title);

        // Right to left, so the row ends flush with the dock.
        float rx = dx0 + dockW;
        auto tool = [&](const char *id, const char *label, bool enabled) {
            const float w = ImGui::CalcTextSize(label).x + 28.0f * u;
            rx -= w;
            const bool hit = pill(id, label, ImVec2(rx, y), ImVec2(w, btnH), enabled, dt);
            rx -= 8.0f * u;
            return hit;
        };
        if (tool("##done", "done", true)) requestClose();
        // (a scratch take is not a file to show -- only what export wrote)
        if (tool("##reveal", "show file", !lastSaved_.empty() || (!take_.path.empty() && !isScratch(take_.path))))
            revealInExplorer(lastSaved_.empty() ? take_.path : lastSaved_);
        char exportLbl[32];
        if (busy)
            std::snprintf(exportLbl, sizeof(exportLbl), "exporting %d%%",
                          int(std::min<int64_t>(99, exp_.total > 0 ? exportedFrames() * 100 / exp_.total : 0)));
        else
            std::snprintf(exportLbl, sizeof(exportLbl), "export");
        if (tool("##export", exportLbl, !busy && !clips_.empty())) startExport();
        if (tool("##snap", "snapshot", !busy)) snapshot();
        // -- DELETE THE TAKE (user 2026-09-29: "add a delete button next to
        //    snapshot to delete the video from the folder and discard it") --
        // ONE CLICK (user: "remove the sure? when clicking delete, just
        // delete it"): it closes the editor and sends the file to the
        // Recycle Bin. The file goes in close(), after the readers have let
        // go of it. Only the take: a file brought in is never touched.
        if (tool("##delete", "delete", !busy && !take_.path.empty())) {
            pendingDelete_ = take_.path;
            requestClose();
        }

        // #veEst's place: a muted caption between the title and the row.
        std::string cap = status_;
        if (cap.empty() && !media_.empty() && media_.size() == 1 && clips_.size() <= 2)
            cap = "drop video or sound files here to layer them";
        if (!cap.empty()) {
            const ImVec2 ss = ImGui::CalcTextSize(cap.c_str());
            const float sx = std::max(dx0 + ts.x + 24.0f * u, rx - ss.x - 6.0f * u);
            dl->PushClipRect(ImVec2(dx0 + ts.x + 16.0f * u, y), ImVec2(rx, y + btnH), true);
            dl->AddText(ImVec2(sx, y + (btnH - ss.y) * 0.5f), lin(0x7f92ad), cap.c_str());
            dl->PopClipRect();
        }
        y += btnH + gap;
    }

    // -- #veStage: the video box ---------------------------------------
    drawStage(dl, ImVec2(x0, y), ImVec2(x0 + wrapW, y + videoH), u);
    y += videoH + gap;

    // -- #veDock: the white scrubber box -------------------------------
    {
        const ImVec2 a(dx0, y), b(dx0 + dockW, y + dockH);
        const float r = 16.0f * u;
        softShadow(dl, a, b, r, 18.0f * u, 44.0f * u, 0.35f);
        dl->AddRectFilled(a, b, lin(0xffffff), r);
        dl->AddRect(a, b, lin(0xd8dce4), r, 0, std::max(1.0f, u));

        const float ix = dx0 + dockPad * 1.08f, iw = dockW - dockPad * 2.16f;
        float cy = y + dockPad;

        // #veCtrls: play, the time, the selected clip's numbers, a spacer, add / cut / delete.
        const float playW = 38.0f * u;
        if (pill("##play", "", ImVec2(ix, cy), ImVec2(playW, btnH), !busy, dt)) togglePlay();
        playGlyph(dl, ImVec2(ix, cy - pillLift("##play")), ImVec2(playW, btnH), !busy);
        float lx = ix + playW + 12.0f * u;
        {
            const std::string t = mmss(double(playhead_) / fps()) + " / " + mmss(double(endFrame()) / fps());
            const ImVec2 ts = ImGui::CalcTextSize(t.c_str());
            dl->AddText(ImVec2(lx, cy + (btnH - ts.y) * 0.5f), lin(0x4a5568), t.c_str());
            lx += ts.x + 16.0f * u;
        }
        float rx = ix + iw;
        auto ctl = [&](const char *id, const char *label, bool enabled) {
            const float w = ImGui::CalcTextSize(label).x + 28.0f * u;
            rx -= w;
            const bool hit = pill(id, label, ImVec2(rx, cy), ImVec2(w, btnH), enabled, dt);
            rx -= 8.0f * u;
            return hit;
        };
        const int si = clipIndex(selId_);
        if (ctl("##del", "delete", !busy && si >= 0)) deleteSelected();
        bool canCut = false;
        for (const TClip &c : clips_) canCut = canCut || (c.start < playhead_ && c.end() > playhead_);
        if (ctl("##cut", "cut", !busy && canCut)) cut();
        if (ctl("##add", picking_ ? "adding..." : "add file", !busy && !picking_)) openPicker();

        // THE SELECTED CLIP'S NUMBERS, between the time and the buttons: a
        // picture's size, a sound's volume. (Looked up again: delete or cut
        // just above may have changed the list.) NO OPACITY PILL (user
        // 2026-10-24: "remove the opacity button on the video editor") -- a
        // clip's opacity stays in its data and in the compositor, and reset
        // still puts it back to whole.
        if (const int sj = clipIndex(selId_); sj >= 0 && !busy) {
            TClip &c = clips_[size_t(sj)];
            const float vy = cy;
            if (!c.audio) {
                lx += valuePill("##size", "size %d%%", c.scale, 0.05f, 4.0f, 1.0f, c.scale * 100.0f,
                                ImVec2(lx, vy), btnH, dt) + 8.0f * u;
                const float rw = ImGui::CalcTextSize("reset").x + 28.0f * u;
                const bool moved = c.scale != 1.0f || c.x != 0.0f || c.y != 0.0f || c.opacity != 1.0f;
                if (lx + rw < rx && pill("##reset", "reset", ImVec2(lx, vy), ImVec2(rw, btnH), moved, dt)) {
                    pushUndo();
                    c.scale = 1.0f, c.x = c.y = 0.0f, c.opacity = 1.0f;
                }
            } else {
                // linked sound moves with its picture; its volume is its own
                valuePill("##vol", "volume %d%%", c.volume, 0.0f, 2.0f, 1.0f, c.volume * 100.0f, ImVec2(lx, vy), btnH, dt);
            }
        }

        cy += btnH + 10.0f * u;
        drawTimeline(dl, ImVec2(ix, cy), ImVec2(iw, timelineH), u);
    }
}

// The picture, and the selected layer's handle on it: drag to move it, roll the wheel to size it. A click
// that does not drag plays and pauses, as it does in every player.
void VideoEditor::drawStage(ImDrawList *dl, ImVec2 a, ImVec2 b, float u) {
    // SQUARE (user 2026-11-17: "you seemed to have curved the edges of the video on playback. remove that"): the picture
    // was drawn with 16 px rounded corners, cutting the take's own corners off
    const float r = 0.0f * u;
    const float W = b.x - a.x, H = b.y - a.y;
    softShadow(dl, a, b, r, 18.0f * u, 44.0f * u, 0.55f);
    dl->AddRectFilled(a, b, lin(0x0a0c11), r);
    if (canvas_)
        dl->AddImageRounded(reinterpret_cast<ImTextureID>(canvas_.get()), a, b, ImVec2(0, 0), ImVec2(1, 1),
                            IM_COL32_WHITE, r);
    dl->AddRect(a, b, lin(0x2a3342), r, 0, std::max(1.0f, u));

    const bool busy = exp_.active;
    const int si = clipIndex(selId_);
    TClip *sc = si >= 0 && !clips_[size_t(si)].audio ? &clips_[size_t(si)] : nullptr;
    const bool live = sc && !vHidden_[size_t(sc->track)] && sc->covers(playhead_) && !busy;
    if (live) {
        const Falcor::float4 rc = layerRect(*sc);
        const float kx = W / float(std::max(1, take_.width)), ky = H / float(std::max(1, take_.height));
        const ImVec2 la(a.x + rc.x * kx, a.y + rc.y * ky), lb(a.x + rc.z * kx, a.y + rc.w * ky);
        dl->PushClipRect(a, b, true);
        dl->AddRect(la, lb, lin(kGold, 0.9f), 0.0f, 0, std::max(1.0f, 1.5f * u));
        dl->PopClipRect();
    }

    ImGui::SetCursorScreenPos(a);
    const bool clicked = ImGui::InvisibleButton("##stage", ImVec2(W, H));
    const ImGuiIO &io = ImGui::GetIO();
    if (ImGui::IsItemActivated()) {
        stageDrag_ = live;
        stageMoved_ = false;
        stagePress_ = io.MousePos;
        if (live) pushUndo();
    }
    if (ImGui::IsItemActive() && stageDrag_ && sc && !busy) {
        const ImVec2 m = io.MousePos;
        if (std::abs(m.x - stagePress_.x) + std::abs(m.y - stagePress_.y) > 4.0f * u) stageMoved_ = true;
        if (stageMoved_) {
            sc->x = std::clamp(sc->x + io.MouseDelta.x / W, -1.5f, 1.5f);
            sc->y = std::clamp(sc->y + io.MouseDelta.y / H, -1.5f, 1.5f);
        }
    }
    if (ImGui::IsItemDeactivated()) {
        if (stageDrag_ && !stageMoved_) dropLastUndo();
        if (clicked && !stageMoved_ && !busy) togglePlay();
        stageDrag_ = false;
    }
    if (ImGui::IsItemHovered() && live && io.MouseWheel != 0.0f) {
        pushUndo(1);
        sc->scale = std::clamp(sc->scale * std::pow(1.1f, io.MouseWheel), 0.05f, 4.0f);
    }
    if ((ImGui::IsItemHovered() || ImGui::IsItemActive()) && live) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
}

void VideoEditor::drawTimeline(ImDrawList *dl, ImVec2 o, ImVec2 sz, float u) {
    const float r = 12.0f * u;
    dl->AddRectFilled(o, ImVec2(o.x + sz.x, o.y + sz.y), lin(0x0d1017), r);
    dl->AddRect(o, ImVec2(o.x + sz.x, o.y + sz.y), lin(0x232c3a), r, 0, std::max(1.0f, u));

    const float in = 6.0f * u;
    const float headW = ImGui::CalcTextSize("V8").x + 16.0f * u;
    const float ax0 = o.x + in, ay0 = o.y + in, ax1 = o.x + sz.x - in, ay1 = o.y + sz.y - in;
    const float lx0 = ax0 + headW + 4.0f * u, lx1 = ax1;
    const float LW = std::max(1.0f, lx1 - lx0);
    const ImGuiIO &io = ImGui::GetIO();
    const ImVec2 m = io.MousePos;
    const bool busy = exp_.active;

    // -- the lanes, top to bottom: V(n) .. V1, A1 .. A(n) --------------
    struct Lane {
        bool audio;
        int track;
        float y0, y1;
    };
    std::vector<Lane> lanes;
    {
        float ly = ay0 + rulerH_;
        const int nV = lanesV(), nA = lanesA();
        for (int t = nV - 1; t >= 0; --t, ly += laneV_) lanes.push_back({false, t, ly, ly + laneV_});
        for (int t = 0; t < nA; ++t, ly += laneA_) lanes.push_back({true, t, ly, ly + laneA_});
    }
    auto laneAt = [&](float yy) -> const Lane * {
        for (const Lane &l : lanes)
            if (yy >= l.y0 && yy < l.y1) return &l;
        return nullptr;
    };
    auto laneOf = [&](bool audio, int track) -> const Lane * {
        for (const Lane &l : lanes)
            if (l.audio == audio && l.track == track) return &l;
        return nullptr;
    };

    // -- the view: the whole timeline plus room after it, times the zoom --
    const int64_t end = endFrame();
    if (drag_ == Drag::None || fitLen_ <= 0.0)
        fitLen_ = std::max({double(end) * 1.1, double(end) + 2.0 * fps(), 5.0 * fps()});
    const double viewLen = fitLen_ / zoom_;
    auto clampView = [&] { viewStart_ = std::clamp(viewStart_, 0.0, std::max(0.0, fitLen_ - viewLen)); };
    clampView();
    // ...and it follows the playhead while playing
    if (playing_ && (double(playhead_) < viewStart_ || double(playhead_) > viewStart_ + viewLen)) {
        viewStart_ = double(playhead_);
        clampView();
    }
    auto xOf = [&](double f) { return lx0 + float((f - viewStart_) / viewLen) * LW; };
    auto frameAt = [&](float x) {
        return std::max<int64_t>(0, int64_t(std::floor(viewStart_ + double((x - lx0) / LW) * viewLen)));
    };
    const double pxPerFrame = double(LW) / viewLen;

    // -- files dropped from Explorer: where the mouse is ---------------
    if (!pendingDrops_.empty()) {
        for (const std::string &p : pendingDrops_) {
            DropAt at;
            const Lane *l = (m.x >= lx0 && m.x < lx1) ? laneAt(m.y) : nullptr;
            if (l) {
                at.onLane = true;
                at.audioLane = l->audio;
                at.track = l->track;
                at.frame = frameAt(m.x);
            }
            startImport(p, at);
        }
        pendingDrops_.clear();
    }

    // -- the headers: click one to hide a picture track or mute a sound one --
    for (const Lane &l : lanes) {
        char id[16], label[8];
        std::snprintf(id, sizeof(id), "##lh%c%d", l.audio ? 'a' : 'v', l.track);
        std::snprintf(label, sizeof(label), "%c%d", l.audio ? 'A' : 'V', l.track + 1);
        bool &off = l.audio ? aMuted_[size_t(l.track)] : vHidden_[size_t(l.track)];
        const ImVec2 ha(ax0, l.y0 + u), hb(ax0 + headW, l.y1 - u);
        ImGui::SetCursorScreenPos(ha);
        if (ImGui::InvisibleButton(id, ImVec2(hb.x - ha.x, std::max(1.0f, hb.y - ha.y))) && !busy) {
            pushUndo();
            off = !off;
        }
        const bool hov = ImGui::IsItemHovered();
        dl->AddRectFilled(ha, hb, lin(l.audio ? 0x152019 : 0x1d1a12), 5.0f * u);
        dl->AddRect(ha, hb, lin(hov ? kGoldDeep : 0x2a3342), 5.0f * u, 0, std::max(1.0f, u));
        const ImVec2 ts = ImGui::CalcTextSize(label);
        const ImVec2 tp(std::floor(ha.x + (hb.x - ha.x - ts.x) * 0.5f), std::floor(ha.y + (hb.y - ha.y - ts.y) * 0.5f));
        dl->AddText(tp, off ? lin(0x4a5568) : lin(l.audio ? 0x8fe0b0 : kGoldLight), label);
        if (off)   // struck through: hidden / muted
            dl->AddLine(ImVec2(ha.x + 4.0f * u, hb.y - 4.0f * u), ImVec2(hb.x - 4.0f * u, ha.y + 4.0f * u),
                        lin(0xd65a5a), std::max(1.0f, 1.5f * u));
        if (hov) ImGui::SetTooltip(l.audio ? "click to mute this sound track" : "click to hide this picture track");
    }

    // -- the lanes' own button: scrub, trim, move ----------------------
    ImGui::SetCursorScreenPos(ImVec2(lx0, ay0));
    ImGui::InvisibleButton("##timeline", ImVec2(LW, std::max(1.0f, ay1 - ay0)));
    const bool hovered = ImGui::IsItemHovered();
    const float handleW = 7.0f * u;
    const int64_t minLen = std::max<int64_t>(1, int64_t(std::llround(0.05 * fps())));   // v1's 0.05 s

    // What is under the mouse: a clip's edge, its body, or nothing.
    enum class Hit { None, In, Out, Body };
    auto hitTest = [&](int *which) {
        *which = -1;
        if (m.y < ay0 + rulerH_) return Hit::None;
        const Lane *l = laneAt(m.y);
        if (!l) return Hit::None;
        Hit h = Hit::None;
        int body = -1;
        float best = 1e30f;
        for (size_t i = 0; i < clips_.size(); ++i) {
            const TClip &c = clips_[i];
            if (c.audio != l->audio || c.track != l->track) continue;
            const float xa = xOf(double(c.start)), xb = xOf(double(c.end()));
            // a handle is an edge of any clip, grabbed within its width -- the nearer edge where two butt --
            // but never more than a third of a short clip, so its middle can still be taken to move it
            const float grab = std::min(handleW * 1.25f, (xb - xa) * 0.33f);
            const float di = std::abs(m.x - (xa + handleW * 0.5f)), dout = std::abs(m.x - (xb - handleW * 0.5f));
            if (di < grab && di < best) { best = di; h = Hit::In; *which = int(i); }
            if (dout < grab && dout < best) { best = dout; h = Hit::Out; *which = int(i); }
            if (m.x >= xa && m.x < xb) body = int(i);
        }
        if (h == Hit::None && body >= 0) {
            h = Hit::Body;
            *which = body;
        }
        return h;
    };

    // snap: the playhead, frame 0, and every other clip's edges, within 8 px
    auto snap = [&](int64_t f, const std::vector<int> &skipIds) {
        const double tol = 8.0 * u / pxPerFrame;
        int64_t best = f;
        double bd = tol;
        auto tryT = [&](int64_t t) {
            const double d = std::abs(double(t - f));
            if (d < bd) { bd = d; best = t; }
        };
        tryT(0);
        tryT(playhead_);
        for (const TClip &c : dragOrig_) {
            if (std::find(skipIds.begin(), skipIds.end(), c.id) != skipIds.end()) continue;
            tryT(c.start);
            tryT(c.end());
        }
        return best;
    };

    if (ImGui::IsItemActivated() && !busy) {
        pause();   // a playhead running under an edit would be moving through what is being reshaped
        int which = -1;
        const Hit h = m.y < ay0 + rulerH_ ? Hit::None : hitTest(&which);
        dragOrig_ = clips_;
        dragGrab_ = frameAt(m.x);
        dragChanged_ = false;
        if (h == Hit::In || h == Hit::Out) {
            drag_ = h == Hit::In ? Drag::TrimIn : Drag::TrimOut;
            dragId_ = clips_[size_t(which)].id;
            selId_ = dragId_;
            pushUndo();
        } else if (h == Hit::Body) {
            drag_ = Drag::Move;
            dragId_ = clips_[size_t(which)].id;
            selId_ = dragId_;
            dragLane_ = clips_[size_t(which)].track;
            pushUndo();
        } else {
            // the ruler or an empty stretch of a lane: scrub, and nothing selected
            drag_ = Drag::Scrub;
            dragId_ = -1;
            if (m.y >= ay0 + rulerH_) selId_ = -1;
        }
    }
    if (ImGui::IsItemActive() && !busy && drag_ != Drag::None) {
        const int64_t f = frameAt(m.x);
        const int oi = [&] {
            for (size_t i = 0; i < dragOrig_.size(); ++i)
                if (dragOrig_[i].id == dragId_) return int(i);
            return -1;
        }();
        if (drag_ == Drag::Scrub) {
            seek(f);
        } else if (oi >= 0) {
            // the clips as grabbed, then the grabbed clip's whole group changed alike
            clips_ = dragOrig_;
            const int gi = clipIndex(dragId_);
            const std::vector<int> grp = groupOf(gi);
            std::vector<int> ids;
            for (int g : grp) ids.push_back(clips_[size_t(g)].id);
            const TClip &o0 = dragOrig_[size_t(oi)];
            if (drag_ == Drag::Move) {
                int64_t d = f - dragGrab_;
                // snap the grabbed clip's start or end, whichever is nearer a mark
                const int64_t s0 = snap(o0.start + d, ids), s1 = snap(o0.end() + d, ids);
                if (s0 != o0.start + d) d = s0 - o0.start;
                else if (s1 != o0.end() + d) d = s1 - o0.end();
                for (int g : grp) d = std::max(d, -clips_[size_t(g)].start);   // nothing before 0
                // up or down: the lane under the mouse, if it is the grabbed clip's kind
                int dt = 0;
                if (const Lane *l = laneAt(m.y))
                    if (l->audio == o0.audio) dt = l->track - dragLane_;
                for (int g : grp) {
                    const int nt = clips_[size_t(g)].track + dt;
                    if (nt < 0 || nt >= kMaxTracks) dt = 0;
                }
                for (int g : grp) {
                    clips_[size_t(g)].start += d;
                    clips_[size_t(g)].track += dt;
                }
                dragChanged_ = d != 0 || dt != 0;
            } else {
                // A TRIM, clamped for every clip of the group: not past its file's ends, not into the
                // neighbour on its lane, not shorter than v1's 0.05 s.
                int64_t lo = INT64_MIN / 4, hi = INT64_MAX / 4;
                for (int g : grp) {
                    const TClip &c = clips_[size_t(g)];
                    int64_t prevEnd = 0, nextStart = INT64_MAX / 4;
                    for (const TClip &k : clips_) {
                        if (k.audio != c.audio || k.track != c.track) continue;
                        if (std::find(ids.begin(), ids.end(), k.id) != ids.end()) continue;
                        if (k.end() <= c.start) prevEnd = std::max(prevEnd, k.end());
                        if (k.start >= c.end()) nextStart = std::min(nextStart, k.start);
                    }
                    if (drag_ == Drag::TrimIn) {
                        lo = std::max({lo, -c.src, prevEnd - c.start});
                        hi = std::min(hi, c.len - minLen);
                    } else {
                        lo = std::max(lo, minLen - c.len);
                        hi = std::min({hi, mediaLen(c.media) - (c.src + c.len), nextStart - c.end()});
                    }
                }
                int64_t d = drag_ == Drag::TrimIn ? snap(f, ids) - o0.start : snap(f + 1, ids) - o0.end();
                d = std::clamp(d, lo, std::max(lo, hi));
                for (int g : grp) {
                    TClip &c = clips_[size_t(g)];
                    if (drag_ == Drag::TrimIn) {
                        c.start += d;
                        c.src += d;
                        c.len -= d;
                    } else {
                        c.len += d;
                    }
                }
                const TClip &c = clips_[size_t(gi)];
                dragPreview_ = drag_ == Drag::TrimIn ? c.start : c.end() - 1;
                dragChanged_ = d != 0;
            }
        }
    } else if (drag_ != Drag::None && !testDrag()) {
        if (drag_ == Drag::Move || drag_ == Drag::TrimIn || drag_ == Drag::TrimOut) {
            if (!dragChanged_) {
                clips_ = dragOrig_;
                dropLastUndo();
            } else if (drag_ == Drag::Move) {
                // what the moved clips landed on is overwritten, as in Resolve
                const int gi = clipIndex(dragId_);
                std::vector<int> ids;
                for (int g : groupOf(gi)) ids.push_back(clips_[size_t(g)].id);
                for (int id : ids) {
                    const int k = clipIndex(id);
                    if (k < 0) continue;
                    const TClip c = clips_[size_t(k)];
                    clearRange(c.audio, c.track, c.start, c.end(), ids);
                }
            }
        }
        drag_ = Drag::None;
        dragId_ = -1;
        dragPreview_ = -1;
        dragOrig_.clear();
        seek(playhead_);
    }

    // the wheel zooms about the mouse
    if (hovered && io.MouseWheel != 0.0f) {
        const double fm = viewStart_ + double((m.x - lx0) / LW) * viewLen;
        zoom_ = std::clamp(zoom_ * std::pow(1.25, double(io.MouseWheel)), 1.0, std::max(1.0, fitLen_ / std::max(1.0, fps())));
        const double nl = fitLen_ / zoom_;
        viewStart_ = fm - double((m.x - lx0) / LW) * nl;
        viewStart_ = std::clamp(viewStart_, 0.0, std::max(0.0, fitLen_ - nl));
    }
    // the pointer says what a press would do
    if (hovered || ImGui::IsItemActive()) {
        int which = -1;
        const Hit h = drag_ == Drag::TrimIn || drag_ == Drag::TrimOut ? Hit::In
                      : drag_ == Drag::Move                           ? Hit::Body
                      : drag_ == Drag::Scrub                          ? Hit::None
                                                                      : hitTest(&which);
        ImGui::SetMouseCursor(h == Hit::In || h == Hit::Out ? ImGuiMouseCursor_ResizeEW
                              : h == Hit::Body             ? ImGuiMouseCursor_Hand
                                                           : ImGuiMouseCursor_TextInput);
    }
    const double viewLenNow = fitLen_ / zoom_;
    auto xOfNow = [&](double f) { return lx0 + float((f - viewStart_) / viewLenNow) * LW; };

    // -- the ruler -------------------------------------------------------
    dl->PushClipRect(ImVec2(lx0, ay0), ImVec2(lx1, ay1), true);
    {
        static const double steps[] = {1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800};
        const double pxPerSec = double(LW) / (viewLenNow / fps());
        double st = steps[0];
        const float labelW = ImGui::CalcTextSize("00:00").x + 14.0f * u;
        for (double s : steps) {
            st = s;
            if (s * pxPerSec >= labelW) break;
        }
        const double s0 = std::floor(viewStart_ / fps() / st) * st;
        for (double s = s0; s <= (viewStart_ + viewLenNow) / fps() + st; s += st) {
            const float x = std::floor(xOfNow(s * fps()));
            dl->AddLine(ImVec2(x, ay0 + rulerH_ * 0.55f), ImVec2(x, ay0 + rulerH_), lin(0x3a4558), std::max(1.0f, u));
            const std::string t = mmss(s);
            dl->AddText(ImVec2(x + 3.0f * u, ay0), lin(0x7f92ad), t.c_str());
            const float hx = std::floor(xOfNow((s + st * 0.5) * fps()));
            dl->AddLine(ImVec2(hx, ay0 + rulerH_ * 0.8f), ImVec2(hx, ay0 + rulerH_), lin(0x2a3342), std::max(1.0f, u));
        }
    }
    // -- the lanes' floors ---------------------------------------------
    for (const Lane &l : lanes) {
        const bool off = l.audio ? aMuted_[size_t(l.track)] : vHidden_[size_t(l.track)];
        dl->AddRectFilled(ImVec2(lx0, l.y0 + u), ImVec2(lx1, l.y1 - u), lin(l.audio ? 0x111712 : 0x14130f, off ? 0.5f : 1.0f));
    }
    // the boundary between pictures and sound
    if (const Lane *a1 = laneOf(true, 0))
        dl->AddLine(ImVec2(lx0, a1->y0), ImVec2(lx1, a1->y0), lin(0x3a4558), std::max(1.0f, u));

    // -- the clips ---------------------------------------------------------
    const float cr = 6.0f * u;
    auto drawClip = [&](size_t i) {
        const TClip &c = clips_[i];
        const Lane *l = laneOf(c.audio, c.track);
        if (!l) return;
        const float xa = xOfNow(double(c.start));
        const float xb = std::max(xa + 3.0f * u, xOfNow(double(c.end())));
        if (xb < lx0 || xa > lx1) return;
        const ImVec2 a(xa, l->y0 + 2.0f * u), b(xb, l->y1 - 2.0f * u);
        const bool sel = inSelection(int(i));
        const Media &md = *media_[size_t(c.media)];
        if (!c.audio) {
            gradientRect(dl, a, b, cr, lin(sel ? 0x8a6d2a : 0x6a5524), lin(sel ? 0x5e4a1c : 0x4a3b18));
            // THE FILMSTRIP: whole frames tiled along the timeline at one per lane-height of width, drawn only
            // where this clip is -- a tile keeps its place when a trim moves an edge
            if (!md.strip.empty() && md.w > 0 && md.h > 0) {
                const float tileW = std::max(4.0f * u, (b.y - a.y) * float(md.w) / float(md.h));
                const float base = xOfNow(0.0);
                dl->PushClipRect(ImVec2(std::max(a.x, lx0), a.y), ImVec2(std::min(b.x, lx1), b.y), true);
                const int first = int(std::floor((std::max(a.x, lx0) - base) / tileW));
                const int last = int(std::floor((std::min(b.x, lx1) - base) / tileW));
                for (int ti = first; ti <= last; ++ti) {
                    const float t0 = base + float(ti) * tileW, t1 = t0 + tileW;
                    const int64_t tf = std::clamp<int64_t>(int64_t(viewStart_ + double(((t0 + t1) * 0.5f - lx0) / LW) * viewLenNow),
                                                           c.start, c.end() - 1);
                    if (Falcor::Texture *tex = stripNearest(md, mediaFrame(c, tf)))
                        dl->AddImage(reinterpret_cast<ImTextureID>(tex), ImVec2(t0, a.y), ImVec2(t1, b.y));
                }
                dl->PopClipRect();
            }
        } else {
            gradientRect(dl, a, b, cr, lin(sel ? 0x3a7a58 : 0x2f5a46), lin(sel ? 0x285a3e : 0x21412f));
            // THE WAVEFORM: the loudest 10 ms under each column
            if (!md.peaks.empty()) {
                const float step = std::max(1.0f, 2.0f * u);
                const float mid = (a.y + b.y) * 0.5f, half = (b.y - a.y) * 0.5f - 2.0f * u;
                const double spf = 48000.0 / fps();   // samples a frame
                const ImU32 wc = lin(0x9ff0c0, 0.85f);
                for (float x = std::max(a.x, lx0); x < std::min(b.x, lx1); x += step) {
                    const double f0 = viewStart_ + double((x - lx0) / LW) * viewLenNow;
                    const double f1 = viewStart_ + double((x + step - lx0) / LW) * viewLenNow;
                    const double s0 = (double(c.src) + (f0 - double(c.start))) * spf;
                    const double s1 = (double(c.src) + (f1 - double(c.start))) * spf;
                    const int64_t b0 = std::max<int64_t>(0, int64_t(s0) / kPeakSamples);
                    const int64_t b1 = std::min<int64_t>(int64_t(md.peaks.size()), int64_t(s1) / kPeakSamples + 1);
                    int pk = 0;
                    for (int64_t k = b0; k < b1; ++k) pk = std::max(pk, int(md.peaks[size_t(k)]));
                    const float hh = std::max(0.5f * u, half * std::min(1.0f, float(pk) / 255.0f * c.volume));
                    dl->AddRectFilled(ImVec2(x, mid - hh), ImVec2(x + std::max(1.0f, step - 0.5f * u), mid + hh), wc);
                }
            }
        }
        // the file's name, top left
        if (b.x - a.x > 30.0f * u) {
            dl->PushClipRect(ImVec2(std::max(a.x, lx0), a.y), ImVec2(std::min(b.x, lx1) - 6.0f * u, b.y), true);
            const ImVec2 tp(std::max(a.x, lx0) + 7.0f * u, a.y + 2.0f * u);
            dl->AddText(ImVec2(tp.x + u, tp.y + u), lin(0x000000, 0.7f), md.name.c_str());
            dl->AddText(tp, lin(0xf4ecd8), md.name.c_str());
            dl->PopClipRect();
        }
        const bool off = c.audio ? aMuted_[size_t(c.track)] : vHidden_[size_t(c.track)];
        if (off) dl->AddRectFilled(a, b, lin(0x000000, 0.55f), cr);
        dl->AddRect(a, b, lin(sel ? kGoldLight : (c.audio ? 0x4f8a6a : 0x8a6f33)), cr, 0, std::max(1.0f, u));
        if (sel)
            dl->AddRect(ImVec2(a.x + u, a.y + u), ImVec2(b.x - u, b.y - u), lin(kGoldLight), std::max(0.0f, cr - u), 0,
                        std::max(1.0f, u));
        // .veHandle, both ends -- GOLD
        const float hw = std::min(handleW, (b.x - a.x) * 0.5f);
        dl->AddRectFilled(a, ImVec2(a.x + hw, b.y), lin(kGold, sel ? 0.95f : 0.6f), cr, ImDrawFlags_RoundCornersLeft);
        dl->AddRectFilled(ImVec2(b.x - hw, a.y), b, lin(kGold, sel ? 0.95f : 0.6f), cr, ImDrawFlags_RoundCornersRight);
    };
    for (size_t i = 0; i < clips_.size(); ++i)
        if (!inSelection(int(i))) drawClip(i);
    for (size_t i = 0; i < clips_.size(); ++i)   // the selection on top, so a moved clip is seen over what it covers
        if (inSelection(int(i))) drawClip(i);

    // a file on its way in
    if (!imports_.empty()) {
        const char *t = "adding...";
        dl->AddText(ImVec2(lx1 - ImGui::CalcTextSize(t).x - 6.0f * u, ay0), lin(kGoldLight), t);
    }

    // #vePlayhead: 2 px of GOLD with a glow, over everything, and a cap on the ruler
    const float px = std::floor(xOfNow(double(playhead_)));
    for (int k = 3; k >= 1; --k)
        dl->AddRectFilled(ImVec2(px - float(k) * 2.0f * u, ay0), ImVec2(px + 2.0f * u + float(k) * 2.0f * u, ay1),
                          lin(kGold, 0.10f), float(k) * 2.0f * u);
    dl->AddRectFilled(ImVec2(px, ay0), ImVec2(px + std::max(2.0f, 2.0f * u), ay1), lin(kGold));
    const float cw = 5.0f * u;
    dl->AddTriangleFilled(ImVec2(px + u - cw, ay0), ImVec2(px + u + cw, ay0), ImVec2(px + u, ay0 + cw * 1.3f), lin(kGold));
    dl->PopClipRect();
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

float VideoEditor::valuePill(const char *id, const char *fmt, float &v, float lo, float hi, float def,
                             float shown, ImVec2 pos, float h, float dt) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const float u = ImGui::GetFontSize() / 12.0f;
    char label[48];
    std::snprintf(label, sizeof(label), fmt, int(std::lround(shown)));
    char widest[48];
    std::snprintf(widest, sizeof(widest), fmt, 400);   // a steady width while the number changes
    const float w = ImGui::CalcTextSize(widest).x + 28.0f * u;
    ImGui::SetCursorScreenPos(pos);
    ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool hov = ImGui::IsItemHovered() || ImGui::IsItemActive();
    const ImGuiIO &io = ImGui::GetIO();
    const int tag = int(ImGui::GetID(id) | 2u);
    if (ImGui::IsItemActivated()) pushUndo(tag);
    if (ImGui::IsItemActive() && io.MouseDelta.x != 0.0f)
        v = std::clamp(v + io.MouseDelta.x * (hi - lo) / (300.0f * u), lo, hi);
    if (ImGui::IsItemHovered() && io.MouseWheel != 0.0f) {
        pushUndo(tag);
        v = std::clamp(v + io.MouseWheel * 0.05f * std::min(1.0f, hi - lo), lo, hi);
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        pushUndo();
        v = def;
    }
    if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);

    float &t = pillLiftRef(liftId(id));
    t += ((hov ? 1.0f : 0.0f) - t) * std::min(1.0f, dt / 0.05f);
    const float lift = t * 3.0f * u;
    const ImVec2 a(pos.x, pos.y - lift), b(pos.x + w, pos.y + h - lift);
    const float r = h * 0.5f;
    if (t > 0.01f) softShadow(dl, a, b, r, 6.0f * u, 14.0f * u, 0.5f * t);
    dl->AddRectFilled(a, b, lin(0x1a2331), r);
    // how far along: gold, under the label
    const float k = std::clamp((v - lo) / std::max(1e-6f, hi - lo), 0.0f, 1.0f);
    if (k > 0.0f) {
        dl->PushClipRect(a, ImVec2(a.x + (b.x - a.x) * k, b.y), true);
        dl->AddRectFilled(a, b, lin(kGoldDeep, 0.35f), r);
        dl->PopClipRect();
    }
    dl->AddRect(a, b, lin(hov ? kGoldDeep : 0x33405a), r, 0, std::max(1.0f, u));
    const ImVec2 ts = ImGui::CalcTextSize(label);
    dl->AddText(ImVec2(std::floor(a.x + (w - ts.x) * 0.5f), std::floor(a.y + (h - ts.y) * 0.5f)),
                lin(hov ? kGoldLight : 0xcfe0f4), label);
    return w;
}

// ===========================================================================
// export
// ===========================================================================

bool VideoEditor::fastExportOk() const {
    for (const TClip &c : clips_) {
        if (c.audio || vHidden_[size_t(c.track)]) continue;
        const Media &m = *media_[size_t(c.media)];
        if (m.w != take_.width || m.h != take_.height) return false;
        if (c.scale != 1.0f || c.x != 0.0f || c.y != 0.0f || c.opacity < 0.999f) return false;
    }
    return true;
}

void VideoEditor::startExport() {
    if (exp_.active || clips_.empty() || endFrame() <= 0 || !conv_ || !conv_->ready()) return;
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
    cfg.audioChannels = anySound() ? 2 : 0;
    cfg.audioRate = 48000;
    if (!exp_.writer.open(cfg)) {
        status_ = "the encoder refused " + std::to_string(w) + "x" + std::to_string(h);
        return;
    }
    const size_t bytes = nv12Bytes(w, h);
    exp_.nv12 = device_->createBuffer(
        bytes, Falcor::ResourceBindFlags::UnorderedAccess | Falcor::ResourceBindFlags::ShaderResource,
        Falcor::MemoryType::DeviceLocal);
    exp_.read = device_->createBuffer(bytes, Falcor::ResourceBindFlags::None, Falcor::MemoryType::ReadBack);
    exp_.fence = device_->createFence();
    exp_.w = w;
    exp_.h = h;
    exp_.frame = 0;
    // FROM THE FIRST CLIP (see ExportState::first): a timeline that starts late is not written as black up front
    exp_.first = endFrame();
    for (const TClip &c : clips_) exp_.first = std::min(exp_.first, c.start);
    exp_.first = std::max<int64_t>(0, exp_.first);
    exp_.total = endFrame() - exp_.first;
    exp_.path = path;
    exp_.t0 = std::chrono::steady_clock::now();
    exp_.active = true;
    status_.clear();
    closeExactReaders();
    static const bool kSlow = std::getenv("V2_EXPORT_SLOW") != nullptr;
    if (!kSlow && fastExportOk()) {
        exp_.fast = true;
        exp_.rds.resize(media_.size());
        exp_.th = std::thread([this] { runExportThread(); });
    }
}

// DECODE AND ENCODE SIDE BY SIDE (user 2026-11-13: "can you speed up the exporting in the video player?"). Measured on
// v2_edit_001 (3820x1990, 916 frames): 6.63 ms a frame decoding, 5.15 in the writer (its copy + the encoder), one after
// the other on one thread -- 11.0 s. Now this thread decodes into a ring of kRing pictures and a second one writes them
// (and the sound) in order: the slower of the two sets the pace, not their sum. V2_EXPORT_SERIAL=1 puts it back on one
// thread, to compare.
void VideoEditor::runExportThread() {
    const int w = exp_.w, h = exp_.h;
    const size_t bytes = nv12Bytes(w, h);
    std::vector<uint8_t> black(bytes);
    std::fill(black.begin(), black.begin() + size_t(w) * size_t(h), uint8_t(16));   // limited-range black
    std::fill(black.begin() + size_t(w) * size_t(h), black.end(), uint8_t(128));
    // V2_EXPORT_PROF=1 (a MEASURING switch): where a fast export's time goes -- decode, the writer, the sound
    static const bool kProf = std::getenv("V2_EXPORT_PROF") != nullptr;
    static const bool kSerial = std::getenv("V2_EXPORT_SERIAL") != nullptr;
    using clk = std::chrono::steady_clock;
    auto since = [](clk::time_point t) { return std::chrono::duration<double, std::milli>(clk::now() - t).count(); };
    const auto tStart = clk::now();

    // ONE OUTPUT FRAME'S ORDER: a decoded picture (in ring slot `buf`), the last picture again, or black
    enum Kind : uint8_t { kPicture, kRepeat, kBlack };
    struct Job { int64_t o; Kind kind; int buf; };
    constexpr int kRing = 4;   // (~11 MB each at 4K)
    std::vector<std::vector<uint8_t>> ring(kRing, std::vector<uint8_t>(bytes));
    std::vector<int> freeBufs;
    for (int i = 0; i < kRing; ++i) freeBufs.push_back(i);
    std::vector<Job> queue;   // (FIFO: read from qHead)
    size_t qHead = 0;
    bool decodeDone = false;
    std::mutex mx;
    std::condition_variable cvJob, cvFree;
    double msDec = 0, msEnc = 0, msAud = 0, msWait = 0;

    auto writeOne = [&](const Job &j) {
        const auto te = clk::now();
        if (j.kind == kPicture) exp_.writer.writeFrame(ring[size_t(j.buf)].data(), bytes, j.o);
        else if (j.kind == kRepeat && exp_.writer.hasLastFrame()) exp_.writer.repeatLast(j.o, 1);   // one picture doubled, never a frame short
        else exp_.writer.writeFrame(black.data(), bytes, j.o);   // a gap
        msEnc += since(te);
        const auto ta = clk::now();
        writeAudioFor(exp_.first + j.o, j.o);
        msAud += since(ta);
        exp_.frame = j.o + 1;
        exp_.progress.store(j.o + 1);
    };
    // THE WRITER: in order, as they come; each ring slot handed back once the writer has copied it
    std::thread writerTh;
    if (!kSerial) {
        writerTh = std::thread([&] {
            for (;;) {
                Job j;
                {
                    std::unique_lock<std::mutex> lk(mx);
                    cvJob.wait(lk, [&] { return qHead < queue.size() || decodeDone; });
                    if (qHead >= queue.size()) break;   // (done, and nothing left)
                    j = queue[qHead++];
                }
                if (!exp_.cancel.load()) writeOne(j);
                if (j.kind == kPicture) {
                    std::lock_guard<std::mutex> lk(mx);
                    freeBufs.push_back(j.buf);
                    cvFree.notify_one();
                }
            }
        });
    }
    auto post = [&](const Job &j) {
        if (kSerial) {
            writeOne(j);
            if (j.kind == kPicture) freeBufs.push_back(j.buf);
            return;
        }
        std::lock_guard<std::mutex> lk(mx);
        queue.push_back(j);
        cvJob.notify_one();
    };
    auto takeBuf = [&]() -> int {
        std::unique_lock<std::mutex> lk(mx);
        const auto tw = clk::now();
        cvFree.wait(lk, [&] { return !freeBufs.empty() || exp_.cancel.load(); });
        msWait += since(tw);
        if (freeBufs.empty()) return -1;
        const int b = freeBufs.back();
        freeBufs.pop_back();
        return b;
    };

    // THE DECODER: this thread
    int lastMedia = -1;
    int64_t lastFrame = -1;   // the file frame last decoded -- asked for again, it is the same picture again (see exRdFrame_)
    for (int64_t o = 0; o < exp_.total && !exp_.cancel.load(); ++o) {
        const int64_t f = exp_.first + o;   // (the timeline frame; o is the file's)
        const int ci = topVideo(f);
        if (ci < 0) {
            post(Job{o, kBlack, -1});
            continue;
        }
        const TClip &c = clips_[size_t(ci)];
        const int64_t mf = mediaFrame(c, f);
        auto &rd = exp_.rds[size_t(c.media)];
        if (!rd) {
            rd = std::make_unique<VideoReader>();
            rd->open(media_[size_t(c.media)]->path, /*nv12=*/true, /*hw=*/true);   // (the card's decoder -- hwDecodeManager)
            if (kProf) std::printf("v2: export prof -- %s decoded %s\n", baseName(media_[size_t(c.media)]->path).c_str(),
                                   rd->hardware() ? "on the card" : "in software");
        }
        if (c.media == lastMedia && mf == lastFrame) {
            post(Job{o, kRepeat, -1});
            continue;
        }
        const int b = takeBuf();
        if (b < 0) break;   // (cancelled)
        const auto tq = clk::now();
        const bool got = rd->isOpen() && rd->readFrameNV12(mf, ring[size_t(b)].data(), w, h);
        msDec += since(tq);
        if (got) {
            lastMedia = c.media;
            lastFrame = mf;
            post(Job{o, kPicture, b});
        } else {
            {
                std::lock_guard<std::mutex> lk(mx);
                freeBufs.push_back(b);
            }
            post(Job{o, kRepeat, -1});   // (no last picture yet: the writer makes it black)
        }
    }
    if (writerTh.joinable()) {
        {
            std::lock_guard<std::mutex> lk(mx);
            decodeDone = true;
        }
        cvJob.notify_all();
        writerTh.join();
    }
    if (kProf) {
        const double n = double(std::max<int64_t>(1, exp_.frame));
        std::printf("v2: export prof -- %lld frames in %.1f s (%s): decode %.2f ms/frame, writer %.2f, sound %.2f, decoder waited %.2f\n",
                    (long long)exp_.frame, since(tStart) / 1000.0, kSerial ? "one thread" : "two threads", msDec / n,
                    msEnc / n, msAud / n, msWait / n);
        std::fflush(stdout);
    }
    exp_.done = true;
}

void VideoEditor::stepExport(Falcor::RenderContext *ctx) {
    if (exp_.fast) {   // the thread does the work; this only notices it is done
        if (!exp_.done.load()) return;
        if (exp_.th.joinable()) exp_.th.join();
        finishExport();
        return;
    }
    const auto t0 = std::chrono::steady_clock::now();
    while (exp_.active && std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(kExportSliceMs)) {
        if (exp_.frame >= exp_.total) {
            finishExport();
            return;
        }
        // THE COMPOSITE, exactly: every layer's own frame decoded here, laid on the canvas, then the
        // recorder's own linear -> NV12 conversion of that canvas
        composeExact(ctx, exp_.first + exp_.frame);   // (the timeline's frame; exp_.frame is the file's)
        conv_->run(ctx, canvas_, take_.width, take_.height, exp_.nv12, exp_.w, exp_.h, /*srcIsSrgb*/ false);
        ctx->copyResource(exp_.read.get(), exp_.nv12.get());
        ctx->submit(false);
        const uint64_t v = ctx->signal(exp_.fence.get());
        exp_.fence->wait(v);
        const uint8_t *p = reinterpret_cast<const uint8_t *>(exp_.read->map());
        if (p) {
            exp_.writer.writeFrame(p, nv12Bytes(exp_.w, exp_.h), exp_.frame);
            exp_.read->unmap();
        }
        writeAudioFor(exp_.first + exp_.frame, exp_.frame);
        ++exp_.frame;
    }
}

void VideoEditor::finishExport() {
    const bool ok = exp_.writer.close();
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - exp_.t0).count();
    const std::string name = baseName(exp_.path);
    status_ = ok ? "saved " + name : "failed writing " + name;
    if (ok) lastSaved_ = exp_.path;
    int layers = 0;
    for (int t = 0; t < kMaxTracks; ++t)
        for (const TClip &c : clips_)
            if (!c.audio && c.track == t) {
                ++layers;
                break;
            }
    std::printf("v2: %s %s -- %lld frames at %dx%d, %d picture track%s%s, %s, in %.1f s\n",
                ok ? "exported" : "FAILED", exp_.path.c_str(), (long long)exp_.frame, exp_.w, exp_.h, layers,
                layers == 1 ? "" : "s", exp_.writer.hasAudio() ? " with sound" : "",
                exp_.fast ? "fast path" : "composited", secs);
    std::fflush(stdout);
    exp_.reset();
    closeExactReaders();
    // the export decoded into the tracks' own textures: the preview asks again
    for (auto &d : dec_)
        if (d) d->asked = -1, d->askedMedia = -1;
}

void VideoEditor::cancelExport() {
    if (!exp_.active) return;
    if (exp_.fast) {   // the thread lets go of the writer first
        exp_.cancel = true;
        if (exp_.th.joinable()) exp_.th.join();
    }
    exp_.writer.close();
    if (!exp_.path.empty()) std::remove(exp_.path.c_str());
    exp_.reset();
    closeExactReaders();
    for (auto &d : dec_)
        if (d) d->asked = -1, d->askedMedia = -1;
    status_ = "export cancelled";
}

void VideoEditor::doSnapshot(Falcor::RenderContext *ctx) {
    const int64_t f = dragPreview_ >= 0 ? dragPreview_ : playhead_;
    composeExact(ctx, f);
    closeExactReaders();
    const uint32_t w = uint32_t(take_.width), h = uint32_t(take_.height);
    if (!canvas_ || w == 0 || h == 0) return;
    // the canvas is linear float: a blit into an _Srgb target encodes it, which is the png's bytes
    if (!snapTex_ || snapTex_->getWidth() != w || snapTex_->getHeight() != h)
        snapTex_ = device_->createTexture2D(w, h, Falcor::ResourceFormat::RGBA8UnormSrgb, 1, 1, nullptr,
                                            Falcor::ResourceBindFlags::ShaderResource |
                                                Falcor::ResourceBindFlags::RenderTarget);
    ctx->blit(canvas_->getSRV(), snapTex_->getRTV());
    std::vector<uint8_t> raw = ctx->readTextureSubresource(snapTex_.get(), 0);
    const size_t row = size_t(w) * 4;
    if (raw.size() < row * h) return;
    const size_t pitch = raw.size() / h;   // tightly packed, or padded to the copy's row alignment
    std::vector<uint8_t> px(row * h);
    for (uint32_t y = 0; y < h; ++y) std::memcpy(px.data() + row * y, raw.data() + pitch * y, row);
    for (size_t i = 3; i < px.size(); i += 4) px[i] = 255;
    for (auto &d : dec_)
        if (d) d->asked = -1, d->askedMedia = -1;
    const std::string path = nameFor_ ? nameFor_("png") : std::string("v2_frame.png");
    try {
        Falcor::Bitmap::saveImage(path, w, h, Falcor::Bitmap::FileFormat::PngFile, Falcor::Bitmap::ExportFlags::None,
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
