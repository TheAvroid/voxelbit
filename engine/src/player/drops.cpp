// ---------------------------------------------------------------------------
// drops.cpp -- the BODIES of Drops's longer methods.
//
// Declared in player/drops.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "player/drops.h"

namespace v2 {

int Drops::toss(int tool, int model, int sx, int sy, int sz, const Vec3 &from, const Vec3 &dir) {
    int slot = -1;
    float oldest = -1.0f;
    for (int i = 0; i < kDropSlots; ++i) {
        if (!items_[size_t(i)].live) {
            slot = i;
            break;
        }
        if (items_[size_t(i)].age > oldest) {
            oldest = items_[size_t(i)].age;
            slot = i;
        }
    }
    if (slot < 0) return -1;

    // (a tool that lies its own way on the ground -- see setDropModel)
    if (tool >= 0 && size_t(tool) < dropAs_.size() && dropAs_[size_t(tool)][0] >= 0) {
        const std::array<int, 4> &o = dropAs_[size_t(tool)];
        model = o[0], sx = o[1], sy = o[2], sz = o[3];
    }
    Item &d = items_[size_t(slot)];
    d = Item{};
    d.live = true;
    d.tool = tool;
    d.model = model;
    d.sx = sx;
    d.sy = sy;
    d.sz = sz;
    d.pos = from;
    d.vel = dir * kTossSpeed;
    d.vel.y += kTossUp;
    d.spin = atan2f(dir.x, dir.z);  // it leaves facing the way you were
    d.phase = float(slot) * 0.79f;  // an arbitrary spread, not a random one
    d.flying = true;
    d.leaveFirst = true;            // spill clears it: see kPickupM
    return slot;
}

int Drops::update(float dt, const WalkWorld &w, const Vec3 &player, const Vec3 &eye,
               const FloorF &floorAt, const WallF &wallAt) {
    arrived_.clear();
    snatched_ = false;
    const float h = minf(dt, 0.25f);
    for (Item &d : items_) {
        if (!d.live) continue;
        d.age += h;
        // GONE AFTER A MINUTE (user 2026-11-29: "items dropped on the ground should dissapear after 60 seconds"): one lying
        // there a minute after it left the hand is taken away -- not one already on its way back to you
        if (!d.taken && d.age > 60.0f) {
            d = Item{};
            continue;
        }

        // -- ...AND ONCE IT IS COMING TO YOU, NOTHING ELSE MOVES IT ------
        //
        // Ahead of the toss and the hover both, because an item on this
        // curve is no longer subject to either -- the JS solver says the
        // same thing in one line at the top of its integrator, "an
        // absorbing chunk is driven by its flight curve, not by physics".
        // The target is read LIVE off the eye so the item follows a player
        // who keeps walking, which is that engine's "tracked live" note.
        if (d.taken) {
            d.fly += h;
            const float k = minf(1.0f, d.fly / kGrabSec);
            const float e = k * k * (3.0f - 2.0f * k);
            const Vec3 to(eye.x, eye.y + kAbsorbEyeM, eye.z);
            d.pos = d.from + (to - d.from) * e;
            d.pos.y += sinf(e * PI) * kAbsorbArcM;
            const float wasFly = d.spin;
            d.spin += kAbsorbSpin * h;
            d.dspin = d.spin - wasFly;
            if (k >= 1.0f) {
                for (int c = 0; c < d.count; ++c) arrived_.push_back(d.tool);   // a stack arrives whole
                d = Item{};
            }
            continue;
        }

        if (d.flying) {
            float left = h;
            TerrainMemo tm;
            while (left > 0.0f && d.flying) {
                const float s = minf(left, 0.005f);
                left -= s;
                const float nvy = d.vel.y + kTossG * s;
                const Vec3 step(d.vel.x * s, (d.vel.y + nvy) * 0.5f * s, d.vel.z * s);
                Vec3 next = d.pos + step;
                d.vel.y = nvy;
                // ...AND A WALL STOPS IT (WallF -- a cave's rock): across no further, and no higher
                if (wallAt && wallAt(next.x, next.y, next.z) && !wallAt(d.pos.x, d.pos.y, d.pos.z)) {
                    d.vel.x = d.vel.z = 0.0f;
                    next.x = d.pos.x, next.z = d.pos.z;
                    if (d.vel.y > 0.0f && wallAt(next.x, next.y, next.z)) d.vel.y = 0.0f, next.y = d.pos.y;
                }

                // -- THE ARC ENDS AT THE HOVER LINE, NOT AT THE GROUND ---
                //
                // This is the JS engine's own terminator, verbatim in
                // shape: `T > 0.12 && py <= hmap[...] + 9.0`. It stops the
                // flight where the hover BEGINS, which is what makes the
                // landing invisible -- the last point of the arc and the
                // first point of the hover are the same point.
                //
                // The first cut of this stopped when the item's CENTRE
                // entered the world instead, and both halves of that were
                // wrong to watch: a 90 cm axe was half underground before
                // anything registered as a landing, and then it snapped up
                // to the hover. Clipped, then teleported, which is exactly
                // what it looked like.
                //
                // THE 0.12 s IS THAT ENGINE'S TOO, and it earns its place:
                // the item leaves the hand at chest height, and on ground
                // that rises in front of you that is already below the
                // hover line -- so without it a throw uphill lands on the
                // frame it was thrown.
                // THE FLOOR THIS ITEM WAS GIVEN, if it was given one --
                // see Item::floorY. A steak dropped over a lake lands on
                // the LAKE; everything else asks the terrain, as it always
                // has. MAX of the two rather than a replacement, so a floor
                // handed to a drop that then drifts over the bank still
                // comes to rest on the bank rather than inside it.
                // THE LEVEL'S FLOOR WHEN THERE IS ONE -- see FloorF. It
                // takes the item's own y because a map has floors above
                // floors and the one that matters is the one under THIS
                // item, not the top of the column.
                const float gt = floorAt ? floorAt(next.x, next.y, next.z)
                                : w.terrain ? w.terrain->heightM(next.x, next.z, tm)
                                            : next.y;
                float g = d.floorY > -1e8f ? maxf(gt, d.floorY) : gt;
                // ...AND WHAT STANDS ON IT (user 2026-11-02: "when dropping the axe on the cabins floor, it goes
                // through it"): the walk's own standable solids -- a cabin, a boulder -- each the highest voxel top AT
                // OR BELOW the item, as the body stands (solidColumnTopBelow: a room's floor, not its roof)
                for (int k = 0; k < w.solidCount && w.solids; ++k) {
                    const Solid &sol = w.solids[k];
                    if (sol.toolOnly || !sol.standable) continue;
                    float y = 0.0f;
                    if (solidColumnTopBelow(sol, next.x, next.z, next.y, VOXEL_M, &y) && y > g) g = y;
                }
                // The hover LINE is still what stops the arc -- see the
                // note above -- but where it comes to rest is subject to
                // the same floor as everything below, so a big item does
                // not spend its first frame lower than it will ever be
                // again.
                if (d.age > 0.12f && next.y <= g + kDropHoverM) {
                    d.pos.x = next.x;
                    d.pos.z = next.z;
                    d.groundY = g;
                    d.pos.y = maxf(g + kDropHoverM,
                                   g + 0.5f * float(d.sy) * VOXEL_M + kDropFloorM);
                    d.flying = false;
                    d.rest = 0.0f;
                    break;
                }
                d.pos = next;
                if (d.pos.y < -50.0f || d.age > 8.0f) {
                    d = Item{};
                    break;
                }
            }
        } else {
            d.rest += h;
            // HOVERS, THEN SETTLES -- dropAnchor, line for line. Thirty
            // seconds floating and turning, then an ease down to a dead
            // stop, so a wood left alone does not end up full of things
            // bobbing for ever.
            //
            // THE POSITION IS COMPUTED, NOT INTEGRATED, once it has landed.
            // That is what keeps it off the ground rather than in it, and
            // it also means the pickup test below measures against where
            // the item actually is.
            const float e = 1.0f - settle(d);  // 0 while hovering, 1 once settled
            const float half = 0.5f * float(d.sy) * VOXEL_M;
            // THE BOB RAMPS IN over its first second. It is a sine with a
            // per-item phase, so at the instant of landing it is somewhere
            // between plus and minus 13 cm -- and applied cold that is a
            // step in the one place this code exists to keep smooth. The
            // ramp costs nothing and the phases stay spread, so eight
            // dropped tools still do not pulse as one.
            const float bob = sinf(d.rest * kDropBobHz * TWO_PI + d.phase) * kDropBobM *
                              minf(1.0f, d.rest);
            // The ease still runs from the hover to the resting extent; the
            // resting extent is just three voxels higher than the ground
            // now. The clamp is what makes it a MINIMUM rather than merely
            // an endpoint -- it catches the trough of the bob, and it
            // catches an item tall enough that its hover was already lower
            // than its floor, which then simply hangs at the floor.
            const float low = d.groundY + half + kDropFloorM;
            const float air = d.groundY + kDropHoverM;
            d.pos.y = maxf(low, air + (low - air) * e + bob * (1.0f - e));
            // ...RISING TO IT, when it was lifted out of the ground (liftOut): eased from where it stood
            if (d.riseT >= 0.0f) {
                d.riseT += h;
                const float k = minf(1.0f, d.riseT / kDropRiseSec);
                const float s = k * k * (3.0f - 2.0f * k);
                d.pos.y = d.riseFrom.y + (d.pos.y - d.riseFrom.y) * s;
                if (k >= 1.0f) d.riseT = -1.0f;
            }
            const float was = d.spin;
            d.spin += kDropSpin * h * settle(d);
            d.dspin = d.spin - was;
        }
        if (!d.live) continue;

        // -- AND WALKING OVER IT TAKES IT BACK, HANDS FULL OR NOT --------
        //
        // This asked for an empty hand at first, and that is not what the
        // JS engine does: its autoPickup asks whether there is anywhere for
        // the drop TO GO -- a free slot, or a stack with room -- not whether
        // you happen to be holding something. A tool's slot in this kit
        // always exists, so there is always somewhere for it to go, and
        // demanding an empty hand made a dropped pick unrecoverable while
        // an axe was in the hand.
        //
        // HeldItem::give only CHANGES what is in the hand when the hand is
        // empty, so walking over a pick while swinging an axe puts the pick
        // back in the kit without swapping the axe out.
        // -- AS MANY AT ONCE AS ARE IN REACH (user 2026-09-14: "have it
        //    where the player can absorb multiple object at once, instead
        //    of one at a time in a line") ------------------------------
        //
        // THIS WAS `got < 0 && !anyTaken()`, and both halves were v1's:
        // "one flight at a time -- startGrab would clobber the item already
        // in the air". Over there that is a real constraint, because
        // grabAnim is ONE record -- a second grab would overwrite the
        // first. Here every drop carries its own `taken`, `fly` and `from`,
        // so nothing is shared and nothing can be clobbered; the rule came
        // across with the code rather than with a reason.
        //
        // v1'S OWN NOTE PREDICTED THIS COMPLAINT AND NAMED THE FIX: "only
        // ONE grab may be in the air at a time ... so a PILE of items
        // drains at one per flight and the wait compounds. If that ever
        // becomes the complaint, the fix is to allow concurrent grabs
        // rather than to shorten the flight again."
        //
        // `got < 0` HAD TO GO WITH IT AND WAS THE HARDER HALF: update
        // returned ONE tool index, so even with concurrent flights only one
        // arrival per frame could be reported and the rest would be
        // absorbed into nothing. See arrivedThisTick.
        if (d.age > kPickupArmSec && d.riseT < 0.0f) {   // (a lifted one, once it has risen)
            // -- THE REACH IS THE WHOLE BODY, NOT THE SOLES OF THE FEET --
            //
            // (user 2026-09-18: "I cant pick up steak when its floating in
            // the water and im swimming.")
            //
            // AND IT WAS ARITHMETIC, NOT A GATE. `player` is the feet, and
            // measuring a 1.6 m sphere from there is fine for a drop lying
            // on the ground beside them. A swimmer is a body hanging from
            // the surface, and the one thing that is NOT near the surface
            // is their feet:
            //
            //   the steak floats at   surface + kDropHoverM  = +0.90 m
            //   a treading swimmer's eye rides at
            //                         surface + swimRise +- swimBob
            //   ...so the feet sit at surface - 0.90 -+ 0.65
            //
            // which puts 1.15 m to 2.45 m between the feet and the meat
            // depending on where in the bob you happen to be. Against
            // kPickupM = 1.6 that is reachable only near the top of the
            // cycle, and only if you are within 1.11 m horizontally --
            // at the bottom of the bob it is out of reach at any distance.
            // It reads as "you cannot pick it up", because mostly you
            // cannot, and the times you can look like luck.
            //
            // A CAPSULE, WHICH IS WHAT A BODY IS. The nearest point on the
            // segment from the feet to the eye, so an item beside ANY part
            // of you is in reach. On land this can only help -- the feet
            // are still one end of it -- and it is the more honest model
            // anyway: a drop hovering at 0.9 m used to be measured from the
            // soles, costing 0.9 m of the 1.6 m budget before any
            // horizontal distance was counted at all.
            //
            // TO THE EYE AND NOT TO THE CHEST, even though the chest is
            // where the item flies to. Reaching for a thing and pulling it
            // to your chest are different distances; a swimmer's chest bobs
            // to 0.75 m under the surface, which still leaves 1.65 m to a
            // steak floating on it -- the same bug, one decimetre smaller.
            const float loY = minf(player.y, eye.y), hiY = maxf(player.y, eye.y);
            const Vec3 o = d.pos - Vec3(player.x, minf(hiY, maxf(loY, d.pos.y)), player.z);
            const bool inReach = lengthSq(o) < kPickupM * kPickupM;
            if (d.leaveFirst && (!inReach || d.age > kTossArmSec)) d.leaveFirst = false;   // walked away, or 1 s: armed
            if (inReach && !d.leaveFirst) {
                d.taken = true;
                d.fly = 0.0f;
                d.from = d.pos;
                // IT IS LEVITATING BY CONSTRUCTION. That engine gates the
                // sound on `lev` because it can also grab a rock out of a
                // wall or a worm out of the dirt, and neither of those is
                // an item hovering off the ground. Everything in THIS list
                // hovers -- see kDropFloorM -- so the gate is the list.
                snatched_ = true;
            }
        }
    }
    return int(arrived_.size());
}

void Drops::publish(World &world) const {
    for (int i = 0; i < kDropSlots; ++i) {
        const Item &d = items_[size_t(i)];
        if (!d.live || d.model < 0) {
            world.setDropInstance(i, 0, nullptr, 0.0f, 0.0f, 0.0f, false);
            continue;
        }
        const float c = cosf(d.spin), s = sinf(d.spin);
        const float v = VOXEL_M;
        const float m[9] = {c * v, 0.0f, s * v, 0.0f, v, 0.0f, -s * v, 0.0f, c * v};
        // The mesh runs from its own corner, so the translation is the
        // centre less the model's half-box carried through the turn. The
        // hover is already in `pos` -- see the settle in update().
        // THE CENTRE IS IN MODEL VOXELS, NOT METRES, and that is the whole
        // of the wide circular sweep this used to make. `m` already
        // carries VOXEL_M as its scale, so multiplying the half-box by it
        // here applied the scale TWICE: the offset came out ten times too
        // long and the item orbited a point a metre away instead of
        // turning on the spot. The matrix takes model units in and gives
        // metres out -- that is what it is for.
        const float cx = 0.5f * float(d.sx), cy = 0.5f * float(d.sy),
                    cz = 0.5f * float(d.sz);
        const float ox = m[0] * cx + m[1] * cy + m[2] * cz;
        const float oy = m[3] * cx + m[4] * cy + m[5] * cz;
        const float oz = m[6] * cx + m[7] * cy + m[8] * cz;
        // How far it travelled to get here is not passed and never was
        // computed here: World::place differences the transform. See the
        // note over it -- a tossed tool arcs, and then it hovers and turns,
        // and this used to hand the tracer nothing at all.
        const float spin[4] = {d.pos.x, d.pos.y, d.pos.z, d.dspin};
        world.setDropInstance(i, d.model, m, d.pos.x - ox, d.pos.y - oy, d.pos.z - oz, true,
                              spin);
    }
    world.flushDropInstances();
}

}  // namespace v2
