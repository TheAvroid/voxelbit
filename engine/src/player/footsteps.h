// ===========================================================================
// player/footsteps.h -- A FOOTFALL PER STEP, AND THE GROUND IT LANDS ON
// ===========================================================================
//
// (user 2026-09-30: "can you find me high quality and dynamic footsteps for the
//  player. footstep sounds for different materials. high quality".)
//
// v1's grass loop (app_capture.inl, steps_) was ONE recording whose gain said
// whether you were walking. This is a sample per footfall instead, which is
// what makes it dynamic: every step is its own take from its own material,
// timed to the stride, never the same twice in a row.
//
// THE TAKES: game/sound/nature/steps/<bank>_<n>.mp3, footfalls sliced out of
// the Sonniss GDC bundles' foley -- Tovusound (grass sneaker, asphalt boot),
// PMSFX (dry grass & pine needles; dirt & gravel), Studio 23 (gravel, snow),
// Levan Nadashvili (ground), Sounds Visual (leaves), Joshua Reinhardt (concrete
// boot), Bluezone / Alexander Fokshtein / Wav Junction (snow), Fokshtein /
// Gamemaster / Soundopolis (ice), Wav Junction (puddle splashes). Every take is
// levelled to one weight on its loudest 100 ms, so the bag never lurches. Same
// licence as the rest of sound/nature: shipped, never pushed.
//
// WHAT MAKES IT NOT A MACHINE GUN, all four at once:
//   a SHUFFLE BAG per bank (vb::SfxBag) -- every take heard once before any twice;
//   the PITCH wanders +-4 % and the LEVEL +-1.5 dB per step;
//   the STRIDE follows speed -- a walk is ~1.5 steps a second, a sprint ~2.3 --
//     and a sprint lands harder and a touch brighter;
//   a LANDING is its own event, as heavy as the fall was fast.
//
// AND THE MUSHROOM (user 2026-09-30: "a high quality mushroom bounce sound when
// the player bounces on a mushroom"): sound/nature/mushroom_bounce_<n>.mp3, three
// takes DESIGNED from three Sonniss recordings layered -- the squash of the cap
// (TheWorkRoom "Ball bounces" KB005, a kickball's deep rubber thump, cut before
// the ball's next landing and low-passed at 3.5 kHz), a wet squish under it
// (Mattia Cellotto "The Borax Experiment", jelly splat, -10 dB) and the spring
// 25 ms later (Coll Anderson "Goofy Spring Bounces 04", a boing with a real
// 460 -> 1110 -> 370 Hz glide). The compounding chain (Player::bounceChain)
// raises it up to 20 % -- each mushroom in a run throws you higher and sings
// higher. Scratchpad mushroom.py made them.
//
// ROCK (user 2026-10-11: "when walking on granite or rock, play a high quality walking sound for that
// material"): rock_<n>.mp3, sixteen takes by tools/rocksteps.py -- nine real sneaker-on-rock contacts
// sliced from Tovusound's "Rocks Sneaker Jump Land" (GDC 2017), seven designed: a stone-bank boot heel,
// its concrete ring rolled off at 6.5 kHz, under a granite grit scuff 10-18 ms behind it (Wav Junction
// "Rock Quick Drag On Rock", GDC 2020, high-passed at 1.2 kHz). The streamed world's granite -- a rock
// column of the clipmap or a boulder's body (app_capture underfoot). Without the files it takes stone's.
//
// WOOD (user 2026-10-30: "play wooden footsteps when walking in the cabin and on the stairs"): wood_<n>.mp3, footfalls
// sliced by tools/woodsteps.py from a real walk down wooden stairs (Sonniss GDC 2017, 96 kHz). A placed [B] house's
// voxels under the feet (app_capture underfoot). Without the files it takes stone's.
//
// CANYON (user 2026-10-30: "in the canyons world, can you play footsteps that would make sense on the canyon. maybe
// like a stone floor? make sure its high quality"): canyon_<n>.mp3 by tools/canyonsteps.py -- a boot on bare stone
// (Joshua Reinhardt, the stone bank's own source) with its tail kept, a faint sandstone grit under it. Every dry
// step on a canyon-strata map (Place::rock 3 -- app_capture underfoot). Without the files it takes stone's.
//
// SAND HAS NO RECORDING in the bundles. It borrows the dirt takes through a
// one-pole low-pass at 2.6 kHz, 8 % lower and softer -- the crunch without the
// grit. Honest stand-in; drop sand_<n>.mp3 files in and they are used instead.
// ---------------------------------------------------------------------------
#pragma once

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "platform/audio.h"

namespace v2 {

class Footsteps {
  public:
    enum Ground : uint8_t { kGrass, kNeedles, kDirt, kLeaves, kStone, kSnow, kIce, kWater, kSand, kRock, kWood, kCanyon, kGroundCount };
    static const char *name(Ground g) {
        static const char *n[kGroundCount] = {"grass", "needles", "dirt", "leaves", "stone",
                                              "snow",  "ice",     "water", "sand",  "rock", "wood", "canyon"};
        return n[g];
    }

