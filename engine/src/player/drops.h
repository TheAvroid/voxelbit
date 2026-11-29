// ---------------------------------------------------------------------------
// drops.h -- what leaves your hand when you press Q.
//
// Ported from the JS engine's dropHeld (src/sim/hands.js) and the drop life
// that follows it: the same toss profile, the same eight slots, the same hover
// and spin, and the same walk-over pickup (its autoPickup, in ui/audio.js).
//
// IT IS THE ARROW'S MACHINERY WITH A DIFFERENT VERB. render/arrows.h already
// carries a fixed pool of instances, a ballistic integration against streamed
// terrain and a landing test, and this is the same three things -- so the
// numbers below are the only part that is new. Where they overlap they agree:
// TOSS_G is the gravity a shaft already falls under.
//
// ---------------------------------------------------------------------------
// IT LEAVES FROM THE HAND, NOT FROM THE EYE
//
// The JS engine's note on the line is "launch from the held item's true world
// spot ... it FLIES out of the hand", and that is the whole difference between
// a drop and a spawn. v2 knows exactly where the hand is -- HeldXform::cam is
// the pose after the swing, the bob and the sway -- so the toss starts at the
// item's own world centre and the object you were holding is the object that
// flies. Nothing appears and nothing vanishes.
//
// ---------------------------------------------------------------------------
// AND IT IS THE SAME SIZE ON THE GROUND AS IT WAS IN THE HAND
//
// Which is true now and was not before: a held voxel is a world voxel (see the
// note over HeldPose), so a dropped axe is the 90 cm axe you were carrying
// rather than a 10 cm model of one. The instance transform is a free turn about
// Y times VOXEL_M -- orthonormal times a uniform scale, which is exactly what
// KIND_FLYER exists to normalise, so a drop is shaded through the same path a
// butterfly is.
// ---------------------------------------------------------------------------
#pragma once

#include <array>        // Drops::dropAs_
#include <functional>   // Drops::FloorF
#include "core/vecmath.h"
#include "world/world.h"
#include "player/collide.h"
#include "world/voxelworld.h"
#include "player/player.h"

#include <cmath>
#include <string>
#include <vector>

