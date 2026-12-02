// ---------------------------------------------------------------------------
// butterflies.cpp -- the BODIES of Butterflies's longer methods.
//
// Declared in ai/butterflies.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "ai/butterflies.h"

namespace v2 {

bool Butterflies::init(World &world, const std::string &dir) {
    // The JS engine's folder order. Only the ORDER matters -- the colour is
    // picked by a hash and the distribution is uniform either way -- but
    // keeping it means a given cell wears the colour it wears there.
    static const char *kColours[] = {"orange", "red", "blue", "lime", "pink", "purple"};

    // EIGHT PASSES OVER SIX FOLDERS (pass 7 whitens the red -- see kWhite). Pass 6 re-reads the pink set and
    // yellows it, so the yellow lands at index kYellow == 6 and the six
    // authored colours keep the indices the spatial hash has always dealt
    // them. Building it as a SEVENTH rather than in place is the whole of
    // what lets both exist at once -- see the note over yellowFromPink.
    for (int c = 0; c < 8; ++c) {
        const int folder = (c == kYellow) ? kPink : (c == kWhite) ? kRed : c;
        // (the eighth set only if the seven before it are all there, or
        //  its index would not be kWhite)
        if (c == kWhite && int(colours_.size()) != kWhite) break;
        std::vector<VoxModel> frames;
        bool whole = true;
        for (int f = 0; f < kFlyFrames; ++f) {
            char path[600];
            std::snprintf(path, sizeof(path), "%s/%s/%02d.vox", dir.c_str(),
                          kColours[folder], f);
            VoxModel mo;
            std::string err;
            if (!voxLoad(path, &mo, &err)) {
                std::fprintf(stderr, "v2: butterfly %s: %s -- colour skipped\n", path,
                             err.c_str());
                whole = false;
                break;
            }
            if (c == kYellow) yellowFromPink(&mo);
            if (c == kWhite) whiteFromRed(&mo);
            frames.push_back(std::move(mo));
        }
        if (!whole) continue;

        std::vector<int> ids;
        for (int f = 0; f < kFlyFrames; ++f) {
            int sx = 0, sy = 0, sz = 0;
            const std::string what = dir + "/" + kColours[folder] + (c == kYellow ? "@y" : c == kWhite ? "@w" : "");
            const int m = world.addFlyerModel(frames[size_t(f)], what, &sx, &sy, &sz, true, 1);   // (exact colours, user 2026-11-30)
            if (m < 0) break;
            // THE FRAMES SHARE A BOX or the body walks sideways as the
            // wings beat. They are authored that way -- every frame of
            // every colour is 5 x 6 x 4 -- and this is the check that says
            // so rather than the assumption that they are.
            if (sx_ == 0) {
                sx_ = sx;
                sy_ = sy;
                sz_ = sz;
            } else if (sx != sx_ || sy != sy_ || sz != sz_) {
                std::fprintf(stderr,
                             "v2: butterfly %s frame %d is %dx%dx%d, not %dx%dx%d -- "
                             "colour skipped\n",
                             what.c_str(), f, sx, sy, sz, sx_, sy_, sz_);
                break;
            }
            ids.push_back(m);
        }
        if (int(ids.size()) != kFlyFrames) continue;
        colours_.push_back(ids);
        wings_.push_back(measureFlap(frames));
    }

    if (colours_.empty()) {
        std::fprintf(stderr, "v2: no butterflies loaded from %s\n", dir.c_str());
        return false;
    }
    // A silent overflow is the failure this can actually have: the palette
    // is 235 model entries for the whole world, and past the end
    // forModelColor returns AIR -- which does not fail to load, it loads a
    // butterfly with holes in it.
    if (world.palette.overflowed() > 0)
        std::fprintf(stderr, "v2: palette full -- %d colours went unregistered\n",
                     world.palette.overflowed());
    std::printf("v2: butterflies %d colours x %d frames, %dx%dx%d voxels\n",
                int(colours_.size()), kFlyFrames, sx_, sy_, sz_);
    std::fflush(stdout);
    // ITS OWN RUN OF THE BAND, not all of it -- the perched songbirds
    // own the rest. See kButterflySlots.
    flies_.assign(size_t(kButterflySlots), Fly{});
    hold_.clear();
    return true;
}

void Butterflies::update(float dt, World &world, const Vec3 &player) {
    if (!ready()) return;
    t_ += double(dt);
    // A stalled frame -- a chunk build, a shader compile -- must not
    // teleport the flock across the wood. The same guard arrows.h puts on
    // its own integration, for the same reason.
    const float h = minf(dt, 0.25f);

    // BEFORE fill, which asks it. See kBirthMinM: the same floor the lake,
    // the rabbits and the perched songbirds are born outside.
    birth_.tick(dt, player.x, player.z);
    recycle(player);
    hold_.release(player.x, player.z, kFlyKeepM);   // see KillHold
    fill(world, player);
    pairUp();

    for (int i = 0; i < int(flies_.size()); ++i) {
        Fly &b = flies_[size_t(i)];
        if (!b.live) continue;
        // -- ONE GATHER, TWO READERS, AND IT MOVED UP HERE TO GET THAT ---
        //
        // This used to be the first line of decide(), which runs on the
        // slow clock -- so by the time fly() ran for this butterfly,
        // solids_ held the wood around whichever OTHER butterfly last
        // thought. That was harmless while only decide() read it and is
        // not harmless now that the flight itself has to be stopped by
        // something.
        //
        // IT IS THE GATHER THAT IS CHEAP AND THE PROBE THAT IS NOT. This
        // is a handful of chunk lookups and a distance test per solid;
        // insideWorld walks the list it produces, five or six times per
        // think. Widening the list to save gathers would have made the
        // probes cost ten times what the gathers ever did, which is the
        // trade the 2.8 m radius exists to keep.
        world.collidersNear(b.p, lookM(b) + 1.5f, &solids_);
        if (t_ >= b.think) {
            b.think = t_ + double(kFlyThinkSec);
            decide(world, player, b);
        }
        fly(h, b);
    }
}

void Butterflies::publish(World &world) const {
    if (!ready()) return;
    const float cx = 0.5f * float(sx_) * VOXEL_M;
    const float cy = 0.5f * float(sy_) * VOXEL_M;
    const float cz = 0.5f * float(sz_) * VOXEL_M;

    for (int i = 0; i < int(flies_.size()); ++i) {
        const Fly &b = flies_[size_t(i)];
        if (!b.live) {
            world.setFlyerInstance(i, 0, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
            continue;
        }
        // WHICH WAY IT FACES, and the half-turn in it is not a fudge.
        //
        // The model's head is at the LOW end of its own z -- the JS engine
        // says so where it builds this same frame ("model -y (the head end)
        // leads", tick-creatures.js), and that -y is this z after the
        // y-up conversion in scene/vox.h. So the axis that has to lie along
        // the heading is -z, which is the +z axis of a turn half a circle
        // further round.
        //
        // Taking the half turn rather than negating a column is what keeps
        // this a ROTATION. A matrix that maps +x to the right and +z to the
        // back has determinant -1: it is a mirror, it flips the winding of
        // every triangle in the flap, and the tracer's outward normals
        // would all point in. What the half turn costs instead is that the
        // butterfly's left wing is drawn where its right one was, on an
        // animal that is symmetric about that exact plane.
        const float ph = b.th + PI;
        const float c = cosf(ph), s = sinf(ph);
        // ...times the fade it materialises through. Uniform, so the 3x3
        // stays a rotation times a number and one normalise in the tracer
        // puts the normal back -- see KIND_FLYER in Shared.slang.
        const float k = fade(b);
        const float m[9] = {c * k, 0.0f, s * k, 0.0f, k, 0.0f, -s * k, 0.0f, c * k};

        // The mesh runs from its own corner and `p` is the middle of the
        // animal, so the translation is the centre less the model's own
        // half-box carried through the turn.
        const float ox = m[0] * cx + m[1] * cy + m[2] * cz;
        const float oy = m[3] * cx + m[4] * cy + m[5] * cz;
        const float oz = m[6] * cx + m[7] * cy + m[8] * cz;

        const int model = colours_[size_t(b.colour)][size_t(b.pose)];

        // -- AND HOW FAR THE WING ROSE INSIDE ALL THAT -------------------
        //
        // The instance's own motion is p - prev and covers the body. It
        // does not cover the WING, which stepped a voxel when the pose did,
        // and handing Ray Reconstruction the body's vector for a wing is
        // what smeared the whole flock -- see V6Instance::flap.
        //
        // A subtraction of two measured heights, so a pose that did not
        // change gives exactly zero and the flyer costs the tracer nothing
        // on the frames between steps. Times the fade, because the heights
        // are in the model's own metres and the instance is drawn at that
        // scale; and in world metres because the transform is a turn about
        // Y, which leaves a rise a rise.
        const WingBand &wb = wings_[size_t(b.colour)];
        const float flap[3] = {
            (wb.z[b.pose][1] - wb.z[b.poseWas][1]) * VOXEL_M * k,
            (wb.z[b.pose][2] - wb.z[b.poseWas][2]) * VOXEL_M * k,
            cx,  // the model's own centre, in object metres
        };
        // The FLIGHT is not passed: World::place differences the transform
        // and gets the same p - prev this used to hand over, from the one
        // place that cannot forget to. The FLAP is passed, because no
        // transform describes it -- the pose changed underneath one.
        // THE INSECT, NOT ITS BOX -- and here the two already agree: all
        // eight poses share one 5 x 6 x 4 box and the line above subtracts
        // exactly what place() adds back, fade included (it is a uniform
        // scale, so it divides out of both sides). Passed anyway, for the
        // reason the note in World::place gives: the perched songbirds are
        // what it looks like when that agreement quietly stops holding.
        const float anchor[3] = {b.p.x, b.p.y, b.p.z};
        world.setFlyerInstance(i, model, m, b.p.x - ox, b.p.y - oy, b.p.z - oz, flap, true,
                               nullptr, anchor);
    }
    world.flushFlyerInstances();
}

void Butterflies::pairUp() {
    for (int i = 0; i < int(flies_.size()); ++i) {
        Fly &b = flies_[size_t(i)];
        if (b.chase < 0) continue;
        const Fly &o = flies_[size_t(b.chase)];
        const float dx = o.p.x - b.p.x, dz = o.p.z - b.p.z;
        const bool lost = !b.live || !o.live || o.colour != b.colour || o.chase >= 0 ||
                          dx * dx + dz * dz > kFlyPairDropM * kFlyPairDropM;
        if (lost || t_ > b.chaseT) {
            b.chase = -1;
            b.pairAt = t_ + double(kFlyChaseCool);
        }
    }

    int live = 0, paired = 0;
    for (const Fly &b : flies_) {
        live += b.live ? 1 : 0;
        paired += (b.live && b.chase >= 0) ? 2 : 0;
    }
    if (live < 2 || (paired + 2) * 4 > live) return;

    for (int i = 0; i < int(flies_.size()); ++i) {
        Fly &b = flies_[size_t(i)];
        if (!b.live || b.chase >= 0 || t_ < b.pairAt || isChased(i)) continue;
        int best = -1;
        float bestD2 = kFlyPairM * kFlyPairM;
        for (int j = 0; j < int(flies_.size()); ++j) {
            if (j == i) continue;
            const Fly &o = flies_[size_t(j)];
            if (!o.live || o.colour != b.colour || o.chase >= 0 || isChased(j)) continue;
            const float dx = o.p.x - b.p.x, dz = o.p.z - b.p.z;
            const float d2 = dx * dx + dz * dz;
            if (d2 >= bestD2) continue;
            bestD2 = d2;
            best = j;
        }
        if (best < 0) continue;
        b.chase = best;
        b.chaseT = t_ + double(kFlyChaseMin + rnd(&b.rng) * (kFlyChaseMax - kFlyChaseMin));
        return;
    }
}

int Butterflies::cherryColour(const World &world, int col, float x, float z) const {
    if (int(colours_.size()) <= kYellow) return col;
    // -- EVERY BUTTERFLY OVER THE BLOSSOM IS PINK --------------------
    //
    // (user 2026-09-19: "I saw a green butterfly in the cherry forest.
    //  this is wrong, there should only be pink butterflies in the cherry
    //  forrest".)
    //
    // THIS ONLY EVER SWAPPED ONE OF THE SIX. The rule it carried is v1's
    // and it is about a PAIR -- the pink species shows as yellow outside
    // the cherry band -- so a butterfly that rolled green, blue or orange
    // was left exactly as authored and flew over the blossom wearing it.
    // Correct about the pair, and not what "only pink in the cherry
    // forest" asks for.
    //
    // The rest of the roster is untouched OUTSIDE the band, so the wood
    // next door still has its six. This is the same shape the perched
    // birds already had -- birds.h deals the pink bird by name over a
    // cherry crown and nothing else -- and the two now agree.
    if (world.terrain.cherryMix(x, z) >= 0.5f) return kPink;
    // ...AND PINK BELONGS NOWHERE ELSE, which is the half that was always
    // here: outside the band the pink species flies as the yellow one.
    if (col == kRed && int(colours_.size()) > kWhite) return kWhite;
    return (col == kPink) ? kYellow : col;
}

auto Butterflies::measureFlap(const std::vector<VoxModel> &frames) -> WingBand {
    WingBand w;
    for (int f = 0; f < kFlyFrames && f < int(frames.size()); ++f) {
        const VoxModel &mo = frames[size_t(f)];
        const float cx = 0.5f * float(mo.sx);  // the model's centre, in voxels
        double sum[3] = {0, 0, 0};
        int n[3] = {0, 0, 0};
        for (int z = 0; z < mo.sz; ++z)
            for (int y = 0; y < mo.sy; ++y)
                for (int x = 0; x < mo.sx; ++x) {
                    if (!mo.at(x, y, z)) continue;
                    const float out = fabsf(float(x) + 0.5f - cx);
                    const int b = mini(2, int(out + 0.5f));
                    sum[b] += double(z) + 0.5;
                    ++n[b];
                }
        for (int b = 0; b < 3; ++b)
            w.z[f][b] = n[b] ? float(sum[b] / double(n[b])) : 0.0f;
    }
    return w;
}

void Butterflies::fill(World &world, const Vec3 &player) {
    int free = 0;
    // A QUARTER FEWER IN THE TROPICS (user 2026-10-02: "cut the butterflies by 25%
    // in the tropics") -- the population's own target, where you are standing
    int want = mini(wanted, int(flies_.size()));
    if (world.terrain.hasTropicsMap() && world.terrain.tropicsAt(player.x, player.z)) want = (want * 3) / 4;
    int living = 0;
    for (const Fly &b : flies_)
        if (b.live) ++living;
    // A KILLED ONE STILL COUNTS against the want until you have left the
    // place it died -- see KillHold.
    free = want - living - hold_.count();
    if (free <= 0) return;

    cand_.clear();
    const int r = int(kFlySpawnM / kFlyCellM) + 1;
    const int c0x = int(floorf(player.x / kFlyCellM)), c0z = int(floorf(player.z / kFlyCellM));
    TerrainMemo memo;
    for (int dz = -r; dz <= r; ++dz)
        for (int dx = -r; dx <= r; ++dx) {
            const int cx = c0x + dx, cz = c0z + dz;
            Home hm;
            hm.cx = cx;
            hm.cz = cz;
            if (!homeOf(cx, cz, &hm.x, &hm.z)) continue;
            const float ddx = hm.x - player.x, ddz = hm.z - player.z;
            const float dd2 = ddx * ddx + ddz * ddz;
            if (dd2 > kFlySpawnM * kFlySpawnM) continue;
            // ...AND NOT IN YOUR FACE. A home inside the floor is still a
            // real home; it is simply not one an insect may be born into
            // while you are stood at it. The keep radius is 80 m and this
            // is 30, so there is a band 46 m wide to be born in. See
            // kBirthMinM -- one number for every population in the engine.
            if (!birth_.may(dd2)) continue;
            // ...NOR WHERE ONE WAS JUST KILLED. See KillHold.
            if (hold_.within(hm.x, hm.z, kKillQuietM)) continue;
            // -- NOR OVER THE SAND ---------------------------------
            //
            // The same rule the songbird flock takes, on the same
            // reasoning -- see kSongDesertOut. A butterfly's home is a
            // fixed site rather than a ring roll, though, so there is
            // nothing to recycle and nothing to flicker: one line at the
            // halfway mark is enough, and the blend's own fade thins them
            // toward the treeline before it.
            //
            // v1 keeps its butterfly out too. Its desert band flies the
            // fly, the bee and the ladybug (DES_FLYER) and nothing else.
            if (world.terrain.desertMix(hm.x, hm.z) >= 0.5f) continue;
            if (barren && barren(hm.x, hm.z)) continue;   // (the streamed map's desert -- see barren)
            // ...and nothing flutters over the ice at all.
            if (world.terrain.arcticAny(hm.x, hm.z) >= 0.5f) continue;
            if (world.terrain.swampMix(hm.x, hm.z) >= 0.5f) continue;   // not on the swamp's roster (2026-09-28)
            bool taken = false;
            for (const Fly &b : flies_)
                if (b.live && b.hcx == cx && b.hcz == cz) {
                    taken = true;
                    break;
                }
            if (taken) continue;
            // ACROSS BOTH WOODS AND NEITHER LAKE. The bands are the only
            // thing that differs between the pine wood and the birch one
            // and a butterfly has no opinion about which it is over, so
            // there is no biome test here at all -- only the water, which
            // the JS engine also keeps them off ("a BUTTERFLY never starts
            // over water"; it may still drift out over one).
            hm.ground = world.terrain.heightM(hm.x, hm.z, memo);
            // waterSurfaceAt, not waterAt: the band line does not know
            // about a lake the imagery found, so this used to seat
            // butterflies over open water.
            if (hm.ground <= world.terrain.waterSurfaceAt(hm.x, hm.z) + 0.5f) continue;
            // ...AND THE STREAMED MAP'S LAKES (user 2026-10-12: "import the butterflies ... from v1.6"):
            // waterSurfaceAt knows none of them -- lakeLineAt is ClipGround's water, its top voxel
            const int lake = world.terrain.lakeLineAt(hm.x, hm.z, memo);
            if (lake != VoxelTerrain::kNoWaterVox && hm.ground <= float(lake + 1) * VOXEL_M + 0.5f) continue;
            hm.ord = homeOrder(cx, cz);
            cand_.push_back(hm);
        }

    for (size_t fi = 0; fi < flies_.size(); ++fi) {
        Fly &b = flies_[fi];
        if (free <= 0 || cand_.empty()) break;
        if (b.live || hold_.held(int(fi))) continue;
        // The smallest arbitrary key in the list, which picks uniformly
        // over the disc -- see the note at the top of the file.
        size_t k = 0;
        for (size_t q = 1; q < cand_.size(); ++q)
            if (cand_[q].ord < cand_[k].ord) k = q;
        const Home hm = cand_[k];
        cand_[k] = cand_.back();
        cand_.pop_back();

        // -- NOT INSIDE THE TREE STANDING ON IT ------------------------
        //
        // A home is a point on a 12.8 m lattice and the only thing ever
        // asked of it was whether it is over water. The butterfly is born
        // two to four metres up, which in a pine wood is trunk -- so a
        // handful of them started their lives inside one and flew out
        // under the escape clause in flySlide. Five frames of it per
        // minute, which is exactly the size of thing a check finds and an
        // eye does not.
        //
        // AT THE BIRTH POINT AND ONLY AT THE MOMENT OF BIRTH. fill()
        // returns before any of this when the population is full, so this
        // gather costs nothing on the frames where nothing is born, which
        // is nearly all of them. The list is gathered by COLUMN -- a
        // collidersNear is an XZ query -- so one call covers the whole
        // band this butterfly might be born anywhere in.
        world.collidersNear(Vec3(hm.x, hm.ground + kFlyCruiseM, hm.z), 3.0f, &solids_);

        b = Fly{};
        b.live = true;
        b.hx = hm.x;
        b.hz = hm.z;
        b.hcx = hm.cx;
        b.hcz = hm.cz;
        b.rng = hashU32(uint32_t(hm.cx * 2654435761u), uint32_t(hm.cz * 2246822519u)) | 1u;
        b.colour = cherryColour(world, colourOf(hm.cx, hm.cz), hm.x, hm.z);
        b.phase = rnd(&b.rng) * float(kFlyFrames);
        b.th = rnd(&b.rng) * TWO_PI;
        // Its height in the band, and the two swells it drifts through it
        // on. The rates are jittered by a quarter either way ON TOP of
        // being two: a flock that shares a period does not read as
        // individuals however deep the swell is.
        b.lift = rnd(&b.rng) * kFlyLiftM;
        const float amp = kFlyBobMinM + rnd(&b.rng) * (kFlyBobMaxM - kFlyBobMinM);
        b.bobA = amp;
        b.bobB = amp * 0.35f;
        b.bobRA = TWO_PI / (kFlyBobSlowSec * (0.75f + rnd(&b.rng) * 0.5f));
        b.bobRB = TWO_PI / (kFlyBobFastSec * (0.75f + rnd(&b.rng) * 0.5f));
        b.bobPA = rnd(&b.rng) * TWO_PI;
        b.bobPB = rnd(&b.rng) * TWO_PI;
        // ON ITS HOME AND AT THE GLIDE LINE, which is the JS engine's own
        // spawn height for a flyer (bfGlide + 14 voxels there; the ground
        // plus the cruise offset here, which is the same line the servo
        // below holds it on once it is flying).
        b.ground = hm.ground;
        b.gRef = hm.ground;
        b.p = Vec3(hm.x, hm.ground + kFlyCruiseM + b.lift, hm.z);
        // -- ...AND NOT INSIDE THE THING STANDING ON ITS HOME -----------
        //
        // TESTED AT THE HEIGHT IT IS ACTUALLY BORN AT, which is why this
        // sits here and not up beside the gather where it was written
        // first. `lift` is rolled eight lines above and is up to 2.4 m, so
        // a check at the bare cruise line is a check of a point the
        // butterfly is never at: it passed the clear air under a boulder's
        // dome and put the insect in the stone above it. Three frames a
        // minute, which is one butterfly born wrong and taking half a
        // second to climb out.
        //
        // THE SLOT IS GIVEN BACK RATHER THAN SPENT. `free` is not
        // decremented and the candidate has already been removed from the
        // list, so the next pass round this loop takes a different home --
        // the population fills a frame later instead of one short.
        if (solidsTouch(solids_.data(), int(solids_.size()), b.p.x, b.p.y, b.p.z, kFlyBodyR,
                        VOXEL_M)) {
            b = Fly{};
            continue;
        }
        // Materialises mid-flap wherever the clock happens to be, and with
        // no step behind it: its first frame has no history to describe.
        b.pose = b.poseWas = poseNow(b);
        // Staggered, so sixty-four butterflies never probe the world on
        // one frame: the first think lands somewhere inside the interval
        // rather than immediately.
        b.think = t_ + double(rnd(&b.rng) * kFlyThinkSec);
        --free;
    }
}

void Butterflies::decide(World &world, const Vec3 &player, Fly &b) {
    WalkWorld w;
    w.terrain = &world.terrain;
    w.solids = solids_.data();
    w.solidCount = int(solids_.size());

    // THE GROUND UNDER IT, AND A ROCK IS GROUND.
    //
    // terrain.heightM cannot see a model, so over a five-metre boulder this
    // answered the height of the dirt the boulder is standing in -- and
    // every one of the three altitude authorities below is written against
    // it. The butterfly then held a line two metres over that dirt, which
    // is three metres inside the stone, and its obstacle steering could not
    // help: turning away from something you are already inside only decides
    // which wall you leave through. Same fault, same one-line shape, in
    // four other species -- see Critters::flyFloor.
    b.ground = solidsFloor(solids_.data(), int(solids_.size()), b.p.x, b.p.z, VOXEL_M,
                           world.terrain.heightM(b.p.x, b.p.z), kFlyRiseM);
    // Never ease UP into the canopy. The JS engine probes twice here
    // because a gappy pine crown fooled one of them.
    b.roofed = insideWorld(w, Vec3(b.p.x, b.p.y + 0.3f, b.p.z)) ||
               insideWorld(w, Vec3(b.p.x, b.p.y + 0.6f, b.p.z));

    // -- a person too close ---------------------------------------------
    const float px = b.p.x - player.x, pz = b.p.z - player.z, py = b.p.y - player.y;
    if (!gLifeIgnoresPlayer && px * px + py * py + pz * pz < kFlyThreatM * kFlyThreatM)
        b.fleeT = t_ + double(kFlyFleeHold);

    // -- the wander ------------------------------------------------------
    if (t_ > b.tRe) {
        b.omT = (rnd(&b.rng) - 0.5f) * 4.0f;
        b.tRe = t_ + double(0.4f + rnd(&b.rng) * 0.8f);
    }

    // -- a chase, which overrides the wander ----------------------------
    //
    // ABOVE THE LEASH ON PURPOSE. The leash is what keeps a butterfly near
    // the flower it belongs to, and a chase that could beat it would tow
    // pairs across the wood until one of them was recycled for being out of
    // range -- which is a disappearing butterfly with extra steps.
    if (b.chase >= 0 && size_t(b.chase) < flies_.size()) {
        const Fly &o = flies_[size_t(b.chase)];
        const float ex = o.p.x - b.p.x, ez = o.p.z - b.p.z;
        if (ex * ex + ez * ez > 1e-4f)
            b.omT = clampf(angleTo(atan2f(ex, ez) - b.th) * 3.0f, -kFlyChaseYaw,
                           kFlyChaseYaw);
        b.tRe = t_ + 0.3;   // and the wander does not re-roll under it
    }

    // -- the leash, which overrides it ----------------------------------
    //
    // WHILE CHASING, THE PARTNER'S HOME IS THE HOME. Without this the two
    // rules are simply at war: the pair radius has to be wider than a home
    // cell for a pair to exist at all (see kFlyPairM), and the leash is
    // 8.4 m -- so every chase would be turned round before it got anywhere
    // and would read as a butterfly changing its mind twice a second.
    //
    // Borrowing the leash rather than suspending it is what keeps the
    // guarantee the leash exists for: the chaser is still tied to a home,
    // still cannot wander the wood, and is still inside the radius its slot
    // is recycled on -- which is measured from its OWN home and is
    // untouched by this.
    const float ahx = (b.chase >= 0 && size_t(b.chase) < flies_.size())
                          ? flies_[size_t(b.chase)].hx
                          : b.hx;
    const float ahz = (b.chase >= 0 && size_t(b.chase) < flies_.size())
                          ? flies_[size_t(b.chase)].hz
                          : b.hz;
    const float lx = b.p.x - ahx, lz = b.p.z - ahz;
    if (lx * lx + lz * lz > kFlyLeashM * kFlyLeashM) {
        const float homeTh = atan2f(-lx, -lz);
        b.omT = clampf(angleTo(homeTh - b.th) * 2.4f, -2.6f, 2.6f);
    }

    // -- and the wood, which overrides that -----------------------------
    //
    // A flyer sees an obstacle EARLY so the eased turn has room -- there is
    // no last-moment snap in this, and that is deliberate: a butterfly that
    // corners like a car reads as a machine.
    const float look = lookM(b);
    const float hx = sinf(b.th), hz = cosf(b.th);
    // -- PROBED ALONG THE LANE, NOT JUST AT THE END OF IT --------------
    //
    // Two points at 1.0 and 0.7 of the look left a hole in the middle: a
    // trunk at 0.4 of it was past the near probe and short of the far one,
    // so the butterfly saw nothing, flew on, and met it. Three evenly
    // spaced samples over the whole look close that -- and the thinnest
    // thing in this world is a 0.4 m birch trunk, so a third of a 3 m look
    // is still fine enough to catch one.
    const auto blocked = [&](float th, float f) {
        const Vec3 d = dirOf(th);
        for (int k = 1; k <= 3; ++k)
            if (insideWorld(w, b.p + d * (look * f * float(k) / 3.0f))) return true;
        return false;
    };
    const bool ahead = blocked(b.th, 1.0f) || insideWorld(w, b.p + Vec3(hx, 0.1f, hz) * 0.5f);
    if (ahead) {
        // THE WIDER FAN IS TRIED FIRST AND THE NARROW ONE SECOND. A
        // butterfly that only ever considers +-1 rad turns into the tree
        // NEXT to the one it is avoiding about as often as not, which reads
        // as bouncing down a row of trunks. Asking the open side at a full
        // right angle first gives it somewhere to actually go.
        const bool pWide = !blocked(b.th + 1.6f, 1.0f);
        const bool nWide = !blocked(b.th - 1.6f, 1.0f);
        const bool pFree = !blocked(b.th + 1.0f, 1.0f);
        const bool nFree = !blocked(b.th - 1.0f, 1.0f);
        if (pWide && !nWide) b.omT = 5.0f;
        else if (nWide && !pWide) b.omT = -5.0f;
        else if (pFree && !nFree) b.omT = 5.0f;
        else if (nFree && !pFree) b.omT = -5.0f;
        else if (!pFree && !nFree)
            // Cornered in a dense pocket of canopy -- swing back toward the
            // way it came, on whichever side is open at all.
            b.omT = !blocked(b.th + 2.4f, 0.4f) ? 6.4f : -6.4f;
        else
            b.omT = b.om >= 0.0f ? 5.0f : -5.0f;
        // AND IT DOES NOT DRIFT BACK ON THE NEXT WANDER ROLL. The wander
        // re-rolls omT every 0.4-1.2 s from pure noise, so a turn started
        // to miss a tree could be overwritten by a shrug before it had
        // finished -- and then the butterfly simply flew into the tree it
        // had begun to avoid. Holding the roll off for a third of a second
        // is long enough for the bank to have done its work.
        b.tRe = maxd(b.tRe, t_ + 0.35);
    }
}

void Butterflies::fly(float dt, Fly &b) {
    b.poseWas = b.pose;
    b.pose = poseNow(b);
    b.age += dt;
    if (b.dying >= 0.0f) b.dying += dt;

    // The heading is EASED into, never set: om chases omT and th integrates
    // om, so every decision above arrives as a bank rather than as a snap.
    b.om += (b.omT - b.om) * (1.0f - expf(-9.0f * dt));
    b.th += b.om * dt;

    const float spd = kFlySpeed * (t_ < b.fleeT ? kFlyFleeMul : 1.0f) *
                      (b.chase >= 0 ? kFlyChaseSpd : 1.0f);
    // -- ...AND THE STEERING IS NOT A GUARANTEE ------------------------
    //
    // The look-ahead above is the good part of this and it stays: seeing an
    // obstacle 1.3 m out and easing round it is what makes a butterfly read
    // as an animal rather than as a machine bouncing off a wall. But it
    // decides at 15 Hz and flies at the frame rate, it eases its turn on
    // purpose, and a chase overrides the leash -- so it CAN cut a corner,
    // and a rule that is usually obeyed is not the rule that was asked for.
    // The refusal below never fires on an open lane and costs a few voxel
    // reads when it does.
    const bool went =
        flySlide(solids_.data(), int(solids_.size()), VOXEL_M, kFlyBodyR, &b.p.x, &b.p.y,
                 &b.p.z, b.p.x + sinf(b.th) * spd * dt, b.p.y, b.p.z + cosf(b.th) * spd * dt);
    // -- A REFUSED STEP IS THE BEST INFORMATION THIS ANIMAL EVER GETS ---
    //
    // And it was being thrown away. The return value went unread, so a
    // butterfly with a trunk in front of it slid along the bark at full
    // speed, waited up to 67 ms for its next think, saw the obstacle with a
    // look that was too short, and began a turn it eased into over another
    // tenth of a second -- through all of which it was still pressed
    // against the tree. That is the whole of "ramming into trees
    // endlessly": not a steering failure, a steering system that was never
    // told the steering had failed.
    //
    // THREE THINGS AT ONCE, and all three are needed:
    //
    //   turn NOW      om is SET rather than eased toward omT. The ease is
    //                 what makes an ordinary course change read as a bank
    //                 and it stays for those; a wall is not a course
    //                 change.
    //   think NOW     the next decide() is pulled to this frame, so the
    //                 fan below picks a genuinely open heading instead of
    //                 the animal guessing for another 67 ms.
    //   pick a SIDE   and keep it. Alternating would rock it against the
    //                 trunk; the sign it already had is the side it was
    //                 leaning, and a stationary one gets the hash.
    if (!went) {
        const float side = (b.om != 0.0f) ? (b.om > 0.0f ? 1.0f : -1.0f)
                                          : ((rnd(&b.rng) < 0.5f) ? -1.0f : 1.0f);
        b.om = side * kFlyBlockedOm;
        b.omT = b.om;
        b.think = t_;   // decide() on the next tick of the loop, not in 67 ms
    }

    // -- the altitude, and it is three authorities in order --------------
    //
    // GROUND MEMORY first: it rises to the terrain at once and sinks back
    // slowly, so a butterfly crossing a gully stays at the height of the
    // rim it left instead of diving into it and climbing out.
    b.gRef = maxf(b.ground, b.gRef - kFlyGRefFallM * dt);
    // ...and the line it holds is this butterfly's own, drifting. Two
    // swells, summed -- see the note over kFlyCruiseM for why it is a
    // moving TARGET and not a write to y.
    const float bob = b.bobA * sinf(b.bobPA + float(t_) * b.bobRA) +
                      b.bobB * sinf(b.bobPB + float(t_) * b.bobRB);
    const float cruise = b.gRef + kFlyCruiseM + b.lift + bob;
    float step = (cruise - b.p.y) * (1.0f - expf(-4.0f * dt));
    step = clampf(step, -kFlyDownCapM * dt, kFlyUpCapM * dt);
    // The climb is refused by the canopy (roofed) and the descent by the
    // thing underneath it, which is what stops the servo easing a butterfly
    // down into the top of a rock it is legitimately flying over.
    if (!(step > 0.0f && b.roofed)) {
        // BOTH WAYS, and the first cut only guarded the descent on the
        // argument that `roofed` already stopped the climb. It does not
        // quite: roofed is decided on the slow clock and probes two fixed
        // points 30 and 60 cm up, so a branch that arrives between two
        // thinks is climbed into. The escape term is the same one flySlide
        // carries -- a butterfly that is already inside something must
        // always be allowed to move, or the guard becomes the trap.
        const float ny = b.p.y + step;
        if (!solidsTouch(solids_.data(), int(solids_.size()), b.p.x, ny, b.p.z, kFlyBodyR,
                         VOXEL_M) ||
            solidsContain(solids_.data(), int(solids_.size()), b.p.x, b.p.y, b.p.z, VOXEL_M))
            b.p.y = ny;
    }
    // Then the two floors, APPROACHED at climb speed and never snapped to:
    // the memory's, so it does not sink while the memory is still high, and
    // the local ground's, which is absolute.
    //
    // -- AND THESE TWO ARE STEPS, WHICH IS THE WHOLE POINT --------------
    //
    // They were the last unguarded writes to a butterfly's position, and
    // they were missed twice: once because they only ever RAISE the insect,
    // which sounds safe, and once more because the servo above them is the
    // line that looks like the altitude rule. Raising is not safe. `ground`
    // is sampled on the slow clock and both floors are absolute -- so a
    // butterfly that has drifted under a boulder's shoulder is lifted
    // toward a line above the stone, at 3.4 m/s, straight up through it.
    //
    // Three creature-frames a minute at 0.7 m in, at one rock in the pine
    // wood, in the same place in every run. Deterministic, invisible, and
    // the only reason it is written down here is that --clip-test kept
    // printing the same coordinate after two other theories had been tried
    // and were wrong.
    const float soft = b.gRef + kFlyFloorM + 0.1f;
    if (b.p.y < soft) b.p.y = riseTo(b, minf(soft, b.p.y + kFlyClimbM * dt));
    const float hard = b.ground + kFlyFloorM;
    if (b.p.y < hard) b.p.y = riseTo(b, minf(hard, b.p.y + kFlyClimbM * dt));
}

}  // namespace v2