    // Loads every <bank>_<n>.mp3 that exists. False = none did (a clone
    // without sound/nature) and the caller keeps v1's grass loop.
    bool open(vb::AudioDevice &dev, const std::string &soundDir) {
        close();
        if (!dev.ready()) return false;
        xa_ = dev.engine();
        const std::string dir = soundDir + "/nature/steps/";
        int n = 0;
        for (int g = 0; g <= kHoofBank; ++g) {   // then the landing bank, then the mushroom, then the horse's hooves
            const std::string bank = g == kHoofBank      ? dir + "hoof"
                                     : g == kBounceBank  ? soundDir + "/nature/mushroom_bounce"
                                     : g == kGroundCount ? dir + "land"
                                                         : dir + name(Ground(g));
            for (int k = 1; k <= 24; ++k) {
                const std::string p = bank + "_" + std::to_string(k) + ".mp3";
                const DWORD a = ::GetFileAttributesA(p.c_str());
                if (a == INVALID_FILE_ATTRIBUTES) break;
                std::vector<int16_t> pcm;
                if (!vb::decodeToPcm48Stereo(p, &pcm, /*optional=*/true) || pcm.empty()) continue;
                takes_[g].push_back(std::move(pcm));
                ++n;
            }
            bags_[g] = vb::SfxBag(int(takes_[g].size() < 1 ? 1 : takes_[g].size()), 0x9E3779B9u * uint32_t(g + 1));
        }
        if (n == 0) return false;

        WAVEFORMATEX wfx{};
        wfx.wFormatTag = WAVE_FORMAT_PCM;
        wfx.nChannels = 2;
        wfx.nSamplesPerSec = 48000;
        wfx.wBitsPerSample = 16;
        wfx.nBlockAlign = WORD(wfx.nChannels * wfx.wBitsPerSample / 8);
        wfx.nAvgBytesPerSec = wfx.nSamplesPerSec * wfx.nBlockAlign;
        for (IXAudio2SourceVoice *&v : voices_) {
            if (FAILED(xa_->CreateSourceVoice(&v, &wfx, XAUDIO2_VOICE_USEFILTER))) {
                v = nullptr;
                continue;
            }
            vb::setVoiceMuffle(v, 0.0f);
        }
        std::printf("  steps    %d footfall(s) over %d grounds -- see sound/nature/steps\n", n, int(kGroundCount));
        return voices_[0] != nullptr;
    }
    bool ready() const { return voices_[0] != nullptr; }
    bool has(Ground g) const { return !takes_[g].empty(); }

    void setGain(float g) { gain_ = g; }
    // Under water -- 0 = open. Held and applied per play, since a step's own
    // filter (sand) also goes through the voice's one filter.
    void setMuffle(float hz) { muffleHz_ = hz; }

    // One footfall. `run` lands it harder and brighter.
    void step(Ground g, bool run) { fire(g, run ? 1.25f : 1.0f, run ? 1.03f : 1.0f); }

    // Hitting the ground from a jump or a fall: `impact` 0..1. Two feet, a
    // beat apart -- the landing bank's thud for the first, the ground's own
    // take for the second, so a landing on snow still sounds like snow.
    void land(Ground g, float impact) {
        impact = impact < 0.0f ? 0.0f : (impact > 1.0f ? 1.0f : impact);
        const float lv = 0.9f + 0.9f * impact;
        if (!takes_[kGroundCount].empty() && (g == kStone || g == kRock || g == kDirt || g == kGrass || g == kNeedles))
            fireFrom(kGroundCount, lv * 0.8f, 0.97f, g == kGrass || g == kNeedles ? 3200.0f : 0.0f);
        fire(g, lv, 0.96f);
        secondIn_ = 0.07f;
        secondG_ = g;
        secondLv_ = lv * 0.7f;
    }

    // A MUSHROOM throwing you back up. `chain` 0..1 is how far up the
    // compounding run this bounce is (Player::bounceChain): the pitch climbs
    // 20 % over it and the level a little, so a run of them rises. A small
    // wobble on top keeps two at the same height from sounding cloned.
    void bounce(float chain) {
        chain = chain < 0.0f ? 0.0f : (chain > 1.0f ? 1.0f : chain);
        fireFrom(kBounceBank, 1.0f + 0.2f * chain, 1.0f + 0.2f * chain, 0.0f);
    }
    bool hasBounce() const { return !takes_[kBounceBank].empty(); }