namespace v2 {

// -- the toss, from hands.js ------------------------------------------------
// That engine counts in voxels a second; these are metres, which is the same
// numbers over ten. TOSS_G is the gravity render/arrows.h already falls under
// and is named there as the same constant.
inline constexpr float kTossSpeed = 5.5f;  // TOSS_V 55 -- along the view
inline constexpr float kTossUp = 1.8f;     // TOSS_UP 18 -- the up-kick over it
inline constexpr float kTossG = -kGravity; // the one rule (was TOSS_G -17) -- core/physrules.h

// -- ...AND THE SPILL, WHICH IS NOT A THROW --------------------------------
//
// What comes out of a broken plant has not been thrown by anybody: it should
// hop out of where the plant was and land beside it, not sail five metres down
// your eyeline. Same integration, same landing, a tenth of the speed and most
// of that upward -- so two items leaving the same tuft separate enough to read
// as two things and stay within reach of the swing that freed them.
inline constexpr float kSpillSpeed = 0.9f;
inline constexpr float kSpillUp = 2.2f;

// EIGHT, and that is the user's own number over there: "have the max number of
// floating hand held items on the field 8 instead of 4" (2026-08-20). The
// oldest is retired when a ninth is thrown, which is what that engine's
// drops.shift() does.
inline constexpr int kDropSlots = 8;

// How long a landed item hovers before it settles, and how long the settling
// takes -- DROP_REST_MS and DROP_REST_EASE.
inline constexpr float kDropRestSec = 30.0f;
inline constexpr float kDropEaseSec = 1.0f;
// It turns while it hovers. Slow enough to read as an object on display rather
// than a pickup spinning in an arcade.
inline constexpr float kDropSpin = 1.2f;  // radians a second

// HOW HIGH IT FLOATS, and this is the number that was missing. The JS engine's
// dropAnchor holds a dropped item 9.0 VOXELS above the ground with a 1.3-voxel
// bob under it, then eases to the item's own resting extent when the hover time
// is up. Without it the toss simply stopped where the arc met the world -- and
// since `pos` is the item's CENTRE, "met the world" put half an axe underground.
inline constexpr float kDropHoverM = 0.9f;  // dropAnchor's 9.0
inline constexpr float kDropBobM = 0.13f;   // ...and its 1.3

// AND IT NEVER COMES DOWN THE WHOLE WAY (user 2026-09-07): three voxels of air
// under a dropped item, always, whatever else the hover is doing.
//
// It is a floor under the UNDERSIDE, not a height for the centre, and the
// difference is the whole point. `pos` is the centre, so a rule written as a
// centre height means a tall item floats less than a short one -- and the two
// places this bites were both real. The settle below eased to `half`, which
// puts the underside exactly ON the ground, so every drop lay down flat after
// thirty seconds. And the hover itself is a centre height of 9 voxels, so an
// item 18 voxels tall hovered with its base already at ground level and the
// 1.3-voxel bob then took it under.
//
// Written as a gap, both go away at once and the item's size stops mattering.
inline constexpr float kDropFloorM = 0.3f;  // three 10 cm voxels
inline constexpr float kDropBobHz = 0.32f;  // sin(t * 0.002 ms) = 0.32 Hz

// AUTO_PICK_R 16, in metres -- DOUBLED. Walk this close with a free hand and it
// comes back to you -- the same rule that engine has, and the reason a drop is
// not a way to lose your axe permanently.
//
// (user 2026-09-23: "double the range of the players absorption of chunks or
//  any levitating object. basically anything that can be absorbed by the
//  player, double the absorption distance.") 1.6 -> 3.2, with kArrowAbsorbM and
// kFellLootReachM doubled beside it in world/world.h.
inline constexpr float kPickupM = 3.2f;
// ...but not the instant it leaves your hand. A throw that could be walked into
// on the frame it was thrown would be a Q that does nothing.
inline constexpr float kDropRiseSec = 0.8f;    // a lifted-out drop's rise to its hover (Drops::liftOut)
inline constexpr float kPickupArmSec = 0.5f;   // (was 0.6 -- user 2026-10-19: "make it .5 second")
// -- ...AND A THROW HAS TO BE WALKED AWAY FROM BEFORE IT COMES BACK ----------
//
// THE DOUBLING BROKE THE ARM ABOVE, and by arithmetic: a Q toss (kTossSpeed
// 5.5 along the view, kTossUp 1.8 over it, kTossG -17, from hand height) lands
// about 2.7 m out, which was well outside 1.6 m and is well INSIDE 3.2. Armed
// after 0.6 s with you still standing there, every dropped tool would fly
// straight back -- the Q-that-does-nothing the arm exists to prevent, only
// 0.6 s late. So an item YOU threw (Item::leaveFirst, set by toss and cleared
// by spill) arms only once you have been out of reach of it; walk back and it
// comes to you, stand still and it stays down. A steak, a seed or a fruit that
// the world spills beside you is not a throw and is collected as before.
// ...AND ONE SECOND IS ENOUGH (user 2026-10-19: "let the player pick up the item after one second after dropping it.
// the current delay is too long"): a throw arms kTossArmSec after it leaves the hand even if you never walked away
inline constexpr float kTossArmSec = 0.5f;   // (then 2026-10-19: "make it .5 second until it can be picked up")

// -- AND IT FLIES TO YOU RATHER THAN VANISHING (user 2026-09-07) ------------
//
// "have the object float towards the player like the player is absorbing it."
// Walking into range used to delete the drop and grant the tool on the same
// frame, so a pickup was a thing that had already happened by the time you
// could see it. The JS engine never did that: autoPickup hands the item to
// startGrab, which flies it in over GRAB_MS, and a chunk knocked off a rock
// takes the same trip on sim/solver.js's absorb curve.
//
// This is that curve, and the numbers are all its:
//
//   * GRAB_MS 360, the flight for a DROPPED item. (A chunk's own absorbFly is
//     672 -- longer, because it sets off from wherever it was knocked to.)
//   * smoothstep on the way, "leaves the ground gently, arrives fast".
//   * absorbY -12 voxels, so it converges BELOW the eye -- at the chest, not
//     in your face. The engine over there retuned this twice and landed here.
//   * a 3-voxel arc, sin(e * pi), "slight arc so it lifts rather than slides".
//   * full size the whole way. That engine's note is worth keeping: it used to
//     shrink to a tenth on the way in, "which read as the chunk evaporating
//     rather than being picked up".
inline constexpr float kGrabSec = 0.36f;      // GRAB_MS
inline constexpr float kAbsorbEyeM = -1.2f;   // absorbY, -12 voxels off the eye
inline constexpr float kAbsorbArcM = 0.3f;    // ...and its 3-voxel lift
inline constexpr float kAbsorbSpin = 6.0f;    // omega, rad/s -- it tumbles on the way in

// ---------------------------------------------------------------------------
class Drops {
  public:
    struct Item {
        bool live = false;
        int tool = -1;    // which entry of the kit this was
        // HOW MANY IT IS (user 2026-09-28: "have the bear, deer, camel, all
        // drop 2 raw steak. have the in game x2 stack number hovering with the
        // levitating steak"). One model on the ground, `count` into the kit
        // when it arrives -- and the x2 above it, see App::setDropBadges.
        int count = 1;
        int model = -1;   // ...and the model that draws it
        int sx = 0, sy = 0, sz = 0;
        Vec3 pos{0, 0, 0};
        Vec3 vel{0, 0, 0};
        float spin = 0.0f;   // its turn about Y
        float phase = 0.0f;  // ...and where its bob starts, so eight do not pulse as one
        float age = 0.0f;
        bool flying = true;
        float rest = 0.0f;     // seconds since it landed
        float groundY = 0.0f;  // the terrain under where it landed
        // LIFTED OUT OF THE GROUND (liftOut): seconds into its rise (-1: not rising) and where it rose from
        float riseT = -1.0f;
        Vec3 riseFrom{0, 0, 0};
        // -- ...OR THE SURFACE IT WAS TOLD TO LAND ON INSTEAD ---------------
        //
        // (user 2026-09-15: "when killing a fish have the raw steak float above
        // the water", then again: "have the steak appear above the water
        // floating, not in it".)
        //
        // THE FIRST FIX MOVED THE WRONG END OF THE FLIGHT. dropMeatAt lifted
        // the START of the arc to the waterline, and the arc then flew on and
        // terminated where it always had -- at `terrain->heightM`, which under
        // a lake is the SEABED. So the steak was released at the surface and
        // fell straight through it to the bottom, which is the same place it
        // ended up before and for the same reason: the hover is measured from
        // the ground, and nothing in this file had ever heard of water.
        //
        // -1e9 means "ask the terrain", which is every other drop in the game.
        float floorY = -1e9f;
        // -- being absorbed --------------------------------------------------
        // `from` is captured ONCE, at the instant the flight is armed, and the
        // curve is evaluated against it rather than integrated. That is the
        // same choice the hover makes for the same reason: a computed position
        // cannot drift, and the arrival lands exactly on the target however
        // ragged the frame times were on the way.
        bool taken = false;
        float fly = 0.0f;
        Vec3 from{0, 0, 0};
        // How far it turned since the last frame -- what the motion vector
        // needs, which is not the same as how fast it is turning.
        float dspin = 0.0f;
        bool leaveFirst = false;   // a throw of yours -- see kPickupM
    };

