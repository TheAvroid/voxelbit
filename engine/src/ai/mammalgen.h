// ---------------------------------------------------------------------------
// mammalgen.h -- THE PINE WOOD'S DEER AND THE BLACK BEAR, GROWN FROM CODE,
// EACH WITH A REPERTOIRE RATHER THAN A WALK.
//
// (user 2026-09-28: "procedurally generate me a deer in the pine forest. also
//  procedurally generate me a bear in the pine forest. make sure the heights
//  are correct and that it is animated correctly. give it different animation
//  cycles like standing, walking, running, drinking water, eating grass, etc.
//  make the life dynamic." ... "put the bear inside the oak forest as well.")
//
// MEASURED (Wikipedia, fetched 2026-09-28):
//   MULE DEER (Odocoileus hemionus, the Sierra's deer): 0.80-1.06 m at the
//     shoulder, 1.2-2.1 m nose to tail. The buck here is 1.00 m at the
//     withers and 1.85 m long, head carried ~1.45 m, ears to ~1.55 m, the
//     antlers to ~1.95 m; the doe is the same animal at 0.90. What makes it a
//     MULE deer and not a whitetail: the huge mule ears, the white rump patch,
//     the short white rope tail with a BLACK TIP, the dark forehead over a pale
//     muzzle, and the buck's antlers FORKING TWICE (a fork on a fork) instead
//     of tines rising off one beam. And it flees by STOTTING -- all four feet
//     leave the ground together, a stiff-legged bounce -- which is the run.
//   AMERICAN BLACK BEAR (Ursus americanus): 0.63-1.04 m at the shoulder, 1.2-
//     1.9 m head and body. This one is 0.88 m at the shoulder and 1.65 m long,
//     ~1.9 m reared up. What makes it a black bear and not a grizzly: NO
//     shoulder hump (the rump is as high as the shoulders), a straight face
//     with a tan muzzle, tall ears. It is PLANTIGRADE behind -- the heel is on
//     the ground -- so the hind knee points forward and the foot is long.
//
// HOW IT IS MADE: the camel's method (ai/camelgen.h), generalised. A POSE is a
// body transform (pitch about a pivot, a translation), four foot targets, and a
// head placed relative to the neck with its own pitch and yaw. The pose is
// drawn as a signed-distance field -- chest, barrel, rump, thighs, neck, skull,
// snout, ears, legs as two-bone IK chains to their feet -- joined with a smooth
// minimum, then each voxel coloured by the part that owns it. Thin parts (the
// cannon bones, the tail, every antler tine) are also RASTERISED as lines, so a
// leg one voxel wide is never broken by where the grid happens to fall.
//
// THE CLIPS (MarchClip): walk, run, idle (stand and look about), graze (head
// down, cropping), drink (head down and forward, lapping), alert. For the deer
// the alert is the freeze -- head up, ears forward, a stamp of a forefoot -- and
// for the bear it is REARING UP onto its hind legs to look and smell. Every clip
// of one species is drawn in the SAME grid, so the anchor never jumps when the
// behaviour changes. Nose at y = 0 end, z up, feet on z = 0 -- every marcher's
// convention. Loaded through Bunnies::loadStrip's generated hook.
//
// -- AND THE ARCTIC'S THREE, 2026-09-29 (user: "go ahead and procedurally the
//    arctic life", for the Toolik block, which is snow and ice) --------------
//   CARIBOU (Rangifer tarandus, the Porcupine and Central Arctic herds cross
//     Toolik): 1.0-1.2 m at the shoulder, heavier-legged than a deer, a
//     CREAM NECK MANE and white rump over a grey-brown winter coat, big
//     hooves, and antlers that sweep BACK then curve forward at the top with a
//     flat "shovel" brow tine over the face. The deer's rig at 1.1x.
//   MUSKOX (Ovibos moschatus, reintroduced on the North Slope): 1.1-1.5 m at
//     the shoulder with its coat, low and humped, a SKIRT of dark guard hair
//     almost to the ground, a pale saddle, pale "stockings", and horns that
//     meet in a boss on the brow, drop beside the face and hook up and out.
//     It does not run from you: it lowers its head and paws the snow, and if
//     struck the herd comes for you -- the bear's rules. The bear's gait on
//     hooves, not paws.
//   ARCTIC FOX (Vulpes lagopus): white in winter, short rounded ears, a short
//     muzzle, and a tail as long as its body and nearly as thick. Modelled on a
//     deer-scale body and drawn at size 1 -- see sizeOf -- so the deer's
//     poses serve it, with its stride scaled down to its legs.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

#include "ai/camelgen.h"
#include "voxel/vox.h"

