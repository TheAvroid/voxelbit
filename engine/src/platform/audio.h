// ---------------------------------------------------------------------------
// audio.h -- the wood's own sound, and the first audio v2 has ever had.
//
// "There is no audio track: v2 has no audio" is what render/recorder.h says a
// few files over, and it was true until this. What is here is deliberately the
// SMALLEST thing that can be true instead: one looping stereo bed whose volume
// follows the canopy. No mixer, no 3-D panning, no event sounds, no voice
// pool. A second sound is the moment to grow those, and not before.
//
// THAT MOMENT CAME. The tools have voices now -- the axe in wood, the pick in
// stone, the bow's creak, whoosh and thud -- ported from the JS engine's
// ui/audio.js with its files, its levels, its pools and its shuffle bags (see
// Sfx below). What grew is exactly what had to: the engine and the mastering
// voice moved into AudioDevice so the bed and the one-shots share one device
// instead of opening two, and Sfx is the voice pool the note above said would
// arrive with the second sound. There is still no panning and no mixer -- the
// bow's impact fades with distance and that is the whole of the spatial model,
// which is what the engine this came from does too.
//
// ---------------------------------------------------------------------------
// WHY MEDIA FOUNDATION AND XAUDIO2, AND NO THIRD-PARTY DEPENDENCY
//
// Media Foundation is already the whole recorder (render/mfvideo.h) and is
// already linked, so its source reader decodes the mp3 for free: the same
// mfInit(), the same widen(), the same ComPtr. Bringing in minimp3 or dr_mp3
// to re-solve a problem the process is already carrying the code for is the
// kind of dependency that gets added because it is small rather than because
// it is needed.
//
// XAudio2 is the other half and costs one import library that ships with
// Windows -- xaudio2.lib in the SDK is the stub for the in-box XAudio2.9. It
// is what an infinitely looping buffer with a settable volume looks like when
// you do not write a mixer, and that is exactly the shape of this feature.
//
// ---------------------------------------------------------------------------
// THE WHOLE FILE IS DECODED INTO RAM AND NEVER STREAMED
//
// Five minutes of 48 kHz stereo 16-bit is 57 MB. That is a real number and it
// is worth being explicit that it was chosen and not overlooked: streaming it
// would need a feeder thread, a buffer queue, an underrun policy and a way to
// wake all of that at the loop seam -- machinery whose failure mode is a
// dropout in the one sound the engine makes. A resident buffer with
// XAUDIO2_LOOP_INFINITE has no seam logic at all: XAudio2 wraps it inside the
// mixer and the sound cannot stop. 57 MB against a renderer that reserves
// gigabytes of VRAM is not the constraint here.
//
// ---------------------------------------------------------------------------
// IT PLAYS FROM LOAD AND NEVER RESTARTS
//
// Start() is called once, at volume zero, and the volume is what moves. The
// obvious alternative -- start the voice on entering a wood, stop it on
// leaving -- restarts the bed from its first sample every time, so walking in
// and out of a clearing replays the same opening bird call over and over and
// the loop announces itself. Letting it run underneath silently costs one
// voice and makes the wood sound continuous, which is the point.
// ---------------------------------------------------------------------------
#pragma once

#include "player/dynamics.h"  // tameLoudPeaks
#include "platform/mfvideo.h"  // mfInit, widen, ComPtr -- and mfapi/mfidl/mfreadwrite

#include <xaudio2.h>
#include <x3daudio.h>   // the life's calls placed in the room -- see Sfx::playAt (in xaudio2.lib for 2.9)
#ifdef _MSC_VER
#include <xaudio2fx.h>  // the place's reverb -- see AudioDevice::setReverb (MSVC only: the g++ sound tests play dry)
#define V2_HAVE_REVERB 1
#endif

#include "platform/audiotap.h"
#include "platform/hush.h"   // SILENT UNTIL THE CLICK -- the window's hidden Arcade game

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <cstring>
#include <deque>
#include <filesystem>
#include <string>
#include <unordered_set>
#include <vector>

