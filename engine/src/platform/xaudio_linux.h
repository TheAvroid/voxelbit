// ---------------------------------------------------------------------------
// xaudio_linux.h -- the part of XAudio2 and X3DAudio that platform/audio.h uses, on Linux (the native port,
// 2026-11-04), as a small software mixer under miniaudio's playback device (PipeWire / PulseAudio / ALSA).
//
// WHY THE SAME API AND NOT A REWRITE OF audio.h: everything the game decides about sound -- the fades, the falloff,
// the voice pools, the muffle under water, the live calls that follow a creature -- is in audio.h's classes, and it
// is tuned. Giving them the dozen XAudio2 operations they call keeps that logic one copy for both systems. What is
// here is only what those operations MEAN:
//   * a source voice plays queued 16-bit PCM buffers (the whole buffer; LoopCount 255 = forever), at a volume,
//     through an output matrix (src x dst), at a frequency ratio (linear interpolation), through XAudio2's one-pole
//     low-pass (y += a * (x - y), a = Frequency) when the voice was made with XAUDIO2_VOICE_USEFILTER;
//   * GetState counts the buffers not yet finished, which is how audio.h tells a call has ended;
//   * the mastering voice is 48 kHz stereo, and its effect chain takes the recorder's tap (audiotap.h), fed the mix
//     after every period -- so recordings keep their sound;
//   * X3DAudioCalculate (matrix only -- audio.h owns distance falloff and passes CurveDistanceScaler 1e6) pans each
//     source channel by the emitter's direction from the listener: equal-power between the two speakers, easing to
//     the centre inside InnerRadius, as X3DAudio does so a sound at your feet does not snap left and right.
// Everything else XAudio2 has is absent, deliberately: a call that is not here is a compile error, not a silent no.
// ---------------------------------------------------------------------------
#pragma once

#ifndef _WIN32

#include "miniaudio.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <vector>

#include "platform/wincompat.h"   // DWORD, BYTE, UINT

typedef long HRESULT;
#ifndef S_OK
#define S_OK ((HRESULT)0L)
#define E_FAIL ((HRESULT)0x80004005L)
#define E_INVALIDARG ((HRESULT)0x80070057L)
#define FAILED(hr) (((HRESULT)(hr)) < 0)
#define SUCCEEDED(hr) (((HRESULT)(hr)) >= 0)
#endif
typedef uint16_t WORD;
typedef uint32_t UINT32;
typedef uint64_t UINT64;
typedef int BOOL;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif

#define WAVE_FORMAT_PCM 1
struct WAVEFORMATEX {
    WORD wFormatTag;
    WORD nChannels;
    DWORD nSamplesPerSec;
    DWORD nAvgBytesPerSec;
    WORD nBlockAlign;
    WORD wBitsPerSample;
    WORD cbSize;
};

#define XAUDIO2_DEFAULT_PROCESSOR 0x00000001
#define XAUDIO2_VOICE_USEFILTER 0x0008
#define XAUDIO2_END_OF_STREAM 0x0040
#define XAUDIO2_LOOP_INFINITE 255
#define XAUDIO2_VOICE_NOSAMPLESPLAYED 0x0100
#define SPEAKER_FRONT_LEFT 0x1
#define SPEAKER_FRONT_RIGHT 0x2

enum XAUDIO2_FILTER_TYPE {
    LowPassFilter,
    BandPassFilter,
    HighPassFilter,
    NotchFilter,
    LowPassOnePoleFilter,
    HighPassOnePoleFilter
};
struct XAUDIO2_FILTER_PARAMETERS {
    XAUDIO2_FILTER_TYPE Type;
    float Frequency;
    float OneOverQ;
};
struct XAUDIO2_BUFFER {
    UINT32 Flags;
    UINT32 AudioBytes;
    const BYTE *pAudioData;
    UINT32 PlayBegin, PlayLength, LoopBegin, LoopLength, LoopCount;
    void *pContext;
};
struct XAUDIO2_VOICE_STATE {
    void *pCurrentBufferContext;
    UINT32 BuffersQueued;
    UINT64 SamplesPlayed;
};
struct XAUDIO2_VOICE_DETAILS {
    UINT32 CreationFlags, ActiveFlags, InputChannels, InputSampleRate;
};
// The recorder's tap (audiotap.h) is the only effect there is: fed the mixed float frames after each period
struct IXAPO {
    virtual ~IXAPO() = default;
    virtual void feed(const float *interleaved, int frames) = 0;
};
struct XAUDIO2_EFFECT_DESCRIPTOR {
    IXAPO *pEffect;
    BOOL InitialState;
    UINT32 OutputChannels;
};
struct XAUDIO2_EFFECT_CHAIN {
    UINT32 EffectCount;
    XAUDIO2_EFFECT_DESCRIPTOR *pEffectDescriptors;
};
inline float XAudio2CutoffFrequencyToOnePoleCoefficient(float hz, UINT32 rate) {
    if (hz >= float(rate)) return 1.0f;
    const float k = 1.0f - 2.0f * hz / float(rate);
    return 1.0f - k * k;
}