namespace v2 {

// The behaviours a generated marcher can be drawn doing. kClipWalk is the
// strip every marcher has (MarchSpec::frames); the rest exist only for a
// species that ships them -- see mammalgen::clipSpec.
enum MarchClip : int { kClipWalk = 0, kClipRun, kClipIdle, kClipGraze, kClipDrink, kClipAlert, kClipCount };

namespace mammalgen {

using camelgen::CV;
using camelgen::cdot;
using camelgen::chash;
using camelgen::clen;
using camelgen::ik;
using camelgen::sdCapsule;
using camelgen::sdEllipsoid;
using camelgen::smin;

enum Species : int {
    kDoe = 0, kBuck, kBear, kCub, kCaribou, kMuskOx, kFox, kPolarBear, kWalrus, kPenguin, kPenguinChick,
    kSkunk, kSquirrel,
    // ...AND THE PINE WOOD'S RED FOX AND MOOSE, AND THE REST OF THE SMALL ONES
    // (user 2026-09-29: "procedurally generate a fox in the pine forest ...
    // a moose in the pine forest ... go ahead and procedurally generate the
    // porcupine and armadillo as well. and the bunny")
    kRedFox, kMoose, kPorcupine, kArmadillo, kRabbit,
    // ...AND THE MOUSE (user 2026-09-29: "procedurally generate the mouse")
    kMouse,
    // THE BOUNDARY WATERS' OWN (user 2026-09-30: "a birch life overhaul, remove
    // any life that doesnt naturally go there, and procedurally generate any
    // life that does") -- the birch band is the BWCA, Minnesota. Sizes and
    // markings from Wikipedia (White-tailed deer, Wolf, North American beaver,
    // Snowshoe hare, Eastern chipmunk, Ruffed grouse):
    //   WHITE-TAILED DEER  0.53-1.2 m at the shoulder; reddish-brown summer coat,
    //                      a white throat, eye ring and muzzle band, the tail
    //                      brown above and white below -- raised as a FLAG when
    //                      it runs. The buck's main beam sweeps forward with the
    //                      tines standing up off it. It GALLOPS; the mule deer stots.
    //   GRAY WOLF          0.80-0.85 m at the shoulder, 1.05-1.6 m long, a
    //                      29-50 cm tail; grizzled grey, brown and black, pale
    //                      below. The Great Lakes wolf, in packs.
    //   BEAVER             74-90 cm head and body, a 20-35 cm flat scaly tail;
    //                      dark brown, orange incisors, webbed hind feet.
    //   SNOWSHOE HARE      41-52 cm; hind feet 12-15 cm, long and broad; ears
    //                      6-7 cm; grizzled rusty-brown in summer, a dark line
    //                      down the back, white belly, black ear tips.
    //   EASTERN CHIPMUNK   30 cm with its tail; reddish-brown, five dark stripes
    //                      down the back with pale ones between, pale face stripes.
    //   RUFFED GROUSE      40-50 cm; mottled grey-brown, a black RUFF on the neck,
    //                      a barred fan tail with a broad black band near the end.
    kWhitetail, kWhitetailBuck, kWolf, kBeaver, kHare, kChipmunk, kGrouse,
    kSpeciesCount
};
// THE WOOD'S TWO SMALL ONES (user 2026-09-29: "procedurally generate the
// skunk. also procudurally generate a squirrel. the squirrel can run up trees.
// make sure the squirrel is skittish of the player") -- see skunkPose,
// squirrelPose and the tails in render().
inline bool smallSp(int sp) { return sp == kSkunk || sp == kSquirrel; }
inline bool penguinSp(int sp) { return sp == kPenguin || sp == kPenguinChick; }
inline bool bearGait(Species sp) {
    return sp == kBear || sp == kCub || sp == kMuskOx || sp == kPolarBear || sp == kWalrus;
}

// -- TWICE THE SIZE (user 2026-09-28: "make the bear 2x bigger. porportionally.
//    the current bear can serve as the baby." / "make the deer 2x larger") ---
//
// SIZE IS RESOLUTION HERE. Every body is modelled in its own metres, and the
// render's voxel is 0.1 m / size -- so a size-2 animal is the same shape grown
// on a grid twice as fine, which the world then draws at 10 cm a voxel: twice
// as big, exactly proportional, and with twice the detail rather than voxels
// twice as coarse. The cub is the old bear, at size 1.
// The fox is modelled at a deer's scale and drawn at 1: 1.2 m nose to rump
// plus its brush -- 1.4x a real one, beside deer drawn at 2x. (At 0.7 its
// grid was 5 x 14 x 7 and it read as a white stick with a black head.)
inline float sizeOf(Species sp) {
    if (sp == kPenguin || sp == kPenguinChick) return 1.6f;   // see penguinFrame
    // THE SMALL ONES ARE MODELLED LIKE THE FOX, at a deer's scale in body
    // metres, and drawn smaller -- so every blend radius in render() means what
    // it means for the fox. The skunk is ~1.4 m nose to tail-tip in the world
    // (the hand-made one was 1.3), the squirrel ~1.3 m with its tail: the
    // game's small animals are drawn at about twice life, as the rabbit is.
    if (sp == kSkunk) return 0.75f;
    if (sp == kSquirrel) return 0.80f;
    if (sp == kPorcupine) return 0.75f;
    if (sp == kArmadillo) return 0.85f;
    if (sp == kRabbit) return 0.90f;
    if (sp == kMouse) return 1.0f;
    // THE BOUNDARY WATERS' SMALL ONES, on the same deer-scale convention: the
    // beaver 1.7 m with its paddle (twice life, as the others), the hare a
    // shade over the cottontail, the chipmunk the squirrel's body well under.
    if (sp == kBeaver) return 1.0f;
    if (sp == kHare) return 1.0f;
    if (sp == kChipmunk) return 0.70f;
    // THE GROUSE is modelled in its own metres, like the penguin, and drawn
    // at 2.5 -- a bird 45 cm long is eleven voxels at 2.5 and five at 1.
    if (sp == kGrouse) return 2.5f;
    // THE WOLF is modelled in its own metres (0.82 m at the withers) and drawn
    // at 2, the deer's own scale, so the pair stand in their true proportion.
    // THE MOOSE IS MODELLED IN ITS OWN METRES (1.95 m at the hump, a bull) and
    // drawn at 1.5 -- not the deer's 2, which would stand it 3.9 m at the
    // shoulder over a 1.8 m deer; at 1.5 it is 2.9 m, a head and more over them.
    if (sp == kMoose) return 1.5f;
    return (sp == kCub || sp == kFox || sp == kRedFox) ? 1.0f : 2.0f;
}

// How long a clip is, how fast it plays, and where it loops back to. A clip
// that loops from 0 is a cycle; one that loops from later (the alert) plays
// its opening once and then holds by cycling its tail.
struct ClipSpec {
    int frames = 0;
    float fps = 0.0f;
    int loopFrom = 0;
    // A RISE / HOLD / DOWN clip (the baked bear's rear-up): the frame held
    // while it stands, and where the way back down begins. -1: not one.
    int hold = -1, down = -1;
};

inline ClipSpec clipSpecAtSize1(Species sp, int clip) {
    const bool bear = bearGait(sp);
    if (sp == kMuskOx && clip == kClipAlert) return ClipSpec{12, 8.0f, 5};   // head down, pawing -- see oxPose
    if (sp == kWalrus && clip == kClipAlert) return ClipSpec{8, 8.0f, 4};    // head up, tusks shown -- see walrusPose
    if (sp == kSkunk) {   // see skunkPose
        switch (clip) {
            case kClipWalk:  return ClipSpec{16, 20.0f, 0};   // a quick short-legged waddle
            case kClipRun:   return ClipSpec{12, 30.0f, 0};
            case kClipIdle:  return ClipSpec{16, 5.0f, 0};
            case kClipGraze: return ClipSpec{12, 9.0f, 0};    // digging for grubs
            case kClipDrink: return ClipSpec{12, 7.0f, 0};
            case kClipAlert: return ClipSpec{12, 10.0f, 4};   // the threat: tail up, stamping
            default:         return ClipSpec{};
        }
    }
    if (sp == kSquirrel) {   // see squirrelPose
        switch (clip) {
            case kClipWalk:  return ClipSpec{16, 12.0f, 0};   // the hop
            case kClipRun:   return ClipSpec{12, 22.0f, 0};   // the bound
            case kClipIdle:  return ClipSpec{16, 6.0f, 0};    // sat up, nibbling, looking
            case kClipGraze: return ClipSpec{12, 9.0f, 0};    // nose down, digging
            case kClipDrink: return ClipSpec{12, 7.0f, 0};
            case kClipAlert: return ClipSpec{10, 14.0f, 2};   // up tall, the tail flicking
            default:         return ClipSpec{};
        }
    }
    if (sp == kMoose) {   // see moosePose
        switch (clip) {
            case kClipWalk:  return ClipSpec{16, 12.0f, 0};   // the long high-stepping walk
            case kClipRun:   return ClipSpec{12, 20.0f, 0};   // a moose TROTS
            case kClipIdle:  return ClipSpec{16, 5.0f, 0};
            case kClipGraze: return ClipSpec{16, 6.0f, 0};    // BROWSING, head up in the branches
            case kClipDrink: return ClipSpec{12, 6.0f, 0};    // forelegs splayed, head to the water
            case kClipAlert: return ClipSpec{8, 10.0f, 4};    // head up, ears forward, hackles
            default:         return ClipSpec{};
        }
    }
    if (sp == kPorcupine) {   // see porcPose
        switch (clip) {
            case kClipWalk:  return ClipSpec{16, 16.0f, 0};   // the waddle
            case kClipRun:   return ClipSpec{12, 24.0f, 0};
            case kClipIdle:  return ClipSpec{16, 5.0f, 0};
            case kClipGraze: return ClipSpec{12, 8.0f, 0};    // gnawing
            case kClipDrink: return ClipSpec{12, 7.0f, 0};
            case kClipAlert: return ClipSpec{12, 10.0f, 4};   // back turned, quills up, tail lashing
            default:         return ClipSpec{};
        }
    }
    if (sp == kArmadillo) {   // see armaPose
        switch (clip) {
            case kClipWalk:  return ClipSpec{16, 18.0f, 0};   // a quick shuffle
            case kClipRun:   return ClipSpec{12, 28.0f, 0};
            case kClipIdle:  return ClipSpec{16, 5.0f, 0};
            case kClipGraze: return ClipSpec{12, 10.0f, 0};   // rooting for grubs
            case kClipDrink: return ClipSpec{12, 7.0f, 0};
            // THE CURL (user 2026-09-29: "animate the armadillo closing up its
            // shell when the player gets near to protect itself"): closing
            // 0-6, HELD at 7 while you are near, opening 8-15 -- see armaPose
            // and Bunnies::advanceClip's rise/hold/down.
            case kClipAlert: return ClipSpec{16, 12.0f, 7, 7, 8};
            default:         return ClipSpec{};
        }
    }
    if (sp == kMouse) {   // see mousePose
        switch (clip) {
            case kClipWalk:  return ClipSpec{16, 40.0f, 0};   // the scurry
            case kClipRun:   return ClipSpec{12, 32.0f, 0};   // the bound
            case kClipIdle:  return ClipSpec{16, 7.0f, 0};    // sat up, washing its face
            case kClipGraze: return ClipSpec{12, 10.0f, 0};   // a seed in its paws, nibbling
            case kClipDrink: return ClipSpec{12, 7.0f, 0};
            case kClipAlert: return ClipSpec{10, 14.0f, 2};   // up on its hind legs, frozen
            default:         return ClipSpec{};
        }
    }
    // THE RABBIT'S HOP (11, the population times it) and the three things it
    // does SITTING: looks about, nibbles, grooms -- see rabbitPose, Bunnies::put
    if (sp == kRabbit) {
        switch (clip) {
            case kClipIdle:  return ClipSpec{12, 6.0f, 0};
            case kClipGraze: return ClipSpec{12, 8.0f, 0};
            case kClipDrink: return ClipSpec{12, 8.0f, 0};   // (the groom)
            default:         return ClipSpec{11, 12.0f, 0};
        }
    }
    if (sp == kBeaver) {   // see beaverPose
        switch (clip) {
            case kClipWalk:  return ClipSpec{16, 16.0f, 0};   // the humped waddle
            case kClipRun:   return ClipSpec{12, 24.0f, 0};
            case kClipIdle:  return ClipSpec{16, 5.0f, 0};    // sat up, grooming
            case kClipGraze: return ClipSpec{12, 9.0f, 0};    // gnawing at a stem
            case kClipDrink: return ClipSpec{12, 7.0f, 0};
            case kClipAlert: return ClipSpec{12, 12.0f, 7};   // THE TAIL SLAP, then hunched
            default:         return ClipSpec{};
        }
    }
    if (sp == kHare) {   // see harePose -- the cottontail's hop, bigger
        switch (clip) {
            case kClipWalk:  return ClipSpec{11, 12.0f, 0};
            case kClipRun:   return ClipSpec{11, 30.0f, 0};
            case kClipIdle:  return ClipSpec{12, 6.0f, 0};
            case kClipGraze: return ClipSpec{12, 8.0f, 0};
            case kClipDrink: return ClipSpec{12, 8.0f, 0};
            case kClipAlert: return ClipSpec{8, 8.0f, 4};     // crouched flat, ears up, FROZEN
            default:         return ClipSpec{};
        }
    }
    if (sp == kChipmunk) {   // see chipPose -- the squirrel's, quicker
        switch (clip) {
            case kClipWalk:  return ClipSpec{16, 16.0f, 0};
            case kClipRun:   return ClipSpec{12, 30.0f, 0};
            case kClipIdle:  return ClipSpec{16, 7.0f, 0};
            case kClipGraze: return ClipSpec{12, 10.0f, 0};
            case kClipDrink: return ClipSpec{12, 7.0f, 0};
            case kClipAlert: return ClipSpec{10, 16.0f, 2};
            default:         return ClipSpec{};
        }
    }
    if (sp == kGrouse) {   // see grouseFrame
        switch (clip) {
            case kClipWalk:  return ClipSpec{16, 14.0f, 0};   // the head-bobbing walk
            case kClipRun:   return ClipSpec{12, 22.0f, 0};
            case kClipIdle:  return ClipSpec{16, 5.0f, 0};
            case kClipGraze: return ClipSpec{12, 8.0f, 0};    // pecking at buds
            case kClipDrink: return ClipSpec{12, 7.0f, 0};
            case kClipAlert: return ClipSpec{12, 10.0f, 6};   // THE DISPLAY: fan up, ruff out, then held
            default:         return ClipSpec{};
        }
    }
    if (sp == kPenguin || sp == kPenguinChick) {   // see penguinFrame
        switch (clip) {
            case kClipWalk:  return ClipSpec{16, 16.0f, 0};
            case kClipRun:   return ClipSpec{12, 24.0f, 0};
            case kClipIdle:  return ClipSpec{16, 5.0f, 0};
            case kClipGraze: return ClipSpec{12, 6.0f, 0};    // preening
            case kClipDrink: return ClipSpec{12, 7.0f, 0};    // pecking at snow
            case kClipAlert: return ClipSpec{8, 10.0f, 4};
            default:         return ClipSpec{};
        }
    }
    switch (clip) {
        case kClipWalk:  return bear ? ClipSpec{16, 14.0f, 0} : ClipSpec{16, 16.0f, 0};
        // the fox runs the bear's gallop (a fox does not stot) -- see foxPose;
        // so do the wolf and the WHITE-TAILED deer, which gallops, flag up
        case kClipRun:   return (bear || sp == kFox || sp == kRedFox || sp == kWolf || sp == kWhitetail ||
                                 sp == kWhitetailBuck) ? ClipSpec{12, 30.0f, 0} : ClipSpec{12, 24.0f, 0};
        case kClipIdle:  return ClipSpec{16, 5.0f, 0};
        case kClipGraze: return bear ? ClipSpec{12, 6.0f, 0} : ClipSpec{12, 7.0f, 0};
        case kClipDrink: return ClipSpec{12, 7.0f, 0};
        case kClipAlert: return bear ? ClipSpec{12, 8.0f, 8} : ClipSpec{8, 10.0f, 4};
        default:         return ClipSpec{};
    }
}

inline ClipSpec clipSpec(Species sp, int clip) {
    ClipSpec c = clipSpecAtSize1(sp, clip);
    // A BIGGER ANIMAL STEPS SLOWER: at twice the size the same gait runs at
    // 1/sqrt(2) the rate (dynamic similarity -- the Froude number that makes an
    // elephant's walk and a dog's the same walk), and covers sqrt(2) the ground
    // per second. MarchSpec's speeds are set to match -- see the deer rows.
    c.fps /= std::sqrt(sizeOf(sp));
    return c;
}


inline constexpr float kPi = 3.14159265f;
inline float smooth01(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// An ellipsoid along three orthonormal axes -- the ears, which lean.
inline float sdOriented(CV p, CV c, CV a, CV b, CV n, float ra, float rb, float rn) {
    const CV d = p - c;
    const CV q{cdot(d, a) / ra, cdot(d, b) / rb, cdot(d, n) / rn};
    return (clen(q) - 1.0f) * std::min(ra, std::min(rb, rn));
}

// One foot over a stride: STANCE first (planted, sliding back under the body
// by L over `duty` of the cycle), then SWING (lifted and carried forward). dy
// is along the body, +y toward the tail; the stance slide is what makes the
// foot grip the ground at the speed the marcher table moves the body.
inline void gaitFoot(float t, float duty, float L, float lift, float *dy, float *dz) {
    t -= std::floor(t);
    if (t < duty) {
        *dy = -0.5f * L + L * (t / duty);
        *dz = 0.0f;
    } else {
        const float u = (t - duty) / (1.0f - duty);
        *dy = 0.5f * L - L * smooth01(u);
        *dz = lift * std::sin(u * kPi);
    }
}

// -- A POSE ------------------------------------------------------------------
// Body-local coordinates are the species' standing reference: x across (0 on
// the midline), y along the body from the nose end, z up from the ground.
struct Pose {
    float pitch = 0.0f;      // the body, nose-up positive, about `pivot`
    CV pivot{0.0f, 1.0f, 0.6f};
    CV off{0.0f, 0.0f, 0.0f};   // after the pitch: bob, sway, the bound's heave
    CV foot[4];              // LF, RF, LH, RH -- grid metres, x on the midline
    float shift[4] = {0, 0, 0, 0};   // the shoulder/hip rides with its foot
    CV head{0.0f, 0.0f, 0.0f};  // the skull's centre, body-local
    float hPitch = 0.0f, hYaw = 0.0f;   // relative to the body
    float neckDrop = 0.0f;   // the neck's root lowers to graze
    float tail = 0.0f;       // 0 hanging .. 1 raised
    float earBack = 0.0f;    // 0 up and out .. 1 laid back
    float crouch = 0.0f;     // front paws dangling (the bear, reared) 0..1
    float hangY = -0.14f, hangZ = -0.40f;   // ...where they hang, from the shoulder
    float tailFlick = 0.0f;  // the squirrel's tail, flicked to one side -1..1
    float quills = 0.0f;     // the porcupine's quills: 0 lying back .. 1 raised
};

// -- THE SPECIES' STANDING BODY ------------------------------------------------
struct Body {
    int SX, SY, SZ;
    float sc;                 // the doe is the buck at 0.9
    // body masses
    CV chest, chestR, barrel, barrelR, rump, rumpR;
    CV thigh, thighR;         // x is the side offset
    CV shoulder;              // top of the foreleg's bulk, x side offset
    // legs: top joint (x side offset), standing foot, bone lengths, radii
    CV topF, footF, topH, footH;
    float l1F, l2F, l1H, l2H;
    float rUpF, rLoF, rUpH, rLoH;
    float shiftF, shiftH;     // how far the top rides with the foot
    bool bearLegs;            // elbow back / knee forward, plantigrade
    // neck and head
    CV neckBase, head;
    float neckR0, neckR1;
    CV skullR;
    float snoutLen, snoutR0, snoutR1;
    CV tailBase;
    float tailLen;
};

inline Body bodyOf(Species sp) {
    Body b{};
    if (sp == kBear || sp == kCub) {
        b.SX = 11, b.SY = 19, b.SZ = 21;
        b.sc = 1.0f;
        b.chest = {0.0f, 0.66f, 0.60f}, b.chestR = {0.27f, 0.28f, 0.27f};
        b.barrel = {0.0f, 1.02f, 0.58f}, b.barrelR = {0.29f, 0.38f, 0.27f};
        b.rump = {0.0f, 1.40f, 0.62f}, b.rumpR = {0.26f, 0.25f, 0.27f};
        b.thigh = {0.15f, 1.40f, 0.50f}, b.thighR = {0.12f, 0.19f, 0.20f};
        b.shoulder = {0.16f, 0.64f, 0.70f};
        b.topF = {0.17f, 0.66f, 0.58f}, b.footF = {0.17f, 0.60f, 0.10f};
        b.topH = {0.17f, 1.42f, 0.56f}, b.footH = {0.17f, 1.47f, 0.08f};
        b.l1F = 0.26f, b.l2F = 0.30f, b.l1H = 0.27f, b.l2H = 0.29f;
        b.rUpF = 0.13f, b.rLoF = 0.10f, b.rUpH = 0.15f, b.rLoH = 0.10f;
        b.shiftF = 0.35f, b.shiftH = 0.30f;
        b.bearLegs = true;
        b.neckBase = {0.0f, 0.52f, 0.74f}, b.head = {0.0f, 0.30f, 0.66f};
        b.neckR0 = 0.20f, b.neckR1 = 0.15f;
        b.skullR = {0.13f, 0.14f, 0.12f};
        b.snoutLen = 0.22f, b.snoutR0 = 0.085f, b.snoutR1 = 0.06f;
        b.tailBase = {0.0f, 1.64f, 0.76f}, b.tailLen = 0.08f;
        return b;
    }
    // -- AND SVALBARD'S TWO (2026-09-29: "I want penguins and polar bears.
    //    walruss") -----------------------------------------------------------
    //   POLAR BEAR (Ursus maritimus): the black bear's rig, longer in the neck
    //     and body, the head smaller and carried further out and higher, the
    //     rump higher than the shoulders; cream-white, black nose and eyes.
    //   WALRUS (Odobenus rosmarus): a vast rounded body on four short flippers,
    //     no neck to speak of, a small head with a broad whiskered muzzle and
    //     two long ivory tusks; cinnamon-pink skin, deeper on the back.
    if (sp == kPolarBear) {
        b = bodyOf(kBear);
        b.SX = 12, b.SY = 22, b.SZ = 24;
        b.sc = 1.12f;
        b.rump = {0.0f, 1.40f, 0.66f}, b.rumpR = {0.26f, 0.26f, 0.29f};
        b.neckBase = {0.0f, 0.55f, 0.78f}, b.head = {0.0f, 0.28f, 0.72f};
        b.neckR0 = 0.19f, b.neckR1 = 0.12f;
        b.skullR = {0.105f, 0.13f, 0.10f};
        b.snoutLen = 0.19f, b.snoutR0 = 0.07f, b.snoutR1 = 0.05f;
        return b;
    }
    if (sp == kWalrus) {
        b.SX = 14, b.SY = 24, b.SZ = 12;
        b.sc = 1.0f;
        const float o = 0.15f;   // everything back from the grid's nose end
        b.chest = {0.0f, 0.55f + o, 0.50f}, b.chestR = {0.42f, 0.40f, 0.40f};
        b.barrel = {0.0f, 1.00f + o, 0.42f}, b.barrelR = {0.44f, 0.50f, 0.38f};
        b.rump = {0.0f, 1.45f + o, 0.32f}, b.rumpR = {0.32f, 0.32f, 0.27f};
        b.thigh = {0.20f, 1.55f + o, 0.18f}, b.thighR = {0.10f, 0.16f, 0.10f};
        b.shoulder = {0.30f, 0.62f + o, 0.40f};
        b.topF = {0.34f, 0.60f + o, 0.30f}, b.footF = {0.42f, 0.50f + o, 0.03f};
        b.topH = {0.18f, 1.66f + o, 0.16f}, b.footH = {0.24f, 1.88f + o, 0.03f};
        b.l1F = 0.18f, b.l2F = 0.16f, b.l1H = 0.14f, b.l2H = 0.14f;
        b.rUpF = 0.10f, b.rLoF = 0.08f, b.rUpH = 0.08f, b.rLoH = 0.07f;
        b.shiftF = 0.2f, b.shiftH = 0.2f;
        b.bearLegs = true;
        b.neckBase = {0.0f, 0.34f + o, 0.60f}, b.head = {0.0f, 0.16f + o, 0.62f};
        b.neckR0 = 0.34f, b.neckR1 = 0.22f;
        b.skullR = {0.19f, 0.16f, 0.17f};
        b.snoutLen = 0.11f, b.snoutR0 = 0.15f, b.snoutR1 = 0.13f;
        b.tailBase = {0.0f, 1.80f + o, 0.24f}, b.tailLen = 0.02f;
        return b;
    }
    if (sp == kMuskOx) {
        // LOW AND HUMPED: the chest ellipsoid rides high (the hump), the legs
        // are short, the head is carried low off a thick neck. The skirt of
        // hair is added in render().
        b.SX = 12, b.SY = 20, b.SZ = 14;
        b.sc = 1.0f;
        b.chest = {0.0f, 0.62f, 0.82f}, b.chestR = {0.30f, 0.32f, 0.36f};
        b.barrel = {0.0f, 1.00f, 0.76f}, b.barrelR = {0.32f, 0.42f, 0.32f};
        b.rump = {0.0f, 1.40f, 0.72f}, b.rumpR = {0.28f, 0.26f, 0.28f};
        b.thigh = {0.16f, 1.38f, 0.62f}, b.thighR = {0.12f, 0.18f, 0.20f};
        b.shoulder = {0.17f, 0.64f, 0.74f};
        b.topF = {0.17f, 0.64f, 0.52f}, b.footF = {0.17f, 0.62f, 0.04f};
        b.topH = {0.17f, 1.40f, 0.56f}, b.footH = {0.17f, 1.46f, 0.04f};
        b.l1F = 0.25f, b.l2F = 0.26f, b.l1H = 0.28f, b.l2H = 0.29f;
        b.rUpF = 0.12f, b.rLoF = 0.07f, b.rUpH = 0.13f, b.rLoH = 0.07f;
        b.shiftF = 0.35f, b.shiftH = 0.30f;
        b.bearLegs = false;
        b.neckBase = {0.0f, 0.48f, 0.82f}, b.head = {0.0f, 0.22f, 0.66f};
        b.neckR0 = 0.22f, b.neckR1 = 0.16f;
        b.skullR = {0.13f, 0.16f, 0.14f};
        b.snoutLen = 0.17f, b.snoutR0 = 0.09f, b.snoutR1 = 0.075f;
        b.tailBase = {0.0f, 1.62f, 0.78f}, b.tailLen = 0.06f;
        return b;
    }
    if (sp == kRedFox) {
        // RED FOX (Vulpes vulpes -- the Sierra Nevada red fox is the pine
        // wood's own): the arctic fox's frame, a longer muzzle, tall POINTED
        // ears (see render), a longer brush. Deer-scale metres, drawn at 1.
        b = bodyOf(kFox);
        b.snoutLen = 0.19f, b.snoutR0 = 0.05f, b.snoutR1 = 0.025f;
        b.tailLen = 0.64f;
        return b;
    }
    if (sp == kMoose) {
        // MOOSE (Alces alces), a bull, in its own metres: 1.95 m at the HUMP
        // over the shoulders, the back falling away to the rump; long legs
        // (the belly is 1.1 m up), a short deep body, a long heavy head with a
        // bulbous overhanging muzzle, a DEWLAP (the bell) under the throat,
        // big ears, and palmate antlers 1.5 m across (see render). Drawn at
        // 1.5 -- see sizeOf.
        b.SX = 17, b.SY = 27, b.SZ = 28;
        b.sc = 1.0f;
        b.chest = {0.0f, 1.10f, 1.55f}, b.chestR = {0.36f, 0.45f, 0.42f};
        b.barrel = {0.0f, 1.62f, 1.47f}, b.barrelR = {0.38f, 0.62f, 0.37f};
        b.rump = {0.0f, 2.15f, 1.45f}, b.rumpR = {0.32f, 0.32f, 0.34f};
        b.thigh = {0.18f, 2.15f, 1.30f}, b.thighR = {0.14f, 0.26f, 0.32f};
        b.shoulder = {0.20f, 1.08f, 1.50f};
        b.topF = {0.20f, 1.10f, 1.15f}, b.footF = {0.20f, 1.08f, 0.06f};
        b.topH = {0.18f, 2.15f, 1.20f}, b.footH = {0.18f, 2.22f, 0.06f};
        b.l1F = 0.55f, b.l2F = 0.56f, b.l1H = 0.58f, b.l2H = 0.64f;
        b.rUpF = 0.13f, b.rLoF = 0.07f, b.rUpH = 0.15f, b.rLoH = 0.07f;
        b.shiftF = 0.45f, b.shiftH = 0.35f;
        b.bearLegs = false;
        b.neckBase = {0.0f, 1.02f, 1.72f}, b.head = {0.0f, 0.62f, 1.62f};
        b.neckR0 = 0.28f, b.neckR1 = 0.20f;
        b.skullR = {0.16f, 0.22f, 0.17f};
        b.snoutLen = 0.40f, b.snoutR0 = 0.13f, b.snoutR1 = 0.15f;   // it swells at the end
        b.tailBase = {0.0f, 2.45f, 1.55f}, b.tailLen = 0.10f;
        return b;
    }
    if (sp == kPorcupine) {
        // NORTH AMERICAN PORCUPINE (Erethizon dorsatum): a round hunched dome
        // on short plantigrade legs, a small blunt dark face, a thick club of a
        // tail, and the QUILLS -- long, dark at the root, cream at the tip,
        // lying back along the body and raised when it is threatened (see
        // render). Deer-scale metres, drawn at 0.75.
        b.SX = 11, b.SY = 16, b.SZ = 11;
        b.sc = 1.0f;
        b.chest = {0.0f, 0.44f, 0.34f}, b.chestR = {0.20f, 0.18f, 0.18f};
        b.barrel = {0.0f, 0.72f, 0.40f}, b.barrelR = {0.28f, 0.30f, 0.27f};
        b.rump = {0.0f, 1.00f, 0.36f}, b.rumpR = {0.24f, 0.20f, 0.22f};
        b.thigh = {0.14f, 0.97f, 0.24f}, b.thighR = {0.08f, 0.12f, 0.12f};
        b.shoulder = {0.14f, 0.46f, 0.30f};
        b.topF = {0.15f, 0.46f, 0.20f}, b.footF = {0.16f, 0.44f, 0.03f};
        b.topH = {0.15f, 1.00f, 0.22f}, b.footH = {0.16f, 1.04f, 0.03f};
        b.l1F = 0.10f, b.l2F = 0.10f, b.l1H = 0.11f, b.l2H = 0.11f;
        b.rUpF = 0.06f, b.rLoF = 0.05f, b.rUpH = 0.07f, b.rLoH = 0.05f;
        b.shiftF = 0.30f, b.shiftH = 0.30f;
        b.bearLegs = true;
        b.neckBase = {0.0f, 0.32f, 0.34f}, b.head = {0.0f, 0.20f, 0.32f};
        b.neckR0 = 0.14f, b.neckR1 = 0.11f;
        b.skullR = {0.11f, 0.12f, 0.10f};
        b.snoutLen = 0.08f, b.snoutR0 = 0.07f, b.snoutR1 = 0.05f;
        b.tailBase = {0.0f, 1.16f, 0.30f}, b.tailLen = 0.26f;
        return b;
    }
    if (sp == kArmadillo) {
        // NINE-BANDED ARMADILLO (Dasypus novemcinctus): a domed shell -- a
        // shield over the shoulders, the BANDS across the middle, a shield over
        // the hips -- a small armoured head with a long pointed snout and tall
        // ears, a long ringed tail tapering to a point, short legs and pink-grey
        // skin beneath. Deer-scale metres, drawn at 0.7.
        b.SX = 9, b.SY = 20, b.SZ = 10;
        b.sc = 1.0f;
        b.chest = {0.0f, 0.42f, 0.30f}, b.chestR = {0.17f, 0.16f, 0.16f};
        b.barrel = {0.0f, 0.68f, 0.34f}, b.barrelR = {0.22f, 0.32f, 0.22f};
        b.rump = {0.0f, 0.97f, 0.32f}, b.rumpR = {0.20f, 0.18f, 0.20f};
        b.thigh = {0.12f, 0.97f, 0.20f}, b.thighR = {0.07f, 0.10f, 0.10f};
        b.shoulder = {0.12f, 0.44f, 0.26f};
        b.topF = {0.13f, 0.44f, 0.18f}, b.footF = {0.14f, 0.42f, 0.03f};
        b.topH = {0.13f, 0.98f, 0.18f}, b.footH = {0.14f, 1.02f, 0.03f};
        b.l1F = 0.09f, b.l2F = 0.09f, b.l1H = 0.09f, b.l2H = 0.10f;
        b.rUpF = 0.05f, b.rLoF = 0.04f, b.rUpH = 0.06f, b.rLoH = 0.04f;
        b.shiftF = 0.30f, b.shiftH = 0.30f;
        b.bearLegs = false;
        b.neckBase = {0.0f, 0.30f, 0.30f}, b.head = {0.0f, 0.22f, 0.26f};
        b.neckR0 = 0.10f, b.neckR1 = 0.08f;
        b.skullR = {0.08f, 0.10f, 0.08f};
        b.snoutLen = 0.18f, b.snoutR0 = 0.045f, b.snoutR1 = 0.022f;
        b.tailBase = {0.0f, 1.14f, 0.26f}, b.tailLen = 0.56f;
        return b;
    }
    if (sp == kMouse) {
        // DEER MOUSE (Peromyscus -- the Sierra's, the woods', the desert's): a
        // pointed face, big round ears, big black eyes, grey above and tan
        // below, and a long thin tail. Deer-scale metres, drawn at 1 -- the
        // hand-made mouse was 1.4 m nose to tail-tip; this is 1.35.
        b.SX = 6, b.SY = 16, b.SZ = 8;
        b.sc = 1.0f;
        b.chest = {0.0f, 0.36f, 0.26f}, b.chestR = {0.13f, 0.14f, 0.13f};
        b.barrel = {0.0f, 0.56f, 0.28f}, b.barrelR = {0.16f, 0.22f, 0.16f};
        b.rump = {0.0f, 0.76f, 0.28f}, b.rumpR = {0.17f, 0.15f, 0.17f};
        b.thigh = {0.09f, 0.76f, 0.20f}, b.thighR = {0.06f, 0.11f, 0.12f};
        b.shoulder = {0.09f, 0.38f, 0.24f};
        b.topF = {0.09f, 0.38f, 0.16f}, b.footF = {0.09f, 0.34f, 0.02f};
        b.topH = {0.09f, 0.78f, 0.17f}, b.footH = {0.09f, 0.84f, 0.02f};
        b.l1F = 0.09f, b.l2F = 0.08f, b.l1H = 0.10f, b.l2H = 0.10f;
        b.rUpF = 0.035f, b.rLoF = 0.025f, b.rUpH = 0.045f, b.rLoH = 0.03f;
        b.shiftF = 0.30f, b.shiftH = 0.30f;
        b.bearLegs = false;
        b.neckBase = {0.0f, 0.26f, 0.30f}, b.head = {0.0f, 0.15f, 0.32f};
        b.neckR0 = 0.09f, b.neckR1 = 0.08f;
        b.skullR = {0.08f, 0.10f, 0.08f};
        b.snoutLen = 0.10f, b.snoutR0 = 0.05f, b.snoutR1 = 0.02f;
        b.tailBase = {0.0f, 0.90f, 0.26f}, b.tailLen = 0.60f;
        return b;
    }
    if (sp == kRabbit) {
        // MOUNTAIN COTTONTAIL (Sylvilagus nuttallii, the Sierra's): big
        // haunches over long hind feet, a round head, LONG ears, a white cotton
        // tail, agouti grey-brown with a pale belly. Deer-scale metres, drawn
        // at 0.7. It only ever HOPS -- the Bunnies population times it.
        b.SX = 7, b.SY = 12, b.SZ = 13;
        b.sc = 1.0f;
        b.chest = {0.0f, 0.40f, 0.30f}, b.chestR = {0.14f, 0.15f, 0.15f};
        b.barrel = {0.0f, 0.62f, 0.33f}, b.barrelR = {0.17f, 0.24f, 0.19f};
        b.rump = {0.0f, 0.84f, 0.33f}, b.rumpR = {0.19f, 0.18f, 0.20f};
        b.thigh = {0.10f, 0.84f, 0.24f}, b.thighR = {0.08f, 0.16f, 0.16f};
        b.shoulder = {0.09f, 0.42f, 0.30f};
        b.topF = {0.09f, 0.42f, 0.20f}, b.footF = {0.09f, 0.36f, 0.03f};
        b.topH = {0.10f, 0.86f, 0.22f}, b.footH = {0.10f, 0.92f, 0.03f};
        b.l1F = 0.10f, b.l2F = 0.10f, b.l1H = 0.13f, b.l2H = 0.13f;
        b.rUpF = 0.04f, b.rLoF = 0.03f, b.rUpH = 0.06f, b.rLoH = 0.035f;
        b.shiftF = 0.30f, b.shiftH = 0.30f;
        b.bearLegs = false;
        b.neckBase = {0.0f, 0.30f, 0.40f}, b.head = {0.0f, 0.20f, 0.44f};
        b.neckR0 = 0.11f, b.neckR1 = 0.09f;
        b.skullR = {0.09f, 0.11f, 0.09f};
        b.snoutLen = 0.07f, b.snoutR0 = 0.06f, b.snoutR1 = 0.045f;
        b.tailBase = {0.0f, 1.00f, 0.36f}, b.tailLen = 0.05f;
        return b;
    }
    if (sp == kSkunk) {
        // STRIPED SKUNK (Mephitis mephitis): a low, broad, short-legged body
        // whose back ARCHES -- the rump stands higher than the shoulders -- a
        // small pointed head, little round ears, and the plume of a tail as
        // long as the body. It walks on the flat of its feet (plantigrade), so
        // it takes the bear's legs. Deer-scale metres (see sizeOf): 1.2 m nose
        // to rump here, drawn at 0.75.
        b.SX = 9, b.SY = 17, b.SZ = 14;
        b.sc = 1.0f;
        b.chest = {0.0f, 0.46f, 0.36f}, b.chestR = {0.20f, 0.18f, 0.17f};
        b.barrel = {0.0f, 0.74f, 0.41f}, b.barrelR = {0.25f, 0.30f, 0.21f};
        b.rump = {0.0f, 1.02f, 0.45f}, b.rumpR = {0.23f, 0.20f, 0.21f};
        b.thigh = {0.12f, 1.02f, 0.34f}, b.thighR = {0.08f, 0.13f, 0.13f};
        b.shoulder = {0.12f, 0.48f, 0.36f};
        b.topF = {0.13f, 0.48f, 0.26f}, b.footF = {0.14f, 0.46f, 0.03f};
        b.topH = {0.13f, 1.04f, 0.30f}, b.footH = {0.14f, 1.10f, 0.03f};
        b.l1F = 0.13f, b.l2F = 0.13f, b.l1H = 0.15f, b.l2H = 0.16f;
        b.rUpF = 0.065f, b.rLoF = 0.05f, b.rUpH = 0.075f, b.rLoH = 0.05f;
        b.shiftF = 0.30f, b.shiftH = 0.30f;
        b.bearLegs = true;
        b.neckBase = {0.0f, 0.36f, 0.40f}, b.head = {0.0f, 0.22f, 0.37f};
        b.neckR0 = 0.14f, b.neckR1 = 0.11f;
        b.skullR = {0.10f, 0.11f, 0.09f};
        b.snoutLen = 0.15f, b.snoutR0 = 0.055f, b.snoutR1 = 0.03f;
        b.tailBase = {0.0f, 1.18f, 0.50f}, b.tailLen = 0.60f;
        return b;
    }
    if (sp == kSquirrel) {
        // EASTERN / WESTERN GRAY SQUIRREL (Sciurus): slender, the rump high
        // over long hind legs made for bounding, a big round head with a blunt
        // nose and large dark eyes ringed pale, small upright ears -- and the
        // tail, as long as the body, carried up over the back in an S. Grey,
        // browner along the back, a white belly. Deer-scale metres, drawn at
        // 0.8 (see sizeOf).
        b.SX = 7, b.SY = 18, b.SZ = 15;
        b.sc = 1.0f;
        b.chest = {0.0f, 0.44f, 0.34f}, b.chestR = {0.12f, 0.15f, 0.13f};
        b.barrel = {0.0f, 0.70f, 0.37f}, b.barrelR = {0.13f, 0.26f, 0.13f};
        b.rump = {0.0f, 0.96f, 0.39f}, b.rumpR = {0.14f, 0.16f, 0.15f};
        b.thigh = {0.08f, 0.98f, 0.30f}, b.thighR = {0.07f, 0.14f, 0.15f};
        b.shoulder = {0.08f, 0.46f, 0.34f};
        b.topF = {0.08f, 0.46f, 0.24f}, b.footF = {0.08f, 0.42f, 0.03f};
        b.topH = {0.08f, 1.00f, 0.26f}, b.footH = {0.08f, 1.06f, 0.03f};
        b.l1F = 0.12f, b.l2F = 0.12f, b.l1H = 0.16f, b.l2H = 0.16f;
        b.rUpF = 0.045f, b.rLoF = 0.03f, b.rUpH = 0.06f, b.rLoH = 0.035f;
        b.shiftF = 0.30f, b.shiftH = 0.30f;
        b.bearLegs = false;
        b.neckBase = {0.0f, 0.32f, 0.40f}, b.head = {0.0f, 0.20f, 0.45f};
        b.neckR0 = 0.10f, b.neckR1 = 0.085f;
        b.skullR = {0.085f, 0.10f, 0.085f};
        b.snoutLen = 0.10f, b.snoutR0 = 0.05f, b.snoutR1 = 0.035f;
        b.tailBase = {0.0f, 1.08f, 0.42f}, b.tailLen = 0.70f;
        return b;
    }
    if (sp == kWhitetail || sp == kWhitetailBuck) {
        // WHITE-TAILED DEER (Odocoileus virginianus -- the northern race, the
        // big one): the mule deer's frame, a finer head with smaller ears, and
        // the FLAG -- a long broad tail, brown above and white beneath. The doe
        // is the buck at 0.9, as the mule deer's.
        b = bodyOf(sp == kWhitetail ? kDoe : kBuck);
        b.skullR = {0.08f, 0.12f, 0.095f};
        b.snoutLen = 0.19f, b.snoutR0 = 0.065f, b.snoutR1 = 0.05f;
        b.tailBase = {0.0f, 1.60f, 0.90f}, b.tailLen = 0.30f;
        return b;
    }
    if (sp == kWolf) {
        // GRAY WOLF (Canis lupus -- the Great Lakes wolf), in its own metres:
        // 0.82 m at the withers, 1.25 m nose to rump, a deep narrow chest over
        // long legs, a broad head with a long muzzle, short pointed ears, and a
        // straight bushy tail carried low. Drawn at 2 (see sizeOf).
        b.SX = 9, b.SY = 21, b.SZ = 12;
        b.sc = 1.0f;
        b.chest = {0.0f, 0.52f, 0.60f}, b.chestR = {0.15f, 0.20f, 0.19f};
        b.barrel = {0.0f, 0.82f, 0.61f}, b.barrelR = {0.13f, 0.30f, 0.14f};
        b.rump = {0.0f, 1.10f, 0.63f}, b.rumpR = {0.12f, 0.15f, 0.14f};
        b.thigh = {0.08f, 1.10f, 0.53f}, b.thighR = {0.06f, 0.12f, 0.14f};
        b.shoulder = {0.08f, 0.54f, 0.62f};
        b.topF = {0.08f, 0.54f, 0.48f}, b.footF = {0.08f, 0.52f, 0.03f};
        b.topH = {0.08f, 1.12f, 0.52f}, b.footH = {0.08f, 1.18f, 0.03f};
        b.l1F = 0.23f, b.l2F = 0.25f, b.l1H = 0.25f, b.l2H = 0.30f;
        b.rUpF = 0.055f, b.rLoF = 0.035f, b.rUpH = 0.07f, b.rLoH = 0.035f;
        b.shiftF = 0.35f, b.shiftH = 0.30f;
        b.bearLegs = false;
        b.neckBase = {0.0f, 0.40f, 0.70f}, b.head = {0.0f, 0.18f, 0.75f};
        b.neckR0 = 0.13f, b.neckR1 = 0.10f;
        b.skullR = {0.095f, 0.12f, 0.09f};
        b.snoutLen = 0.20f, b.snoutR0 = 0.06f, b.snoutR1 = 0.04f;
        b.tailBase = {0.0f, 1.22f, 0.64f}, b.tailLen = 0.46f;
        return b;
    }
    if (sp == kBeaver) {
        // NORTH AMERICAN BEAVER (Castor canadensis): a heavy humped body low on
        // short legs -- plantigrade, the hind feet big and webbed -- a blunt
        // round head with small ears, and the PADDLE: a flat, scaled, black
        // tail, trailing on the ground as it walks (see render). Deer-scale
        // metres, drawn at 1: 1.7 m nose to paddle-tip, twice life.
        b.SX = 10, b.SY = 22, b.SZ = 10;
        b.sc = 1.0f;
        b.chest = {0.0f, 0.42f, 0.30f}, b.chestR = {0.18f, 0.17f, 0.17f};
        b.barrel = {0.0f, 0.70f, 0.34f}, b.barrelR = {0.26f, 0.32f, 0.26f};
        b.rump = {0.0f, 1.00f, 0.32f}, b.rumpR = {0.24f, 0.20f, 0.22f};
        b.thigh = {0.14f, 0.98f, 0.20f}, b.thighR = {0.08f, 0.13f, 0.12f};
        b.shoulder = {0.13f, 0.44f, 0.26f};
        b.topF = {0.14f, 0.44f, 0.16f}, b.footF = {0.15f, 0.40f, 0.03f};
        b.topH = {0.15f, 1.00f, 0.18f}, b.footH = {0.16f, 1.08f, 0.03f};
        b.l1F = 0.08f, b.l2F = 0.08f, b.l1H = 0.10f, b.l2H = 0.10f;
        b.rUpF = 0.05f, b.rLoF = 0.04f, b.rUpH = 0.07f, b.rLoH = 0.05f;
        b.shiftF = 0.30f, b.shiftH = 0.30f;
        b.bearLegs = true;
        b.neckBase = {0.0f, 0.30f, 0.32f}, b.head = {0.0f, 0.18f, 0.30f};
        b.neckR0 = 0.14f, b.neckR1 = 0.12f;
        b.skullR = {0.11f, 0.12f, 0.10f};
        b.snoutLen = 0.10f, b.snoutR0 = 0.085f, b.snoutR1 = 0.07f;
        b.tailBase = {0.0f, 1.08f, 0.25f}, b.tailLen = 0.50f;   // rooted in the rump
        return b;
    }
    if (sp == kHare) {
        // SNOWSHOE HARE (Lepus americanus): the cottontail's frame on longer
        // legs, the hind feet BIG -- the snowshoes (see render) -- ears a little
        // shorter than a jackrabbit's, black-tipped.
        b = bodyOf(kRabbit);
        b.l1H = 0.14f, b.l2H = 0.14f;
        b.footH = {0.10f, 0.96f, 0.03f};
        return b;
    }
    if (sp == kChipmunk) {
        // EASTERN CHIPMUNK (Tamias striatus): the squirrel's frame, the tail
        // shorter and far thinner (see render), drawn at 0.7 (at 0.55 it was 22 voxels).
        b = bodyOf(kSquirrel);
        b.tailLen = 0.50f;
        return b;
    }
    if (sp == kFox) {
        // DEER-SCALE BODY METRES (see sizeOf): 1.2 m nose to rump, 0.6 m at
        // the shoulder, a 0.6 m tail as thick as the neck.
        b.SX = 7, b.SY = 20, b.SZ = 10;
        b.sc = 1.0f;
        b.chest = {0.0f, 0.56f, 0.48f}, b.chestR = {0.13f, 0.16f, 0.15f};
        b.barrel = {0.0f, 0.84f, 0.47f}, b.barrelR = {0.13f, 0.30f, 0.13f};
        b.rump = {0.0f, 1.12f, 0.48f}, b.rumpR = {0.13f, 0.16f, 0.14f};
        b.thigh = {0.07f, 1.10f, 0.40f}, b.thighR = {0.06f, 0.12f, 0.13f};
        b.shoulder = {0.07f, 0.58f, 0.50f};
        b.topF = {0.07f, 0.58f, 0.38f}, b.footF = {0.07f, 0.56f, 0.03f};
        b.topH = {0.07f, 1.12f, 0.40f}, b.footH = {0.07f, 1.18f, 0.03f};
        b.l1F = 0.18f, b.l2F = 0.20f, b.l1H = 0.20f, b.l2H = 0.22f;
        b.rUpF = 0.05f, b.rLoF = 0.035f, b.rUpH = 0.06f, b.rLoH = 0.035f;
        b.shiftF = 0.35f, b.shiftH = 0.30f;
        b.bearLegs = false;
        b.neckBase = {0.0f, 0.44f, 0.58f}, b.head = {0.0f, 0.26f, 0.64f};
        b.neckR0 = 0.11f, b.neckR1 = 0.085f;
        b.skullR = {0.09f, 0.10f, 0.08f};
        b.snoutLen = 0.16f, b.snoutR0 = 0.05f, b.snoutR1 = 0.03f;
        b.tailBase = {0.0f, 1.24f, 0.50f}, b.tailLen = 0.60f;
        return b;
    }
    b.SX = 11, b.SY = 20, b.SZ = 25;
    b.sc = sp == kDoe ? 0.9f : 1.0f;
    if (sp == kCaribou) b.SX = 15, b.SY = 22, b.SZ = 30, b.sc = 1.1f;   // the deer at 1.1, antlers to 2.3 m
    b.chest = {0.0f, 0.74f, 0.77f}, b.chestR = {0.17f, 0.25f, 0.23f};
    b.barrel = {0.0f, 1.06f, 0.79f}, b.barrelR = {0.19f, 0.40f, 0.21f};
    b.rump = {0.0f, 1.42f, 0.81f}, b.rumpR = {0.16f, 0.22f, 0.18f};
    b.thigh = {0.09f, 1.40f, 0.72f}, b.thighR = {0.08f, 0.16f, 0.18f};
    b.shoulder = {0.10f, 0.68f, 0.86f};
    b.topF = {0.10f, 0.70f, 0.56f}, b.footF = {0.10f, 0.68f, 0.04f};
    b.topH = {0.10f, 1.40f, 0.64f}, b.footH = {0.10f, 1.48f, 0.04f};
    b.l1F = 0.27f, b.l2F = 0.29f, b.l1H = 0.30f, b.l2H = 0.40f;
    b.rUpF = 0.075f, b.rLoF = 0.05f, b.rUpH = 0.085f, b.rLoH = 0.05f;
    b.shiftF = 0.45f, b.shiftH = 0.35f;
    b.bearLegs = false;
    b.neckBase = {0.0f, 0.58f, 0.92f}, b.head = {0.0f, 0.30f, 1.30f};
    b.neckR0 = 0.13f, b.neckR1 = 0.09f;
    b.skullR = {0.085f, 0.13f, 0.10f};
    b.snoutLen = 0.20f, b.snoutR0 = 0.07f, b.snoutR1 = 0.055f;
    b.tailBase = {0.0f, 1.62f, 0.92f}, b.tailLen = 0.20f;
    return b;
}

// The body's walking height scale about its middle: the doe is the buck at 0.9,
// shrunk toward the centre of the grid so both stand on the same anchor.
inline constexpr float kMidY = 0.95f;
inline CV scaled(const Body &b, CV p) { return {p.x * b.sc, kMidY + (p.y - kMidY) * b.sc, p.z * b.sc}; }

// ---------------------------------------------------------------------------
// THE POSES: one function per species, (clip, frame) -> Pose.
// ---------------------------------------------------------------------------
inline void standFeet(const Body &b, Pose *p) {
    p->foot[0] = {-b.footF.x, b.footF.y, b.footF.z};
    p->foot[1] = {b.footF.x, b.footF.y, b.footF.z};
    p->foot[2] = {-b.footH.x, b.footH.y, b.footH.z};
    p->foot[3] = {b.footH.x, b.footH.y, b.footH.z};
}

inline Pose deerPose(const Body &b, int clip, int f) {
    Pose p;
    p.pivot = {0.0f, 1.40f, 0.64f};
    p.head = b.head;
    standFeet(b, &p);
    const ClipSpec cs = clipSpec(kBuck, clip);
    const float t = float(f) / float(std::max(1, cs.frames));
    const float ph = 2.0f * kPi * t;
    switch (clip) {
        case kClipWalk: {
            // LATERAL SEQUENCE: left hind, left fore, right hind, right fore,
            // a quarter apart. 16 frames at 16 fps is a 1.0 s stride; at the
            // table's 1.05 m/s the planted foot slides 0.65 m -- no skating.
            const float off[4] = {0.25f, 0.75f, 0.0f, 0.5f};
            for (int k = 0; k < 4; ++k) {
                float dy = 0.0f, dz = 0.0f;
                gaitFoot(t + off[k], 0.62f, 0.64f, k < 2 ? 0.13f : 0.11f, &dy, &dz);
                p.foot[k].y += dy, p.foot[k].z += dz;
                p.shift[k] = dy * (k < 2 ? b.shiftF : b.shiftH);
            }
            p.off = {0.012f * std::sin(ph), 0.0f, 0.012f * std::cos(2.0f * ph)};
            p.head = b.head + CV{0.0f, -0.02f * std::cos(2.0f * ph), -0.02f * std::cos(2.0f * ph)};
            p.hPitch = -0.05f;
            p.tail = 0.1f;
            break;
        }
        case kClipRun: {
            // THE STOT: all four together, a fifth of the cycle on the ground
            // and the rest in the air. 12 frames at 24 fps is 0.5 s a bound;
            // at 6.5 m/s that is 3.25 m, of which the 0.65 m stance slide is
            // the fifth the feet are down for.
            const float duty = 0.2f;
            const float off[4] = {0.04f, 0.04f, 0.0f, 0.0f};
            float heave = 0.0f, pitch = 0.0f;
            {
                const float tt = t - std::floor(t);
                if (tt < duty) {
                    heave = -0.06f * std::sin(kPi * tt / duty);
                } else {
                    const float u = (tt - duty) / (1.0f - duty);
                    heave = 0.34f * std::sin(kPi * u);
                    pitch = 0.12f * std::cos(kPi * u);
                }
            }
            for (int k = 0; k < 4; ++k) {
                float dy = 0.0f, dz = 0.0f;
                gaitFoot(t + off[k], duty, 0.64f, 0.0f, &dy, &dz);
                const float tt = t + off[k] - std::floor(t + off[k]);
                const float air = tt < duty ? 0.0f : std::sin(kPi * (tt - duty) / (1.0f - duty));
                p.foot[k].y += dy;
                p.foot[k].z += std::max(0.0f, heave) * (tt < duty ? 0.0f : 1.0f) + 0.10f * air;
                p.shift[k] = dy * (k < 2 ? b.shiftF : b.shiftH);
            }
            p.off = {0.0f, 0.0f, heave};
            p.pitch = pitch;
            p.head = b.head + CV{0.0f, 0.02f, 0.04f};
            p.hPitch = 0.05f;
            p.tail = 0.7f;
            p.earBack = 0.6f;
            break;
        }
        case kClipIdle: {
            // STANDING, LOOKING ABOUT: the head turns one way, holds, turns the
            // other; an ear flicks, the tail twitches, the weight shifts.
            p.hYaw = 0.55f * std::clamp(1.6f * std::sin(ph), -1.0f, 1.0f);
            p.hPitch = 0.05f + 0.04f * std::sin(2.0f * ph);
            p.earBack = (f == 6 || f == 7) ? 0.8f : (f == 13 ? 0.4f : 0.0f);
            p.tail = (f == 10 || f == 11) ? 0.6f : 0.05f;
            p.off = {0.012f * std::sin(ph), 0.0f, 0.0f};
            break;
        }
        case kClipGraze: {
            // HEAD DOWN, CROPPING: the neck's root lowers, the body tips a
            // little onto the forehand, one forefoot is set ahead, and the
            // muzzle nibbles along the ground -- with a lift of the head to tear
            // a mouthful off at the middle of the cycle.
            p.pitch = -0.05f;
            p.neckDrop = 0.10f;
            const float tear = (f >= 6 && f <= 7) ? 0.05f : 0.0f;
            p.head = {0.02f * std::sin(ph), 0.30f, 0.24f + 0.025f * std::sin(2.0f * ph) + tear};
            p.hPitch = -1.30f;
            p.hYaw = 0.15f * std::sin(ph);
            p.foot[0].y -= 0.10f;
            p.shift[0] = -0.10f * b.shiftF;
            p.earBack = (f == 3) ? 0.5f : 0.1f;
            p.tail = (f == 9) ? 0.5f : 0.05f;
            break;
        }
        case kClipDrink: {
            // HEAD DOWN AND FORWARD TO THE WATER, forefeet splayed, lapping.
            p.pitch = -0.07f;
            p.neckDrop = 0.12f;
            p.head = {0.0f, 0.18f + 0.01f * std::sin(2.0f * ph), 0.20f + 0.015f * std::sin(2.0f * ph)};
            p.hPitch = -1.00f;
            p.foot[0].y -= 0.12f, p.foot[0].x -= 0.04f;
            p.foot[1].y -= 0.05f, p.foot[1].x += 0.04f;
            p.shift[0] = -0.12f * b.shiftF, p.shift[1] = -0.05f * b.shiftF;
            p.earBack = 0.2f + ((f == 8) ? 0.4f : 0.0f);
            p.tail = 0.05f;
            break;
        }
        case kClipAlert: {
            // THE FREEZE: the head comes up high, the ears swing forward, a
            // forefoot stamps; then it holds, ears twitching, watching you.
            const float up = smooth01(float(f) / 3.0f);
            p.head = b.head + CV{0.0f, 0.06f * up, 0.12f * up};
            p.hPitch = 0.10f * up;
            p.earBack = -0.3f * up + ((f == 6) ? 0.4f : 0.0f);
            p.tail = 0.5f * up;
            if (f == 2) p.foot[0].z += 0.10f, p.foot[0].y -= 0.03f;
            if (f >= 4) p.hYaw = 0.05f * std::sin(float(f - 4) * kPi * 0.5f);
            break;
        }
        default: break;
    }
    return p;
}

inline Pose bearPose(const Body &b, int clip, int f) {
    Pose p;
    p.pivot = {0.0f, 1.42f, 0.56f};
    p.head = b.head;
    p.hPitch = -0.12f;
    standFeet(b, &p);
    const ClipSpec cs = clipSpec(kBear, clip);
    const float t = float(f) / float(std::max(1, cs.frames));
    const float ph = 2.0f * kPi * t;
    switch (clip) {
        case kClipWalk: {
            // THE BEAR'S AMBLE: lateral sequence, a heavy roll from side to
            // side, the head carried low and swinging. 16 frames at 14 fps is
            // 1.14 s a stride; at 0.9 m/s the planted paw slides 0.67 m.
            const float off[4] = {0.25f, 0.75f, 0.0f, 0.5f};
            for (int k = 0; k < 4; ++k) {
                float dy = 0.0f, dz = 0.0f;
                gaitFoot(t + off[k], 0.65f, 0.66f, k < 2 ? 0.12f : 0.10f, &dy, &dz);
                p.foot[k].y += dy, p.foot[k].z += dz;
                p.shift[k] = dy * (k < 2 ? b.shiftF : b.shiftH);
            }
            p.off = {0.025f * std::sin(ph), 0.0f, 0.012f * std::cos(2.0f * ph)};
            p.head = b.head + CV{0.0f, 0.0f, -0.02f * std::cos(2.0f * ph)};
            p.hYaw = 0.08f * std::sin(ph);
            p.hPitch = -0.18f;
            break;
        }
        case kClipRun: {
            // THE GALLOP: hind pair then fore pair, a quarter of the cycle on
            // each foot, the spine rocking. 12 frames at 30 fps is 0.4 s a
            // stride; at 6.5 m/s the planted paw slides 0.65 m.
            const float off[4] = {0.45f, 0.53f, 0.0f, 0.08f};
            for (int k = 0; k < 4; ++k) {
                float dy = 0.0f, dz = 0.0f;
                gaitFoot(t + off[k], 0.25f, 0.64f, k < 2 ? 0.20f : 0.18f, &dy, &dz);
                p.foot[k].y += dy, p.foot[k].z += dz;
                p.shift[k] = dy * (k < 2 ? b.shiftF : b.shiftH);
            }
            p.pitch = 0.09f * std::sin(ph);
            p.pivot = {0.0f, 1.02f, 0.58f};
            p.off = {0.0f, 0.0f, 0.06f + 0.05f * std::sin(2.0f * ph + 0.3f)};
            p.head = b.head + CV{0.0f, -0.02f, 0.03f * std::sin(ph)};
            p.hPitch = -0.05f;
            p.earBack = 0.7f;
            break;
        }
        case kClipIdle: {
            // STANDING, NOSE WORKING: the head swings low from side to side,
            // lifting now and then to test the air.
            p.hYaw = 0.40f * std::sin(ph);
            p.hPitch = -0.10f + 0.14f * std::sin(2.0f * ph);
            p.head = b.head + CV{0.0f, 0.0f, 0.03f * std::sin(2.0f * ph)};
            p.off = {0.015f * std::sin(ph), 0.0f, 0.0f};
            break;
        }
        case kClipGraze: {
            // NOSING THE GROUND: grass, clover, whatever is down there.
            p.pitch = -0.04f;
            p.neckDrop = 0.06f;
            p.head = {0.03f * std::sin(ph), 0.24f, 0.20f + 0.03f * std::sin(2.0f * ph)};
            p.hPitch = -0.95f;
            p.hYaw = 0.22f * std::sin(ph);
            p.foot[1].y -= 0.08f;
            p.shift[1] = -0.08f * b.shiftF;
            break;
        }
        case kClipDrink: {
            p.pitch = -0.06f;
            p.neckDrop = 0.08f;
            p.head = {0.0f, 0.14f + 0.01f * std::sin(2.0f * ph), 0.14f + 0.02f * std::sin(2.0f * ph)};
            p.hPitch = -0.80f;
            p.foot[0].y -= 0.10f, p.foot[0].x -= 0.04f;
            p.foot[1].y -= 0.06f, p.foot[1].x += 0.04f;
            p.shift[0] = -0.10f * b.shiftF, p.shift[1] = -0.06f * b.shiftF;
            break;
        }
        case kClipAlert: {
            // REARING UP: the body pitches back onto the hind legs about the
            // hips, the forepaws come off the ground and hang in front of the
            // chest, and the head levels to look -- then it holds there,
            // swinging its nose to take the wind.
            const float r = smooth01(float(f) / 7.0f);
            p.pitch = 1.25f * r;
            p.crouch = r;
            p.hPitch = -0.12f - 1.0f * r + 0.25f * r;   // counter the body: face level, a little up
            if (f >= 8) {
                const float w = float(f - 8) * kPi * 0.5f;
                p.hPitch += 0.10f * std::sin(w);
                p.hYaw = 0.18f * std::sin(w + 0.7f);
            }
            break;
        }
        default: break;
    }
    return p;
}

// THE MUSKOX: the bear's walk, gallop, graze and drink on hooves -- and its
// own alert, which is not a rear-up but the stand: head down, horns forward,
// a forefoot pawing the snow, the head tossing now and then.
inline Pose oxPose(const Body &b, int clip, int f) {
    if (clip != kClipAlert) {
        Pose p = bearPose(b, clip, f);
        p.hPitch -= 0.08f;   // the head hangs lower than a bear's
        return p;
    }
    Pose p;
    p.pivot = {0.0f, 1.42f, 0.56f};
    standFeet(b, &p);
    const float r = smooth01(float(f) / 4.0f);
    p.pitch = -0.05f * r;
    p.neckDrop = 0.06f * r;
    p.head = b.head + CV{0.0f, -0.03f * r, -0.12f * r};
    p.hPitch = -0.20f - 0.40f * r;
    if (f >= 5) {
        const int k = (f - 5) % 4;   // paw: lift, scrape forward, drag back, set down
        static const float kPy[4] = {0.0f, -0.10f, 0.04f, 0.0f}, kPz[4] = {0.10f, 0.06f, 0.0f, 0.0f};
        p.foot[1].y += kPy[k], p.foot[1].z += kPz[k];
        p.shift[1] = kPy[k] * b.shiftF;
        p.hYaw = 0.12f * std::sin(float(f - 5) * kPi * 0.5f);
        if (f == 9) p.hPitch += 0.25f;   // the toss
    }
    return p;
}

// THE WALRUS: the bear's gait at a fraction of its stride (the flippers are
// short), a heavier roll, and its own alert -- the head reared up and back,
// tusks forward.
inline Pose walrusPose(const Body &b, int clip, int f) {
    if (clip == kClipAlert) {
        Pose p;
        p.pivot = {0.0f, 1.55f, 0.35f};
        standFeet(b, &p);
        const float r = smooth01(float(f) / 3.0f);
        p.pitch = 0.18f * r;
        p.head = b.head + CV{0.0f, 0.02f * r, 0.14f * r};
        p.hPitch = 0.30f * r;
        if (f >= 4) p.hYaw = 0.15f * std::sin(float(f - 4) * kPi * 0.5f);
        return p;
    }
    Pose p = bearPose(b, clip, f);
    Pose st;
    standFeet(b, &st);
    for (int k = 0; k < 4; ++k) {
        p.foot[k] = st.foot[k] + (p.foot[k] - st.foot[k]) * 0.4f;
        p.shift[k] *= 0.4f;
    }
    p.pivot = {0.0f, 1.10f, 0.40f};
    p.off = CV{p.off.x * 1.4f, p.off.y, p.off.z * 0.5f};
    p.hPitch += 0.05f;
    return p;
}

// THE FOX: the deer's walk, idle, graze, drink and freeze, and the bear's
// gallop for the run -- every foot's travel scaled to its short legs, the
// tail carried out behind rather than hanging.
inline Pose foxPose(const Body &b, int clip, int f) {
    Pose p = clip == kClipRun ? bearPose(b, clip, f) : deerPose(b, clip, f);
    Pose st;
    standFeet(b, &st);
    constexpr float kStride = 0.55f;
    for (int k = 0; k < 4; ++k) {
        p.foot[k] = st.foot[k] + (p.foot[k] - st.foot[k]) * kStride;
        p.shift[k] *= kStride;
    }
    p.off = p.off * 0.6f;
    if (clip == kClipRun) p.pivot = {0.0f, 0.84f, 0.47f};
    p.tail = clip == kClipRun ? 0.80f : std::max(p.tail, 0.40f);
    return p;
}

// THE SKUNK: the bear's amble and gallop on short legs (stride at half), the
// head carried low and nosing, the plume raised behind at `tail` 0.5 -- and its
// own alert, which is the WARNING: it turns to face you, humps its back, stamps
// its forefeet one after the other and throws the tail straight up.
inline Pose skunkPose(const Body &b, int clip, int f) {
    if (clip == kClipAlert) {
        Pose p;
        p.pivot = {0.0f, 1.02f, 0.40f};
        standFeet(b, &p);
        const float u = smooth01(float(f) / 3.0f);
        p.pitch = -0.06f * u;                  // the forehand down, the rump up
        p.off = {0.0f, 0.0f, 0.03f * u};       // the humped back
        p.head = b.head + CV{0.0f, 0.0f, -0.03f * u};
        p.hPitch = -0.10f;
        p.tail = 0.5f + 0.5f * u;              // straight up, fanned
        if (f >= 4) {
            const int k = (f - 4) % 4;        // stamp: left up, down, right up, down
            if (k == 0) p.foot[0].z += 0.07f;
            if (k == 2) p.foot[1].z += 0.07f;
            p.hYaw = 0.10f * std::sin(float(f - 4) * kPi * 0.5f);
        }
        return p;
    }
    Pose p = bearPose(b, clip, f);
    Pose st;
    standFeet(b, &st);
    constexpr float kStride = 0.50f;
    for (int k = 0; k < 4; ++k) {
        p.foot[k] = st.foot[k] + (p.foot[k] - st.foot[k]) * kStride;
        p.shift[k] *= kStride;
    }
    p.pivot = {0.0f, 0.74f, 0.41f};
    p.off = CV{p.off.x * 0.7f, p.off.y, p.off.z * 0.5f};
    p.pitch *= 0.6f;
    if (clip == kClipGraze) {
        // DIGGING: nose in the leaf litter, the forefeet scratching in turn
        p.head = {0.0f, 0.14f, 0.13f + 0.02f * std::sin(float(f) * kPi / 3.0f)};
        p.hPitch = -0.95f;
        const int k = f % 4;
        p.foot[0].y = st.foot[0].y - (k == 0 ? 0.08f : k == 1 ? 0.0f : 0.04f);
        p.foot[0].z = (k == 0) ? 0.05f : 0.03f;
        p.foot[1].y = st.foot[1].y - (k == 2 ? 0.08f : k == 3 ? 0.0f : 0.04f);
        p.foot[1].z = (k == 2) ? 0.05f : 0.03f;
    } else if (clip == kClipDrink) {
        p.head = {0.0f, 0.12f, 0.12f};
    } else {
        p.head = p.head + CV{0.0f, 0.0f, -0.04f};   // a low head, always nosing
    }
    p.tail = 0.5f;
    return p;
}

// THE MOOSE. Its walk is the deer's lateral sequence on legs twice as long,
// lifted high (a moose steps OVER deadfall); it does not gallop, it TROTS --
// diagonal pairs -- and that is its run. It BROWSES rather than grazes: head up
// in the branches, stripping twigs with a jerk of the head. To drink it splays
// its forelegs wide to get its head down. The alert is the head up, the ears
// forward and the hackles raised.
inline Pose moosePose(const Body &b, int clip, int f) {
    Pose p;
    p.pivot = {0.0f, 2.15f, 1.20f};
    p.head = b.head;
    standFeet(b, &p);
    const ClipSpec cs = clipSpec(kMoose, clip);
    const float t = float(f) / float(std::max(1, cs.frames));
    const float ph = 2.0f * kPi * t;
    switch (clip) {
        case kClipWalk: {
            const float off[4] = {0.25f, 0.75f, 0.0f, 0.5f};
            for (int k = 0; k < 4; ++k) {
                float dy = 0.0f, dz = 0.0f;
                gaitFoot(t + off[k], 0.62f, 1.25f, k < 2 ? 0.26f : 0.22f, &dy, &dz);
                p.foot[k].y += dy, p.foot[k].z += dz;
                p.shift[k] = dy * (k < 2 ? b.shiftF : b.shiftH);
            }
            p.off = {0.03f * std::sin(ph), 0.0f, 0.025f * std::cos(2.0f * ph)};
            p.head = b.head + CV{0.0f, 0.0f, -0.04f * std::cos(2.0f * ph)};
            p.hPitch = -0.10f;
            p.hYaw = 0.05f * std::sin(ph);
            break;
        }
        case kClipRun: {
            // THE TROT: left fore with right hind, then the other pair
            const float off[4] = {0.0f, 0.5f, 0.5f, 0.0f};
            for (int k = 0; k < 4; ++k) {
                float dy = 0.0f, dz = 0.0f;
                gaitFoot(t + off[k], 0.42f, 1.80f, k < 2 ? 0.34f : 0.30f, &dy, &dz);
                p.foot[k].y += dy, p.foot[k].z += dz;
                p.shift[k] = dy * (k < 2 ? b.shiftF : b.shiftH);
            }
            p.off = {0.0f, 0.0f, 0.06f * std::fabs(std::sin(ph))};
            p.head = b.head + CV{0.0f, -0.05f, 0.10f + 0.03f * std::sin(2.0f * ph)};
            p.hPitch = 0.05f;
            p.earBack = 0.5f;
            break;
        }
        case kClipIdle: {
            p.hYaw = 0.45f * std::clamp(1.6f * std::sin(ph), -1.0f, 1.0f);
            p.hPitch = -0.05f + 0.04f * std::sin(2.0f * ph);
            p.earBack = (f == 5 || f == 6) ? 0.7f : (f == 12 ? 0.3f : 0.0f);
            p.off = {0.02f * std::sin(ph), 0.0f, 0.0f};
            break;
        }
        case kClipGraze: {
            // BROWSING: the head goes UP into the branches, the lips strip the
            // twigs, and a jerk of the head tears them off
            const int k = f % 4;
            p.head = {0.03f * std::sin(ph), 0.46f, 2.18f + 0.06f * std::sin(2.0f * ph)};
            p.hPitch = 0.30f;
            p.hYaw = k == 2 ? 0.22f : (k == 3 ? 0.10f : 0.0f);
            p.pitch = 0.04f;
            p.earBack = (f == 7) ? 0.5f : 0.1f;
            break;
        }
        case kClipDrink: {
            // FORELEGS SPLAYED, THE HEAD DOWN TO THE WATER
            p.pitch = -0.12f;
            p.neckDrop = 0.20f;
            p.head = {0.0f, 0.36f + 0.02f * std::sin(2.0f * ph), 0.34f + 0.03f * std::sin(2.0f * ph)};
            p.hPitch = -1.10f;
            p.foot[0].x -= 0.18f, p.foot[1].x += 0.18f;
            p.foot[0].y -= 0.22f, p.foot[1].y -= 0.18f;
            p.shift[0] = -0.22f * b.shiftF, p.shift[1] = -0.18f * b.shiftF;
            break;
        }
        case kClipAlert: {
            const float up = smooth01(float(f) / 3.0f);
            p.head = b.head + CV{0.0f, 0.08f * up, 0.26f * up};
            p.hPitch = 0.12f * up;
            p.earBack = -0.35f * up;
            if (f >= 4) p.hYaw = 0.06f * std::sin(float(f - 4) * kPi * 0.5f);
            break;
        }
        default: break;
    }
    return p;
}

// THE PORCUPINE: the skunk's short-legged amble and gallop, a gnaw for the
// graze -- and its own alert: it turns its BACK to you (see Bunnies::behave),
// hunches, throws every quill up and lashes the tail from side to side.
inline Pose skunkPose(const Body &b, int clip, int f);
inline Pose porcPose(const Body &b, int clip, int f) {
    if (clip == kClipAlert) {
        Pose p;
        p.pivot = {0.0f, 1.00f, 0.36f};
        standFeet(b, &p);
        const float u = smooth01(float(f) / 3.0f);
        p.quills = u;
        p.pitch = -0.08f * u;
        p.off = {0.0f, 0.0f, 0.02f * u};
        p.head = b.head + CV{0.0f, 0.02f, -0.06f * u};   // the head tucked down
        p.hPitch = -0.30f * u;
        p.tail = 0.35f;
        p.tailFlick = (f >= 4) ? ((f & 1) ? 1.0f : -1.0f) : 0.0f;   // the lash
        return p;
    }
    Pose p = skunkPose(b, clip, f);
    p.tail = 0.25f;
    if (clip == kClipGraze) {
        // GNAWING: head down to the bark or the root, the jaw working
        p.head = {0.0f, 0.16f, 0.16f + 0.015f * std::sin(float(f) * kPi / 2.0f)};
        p.hPitch = -0.70f;
    }
    return p;
}

// THE ARMADILLO: the skunk's amble and gallop, a snout-first rooting for the
// graze -- and the famous STARTLE: it jumps STRAIGHT UP, a metre in the world,
// legs dangling, before it runs.
inline Pose armaPose(const Body &b, int clip, int f) {
    if (clip == kClipAlert) {
        // THE CURL (user 2026-09-29): the head tucks down and back under the
        // front of the shell, the legs draw in under it, the tail wraps down,
        // and the shell sinks onto the ground -- a closed dome with nothing
        // soft showing. Closing 0-6, held at 7, opening 8-15 (the frames the
        // population plays while you stay near and after you go).
        Pose p;
        p.pivot = {0.0f, 0.97f, 0.25f};
        standFeet(b, &p);
        const float u = f <= 7 ? smooth01(float(f) / 7.0f) : 1.0f - smooth01(float(f - 8) / 7.0f);
        p.pitch = -0.22f * u;                        // the front of the shell rolls down
        p.off = {0.0f, 0.0f, -0.06f * u};            // and the whole of it settles
        p.head = b.head + CV{0.0f, 0.16f * u, -0.15f * u};
        p.hPitch = -1.5f * u;
        p.neckDrop = 0.08f * u;
        for (int k = 0; k < 4; ++k) {
            // the feet drawn in under the body, off the ground
            p.foot[k].y += (k < 2 ? 0.14f : -0.14f) * u;
            p.foot[k].z += 0.07f * u;
            p.foot[k].x *= 1.0f - 0.4f * u;
            p.shift[k] = (k < 2 ? 0.14f : -0.14f) * u * (k < 2 ? b.shiftF : b.shiftH);
        }
        p.earBack = u;
        p.tail = 0.75f * (1.0f - u);                 // down and under
        return p;
    }
    Pose p = skunkPose(b, clip, f);
    p.tail = 0.75f;   // trailing, the tip near the ground
    if (clip == kClipGraze) {
        // ROOTING: snout in the litter, the forefeet digging
        p.head = {0.02f * std::sin(float(f) * kPi / 3.0f), 0.16f, 0.10f};
        p.hPitch = -0.85f;
    }
    return p;
}

// THE COTTONTAIL'S HOP, eleven frames, the population's own (Bunnies times it
// and lifts the airborne middle -- see kBunnyHopBake -- so the body is NOT
// raised here). Keyframes: crouched; the push (hind feet driving back, the
// forefeet reaching); stretched out in the air; the forefeet land; the hind
// feet swing past them; crouched again.
inline Pose rabbitPose(const Body &b, int clip, int f) {
    Pose p;
    p.pivot = {0.0f, 0.84f, 0.26f};
    p.head = b.head;
    standFeet(b, &p);
    // -- SITTING (user 2026-09-29: "give all the life in the list dynamic
    //    animations") -- three things a sitting rabbit does ------------------
    if (clip == kClipIdle || clip == kClipGraze || clip == kClipDrink) {
        const float t = float(f) / 12.0f, ph = 2.0f * kPi * t;
        if (clip == kClipIdle) {
            // UP ON ITS HAUNCHES, LOOKING ROUND: the forehand lifts, the ears
            // stand, the head sweeps one way and the other, the nose working
            p.pitch = 0.45f;
            p.crouch = 0.7f;
            p.hangY = -0.06f, p.hangZ = -0.14f;
            p.hPitch = -0.35f + 0.03f * std::sin(6.0f * ph);
            p.hYaw = 0.55f * std::clamp(1.5f * std::sin(ph), -1.0f, 1.0f);
            p.earBack = -0.2f + ((f == 7 || f == 8) ? 0.5f : 0.0f);
        } else if (clip == kClipGraze) {
            // NIBBLING: head down to the grass, the jaw working, an ear turning
            p.pitch = -0.06f;
            p.neckDrop = 0.05f;
            p.head = {0.0f, 0.14f, 0.18f + 0.012f * std::sin(4.0f * ph)};
            p.hPitch = -0.85f;
            p.earBack = (f >= 5 && f <= 7) ? 0.6f : 0.15f;
            p.hYaw = 0.10f * std::sin(ph);
        } else {
            // GROOMING: sat up, the forepaws drawn over the face and ears
            p.pitch = 0.60f;
            p.crouch = 1.0f;
            p.hangY = -0.14f, p.hangZ = 0.02f + 0.05f * std::sin(2.0f * ph);
            p.hPitch = -0.75f - 0.15f * std::sin(2.0f * ph);
            p.earBack = 0.4f + 0.3f * std::sin(ph);
        }
        return p;
    }
    struct Key { float fy, fz, hy, hz, pitch, ear; };
    static const Key kK[11] = {
        {0.00f, 0.00f, 0.00f, 0.00f, 0.00f, 0.0f},    // crouched
        {0.00f, 0.00f, 0.00f, 0.00f, 0.02f, 0.0f},
        {-0.04f, 0.02f, 0.04f, 0.00f, -0.06f, 0.1f},  // gathering
        {-0.12f, 0.08f, 0.14f, 0.00f, -0.18f, 0.3f},  // the push
        {-0.20f, 0.08f, 0.22f, 0.05f, -0.12f, 0.6f},  // stretched out
        {-0.22f, 0.05f, 0.22f, 0.08f, -0.06f, 0.6f},
        {-0.18f, 0.02f, 0.14f, 0.10f, 0.02f, 0.5f},
        {-0.12f, 0.00f, 0.02f, 0.10f, 0.10f, 0.4f},   // the forefeet down
        {-0.06f, 0.00f, -0.10f, 0.06f, 0.14f, 0.2f},  // the hind feet swing past
        {-0.02f, 0.00f, -0.04f, 0.02f, 0.06f, 0.1f},
        {0.00f, 0.00f, 0.00f, 0.00f, 0.00f, 0.0f},
    };
    const Key &k = kK[std::clamp(f, 0, 10)];
    for (int q = 0; q < 2; ++q) {
        p.foot[q].y += k.fy, p.foot[q].z += k.fz;
        p.shift[q] = k.fy * b.shiftF;
        p.foot[2 + q].y += k.hy, p.foot[2 + q].z += k.hz;
        p.shift[2 + q] = k.hy * b.shiftH;
    }
    p.pitch = k.pitch;
    p.earBack = k.ear;
    p.hPitch = -k.pitch * 0.6f;
    return p;
}

inline Pose squirrelPose(const Body &b, int clip, int f);
// THE MOUSE: the squirrel's hop and bound, sit-up and forage and freeze, on a
// mouse's body -- and its long thin tail trails rather than curling up the back.
inline Pose mousePose(const Body &b, int clip, int f) {
    Pose p = squirrelPose(b, clip, f);
    p.tail = clip == kClipRun ? 0.55f : 0.35f;
    p.tailFlick = 0.0f;
    // SAT UP ON ITS HAUNCHES (user 2026-09-29: "adjust the mouse when its
    // standing up. it doesnt look right"). The squirrel's pivot is level with
    // the middle of the rump, so tipping the body up about it LIFTED the rump
    // 0.2 m and left the whole mouse on two straight, thin hind legs -- a
    // stalk. A mouse sits ON its rump: the tip is about the rump's underside,
    // and the hind feet fold forward flat beneath it, heels under the seat.
    if (clip == kClipIdle || clip == kClipAlert) {
        const float u = clip == kClipIdle ? 1.0f : smooth01(float(f) / 2.0f);
        p.pivot = {0.0f, 0.80f, 0.12f};
        if (clip == kClipAlert) p.pitch = 1.15f * u, p.hPitch = -1.15f * u + 0.10f;
        for (int k = 2; k < 4; ++k) p.foot[k].y -= 0.12f * u;
    }
    if (clip == kClipIdle) {
        // SAT UP, WASHING ITS FACE: the paws go over the muzzle and back
        const float ph = 2.0f * kPi * float(f) / 16.0f;
        p.hangY = -0.12f, p.hangZ = 0.0f + 0.05f * std::sin(2.0f * ph);
        p.hPitch = -1.05f + 0.10f - 0.12f * std::sin(2.0f * ph);
    }
    return p;
}

// THE SQUIRREL: it does not walk, it HOPS -- the forefeet land together, the
// long hind feet come down past them, and it goes again. The walk is a short
// hop and the run the full bound, the back flexing and the tail streaming out
// behind. At rest it SITS UP on its haunches, forepaws to its chest, tail
// curled up its back, nibbling and looking about; alarmed, it rises tall and
// flicks the tail. See Bunnies::climbStep for the trees.
inline Pose squirrelPose(const Body &b, int clip, int f) {
    Pose p;
    p.pivot = {0.0f, 0.98f, 0.30f};
    p.head = b.head;
    standFeet(b, &p);
    // the forepaws, sat up: held against the chest, just under the chin
    p.hangY = -0.10f, p.hangZ = -0.12f;
    const ClipSpec cs = clipSpec(kSquirrel, clip);
    const float t = float(f) / float(std::max(1, cs.frames));
    const float ph = 2.0f * kPi * t;
    switch (clip) {
        case kClipWalk:
        case kClipRun: {
            const bool run = clip == kClipRun;
            // THE BOUND: fore pair, then the hind pair landing ahead of them
            const float duty = run ? 0.25f : 0.40f, L = run ? 0.60f : 0.30f, lift = run ? 0.12f : 0.08f;
            const float off[4] = {0.50f, 0.54f, 0.0f, 0.04f};
            for (int k = 0; k < 4; ++k) {
                float dy = 0.0f, dz = 0.0f;
                gaitFoot(t + off[k], duty, L, lift, &dy, &dz);
                p.foot[k].y += dy, p.foot[k].z += dz;
                p.shift[k] = dy * (k < 2 ? b.shiftF : b.shiftH);
            }
            p.pitch = (run ? 0.18f : 0.10f) * std::sin(ph);
            p.pivot = {0.0f, 0.70f, 0.37f};
            p.off = {0.0f, 0.0f, (run ? 0.10f : 0.04f) * std::max(0.0f, std::sin(ph + 0.4f))};
            p.hPitch = -0.05f;
            p.tail = run ? 0.25f : 0.90f;
            p.tailFlick = run ? 0.0f : 0.15f * std::sin(ph);
            p.earBack = run ? 0.5f : 0.0f;
            break;
        }
        case kClipIdle: {
            // SAT UP: the body swings up about the hips to near vertical, the
            // face level, the paws at the chest working at something
            p.pitch = 1.05f;
            p.crouch = 1.0f;
            p.hPitch = -1.05f + 0.15f + 0.08f * std::sin(2.0f * ph);
            p.hYaw = 0.55f * std::clamp(1.4f * std::sin(ph), -1.0f, 1.0f);
            p.head = b.head + CV{0.0f, 0.0f, 0.015f * std::sin(4.0f * ph)};   // nibbling
            p.tail = 1.0f;
            p.tailFlick = (f == 10 || f == 11) ? 0.6f : 0.0f;
            break;
        }
        case kClipGraze: {
            // FORAGING: nose to the ground, the forepaws turning the litter over
            p.pitch = -0.08f;
            p.neckDrop = 0.06f;
            p.head = {0.0f, 0.16f, 0.14f + 0.02f * std::sin(2.0f * ph)};
            p.hPitch = -0.85f;
            const int k = f % 4;
            p.foot[0].y -= (k == 0) ? 0.06f : 0.02f, p.foot[0].z += (k == 0) ? 0.04f : 0.0f;
            p.foot[1].y -= (k == 2) ? 0.06f : 0.02f, p.foot[1].z += (k == 2) ? 0.04f : 0.0f;
            p.tail = 0.85f;
            break;
        }
        case kClipDrink: {
            p.pitch = -0.08f;
            p.neckDrop = 0.06f;
            p.head = {0.0f, 0.12f, 0.12f};
            p.hPitch = -0.80f;
            p.tail = 0.80f;
            break;
        }
        case kClipAlert: {
            // UP TALL, STARING, THE TAIL GOING: the flick is the alarm
            const float u = smooth01(float(f) / 2.0f);
            p.pitch = 1.20f * u;
            p.crouch = u;
            p.hPitch = -1.20f * u + 0.10f;
            p.tail = 1.0f;
            p.tailFlick = (f >= 2) ? ((f & 1) ? 0.9f : -0.9f) : 0.0f;
            p.earBack = -0.2f * u;
            break;
        }
        default: break;
    }
    return p;
}

// -- THE BOUNDARY WATERS' POSES ------------------------------------------------

// THE WHITE-TAILED DEER: the mule deer's walk, idle, graze and drink -- but it
// does not stot, it GALLOPS (the bear's footfall on its own long legs), head up
// and the white FLAG straight up behind; and its alert adds the head-bob and a
// half-raised tail to the stamp. At rest the tail hangs, brown side out.
inline Pose whitetailPose(const Body &b, int clip, int f) {
    if (clip == kClipRun) {
        Pose p = bearPose(b, clip, f);
        p.pivot = {0.0f, 1.06f, 0.79f};
        p.head = b.head + CV{0.0f, 0.0f, 0.04f};
        p.hPitch = 0.10f;
        p.tail = 1.0f;
        p.earBack = 0.5f;
        return p;
    }
    Pose p = deerPose(b, clip, f);
    if (clip == kClipAlert) {
        p.tail = 0.3f + 0.4f * smooth01(float(f) / 3.0f);
        if (f >= 5) p.head = p.head + CV{0.0f, 0.0f, (f & 1) ? -0.07f : 0.02f};   // the bob
    } else {
        p.tail = std::min(p.tail, 0.12f);
    }
    return p;
}

// THE WOLF: the deer's walk on its own long legs at three-quarters of the
// stride, the bear's gallop, the head carried low as it travels and the tail
// low -- straight out behind at the run, level when it stops and STARES (the
// alert: head low, ears pricked forward, fixed on you).
inline Pose wolfPose(const Body &b, int clip, int f) {
    Pose p = clip == kClipRun ? bearPose(b, clip, f) : deerPose(b, clip, f);
    Pose st;
    standFeet(b, &st);
    constexpr float kStride = 0.75f;
    for (int k = 0; k < 4; ++k) {
        p.foot[k] = st.foot[k] + (p.foot[k] - st.foot[k]) * kStride;
        p.shift[k] *= kStride;
    }
    p.off = p.off * 0.7f;
    if (clip == kClipRun) p.pivot = {0.0f, 0.82f, 0.61f};
    if (clip == kClipWalk) {
        p.head = p.head + CV{0.0f, 0.0f, -0.06f};
        p.hPitch -= 0.10f;
    }
    if (clip == kClipAlert) {
        const float u = smooth01(float(f) / 3.0f);
        p.head = b.head + CV{0.0f, -0.02f, -0.07f * u};
        p.hPitch = -0.15f * u;
        p.earBack = -0.35f * u;
        p.foot[0].z = st.foot[0].z, p.foot[0].y = st.foot[0].y;   // no stamp: it stands and watches
    }
    p.tail = clip == kClipRun ? 0.55f : clip == kClipAlert ? 0.45f : 0.12f;
    return p;
}

// THE BEAVER: the skunk's amble, low and humped, the paddle trailing flat on
// the ground; it sits up on its haunches to groom, gnaws with its head up at a
// stem, and its alarm is the famous TAIL SLAP -- the paddle up over the back,
// then brought down hard -- before it bolts for the water.
inline Pose beaverPose(const Body &b, int clip, int f) {
    if (clip == kClipAlert) {
        Pose p;
        p.pivot = {0.0f, 1.00f, 0.32f};
        standFeet(b, &p);
        const float up = f <= 3 ? smooth01(float(f) / 3.0f) : 0.0f;   // raised 0-3, SLAPPED at 4
        p.tail = 0.95f * up;
        p.pitch = -0.08f;
        p.off = {0.0f, 0.0f, f == 4 ? -0.02f : 0.01f};   // the jolt of the slap
        p.head = b.head + CV{0.0f, 0.0f, -0.03f};
        p.hPitch = -0.10f;
        p.earBack = 0.3f;
        return p;
    }
    Pose p = skunkPose(b, clip, f);
    p.pivot = {0.0f, 0.70f, 0.34f};
    p.tail = clip == kClipRun ? 0.12f : 0.0f;
    if (clip == kClipIdle) {
        // SAT UP ON THE PADDLE, the forepaws working over the face and fur
        const float ph = 2.0f * kPi * float(f) / 16.0f;
        p.pivot = {0.0f, 1.00f, 0.18f};
        p.pitch = 0.55f;
        p.crouch = 0.8f;
        p.hangY = -0.06f, p.hangZ = -0.10f + 0.05f * std::sin(2.0f * ph);
        p.head = b.head;
        p.hPitch = -0.50f + 0.08f * std::sin(2.0f * ph);
        p.tail = 0.0f;
    } else if (clip == kClipGraze) {
        // GNAWING: the head up and forward at a stem, the jaw working
        p.head = {0.0f, 0.14f, 0.36f + 0.012f * std::sin(float(f) * kPi / 2.0f)};
        p.hPitch = 0.25f;
    }
    return p;
}

// THE SNOWSHOE HARE: the cottontail's hop (the population's own keys) and its
// sitting clips; the run is the same hop stretched half again and played fast;
// and alarmed it does what a hare does first -- FREEZES, pressed flat, ears up.
inline Pose harePose(const Body &b, int clip, int f) {
    if (clip == kClipAlert) {
        Pose p;
        p.pivot = {0.0f, 0.84f, 0.26f};
        standFeet(b, &p);
        p.head = b.head + CV{0.0f, 0.02f, -0.03f};
        p.pitch = -0.05f;
        p.off = {0.0f, 0.0f, -0.03f};
        p.earBack = -0.25f;
        p.hPitch = 0.05f + (f >= 5 ? 0.03f * float(f & 1) : 0.0f);   // the nose working
        return p;
    }
    Pose p = rabbitPose(b, clip == kClipRun ? int(kClipWalk) : clip, f);
    if (clip == kClipRun) {
        Pose st;
        standFeet(b, &st);
        for (int k = 0; k < 4; ++k) {
            p.foot[k] = st.foot[k] + (p.foot[k] - st.foot[k]) * 1.5f;
            p.shift[k] *= 1.5f;
        }
        p.pitch *= 1.3f;
        p.earBack = 0.9f;
    }
    return p;
}

// THE CHIPMUNK: the squirrel's hop, sit-up, forage and freeze -- and it runs
// with the thin tail held straight UP, where the squirrel's streams behind.
inline Pose chipPose(const Body &b, int clip, int f) {
    Pose p = squirrelPose(b, clip, f);
    if (clip == kClipRun) p.tail = 1.0f, p.tailFlick = 0.0f;
    return p;
}

// ---------------------------------------------------------------------------
// THE RUFFED GROUSE, GROWN FROM CODE -- the penguin's route: a bird is not a
// quadruped, so it has its own pose and its own frame, on the same clips.
//
// Bonasa umbellus, 40-50 cm: a chunky, chicken-shaped ground bird, mottled
// grey-brown, a small crest, a black RUFF of feathers on each side of the neck,
// and a FAN of a tail -- barred, with a broad black band near its end and a pale
// tip. It walks with the head bobbing, pecks at buds, and its display is the one
// every hunter knows: the fan up and spread, the ruff flared, the crest raised.
// Modelled in its own metres, drawn at 2.5 (see sizeOf).
// ---------------------------------------------------------------------------
struct GrousePose {
    float lean = 0.0f, bob = 0.0f;          // the body tipped forward about the feet, and lifted
    float headY = 0.0f, headZ = 0.0f;       // the head's bob, along the body and up
    float hPitch = 0.0f, hYaw = 0.0f;
    float display = 0.0f;                   // 0 going about .. 1 the full display
    float footY[2] = {0.0f, 0.0f}, footZ[2] = {0.0f, 0.0f};
};

inline GrousePose grousePose(int clip, int f, int frames) {
    GrousePose p;
    const float t = float(f) / float(std::max(1, frames));
    const float ph = 2.0f * kPi * t;
    switch (clip) {
        case kClipWalk:
        case kClipRun: {
            // THE HEAD BOBS WITH THE STEP: thrust forward as a foot lifts, held
            // still in space while the body walks up under it
            const bool run = clip == kClipRun;
            const float stepL = run ? 0.12f : 0.07f;
            for (int k = 0; k < 2; ++k) {
                const float u = std::sin(ph + (k ? kPi : 0.0f));
                p.footY[k] = -stepL * 0.5f * u;
                p.footZ[k] = std::max(0.0f, u) * (run ? 0.035f : 0.025f);
            }
            p.headY = (run ? -0.012f : -0.022f) * std::cos(2.0f * ph);
            p.lean = run ? 0.28f : 0.04f;
            p.bob = 0.006f * std::fabs(std::cos(ph));
            p.hPitch = run ? 0.25f : 0.0f;
            break;
        }
        case kClipIdle: {
            p.hYaw = 0.7f * std::clamp(1.5f * std::sin(ph), -1.0f, 1.0f);
            p.hPitch = 0.10f * std::sin(2.0f * ph);
            p.display = (f >= 9 && f <= 11) ? 0.15f : 0.0f;   // a flick of the tail
            break;
        }
        case kClipGraze:
        case kClipDrink: {
            // PECKING: tipped forward, the bill down to the buds, twice a cycle
            const float u = 0.5f - 0.5f * std::cos(2.0f * ph);
            p.lean = 0.35f + 0.15f * u;
            p.hPitch = -0.6f - 0.4f * u;
            p.headY = -0.01f * u;
            break;
        }
        case kClipAlert: {
            // THE DISPLAY: the fan swings up and opens, the ruff flares, the
            // crest lifts; then it holds there, strutting, the fan shivering
            p.display = smooth01(float(f) / 5.0f);
            p.lean = -0.10f * p.display;
            p.hPitch = 0.20f * p.display;
            p.headZ = 0.015f * p.display;
            if (f >= 6) {
                p.hYaw = 0.25f * std::sin(float(f - 6) * kPi / 3.0f);
                p.footZ[(f / 2) & 1] = 0.02f;
                p.display = 0.95f + 0.05f * float(f & 1);
            }
            break;
        }
        default: break;
    }
    // THE FAN IS ALWAYS OPEN (user 2026-09-30: "have the ruffed grouse open
    // its feathers contantly"): every clip wears the full display -- fan up
    // and spread, ruff flared -- shivering a little frame to frame
    p.display = 0.95f + 0.05f * float(f & 1);
    return p;
}

inline VoxModel grouseFrame(int clip, int f, int frames) {
    const GrousePose ps = grousePose(clip, f, frames);
    const float size = sizeOf(kGrouse), V = 0.1f / size;
    const float GX = 0.40f, GY = 0.68f, GZ = 0.52f;   // own metres: bill at y ~0.04, the fan back to 0.64
    const int SX = int(GX / V + 0.5f), SY = int(GY / V + 0.5f), SZ = int(GZ / V + 0.5f);
    const float cx = 0.5f * GX;
    const CV P0{cx, 0.30f, 0.0f};   // between the feet

    auto rotX = [](CV v, float a) { const float c = std::cos(a), s = std::sin(a); return CV{v.x, v.y * c - v.z * s, v.y * s + v.z * c}; };
    auto rotZ = [](CV v, float a) { const float c = std::cos(a), s = std::sin(a); return CV{v.x * c - v.y * s, v.x * s + v.y * c, v.z}; };
    // grid -> body: undo the bob and the lean (which tips the top toward -y)
    auto toBody = [&](CV p) { return rotX(p - P0 - CV{0.0f, 0.0f, ps.bob}, -ps.lean) + P0; };
    const float disp = std::clamp(ps.display, 0.0f, 1.0f);

    const CV bodyC{cx, 0.31f, 0.19f}, bodyR{0.085f, 0.15f, 0.09f};
    const CV breastC{cx, 0.20f, 0.18f}, breastR{0.078f, 0.09f, 0.085f};
    const CV neckRoot{cx, 0.17f, 0.24f};
    const CV headC = CV{cx, 0.10f + ps.headY, 0.29f + ps.headZ};
    const float headR = 0.040f;
    // the head's own frame, turned and tipped about the neck's root
    auto headL = [&](CV q) {   // body -> head-local (unturned)
        CV r = q - neckRoot;
        r = rotZ(r, -ps.hYaw);
        r = rotX(r, ps.hPitch);
        return r + neckRoot;
    };
    auto headW = [&](CV q) {   // head-local -> body, the inverse
        CV r = q - neckRoot;
        r = rotX(r, -ps.hPitch);
        r = rotZ(r, ps.hYaw);
        return r + neckRoot;
    };
    const CV headAt = headW(headC);
    const CV bill0{cx, 0.072f + ps.headY, 0.285f + ps.headZ}, bill1{cx, 0.046f + ps.headY, 0.276f + ps.headZ};
    const CV crestC{cx, 0.115f + ps.headY, 0.322f + ps.headZ + 0.015f * disp};
    // the fan: its root, the line down its middle and its half-angle, from
    // closed and trailing to spread and standing
    const CV fanRoot{cx, 0.39f, 0.21f};   // inside the rump: a sector's root is a point
    CV fanDir{0.0f, 1.0f - 0.80f * disp, -0.30f + 1.30f * disp};
    fanDir = fanDir * (1.0f / clen(fanDir));
    const CV fanSide{1.0f, 0.0f, 0.0f};
    const CV fanN{0.0f, fanDir.z, -fanDir.y};   // side x dir
    const float fanR = 0.17f + 0.03f * disp, fanHalf = 0.28f + 1.20f * disp;

    VoxModel m;
    m.sx = SX, m.sy = SY, m.sz = SZ;
    m.m.assign(size_t(SX) * SY * SZ, 0);
    int np = 0;
    auto add = [&](int r, int g, int b) {
        m.pal[size_t(np)] = {uint8_t(r), uint8_t(g), uint8_t(b), 255};
        return uint8_t(++np);
    };
    const uint8_t mott0 = add(122, 104, 86), mott1 = add(104, 88, 72), mott2 = add(140, 122, 100);
    const uint8_t bar = add(70, 58, 48), paleB = add(202, 188, 162), ruff = add(26, 22, 20);
    const uint8_t band = add(20, 18, 16), tip = add(176, 166, 150), billC = add(58, 50, 44);
    const uint8_t eyeC = add(12, 10, 10), comb = add(196, 96, 60), legC = add(150, 136, 116), toe = add(80, 70, 60);

    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const CV g{(float(x) + 0.5f) * V, (float(y) + 0.5f) * V, (float(z) + 0.5f) * V};
                const CV q = toBody(g);
                float dB = sdEllipsoid(q, bodyC, bodyR);
                dB = smin(dB, sdEllipsoid(q, breastC, breastR), 0.03f);
                const CV hq = headL(q);
                const float dN = sdCapsule(q, neckRoot, headAt, 0.042f, 0.034f);
                const float dH = clen(hq - headC) - headR;
                const float dBill = sdCapsule(hq, bill0, bill1, 0.012f, 0.006f);
                const float dC = sdEllipsoid(hq, crestC, CV{0.018f, 0.030f, 0.016f + 0.010f * disp});
                float dR = 1e9f;   // the ruffs
                for (int s = -1; s <= 1; s += 2)
                    dR = std::min(dR, sdEllipsoid(q, CV{cx + float(s) * (0.045f + 0.02f * disp), 0.15f, 0.235f},
                                                  CV{0.026f, 0.030f, 0.032f} * (1.0f + 0.9f * disp)));
                // the fan, a thin sector of a disc
                float dF = 1e9f;
                {
                    const CV r = q - fanRoot;
                    const float u = cdot(r, fanDir), v = cdot(r, fanSide), w = cdot(r, fanN);
                    const float rad = std::sqrt(u * u + v * v);
                    const float ang = std::fabs(std::atan2(v, std::max(1e-4f, u)));
                    dF = std::max(std::max(rad - fanR, (ang - fanHalf) * std::max(rad, 0.02f)), std::fabs(w) - 0.024f);
                    if (u < -0.01f) dF = std::max(dF, -u);
                    dF = std::min(dF, std::max(rad - 0.07f, std::fabs(w) - 0.03f));   // the base of the fan, solid
                }
                float d = smin(dB, dN, 0.02f);
                d = smin(d, dH, 0.015f);
                d = std::min(d, dBill);
                d = std::min(d, dC);
                d = std::min(d, dR);
                d = std::min(d, dF);
                if (d > 0.0f) continue;
                const float own[6] = {dB, dN, dH, dBill, dC, dR};
                int part = 0;
                for (int k = 1; k < 6; ++k)
                    if (own[k] < own[part]) part = k;
                if (dF < own[part]) part = 6;
                const float h = chash(x, y, z, 0x6A05u);
                uint8_t c = h < 0.45f ? mott0 : h < 0.8f ? mott1 : mott2;
                switch (part) {
                    case 0: {   // the body: pale and barred under the breast
                        if (q.z < bodyC.z - 0.02f && q.y < 0.30f) c = (int(q.z / 0.02f) & 1) ? paleB : bar;
                        else if (h > 0.92f) c = bar;
                        break;
                    }
                    case 3: c = billC; break;
                    case 5: c = ruff; break;
                    case 6: {   // barred, the black band near the end, the pale tip
                        const CV r = q - fanRoot;
                        const float rr = std::sqrt(cdot(r, fanDir) * cdot(r, fanDir) + cdot(r, fanSide) * cdot(r, fanSide)) / fanR;
                        c = rr > 0.86f ? tip : rr > 0.70f ? band : ((int(rr * 9.0f) & 1) ? mott1 : mott2);
                        break;
                    }
                    default: break;
                }
                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = c;
            }
    // the legs, feathered at the top, and the feet -- lines, so they never break
    auto put = [&](CV pb, uint8_t c) {
        const int x = int(std::floor(pb.x / V)), y = int(std::floor(pb.y / V)), z = int(std::floor(pb.z / V));
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return;
        m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = c;
    };
    auto toGrid = [&](CV b) { return rotX(b - P0, ps.lean) + P0 + CV{0.0f, 0.0f, ps.bob}; };
    for (int k = 0; k < 2; ++k) {
        const float sx = k ? 1.0f : -1.0f;
        const CV hip = toGrid(CV{cx + sx * 0.035f, 0.30f, 0.12f});
        const CV foot{cx + sx * 0.035f, 0.30f + ps.footY[k], 0.01f + ps.footZ[k]};
        const int n = 12;
        for (int i = 0; i <= n; ++i) {
            const float u = float(i) / float(n);
            put(hip + (foot - hip) * u, u < 0.4f ? legC : toe);
        }
        put(foot + CV{0.0f, -0.03f, 0.0f}, toe);
    }
    // the eyes, and the little red comb over each
    for (int s = -1; s <= 1; s += 2) {
        const CV e = CV{cx + float(s) * (headR - 0.004f), 0.095f + ps.headY, 0.297f + ps.headZ};
        put(toGrid(headW(e)), eyeC);
        if (disp > 0.5f) put(toGrid(headW(e + CV{0.0f, 0.004f, 0.012f})), comb);   // swollen only in the display
    }
    return m;
}

// ---------------------------------------------------------------------------
// THE RENDER: a pose into a voxel model.
// ---------------------------------------------------------------------------
enum Part : int {
    kPBody, kPNeck, kPHead, kPSnout, kPEar, kPUpLeg, kPLoLeg, kPFoot, kPTail, kPThigh, kPParts
};

// `vox` is the voxel it is grown at, in world metres (0.1, the game's; 0.01
// for the 1 cm rabbit test), and `yawRad` a turn BAKED INTO THE VOXELS -- the
// animal re-sampled at that heading, for a grid-locked draw that may only ever
// be turned by exact quarters (see Bunnies::put). `square` makes the grid's
// plan square so every such heading fits the same box.
inline VoxModel render(Species sp, const Pose &ps, float vox = 0.1f, float yawRad = 0.0f, bool square = false) {
    const Body b = bodyOf(sp);
    const bool polar = sp == kPolarBear, walrus = sp == kWalrus;
    const bool bear = sp == kBear || sp == kCub || polar || walrus;   // the bear's legs, paws and ears
    // THE BOUNDARY WATERS' (2026-09-30): the whitetail, the wolf (the fox's
    // brush and margins), the beaver, and the hare and chipmunk on the
    // cottontail's and the squirrel's shapes -- their own colours below.
    const bool wt = sp == kWhitetail || sp == kWhitetailBuck, wolf = sp == kWolf, beav = sp == kBeaver;
    const bool hare = sp == kHare, chip = sp == kChipmunk;
    const bool ox = sp == kMuskOx, fox = sp == kFox || sp == kRedFox || wolf, cari = sp == kCaribou;
    const bool deer = sp == kDoe || sp == kBuck;   // the mule deer's own markings
    const bool heavy = bear || ox;                  // the heavy neck, the round ears
    const bool rfox = sp == kRedFox, moose = sp == kMoose;
    const bool porc = sp == kPorcupine, arma = sp == kArmadillo, rab = sp == kRabbit || hare, mouse = sp == kMouse;
    const bool skunk = sp == kSkunk, squir = sp == kSquirrel || chip;
    const bool little = skunk || squir || porc || arma || rab || mouse || beav;   // (not `small`: a Windows macro)
    const bool plume = skunk || squir;                            // the polyline tails
    // the voxel, in the body's own metres -- see sizeOf
    const float size = sizeOf(sp);
    const float V = vox / size;
    const float res = 0.1f / vox;   // grid cells per 10 cm
    const int SX0 = int(float(b.SX) * size * res + 0.5f), SY0 = int(float(b.SY) * size * res + 0.5f);
    const int SZ = int(float(b.SZ) * size * res + 0.5f);
    const int SX = square ? std::max(SX0, SY0) : SX0, SY = square ? std::max(SX0, SY0) : SY0;
    const float cx = float(SX0) * 0.5f * V;
    // THE BAKED TURN: grid <-> the body's own (unturned) layout, about the plan's
    // centre. Identity at yaw 0 on an unsquared grid, which is every call but
    // the grid-locked rabbit's.
    const float cyaw = std::cos(yawRad), syaw = std::sin(yawRad);
    const float cbx = float(SX0) * 0.5f * V, cby = float(SY0) * 0.5f * V;
    const float cnx = float(SX) * 0.5f * V, cny = float(SY) * 0.5f * V;
    auto toBody = [&](CV g) {
        const float x = g.x - cnx, y = g.y - cny;
        return CV{cbx + x * cyaw - y * syaw, cby + x * syaw + y * cyaw, g.z};
    };
    auto toGrid = [&](CV q) {
        const float x = q.x - cbx, y = q.y - cby;
        return CV{cnx + x * cyaw + y * syaw, cny - x * syaw + y * cyaw, q.z};
    };
    const float y0 = polar ? 0.08f : little ? 0.04f : (heavy || fox) ? 0.02f : 0.08f;   // the grid's front margin
    const float ca = std::cos(ps.pitch), sa = std::sin(ps.pitch);

    // body-local -> grid: scale (the doe), pitch about the pivot, translate
    auto Bp = [&](CV l) {
        const CV s = scaled(b, l);
        const CV pv = scaled(b, ps.pivot);
        const CV r = s - pv;
        const CV q{r.x, r.y * ca + r.z * sa, r.z * ca - r.y * sa};
        return CV{cx + pv.x + q.x + ps.off.x, y0 + pv.y + q.y + ps.off.y, pv.z + q.z + ps.off.z};
    };
    auto Bd = [&](CV d) { return CV{d.x, d.y * ca + d.z * sa, d.z * ca - d.y * sa}; };
    // ...and back, for colouring by where on the body a voxel is
    auto Binv = [&](CV g) {
        const CV pv = scaled(b, ps.pivot);
        const CV q{g.x - cx - pv.x - ps.off.x, g.y - y0 - pv.y - ps.off.y, g.z - pv.z - ps.off.z};
        const CV r{q.x, q.y * ca - q.z * sa, q.z * ca + q.y * sa};
        const CV s = r + pv;
        return CV{s.x / b.sc, kMidY + (s.y - kMidY) / b.sc, s.z / b.sc};
    };
    auto G = [&](CV l) { const CV s = scaled(b, l); return CV{cx + s.x, y0 + s.y, s.z}; };   // ground-fixed

    // -- THE LEGS -----------------------------------------------------------
    struct Leg { CV top, knee, foot; float l1, l2, r1, r2; bool front; };
    Leg legs[4];
    for (int k = 0; k < 4; ++k) {
        const bool front = k < 2;
        const float side = (k % 2 == 0) ? -1.0f : 1.0f;
        Leg &L = legs[k];
        L.front = front;
        const CV top = front ? b.topF : b.topH;
        L.top = Bp({side * top.x, top.y + ps.shift[k], top.z});
        L.l1 = (front ? b.l1F : b.l1H) * b.sc;
        L.l2 = (front ? b.l2F : b.l2H) * b.sc;
        L.r1 = (front ? b.rUpF : b.rUpH) * b.sc;
        L.r2 = (front ? b.rLoF : b.rLoH) * b.sc;
        CV ft = G(ps.foot[k]);
        if (front && ps.crouch > 0.0f) {
            // the reared bear's forepaws hang in front of its chest
            const CV hang = L.top + CV{0.0f, ps.hangY, ps.hangZ};
            ft = ft * (1.0f - ps.crouch) + hang * ps.crouch;
        }
        L.foot = ft;
        // Which way the middle joint points: a deer's carpus and a bear's
        // knee FORWARD, a deer's hock and a bear's elbow BACK.
        const bool fwd = b.bearLegs ? !front : front;
        L.knee = ik(L.top, L.foot, L.l1, L.l2, CV{0.0f, fwd ? -1.0f : 1.0f, 0.0f});
    }

    // -- THE HEAD'S FRAME ---------------------------------------------------
    const CV nbL = b.neckBase + CV{0.0f, 0.0f, -ps.neckDrop};
    // the head swings about the neck's root when it turns
    CV hl = ps.head;
    {
        // about the vertical through the root; +yaw swings the nose toward +x
        const float cy = std::cos(ps.hYaw), sy = std::sin(ps.hYaw);
        const CV r = hl - nbL;
        hl = nbL + CV{r.x * cy - r.y * sy, r.x * sy + r.y * cy, r.z};
    }
    const CV H = Bp(hl);
    const float hp = ps.pitch + ps.hPitch, hy = ps.hYaw;
    const CV fw{std::cos(hp) * std::sin(hy), -std::cos(hp) * std::cos(hy), std::sin(hp)};
    const CV up{-std::sin(hp) * std::sin(hy), std::sin(hp) * std::cos(hy), std::cos(hp)};
    const CV sd{std::cos(hy), std::sin(hy), 0.0f};
    auto HL = [&](float lx, float ly, float lz) { return H + sd * (lx * b.sc) + fw * (ly * b.sc) + up * (lz * b.sc); };
    const CV NB = Bp(nbL);
    const CV poll = HL(0.0f, -0.08f, 0.02f);
    const CV snout0 = HL(0.0f, 0.05f, -0.01f), snout1 = HL(0.0f, b.snoutLen, bear ? -0.03f : -0.045f);

    // the ears: base, and the direction each leans
    CV earBase[2], earTip[2];
    for (int e = 0; e < 2; ++e) {
        const float s = e == 0 ? -1.0f : 1.0f;
        if (walrus) {
            // no ear flap at all: a pinhole, lost inside the skull
            earBase[e] = HL(s * 0.10f, -0.06f, 0.04f);
            earTip[e] = HL(s * 0.10f, -0.06f, 0.05f);
        } else if (polar) {
            // small and round, set low on a narrower skull
            earBase[e] = HL(s * 0.075f, -0.06f, 0.07f);
            earTip[e] = HL(s * 0.085f, -0.07f - 0.03f * ps.earBack, 0.11f);
        } else if (bear) {
            earBase[e] = HL(s * 0.085f, -0.05f, 0.10f);
            earTip[e] = HL(s * 0.10f, -0.07f - 0.04f * ps.earBack, 0.16f);
        } else if (ox) {
            // small, and low under the horns' boss -- mostly lost in the hair
            earBase[e] = HL(s * 0.12f, -0.08f, 0.02f);
            earTip[e] = HL(s * 0.16f, -0.10f, 0.03f);
        } else if (moose) {
            // BIG, out to the side, laid back when it trots
            const float bk = std::clamp(ps.earBack, -0.4f, 1.0f);
            earBase[e] = HL(s * 0.12f, -0.14f, 0.13f);
            earTip[e] = HL(s * (0.30f - 0.05f * bk), -0.18f - 0.12f * bk, 0.24f - 0.06f * bk);
        } else if (wolf) {
            // SHORT, POINTED and furred, set wide -- a wolf's, not a fox's
            earBase[e] = HL(s * 0.065f, -0.05f, 0.07f);
            earTip[e] = HL(s * 0.085f, -0.07f - 0.05f * ps.earBack, 0.17f);
        } else if (rfox) {
            // tall and POINTED, black-backed
            earBase[e] = HL(s * 0.055f, -0.03f, 0.07f);
            earTip[e] = HL(s * 0.075f, -0.05f - 0.05f * ps.earBack, 0.19f);
        } else if (beav) {
            // small and round, nearly lost in the fur
            earBase[e] = HL(s * 0.085f, -0.06f, 0.05f);
            earTip[e] = HL(s * 0.095f, -0.07f, 0.07f);
        } else if (porc) {
            // tiny, round, half lost in the fur
            earBase[e] = HL(s * 0.08f, -0.05f, 0.04f);
            earTip[e] = HL(s * 0.09f, -0.06f, 0.06f);
        } else if (arma) {
            // tall ovals, upright
            earBase[e] = HL(s * 0.04f, -0.05f, 0.06f);
            earTip[e] = HL(s * 0.06f, -0.07f - 0.03f * ps.earBack, 0.15f);
        } else if (mouse) {
            // BIG AND ROUND, standing off the head
            earBase[e] = HL(s * 0.06f, -0.05f, 0.07f);
            earTip[e] = HL(s * 0.085f, -0.06f - 0.02f * ps.earBack, 0.13f);
        } else if (rab) {
            // LONG, and laid back along the back as it leaps
            // (the snowshoe's a little shorter than the cottontail's)
            earBase[e] = HL(s * 0.04f, -0.06f, 0.08f);
            earTip[e] = HL(s * 0.07f, -0.14f - 0.12f * ps.earBack, (hare ? 0.31f : 0.36f) - 0.08f * ps.earBack);
        } else if (skunk) {
            // small, round and low on the head
            earBase[e] = HL(s * 0.06f, -0.05f, 0.06f);
            earTip[e] = HL(s * 0.07f, -0.06f - 0.02f * ps.earBack, 0.10f);
        } else if (squir) {
            // small, upright, a little tufted
            earBase[e] = HL(s * 0.05f, -0.05f, 0.07f);
            earTip[e] = HL(s * 0.06f, -0.06f - 0.03f * ps.earBack, 0.14f);
        } else if (fox) {
            // short and rounded, upright
            earBase[e] = HL(s * 0.06f, -0.04f, 0.07f);
            earTip[e] = HL(s * 0.075f, -0.05f - 0.04f * ps.earBack, 0.14f);
        } else if (wt) {
            // THE WHITETAIL'S: smaller than the mule deer's and carried higher
            earBase[e] = HL(s * 0.05f, -0.07f, 0.07f);
            const float bk = std::clamp(ps.earBack, -0.4f, 1.0f);
            earTip[e] = HL(s * (0.10f - 0.02f * bk), -0.06f - 0.12f * bk, 0.15f - 0.05f * bk);
        } else {
            // MULE ears: big, out and up, laid back when it runs
            earBase[e] = HL(s * 0.05f, -0.07f, 0.07f);
            const float bk = std::clamp(ps.earBack, -0.4f, 1.0f);
            earTip[e] = HL(s * (0.14f - 0.03f * bk), -0.05f - 0.14f * bk, 0.12f - 0.05f * bk);
        }
    }

    // -- THE PALETTE --------------------------------------------------------
    VoxModel m;
    m.sx = SX, m.sy = SY, m.sz = SZ;
    m.m.assign(size_t(SX) * SY * SZ, 0);
    int np = 0;
    auto add = [&](int r, int g, int bl) {
        m.pal[size_t(np)] = {uint8_t(r), uint8_t(g), uint8_t(bl), 255};
        return uint8_t(++np);
    };
    uint8_t coat[3], back[2], pale[2], white, dark, muzzle, nose, eye, earC, earRim, hoof, legC, antler, antlerTip;
    if (polar) {
        coat[0] = add(236, 230, 212), coat[1] = add(224, 217, 197), coat[2] = add(244, 240, 226);
        back[0] = add(230, 224, 204), back[1] = add(220, 212, 190);
        pale[0] = add(214, 206, 184), pale[1] = pale[0];
        white = coat[2];
        dark = add(40, 36, 34);
        muzzle = add(226, 218, 198);
        nose = add(18, 16, 16);
        eye = add(14, 12, 12);
        earC = coat[1], earRim = coat[1];
        hoof = dark, legC = coat[1];
        antler = antlerTip = coat[0];
    } else if (walrus) {
        coat[0] = add(166, 118, 96), coat[1] = add(154, 106, 86), coat[2] = add(176, 128, 104);
        back[0] = add(138, 96, 78), back[1] = add(128, 88, 72);
        pale[0] = add(184, 140, 116), pale[1] = add(174, 130, 108);
        white = add(226, 214, 188);                               // the tusks
        dark = add(92, 64, 54);                                   // the flippers
        muzzle = add(196, 158, 130);
        nose = add(70, 50, 44);
        eye = add(24, 18, 16);
        earC = coat[1], earRim = coat[1];
        hoof = dark, legC = dark;
        antler = antlerTip = white;
    } else if (bear) {
        coat[0] = add(34, 31, 30), coat[1] = add(26, 24, 24), coat[2] = add(42, 37, 34);
        back[0] = add(30, 27, 26), back[1] = add(22, 20, 20);
        pale[0] = add(38, 34, 32), pale[1] = pale[0];
        white = coat[1];
        dark = add(16, 15, 15);
        muzzle = add(148, 116, 82);
        nose = add(14, 12, 12);
        eye = add(56, 36, 22);
        earC = coat[0], earRim = coat[1];
        hoof = dark, legC = coat[1];
        antler = antlerTip = coat[0];
    } else if (ox) {
        coat[0] = add(58, 44, 34), coat[1] = add(48, 36, 28), coat[2] = add(66, 50, 38);
        back[0] = add(150, 128, 100), back[1] = add(136, 116, 90);   // the pale saddle
        pale[0] = add(40, 31, 25), pale[1] = add(34, 27, 22);        // the skirt, darkest
        white = add(200, 188, 164);                                  // the stockings
        dark = add(28, 24, 20);
        muzzle = add(128, 114, 96);
        nose = add(24, 20, 18);
        eye = add(14, 12, 10);
        earC = coat[1], earRim = coat[1];
        hoof = dark, legC = white;
        antler = add(208, 196, 170), antlerTip = add(64, 56, 46);    // the horns
    } else if (wolf) {
        // GRIZZLED: grey mottled with brown and black, a dark saddle down the
        // back, pale buff below and on the muzzle, tawny legs and ears
        coat[0] = add(132, 125, 114), coat[1] = add(114, 108, 99), coat[2] = add(152, 144, 131);
        back[0] = add(72, 68, 64), back[1] = add(58, 55, 52);
        pale[0] = add(214, 204, 186), pale[1] = add(198, 188, 170);
        white = add(226, 218, 202);
        dark = add(30, 28, 27);
        muzzle = add(200, 190, 172);
        nose = add(16, 14, 14);
        eye = add(10, 9, 9);   // black (user 2026-09-30: "make the eyes of the eagle and wolfs black")
        earC = add(150, 122, 94), earRim = back[0];
        hoof = dark, legC = add(168, 144, 112);
        antler = antlerTip = coat[0];
    } else if (beav) {
        // DARK BROWN, a little paler and warmer below; the paddle black and
        // scaled; the incisors ORANGE (see the teeth)
        coat[0] = add(96, 64, 42), coat[1] = add(84, 56, 37), coat[2] = add(108, 74, 48);
        back[0] = add(76, 50, 33), back[1] = add(68, 45, 30);
        pale[0] = add(128, 94, 66), pale[1] = add(118, 86, 60);
        white = add(214, 120, 40);   // (the teeth)
        dark = add(40, 32, 28);      // the webbed feet
        muzzle = add(70, 50, 38);
        nose = add(24, 20, 18);
        eye = add(10, 9, 9);
        earC = coat[1], earRim = coat[1];
        hoof = dark, legC = add(60, 44, 34);
        antler = add(46, 44, 44), antlerTip = add(62, 60, 58);   // (the paddle's scales)
    } else if (hare) {
        // SUMMER: grizzled rusty grey-brown, a dark line down the back, buff
        // flanks, a white belly, pale feet, BLACK-TIPPED ears
        coat[0] = add(138, 106, 76), coat[1] = add(124, 95, 69), coat[2] = add(150, 116, 84);
        back[0] = add(92, 70, 52), back[1] = add(84, 64, 48);
        pale[0] = add(236, 230, 218), pale[1] = add(224, 218, 204);
        white = add(238, 234, 226);
        dark = add(204, 194, 176);   // the snowshoes, pale
        muzzle = add(146, 116, 88);
        nose = add(110, 84, 74);
        eye = add(16, 12, 10);
        earC = add(144, 112, 82), earRim = add(28, 24, 22);
        hoof = dark, legC = add(170, 146, 118);
        antler = antlerTip = coat[0];
    } else if (chip) {
        // REDDISH-BROWN, the rump warmer; five dark stripes down the back with
        // pale ones between the outer pairs; a pale belly; a dark tail
        coat[0] = add(170, 108, 64), coat[1] = add(156, 98, 58), coat[2] = add(182, 118, 70);
        back[0] = add(46, 34, 28), back[1] = add(62, 46, 36);   // the dark stripes
        pale[0] = add(236, 226, 206), pale[1] = add(224, 212, 190);
        white = add(226, 208, 176);                             // the light stripes
        dark = add(52, 44, 38);
        muzzle = add(170, 120, 80);
        nose = add(44, 36, 32);
        eye = add(10, 9, 9);
        earC = add(160, 106, 66), earRim = coat[1];
        hoof = dark, legC = coat[1];
        antler = antlerTip = add(90, 64, 46);   // (the tail's fringe, dark)
    } else if (wt) {
        // REDDISH-BROWN SUMMER COAT, darker down the back, WHITE beneath, a
        // white throat, eye ring and band behind the black nose
        coat[0] = add(164, 104, 62), coat[1] = add(150, 94, 56), coat[2] = add(138, 86, 52);
        back[0] = add(124, 78, 46), back[1] = add(112, 70, 42);
        pale[0] = add(234, 228, 216), pale[1] = add(222, 216, 202);
        white = add(242, 240, 234);
        dark = add(28, 22, 20);
        muzzle = add(118, 80, 54);
        nose = add(20, 16, 14);
        eye = add(16, 13, 11);
        earC = add(150, 102, 66), earRim = add(60, 44, 34);
        hoof = add(44, 38, 34);
        legC = add(156, 108, 70);
        antler = add(170, 146, 110), antlerTip = add(222, 208, 178);
    } else if (rfox) {
        // FOX RED, a white throat, chest and tail tip, black "stockings" and
        // black backs to the ears
        coat[0] = add(198, 92, 40), coat[1] = add(184, 82, 34), coat[2] = add(210, 104, 48);
        back[0] = add(170, 74, 30), back[1] = add(158, 68, 28);
        pale[0] = add(242, 236, 224), pale[1] = add(230, 222, 208);
        white = add(246, 242, 234);
        dark = add(34, 26, 22);
        muzzle = coat[0];
        nose = add(20, 16, 14);
        eye = add(30, 20, 12);
        earC = add(42, 30, 24), earRim = earC;
        hoof = dark, legC = add(40, 30, 26);
        antler = antlerTip = coat[0];
    } else if (moose) {
        // NEAR-BLACK BROWN, darker on the back, the belly dark too, the legs
        // PALE grey-brown below the knee, a grey-brown muzzle
        coat[0] = add(66, 50, 38), coat[1] = add(56, 42, 32), coat[2] = add(76, 58, 44);
        back[0] = add(48, 37, 29), back[1] = add(42, 32, 26);
        pale[0] = add(60, 46, 36), pale[1] = add(52, 40, 32);
        white = add(190, 176, 150);
        dark = add(30, 24, 20);
        muzzle = add(92, 76, 62);
        nose = add(36, 30, 26);
        eye = add(14, 12, 10);
        earC = add(72, 58, 46), earRim = coat[1];
        hoof = add(34, 28, 24);
        legC = add(170, 156, 134);
        antler = add(184, 162, 122), antlerTip = add(224, 210, 178);
    } else if (porc) {
        // DARK BROWN FUR, and the quills: dark at the root, cream at the tip
        coat[0] = add(58, 46, 36), coat[1] = add(48, 38, 30), coat[2] = add(68, 54, 42);
        back[0] = add(76, 64, 52), back[1] = add(66, 56, 46);   // the quills' roots
        pale[0] = add(88, 72, 58), pale[1] = add(80, 66, 54);
        white = add(230, 220, 192);                              // ...and their tips
        dark = add(24, 20, 18);
        muzzle = add(36, 30, 26);
        nose = add(18, 16, 16);
        eye = add(10, 10, 10);
        earC = coat[1], earRim = coat[1];
        hoof = dark, legC = coat[1];
        antler = antlerTip = add(212, 200, 172);
    } else if (arma) {
        // THE ORIGINAL'S OWN COLOURS (user 2026-09-29: "adjust the color of the
        // armadillo to be the same color as the original"), read off
        // life/armadillo/walk/00.vox: a rosy red-brown shell (165,94,92 ..
        // 128,72,70), its bands the darkest of those (120,68,66), tan skin
        // beneath (178,135,118 .. 146,111,97) and a pink nose (243,154,174).
        coat[0] = add(158, 89, 87), coat[1] = add(150, 85, 83), coat[2] = add(165, 94, 92);
        back[0] = add(143, 81, 79), back[1] = add(135, 77, 75);
        pale[0] = add(173, 131, 114), pale[1] = add(162, 123, 107);
        white = add(178, 135, 118);
        dark = add(146, 111, 97);
        muzzle = add(167, 127, 111);
        nose = add(243, 154, 174);
        eye = add(0, 0, 0);
        earC = add(157, 119, 104), earRim = earC;
        hoof = dark, legC = add(162, 123, 107);
        antler = antlerTip = add(120, 68, 66);   // (the bands)
    } else if (mouse) {
        // THE ORIGINAL'S OWN COLOURS (life/desert_mouse/00.vox): grey above
        // (159 .. 111), tan below (178,135,118), pink ears and nose
        coat[0] = add(147, 147, 147), coat[1] = add(135, 135, 135), coat[2] = add(159, 159, 159);
        back[0] = add(123, 123, 123), back[1] = add(111, 111, 111);
        pale[0] = add(178, 135, 118), pale[1] = add(170, 128, 112);
        white = pale[0];
        dark = add(87, 87, 87);
        muzzle = coat[2];
        nose = add(243, 154, 174);
        eye = add(0, 0, 0);
        earC = nose, earRim = coat[1];
        hoof = dark, legC = pale[0];
        antler = antlerTip = add(99, 99, 99);   // (the tail)
    } else if (rab) {
        // AGOUTI grey-brown, darker along the back, a white belly and tail,
        // dark-rimmed ears
        coat[0] = add(146, 122, 96), coat[1] = add(132, 110, 86), coat[2] = add(158, 134, 106);
        back[0] = add(120, 98, 76), back[1] = add(110, 90, 70);
        pale[0] = add(230, 224, 212), pale[1] = add(218, 212, 200);
        white = add(240, 238, 232);
        dark = add(60, 48, 40);
        muzzle = add(150, 128, 104);
        nose = add(120, 90, 84);
        eye = add(16, 12, 10);
        earC = add(152, 128, 104), earRim = add(62, 50, 42);
        hoof = dark, legC = coat[1];
        antler = antlerTip = coat[0];
    } else if (skunk) {
        // BLACK, with the white: a blaze up the face, a cap on the head that
        // splits at the shoulders into two stripes down the back, and white
        // through the plume
        coat[0] = add(24, 24, 28), coat[1] = add(16, 16, 20), coat[2] = add(32, 31, 36);
        back[0] = coat[0], back[1] = coat[1];
        pale[0] = coat[1], pale[1] = coat[0];
        white = add(238, 237, 232);
        dark = add(12, 12, 14);
        muzzle = coat[0];
        nose = add(10, 10, 12);
        eye = add(8, 8, 10);
        earC = coat[1], earRim = coat[1];
        hoof = dark, legC = coat[1];
        antler = antlerTip = add(222, 221, 216);   // (the white's second shade)
    } else if (squir) {
        // A LIGHT BROWN (user 2026-09-29: "make the squirrel a lighter brown"),
        // richer down the back, a cream-white belly, the tail's fringe pale
        // buff -- it was grey
        // (a step darker than the first light brown, which the sun washed to cream)
        coat[0] = add(168, 124, 86), coat[1] = add(154, 112, 78), coat[2] = add(178, 134, 94);
        back[0] = add(140, 100, 68), back[1] = add(128, 92, 62);
        pale[0] = add(238, 230, 214), pale[1] = add(226, 218, 200);
        white = add(234, 216, 190);
        dark = add(52, 46, 42);
        muzzle = add(150, 146, 140);
        nose = add(44, 38, 36);
        eye = add(10, 9, 9);
        earC = add(172, 130, 94), earRim = coat[1];
        hoof = dark, legC = coat[1];
        antler = antlerTip = add(218, 198, 170);   // (the fringe's second shade)
    } else if (fox) {
        coat[0] = add(234, 237, 242), coat[1] = add(222, 227, 234), coat[2] = add(212, 218, 226);
        back[0] = add(214, 218, 226), back[1] = add(204, 210, 220);
        pale[0] = add(242, 244, 246), pale[1] = pale[0];
        white = add(246, 247, 249);
        dark = add(40, 36, 34);
        muzzle = add(236, 238, 242);
        nose = add(20, 18, 18);
        eye = add(16, 14, 12);
        earC = coat[1], earRim = coat[2];
        hoof = add(170, 168, 166), legC = coat[1];
        antler = antlerTip = coat[0];
    } else if (cari) {
        // THE WINTER COAT: grey-brown, a cream mane and neck, white rump and
        // belly, dark legs
        coat[0] = add(124, 106, 86), coat[1] = add(114, 97, 79), coat[2] = add(104, 89, 73);
        back[0] = add(96, 80, 64), back[1] = add(88, 73, 58);
        pale[0] = add(226, 220, 206), pale[1] = add(212, 206, 192);
        white = add(236, 232, 224);
        dark = add(40, 33, 28);
        muzzle = add(104, 90, 76);
        nose = add(30, 26, 22);
        eye = add(16, 14, 12);
        earC = coat[1], earRim = coat[2];
        hoof = add(44, 38, 34);
        legC = add(78, 63, 50);
        antler = add(196, 176, 140), antlerTip = add(228, 216, 192);
    } else {
        coat[0] = add(142, 118, 92), coat[1] = add(130, 107, 83), coat[2] = add(118, 97, 76);
        back[0] = add(110, 91, 72), back[1] = add(100, 83, 66);
        pale[0] = add(212, 202, 184), pale[1] = add(196, 186, 168);
        white = add(234, 230, 220);
        dark = add(30, 25, 22);
        muzzle = add(222, 216, 204);
        nose = add(26, 22, 20);
        eye = add(18, 15, 13);
        earC = add(134, 118, 100), earRim = add(70, 60, 52);
        hoof = add(44, 38, 34);
        legC = add(156, 128, 98);
        antler = add(176, 154, 118), antlerTip = add(216, 202, 172);
    }
    const uint8_t forehead = (deer || cari) ? add(cari ? 84 : 92, cari ? 68 : 76, cari ? 54 : 62)
                             : wt ? add(118, 78, 50) : coat[1];
    const uint8_t mane = cari ? add(218, 210, 194) : coat[0];   // the caribou's cream neck

    auto neckD = [&](CV p) {
        // a gentle arc from the withers to the poll, tapering
        const CV mid = (NB + poll) * 0.5f + CV{0.0f, 0.0f, heavy ? 0.02f : 0.05f};
        float best = 1e9f;
        CV prev = NB;
        for (int i = 1; i <= 8; ++i) {
            const float t = float(i) / 8.0f;
            const CV c = NB * ((1 - t) * (1 - t)) + mid * (2 * (1 - t) * t) + poll * (t * t);
            const float t0 = float(i - 1) / 8.0f;
            const float r0 = (b.neckR0 + (b.neckR1 - b.neckR0) * t0) * b.sc;
            const float r1 = (b.neckR0 + (b.neckR1 - b.neckR0) * t) * b.sc;
            best = std::min(best, sdCapsule(p, prev, c, r0, r1));
            prev = c;
        }
        return best;
    };
    const float rs = b.sc;
    const CV tail0 = Bp(b.tailBase);
    // THE WHITETAIL'S FLAG goes straight UP; the beaver's paddle lies flat
    // behind it at 0 and rises over its back at 1 (the slap)
    const float ta = -0.12f + 1.5f * ps.tail;
    const CV tailDir = wt ? Bd(CV{0.0f, 0.30f - 0.10f * ps.tail, -1.0f + 2.0f * ps.tail})
                     : beav ? Bd(CV{0.0f, std::cos(ta), std::sin(ta)})
                            : Bd(CV{0.0f, 0.25f + 0.55f * ps.tail, -1.0f + 1.1f * ps.tail});
    const float tdl = clen(tailDir);
    CV tail1 = tail0 + tailDir * (b.tailLen * b.sc / std::max(1e-3f, tdl));
    // -- THE SMALL ONES' TAILS ARE THEIR SHAPES, so a polyline, not one bone ---
    // The squirrel's: an S carried up the back at `tail` 1, streaming out
    // behind at 0, flicked sideways by tailFlick. The skunk's: a plume trailing
    // at 0, raised in an arc at 0.5 (how it walks), straight up and fanned at 1
    // (the warning). Five points, body-local offsets from tailBase.
    constexpr int kTP = 5;
    CV tailP[kTP];
    float tailR[kTP] = {0, 0, 0, 0, 0};
    if (plume) {
        static const float kSqUp[kTP][2] = {{0, 0}, {0.14f, 0.14f}, {0.12f, 0.40f}, {0.0f, 0.58f}, {-0.12f, 0.62f}};
        static const float kSqOut[kTP][2] = {{0, 0}, {0.20f, 0.02f}, {0.42f, 0.04f}, {0.62f, 0.08f}, {0.78f, 0.14f}};
        static const float kSkLow[kTP][2] = {{0, 0}, {0.20f, 0.00f}, {0.40f, 0.02f}, {0.55f, 0.06f}, {0.66f, 0.12f}};
        static const float kSkArc[kTP][2] = {{0, 0}, {0.14f, 0.10f}, {0.30f, 0.20f}, {0.42f, 0.34f}, {0.50f, 0.46f}};
        static const float kSkUp[kTP][2] = {{0, 0}, {0.06f, 0.18f}, {0.06f, 0.40f}, {0.02f, 0.60f}, {-0.04f, 0.74f}};
        static const float kSqR[kTP] = {0.08f, 0.13f, 0.15f, 0.15f, 0.12f};
        static const float kSkR[kTP] = {0.09f, 0.15f, 0.18f, 0.18f, 0.14f};
        for (int k = 0; k < kTP; ++k) {
            float ty, tz;
            const float u = std::clamp(ps.tail, 0.0f, 1.0f);
            if (squir) {
                ty = kSqOut[k][0] + (kSqUp[k][0] - kSqOut[k][0]) * u;
                tz = kSqOut[k][1] + (kSqUp[k][1] - kSqOut[k][1]) * u;
                tailR[k] = kSqR[k] * (chip ? 0.55f : 1.0f);
            } else {
                const float (*A)[2] = u < 0.5f ? kSkLow : kSkArc;
                const float (*B)[2] = u < 0.5f ? kSkArc : kSkUp;
                const float w = u < 0.5f ? u * 2.0f : (u - 0.5f) * 2.0f;
                ty = A[k][0] + (B[k][0] - A[k][0]) * w;
                tz = A[k][1] + (B[k][1] - A[k][1]) * w;
                tailR[k] = kSkR[k] * (1.0f + 0.25f * std::max(0.0f, u - 0.5f) * 2.0f);
            }
            const float fk = float(k) / float(kTP - 1);
            const float tx = ps.tailFlick * 0.16f * fk * fk;
            // SAT UP, THE TAIL STAYS UP: the body pitches back about the hips
            // and a tail carried in the body's frame would point at the ground,
            // so as the forepaws come up (crouch) the tail's shape is laid out
            // in the ground's frame instead, rising up the back.
            const float a = ps.pitch * (1.0f - std::clamp(ps.crouch, 0.0f, 1.0f));
            const float ca2 = std::cos(a), sa2 = std::sin(a);
            tailP[k] = tail0 + CV{tx, ty * ca2 + tz * sa2, tz * ca2 - ty * sa2} * rs;
        }
        tail1 = tailP[kTP - 1];
    }

    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const CV p = toBody(CV{(float(x) + 0.5f) * V, (float(y) + 0.5f) * V, (float(z) + 0.5f) * V});
                float dB = sdEllipsoid(p, Bp(b.chest), b.chestR * rs);
                dB = smin(dB, sdEllipsoid(p, Bp(b.barrel), b.barrelR * rs), 0.10f);
                dB = smin(dB, sdEllipsoid(p, Bp(b.rump), b.rumpR * rs), 0.10f);
                if (moose)   // THE HUMP over the shoulders
                    dB = smin(dB, sdEllipsoid(p, Bp({0.0f, 1.12f, 1.84f}), CV{0.22f, 0.36f, 0.22f} * rs), 0.12f);
                if (ox) {
                    // THE SKIRT: guard hair hanging from the barrel to a hand
                    // above the snow, over the upper legs
                    const float dk = sdEllipsoid(p, Bp({0.0f, 1.00f, 0.52f}), CV{0.36f, 0.74f, 0.34f} * rs);
                    dB = smin(dB, std::max(dk, 0.24f * rs - p.z), 0.06f);
                }
                float dT = 1e9f;
                for (int s = -1; s <= 1; s += 2) {
                    dT = std::min(dT, sdEllipsoid(p, Bp({s * b.thigh.x, b.thigh.y, b.thigh.z}), b.thighR * rs));
                    dT = std::min(dT, sdCapsule(p, Bp({s * b.shoulder.x, b.shoulder.y, b.shoulder.z}),
                                               legs[s < 0 ? 0 : 1].top, b.rUpF * 1.3f * rs, b.rUpF * rs));
                }
                float dN = neckD(p);
                if (moose)   // THE BELL, hanging from the throat
                    dN = std::min(dN, sdCapsule(p, HL(0.0f, -0.10f, -0.14f), HL(0.0f, -0.16f, -0.46f), 0.06f * rs, 0.035f * rs));
                const float dH = sdEllipsoid(p, H, b.skullR * rs);
                const float dS = sdCapsule(p, snout0, snout1, b.snoutR0 * rs, b.snoutR1 * rs);
                float dE = 1e9f;
                for (int e = 0; e < 2; ++e) {
                    if (rfox || arma || rab || wolf) {
                        // a tapering capsule: the fox's point, the rabbit's length
                        dE = std::min(dE, sdCapsule(p, earBase[e], earTip[e], (rab ? 0.07f : wolf ? 0.055f : rfox ? 0.05f : 0.04f) * rs,
                                                    (rab ? 0.05f : wolf ? 0.015f : rfox ? 0.012f : 0.03f) * rs));
                    } else if (heavy || fox || little) {
                        dE = std::min(dE, clen(p - (earBase[e] + earTip[e]) * 0.5f) -
                                              (ox ? 0.04f : skunk ? 0.035f : squir ? 0.04f : porc || beav ? 0.03f : mouse ? 0.06f : fox ? 0.05f : 0.055f));
                    } else {
                        const CV ax = earTip[e] - earBase[e];
                        const float al = clen(ax);
                        const CV a = ax * (1.0f / std::max(1e-3f, al));
                        const CV n = fw;   // the ear's flat faces forward
                        CV bb{a.y * n.z - a.z * n.y, a.z * n.x - a.x * n.z, a.x * n.y - a.y * n.x};
                        const float bl = clen(bb);
                        bb = bl > 1e-4f ? bb * (1.0f / bl) : CV{0.0f, 0.0f, 1.0f};
                        dE = std::min(dE, sdOriented(p, earBase[e] + ax * 0.5f, a, bb, n, 0.5f * al + 0.03f,
                                                     (moose ? 0.12f : wt ? 0.06f : 0.075f) * rs, moose ? 0.06f : 0.05f));
                    }
                }
                float dUp = 1e9f, dLo = 1e9f, dF = 1e9f;
                for (const Leg &L : legs) {
                    dUp = std::min(dUp, sdCapsule(p, L.top, L.knee, L.r1, L.r2 * 1.15f));
                    dLo = std::min(dLo, sdCapsule(p, L.knee, L.foot, L.r2, L.r2 * (bear ? 0.95f : 0.85f)));
                    if (hare && !L.front) {
                        // THE SNOWSHOES: long, broad hind feet flat on the ground
                        dF = std::min(dF, sdEllipsoid(p, L.foot + CV{0.0f, -0.06f, -0.01f}, CV{0.045f, 0.10f, 0.025f}));
                    }
                    if (beav) {
                        // the webbed hind feet, big and flat; small forepaws
                        const CV r = L.front ? CV{0.05f, 0.06f, 0.035f} : CV{0.07f, 0.11f, 0.035f};
                        dF = std::min(dF, sdEllipsoid(p, L.foot + CV{0.0f, L.front ? -0.03f : -0.06f, -0.01f}, r));
                    }
                    if (bear) {
                        // the paw: a pad forward of the wrist, a long sole behind
                        const CV c = L.front ? L.foot + CV{0.0f, -0.05f, -0.05f} : L.foot + CV{0.0f, -0.09f, -0.03f};
                        const CV r = L.front ? CV{0.08f, 0.11f, 0.05f} : CV{0.08f, 0.14f, 0.05f};
                        dF = std::min(dF, sdEllipsoid(p, c, r));
                    }
                }
                float dTail = wolf ? sdCapsule(p, tail0, tail1, 0.075f * rs, 0.06f * rs)    // straight and bushy
                            : wt ? sdCapsule(p, tail0, tail1, 0.055f * rs, 0.045f * rs)    // the flag
                            : fox ? sdCapsule(p, tail0, tail1, 0.07f * rs, 0.09f * rs)   // the brush
                                  : sdCapsule(p, tail0, tail1, (heavy ? 0.06f : 0.04f) * rs, 0.035f * rs);
                if (rab) dTail = clen(p - tail0) - 0.075f * rs;                               // the cotton ball
                if (porc) dTail = sdCapsule(p, tail0, tail1, 0.09f * rs, 0.07f * rs);         // the club
                if (arma) dTail = sdCapsule(p, tail0, tail1, 0.065f * rs, 0.018f * rs);       // tapering to a point
                if (mouse) dTail = sdCapsule(p, tail0, tail1, 0.03f * rs, 0.015f * rs);       // long and thin
                if (beav) {
                    // THE PADDLE: flat, broad and oval, along the tail's line
                    const CV ax = (tail1 - tail0) * (1.0f / std::max(1e-3f, clen(tail1 - tail0)));
                    const CV sx{1.0f, 0.0f, 0.0f};
                    const CV nz{ax.y * sx.z - ax.z * sx.y, ax.z * sx.x - ax.x * sx.z, ax.x * sx.y - ax.y * sx.x};
                    // centred forward of the middle and longer than the tail, so its root
                    // sinks into the rump -- an ellipsoid's end is a point, and a point
                    // at 10 cm is a gap
                    dTail = sdOriented(p, tail0 + (tail1 - tail0) * 0.42f, ax, sx, nz, 0.62f * b.tailLen * rs, 0.15f * rs,
                                       0.055f * rs);
                }
                if (plume) {
                    dTail = 1e9f;
                    for (int k = 0; k + 1 < kTP; ++k)
                        dTail = std::min(dTail, sdCapsule(p, tailP[k], tailP[k + 1], tailR[k] * rs, tailR[k + 1] * rs));
                }

                float d = smin(dB, dT, 0.08f);
                d = smin(d, dN, (heavy || moose) ? 0.10f : 0.06f);
                d = smin(d, dH, 0.05f);
                d = smin(d, dS, 0.04f);
                d = std::min(d, dE);
                d = smin(d, dUp, 0.06f);
                d = smin(d, dLo, 0.02f);
                d = std::min(d, dF);
                d = smin(d, dTail, 0.02f);
                if (d > 0.0f) continue;

                const float own[kPParts] = {dB, dN, dH, dS, dE, dUp, dLo, dF, dTail, dT};
                int part = 0;
                for (int k = 1; k < kPParts; ++k)
                    if (own[k] < own[part]) part = k;
                const float h = chash(x, y, z, bear ? 0xBEA2u : 0xDEE7u);
                const int tone = h < 0.45f ? 0 : (h < 0.8f ? 1 : 2);
                uint8_t c = coat[tone];
                const CV l = Binv(p);   // where on the standing body this is
                switch (part) {
                    case kPBody: case kPThigh: {
                        if (skunk) {
                            // the cap over the shoulders, then two stripes
                            // down the back to the rump
                            const float ax = std::fabs(l.x);
                            if (l.z > 0.40f && ((l.y < 0.58f && ax < 0.11f) || (l.y < 1.12f && ax > 0.04f && ax < 0.13f)))
                                c = h < 0.8f ? white : antler;
                            break;
                        }
                        if (chip) {
                            // FIVE DARK STRIPES down the back, pale ones between the
                            // outer pairs, from the shoulders to the rump
                            const float ax = std::fabs(l.x);
                            if (l.z < 0.30f) c = pale[h < 0.6f ? 0 : 1];
                            else if (l.z > 0.36f && l.y > 0.46f && l.y < 1.02f) {
                                if (ax < 0.018f || (ax > 0.045f && ax < 0.063f) || (ax > 0.090f && ax < 0.108f))
                                    c = back[tone == 2 ? 1 : 0];
                                else if (ax > 0.066f && ax < 0.087f) c = white;
                            }
                            break;
                        }
                        if (wolf) {
                            if (l.y < 0.60f && l.z < 0.58f && std::fabs(l.x) < 0.10f) c = pale[0];   // the pale chest
                            else if (l.z > 0.70f && l.y > 0.50f) c = h < 0.55f ? back[tone == 2 ? 1 : 0] : coat[tone];   // the saddle
                            else if (l.z < 0.50f && std::fabs(l.x) < 0.10f) c = pale[h < 0.6f ? 0 : 1];
                            break;
                        }
                        if (beav) {
                            if (l.z > 0.52f) c = back[tone == 2 ? 1 : 0];
                            else if (l.z < 0.16f) c = pale[h < 0.6f ? 0 : 1];
                            break;
                        }
                        if (hare) {
                            if (l.z > 0.48f && std::fabs(l.x) < 0.05f) c = back[tone == 2 ? 1 : 0];   // the line down the back
                            else if (l.z < 0.22f) c = pale[h < 0.6f ? 0 : 1];
                            break;
                        }
                        if (wt) {
                            if (l.z > 0.94f) c = back[tone == 2 ? 1 : 0];
                            else if (l.z < 0.62f && std::fabs(l.x) < 0.12f) c = pale[h < 0.6f ? 0 : 1];
                            if (l.y > 1.52f && l.z < 0.84f && std::fabs(l.x) < 0.07f) c = white;   // under the flag
                            break;
                        }
                        if (squir) {
                            if (l.z > 0.42f && std::fabs(l.x) < 0.10f) c = back[tone == 2 ? 1 : 0];   // browner down the back
                            else if (l.z < 0.30f) c = pale[h < 0.6f ? 0 : 1];                  // the white belly
                            break;
                        }
                        if (moose) {
                            if (l.z > 1.80f) c = back[tone == 2 ? 1 : 0];
                            else if (l.z < 1.20f) c = pale[h < 0.6f ? 0 : 1];
                            break;
                        }
                        if (porc) {
                            if (l.z < 0.22f) c = pale[h < 0.6f ? 0 : 1];
                            break;
                        }
                        if (arma) {
                            if (l.z < 0.20f) {
                                c = pale[h < 0.6f ? 0 : 1];   // the skin beneath the shell
                            } else if (l.y > 0.52f && l.y < 0.88f) {
                                // THE BANDS: a dark line across the shell every 4 cm
                                const float q = (l.y - 0.52f) / 0.04f;
                                if (q - std::floor(q) < 0.30f) c = antler;
                            }
                            break;
                        }
                        if (mouse) {
                            if (l.z > 0.33f) c = back[tone == 2 ? 1 : 0];
                            else if (l.z < 0.22f) c = pale[h < 0.6f ? 0 : 1];   // the tan belly
                            break;
                        }
                        if (rab) {
                            if (l.z > 0.46f) c = back[tone == 2 ? 1 : 0];
                            else if (l.z < 0.22f) c = pale[h < 0.6f ? 0 : 1];
                            break;
                        }
                        if (rfox) {
                            if (l.y < 0.66f && l.z < 0.47f && std::fabs(l.x) < 0.11f) c = pale[0];   // the white chest
                            else if (l.z > 0.56f) c = back[tone == 2 ? 1 : 0];
                            else if (l.z < 0.38f && std::fabs(l.x) < 0.12f) c = pale[h < 0.6f ? 0 : 1];
                            break;
                        }
                        if (ox) {
                            // the saddle behind the hump, the dark skirt below
                            if (l.z > 0.98f && l.y > 0.80f && l.y < 1.30f) c = back[tone == 2 ? 1 : 0];
                            else if (l.z < 0.56f) c = pale[h < 0.6f ? 0 : 1];
                            break;
                        }
                        const float topZ = bear ? 0.80f : fox ? 0.56f : 0.94f, bellyZ = bear ? 0.38f : fox ? 0.38f : 0.62f;
                        if (l.z > topZ) c = back[tone == 2 ? 1 : 0];
                        else if (l.z < bellyZ && std::fabs(l.x) < (bear ? 0.2f : 0.12f)) c = pale[h < 0.6f ? 0 : 1];
                        if ((deer || cari) && l.y > 1.50f && l.z > 0.64f && std::fabs(l.x) < 0.13f) c = white;   // the rump patch
                        if (cari && l.y < 0.66f && l.z > 0.90f) c = mane;   // the mane runs onto the withers
                        break;
                    }
                    case kPNeck: {
                        // the white throat patch, just under the jaw
                        const CV thr = HL(0.0f, -0.04f, -0.09f);
                        if (cari) c = (clen(p - thr) < 0.16f * rs || h < 0.7f) ? mane : white;
                        else if ((deer || wt) && clen(p - thr) < 0.12f * rs) c = white;
                        else if (wolf && cdot(p - NB, CV{0.0f, 0.0f, 1.0f}) < -0.01f) c = pale[0];   // the pale throat
                        else if (deer && l.z > 0.0f && cdot(p - NB, up) > 0.04f) c = back[0];
                        else if (rfox && cdot(p - NB, CV{0.0f, 0.0f, 1.0f}) < -0.02f) c = pale[0];   // the white throat
                        break;
                    }
                    case kPHead: {
                        const CV r = p - H;
                        const float ly = cdot(r, fw), lz = cdot(r, up);
                        if ((deer || cari || wt) && lz > 0.02f && ly > -0.04f) c = forehead;
                        if (wolf && lz < -0.02f) c = pale[0];    // pale cheeks
                        if (chip && std::fabs(cdot(r, sd)) > 0.05f && lz > -0.01f && lz < 0.03f)
                            c = (lz > 0.012f) ? white : back[0];   // the pale brow stripe over the dark eye stripe
                        // the skunk's white cap, running back onto the nape
                        if (skunk && lz > 0.02f && std::fabs(cdot(r, sd)) < 0.05f) c = white;
                        if (squir && lz < -0.03f) c = pale[0];   // pale cheeks and chin
                        if (rfox && lz < -0.02f) c = pale[0];    // white cheeks
                        if (porc) c = muzzle;                    // the dark face
                        break;
                    }
                    case kPSnout: {
                        const CV r = p - H;
                        const float ly = cdot(r, fw) / rs;
                        c = muzzle;
                        if (ly > b.snoutLen - 0.035f) c = nose;
                        // the skunk's blaze: a white line up the top of the snout
                        else if (skunk && cdot(r, up) > 0.0f && std::fabs(cdot(r, sd)) < 0.022f) c = white;
                        else if (rfox && cdot(r, up) < 0.0f) c = pale[0];   // the white under-jaw
                        else if ((deer || cari || wt) && ly < 0.10f && cdot(r, up) > 0.0f) c = forehead;
                        // the whitetail's white band behind the black nose
                        if (wt && ly > b.snoutLen - 0.075f && ly <= b.snoutLen - 0.035f) c = white;
                        if (wolf && cdot(r, up) > 0.01f) c = coat[1];   // grey over the bridge
                        break;
                    }
                    case kPEar: {
                        c = bear ? coat[1] : earC;
                        // the rabbit's dark ear rims, at the tips
                        if (rab && std::min(clen(p - earTip[0]), clen(p - earTip[1])) < (hare ? 0.045f : 0.08f) * rs) c = earRim;
                        break;
                    }
                    case kPUpLeg:
                        if ((deer || cari) && l.z < 0.5f) c = legC;
                        else if (ox) c = coat[1];
                        else if (moose && l.z < 0.9f) c = legC;
                        break;
                    case kPLoLeg: c = legC; break;
                    case kPFoot: c = dark; break;
                    case kPTail: {
                        c = heavy ? coat[1] : white;
                        if (deer && clen(p - tail1) < 0.07f * rs) c = dark;   // the black tip
                        if (fox) c = h < 0.6f ? white : coat[1];
                        if (rfox) c = clen(p - tail1) < 0.13f * rs ? white : (h < 0.5f ? coat[0] : coat[2]);   // the white tip
                        if (moose) c = coat[1];
                        if (rab) c = white;
                        if (mouse) c = antler;
                        if (porc) c = coat[tone];
                        if (arma) {
                            const float dd = clen(p - tail0) / std::max(1e-3f, b.tailLen * rs);
                            c = (dd * 10.0f - std::floor(dd * 10.0f)) < 0.30f ? antler : coat[tone];   // the rings
                        }
                        // black, white along the top and at the tip -- the plume
                        if (skunk) c = (cdot(p - tail0, CV{0.0f, 0.0f, 1.0f}) > 0.0f && h < 0.55f) || clen(p - tail1) < 0.12f * rs
                                           ? (h < 0.8f ? white : antler) : coat[tone];
                        if (wt) {
                            // BROWN ABOVE, WHITE BENEATH: hanging, the brown faces
                            // back; raised as the flag, the white does
                            const CV ax = tail1 - tail0;
                            const float tt = std::clamp(cdot(p - tail0, ax) / std::max(1e-4f, cdot(ax, ax)), 0.0f, 1.0f);
                            const bool rear = (p - (tail0 + ax * tt)).y > 0.0f;
                            c = (rear == (ps.tail < 0.5f)) ? coat[tone] : white;
                        }
                        if (wolf) c = clen(p - tail1) < 0.12f * rs ? back[1] : (h < 0.5f ? coat[tone] : back[0]);   // the black tip
                        if (beav) c = (chash(x / 2, y / 2, z, 0x5CA1u) < 0.5f) ? antler : antlerTip;   // the scales
                        if (squir) {
                            // grey at the core, a silver fringe outside it
                            float core = 1e9f;
                            for (int k = 0; k + 1 < kTP; ++k)
                                core = std::min(core, sdCapsule(p, tailP[k], tailP[k + 1], tailR[k] * 0.55f * rs,
                                                                tailR[k + 1] * 0.55f * rs));
                            c = core < 0.0f ? (h < 0.5f ? coat[1] : back[0]) : (h < 0.6f ? white : antler);
                        }
                        break;
                    }
                    default: break;
                }
                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = c;
            }

