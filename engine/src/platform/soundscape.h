// ===========================================================================
// platform/soundscape.h -- THE PLACE'S OWN SOUND
// ===========================================================================
//
// (user 2026-09-30: "Sonniss GDC Game Audio Bundle -- download this and
//  implement the nature sounds into the environment".)
//
// The bird bed (ambience_) is the wood by day and LifeVoices is the life's own
// calls. This is everything else the ground itself sounds like: wind in the
// trees and over the open, wind at height, the crickets at night, a lake
// lapping at your feet, a stream or a river running, the swamp by day and by
// night, and the hush of a snowy wood. Each is ONE looping vb::Ambience -- the
// same object the bird bed and the desert wind already are -- and each follows
// its own 0..1 of the place, so walking from a pine wood down to a lake shore
// crossfades trees -> water with no event anywhere.
//
// THE FILES: game/sound/nature/*.mp3, cut from the Sonniss GDC Game Audio
// Bundles (2015-2020, ftpmirror.your.org), each a seamless 48 kHz loop with a
// 3 s crossfade at its seam, high-passed, capped at 0.9 of its centre's width
// so it survives a mono speaker, and levelled to -20 LUFS. The licence is
// royalty-free and needs no credit, but forbids redistributing the files on
// their own -- so the folder is .gitignored and ships only in the installer.
// Every bed is OPTIONAL: a missing file is a silent bed and nothing else.
//
// WHERE THE GAINS COME FROM. Every file is -20 LUFS, the bird bed is -15.7, and
// all of them ride the same ambience master. So kGain is simply "how far under
// the birds": 0.52 is -10 dB (a wind you notice when the birds stop), 1.0 is
// -4.3 dB. Ambience::update squares the level, so a half-in place is -6 dB
// down on top of that -- the taper the bird bed has always had.
//
// AND UNDER THE WATER (user 2026-09-30, "add an underwater sound"): the eye
// going below the surface (Player::submerged) crossfades every bed into
// underwater.mp3 -- Ivo Vicic's "Underwater textures" 81, the darkest and
// steadiest of his four and free of the 98 Hz motor hum 53 carries -- with a
// plunge on the way in and a burst of bubbles every few seconds while you
// stay down. Everything ELSE the player hears is muffled on the way: muffleHz()
// is a one-pole low-pass (vb::setVoiceMuffle) that the app pushes to the bird
// bed, the life calls and the tools too, sliding 20 kHz -> 350 Hz as you sink.
//
// NOTHING IS SAMPLED HERE. The app measures the place (Place, below) every
// quarter second -- how wooded, how near water and whether it runs, the swamp
// and desert mixes, snow underfoot, height over the ground -- and this only
// turns those into levels. So it has no terrain in it and no test needs one.
// ---------------------------------------------------------------------------
#pragma once

#include <cmath>
#include <cstdint>
#include <string>

#include "ai/lifeclock.h"
#include "platform/audio.h"

namespace v2 {

class Soundscape {
  public:
    // What the listener is standing in, all 0..1 -- see app_frame's probe.
    struct Place {
        float woods = 0.0f;   // stand density where you are
        float water = 0.0f;   // how near the nearest open water is (1 = in it)
        float flow = 0.0f;    // ...and whether it runs (0 lake, 1 a sloping line)
        float wide = 0.0f;    // how much of the ring round you is water
        // HOW BIG THE STILL WATER IS (user 2026-10-18: "ocean/wave noises play on small puddles"): 0 a puddle, 1 a lake
        // -- the app's count of wet samples round you; the lake's lapping is scaled by it, so one wet column 3 m off no
        // longer sounds like the shore of Tahoe
        float lakeSize = 1.0f;
        float swamp = 0.0f, desert = 0.0f;
        float snow = 0.0f;    // snow underfoot
        float high = 0.0f;    // height over the ground -- flying, or a summit
        // IN A CAVE (user 2026-10-26: "take the nature sounds out of the caves" + "find a more ambient cave sound thats
        // high quality") -- ForestApp::caveInside_: every bed of the outdoors goes, the cave's own comes in
        float cave = 0.0f;
        // THE GUST WHERE YOU STAND, 0..1 (TreeStream::gustAt -- the same field the crowns sway to; ~0.45 on average): the
        // leaves' rattle swells and falls with it
        float gust = 0.45f;
        // HOW MUCH OF THE WOOD ROUND YOU IS BROADLEAF (aspen), 0..1 (TreeStream::aspenShareNear, 40 m): a pine wood hisses
        // (wind_trees, wind in pines), an aspen stand flutters (leaves_wind) -- sound design #3, 2026-11-24
        float broad = 0.0f;
    };

