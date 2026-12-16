// ---------------------------------------------------------------------------
// lake.cpp -- the BODIES of LakeLife's longer methods.
//
// Declared in ai/lake.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "ai/lake.h"

#include <atomic>
#include <chrono>
#include "world/plantgen.h"   // the lily pads -- see load

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace v2 {

// THE BAKED MALLARDS (user 2026-12-03: "Repaint the WildMesh duck as a mallard drake and hen, and bake it through our animal
// pipeline"): life/mallard_hen and life/mallard_drake, tools/bake_animals.py's strips of WildMesh's duck -- idle, swim,
// dabble (tipped up), preen (the wing stretch), look -- each clip at the fps its clips.json says. The hens are the mothers
// (her ducklings stay the hand-made baby.vox); every second adult is a DRAKE, who has no brood. Each grid's floor is the
// rest pose's feet, so a duck floats with the water kMallardWaterlineM up it (a third of the body under, as a real one
// rides). V2_OLD_DUCKS=1: the hand-made pair as before. Here, not LakeLife members: a new member is a restart's worth
namespace {
constexpr int kMallardClips = 5;   // idle, swim, dabble, preen, look
const char *const kMallardClip[kMallardClips] = {"idle", "swim", "dabble", "preen", "look"};
struct MallardStrip {
    std::vector<int> model;            // every clip's frames, in kMallardClip order
    int first[kMallardClips] = {}, count[kMallardClips] = {};
    float fps[kMallardClips] = {};
    float hx = 0.0f, hy = 0.0f, hz = 0.0f, waterline = 0.0f;
};
MallardStrip gMallard[3];   // [0] the hen, [1] the drake, [2] the duckling (2026-12-03: "create ducklings for both ducks")
bool gMallardsBaked = false, gDucklingBaked = false;
const float kMallardWaterlineM[2] = {0.27f, 0.29f};

bool loadMallard(World &world, const std::string &dir, const char *what, MallardStrip *out) {
    *out = MallardStrip{};
    std::string js;
    {
        std::ifstream f(dir + "/clips.json");
        if (!f) return false;
        std::stringstream ss;
        ss << f.rdbuf();
        js = ss.str();
    }
    for (int c = 0; c < kMallardClips; ++c) {
        out->first[c] = int(out->model.size());
        const size_t at = js.find(std::string("\"") + kMallardClip[c] + "\"");
        const size_t fp = at == std::string::npos ? at : js.find("\"fps\":", at);
        out->fps[c] = fp == std::string::npos ? 4.0f : float(std::atof(js.c_str() + fp + 6));
        for (int f = 0; f < 99; ++f) {
            char nm[16];
            std::snprintf(nm, sizeof nm, "/%02d.vox", f);
            VoxModel mo;
            std::string err;
            if (!voxLoad(dir + "/" + kMallardClip[c] + nm, &mo, &err)) break;
            int sx = 0, sy = 0, sz = 0;
            const int m = world.addFlyerModel(mo, what, &sx, &sy, &sz, true, 1);
            if (m < 0) return false;
            if (out->model.empty()) out->hx = 0.5f * float(sx) * VOXEL_M, out->hy = 0.5f * float(sy) * VOXEL_M, out->hz = 0.5f * float(sz) * VOXEL_M;
            out->model.push_back(m);
        }
        out->count[c] = int(out->model.size()) - out->first[c];
        if (out->count[c] == 0) return false;
    }
    std::printf("  lake     %s: %zu baked frames (%s)%c", what, out->model.size(), dir.c_str(), 10);
    return true;
}

// WHICH FRAME A BAKED MALLARD SHOWS: LakeLife::duckFrame's spells -- every seven seconds, offset per duck, it is hashed
// whether this one is spent paddling, dabbling, preening or looking round; the chosen clip plays once, then it paddles
// (the swim clip while it moves, the idle bob while it sits)
// (every second adult slot a drake -- only with the baked pair; the grown and hand-made ducks are all hens)
bool mallardIsDrake(int duckIndex) { return gMallardsBaked && duckIndex < kDuckCount && (duckIndex & 1) != 0; }
// (the brood swims at the baked duckling's own waterline: the hen's, scaled by its height)
float ducklingRideY() { return gMallard[2].hy - gMallard[2].waterline; }

int mallardFrame(const MallardStrip &st, float clock, int slot, float speed) {
    constexpr float kSpell = 7.0f;
    const float tt = clock + hashUnit(0xD0C0u, uint32_t(slot)) * kSpell;
    const int w = int(tt / kSpell);
    const float tw = tt - float(w) * kSpell;
    const float r = hashUnit(0xD0C1u, hashU32(uint32_t(slot) * 2654435761u, uint32_t(w)));
    int clip = speed > 0.08f ? 1 : 0;
    if (r >= 0.45f) {
        const int act = r < 0.70f ? 2 : r < 0.86f ? 3 : 4;
        if (tw < float(st.count[act]) / std::max(0.1f, st.fps[act])) clip = act;
    }
    const float ct = clip <= 1 ? tt : tw;
    return st.model[size_t(st.first[clip] + int(ct * st.fps[clip]) % st.count[clip])];
}
}  // namespace

bool LakeLife::load(World &world, const std::string &lifeDir, const std::string &decorDir) {
    // -- THE FISH ARE GROWN NOW (user 2026-09-29: "replace the fish with
    //    their procedral fish counterpart. salmon, catfish, bass, blue gill,
    //    and any others Ive missed") -- ai/fishgen.h, on mammalgen's rules:
    //    all eight at their originals' sizes, frame counts and colours. The
    //    hand-made strips below are the default again; V2_FISH_GEN=1 grows these.
    // THE BOUNDARY WATERS' FOUR are grown whichever set the others use --
    // there is no hand-made pike, walleye, lake trout or perch.
    // ...and the loon, every clip of it on one grid, as the grown ducks are
    for (int c = 0; c < duckgen::kClipCount; ++c)
        for (int f = 0; f < duckgen::framesOf(c); ++f) {
            const VoxModel mo = duckgen::frame(duckgen::kLoon, c, f);
            int sx = 0, sy = 0, sz = 0;
            const int m = world.addFlyerModel(mo, "loon", &sx, &sy, &sz, true, 1);
            if (m < 0) { loonM_.clear(); c = duckgen::kClipCount; break; }
            loonM_.push_back(m);
            if (c == 0 && f == 0)
                loonHX_ = 0.5f * float(sx) * VOXEL_M, loonHY_ = 0.5f * float(sy) * VOXEL_M,
                loonHZ_ = 0.5f * float(sz) * VOXEL_M;
        }
    std::printf("  lake     loon: %zu grown frames (swim, dive, preen, look)\n", loonM_.size());
    loadGen(world, fishgen::kPike, &pike_, "northern pike");
    loadGen(world, fishgen::kWalleye, &walleye_, "walleye");
    loadGen(world, fishgen::kLakeTrout, &laketrout_, "lake trout");
    loadGen(world, fishgen::kPerch, &perch_, "yellow perch");
    loadGen(world, fishgen::kBowfin, &bowfin_, "bowfin");
    loadGen(world, fishgen::kGar, &gar_, "longnose gar");
    // the sea's nine (2026-10-02), grown whichever set the others use
    // ...THE YELLOW TANG AND THE MOORISH IDOL IN THE USER'S OWN MODELS when
    // life/reef has them (2026-10-05, "fetch my tropical fish from the vox
    // files"); the grown ones are the fallback
    if (!loadSceneFish(world, lifeDir + "/reef/yellow_tang.vox", &tang_, "yellow tang"))
        loadGen(world, fishgen::kYellowTang, &tang_, "yellow tang");
    loadStrip(world, lifeDir + "/reef/moorish_idol/swim", 12, &idol_, "moorish idol");
    if (idol_.empty()) loadGen(world, fishgen::kMoorishIdol, &idol_, "moorish idol");
    // ...AND THE REST OF THE USER'S REEF, species 24.. -- see kReefFishCount
    loadStrip(world, lifeDir + "/reef/blue_tang/swim", 12, &reef_[0], "blue tang");
    loadStrip(world, lifeDir + "/reef/butterflyfish/swim", 12, &reef_[1], "butterflyfish");
    loadStrip(world, lifeDir + "/reef/clownfish/swim", 12, &reef_[2], "clownfish");
    loadStrip(world, lifeDir + "/reef/red_snapper/swim", 12, &reef_[3], "red snapper");
    loadStrip(world, lifeDir + "/reef/royal_gramma/swim", 12, &reef_[4], "royal gramma");
    loadSceneFish(world, lifeDir + "/reef/angelfish.vox", &reef_[5], "angelfish");
    {
        int got = 0;
        for (const auto &r : reef_) got += r.empty() ? 0 : 1;
        std::printf("  lake     reef: %d of %d of the user's fish loaded (life/reef), in all the tropics' water\n", got,
                    kReefKinds);
    }
    loadGen(world, fishgen::kParrotfish, &parrotfish_, "parrotfish");
    loadGen(world, fishgen::kTriggerfish, &trigger_, "reef triggerfish");
    // THE USER'S SHARK FIRST (2026-10-05): LasquetiSpice's great white, its swim
    // baked by tools/bake_animals.py to life/shark/swim; the grown blacktip when
    // that is missing
    loadStrip(world, lifeDir + "/shark/swim", 12, &shark_, "shark");
    if (shark_.empty()) loadGen(world, fishgen::kReefShark, &shark_, "blacktip reef shark");
    // THE USER'S TURTLE FIRST (2026-10-05): Eloi's sea turtle, its swim baked by
    // tools/bake_animals.py to life/turtle/swim; the grown green turtle when missing
    loadStrip(world, lifeDir + "/turtle/swim", 16, &seaturtle_, "sea turtle");
    if (seaturtle_.empty()) loadGen(world, fishgen::kSeaTurtle, &seaturtle_, "green sea turtle");
    // THE USER'S DOLPHIN FIRST (2026-10-05): nolanfa's common dolphin, its swim
    // baked by tools/bake_animals.py to life/dolphin/swim; the grown spinner when
    // that is missing
    loadStrip(world, lifeDir + "/dolphin/swim", 12, &dolphin_, "dolphin");
    if (dolphin_.empty()) loadGen(world, fishgen::kDolphin, &dolphin_, "spinner dolphin");
    // (The DigitalLife3D manta was tried here 2026-10-05 and reverted the same
    // day -- "revert to the old model"; its bake is kept in source/animals/ray.)
    loadGen(world, fishgen::kStingray, &stingray_, "stingray");
    loadGen(world, fishgen::kOctopus, &octopus_, "day octopus");
    // THE ASSET EDITOR'S FOUR FIRST (user 2026-11-18: "update earth.bat ... updaate the bass, catfish, salmon, and cod. leave
    // out the tropical fish"): their bakes' swims -- the largemouth (bass_hq, 1.0 m), the channel catfish (catfish_hq, dark
    // grey, whiskers and tail fin drawn), the sockeye and the cod (salmon_wm / cod_wm, the WildMesh trout in their coats,
    // 0.8 m) -- in BOTH branches below (the hand-made one is the default, oldFish), each the old fish when its folder is
    // missing. Their noses at local -z, as every strip here (yawMat)
    const auto baked = [&](const char *dir, std::vector<FishFrame> *out, const char *what) {
        loadStrip(world, lifeDir + "/" + dir + "/swim", 16, out, what);
        return !out->empty();
    };
    if (!oldFish()) {
        if (!baked("salmon_wm", &salmon_, "salmon")) loadGen(world, fishgen::kSalmon, &salmon_, "salmon");
        if (!baked("bass_hq", &bass_, "bass")) loadGen(world, fishgen::kBass, &bass_, "bass");
        // THE NEW KOI (user 2026-11-22: "put this koi into earth.bat and replace the current koi"): the asset editor's
        // kohaku, life/koi_hq (tools/life/koi_gen.py, the cod's size) -- in BOTH branches; the old koi when it is missing
        if (!baked("koi_hq", &koi_, "koi")) loadGen(world, fishgen::kKoi, &koi_, "koi");
        loadGen(world, fishgen::kMinnow, &minnow_, "minnow");
        if (!baked("catfish_hq", &catfish_, "catfish")) loadGen(world, fishgen::kCatfish, &catfish_, "catfish");
        // (THE WILDMESH BLUEGILL -- user 2026-12-09: "put the blue gill in the waters": life/blue_gill/swim, in BOTH branches)
        if (!baked("blue_gill", &bluegill_, "blue gill")) loadGen(world, fishgen::kBluegill, &bluegill_, "blue gill");
        // (NO BETTA -- user 2026-11-18: "remove the betta fish": not loaded at all; its band was never filled since 10-24)
        if (!baked("cod_wm", &cod_, "cod")) loadGen(world, fishgen::kCod, &cod_, "cod");
        loadGoldfish(world, lifeDir);
    } else {
    if (!baked("salmon_wm", &salmon_, "salmon")) loadStrip(world, lifeDir + "/salmon", kSalmonFrames, &salmon_, "salmon");
    if (!baked("bass_hq", &bass_, "bass")) loadStrip(world, lifeDir + "/bass", kSalmonFrames, &bass_, "bass");
    // -- THE KOI'S TWELVE FRAMES ARE INSIDE ONE FILE ------------------
    //
    // It is loaded by hand rather than through loadStrip, and not because
    // there is nothing to number: there are twelve frames, exactly as many
    // as the salmon has. They are just packaged differently -- the salmon
    // is twelve numbered .vox files in a folder, and koi.vox is ONE file
    // with twelve models keyframed onto a single shape node.
    //
    // IT USED TO BE READ AS ONE MODEL, and the note here used to say the
    // koi had no swim cycle. It has one; what it did not have was a reader.
    // voxLoad COMPOSES a file, so all twelve frames were laid on top of one
    // another -- 26 voxels became 130 in the same 5 x 10 x 4 box -- and
    // what came out was a solid lump that never flexed. Reported as "it's
    // loading all frames at once" (user 2026-09-13). voxParse no longer
    // composes a shape's extra models, so that path gives a clean frame 0
    // now; this asks for all twelve instead.
    //
    // voxLoadAll IS THE RIGHT READER because the frames are the file's
    // SIZE/XYZI pairs in order, and for a keyframed shape that order is the
    // authored one -- checked against koi.vox's own node, whose model list
    // is 0..11. Nothing here needs the graph: one shape means one
    // translation, and every frame is centred on it.
    // (...BUT THE NEW KOI FIRST -- life/koi_hq, the asset editor's kohaku, 2026-11-22; koi.vox only when it is missing)
    if (!baked("koi_hq", &koi_, "koi")) loadFrames(world, lifeDir + "/koi.vox", &koi_, "koi");
    loadStrip(world, lifeDir + "/minnow", kSalmonFrames, &minnow_, "minnow");
    if (!baked("catfish_hq", &catfish_, "catfish")) loadStrip(world, lifeDir + "/catfish", kSalmonFrames, &catfish_, "catfish");
    // (the WildMesh bake first -- 2026-12-09; the hand strip 00-11.vox moved to source/backup-bluegill-2026-12-09)
    if (!baked("blue_gill", &bluegill_, "blue gill")) loadStrip(world, lifeDir + "/blue_gill", kSalmonFrames, &bluegill_, "blue gill");
    // (NO BETTA -- user 2026-11-18: "remove the betta fish": not loaded at all, so nothing can draw one; its band was
    //  never filled since 2026-10-24 -- kBettaFrames stays for the old strip on disk)
    (void)kBettaFrames;
    if (!baked("cod_wm", &cod_, "cod")) loadStrip(world, lifeDir + "/cod", kCodFrames, &cod_, "cod");
    loadGoldfish(world, lifeDir);
    }   // the hand-made fish

    // THE DUCKS ARE TWO SINGLE MODELS, not strips -- base.vox is the mother
    // and baby.vox the duckling, and neither has a paddle cycle. A duck is
    // carried by the water rather than by its own animation, so a still
    // model reads correctly in a way a still fish would not.
    // -- THE MALLARD AND HER DUCKLINGS ARE GROWN NOW (user 2026-09-29:
    //    "procedurally generate the mallards and the ducklings") -- see
    //    ai/duckgen.h. Every clip of a species goes into its model list in
    //    order (swim, dabble, preen, look), all on one grid, and putDuck picks
    //    the frame. The hand-made pair below is the default again; V2_DUCK_GEN=1 grows these.
    gMallardsBaked = false;
    if (oldDucks() && !std::getenv("V2_OLD_DUCKS") && loadMallard(world, lifeDir + "/mallard_hen", "mallard hen", &gMallard[0]) &&
        loadMallard(world, lifeDir + "/mallard_drake", "mallard drake", &gMallard[1])) {
        for (int s = 0; s < 2; ++s) gMallard[s].waterline = kMallardWaterlineM[s];
        gMallardsBaked = true;
        // THE DUCKLING, BAKED TOO (life/mallard_duckling, tools/bake_animals.py's 0.65 m duckling: dark crown, eye stripe
        // and back over yellow down) -- the brood of the hen AND the drake. Without it, the hand-made baby.vox as before.
        gDucklingBaked = loadMallard(world, lifeDir + "/mallard_duckling", "mallard duckling", &gMallard[2]);
        if (gDucklingBaked) gMallard[2].waterline = kMallardWaterlineM[0] * gMallard[2].hy / std::max(0.01f, gMallard[0].hy);
        duckM_ = gMallard[0].model;
        duckHX_ = gMallard[0].hx, duckHY_ = gMallard[0].hy, duckHZ_ = gMallard[0].hz;
        duckR_ = 0.5f;   // (the body's disc: the grid is as wide as the preen's spread wings)
    }
    if (!oldDucks()) {
        for (int i = 0; i < 2; ++i) {
            const duckgen::Species sp = i ? duckgen::kDuckling : duckgen::kHen;
            VoxModel first;
            for (int c = 0; c < duckgen::kClipCount; ++c)
                for (int f = 0; f < duckgen::framesOf(c); ++f) {
                    VoxModel mo = duckgen::frame(sp, c, f);
                    int sx = 0, sy = 0, sz = 0;
                    const int m = world.addFlyerModel(mo, i ? "duckling" : "duck", &sx, &sy, &sz, true, 1);
                    if (m < 0) continue;
                    (i ? duckB_ : duckM_).push_back(m);
                    if (c == 0 && f == 0) {
                        first = mo;
                        (i ? babyHX_ : duckHX_) = 0.5f * float(sx) * VOXEL_M;
                        (i ? babyHY_ : duckHY_) = 0.5f * float(sy) * VOXEL_M;
                        (i ? babyHZ_ : duckHZ_) = 0.5f * float(sz) * VOXEL_M;
                        (i ? babyR_ : duckR_) = maxf(0.5f * float(sx) * VOXEL_M, 0.35f * float(sz) * VOXEL_M);
                    }
                }
            if (i) scanBabyEyes(first);
        }
        genDucks_ = !duckM_.empty() && !duckB_.empty();
    } else {
        const char *kD[2] = {"/duck/base.vox", "/duck/baby.vox"};
        for (int i = 0; i < 2; ++i) {
            VoxModel mo;
            std::string err;
            if (!voxLoad(lifeDir + kD[i], &mo, &err)) {
                std::fprintf(stderr, "v2: duck %s\n", err.c_str());
                continue;
            }
            int sx = 0, sy = 0, sz = 0;
            if (!i && gMallardsBaked) continue;   // (the baked hen is the mother)
            const int m = world.addFlyerModel(mo, i ? "duckling" : "duck", &sx, &sy, &sz, true, 1);
            if (m < 0) continue;
            (i ? duckB_ : duckM_).push_back(m);
            if (i) {
                babyHX_ = 0.5f * float(sx) * VOXEL_M;
                babyHY_ = 0.5f * float(sy) * VOXEL_M;
                babyHZ_ = 0.5f * float(sz) * VOXEL_M;
                scanBabyEyes(mo);
            } else {
                duckHX_ = 0.5f * float(sx) * VOXEL_M;
                duckHY_ = 0.5f * float(sy) * VOXEL_M;
                duckHZ_ = 0.5f * float(sz) * VOXEL_M;
            }
            // ...AND THE DISC THAT MEETS A LILY PAD. A duck turns freely
            // about Y, so the only footprint true at every heading is the
            // circle round its longer half -- the same argument, and the
            // same arithmetic, as lilyR_.
            (i ? babyR_ : duckR_) = maxf(0.5f * float(sx) * VOXEL_M,
                                         0.5f * float(sz) * VOXEL_M);
        }
    }
    if (gDucklingBaked) {
        babyHX_ = gMallard[2].hx, babyHY_ = gMallard[2].hy, babyHZ_ = gMallard[2].hz;
        babyR_ = maxf(gMallard[2].hx, gMallard[2].hz);
        VoxModel eyes;
        std::string err;
        if (voxLoad(lifeDir + "/mallard_duckling/idle/00.vox", &eyes, &err)) scanBabyEyes(eyes);
    }
    ducks_.assign(size_t(kDuckCount + kBabyCount), Duck{});
    loons_.assign(size_t(kLoonCount), Loon{});
    loadStrip(world, lifeDir + "/dragonfly", kDflyFrames, &dfly_, "dragonfly");

    static const char *kPads[kLilyModels] = {"lillypad_small", "lillypad_medium",
                                             "lillypad_large", "lillypad_large_pink"};
    // THE PADS ARE GROWN, NOT READ (user 2026-09-26: "everything is now
    // procedurally generated with the exception of the life") -- a plant,
    // not a creature, so it comes from world/plantgen.h at the sizes the
    // files had. The files stay on disk as the fallback.
    const std::vector<VoxModel> grown = generateLilyPads(0x11E5EEDu);
    for (int i = 0; i < kLilyModels; ++i) {
        const std::string path = decorDir + "/" + kPads[i] + ".vox";
        VoxModel mo;
        std::string err;
        if (size_t(i) < grown.size() && grown[size_t(i)].sx > 0) {
            mo = grown[size_t(i)];
        } else if (!voxLoad(path, &mo, &err)) {
            std::fprintf(stderr, "v2: lily %s: %s -- skipped\n", path.c_str(), err.c_str());
            continue;
        }
        int sx = 0, sy = 0, sz = 0;
        const int m = world.addFlyerModel(mo, kPads[i], &sx, &sy, &sz);
        if (m < 0) continue;
        lily_.push_back(m);
        lilyVox_.push_back(mo);
        lilyHalf_.push_back(0.5f * float(sy) * VOXEL_M);
        // ...AND ACROSS, WHICH IS WHAT WAS MISSING. See putPad: the
        // translation handed to place() is the model's CORNER, so the half
        // has to be taken off or the leaf is drawn beside its own position.
        lilyHX_.push_back(0.5f * float(sx) * VOXEL_M);
        lilyHZ_.push_back(0.5f * float(sz) * VOXEL_M);
        // ...AND THE DISC THAT BOUNCES. A leaf spins freely (`th` is its
        // own), so the only footprint that is true at every heading is the
        // circle round its longest half -- which is what has to be kept off
        // the sand. Plus a few centimetres, so the rim stops just short of
        // the bank rather than exactly on it.
        lilyR_.push_back(maxf(lilyHX_.back(), lilyHZ_.back()) + kLilyBankM);
    }

    fish_.resize(size_t(kSalmonCount + kBassCount + kKoiCount + kMinnowCount + kCatfishCount +
                        kBluegillCount + kBettaCount + kCodCount + kGoldfishCount + kBwcaFishCount +
                        kSwampFishCount + kSeaFishCount));
    pads_.resize(kLilyCount);
    flies_.resize(kDflyCount);
    fishHold_.clear();
    dflyHold_.clear();
    duckHold_.clear();
    ready_ = !salmon_.empty() || !bass_.empty() || !koi_.empty() || !minnow_.empty() ||
             !cod_.empty() ||
             !lily_.empty() || !dfly_.empty() || !duckM_.empty();
    if (ready_)
        std::printf("  lake     %zu cod + %zu betta + %zu salmon + %zu bass + %zu koi + %zu minnow "
                    "+ %zu catfish "
                    "+ %zu blue gill frames, %zu lily models, %zu dragonfly frames\n",
                    cod_.size(), betta_.size(), salmon_.size(), bass_.size(), koi_.size(),
                    minnow_.size(), catfish_.size(), bluegill_.size(), lily_.size(),
                    dfly_.size());
    return ready_;
}

void LakeLife::farPadTile(int tx, int tz, std::vector<FarPad> *out) {
    out->clear();
    if (!terrain_ || lily_.empty()) return;
    const VoxelTerrain &t = *terrain_;
    for (int j = 0; j < kFarTileCells; ++j)
        for (int i = 0; i < kFarTileCells; ++i) {
            FarPad f;
            f.cx = tx * kFarTileCells + i;
            f.cz = tz * kFarTileCells + j;
            siteOf(kPadCellM, kPadSalt, f.cx, f.cz, &f.x, &f.z);
            if (!columnOpen(f.x, f.z, kWoodSwamp)) continue;
            if (padGone_.count(padSiteKey(f.cx, f.cz))) continue;   // (broken this session -- breakPad)
            float top = 0.0f;
            if (!WaterField::exactTop(t, farMemo_, f.x, f.z, &top)) continue;
            if (seaColumn(top)) continue;   // fresh water only -- see gatherSites (2026-10-07)
            const int ci = int(floorf(f.x / VOXEL_M)), cj = int(floorf(f.z / VOXEL_M));
            const float bed = float(t.heightVox(ci, cj, farMemo_) + 1) * VOXEL_M;
            if (top - bed < 0.15f) continue;   // gatherSites' own depth for a pad
            const uint32_t h = hashU32(kPadSalt ^ uint32_t(f.cx), uint32_t(f.cz));
            f.model = int(hashUnit(0x21u, h) * float(lily_.size())) % int(lily_.size());
            if (!discOnWater(t, farMemo_, f.x, f.z, padRadius(f.model), nullptr, nullptr)) continue;
            f.y = top;
            f.th = hashUnit(0x22u, h) * 6.2831853f;
            f.order = siteOrder(kPadSalt, f.cx, f.cz);
            out->push_back(f);
        }
}

void LakeLife::farPadTick(const Vec3 &player) {
    if (lily_.empty() || !terrain_) return;
    const float reach = maxf(padReachM, farPadReachM);
    const float tileM = kPadCellM * float(kFarTileCells);
    const int r = int(reach / tileM) + 1;
    const int t0x = int(floorf(player.x / tileM)), t0z = int(floorf(player.z / tileM));
    // NEAREST TILES FIRST, a few a frame: the pads at your feet before the
    // ones on the horizon
    int done = 0;
    for (int ring = 0; ring <= r && done < kFarTilesPerTick; ++ring)
        for (int dz = -ring; dz <= ring && done < kFarTilesPerTick; ++dz)
            for (int dx = -ring; dx <= ring && done < kFarTilesPerTick; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != ring) continue;
                const float ex = (float(t0x + dx) + 0.5f) * tileM - player.x;
                const float ez = (float(t0z + dz) + 0.5f) * tileM - player.z;
                if (ex * ex + ez * ez > (reach + tileM) * (reach + tileM)) continue;
                const std::pair<int, int> key{t0x + dx, t0z + dz};
                if (farTiles_.count(key)) continue;
                farPadTile(t0x + dx, t0z + dz, &farTiles_[key]);
                ++done;
                farDirty_ = true;
            }
    if (clock_ < farAt_ && !farDirty_) return;
    farAt_ = clock_ + kFarPadEverySec;
    farDirty_ = false;
    // what walked out of range is let go -- two tiles of slack
    const float keep = reach + 2.0f * tileM;
    for (auto it = farTiles_.begin(); it != farTiles_.end();) {
        const float ex = (float(it->first.first) + 0.5f) * tileM - player.x;
        const float ez = (float(it->first.second) + 0.5f) * tileM - player.z;
        if (ex * ex + ez * ez > keep * keep) it = farTiles_.erase(it);
        else ++it;
    }
    // THE POOL'S OWN THRESHOLD -- the 39th lowest order among the sites it
    // could take (inside its reach and on the field it steers by)
    farOrders_.clear();
    const float pr2 = padReachM * padReachM;
    for (const auto &kv : farTiles_)
        for (const FarPad &f : kv.second) {
            const float ex = f.x - player.x, ez = f.z - player.z;
            if (ex * ex + ez * ez <= pr2 && field_.at(f.x, f.z)) farOrders_.push_back(f.order);
        }
    // ...NEVER MORE THAN ONE SITE IN TEN: with no water in the pool's reach
    // (or a pond of a few dozen sites) the pool's own number runs up to
    // "every site", and a far lake would be carpeted
    float thr = kFarPadMaxFrac;
    if (farOrders_.size() >= size_t(kLilyCount)) {
        std::nth_element(farOrders_.begin(), farOrders_.begin() + (kLilyCount - 1), farOrders_.end());
        thr = minf(kFarPadMaxFrac, farOrders_[size_t(kLilyCount - 1)]);
    }
    // EVERY SITE UNDER IT THAT NO LIVE PAD HOLDS, nearest first
    farShow_.clear();
    const float fr2 = reach * reach;
    for (const auto &kv : farTiles_)
        for (const FarPad &f : kv.second) {
            if (f.order > thr) continue;
            const float ex = f.x - player.x, ez = f.z - player.z;
            const float d2 = ex * ex + ez * ez;
            if (d2 > fr2) continue;
            if (claimed(pads_, f.cx, f.cz, [](const Pad &) { return true; })) continue;
            farShow_.push_back({d2, &f});
        }
    if (farShow_.size() > size_t(kFarPadSlots)) {
        std::nth_element(farShow_.begin(), farShow_.begin() + kFarPadSlots, farShow_.end(),
                         [](const std::pair<float, const FarPad *> &a, const std::pair<float, const FarPad *> &b) {
                             return a.first < b.first;
                         });
        farShow_.resize(size_t(kFarPadSlots));
    }
    farPads_.clear();
    for (const auto &e : farShow_) farPads_.push_back(*e.second);
    if (farWhy()) {
        std::printf("  farpads  %zu tiles, %zu sites in the pool's reach, threshold %.4f, %zu drawn\n",
                    farTiles_.size(), farOrders_.size(), double(thr), farPads_.size());
        std::fflush(stdout);
    }
}