    // -- THE THIN PARTS, RASTERISED -------------------------------------------
    auto put = [&](CV pb, uint8_t c, bool over) {
        const CV p = toGrid(pb);
        const int x = int(std::floor(p.x / V)), y = int(std::floor(p.y / V)), z = int(std::floor(p.z / V));
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return;
        uint8_t &v = m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY];
        if (over || !v) v = c;
    };
    auto line = [&](CV a, CV bb, uint8_t c, bool over) {
        const float len = clen(bb - a);
        const int n = std::max(2, int(len / std::min(0.02f, 0.5f * V)) + 1);
        for (int i = 0; i <= n; ++i) put(a + (bb - a) * (float(i) / float(n)), c, over);
    };
    // -- THE PORCUPINE'S QUILLS: ninety, from points over the back and flanks
    //    and down the tail, lying back toward the tail at `quills` 0 and stood
    //    out from the body at 1. Dark at the root, cream for the outer part.
    if (porc) {
        auto bodyD = [&](CV q) {
            float d = sdEllipsoid(q, b.chest, b.chestR);
            d = smin(d, sdEllipsoid(q, b.barrel, b.barrelR), 0.10f);
            return smin(d, sdEllipsoid(q, b.rump, b.rumpR), 0.10f);
        };
        const float up01 = std::clamp(ps.quills, 0.0f, 1.0f);
        for (int k = 0; k < 90; ++k) {
            const float u1 = chash(k, 1, 7, 0x9C01u), u2 = chash(k, 2, 7, 0x9C02u), u3 = chash(k, 3, 7, 0x9C03u);
            const float yy = 0.34f + 0.86f * u1;
            const float ang = (u2 - 0.5f) * 2.7f;   // round the top, -77..77 degrees
            const CV dir{std::sin(ang), 0.0f, std::cos(ang)};
            CV q{0.0f, yy, 0.32f};
            for (int it = 0; it < 24 && bodyD(q) < 0.0f; ++it) q = q + dir * 0.025f;   // out to the skin
            const CV backDir{0.0f, 1.0f, 0.15f};
            CV qd = dir * (0.30f + 0.70f * up01) + backDir * (0.95f * (1.0f - up01));
            qd = qd * (1.0f / std::max(1e-3f, clen(qd)));
            const float len = 0.17f + 0.08f * u3 + 0.05f * up01;
            const CV a = Bp(q - dir * 0.02f), mid = Bp(q + qd * (len * 0.55f)), tip = Bp(q + qd * len);
            line(a, mid, back[0], true);
            line(mid, tip, white, true);
        }
        // ...and a row along the top of the tail
        for (int k = 0; k < 6; ++k) {
            const float t = float(k) / 5.0f;
            const CV a = tail0 + (tail1 - tail0) * t + CV{0.0f, 0.0f, 0.06f * rs};
            const CV tip = a + CV{0.0f, 0.10f, 0.05f + 0.10f * up01} * rs;
            line(a, tip, white, true);
        }
    }
    // -- THE MOOSE'S ANTLERS: a beam out from the skull to a broad PALM, dished
    //    up at the rim, its outer edge a row of tines, and the brow palm's
    //    points forward.
    if (moose) {
        for (int e = 0; e < 2; ++e) {
            const float s = e == 0 ? -1.0f : 1.0f;
            line(HL(s * 0.10f, -0.08f, 0.14f), HL(s * 0.32f, -0.14f, 0.22f), antler, true);
            line(HL(s * 0.10f, -0.08f, 0.17f), HL(s * 0.32f, -0.14f, 0.25f), antler, true);
            for (int iu = 0; iu <= 11; ++iu)
                for (int iv = 0; iv <= 12; ++iv) {
                    const float u = float(iu) / 11.0f, v = float(iv) / 12.0f;
                    if (std::fabs(v - 0.5f) > 0.25f + 0.25f * u) continue;   // narrow at the root, broad at the rim
                    const float lx = 0.32f + 0.44f * u;
                    const float ly = -0.34f + 0.48f * v - 0.06f * u;
                    const float lz = 0.22f + 0.22f * u * u + 0.05f * std::sin(kPi * v);
                    put(HL(s * lx, ly, lz), antler, true);
                    put(HL(s * lx, ly, lz + 0.04f), antler, true);
                }
            for (int k = 0; k < 7; ++k) {
                const float v = 0.08f + 0.84f * float(k) / 6.0f;
                const CV a = HL(s * 0.76f, -0.34f + 0.48f * v - 0.06f, 0.44f);
                const CV bb = HL(s * 0.86f, -0.36f + 0.48f * v - 0.06f, 0.57f + 0.03f * float(k & 1));
                line(a, bb, antler, true);
                put(bb, antlerTip, true);
            }
            line(HL(s * 0.34f, -0.16f, 0.24f), HL(s * 0.40f, 0.06f, 0.30f), antler, true);
            put(HL(s * 0.40f, 0.06f, 0.30f), antlerTip, true);
        }
    }
    // the rabbit's and the armadillo's ears, rasterised too, so a thin ear
    // is never lost between voxels
    if (mouse) line(tail0, tail1, antler, false);   // the thin tail never breaks
    if (rab || arma)
        for (int e = 0; e < 2; ++e) {
            line(earBase[e], earTip[e], earC, false);
            if (rab) put(earTip[e], earRim, true);
        }
    for (const Leg &L : legs) {
        line(L.knee, L.foot, legC, false);
        line(L.top, L.knee, heavy ? coat[1] : coat[0], false);
        if (!bear && !fox && !little) {
            // the cloven hoof, dark, and the dewclaw line just above it
            const CV d = L.foot - L.knee;
            const CV u = d * (1.0f / std::max(1e-3f, clen(d)));
            line(L.foot - u * 0.07f, L.foot, hoof, true);
        }
    }
    if (deer) {
        line(tail0, tail1, white, false);
        put(tail1, dark, true);
        // the ears' dark rims, at the tips
        for (int e = 0; e < 2; ++e) put(earTip[e] + (earTip[e] - earBase[e]) * 0.1f, earRim, false);
    }
    // the eyes, a dark voxel either side, set into the skull's surface
    for (int e = 0; e < 2; ++e) {
        const float s = e == 0 ? -1.0f : 1.0f;
        // the squirrel's big dark eye, in its pale ring
        if (squir) put(HL(s * (b.skullR.x + 0.005f), 0.035f, 0.045f), pale[0], true);
        if (wt) put(HL(s * (b.skullR.x + 0.005f), 0.02f, 0.045f), white, true);   // the white eye ring
        put(HL(s * (b.skullR.x + 0.01f), bear ? 0.07f : 0.03f, bear ? 0.04f : 0.03f), eye, true);
    }
    put(HL(0.0f, b.snoutLen - 0.01f, bear ? -0.03f : -0.045f), nose, true);