// --- X3DAudio, the matrix half -------------------------------------------------------------------------------------
#define X3DAUDIO_PI 3.141592654f
#define X3DAUDIO_SPEED_OF_SOUND 343.5f
#define X3DAUDIO_CALCULATE_MATRIX 0x00000001
typedef uint8_t X3DAUDIO_HANDLE[20];
struct X3DAUDIO_VECTOR {
    float x, y, z;
};
struct X3DAUDIO_LISTENER {
    X3DAUDIO_VECTOR OrientFront, OrientTop, Position, Velocity;
    void *pCone;
};
struct X3DAUDIO_EMITTER {
    void *pCone;
    X3DAUDIO_VECTOR OrientFront, OrientTop, Position, Velocity;
    float InnerRadius, InnerRadiusAngle;
    UINT32 ChannelCount;
    float ChannelRadius;
    float *pChannelAzimuths;
    void *pVolumeCurve, *pLFECurve, *pLPFDirectCurve, *pLPFReverbCurve, *pReverbCurve;
    float CurveDistanceScaler, DopplerScaler;
};
struct X3DAUDIO_DSP_SETTINGS {
    float *pMatrixCoefficients;
    float *pDelayTimes;
    UINT32 SrcChannelCount, DstChannelCount;
    float LPFDirectCoefficient, LPFReverbCoefficient, ReverbLevel, DopplerFactor, EmitterToListenerAngle,
        EmitterToListenerDistance, EmitterVelocityComponent, ListenerVelocityComponent;
};
inline HRESULT X3DAudioInitialize(DWORD, float, X3DAUDIO_HANDLE handle) {
    std::memset(handle, 0, sizeof(X3DAUDIO_HANDLE));
    return S_OK;
}
inline void X3DAudioCalculate(const X3DAUDIO_HANDLE, const X3DAUDIO_LISTENER *L, const X3DAUDIO_EMITTER *E, UINT32,
                              X3DAUDIO_DSP_SETTINGS *dsp) {
    const UINT32 src = dsp->SrcChannelCount, dst = dsp->DstChannelCount;
    float *m = dsp->pMatrixCoefficients;
    const float rx = E->Position.x - L->Position.x, ry = E->Position.y - L->Position.y, rz = E->Position.z - L->Position.z;
    const float dist = std::sqrt(rx * rx + ry * ry + rz * rz);
    dsp->EmitterToListenerDistance = dist;
    // right = top x front (X3DAudio is left-handed: x right, y up, z front -- audio.h flips z to get there)
    const X3DAUDIO_VECTOR &t = L->OrientTop, &f = L->OrientFront;
    float ax = t.y * f.z - t.z * f.y, ay = t.z * f.x - t.x * f.z, az = t.x * f.y - t.y * f.x;
    const float al = std::sqrt(ax * ax + ay * ay + az * az);
    float pan = 0.0f;   // -1 left .. +1 right
    if (al > 1e-6f && dist > 1e-6f) pan = (rx * ax + ry * ay + rz * az) / (al * dist);
    // inside the inner radius the direction fades out, so a sound at the feet sits in the middle
    if (E->InnerRadius > 0.0f && dist < E->InnerRadius) pan *= dist / E->InnerRadius;
    pan = std::clamp(pan, -1.0f, 1.0f);
    const float a = (pan + 1.0f) * 0.25f * X3DAUDIO_PI;   // 0 .. pi/2
    const float gl = std::cos(a), gr = std::sin(a);
    for (UINT32 d = 0; d < dst; ++d)
        for (UINT32 s = 0; s < src; ++s)
            m[d * src + s] = dst == 1 ? 0.7071f : d == 0 ? gl : d == 1 ? gr : 0.0f;
}