// (a remeasure asked for since the last worker build began -- see remeasure / update)
static std::atomic<bool> gLakeRemeasureAsk{false};
void LakeLife::remeasure() { gLakeRemeasureAsk = true; }

void LakeLife::update(float dt, const VoxelTerrain &terrain, const Vec3 &player,
                const Vec3 &look) {
    if (!ready_) return;
    using PC = std::chrono::steady_clock;   // V2_LAKE_PROF (a MEASURING switch): the slow ticks split
    static const bool kLakeProf = std::getenv("V2_LAKE_PROF") != nullptr;
    const auto lp0 = PC::now();
    auto lpMs = [](PC::time_point a, PC::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    // BORROWED FOR THE TICK, so the things that FLOAT can ask for the water
    // line at their own column -- see WaterField::exactTop. The duck is why
    // it is a member: stepDuckBody is three calls deep and threading a
    // terrain reference through all of them to answer one question is more
    // signature than the question is worth.
    terrain_ = &terrain;
    clock_ += dt;
    splashes_.clear();   // this tick's -- see splashesThisTick
    bite_ = 0;           // ...and the shark's bite -- see biteThisTick
    // BEFORE ANYTHING ASKS. It is what decides whether this tick is allowed
    // to put a creature down where you are looking -- see kBirthMinM.
    birth_.tick(dt, player.x, player.z, look.x, look.z);
    if (fieldNext_.valid() && fieldNext_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        WaterField f = fieldNext_.get();
        if (field_.built()) field_ = std::move(f);   // (an invalidate since it started: its answer is stale -- dropped)
    }
    // ON THE FRAME ONLY THE FIRST TIME (user 2026-11-30, "whats causing the hitching?" -- the lake life's field, measured
    // on the frame: 200-250 ms a hitch while flying, five seconds of them a session). A remeasure, a stale field and a
    // field going stale all go to the worker; the old field serves until the new one is swapped in above
    if (!field_.built()) {
        if (fieldNext_.valid()) fieldNext_.get();   // (begun before the invalidate)
        field_.rebuild(terrain, player);
        gLakeRemeasureAsk = false;
        if (kLakeProf) std::printf("[lakeprof] field built on the frame (first)%c", 10);
    } else if ((gLakeRemeasureAsk.load() || field_.soon(player)) && !fieldNext_.valid()) {
        gLakeRemeasureAsk = false;
        if (kLakeProf && field_.stale(player))
            std::printf("[lakeprof] stale at %.1f %.1f, field centre %.1f %.1f -- the worker builds it%c", double(player.x),
                        double(player.z), double(field_.centreX()), double(field_.centreZ()), 10);
        const VoxelTerrain *tp = &terrain;
        const Vec3 at = player;
        fieldNext_ = std::async(std::launch::async, [tp, at]() {
            WaterField f;
            f.rebuild(*tp, at);
            return f;
        });
    }
    const auto lp1 = PC::now();
    recycle(player, dt);
    const auto lp2 = PC::now();
    // ...AND A KILL IS GIVEN BACK ON THE LAKE'S OWN DROP -- see KillHold.
    fishHold_.release(player.x, player.z, kLakeDropM);
    dflyHold_.release(player.x, player.z, kLakeDropM);
    duckHold_.release(player.x, player.z, kLakeDropM);
    fill(terrain, player);
    const auto lp3 = PC::now();
    // -- A CREATURE OUTSIDE THE FIELD HOLDS STILL, IT DOES NOT VANISH ---
    //
    // Steering reads WaterField::at, and outside the square that answers
    // "no water" -- so a creature out there would not merely lose its
    // bearings, it would turn hard every frame and thrash. The staleness
    // rule above is supposed to make this impossible; this is the belt to
    // its braces, for the frames between a player crossing the margin and
    // the rebuild landing.
    //
    // STILL LIVE AND STILL DRAWN. Holding position for a few frames at
    // ninety metres is invisible; disappearing is not, which is the whole
    // point of this pass.
    auto inField = [&](float x, float z) { return field_.at(x, z); };
    // THE LEADER IS PASSED IN RATHER THAN LOOKED UP, so stepFish stays a
    // function of one fish and whatever it is following -- and a follower
    // whose leader is mid-leap is simply on its own for those two seconds,
    // which is what a fish would do.
    for (size_t i = 0; i < fish_.size(); ++i) {
        Fish &f = fish_[i];
        if (!f.live || !inField(f.x, f.z) || int(i) == lure_) continue;   // (the rod's fish: stepLured)
        const Fish *ld = nullptr;
        if (f.lead >= 0 && size_t(f.lead) < fish_.size()) {
            const Fish &L = fish_[size_t(f.lead)];
            // A LEAPING LEADER IS STILL A LEADER. Its x and z keep
            // advancing through the arc and the station is horizontal, so
            // there is nothing to follow it into the air WITH -- the depth
            // comes from lead->hold, which a leap does not touch. Dropping
            // the school for the two seconds of an arc left every follower
            // on its own whiskers, and they scattered.
            if (L.live) ld = &L;
        }
        // THE TURN IS DIFFERENCED AROUND THE STEP, not inside it: the
        // heading has several writers in there (the steer, the wall slide,
        // the school station) and instrumenting each is how one gets
        // missed. See Fish::dth.
        const float thWas = f.th;
        stepFish(&f, ld, dt, player);
        // Wrapped to (-pi, pi] the same way Bunnies::angleTo does; that one
        // is a member of another class and this file cannot see it.
        const float dth = f.th - thWas;
        f.dth = atan2f(sinf(dth), cosf(dth));
    }
    separateFish();
    // -- ...AND ANYTHING THAT IS SOMEHOW NOT OVER WATER COMES BACK -------
    //
    // The loop above skips a fish that is not over water, and for a fish
    // beyond the field that is right -- it is ninety metres away and
    // holding still is invisible. INSIDE the field it is a bug, and the
    // skip turns the bug into a permanent one: the fish is never stepped
    // again, so it hangs wherever it stopped. That is precisely "a fish
    // tried to jump out of water bounds and got stuck in the air" -- the
    // leap abandoned itself over a bank and the fish was then frozen there
    // for the rest of the session.
    //
    // Prevention is the arc validation in stepFish; this is the net under
    // it, because a lake can also drain out from under a fish when the
    // field is rebuilt somewhere new.
    for (size_t i = 0; i < fish_.size(); ++i) {
        Fish &f = fish_[i];
        if (f.live && int(i) != lure_ && !field_.at(f.x, f.z) && field_.covers(f.x, f.z))
            recoverFish(&f, dt);
    }
    stepLured(dt);
    // A PAD ALREADY ON THE SEA LETS GO (2026-10-07, lily pads are fresh water --
    // see gatherSites): its slot refills on a stream or a pond
    for (Pad &p : pads_) if (p.live && seaColumn(p.y)) p.live = false;
    for (Pad &p : pads_) if (p.live && inField(p.x, p.z)) stepPad(&p, dt, terrain);
    // MOTHERS FIRST, THEN THE LINE. A duckling steers at a spot behind its
    // leader, so the leader has to have moved this frame or the whole line
    // is chasing where the family was last frame -- which at four animals
    // deep is four frames of lag by the tail.
    for (size_t i = 0; i < ducks_.size(); ++i)
        if (ducks_[i].live && ducks_[i].mom < 0 && inField(ducks_[i].x, ducks_[i].z))
            stepDuck(&ducks_[i], uint32_t(i), dt, player);
    // AN ORPHAN GOES DOWN THE MOTHER'S PATH, which is v1's structure
    // literally: its follow-the-line branch is `isBaby && !orphan` and the
    // else is the adult wander, shared. Everything that branch needs is
    // already right for a duckling -- stepDuck asks duckRadius, which
    // answers babyR_ for anything with a mother index, and kDuckSpeed is
    // 0.70 where kBabyKeep is 0.7, so an orphan paddles at exactly the
    // steady pace v1 gives it ("never the 10 of a duckling scrambling to
    // catch up"). Wandering it in its own function would have been a second
    // edge-avoider to keep in step with the first.
    for (size_t i = 0; i < ducks_.size(); ++i) {
        Duck &d = ducks_[i];
        if (!d.live || d.mom < 0) continue;
        if (d.orphan) {
            if (inField(d.x, d.z)) stepDuck(&d, uint32_t(i), dt, player);
        } else {
            stepDuckling(&d, uint32_t(i), dt);
        }
    }
    cryTick();
    // AFTER THE WHOLE FAMILY HAS MOVED, not inside the step: a duckling is
    // placed relative to a leader that has already moved this tick, so
    // correcting one mid-line would be correcting a position the rest of the
    // line has not been told about yet. Same reasoning as separateFish.
    duckOffPads(dt);
    for (Dfly &d : flies_) if (d.live && inField(d.x, d.z)) stepDfly(&d, dt, player);
    for (size_t i = 0; i < loons_.size(); ++i)
        if (loons_[i].live && inField(loons_[i].x, loons_[i].z)) stepLoon(&loons_[i], uint32_t(i), dt);
    if (kLakeProf) {
        const auto lp4 = PC::now();
        if (lpMs(lp0, lp4) > 5.0)
            std::printf("[lakeprof] %.1f ms: field %.1f recycle %.1f fill %.1f creatures %.1f%c", lpMs(lp0, lp4), lpMs(lp0, lp1),
                        lpMs(lp1, lp2), lpMs(lp2, lp3), lpMs(lp3, lp4), 10);
    }
}

void LakeLife::stepLoon(Loon *l, uint32_t i, float dt) {
    auto u01 = [&](uint32_t salt) { return hashUnit(salt, hashU32(i * 2654435761u + 7u, uint32_t(clock_ * 4.0f))); };
    auto deep = [&](float x, float z, float minD) {
        float top = 0.0f, bed = 0.0f;
        return field_.at(x, z, &top, &bed) && top - bed >= minD;
    };
    if (!l->under && l->diveAt < 0.0f && clock_ >= l->nextDive) l->diveAt = clock_;   // down it goes
    if (l->diveAt >= 0.0f && !l->under && clock_ - l->diveAt >= kLoonDiveSec) {
        l->under = true;
        l->underUntil = clock_ + 12.0f + 23.0f * u01(0x10A3u);
    }
    if (l->under && clock_ >= l->underUntil) {   // ...and up somewhere else
        l->under = false;
        l->diveAt = -1.0f;
        l->nextDive = clock_ + 30.0f + 60.0f * u01(0x10A4u);
    }
    const float speed = l->under ? 1.1f : (l->diveAt >= 0.0f ? 0.15f : 0.32f);
    if (clock_ >= l->tRe) {
        l->th += (u01(0x10A5u) - 0.5f) * 1.4f;
        l->tRe = clock_ + 4.0f + 6.0f * u01(0x10A6u);
    }
    // the water ahead: turn off a bank or a shallow before reaching it
    if (!deep(l->x + sinf(l->th) * 4.0f, l->z + cosf(l->th) * 4.0f, 0.9f)) l->th += 2.2f * dt;
    const float nx = l->x + sinf(l->th) * speed * dt, nz = l->z + cosf(l->th) * speed * dt;
    if (deep(nx, nz, 0.7f)) l->x = nx, l->z = nz;
    float top = 0.0f, bed = 0.0f;
    if (field_.at(l->x, l->z, &top, &bed)) l->y = top;
}

void LakeLife::fillLoons(const Vec3 &player) {
    if (loonM_.empty() || !wood) return;
    bool gathered = false;
    for (size_t i = 0; i < loons_.size(); ++i) {
        Loon &l = loons_[i];
        if (l.live) continue;
        if (!gathered) {
            gatherSites(player, kLoonCellM, kLoonSalt, 1.5f, kFishBirthMinM, kBirthFarM, kLakePlaceM, kWoodBirch);
            gathered = true;
        }
        const Site *st = freeSite([&](int cx, int cz) {
            return claimed(loons_, cx, cz, [](const Loon &) { return true; });
        }, kWoodBirch);
        if (!st) break;
        const uint32_t h = hashU32(kLoonSalt ^ uint32_t(i), uint32_t(st->cx) * 73856093u ^ uint32_t(st->cz));
        l = Loon{};
        l.live = true;
        l.cx = st->cx, l.cz = st->cz;
        l.x = st->x, l.z = st->z, l.y = st->top;
        l.th = hashUnit(0x10A1u, h) * 6.2831853f;
        l.tRe = clock_ + 3.0f;
        l.nextDive = clock_ + 10.0f + 40.0f * hashUnit(0x10A2u, h);
    }
}

void LakeLife::putLoon(World &world, int slot, const Loon &l) const {
    if (!l.live || l.under || loonM_.empty()) {
        world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
        return;
    }
    int mi;
    if (l.diveAt >= 0.0f) {
        const int n = duckgen::framesOf(duckgen::kDabble);
        mi = duckgen::framesOf(duckgen::kSwim) + mini(n - 1, int((clock_ - l.diveAt) / kLoonDiveSec * float(n)));
    } else {
        constexpr float kSpell = 9.0f;
        const float tt = clock_ + hashUnit(0x100Eu, uint32_t(slot)) * kSpell;
        const int w = int(tt / kSpell);
        const float tw = tt - float(w) * kSpell;
        const float r = hashUnit(0x100Fu, hashU32(uint32_t(slot) * 2654435761u, uint32_t(w)));
        int clip = r < 0.62f ? duckgen::kSwim : r < 0.80f ? duckgen::kPreen : duckgen::kLook;
        const float fps = duckgen::fpsOf(clip);
        if (clip != duckgen::kSwim && tw > float(duckgen::framesOf(clip)) / fps) clip = duckgen::kSwim;
        const float ct = clip == duckgen::kSwim ? tt : tw;
        int off = 0;
        for (int c = 0; c < clip; ++c) off += duckgen::framesOf(c);
        mi = off + int(ct * fps) % duckgen::framesOf(clip);
    }
    mi = mini(mi, int(loonM_.size()) - 1);
    float m[9];
    yawMat(l.th, m);
    const float k = fadeOf(l.age, l.dying);
    for (int q = 0; q < 9; ++q) m[q] *= k;
    const float ox = m[0] * loonHX_ + m[1] * loonHY_ + m[2] * loonHZ_;
    const float oy = m[3] * loonHX_ + m[4] * loonHY_ + m[5] * loonHZ_;
    const float oz = m[6] * loonHX_ + m[7] * loonHY_ + m[8] * loonHZ_;
    const float anchor[3] = {l.x, l.y, l.z};
    // (a grown bird's grid is centred ON its waterline -- see duckgen.h)
    world.setFlyerInstance(slot, loonM_[size_t(mi)], m, l.x - ox, l.y - oy + kDuckRideM, l.z - oz, nullptr, true,
                           nullptr, anchor);
}

void LakeLife::livePoints(std::vector<LifeAt> *out) const {
    // THE LAKE IS EXPECTED TO BE CLEAN AND IS CHECKED ANYWAY. Nothing that
    // lives here can meet a rock: scatter() refuses any column within eight
    // voxels of the waterline, so a boulder is never in the water in the
    // first place. That is an argument about another file, which is exactly
    // the kind that stops being true without anybody editing this one.
    // EVERY ONE OF THEM FLAGGED inWater. A fish swims in it, a duck floats
    // at the line, a pad lies on it and a dragonfly works the surface a
    // hand's breadth up -- all four are AT the water by definition, and the
    // check that finds a land animal under it must not also find these.
    for (const Fish &f : fish_)
        if (f.live) out->push_back({Vec3(f.x, f.y, f.z), "fish", 0.2f, false, true});
    for (const Duck &d : ducks_)
        if (d.live) out->push_back({Vec3(d.x, d.y, d.z), "duck", 0.25f, false, true});
    for (const Pad &p : pads_)
        if (p.live) out->push_back({Vec3(p.x, p.y, p.z), "lilypad", 0.45f, false, true});
    for (const Dfly &d : flies_)
        if (d.live) out->push_back({Vec3(d.x, d.y, d.z), "dragonfly", 0.15f, false, true});
    for (const Loon &l : loons_)
        if (l.live && !l.under) out->push_back({Vec3(l.x, l.y, l.z), "loon", 0.3f, false, true});
}

int LakeLife::schools(char *out, size_t n, int species) const {
    size_t at = 0;
    int ns = 0;
    if (n) out[0] = 0;
    for (size_t i = 0; i < fish_.size(); ++i) {
        // want > 0 KEEPS THE BASS OUT OF IT. Every bass has lead == -1, so
        // without this the report read "6 + 4 + 1 + 1 + 1 + 1 + 1 + 1" --
        // six solitary fish counted as six schools of one, which is exactly
        // the failure this line exists to catch and would have hidden it.
        if (!fish_[i].live || fish_[i].lead != -1 || fish_[i].want <= 0) continue;
        // ...AND OF THE SPECIES ASKED FOR. Two of the four fish school now,
        // and without this the line read "4 schools of salmon: 6 + 5 + 3 + 4"
        // over a lake holding six salmon -- it was counting the minnows'
        // schools as theirs.
        if (fish_[i].species != species) continue;
        const int k = schoolSize(int(i));
        const int w = std::snprintf(out + at, (at < n) ? n - at : 0, "%s%d",
                                    ns ? " + " : "", k);
        if (w > 0) at += size_t(w);
        ++ns;
    }
    return ns;
}

LakeLife::PadHit LakeLife::padUnderRay(const Vec3 &eye, const Vec3 &dir, float reach) const {
    PadHit best;
    for (size_t i = 0; i < pads_.size(); ++i) {
        const Pad &p = pads_[i];
        if (!p.live || p.dying >= 0.0f || size_t(p.model) >= lily_.size()) continue;
        const float mid = p.y + lilyHalf_[size_t(p.model)];   // the leaf's middle (drawn from its underside at the line)
        if (std::fabs(dir.y) < 1e-4f) continue;
        const float t = (mid - eye.y) / dir.y;
        if (t < 0.0f || t > reach || (best.i >= 0 && t >= best.t)) continue;
        const float hx = eye.x + dir.x * t - p.x, hz = eye.z + dir.z * t - p.z;
        const float r = std::max(lilyHX_[size_t(p.model)], lilyHZ_[size_t(p.model)]);
        if (hx * hx + hz * hz > r * r) continue;
        best.i = int(i), best.t = t;
    }
    return best;
}

LakeLife::PadTaken LakeLife::breakPad(int i) {
    PadTaken out;
    if (i < 0 || size_t(i) >= pads_.size()) return out;
    Pad &p = pads_[size_t(i)];
    if (!p.live || size_t(p.model) >= lilyVox_.size()) return out;
    out.ok = true;
    out.vox = &lilyVox_[size_t(p.model)];
    out.model = lily_[size_t(p.model)];
    out.at = Vec3(p.x, p.y, p.z);
    out.th = p.th;
    padGone_.insert(padSiteKey(p.cx, p.cz));
    // the far ring re-asks the one tile holding this site, now without it (floor division: sites run negative)
    const auto fdiv = [](int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); };
    farTiles_.erase({fdiv(p.cx, kFarTileCells), fdiv(p.cz, kFarTileCells)});
    farDirty_ = true;
    p = Pad{};
    return out;
}

