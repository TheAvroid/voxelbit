// ===========================================================================
// platform/lifesound.h -- THE LIFE CALLS
// ===========================================================================
//
// (user 2026-09-30: "sound tied to each creature, so a quiet-looking place
//  still sounds alive" and "calls heard before the animal is seen", then "can
//  you get real creature sounds from the internet?")
//
// REAL RECORDINGS: game/sound/life/*.mp3, each trimmed to one call and
// levelled. The songbirds, owl, woodpecker, raven, tree frog, alligator,
// squirrel, fox, bee and crickets are Wikimedia Commons recordings (mostly
// xeno-canto; CC BY / CC BY-SA / public domain -- user 2026-09-30: "can you get
// higher quality life sounds"); the rest are the U.S. National Park Service
// Sound Gallery's (public domain). Who made each one is in CREDITS.txt there,
// and CC BY-SA needs that file to ship with them.
//
// HOW A CALL HAPPENS. Every quarter second the app hands over what is alive
// round the player (the same census --shot's V2_SHOT_LIFE prints). For each
// species with a voice, the ones inside its hearing range give it a chance to
// call -- per individual per minute, times its hour (lifeclock) -- and when it
// does, one of them is picked and the call plays at a level that falls off
// with its distance. A call heard at 60 m from an animal behind the trees is
// the "heard before it is seen". A species never talks over itself: a short
// gap follows each call.
//
// AND SOME CALLS BELONG TO THE PLACE, NOT TO A DRAWN ANIMAL: an owl in the
// dark woods, a woodpecker drumming by day, a raven over, an anhinga in the
// swamp, grasshoppers in the midday heat, the dawn chorus -- and crickets, a
// bed that rises with the night (one Ambience, like the desert's wind).
//
// AND THE SONNISS CALLS (user 2026-09-30, "implement the nature sounds into
// the environment"): coyotes at night, a goshawk over the woods, trees creaking,
// geese over water, nighthawks at dusk and a barn owl over the open, plus a
// second fox (a red fox's scream) and a Douglas squirrel. Those files live in
// game/sound/nature/ -- a `file` beginning "nature/" is read from there -- and
// that folder is not in git (see platform/soundscape.h). Missing = silent.
// The crickets bed hands over to the soundscape's own night when it has one.
// ---------------------------------------------------------------------------
#pragma once

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "ai/lifeclock.h"
#include "platform/audio.h"
#include "player/collide.h"

namespace v2 {

// NO CALLS OFF IN THE TREES (user 2026-11-20, asset.bat: "Im hearing a cacaw sound on the cardinal slot... not coming from
// the cardinal" -- the ambient raven, which is everywhere by day, and the goshawk, owls and geese with it): the asset editor
// sets this, and only the shown animal is heard. A global, not a member, so blink patches it in without a layout change
inline bool gLifeAmbientOff = false;
// THE BIRDS ON THE AMBIENCE SLIDER (user 2026-11-29: "the embient slider should control the bird sounds"): the life's own
// calls -- the songbirds and the rest singing from where they are, and the calls off in the trees -- times this, the
// ambience slider over its default (1 there, 0 at the bottom, at most 2; app_frame sets it every frame); a roar, a tree's
// crack, a splash stay on the effects alone
inline float gLifeCallAmb = 1.0f;

class LifeVoices {
  public:
    enum When : uint8_t { kAny, kDay, kNight, kDawnDusk, kDawn, kDark };   // (kDark: strictly after dark -- the owls')
    struct Voice {
        const char *what[4];   // census names that speak with it
        const char *file[4];   // takes, under game/sound/life
        int cue[4] = {-1, -1, -1, -1};
        int takes = 0;
        float perMin;          // per individual in range, per minute, at full activity
        float rangeM;
        When when;
        float gain;
        float gap;             // seconds of quiet after a call
        uint8_t place;         // 0 anywhere, 1 not the swamp, 2 the swamp only
        float quietUntil = 0.0f;
    };
    struct Ambient {
        const char *file[3];   // takes
        int cue[3] = {-1, -1, -1};
        int takes = 0;
        float perMin;
        When when;
        float gain;
        uint8_t where;         // 0 woods, 1 swamp, 2 desert, 3 anywhere, 4 open (not woods/swamp), 5 by water
        float quietUntil = 0.0f;
    };
    // "nature/x" is a Sonniss call under sound/nature; anything else is sound/life.
    static std::string path(const std::string &dir, const char *file) {
        return std::strncmp(file, "nature/", 7) == 0 ? dir + "/" + file + ".mp3" : dir + "/life/" + file + ".mp3";
    }

    // EDITED OR ADDED SOUNDS, LIVE (user 2026-11-20: "if I want to add or edit a sound make sure it compiles under blink"):
    // the takes whose files were saved over are decoded again (Sfx::reloadChanged), and a voice's take that was missing at
    // load and is there now is loaded into its next free slot -- a new goat_4.mp3 is heard without a restart. A take not
    // named in the table still needs its line here (a code edit: blink reloads that). Returns the takes touched.
    int reloadChanged(const std::string &dir) {
        int n = sfx_.reloadChanged();
        for (Voice &v : voices_)
            for (int k = 0; k < 4 && v.file[k]; ++k) {
                const std::string p = path(dir, v.file[k]);
                if (v.takes >= 4 || sfx_.hasPath(p)) continue;
                const int c = sfx_.load(p, v.gain, 3, /*optional=*/true);
                if (c >= 0) v.cue[v.takes++] = c, ++n;
            }
        return n;
    }

    // A CALL ADDED OR CHANGED IN THE CODE, HEARD WITHOUT A RESTART (user 2026-11-21: "the deer edit didnt compile?? can you
    // set it up so it compiles next time"): it had compiled -- blink refused it, the table was a fixed array member
    // (voices_[42] -> [43] = "LifeVoices changed size"). Now voiceTable() is code and voices_ a vector, so the class keeps
    // its size whatever the table holds; this builds the table again from the code that is loaded (twice a second, from
    // tick and deckCall) and adopts one that differs: takes already loaded kept, new ones decoded, the calls still sounding
    // re-pointed at their voice by name. Returns the takes decoded.
    int syncTable() {
        if (dir_.empty()) return 0;
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        if (now < syncAt_) return 0;
        syncAt_ = now + 0.5;
        std::vector<Voice> nv;
        voiceTable(nv);
        const uint64_t h = tableHash(nv);
        if (h == tableHash_) return 0;
        tableHash_ = h;
        int loaded = 0;
        for (Voice &v : nv) {
            const Voice *o = nullptr;
            for (const Voice &q : voices_)
                if (sameTakes(q, v)) { o = &q; break; }
            if (o) {
                for (int k = 0; k < 4; ++k) v.cue[k] = o->cue[k];
                v.takes = o->takes, v.quietUntil = o->quietUntil;
                continue;
            }
            for (int k = 0; k < 4 && v.file[k]; ++k) {
                const int c = sfx_.load(path(dir_, v.file[k]), v.gain, 3, /*optional=*/true);
                if (c >= 0) v.cue[v.takes++] = c, ++loaded;
            }
        }
        std::vector<int> to(follow_.size(), -2);   // -2 not the table's (the roar's), -1 gone, else the new index
        for (size_t i = 0; i < follow_.size(); ++i) {
            const Voice *f = follow_[i].voice;
            if (voices_.empty() || f < voices_.data() || f >= voices_.data() + voices_.size()) continue;
            to[i] = -1;
            for (size_t j = 0; j < nv.size(); ++j)
                if (f->what[0] && nv[j].what[0] && std::strcmp(f->what[0], nv[j].what[0]) == 0) { to[i] = int(j); break; }
        }
        voices_ = std::move(nv);
        for (size_t i = follow_.size(); i-- > 0;) {
            if (to[i] >= 0) follow_[i].voice = &voices_[size_t(to[i])];
            else if (to[i] == -1) follow_[i] = follow_.back(), follow_.pop_back();
        }
        std::printf("live: the life's calls reloaded from the code -- %d voices, %d take(s) decoded\n", int(voices_.size()), loaded);
        std::fflush(stdout);
        return loaded;
    }