// --- the mixer -----------------------------------------------------------------------------------------------------
class IXAudio2;

class IXAudio2SourceVoice {
  public:
    HRESULT Start(UINT32 = 0, UINT32 = 0);
    HRESULT Stop(UINT32 = 0, UINT32 = 0);
    HRESULT SetVolume(float v, UINT32 = 0);
    HRESULT SubmitSourceBuffer(const XAUDIO2_BUFFER *b, const void * = nullptr);
    HRESULT FlushSourceBuffers();
    void GetState(XAUDIO2_VOICE_STATE *st, UINT32 flags = 0);
    HRESULT SetOutputMatrix(void *, UINT32 src, UINT32 dst, const float *m, UINT32 = 0);
    HRESULT SetFrequencyRatio(float r, UINT32 = 0);
    HRESULT SetFilterParameters(const XAUDIO2_FILTER_PARAMETERS *p, UINT32 = 0);
    void DestroyVoice();

  private:
    friend class IXAudio2;
    struct Buf {
        const int16_t *pcm = nullptr;
        size_t frames = 0;
        bool loop = false;
    };
    IXAudio2 *eng_ = nullptr;
    int ch_ = 2;
    bool filterable_ = false;
    bool running_ = false;
    float vol_ = 1.0f, ratio_ = 1.0f, lpA_ = 1.0f;
    float mtx_[2 * 2] = {1.0f, 0.0f, 0.0f, 1.0f};   // [dst * ch + src]
    float lp_[2] = {0.0f, 0.0f};
    std::deque<Buf> q_;
    double pos_ = 0.0;
    uint64_t played_ = 0;
};

class IXAudio2MasteringVoice {
  public:
    void GetVoiceDetails(XAUDIO2_VOICE_DETAILS *d) const {
        *d = {};
        d->InputChannels = 2;
        d->InputSampleRate = 48000;
    }
    HRESULT GetChannelMask(DWORD *mask) const {
        *mask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
        return S_OK;
    }
    HRESULT SetEffectChain(const XAUDIO2_EFFECT_CHAIN *chain);
    void DestroyVoice();

  private:
    friend class IXAudio2;
    IXAudio2 *eng_ = nullptr;
};

class IXAudio2 {
  public:
    static constexpr int kRate = 48000, kOut = 2;

    HRESULT CreateSourceVoice(IXAudio2SourceVoice **out, const WAVEFORMATEX *wfx, UINT32 flags = 0, float = 2.0f,
                              void * = nullptr, const void * = nullptr, const void * = nullptr) {
        if (!out || !wfx || wfx->wBitsPerSample != 16 || wfx->nSamplesPerSec != DWORD(kRate) ||
            (wfx->nChannels != 1 && wfx->nChannels != 2))
            return E_INVALIDARG;   // (audio.h only ever asks for 48 kHz 16-bit stereo -- decodeToPcm48Stereo's form)
        auto *v = new IXAudio2SourceVoice();
        v->eng_ = this;
        v->ch_ = wfx->nChannels;
        v->filterable_ = (flags & XAUDIO2_VOICE_USEFILTER) != 0;
        if (v->ch_ == 1) v->mtx_[0] = v->mtx_[1] = 0.7071f;
        std::lock_guard<std::mutex> l(mu_);
        voices_.push_back(v);
        *out = v;
        return S_OK;
    }
    HRESULT CreateMasteringVoice(IXAudio2MasteringVoice **out, UINT32 = 0, UINT32 = 0, UINT32 = 0,
                                 const void * = nullptr, const void * = nullptr, int = 0) {
        if (!out) return E_INVALIDARG;
        if (!deviceUp_) {
            ma_device_config cfg = ma_device_config_init(ma_device_type_playback);
            cfg.playback.format = ma_format_f32;
            cfg.playback.channels = kOut;
            cfg.sampleRate = kRate;
            cfg.periodSizeInMilliseconds = 10;
            cfg.dataCallback = &IXAudio2::onData;
            cfg.pUserData = this;
            if (ma_device_init(nullptr, &cfg, &dev_) != MA_SUCCESS) return E_FAIL;
            if (ma_device_start(&dev_) != MA_SUCCESS) {
                ma_device_uninit(&dev_);
                return E_FAIL;
            }
            deviceUp_ = true;
            std::printf("  audio    %s, through %s\n", dev_.playback.name, ma_get_backend_name(dev_.pContext->backend));
        }
        master_.eng_ = this;
        *out = &master_;
        return S_OK;
    }
    void Release() { delete this; }
    ~IXAudio2() {
        if (deviceUp_) ma_device_uninit(&dev_);   // (stops the callback first)
        for (IXAudio2SourceVoice *v : voices_) delete v;
    }