bool LakeLife::killSlot(int i) {
    if (i < 0) return false;
    if (size_t(i) < fish_.size()) {
        Fish &f = fish_[size_t(i)];
        if (!f.live) return false;
        if (i == lure_) lure_ = -1, lureHooked_ = false;   // (the rod's fish, landed: its slot is not the next one's)
        fishHold_.hold(i, f.x, f.z);
        // -- AND ITS SCHOOL TAKES THE LOSS --------------------------------
        //
        // A school short of its `want` is a school fillFish tops up, and it
        // does it BESIDE THE LEADER with no birth floor at all -- so a
        // salmon shot out of a shoal was replaced by a new one growing in at
        // the next station, in the water you were looking at. The school is
        // one smaller now, and stays that way.
        //
        // A dead LEADER passes its want on through its own empty slot:
        // promoteSchools reads it from there when it crowns the heir.
        if (f.lead >= 0) {
            Fish &L = fish_[size_t(f.lead)];
            if (L.live && L.want > 1) --L.want;
            f = Fish{};
        } else {
            const int want = f.want;
            f = Fish{};
            f.want = want > 1 ? want - 1 : want;
        }
        return true;
    }
    i -= int(fish_.size());
    if (size_t(i) < pads_.size()) return false;   // a lily pad is not life
    i -= int(pads_.size());
    if (size_t(i) < flies_.size()) {
        if (!flies_[size_t(i)].live) return false;
        dflyHold_.hold(i, flies_[size_t(i)].x, flies_[size_t(i)].z);
        flies_[size_t(i)] = Dfly{};
        return true;
    }
    i -= int(flies_.size());
    if (size_t(i) < ducks_.size()) {
        if (!ducks_[size_t(i)].live) return false;
        // -- HER BROOD OUTLIVES HER ------------------------------------
        //
        // (user 2026-09-15: "the babies should not dissapeare when the
        // mother dies ... the babies should cry".)
        //
        // v1's startCrying, armed HERE for v1's own stated reason: "at the
        // moment she is confirmed dead ... armed HERE, not at the hit, so a
        // wounded-but-alive mother never sets them off".
        //
        // THE WAIT IS NOT DECORATION. CRY_WAIT is 900 ms and v1 says why --
        // the tears start "after the mother's death poof has cleared". A
        // duckling weeping through the smoke of the kill reads as part of
        // the explosion; weeping once it has blown away reads as grief.
        if (ducks_[size_t(i)].mom < 0) {
            for (int b = 0; b < kBabyPerDuck; ++b) {
                const size_t bi = size_t(kDuckCount) + size_t(i) * kBabyPerDuck + size_t(b);
                if (bi >= ducks_.size()) break;
                Duck &k = ducks_[bi];
                if (!k.live || k.mom != i) continue;
                k.orphan = true;
                k.cryFrom = clock_ + kCryWaitSec;
                k.cryTo = k.cryFrom + kCrySec;
                k.cryNext = k.cryFrom;
                k.cryEye = b;   // the three of them do not weep in step
            }
        }
        duckHold_.hold(i, ducks_[size_t(i)].x, ducks_[size_t(i)].z);
        ducks_[size_t(i)] = Duck{};
        return true;
    }
    i -= int(ducks_.size());
    if (size_t(i) < loons_.size()) {
        if (!loons_[size_t(i)].live || loons_[size_t(i)].under) return false;
        loons_[size_t(i)] = Loon{};
        return true;
    }
    return false;
}

// THE ROD'S FISH (user 2026-10-24: "build catching"), stepped here instead of by stepFish: coming, it swims straight to
// just under the bobber, slowing as it gets there, and noses about it; hooked, it is held under the bobber wherever the
// line takes it -- over the bank too -- thrashing. Gone (killed, aged out), the lure is let go.
void LakeLife::stepLured(float dt) {
    if (lure_ < 0) return;
    Fish &f = fish_[size_t(lure_)];
    if (!f.live || f.dying >= 0.0f) {
        lure_ = -1, lureHooked_ = false;
        return;
    }
    const float thWas = f.th;
    f.jumpOn = false, f.vy = 0.0f;
    if (lureHooked_) {
        const float s = sinf(clock_ * 13.0f), c = cosf(clock_ * 9.0f);
        f.x = lureAt_.x + 0.12f * s, f.z = lureAt_.z + 0.12f * c, f.y = lureAt_.y - 0.3f;
        f.th += 6.3f * sinf(clock_ * 14.0f) * dt;   // (its head swung ~0.45 rad either way)
        f.pitch = 0.35f * sinf(clock_ * 11.0f);
        f.spd = kFishCruise * 2.0f;   // (the tail beats hard)
        f.animClk += dt * kFishAnimFps * 3.0f;
    } else {
        const float ex = lureAt_.x - f.x, ez = lureAt_.z - f.z, d = sqrtf(ex * ex + ez * ez);
        if (d > 0.05f) {
            const float want = atan2f(ex, ez), dth = atan2f(sinf(want - f.th), cosf(want - f.th));
            f.th += dth * (1.0f - expf(-5.0f * dt));
        }
        const float sp = clampf(d * 1.2f, 0.0f, kFishCruise * 0.8f);
        const float step = minf(sp * dt, d);
        f.x += sinf(f.th) * step, f.z += cosf(f.th) * step;
        f.y += ((lureAt_.y - 0.35f) - f.y) * (1.0f - expf(-2.0f * dt));
        f.pitch += (0.0f - f.pitch) * (1.0f - expf(-4.0f * dt));
        f.spd = maxf(sp, 0.3f);
        f.animClk += dt * kFishAnimFps * (0.5f + sp / kFishCruise);
    }
    const float dth = f.th - thWas;
    f.dth = atan2f(sinf(dth), cosf(dth));
}

void LakeLife::separateFish() {
    for (size_t i = 0; i < fish_.size(); ++i) {
        Fish &a = fish_[i];
        if (!a.live) continue;
        for (size_t j = i + 1; j < fish_.size(); ++j) {
            Fish &b = fish_[j];
            if (!b.live) continue;
            float dx = b.x - a.x, dy = b.y - a.y, dz = b.z - a.z;
            float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 >= kFishBodyM * kFishBodyM) continue;
            // EXACTLY COINCIDENT IS A REAL CASE, not a theoretical one: two
            // fish spawned into the same cell have no direction to be
            // pushed along, and a normalise there is a divide by zero. The
            // pair's own indices pick a direction, so it is stable rather
            // than random -- they part the same way every frame instead of
            // vibrating.
            if (d2 < 1e-6f) {
                const float a2 = float((i * 7u + j * 13u) % 32u) * 0.19634954f;
                dx = cosf(a2);
                dz = sinf(a2);
                dy = 0.0f;
                d2 = 1.0f;
            }
            const float d = sqrtf(d2);
            const float push = (kFishBodyM - d) * 0.5f;
            const float ux = dx / d, uy = dy / d, uz = dz / d;
            auto shove = [&](Fish *f, float sgn) {
                const float nx = f->x + ux * push * sgn;
                const float nz = f->z + uz * push * sgn;
                float t = 0.0f, bd = 0.0f;
                if (field_.at(nx, nz, &t, &bd) && (t - bd) >= kFishShallowM) {
                    f->x = nx;
                    f->z = nz;
                }
                f->y += uy * push * sgn;
            };
            shove(&a, -1.0f);
            shove(&b, 1.0f);
        }
    }
}