    // THE GRAND CANYON'S OWN (a .vbplace with 'life songbirds' -- user 2026-10-30: "replace the ambient sound files in the
    // grand canyon and play high quality grand canyon type ambient sounds instead"): the pine wood's beds go -- its wind
    // in the trees and over the grass -- and the canyon's come in: a real desert canyon's air by day (its wind and its few
    // birds ringing off the walls), an open desert wind always, ravens calling now and then by day. The night keeps the
    // crickets, the river its own bed, height its high wind. tools/canyon_sound.py made the files. Opened by enableCanyon
    // once the place is known (the audio opens on its own task, before the map's .vbplace is read), never elsewhere.
    bool open(vb::AudioDevice &dev, const std::string &soundDir, float master, bool swampBeds) {
        master_ = master;
        dev_ = &dev, soundDir_ = soundDir;
        int n = 0;
        for (Bed &b : beds_) {
            if (b.swampOnly && !swampBeds) continue;   // the swamp's 20 MB only where there is a swamp
            if (b.canyonOnly) continue;                // ...the canyon's in the canyon (enableCanyon)
            // Quietly optional: the folder is not in git (see the header).
            const std::string path = soundDir + "/nature/" + b.file + ".mp3";
            if (!fileExists(path)) continue;
            n += b.bed.open(dev, path, b.gain * master);
        }
        // Going under is a moment, not a walk: the bed follows it in a third of
        // a second, and linearly -- the squared taper would hold it back.
        beds_[kUnderwater].bed.setFade(3.0f, false);
        // ...and the two one-shots that mark it
        if (splash_.open(dev)) {
            auto cue = [&](const char *f, float base) {
                const std::string path = soundDir + "/nature/" + f + ".mp3";
                return fileExists(path) ? splash_.load(path, base, 2, /*optional=*/true) : -1;
            };
            plunge_ = cue("underwater_plunge", 0.8f);
            bubbles_[0] = cue("underwater_bubbles_1", 0.55f);
            bubbles_[1] = cue("underwater_bubbles_2", 0.55f);
        }
        std::printf("  nature   %d bed(s) -- see sound/nature (Sonniss GDC bundles)\n", n);
        return n > 0;
    }
    // THE CANYON'S BEDS AND RAVENS, opened the first frame the place says so (see open) -- once
    void enableCanyon() {
        if (canyon_ || !dev_) return;
        canyon_ = true;
        int n = 0;
        for (Bed &b : beds_) {
            if (!b.canyonOnly) continue;
            const std::string path = soundDir_ + "/nature/" + b.file + ".mp3";
            if (fileExists(path)) n += b.bed.open(*dev_, path, b.gain * master_);
        }
        for (int i = 0; i < 2; ++i) {
            const std::string path = soundDir_ + "/nature/raven_" + std::to_string(i + 1) + ".mp3";
            ravens_[i] = fileExists(path) ? splash_.load(path, 0.5f, 2, /*optional=*/true) : -1;
        }
        std::printf("  nature   the canyon's own: %d bed(s), ravens %s\n", n, ravens_[0] >= 0 ? "yes" : "none");
    }
    bool any() const {
        for (const Bed &b : beds_)
            if (b.bed.active()) return true;
        return false;
    }
    bool has(const char *file) const {
        for (const Bed &b : beds_)
            if (b.bed.active() && std::string(b.file) == file) return true;
        return false;
    }
    void setMasterGain(float m) {
        master_ = m;
        for (Bed &b : beds_) b.bed.setMasterGain(b.gain * m);
    }
    // The plunge and the bubbles are one-shots, so they ride the SFX bus.
    void setSfxGain(float g) { splash_.gain = g; }
    // BEFORE THE DEVICE: every voice is made from the engine and must go first.
    void close() {
        for (Bed &b : beds_) b.bed.stop();
        splash_.close();
    }

    // The low-pass the rest of the mix wears while you are under, 0 = open.
    float muffleHz() const { return muffleHz_; }

    // How much of the snowy wood's bed is playing -- the bird bed gives way to
    // it, since winter/ carries its own ravens and chickadees.
    float winter() const { return winter_; }
    // How far into a cave's quiet the listener is, 0..1 (the bird bed and the life's calls give way to it)
    float cave() const { return cave_; }
    // The canyon's beds are playing (the app takes the wood's bird bed, its woods calls and the desert bed away)
    bool canyon() const { return canyon_; }
    // ...HOW MUCH, 0..1 (user 2026-10-31, the canyon merged into Tahoe: its sound only inside its square, eased over a
    // few seconds as you cross the edge -- a whole canyon place is always 1). setCanyonHere: where the listener is
    float canyonMix() const { return canyon_ ? canyonMix_ : 0.0f; }
    // --no-wind (fps.bat, 2026-11-09): the wind beds silent -- in the trees, over the open, at height, the canyon's
    void setWindOn(bool on) { calm_ = on ? 1.0f : 0.0f; }
    void setCanyonHere(bool in, bool snap = false) {
        canyonWant_ = in ? 1.0f : 0.0f;
        if (snap) canyonMix_ = canyonWant_;
    }