    // -----------------------------------------------------------------------
    // Throw one. `from` is the held item's own world centre, `dir` the view.
    //
    // The oldest slot is taken when all eight are busy, which is the pool
    // behaving as a pool rather than refusing the drop -- and is that engine's
    // drops.shift() by another name.
    // -----------------------------------------------------------------------
    // Returns the slot it went into, or -1 -- see spill(), which relaunches it.
    int toss(int tool, int model, int sx, int sy, int sz, const Vec3 &from, const Vec3 &dir);
    // A TOOL THAT LIES DIFFERENTLY ON THE GROUND THAN IN THE HAND (user 2026-10-17: "adjust the levitating bread on the
    // terrain to match the orientation of the bread in the e menu"): every toss of `tool` floats `model` instead of the
    // hand's -- one call at load, and every door an item leaves by (Q, the death spill, a harvest) follows it
    void setDropModel(int tool, int model, int sx, int sy, int sz) {
        if (tool < 0) return;
        if (dropAs_.size() <= size_t(tool)) dropAs_.resize(size_t(tool) + 1, {-1, 0, 0, 0});
        dropAs_[size_t(tool)] = {model, sx, sy, sz};
    }
    std::vector<std::array<int, 4>> dropAs_;

    // -----------------------------------------------------------------------
    // ...AND ONE THAT FALLS OUT OF SOMETHING RATHER THAN OUT OF YOUR HAND.
    //
    // `at` is where the thing that broke was standing and `spread` is a bearing
    // -- the caller gives each item of a set a different one, so a plant that
    // pays out two does not stack them in the same spot. Everything after the
    // launch is toss()'s: the same arc, the same landing, the same hover, the
    // same walk-over pickup.
    // -----------------------------------------------------------------------
    // `floorY` is what the item comes to rest ON, for the one caller that knows
    // better than the terrain does -- a steak dropped over a lake. Left alone
    // it is the ground, which is every other spill in the game. See
    // Item::floorY for what went wrong when only the launch height was moved.
    void spill(int tool, int model, int sx, int sy, int sz, const Vec3 &at, float bearing,
               float floorY = -1e9f, int count = 1) {
        const Vec3 out(sinf(bearing), 0.0f, cosf(bearing));
        const int slot = toss(tool, model, sx, sy, sz, at, out);
        if (slot < 0) return;
        // toss() left along the view at a throwing speed; this is the same
        // launch at a spill's. Rewriting the velocity of the slot it USED --
        // rather than hunting for the youngest item, which is two items on any
        // frame a plant pays out twice -- keeps one arc in this file.
        Item &d = items_[size_t(slot)];
        d.vel = out * kSpillSpeed;
        d.vel.y = kSpillUp;
        d.floorY = floorY;   // toss() reset it; set it after, not before
        d.leaveFirst = false;   // the world spilled it; nobody threw it
        d.count = count < 1 ? 1 : count;
    }