    // -- THE CARIBOU'S ANTLERS: back, up, and forward at the top, a palm of
    //    points there, a bez tine forward off the beam and a flat SHOVEL of a
    //    brow tine over the face. Two lines a beam, so it is not a wire.
    if (cari) {
        struct Seg { float a[3], b[3]; bool tip; };
        static const Seg kAnt[] = {
            {{0.05f, -0.04f, 0.07f}, {0.14f, -0.14f, 0.20f}, false},   // the pedicle, back and out
            {{0.14f, -0.14f, 0.20f}, {0.22f, -0.24f, 0.40f}, false},   // the beam, back
            {{0.22f, -0.24f, 0.40f}, {0.27f, -0.20f, 0.60f}, false},   // ...up
            {{0.27f, -0.20f, 0.60f}, {0.24f, -0.06f, 0.76f}, false},   // ...and forward
            {{0.24f, -0.06f, 0.76f}, {0.19f, 0.03f, 0.84f}, true},     // the palm's points
            {{0.24f, -0.06f, 0.76f}, {0.29f, -0.01f, 0.87f}, true},
            {{0.26f, -0.14f, 0.68f}, {0.34f, -0.20f, 0.77f}, true},    // the rear point
            {{0.16f, -0.17f, 0.26f}, {0.19f, 0.00f, 0.33f}, false},    // the bez tine
            {{0.19f, 0.00f, 0.33f}, {0.21f, 0.07f, 0.42f}, true},
            {{0.08f, -0.06f, 0.12f}, {0.06f, 0.10f, 0.15f}, false},    // the shovel
            {{0.06f, 0.10f, 0.15f}, {0.03f, 0.18f, 0.10f}, true},
            {{0.09f, -0.06f, 0.14f}, {0.09f, 0.12f, 0.18f}, true},
        };
        for (const Seg &sg : kAnt)
            for (int e = 0; e < 2; ++e) {
                const float s = e == 0 ? -1.0f : 1.0f;
                const CV a = HL(s * sg.a[0], sg.a[1], sg.a[2]);
                const CV bb = HL(s * sg.b[0], sg.b[1], sg.b[2]);
                line(a, bb, antler, false);
                line(a + up * 0.03f, bb + up * 0.03f, antler, false);
                if (sg.tip) put(bb, antlerTip, true);
            }
    }
    // -- THE MUSKOX'S HORNS: a boss across the brow, down beside the face,
    //    then hooked up and out; pale, dark at the tips.
    if (ox) {
        static const float kHorn[][3] = {{0.02f, -0.04f, 0.15f}, {0.13f, -0.05f, 0.15f}, {0.20f, -0.03f, 0.06f},
                                         {0.21f, 0.03f, -0.08f}, {0.25f, 0.11f, -0.10f}, {0.31f, 0.15f, 0.00f}};
        constexpr int kN = int(sizeof(kHorn) / sizeof(kHorn[0]));
        for (int e = 0; e < 2; ++e) {
            const float s = e == 0 ? -1.0f : 1.0f;
            for (int k = 0; k + 1 < kN; ++k) {
                const CV a = HL(s * kHorn[k][0], kHorn[k][1], kHorn[k][2]);
                const CV bb = HL(s * kHorn[k + 1][0], kHorn[k + 1][1], kHorn[k + 1][2]);
                const int thick = k < 2 ? 4 : k < 4 ? 3 : 2;   // the boss is heavy, the hook fine
                for (int q = 0; q < thick; ++q) {
                    const CV o = up * (0.025f * float(q)) + sd * (s * 0.02f * float(q & 1));
                    line(a + o, bb + o, k == kN - 2 ? antlerTip : antler, true);
                }
            }
        }
    }
    // -- THE WALRUS'S TUSKS: two long ivory lines down from the upper jaw,
    //    and the whiskers as a pale band on the muzzle --------------------------
    if (walrus) {
        for (int e = 0; e < 2; ++e) {
            const float s = e == 0 ? -1.0f : 1.0f;
            const CV a = HL(s * 0.06f, b.snoutLen * 0.7f, -0.10f);
            const CV bb = HL(s * 0.08f, b.snoutLen * 0.9f, -0.52f);
            line(a, bb, white, true);
            line(a + CV{0.0f, 0.0f, 0.02f}, bb + CV{0.0f, 0.0f, 0.02f}, white, true);
        }
    }
    // -- THE BEAVER'S INCISORS: two orange teeth at the front of the jaw ------
    if (beav) {
        put(HL(-0.015f, b.snoutLen - 0.005f, -0.075f), white, true);
        put(HL(0.015f, b.snoutLen - 0.005f, -0.075f), white, true);
        put(HL(-0.015f, b.snoutLen - 0.005f, -0.105f), white, true);
        put(HL(0.015f, b.snoutLen - 0.005f, -0.105f), white, true);
    }
    // -- THE WHITETAIL BUCK'S ANTLERS: the main beam out, back and then sweeping
    //    FORWARD round the front, the tines standing straight up off it -- an
    //    eight-pointer (the mule deer's forks on forks are the other kind) -----
    if (sp == kWhitetailBuck) {
        struct Seg { float a[3], b[3]; bool tip; };
        static const Seg kAnt[] = {
            {{0.04f, -0.02f, 0.07f}, {0.15f, -0.09f, 0.17f}, false},   // burr, out and back
            {{0.15f, -0.09f, 0.17f}, {0.25f, -0.05f, 0.27f}, false},   // the beam rising
            {{0.25f, -0.05f, 0.27f}, {0.25f, 0.07f, 0.33f}, false},    // ...sweeping forward
            {{0.25f, 0.07f, 0.33f}, {0.17f, 0.17f, 0.36f}, true},      // ...and in, the tip
            {{0.10f, -0.05f, 0.12f}, {0.09f, -0.03f, 0.23f}, true},    // the brow tine
            {{0.22f, -0.07f, 0.24f}, {0.22f, -0.06f, 0.43f}, true},    // G2, the longest
            {{0.26f, 0.02f, 0.30f}, {0.25f, 0.04f, 0.46f}, true},      // G3
            {{0.22f, 0.12f, 0.35f}, {0.21f, 0.13f, 0.45f}, true},      // G4
        };
        for (const Seg &sg : kAnt)
            for (int e = 0; e < 2; ++e) {
                const float s = e == 0 ? -1.0f : 1.0f;
                const CV a = HL(s * sg.a[0], sg.a[1], sg.a[2]);
                const CV bb = HL(s * sg.b[0], sg.b[1], sg.b[2]);
                line(a, bb, antler, false);
                if (sg.tip) put(bb, antlerTip, true);
            }
    }
    // -- THE BUCK'S ANTLERS: a fork on a fork, each side -----------------------
    if (sp == kBuck) {
        struct Seg { float a[3], b[3]; bool tip; };
        // head-local (out, forward, up); mirrored for the left side
        static const Seg kAnt[] = {
            {{0.04f, -0.02f, 0.07f}, {0.14f, -0.07f, 0.20f}, false},   // burr to the first bend
            {{0.14f, -0.07f, 0.20f}, {0.23f, -0.04f, 0.34f}, false},   // the main beam
            {{0.12f, -0.06f, 0.18f}, {0.10f, 0.04f, 0.24f}, true},     // the brow tine
            {{0.23f, -0.04f, 0.34f}, {0.28f, -0.09f, 0.45f}, false},   // the rear fork
            {{0.28f, -0.09f, 0.45f}, {0.27f, -0.13f, 0.56f}, true},
            {{0.28f, -0.09f, 0.45f}, {0.33f, -0.04f, 0.55f}, true},
            {{0.23f, -0.04f, 0.34f}, {0.24f, 0.07f, 0.44f}, false},    // the front fork
            {{0.24f, 0.07f, 0.44f}, {0.21f, 0.10f, 0.55f}, true},
            {{0.24f, 0.07f, 0.44f}, {0.29f, 0.15f, 0.51f}, true},
        };
        for (const Seg &sg : kAnt)
            for (int e = 0; e < 2; ++e) {
                const float s = e == 0 ? -1.0f : 1.0f;
                const CV a = HL(s * sg.a[0], sg.a[1], sg.a[2]);
                const CV bb = HL(s * sg.b[0], sg.b[1], sg.b[2]);
                line(a, bb, antler, false);
                if (sg.tip) put(bb, antlerTip, true);
            }
    }
    return m;
}