namespace vb {

// ---------------------------------------------------------------------------
// Decode any file Media Foundation can open into 48 kHz stereo 16-bit PCM.
//
// The reader is asked for PCM at a fixed rate and channel count rather than
// being asked what it has: MF inserts its own resampler and channel matrix to
// satisfy the request, which is one less thing for this file to implement and
// removes the possibility of the mastering voice being handed a format it
// then has to convert anyway.
// ---------------------------------------------------------------------------
inline bool decodeToPcm48Stereo(const std::string &path, std::vector<int16_t> *out,
                                bool optional = false) {
    out->clear();
    if (!mfInit()) return false;

    ComPtr<IMFSourceReader> rd;
    HRESULT hr = ::MFCreateSourceReaderFromURL(widen(path).c_str(), nullptr, &rd);
    if (FAILED(hr)) {
        // `optional` is for a cue that is EXPECTED to be absent -- the bow's
        // re-nock, whose file has not been in the tree of either engine since
        // 2026-08-07. An expected absence that prints an error code reads as a
        // fault and sends somebody looking for one.
        if (!optional)
            std::fprintf(stderr, "v2: cannot open audio %s (0x%08lx)\n", path.c_str(),
                         (unsigned long)hr);
        return false;
    }

    rd->SetStreamSelection((DWORD)MF_SOURCE_READER_ALL_STREAMS, FALSE);
    rd->SetStreamSelection((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);

    ComPtr<IMFMediaType> want;
    if (FAILED(::MFCreateMediaType(&want))) return false;
    want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
    want->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
    want->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
    want->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000);
    want->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
    hr = rd->SetCurrentMediaType((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr,
                                 want.Get());
    if (FAILED(hr)) {
        std::fprintf(stderr, "v2: %s is not decodable to 48k stereo PCM (0x%08lx)\n",
                     path.c_str(), (unsigned long)hr);
        return false;
    }

    for (;;) {
        DWORD flags = 0;
        ComPtr<IMFSample> sample;
        hr = rd->ReadSample((DWORD)MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags,
                            nullptr, &sample);
        if (FAILED(hr)) return false;
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) break;
        // A format change mid-file would silently corrupt the buffer from that
        // point on, so it is a hard stop rather than something to paper over.
        if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {
            std::fprintf(stderr, "v2: %s changes format mid-stream -- not loaded\n",
                         path.c_str());
            return false;
        }
        if (!sample) continue;  // a gap; MF hands back no sample and keeps going

        ComPtr<IMFMediaBuffer> buf;
        if (FAILED(sample->ConvertToContiguousBuffer(&buf))) return false;
        BYTE *p = nullptr;
        DWORD len = 0;
        if (FAILED(buf->Lock(&p, nullptr, &len))) return false;
        const size_t n = size_t(len) / sizeof(int16_t);
        const size_t at = out->size();
        out->resize(at + n);
        std::memcpy(out->data() + at, p, n * sizeof(int16_t));
        buf->Unlock();
    }

    // -----------------------------------------------------------------------
    // TRIM THE CODEC'S PADDING, AND NOTHING ELSE.
    //
    // An mp3 is encoded in 1152-sample frames, so a file that is not a whole
    // number of frames long is padded with silence at both ends -- typically
    // 576 samples of encoder delay in front and up to 1151 behind. MF reads
    // the LAME/Xing tag and usually strips it, but "usually" is a click every
    // five minutes when it does not, and the crossfaded loop this plays was
    // baked precisely so that there would be no seam to hear.
    //
    // BOUNDED AT 100 ms, which is why this cannot eat anything real: it is
    // three times the worst padding an mp3 frame can carry and far short of
    // the quietest passage in an ambience bed. The threshold is a hair above
    // zero rather than a noise gate -- padding decodes to silence or to the
    // dither around it, not to quiet content.
    // -----------------------------------------------------------------------
    const size_t frames = out->size() / 2;
    const size_t kMaxTrim = 4800;  // 100 ms at 48 kHz
    const int kPadFloor = 8;       // about -72 dBFS
    size_t head = 0, tail = 0;
    while (head < kMaxTrim && head < frames && std::abs(int((*out)[head * 2])) <= kPadFloor &&
           std::abs(int((*out)[head * 2 + 1])) <= kPadFloor)
        ++head;
    while (tail < kMaxTrim && head + tail < frames &&
           std::abs(int((*out)[(frames - 1 - tail) * 2])) <= kPadFloor &&
           std::abs(int((*out)[(frames - 1 - tail) * 2 + 1])) <= kPadFloor)
        ++tail;
    if (tail) out->erase(out->end() - ptrdiff_t(tail * 2), out->end());
    if (head) out->erase(out->begin(), out->begin() + ptrdiff_t(head * 2));

    return !out->empty();
}

// ---------------------------------------------------------------------------
// THE MUFFLE -- a low-pass on a source voice, for the ear going under water.
//
// (user 2026-09-30: "add an underwater sound".)
//
// ONE-POLE, AND THAT IS NOT A DETAIL. Every voice is created with
// XAUDIO2_VOICE_USEFILTER so the muffle can reach it, and a voice with that flag
// starts with XAudio2's DEFAULT filter: the state-variable low-pass at
// Frequency 1.0 -- which is not "off", it is a cutoff at sampleRate/6 = 8 kHz,
// and would dull every bird in the wood the moment the flag went on. A one-pole
// low-pass at coefficient 1.0 is y = x exactly. So a voice is set open the
// instant it is made, and "open" is that, never the default.
// ---------------------------------------------------------------------------
// -- THE BEDS STEP BACK FOR A LOUD MOMENT (user 2026-11-24, sound design #6 -- "dip the ambience slightly for gunshots,
//    falling trees and close animal calls so they hit harder") --------------------------------------------------------
// duckAmbience(0..1) at the moment: the most asked at once wins, and it eases back over ~1.2 s (app_frame). The app scales
// the ambience bus by gAmbDuckF = 1 - 0.55 x the duck (up to -7 dB) -- applyVolumes. V2_NO_DUCK=1: never
inline float gAmbDuck = 0.0f, gAmbDuckF = 1.0f;
inline void duckAmbience(float amount) {
    if (amount > gAmbDuck) gAmbDuck = amount > 1.0f ? 1.0f : amount;
}

inline void setVoiceMuffle(IXAudio2SourceVoice *v, float hz) {
    if (!v) return;
    // Spelled out rather than named: MinGW's xaudio2.h (the g++ sound tests)
    // predates the one-pole types. 4 is LowPassOnePoleFilter in the Windows
    // SDK's XAUDIO2_FILTER_TYPE, and the coefficient is its own
    // XAudio2CutoffFrequencyToOnePoleCoefficient: 1 - (1 - 2 f / sr)^2.
    XAUDIO2_FILTER_PARAMETERS f{};
    f.Type = XAUDIO2_FILTER_TYPE(4);
    const float k = 1.0f - 2.0f * hz / 48000.0f;
    f.Frequency = (hz <= 0.0f || hz >= 20000.0f) ? 1.0f : 1.0f - k * k;
    f.OneOverQ = 1.0f;   // no effect on a one-pole; set so the struct is whole
    v->SetFilterParameters(&f);
}

// ---------------------------------------------------------------------------
// AudioDevice -- one XAudio2 engine and one mastering voice, shared.
//
// ONE DEVICE FOR THE WHOLE PROCESS, and the reason is not tidiness. A mastering
// voice is an endpoint stream: open two and the process appears twice in the
// system mixer, is ducked twice by anything that ducks, and has two independent
// master volumes for what the player hears as one game. The bed and the tools
// belong to the same game, so they belong to the same device.
//
// It owns nothing else. A source voice is created FROM the engine but destroyed
// by whoever made it, which is why Ambience and Sfx each still tear down their
// own -- see the ordering note on Ambience::stop.
//
// Never fatal, exactly as everything else in this file: a machine with no audio
// endpoint gets a line on stderr and a silent wood.
// ---------------------------------------------------------------------------
class AudioDevice {
  public:
    AudioDevice() = default;
    ~AudioDevice() { close(); }
    AudioDevice(const AudioDevice &) = delete;
    AudioDevice &operator=(const AudioDevice &) = delete;