    // -----------------------------------------------------------------------
    // STRAIGHT INTO THE FLIGHT, WITH NO ARC AND NO LANDING.
    //
    // (user 2026-09-17: "when picking up a orange/apple, have the item smoothly
    //  go to the players hand position".)
    //
    // A PICKED FRUIT WAS TELEPORTING. pickFruit called give() and select(), so
    // the apple stopped being on the branch and started being in the hand
    // between one frame and the next, with nothing in between.
    //
    // THE FLIGHT ALREADY EXISTS and is the one every other pickup uses: walk
    // over a dropped axe and it lifts off the ground and converges on your
    // chest over kGrabSec on the absorb curve. All a picked fruit needs is to
    // start in that state instead of arriving at it -- so this is spill()
    // without the arc: the item is created AT the branch and armed as taken on
    // the same frame.
    //
    // IT PAYS OUT THROUGH THE SAME DOOR. arrivedThisTick reports it when it
    // lands, the caller gives the kit slot there, and the pickup sound plays
    // with it -- so there is one place where a thing becomes yours rather than
    // two that can disagree.
    // -----------------------------------------------------------------------
    // ...AND ONE THAT POPS STRAIGHT UP OUT OF SOMETHING AND HOVERS OVER IT (user 2026-10-15: the cooked steak "levitate
    // over the fire just like a dropped item"): no sideways hop, its hover over `floorY` (the fire's), not the ground
    void popUp(int tool, int model, int sx, int sy, int sz, const Vec3 &at, float floorY) {
        const int slot = toss(tool, model, sx, sy, sz, at, Vec3(0.0f, 1.0f, 0.0f));
        if (slot < 0) return;
        Item &d = items_[size_t(slot)];
        d.vel = Vec3(0.0f, 1.6f, 0.0f);
        d.floorY = floorY;
        d.leaveFirst = false;
        d.count = 1;
    }