  private:
    friend class IXAudio2SourceVoice;
    friend class IXAudio2MasteringVoice;

    static void onData(ma_device *d, void *out, const void *, ma_uint32 frames) {
        static_cast<IXAudio2 *>(d->pUserData)->mix(static_cast<float *>(out), int(frames));
    }
    void mix(float *out, int frames) {
        std::memset(out, 0, sizeof(float) * size_t(frames) * kOut);
        std::lock_guard<std::mutex> l(mu_);
        for (IXAudio2SourceVoice *v : voices_) {
            if (!v->running_ || v->q_.empty()) continue;
            const int ch = v->ch_;
            for (int f = 0; f < frames && !v->q_.empty(); ++f) {
                IXAudio2SourceVoice::Buf &b = v->q_.front();
                const size_t i0 = size_t(v->pos_);
                if (i0 >= b.frames) {   // the buffer is done: round again, or on to the next
                    if (b.loop && b.frames) {
                        v->pos_ -= double(b.frames);
                    } else {
                        v->q_.pop_front();
                        v->pos_ = 0.0;
                    }
                    --f;
                    continue;
                }
                const size_t i1 = i0 + 1 < b.frames ? i0 + 1 : (b.loop ? 0 : i0);
                const float t = float(v->pos_ - double(i0));
                float x[2];
                for (int c = 0; c < ch; ++c) {
                    const float s0 = b.pcm[i0 * size_t(ch) + size_t(c)] * (1.0f / 32768.0f);
                    const float s1 = b.pcm[i1 * size_t(ch) + size_t(c)] * (1.0f / 32768.0f);
                    float s = s0 + (s1 - s0) * t;
                    if (v->filterable_) s = v->lp_[c] += v->lpA_ * (s - v->lp_[c]);
                    x[c] = s * v->vol_;
                }
                for (int d = 0; d < kOut; ++d) {
                    float acc = 0.0f;
                    for (int c = 0; c < ch; ++c) acc += v->mtx_[d * ch + c] * x[c];
                    out[f * kOut + d] += acc;
                }
                v->pos_ += double(v->ratio_);
                ++v->played_;
            }
        }
        if (tap_) tap_->feed(out, frames);
    }
    void destroy(IXAudio2SourceVoice *v) {
        {
            std::lock_guard<std::mutex> l(mu_);
            voices_.erase(std::remove(voices_.begin(), voices_.end(), v), voices_.end());
        }
        delete v;
    }

    std::mutex mu_;   // the game thread's calls against the callback's mix -- each holds it for microseconds
    std::vector<IXAudio2SourceVoice *> voices_;
    IXAudio2MasteringVoice master_;
    IXAPO *tap_ = nullptr;
    ma_device dev_{};
    bool deviceUp_ = false;
};