void LakeLife::stepFish(Fish *f, const Fish *lead, float dt, const Vec3 &player) {
    // -- AIRBORNE: PURE BALLISTICS, AND NOTHING ELSE RUNS ---------------
    //
    // No steering, no whiskers, no depth servo. v1 is explicit that the
    // arc is validated at launch and then flown: bending the heading in
    // the air "would curve the arc off its validated splash-down".
    if (f->jumpOn) {
        float topM = 0.0f, bedM = 0.0f;
        const bool over = field_.at(f->x, f->z, &topM, &bedM);
        // Off the water entirely: the arc is abandoned rather than flown
        // into a bank. It keeps whatever height it had and the servo below
        // takes it back on the next frame.
        if (!over) { f->jumpOn = false; return; }

        // -- UNDER THE SURFACE IT IS STILL SWIMMING ---------------------
        //
        // So it accelerates toward the launch speed instead of carrying it
        // from nowhere, and gravity does not touch it until the body is
        // actually out. Crossing the surface is then a change in what acts
        // on it, not a change in where it is.
        const bool out = f->y > topM - kJumpBreakM;
        if (out && !f->broke) f->broke = true, splashes_.push_back(Vec3(f->x, topM, f->z));
        if (out) f->jumpV -= kJumpGrav * dt;
        else f->jumpV += (f->jumpTop - f->jumpV) * (1.0f - expf(-kJumpRiseRate * dt));

        f->y += f->jumpV * dt;
        // The forward speed is the one it was swimming at, floored at the
        // arc's own: a leap that starts by changing pace reads as a cut.
        const float fwd = maxf(f->spd, kJumpFwd);
        f->x += sinf(f->th) * fwd * dt;
        f->z += cosf(f->th) * fwd * dt;

        // -- THE NOSE IS EASED ONTO THE ARC, NOT SET TO IT --------------
        //
        // Up on the way up and down on the way in, as before, but arrived
        // at over a tenth of a second. Assigned, it was a sixty-degree
        // snap on the launch frame -- the corner the report was about.
        const float pT = clampf(atan2f(f->jumpV, fwd), -1.2f, 1.2f);
        f->pitch += (pT - f->pitch) * (1.0f - expf(-kJumpPitchRate * dt));

        // Beating harder on the way up: the tail is what is doing this.
        f->animClk += dt * kFishAnimFps * (out ? 1.0f : 2.0f);
        f->vy = f->jumpV;

        // REENTRY. The pitch is NOT zeroed -- it is steeply down at this
        // moment and the depth servo below eases it back over the next
        // second, which is the fish levelling out under water. Zeroing it
        // here was the second snap in the same manoeuvre.
        if (f->jumpV < 0.0f && f->y <= topM - kJumpBreakM) {
            f->jumpOn = false;
            if (f->broke) splashes_.push_back(Vec3(f->x, topM, f->z));   // ...and back in
            f->y = minf(f->y, topM - kJumpBreakM);
        }
        return;
    }

    // -- THE THREAT SCAN, AND IT IS A SPHERE ----------------------------
    //
    // The JS engine includes the vertical gap with the player's own offset,
    // so swimming above a fish spooks it and so does standing on the bank
    // over one. A ground circle would let you lean over a shallow and have
    // the fish ignore you.
    // -- ...EXCEPT THE SHARK, WHICH COMES FOR YOU (see kSharkHuntM) ------
    // You in its water (your feet under the surface at your column) and inside
    // kSharkHuntM: it turns on you; out of the water, or past kSharkLoseM, it
    // lets go. A sphere to your middle, like the threat scan below.
    const bool shark = f->species == 19;
    float huntTh = 0.0f;
    if (shark) {
        float pt = 0.0f, pb = 0.0f;
        const float bodyY = player.y + 0.9f;
        const bool youInWater = field_.at(player.x, player.z, &pt, &pb) && player.y < pt;
        const float hx = player.x - f->x, hz = player.z - f->z, hy = bodyY - f->y;
        const float d2 = hx * hx + hy * hy + hz * hz;
        if (gLifeIgnoresPlayer || !youInWater || d2 > kSharkLoseM * kSharkLoseM) f->hunting = false;
        else if (d2 < kSharkHuntM * kSharkHuntM) f->hunting = true;
        if (!f->hunting) f->circleUntil = -1.0f;   // (a new hunt circles first again)
        static const char *kSharkLogEnv = std::getenv("V2_SHARK_LOG");   // a TEST knob (2: every 30 updates, not 180)
        static const bool kSharkLog = kSharkLogEnv != nullptr;
        static const int kSharkLogEvery = kSharkLogEnv && kSharkLogEnv[0] == '2' ? 30 : 180;
        static int sharkTick = 0;
        static float huntLogAt = -1.0f;   // (a HUNTING shark every half second -- the tick rotation can miss it)
        const bool huntLog = kSharkLog && f->hunting && clock_ - huntLogAt >= 0.5f;
        if (huntLog) huntLogAt = clock_;
        if (kSharkLog && (++sharkTick % kSharkLogEvery == 0 || huntLog))
            std::printf("[shark] at %.0f %.0f, %.1f m from you, you %s (at %.0f %.0f, feet %.2f, water %.2f; field there %d, at the shark %d), %s%s\n",
                        double(f->x), double(f->z), double(std::sqrt(d2)), youInWater ? "in the water" : "dry", double(player.x), double(player.z),
                        double(player.y), double(pt), int(field_.at(player.x, player.z)), int(field_.at(f->x, f->z)),
                        f->hunting ? "HUNTING" : "cruising",
                        !f->hunting ? "" : (f->circleUntil < 0.0f || clock_ < f->circleUntil) ? " -- circling" : " -- CHARGING");
        if (f->hunting) {
            const float toYou = atan2f(hx, hz);
            huntTh = toYou;
            // -- ROUND YOU FIRST (see kSharkCircleM) -------------------------------------------------------------
            // On the ring its clock starts (its way round by its own place: some go left, some right); until then and
            // until the clock runs out it CIRCLES: the heading at you turned a quarter round, less as it is outside the
            // ring (a spiral in), more as it is inside (it swings out). Then the charge, straight at you.
            const float dh = std::sqrt(hx * hx + hz * hz);
            if (f->circleUntil < 0.0f && dh < kSharkCircleM * 1.5f) {
                f->circleUntil = clock_ + kSharkCircleSec;
                f->circleDir = (hashU32(uint32_t(f->x * 7.0f), uint32_t(f->z * 11.0f)) & 1u) ? 1.0f : -1.0f;
            }
            const bool circling = f->circleUntil < 0.0f || clock_ < f->circleUntil;
            if (circling) {
                const float err = clampf((dh - kSharkCircleM) / kSharkCircleM, -1.0f, 1.0f);
                huntTh = toYou + f->circleDir * (1.5707963f - err * 0.9f);
            }
            f->fleeUntil = -1.0f;
            // YOUR DEPTH: the hold that puts its body at your middle, re-asked every frame
            float ft = 0.0f, fb = 0.0f;
            if (field_.at(f->x, f->z, &ft, &fb)) {
                const float lo = fb + fishBedClearM(f->species), hi = ft - 0.14f;
                if (hi > lo) f->hold = clampf((bodyY - lo) / (hi - lo), 0.0f, 1.0f);
            }
            f->holdAt = clock_ + 0.5f;
            // AT ITS JAWS, a bite -- one heart, once a second -- ON THE CHARGE ONLY, and then back out to circle
            if (!circling && d2 < kSharkJawsM * kSharkJawsM && clock_ >= f->biteAt) {
                bite_ += kSharkBite;
                f->biteAt = clock_ + kSharkBiteCool;
                f->circleUntil = clock_ + kSharkReCircleSec;
            }
        }
    }
    const float dx = f->x - player.x, dz = f->z - player.z;
    const float dy = f->y - (player.y - 1.0f);
    if (!shark && !gLifeIgnoresPlayer && dx * dx + dy * dy + dz * dz < kFishThreatM * kFishThreatM) {
        f->fleeUntil = clock_ + kFishFleeHold;
        f->thrX = player.x;
        f->thrZ = player.z;
    }
    const bool fleeing = clock_ < f->fleeUntil;

    float wantTh = f->navTh;
    if (fleeing) {
        // -- THE ESCAPE FAN, RE-PLANNED AT 8 Hz -------------------------
        //
        // Away from the remembered threat, then bent onto whichever of five
        // offsets has the most open water -- "never bolt into a bank". The
        // penalty on |off| is the JS engine's: all else equal, straight
        // away from the threat wins.
        if (clock_ > f->fleeAt) {
            f->fleeAt = clock_ + 0.125f;
            const float away = atan2f(f->x - f->thrX, f->z - f->thrZ);
            float best = -1e9f, bestOff = 0.0f;
            static const float kOff[5] = {0.0f, 0.7f, -0.7f, 1.6f, -1.6f};
            for (float off : kOff) {
                const float sc = field_.reach(f->x, f->z, away + off, 12.0f, kFishShallowM) -
                                 fabsf(off) * 0.6f;
                if (sc > best) { best = sc; bestOff = off; }
            }
            f->navTh = away + bestOff;
        }
        wantTh = f->navTh;
    } else if (clock_ > f->senseAt) {
        // -- THE WHISKER FAN ------------------------------------------
        //
        // "sensors constantly scanning the water". A sweep around the
        // current intent; each whisker measures how far the body could
        // travel down it, and the freest one wins with a small bias toward
        // carrying straight on so a cruising fish does not weave.
        f->senseAt = clock_ + kFishSenseSec;
        float best = -1e9f, bestTh = f->th;
        for (int k = -3; k <= 3; ++k) {
            const float off = float(k) * 0.42f;
            const float sc = field_.reach(f->x, f->z, f->th + off, 10.0f, kFishShallowM) -
                             fabsf(off) * 0.5f;
            if (sc > best) { best = sc; bestTh = f->th + off; }
        }
        f->navTh = bestTh;
        wantTh = bestTh;
    }
    if (f->hunting) wantTh = f->navTh = huntTh;   // the shark: straight at you (see kSharkHuntM)

    // -- ...UNLESS IT IS HOLDING A STATION IN A SCHOOL ------------------
    //
    // AFTER the whiskers and BEFORE the turn, so a follower still pays for
    // the scan -- navTh stays current, and the moment the school breaks up
    // or the leader leaps it has a heading of its own to fall back on
    // rather than a stale one.
    //
    // NOT WHILE FLEEING. A school scattering is the correct response to a
    // person wading into it, and it is also v1's rule for every other
    // grouped behaviour in the engine.
    if (lead && !fleeing) {
        // -- IT TAKES ITS TURN AT THE FRONT -----------------------------
        //
        // A new place in the cloud, every half minute or so. Not a snap:
        // the base is a target the velocity controller below swims toward,
        // so a reshuffle reads as one fish working its way through the
        // shoal, which is the single most recognisable thing fish do in a
        // group.
        if (clock_ > f->shuffleAt)
            rollSlot(f, hashU32(uint32_t(clock_ * 71.0f), uint32_t(f->x * 41.0f)));

        const float c = cosf(lead->smTh), sn = sinf(lead->smTh);
        // The base, plus this fish's own drift about it. The two rates are
        // per fish and do not divide into each other, so nothing in the
        // shoal moves in step with anything else.
        const float wr = f->slotR + kSchoolWanderM * sinf(clock_ * f->wanRA + f->wanPA);
        const float wf = f->slotF + kSchoolWanderM * sinf(clock_ * f->wanRB + f->wanPB);
        // right = (cos, -sin), forward = (sin, cos). The station is the
        // leader plus that offset in that basis -- built on the SMOOTHED
        // heading, see the note where smTh is stepped.
        const float sx = lead->x + wr * c + wf * sn;
        const float sz = lead->z - wr * sn + wf * c;
        const float ex = sx - f->x, ez = sz - f->z;
        const float e = sqrtf(ex * ex + ez * ez);
        // THE VELOCITY IT WANTS: the leader's, plus a correction toward the
        // station. See the note over kSchoolCloseRate for why this and not
        // a heading at the station -- the short version is that the second
        // one overshoots and this one cannot.
        const float lv = maxf(lead->spd, kFishCruise);
        float vx = sn * lv + ex * kSchoolCloseRate;
        float vz = c * lv + ez * kSchoolCloseRate;

        // -- ...AND NOBODY SWIMS THROUGH ANYBODY ------------------------
        //
        // Random offsets WILL put two fish in the same place eventually,
        // and two salmon occupying one spot is the kind of fault that only
        // ever shows up in a screenshot. This is also where most of the
        // jostling comes from: the shoal is slightly over-packed, so it is
        // always gently sorting itself out.
        //
        // Against the WHOLE school including the leader -- a follower that
        // avoids its neighbours and swims through the fish it is following
        // would be a strange kind of polite.
        for (const Fish &o : fish_) {
            if (&o == f || !o.live) continue;
            if (&o != lead && !(o.lead >= 0 && o.lead == f->lead)) continue;
            const float dxs = f->x - o.x, dzs = f->z - o.z;
            const float d2s = dxs * dxs + dzs * dzs;
            if (d2s >= kSchoolSepM * kSchoolSepM || d2s < 1e-6f) continue;
            const float ds = sqrtf(d2s);
            const float push = kSchoolSepRate * (1.0f - ds / kSchoolSepM);
            vx += dxs / ds * push;
            vz += dzs / ds * push;
        }

        const float vm = sqrtf(vx * vx + vz * vz);
        wantTh = (vm > 1e-4f) ? atan2f(vx, vz) : lead->smTh;
        f->schoolSpd = minf(vm, lv + kSchoolCloseMax);
        // ...and the depth is the school's plus its own offset, so the
        // shoal has a thickness rather than being a sheet of fish.
        const float hT = clampf(lead->hold + f->holdOff, 0.08f, 0.92f);
        f->hold += (hT - f->hold) * (1.0f - expf(-kSchoolDepthRate * dt));
        f->holdAt = clock_ + 1.0f;   // and it does not re-roll its own
        f->schoolErr = e;
    } else {
        f->schoolErr = 0.0f;
    }

    // -- THE TURN, CAPPED, AND THE CAP IS DIFFERENT WHILE FLEEING -------
    //
    // Double speed needs sharper banking to keep clear of a bank, which is
    // why the JS engine carries two rates rather than one.
    const float cap = (fleeing || f->hunting) ? kFishFleeYaw : kFishYawRate;
    const float err = atan2f(sinf(wantTh - f->th), cosf(wantTh - f->th));
    const float omT = clampf(err * 5.0f, -cap, cap);
    f->om += (omT - f->om) * (1.0f - expf(-8.0f * dt));
    f->th += f->om * dt;
    // -- AND A SECOND, CALMER HEADING THAT ONLY THE SCHOOL READS --------
    //
    // The formation hangs off the leader's frame, so anything the leader's
    // heading does, the whole school does -- amplified by the offsets, so a
    // fish three ranks back on the outside of a turn travels several times
    // further than the leader. A flick of the whiskers becomes a crack of
    // the whip.
    //
    // This is the leader's heading with the flicks taken out: a 2.5/s ease,
    // which is slow enough that a bank correction does not reach the
    // formation and fast enough that a real turn does. The leader itself
    // still steers on the live one -- this is what the school SEES, not
    // what the leader does.
    {
        const float d = atan2f(sinf(f->th - f->smTh), cosf(f->th - f->smTh));
        f->smTh += d * (1.0f - expf(-2.5f * dt));
    }

    // -- SPEED: THE KICK IS FAST, THE BLEED-OFF SLOW --------------------
    //
    // The JS engine's asymmetric ease, and its comment is the design:
    // "dart, then coast". A symmetric one makes a startled fish look like
    // it is being towed.
    // A follower in formation swims at the speed the station controller
    // asked for; everything else swims at cruise. Fleeing overrides both,
    // because a scattering school is not a school.
    const float spdT = f->hunting ? kSharkChargeMps   // the shark's charge -- its own cruise since 2026-10-18
                     : (lead && !fleeing) ? f->schoolSpd
                                          : kFishCruise * fishSpeedMul(f->species) * (fleeing ? kFishFleeMul : 1.0f);
    f->spd += (spdT - f->spd) * (1.0f - expf(-(spdT > f->spd ? 6.0f : 1.4f) * dt));

    // -- DEPTH WANDER ---------------------------------------------------
    if (clock_ > f->holdAt) {
        f->holdAt = clock_ + 2.0f + hashUnit(0x5A1u, hashU32(uint32_t(clock_ * 97.0f),
                                                             uint32_t(f->x * 13.0f))) * 4.0f;
        float bLo = 0.25f, bHi = 0.85f;
        fishHoldBand(f->species, &bLo, &bHi);
        f->hold = bLo + hashUnit(0x5A2u, hashU32(uint32_t(clock_ * 131.0f),
                                                 uint32_t(f->z * 17.0f))) * (bHi - bLo);
    }

    // -- AND THE STEP, WHICH IS REFUSED IF IT LEAVES THE WATER ----------
    const float nx = f->x + sinf(f->th) * f->spd * dt;
    const float nz = f->z + cosf(f->th) * f->spd * dt;
    float topM = 0.0f, bedM = 0.0f;
    // A SHALLOW CELL COUNTS AS A BANK. Wet is not the test -- a fish needs
    // water it fits in, and the shelf at the edge of a lake is wet.
    //
    // -- ...AND THE WHOLE BODY FITS, NOT ONLY ITS CENTRE (user 2026-09-29:
    //    "the fish swim through the sand ... the fish should avoid touching
    //    the banks") ------------------------------------------------------
    // The nose, the tail and both flanks, each a margin clear of the body,
    // must be over water at least as deep as the fish needs, asked of the
    // EXACT column (WaterField::exact) wherever a bank is within reach; in
    // open water the coarse cell is still the answer. And what comes back
    // is the HIGHEST bed under the body and the LOWEST top, so the depth
    // band below keeps the whole fish in the water and out of the sand.
    const std::vector<FishFrame> &body = stripFor(f->species);
    const float halfLen = body.empty() ? 0.4f : maxf(body[0].hx, body[0].hz);
    const float halfWide = body.empty() ? 0.15f : minf(body[0].hx, body[0].hz);
    // (each its own depth, and the sea's kept to the sea -- 2026-10-02)
    const float minD = fishMinDepthM(f->species);
    const bool salt = seaSpecies(f->species) && !openWater;   // (open water: any lake -- see openWater)
    auto swimmable = [&](float ax, float az, float th, float *t, float *b) {
        if (!field_.at(ax, az, t, b) || (*t - *b) < minD) return false;
        if (salt && !seaColumn(*t)) return false;
        const float reach = halfLen + kFishBankM;
        if (!field_.nearBank(ax, az, reach, minD + 1.0f)) return true;
        const float fx = sinf(th), fz = cosf(th);   // forward; the side is (fz, -fx)
        const float wide = halfWide + 0.5f * kFishBankM;
        const float px[5] = {ax, ax + fx * reach, ax - fx * reach, ax + fz * wide, ax - fz * wide};
        const float pz[5] = {az, az + fz * reach, az - fz * reach, az - fx * wide, az + fx * wide};
        float bedHi = -1e9f, topLo = 1e9f;
        for (int k = 0; k < 5; ++k) {
            float tt = 0.0f, bb = 0.0f;
            if (!field_.exact(px[k], pz[k], &tt, &bb) || (tt - bb) < minD) return false;
            bedHi = maxf(bedHi, bb);
            topLo = minf(topLo, tt);
        }
        *t = topLo;
        *b = bedHi;
        return true;
    };
    // A FISH ALREADY TOUCHING -- born against a bank, or pushed there by a
    // school's station -- would have every step refused and spin where it
    // is. So while it touches, the old centre test lets it swim OUT.
    float t0 = 0.0f, b0 = 0.0f;
    const bool touching = !swimmable(f->x, f->z, f->th, &t0, &b0);
    const bool stepOk = touching ? (field_.at(nx, nz, &topM, &bedM) && (topM - bedM) >= minD &&
                                    (!salt || seaColumn(topM)))
                                 : swimmable(nx, nz, f->th, &topM, &bedM);
    if (stepOk) {
        f->x = nx;
        f->z = nz;
        f->boxedSec = 0.0f;
    } else {
        // -- A BANK IN ITS FACE: SLIDE ALONG IT, DO NOT SPIN ON IT ------
        //
        // The old answer was to add a fixed turn every refused frame, and
        // against the depth test above that turned out to be a spin: in a
        // pocket of shallow water EVERY heading is refused, so the fish
        // rotated at 6.6 rad/s on the spot. For a lone fish that reads as
        // agitation and is nearly harmless. For a SCHOOL it is fatal --
        // the stations are built in the leader's frame, so a spinning
        // leader whips the whole formation round itself, and the average
        // follower measured 7.59 m off station.
        //
        // So it tries either side first, at a quarter turn and then a half,
        // and only gives up and turns if both are blocked. A fish following
        // a shore is what this produces, which is also what a fish does.
        bool slid = false;
        for (int k = 0; k < 2 && !slid; ++k) {
            const float off = (k == 0) ? 0.8f : 1.6f;
            for (int sgn = -1; sgn <= 1 && !slid; sgn += 2) {
                const float a = f->th + float(sgn) * off;
                const float sxp = f->x + sinf(a) * f->spd * dt;
                const float szp = f->z + cosf(a) * f->spd * dt;
                if (!swimmable(sxp, szp, a, &topM, &bedM)) continue;
                f->x = sxp;
                f->z = szp;
                f->th = a;
                slid = true;
                f->boxedSec = 0.0f;
            }
        }
        // -- ...AND BOXED IN, IT LEAVES FOR THE DEEPEST WATER NEAR, NOT SPINS --
        //
        // (user 2026-10-06: "I found dolphins stuck in place spinning".) The
        // last resort here was still `th += 6.6 rad/s`, and where EVERY
        // heading is refused -- a big body in a pocket shallower than its
        // minimum, or a sea animal in water the sea test does not count --
        // that is a spin for ever. The dolphin is the worst case (a long body,
        // 1.8 m minimum, sea water only). So it looks round itself at 2, 5 and
        // 10 m for the deepest water of its own kind, turns toward it at its
        // flee rate, and swims there on the centre test alone, so long as the
        // step is no shallower than where it is. Nothing of its kind within
        // 10 m: the slot goes back and the spawner puts one where it belongs.
        if (!slid) {
            float bestA = f->th, bestD = -1.0f;
            for (int r = 0; r < 3; ++r) {
                const float rad = r == 0 ? 2.0f : (r == 1 ? 5.0f : 10.0f);
                for (int k = 0; k < 16; ++k) {
                    const float a = float(k) * (6.2831853f / 16.0f);
                    float tt = 0.0f, bb = 0.0f;
                    if (!field_.at(f->x + sinf(a) * rad, f->z + cosf(a) * rad, &tt, &bb)) continue;
                    if (salt && !seaColumn(tt)) continue;
                    if (tt - bb > bestD) { bestD = tt - bb; bestA = a; }
                }
            }
            // ...AND NOT FOR EVER ON A SHELF (user 2026-11-21: "I witnessed 2 catfish getting stuck in the water"): facing the
            // deep water, its step is taken only if no shallower than where it is -- on a bank that slopes up toward it every
            // step is, and it hung there facing the lake. kFishBoxedSec boxed: the slot goes back, the spawner puts one right
            f->boxedSec += dt;
            if (bestD < 0.3f || f->boxedSec > 4.0f) {
                f->live = false;
                return;
            }
            const float dA = atan2f(sinf(bestA - f->th), cosf(bestA - f->th));
            const float stepA = kFishFleeYaw * dt;
            f->th += clampf(dA, -stepA, stepA);
            float hereT = 0.0f, hereB = 0.0f;
            const float hereD = field_.at(f->x, f->z, &hereT, &hereB) ? hereT - hereB : 0.0f;
            const float sxp = f->x + sinf(f->th) * f->spd * dt;
            const float szp = f->z + cosf(f->th) * f->spd * dt;
            float tt = 0.0f, bb = 0.0f;
            if (field_.at(sxp, szp, &tt, &bb) && tt - bb >= minf(hereD, minD) - 0.05f &&
                (!salt || seaColumn(tt))) {
                f->x = sxp;
                f->z = szp;
            }
        }
        // where it IS, asked the same way -- a fish refused its step may
        // still be touching a bank it slid into last frame
        if (!swimmable(f->x, f->z, f->th, &topM, &bedM)) field_.at(f->x, f->z, &topM, &bedM);
    }

    // THE BODY STAYS UNDER THE SURFACE AND OFF THE BED. See kFishBedClearM
    // for why the clearance below is twice what it was.
    float lo = bedM + fishBedClearM(f->species);
    const float hi = topM - 0.14f;
    // ...IN A DEEP LAKE, THE TOP OF IT (user 2026-11-17: "I still cant see fish underwater"): a fish swam at its hold's
    // fraction of the WHOLE column -- in Diablo Lake's 58 m, 9 to 43 m down, where no light and no eye reaches. In open
    // water (the streamed maps' lakes) the band is the top kOpenFishBandM, as a lake's fish keep to its sunlit upper water
    constexpr float kOpenFishBandM = 6.0f;
    if (openWater) lo = std::max(lo, hi - kOpenFishBandM);
    const float prevY = f->y;
    if (hi > lo) {
        f->y += (lo + (hi - lo) * f->hold - f->y) * (1.0f - expf(-1.8f * dt));
        // AND THEN IT IS CLAMPED, which is not the same thing as easing
        // toward a target inside the band. A fish arriving from a leap, or
        // from a cell whose bed was a metre lower, is OUTSIDE the band on
        // the frame it arrives -- and an ease only ever gets it most of the
        // way back, which over a shelving bed is a fish with its belly in
        // the sand for a second at a time.
        f->y = clampf(f->y, lo, hi);
    } else {
        // A column too thin to hold it. It cannot be IN this water, so it
        // sits on top of the bed rather than inside it and the bank turn
        // above takes it off. Never the midpoint: on a 20 cm column the
        // midpoint is 10 cm inside the sand.
        f->y = bedM + fishBedClearM(f->species);
    }
    f->vy = (dt > 1e-5f) ? (f->y - prevY) / dt : 0.0f;
    // ...AND A SNAP IS NOT A SWIM (user 2026-11-18, Diablo Lake: "the fish are flying in the sky"): the clamp above moves
    // a fish into its band in ONE frame -- since the open-water band (kOpenFishBandM, 11-17) a school's follower spawned
    // at its leader's depth, or any fish from before, went up tens of metres at once, a "climb" of ~2,000 m/s. A leap
    // launches at the fish's own vy (stepFish's jump below), so that fish left the water at that speed and flew for
    // ever: measured 644 m, then 842 m, over a lake whose top is 298. A fish swims up or down a few metres a second
    constexpr float kFishVyMax = 2.5f;
    f->vy = clampf(f->vy, -kFishVyMax, kFishVyMax);

    // -- THE NOSE TIPS WITH THE CLIMB, AND ONLY A LITTLE ----------------
    const float pT = clampf(f->vy * kFishPitchGain, -kFishPitchMax, kFishPitchMax);
    f->pitch += (pT - f->pitch) * (1.0f - expf(-6.0f * dt));

    // -- THE TAIL BEAT IS LOCKED TO THE SWIM SPEED ----------------------
    //
    // "baseSpeed -> animFps, double speed -> EXACTLY 2x animFps. Render fps
    // never enters the equation." This is what makes the flee read as
    // effort rather than as the same fish moved faster.
    f->animClk += dt * (f->spd / (kFishCruise * fishSpeedMul(f->species))) * kFishAnimFps * fishAnimMul(f->species);

    // -- ...AND EVERY SO OFTEN IT COMES OUT OF THE WATER ----------------
    //
    // NOT WHILE FLEEING. A fish breaking away from you is doing one thing
    // and a fish showing off is doing another; v1 keeps them apart for the
    // same reason, and a leap that fires mid-flee reads as the flee having
    // been a run-up.
    //
    // DEEP WATER ONLY -- v1: "never from a shelf it could land back onto".
    // The check is the depth HERE, so a fish that has wandered into the
    // shallows simply does not leap until it is back out.
    if (clock_ > f->jumpAt && fishLeaps(f->species)) {
        const bool deep = (topM - bedM) >= maxf(kJumpMinDepthM, minD);
        // -- ...AND THE WHOLE ARC IS OVER WATER, OR IT IS NOT TAKEN ----
        //
        // Reported as "a fish tried to jump out of water bounds and got
        // stuck in the air". v1 has the rule and this file even quotes it
        // -- "a salmon's leap was validated at launch and must fly its arc
        // at full speed" -- but only the second half was implemented. The
        // arc was flown without ever checking where it came down.
        //
        // The range is the ballistic one: 2v/g seconds aloft times the
        // forward speed. Sampled at five points rather than only at the
        // splash-down, because a lake with an island in it can be wet at
        // both ends of a jump that lands on a rock in the middle.
        const float fwd0 = maxf(f->spd, kJumpFwd);
        const uint32_t h = hashU32(uint32_t(clock_ * 311.0f), uint32_t(f->x * 53.0f));
        const float v0 = kJumpVMin + hashUnit(0x7A1u, h) * (kJumpVMax - kJumpVMin);
        const float range = fwd0 * (2.0f * v0 / kJumpGrav);
        bool clear = true;
        for (int k = 1; k <= 5 && clear; ++k) {
            const float d = range * float(k) / 5.0f;
            float t2 = 0.0f, b2 = 0.0f;
            clear = field_.at(f->x + sinf(f->th) * d, f->z + cosf(f->th) * d, &t2, &b2) &&
                    (t2 - b2) >= kFishShallowM;
        }
        if (!fleeing && deep && clear) {
            f->jumpOn = true;
            f->broke = false;
            // IT LEAVES FROM WHERE IT IS, at the speed it already had. The
            // launch speed is a TARGET now (jumpTop) and the run-up above
            // eases onto it -- nothing is assigned to y, which is the whole
            // of the smooth transition.
            f->jumpTop = v0;
            // (never faster than the leap itself -- see kFishVyMax: a vy off a snap launched a fish into the sky)
            f->jumpV = clampf(f->vy, -v0, v0);
        }
        // The cooldown is reset whether or not the attempt fired, or a fish
        // in the shallows would launch on the first frame it reached depth.
        f->jumpAt = clock_ + kJumpCoolMin +
                    hashUnit(0x7A2u, hashU32(uint32_t(clock_ * 131.0f),
                                             uint32_t(f->z * 71.0f))) *
                        (kJumpCoolMax - kJumpCoolMin);
    }
}

void LakeLife::stepDuck(Duck *d, uint32_t i, float dt, const Vec3 &player) {
    // -- PROACTIVE EDGE AVOIDANCE ----------------------------------------
    //
    // The first DRY sample on each ray pushes back, weighted so a near bank
    // shoves harder than a far one. Summing eight of those gives a direction
    // into open water without any one of them having to be right.
    //
    // ...AND A LILY PAD IS A BANK AS FAR AS THIS FAN IS CONCERNED (user
    // 2026-09-14: "have ducks go around lillypads, not clip right through
    // them"). One clause, in the one place that already asks "can I go this
    // way" -- so a leaf turns her a metre and a half out, with the same
    // near-shoves-harder weighting, and the line behind her follows her
    // round it. Adding a second, separate avoider for pads would have given
    // the mother two opinions about her heading to average.
    //
    // THE PROBE CARRIES HER OWN WIDTH, so a gap between two leaves she does
    // not fit through is not read as a way out.
    float rx = 0.0f, rz = 0.0f;
    const float body = duckRadius(*d);
    for (int k = 0; k < 8; ++k) {
        const float a = float(k) * 0.785398f;
        const float sa = sinf(a), ca = cosf(a);
        for (float q = kDuckSeeMin; q <= kDuckSeeMax; q += kDuckSeeStep) {
            const float px = d->x + sa * q, pz = d->z + ca * q;
            if (field_.at(px, pz) && !padAt(px, pz, body)) continue;
            const float w = (kDuckSeeMax + 0.2f) - q;
            rx -= sa * w;
            rz -= ca * w;
            break;
        }
    }

    if (rx * rx + rz * rz > 0.02f) {
        float dth = atan2f(rx, rz) - d->th;
        dth = atan2f(sinf(dth), cosf(dth));
        // ...AND IT UNWINDS RATHER THAN COMPLETING THE CIRCLE. v1's guard:
        // past four radians the same way, take the long way to the same
        // heading. Without it a duck in a narrow inlet turns for ever,
        // because every ray on one side stays blocked.
        if (fabsf(d->turnAcc) > kDuckWindUp &&
            ((dth > 0.0f) == (d->turnAcc > 0.0f)))
            dth -= (dth > 0.0f ? 1.0f : -1.0f) * 6.2831853f;
        d->omT = clampf(dth * kDuckAvoidGain, -kDuckYaw, kDuckYaw);
    } else if (clock_ > d->tRe) {
        d->tRe = clock_ + kDuckWanderMin +
                 hashUnit(0xD11u, hashU32(i, uint32_t(clock_ * 37.0f))) *
                     (kDuckWanderMax - kDuckWanderMin);
        d->omT = (hashUnit(0xD12u, hashU32(i * 7u, uint32_t(clock_ * 53.0f))) - 0.5f) * 1.0f;
    }

    // -- A FISH LEAPT BESIDE HER (user 2026-09-30, point 4): she turns
    //    away from the splash and paddles off at kDuckStartleMul for
    //    kDuckStartleS. The bank still wins -- the fan above has already
    //    set omT when a shore is near, and this only steers open water.
    for (const Vec3 &sp : splashes_) {
        const float sx = d->x - sp.x, sz = d->z - sp.z;
        if (sx * sx + sz * sz < kDuckStartleM * kDuckStartleM)
            d->scareUntil = clock_ + kDuckStartleS, d->scareTh = atan2f(sx, sz);
    }
    const bool startled = clock_ < d->scareUntil;
    if (startled && rx * rx + rz * rz <= 0.02f) {
        const float dth = atan2f(sinf(d->scareTh - d->th), cosf(d->scareTh - d->th));
        d->omT = clampf(dth * kDuckAvoidGain, -kDuckYaw, kDuckYaw);
    }
    stepDuckBody(d, dt, startled ? kDuckSpeed * kDuckStartleMul : kDuckSpeed);
    // A PERSON IS NOT A THREAT TO A DUCK IN v1 and is not one here: it has
    // no flee state at all. What it has is the shore, which it is already
    // avoiding -- adding a flee would send it straight at one.
    (void)player;
}