    bool open() {
        if (ready()) return true;
        HRESULT hr = ::XAudio2Create(&xa_, 0, XAUDIO2_DEFAULT_PROCESSOR);
        if (FAILED(hr)) {
            std::fprintf(stderr, "v2: XAudio2Create failed (0x%08lx) -- no sound\n",
                         (unsigned long)hr);
            return false;
        }
        hr = xa_->CreateMasteringVoice(&master_);
        if (FAILED(hr)) {
            std::fprintf(stderr, "v2: no audio endpoint (0x%08lx) -- no sound\n",
                         (unsigned long)hr);
            close();
            return false;
        }
        // SILENT UNTIL THE CLICK (platform/hush.h): the voxelbit window's hidden Arcade game -- the master at 0 until then
        v2::hush::setMaster(master_);
        if (v2::hush::on()) std::printf("  audio    hushed until the voxelbit window's Arcade click\n");

        // -- THE RECORDER'S TAP, ON THE MASTER --------------------------------
        //
        // Attached here rather than when a take starts, because putting an
        // effect on a voice takes a lock inside XAudio2 and doing that on the
        // frame somebody presses R is a click in the take's first moment. It is
        // in the chain for the whole session and does nothing at all until
        // armed -- one relaxed atomic load per buffer, which is free.
        //
        // A FAILED CHAIN IS NOT FATAL. The game still makes sound; the recorder
        // just has nothing to keep, and says so once rather than every take.
        XAUDIO2_VOICE_DETAILS det{};
        master_->GetVoiceDetails(&det);
        ring_.reset(int(det.InputChannels), int(det.InputSampleRate));
        streamRing_.reset(int(det.InputChannels), int(det.InputSampleRate));
        // -- WHERE THE SPEAKERS ARE (user 2026-09-30: "make it surround sound
        //    ... directional based on where the life is actually at") -------
        // X3DAudio, from the speaker layout the endpoint reports: stereo pans
        // left-right, a 5.1 / 7.1 setup puts a call behind you behind you.
        outCh_ = int(det.InputChannels);
        DWORD mask = 0;
        if (SUCCEEDED(master_->GetChannelMask(&mask)) && mask != 0 &&
            SUCCEEDED(X3DAudioInitialize(mask, X3DAUDIO_SPEED_OF_SOUND, x3d_)))
            x3dOk_ = true;
        std::printf("  audio    %d output channel(s), mask 0x%lx%s\n", outCh_, (unsigned long)mask,
                    x3dOk_ ? " -- positional sound on" : " -- positional sound OFF");
        tap_ = new AudioTap(&ring_, &streamRing_);
        XAUDIO2_EFFECT_DESCRIPTOR fx{};
        fx.pEffect = static_cast<IXAPO *>(tap_);
        fx.InitialState = TRUE;
        fx.OutputChannels = det.InputChannels;
        XAUDIO2_EFFECT_CHAIN chain{};
        chain.EffectCount = 1;
        chain.pEffectDescriptors = &fx;
        if (FAILED(master_->SetEffectChain(&chain))) {
            std::fprintf(stderr, "v2: audio tap unavailable -- recordings will be silent\n");
            delete tap_;
            tap_ = nullptr;
        }
        // -- THE PLACE'S OWN SPACE (user 2026-11-24, sound design #1 -- "a meadow dry, a bit of echo under the trees,
        //    long echoes in canyons and caves") --------------------------------------------------------------------------
        // One reverb, a stereo submix every effect voice sends a little into (Sfx: the life's calls, the tools, the
        // guns); setReverb picks its preset by the place, setReverbSend how much goes in. A device without it plays dry.
        // V2_NO_REVERB=1: none
#ifdef V2_HAVE_REVERB
        if (!std::getenv("V2_NO_REVERB")) {
            IUnknown *apo = nullptr;
            if (SUCCEEDED(XAudio2CreateReverb(&apo))) {
                XAUDIO2_EFFECT_DESCRIPTOR rd{};
                rd.pEffect = apo;
                rd.InitialState = TRUE;
                rd.OutputChannels = 2;
                XAUDIO2_EFFECT_CHAIN rc{};
                rc.EffectCount = 1;
                rc.pEffectDescriptors = &rd;
                if (FAILED(xa_->CreateSubmixVoice(&rev_, 2, det.InputSampleRate, 0, 0, nullptr, &rc))) rev_ = nullptr;
                apo->Release();
            }
            if (rev_) setReverb(0, true);
            std::printf("  audio    the place's reverb %s\n", rev_ ? "on (a stereo submix every effect sends into)" : "UNAVAILABLE -- dry");
        }
#endif
        return true;
    }

    // THE REVERB'S PRESET BY PLACE: 0 open ground, 1 a wood, 2 a canyon or the mountains' walls, 3 a cave, 4 a room
    // (indoors). Changed only when the place does (a parameter swap on the running effect)
    void setReverb(int place, bool force = false) {
#ifdef V2_HAVE_REVERB
        if (!rev_ || (place == revPlace_ && !force)) return;
        revPlace_ = place;
        static const XAUDIO2FX_REVERB_I3DL2_PARAMETERS kP[5] = {XAUDIO2FX_I3DL2_PRESET_PLAIN, XAUDIO2FX_I3DL2_PRESET_FOREST,
                                                                 XAUDIO2FX_I3DL2_PRESET_MOUNTAINS, XAUDIO2FX_I3DL2_PRESET_CAVE,
                                                                 XAUDIO2FX_I3DL2_PRESET_ROOM};
        XAUDIO2FX_REVERB_PARAMETERS native{};
        ReverbConvertI3DL2ToNative(&kP[place < 0 ? 0 : place > 4 ? 4 : place], &native);
        native.WetDryMix = 100.0f;   // (the submix is all wet: the dry is each voice's own path to the master)
        rev_->SetEffectParameters(0, &native, sizeof(native));
#else
        (void)place, (void)force;
#endif
    }
    // how much of each effect goes into it, 0..1 -- the place's (app_frame), read by Sfx at every play
    void setReverbSend(float s) { revSend_ = s < 0.0f ? 0.0f : s > 1.0f ? 1.0f : s; }
    float reverbSend() const { return revSend_; }
    IXAudio2SubmixVoice *reverb() const { return rev_; }
    IXAudio2MasteringVoice *masterVoice() const { return master_; }

    // What the mastering voice is playing, for the recorder. Null when the tap
    // could not be attached.
    AudioRing *ring() { return tap_ ? &ring_ : nullptr; }
    void armTap(bool on) {
        if (tap_) tap_->arm(on);
    }
    // ...and the live stream's own (platform/streamer.h)
    AudioRing *streamRing() { return tap_ ? &streamRing_ : nullptr; }
    void armStreamTap(bool on) {
        if (tap_) tap_->arm2(on);
    }

    IXAudio2 *engine() const { return xa_.Get(); }
    bool ready() const { return xa_ && master_; }
    // the positional half -- see Sfx::playAt
    bool spatial() const { return x3dOk_; }
    const X3DAUDIO_HANDLE &x3d() const { return x3d_; }
    int outChannels() const { return outCh_; }

    // Called after every voice made from this engine is already destroyed --
    // see the note on Ambience::stop for why that order is not optional.
    void close() {
        if (rev_) {   // (before the master it sends into)
            rev_->DestroyVoice();
            rev_ = nullptr;
        }
        if (master_) {
            // THE CHAIN COMES OFF BEFORE THE VOICE GOES, and the tap after
            // both: XAudio2 holds a reference to the effect while it is in a
            // chain, so deleting it first would leave the voice pointing at
            // freed memory for as long as it takes to destroy.
            if (tap_) master_->SetEffectChain(nullptr);
            v2::hush::setMaster(nullptr);   // (not given its volume back once gone)
            master_->DestroyVoice();
            master_ = nullptr;
        }
        xa_.Reset();
        delete tap_;
        tap_ = nullptr;
    }

