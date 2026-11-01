// ---------------------------------------------------------------------------
// arrows.cpp -- the BODIES of Arrows's longer methods.
//
// Declared in player/arrows.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "player/arrows.h"
#include "ai/lifehit.h"   // (LifeHits::kSpearShots)

namespace v2 {

// EACH SHAFT'S WORTH, by its slot (user 2026-10-20: "create 3 different damage values for the bow and arrow that
// correspond the amount of time the player holds back the bow"): how many of its draw kill, set by launch, read by the
// hit. FILE SCOPE, beside the class rather than a Shaft field, so a live reload does not change a shaft's size under
// the ones already in flight.
static int gArrowShots[kArrowSlots] = {1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};
// ...AND WHICH SLOTS HOLD A THROWN SPEAR (launchSpear): its model and box, or -1 for an arrow
static int gShaftModel[kArrowSlots] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
static int gShaftBox[kArrowSlots][3] = {};
static int gSpearsGot = 0;   // spears that reached the hand since takeSpearsGot last asked
static bool gShaftSlid[kArrowSlots] = {};   // the shaft has slid in once already (see the footing check in update)
// A NEW TENANT IN THE SLOT (user 2026-10-30: "sometimes in game, my arrows stop working and start losing control. they
// just get stuck"): twelve slots, and past twelve shafts out a shot takes the oldest LANDED one's -- which was drawn
// last frame, so World::place measured the new shaft's first motion from where the old one stood, tens of metres off,
// and Ray Reconstruction and frame generation smeared it from there. Set by launch and shiftOrigin, published without
// a motion (setArrowInstance fresh) and cleared, so its flight's vectors start from its own first frame
static bool gShaftFresh[kArrowSlots] = {};
// A SPEAR GOES IN BY ITS TIP, NOT ITS MIDDLE (user 2026-10-25: "too much of the spear gets eaten by the ground when thrown
// into it. just have the tip of the stone spear hit the ground. dont let half the spear get absorbed by terrain"): its
// shaft's point (pos) is the stone head's tip, the model drawn behind it with kSpearTipInVox of the head past it -- it
// was drawn about its middle, so the point that struck was half a spear deep; a strike settles the point on the
// surface (no chip, no slide in -- an arrow's way)
static constexpr float kSpearTipInVox = 2.0f;

int Arrows::takeSpearsGot() {
    const int n = gSpearsGot;
    gSpearsGot = 0;
    return n;
}

bool Arrows::isSpear(int slot) { return slot >= 0 && slot < kArrowSlots && gShaftModel[slot] >= 0; }

void Arrows::launchSpear(const Vec3 &from, const Vec3 &vel, int model, int sx, int sy, int sz) {
    if (!ready() || model < 0) return;
    launch(from, vel, LifeHits::kSpearShots);
    // (launch took the slot it put the shaft in: the newest live one at `from`)
    for (int i = 0; i < kArrowSlots; ++i)
        if (shafts_[size_t(i)].live && shafts_[size_t(i)].age == 0.0f && gShaftModel[i] < 0 &&
            lengthSq(shafts_[size_t(i)].pos - from) < 1e-6f) {
            gShaftModel[i] = model;
            gShaftBox[i][0] = sx, gShaftBox[i][1] = sy, gShaftBox[i][2] = sz;
            // (its point half a spear ahead of the hand: drawn where it always was, the head leading -- see kSpearTipInVox)
            const float l = sqrtf(maxf(1e-8f, lengthSq(vel)));
            shafts_[size_t(i)].pos = from + vel * ((0.5f * float(sy) - kSpearTipInVox) * VOXEL_M / l);
            break;
        }
}

void Arrows::launch(const Vec3 &from, const Vec3 &vel, int shots) {
    if (!ready()) return;
    int slot = -1;
    float oldest = -1.0f;
    for (int i = 0; i < kArrowSlots; ++i) {
        if (!shafts_[i].live && !shafts_[i].stuck) { slot = i; break; }
        if (gShaftModel[i] >= 0) continue;   // (a spear is the player's: it waits to be picked up)
        if (shafts_[i].age > oldest) { oldest = shafts_[i].age; slot = i; }
    }
    if (slot < 0) return;
    Shaft &a = shafts_[size_t(slot)];
    gArrowShots[slot] = shots;
    gShaftModel[slot] = -1;
    gShaftSlid[slot] = false;
    gShaftFresh[slot] = true;
    a = Shaft{};
    a.pos = from;
    a.vel = vel;
    const float l = sqrtf(maxf(1e-8f, lengthSq(vel)));
    a.dir = vel * (1.0f / l);
    a.live = true;
    // WAS IT LOOSED FROM INSIDE SOMETHING? Point-blank into a trunk, or
    // aimed steeply down so the launch point sits under the ground the
    // player is standing on. The JS engine's note is that an ungated
    // impact test then sticks the shaft instantly at arm's length, while
    // an ungated FLIGHT falls out of the bottom of the world. It asks the
    // question directly instead, and so does this: a shaft that starts
    // buried is not tested until it has reached open air. FALSE, so the
    // first step that finds open air is what arms the impact test -- a
    // shot into thin air arms it immediately and loses nothing.
    a.free_ = false;
}

// THE LOCAL FRAME RE-BASED (ForestApp::tickClip): every shaft moves back with the player, the ground and the camera --
// it was left at its old local metres, 4 km off, the one in flight landing nowhere you could see
void Arrows::shiftOrigin(float dx, float dz) {
    for (int i = 0; i < kArrowSlots; ++i) {
        Shaft &a = shafts_[size_t(i)];
        if (!a.live && !a.stuck) continue;
        a.pos.x -= dx, a.pos.z -= dz;
        a.from.x -= dx, a.from.z -= dz;
        gShaftFresh[i] = true;
    }
}

void Arrows::update(float dt, const WalkWorld &w, const LifeF &hitLife) {
    if (!ready()) return;
    if (arrowLog()) log = true;   // (V2_ARROW_LOG=1: where each lands too -- the cabin's test, 2026-10-31)
    // WHERE ANYTHING LANDED THIS TICK, for the impact sound. A list rather
    // than a flag because two shafts really can land on one frame -- that
    // is the same reason the JS engine pools its impact voice four deep --
    // and cleared here rather than by the reader, so a caller that forgets
    // to drain it cannot replay last frame's thud for ever.
    landed_.clear();
    landedIdx_.clear();
    impacts_.clear();
    for (Shaft &a : shafts_) {
        if (!a.live && !a.stuck) continue;
        a.age += dt;
        if (a.stuck) {
            // (a spear stands until it is picked up -- see launchSpear)
            if (a.age > kArrowRestSec && gShaftModel[size_t(&a - shafts_.data())] < 0) { a = Shaft{}; continue; }
            // -- NOTHING FLOATS, ARROWS INCLUDED (user 2026-09-28: "arrows
            //    should not float peroid") ------------------------------
            //
            // A shaft stands in what it hit. When that goes -- the ground
            // dug out from under it, the trunk cut away -- it FALLS, and
            // lands again on whatever is below. Asked a few times a second:
            // the tip, a hand's length along the shaft, must be inside
            // something. (One riding a felled body is the body's to move;
            // see rideStep.)
            if (a.ride < 0 && a.life < 0) {
                a.checkT += dt;
                if (a.checkT >= 0.2f) {
                    a.checkT = 0.0f;
                    bool held = false;
                    const WalkWorld fw = footingWorld ? footingWorld(a.pos) : w;   // (round the shaft, not you)
                    for (float t = 0.04f; t <= 0.32f && !held; t += 0.07f)
                        held = insideWorld(fw, a.pos + a.dir * t);
                    // ...UNLESS IT CAN GO IN FURTHER (user 2026-10-24: "I want the arrow and spear to get stuck where
                    // they land. the chunk gets uprooted though still"): its own chip took what it stood in, so it
                    // slides on along its own line into what is behind -- up to kSlideM, once -- and stands there
                    const size_t si = size_t(&a - shafts_.data());
                    static constexpr float kSlideM = 0.6f;
                    if (!held && !gShaftSlid[si]) {
                        for (float s = 0.05f; s <= kSlideM && !held; s += 0.05f)
                            if (insideWorld(fw, a.pos + a.dir * (s + 0.04f))) {
                                a.pos = a.pos + a.dir * s;
                                held = true;
                                if (log) std::printf("v2: shaft seated %.2f m further in (its chip took its footing)\n", s);
                            }
                        // ...OR DOWN INTO THE PIT ITS CHIP LEFT: a shallow throw into the ground runs along the bottom
                        // of its own hole, so the tip is let down -- up to kSeatDownM -- till it is in the floor of it
                        static constexpr float kSeatDownM = 0.4f;
                        for (float s = 0.05f; s <= kSeatDownM && !held; s += 0.05f)
                            if (insideWorld(fw, a.pos + a.dir * 0.08f + Vec3(0.0f, -s, 0.0f))) {
                                a.pos.y -= s;
                                held = true;
                                if (log) std::printf("v2: shaft seated %.2f m down, in its own pit\n", s);
                            }
                        gShaftSlid[si] = true;
                    }
                    if (!held) {
                        if (log)
                            std::printf("v2: shaft lost its footing at (%.2f %.2f %.2f) dir (%.2f %.2f %.2f) -- ground top "
                                        "%.2f, %d solids round it\n",
                                        a.pos.x, a.pos.y, a.pos.z, a.dir.x, a.dir.y, a.dir.z,
                                        fw.terrain ? walkGroundM(fw, a.pos.x, a.pos.z) : -1e9f, fw.solidCount);
                        a.stuck = false;
                        a.live = true;
                        a.spent = true;
                        a.vel = Vec3(0.0f, -0.5f, 0.0f);
                    }
                }
            }
            if (a.stuck) continue;
        }
        // -- ...AND WATER IS A SURFACE, NOT A HOLE IN THE WORLD ---------
        //
        // (user 2026-09-20: "when shooting an arrow in the water, it
        //  glitches, it darts in a straight line".)
        //
        // NOTHING IN THIS FILE HAD EVER HEARD OF WATER. insideWorld asks
        // TerrainProbe::topVox, which is the LAKE BED -- water is not a
        // solid to it -- so a shaft loosed at a lake passed through the
        // surface at full speed, crossed the whole body of it in a straight
        // line and buried itself in the mud. Through clear water you watch
        // the entire flight, which is the dart.
        //
        // v1 rests anything that lands on water AT THE WATERLINE (`y:
        // onWater ? WL : hmap[...]`), so that is what this does. One memo
        // for the whole flight rather than one per substep: a shaft crosses
        // a handful of columns and the memo is the terrain's own per-column
        // cache.
        TerrainMemo wmemo;
        float left = minf(dt, 0.25f);  // a stalled frame must not teleport it
        while (left > 0.0f && a.live) {
            const float h = minf(left, 0.005f);
            left -= h;
            const float nvy = a.vel.y + kArrowG * h;
            const Vec3 step(a.vel.x * h, (a.vel.y + nvy) * 0.5f * h, a.vel.z * h);
            const Vec3 next = a.pos + step;
            a.vel.y = nvy;

            // THE ANIMAL FIRST. A creature standing against a trunk is
            // nearer than the trunk, and a shaft that resolved the wood
            // first would bury itself a voxel behind the thing it hit.
            // -- ...AND IT DOES NOT STAY WHERE THE ANIMAL WAS -------------
            //
            // (user 2026-09-28: "when shooting arrows at life, and the life
            //  dies, the arrow gets stuck in the air.") It used to stop dead
            // at the point of the hit, in the animal's box -- and the
            // animal walked on, or came apart, and left the shaft hanging
            // in the air. Now the hit takes almost all its speed and the
            // shaft drops from there, to land in the ground like any other.
            // ...AND IF IT LIVES, THE SHAFT STAYS IN IT -- see lifeStep.
            const int hl = (!a.spent && hitLife) ? hitLife(a.pos, next, gArrowShots[size_t(&a - shafts_.data()) % size_t(kArrowSlots)]) : -1;
            if (hl >= 0) {
                a.live = false;
                a.stuck = true;
                a.age = 0.0f;
                a.life = hl;
                a.lifeNew = true;
                break;
            }
            if (hl == -2) {
                a.spent = true;
                a.vel = Vec3(a.vel.x * 0.06f, minf(0.0f, a.vel.y * 0.1f), a.vel.z * 0.06f);
                a.free_ = true;
                continue;
            }
            // THE SURFACE, FOR THE COLUMN IT IS OVER. Asked per column and
            // not off a global waterline -- that number is the camera
            // band's and is wrong anywhere else (see World::waterY).
            //
            // -- IT GOES IN NOW, IT DOES NOT LAND ON IT ------------------
            //
            //    (user 2026-09-22: "the arrows should go through the water,
            //     instead they get stuck on the surface".)
            //
            //    THIS USED TO REST THE SHAFT AT THE WATERLINE, which is
            //    what v1 does with anything that lands on water and which
            //    fixed a real complaint: before it, nothing in this file
            //    had heard of water at all, so a shaft crossed the whole
            //    lake at full speed and buried itself in the mud -- and
            //    through clear water you watch every metre of that, which
            //    is why it was reported as a dart.
            //
            //    STOPPING IT WAS THE WRONG HALF OF THE ANSWER. The dart was
            //    never that the arrow went in; it was that going in cost it
            //    nothing. So the surface takes most of the speed
            //    (kArrowSplashKeep), drag takes the rest
            //    (kArrowWaterDrag), and gravity is nearly cancelled
            //    (kArrowWaterG) -- the shaft slows hard at the surface,
            //    sinks the last of the way and comes to rest in the bed,
            //    which insideWorld already stops it at because topVox is
            //    the lake BED and never the waterline.
            //
            //    THE CROSSING IS PAID FOR ONCE. `wet` is the state, and the
            //    splash only fires on the substep that carries it from dry
            //    to wet -- a shaft loosed from IN the water is already below
            //    the line and must not be charged for entering it.
            if (w.terrain) {
                const int line = w.terrain->lakeLineAt(next.x, next.z, wmemo);
                if (line != VoxelTerrain::kNoWaterVox) {
                    const float surf = float(line + 1) * VOXEL_M;
                    if (next.y <= surf) {
                        if (!a.wet) {
                            a.wet = true;
                            if (a.pos.y > surf) {
                                a.vel.x *= kArrowSplashKeep;
                                a.vel.y *= kArrowSplashKeep;
                                a.vel.z *= kArrowSplashKeep;
                                // -- V2_ARROW_LOG: WHAT THE WATER DID ----
                                //
                                // There is no headless way to loose a shaft
                                // -- no test drives the bow -- so "it still
                                // sticks at the surface" can only be
                                // answered from the game. This prints the
                                // two numbers that tell the two causes
                                // apart: how DEEP the water is under the
                                // entry, and how fast the shaft is going
                                // once the surface has taken its share.
                                //
                                // A shallow column stops it at the bed at
                                // once and there is nothing to tune; a deep
                                // one that still does not sink is drag
                                // against gravity, which is kArrowWaterDrag
                                // and kArrowWaterG.
                                if (arrowLog()) {
                                    // walkGroundM is the BED: walkTopVox
                                    // deliberately ignores water, which is
                                    // the whole reason a shaft can pass the
                                    // surface at all.
                                    const float bed = walkGroundM(w, next.x, next.z);
                                    std::printf("v2: arrow entered water at "
                                                "%.1f, %.1f -- surface %.2f, bed %.2f "
                                                "(%.2f m deep), speed %.1f m/s\n",
                                                next.x, next.z, surf, bed,
                                                maxf(0.0f, surf - bed),
                                                sqrtf(a.vel.x * a.vel.x +
                                                      a.vel.y * a.vel.y +
                                                      a.vel.z * a.vel.z));
                                    std::fflush(stdout);
                                }
                            }
                        }
                    } else {
                        a.wet = false;   // it came back out
                    }
                } else {
                    a.wet = false;       // no water over this column
                }
            }
            if (a.wet) {
                // exp(-k*h) rather than (1 - k*h): see kArrowWaterDrag.
                const float keep = 1.0f / (1.0f + kArrowWaterDrag * sqrtf(lengthSq(a.vel)) * h);   // quadratic
                a.vel.x *= keep;
                a.vel.y *= keep;
                a.vel.z *= keep;
                // ...AND PUT BACK THE GRAVITY THE STEP ABOVE APPLIED IN
                // FULL, less the fraction water leaves it. Done here rather
                // than by branching the step so the dry path is untouched.
                a.vel.y -= kArrowG * h * (1.0f - kArrowWaterG);
            }
            const bool blocked = insideWorld(w, next);
            if (!blocked) a.free_ = true;  // out in the open at last
            if (blocked && a.free_) {
                // It comes to rest at the last point that was NOT inside
                // anything, so the shaft stands in the surface rather than
                // vanishing into it.
                a.live = false;
                a.stuck = true;
                a.age = 0.0f;
                landed_.push_back(a.pos);
                landedIdx_.push_back(int(&a - shafts_.data()));
                // -- ...AND WHERE IT WENT IN, WHICH IS NOT WHERE IT STOPPED
                //
                // (user 2026-09-15: "have arrow take out tiny peices of
                // material".)
                //
                // `a.pos` is the last point that was OUTSIDE -- that is the
                // whole point of it, so the shaft stands proud of the
                // surface rather than disappearing into it. A carve wants
                // the opposite end of that step: `next` is the first point
                // INSIDE the material, which is the voxel actually struck.
                //
                // At 48 m/s a 5 ms substep is 24 cm, so the two are more
                // than two voxels apart and chipping at the resting place
                // would carve the AIR in front of the hole.
                // ...A SPEAR'S POINT ON THE SURFACE ITSELF (kSpearTipInVox): the step halved down to where it went in,
                // and no chip -- it stands where it struck
                const size_t si = size_t(&a - shafts_.data());
                if (gShaftModel[si] >= 0) {
                    Vec3 lo = a.pos, hi = next;
                    for (int k = 0; k < 10; ++k) {
                        const Vec3 mid = (lo + hi) * 0.5f;
                        if (insideWorld(w, mid)) hi = mid;
                        else lo = mid;
                    }
                    a.pos = lo;
                    gShaftSlid[si] = true;
                } else {
                    impacts_.push_back(Impact{next, a.dir});
                }
                if (log) {
                    std::printf("v2: arrow stuck at %.1f %.1f %.1f\n", double(a.pos.x),
                                double(a.pos.y), double(a.pos.z));
                    std::fflush(stdout);
                }
                break;
            }
            a.pos = next;
            a.roll += kArrowRoll * h;
            const float l = sqrtf(maxf(1e-8f, lengthSq(a.vel)));
            a.dir = a.vel * (1.0f / l);
            // Out of the world entirely -- under it, or so far up that
            // nothing can be struck on the way back down for a while.
            if (a.pos.y < -50.0f || a.age > 20.0f) {
                a = Shaft{};
                // (a spear lost so is not lost: it comes back to the hand -- see takeSpearsGot)
                const size_t si = size_t(&a - shafts_.data());
                if (gShaftModel[si] >= 0) ++gSpearsGot, gShaftModel[si] = -1;
                break;
            }
        }
    }
}

bool Arrows::takeStuckNear(const Vec3 &p, float reachM) {
    int best = -1;
    float bd = reachM * reachM;
    for (int i = 0; i < kArrowSlots; ++i) {
        const Shaft &a = shafts_[size_t(i)];
        if (!a.stuck) continue;       // one in flight is not one you can pick up
        if (a.grabMs >= 0.0) continue;   // ...and one already coming to you
        const float dx = a.pos.x - p.x, dy = a.pos.y - p.y, dz = a.pos.z - p.z;
        const float q = dx * dx + dy * dy + dz * dz;
        if (q < bd) {
            bd = q;
            best = i;
        }
    }
    if (best < 0) return false;
    Shaft &a = shafts_[size_t(best)];
    a.grabMs = 0.0;
    a.from = a.pos;
    // THE REST TIMER STOPS APPLYING. update() retires a stuck shaft at
    // kArrowRestSec, and a shaft on its way to the hand that hit that limit
    // mid-flight would vanish halfway there.
    a.age = 0.0f;
    return true;
}

int Arrows::stepGrabs(const Vec3 &eye, float dt) {
    int got = 0;
    for (int i = 0; i < kArrowSlots; ++i) {
        Shaft &a = shafts_[size_t(i)];
        if (a.grabMs < 0.0 || (!a.stuck && !a.live)) continue;
        a.grabMs += double(dt) * 1000.0;
        const double kk = a.grabMs / kAbsorbFlyMs;
        const float k = kk >= 1.0 ? 1.0f : (kk <= 0.0 ? 0.0f : float(kk));
        const float e = k * k * (3.0f - 2.0f * k);   // leaves gently, arrives fast
        const Vec3 to{eye.x, eye.y + kAbsorbY, eye.z};
        a.pos.x = a.from.x + (to.x - a.from.x) * e;
        a.pos.y = a.from.y + (to.y - a.from.y) * e + sinf(e * 3.14159265f) * 0.3f;
        a.pos.z = a.from.z + (to.z - a.from.z) * e;
        // IT SPINS ON THE WAY IN, which is the one thing a chip cannot do
        // and the shaft can: publish already turns the fletching about the
        // shaft off `roll`, so this costs a line and reads as being pulled
        // rather than dragged.
        a.roll += kArrowRoll * dt;
        if (k >= 1.0f) {
            a = Shaft{};   // both flags cleared -- see publish
            if (gShaftModel[i] >= 0) ++gSpearsGot;   // a spear, back to the hand (takeSpearsGot)
            else ++got;
            gShaftModel[i] = -1;
        }
    }
    return got;
}

void Arrows::publish(World &world) const {
    if (!ready()) return;
    for (int i = 0; i < kArrowSlots; ++i) {
        const Shaft &a = shafts_[size_t(i)];
        if (!a.live && !a.stuck) {
            world.setArrowInstance(i, model_, nullptr, 0.0f, 0.0f, 0.0f, false);
            continue;
        }
        // A THROWN SPEAR (launchSpear): its haft up the model's HEIGHT (local y) and the stone head at the top, so the
        // flight goes in the second column, head first; the first is across, the third their cross (a rotation)
        if (gShaftModel[i] >= 0) {
            const Vec3 f = a.dir;
            Vec3 up(0.0f, 1.0f, 0.0f);
            if (fabsf(f.y) > 0.99f) up = Vec3(1.0f, 0.0f, 0.0f);
            Vec3 r = cross(f, up);
            r = r * (1.0f / sqrtf(maxf(1e-8f, lengthSq(r))));
            const float cr = cosf(a.roll * 0.25f), sr = sinf(a.roll * 0.25f);   // (a slow turn about the haft)
            const Vec3 u0 = cross(r, f);
            const Vec3 rr = r * cr + u0 * sr;
            const Vec3 zz = cross(rr, f);
            const float s = VOXEL_M;
            const float m[9] = {rr.x * s, f.x * s, zz.x * s, rr.y * s, f.y * s, zz.y * s, rr.z * s, f.z * s, zz.z * s};
            const int *b = gShaftBox[i];
            const Vec3 corner = a.pos - (rr * (0.5f * float(b[0]) * s) + f * ((float(b[1]) - kSpearTipInVox) * s) +
                                         zz * (0.5f * float(b[2]) * s));   // (the head's tip kSpearTipInVox past pos)
            world.setArrowInstance(i, gShaftModel[i], m, corner.x, corner.y, corner.z, true, gShaftFresh[i]);
            gShaftFresh[i] = false;
            continue;
        }
        // THE SHAFT RUNS DOWN THE MODEL'S LOCAL Z, POINT AT THE LOW END.
        // arrow.vox is one voxel wide and nine long down the file's y --
        // which is this z after scene/vox.h's y-up conversion -- with the
        // head at y=0 and the two fletching voxels at y=8. So the arrow's
        // NOSE is its -z, and putting the flight direction in the third
        // column flew it tail first. It did, visibly, from the day it was
        // written; nobody saw it while a held voxel was eleven millimetres
        // and the shaft was a speck.
        //
        // A HALF TURN, NOT A NEGATED COLUMN. Flipping one column alone
        // gives a determinant of -1 -- a mirror, which reverses the winding
        // of every triangle and turns the outward normals in. Negating TWO
        // is a rotation: (-r, u, -f) is the same frame spun half a circle
        // about u, so the model's -z lands on the flight direction and the
        // matrix stays a rotation. This is the same trap render/
        // butterflies.h documents for the same reason.
        const Vec3 f = a.dir;
        Vec3 up(0.0f, 1.0f, 0.0f);
        if (fabsf(f.y) > 0.99f) up = Vec3(1.0f, 0.0f, 0.0f);
        Vec3 r = cross(up, f);
        const float rl = sqrtf(maxf(1e-8f, lengthSq(r)));
        r = r * (1.0f / rl);
        const Vec3 u = cross(f, r);

        // ...and the roll, which turns the other two axes about the shaft
        // and leaves the shaft itself alone. A round arrow would show
        // nothing; this one has fletching, which is what there is to see.
        const float cr = cosf(a.roll), sr = sinf(a.roll);
        const Vec3 rr = r * cr + u * sr;
        const Vec3 uu = u * cr - r * sr;

        const float s = VOXEL_M;
        const float m[9] = {-rr.x * s, uu.x * s, -f.x * s, -rr.y * s, uu.y * s,
                            -f.y * s, -rr.z * s, uu.z * s, -f.z * s};
        // The mesh runs from its own corner and `pos` is the middle of the
        // shaft, so the translation is the centre less the model's own
        // half-box carried down the SAME three axes the matrix uses --
        // which are now the turned ones.
        const Vec3 corner = a.pos - (rr * (-0.5f * float(sx_) * s) +
                                     uu * (0.5f * float(sy_) * s) +
                                     f * (-0.5f * float(sz_) * s));
        // NOTHING SAYS HOW FAR IT FLEW. World::place works that out from
        // the transform this hands it and the one it handed last frame,
        // which is why a shaft can no longer be launched across the screen
        // with a motion vector of zero -- see the note over place().
        world.setArrowInstance(i, model_, m, corner.x, corner.y, corner.z, true, gShaftFresh[i]);
        gShaftFresh[i] = false;
    }
}

}  // namespace v2