// ---------------------------------------------------------------------------
// THE EMPEROR PENGUIN, GROWN FROM CODE (user 2026-09-29: "I want you to
// procedurally generate the penguins, not use my .vox assets").
//
// Aptenodytes forsteri: ~1.15 m standing, the largest penguin. What makes it an
// emperor: a black head and back, a white front that turns pale yellow on the
// upper breast, bright yellow-orange ear patches behind the eye, a long
// slightly down-curved black bill with an orange-pink stripe along the lower
// mandible, black flippers, dark feet. The CHICK is the emperor chick: silver-
// grey down, a black head and a white face mask -- and half the height.
//
// Modelled in body metres (x across, y from the bill end, z up), drawn at
// sizeOf = 1.6. Its own pose, because a penguin is not a quadruped: the body
// ROLLS side to side over the planted foot as it waddles, the feet take short
// steps under it, the flippers swing out for balance; the head turns and tips
// on the neck. Every clip shares one grid, as the mammals' do.
// ---------------------------------------------------------------------------
struct PenguinPose {
    float roll = 0.0f, lean = 0.0f, bob = 0.0f;   // body: about y, about x (+ tips the top forward), up
    float hYaw = 0.0f, hPitch = 0.0f;             // head on the neck
    float flip[2] = {0.15f, 0.15f};               // flippers out from the side, rad (L, R)
    float footY[2] = {0.0f, 0.0f}, footZ[2] = {0.0f, 0.0f};
};