  private:
    ComPtr<IXAudio2> xa_;
    IXAudio2MasteringVoice *master_ = nullptr;  // owned by xa_, destroyed by hand
    IXAudio2SubmixVoice *rev_ = nullptr;         // the place's reverb (setReverb), sent into by every Sfx voice
    int revPlace_ = -1;
    float revSend_ = 0.15f;
    AudioTap *tap_ = nullptr;                   // ...and this one is ours
    AudioRing ring_;
    AudioRing streamRing_;
    X3DAUDIO_HANDLE x3d_{};
    bool x3dOk_ = false;
    int outCh_ = 2;
};

// ---------------------------------------------------------------------------
// Sfx -- the one-shots, ported from the JS engine's ui/audio.js.
//
// Same files, same levels, same pool depths, same shuffle bags. What changes is
// only the machinery underneath: that engine has an HTMLAudioElement per voice
// and replays one with `currentTime = 0; play()`; here a voice is an XAudio2
// source voice and a replay is stop, flush, resubmit, start. The behaviour the
// player hears is meant to be identical, so where a number appears below it is
// that engine's number and is named as such.
//
// ---------------------------------------------------------------------------
// WHY THERE ARE SEVERAL VOICES PER CUE
//
// Straight out of that engine's note, and it is the whole reason `sndPool` and
// the two-element take arrays exist there: A VOICE CANNOT OVERLAP ITSELF.
// Restarting one that is still sounding cuts its own tail off. A held swing
// repeats every 570 ms against takes that run ~550, and arrows land in twos and
// threes -- so a cue is a small ring of voices and each play takes the next.
//
// ---------------------------------------------------------------------------
// AND WHY THE TAKES ARE DRAWN FROM A BAG
//
// Also that engine's, and its reasoning is worth keeping because the bug is one
// you can hear and not see. Picking a take at random is uniform, and uniform is
// NOT what "varied" sounds like: an independent draw repeats itself one time in
// n, so five wood takes say the same thing twice in a row on a fifth of swings,
// and a held chop repeats every 570 ms. A bag -- shuffle a permutation, hand
// them out one at a time, reshuffle when spent -- means every take is heard
// once before any is heard twice. The seam matters too: a fresh shuffle can
// open on the take the last one closed with, so a new bag whose first entry
// matches the last played swaps it to the end. One compare per reshuffle.
// ---------------------------------------------------------------------------
class Sfx {
  public:
    // The JS engine's SND_GAIN: a master loudness trim over every registered
    // sound. Its clamp is here too -- that engine needs it because an
    // HTMLAudioElement volume past 1 throws, and this one keeps it because the
    // levels below were tuned against a mix that had it.
    static constexpr float kSndGain = 1.25f;

    // The SFX bus, which is that engine's sfxVol. One number rather than its
    // four sliders: v2 has an ambience gain already and this is the second.
    float gain = 1.0f;

    Sfx() = default;
    ~Sfx() { close(); }
    Sfx(const Sfx &) = delete;
    Sfx &operator=(const Sfx &) = delete;

    bool open(AudioDevice &dev) {
        xa_ = dev.ready() ? dev.engine() : nullptr;
        dev_ = dev.ready() ? &dev : nullptr;
        return xa_ != nullptr;
    }

    // -- WHERE THE LISTENER IS, for playAt: the eye, and which way it faces --
    // WHAT IS IN THE WAY between the listener and a call, 0 open .. 1 shut off -- set by the app (a ridge, the cabin's
    // walls); asked by updateLive. Unset: nothing ever is
    std::function<float(const float *from, const float *to)> occluder;

    void setListener(const float pos[3], const float front[3]) {
        for (int k = 0; k < 3; ++k) lPos_[k] = pos[k], lFront_[k] = front[k];
        haveListener_ = true;
    }