    void update(float dt, const Place &p, float hour, bool under) {
        // -- UNDER THE SURFACE ------------------------------------------------
        under_ += ((under ? 1.0f : 0.0f) - under_) * (1.0f - std::exp(-8.0f * dt));
        muffleHz_ = under_ > 0.01f ? 20000.0f * std::pow(350.0f / 20000.0f, under_) : 0.0f;
        if (under && !wasUnder_) {
            splash_.play(plunge_);
            bubbleIn_ = 2.5f;
        }
        wasUnder_ = under;
        if (under) {
            bubbleIn_ -= dt;
            if (bubbleIn_ <= 0.0f) {
                const int k = bubbles_[rand01() < 0.5f ? 0 : 1];
                splash_.play(k >= 0 ? k : bubbles_[0], 0.5f + 0.4f * rand01());
                bubbleIn_ = 4.0f + 6.0f * rand01();
            }
        }
        beds_[kUnderwater].bed.update(dt, under_);
        for (int i = 0; i < kBeds; ++i)
            if (i != kUnderwater) beds_[i].bed.setMuffle(muffleHz_);
        // ...and the world above is mostly lost through the water
        above_ = 1.0f - 0.75f * under_;
        // ...AND IN A CAVE THE OUTDOORS GOES ALTOGETHER, over a couple of seconds as you walk in, and the cave's own bed
        // comes in -- its air and its drips
        cave_ += (p.cave - cave_) * (1.0f - std::exp(-1.5f * dt));
        beds_[kCave].bed.update(dt, cave_ * (1.0f - under_));
        above_ *= 1.0f - cave_;

        const float night = lifeclock::night(hour);
        const float day = 1.0f - night;
        const float dry = 1.0f - p.desert;               // the desert keeps v1's own wind bed
        const float wet = 1.0f - 0.6f * p.water;         // water drowns the wind a little
        winter_ = p.snow;

        // wind: in the trees, over the open, and at height -- the three sum,
        // so standing at a wood's edge hears both halves of it
        // (the canyon: neither of the wood's two -- its own air and wind instead, and a raven every minute or two by day)
        canyonMix_ += (canyonWant_ - canyonMix_) * (1.0f - std::exp(-0.5f * dt));
        const float cm = canyonMix();
        const float notCanyon = 1.0f - cm;
        // (--no-wind, fps.bat 2026-11-09 "remove the wind from fps.bat": no wind to hear either -- calm_ is 0 then)
        level(kWindTrees, calm_ * p.woods * dry * (1.0f - 0.5f * p.swamp) * wet * notCanyon * (1.0f - 0.6f * p.broad), dt);
        level(kWindOpen, calm_ * (1.0f - p.woods) * dry * (1.0f - p.swamp) * wet * notCanyon, dt);
        // -- THE LEAVES RATTLED BY THE WIND (user 2026-11-24: "can you add a high quality sound for the leaves being
        //    rattled by the wind?") -- in the wood, over its wind: a quiet rustle in a lull, the whole rattle in a gust,
        //    following the gust the crowns sway to (Place::gust) -----------------------------------------------------------
        {
            const float g = clampf01((p.gust - 0.2f) / 0.6f);
            // (...louder in an aspen stand than among the pines, which keep a little of it -- their own needles' rattle)
            level(kLeaves, calm_ * p.woods * dry * (1.0f - 0.5f * p.swamp) * wet * notCanyon * (0.3f + 0.7f * g) *
                               (0.55f + 0.45f * p.broad), dt);
        }
        if (canyon_) {
            level(kCanyonDay, day * wet * cm, dt);
            level(kCanyonWind, calm_ * (0.55f + 0.45f * night) * wet * cm, dt);   // (the day's own bed carries a wind of its own)
            ravenIn_ -= dt * day * above_ * (cm > 0.5f ? 1.0f : 0.0f);
            if (ravenIn_ <= 0.0f) {
                const int k = ravens_[rand01() < 0.5f ? 0 : 1];
                if (k >= 0) splash_.play(k, 0.35f + 0.45f * rand01());   // near or far off down the walls
                ravenIn_ = 40.0f + 80.0f * rand01();
            }
        }
        level(kWindHigh, calm_ * clampf01(p.high + 0.35f * p.snow), dt);
        // the night: crickets everywhere it is warm and dry enough to have them
        level(kNight, night * (1.0f - 0.7f * p.desert) * (1.0f - p.swamp) * (1.0f - p.snow), dt);
        // water, split by whether it runs; a wide running line is a river
        const float river = clampf01((p.wide - 0.1f) / 0.3f);
        level(kLake, p.water * (1.0f - p.flow) * p.lakeSize, dt);
        level(kStream, p.water * p.flow * (1.0f - river), dt);
        level(kRiver, p.water * p.flow * river, dt);
        // the swamp, day and night
        level(kSwampDay, p.swamp * day, dt);
        level(kSwampNight, p.swamp * night, dt);
        // and snow underfoot
        level(kWinter, p.snow * (0.4f + 0.6f * p.woods) * (0.3f + 0.7f * day), dt);
    }