inline HRESULT IXAudio2SourceVoice::Start(UINT32, UINT32) {
    std::lock_guard<std::mutex> l(eng_->mu_);
    running_ = true;
    return S_OK;
}
inline HRESULT IXAudio2SourceVoice::Stop(UINT32, UINT32) {
    std::lock_guard<std::mutex> l(eng_->mu_);
    running_ = false;
    return S_OK;
}
inline HRESULT IXAudio2SourceVoice::SetVolume(float v, UINT32) {
    std::lock_guard<std::mutex> l(eng_->mu_);
    vol_ = v;
    return S_OK;
}
inline HRESULT IXAudio2SourceVoice::SubmitSourceBuffer(const XAUDIO2_BUFFER *b, const void *) {
    if (!b || !b->pAudioData || b->AudioBytes == 0) return E_INVALIDARG;
    Buf nb;
    nb.pcm = reinterpret_cast<const int16_t *>(b->pAudioData);
    nb.frames = size_t(b->AudioBytes) / (sizeof(int16_t) * size_t(ch_));
    nb.loop = b->LoopCount == XAUDIO2_LOOP_INFINITE;
    std::lock_guard<std::mutex> l(eng_->mu_);
    q_.push_back(nb);
    return S_OK;
}
inline HRESULT IXAudio2SourceVoice::FlushSourceBuffers() {
    std::lock_guard<std::mutex> l(eng_->mu_);
    q_.clear();
    pos_ = 0.0;
    lp_[0] = lp_[1] = 0.0f;
    return S_OK;
}
inline void IXAudio2SourceVoice::GetState(XAUDIO2_VOICE_STATE *st, UINT32) {
    std::lock_guard<std::mutex> l(eng_->mu_);
    st->pCurrentBufferContext = nullptr;
    st->BuffersQueued = UINT32(q_.size());
    st->SamplesPlayed = played_;
}
inline HRESULT IXAudio2SourceVoice::SetOutputMatrix(void *, UINT32 src, UINT32 dst, const float *m, UINT32) {
    if (int(src) != ch_ || dst == 0 || !m) return E_INVALIDARG;
    std::lock_guard<std::mutex> l(eng_->mu_);
    for (int d = 0; d < IXAudio2::kOut; ++d)
        for (int c = 0; c < ch_; ++c)
            mtx_[d * ch_ + c] = d < int(dst) ? m[size_t(d) * src + size_t(c)] : 0.0f;
    if (dst == 1)   // a mono output asked for: play it in both ears
        for (int c = 0; c < ch_; ++c) mtx_[1 * ch_ + c] = mtx_[0 * ch_ + c];
    return S_OK;
}
inline HRESULT IXAudio2SourceVoice::SetFrequencyRatio(float r, UINT32) {
    std::lock_guard<std::mutex> l(eng_->mu_);
    ratio_ = std::clamp(r, 1.0f / 1024.0f, 1024.0f);
    return S_OK;
}
inline HRESULT IXAudio2SourceVoice::SetFilterParameters(const XAUDIO2_FILTER_PARAMETERS *p, UINT32) {
    if (!p || !filterable_) return E_FAIL;
    std::lock_guard<std::mutex> l(eng_->mu_);
    // only the one-pole low-pass is used (audio.h's setVoiceMuffle); anything else plays unfiltered
    lpA_ = p->Type == LowPassOnePoleFilter ? std::clamp(p->Frequency, 0.0f, 1.0f) : 1.0f;
    return S_OK;
}
inline void IXAudio2SourceVoice::DestroyVoice() { eng_->destroy(this); }

inline HRESULT IXAudio2MasteringVoice::SetEffectChain(const XAUDIO2_EFFECT_CHAIN *chain) {
    std::lock_guard<std::mutex> l(eng_->mu_);
    eng_->tap_ = chain && chain->EffectCount ? chain->pEffectDescriptors[0].pEffect : nullptr;
    return S_OK;
}
inline void IXAudio2MasteringVoice::DestroyVoice() {
    std::lock_guard<std::mutex> l(eng_->mu_);
    eng_->tap_ = nullptr;
}

// ComPtr, as audio.h holds the engine: Get / Reset / -> / & / bool
template <typename T>
class ComPtr {
  public:
    ComPtr() = default;
    ~ComPtr() { Reset(); }
    ComPtr(const ComPtr &) = delete;
    ComPtr &operator=(const ComPtr &) = delete;
    T *Get() const { return p_; }
    T *operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
    T **operator&() {
        Reset();
        return &p_;
    }
    void Reset() {
        if (p_) p_->Release();
        p_ = nullptr;
    }

  private:
    T *p_ = nullptr;
};

inline HRESULT XAudio2Create(IXAudio2 **out, UINT32 = 0, UINT32 = 0) {
    if (!out) return E_INVALIDARG;
    *out = new IXAudio2();
    return S_OK;
}

#endif   // !_WIN32