    // ...AND ONE LIFTED OUT OF THE GROUND (user 2026-10-21: "I just want the carrot to levitate above the ground when the
    // person left clicks it. then the player can pick it up (absorb it)"): from where it stood, eased straight up over
    // kDropRiseSec onto its hover over `groundY` -- no toss, no fall, no snap -- and from there an ordinary floating drop,
    // absorbed when you come within kPickupM (not before it has risen)
    void liftOut(int tool, int model, int sx, int sy, int sz, const Vec3 &at, float groundY) {
        const int slot = toss(tool, model, sx, sy, sz, at, Vec3(0.0f, 1.0f, 0.0f));
        if (slot < 0) return;
        Item &d = items_[size_t(slot)];
        d.pos = at;
        d.vel = Vec3(0.0f, 0.0f, 0.0f);
        d.flying = false;
        d.rest = 0.0f;
        d.groundY = d.floorY = groundY;
        d.leaveFirst = false;
        d.count = 1;
        d.riseT = 0.0f;
        d.riseFrom = at;
    }

    bool grabFrom(int tool, int model, int sx, int sy, int sz, const Vec3 &at) {
        const int slot = toss(tool, model, sx, sy, sz, at, Vec3(0.0f, 1.0f, 0.0f));
        if (slot < 0) return false;
        Item &d = items_[size_t(slot)];
        d.vel = Vec3(0.0f, 0.0f, 0.0f);
        d.flying = false;
        d.taken = true;
        d.fly = 0.0f;
        d.from = at;
        d.pos = at;
        return true;
    }

    // ...and where the newest live drop is, for --kill-test. The one thing a
    // test cannot see from outside: whether the steak came to rest ON the lake
    // or at the bottom of it. See Item::floorY.
    bool newestDrop(Vec3 *at, bool *flying) const {
        int best = -1;
        float young = 1e9f;
        for (int i = 0; i < kDropSlots; ++i) {
            const Item &d = items_[size_t(i)];
            if (!d.live || d.age > young) continue;
            young = d.age;
            best = i;
        }
        if (best < 0) return false;
        *at = items_[size_t(best)].pos;
        *flying = items_[size_t(best)].flying;
        return true;
    }

    // -----------------------------------------------------------------------
    // One tick. Returns the tool index of anything picked up this frame, or -1.
    //
    // The flight is integrated at the arrows' own 5 ms for the arrows' own
    // reason: this world streams, so an arc solved up front would be deciding
    // where a thrown axe lands against terrain nobody has generated. The JS
    // engine marches the whole arc at the throw because it can -- its world is
    // one resident array.
    // -----------------------------------------------------------------------
    // `handFree` is gone deliberately -- see the pickup below.
    // True on the frame an item left the ground for the player, which is NOT
    // the frame it arrives -- see ToolSounds::pickedUp for why the difference
    // matters. Cleared at the top of every update.
    bool snatchedNow() const { return snatched_; }

    // -----------------------------------------------------------------------
    // ...AND WHAT ARRIVED THIS TICK, WHICH IS A LIST AND NOT A NUMBER.
    //
    // Returns how many, and arrivedThisTick() is what they were. It used to
    // return a single tool index because only one item could ever be in flight
    // -- see the gate below -- so "the one that landed" was a complete answer.
    // With several converging it is not, and the failure mode of keeping the
    // int would have been silent: the second and third items of a pile would
    // vanish out of the world without ever reaching the kit.
    //
    // CLEARED AT THE TOP, the same idiom snatchedNow uses for the other end of
    // the flight.
    // -----------------------------------------------------------------------
    // WHAT IS UNDER A FALLING ITEM, when the terrain is not the answer.
    //
    // (user 2026-09-17: "when pressing q on the nuketown map, the item goes
    //  right through the map".)
    //
    // A DROP IS AN ARC AND A GROUND TEST, not a physics body -- which is why
    // it is cheap and why it fell through. The test asked
    // `w.terrain->heightM`, and in the level the terrain is the WOOD's, six
    // hundred metres below the floor you are standing on. Debris does not have
    // this problem because a debris body is a real actor and buildWindow puts
    // the level in its collider; a drop has no collider at all.
    //
    // A FUNCTION RATHER THAN A SECOND WORLD POINTER, because the level is not
    // a VoxelTerrain and never will be -- it is a voxel grid in its own sky.
    // The caller knows which place it is in; this only needs a floor. Null is
    // the ordinary case and means "ask the terrain", which is what every wood
    // caller wants.
    using FloorF = std::function<float(float, float, float)>;

    // ...AND A WALL (user 2026-10-27, a cave's rock: an item tossed at it flew through into the passage under it): true
    // where a LOCAL point is solid. A toss whose next step goes in stops going across there and falls; rising into it, it
    // stops rising. Null: nothing stands in the way (the wood's toss flies over the terrain)
    using WallF = std::function<bool(float, float, float)>;