    // A HORSE'S HOOF (user 2026-11-20: "can you add horse footsteps to the horse instead of my own"): one strike of the
    // ridden horse's (hoof_<n>.mp3 -- a real horse on stone, G4F SFX "Horses", Sonniss GDC 2017; the CC0 foley it replaced in _old_hoof_craigsmith). On snow, sand and water the ground's
    // own step, heavier and a fifth lower -- a hoof in snow is a crunch, not a clop; on grass, needles and leaves the
    // clop is dulled (the turf takes its click), on stone, rock and wood left bright
    void hoof(Ground g, bool run) {
        const float lv = run ? 1.2f : 1.0f;
        if (takes_[kHoofBank].empty() || g == kSnow || g == kSand || g == kWater || g == kIce) {
            fire(g, lv * 1.25f, 0.74f);
            return;
        }
        const float hz = (g == kGrass || g == kNeedles || g == kLeaves) ? 2400.0f : g == kDirt ? 4200.0f : 0.0f;
        fireFrom(kHoofBank, lv, run ? 1.04f : 1.0f, hz);
    }
    bool hasHoof() const { return !takes_[kHoofBank].empty(); }

    // The second foot of a landing.
    void tick(float dt) {
        if (secondIn_ <= 0.0f) return;
        secondIn_ -= dt;
        if (secondIn_ <= 0.0f) fire(secondG_, secondLv_, 0.98f);
    }

    // BEFORE THE DEVICE, like every voice. The takes outlive the voices.
    void close() {
        for (IXAudio2SourceVoice *&v : voices_)
            if (v) {
                v->Stop(0);
                v->DestroyVoice();
                v = nullptr;
            }
        for (auto &t : takes_) t.clear();
        xa_ = nullptr;
    }

  private:
    float rand01() {
        rng_ ^= rng_ << 13, rng_ ^= rng_ >> 17, rng_ ^= rng_ << 5;
        return float(rng_ & 0xFFFFFFu) / 16777216.0f;
    }
    void fire(Ground g, float lv, float rate) {
        if (g == kSand && takes_[kSand].empty()) {   // the stand-in -- see the header
            fireFrom(kDirt, lv * 0.8f, rate * 0.92f, 2600.0f);
            return;
        }
        if (g == kRock && takes_[kRock].empty()) g = kStone;   // no rock bank: the stone's
        if (g == kWood && takes_[kWood].empty()) g = kStone;   // no wood bank: the stone's
        if (g == kCanyon && takes_[kCanyon].empty()) g = kStone;   // no canyon bank: the stone's
        fireFrom(g, lv * kTrim[g], rate, 0.0f);
    }
    void fireFrom(int bank, float lv, float rate, float lowpassHz) {
        if (!ready() || takes_[bank].empty()) return;
        const std::vector<int16_t> &pcm = takes_[bank][size_t(bags_[bank].next())];
        IXAudio2SourceVoice *v = voices_[next_++ % kVoices];
        if (!v) return;
        v->Stop(0);
        v->FlushSourceBuffers();
        XAUDIO2_BUFFER b{};
        b.AudioBytes = UINT32(pcm.size() * sizeof(int16_t));
        b.pAudioData = reinterpret_cast<const BYTE *>(pcm.data());
        b.Flags = XAUDIO2_END_OF_STREAM;
        if (FAILED(v->SubmitSourceBuffer(&b))) return;
        // the step's own filter and the water's, whichever is lower
        float hz = lowpassHz;
        if (muffleHz_ > 0.0f && (hz <= 0.0f || muffleHz_ < hz)) hz = muffleHz_;
        vb::setVoiceMuffle(v, hz);
        v->SetFrequencyRatio(rate * (0.96f + 0.08f * rand01()));
        float out = lv * gain_ * std::pow(10.0f, (rand01() * 3.0f - 1.5f) / 20.0f);
        if (!(out > 0.0f)) out = 0.0f;
        if (out > 1.0f) out = 1.0f;
        v->SetVolume(out);
        v->Start(0);
    }

    static constexpr int kVoices = 6;   // a sprint's steps and a landing's two feet, with room
    // Per ground, how loud it sits among the others -- stone is all transient
    // and reads loud at the same RMS; snow and water are soft and wide.
    static constexpr float kTrim[kGroundCount] = {1.0f, 1.0f, 0.9f, 0.85f, 0.75f, 1.0f, 0.85f, 1.0f, 1.0f, 0.8f, 0.9f, 0.8f};

    IXAudio2 *xa_ = nullptr;
    IXAudio2SourceVoice *voices_[kVoices] = {};
    static constexpr int kBounceBank = kGroundCount + 1;              // after the landing bank
    static constexpr int kHoofBank = kBounceBank + 1;                 // ...and the horse's hooves (2026-11-20)
    std::vector<std::vector<int16_t>> takes_[kHoofBank + 1];        // + landing + mushroom + hooves
    vb::SfxBag bags_[kHoofBank + 1];
    size_t next_ = 0;
    float gain_ = 1.0f, muffleHz_ = 0.0f;
    float secondIn_ = 0.0f, secondLv_ = 0.0f;
    Ground secondG_ = kGrass;
    uint32_t rng_ = 0x6C8E9CF5u;
};

}  // namespace v2