    bool open(vb::AudioDevice &dev, const std::string &dir) {
        if (!sfx_.open(dev)) return false;
        dir_ = dir;
        voiceTable(voices_);
        tableHash_ = tableHash(voices_);
        int n = 0;
        for (Voice &v : voices_)
            for (int k = 0; k < 4 && v.file[k]; ++k) {
                const int c = sfx_.load(path(dir, v.file[k]), v.gain, 3, /*optional=*/true);
                if (c >= 0) v.cue[v.takes++] = c, ++n;
            }
        for (Ambient &a : ambient_)
            for (int k = 0; k < 3 && a.file[k]; ++k) {
                const int c = sfx_.load(path(dir, a.file[k]), a.gain, 2, /*optional=*/true);
                if (c >= 0) a.cue[a.takes++] = c, ++n;
            }
        // THE GRIZZLY'S ROAR -- not a call it makes on its own: roar() plays it
        // when a bear is provoked (see App's provoke path)
        // ...THE ATTACK, NEW (user 2026-11-18: "the bear sound is terrible.... when it attacks.. get a new one"): the old
        // roars were the Yellowstone carcass recording, its hiss 24 dB under the roar and the brightest thing in it. Now
        // studio-dry roars and a beast's attack from the Sonniss GDC bundles (RDGSFX002 Creatures, SmartSoundFX Monsters),
        // a bear's weight given them (down two semitones, +4 dB under 150 Hz), -16 LUFS -- under sound/nature (Sonniss: no
        // redistribution, git-ignored). (The old bear_roar_1..3 fallback is gone -- user 2026-11-21: "remove bear roar 1
        // and 2 and 3"; the files are in source/audio/removed/life)
        // (TWO TAKES since 2026-11-21 -- user: "when shooting a bear it has a call that sounds like a human... remove that
        //  call": bear_attack_3 was SmartSoundFX Monsters' "BEAST 01 Attack 08", a voice actor's monster scream -- not
        //  loaded; the file stays on disk. 1 and 2 are RDGSFX's creature roars)
        for (int k = 0; k < 2; ++k) {
            char nm[40];
            std::snprintf(nm, sizeof(nm), "nature/bear_attack_%d", k + 1);
            const int c = sfx_.load(path(dir, nm), kRoarGain, 2, /*optional=*/true);
            if (c >= 0) roar_[roars_++] = c, ++n;
        }
        // ...AND THE TROPICS' (2026-10-02): the silverback's roar when he charges, the
        // jaguar's snarl (the panther's too), and the silverback's CHEST BEAT
        for (int k = 0; k < 2; ++k) {
            char nm[32];
            std::snprintf(nm, sizeof(nm), "gorilla/gorilla_roar_%d", k + 1);
            int c = sfx_.load(path(dir, nm), kRoarGain, 2, /*optional=*/true);
            if (c >= 0) apeRoar_[apeRoars_++] = c, ++n;
            // (the jaguar's snarl is no longer loaded -- the cats are silent, 2026-10-04)
            std::snprintf(nm, sizeof(nm), "gorilla/gorilla_beat_%d", k + 1);
            c = sfx_.load(path(dir, nm), kRoarGain, 2, /*optional=*/true);
            if (c >= 0) beat_[beats_++] = c, ++n;
        }
        // A TREE COMING DOWN (user 2026-10-19: "find a high quality tree cracking noises that indicate that a tree is
        // falling"): Soundrangers' "Foley Elements Foliage" tree_falling_04 (Sonniss GDC 2018 bundle -- royalty-free, not
        // to be redistributed as files; sound/nature is gitignored), cut in two: the first cracks into the big one, and
        // the big one into the splintering -- loudness matched to -16 LUFS. treeFalls() plays one from the cut.
        for (int k = 0; k < 2; ++k) {
            char nm[40];
            std::snprintf(nm, sizeof(nm), "nature/tree_crack_%d", k + 1);
            const int c = sfx_.load(path(dir, nm), kCrackGain, 3, /*optional=*/true);
            if (c >= 0) crack_[cracks_++] = c, ++n;
        }
        // ...A SMALL TREE'S, AND THE THUDS (user 2026-10-19: "I need more variation in the sounds ... sounds for smaller
        // trees that fall. also I need a thud sound when the tree hits the ground") -- from the same Sonniss bundles
        // (scratchpad treesfx.py): small cracks = Matt Script "You Me & Debris" wood break, BlueZone "Wood" creaking
        // tree and crushing branches, Double Trouble "Wood Impacts" soft crack, the big take's first light cracks; big
        // thuds = Baxter "IMPACT" deep thud under Red Libraries "Bodyfall" dirt and InspectorJ "Wooden Fence" thuds,
        // the big take's crown settling after; small thuds = BlueZone log drop / InspectorJ knock over the dirt hit
        for (int k = 0; k < kSmallCracks; ++k) {
            char nm[48];
            std::snprintf(nm, sizeof(nm), "nature/tree_crack_small_%d", k + 1);
            const int c = sfx_.load(path(dir, nm), kCrackGain, 2, /*optional=*/true);
            if (c >= 0) smallCrack_[smallCracks_++] = c, ++n;
        }
        for (int k = 0; k < 2; ++k) {
            char nm[48];
            std::snprintf(nm, sizeof(nm), "nature/tree_thud_%d", k + 1);
            int c = sfx_.load(path(dir, nm), kThudGain, 2, /*optional=*/true);
            if (c >= 0) thud_[thuds_++] = c, ++n;
            std::snprintf(nm, sizeof(nm), "nature/tree_thud_small_%d", k + 1);
            c = sfx_.load(path(dir, nm), kThudGain, 2, /*optional=*/true);
            if (c >= 0) smallThud_[smallThuds_++] = c, ++n;
        }
        // -- THE LIFE MOVING, NOT ONLY CALLING (user 2026-11-24, sound design #5 -- "wingbeats when birds take off near
        //    you, deer crashing off through the brush, fish splashing in lakes"): life/moves -- wings_1..4 (Freesound CC0:
        //    Matteo_Fusi 843855 two bursts, sinewave1kHz 207387 pigeon take-off, 164477 birds flapping), splash_1..2
        //    (paulprit 507091/507092 fish jumping), bolt_1..3 (built from the game's own hoof and leaf steps, a bound
        //    through the brush fading off) -- all -20 LUFS, CREDITS.txt
        {
            auto bank = [&](const char *stem, int count, int *cues, int *got) {
                for (int k = 0; k < count; ++k) {
                    char nm[48];
                    std::snprintf(nm, sizeof(nm), "life/moves/%s_%d", stem, k + 1);
                    const int c = sfx_.load(path(dir, nm), 1.0f, 2, /*optional=*/true);
                    if (c >= 0) cues[(*got)++] = c, ++n;
                }
            };
            bank("wings", 4, wings_, &wingsN_);
            bank("bolt", 3, bolt_, &boltN_);
            bank("splash", 2, splash_, &splashN_);
        }
        crickets_.open(dev, dir + "/life/insects/crickets.mp3", kCricketGain, /*palindrome=*/true);
        std::printf("  life     %d call(s) from the NPS sound gallery -- see sound/life/CREDITS.txt\n", n);
        return n > 0;
    }
    // The soundscape has its own night (platform/soundscape.h) -- two cricket
    // beds over each other would only be a louder, muddier one.
    void dropCrickets() { crickets_.stop(); }
    // Under water (platform/soundscape.h's muffleHz) -- 0 = open.
    // what is in the way of a call (Sfx::occluder) -- the app's ridge and walls test
    void setOccluder(std::function<float(const float *, const float *)> f) { sfx_.occluder = std::move(f); }
    void setMuffle(float hz) {
        sfx_.setMuffle(hz);
        crickets_.setMuffle(hz);
    }
    void setGain(float g) {
        sfx_.gain = g;
        crickets_.setMasterGain(kCricketGain * g);
    }
    // -- A BEAR ROARS AT YOU (user 2026-09-30: "find me a bear sound where the
    //    bear roars ... high quality") -- NPS Yellowstone's grizzlies on a
    //    bison carcass, see CREDITS.txt. Played when one is provoked, `distM`
    //    away: loud up close, gone by kRoarRangeM.
    // ...WHOSE roar: `what` is the struck animal's name -- a gorilla roars as
    // its silverback comes, a jaguar or panther snarls; the rest are bears.
    void roar(const Vec3 &at, float distM, const char *what = "bear") {
        if (distM > kRoarRangeM) return;
        vb::duckAmbience(0.8f * (1.0f - distM / kRoarRangeM));   // (the beds step back for a roar near you)
        const std::string w = what ? what : "bear";
        if (w == "jaguar" || w == "panther") return;   // the cats are silent (2026-10-04)
        if (w == "wolf") { howl(at, distM); return; }   // a struck wolf howls, not a bear's roar (2026-10-28)
        const bool ape = w == "silverback" || w == "gorilla";
        // A STRUCK BEAR CALLS WITH ITS OWN VOICE (user 2026-11-21: "theres a bear call that plays when attacking the bear
        // thats not beeing played on asset.bat... investigate that sound and remove it... it sounds like a human"): the
        // attack takes left after bear_attack_3 went (RDGSFX's creature roars, nature/bear_attack_1..2) are designed
        // monster voices too. Now the provoked animal plays its OWN call -- the takes asset.bat plays (bear/bear_call_1..4
        // for the bear and the polar bear) -- and nothing if it has none. The silverback keeps his roar
        if (!ape) {
            for (const Voice &v : voices_) {
                if (v.takes == 0 || !named(v, w.c_str())) continue;
                roarNext_ = (roarNext_ + 1) % v.takes;
                const float p[3] = {at.x, at.y, at.z};
                const int id = sfx_.playAt(v.cue[roarNext_ % v.takes], 1.0f, p, kRoarRangeM, /*floor=*/0.25f);
                if (id) follow_.push_back({id, &v, at});
                return;
            }
            return;
        }
        const int *set = ape ? apeRoar_ : roar_;
        const int count = ape ? apeRoars_ : roars_;
        if (count == 0) return;
        roarNext_ = (roarNext_ + 1) % count;   // each provocation the next take
        const float p[3] = {at.x, at.y, at.z};
        // from the animal, and WITH it as it comes at you -- see follow_
        // (A BEAR AT HALF -- user 2026-11-20: "turn the bears volume down by 50% when its attacking.. its too loud"; the
        //  silverback's as it was)
        const int id = sfx_.playAt(set[roarNext_ % count], ape ? 1.0f : 0.5f, p, kRoarRangeM, /*floor=*/0.25f);
        if (id) follow_.push_back({id, ape ? &kApeVoice : &kRoarVoice, at});
    }
    // A TREE STARTS TO FALL, from where it was cut -- the next take each time, heard to kCrackRangeM (a felled tree's
    // crack carries; the level falls off with distance and turns with you, as the calls do -- see Sfx::playAt)
    // A tree under kSmallTreeM is a small one: a lighter crack (and thud), heard less far. Returns the crack's voice,
    // for treeLands to stop (0: none).
    int treeFalls(const Vec3 &at, float heightM) {
        const bool little = heightM < kSmallTreeM && smallCracks_ > 0;
        const int count = little ? smallCracks_ : cracks_;
        if (count == 0) return 0;
        int &next = little ? smallCrackNext_ : crackNext_;
        next = (next + 1) % count;
        const float p[3] = {at.x, at.y, at.z};
        return sfx_.playAt(little ? smallCrack_[next] : crack_[next], 1.0f, p, little ? kSmallRangeM : kCrackRangeM,
                           /*floor=*/0.1f);
    }
    // -- A BIRD FLUSHED, A DEER BOLTING, A FISH BREAKING THE SURFACE (sound design #5): each from where it happened, placed
    //    and fading with distance as the calls are (Sfx::playAt), the next take each time; a few near-simultaneous ones
    //    (a flock flushing together) are one sound, not a pile of them
    void wingsAt(const Vec3 &at) { moveAt(at, wings_, wingsN_, wingsNext_, wingsT_, 0.55f, 40.0f, 0.35f); }
    void boltAt(const Vec3 &at) { moveAt(at, bolt_, boltN_, boltNext_, boltT_, 0.9f, 90.0f, 0.8f); }
    void splashAt(const Vec3 &at) { moveAt(at, splash_, splashN_, splashNext_, splashT_, 0.6f, 50.0f, 0.4f); }
    void moveAt(const Vec3 &at, const int *cues, int count, int &next, float &lastT, float gain, float rangeM, float gapS) {
        if (count == 0 || t_ - lastT < gapS) return;
        if (distTo(at) > rangeM) return;
        lastT = t_;
        next = (next + 1) % count;
        const float p[3] = {at.x, at.y, at.z};
        sfx_.playAt(cues[next], gain, p, rangeM, /*floor=*/0.0f);
    }
    float distTo(const Vec3 &at) const {
        const float dx = at.x - eye_.x, dy = at.y - eye_.y, dz = at.z - eye_.z;
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    }
    // ...AND IT MEETS THE GROUND: the crack stops (a quick fade, Sfx::stopLive), the thud from where the trunk lies
    void treeLands(const Vec3 &at, float heightM, int crackVoice) {
        if (crackVoice) sfx_.stopLive(crackVoice);
        const bool little = heightM < kSmallTreeM && smallThuds_ > 0;
        const int count = little ? smallThuds_ : thuds_;
        if (count == 0) return;
        int &next = little ? smallThudNext_ : thudNext_;
        next = (next + 1) % count;
        const float p[3] = {at.x, at.y, at.z};
        sfx_.playAt(little ? smallThud_[next] : thud_[next], 1.0f, p, little ? kSmallRangeM : kCrackRangeM, /*floor=*/0.1f);
    }
    // THE SILVERBACK'S DISPLAY: the cupped hands on his chest -- the hollow
    // drumming carries a kilometre in a forest (Wikipedia), so a long range
    void display(const Vec3 &at, float distM) {
        if (beats_ == 0 || distM > kBeatRangeM) return;
        beatNext_ = (beatNext_ + 1) % beats_;
        const float p[3] = {at.x, at.y, at.z};
        const int id = sfx_.playAt(beat_[beatNext_], 1.0f, p, kBeatRangeM, /*floor=*/0.2f);
        if (id) follow_.push_back({id, &kApeVoice, at});
    }
    // A HUNTING PACK HOWLS AT YOU before it comes (user 2026-10-28: "make them howl near the player before they
    // attack") -- the night chorus's own wolf takes, from the pack and with it; the whole pack howls on one frame, so
    // one call (kHowlGapSec) for all of them
    void howl(const Vec3 &at, float distM) {
        if (t_ < howlQuietUntil_) return;
        for (const Voice &v : voices_) {
            if (v.takes == 0 || !named(v, "wolf")) continue;
            if (distM > v.rangeM) return;
            howlNext_ = (howlNext_ + 1) % v.takes;
            const float p[3] = {at.x, at.y, at.z};
            const int id = sfx_.playAt(v.cue[howlNext_], 1.0f, p, v.rangeM, /*floor=*/0.25f);
            if (id) follow_.push_back({id, &v, at});
            howlQuietUntil_ = t_ + kHowlGapSec;
            return;
        }
    }
    // THE ASSET EDITOR'S CALL (user 2026-11-18: "can you also add all the life sounds to the asset editor"): the shown
    // animal's own voice, at any hour and anywhere -- the voice whose census names hold `what`, its next take, from where it
    // stands. False: no voice of that name (the cats are silent, the fish too)
    // (`said`: the take played, "call 2 / 4: jay" -- asset.bat shows it on screen, user 2026-11-20: "label out each sound
    //  snippet in order on screen so I can see which sound is which")
    // THE HISS AS THE TONGUE COMES OUT (user 2026-11-21: "the snake should play the hissing sound as the tongue comes
    // out"): `tongues` = the snakes whose flick starts this frame (Bunnies::tongueOuts). One in range hisses from where it
    // is -- a chance each frame of the flick's first step, then the voice's quiet (its gap). Their random calls are off.
    void hissAt(const std::vector<LifeAt> &tongues, const Vec3 &eye) {
        if (tongues.empty()) return;
        uint32_t seed = (uint32_t(t_ * 1000.0f) + 0x5A55u) * 2654435761u;   // (as tick's)
        auto u = [&]() {
            seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
            return float(seed & 0xFFFFFFu) / 16777216.0f;
        };
        for (Voice &v : voices_) {
            if (v.takes == 0 || !named(v, "snake")) continue;
            for (const LifeAt &a : tongues) {
                if (t_ < v.quietUntil) return;
                const Vec3 d = a.p - eye;
                if (d.x * d.x + d.y * d.y + d.z * d.z > v.rangeM * v.rangeM || u() > 0.15f) continue;
                const float at[3] = {a.p.x, a.p.y, a.p.z};
                const int id = sfx_.playAt(v.cue[int(u() * float(v.takes)) % v.takes], 1.0f, at, v.rangeM);
                if (id) follow_.push_back({id, &v, a.p});
                v.quietUntil = t_ + v.gap * (0.7f + 0.6f * u());
                return;
            }
            return;
        }
    }
    bool deckCall(const char *what, const Vec3 &at, char *said = nullptr, size_t saidN = 0) {
        syncTable();
        for (Voice &v : voices_) {
            if (v.takes == 0 || !named(v, what)) continue;
            deckNext_ = (deckNext_ + 1) % v.takes;
            if (said && saidN) {
                const char *f = deckNext_ < 4 && v.file[deckNext_] ? v.file[deckNext_] : "?";
                const char *leaf = std::strrchr(f, '/');
                std::snprintf(said, saidN, "call %d / %d:  %s", deckNext_ + 1, v.takes, leaf ? leaf + 1 : f);
            }
            const float p[3] = {at.x, at.y, at.z};
            const int id = sfx_.playAt(v.cue[deckNext_], v.gain, p, std::max(v.rangeM, 40.0f), /*floor=*/0.3f);
            if (id) deckIds_.push_back(id);
            return id != 0;
        }
        return false;
    }
    // ...AND HUSHED ON A SWITCH (user 2026-11-19: "when on the turkey tab it plays the turkey sound, but when I change to a
    // different animal slot it keeps playing the turkey... sounds should stop when I switch to a new animal"): every call
    // still sounding -- the deck's own and any the census started -- faded out now
    void hushAll() {
        for (const int id : deckIds_)
            if (sfx_.liveAlive(id)) sfx_.stopLive(id);
        deckIds_.clear();
        for (const Follow &f : follow_)
            if (sfx_.liveAlive(f.id)) sfx_.stopLive(f.id);
        follow_.clear();
    }
    // WHERE YOU ARE LISTENING FROM -- the eye and the way it looks; every call
    // below is placed against it (user 2026-09-30: "make it surround sound")
    void setListener(const Vec3 &eye, const Vec3 &front) {
        const float p[3] = {eye.x, eye.y, eye.z}, f[3] = {front.x, front.y, front.z};
        sfx_.setListener(p, f);
    }
    // BEFORE THE DEVICE: every voice is made from the engine and must go first.
    void close() { crickets_.stop(); sfx_.close(); }