inline PenguinPose penguinPose(int clip, int f, int frames) {
    PenguinPose p;
    const float t = float(f) / float(std::max(1, frames));
    const float ph = 2.0f * kPi * t;
    switch (clip) {
        case kClipWalk:
        case kClipRun: {
            // THE WADDLE: weight rocks onto one foot and the other steps
            // forward, twice a cycle; the run is the same, quicker and with the
            // flippers held out and the body leant in.
            const bool run = clip == kClipRun;
            const float stepL = run ? 0.16f : 0.12f;
            p.roll = (run ? 0.16f : 0.13f) * std::sin(ph);
            p.lean = run ? 0.28f : 0.06f;
            p.bob = 0.015f * std::fabs(std::cos(ph));
            for (int k = 0; k < 2; ++k) {
                const float u = std::sin(ph + (k ? kPi : 0.0f));
                p.footY[k] = -stepL * 0.5f * u;                    // forward is -y
                p.footZ[k] = std::max(0.0f, u) * 0.035f;
            }
            p.flip[0] = p.flip[1] = run ? 0.75f : 0.22f + 0.08f * std::sin(ph);
            p.hYaw = 0.10f * std::sin(ph);
            break;
        }
        case kClipIdle: {
            // STANDING, LOOKING ROUND: the head turns and tips, a flipper flicks
            p.hYaw = 0.6f * std::clamp(1.5f * std::sin(ph), -1.0f, 1.0f);
            p.hPitch = 0.12f * std::sin(2.0f * ph);
            p.flip[0] = p.flip[1] = 0.12f;
            if (f == 9 || f == 10) p.flip[1] = 0.55f;
            p.roll = 0.03f * std::sin(ph);
            break;
        }
        case kClipGraze: {
            // PREENING: the head turned right round and down into the chest
            const float u = smooth01(std::min(1.0f, 3.0f * t)) * smooth01(std::min(1.0f, 3.0f * (1.0f - t)));
            p.hYaw = 1.2f * u * (f < frames / 2 ? 1.0f : -0.6f);
            p.hPitch = -0.7f * u;
            p.flip[0] = 0.12f + 0.3f * u;
            p.lean = 0.05f * u;
            break;
        }
        case kClipDrink: {
            // PECKING AT THE SNOW: a bow from the hips, the bill to the ground
            const float u = 0.5f - 0.5f * std::cos(ph);
            p.lean = 0.62f * u;
            p.hPitch = -0.35f * u;
            p.flip[0] = p.flip[1] = 0.25f + 0.25f * u;
            break;
        }
        case kClipAlert: {
            // UP TALL: stretched, head high, flippers out, looking at you
            const float u = smooth01(std::min(1.0f, float(f) / 3.0f));
            p.bob = 0.03f * u;
            p.lean = -0.08f * u;
            p.hPitch = 0.30f * u;
            p.flip[0] = p.flip[1] = 0.15f + 0.55f * u;
            if (f >= 4) p.hYaw = 0.25f * std::sin(float(f - 4) * kPi * 0.5f);
            break;
        }
        default: break;
    }
    return p;
}