void LakeLife::cryTick() {
    // ITS OWN LIFETIME. Cleared at the top of the one function that fills
    // it, so a frame on which the app forgets to drain cannot leave a tear
    // to be born twice -- and a frame on which the lake does not tick
    // cannot leave a stale one either.
    tears_.clear();
    for (Duck &d : ducks_) {
        if (!d.live || !d.orphan || d.cryTo < 0.0f) continue;
        if (clock_ > d.cryTo) {
            d.cryTo = -1.0f;   // wept out
            continue;
        }
        if (clock_ < d.cryNext || babyEyes_.empty()) continue;
        d.cryNext = clock_ + kCryGapSec;
        const Vec3 &e = babyEyes_[size_t(d.cryEye) % babyEyes_.size()];
        // ...AND IT WELLS OUT OF THE SIDE OF THE EYE, alternating cheeks.
        // Half a cell along the model's own X puts the droplet on the eye's
        // OUTER face, so it is visible the instant it is born instead of
        // spending its first frames buried inside the head -- v1's words.
        const float ex = e.x + ((d.cryEye & 1) ? 0.5f * VOXEL_M : -0.5f * VOXEL_M);
        ++d.cryEye;
        float m[9];
        yawMat(d.th, m);
        // The duckling's own model centre, which is what putDuck draws it
        // about: the translation there is (x - ox, y - oy + hy*0.45 + ride,
        // z - oz) and the centre is that plus m*(hx,hy,hz), so the ox/oy/oz
        // cancel and what is left is this.
        const float cyw = gDucklingBaked ? d.y + ducklingRideY() : d.y + babyHY_ * 0.45f + kDuckRideM;
        tears_.push_back(Vec3(d.x + m[0] * ex + m[1] * e.y + m[2] * e.z,
                              cyw + m[3] * ex + m[4] * e.y + m[5] * e.z,
                              d.z + m[6] * ex + m[7] * e.y + m[8] * e.z));
    }
}

void LakeLife::stepDuckling(Duck *d, uint32_t i, float dt) {
    // -- A LOOSE BROOD, NOT A LINE (user 2026-12-03: "before the duckling would follow in a single file line, but now
    //    have them follow in looser positionings. like in real life") ---------------------------------------------------
    //
    // It used to heel the sibling AHEAD of it, 0.9 m back: a rigid file. Real ducklings keep to the PARENT in a loose
    // knot: mostly behind and to either side, each its own place in the knot that wanders slowly, now and then one
    // dawdling a metre or two back (then the scramble to catch up), and bunched round her when she sits still. So:
    // every duckling follows the parent, never a sibling, toward a place in the parent's frame that drifts with the
    // clock and this duckling's own phase, kept a body apart from its siblings.
    const size_t mi = size_t(d->mom);
    if (mi >= ducks_.size() || !ducks_[mi].live) return;
    const Duck &lead = ducks_[mi];
    const float fx = sinf(lead.th), fz = cosf(lead.th);   // the parent's forward
    const float rx = fz, rz = -fx;                         // ...and its right
    const float ph = hashUnit(0xB0D1u, i) * 6.2831853f, ph2 = hashUnit(0xB0D2u, i) * 6.2831853f;
    const float side0 = (float(d->sib) - 1.0f) * 0.55f;   // left, middle, right of the knot to start with
    // moving: behind her, 0.7 .. 1.9 m back, a metre either side; still: round her, a metre or so off, ahead as well
    const float moving = clampf(lead.v / 0.25f, 0.0f, 1.0f);
    float back = 1.15f + 0.25f * float(d->sib) + 0.40f * sinf(clock_ * 0.11f + ph) + 0.20f * sinf(clock_ * 0.29f + ph2);
    float side = side0 + 0.55f * sinf(clock_ * 0.083f + ph2) + 0.15f * sinf(clock_ * 0.23f + ph);
    // a DAWDLE: in some 9-second spells one falls behind for a few seconds, then scrambles back
    {
        constexpr float kSpell = 9.0f;
        const float tt = clock_ + hashUnit(0xB0D3u, i) * kSpell;
        const int w = int(tt / kSpell);
        const float tw = tt - float(w) * kSpell;
        if (hashUnit(0xB0D4u, hashU32(i * 2654435761u, uint32_t(w))) < 0.22f && tw < 4.0f) back += 1.4f * sinf(tw / 4.0f * 3.14159265f);
    }
    const float ang = ph + 0.07f * clock_;                  // when she sits: its bearing round her drifts
    const float ring = 0.9f + 0.35f * sinf(clock_ * 0.17f + ph2);
    const float lx = moving * side + (1.0f - moving) * ring * sinf(ang);      // (in her frame: right, forward)
    const float lf = moving * -back + (1.0f - moving) * ring * cosf(ang);
    float tx = lead.x + rx * lx + fx * lf;
    float tz = lead.z + rz * lx + fz * lf;
    // A BODY APART: its place is pushed off any sibling's
    for (int s = 0; s < kBabyPerDuck; ++s) {
        if (s == d->sib) continue;
        const size_t si = size_t(babyIndex(d->mom, s));
        if (si >= ducks_.size() || !ducks_[si].live || ducks_[si].orphan) continue;
        const float qx = tx - ducks_[si].x, qz = tz - ducks_[si].z;
        const float q = sqrtf(qx * qx + qz * qz);
        if (q < 0.55f && q > 1e-4f) tx += qx / q * (0.55f - q), tz += qz / q * (0.55f - q);
    }
    const float ex = tx - d->x, ez = tz - d->z;
    const float e = sqrtf(ex * ex + ez * ez);

    // STRANDED: put it back by her rather than letting it swim across the lake to rejoin. v1 recycles at the same
    // distance and for the same reason -- a duckling crossing open water alone is not a duckling.
    const float mx = d->x - lead.x, mz = d->z - lead.z;
    if (mx * mx + mz * mz > kBabyLostM * kBabyLostM) {
        d->x = tx;
        d->z = tz;
        d->th = lead.th;
        d->om = 0.0f;
        return;
    }

    // -- FOLLOWING WITHOUT CHASING A POINT (user 2026-09-30: "the baby ducks are glitching out when following the
    //    mom") -- far from its place it heads for it; close, it takes her heading bent gently toward its place,
    //    blended by distance so there is no edge to flicker on; its speed is hers plus a correction for the gap along
    //    her line (a place just behind slows it, it never turns round for it). When she sits it noses about slowly.
    const float along = ex * fx + ez * fz;     // + : its place is still ahead of it
    const float lateral = ex * fz - ez * fx;   // + : its place is to the right of her line
    const float inLine = lead.th + clampf(lateral * 1.2f, -0.6f, 0.6f);
    const float chase = atan2f(ex, ez);
    const float wFar = clampf((e - 0.35f) / 0.75f, 0.0f, 1.0f);   // 0 in its place .. 1 well out of it
    float blend = chase - inLine;
    blend = atan2f(sinf(blend), cosf(blend));
    const float want = inLine + blend * maxf(wFar * wFar, 1.0f - moving);
    float dth = want - d->th;
    dth = atan2f(sinf(dth), cosf(dth));
    d->omT = clampf(dth * kDuckFollowGain, -kDuckYaw, kDuckYaw);
    const float spdMove = e > 1.3f ? kBabyFast : clampf(lead.v + 1.0f * along, 0.0f, kBabyFast);
    const float spdSit = e > 0.35f ? clampf(0.25f * e, 0.0f, 0.6f) : 0.0f;
    stepDuckBody(d, dt, moving * spdMove + (1.0f - moving) * spdSit);
}

void LakeLife::stepDuckBody(Duck *d, float dt, float spdWant) {
    // THE SPEED IS EASED, not set: a duck does not go from gliding to
    // paddling hard in a frame (and the duckling behind matches this)
    d->v += (spdWant - d->v) * (1.0f - expf(-4.0f * dt));
    const float spd = d->v;
    d->om += (d->omT - d->om) * (1.0f - expf(-6.0f * dt));
    d->th += d->om * dt;
    // The wind-up, leaked per second so it means "how far it has turned
    // lately" rather than "since it was born".
    d->turnAcc = d->turnAcc * expf(-0.48f * dt) + d->om * dt;

    // -- THE STEP, AND WHERE IT GOES IF IT CANNOT BE TAKEN -------------
    //
    // The avoidance above is a SOFT term and can be out-voted by the line;
    // this is the hard rule, and it keeps a duck off the bank AND off a
    // lily pad. A duckling has no fan at all -- one rule is what makes a
    // line rather than three ducklings converging on a point -- so for
    // three of every four bodies in a family this is the whole of it.
    //
    // IT SLIDES BEFORE IT GIVES UP, which is the fish's rule and was
    // learned there the hard way: a refused step that only adds a turn
    // becomes a SPIN once several headings are refused at once, and a
    // spinning leader whips its whole formation round itself. Trying the
    // same speed a little either side is what turns "stopped dead against a
    // leaf" into "went round it".
    const float off[5] = {0.0f, kDuckSlideA, -kDuckSlideA, kDuckSlideB, -kDuckSlideB};
    const float r = duckRadius(*d);
    float topM = 0.0f;
    bool moved = false;
    for (int k = 0; k < 5 && !moved; ++k) {
        const float th = d->th + off[k];
        const float nx = d->x + sinf(th) * spd * dt;
        const float nz = d->z + cosf(th) * spd * dt;
        if (!field_.at(nx, nz, &topM)) continue;
        if (padAt(nx, nz, r)) continue;
        d->x = nx;
        d->z = nz;
        moved = true;
    }
    if (!moved) {
        d->th += 2.5f * dt;
        field_.at(d->x, d->z, &topM);
    }
    // IT SITS ON THE WATER AND RIDES IT. kDuckSway is v1's: half the swell,
    // so it moves with the surface without pumping.
    //
    // ...AND ON THE SURFACE AT HER OWN COLUMN, for the reason the lily pad
    // does -- see WaterField::exactTop. She floats, so a two-metre sample
    // of a stepped surface sinks her by the size of the step.
    {
        float exact = topM;
        if (terrain_ && WaterField::exactTop(*terrain_, padMemo_, d->x, d->z, &exact))
            topM = exact;
    }
    const float want = topM + kDuckSway * kDuckBobM * sinf(clock_ * 1.1f + float(d->sib));
    d->y += (want - d->y) * (1.0f - expf(-4.0f * dt));
}

void LakeLife::duckOffPads(float dt) {
    if (pads_.empty()) return;
    // EVERY LIVE PAIR IS MEASURED, not only the overlapping ones -- see
    // duckPads. The push below still only touches the ones that overlap.
    const float cap = kDuckPadPushM * dt;
    for (Duck &d : ducks_) {
        if (!d.live) continue;
        const float r = duckRadius(d);
        for (const Pad &q : pads_) {
            if (!q.live) continue;
            const float dx = d.x - q.x, dz = d.z - q.z;
            const float rr = r + padRadius(q.model);
            const float d2 = dx * dx + dz * dz;
            // -- AND THIS IS WHERE IT IS COUNTED ------------------------
            //
            // A clash is a body-ticks number, not an event: "how often is
            // some part of a duck inside some leaf" is the thing that was
            // reported and the thing that has to go to zero. The ENCOUNTERS
            // are counted beside it, because 0 clashes over a run where
            // nothing ever came near a pad says nothing at all -- it is the
            // ratio that means something. See the offline lake report.
            padClosest_ = minf(padClosest_, maxf(0.0f, sqrtf(d2) - rr));
            if (d2 < (rr + kDuckNearPadM) * (rr + kDuckNearPadM)) ++padNear_;
            if (d2 >= rr * rr) continue;
            const float l = sqrtf(d2);
            ++padClash_;
            padWorst_ = maxf(padWorst_, rr - l);
            // Dead centre has no direction to leave by; her own heading is
            // as good an answer as any and it does not divide by zero.
            const float ux = l > 1e-4f ? dx / l : sinf(d.th);
            const float uz = l > 1e-4f ? dz / l : cosf(d.th);
            const float push = minf(rr - l, cap);
            const float nx = d.x + ux * push, nz = d.z + uz * push;
            // ONTO WATER ONLY. Pushing a duck out of a leaf and into the
            // bank is not an improvement.
            if (!field_.at(nx, nz)) continue;
            d.x = nx;
            d.z = nz;
        }
    }
}

void LakeLife::stepPad(Pad *p, float dt, const VoxelTerrain &terrain) {
    // The spin is FREE and has nothing to do with the drift -- the JS
    // engine keeps `th` and `mth` apart for exactly this, and a pad whose
    // nose follows its drift reads as a boat.
    p->th += p->spin * dt;

    if (clock_ > p->turnAt) {
        p->turnAt = clock_ + kLilyTurnMin +
                    hashUnit(0x71Du, hashU32(uint32_t(clock_ * 61.0f),
                                             uint32_t(p->x * 29.0f))) *
                        (kLilyTurnMax - kLilyTurnMin);
        p->mth += (hashUnit(0x71Eu, hashU32(uint32_t(clock_ * 83.0f),
                                            uint32_t(p->z * 31.0f))) -
                   0.5f) * 1.2f;
    }
    // SHORE AHEAD: CURL AWAY. Five voxels of lookahead in the JS engine,
    // which is half a metre; ours looks a pad's width ahead instead,
    // because the field is metre-grained and half a metre is inside one
    // cell.
    // -- THE LEASH ON ITS SITE, WHICH OVERRIDES THE WANDER -------------
    //
    // A pad drifts at 0.11 m/s, which is 40 m an hour -- slow enough to
    // read as still and fast enough that, over a session, a pad ends up
    // nowhere near the cell that owns it. The slot is recycled on the SITE
    // now (see recycle), so an un-leashed pad would be taken away while it
    // was still in plain view, and a new one would appear at the site it
    // had abandoned.
    //
    // Same shape as the butterflies' leash: it does not stop the drift, it
    // turns it round when it has gone far enough.
    {
        const float lx = p->x - p->sx, lz = p->z - p->sz;
        if (lx * lx + lz * lz > kLilyLeashM * kLilyLeashM) {
            const float home = atan2f(-lx, -lz);
            const float e = atan2f(sinf(home - p->mth), cosf(home - p->mth));
            p->mth += clampf(e * 1.6f, -kLilyShoreTurn, kLilyShoreTurn) * dt;
        }
    }

    // THREE METRES OF LOOKAHEAD, not one and a half. The field's cell went
    // from one metre to two (see WaterField::kCellM), and a lookahead
    // shorter than a cell samples the cell the pad is already in -- which
    // is always wet, so the curl never fired and pads drifted onto banks.
    if (!field_.at(p->x + sinf(p->mth) * 3.0f, p->z + cosf(p->mth) * 3.0f))
        p->mth += kLilyShoreTurn * dt;

    const float wantX = p->x + sinf(p->mth) * kLilyDrift * dt;
    const float wantZ = p->z + cosf(p->mth) * kLilyDrift * dt;

    // -- THE BROAD PHASE: IS THERE A BANK ANYWHERE NEAR THIS LEAF -------
    //
    // Eight field samples at three metres. If every one of them is water
    // the nearest shore is further off than a pad travels in a frame (0.11
    // m/s, so under two millimetres), and the exact test below -- nine
    // terrain columns, twice -- is not worth running.
    bool nearBank = false;
    for (int k = 0; k < kShoreRimSamples && !nearBank; ++k) {
        const float a = float(k) * (6.2831853f / float(kShoreRimSamples));
        if (!field_.at(p->x + sinf(a) * kLilyNearBankM, p->z + cosf(a) * kLilyNearBankM))
            nearBank = true;
    }

    float topM = 0.0f;
    if (!nearBank) {
        if (field_.at(wantX, wantZ, &topM)) {
            p->x = wantX;
            p->z = wantZ;
            // IT FLOATS, so its underside sits ON the surface rather than
            // in it. The model's own half height is what keeps a thick pad
            // from being half drowned.
            p->y = topM;
        }
        return;
    }

    // -- THE NARROW PHASE: EXACTLY WHERE THE WATER ENDS -----------------
    //
    // Asked of the terrain, per column, over the leaf's whole footprint --
    // and asked by scene/shore.h, which is where it lives so that a test can
    // drive it without a device. A leaf is a Floater and nothing about this
    // is particular to a lily: anything that drifts on water and must not
    // end up in the sand wants exactly this.
    Floater fl;
    fl.x = p->x;
    fl.z = p->z;
    fl.mth = p->mth;
    fl.spin = p->spin;
    const ShoreHit hit = driftFloater(terrain, padMemo_, &fl, padRadius(p->model),
                                      kLilyDrift * dt, kLilyPushM * dt, kLilyBounceSpin,
                                      kLilySpinMax * 1.5f);
    // A LEAF THAT CANNOT GET BACK ON THE WATER IS NOT SOMETHING TO KEEP
    // PUSHING. See kLilyStuckSec.
    p->stuck = (hit == ShoreHit::Aground) ? p->stuck + dt : 0.0f;
    if (p->stuck > kLilyStuckSec) p->retire = true;
    p->x = fl.x;
    p->z = fl.z;
    p->mth = fl.mth;
    p->spin = fl.spin;
    // THE SURFACE COMES FROM THE TERRAIN, AT THE LEAF'S OWN COLUMN.
    // See WaterField::exactTop for why the field's two-metre cell is not
    // good enough for something that FLOATS. The field is still what says
    // whether there is water here at all -- a pad off the edge of it keeps
    // the height it had rather than dropping to the bed.
    if (field_.at(p->x, p->z, &topM)) {
        float exact = topM;
        if (WaterField::exactTop(terrain, padMemo_, p->x, p->z, &exact)) topM = exact;
        p->y = topM;
    }
}

void LakeLife::stepDfly(Dfly *d, float dt, const Vec3 &player) {
    // -- IT BREAKS WHEN YOU GET CLOSE, AND THE HOLD IS WHY IT DOES NOT
    //    FLICKER AT THE RIM. Same shape as the fish's, same constants as
    //    the butterflies'.
    const float px = d->x - player.x, py = d->y - player.y, pz = d->z - player.z;
    if (!gLifeIgnoresPlayer && px * px + py * py + pz * pz < kDflyThreatM * kDflyThreatM)
        d->fleeUntil = clock_ + kDflyFleeHold;
    const bool fleeing = clock_ < d->fleeUntil;
    // -- THE SPEED IS EASED (user 2026-09-30: "smooth out the movement of
    //    the ... dragon flies"). It went from 0 to 5.2 m/s the frame it left
    //    a leaf, and doubled in one frame when startled.
    const float spdWant = kDflySpeed * (fleeing ? kDflyFleeMul : 1.0f);
    d->v += (spdWant - d->v) * (1.0f - expf(-kDflyAccel * dt));

    // -- THE LANDING SUSPENDS THE FLIGHT, AND RETURNS -------------------
    //
    // v1's rule and its reason: the altitude servo and the wander below are
    // what hold a flyer in the air, and there is no way to reach a surface
    // with them running. So everything from here to the end of the descent
    // is handled by stepPerch and nothing else gets a say.
    if (d->ph != 0) {
        stepPerch(d, dt, fleeing);
        d->v = 0.0f;   // it leaves the leaf from a standstill
        return;
    }
    // ...and while it is flying, it decides whether to come down.
    if (clock_ > d->phAt) {
        if (fleeing) d->phAt = clock_ + kDflyRetryMin;
        else tryLand(d);
    }

    if (clock_ > d->turnAt) {
        d->turnAt = clock_ + 0.6f + hashUnit(0x3C1u, hashU32(uint32_t(clock_ * 53.0f),
                                                            uint32_t(d->x * 37.0f))) * 1.4f;
        // A NEW LINE WITHIN +-1.8 rad OF THE ONE IT IS ON (was anywhere
        // round the circle: a U-turn every second or two).
        d->wantTh = d->th + (hashUnit(0x3C2u, hashU32(uint32_t(clock_ * 71.0f),
                                                     uint32_t(d->z * 41.0f))) - 0.5f) * 3.6f;
    }
    // THE LEASH IS A GOAL, NOT A WALL. Past its radius the home simply
    // becomes the thing it wants to fly at, so it turns back of its own
    // accord instead of hitting an invisible edge -- which is how the
    // butterflies' leash works and why they never bounce.
    const float hx = d->hx - d->x, hz = d->hz - d->z;
    const float leash = dflyRoams(*d) ? kDflySwampLeashM : kDflyLeashM;   // see dflyAir
    if (hx * hx + hz * hz > leash * leash) d->wantTh = atan2f(hx, hz);

    // -- IT SEES THE BANK COMING. A point ahead -- farther the faster it
    //    flies -- that is not over water turns it for home now, harder,
    //    so it curves away along the water instead of flying into the
    //    edge, stopping dead and spinning there.
    float probeM = 0.0f;
    const float look = 0.6f + d->v * 0.35f;
    const bool dryAhead = !dflyAir(d->x + sinf(d->th) * look, d->z + cosf(d->th) * look, &probeM);
    if (dryAhead) {
        // the nearest bearing either side that has water ahead, turning
        // first the way home lies; home itself only if none has
        const float toHome = atan2f(sinf(atan2f(hx, hz) - d->th), cosf(atan2f(hx, hz) - d->th));
        const float sgn = toHome >= 0.0f ? 1.0f : -1.0f;
        static const float kOff[7] = {0.7f, -0.7f, 1.4f, -1.4f, 2.2f, -2.2f, 3.1f};
        bool found = false;
        for (float o : kOff) {
            const float t = d->th + o * sgn;
            if (dflyAir(d->x + sinf(t) * look, d->z + cosf(t) * look, &probeM)) {
                d->wantTh = t;
                found = true;
                break;
            }
        }
        if (!found && hx * hx + hz * hz > 1e-4f) d->wantTh = atan2f(hx, hz);
    }
    const float err = atan2f(sinf(d->wantTh - d->th), cosf(d->wantTh - d->th));
    const float turnMax = dryAhead ? 5.0f : 3.0f;
    d->th += clampf(err * 3.0f, -turnMax, turnMax) * dt;
    // ...and slows into a hard turn, rather than drawing a wide one at speed
    const float spd = d->v * (0.55f + 0.45f * cosf(clampf(err, -1.57f, 1.57f)));

    const float nx = d->x + sinf(d->th) * spd * dt;
    const float nz = d->z + cosf(d->th) * spd * dt;
    float topM = 0.0f;
    if (dflyAir(nx, nz, &topM)) {
        d->x = nx;
        d->z = nz;
        d->stuck = 0.0f;
    } else {
        // -- OVER THE WATER, NOT OVER THE BANK, AND IT MUST NOT STOP -----
        //
        // A dragonfly that wanders onto dry land is a fly; the one thing
        // that makes it read as a dragonfly is that it works the surface.
        // But refusing the step and setting an intent is not enough on its
        // own, and that is what stuck them: if the home direction also left
        // the water it was refused every frame for ever, and a dragonfly
        // sitting exactly ON its home asked atan2(0, 0), which does not
        // even turn.
        //
        // So it TURNS HARD, every frame it is blocked -- the same thing the
        // fish does at a bank -- and after kDflyStuckSec of getting
        // nowhere it stops trusting its heading at all and takes a fresh
        // one from the hash. Between the two there is no way to sit still.
        // (2026-09-30: no snap. It turned 4 rad/s on the spot and then
        //  JUMPED to a fresh heading; now it loses speed and turns at its
        //  hard rate toward home, and a fresh want is only a want.)
        d->stuck += dt;
        d->v *= expf(-4.0f * dt);
        if (hx * hx + hz * hz > 1e-4f) d->wantTh = atan2f(hx, hz);
        if (d->stuck > kDflyStuckSec) {
            d->stuck = 0.0f;
            d->wantTh = hashUnit(0x3C9u, hashU32(uint32_t(clock_ * 977.0f),
                                                 uint32_t(d->x * 13.0f))) * 6.2831853f;
        }
    }
    if (dflyAir(d->x, d->z, &topM)) {
        const float want = topM + kDflyLoM +
                           (kDflyHiM - kDflyLoM) *
                               (0.5f + 0.5f * sinf(clock_ * 1.7f + d->phase));
        d->y += (want - d->y) * (1.0f - expf(-3.0f * dt));
    }
    d->phase += dt * 0.0f;   // the phase is fixed per insect; see fill()
}