    // `woods` 0..1 how wooded it is where you stand, `swamp` / `desert` their mixes,
    // `water` how near open water is (the soundscape's probe).
    void tick(float dt, const Vec3 &eye, float hour, const std::vector<LifeAt> &who, float woods, float swamp,
              float desert, float water = 0.0f, float tropics = 0.0f) {
        t_ += dt;
        eye_ = eye;
        syncTable();   // (a call added in the code, live -- see syncTable)
        // -- EVERY CALL STILL SOUNDING, FROM WHERE ITS ANIMAL IS NOW -----------
        // (user 2026-10-01: "make the sound louder or quiter depending on the
        //  distance of the life from the player".) A call used to be levelled
        // once, when it started; now Sfx re-levels it every frame (see
        // Sfx::updateLive), and the source moves with the animal: the nearest
        // of its kind within kFollowM of where it last was. One that cannot be
        // found -- out of the census, gone -- stays where it was heard last.
        for (size_t i = 0; i < follow_.size();) {
            Follow &f = follow_[i];
            if (!sfx_.liveAlive(f.id)) {
                follow_[i] = follow_.back();
                follow_.pop_back();
                continue;
            }
            const LifeAt *best = nullptr;
            float bestD2 = kFollowM * kFollowM;
            for (const LifeAt &a : who) {
                if (!named(*f.voice, a.what)) continue;
                const float dx = a.p.x - f.at.x, dy = a.p.y - f.at.y, dz = a.p.z - f.at.z;
                const float d2 = dx * dx + dy * dy + dz * dz;
                if (d2 < bestD2) bestD2 = d2, best = &a;
            }
            if (best) {
                f.at = best->p;
                const float p[3] = {f.at.x, f.at.y, f.at.z};
                sfx_.moveLive(f.id, p);
            } else {
                // -- ITS ANIMAL IS GONE, SO IS ITS CALL (user 2026-10-01: "the
                //    moose soundtrack keeps playing even after it dies. make sure
                //    that lifes sound effects stop playing if they die") --------
                // The census holds every live animal of the population, near or
                // far, and a kill empties the slot at once -- so a caller that is
                // no longer in it was killed (or despawned). Its call fades out
                // over a few frames rather than cutting with a click.
                sfx_.stopLive(f.id);
                follow_[i] = follow_.back();
                follow_.pop_back();
                continue;
            }
            ++i;
        }
        sfx_.updateLive();
        crickets_.update(dt, lifeclock::night(hour) * (1.0f - 0.7f * desert) * (1.0f - 0.5f * swamp));
        if (!sfx_.ready()) return;
        acc_ += dt;
        if (acc_ < kTickSec) return;
        const float step = acc_;
        acc_ = 0.0f;
        uint32_t seed = uint32_t(t_ * 1000.0f) * 2654435761u;
        auto u = [&]() {
            seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
            return float(seed & 0xFFFFFFu) / 16777216.0f;
        };
        for (Voice &v : voices_) {
            if (v.takes == 0 || t_ < v.quietUntil) continue;
            if (named(v, "snake")) continue;   // (the snakes hiss with their tongue -- hissAt)
            if (v.place == 1 && swamp > 0.5f) continue;
            if (v.place == 2 && swamp < 0.5f) continue;
            float act = activity(v.when, hour);
            // -- THE SONGBIRDS' DAY (user 2026-11-24: "fix the song birds daily curve"): kDay's curve made noon busier
            //    than dawn (0.77 to 0.67); real songbirds are loudest at dawn, quiet at midday, with a lesser evening song.
            //    2.2x round 06:00, 2.5x round 19:00 (its base is low by then), 0.6x in the midday lull -- the songbirds only (the rest keep kDay's) --
            {
                const bool song = named(v, "songbird") || named(v, "cardinal") || named(v, "robin") || named(v, "blue bird") ||
                                  named(v, "wren");
                if (song)
                    act *= (1.0f + 1.2f * lifeclock::bump(hour, 6.2f, 2.2f) + 1.5f * lifeclock::bump(hour, 19.2f, 2.0f)) *
                            (1.0f - 0.4f * lifeclock::bump(hour, 13.5f, 4.0f));
            }
            if (act <= 0.02f) continue;
            int inRange = 0;
            const LifeAt *pick = nullptr;
            float pickD = 0.0f;
            for (const LifeAt &a : who) {
                if (!named(v, a.what)) continue;
                const float dx = a.p.x - eye.x, dy = a.p.y - eye.y, dz = a.p.z - eye.z;
                const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (d > v.rangeM) continue;
                ++inRange;
                if (!pick || u() < 1.0f / float(inRange)) pick = &a, pickD = d;   // one of them, evenly
            }
            if (!pick) continue;
            // ...THE SONGBIRDS SING AS OFTEN AS REAL ONES (user 2026-11-21: "it seems like the sounds dont play enough compared
            // to real life"): 5 songs a minute each (was 0.5 -- a robin or cardinal sings every 5-10 s at the chorus), and up
            // to 20 of them counted in range (the rest of the life keeps 10): one bird ~every 15 s, a wood near-continuous
            const int cap = named(v, "songbird") || named(v, "cardinal") || named(v, "robin") || named(v, "blue bird") ||
                                    named(v, "wren") ? 20 : 10;
            const float n = float(inRange < cap ? inRange : cap);
            if (u() > n * v.perMin / 60.0f * step * act) continue;
            (void)pickD;   // the level is Sfx's now, from the distance every frame
            // FROM THE ANIMAL THAT MADE IT, and with it -- see Sfx::playAt, follow_
            const float at[3] = {pick->p.x, pick->p.y, pick->p.z};
            const int id = sfx_.playAt(v.cue[int(u() * float(v.takes)) % v.takes], gLifeCallAmb, at, v.rangeM);
            if (id) follow_.push_back({id, &v, pick->p});
            v.quietUntil = t_ + v.gap * (0.7f + 0.6f * u());
        }
        for (Ambient &a : ambient_) {
            if (gLifeAmbientOff) break;   // (the asset editor: its animal speaks alone -- see gLifeAmbientOff)
            if (a.takes == 0 || t_ < a.quietUntil) continue;
            const float place = a.where == 0 ? woods * (1.0f - desert) : a.where == 1 ? swamp
                              : a.where == 2 ? desert : a.where == 4 ? (1.0f - woods) * (1.0f - swamp)
                              : a.where == 5 ? water : 1.0f;
            // ...NONE OF THEM IN THE TROPICS (user 2026-10-02: "get rid of the
            // songbirds from the tropics"): the dawn chorus, the woodpecker and the
            // rest are a temperate wood's -- an owl or a coyote over Kualoa likewise
            const float act = activity(a.when, hour) * place * (1.0f - tropics);
            if (act <= 0.02f || u() > a.perMin / 60.0f * step * act) continue;
            // somewhere off in the trees -- and now from SOMEWHERE: a bearing
            // of its own, 30-70 m out, a little above the eye
            const float ang = 6.2831853f * u(), dist = 30.0f + 40.0f * u();
            const float at[3] = {eye.x + std::sin(ang) * dist, eye.y + 2.0f + 6.0f * u(), eye.z + std::cos(ang) * dist};
            // ...AND AS LOUD AS THAT IS FAR (it was a random 0.35-0.8): the
            // place stays put, so walking toward it brings it up. Over
            // kAmbientRangeM, 30-70 m comes out 0.64-0.28 of `kAmbientG`.
            sfx_.playAt(a.cue[int(u() * float(a.takes)) % a.takes], kAmbientG * gLifeCallAmb * (0.85f + 0.3f * u()), at,
                        kAmbientRangeM);
            a.quietUntil = t_ + 8.0f;
        }
    }