    // -- A SOUND FROM SOMEWHERE (user 2026-09-30: "make it surround sound. make
    //    the sound directional based on where the life is actually at") --------
    // play(), placed: X3DAudio turns where the sound is, against where the
    // listener is and faces, into this voice's speaker mix -- a call off to the
    // left is in the left speaker, one behind you in the rear pair on 5.1 or
    // 7.1. The level is still the caller's (`g`, its own distance falloff), so
    // X3DAudio's distance curve is switched off with a huge scaler. The two
    // channels of the take are both put AT the source, a point, and the mix
    // is trimmed by 1/sqrt2 for the sum. Within kNearM it fades back toward
    // the plain stereo mix, so a bird on your shoulder does not snap from ear
    // to ear.
    //
    // -- ...AND LOUDER OR QUIETER AS THE DISTANCE CHANGES (user 2026-10-01:
    //    "make the sound louder or quiter depending on the distance of the
    //    life from the player") ----------------------------------------------
    // With `rangeM` > 0 the level is no longer fixed when the call starts: the
    // voice goes on a live list and updateLive() re-levels and re-pans it every
    // frame from where the listener is NOW -- (1 - d/rangeM)^2 above `floor`,
    // the curve the calls were already tuned to -- so walking toward a howl
    // brings it up and a call behind you swings round as you turn. moveLive()
    // lets the caller carry the source with the animal. Returns a handle for
    // that, or 0 when nothing is tracked.
    int playAt(int cue, float g, const float at[3], float rangeM = 0.0f, float floor = 0.0f) {
        if (rangeM > 0.0f) {
            const float d = distTo(at);
            IXAudio2SourceVoice *v = start(cue, g * falloff(d, rangeM, floor));
            if (!v) return 0;
            air(v, d);
            revTo(v, d);
            Live l;
            l.v = v;
            l.cue = cue;
            l.g = g;
            l.rangeM = rangeM;
            l.floor = floor;
            for (int k = 0; k < 3; ++k) l.at[k] = at[k];
            l.id = ++liveNext_;
            const bool spatial = dev_ && dev_->spatial() && haveListener_;
            if (spatial) {
                place(v, at);
            } else if (placed_.erase(v) && dev_) {
                restoreMix(v);
            }
            live_.push_back(l);
            v->Start(0);
            return l.id;
        }
        if (!dev_ || !dev_->spatial() || !haveListener_) {
            play(cue, g);
            return 0;
        }
        IXAudio2SourceVoice *v = start(cue, g);
        if (!v) return 0;
        place(v, at);
        air(v, distTo(at));
        revTo(v, distTo(at));
        v->Start(0);
        return 0;
    }
    // A tracked call's source has moved -- the animal walked on.
    void moveLive(int id, const float at[3]) {
        for (Live &l : live_)
            if (l.id == id)
                for (int k = 0; k < 3; ++k) l.at[k] = at[k];
    }
    // Fade a tracked call out over kLiveFadeSteps updates and stop it -- its
    // source is gone (see LifeVoices: the animal that made it died).
    void stopLive(int id) {
        for (Live &l : live_)
            if (l.id == id && l.fade < 0) l.fade = kLiveFadeSteps;
    }
    bool liveAlive(int id) const {
        for (const Live &l : live_)
            if (l.id == id) return true;
        return false;
    }
    // Once a frame, after setListener: every tracked call still playing gets
    // the level and the direction of where it is from where you are now.
    void updateLive() {
        for (size_t i = 0; i < live_.size();) {
            Live &l = live_[i];
            XAUDIO2_VOICE_STATE st{};
            l.v->GetState(&st, XAUDIO2_VOICE_NOSAMPLESPLAYED);
            if (st.BuffersQueued == 0) {   // finished
                live_[i] = live_.back();
                live_.pop_back();
                continue;
            }
            float lv = level(l.cue, l.g * falloff(distTo(l.at), l.rangeM, l.floor));
            if (l.fade >= 0) {   // stopLive: down to silence, then stopped and dropped
                if (l.fade == 0) {
                    l.v->Stop(0);
                    l.v->FlushSourceBuffers();
                    live_[i] = live_.back();
                    live_.pop_back();
                    continue;
                }
                lv *= float(l.fade) / float(kLiveFadeSteps + 1);
                --l.fade;
            }
            // -- HEARD THROUGH WHAT IS IN THE WAY (user 2026-11-24, sound design #8 -- "calls behind a ridge or the cabin
            //    walls sound muffled"): the app's occluder (0 open .. 1 shut off) asked every 15th update for each call, its
            //    answer eased in -- half the level and the highs gone at 1. V2_NO_OCCLUDE=1: never
            if (occluder) {
                if (l.occN++ % 15 == 0) l.occWant = occluder(lPos_, l.at);
                l.occ += (l.occWant - l.occ) * 0.15f;
                lv *= 1.0f - 0.5f * l.occ;
            }
            l.v->SetVolume(lv);
            air(l.v, distTo(l.at), l.occ);
            revTo(l.v, distTo(l.at));
            if (dev_ && dev_->spatial() && haveListener_) place(l.v, l.at);
            ++i;
        }
    }
  private:
    struct Live {
        IXAudio2SourceVoice *v = nullptr;
        int cue = -1, id = 0;
        float g = 1.0f, rangeM = 0.0f, floor = 0.0f;
        float at[3] = {0, 0, 0};
        int fade = -1;   // updates left of a stopLive fade; -1 = playing on
        float occ = 0.0f, occWant = 0.0f;   // how shut off it is (the occluder's), eased; and the last answer
        int occN = 0;
    };
    static constexpr int kLiveFadeSteps = 8;   // ~0.13 s at 60 fps
    std::vector<Live> live_;
    int liveNext_ = 0;
    float distTo(const float at[3]) const {
        if (!haveListener_) return 0.0f;
        const float dx = at[0] - lPos_[0], dy = at[1] - lPos_[1], dz = at[2] - lPos_[2];
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    static float falloff(float d, float rangeM, float floor) {
        if (rangeM <= 0.0f) return 1.0f;
        float f = 1.0f - d / rangeM;
        f = f < 0.0f ? 0.0f : f;
        return floor + (1.0f - floor) * f * f;
    }
    // -- THE AIR BETWEEN (user 2026-11-24: "it sounds like the duck is right in front of me, but its at a distance") --
    // Distance took only the level down, so a far call kept every bit of its treble and a quiet quack sounded like a
    // near one. Air and the leaves between take the highs first: a one-pole low-pass falling with distance, open up
    // close -- ~16 kHz at 10 m, 11 at 25, 7 at 50, 4.4 at 100, 2.4 at 200 -- under the water's muffle when that is
    // lower. Every placed call (life, the felled trees' cracks), set with its level every frame. V2_NO_AIR=1: off.
    static float airHz(float d) { return 22000.0f / (1.0f + d / 25.0f); }
    void air(IXAudio2SourceVoice *v, float d, float occ = 0.0f) {
        static const bool kOff = std::getenv("V2_NO_AIR") != nullptr;
        if (kOff || !haveListener_) return;
        float hz = airHz(d);
        if (occ > 0.0f) hz += (std::fmin(hz, 900.0f) - hz) * occ;   // (shut off: down to ~900 Hz -- updateLive's occluder)
        if (muffleHz_ > 0.0f && muffleHz_ < hz) hz = muffleHz_;
        setVoiceMuffle(v, hz >= 19000.0f ? 0.0f : hz);
    }
    // The speaker mix for a source at `at` -- see the note over playAt.
    void place(IXAudio2SourceVoice *v, const float at[3]) {
        const int out = dev_->outChannels();
        X3DAUDIO_LISTENER L{};
        L.OrientFront = {lFront_[0], lFront_[1], lFront_[2]};
        L.OrientTop = {0.0f, 1.0f, 0.0f};
        L.Position = {lPos_[0], lPos_[1], lPos_[2]};
        // X3DAudio is LEFT-handed: +x right, +y up, +z ahead. Our world is
        // right-handed with the same y, so a source on the right would come out
        // on the left: mirror z for both (the listener's front with it).
        L.OrientFront.z = -L.OrientFront.z;
        L.Position.z = -L.Position.z;
        X3DAUDIO_EMITTER E{};
        float az[2] = {0.0f, 0.0f};
        E.ChannelCount = 2;
        E.ChannelRadius = 0.0f;
        E.pChannelAzimuths = az;
        E.Position = {at[0], at[1], -at[2]};
        E.OrientFront = {0.0f, 0.0f, 1.0f};
        E.OrientTop = {0.0f, 1.0f, 0.0f};
        E.CurveDistanceScaler = 1.0e6f;   // the caller owns the distance falloff
        E.InnerRadius = kNearM;
        E.InnerRadiusAngle = X3DAUDIO_PI / 4.0f;
        float mtx[2 * 8] = {};
        X3DAUDIO_DSP_SETTINGS dsp{};
        dsp.SrcChannelCount = 2;
        dsp.DstChannelCount = UINT32(out > 8 ? 8 : out);
        dsp.pMatrixCoefficients = mtx;
        X3DAudioCalculate(dev_->x3d(), &L, &E, X3DAUDIO_CALCULATE_MATRIX, &dsp);
        for (UINT32 k = 0; k < 2 * dsp.DstChannelCount; ++k) mtx[k] *= 0.7071f;
        v->SetOutputMatrix(dev_->masterVoice(), 2, dsp.DstChannelCount, mtx);
        placed_.insert(v);
    }

  public:
    bool ready() const { return xa_ != nullptr; }

    // -----------------------------------------------------------------------
    // One cue: a file, the level it plays at, and how many voices it needs.
    //
    // Returns a handle, or -1. A MISSING FILE IS NOT AN ERROR and must not be
    // treated as one -- the JS engine's bow reload is exactly this case: the
    // file was removed from the tree while the rest of the bow was being wired
    // and its play() has been rejected-and-caught ever since, so the re-nock is
    // silent and nothing else changes. Drop the file back in and it speaks
    // again with no code change. -1 plays nothing, quietly.
    // -----------------------------------------------------------------------
    int load(const std::string &path, float base, int voices, bool optional = false) {
        if (!xa_) return -1;
        std::vector<int16_t> pcm;
        if (!decodeToPcm48Stereo(path, &pcm, optional) || pcm.empty()) return -1;

        cues_.emplace_back();
        Cue &c = cues_.back();
        c.pcm = std::move(pcm);
        c.base = base;
        c.path = path;   // (for reloadChanged)
        {
            std::error_code ec;
            c.mtime = std::filesystem::last_write_time(path, ec);
        }

        WAVEFORMATEX wfx{};
        wfx.wFormatTag = WAVE_FORMAT_PCM;
        wfx.nChannels = 2;
        wfx.nSamplesPerSec = 48000;
        wfx.wBitsPerSample = 16;
        wfx.nBlockAlign = WORD(wfx.nChannels * wfx.wBitsPerSample / 8);
        wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;
        for (int i = 0; i < (voices < 1 ? 1 : voices); ++i) {
            IXAudio2SourceVoice *v = nullptr;
            // (TWO WAYS OUT when the place has a reverb: the master, and the reverb's submix -- AudioDevice::setReverb)
            XAUDIO2_SEND_DESCRIPTOR sd[2] = {};
            XAUDIO2_VOICE_SENDS vs{};
            if (dev_ && dev_->reverb()) {
                sd[0].pOutputVoice = dev_->masterVoice();
                sd[1].pOutputVoice = dev_->reverb();
                vs.SendCount = 2;
                vs.pSends = sd;
            }
            if (FAILED(xa_->CreateSourceVoice(&v, &wfx, XAUDIO2_VOICE_USEFILTER, XAUDIO2_DEFAULT_FREQ_RATIO, nullptr,
                                              vs.SendCount ? &vs : nullptr)) &&
                (!vs.SendCount || FAILED(xa_->CreateSourceVoice(&v, &wfx, XAUDIO2_VOICE_USEFILTER))))   // (dry, if two ways out fail)
                break;
            setVoiceMuffle(v, muffleHz_);   // open unless already under -- see setVoiceMuffle
            revTo(v, 0.0f);
            c.voices.push_back(v);
        }
        if (c.voices.empty()) {
            cues_.pop_back();
            return -1;
        }
        return int(cues_.size()) - 1;
    }

    // -----------------------------------------------------------------------
    // Fire one. `g` is the per-play gain the JS engine passes to sndLevel --
    // the bow's distance fade is the only user of it here.
    //
    // STOP, FLUSH, SUBMIT, START, in that order and all four every time. The
    // flush is the one that is easy to leave out and it is what makes this a
    // replay rather than a queue: without it a second play appends a buffer and
    // the cue stutters through both.
    // -----------------------------------------------------------------------
    void play(int cue, float g = 1.0f) {
        IXAudio2SourceVoice *v = start(cue, g);
        if (!v) return;
        // A VOICE LAST USED BY playAt still carries that direction: put it back
        // on the plain mix before a sound meant to be everywhere uses it
        if (placed_.erase(v) && dev_) restoreMix(v);
        v->Start(0);
    }

    void stop(int cue) {
        if (cue < 0 || cue >= int(cues_.size())) return;
        for (IXAudio2SourceVoice *v : cues_[size_t(cue)].voices) {
            v->Stop(0);
            v->FlushSourceBuffers();
        }
    }

    // The muffle on every voice of every cue (0 = open). Cached: a call per
    // frame that changes nothing costs nothing.
    void setMuffle(float hz) {
        if (hz == muffleHz_) return;
        muffleHz_ = hz;
        for (Cue &c : cues_)
            for (IXAudio2SourceVoice *v : c.voices) setVoiceMuffle(v, hz);
    }

    // Every voice, before the device closes. See Ambience::stop.
    void close() {
        live_.clear();
        for (Cue &c : cues_) {
            for (IXAudio2SourceVoice *v : c.voices) {
                v->Stop(0);
                v->DestroyVoice();
            }
            c.voices.clear();
        }
        cues_.clear();
        xa_ = nullptr;
    }

  private:
    // A deque and not a vector: a voice holds a pointer INTO Cue::pcm for as
    // long as it may play, and a deque never moves an element that is already
    // in it. A vector would be safe today -- it moves rather than copies, and a
    // moved vector keeps its heap -- but it is safe by an argument, and this is
    // safe by construction.
    struct Cue {
        std::vector<int16_t> pcm;
        std::vector<IXAudio2SourceVoice *> voices;
        size_t next = 0;
        float base = 1.0f;
        std::string path;                        // the file it came from -- reloadChanged
        std::filesystem::file_time_type mtime{};  // ...and when that was written
    };
    // A SOUND FILE SAVED OVER, PLAYED AS SAVED (user 2026-11-20: "if I want to add or edit a sound make sure it compiles
    // under blink"): every cue whose file is newer than its load is decoded again -- its voices stopped first (a voice
    // still playing the old take holds a pointer into it). The cue keeps its id, so whoever plays it plays the new one.
    // Returns how many were reloaded.
  public:
    int reloadChanged() {
        int n = 0;
        for (Cue &c : cues_) {
            if (c.path.empty()) continue;
            std::error_code ec;
            const auto t = std::filesystem::last_write_time(c.path, ec);
            if (ec || t <= c.mtime) continue;
            std::vector<int16_t> pcm;
            if (!decodeToPcm48Stereo(c.path, &pcm, /*optional=*/true) || pcm.empty()) continue;   // (mid-write: next time)
            for (IXAudio2SourceVoice *v : c.voices) {
                v->Stop(0);
                v->FlushSourceBuffers();
            }
            c.pcm = std::move(pcm);
            c.mtime = t;
            ++n;
        }
        return n;
    }
    bool hasPath(const std::string &p) const {
        for (const Cue &c : cues_)
            if (c.path == p) return true;
        return false;
    }

  private:
    // The next voice of a cue, its take queued and its level set -- not
    // started, so the caller can set the mix first.
    IXAudio2SourceVoice *start(int cue, float g) {
        if (cue < 0 || cue >= int(cues_.size())) return nullptr;
        Cue &c = cues_[size_t(cue)];
        IXAudio2SourceVoice *v = c.voices[c.next++ % c.voices.size()];
        // A VOICE STILL ON THE LIVE LIST is being taken for a new sound: it
        // stops being the old call's, or updateLive would re-level it as that.
        for (size_t i = 0; i < live_.size(); ++i)
            if (live_[i].v == v) {
                live_[i] = live_.back();
                live_.pop_back();
                break;
            }
        v->Stop(0);
        v->FlushSourceBuffers();
        XAUDIO2_BUFFER b{};
        b.AudioBytes = UINT32(c.pcm.size() * sizeof(int16_t));
        b.pAudioData = reinterpret_cast<const BYTE *>(c.pcm.data());
        b.Flags = XAUDIO2_END_OF_STREAM;
        if (FAILED(v->SubmitSourceBuffer(&b))) return nullptr;
        v->SetVolume(level(cue, g));
        setVoiceMuffle(v, muffleHz_);   // (the last call's air off it -- see air)
        revTo(v, 0.0f);                 // (the place's reverb, as it is now)
        return v;
    }
    // A cue's level at per-play gain `g`, through the bus and the master trim.
    float level(int cue, float g) const {
        float lv = cues_[size_t(cue)].base * kSndGain * gain * g;
        if (!(lv > 0.0f)) lv = 0.0f;
        if (lv > 1.0f) lv = 1.0f;
        return lv;
    }
    // XAudio2's own stereo-to-output mix: L to the left speakers, R to the right
    void restoreMix(IXAudio2SourceVoice *v) {
        const int out = dev_->outChannels() > 8 ? 8 : dev_->outChannels();
        float mtx[2 * 8] = {};
        if (out == 1) {
            mtx[0] = mtx[1] = 0.5f;
        } else {
            mtx[0 * 2 + 0] = 1.0f;   // front left <- L
            mtx[1 * 2 + 1] = 1.0f;   // front right <- R
        }
        v->SetOutputMatrix(dev_->masterVoice(), 2, UINT32(out), mtx);
    }
    // HOW MUCH OF A VOICE GOES INTO THE PLACE'S REVERB: the place's send, more the farther the sound -- the direct path
    // falls with distance (falloff), the room's tail much less, which is how a far call sounds far
    void revTo(IXAudio2SourceVoice *v, float d) {
        if (!dev_ || !dev_->reverb()) return;
        float k = dev_->reverbSend() * (0.6f + 1.4f * (d > 60.0f ? 1.0f : d / 60.0f));
        if (k > 1.0f) k = 1.0f;
        const float m[4] = {k, 0.0f, 0.0f, k};
        v->SetOutputMatrix(dev_->reverb(), 2, 2, m);
    }
    static constexpr float kNearM = 2.0f;
    std::deque<Cue> cues_;
    IXAudio2 *xa_ = nullptr;
    AudioDevice *dev_ = nullptr;
    float muffleHz_ = 0.0f;
    float lPos_[3] = {0, 0, 0}, lFront_[3] = {0, 0, 1};
    bool haveListener_ = false;
    std::unordered_set<IXAudio2SourceVoice *> placed_;   // voices carrying a direction
};

// ---------------------------------------------------------------------------
// A shuffle bag over n takes -- the JS engine's sndBag, including its seam fix.
// See the note over Sfx for why this is not a random draw.
// ---------------------------------------------------------------------------
class SfxBag {
  public:
    explicit SfxBag(int n = 1, uint32_t seed = 0x9E3779B9u) : order_(size_t(n < 1 ? 1 : n)) {
        for (size_t i = 0; i < order_.size(); ++i) order_[i] = int(i);
        at_ = int(order_.size());  // START SPENT, so the first draw shuffles
        rng_ = seed ? seed : 1u;
    }