    int update(float dt, const WalkWorld &w, const Vec3 &player, const Vec3 &eye,
               const FloorF &floorAt = nullptr, const WallF &wallAt = nullptr);

    // The tools that reached the chest this tick, in the order they landed.
    // Empty on almost every frame; never more than kDropSlots long.
    const std::vector<int> &arrivedThisTick() const { return arrived_; }

    // Every drop on the ground that is MORE THAN ONE: where its middle is, its
    // half height, and how many. For the x-number above it.
    template <typename F>
    void forEachStack(F f) const {
        for (const Item &d : items_)
            if (d.live && !d.taken && d.count > 1) f(d.pos, 0.5f * float(d.sy) * VOXEL_M, d.count);
    }

    // -----------------------------------------------------------------------
    // Every slot onto the pipeline, empty ones included -- the band is a fixed
    // size and a slot just vacated has to be told it is empty.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // EVERY DROP OFF THE FIELD.
    //
    // For --kill-test, which asks "did this kill leave a steak" as a DELTA on
    // the live count -- and there are eight slots (v1's own cap), so after the
    // eighth carcass the ninth steak REPLACES one and the delta is zero. Two
    // fish were reported as leaving nothing while the engine's own log beside
    // them said they had left a steak, which is a test measuring the pool
    // rather than the kill.
    //
    // publish() writes every slot including the dead ones, so nothing else has
    // to be told: the instances go dark on the next frame.
    // -----------------------------------------------------------------------
    void clearAll() {
        for (Item &d : items_) d = Item{};
    }

    void publish(World &world) const;

    // WHAT IT ACTUALLY CLEARS, so that the floor can be checked rather than
    // argued about. The underside is `pos.y - half` BY CONSTRUCTION -- publish()
    // subtracts exactly that to turn a centre into the corner a voxel mesh
    // wants -- so this is the one number the three-voxel rule is about, and it
    // is read from the same place the renderer reads.
    bool clearance(int i, float *outM) const {
        if (i < 0 || i >= kDropSlots) return false;
        const Item &d = items_[size_t(i)];
        if (!d.live) return false;
        *outM = d.pos.y - 0.5f * float(d.sy) * VOXEL_M - d.groundY;
        return true;
    }
    // ...and where it is, for the same report -- see --drop-frame.
    bool position(int i, Vec3 *out) const {
        if (i < 0 || i >= kDropSlots || !items_[size_t(i)].live) return false;
        *out = items_[size_t(i)].pos;
        return true;
    }

    // IS ANYTHING IN FLIGHT. No longer a gate on starting one -- see the note
    // there -- and kept because it is still the honest answer to "is an absorb
    // happening", which is what a test or a HUD would ask.
    bool anyTaken() const {
        for (const Item &d : items_)
            if (d.live && d.taken) return true;
        return false;
    }

    int count() const {
        int n = 0;
        for (const Item &d : items_)
            if (d.live) ++n;
        return n;
    }

  private:
    // 1 while it hovers, easing to 0 over the last second of its rest -- so the
    // turn and the bob stop together rather than one of them stopping first.
    static float settle(const Item &d) {
        if (d.flying) return 1.0f;
        // ...NO MORE SETTLING (user 2026-11-29: "after some time. the items that were dropped, stop levitating and turn
        // still. fix this"): a drop hovers and turns until it is taken or its minute is up (Drops::update); the 30 s
        // settle is kept behind kDropsSettle
        constexpr bool kDropsSettle = false;
        if (!kDropsSettle) return 1.0f;
        const float over = d.rest - kDropRestSec;
        if (over <= 0.0f) return 1.0f;
        return maxf(0.0f, 1.0f - over / kDropEaseSec);
    }

    std::vector<Item> items_ = std::vector<Item>(size_t(kDropSlots));
    bool snatched_ = false;  // one frame, at the snatch -- see snatchedNow
    // One frame, at the ARRIVAL -- see arrivedThisTick. Reserved once so a
    // frame that absorbs a pile does not allocate in the middle of the tick.
    std::vector<int> arrived_;
};

}  // namespace v2