void LakeLife::tryLand(Dfly *d) {
    int best = -1;
    float bestD2 = kDflyReachM * kDflyReachM;
    for (size_t i = 0; i < pads_.size(); ++i) {
        const Pad &p = pads_[i];
        if (!p.live || p.dying >= 0.0f) continue;   // not one that is leaving
        bool taken = false;
        for (const Dfly &o : flies_)
            if (o.live && o.pad == int(i)) { taken = true; break; }
        if (taken) continue;
        const float dx = p.x - d->x, dz = p.z - d->z;
        const float q = dx * dx + dz * dz;
        if (q >= bestD2) continue;
        bestD2 = q;
        best = int(i);
    }
    if (best < 0) {
        d->phAt = clock_ + kDflyRetryMin +
                  hashUnit(0x3D1u, hashU32(uint32_t(clock_ * 89.0f), uint32_t(d->x * 31.0f))) *
                      (kDflyRetryMax - kDflyRetryMin);
        return;
    }

    // PIN THE FRAME, NOT THE PLACE. Where it is standing relative to the
    // leaf RIGHT NOW, expressed in the leaf's own basis -- clamped onto the
    // leaf, so it sets down on the pad rather than beside it.
    const Pad &p = pads_[size_t(best)];
    const float c = cosf(p.th), sn = sinf(p.th);
    const float dx = d->x - p.x, dz = d->z - p.z;
    float ox = dx * c - dz * sn;
    float oz = dx * sn + dz * c;
    // Clamped onto THIS leaf, not onto a constant -- see kDflyOnPadFrac.
    const size_t mi = size_t(p.model);
    const float lim = kDflyOnPadFrac * minf(mi < lilyHX_.size() ? lilyHX_[mi] : 0.2f,
                                            mi < lilyHZ_.size() ? lilyHZ_[mi] : 0.2f);
    const float r = sqrtf(ox * ox + oz * oz);
    if (r > lim && r > 1e-5f) {
        ox *= lim / r;
        oz *= lim / r;
    }
    d->ph = 1;
    d->pad = best;
    d->pox = ox;
    d->poz = oz;
    d->pth = d->th - p.th;   // the heading it arrives on is the one it keeps
    d->dropAt = clock_ + kDflyDropMaxS;
}

void LakeLife::stepPerch(Dfly *d, float dt, bool fleeing) {
    // THE LEAF CAN GO AWAY UNDER IT -- recycled, or fading out at the edge
    // of the drop radius. That is not a special case, it is the same abort
    // as being startled.
    const bool lost = d->pad < 0 || size_t(d->pad) >= pads_.size() ||
                      !pads_[size_t(d->pad)].live;
    if (lost) {
        d->pad = -1;
        if (d->ph != 3) d->ph = 3;
    }

    if (d->ph != 3 && d->pad >= 0) {
        const Pad &p = pads_[size_t(d->pad)];
        const float c = cosf(p.th), sn = sinf(p.th);
        // The inverse of the pin in tryLand: out of the pad's basis and
        // back into the world.
        const float wx = p.x + d->pox * c + d->poz * sn;
        const float wz = p.z - d->pox * sn + d->poz * c;
        const float wy = p.y + kDflyPerchM;

        if (d->ph == 1) {
            // STRAIGHT DOWN ONTO IT. Horizontally it is already locked to
            // the leaf -- it does not fly TO the pad, it rides the pad and
            // loses height.
            d->x = wx;
            d->z = wz;
            d->y += (wy - d->y) * (1.0f - expf(-kDflyDropRate * dt));
            d->th = p.th + d->pth;
            if (fleeing || clock_ > d->dropAt) {
                d->ph = 3;   // startled, or took too long -- v1's two aborts
            } else if (fabsf(d->y - wy) < 0.06f) {
                d->y = wy;
                d->ph = 2;
                d->phAt = clock_ + kDflySitMin +
                          hashUnit(0x3D2u, hashU32(uint32_t(clock_ * 61.0f),
                                                   uint32_t(d->x * 43.0f))) *
                              (kDflySitMax - kDflySitMin);
            }
            return;
        }

        // SITTING: dead still ON the leaf, in the leaf's frame. v1 holds
        // its landed ladybug perfectly rigid and kills the bob for exactly
        // this reason -- anything left moving reads as a hover.
        d->x = wx;
        d->z = wz;
        d->y = wy;
        d->th = p.th + d->pth;
        d->stuck = 0.0f;
        if (fleeing || clock_ > d->phAt) d->ph = 3;
        return;
    }

    // CLIMBING OUT, back into the band it cruises in. It is flying again
    // the moment it gets there, and the next landing is a fly-interval away.
    float topM = 0.0f;
    const float want = field_.at(d->x, d->z, &topM) ? topM + kDflyLoM : d->y + 1.0f;
    d->y += (want - d->y) * (1.0f - expf(-kDflyDropRate * dt));
    d->pad = -1;
    if (d->y >= want - 0.08f) {
        d->ph = 0;
        d->phAt = clock_ + kDflyFlyMin +
                  hashUnit(0x3D3u, hashU32(uint32_t(clock_ * 97.0f), uint32_t(d->z * 29.0f))) *
                      (kDflyFlyMax - kDflyFlyMin);
    }
}

void LakeLife::recycle(const Vec3 &player, float dt) {
    const float d2 = kLakeDropM * kLakeDropM;
    const float pd2 = padReachM * padReachM;
    auto far2 = [&](float x, float z) {
        const float dx = x - player.x, dz = z - player.z;
        return dx * dx + dz * dz > d2;
    };
    // ...AND THE PADS GET THE GROUND'S OWN RADIUS -- see padReachM.
    auto padFar2 = [&](float x, float z) {
        const float dx = x - player.x, dz = z - player.z;
        return dx * dx + dz * dz > pd2;
    };
    auto age = [&](bool gone, float *a, float *dying, bool *live) {
        *a += dt;
        if (gone && *dying < 0.0f) *dying = 0.0f;
        if (!gone && *dying >= 0.0f) *dying = -1.0f;
        if (*dying >= 0.0f) {
            *dying += dt;
            if (*dying >= kLakeFadeSec) *live = false;
        }
    };
    for (Fish &f : fish_) if (f.live) age(far2(f.x, f.z), &f.age, &f.dying, &f.live);
    for (Loon &l : loons_) if (l.live) age(far2(l.x, l.z), &l.age, &l.dying, &l.live);
    promoteSchools();
    // MEASURED FROM THE SITE, NOT FROM THE ANIMAL -- for pads and flies,
    // which have one. The butterflies' rule, and their note says why: "a
    // slot is given up when its HOME leaves range, never when the insect
    // does". A pad that has drifted five metres downwind is still the pad
    // belonging to that cell, and recycling it on its own position would
    // free a site that is plainly still in view. Fish have no site to
    // return to once they are swimming, so they are judged where they are.
    for (Pad &p : pads_)
        if (p.live) age(p.retire || padFar2(p.sx, p.sz), &p.age, &p.dying, &p.live);
    for (Dfly &d : flies_)
        if (d.live) age(d.retire || far2(d.hx, d.hz), &d.age, &d.dying, &d.live);
    // THE FAMILY IS JUDGED BY THE MOTHER. A duckling holds a spot behind
    // her, so its distance from the player is hers to within a metre --
    // and letting the two be recycled independently is how you get three
    // ducklings following nothing.
    for (size_t i = 0; i < ducks_.size(); ++i) {
        Duck &d = ducks_[i];
        if (!d.live) continue;
        // ...AND AN ORPHAN IS ITS OWN MOTHER FOR THIS PURPOSE. THIS is
        // where the brood used to vanish: a killed mother is Duck{}, which
        // sits at the world ORIGIN, and far2(0,0) is true everywhere a
        // player ever stands -- so the instant she died every one of her
        // ducklings was judged to be thirty metres away and aged out. They
        // did not wander off; they were retired by a test asked about a
        // corpse's coordinates.
        const Duck &m = (d.mom < 0 || d.orphan) ? d : ducks_[size_t(d.mom)];
        age(far2(m.x, m.z), &d.age, &d.dying, &d.live);
    }
}

void LakeLife::promoteSchools() {
    for (size_t li = 0; li < fish_.size(); ++li) {
        if (fish_[li].live && fish_[li].lead == -1) continue;
        // Anyone still following this index has lost their leader -- either
        // it died, or it was refilled as a follower of someone else.
        int heir = -1;
        for (size_t i = 0; i < fish_.size(); ++i)
            if (fish_[i].live && fish_[i].lead == int(li)) { heir = int(i); break; }
        if (heir < 0) continue;
        int wlo = kSchoolMin, whi = kSchoolMax;
        schoolRange(fish_[li].species, &wlo, &whi);
        const int want = fish_[li].want > 0 ? fish_[li].want : wlo;
        fish_[size_t(heir)].lead = -1;
        fish_[size_t(heir)].want = want;
        fish_[size_t(heir)].slotR = 0.0f;
        fish_[size_t(heir)].slotF = 0.0f;
        for (size_t i = 0; i < fish_.size(); ++i) {
            Fish &f = fish_[i];
            if (!f.live || f.lead != int(li)) continue;
            f.lead = heir;
            // NEW PLACES ALL ROUND. The old offsets were relative to a fish
            // that has gone, and the heir was one of the followers -- so
            // keeping them would leave a shoal arranged around a hole, with
            // one fish trying to occupy the spot it is now standing in.
            rollSlot(&f, hashU32(uint32_t(li) * 2654435761u, uint32_t(i)));
        }
    }
}

bool LakeLife::columnOpen(float x, float z, uint8_t woods) const {
    if (terrain_ && !(woods & kWoodCherry) &&
        terrain_->cherryMix(x, z) >= 0.5f)
        return false;
    // -- ...AND NOT THE ANTARCTIC SEA, 2026-09-26 -----------------
    //
    // The same one gate, for the same reason: every population in
    // this file draws its home from here, and not one of them --
    // koi, lily pads, a mallard and her brood, dragonflies --
    // belongs in the Southern Ocean off a glacier front. The arctic
    // band's water is the island's sea carveWorld wrote, and it is the
    // penguins' shore, not a pond's.
    if (terrain_ && !(woods & kWoodArctic) &&
        (terrain_->arcticMix(x, z) >= 0.5f || terrain_->arcticMapAt(x, z) >= 0.5f))
        return false;   // ...and the measured arctic's winter lakes (2026-09-29): no pads, ducks, dragonflies
    // -- ...AND NOT THE SWAMP, 2026-09-28 --------------------------
    //
    // (user: "rmeove all the other life thats currently in the
    //  swamp".) Its roster is by name -- the dragonflies stay, and
    //  the lily pads, which are plants -- so those two callers name
    //  kWoodSwamp and every fish and duck is refused here.
    if (terrain_ && !(woods & kWoodSwamp) && terrain_->swampMix(x, z) >= 0.5f)
        return false;
    // ...NOR A CHANNEL THAT OPENS ONTO IT. The half of a channel
    // on the far side of the border belongs to the neighbouring
    // piece by the map, and by the eye it is the same cold water
    // lapping the ice: the first run found 32 lily pads floating
    // off Whalers Bay. Within the channel and its beach of an
    // arctic border, the water is the arctic's.
    if (terrain_ && !(woods & kWoodArctic) && !terrain_->forced) {
        const VoxelTerrain::RegionHit rh = terrain_->regionAt(x, z);
        if (rh.other == Biome::Arctic &&
            rh.border < VoxelTerrain::kChannelHalfM + VoxelTerrain::kChannelBeachM)
            return false;
    }
    return true;
}

void LakeLife::gatherSites(const Vec3 &player, float cellM, uint32_t salt, float minDepthM,
                     float birthMinM, float birthFarM,
                     float placeM, uint8_t woods) {
    sites_.clear();
    const int r = int(placeM / cellM) + 1;
    const int c0x = int(floorf(player.x / cellM)), c0z = int(floorf(player.z / cellM));
    for (int dz = -r; dz <= r; ++dz)
        for (int dx = -r; dx <= r; ++dx) {
            Site st;
            st.cx = c0x + dx;
            st.cz = c0z + dz;
            siteOf(cellM, salt, st.cx, st.cz, &st.x, &st.z);
            const float ex = st.x - player.x, ez = st.z - player.z;
            st.d2 = ex * ex + ez * ez;
            if (st.d2 > placeM * placeM) continue;
            // ...AND NOT UNDER YOUR NOSE. See kBirthMinM: a site inside the
            // floor is a real site and stays a candidate -- it is simply
            // not one a creature may be BORN into while you are stood next
            // to it. Waived for a tick after a teleport, when there is no
            // previous frame to pop against.
            if (!birth_.mayAt(ex, ez, birthMinM, birthFarM)) continue;
            // -- NOT A CHERRY LAKE, 2026-09-19 ---------------------
            //
            // (user: "only the worm, pink bird, flamingos and pink
            //  butterflies should be in the cherry forest".)
            //
            // ONE GATE FOR THE WHOLE LAKE. Every population in this file
            // -- six fish, the ducks and their brood, the lily pads and the
            // dragonflies -- draws its home from this list, so refusing the
            // column here is refusing all of them, and there is no roster
            // to keep in step with the ask.
            //
            // The cherry band has water because its ground IS the oak's by
            // construction (see VoxelTerrain::woodWeights); it is the one
            // thing the fold gave it that the blossom's roster does not
            // want.
            // -- ...UNLESS THIS POPULATION IS THE BLOSSOM'S OWN --------
            //
            // (user 2026-09-21: "not seeing the pink betta fish still".)
            //
            // THIS LINE IS WHY. The note above is about keeping the lake's
            // ordinary roster out of a band whose roster was authored by
            // name -- and it refuses the COLUMN, so it refuses every
            // population that draws a home from this list. The betta was
            // given a kWoodCherry gate in the last batch and then had every
            // one of its candidate sites thrown away here before the gate
            // could ever see one.
            //
            // A population that BELONGS to the cherry is the one exception
            // the old rule never had to express, because until the betta
            // there was not one.
            if (!columnOpen(st.x, st.z, woods)) continue;   // the cherry, arctic and swamp gates
            if (!field_.at(st.x, st.z, &st.top, &st.bed)) continue;
            {
                const float sdx = st.x - stockX, sdz = st.z - stockZ;
                const bool stocked = stockNow_ && stockR > 0.0f && sdx * sdx + sdz * sdz < stockR * stockR;
                if (st.top - st.bed < (stocked ? std::min(minDepthM, kFishShallowM + 0.1f) : minDepthM)) continue;
            }
            if (seaOnly_ && !seaColumn(st.top)) continue;   // the sea's own, its water only
            // LILY PADS ARE FRESH WATER (user 2026-10-07: "get lillypads out of the
            // tropical ocean. keep them in the water within the land though"):
            // never on the sea, still on every stream and pond above it
            if (salt == kPadSalt && seaColumn(st.top)) continue;
            sites_.push_back(st);
        }
    // -- IN HASH ORDER, NOT NEAREST FIRST ----------------------------
    //
    // (user 2026-09-21: "the fish and lillypads are not spawning in
    //  correctly ... they are only spawning in certain spots. along with
    //  the ducks. the spawning rate should be consistent over the entire
    //  body of water." And, separately, "life is clustering".)
    //
    // THIS SORTED BY DISTANCE AND freeSite TAKES THE FRONT, so every fish,
    // duck, pad and dragonfly was placed at the NEAREST free site it could
    // find. A fixed number of slots handed out nearest-first is a ring of
    // life around the player and an empty lake past it -- which is the
    // screenshot exactly: pads thick in the near water and not one in the
    // far half.
    //
    // THE LAND POPULATIONS ALREADY KNEW. Bunnies::fill takes its sites in
    // HASH order and says why in as many words: "two of an animal taken
    // nearest-first are two of it at your feet, and none of it anywhere
    // else". siteOrder is that hash -- a value per cell, stable, with no
    // reference to where the player is standing -- so the same lake fills
    // the same way from wherever it is looked at, and the density is the
    // lattice's rather than the viewer's.
    //
    // THE BIRTH FLOOR STILL APPLIES: mayAt above already refused anything
    // too close to be watched arriving, so ordering by hash cannot spawn
    // something in your face.
    std::sort(sites_.begin(), sites_.end(), [&](const Site &a, const Site &b) {
        return siteOrder(salt, a.cx, a.cz) < siteOrder(salt, b.cx, b.cz);
    });
}

int LakeLife::shortSchool(int species, size_t lo, size_t hi) const {
    for (size_t i = lo; i < hi; ++i) {
        const Fish &f = fish_[i];
        if (!f.live || f.lead != -1 || f.want <= 0 || f.species != species) continue;
        if (schoolSize(int(i)) < f.want) return int(i);
    }
    int free = 0;
    // A killed fish's slot is not room -- see KillHold.
    for (size_t i = lo; i < hi; ++i) free += (fish_[i].live || fishHold_.held(int(i))) ? 0 : 1;
    int smin = kSchoolMin, smax = kSchoolMax;
    schoolRange(species, &smin, &smax);
    if (free >= smin) return -1;   // there is room to found a real one

    int best = -1, bestN = smax;
    for (size_t i = lo; i < hi; ++i) {
        const Fish &f = fish_[i];
        if (!f.live || f.lead != -1 || f.want <= 0 || f.species != species) continue;
        const int n = schoolSize(int(i));
        if (n >= bestN) continue;
        bestN = n;
        best = int(i);
    }
    return best;
}