    int next() {
        const int n = int(order_.size());
        if (n <= 1) return 0;
        if (at_ >= n) {
            for (int k = n - 1; k > 0; --k) {
                const int j = int(rand32() % uint32_t(k + 1));
                const int t = order_[size_t(k)];
                order_[size_t(k)] = order_[size_t(j)];
                order_[size_t(j)] = t;
            }
            if (order_[0] == last_) {
                const int t = order_[0];
                order_[0] = order_[size_t(n - 1)];
                order_[size_t(n - 1)] = t;
            }
            at_ = 0;
        }
        last_ = order_[size_t(at_++)];
        return last_;
    }

  private:
    uint32_t rand32() {
        rng_ ^= rng_ << 13;
        rng_ ^= rng_ >> 17;
        rng_ ^= rng_ << 5;
        return rng_;
    }
    std::vector<int> order_;
    int at_ = 0;
    int last_ = -1;
    uint32_t rng_ = 1u;
};

// ---------------------------------------------------------------------------
// Ambience -- one looping bed, one volume, and the smoothing on it.
// ---------------------------------------------------------------------------
class Ambience {
  public:
    Ambience() = default;
    ~Ambience() { stop(); }
    Ambience(const Ambience &) = delete;
    Ambience &operator=(const Ambience &) = delete;