inline VoxModel penguinFrame(bool chick, int clip, int f, int frames) {
    const PenguinPose ps = penguinPose(clip, f, frames);
    const float S = chick ? 0.55f : 1.0f;             // the chick is the adult at 0.55, fatter
    const float fat = chick ? 1.25f : 1.0f;
    const float size = 1.6f, V = 0.1f / size;
    // the grid, body metres: bill end at y ~0.03, feet at y 0.36
    // room ahead of the feet for the bow of the peck (the first cut clipped it)
    const float GX = 0.84f, GY = 1.30f, GZ = 1.34f;
    const int SX = int(GX / V + 0.5f), SY = int(GY / V + 0.5f), SZ = int(GZ / V + 0.5f);
    const float cx = 0.5f * GX, cy = 0.92f;          // the feet's centre
    const CV P0{cx, cy, 0.0f};

    auto rotX = [](CV v, float a) { const float c = std::cos(a), s = std::sin(a); return CV{v.x, v.y * c - v.z * s, v.y * s + v.z * c}; };
    auto rotY = [](CV v, float a) { const float c = std::cos(a), s = std::sin(a); return CV{v.x * c + v.z * s, v.y, -v.x * s + v.z * c}; };
    auto rotZ = [](CV v, float a) { const float c = std::cos(a), s = std::sin(a); return CV{v.x * c - v.y * s, v.x * s + v.y * c, v.z}; };
    // world (grid) -> body frame: undo the bob, the roll, the lean about the feet
    auto toBody = [&](CV p) {
        CV q = p - P0 - CV{0.0f, 0.0f, ps.bob};
        q = rotY(q, -ps.roll);
        q = rotX(q, -ps.lean);   // lean tips the top toward -y (forward)
        return q + P0;
    };
    // the rest pose, body frame (grid metres), scaled about the feet
    auto B = [&](float x, float y, float z) { return CV{cx + x * S, cy + (y - 0.40f) * S, z * S}; };
    const CV bodyC = B(0.0f, 0.42f, 0.50f);
    const CV bodyR = CV{0.20f * fat, 0.19f * fat, 0.46f} * S;
    const CV bellyC = B(0.0f, 0.36f, 0.38f);
    const CV bellyR = CV{0.19f * fat, 0.17f * fat, 0.30f} * S;
    const CV neck = B(0.0f, 0.40f, 0.90f);
    const CV headC = B(0.0f, 0.38f, 1.00f);
    const float headR = (chick ? 0.14f : 0.105f) * S;
    const CV bill0 = B(0.0f, 0.29f, 1.00f), bill1 = B(0.0f, chick ? 0.24f : 0.13f, chick ? 0.98f : 0.95f);
    const CV shoulder[2] = {B(-0.19f * fat, 0.42f, 0.80f), B(0.19f * fat, 0.42f, 0.80f)};

    VoxModel m;
    m.sx = SX, m.sy = SY, m.sz = SZ;
    m.m.assign(size_t(SX) * SY * SZ, 0);
    int np = 0;
    auto add = [&](int r, int g, int b) {
        m.pal[size_t(np)] = {uint8_t(r), uint8_t(g), uint8_t(b), 255};
        return uint8_t(++np);
    };
    const uint8_t black0 = add(22, 24, 30), black1 = add(34, 36, 44), slate = add(60, 64, 76);
    const uint8_t white0 = add(238, 238, 234), white1 = add(222, 222, 218);
    const uint8_t yellow = add(250, 214, 120), ear = add(250, 170, 40), billStripe = add(236, 120, 96);
    const uint8_t foot = add(40, 38, 40);
    const uint8_t down0 = add(176, 178, 184), down1 = add(160, 162, 170), mask = add(240, 240, 240);

    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const CV p{(float(x) + 0.5f) * V, (float(y) + 0.5f) * V, (float(z) + 0.5f) * V};
                // feet: planted in the ground frame, stepping under the body
                float dF = 1e9f;
                for (int k = 0; k < 2; ++k) {
                    const float sx = k ? 1.0f : -1.0f;
                    const CV c = CV{cx + sx * 0.08f * S * fat, cy + (ps.footY[k] - 0.04f) * S, (0.025f + ps.footZ[k]) * S};
                    dF = std::min(dF, sdEllipsoid(p, c, CV{0.055f, 0.085f, 0.025f} * S));
                }
                const CV q = toBody(p);
                float dB = sdEllipsoid(q, bodyC, bodyR);
                dB = smin(dB, sdEllipsoid(q, bellyC, bellyR), 0.06f * S);
                // the head on the neck: undo its pitch and yaw about the neck
                CV hq = q - neck;
                hq = rotZ(hq, -ps.hYaw);
                hq = rotX(hq, ps.hPitch);
                hq = hq + neck;
                const float dH = clen(hq - headC) - headR;
                const float dBill = sdCapsule(hq, bill0, bill1, (chick ? 0.035f : 0.03f) * S, 0.012f * S);
                float dFl = 1e9f;
                for (int k = 0; k < 2; ++k) {
                    const float sx = k ? 1.0f : -1.0f;
                    CV fq = q - shoulder[k];
                    fq = rotY(fq, sx * ps.flip[k]);   // swing out from the side
                    const CV tip{sx * 0.035f * S, 0.0f, -0.36f * S * (chick ? 0.8f : 1.0f)};
                    dFl = std::min(dFl, sdOriented(fq, tip * 0.5f, CV{0.0f, 0.0f, 1.0f}, CV{0.0f, 1.0f, 0.0f},
                                                   CV{1.0f, 0.0f, 0.0f}, 0.19f * S, 0.055f * S, 0.022f * S));
                }
                float d = smin(dB, dH, 0.07f * S);
                d = std::min(d, dBill);
                d = std::min(d, dFl);
                d = std::min(d, dF);
                if (d > 0.0f) continue;
                const float own[5] = {dB, dH, dBill, dFl, dF};
                int part = 0;
                for (int k = 1; k < 5; ++k)
                    if (own[k] < own[part]) part = k;
                const float h = chash(x, y, z, chick ? 0xC41Cu : 0x9E46u);
                uint8_t c = black0;
                const float front = (bodyC.y - q.y) / (bodyR.y);   // +1 at the belly
                const float zr = (q.z / S);
                switch (part) {
                    case 0: {   // the body
                        if (chick) {
                            c = h < 0.5f ? down0 : down1;
                        } else {
                            const float side = std::fabs(q.x - cx) / bodyR.x;
                            const bool belly = front > -0.05f && side < 0.92f - 0.25f * std::max(0.0f, zr - 0.6f);
                            if (belly) c = zr > 0.72f ? yellow : (h < 0.6f ? white0 : white1);
                            else c = h < 0.7f ? black0 : black1;
                        }
                        break;
                    }
                    case 1: {   // the head
                        const CV hl = hq - headC;
                        if (chick) {
                            // the white face mask over the eyes and cheeks
                            c = (hl.y < 0.01f * S && hl.z < 0.07f * S && hl.z > -0.08f * S) ? mask : black0;
                        } else {
                            c = black0;
                            // the ear patch: behind the eye, low on the side of the head
                            if (std::fabs(hl.x) > 0.055f * S && hl.y > -0.02f * S && hl.z < 0.02f * S) c = ear;
                        }
                        break;
                    }
                    case 2: {   // the bill
                        c = black0;
                        if (!chick && (hq.z - (bill0.z + bill1.z) * 0.5f) < -0.004f * S) c = billStripe;
                        break;
                    }
                    case 3: c = chick ? down1 : (h < 0.5f ? black0 : slate); break;
                    case 4: c = foot; break;
                    default: break;
                }
                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = c;
            }
    return m;
}