void LakeLife::fillFish(const Vec3 &player, size_t lo, size_t hi, int species,
                  const std::vector<FishFrame> &strip, float cellM, uint32_t salt, bool schools,
                  uint8_t woods, uint8_t notIn) {
    if (strip.empty()) return;
    // ...BUT ONLY THREE OF THEM (user 2026-11-20: "remove all of the tropical fish from the water.... I just want to see
    // salmon, cod, and bass"): on the real-world maps' lakes the salmon (0), the bass (1) and the cod (7) and no other
    // ...AND THE CATFISH (4) -- "also add the catfish to the waters... he travels alone" (its row: no school, alone)
    // (the shallows' minnows and blue gill were let in here 2026-12-01 and taken out again the same evening -- user: "take
    //  the minnows and blue gill out of the game")
    // ...THE BLUEGILL BACK (5), IN SCHOOLS (user 2026-12-09: "put the blue gill in the waters. put them in packs like the
    //  other schools") -- the WildMesh bake, life/blue_gill
    if (openWater && species != 0 && species != 1 && species != 4 && species != 5 && species != 7) return;
    // OPEN WATER (the real-world map): no band, no salt -- every fish in any lake (see openWater)
    if (openWater) woods = 0, notIn = 0;
    const bool sea = seaSpecies(species) && !openWater;
    // ...AND NOT IN A PUDDLE (user 2026-10-12: "DONT SPAWN FISH in puddles of water"): on the real-world map a
    // pond is dug deeper the further from its shore (ClipGround's shore rule), so 3 m of water is ~13 m from any
    // bank -- a lake's open water, never a creek's pool or a pond in the woods
    // ...AND INTO THE SHALLOWS (user 2026-11-19: "can you spawn fish in shallow water... they dont seem to spawn at all"):
    // 1.2 m, not 3 -- the shelf is that deep ~4 m out from its bank, so the shallows hold fish and a puddle still does not
    constexpr float kOpenFishMinDepthM = 1.2f;
    // (...NOT FOR THE SHALLOWS' FISH -- user 2026-12-01: "put fish in shallow water globally": minnows and blue gill born in
    //  their own depth, the rivers and the lakes' edges, on the streamed maps too)
    const float minD = openWater && !fishShallow(species) ? maxf(fishMinDepthM(species), kOpenFishMinDepthM) : fishMinDepthM(species);
    // A BAND THIS WORLD DOES NOT HAVE IS NOT AN EMPTY POPULATION, it is a
    // sweep of the site lattice every frame for nothing. Asked once here
    // rather than per candidate.
    if (woods && !wood) return;
    bool gathered = false;
    for (size_t i = lo; i < hi; ++i) {
        Fish &f = fish_[i];
        if (f.live || fishHold_.held(int(i))) continue;   // see KillHold
        const uint32_t fh = hashU32(salt ^ uint32_t(i), uint32_t(clock_ * 7.0f));

        if (schools) {
            const int li = shortSchool(species, lo, hi);
            if (li >= 0) {
                const Fish &L = fish_[size_t(li)];
                // NOT INTO WATER YOU HAVE JUST FISHED -- see KillHold. The
                // want is cut at the kill as well; this is for a school that
                // was short already.
                if (fishHold_.within(L.x, L.z, kKillQuietM, int(lo), int(hi))) continue;
                Fish n{};
                rollSlot(&n, fh);
                const float c = cosf(L.smTh), sn = sinf(L.smTh);
                const float x = L.x + n.slotR * c + n.slotF * sn;
                const float z = L.z - n.slotR * sn + n.slotF * c;
                float topM = 0, bedM = 0;
                if (!field_.at(x, z, &topM, &bedM)) continue;   // station on a bank
                {
                    const float sdx = x - stockX, sdz = z - stockZ;
                    const bool stocked = stockR > 0.0f && sdx * sdx + sdz * sdz < stockR * stockR;
                    if (topM - bedM < (stocked ? std::min(minD, kFishShallowM + 0.1f) : minD)) continue;
                }
                if (sea && !seaColumn(topM)) continue;
                if (crowdedFish(x, z, kSchoolApartM)) continue;
                // ...AND STILL IN ITS OWN WOOD. A school stations off its
                // LEADER, so without this a betta whose leader swam to the
                // seam would post its followers over the next band.
                if (woods && !(wood(x, z) & woods)) continue;
                if (notIn && wood && (wood(x, z) & notIn)) continue;
                f = n;
                f.live = true;
                f.species = species;
                f.lead = li;
                f.x = x;
                f.z = z;
                // (in the open-water band too -- stepFish's kOpenFishBandM -- not a frame's snap away from it)
                f.y = clampf(L.y, openWater ? std::max(bedM + fishBedClearM(species), topM - 0.14f - 6.0f)
                                            : bedM + fishBedClearM(species),
                             topM - 0.14f);
                f.th = L.smTh;
                f.navTh = L.smTh;
                f.smTh = L.smTh;
                f.hold = clampf(L.hold + f.holdOff, 0.08f, 0.92f);
                f.animClk = hashUnit(0x12u, fh) * float(strip.size());
                continue;
            }
        }

        if (!gathered) {
            seaOnly_ = sea;
            stockNow_ = true;
            // (V2_FISH_NEAR=<m>, A TRAILER KNOB -- 2026-12-13, "make the camera go through water too and show the fish": the
            //  lake's own fish, as many and as they are, born within <m> of the camera instead of the whole 170 m, so a
            //  --cam-path take under the surface passes them. Off (the game) unless set.)
            static const float placeM = [] {
                const char *e = std::getenv("V2_FISH_NEAR");
                const float m = e ? float(std::atof(e)) : 0.0f;
                return m > kFishBirthMinM + 5.0f ? std::min(m, kLakePlaceM) : kLakePlaceM;
            }();
            gatherSites(player, cellM, salt, minD, kFishBirthMinM,
                        kBirthFarM, placeM, woods);
            seaOnly_ = false;
            stockNow_ = false;
            gathered = true;
        }
        // THE WATER'S RICHNESS (user 2026-12-01: "adjust fish counts based on bodies of water... the largest lakes should
        // have the most amount of fish while rivers, or more shallow bodies of water has less"): on the real-world maps a
        // site is kept for a school or a lone fish only by a fixed draw against how big and deep its water is -- its own
        // depth, and how much water stands round it (8 ways at 25, 50 and 90 m, each by its depth). A big deep lake keeps
        // ~every site; a shallow lake ~a third; a river or a pond under a tenth. Fixed per site and species, so a refused
        // site stays refused and the shallows never fill up by re-rolling
        auto poor = [&](int cx, int cz) {
            if (!openWater || sites_.empty()) return false;
            const Site &s = sites_.front();
            const auto ss = [](float a, float b, float v) {
                const float t = clampf((v - a) / (b - a), 0.0f, 1.0f);
                return t * t * (3.0f - 2.0f * t);
            };
            const float depthF = ss(1.2f, 15.0f, s.top - s.bed);
            static constexpr float kRingM[3] = {25.0f, 50.0f, 90.0f};
            float open = 0.0f;
            for (float rM : kRingM)
                for (int k = 0; k < 8; ++k) {
                    const float a = float(k) * 0.7853982f;
                    float t = 0.0f, b = 0.0f;
                    if (field_.at(s.x + rM * cosf(a), s.z + rM * sinf(a), &t, &b)) open += ss(0.0f, 4.0f, t - b);
                }
            const float m = 0.35f * depthF + 0.65f * (open / 24.0f);
            float rich = 0.06f + 0.94f * m * m;
            // (THE SHALLOWS' FISH THE OTHER WAY ROUND -- user 2026-12-01: "put fish in shallow water globally, but use my
            //  current position as to measure a shallow position that needs more fish" -- a 0.1..0.7 m river: minnows and
            //  blue gill keep nearly every site under ~1.5 m, fewer as it deepens, a few in the deep)
            // (...the salmon and cod since: the lakes' own fish, so the shallows AS WELL -- the better of the two)
            if (fishShallow(species)) rich = std::max(rich, 0.15f + 0.8f * (1.0f - ss(1.5f, 6.0f, s.top - s.bed)));
            return hashUnit(0xF15E0u + uint32_t(species) * 0x9E37u, uint32_t(cx) * 73856093u ^ uint32_t(cz) * 19349663u) > rich;
        };
        const Site *st = freeSite([&](int cx, int cz) {
            return claimed(fish_, cx, cz, [](const Fish &e) { return e.owns; }) || poor(cx, cz);
        }, woods, &fishHold_, int(lo), int(hi), notIn);
        if (!st) break;
        bornFish(&f, *st, species, fh);
        f.lead = -1;
        // want > 0 IS WHAT MAKES A FISH A SCHOOLING FISH. It is the only
        // test in this file that separates the four -- see shortSchool.
        if (!schools) {
            f.want = 0;
        } else {
            int smin = kSchoolMin, smax = kSchoolMax;
            schoolRange(species, &smin, &smax);
            f.want = smin + int(hashUnit(0x13u, fh) * float(smax - smin + 1));
            if (f.want > smax) f.want = smax;
        }
    }
}

void LakeLife::fill(const VoxelTerrain &terrain, const Vec3 &player) {
    // V2_LAKE_CENSUS=1: the living count per species every ~4 s, from
    // wherever the player actually is -- --locate-test's census runs after
    // its teleports and cannot say what a given shore holds.
    static const bool probe = std::getenv("V2_LAKE_CENSUS") != nullptr;
    static int probeTick = 0;
    if (probe && (++probeTick % 240) == 0) {
        int by[kFishSpecies] = {};
        int pads = 0, flies = 0;
        census(by, &pads, &flies);
        std::printf("[lake] at %.0f, %.0f  field %s  fish", double(player.x), double(player.z),
                    field_.any() ? "wet" : "DRY");
        for (int k = 0; k < kFishSpecies; ++k) std::printf(" %d", by[k]);
        int loons = 0, under = 0;
        for (const Loon &l : loons_) loons += l.live, under += l.live && l.under;
        std::printf("  pads %d  loons %d (%d under)\n", pads, loons, under);
        // (V2_LAKE_CENSUS=2: a few living fish, each beside the water the field says it is in -- "the fish are flying
        //  in the sky" over Diablo Lake, 2026-11-18)
        if (std::atoi(std::getenv("V2_LAKE_CENSUS")) == 2) {
            int shown = 0;
            for (const Fish &f : fish_) {
                if (!f.live || shown >= 8) continue;
                float topM = -1.0f, bedM = -1.0f;
                const bool w = field_.at(f.x, f.z, &topM, &bedM);
                float ex = -1.0f;
                const bool e = WaterField::exactTop(terrain, farMemo_, f.x, f.z, &ex);
                std::printf("[lake]   fish sp %d at (%.1f, %.2f, %.1f)  field %s top %.2f bed %.2f  exactTop %s %.2f\n",
                            int(f.species), double(f.x), double(f.y), double(f.z), w ? "wet" : "dry", double(topM),
                            double(bedM), e ? "yes" : "no", double(ex));
                ++shown;
            }
            std::printf("[lake]   player y %.2f\n", double(player.y));
        }
        std::fflush(stdout);
    }
    // THE STILL PADS FIRST, and whatever the field holds: they are for
    // the water PAST it -- a dry square round you is exactly when the
    // far lakes need them. See farPadTick.
    // (open water: the fish alone -- see openWater)
    if (!openWater) farPadTick(player);
    if (!field_.any()) return;
    // V2_FISH_BANK=1: every ~4 s, how many living fish have any of their
    // body -- nose, tail, either flank -- over sand or water too shallow to
    // hold them, asked of the exact columns. A TEST knob for the bank rule
    // in stepFish; it should read 0.
    static const bool bankProbe = std::getenv("V2_FISH_BANK") != nullptr;
    static int bankTick = 0;
    if (bankProbe && (++bankTick % 240) == 0) {
        int live = 0, touching = 0;
        for (const Fish &f : fish_) {
            if (!f.live || f.jumpOn) continue;
            ++live;
            const std::vector<FishFrame> &body = stripFor(f.species);
            const float hl = body.empty() ? 0.4f : maxf(body[0].hx, body[0].hz);
            const float hw = body.empty() ? 0.15f : minf(body[0].hx, body[0].hz);
            const float fx = sinf(f.th), fz = cosf(f.th);
            const float px[4] = {f.x + fx * hl, f.x - fx * hl, f.x + fz * hw, f.x - fz * hw};
            const float pz[4] = {f.z + fz * hl, f.z - fz * hl, f.z - fx * hw, f.z + fx * hw};
            for (int k = 0; k < 4; ++k) {
                float tt = 0.0f, bb = 0.0f;
                if (!field_.exact(px[k], pz[k], &tt, &bb) || f.y < bb) { ++touching; break; }
            }
        }
        std::printf("[fishbank] %d of %d fish touching a bank\n", touching, live);
        std::fflush(stdout);
    }

    // ---- the four fish, two of which school -------------------------
    //
    // ONE FUNCTION AND FOUR CALLS. The salmon and the minnows school; the
    // bass and the koi do not; and that is the ONLY thing that differs
    // between them in this file -- see fillFish, where it is one argument.
    // Writing it four times would be four places for a fifth fish to be
    // half-added.
    size_t at = 0;
    // (NOT THE BIRCH's water for the salmon, bass, koi, catfish or goldfish --
    //  the Boundary Waters has its own four, below)
    // (...NOR THE TROPICS', 2026-10-02: its water is the Pacific's -- see the sea's nine below)
    constexpr uint8_t kNotFresh = uint8_t(kWoodBirch | kWoodTropics);
    fillFish(player, at, at + kSalmonCount, 0, salmon_, kSchoolCellM, kSchoolSalt, true, 0, kNotFresh);
    at += kSalmonCount;
    fillFish(player, at, at + kBassCount, 1, bass_, kBassCellM, kBassSalt, false, 0, kNotFresh);
    at += kBassCount;
    fillFish(player, at, at + kKoiCount, 2, koi_, kKoiCellM, kKoiSalt, false, 0, kNotFresh);
    at += kKoiCount;
    fillFish(player, at, at + kMinnowCount, 3, minnow_, kMinnowCellM, kMinnowSalt, true, 0, kWoodTropics);
    at += kMinnowCount;
    fillFish(player, at, at + kCatfishCount, 4, catfish_, kCatfishCellM, kCatfishSalt,
             false, 0, kNotFresh);
    at += kCatfishCount;
    fillFish(player, at, at + kBluegillCount, 5, bluegill_, kBluegillCellM, kBluegillSalt,
             true, 0, kWoodTropics);   // (schools -- 2026-12-09)
    at += kBluegillCount;
    // ...AND THE CHERRY WOOD'S OWN, which schools like the salmon and is
    // the only fish here that belongs to a band -- see kBettaCount.
    // ...NOT ANY MORE (user 2026-10-24: "remove the pink beta fish from the map"): its run of fish_ and of the band
    // is kept (every slot after it keeps its place) and simply never filled
    at += kBettaCount;
    // ...AND THE ARCTIC SEA'S -- see kCodCount.
    fillFish(player, at, at + kCodCount, 7, cod_, kCodCellM, kCodSalt, true, kWoodArctic);
    at += kCodCount;
    // ...AND THE GOLDFISH, in any wood's water, in schools of 1 to 4 -- see kGoldfishCount.
    fillFish(player, at, at + kGoldfishCount, 8, goldfish_, kGoldfishCellM, kGoldfishSalt, true, 0, kNotFresh);
    at += kGoldfishCount;
    // ...AND THE BOUNDARY WATERS' OWN, its water only
    fillFish(player, at, at + kPikeCount, 9, pike_, kPikeCellM, kPikeSalt, false, kWoodBirch);
    at += kPikeCount;
    fillFish(player, at, at + kWalleyeCount, 10, walleye_, kWalleyeCellM, kWalleyeSalt, true, kWoodBirch);
    at += kWalleyeCount;
    fillFish(player, at, at + kLakeTroutCount, 11, laketrout_, kLakeTroutCellM, kLakeTroutSalt, false, kWoodBirch);
    at += kLakeTroutCount;
    fillFish(player, at, at + kPerchCount, 12, perch_, kPerchCellM, kPerchSalt, true, kWoodBirch);
    at += kPerchCount;
    // ...AND THE SWAMP'S, its water only -- see kSwampFishCount
    fillFish(player, at, at + kBowfinCount, 13, bowfin_, kBowfinCellM, kBowfinSalt, false, kWoodSwamp);
    at += kBowfinCount;
    fillFish(player, at, at + kGarCount, 14, gar_, kGarCellM, kGarSalt, true, kWoodSwamp);
    at += kGarCount;
    // ...AND THE TROPICS' SEA, its salt water only -- see kSeaFishCount
    fillFish(player, at, at + kYellowTangCount, 15, tang_, kYellowTangCellM, kYellowTangSalt, true, kWoodTropics);
    at += kYellowTangCount;
    fillFish(player, at, at + kIdolCount, 16, idol_, kIdolCellM, kIdolSalt, true, kWoodTropics);
    at += kIdolCount;
    fillFish(player, at, at + kParrotfishCount, 17, parrotfish_, kParrotfishCellM, kParrotfishSalt, true, kWoodTropics);
    at += kParrotfishCount;
    fillFish(player, at, at + kTriggerCount, 18, trigger_, kTriggerCellM, kTriggerSalt, false, kWoodTropics);
    at += kTriggerCount;
    fillFish(player, at, at + kSharkCount, 19, shark_, kSharkCellM, kSharkSalt, false, kWoodTropics);
    at += kSharkCount;
    fillFish(player, at, at + kSeaTurtleCount, 20, seaturtle_, kSeaTurtleCellM, kSeaTurtleSalt, false, kWoodTropics);
    at += kSeaTurtleCount;
    fillFish(player, at, at + kDolphinCount, 21, dolphin_, kDolphinCellM, kDolphinSalt, true, kWoodTropics);
    at += kDolphinCount;
    fillFish(player, at, at + kStingrayCount, 22, stingray_, kStingrayCellM, kStingraySalt, false, kWoodTropics);
    at += kStingrayCount;
    fillFish(player, at, at + kOctopusCount, 23, octopus_, kOctopusCellM, kOctopusSalt, false, kWoodTropics);
    at += kOctopusCount;
    // ...AND THE USER'S REEF FISH, in small schools in ANY of the tropics' water --
    // the sea and the island's ponds (not seaSpecies, so no salt-water gate)
    {
        static constexpr int kReefCount[kReefKinds] = {kBlueTangCount, kButterflyfishCount, kClownfishCount,
                                                       kRedSnapperCount, kRoyalGrammaCount, kAngelfishCount};
        static constexpr float kReefCellM[kReefKinds] = {30.0f, 28.0f, 24.0f, 34.0f, 26.0f, 32.0f};
        for (int r = 0; r < kReefKinds; ++r) {
            fillFish(player, at, at + size_t(kReefCount[r]), kReefSpecies0 + r, reef_[r], kReefCellM[r],
                     0x2EEF0u + uint32_t(r) * 0x101u, true, kWoodTropics);
            at += size_t(kReefCount[r]);
        }
    }
    // (open water: the fish and the dragonflies -- user 2026-10-11, "also import the dragonflies from
    //  v1.6" -- the ducks and the lily pads, user 2026-10-12, and no loons; see openWater)
    if (!openWater) fillLoons(player);
    {

    // ---- the ducks, a family at a time --------------------------------
    //
    // THE WHOLE FAMILY OR NONE OF IT. A mother without ducklings is a
    // different animal, and ducklings without a mother have no line to hold
    // -- so the three are written in the same pass that writes her, and the
    // site is only taken if all four can be placed.
    {
        bool gatheredDucks = false;
        for (size_t i = 0; i < size_t(kDuckCount); ++i) {
            Duck &m = ducks_[i];
            if (m.live || duckM_.empty() || duckHold_.held(int(i))) continue;   // see KillHold
            if (i >= size_t(kDuckLive)) break;   // (a quarter fewer -- see kDuckLive)
            if (!gatheredDucks) {
                // DEEPER WATER THAN A LILY PAD WANTS. A duck family needs a
                // few metres of room to swim a line in, and the shallow rim
                // of a pond is where the edge avoidance would spend all its
                // time fighting.
                gatherSites(player, kDuckCellM, kDuckSalt, 0.5f);
                gatheredDucks = true;
            }
            // ...AND NOT ON TOP OF A LEAF. Her brood is laid out behind
            // her and may still land on one; that is what duckOffPads is
            // for, and a duckling easing out of a leaf over half a second
            // as it is born is invisible in a way a mother sitting in one
            // is not.
            // ...AND ON THE STREAMED MAP, ONLY A LAKE OR A POND (user 2026-10-12: "prevent the duck from spawning in
            // puddles or shallow water. spawn the ducks in lakes or ponds"): 1.2 m under her, and the same water
            // still 0.3 m deep six metres out every way round -- a body of water twelve metres across at least
            const auto pond = [&](const Site &s) {
                if (!openWater) return true;
                constexpr float kDuckPondDepthM = 1.2f, kDuckPondRimM = 6.0f;
                if (s.top - s.bed < kDuckPondDepthM) return false;
                for (int k = 0; k < 8; ++k) {
                    const float a = float(k) * 0.78539816f;
                    float top = 0.0f, bed = 0.0f;
                    if (!field_.at(s.x + cosf(a) * kDuckPondRimM, s.z + sinf(a) * kDuckPondRimM, &top, &bed)) return false;
                    if (top - bed < 0.3f || fabsf(top - s.top) > 0.3f) return false;
                }
                return true;
            };
            const Site *st = nullptr;
            while ((st = freeSite([&](int cx, int cz) {
                        return claimed(ducks_, cx, cz,
                                       [](const Duck &e) { return e.mom < 0; });
                    }, 0, &duckHold_)) != nullptr)
                if (!padAt(st->x, st->z, duckR_) && pond(*st)) break;
            if (!st) break;
            const uint32_t h = hashU32(kDuckSalt ^ uint32_t(i), uint32_t(clock_ * 7.0f));
            m = Duck{};
            m.live = true;
            m.mom = -1;
            m.cx = st->cx;
            m.cz = st->cz;
            m.x = st->x;
            m.z = st->z;
            m.y = st->top;
            m.th = hashUnit(0xD21u, h) * 6.2831853f;
            // ...and her brood, in line order right behind her. v1:
            // "ducklings hatch right behind their mother, in line order".
            for (int b = 0; b < kBabyPerDuck; ++b) {   // (the drake has his brood too since 2026-12-03: "create ducklings for both ducks")
                Duck &k = ducks_[size_t(kDuckCount) + i * kBabyPerDuck + size_t(b)];
                // AN ORPHAN KEEPS ITS SLOT. The brood layout is fixed --
                // three slots per mother index -- so a fresh mother placed
                // in a slot whose last occupant was killed would stamp
                // straight over the ducklings still paddling the lake from
                // that death, and they would vanish a second time by a
                // completely different route. It hatches one fewer instead.
                if (k.live && k.orphan) continue;
                // ...AND A DUCKLING THAT WAS KILLED STAYS KILLED, the same
                // way: one fewer until you have left. See KillHold.
                if (duckHold_.held(int(kDuckCount + i * kBabyPerDuck + size_t(b)))) continue;
                k = Duck{};
                k.live = true;
                k.mom = int(i);
                k.sib = b;
                k.th = m.th;
                // (hatched in a loose knot behind her, not a file -- see stepDuckling)
                k.x = m.x - sinf(m.th) * (1.0f + 0.25f * float(b)) + cosf(m.th) * (float(b) - 1.0f) * 0.55f;
                k.z = m.z - cosf(m.th) * (1.0f + 0.25f * float(b)) - sinf(m.th) * (float(b) - 1.0f) * 0.55f;
                k.y = m.y;
            }
        }
    }

    // ---- the lily pads -----------------------------------------------
    bool gatheredPads = false;
    for (size_t i = 0; i < pads_.size(); ++i) {
        Pad &p = pads_[i];
        if (p.live || lily_.empty()) continue;
        if (!gatheredPads) {
            gatherSites(player, kPadCellM, kPadSalt, 0.15f, kPadBirthMinM, kPadBirthFarM,
                        padReachM, kWoodSwamp);
            gatheredPads = true;
        }
        // -- AND THE LEAF HAS TO FIT, WHICH IS NOT WHAT THE SITE SAYS ---
        //
        // A site is accepted on the field's two-metre cell, so a site can
        // be wet and still be a place where half a lily pad is over sand --
        // the same gap stepPad's narrow phase exists for. A pad put down
        // there would spend its life being pushed back out, so it is not
        // put down there: the next site along is tried instead.
        //
        // THE MODEL IS DRAWN FIRST, because the radius that has to fit is
        // that model's. It is a hash of the CELL, so drawing it here gives
        // the same leaf the claim below does.
        const Site *st = nullptr;
        uint32_t h = 0;
        int model = 0;
        while ((st = freeSite([&](int cx, int cz) {
                    return claimed(pads_, cx, cz, [](const Pad &) { return true; }) ||
                           padGone_.count(padSiteKey(cx, cz)) != 0;   // (broken -- breakPad)
                })) != nullptr) {
            h = hashU32(kPadSalt ^ uint32_t(st->cx), uint32_t(st->cz));
            model = int(hashUnit(0x21u, h) * float(lily_.size())) % int(lily_.size());
            // OPEN WATER: A POND-LILY'S DEPTH (a lake is dug deeper off its shore -- see ClipGround's shore
            // rule): never out on the open lake, only its shallows and the ponds
            constexpr float kOpenPadMaxDepthM = 2.5f;
            if (openWater && st->top - st->bed > kOpenPadMaxDepthM) continue;
            if (discOnWater(terrain, padMemo_, st->x, st->z, padRadius(model), nullptr,
                            nullptr) &&
                !duckAt(st->x, st->z, padRadius(model)))
                break;
        }
        if (!st) break;
        p = Pad{};
        p.live = true;
        p.cx = st->cx;
        p.cz = st->cz;
        p.sx = st->x;
        p.sz = st->z;
        p.x = st->x;
        p.z = st->z;
        p.y = st->top;
        p.model = model;
        p.th = hashUnit(0x22u, h) * 6.2831853f;
        // Its own rate AND its own direction -- two pads turning together
        // reads as a mechanism.
        p.spin = (hashUnit(0x23u, h) - 0.5f) * 2.0f * kLilySpinMax;
        p.mth = hashUnit(0x24u, h) * 6.2831853f;
    }

    }

    // ---- ...and every few seconds, one slot moves to better water -----
    //
    // AFTER the pads and BEFORE the flies only because it has to be
    // somewhere; each population is judged against its own lattice. It runs
    // on a clock rather than per frame because gatherSites is a 39 x 39
    // sweep and nothing here changes in a tenth of a second.
    if (clock_ >= yieldAt_) {
        yieldAt_ = clock_ + kYieldEverySec;
        if (!lily_.empty()) yieldSite(pads_, player, kPadCellM, kPadSalt,
                                      [](const Pad &) { return true; }, kPadBirthMinM,
                                      kPadBirthFarM);
        if (!dfly_.empty()) yieldSite(flies_, player, kDflyCellM, kDflySalt,
                                      [](const Dfly &) { return true; }, kBirthMinM,
                                      kBirthFarM, &dflyHold_);
    }

    // ---- and the dragonflies ------------------------------------------
    bool gatheredFlies = false;
    for (size_t i = 0; i < flies_.size(); ++i) {
        Dfly &d = flies_[i];
        if (d.live || dfly_.empty() || dflyHold_.held(int(i))) continue;   // see KillHold
        if (!gatheredFlies) {
            gatherSites(player, kDflyCellM, kDflySalt, 0.15f, kBirthMinM, kBirthFarM, kLakePlaceM, kWoodSwamp);
            gatheredFlies = true;
        }
        const Site *st = freeSite([&](int cx, int cz) {
            return claimed(flies_, cx, cz, [](const Dfly &) { return true; });
        }, (openWater || i < size_t(kDflyAnywhere)) ? uint8_t(0) : uint8_t(kWoodSwamp), &dflyHold_);   // (open water: any lake)
        if (!st) break;
        const uint32_t h = hashU32(kDflySalt ^ uint32_t(st->cx), uint32_t(st->cz));
        d = Dfly{};
        d.live = true;
        d.cx = st->cx;
        d.cz = st->cz;
        d.hx = st->x;
        d.hz = st->z;
        d.x = st->x;
        d.z = st->z;
        d.y = st->top + kDflyLoM;
        d.th = hashUnit(0x31u, h) * 6.2831853f;
        d.wantTh = d.th;
        d.phase = hashUnit(0x32u, h) * 6.2831853f;
    }
}