    // Never fatal. Somebody without the asset, or on a machine with no audio
    // endpoint at all, gets a line on stderr and a silent forest -- an engine
    // that refused to start because a bird recording was missing would be a
    // worse bug than the missing birds.
    // `palindrome`: loop the take forward then backward (v1's desert bed,
    // 2026-08-16) -- the seam is then a sample meeting itself, so a recording
    // that was never cut to loop still loops inaudibly.
    bool open(AudioDevice &dev, const std::string &path, float masterGain, bool palindrome = false) {
        stop();
        master_ = masterGain;
        if (!dev.ready()) return false;
        if (!decodeToPcm48Stereo(path, &pcm_)) return false;
        if (palindrome && pcm_.size() >= 8) {
            // frames n-2 .. 1 reversed: neither end sample is played twice
            const size_t frames = pcm_.size() / 2;
            pcm_.reserve(pcm_.size() * 2);
            for (size_t f = frames - 2; f >= 1; --f) {
                pcm_.push_back(pcm_[f * 2]);
                pcm_.push_back(pcm_[f * 2 + 1]);
            }
        }

        // THE BIRDS ARE TWENTY DB OVER THE WOOD, and the volume in
        // update() is one number for the whole bed -- it can only take the
        // wood away with them. Pulling the top of the range down here,
        // ONCE, at load, is the only place that distinction can be made:
        // by the time XAudio2 has the buffer there is a single gain left.
        // Measured on bird_ambience.mp3 this moves the loudest 50 ms
        // blocks down 5.7 dB and the median 0.3 -- see render/dynamics.h,
        // which carries the whole distribution and the reasoning.
        //
        // AFTER the padding trim and not before: the trim decides what is
        // silence by looking at raw sample values, and it should see the
        // ones the codec produced.
        tameLoudPeaks(&pcm_, Tame{});

        WAVEFORMATEX wfx{};
        wfx.wFormatTag = WAVE_FORMAT_PCM;
        wfx.nChannels = 2;
        wfx.nSamplesPerSec = 48000;
        wfx.wBitsPerSample = 16;
        wfx.nBlockAlign = WORD(wfx.nChannels * wfx.wBitsPerSample / 8);
        wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;
        const HRESULT hr = dev.engine()->CreateSourceVoice(&voice_, &wfx, XAUDIO2_VOICE_USEFILTER);
        if (FAILED(hr)) {
            std::fprintf(stderr, "v2: CreateSourceVoice failed (0x%08lx)\n", (unsigned long)hr);
            stop();
            return false;
        }
        muffleHz_ = 0.0f;
        setVoiceMuffle(voice_, 0.0f);   // open -- the default filter is NOT (see setVoiceMuffle)

        // The buffer points straight into pcm_, which therefore may not move
        // or be freed while the voice lives -- it is a member for exactly that
        // reason, and stop() destroys the voice before it clears the vector.
        XAUDIO2_BUFFER b{};
        b.AudioBytes = UINT32(pcm_.size() * sizeof(int16_t));
        b.pAudioData = reinterpret_cast<const BYTE *>(pcm_.data());
        b.Flags = XAUDIO2_END_OF_STREAM;
        b.LoopCount = XAUDIO2_LOOP_INFINITE;  // LoopBegin/Length 0 == the whole buffer
        if (FAILED(voice_->SubmitSourceBuffer(&b))) {
            stop();
            return false;
        }

        voice_->SetVolume(0.0f);  // see the header: it runs from load, silently
        voice_->Start(0);
        std::printf("v2: ambience %s  (%.1f s, looping)\n", path.c_str(),
                    double(pcm_.size() / 2) / 48000.0);
        std::fflush(stdout);
        return true;
    }