inline VoxModel frame(Species sp, int clip, int f, float vox = 0.1f, float yawRad = 0.0f, bool square = false) {
    if (sp == kPenguin || sp == kPenguinChick)
        return penguinFrame(sp == kPenguinChick, clip, f, clipSpec(sp, clip).frames);
    if (sp == kGrouse) return grouseFrame(clip, f, clipSpec(sp, clip).frames);
    const Body b = bodyOf(sp);
    const Pose p = sp == kMuskOx ? oxPose(b, clip, f)
                   : sp == kFox  ? foxPose(b, clip, f)
                   : sp == kSkunk ? skunkPose(b, clip, f)
                   : sp == kRedFox ? foxPose(b, clip, f)
                   : sp == kMoose ? moosePose(b, clip, f)
                   : sp == kPorcupine ? porcPose(b, clip, f)
                   : sp == kArmadillo ? armaPose(b, clip, f)
                   : sp == kRabbit ? rabbitPose(b, clip, f)
                   : sp == kMouse ? mousePose(b, clip, f)
                   : sp == kSquirrel ? squirrelPose(b, clip, f)
                   : sp == kWalrus ? walrusPose(b, clip, f)
                   : (sp == kWhitetail || sp == kWhitetailBuck) ? whitetailPose(b, clip, f)
                   : sp == kWolf ? wolfPose(b, clip, f)
                   : sp == kBeaver ? beaverPose(b, clip, f)
                   : sp == kHare ? harePose(b, clip, f)
                   : sp == kChipmunk ? chipPose(b, clip, f)
                   : (sp == kBear || sp == kCub || sp == kPolarBear) ? bearPose(b, clip, f) : deerPose(b, clip, f);
    return render(sp, p, vox, yawRad, square);
}

// "gen_deer" / "gen_buck" / "gen_bear" -> the species, or -1.
inline int speciesOfDir(const std::string &dir) {
    const size_t cut = dir.find_last_of("/\\");
    const std::string leaf = cut == std::string::npos ? dir : dir.substr(cut + 1);
    if (leaf == "gen_deer") return kDoe;
    if (leaf == "gen_buck") return kBuck;
    if (leaf == "gen_bear") return kBear;
    if (leaf == "gen_bearcub") return kCub;
    if (leaf == "gen_caribou") return kCaribou;
    if (leaf == "gen_muskox") return kMuskOx;
    if (leaf == "gen_arcticfox") return kFox;
    if (leaf == "gen_polarbear") return kPolarBear;
    if (leaf == "gen_walrus") return kWalrus;
    if (leaf == "gen_penguin") return kPenguin;
    if (leaf == "gen_penguinchick") return kPenguinChick;
    if (leaf == "gen_skunk") return kSkunk;
    if (leaf == "gen_squirrel") return kSquirrel;
    if (leaf == "gen_redfox") return kRedFox;
    if (leaf == "gen_moose") return kMoose;
    if (leaf == "gen_porcupine") return kPorcupine;
    if (leaf == "gen_armadillo") return kArmadillo;
    if (leaf == "gen_rabbit") return kRabbit;
    if (leaf == "gen_mouse") return kMouse;
    if (leaf == "gen_whitetail") return kWhitetail;
    if (leaf == "gen_whitetailbuck") return kWhitetailBuck;
    if (leaf == "gen_wolf") return kWolf;
    if (leaf == "gen_beaver") return kBeaver;
    if (leaf == "gen_hare") return kHare;
    if (leaf == "gen_chipmunk") return kChipmunk;
    if (leaf == "gen_grouse") return kGrouse;
    return -1;
}

// The hook Bunnies::loadStrip asks for the WALK strip.
inline bool walkFrameFor(const std::string &dir, int f, VoxModel *out) {
    // THE 1 cm RABBIT TEST (see Bunnies::load): "gen_rabbit1cm_yN" is the hop at
    // 1 cm, turned N x 22.5 degrees in its voxels, on a square plan
    {
        const size_t cut = dir.find_last_of("/\\");
        const std::string leaf = cut == std::string::npos ? dir : dir.substr(cut + 1);
        // ...and the rabbit's three SITTING clips (see Bunnies::load)
        if (leaf == "gen_rabbit_idle" || leaf == "gen_rabbit_graze" || leaf == "gen_rabbit_groom") {
            const int c = leaf == "gen_rabbit_idle" ? kClipIdle : leaf == "gen_rabbit_graze" ? kClipGraze : kClipDrink;
            *out = frame(kRabbit, c, f);
            return true;
        }
        if (leaf.rfind("gen_rabbit1cm_y", 0) == 0 && leaf.size() > 15) {
            const int q = leaf[15] - '0';
            *out = frame(kRabbit, kClipWalk, f, 0.01f, float(q) * 0.39269908f, true);
            return true;
        }
    }
    const int s = speciesOfDir(dir);
    if (s < 0) return false;
    *out = frame(Species(s), kClipWalk, f);
    return true;
}

}  // namespace mammalgen
}  // namespace v2