  private:
    int deckNext_ = 0;   // (deckCall's take in turn)
    std::vector<int> deckIds_;   // (deckCall's calls, for hushAll)
    static bool named(const Voice &v, const char *what) {
        for (int k = 0; k < 4 && v.what[k]; ++k)
            if (std::strcmp(v.what[k], what) == 0) return true;
        return false;
    }
    static float activity(When w, float h) {
        switch (w) {
        case kDay: return lifeclock::diurnal(h) * lifeclock::chorus(h) * 1.4f;
        case kNight: return lifeclock::night(h);
        case kDark: return lifeclock::dark(h);
        case kDawnDusk: return lifeclock::crepuscular(h);
        case kDawn: return lifeclock::bump(h, 6.0f, 2.5f);
        default: return 1.0f;
        }
    }
    static constexpr float kTickSec = 0.25f;
    static constexpr float kCricketGain = 0.35f;
    static constexpr float kRoarGain = 1.0f, kRoarRangeM = 140.0f, kBeatRangeM = 180.0f;
    static constexpr float kCrackGain = 1.0f, kCrackRangeM = 160.0f;
    static constexpr float kThudGain = 1.0f, kSmallRangeM = 110.0f, kSmallTreeM = 15.0f;
    static constexpr int kSmallCracks = 4;
    static constexpr float kAmbientRangeM = 150.0f, kAmbientG = 1.1f;
    // How far a calling animal may have moved between two frames and still be
    // taken for the same one -- a charging bear is ~10 m/s, so this is ample.
    static constexpr float kFollowM = 6.0f;
    struct Follow {
        int id;
        const Voice *voice;   // whose names it answers to
        Vec3 at;
    };
    std::vector<Follow> follow_;
    // (the polar bear the bear's in every sound -- user 2026-11-21: "make sure to set up the polar bear in the same way as
    //  the bear sounds": its roar follows it as the bear's does, and the bear's calls and the cubs' are its own)
    static inline const Voice kRoarVoice{{"bear", "polar bear", nullptr, nullptr}, {}, {}, 0, 0.0f, 0.0f, kAny, 0.0f, 0.0f, 0};
    int roar_[3] = {-1, -1, -1};
    int crack_[2] = {-1, -1};
    int wings_[4] = {-1, -1, -1, -1}, bolt_[3] = {-1, -1, -1}, splash_[2] = {-1, -1};   // (life/moves -- wingsAt and the rest)
    int wingsN_ = 0, boltN_ = 0, splashN_ = 0, wingsNext_ = 0, boltNext_ = 0, splashNext_ = 0;
    float wingsT_ = -1e9f, boltT_ = -1e9f, splashT_ = -1e9f;
    Vec3 eye_{0.0f, 0.0f, 0.0f};   // (the listener, as tick last had it -- moveAt's range)
    int cracks_ = 0, crackNext_ = 0;
    int smallCrack_[kSmallCracks] = {-1, -1, -1, -1};
    int smallCracks_ = 0, smallCrackNext_ = 0;
    int thud_[2] = {-1, -1}, smallThud_[2] = {-1, -1};
    int thuds_ = 0, thudNext_ = 0, smallThuds_ = 0, smallThudNext_ = 0;
    int roars_ = 0, roarNext_ = 0;
    static constexpr float kHowlGapSec = 4.0f;   // see howl
    float howlQuietUntil_ = -1.0f;
    int howlNext_ = 0;
    static inline const Voice kApeVoice{{"silverback", "gorilla", nullptr, nullptr}, {}, {}, 0, 0.0f, 0.0f, kAny, 0.0f, 0.0f, 0};
    int apeRoar_[2] = {-1, -1}, beat_[2] = {-1, -1};
    int apeRoars_ = 0, beats_ = 0, beatNext_ = 0;