    // target is 0..1 -- how much of a wood the listener is standing in.
    void update(float dt, float target) {
        if (!voice_) return;
        if (!(target > 0.0f)) target = 0.0f;  // also catches a NaN out of the terrain
        if (target > 1.0f) target = 1.0f;

        // The same first-order lag the player's speed and eye height use
        // (render/player.h), at a much longer time constant. THE RATE IS THE
        // WHOLE FEEL OF THIS: the stand-density field is a sixty-metre
        // feature, so at a walk its own value already takes ten seconds or so
        // to swing, and a fast follow would simply track that faithfully and
        // audibly. 0.45 -- about a two-second constant -- lands the fade a
        // little behind the trees, which is how walking out of a wood
        // actually sounds.
        level_ += (target - level_) * (1.0f - std::exp(-fade_ * dt));

        // Squared, because amplitude is not loudness: a linear ramp spends
        // most of its travel in a range the ear reads as already-full, so the
        // fade appears to finish early and then linger. x^2 is close enough to
        // a perceptual taper for a bed that is never in the foreground.
        voice_->SetVolume((square_ ? level_ * level_ : level_) * master_);
    }

    // -- ...AND TWO KNOBS THE FOOTSTEPS NEED -------------------------------
    //
    // (user 2026-09-20: "can you add the footstep sounds from v1 into v2. its
    //  the grass footstep sound".)
    //
    // A footfall loop is the same object as a bird bed -- one file, looping,
    // whose GAIN says whether you can hear it -- so it reuses this class
    // rather than growing a second one. Two things differ and both are here:
    //
    // THE FADE IS TWENTY TIMES FASTER. The bed's 0.45/s is tuned to a
    // sixty-metre stand field and lands a fade "a little behind the trees";
    // steps start and stop with a key, and v1 uses 0.09 s for the same reason
    // its note gives -- stopping dead clicks and starting dead drops you into
    // the middle of a footfall.
    //
    // AND THE SQUARING GOES. That taper is for a bed that is never in the
    // foreground; a footstep IS the foreground, and squaring a level that is
    // mostly 0 or 1 only softens the two ends of the ramp.
    void setFade(float perSec, bool square) {
        fade_ = perSec;
        square_ = square;
    }

    // THE STRIDE DOUBLES WHEN YOU SPRINT and the loop's seam stays where it
    // was -- v1's note: the cut is a property of the audio, not of the rate.
    // XAudio2's frequency ratio resamples, so the pitch rises with it; v1 sets
    // preservesPitch and cannot, which is the one audible difference between
    // the two engines here.
    void setRate(float r) {
        if (!voice_ || r <= 0.0f) return;
        if (r == rate_) return;
        rate_ = r;
        voice_->SetFrequencyRatio(r);
    }

    void setMasterGain(float g) { master_ = g; }
    // The under-water muffle, 0 = open. Cached like Sfx::setMuffle.
    void setMuffle(float hz) {
        if (!voice_ || hz == muffleHz_) return;
        muffleHz_ = hz;
        setVoiceMuffle(voice_, hz);
    }
    float masterGain() const { return master_; }
    float level() const { return level_; }
    bool active() const { return voice_ != nullptr; }

    // Ordered: the voice reads pcm_, so it dies first. THE DEVICE OUTLIVES
    // THIS and is not touched here -- a source voice must be destroyed before
    // the engine that made it, and the engine is now shared with Sfx, so
    // whoever owns the AudioDevice closes it after both are stopped. Unlike
    // MFShutdown -- which mfvideo.h deliberately never calls -- an audio device
    // left open past the window closing is audible, so it really is torn down;
    // just not from here.
    void stop() {
        if (voice_) {
            voice_->Stop(0);
            voice_->DestroyVoice();
            voice_ = nullptr;
        }
        pcm_.clear();
        pcm_.shrink_to_fit();
        level_ = 0.0f;
    }

  private:
    IXAudio2SourceVoice *voice_ = nullptr;
    std::vector<int16_t> pcm_;
    float level_ = 0.0f;
    float master_ = 1.0f;
    float fade_ = 0.45f;    // per second -- see setFade
    bool square_ = true;    // ...and whether the ramp is tapered
    float rate_ = 1.0f;
    float muffleHz_ = 0.0f;
};

}  // namespace vb