  private:
    static float clampf01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
    static bool fileExists(const std::string &p) {
        const DWORD a = ::GetFileAttributesA(p.c_str());
        return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
    }
    void level(int i, float target, float dt) { beds_[i].bed.update(dt, target * above_); }
    float rand01() {
        rng_ ^= rng_ << 13, rng_ ^= rng_ >> 17, rng_ ^= rng_ << 5;
        return float(rng_ & 0xFFFFFFu) / 16777216.0f;
    }

    enum { kWindTrees, kWindOpen, kWindHigh, kNight, kLake, kStream, kRiver, kSwampDay, kSwampNight, kWinter, kUnderwater, kCave,
           kCanyonDay, kCanyonWind, kLeaves, kBeds };
    struct Bed {
        const char *file;
        float gain;          // under the birds -- see the header
        bool swampOnly = false;
        bool canyonOnly = false;
        vb::Ambience bed;
    };
    // Same order as the enum.
    Bed beds_[kBeds] = {
        {"wind_trees", 0.52f},    // Ivo Vicic, wind in pines (winter textures)      -10 dB
        {"wind_open", 0.65f},     // Ivo Vicic, wind in grass, Velebit mountain       -8 dB
        {"wind_high", 1.0f},      // Soundrangers, harsh mountain wind               -4 dB
        {"night", 0.65f},         // Soundrangers, alpine forest crickets             -8 dB
        {"lake", 0.82f},          // Soundrangers, gentle lake lapping                -6 dB
        {"stream", 1.0f},         // Soundrangers, stream                             -4 dB
        {"river", 1.16f},         // Soundrangers, alpine river                       -3 dB
        {"swamp_day", 1.0f, true},    // TS Sound, Savannah wildlife refuge           -4 dB
        {"swamp_night", 1.16f, true}, // Soundrangers, swamp at night                 -3 dB
        {"winter", 1.3f},         // Articulated Sounds, Laurentian winter forest     -2 dB
        {"underwater", 1.3f},     // Ivo Vicic, underwater textures 81                -2 dB
        // the cave (2026-10-26): Pachamedias' San Pedro caves, Sorata, Bolivia (the air, its 62 Hz hum taken out) under
        // Soundrangers' cave drips -- tools/cave_bed.py
        {"cave", 1.0f},           //                                                 -4 dB
        // the Grand Canyon (2026-10-30, tools/canyon_sound.py): Faunethic's desert canyon in Jordan, its air and birds in
        // the walls' reverb -- the bird bed's place, so as loud as it; Soundrangers' desert wind under it
        {"canyon_day", 1.3f, false, true},    //                                     -2 dB
        {"canyon_wind", 0.65f, false, true},  //                                     -8 dB
        // the leaves in the wind (2026-11-24): Freesound 848978 "Wind rustling leaves through tree Cardiff" (gsparrysound,
        // CC0 -- game/sound/life/CREDITS.txt), its lows cut under 400 Hz (wind_trees has the roar), a 3 s seam, -20 LUFS
        {"leaves_wind", 0.82f},   //                                                 -6 dB
    };
    float master_ = 1.0f;
    float winter_ = 0.0f, cave_ = 0.0f;
    float calm_ = 1.0f;   // 0 = no wind beds at all (setWindOn(false): --no-wind)
    bool canyon_ = false;
    float canyonWant_ = 1.0f, canyonMix_ = 1.0f;   // (a whole canyon place: 1 from the start; a merged map sets it)
    float ravenIn_ = 20.0f;   // the first raven ~20 s in
    vb::AudioDevice *dev_ = nullptr;   // (kept for enableCanyon)
    std::string soundDir_;
    vb::Sfx splash_;
    int plunge_ = -1, bubbles_[2] = {-1, -1}, ravens_[2] = {-1, -1};
    float under_ = 0.0f, above_ = 1.0f, muffleHz_ = 0.0f, bubbleIn_ = 0.0f;
    bool wasUnder_ = false;
    uint32_t rng_ = 0x2545F491u;
};

}  // namespace v2