void LakeLife::bornFish(Fish *f, const Site &st, int species, uint32_t h) {
    *f = Fish{};
    f->live = true;
    f->species = species;
    f->owns = true;
    f->cx = st.cx;
    f->cz = st.cz;
    f->x = st.x;
    f->z = st.z;
    f->y = (st.top + st.bed) * 0.5f;
    // (open water: born in the top band it keeps -- stepFish's kOpenFishBandM -- not halfway down Diablo Lake's 58 m, a
    //  30 m snap on its first step; see kFishVyMax)
    if (openWater) f->y = std::max(f->y, st.top - 0.14f - 3.0f);
    f->th = hashUnit(0x11u, h) * 6.2831853f;
    f->navTh = f->th;
    f->smTh = f->th;
    f->hold = 0.4f;
    if (seaSpecies(species)) {   // (the sea's: the middle of its own band)
        float bLo = 0.25f, bHi = 0.85f;
        fishHoldBand(species, &bLo, &bHi);
        f->hold = 0.5f * (bLo + bHi);
    }
    f->animClk = hashUnit(0x12u, h) * float(kSalmonFrames);
    // The strip length differs per species -- putFish takes the modulus, so
    // a koi with one frame is fine either way; this only spreads the phase.
}

void LakeLife::putFish(World &world, int slot, const Fish &f) const {
    // ONE FUNCTION, TWO SPECIES. The only thing a bass does differently is
    // wear a different strip -- everything else about it, down to the basis
    // built from its swim direction, is the salmon's.
    // stripFor, not a second copy of it: the copy here fell through to the salmon
    // for the user's reef fish (2026-10-05)
    const std::vector<FishFrame> &strip = stripFor(f.species);
    if (!f.live || strip.empty()) {
        world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
        return;
    }
    const int fi = int(f.animClk) % int(strip.size());
    // -- BUILT FROM THE SWIM DIRECTION, not from two angles -------------
    //
    // The nose is at local -z (see yawMat), and a climbing fish also needs
    // a body-up that is square to the water rather than to the world. Both
    // fall out of building the basis from the direction itself:
    //
    //     c2 = -fwd     the nose
    //     c1 = up'      fwd x right, so it rolls with the climb
    //     c0 = c1 x c2  which is what makes it a ROTATION and not a
    //                   mirror -- a mirrored salmon is a real bug and it
    //                   looks almost exactly like a backwards one
    const float cp = cosf(f.pitch), sp = sinf(f.pitch);
    const float fx = sinf(f.th) * cp, fy = sp, fz = cosf(f.th) * cp;
    // right = up x fwd, horizontal by construction and never degenerate:
    // swimming the pitch is capped at 0.30 rad, and LEAPING at 1.2 -- still
    // short of the pi/2 that would collapse this length to zero.
    const float rl = maxf(1e-4f, sqrtf(fz * fz + fx * fx));
    const float rx = fz / rl, rz = -fx / rl;
    // up' = fwd x right
    const float ux = fy * rz, uy = fz * rx - fx * rz, uz = -fy * rx;
    const float k = fadeOf(f.age, f.dying);
    const float m[9] = {-rx * k, ux * k, -fx * k,
                        0.0f, uy * k, -fy * k,
                        -rz * k, uz * k, -fz * k};
    // ...and the same correction as the pads: a corner, not a centre. A
    // fish is a metre long, so half of it is half a metre of error in
    // whichever direction it happens to be swimming.
    //
    // THIS FRAME'S HALF-BOX, NOT THE SPECIES'. See the note over FishFrame:
    // a swim frame's box changes width with the tail, so one stored
    // half-box for the whole strip walks the fish sideways every beat.
    const FishFrame &fr = strip[size_t(fi)];
    const float ox = m[0] * fr.hx + m[1] * fr.hy + m[2] * fr.hz;
    const float oy = m[3] * fr.hx + m[4] * fr.hy + m[5] * fr.hz;
    const float oz = m[6] * fr.hx + m[7] * fr.hy + m[8] * fr.hz;
    // THE ANIMAL, NOT ITS BOX -- and here the two ALREADY AGREE. This
    // publish subtracts exactly the half-box place() adds back, frame by
    // frame, so the derived centre lands on this point to the last bit and
    // the anchor changes no pixel today. It is passed anyway, because that
    // agreement is a coincidence of two separate pieces of arithmetic
    // staying in step, and the perched songbirds are what it looks like
    // when they stop: 0.15 m of motion vector on a bird that had not moved.
    // See World::place.
    const float anchor[3] = {f.x, f.y, f.z};
    // ...AND THE TURN, which setFlyerInstance derives from `m` about this
    // anchor -- the leap's pitch included, which Fish::dth (a yaw) could
    // not carry, and which went stale on a fish skipped off the water
    // field (user 2026-09-24, "creatures are ghosting").
    world.setFlyerInstance(slot, fr.model, m, f.x - ox, f.y - oy, f.z - oz, nullptr, true,
                           nullptr, anchor);
}

void LakeLife::putPad(World &world, int slot, const Pad &p) const {
    if (!p.live || lily_.empty()) {
        world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
        return;
    }
    float m[9];
    yawMat(p.th, m);
    const float k = fadeOf(p.age, p.dying);
    for (int i = 0; i < 9; ++i) m[i] *= k;

    // -- THE TRANSLATION IS A CORNER, AND THIS IS WHY A DRAGONFLY MISSED --
    //
    // place() writes tx/ty/tz straight into the transform, so the model's
    // OWN ORIGIN lands there -- handing it a centre draws the model half its
    // own size away. A lily pad is 0.5 to 0.9 m across, so the leaf was
    // being drawn up to 45 cm from the position everything else in this file
    // believes it is at. The dragonfly landed on the pad's POSITION, which
    // is exactly where the pad was not: "the dragonfly doesnt seem to be
    // landing on the lillypad at all, but next to it."
    //
    // The half-box is carried through the turn and taken off, as the
    // butterflies and the pause room's buttons already do.
    const size_t mi = size_t(p.model);
    const float hxx = mi < lilyHX_.size() ? lilyHX_[mi] : 0.0f;
    const float hzz = mi < lilyHZ_.size() ? lilyHZ_[mi] : 0.0f;
    const float ox = m[0] * hxx + m[2] * hzz;
    const float oz = m[6] * hxx + m[8] * hzz;
    // THE LEAF, NOT ITS BOX -- see the note in putFish. The y is the one
    // that does not cancel here: the pad is drawn from its underside rather
    // than its middle, so the derived centre sits half a leaf's thickness
    // above the water line. A constant, so it never moved anything; this
    // makes it the water line, which is where the pad is.
    const float anchor[3] = {p.x, p.y, p.z};
    world.setFlyerInstance(slot, lily_[mi], m, p.x - ox, p.y, p.z - oz, nullptr, true, nullptr,
                           anchor);
}

void LakeLife::putDfly(World &world, int slot, const Dfly &d) const {
    if (!d.live || dfly_.empty()) {
        world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
        return;
    }
    // FRAME 0 WHILE IT SITS. v1's note on the landed ladybug is the whole
    // argument: "frame 00 is the wings-SHUT pose, and holding it is what
    // makes a landing read as a landing rather than a hover at ground
    // level". A dragonfly beating its wings while parked is a dragonfly
    // hovering a centimetre above a leaf.
    const int fi = (d.ph == 2) ? 0 : int(clock_ * kDflyFps + d.phase) % int(dfly_.size());
    float m[9];
    yawMat(d.th, m);
    const float k = fadeOf(d.age, d.dying);
    for (int i = 0; i < 9; ++i) m[i] *= k;
    // ITS OWN FRAME'S HALF-BOX TOO, though for the dragonfly it changes
    // NOTHING: all six of its frames are 7 voxels wide, so its box never
    // moved and it never had the fish's wobble. Measured, not assumed --
    // and it goes through the same path anyway so that a re-authored wing
    // beat that DID resize the box could not quietly reintroduce it.
    const FishFrame &dr = dfly_[size_t(fi)];
    const float ox = m[0] * dr.hx + m[1] * dr.hy + m[2] * dr.hz;
    const float oy = m[3] * dr.hx + m[4] * dr.hy + m[5] * dr.hz;
    const float oz = m[6] * dr.hx + m[7] * dr.hy + m[8] * dr.hz;
    // THE ANIMAL, NOT ITS BOX -- and here the two ALREADY AGREE. This
    // publish subtracts exactly the half-box place() adds back, frame by
    // frame, so the derived centre lands on this point to the last bit and
    // the anchor changes no pixel today. It is passed anyway, because that
    // agreement is a coincidence of two separate pieces of arithmetic
    // staying in step, and the perched songbirds are what it looks like
    // when they stop: 0.15 m of motion vector on a bird that had not moved.
    // See World::place.
    const float anchor[3] = {d.x, d.y, d.z};
    world.setFlyerInstance(slot, dr.model, m, d.x - ox, d.y - oy, d.z - oz, nullptr, true,
                           nullptr, anchor);
}

void LakeLife::putDuck(World &world, int slot, const Duck &d) const {
    const std::vector<int> &mdl = (d.mom < 0) ? duckM_ : duckB_;
    if (!d.live || mdl.empty()) {
        world.setFlyerInstance(slot, 0, nullptr, 0, 0, 0, nullptr, false);
        return;
    }
    const int mi = genDucks_ ? mini(int(mdl.size()) - 1, duckFrame(slot, d.mom >= 0)) : 0;
    float m[9];
    yawMat(d.th, m);
    const float k = fadeOf(d.age, d.dying);
    for (int i = 0; i < 9; ++i) m[i] *= k;
    // THE BAKED MALLARD (see gMallard): the hen, or -- every second adult -- the drake, at its clip's frame, its
    // waterline on the surface
    if (gMallardsBaked && d.mom < 0) {
        const MallardStrip &st = gMallard[mallardIsDrake(int(&d - ducks_.data())) ? 1 : 0];
        const float ox = m[0] * st.hx + m[1] * st.hy + m[2] * st.hz;
        const float oy = m[3] * st.hx + m[4] * st.hy + m[5] * st.hz;
        const float oz = m[6] * st.hx + m[7] * st.hy + m[8] * st.hz;
        const float anchor[3] = {d.x, d.y, d.z};
        world.setFlyerInstance(slot, mallardFrame(st, clock_, slot, d.v), m, d.x - ox, d.y - oy + k * (st.hy - st.waterline), d.z - oz,
                               nullptr, true, nullptr, anchor);
        return;
    }
    // ...AND THE BAKED DUCKLING, the same way, its own clips (it dabbles and preens as its parents do)
    if (gDucklingBaked && d.mom >= 0) {
        const MallardStrip &st = gMallard[2];
        const float ox = m[0] * st.hx + m[1] * st.hy + m[2] * st.hz;
        const float oy = m[3] * st.hx + m[4] * st.hy + m[5] * st.hz;
        const float oz = m[6] * st.hx + m[7] * st.hy + m[8] * st.hz;
        const float anchor[3] = {d.x, d.y, d.z};
        world.setFlyerInstance(slot, mallardFrame(st, clock_, slot, d.v), m, d.x - ox, d.y - oy + k * ducklingRideY(), d.z - oz,
                               nullptr, true, nullptr, anchor);
        return;
    }
    // The corner, not the centre -- see putPad for the whole argument. The
    // Y half is taken off too: a duck's waterline is its middle, not its
    // keel, so it sits IN the surface rather than on top of it.
    const float hx = (d.mom < 0) ? duckHX_ : babyHX_;
    const float hy = (d.mom < 0) ? duckHY_ : babyHY_;
    const float hz = (d.mom < 0) ? duckHZ_ : babyHZ_;
    const float ox = m[0] * hx + m[1] * hy + m[2] * hz;
    const float oy = m[3] * hx + m[4] * hy + m[5] * hz;
    const float oz = m[6] * hx + m[7] * hy + m[8] * hz;
    // THE DUCK, NOT ITS BOX -- see the note in putFish. Hers carries the
    // deliberate 0.45 of a half-box that sits her IN the surface, which is
    // a constant and so never moved anything either; the anchor is her, at
    // the waterline.
    const float anchor[3] = {d.x, d.y, d.z};
    // (a grown duck's grid is centred ON its waterline -- see duckgen.h)
    world.setFlyerInstance(slot, mdl[size_t(mi)], m, d.x - ox, d.y - oy + (genDucks_ ? 0.0f : hy * 0.45f) + kDuckRideM,
                           d.z - oz, nullptr, true, nullptr, anchor);
}

void LakeLife::loadGoldfish(World &world, const std::string &lifeDir) {
    if (!loadSceneFish(world, lifeDir + "/goldfish.vox", &goldfish_, "goldfish")) {
        std::fprintf(stderr, "v2: goldfish -- the grown one instead\n");
        loadGen(world, fishgen::kGoldfish, &goldfish_, "goldfish");
    }
}

// THE GOLDFISH'S PACKAGING, FOR ANY FISH (2026-10-05: the user's angelfish and
// yellow tang come the same way): one .vox whose pieces are keyframed, every
// frame read in turn and laid on ONE grid so the strip does not jump.
bool LakeLife::loadSceneFish(World &world, const std::string &path, std::vector<FishFrame> *out, const char *what) {
    out->clear();
    struct Placed { long long x, y, z; uint8_t c; };
    std::vector<std::vector<Placed>> frames;
    std::array<std::array<uint8_t, 4>, 255> pal{};
    long long lo[3] = {1LL << 40, 1LL << 40, 1LL << 40}, hi[3] = {-(1LL << 40), -(1LL << 40), -(1LL << 40)};
    voxMaxFrame() = 0;
    for (int f = 0;; ++f) {
        std::vector<uint8_t> raw;
        VoxScene sc;
        std::string err;
        voxWantFrame() = f;
        const bool ok = voxLoadScene(path, &raw, &sc, &err);
        voxWantFrame() = 0;
        if (!ok) {
            if (frames.empty()) {
                std::fprintf(stderr, "v2: %s %s\n", what, err.c_str());
                return false;
            }
            break;
        }
        pal = sc.pal;
        std::vector<Placed> v;
        for (const VoxScene::Piece &pc : sc.pieces)
            for (size_t q = 0; q + 4 <= pc.voxelBytes; q += 4) {
                const Placed w{pc.ox + pc.voxels[q], pc.oy + pc.voxels[q + 1], pc.oz + pc.voxels[q + 2],
                               pc.voxels[q + 3]};
                lo[0] = std::min(lo[0], w.x), lo[1] = std::min(lo[1], w.y), lo[2] = std::min(lo[2], w.z);
                hi[0] = std::max(hi[0], w.x), hi[1] = std::max(hi[1], w.y), hi[2] = std::max(hi[2], w.z);
                v.push_back(w);
            }
        frames.push_back(std::move(v));
        if (f >= voxMaxFrame() || f >= 63) break;   // every keyed frame, once
    }
    const int SX = int(hi[0] - lo[0] + 1), SY = int(hi[1] - lo[1] + 1), SZ = int(hi[2] - lo[2] + 1);
    for (const std::vector<Placed> &v : frames) {
        VoxModel m;
        m.sx = SX, m.sy = SY, m.sz = SZ;
        m.pal = pal;
        m.m.assign(size_t(SX) * size_t(SY) * size_t(SZ), 0);
        for (const Placed &w : v)
            m.m[size_t(w.x - lo[0]) + size_t(w.y - lo[1]) * size_t(SX) + size_t(w.z - lo[2]) * size_t(SX) * size_t(SY)] = w.c;
        int sx = 0, sy = 0, sz = 0;
        const int mi = world.addFlyerModel(m, what, &sx, &sy, &sz, true, 1);   // (the fish in their own colours -- user 2026-11-30: "I think the catfish is wrong too")
        if (mi < 0) { out->clear(); return false; }
        out->push_back(frameOf(mi, sx, sy, sz));
    }
    std::printf("  lake     %s: %s, %zu keyframed swim frames, %dx%dx%d\n", what, path.c_str(), frames.size(), SX, SY, SZ);
    return true;
}

void LakeLife::loadStrip(World &world, const std::string &dir, int frames,
                   std::vector<FishFrame> *out, const char *what) {
    std::vector<VoxModel> mo;
    if (!voxLoadStrip(dir, frames, what, &mo)) return;   // says which frame, and why
    // (NO head-alignment here: one was added 2026-10-05 for "choppy" and it was
    // wrong -- the user's strips, salmon and reef alike, swim as a travelling
    // S-wave through the whole body, each frame centred on its own box, and
    // pinning the head turned that into a stiff head and a whipping tail: "the
    // tropical reef fish are moving wrong ... model them after the koi, salmon".
    // The choppiness was the blank 13th frame.)
    for (int f = 0; f < frames; ++f) {
        int sx = 0, sy = 0, sz = 0;
        const int m = world.addFlyerModel(mo[size_t(f)], what, &sx, &sy, &sz, true, 1);   // (exact colours, as above)
        if (m < 0) { out->clear(); return; }
        out->push_back(frameOf(m, sx, sy, sz));
    }
}

int LakeLife::reloadLifeDir(World &world, const std::string &lifeDir, const std::string &dir) {
    int done = 0;
    if (dir == "reef" || dir == "dolphin" || dir == "shark" || dir == "turtle" || dir == "salmon") {
        std::printf("live: sea life -- %s changed, reloading\n", dir.c_str());
        std::fflush(stdout);
    }
    // one strip: read into a temporary, swapped in only if it loaded
    auto strip = [&](const std::string &path, int frames, std::vector<FishFrame> *into, const char *what) {
        std::vector<FishFrame> fresh;
        loadStrip(world, path, frames, &fresh, what);
        if (fresh.empty()) {
            std::printf("live: %s -- %s will not load, the old frames kept\n", what, path.c_str());
            return;
        }
        into->swap(fresh);
        ++done;
        std::printf("live: %s -- %zu frames reloaded from %s\n", what, into->size(), path.c_str());
    };
    auto scene = [&](const std::string &path, std::vector<FishFrame> *into, const char *what) {
        std::vector<FishFrame> fresh;
        if (!loadSceneFish(world, path, &fresh, what) || fresh.empty()) {
            std::printf("live: %s -- %s will not load, the old frames kept\n", what, path.c_str());
            return;
        }
        into->swap(fresh);
        ++done;
        std::printf("live: %s -- %zu frames reloaded from %s\n", what, into->size(), path.c_str());
    };
    if (dir == "reef") {
        scene(lifeDir + "/reef/yellow_tang.vox", &tang_, "yellow tang");
        strip(lifeDir + "/reef/moorish_idol/swim", 12, &idol_, "moorish idol");
        strip(lifeDir + "/reef/blue_tang/swim", 12, &reef_[0], "blue tang");
        strip(lifeDir + "/reef/butterflyfish/swim", 12, &reef_[1], "butterflyfish");
        strip(lifeDir + "/reef/clownfish/swim", 12, &reef_[2], "clownfish");
        strip(lifeDir + "/reef/red_snapper/swim", 12, &reef_[3], "red snapper");
        strip(lifeDir + "/reef/royal_gramma/swim", 12, &reef_[4], "royal gramma");
        scene(lifeDir + "/reef/angelfish.vox", &reef_[5], "angelfish");
    } else if (dir == "dolphin") {
        strip(lifeDir + "/dolphin/swim", 12, &dolphin_, "dolphin");
    } else if (dir == "shark") {
        strip(lifeDir + "/shark/swim", 12, &shark_, "shark");
    } else if (dir == "turtle") {
        strip(lifeDir + "/turtle/swim", 16, &seaturtle_, "sea turtle");
    } else if (dir == "ray") {
        // the manta's folder taken away: the grown stingray back, in place
        std::vector<FishFrame> fresh;
        loadGen(world, fishgen::kStingray, &fresh, "stingray");
        if (!fresh.empty()) {
            stingray_.swap(fresh);
            ++done;
            std::printf("live: stingray -- the grown model back (%zu frames)\n", stingray_.size());
        }
    } else if (dir == "salmon") {
        strip(lifeDir + "/salmon", kSalmonFrames, &salmon_, "salmon");
    }
    return done;
}

}  // namespace v2