    vb::Sfx sfx_;
    vb::Ambience crickets_;
    float t_ = 0.0f, acc_ = 0.0f;
    // THE CALLS -- built into voices_ by open() and again by syncTable() (see there): add a line and it is heard live
    std::vector<Voice> voices_;
    std::string dir_;
    uint64_t tableHash_ = 0;
    double syncAt_ = 0.0;
    static bool sameStr(const char *a, const char *b) { return a == b || (a && b && std::strcmp(a, b) == 0); }
    static bool sameTakes(const Voice &a, const Voice &b) {
        for (int k = 0; k < 4; ++k)
            if (!sameStr(a.file[k], b.file[k])) return false;
        return a.gain == b.gain;
    }
    static uint64_t tableHash(const std::vector<Voice> &t) {
        uint64_t h = 1469598103934665603ull;
        auto mix = [&](const void *p, size_t n) {
            for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const unsigned char *>(p)[i]) * 1099511628211ull;
        };
        auto str = [&](const char *s) { if (s) mix(s, std::strlen(s)); mix("|", 1); };
        for (const Voice &v : t) {
            for (int k = 0; k < 4; ++k) str(v.what[k]);
            for (int k = 0; k < 4; ++k) str(v.file[k]);
            const float f[5] = {v.perMin, v.rangeM, v.gain, v.gap, float(v.when) + 16.0f * float(v.place)};
            mix(f, sizeof f);
        }
        return h;
    }
    static void voiceTable(std::vector<Voice> &out) {
        // (SONGBIRDS HEARD AS FAR AS REAL ONES -- user 2026-11-24, "do they match the real life sound ranges?" -> "yes": point
        //  counts hear forest songbirds out to 100-200 m, so 120 m for the songbird, bluebird and wren, 150 for the robin
        //  and cardinal; was 60/70. The far ones come in dull through the air -- Sfx::air)
        out = {
        // (3 SONGS A MINUTE EACH, NOT 5 -- user 2026-11-24, asked whether the birds sing as often as real ones: ~1.5 songs a
        //  second mid-morning in a dense wood was about 1.5-2x a real wood's, near non-stop; "yes" to bringing it down)
        // (25% QUIETER -- user 2026-11-25: "the bird song is constant and loud" -> "make it 25% more silent, maybe by
        //  extending the time of silence between calls": every songbird row 3 -> 2.25 songs a minute and 1.2 -> 1.6 s of
        //  quiet after each song; the dawn chorus 1.2 -> 0.9 a minute)
        // (25% FEWER SONGS -- user 2026-12-03: "reduce the bird song frequency by 25% across all bats": every songbird row
        //  2.25 -> 1.6875 songs a minute, the dawn chorus 0.9 -> 0.675 -- one table, so every launcher)
        {{"songbird", "flock", nullptr, nullptr}, {"robin/robin", "songbird/jay", "songbird/sparrow", "songbird/thrush"}, {}, 0, 1.6875f, 120.0f, kDay, 0.55f, 1.6f, 0},
        // ...EACH PERCHED SONGBIRD ITS OWN SPECIES' SONG (user 2026-11-20: "match each bird with their correct calls.... the red
        // bird is the cardinal... the black bird is the robin... and the blue bird is... a blue bird"): xeno-canto field
        // recordings (CC BY-SA, CREDITS.txt; the robin and bluebird re-picked for clarity, "sound terrible"), whole song phrases
        // cut and levelled -20 LUFS; heard from the bird singing (birdCensusName names species 0-2)
        {{"cardinal", "northern cardinal", nullptr, nullptr}, {"cardinal/cardinal_song_1", "cardinal/cardinal_song_2", "cardinal/cardinal_song_3", "cardinal/cardinal_song_4"}, {}, 0, 1.6875f, 150.0f, kDay, 0.55f, 1.6f, 0},
        {{"robin", "american robin", nullptr, nullptr}, {"robin/robin_song_1", "robin/robin_song_2", "robin/robin_song_3", "robin/robin_song_4"}, {}, 0, 1.6875f, 150.0f, kDay, 0.55f, 1.6f, 0},
        {{"blue bird", "bluebird", nullptr, nullptr}, {"bluebird/bluebird_song_1", "bluebird/bluebird_song_2", "bluebird/bluebird_song_3", "bluebird/bluebird_song_4"}, {}, 0, 1.6875f, 120.0f, kDay, 0.55f, 1.6f, 0},
        // (THE WREN SINGS THE USER'S WREN -- user 2026-11-23: "take wren.mp3 from the desktop... play the yellow version
        //  with this sound", then "call the yellow bird wren": its 30 s cut at its silences into four phrases, -20 LUFS as
        //  the others -- sound/life/wren, the original in source/audio/wren_user)
        {{"wren", nullptr, nullptr, nullptr}, {"wren/wren_song_1", "wren/wren_song_2", "wren/wren_song_3", "wren/wren_song_4"}, {}, 0, 1.6875f, 120.0f, kDay, 0.55f, 1.6f, 0},
        // THE FROG SAYS RIBBIT (user 2026-10-11: "find me a better high quality frog sound. like a
        // ribbet"): three takes of one clean close call -- as recorded, 6 % higher, 7 % lower -- in place
        // of the spring-peeper chorus and the pig frog's grunt (neither a Sierra frog). See CREDITS.txt.
        {{"frog", nullptr, nullptr, nullptr}, {"frog/frog_ribbit_1", "frog/frog_ribbit_2", "frog/frog_ribbit_3", nullptr}, {}, 0, 3.0f, 40.0f, kNight, 0.5f, 2.0f, 1},
        {{"frog", nullptr, nullptr, nullptr}, {"frog/frog_ribbit_2", "frog/frog_ribbit_3", "frog/frog_ribbit_1", nullptr}, {}, 0, 3.0f, 45.0f, kAny, 0.55f, 1.5f, 2},
        // (THE EVERGLADES' OWN, user 2026-11-20: "can you find an alligator sound" -- none in the Sonniss bundles; the NPS Sound
        //  Gallery's American alligator, Everglades NP -- its low growls, public domain, four takes; alligator.mp3 was the one)
        {{"alligator", nullptr, nullptr, nullptr}, {"alligator/alligator_growl_1", "alligator/alligator_growl_2", "alligator/alligator_growl_3", "alligator/alligator_growl_4"}, {}, 0, 0.5f, 80.0f, kAny, 0.9f, 20.0f, 0},
        // THE DEER'S OWN (user 2026-09-30: "find a high quality deer sound ... isolate
        // the deer sound from the background"): a white-tailed buck's alarm SNORT,
        // the whitetail's best-known call (kvgarlic, Freesound, CC0 -- see
        // CREDITS.txt). The elk's bugle stays for the moose only.
        // ...THE SONNISS ALARM BARK (user 2026-11-20: "download all the sounds from sonnis for the animals and apply it"): Ivo
        // Vicic's roe deer barking (GDC 2018 bundle, parabolic), four barks -- the buck's and the doe's alarm, in place of kvgarlic's snort (deer_1/2, kept on disk;
        // a clone without sound/nature hears no deer)
        // ...THE BUCK AND THE DOE EACH THEIR OWN (user 2026-11-21: "find the doe and buck sounds on the desktop and implement
        // them into earth.bat and asset.bat"): the user's buck.mp3 / doe.mp3 (source/audio/deer_user), three calls each cut
        // whole at the silences, -18 LUFS. The buck's census name is "buck", the doe's "deer". (The Sonniss roe deer barks,
        // nature/deer_bark_1..4, stay on disk.)
        {{"buck", nullptr, nullptr, nullptr}, {"deer/buck_call_1", "deer/buck_call_2", "deer/buck_call_3", nullptr}, {}, 0, 0.3f, 110.0f, kDawnDusk, 0.7f, 25.0f, 0},
        {{"deer", "doe", nullptr, nullptr}, {"deer/doe_call_1", "deer/doe_call_2", "deer/doe_call_3", nullptr}, {}, 0, 0.3f, 110.0f, kDawnDusk, 0.7f, 25.0f, 0},
        // (and the ELK itself, 2026-10-02 -- the bugle is its own call)
        {{"moose", "elk", nullptr, nullptr}, {"elk/elk", nullptr, nullptr, nullptr}, {}, 0, 0.3f, 90.0f, kDawnDusk, 0.7f, 25.0f, 0},
        // THE ADULT BEAR (user 2026-09-30: "higher quality bear sounds"; again 2026-11-17: "find me a better high quality
        // bear sound. along with cub sounds") -- a Yellowstone grizzly's grunts (NPS / MSU Acoustic Atlas, public domain)
        // and a grizzly's growl (Nivatius, CC0) for the two growls, the two NPS Yosemite huffing runs kept; see
        // CREDITS.txt. The roars (bear_roar_1..3, provoked) are new too.
        // (THE BEAR'S NEW CALLS -- user 2026-11-18: "the bear sounds sound terrible.... find a better bear sound": Yle's zoo brown
        //  bears growling (CC BY 4.0) and a wild black bear (CC0), lightly cleaned -- CREDITS.txt; the old growls and huffs kept)
        {{"bear", "polar bear", nullptr, nullptr}, {"bear/bear_call_1", "bear/bear_call_2", "bear/bear_call_3", "bear/bear_call_4"}, {}, 0, 0.6f, 60.0f, kAny, 0.85f, 12.0f, 0},
        // ...THE CUB'S OWN (2026-11-17): a real bear cub crying and bawling -- Yle Arkisto's recording (CC BY 4.0), four
        // takes; it used to borrow the adult's old "bear" take
        {{"cub", "bear cub", "polar bear cub", nullptr}, {"bear/cub_1", "bear/cub_2", "bear/cub_3", "bear/cub_4"}, {}, 0, 0.8f, 45.0f, kAny, 0.7f, 8.0f, 0},
        // THE CHICKEN FAMILY (user 2026-11-17: "find high quality chicken sounds, chick sounds, and rooster sounds for our
        // very own chicken family"): the hens' clucks and murmurs, the chicks' peeping close by, the rooster's crow carrying
        // across the valley -- all Freesound CC0 (CREDITS.txt), cleaned and levelled
        {{"chicken", nullptr, nullptr, nullptr}, {"chicken/hen_1", "chicken/hen_2", "chicken/hen_3", "chicken/hen_4"}, {}, 0, 1.2f, 35.0f, kDay, 0.55f, 3.0f, 0},
        {{"baby chick", nullptr, nullptr, nullptr}, {"chicken/chick_1", "chicken/chick_2", "chicken/chick_3", "chicken/chick_4"}, {}, 0, 2.0f, 18.0f, kDay, 0.45f, 2.0f, 0},
        {{"rooster", nullptr, nullptr, nullptr}, {"chicken/rooster_1", "chicken/rooster_2", "chicken/rooster_3", "chicken/rooster_4"}, {}, 0, 0.5f, 180.0f, kDay, 0.7f, 18.0f, 0},
        // (SOUND 1 OUT -- user 2026-11-22: "on the squirrel remove sound 1, keep sound 2": the British Library grey squirrel
        //  (squirrel/squirrel) gone, the Sonniss Douglas squirrel kept; file kept on disk)
        // (...AND THREE MORE -- same day, "find me more high quality squirrel sounds": Sonniss holds no other squirrel than
        //  the Douglas one, so Freesound CC0 -- TheKingOfGeeks360's eastern grey squirrel chatter, close, and
        //  genghisattenborough's grey squirrel alarm calls; cut by tools/cut_calls.py to 1.5 s, -18 LUFS, CREDITS.txt)
        // (CALL 4 OUT -- user 2026-11-22: "the squrirel call 3 and 4 are the same... remove the 4th one": chatter_3, the same alarm
        //  recording as chatter_2; file kept)
        {{"squirrel", nullptr, nullptr, nullptr}, {"nature/squirrel_douglas_1", "squirrel/squirrel_chatter_1", "squirrel/squirrel_chatter_2", nullptr}, {}, 0, 1.2f, 35.0f, kDay, 0.5f, 6.0f, 0},
        // (THE MOUSE'S SQUEAKS REMOVED -- user 2026-11-22: "remove all the mouse sounds"; the takes stay in sound/life/rat)
        // THE MOUSE'S OWN (same day: "grab the mouse sound from the desktop... break it up into peices for the mouse"): the
        // user's mouse.mp3 (source/audio/mouse), its four squeak runs cut whole -- 4.3, 6.1, 7.5 and 9.9 s, 0.8-1.4 s each,
        // high-passed 200 Hz, -18 LUFS; heard close, by day and by night
        {{"mouse", "rat", nullptr, nullptr}, {"mouse/mouse_1", "mouse/mouse_2", "mouse/mouse_3", "mouse/mouse_4"}, {}, 0, 1.0f, 15.0f, kAny, 0.45f, 5.0f, 0},
        // THE RED FOX'S NEW CALLS (user 2026-11-18: "update earth.bat ... use our redfox. find high quality fox sounds"): a
        // red fox's scream, twice (craigsays), an urban fox's bark at night (qubodup) and its call (timsc) -- Freesound CC0,
        // the loudest calls cut and levelled to -18 LUFS (CREDITS.txt). Was {"fox", "nature/fox_scream_1", "..._2"}
        {{"red fox", nullptr, nullptr, nullptr}, {"fox/fox_call_1", "fox/fox_call_2", "fox/fox_call_3", "fox/fox_call_4"}, {}, 0, 0.4f, 90.0f, kNight, 0.6f, 25.0f, 0},
        // THE RACCOON (same day: "raccoons. find high quality raccoon sounds"): TRP's Toronto backyard raccoons -- barks,
        // screeches and squeals at night (Freesound CC0, CREDITS.txt), heard across a clearing, after dark
        {{"raccoon", nullptr, nullptr, nullptr}, {"raccoon/raccoon_1", "raccoon/raccoon_2", "raccoon/raccoon_3", "raccoon/raccoon_4"}, {}, 0, 0.6f, 60.0f, kNight, 0.6f, 8.0f, 0},
        // THE WILD TURKEY (same day: "add in the turkey. find high quality noises for the turkey"): a tom's gobble, four
        // takes (JarredGibb's 96 kHz gobbles, TheKingOfGeeks360's close one -- Freesound CC0), carrying through the wood by day
        {{"turkey", nullptr, nullptr, nullptr}, {"turkey/turkey_1", "turkey/turkey_2", "turkey/turkey_3", "turkey/turkey_4"}, {}, 0, 0.7f, 140.0f, kDay, 0.65f, 10.0f, 0},
        // THE MOUNTAIN GOAT (user 2026-11-20: "add the mountain goat to the assets.bat ... also add a high quality goat
        // sound"): seenms's bleating goats (96 kHz, Freesound CC BY 4.0 -- CREDITS.txt), four bleats cut and levelled to
        // -18 LUFS; by day (asset.bat's deck calls it -- deckVoiceFor "goat")
        // ...HEARD (user 2026-12-08: "can you add goat sound effect to the goats" -- 0.5 a minute each at 80 m, and a goat
        //  alone now, was a bleat every two minutes or so): 2 a minute each, out to 120 m
        {{"goat", "mountain goat", nullptr, nullptr}, {"goat/goat_1", "goat/goat_2", "goat/goat_3", "goat/goat_4"}, {}, 0, 2.0f, 120.0f, kDay, 0.6f, 8.0f, 0},
        // THE BEAVER (user 2026-11-20: "add a high quality beaver sound", then of the gnawing: "sound terrible try again"):
        // its TAIL SLAP on the water, the warning every beaver pond knows -- kyles's big hand slaps on water (Freesound CC0,
        // CREDITS.txt), four slaps pitched down three semitones for the broad tail, the low end lifted, a faint echo off the
        // far shore, -16 LUFS; carries across a pond, at dusk and through the night
        {{"beaver", nullptr, nullptr, nullptr}, {"beaver/beaver_1", "beaver/beaver_2", "beaver/beaver_3", "beaver/beaver_4"}, {}, 0, 0.5f, 150.0f, kNight, 0.7f, 12.0f, 0},
        // THE SONNISS GDC BUNDLES' ANIMALS (user 2026-11-20: "download all the sounds from sonnis for the animals and apply it
        // to animals in the game. apply it to the asset editor as well"): each cut by tools/cut_calls.py from the bundles'
        // own recordings (source/audio/sonniss/<animal>), levelled -18 LUFS, under sound/nature (Sonniss: royalty-free for
        // games, no credit asked, not redistributed on their own -- git-ignored). Animals that had no voice before:
        //   horse -- G4F SFX "Horses" (whinnies, a snort)        cow -- Sound Ex Machina "Animal Farm" (moos)
        //   eagle -- Soundmind "Predatory Birds" (bald eagle)    wild boar -- Coll Anderson "Pig" + SoundBits (grunts, snorts)
        //   camel -- Articulated Sounds "Camel Growl"            snakes -- Gamemaster Audio "Animal Sounds" (a hiss)
        //   walrus -- SoundBits "Collected Animals" (seals)      flamingo -- SoundBits "Collected Animals" (flamingos)
        {{"horse", "horses", nullptr, nullptr}, {"nature/horse_call_1", "nature/horse_call_2", "nature/horse_call_3", "nature/horse_call_4"}, {}, 0, 0.4f, 120.0f, kDay, 0.65f, 10.0f, 0},
        {{"cow", "calf", nullptr, nullptr}, {"nature/cow_moo_1", "nature/cow_moo_2", "nature/cow_moo_3", "nature/cow_moo_4"}, {}, 0, 0.4f, 140.0f, kDay, 0.65f, 10.0f, 0},
        // (HEARD WHERE THEY FLY -- user 2026-11-24: "I dont hear them [in earth.bat]. they seem to work in asset.bat": they
        //  circle 100-250 m off and 45-80 m up (ai/eagles.h spawn), where 220 m and the (1-d/R)^2 fall left a call ~6% loud at
        //  150 m, 0.3 a minute each. Now 450 m (a bald eagle's call carries hundreds of metres), 1 a minute, a little louder)
        {{"eagle", "bald eagle", nullptr, nullptr}, {"nature/eagle_call_1", "nature/eagle_call_2", "nature/eagle_call_3", "nature/eagle_call_4"}, {}, 0, 1.0f, 450.0f, kDay, 0.75f, 15.0f, 0},
        {{"wild boar", "boar", nullptr, nullptr}, {"nature/boar_grunt_1", "nature/boar_grunt_2", "nature/boar_grunt_3", "nature/boar_grunt_4"}, {}, 0, 0.8f, 45.0f, kAny, 0.6f, 6.0f, 0},
        // (THE CAMEL SILENT -- user 2026-11-22: "remove the camel sounds"; nature/camel_call_1/2 stay on disk)
        {{"cobra", "cottonmouth", "snake", nullptr}, {"nature/snake_hiss_1", nullptr, nullptr, nullptr}, {}, 0, 0.6f, 14.0f, kAny, 0.5f, 6.0f, 0},
        {{"walrus", nullptr, nullptr, nullptr}, {"nature/walrus_call_1", nullptr, nullptr, nullptr}, {}, 0, 0.5f, 90.0f, kAny, 0.65f, 10.0f, 0},
        {{"flamingo", nullptr, nullptr, nullptr}, {"nature/flamingo_call_1", "nature/flamingo_call_2", nullptr, nullptr}, {}, 0, 0.6f, 70.0f, kDay, 0.55f, 6.0f, 0},
        // THE DOLPHIN (user 2026-11-20: "does sonnis have a dolphin?" -- it does not): Felix Blume's dolphins calling
        // underwater in the Caribbean off Mexico (Freesound CC0, CREDITS.txt), four whistles and screams
        {{"dolphin", nullptr, nullptr, nullptr}, {"dolphin/dolphin_call_1", "dolphin/dolphin_call_2", "dolphin/dolphin_call_3", "dolphin/dolphin_call_4"}, {}, 0, 0.6f, 70.0f, kAny, 0.6f, 6.0f, 0},
        // THE BEE = THE FLY'S BUZZ (user 2026-11-22: "have the fly sound be the sound for the bee as well"): the fly's four
        // takes at the fly's level, the bee's own day-only timing kept (bee/bee is no longer played -- file kept)
        {{"bee", nullptr, nullptr, nullptr}, {"nature/fly_buzz_1", "nature/fly_buzz_2", "nature/fly_buzz_3", "nature/fly_buzz_4"}, {}, 0, 8.0f, 8.0f, kDay, 0.5f, 1.5f, 0},
        // THE BOUNDARY WATERS' TWO (2026-09-30): the loon's wail and tremolo
        // carry across a lake -- most at dusk and dawn -- and a wolf pack's
        // chorus carries further still, at night. US FWS / NPS, public domain.
        {{"loon", nullptr, nullptr, nullptr}, {"loon/loon_1", "loon/loon_2", "loon/loon_3", nullptr}, {}, 0, 0.6f, 220.0f, kDawnDusk, 0.6f, 18.0f, 0},
        // THE MALLARDS' QUACKS (user 2026-11-23: "find a high quality mallard sounds for our mallard ducks" -- the lake's
        // ducks had no voice): the hen's falling QUAACK-quack-quack series, whole, its first three and one quack
        // (gibarroule, Kuhhorst, 96 kHz -- a -91 dB floor) and a quick series across the ice (vhio, Karlskrona);
        // Freesound CC0, CREDITS.txt. "duck" = LakeLife::livePoints' hens and ducklings, by day
        // (60 m, NOT 120 -- user 2026-11-24: "im hearing the duck sound when there are no ducks around": a family is born on
        //  any pond 30-90 m off and kept to 180 m, so at 120 m one on a pond out of sight through the trees was heard)
        {{"duck", "mallard", nullptr, nullptr}, {"mallard/mallard_1", "mallard/mallard_2", "mallard/mallard_3", "mallard/mallard_4"}, {}, 0, 0.8f, 60.0f, kDay, 0.6f, 5.0f, 0},
        // ...THE WOLVES' NOW SHORT, SINGLE HOWLS (user 2026-11-17: "find a new wolf sound. it goes on for way too long" --
        // the 10-31 takes ran 7.6-16.5 s): four of ~4.6 s, faded -- NaturesTemper's lone howl and three from Davyd
        // Betchkal's Cooper Creek wolf (Freesound, CC0), cleaned and levelled to -18 LUFS
        {{"wolf", nullptr, nullptr, nullptr}, {"nature/wolf_howl_1", "nature/wolf_howl_2", "nature/wolf_howl_3", "nature/wolf_howl_4"},
         {}, 0, 0.25f, 320.0f, kNight, 0.55f, 45.0f, 0},
        // THE GREAT HORNED OWL (user 2026-10-12: "add high quality owl sounds at night"): the drawn owl's own
        // hoots, from where it sits -- the male's deep "hoo h'HOO hoo hoo", four takes off two xeno-canto
        // recordings (CREDITS.txt), carrying far through a still night wood
        {{"owl", nullptr, nullptr, nullptr}, {"owl/great_horned_owl_1", "owl/great_horned_owl_2", "owl/great_horned_owl_3", "owl/great_horned_owl_4"},
         {}, 0, 1.2f, 260.0f, kDark, 0.70f, 14.0f, 0},   // (kDark, user 2026-10-21: "only ... at night, not during day")
        // THE TROPICS' TWO (2026-10-01): the spider monkey's whinnies and squeaks
        // (a troop calling its members to fruit) and the keel-billed toucan's
        // croaking "rrrk" series, by day. Freesound CC0 -- see CREDITS.txt.
        {{"monkey", nullptr, nullptr, nullptr}, {"monkey/monkey_1", "monkey/monkey_2", "monkey/monkey_3", "monkey/monkey_4"}, {}, 0, 0.9f, 110.0f, kDay, 0.75f, 7.0f, 0},
        {{"toucan", nullptr, nullptr, nullptr}, {"toucan/toucan_1", "toucan/toucan_2", "toucan/toucan_3", "toucan/toucan_4"}, {}, 0, 0.7f, 140.0f, kDay, 0.65f, 9.0f, 0},
        // ...AND ITS PARROTS, APES AND CATS (2026-10-02) -- CREDITS.txt: the macaws'
        // screams (wild ones at dawn in Goias, a pair over a Sao Paulo park), the
        // sulphur-crested cockatoo's screech (the Adelaide Hills, Brisbane), a zoo
        // silverback's roar, wild orangutans' calls (a field study's recordings),
        // and the jaguar's "saw" (the panther is a jaguar: the same voice)
        // ...THE PANTHER'S ONLY NOW (user 2026-10-02: "remove the cheetah sound
        // effect" -- the spotted cat, the jaguar, which the user calls the
        // cheetah): the jaguar neither calls nor snarls. See roar().
        {{"macaw", nullptr, nullptr, nullptr}, {"macaw/macaw_1", "macaw/macaw_2", "macaw/macaw_3", "macaw/macaw_4"}, {}, 0, 0.8f, 160.0f, kDay, 0.70f, 8.0f, 0},
        {{"cockatoo", nullptr, nullptr, nullptr}, {"cockatoo/cockatoo_1", "cockatoo/cockatoo_2", "cockatoo/cockatoo_3", "cockatoo/cockatoo_4"}, {}, 0, 0.7f, 160.0f, kDay, 0.65f, 9.0f, 0},
        {{"silverback", "gorilla", nullptr, nullptr}, {"gorilla/gorilla_1", "gorilla/gorilla_2", nullptr, nullptr}, {}, 0, 0.35f, 120.0f, kDay, 0.75f, 14.0f, 0},
        {{"orangutan", nullptr, nullptr, nullptr}, {"orangutan/orangutan_1", "orangutan/orangutan_2", "orangutan/orangutan_3", "orangutan/orangutan_4"}, {}, 0, 0.5f, 80.0f, kDay, 0.70f, 10.0f, 0},
        // ...AND THE PANTHER'S GONE TOO (user 2026-10-04: "remove the sound file
        // from the panther and jaguar"): both cats are silent -- no call, no snarl.
        // The row was
        //   {{"panther", ...}, {"jaguar_1", "jaguar_2", "jaguar_3", nullptr}, {}, 0, 0.3f, 220.0f, kAny, 0.80f, 20.0f, 0}
        // THE CAVE FROGS (user 2026-10-27: "put frogs deeper in the caves" -- "include their sound files"): the woods frog's
        // three ribbit takes, from the cave frogs (ForestApp::caveLifePoints) -- day or night, the cave is always dark
        {{"cave frog", nullptr, nullptr, nullptr}, {"frog/frog_ribbit_1", "frog/frog_ribbit_2", "frog/frog_ribbit_3", nullptr}, {}, 0, 3.0f, 35.0f, kAny, 0.55f, 2.0f, 0},
        // THE CANYON'S RAVENS (user 2026-10-30: "crreate me raven in game in the canyons"): the soaring ravens' croaks
        // from where they fly (Eagles, ravens) -- Discover Oregon's wild high-desert ravens, tools/canyon_sound.py
        {{"raven", nullptr, nullptr, nullptr}, {"nature/raven_1", "nature/raven_2", nullptr, nullptr}, {}, 0, 0.8f, 300.0f, kDay, 0.75f, 12.0f, 0},
        // ...AND ITS FLIES (user 2026-10-30: "add a single fly ... that flies around"): a real house fly's buzz (Audionym
        // "The Fly", tools/canyon_sound.py), only close -- a fly is heard at a few metres, not across the canyon
        {{"fly", nullptr, nullptr, nullptr}, {"nature/fly_buzz_1", "nature/fly_buzz_2", "nature/fly_buzz_3", "nature/fly_buzz_4"}, {}, 0, 5.0f, 8.0f, kAny, 0.5f, 1.5f, 0},
        };
    }
    Ambient ambient_[12] = {
        // (the woods' owl off in the dark: the great horned owl since 2026-10-12, was the barred owl's "owl")
        {{"owl/great_horned_owl_1", "owl/great_horned_owl_3", "owl/great_horned_owl_4"}, {}, 0, 1.5f, kDark, 0.50f, 0},
        {{"woodpecker/woodpecker"}, {}, 0, 1.0f, kDay, 0.5f, 0},
        {{"raven/raven"}, {}, 0, 0.4f, kDay, 0.45f, 3},
        {{"anhinga/anhinga"}, {}, 0, 1.0f, kDay, 0.5f, 1},
        {{"insects/grasshopper"}, {}, 0, 1.5f, kDay, 0.35f, 2},
        {{"songbird/dawn_chorus"}, {}, 0, 0.675f, kDawn, 0.5f, 0},   // (1.2 until 11-25: 25% quieter; 0.9 until 12-03: 25% fewer)
        // -- Sonniss (sound/nature) --
        {{"nature/coyote_1", "nature/coyote_2", "nature/coyote_3"}, {}, 0, 0.5f, kNight, 0.5f, 3},
        {{"nature/goshawk_1", "nature/goshawk_2"}, {}, 0, 0.25f, kDay, 0.4f, 0},
        {{"nature/creak_1", "nature/creak_2", "nature/creak_3"}, {}, 0, 0.8f, kAny, 0.45f, 0},
        {{"nature/geese_1", "nature/geese_2"}, {}, 0, 0.5f, kDay, 0.5f, 5},
        {{"nature/nighthawk_1", "nature/nighthawk_2", "nature/nighthawk_3"}, {}, 0, 1.2f, kDawnDusk, 0.4f, 4},
        {{"nature/barn_owl_1", "nature/barn_owl_2"}, {}, 0, 0.6f, kDark, 0.45f, 4},
    };
};

}  // namespace v2
