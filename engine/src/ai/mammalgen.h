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
#include "core/gensplit.h"   // V2_GEN_DECL_ONLY / V2_GEN_INLINE -- the generators' own translation unit

namespace v2 {

// The behaviours a generated marcher can be drawn doing. kClipWalk is the
// strip every marcher has (MarchSpec::frames); the rest exist only for a
// species that ships them -- see mammalgen::clipSpec.
// kClipClimb and kClipSwing (2026-10-01) are the spider monkey's: up a trunk, and
// brachiating from hold to hold -- see monkeyFrame.
enum MarchClip : int { kClipWalk = 0, kClipRun, kClipIdle, kClipGraze, kClipDrink, kClipAlert, kClipClimb, kClipSwing, kClipCount };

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
    // THE TROPICS' SPIDER MONKEY (2026-10-01) -- see monkeyFrame
    kSpiderMonkey,
    // ...ITS GREAT APES (2026-10-02) -- see apeFrame: the gorilla (the female),
    // the silverback (the male, his saddle and crest), and the orangutan
    kGorilla, kSilverback, kOrangutan,
    // ...AND ITS CATS (2026-10-02): the jaguar and the black panther -- a
    // melanistic jaguar, as the Americas' "black panther" is (Wikipedia, Black
    // panther: "melanistic jaguars are also known as black panthers"). The
    // wolf's digitigrade rig and gallop; their own body and coat -- see catMark.
    kJaguar, kPanther,
    // ...THE GORILLA'S INFANT (2026-10-02: "when the player kills the mom gorilla, the
    // baby gorillas should cry") and THE BEACH'S GHOST CRAB (see crabFrame)
    kGorillaBaby, kCrab,
    // ...AND (2026-10-02, "add an iguana and the wild boar") the green iguana (its own
    // pose and render -- see iguanaFrame) and the wild boar (the four-leg rig):
    //   WILD BOAR (Sus scrofa; Wikipedia, fetched 2026-10-02): "bulky, massively
    //     built ... short and relatively thin legs. The trunk is short and robust,
    //     while the hindquarters are comparatively underdeveloped. The region behind
    //     the shoulder blades rises into a HUMP and the neck is short and thick";
    //     "the head is very large, taking up to one-third of the body's entire
    //     length ... a plough"; "the eyes are small and deep-set and the ears long
    //     and broad"; TUSKS protruding in males; 75-80 cm at the shoulder, 150 cm
    //     long; "long, coarse BRISTLES ... the longest running along the back. These
    //     back bristles form the aforementioned MANE"; colour highly variable --
    //     here the dark grizzled grey-brown of Hawaii's feral pigs.
    kIguana, kWildBoar,
    // ...AND THE HEN'S CHICK (user 2026-10-04: "procedurally generate me a chick
    // that follow the chickens"). Chicken (Wikipedia, fetched 2026-10-04): "Newly
    // hatched chicks ... weigh ... about 37 g"; "The hen guards her chicks and
    // broods them ... She leads them to food and water and calls them towards
    // food. The chicks imprint on the hen and subsequently follow her
    // continually" -- "until they are several weeks old". Hatchery measurements
    // (thepoultrysite / Lohmann chick-quality reviews): 17-20 cm laid out from
    // the bill to the longest toe, so a body of about 10 cm; YELLOW DOWN, deep or
    // light. Red junglefowl (Wikipedia): chicks fledge at 4-5 weeks and stay with
    // the hen to about 12. The grouse's family -- see grouseFrame(chick).
    kChick,
    // ...AND THE WOLF'S PUP (user 2026-10-12: "import the wolf from v1.6? spawn cubs with the wolf"):
    // the gray wolf's body at a pup's proportions -- see bodyOf(kWolfPup) -- drawn at half the adult
    kWolfPup,
    // ...AND THE SNOW BUNNY (user 2026-11-20: "make a white version of the bunny ... put the white fox and white bunny
    // where theres snow on the top of mountains"): kRabbit in every way -- body, hop, sitting clips -- in a WHITE winter
    // coat (the snowshoe hare's: white all over, the black eye, black ear tips). See isRabbit.
    kSnowRabbit,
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
    if (sp == kRabbit || sp == kSnowRabbit) return 0.90f;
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
    // ...and its chick at 4: ten centimetres of down is three voxels across and
    // six long, 40 cm against the hen's metre (she is baked at 1.8x life). At
    // the grouse's 2.5 it was seven voxels and read as a crumb; at 3, four
    // voxels tall, the tropics' pasture grass hid it whole.
    if (sp == kChick) return 4.0f;
    // ...AND THE SPIDER MONKEY, the same way: 45 cm of body (and 75 of tail) at
    // 2.5, so its face keeps a mask and two eyes -- see monkeyFrame
    if (sp == kSpiderMonkey) return 2.5f;
    // THE APES, in their own (life) metres -- see apeFrame -- drawn at 1.75: the
    // silverback 2.9 m stood up and 1.55 m at the shoulder on his knuckles, a
    // head under the 2x bear; the female his body at 0.85 (1.4 m in life against
    // 1.67); the orangutan at 1.75 too (1.37 m stood, its arms 2.1 m across)
    if (sp == kSilverback || sp == kOrangutan) return 1.75f;
    if (sp == kGorilla) return 1.75f * 0.85f;
    // THE INFANT on the female's own-metre grid at half her drawing: ~1.3 m stood
    // up beside her 2.5, an infant's proportions (see apeDims) -- a year-old gorilla
    if (sp == kGorillaBaby) return 1.75f * 0.85f * 0.50f;
    // THE GHOST CRAB at 7 -- see crabFrame
    if (sp == kCrab) return 7.0f;
    // THE IGUANA at 2.5 (see iguanaFrame), THE BOAR at the deer's 2
    if (sp == kIguana) return 2.5f;
    // THE WOLF is modelled in its own metres (0.82 m at the withers) and drawn
    // at 2, the deer's own scale, so the pair stand in their true proportion.
    // THE MOOSE IS MODELLED IN ITS OWN METRES (1.95 m at the hump, a bull) and
    // drawn at 1.5 -- not the deer's 2, which would stand it 3.9 m at the
    // shoulder over a 1.8 m deer; at 1.5 it is 2.9 m, a head and more over them.
    if (sp == kMoose) return 1.5f;
    // THE WOLF PUP at half the adult's 2: a pup of ten weeks or so, about half its parents' height
    if (sp == kWolfPup) return 1.0f;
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
    if (sp == kRabbit || sp == kSnowRabbit) {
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
    if (sp == kChick) {   // see grouseFrame(chick): quicker little steps, pecking
        switch (clip) {
            case kClipWalk:  return ClipSpec{16, 20.0f, 0};
            case kClipRun:   return ClipSpec{12, 30.0f, 0};
            case kClipIdle:  return ClipSpec{16, 6.0f, 0};
            case kClipGraze: return ClipSpec{12, 10.0f, 0};
            case kClipDrink: return ClipSpec{12, 8.0f, 0};
            case kClipAlert: return ClipSpec{12, 12.0f, 6};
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
    if (sp == kSpiderMonkey) {   // see monkeyFrame
        switch (clip) {
            case kClipWalk:  return ClipSpec{16, 45.0f, 0};   // on all fours, the shoulders high (28.5 fps at 2.5)
            case kClipRun:   return ClipSpec{12, 95.0f, 0};   // the bound (60 fps at 2.5: five a second)
            case kClipIdle:  return ClipSpec{16, 5.0f, 0};    // sat up, looking about
            case kClipGraze: return ClipSpec{16, 6.0f, 0};    // EATING A BANANA, bite after bite
            case kClipDrink: return ClipSpec{12, 7.0f, 0};
            case kClipAlert: return ClipSpec{12, 10.0f, 4};   // up on its legs, arms raised, shaking
            case kClipClimb: return ClipSpec{16, 22.0f, 0};   // hand over hand up a trunk (1.2 m/s -- see kMonkeyClimbPerCycle)
            case kClipSwing: return ClipSpec{16, 30.0f, 0};   // brachiation: two holds a cycle
            default:         return ClipSpec{};
        }
    }
    if (sp == kIguana) {   // see iguanaFrame: 0.09 own a walk cycle, 0.16 a run
        switch (clip) {
            case kClipWalk:  return ClipSpec{16, 35.0f, 0};   // 0.5 m/s drawn
            case kClipRun:   return ClipSpec{12, 95.0f, 0};   // 3.0 m/s drawn: the dash for cover
            case kClipIdle:  return ClipSpec{16, 4.0f, 0};    // basking, a head bob now and then
            case kClipGraze: return ClipSpec{12, 6.0f, 0};    // eating leaves
            case kClipDrink: return ClipSpec{12, 6.0f, 0};
            case kClipAlert: return ClipSpec{12, 9.0f, 4};    // the display: up, dewlap out, bobbing
            default:         return ClipSpec{};
        }
    }
    if (sp == kCrab) {   // see crabFrame: 0.04 own a walk cycle (0.24 m drawn), 0.07 a run
        switch (clip) {
            case kClipWalk:  return ClipSpec{16, 81.0f, 0};    // 0.5 m/s drawn, sideways
            case kClipRun:   return ClipSpec{12, 210.0f, 0};   // 3 m/s drawn: the ghost crab's dash
            case kClipIdle:  return ClipSpec{16, 6.0f, 0};
            case kClipGraze: return ClipSpec{12, 12.0f, 0};   // claws to the mouth, one then the other
            case kClipDrink: return ClipSpec{12, 8.0f, 0};    // down on the wet sand, wetting its gills
            case kClipAlert: return ClipSpec{8, 12.0f, 4};    // up, claws raised and spread
            default:         return ClipSpec{};
        }
    }
    if (sp == kGorilla || sp == kSilverback || sp == kGorillaBaby) {   // see apeFrame
        switch (clip) {
            case kClipWalk:  return ClipSpec{16, 31.4f, 0};   // knuckle-walking: 0.5 own a cycle, 1.3 m/s drawn (the silverback)
            case kClipRun:   return ClipSpec{12, 64.8f, 0};   // the gallop: 0.7 own a cycle, 5 m/s drawn
            case kClipIdle:  return ClipSpec{16, 5.0f, 0};    // sat, looking about
            case kClipGraze: return ClipSpec{16, 6.0f, 0};    // EATING a stalk of wild celery
            case kClipDrink: return ClipSpec{12, 6.0f, 0};
            case kClipAlert: return ClipSpec{16, 11.0f, 6};   // up, then the CHEST BEAT looping
            default:         return ClipSpec{};
        }
    }
    if (sp == kOrangutan) {   // see apeFrame
        switch (clip) {
            case kClipWalk:  return ClipSpec{16, 24.2f, 0};   // on its fists: 0.4 own a cycle, 0.8 m/s drawn
            case kClipRun:   return ClipSpec{12, 54.6f, 0};   // a clumsy bound: 3 m/s drawn
            case kClipIdle:  return ClipSpec{16, 5.0f, 0};
            case kClipGraze: return ClipSpec{16, 6.0f, 0};    // EATING a fruit
            case kClipDrink: return ClipSpec{12, 6.0f, 0};
            case kClipAlert: return ClipSpec{16, 9.0f, 6};    // up, arms out, the kiss-squeak
            case kClipClimb: return ClipSpec{16, 14.0f, 0};   // hand over hand: 0.72 own a cycle, 0.8 m/s drawn
            case kClipSwing: return ClipSpec{16, 16.0f, 0};   // brachiation: two holds a cycle, 1.3 m/s drawn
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
        case kClipRun:   return (bear || sp == kFox || sp == kRedFox || sp == kWolf || sp == kWolfPup || sp == kWhitetail ||
                                 sp == kWhitetailBuck || sp == kJaguar || sp == kPanther || sp == kWildBoar) ? ClipSpec{12, 30.0f, 0}
                                                                                          : ClipSpec{12, 24.0f, 0};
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
    if (sp == kRabbit || sp == kSnowRabbit) {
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
    if (sp == kWolfPup) {
        // THE PUP (Wikipedia, Wolf: "pups ... leave the den at about three weeks ... their mother's
        // milk until 5-6 weeks"; a summer pup is a round, short-legged, big-headed and big-pawed copy
        // of its parents with a short muzzle and a stub of a tail): the adult's frame, its legs a fifth
        // shorter with the whole body let down onto them, a rounder barrel, a head a quarter bigger
        // on a muzzle two thirds as long, and a short tail. Drawn at half the adult (see sizeOf).
        b = bodyOf(kWolf);
        constexpr float kDown = 0.09f;   // what the shorter legs take off the body's height
        for (CV *c : {&b.chest, &b.barrel, &b.rump, &b.thigh, &b.shoulder, &b.topF, &b.topH, &b.neckBase, &b.head,
                      &b.tailBase})
            c->z -= kDown;
        b.l1F *= 0.80f, b.l2F *= 0.80f, b.l1H *= 0.80f, b.l2H *= 0.80f;
        b.rLoF *= 1.25f, b.rLoH *= 1.25f;   // the big paws' heavy forearms
        b.barrelR = {0.15f, 0.29f, 0.16f}, b.chestR = {0.16f, 0.19f, 0.19f};
        b.skullR = {0.12f, 0.15f, 0.115f};
        b.snoutLen = 0.13f, b.snoutR0 = 0.065f, b.snoutR1 = 0.05f;
        b.neckR0 = 0.13f, b.neckR1 = 0.11f;
        b.tailLen = 0.24f;
        return b;
    }
    if (sp == kWildBoar) {
        // THE WILD BOAR, in its own metres: 0.80 m at the hump, 1.45 m nose to
        // rump; the hindquarters lower than the shoulders, the thin short legs, the
        // big low head a third of its length on a neck too thick to turn.
        b = bodyOf(kDoe);
        b.SX = 9, b.SY = 17, b.SZ = 10;
        b.sc = 1.0f;
        b.chest = {0.0f, 0.62f, 0.55f}, b.chestR = {0.20f, 0.24f, 0.26f};
        b.barrel = {0.0f, 0.92f, 0.52f}, b.barrelR = {0.21f, 0.36f, 0.24f};
        b.rump = {0.0f, 1.22f, 0.50f}, b.rumpR = {0.17f, 0.18f, 0.20f};
        b.thigh = {0.09f, 1.22f, 0.44f}, b.thighR = {0.07f, 0.13f, 0.15f};
        b.shoulder = {0.11f, 0.60f, 0.62f};
        b.topF = {0.11f, 0.62f, 0.36f}, b.footF = {0.11f, 0.60f, 0.03f};
        b.topH = {0.10f, 1.24f, 0.38f}, b.footH = {0.10f, 1.30f, 0.03f};
        b.l1F = 0.17f, b.l2F = 0.20f, b.l1H = 0.19f, b.l2H = 0.21f;
        b.rUpF = 0.07f, b.rLoF = 0.035f, b.rUpH = 0.075f, b.rLoH = 0.035f;
        b.neckBase = {0.0f, 0.50f, 0.64f}, b.head = {0.0f, 0.30f, 0.52f};
        b.neckR0 = 0.20f, b.neckR1 = 0.16f;
        b.skullR = {0.12f, 0.17f, 0.13f};
        b.snoutLen = 0.25f, b.snoutR0 = 0.09f, b.snoutR1 = 0.075f;
        b.tailBase = {0.0f, 1.38f, 0.58f}, b.tailLen = 0.25f;
        return b;
    }
    if (sp == kJaguar || sp == kPanther) {
        // JAGUAR (Panthera onca; Wikipedia, fetched 2026-10-02), in its own
        // metres on the wolf's frame: "compact and muscular", 0.57-0.81 m at the
        // shoulder -- this one 0.70 -- 1.12-1.85 m nose to the root of the tail
        // (1.30 here), the tail 45-75 cm, "the shortest of any big cat" (0.62);
        // legs "shorter than the legs of other Panthera species with similar body
        // weight", stockier than a leopard's, and "a more square head" on
        // powerful jaws. The hips a shade over the shoulders, big round paws,
        // short rounded ears set wide. Drawn at 2, the wolf's own scale.
        b = bodyOf(kWolf);
        b.SX = 9, b.SY = 21, b.SZ = 11;
        b.chest = {0.0f, 0.48f, 0.50f}, b.chestR = {0.17f, 0.22f, 0.19f};
        b.barrel = {0.0f, 0.84f, 0.52f}, b.barrelR = {0.16f, 0.36f, 0.17f};
        b.rump = {0.0f, 1.16f, 0.55f}, b.rumpR = {0.15f, 0.17f, 0.17f};
        b.thigh = {0.10f, 1.16f, 0.45f}, b.thighR = {0.08f, 0.15f, 0.16f};
        b.shoulder = {0.10f, 0.50f, 0.52f};
        b.topF = {0.10f, 0.50f, 0.40f}, b.footF = {0.10f, 0.47f, 0.03f};
        b.topH = {0.10f, 1.18f, 0.44f}, b.footH = {0.10f, 1.24f, 0.03f};
        b.l1F = 0.19f, b.l2F = 0.21f, b.l1H = 0.21f, b.l2H = 0.26f;
        b.rUpF = 0.075f, b.rLoF = 0.052f, b.rUpH = 0.09f, b.rLoH = 0.052f;
        b.neckBase = {0.0f, 0.36f, 0.58f}, b.head = {0.0f, 0.18f, 0.62f};
        b.neckR0 = 0.14f, b.neckR1 = 0.11f;
        b.skullR = {0.12f, 0.115f, 0.10f};
        b.snoutLen = 0.10f, b.snoutR0 = 0.075f, b.snoutR1 = 0.066f;
        b.tailBase = {0.0f, 1.28f, 0.58f}, b.tailLen = 0.62f;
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

// THE WILD BOAR: the deer's walk and the bear's gallop at two-thirds of the stride
// (its legs are short), the big head carried LOW -- a plough, not a lookout -- and the
// thin tail swinging; the graze is ROOTING, the snout down in the earth.
inline Pose boarPose(const Body &b, int clip, int f) {
    Pose p = clip == kClipRun ? bearPose(b, clip, f) : deerPose(b, clip, f);
    Pose st;
    standFeet(b, &st);
    constexpr float kStride = 0.65f;
    for (int k = 0; k < 4; ++k) {
        p.foot[k] = st.foot[k] + (p.foot[k] - st.foot[k]) * kStride;
        p.shift[k] *= kStride;
    }
    p.off = p.off * 0.6f;
    if (clip == kClipRun) p.pivot = {0.0f, 0.92f, 0.52f};
    if (clip == kClipWalk || clip == kClipRun || clip == kClipIdle) {
        p.head = p.head + CV{0.0f, 0.0f, -0.05f};
        p.hPitch -= 0.15f;
    }
    if (clip == kClipAlert) p.foot[0].z = st.foot[0].z, p.foot[0].y = st.foot[0].y;   // no deer's stamp: it stands its ground
    p.tail = clip == kClipRun ? 0.6f : 0.1f + 0.15f * std::fabs(std::sin(float(f) * 0.8f));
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

inline VoxModel chickFrame(int clip, int f, int frames);
inline VoxModel grouseFrame(int clip, int f, int frames, bool chick = false) {
    if (chick) return chickFrame(clip, f, frames);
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

// -- THE CHICK, the grouse's family drawn small (see kChick) ----------------
// The grouse's own pose (grousePose -- the head-bobbing walk, the peck, the
// look about) scaled to a body a third the size, and the same render: a body
// of smooth-min ellipsoids, a round head, a bill, the legs rasterised as lines
// so they never break. Down all over, deep and light yellow, an orange-pink
// bill and legs. No fan, ruff, crest or comb -- a chick has none -- and no
// painted eyes (user 2026-10-04: no eye marks on the life). Own metres, life
// size; sizeOf(kChick) draws it at 2.5.
inline VoxModel chickFrame(int clip, int f, int frames) {
    GrousePose ps = grousePose(clip, f, frames);
    constexpr float k = 0.35f;   // the grouse's offsets, at a chick's size
    ps.bob *= k, ps.headY *= k, ps.headZ *= k;
    for (int i = 0; i < 2; ++i) ps.footY[i] *= k, ps.footZ[i] *= k;
    const float size = sizeOf(kChick), V = 0.1f / size;
    // own metres: the bill at y ~0, the tail to 0.15. THREE voxels across with
    // the body on the middle one, so it is symmetric.
    const float GX = 0.075f, GY = 0.16f, GZ = 0.15f;   // three across at 4: odd, so centred
    const int SX = int(GX / V + 0.5f), SY = int(GY / V + 0.5f), SZ = int(GZ / V + 0.5f);
    const float cx = 0.5f * GX;
    const CV P0{cx, 0.09f, 0.0f};   // between the feet

    auto rotX = [](CV v, float a) { const float c = std::cos(a), s = std::sin(a); return CV{v.x, v.y * c - v.z * s, v.y * s + v.z * c}; };
    auto rotZ = [](CV v, float a) { const float c = std::cos(a), s = std::sin(a); return CV{v.x * c - v.y * s, v.x * s + v.y * c, v.z}; };
    auto toBody = [&](CV p) { return rotX(p - P0 - CV{0.0f, 0.0f, ps.bob}, -ps.lean) + P0; };

    // (SLIMMER, 2026-10-11, user: "carve out the chicks a bit. they are too fat in my
    //  opinion": the ball was 8.4 cm wide in a 7.5 cm grid -- every layer filled the three
    //  columns -- now 7.2 by 7.8 tall, so the top and the belly round off)
    const CV bodyC{cx, 0.092f, 0.058f}, bodyR{0.036f, 0.052f, 0.039f};   // a ball of down, longer than wide
    const CV neckRoot{cx, 0.055f, 0.085f};
    const CV headC{cx, 0.040f + ps.headY, 0.112f + ps.headZ};
    const float headR = 0.027f;   // (was 0.030 -- see the body's note)
    auto headL = [&](CV q) {
        CV r = q - neckRoot;
        r = rotZ(r, -ps.hYaw);
        r = rotX(r, ps.hPitch);
        return r + neckRoot;
    };
    auto headW = [&](CV q) {
        CV r = q - neckRoot;
        r = rotX(r, -ps.hPitch);
        r = rotZ(r, ps.hYaw);
        return r + neckRoot;
    };
    const CV headAt = headW(headC);
    const CV billAt{cx, 0.016f + ps.headY, 0.108f + ps.headZ};   // the tip (inside the grid at the bob's furthest)

    VoxModel m;
    m.sx = SX, m.sy = SY, m.sz = SZ;
    m.m.assign(size_t(SX) * SY * SZ, 0);
    int np = 0;
    auto add = [&](int r, int g, int b) {
        m.pal[size_t(np)] = {uint8_t(r), uint8_t(g), uint8_t(b), 255};
        return uint8_t(++np);
    };
    const uint8_t down0 = add(244, 212, 86), down1 = add(250, 228, 128), down2 = add(228, 190, 66);
    const uint8_t billC = add(236, 150, 84), legC = add(232, 160, 96);

    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const CV g{(float(x) + 0.5f) * V, (float(y) + 0.5f) * V, (float(z) + 0.5f) * V};
                const CV q = toBody(g);
                const float dB = sdEllipsoid(q, bodyC, bodyR);
                const CV hq = headL(q);
                const float dN = sdCapsule(q, neckRoot, headAt, 0.022f, 0.020f);
                const float dH = clen(hq - headC) - headR;
                float d = smin(dB, dN, 0.015f);
                d = smin(d, dH, 0.012f);
                if (d > 0.0f) continue;
                const float h = chash(x, y, z, 0xC41Cu);
                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = h < 0.5f ? down0 : h < 0.8f ? down1 : down2;
            }
    // the legs and feet -- lines, so they never break
    auto put = [&](CV pb, uint8_t c) {
        const int x = int(std::floor(pb.x / V)), y = int(std::floor(pb.y / V)), z = int(std::floor(pb.z / V));
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return;
        m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = c;
    };
    auto toGrid = [&](CV b) { return rotX(b - P0, ps.lean) + P0 + CV{0.0f, 0.0f, ps.bob}; };
    for (int i = 0; i < 2; ++i) {
        const float sx = i ? 1.0f : -1.0f;
        const CV hip = toGrid(CV{cx + sx * 0.030f, 0.092f, 0.024f});
        const CV foot{cx + sx * 0.030f, 0.088f + ps.footY[i], 0.002f + ps.footZ[i]};
        for (int j = 0; j <= 8; ++j) put(hip + (foot - hip) * (float(j) / 8.0f), legC);
    }
    // THE BILL, A POINT: thinner than a voxel, so it is put, not rendered --
    // the one orange voxel at the front of the head
    put(toGrid(headW(billAt)), billC);
    return m;
}

// ---------------------------------------------------------------------------
// THE TROPICS' SPIDER MONKEY (user 2026-10-01: "procedurally generate a high
// quality monkey in the tropics. have this monkey have eating banana
// animations, swinging from tree to tree animations. climbing tree
// animations. have the group together in 1-3").
//
// GEOFFROY'S SPIDER MONKEY (Ateles geoffroyi), Wikipedia, fetched 2026-10-01:
// head and body 30-63 cm, TAIL LONGER at 63-85 cm and PREHENSILE ("can support
// the entire weight of the monkey and is used as an extra limb"), 6-9 kg, ARMS
// ABOUT 25% LONGER THAN THE LEGS; coat buff to reddish-brown, DARK OR BLACK
// HANDS AND FEET, "a pale mask and bare skin around the eyes and muzzle";
// moves by BRACHIATION -- "swinging from the arms with assistance from the
// prehensile tail"; 70-80% of its feeding is ripe fruit; forages in subgroups
// of two to six; calls with WHINNIES (two to twelve quick rises and falls).
//
// This one: 0.45 m head and body, a 0.75 m tail, arms 0.56 m to the fingertip
// against 0.46 m of leg -- the golden-brown Central American form, darker on
// the back and down the limbs to black hands and feet, a dark crown, the pale
// mask round eyes and muzzle. Modelled in its own metres and drawn at
// sizeOf(kSpiderMonkey) = 2.5 (the game's small animals are drawn at about
// twice life; 2.5 is the grouse's, which is what a 45 cm body needs to keep a
// face). Its own pose and render, like the grouse and the penguin: a monkey is
// not a quadruped on mammalgen's four-leg rig.
//
// ITS CLIPS: walk and run on all fours (the long arms carry the shoulders
// high), idle SAT UP looking about, graze = EATING A BANANA (sat, peeled, bite
// after bite), drink (crouched to the water), alert (up on its hind legs, arms
// raised, shaking -- the spider monkey's threat), and two of its own:
// kClipClimb -- hand over hand up a trunk, drawn UPRIGHT with its face to the
// bark at y = kMonkeyContactY, so the engine stands it against a trunk without
// a tilt -- and kClipSwing -- BRACHIATION, hanging under a hand at z =
// kMonkeyGripZ, the body swinging forward under the hold while the free hand
// reaches the next; the holding hand slides back kMonkeySwingReach in the grid
// each half cycle, which is the world standing still under it while the model
// travels forward at kMonkeySwingReach x size x fps / 8.
// ---------------------------------------------------------------------------
inline constexpr float kMonkeyGX = 0.56f, kMonkeyGY = 1.10f, kMonkeyGZ = 1.06f;   // own metres
inline constexpr float kMonkeyContactY = 0.10f;   // climb: the bark plane, grid y (own metres)
inline constexpr float kMonkeyGripZ = 1.02f;      // swing: the hold, grid z (own metres)
inline constexpr float kMonkeySwingReach = 0.40f; // swing: one hand to the next (own metres)
inline constexpr float kMonkeySwingY = 0.40f;     // swing: the body's place along the grid (own metres)
inline constexpr float kMonkeyClimbPerCycle = 0.56f;   // climb: how far up one clip cycle carries it (own metres)
// swing: where in the grid (y, own metres) a NEW hold is taken -- the arm hanging
// back at 0.45 rad from a shoulder at kMonkeySwingY; the hold then slides back
// kMonkeySwingReach over the half cycle (see monkeyPose's kClipSwing)
inline constexpr float kMonkeySwingArm = 0.48f;
inline float monkeySwingHoldY(float half) { return kMonkeySwingY - kMonkeySwingArm * 0.43496553f + kMonkeySwingReach * half; }
inline constexpr float kMonkeySitY = 0.46f;       // idle / eat: the body's place along the grid (own metres)

struct MonkeyPose {
    CV pelvis, chest, head;      // torso line and the head's centre
    CV face{0.0f, -1.0f, 0.0f};  // where the face looks
    CV back{0.0f, 0.0f, 1.0f};   // the back's outward normal (for the darker saddle)
    CV hand[2], foot[2];         // targets, [0] left (-x), [1] right (+x)
    CV elbowBend[2], kneeBend[2];
    CV tail[5];                  // the tail's centre line, base to tip
    bool banana = false;         // eating: the banana in the right hand
    CV bananaTip{0, 0, 0};
    float peel = 0.0f;           // how much of it is gone, 0..1
    float mouth = 0.0f;          // open (the alert's scream, a bite)
};

inline MonkeyPose monkeyPose(int clip, int f, int frames) {
    MonkeyPose p;
    const float cx = 0.5f * kMonkeyGX;
    const float t = float(f) / float(std::max(1, frames));
    const float ph = 2.0f * kPi * t;
    auto set = [&](CV pel, CV ch, CV hd) { p.pelvis = pel, p.chest = ch, p.head = hd; };
    for (int k = 0; k < 2; ++k) {
        const float s = k ? 1.0f : -1.0f;
        p.elbowBend[k] = CV{s * 0.6f, 0.6f, 0.0f};   // elbows back and out
        p.kneeBend[k] = CV{s * 0.3f, -1.0f, 0.2f};   // knees forward
    }
    switch (clip) {
        case kClipWalk:
        case kClipRun: {
            const bool run = clip == kClipRun;
            const float bob = run ? 0.035f * std::fabs(std::sin(ph)) : 0.012f * std::fabs(std::sin(2.0f * ph));
            set(CV{cx, 0.53f, 0.32f + bob}, CV{cx, 0.25f, 0.40f + bob}, CV{cx, 0.10f, 0.47f + bob});
            // strides that carry the row's speeds without skating: 0.20 x 2.5 = 0.5 m a
            // walk cycle (0.9 m/s), 0.32 x 2.5 = 0.8 m a bound (4 m/s) -- see the monkey row
            const float stride = run ? 0.32f : 0.20f, lift = run ? 0.09f : 0.05f;
            for (int k = 0; k < 2; ++k) {
                const float s = k ? 1.0f : -1.0f;
                // the walk is a diagonal sequence; the run a bound (both hands, then both feet)
                const float hPh = ph + (run ? 0.0f : (k ? kPi : 0.0f));
                const float fPh = ph + (run ? kPi * 0.9f : (k ? 0.0f : kPi)) + (run ? float(k) * 0.25f : 0.0f);
                float dy = 0.0f, dz = 0.0f;
                gaitFoot(std::fmod(hPh / (2.0f * kPi) + 1.0f, 1.0f), 0.6f, stride, lift, &dy, &dz);
                p.hand[k] = CV{cx + s * 0.075f, 0.18f + dy, dz};
                gaitFoot(std::fmod(fPh / (2.0f * kPi) + 1.0f, 1.0f), 0.6f, stride, lift, &dy, &dz);
                p.foot[k] = CV{cx + s * 0.07f, 0.56f + dy, dz};
            }
            // the tail ARCHES up over the back and curls at the tip -- swaying with the step
            const float sw = (run ? 0.03f : 0.05f) * std::sin(ph);
            p.tail[0] = CV{cx, 0.60f, 0.35f + bob};
            p.tail[1] = CV{cx + sw * 0.4f, 0.74f, run ? 0.42f : 0.52f};
            p.tail[2] = CV{cx + sw, 0.88f, run ? 0.46f : 0.62f};
            p.tail[3] = CV{cx + sw * 1.4f, 1.00f, run ? 0.44f : 0.62f};
            p.tail[4] = CV{cx + sw * 1.6f, 1.04f, run ? 0.38f : 0.55f};
            p.back = CV{0.0f, 0.15f, 1.0f};
            break;
        }
        case kClipIdle:
        case kClipGraze: {
            // SAT UP: haunches on the ground, knees up, the back upright
            const bool eat = clip == kClipGraze;
            const float breathe = 0.004f * std::sin(ph * 2.0f);
            set(CV{cx, 0.48f, 0.11f}, CV{cx, 0.44f, 0.37f + breathe}, CV{cx, 0.41f, 0.50f + breathe});
            float look = eat ? 0.15f * std::sin(ph) : 0.75f * std::clamp(1.6f * std::sin(ph), -1.0f, 1.0f);
            float nod = 0.0f;
            for (int k = 0; k < 2; ++k) {
                const float s = k ? 1.0f : -1.0f;
                p.foot[k] = CV{cx + s * 0.075f, 0.30f, 0.0f};
                p.hand[k] = CV{cx + s * 0.09f, 0.30f, 0.17f};   // forearms on the knees
                p.elbowBend[k] = CV{s * 1.0f, 0.2f, -0.3f};
                p.kneeBend[k] = CV{s * 0.4f, -0.6f, 1.0f};
            }
            if (eat) {
                // THE BANANA: up to the mouth, a bite, down to the lap to chew -- twice a cycle;
                // the left hand steadies it, the peel hanging back over the fist
                const float u = 0.5f - 0.5f * std::cos(2.0f * ph);   // 0 lap .. 1 mouth
                const CV lap{cx + 0.05f, 0.31f, 0.24f}, mouth{cx + 0.015f, 0.33f, 0.46f};
                p.hand[1] = lap + (mouth - lap) * u;
                p.hand[0] = p.hand[1] + CV{-0.07f, 0.03f, -0.06f};
                p.elbowBend[1] = CV{1.0f, 0.3f, -0.4f};
                p.elbowBend[0] = CV{-1.0f, 0.3f, -0.4f};
                p.banana = true;
                p.bananaTip = p.hand[1] + CV{-0.02f, -0.06f, 0.10f};
                p.peel = 0.15f + 0.55f * t;                   // eaten down through the cycle
                nod = -0.22f * u;                             // the head comes to meet it
                p.mouth = u > 0.85f ? 1.0f : 0.0f;
            } else if (f >= 11 && f <= 13) {
                p.hand[1] = CV{cx + 0.10f, 0.40f, 0.42f};     // a scratch behind the ear
                p.elbowBend[1] = CV{1.0f, 0.0f, 0.5f};
            }
            // the head turned and tipped about the neck
            const CV neck{cx, 0.43f, 0.45f};
            const float cy = std::cos(look), sy = std::sin(look);
            p.face = CV{-sy, -cy, nod};
            p.face = p.face * (1.0f / clen(p.face));
            p.head = neck + CV{-sy * 0.03f, -cy * 0.03f, 0.05f + nod * 0.08f};
            p.back = CV{0.0f, 1.0f, 0.05f};
            // the tail lies coiled on the ground behind and to one side
            p.tail[0] = CV{cx, 0.55f, 0.08f};
            p.tail[1] = CV{cx + 0.05f, 0.70f, 0.03f};
            p.tail[2] = CV{cx + 0.16f, 0.82f, 0.03f};
            p.tail[3] = CV{cx + 0.20f, 0.96f, 0.04f};
            p.tail[4] = CV{cx + 0.12f, 1.03f, 0.06f + 0.02f * std::sin(ph)};   // the tip flicks
            break;
        }
        case kClipDrink: {
            // crouched on all fours at the water, the face down to it, lapping
            const float lap = 0.012f * std::sin(ph * 2.0f);
            set(CV{cx, 0.50f, 0.22f}, CV{cx, 0.27f, 0.22f}, CV{cx, 0.12f, 0.10f + lap});
            for (int k = 0; k < 2; ++k) {
                const float s = k ? 1.0f : -1.0f;
                p.hand[k] = CV{cx + s * 0.10f, 0.16f, 0.0f};
                p.foot[k] = CV{cx + s * 0.08f, 0.44f, 0.0f};
                p.kneeBend[k] = CV{s * 0.5f, -0.4f, 1.0f};
                p.elbowBend[k] = CV{s * 1.0f, 0.4f, 0.4f};
            }
            p.face = CV{0.0f, -0.55f, -0.83f};
            p.mouth = (f & 2) ? 1.0f : 0.0f;
            p.tail[0] = CV{cx, 0.57f, 0.24f};
            p.tail[1] = CV{cx, 0.70f, 0.36f};
            p.tail[2] = CV{cx + 0.04f, 0.84f, 0.40f};
            p.tail[3] = CV{cx + 0.06f, 0.96f, 0.34f};
            p.tail[4] = CV{cx + 0.05f, 1.02f, 0.26f};
            p.back = CV{0.0f, 0.0f, 1.0f};
            break;
        }
        case kClipAlert: {
            // UP ON ITS HIND LEGS, arms raised, shaking -- and screaming at you
            const float rise = smooth01(std::min(1.0f, float(f) / 4.0f));
            const float shake = f >= 4 ? 0.05f * std::sin(float(f - 4) * kPi * 0.75f) : 0.0f;
            const CV sitP{cx, 0.48f, 0.11f}, upP{cx, 0.50f, 0.36f};
            const CV sitC{cx, 0.44f, 0.37f}, upC{cx, 0.47f, 0.64f};
            set(sitP + (upP - sitP) * rise, sitC + (upC - sitC) * rise + CV{shake * 0.3f, 0.0f, 0.0f},
                CV{cx, 0.44f, 0.50f} + (CV{cx, 0.45f, 0.77f} - CV{cx, 0.44f, 0.50f}) * rise);
            for (int k = 0; k < 2; ++k) {
                const float s = k ? 1.0f : -1.0f;
                p.foot[k] = CV{cx + s * 0.08f, 0.44f + 0.04f * s * rise, 0.0f};
                p.kneeBend[k] = CV{s * 0.4f, -1.0f, 0.3f};
                const CV down{cx + s * 0.09f, 0.30f, 0.17f}, up{cx + s * 0.17f, 0.40f + shake, 0.98f + s * shake};
                p.hand[k] = down + (up - down) * rise;
                p.elbowBend[k] = CV{s * 1.0f, 0.3f, 0.0f};
            }
            p.mouth = f >= 3 ? 1.0f : 0.0f;
            p.face = CV{0.0f, -1.0f, 0.15f * rise};
            p.face = p.face * (1.0f / clen(p.face));
            p.back = CV{0.0f, 1.0f, 0.0f};
            // the tail up behind it as a third leg, the tip curled
            p.tail[0] = CV{cx, 0.55f, 0.30f * rise + 0.08f};
            p.tail[1] = CV{cx, 0.68f, 0.18f * rise + 0.04f};
            p.tail[2] = CV{cx + 0.03f, 0.82f, 0.05f};
            p.tail[3] = CV{cx + 0.08f, 0.95f, 0.04f};
            p.tail[4] = CV{cx + 0.04f, 1.03f, 0.08f};
            break;
        }
        case kClipClimb: {
            // HAND OVER HAND UP THE TRUNK: upright, face to the bark at kMonkeyContactY,
            // the body pulled up 0.12 m each half cycle as the hold moves down past it
            const float yc = kMonkeyContactY;
            const float half = std::fmod(t * 2.0f, 1.0f);    // 0..1 within a half cycle
            const int lead = t < 0.5f ? 0 : 1;               // which hand reaches
            const float pull = 0.03f * std::sin(half * kPi);
            set(CV{cx, yc + 0.13f, 0.30f + pull}, CV{cx, yc + 0.11f, 0.62f + pull}, CV{cx, yc + 0.13f, 0.76f + pull});
            p.face = CV{0.0f, -0.55f, 0.83f};                // looking up the trunk
            for (int k = 0; k < 2; ++k) {
                const float s = k ? 1.0f : -1.0f;
                // the reaching hand rises 0.95 -> high; the holding hand slides down as the body climbs
                const float z = (k == lead) ? 0.70f + 0.28f * smooth01(half) : 0.98f - 0.28f * smooth01(half);
                p.hand[k] = CV{cx + s * 0.085f, yc, z};
                const float fz = (k != lead) ? 0.12f + 0.20f * smooth01(half) : 0.32f - 0.20f * smooth01(half);
                p.foot[k] = CV{cx + s * 0.08f, yc, fz};
                p.elbowBend[k] = CV{s * 1.0f, 0.5f, -0.4f};
                p.kneeBend[k] = CV{s * 0.8f, 0.6f, 0.2f};    // knees out and back from the bark
            }
            p.back = CV{0.0f, 1.0f, 0.0f};
            // the tail hangs down the trunk and hooks round it
            p.tail[0] = CV{cx, yc + 0.17f, 0.26f + pull};
            p.tail[1] = CV{cx + 0.02f, yc + 0.20f, 0.10f};
            p.tail[2] = CV{cx + 0.06f, yc + 0.18f, 0.02f};
            p.tail[3] = CV{cx + 0.10f, yc + 0.08f, 0.02f};
            p.tail[4] = CV{cx + 0.08f, yc + 0.02f, 0.06f};
            break;
        }
        case kClipSwing: {
            // BRACHIATION: hanging under one hand, the body swinging forward beneath the
            // hold; the free hand reaches the next hold; the tail curls up behind to the branch
            const float half = std::fmod(t * 2.0f, 1.0f);
            const int hold = t < 0.5f ? 0 : 1, freeH = 1 - hold;
            const float arm = 0.48f;
            const float yA = kMonkeySwingY - arm * std::sin(0.45f);   // where a new hold is taken
            const float gy = yA + kMonkeySwingReach * half;            // the hold, sliding back in the grid
            const float th = 0.45f - 0.90f * half;                    // the pendulum: behind -> ahead
            const CV grip{cx + (hold ? 0.06f : -0.06f), gy, kMonkeyGripZ};
            const CV shoulder = grip + CV{(hold ? -0.03f : 0.03f), arm * std::sin(th), -arm * std::cos(th)};
            // the torso hangs on from the shoulder, swinging a little behind the arm
            const CV down{0.0f, 0.35f * std::sin(th * 0.8f), -1.0f};
            const CV dn = down * (1.0f / clen(down));
            const CV chest = CV{cx, shoulder.y, shoulder.z - 0.04f};
            set(chest + dn * 0.30f, chest, chest + CV{0.0f, -0.04f, 0.10f});
            p.face = CV{0.0f, -0.9f, 0.4f};
            p.hand[hold] = grip;
            p.elbowBend[hold] = CV{hold ? 1.0f : -1.0f, 0.0f, 0.0f};
            // the free hand: low and back at the start, up to the next hold at the end
            const CV nextHold{cx + (freeH ? 0.06f : -0.06f), yA, kMonkeyGripZ};
            const CV low{cx + (freeH ? 0.10f : -0.10f), chest.y + 0.05f, chest.z - 0.10f};
            p.hand[freeH] = low + (nextHold - low) * smooth01(std::clamp((half - 0.25f) / 0.75f, 0.0f, 1.0f));
            p.elbowBend[freeH] = CV{freeH ? 1.0f : -1.0f, 0.4f, -0.3f};
            for (int k = 0; k < 2; ++k) {
                const float s = k ? 1.0f : -1.0f;
                const float kick = 0.10f * std::sin(th + float(k));
                p.foot[k] = p.pelvis + CV{s * 0.07f, 0.06f + kick, -0.36f};
                p.kneeBend[k] = CV{s * 0.3f, -1.0f, 0.3f};
            }
            p.back = CV{0.0f, 1.0f, 0.0f};
            // the tail: back and up, the tip hooked over the branch behind the hold
            p.tail[0] = p.pelvis + CV{0.0f, 0.06f, 0.02f};
            p.tail[1] = p.pelvis + CV{0.02f, 0.20f, 0.18f};
            p.tail[2] = CV{cx + 0.03f, std::min(1.02f, gy + 0.38f), 0.80f};
            p.tail[3] = CV{cx + 0.03f, std::min(1.04f, gy + 0.48f), 0.96f};
            p.tail[4] = CV{cx + 0.02f, std::min(1.05f, gy + 0.44f), kMonkeyGripZ};
            break;
        }
        default: break;
    }
    return p;
}

inline VoxModel monkeyFrame(int clip, int f, int frames) {
    const MonkeyPose ps = monkeyPose(clip, f, frames);
    const float size = sizeOf(kSpiderMonkey), V = 0.1f / size;
    const int SX = int(kMonkeyGX / V + 0.5f), SY = int(kMonkeyGY / V + 0.5f), SZ = int(kMonkeyGZ / V + 0.5f);
    // the skeleton: shoulders and hips off the torso line, limbs by two-bone IK
    const CV up = ps.chest - ps.pelvis;
    const CV upN = up * (1.0f / std::max(1e-4f, clen(up)));
    const CV sideN{1.0f, 0.0f, 0.0f};
    const float uA = 0.25f, lA = 0.24f, uL = 0.21f, lL = 0.20f;   // upper/fore arm, thigh/shin (+hands, feet)
    CV sh[2], el[2], hp[2], kn[2];
    for (int k = 0; k < 2; ++k) {
        const float s = k ? 1.0f : -1.0f;
        sh[k] = ps.chest + sideN * (s * 0.075f) + upN * 0.04f;
        hp[k] = ps.pelvis + sideN * (s * 0.055f);
        el[k] = ik(sh[k], ps.hand[k], uA, lA, ps.elbowBend[k]);
        kn[k] = ik(hp[k], ps.foot[k], uL, lL, ps.kneeBend[k]);
    }
    const CV neck = ps.chest + upN * 0.07f;
    const CV muzzle = ps.head + ps.face * 0.045f + CV{0.0f, 0.0f, -0.018f};

    VoxModel m;
    m.sx = SX, m.sy = SY, m.sz = SZ;
    m.m.assign(size_t(SX) * SY * SZ, 0);
    int np = 0;
    auto add = [&](int r, int g, int b) {
        m.pal[size_t(np)] = {uint8_t(r), uint8_t(g), uint8_t(b), 255};
        return uint8_t(++np);
    };
    // GEOFFROY'S: golden-brown, a darker saddle and limbs, black hands and feet,
    // a dark crown, the pale bare mask round eyes and muzzle
    const uint8_t coat0 = add(184, 128, 74), coat1 = add(168, 114, 64), coat2 = add(198, 142, 86);
    const uint8_t saddle0 = add(134, 88, 52), saddle1 = add(118, 76, 46), belly = add(206, 164, 112);
    const uint8_t limb = add(92, 64, 44), black = add(40, 32, 30), crown = add(56, 42, 36);
    const uint8_t mask = add(222, 188, 162), eye = add(24, 16, 14), mouthC = add(96, 46, 44);
    const uint8_t ban0 = add(238, 202, 56), ban1 = add(210, 172, 40), banTip = add(92, 66, 38), banFlesh = add(244, 234, 194);

    auto sdLimb = [&](CV q, CV a, CV b, float ra, float rb) { return sdCapsule(q, a, b, ra, rb); };
    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const CV q{(float(x) + 0.5f) * V, (float(y) + 0.5f) * V, (float(z) + 0.5f) * V};
                // the torso: a ribcage and a narrower belly down to the pelvis
                float dT = sdCapsule(q, ps.chest, ps.pelvis, 0.085f, 0.068f);
                dT = smin(dT, clen(q - (ps.pelvis + (ps.chest - ps.pelvis) * 0.45f)) - 0.078f, 0.03f);
                const float dN = sdCapsule(q, ps.chest, ps.head + (neck - ps.head) * 0.2f, 0.05f, 0.040f);   // chest to head: always joined
                const float dH = clen(q - ps.head) - 0.064f;
                const float dM = sdEllipsoid(q, muzzle, CV{0.032f, 0.030f, 0.026f});
                float dE = 1e9f;   // the small round ears, low on the sides of the head
                for (int s = -1; s <= 1; s += 2) dE = std::min(dE, clen(q - (ps.head + sideN * (float(s) * 0.062f) + CV{0.0f, 0.012f, 0.0f})) - 0.018f);
                float dA = 1e9f, dL = 1e9f, dHand = 1e9f, dFoot = 1e9f;
                for (int k = 0; k < 2; ++k) {
                    dA = std::min(dA, std::min(sdLimb(q, sh[k], el[k], 0.034f, 0.028f), sdLimb(q, el[k], ps.hand[k], 0.026f, 0.020f)));
                    dL = std::min(dL, std::min(sdLimb(q, hp[k], kn[k], 0.042f, 0.032f), sdLimb(q, kn[k], ps.foot[k], 0.028f, 0.022f)));
                    const CV fa = ps.hand[k] - el[k], fl = ps.foot[k] - kn[k];
                    dHand = std::min(dHand, sdCapsule(q, ps.hand[k], ps.hand[k] + fa * (0.07f / std::max(1e-3f, clen(fa))), 0.022f, 0.016f));
                    dFoot = std::min(dFoot, sdCapsule(q, ps.foot[k], ps.foot[k] + CV{0.0f, -0.045f, 0.0f} + fl * (0.02f / std::max(1e-3f, clen(fl))), 0.024f, 0.020f));
                }
                float dTail = 1e9f;
                for (int i = 0; i < 4; ++i) {
                    const float r0 = 0.024f - 0.003f * float(i), r1 = 0.024f - 0.003f * float(i + 1);
                    dTail = std::min(dTail, sdCapsule(q, ps.tail[i], ps.tail[i + 1], r0, r1));
                }
                float d = smin(dT, dN, 0.025f);
                d = smin(d, dH, 0.02f);
                d = std::min(d, dM);
                d = std::min(d, dE);
                d = smin(d, dA, 0.02f);
                d = smin(d, dL, 0.025f);
                d = std::min(d, std::min(dHand, dFoot));
                d = smin(d, dTail, 0.015f);
                if (d > 0.0f) continue;
                const float own[9] = {dT, dN, dH, dM, dE, dA, dL, dHand < dFoot ? dHand : dFoot, dTail};
                int part = 0;
                for (int i = 1; i < 9; ++i)
                    if (own[i] < own[part]) part = i;
                const float h = chash(x, y, z, 0xA7E1u);
                uint8_t c = h < 0.4f ? coat0 : h < 0.75f ? coat1 : coat2;
                switch (part) {
                    case 0: {   // the torso: the darker saddle along the back, the pale belly
                        const CV r = q - (ps.pelvis + (ps.chest - ps.pelvis) * 0.5f);
                        const float b = cdot(r, ps.back);
                        if (b > 0.03f) c = h < 0.5f ? saddle0 : saddle1;
                        else if (b < -0.04f) c = belly;
                        break;
                    }
                    case 1: c = coat1; break;
                    case 2: {   // the head: dark crown, the pale mask, the eyes
                        const CV r = q - ps.head;
                        const float fwd = cdot(r, ps.face) / 0.064f, upw = r.z / 0.064f;
                        if (fwd > 0.35f && upw < 0.45f) c = mask;
                        else if (upw > 0.25f || fwd < -0.2f) c = crown;
                        else c = saddle1;
                        break;
                    }
                    case 3: c = (ps.mouth > 0.5f && q.z < muzzle.z - 0.006f) ? mouthC : mask; break;
                    case 4: c = black; break;
                    case 5: {   // arms: coat at the shoulder, darkening to black below the elbow
                        float best = 1e9f;
                        bool fore = false;
                        for (int k = 0; k < 2; ++k) {
                            const float a = sdCapsule(q, sh[k], el[k], 0.034f, 0.028f), b = sdCapsule(q, el[k], ps.hand[k], 0.026f, 0.020f);
                            if (a < best) best = a, fore = false;
                            if (b < best) best = b, fore = true;
                        }
                        c = fore ? black : limb;
                        break;
                    }
                    case 6: {   // legs: the same, black from the knee
                        float best = 1e9f;
                        bool shin = false;
                        for (int k = 0; k < 2; ++k) {
                            const float a = sdCapsule(q, hp[k], kn[k], 0.042f, 0.032f), b = sdCapsule(q, kn[k], ps.foot[k], 0.028f, 0.022f);
                            if (a < best) best = a, shin = false;
                            if (b < best) best = b, shin = true;
                        }
                        c = shin ? black : limb;
                        break;
                    }
                    case 7: c = black; break;
                    case 8: c = h < 0.5f ? saddle0 : coat1; break;   // the tail: the back's brown
                    default: break;
                }
                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = c;
            }
    // -- THE THIN PARTS, RASTERISED, so no limb or the tail breaks where the grid falls --
    auto put = [&](CV b, uint8_t c, bool over) {
        const int x = int(std::floor(b.x / V)), y = int(std::floor(b.y / V)), z = int(std::floor(b.z / V));
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return;
        uint8_t &v = m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY];
        if (over || !v) v = c;
    };
    auto line = [&](CV a, CV b, uint8_t c, bool over) {
        const int n = std::max(2, int(clen(b - a) / (V * 0.5f)) + 1);
        for (int i = 0; i <= n; ++i) put(a + (b - a) * (float(i) / float(n)), c, over);
    };
    for (int k = 0; k < 2; ++k) {
        line(sh[k], el[k], limb, false);
        line(el[k], ps.hand[k], black, false);
        line(hp[k], kn[k], limb, false);
        line(kn[k], ps.foot[k], black, false);
        put(ps.hand[k], black, true);
        put(ps.foot[k], black, true);
    }
    for (int i = 0; i < 4; ++i) line(ps.tail[i], ps.tail[i + 1], saddle0, false);
    // the eyes in the mask, and the dark nostrils of the muzzle
    {
        const CV r = ps.face;
        CV sd{r.y, -r.x, 0.0f};
        const float sl = clen(sd);
        sd = sl > 1e-4f ? sd * (1.0f / sl) : sideN;
        for (int s = -1; s <= 1; s += 2) put(ps.head + r * 0.048f + sd * (float(s) * 0.022f) + CV{0.0f, 0.0f, 0.012f}, eye, true);
        if (ps.mouth > 0.5f) put(muzzle + r * 0.012f + CV{0.0f, 0.0f, -0.008f}, mouthC, true);
    }
    // THE BANANA: a curved yellow fruit from the fist to its tip, the eaten end pale
    // flesh, the peel in three strips hanging back over the hand
    if (ps.banana) {
        const CV a = ps.hand[1], b = ps.bananaTip;
        const CV mid = (a + b) * 0.5f + CV{0.0f, -0.02f, -0.01f};
        const int n = 16;
        const float keep = 1.0f - ps.peel;
        for (int i = 0; i <= n; ++i) {
            const float u = float(i) / float(n);
            if (u > keep) break;
            const CV pnt = a * ((1 - u) * (1 - u)) + mid * (2 * u * (1 - u)) + b * (u * u);
            const bool flesh = u > keep - 0.22f;
            put(pnt, flesh ? banFlesh : (u < 0.08f ? banTip : (i & 1) ? ban0 : ban1), true);
            if (!flesh && u > 0.2f) put(pnt + CV{V * 0.5f, 0.0f, 0.0f}, ban1, false);   // a little girth
        }
        for (int s = 0; s < 3; ++s) {   // the peel strips, hanging back down over the fist
            const float ang = float(s) * 2.094f;
            const CV top = a + (b - a) * (keep - 0.22f);
            const CV dir{0.03f * std::cos(ang), 0.03f * std::sin(ang) + 0.01f, -0.07f};
            line(top, top + dir, s == 1 ? ban1 : ban0, false);
        }
    }
    return m;
}

// ---------------------------------------------------------------------------
// THE TROPICS' GREAT APES (user 2026-10-02: "procedurally generate me a gorilla
// using the highest methods possible. use the same data as you did the
// buck/doe" ... "add an orangutan to the tropics. best methods possible").
//
// MEASURED (Wikipedia "Gorilla", "Western gorilla", "Orangutan", "Bornean
// orangutan", fetched 2026-10-02):
//   WESTERN GORILLA (Gorilla gorilla): males 1.4-1.8 m tall -- western males
//     average 1.67 m -- with an ARM SPAN of 2.3-2.6 m, 145-191 kg; females
//     1.25-1.5 m and about half the weight. "Black, dark grey or dark brown-grey
//     hair with a BROWNISH FOREHEAD" (the western lowland's red-brown crown).
//     Adult males are SILVERBACKS -- "silver hair on their backs, reaching to the
//     hips" -- with a prominent SAGITTAL CREST; the mandible juts past the upper
//     jaw (mandibular prognathism); dark brown eyes in a black ring. It
//     KNUCKLE-WALKS, and stands "while carrying food or in defensive situations"
//     -- the chest-beating display. A silverback leads several females.
//   BORNEAN ORANGUTAN (Pongo pygmaeus): males 1.2-1.7 m long (standing ~1.37 m),
//     75 kg; arms "up to 1.5 m", a span of ~2 m over short legs; "a coarse,
//     shaggy, REDDISH coat" over GREY skin, bright orange darkening to maroon
//     with age; the face bare but for a beard and moustache; mature males carry
//     large fatty CHEEK PADS (flanges) and a pendulous THROAT SAC. Hook-fingered
//     hands, hand-like feet. "The largest truly arboreal ape": it climbs and
//     moves by SUSPENSION and rarely comes down; on the ground it walks on its
//     fists. Mostly alone.
//
// THE SPIDER MONKEY'S RIG, GROWN TO THE APES: the same torso line (pelvis ->
// chest -> head), two-bone IK arms and legs to hand and foot targets, the
// torso and head as signed distances, the limbs also rasterised as lines.
// What the apes add: proportions per species (ApeDims), a HAND that is a
// knuckle or a fist on the ground and a hook on a branch, a FOOT laid along the
// ground, the head's own architecture (crest, brow, jutting jaw; flanges and
// throat sac), and the coat drawn in strands (the orangutan's shag hangs off
// its arms as vertical runs of voxels, each run starting at the limb, so no
// strand can come loose). Modelled in their own (life) metres and drawn at
// sizeOf -- 1.75 for the silverback and the orangutan, 1.49 for the female
// (the silverback's body at 0.85) -- between the moose's 1.5 and the deer's 2.
//
// THE CLIPS: walk and run on all fours (the gorilla on its KNUCKLES, the
// orangutan on its FISTS), idle SAT, graze = EATING (the gorilla a stalk of
// wild celery with its leaves, the orangutan a fruit), drink (crouched to the
// water), alert -- the gorilla STANDS AND BEATS ITS CHEST, cupped hands
// alternating, hooting; the orangutan stands with its long arms out, lips
// pursed in the kiss-squeak. The orangutan also climbs (kClipClimb) and
// brachiates (kClipSwing) exactly as the monkey does, so Bunnies' tree layer
// runs it with its own numbers (see Climber).
// ---------------------------------------------------------------------------
struct ApeDims {
    float GX, GY, GZ;                       // the grid, own metres
    float uA, lA, hand;                     // upper arm, forearm, wrist to knuckle
    float uL, lL, foot;                     // thigh, shin, heel to toe
    float torso, shW, hipW;                 // pelvis to the shoulders; half-widths
    float chestR, bellyR, pelvisR, headR;   // the trunk's girth, the cranium
    float rA, rF, rT, rS;                   // upper arm, forearm, thigh, shin radii
};
inline bool apeSp(int sp) { return sp == kGorilla || sp == kSilverback || sp == kOrangutan || sp == kGorillaBaby; }
inline ApeDims apeDims(Species sp) {
    if (sp == kOrangutan)
        return ApeDims{1.10f, 1.10f, 1.95f, 0.36f, 0.34f, 0.17f, 0.27f, 0.25f, 0.18f, 0.52f, 0.20f, 0.13f,
                       0.19f, 0.21f, 0.15f, 0.10f, 0.060f, 0.052f, 0.066f, 0.050f};
    // THE SILVERBACK: 1.67 m stood up, arms 0.90 m shoulder to knuckle (a 2.4 m
    // span across the 0.54 m shoulders), legs 0.63 m -- short, as a gorilla's are
    ApeDims d{1.15f, 1.30f, 1.80f, 0.40f, 0.37f, 0.13f, 0.33f, 0.30f, 0.24f, 0.60f, 0.27f, 0.15f,
              0.27f, 0.25f, 0.19f, 0.140f, 0.085f, 0.078f, 0.095f, 0.070f};
    // ...the female, slighter in the chest and arms (and drawn at 0.85 -- see sizeOf)
    if (sp == kGorilla) d.chestR = 0.235f, d.bellyR = 0.23f, d.rA = 0.074f, d.rF = 0.066f, d.headR = 0.13f;
    // THE INFANT: the female's frame with a baby's proportions -- the head half again
    // as big against the body, the limbs and trunk slighter, the chest no barrel
    if (sp == kGorillaBaby) {
        d.chestR = 0.20f, d.bellyR = 0.21f, d.pelvisR = 0.17f, d.headR = 0.19f;
        d.rA = 0.070f, d.rF = 0.062f, d.rT = 0.085f, d.rS = 0.066f;
    }
    return d;
}
// THE ORANGUTAN IN THE TREES -- the monkey's numbers, for its frame (see Climber)
inline constexpr float kApeContactY = 0.16f;      // climb: the bark plane, grid y
inline constexpr float kApeSitY = 0.56f;          // idle / eat: the pelvis's place along the grid
inline constexpr float kApeGripZ = 1.86f;         // swing: the hold, grid z
inline constexpr float kApeReach = 0.50f;         // swing: one hand to the next
inline constexpr float kApeSwingY = 0.55f;        // swing: the shoulders' place along the grid
inline constexpr float kApeSwingArm = 0.74f;      // swing: grip to shoulder
inline constexpr float kApeClimbPerCycle = 0.72f; // climb: up one clip cycle

// A CLIMBER'S NUMBERS: everything Bunnies' tree layer needs to stand a climbing
// animal against a trunk, sit it on a branch and hang it from a hold -- in its
// own metres; the layer multiplies by sizeOf.
struct Climber {
    float gy, contactY, sitY, gripZ, reach, swingY, swingArm, climbPerCycle;
    // where in the grid (y) a NEW hold is taken: the arm hanging back at 0.45 rad
    float holdY(float half) const { return swingY - swingArm * 0.43496553f + reach * half; }
};

struct ApePose {
    CV pelvis, chest, head;           // the torso line and the cranium's centre
    CV face{0.0f, -1.0f, 0.0f};       // where the face looks
    CV back{0.0f, 0.0f, 1.0f};        // the back's outward normal (the silver saddle)
    CV hand[2], foot[2];              // the WRISTS' and ANKLES' targets, [0] left (-x)
    CV tip[2];                        // where each hand ends: knuckles, fist, or a hook
    CV toe[2];                        // where each foot ends
    CV elbowBend[2], kneeBend[2];
    int food = 0;                     // 1 a stalk of wild celery, 2 a fruit
    CV foodA{0, 0, 0}, foodB{0, 0, 0};   // the stalk's foot and its leaves / the fruit and its stem
    float bite = 0.0f;                // how much of it is gone
    float mouth = 0.0f;               // open: the hoot, the roar
    float purse = 0.0f;               // the orangutan's kiss-squeak
};

inline ApePose apePose(Species sp, int clip, int f, int frames) {
    const ApeDims d = apeDims(sp);
    const bool oran = sp == kOrangutan;
    ApePose p;
    const float cx = 0.5f * d.GX;
    const float t = float(f) / float(std::max(1, frames));
    const float ph = 2.0f * kPi * t;
    auto nrm = [](CV v) { const float l = clen(v); return l > 1e-5f ? v * (1.0f / l) : CV{0.0f, 0.0f, 1.0f}; };
    // ON ALL FOURS: the shoulders on near-straight arms over the knuckles, the hips
    // on bent legs, the torso's length between them -- worked out, not guessed
    const float handV = oran ? 0.09f : d.hand;                       // wrist over the knuckle / fist
    const float Cz = 0.94f * (d.uA + d.lA) + handV + 0.03f;          // the shoulders' height
    const float Pz = 0.86f * (d.uL + d.lL) + 0.06f;                  // the hips'
    const float Cy = oran ? 0.26f : 0.34f;
    const float Py = Cy + std::sqrt(std::max(0.01f, d.torso * d.torso - (Cz - Pz) * (Cz - Pz)));
    const CV headQ = oran ? CV{0.0f, -0.11f, 0.12f} : CV{0.0f, -0.13f, 0.10f};   // head off the chest, on all fours
    for (int k = 0; k < 2; ++k) {
        const float s = k ? 1.0f : -1.0f;
        p.elbowBend[k] = CV{s * 0.45f, 1.0f, 0.0f};    // elbows back and out
        p.kneeBend[k] = CV{s * 0.35f, -1.0f, 0.15f};   // knees forward and out
    }
    // a hand down on its knuckles (the gorilla) or its fist (the orangutan): the
    // wrist straight over it
    auto plantHand = [&](int k, CV knuckle) {
        p.tip[k] = knuckle;
        p.hand[k] = knuckle + CV{0.0f, 0.02f, handV};
    };
    // a foot flat on the ground, the toes forward (and a little out)
    auto plantFoot = [&](int k, CV ankle, float out) {
        p.foot[k] = ankle;
        p.toe[k] = ankle + CV{(k ? 1.0f : -1.0f) * out, -d.foot * 0.78f, -0.045f};
    };
    // a hand hanging relaxed / curled at the end of the forearm
    auto hangHand = [&](int k, CV wrist, CV dir) {
        p.hand[k] = wrist;
        p.tip[k] = wrist + nrm(dir) * (oran ? d.hand : d.hand * 1.1f);
    };
    switch (clip) {
        case kClipWalk:
        case kClipRun: {
            const bool run = clip == kClipRun;
            // strides that carry the rows' speeds (see the gorilla and orangutan rows)
            // (the bound's reach kept inside the grid: the hands land ahead of the head)
            const float L = run ? (oran ? 0.50f : 0.70f) : (oran ? 0.40f : 0.50f);
            const float lift = run ? 0.14f : 0.07f;
            const float bob = run ? 0.06f * std::fabs(std::sin(ph)) : 0.015f * std::fabs(std::sin(2.0f * ph));
            // THE ROLL OF A HEAVY BODY: the shoulders sway over the planted arm
            const float sway = run ? 0.0f : 0.025f * std::sin(ph);
            const float heave = run ? 0.05f * std::sin(ph + 0.5f) : 0.0f;   // the bound rocks fore and aft
            p.pelvis = CV{cx - sway * 0.4f, Py, Pz + bob - heave};
            p.chest = CV{cx + sway, Cy, Cz + bob + heave};
            p.head = p.chest + headQ + CV{0.0f, 0.0f, -0.015f * std::sin(2.0f * ph)};
            p.face = nrm(CV{sway * 0.6f, -1.0f, run ? -0.05f : -0.18f});
            for (int k = 0; k < 2; ++k) {
                const float s = k ? 1.0f : -1.0f;
                // the walk a diagonal sequence (hands half a cycle apart, each foot a
                // quarter behind the opposite hand); the run a bound
                const float hPh = run ? ph + float(k) * 0.35f : ph + (k ? kPi : 0.0f);
                const float fPh = run ? ph + kPi * 0.95f + float(k) * 0.3f : ph + (k ? 0.0f : kPi) + 0.5f * kPi;
                float dy = 0.0f, dz = 0.0f;
                gaitFoot(std::fmod(hPh / (2.0f * kPi) + 4.0f, 1.0f), run ? 0.45f : 0.62f, L, lift, &dy, &dz);
                plantHand(k, CV{cx + s * (d.shW - 0.03f) + sway * 0.5f, Cy + (run ? 0.06f : -0.03f) + dy, 0.03f + dz});
                gaitFoot(std::fmod(fPh / (2.0f * kPi) + 4.0f, 1.0f), run ? 0.45f : 0.62f, L, lift, &dy, &dz);
                plantFoot(k, CV{cx + s * d.hipW, Py + 0.06f + dy, 0.075f + dz}, 0.04f);
            }
            p.back = CV{0.0f, (Cz - Pz) / d.torso, (Py - Cy) / d.torso};   // square to the torso, upward
            break;
        }
        case kClipIdle:
        case kClipGraze: {
            // SAT ON ITS RUMP, knees up, the back upright and a little forward
            const bool eat = clip == kClipGraze;
            const float breathe = 0.006f * std::sin(ph * 2.0f);
            const float sy = oran ? kApeSitY : 0.70f;
            p.pelvis = CV{cx, sy, d.pelvisR + 0.02f};
            p.chest = p.pelvis + CV{0.0f, oran ? -0.10f : -0.13f, d.torso * 0.96f + breathe};
            float look = eat ? 0.18f * std::sin(ph) : 0.8f * std::clamp(1.5f * std::sin(ph), -1.0f, 1.0f);
            float nod = 0.0f;
            for (int k = 0; k < 2; ++k) {
                const float s = k ? 1.0f : -1.0f;
                plantFoot(k, CV{cx + s * (d.hipW + 0.07f), sy - (oran ? 0.36f : 0.44f), 0.07f}, 0.08f);
                p.kneeBend[k] = CV{s * 0.5f, -0.3f, 1.0f};
                // forearms across the knees, the hands hanging over them
                hangHand(k, CV{cx + s * (d.hipW + 0.04f), sy - (oran ? 0.30f : 0.36f), oran ? 0.36f : 0.42f},
                         CV{s * 0.2f, -0.3f, -1.0f});
                p.elbowBend[k] = CV{s * 0.4f, 0.6f, -0.6f};   // elbows back and down, relaxed
            }
            if (eat) {
                // TO THE MOUTH, A BITE, BACK TO THE LAP TO CHEW -- twice a cycle; the
                // other hand holds the rest of it ready
                const float u = 0.5f - 0.5f * std::cos(2.0f * ph);   // 0 lap .. 1 mouth
                const CV mouthAt = p.chest + CV{0.04f, -(oran ? 0.17f : 0.24f), oran ? 0.14f : 0.12f};
                const CV lap{cx + 0.10f, sy - 0.30f, oran ? 0.40f : 0.48f};
                p.hand[1] = lap + (mouthAt - lap) * u;
                p.tip[1] = p.hand[1] + CV{-0.04f, -0.05f, 0.04f};
                p.elbowBend[1] = CV{1.0f, 0.5f, -0.3f};
                p.hand[0] = CV{cx - 0.10f, sy - 0.30f, oran ? 0.38f : 0.44f};
                p.tip[0] = p.hand[0] + CV{0.05f, -0.06f, 0.0f};
                p.elbowBend[0] = CV{-1.0f, 0.5f, -0.3f};
                if (oran) {
                    p.food = 2;   // a ripe fruit in both hands, turned and bitten
                    p.foodA = p.tip[1] + CV{0.0f, -0.02f, 0.03f};
                    p.foodB = p.foodA + CV{0.0f, 0.0f, 0.08f};
                } else {
                    p.food = 1;   // a stalk of wild celery, leaves up
                    p.foodA = p.tip[1] + CV{0.0f, 0.04f, -0.06f};
                    p.foodB = p.tip[1] + CV{0.02f, -0.10f, 0.20f};
                }
                p.bite = 0.2f + 0.5f * t;
                nod = -0.25f * u;
                p.mouth = u > 0.8f ? 1.0f : 0.0f;
            } else if (f >= 10 && f <= 13) {
                // a scratch -- the crown for the gorilla, the arm for the orangutan
                p.hand[1] = oran ? CV{cx - 0.12f, sy - 0.20f, 0.62f} : p.chest + CV{0.10f, -0.02f, 0.30f};
                p.tip[1] = p.hand[1] + CV{-0.04f, 0.0f, oran ? -0.05f : 0.06f};
                p.elbowBend[1] = CV{1.0f, 0.0f, 0.6f};
            }
            const float cy = std::cos(look), syw = std::sin(look);
            p.face = nrm(CV{-syw, -cy, nod - 0.05f});
            p.head = p.chest + CV{-syw * 0.03f, -0.07f - cy * 0.02f, (oran ? 0.15f : 0.14f) + nod * 0.08f};
            p.back = CV{0.0f, 1.0f, 0.08f};
            break;
        }
        case kClipDrink: {
            // DOWN ON ITS FOREARMS AT THE WATER, the mouth to it
            const float lap = 0.012f * std::sin(ph * 2.0f);
            p.pelvis = CV{cx, Py - 0.06f, Pz - 0.06f};
            p.chest = CV{cx, Cy + 0.02f, oran ? 0.42f : 0.52f};
            p.head = CV{cx, Cy - 0.16f, (oran ? 0.18f : 0.22f) + lap};
            p.face = nrm(CV{0.0f, -0.45f, -0.9f});
            for (int k = 0; k < 2; ++k) {
                const float s = k ? 1.0f : -1.0f;
                plantHand(k, CV{cx + s * (d.shW + 0.06f), Cy - 0.12f, 0.03f});
                p.elbowBend[k] = CV{s * 1.0f, 0.5f, 0.3f};
                plantFoot(k, CV{cx + s * d.hipW, Py + 0.04f, 0.075f}, 0.04f);
            }
            p.mouth = (f & 2) ? 0.6f : 0.0f;
            p.back = CV{0.0f, 0.2f, 1.0f};
            break;
        }
        case kClipAlert: {
            // UP ON ITS LEGS: the gorilla to BEAT ITS CHEST, the orangutan with its
            // arms out and its lips pursed. The rise over frames 0..5, the display
            // looping after (ClipSpec loopFrom 6) -- and the bear's rule plays the
            // rise backwards to bring it down (Bunnies::advanceClip).
            const float rise = smooth01(std::min(1.0f, float(f) / 5.0f));
            const CV p0{cx, Py, Pz}, c0{cx, Cy, Cz};
            const float standZ = 0.92f * (d.uL + d.lL) + 0.07f;
            const CV p1{cx, 0.5f * d.GY + 0.02f, standZ}, c1{cx, 0.5f * d.GY - 0.06f, standZ + d.torso * 0.98f};
            p.pelvis = p0 + (p1 - p0) * rise;
            p.chest = c0 + (c1 - c0) * rise;
            const int k6 = std::max(0, f - 6);
            const float shake = f >= 6 ? 0.02f * std::sin(float(k6) * kPi * 0.5f) : 0.0f;
            p.chest = p.chest + CV{shake, 0.0f, 0.0f};
            p.head = p.chest + headQ * (1.0f - rise) + CV{0.0f, -0.05f, d.headR + 0.05f} * rise;
            p.face = nrm(CV{0.0f, -1.0f, -0.18f + 0.40f * rise});
            for (int k = 0; k < 2; ++k) {
                const float s = k ? 1.0f : -1.0f;
                plantFoot(k, CV{cx + s * (d.hipW + 0.04f * rise), p.pelvis.y + 0.06f - 0.04f * rise, 0.075f}, 0.06f);
                p.kneeBend[k] = CV{s * 0.4f, -1.0f, 0.1f};
                const CV walkHand{cx + s * (d.shW - 0.03f), Cy - 0.03f, 0.03f + handV};
                CV up;
                if (!oran) {
                    // CUPPED HANDS ON THE CHEST, one then the other, four beats a cycle
                    const bool strike = f >= 6 && ((k6 & 1) == k);
                    const CV chestFront = p.chest + CV{s * 0.11f, -(d.chestR + 0.04f), -0.10f};
                    up = strike ? chestFront : chestFront + CV{s * 0.10f, -0.10f, 0.03f};
                    if (f < 6) up = chestFront + CV{s * 0.10f, -0.12f, 0.0f};
                    p.elbowBend[k] = CV{s * 0.8f, 0.2f, -0.6f};   // the elbows out and down
                } else {
                    // THE LONG ARMS OUT AND UP, swaying -- a big ape making itself bigger
                    up = p.chest + CV{s * 0.42f, -0.08f + 0.04f * std::sin(ph * 2.0f + float(k)), 0.45f + shake * 2.0f};
                    p.elbowBend[k] = CV{s * 0.6f, 0.3f, -0.4f};
                }
                const CV w = walkHand + (up - walkHand) * rise;
                p.hand[k] = w;
                p.tip[k] = rise < 0.5f ? w + CV{0.0f, -0.02f, -handV}
                                       : w + (oran ? CV{s * 0.04f, -0.04f, 0.12f} : CV{-s * 0.03f, -0.07f, 0.0f});
            }
            p.mouth = oran ? 0.0f : (f >= 4 ? 1.0f : 0.0f);
            p.purse = oran && f >= 4 ? 1.0f : 0.0f;
            p.back = CV{0.0f, 1.0f, 0.0f};
            break;
        }
        case kClipClimb: {
            // HAND OVER HAND UP THE TRUNK, the face to the bark at kApeContactY,
            // the feet gripping it too (an orangutan's feet are hands)
            const float yc = kApeContactY;
            const float half = std::fmod(t * 2.0f, 1.0f);
            const int lead = t < 0.5f ? 0 : 1;
            const float pull = 0.04f * std::sin(half * kPi);
            const float hs = 0.5f * kApeClimbPerCycle;   // one half cycle's rise
            p.pelvis = CV{cx, yc + 0.20f, 0.62f + pull};
            p.chest = CV{cx, yc + 0.17f, 1.13f + pull};
            p.head = CV{cx, yc + 0.18f, 1.32f + pull};
            p.face = nrm(CV{0.0f, -0.55f, 0.83f});
            for (int k = 0; k < 2; ++k) {
                const float s = k ? 1.0f : -1.0f;
                const float z = (k == lead) ? 1.30f + hs * smooth01(half) : 1.30f + hs - hs * smooth01(half);
                p.hand[k] = CV{cx + s * 0.17f, yc + 0.07f, z};
                p.tip[k] = CV{cx + s * 0.14f, yc, z + 0.10f};            // hooked round the bark
                const float fz = (k != lead) ? 0.14f + hs * smooth01(half) : 0.14f + hs - hs * smooth01(half);
                p.foot[k] = CV{cx + s * 0.16f, yc + 0.08f, fz};
                p.toe[k] = CV{cx + s * 0.12f, yc, fz + 0.10f};
                p.elbowBend[k] = CV{s * 1.0f, 0.6f, -0.3f};
                p.kneeBend[k] = CV{s * 1.0f, 0.5f, 0.1f};                 // the frog's knees, out from the trunk
            }
            p.back = CV{0.0f, 1.0f, 0.0f};
            break;
        }
        case kClipSwing: {
            // BRACHIATION, slow and deliberate: hanging under one hand, the body
            // swinging forward beneath the hold; the free hand reaches the next
            const float half = std::fmod(t * 2.0f, 1.0f);
            const int hold = t < 0.5f ? 0 : 1, freeH = 1 - hold;
            const float arm = kApeSwingArm;
            const float yA = kApeSwingY - arm * std::sin(0.45f);
            const float gy = yA + kApeReach * half;
            const float th = 0.45f - 0.90f * half;
            const CV grip{cx + (hold ? 0.08f : -0.08f), gy, kApeGripZ};
            const CV shoulder = grip + CV{hold ? -0.10f : 0.10f, arm * std::sin(th), -arm * std::cos(th)};
            const CV dn = nrm(CV{0.0f, 0.30f * std::sin(th * 0.8f), -1.0f});
            p.chest = CV{cx, shoulder.y, shoulder.z - 0.02f};
            p.pelvis = p.chest + dn * d.torso;
            p.head = p.chest + CV{0.0f, -0.05f, 0.13f};
            p.face = nrm(CV{0.0f, -0.9f, 0.35f});
            p.hand[hold] = grip + CV{0.0f, 0.0f, -0.12f};
            p.tip[hold] = grip;
            p.elbowBend[hold] = CV{hold ? 1.0f : -1.0f, 0.0f, 0.0f};
            const CV nextHold{cx + (freeH ? 0.08f : -0.08f), yA, kApeGripZ};
            const CV low{cx + (freeH ? 0.22f : -0.22f), p.chest.y + 0.06f, p.chest.z - 0.30f};
            const CV fh = low + (nextHold - low) * smooth01(std::clamp((half - 0.2f) / 0.8f, 0.0f, 1.0f));
            p.hand[freeH] = fh + CV{0.0f, 0.0f, -0.12f};
            p.tip[freeH] = fh;
            p.elbowBend[freeH] = CV{freeH ? 1.0f : -1.0f, 0.4f, -0.3f};
            for (int k = 0; k < 2; ++k) {
                const float s = k ? 1.0f : -1.0f;
                // the legs drawn up a little under it, swinging with the body
                const float kick = 0.06f * std::sin(th + float(k));
                p.foot[k] = p.pelvis + CV{s * 0.10f, -0.10f + kick, -0.40f};
                p.toe[k] = p.foot[k] + CV{0.0f, -0.10f, -0.06f};
                p.kneeBend[k] = CV{s * 0.3f, -1.0f, 0.4f};
            }
            p.back = CV{0.0f, 1.0f, 0.0f};
            break;
        }
        default: break;
    }
    return p;
}

inline VoxModel apeFrame(Species sp, int clip, int f, int frames) {
    const ApeDims d = apeDims(sp);
    const ApePose ps = apePose(sp, clip, f, frames);
    const bool oran = sp == kOrangutan, male = sp == kSilverback;
    const float size = sizeOf(sp), V = 0.1f / size;
    const int SX = int(d.GX / V + 0.5f), SY = int(d.GY / V + 0.5f), SZ = int(d.GZ / V + 0.5f);
    auto nrm = [](CV v) { const float l = clen(v); return l > 1e-5f ? v * (1.0f / l) : CV{0.0f, 0.0f, 1.0f}; };
    auto cross = [](CV a, CV b) { return CV{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; };
    // the skeleton: shoulders and hips off the torso line, limbs by two-bone IK
    const CV upN = nrm(ps.chest - ps.pelvis);
    const CV sideN{1.0f, 0.0f, 0.0f};
    const CV depN = nrm(cross(upN, sideN));   // the torso's front-back axis (+ = toward the back's side)
    CV sh[2], el[2], hp[2], kn[2];
    for (int k = 0; k < 2; ++k) {
        const float s = k ? 1.0f : -1.0f;
        sh[k] = ps.chest + sideN * (s * d.shW) - upN * 0.04f;
        hp[k] = ps.pelvis + sideN * (s * d.hipW);
        el[k] = ik(sh[k], ps.hand[k], d.uA, d.lA, ps.elbowBend[k]);
        kn[k] = ik(hp[k], ps.foot[k], d.uL, d.lL, ps.kneeBend[k]);
    }
    // THE HEAD'S FRAME: forward (the face), up, and across
    const CV fw = nrm(ps.face);
    const CV hside = clen(cross(CV{0.0f, 0.0f, 1.0f}, fw)) > 1e-3f ? nrm(cross(CV{0.0f, 0.0f, 1.0f}, fw)) : sideN;
    const CV hup = nrm(cross(fw, hside));
    const CV H = ps.head;
    auto HL = [&](float lx, float ly, float lz) { return H + hside * lx + fw * ly + hup * lz; };
    const float hr = d.headR;
    // the muzzle: the gorilla's jutting jaw, the orangutan's shorter one
    const CV muzzleC = oran ? HL(0.0f, hr * 0.62f, -hr * 0.55f) : HL(0.0f, hr * 0.70f, -hr * 0.52f);
    const CV muzzleR = oran ? CV{hr * 0.62f, hr * 0.55f, hr * 0.55f} : CV{hr * 0.72f, hr * 0.62f, hr * 0.60f};

    VoxModel m;
    m.sx = SX, m.sy = SY, m.sz = SZ;
    m.m.assign(size_t(SX) * SY * SZ, 0);
    int np = 0;
    auto add = [&](int r, int g, int b) {
        m.pal[size_t(np)] = {uint8_t(r), uint8_t(g), uint8_t(b), 255};
        return uint8_t(++np);
    };
    // -- THE COAT ------------------------------------------------------------
    uint8_t hair[3], hairD, saddle[3], crown, skin, skin2, eye, mouthC, tooth, lip, beard, flange, sac;
    if (oran) {
        // BRIGHT ORANGE, MAROON WITH AGE; GREY SKIN
        hair[0] = add(178, 78, 34), hair[1] = add(154, 62, 28), hair[2] = add(198, 98, 42);
        hairD = add(122, 46, 24);
        saddle[0] = hair[1], saddle[1] = hairD, saddle[2] = hair[0];
        crown = add(140, 56, 26);
        skin = add(74, 70, 70), skin2 = add(56, 52, 52);
        eye = add(26, 16, 12), mouthC = add(96, 60, 58), tooth = add(206, 196, 176);
        lip = add(128, 104, 98);
        beard = add(132, 52, 26);
        flange = add(92, 86, 84);
        sac = add(66, 60, 60);
    } else {
        // BLACK TO DARK BROWN-GREY; the western lowland's red-brown crown; the
        // silverback's saddle; black skin
        hair[0] = add(54, 50, 50), hair[1] = add(44, 41, 42), hair[2] = add(66, 60, 58);
        hairD = add(32, 30, 31);
        if (male) saddle[0] = add(150, 148, 146), saddle[1] = add(124, 122, 121), saddle[2] = add(172, 170, 167);
        else saddle[0] = add(52, 46, 44), saddle[1] = add(44, 39, 38), saddle[2] = add(60, 52, 48);
        crown = add(112, 64, 40);
        skin = add(20, 19, 21), skin2 = add(36, 33, 35);
        if (sp == kGorillaBaby) {   // an infant's coat is browner and softer
            hair[0] = add(70, 56, 48), hair[1] = add(58, 46, 40), hair[2] = add(82, 66, 56);
            saddle[0] = hair[1], saddle[1] = hair[0], saddle[2] = hair[2];
        }
        eye = add(46, 26, 16), mouthC = add(112, 56, 60), tooth = add(224, 214, 192);
        lip = skin;
        beard = hair[1];
        flange = skin;
        sac = skin;
    }
    const uint8_t celery = add(156, 190, 96), celery2 = add(132, 170, 80), leaf = add(76, 138, 50), leaf2 = add(58, 110, 40);
    const uint8_t fruit0 = add(236, 156, 44), fruit1 = add(220, 112, 36), fruitIn = add(250, 204, 92), stem = add(84, 92, 40);

    // -- THE SHAG: the orangutan's long hair hangs off its arms, flanks and
    //    thighs in vertical strands; each strand's length is its own (a hash of
    //    its column), and it starts AT the limb, so it can never float.
    auto strandLen = [&](int x, int y) {
        const float h = chash(x, y, 0, 0x5A66u);
        return oran ? 0.04f + 0.10f * h : 0.015f + 0.03f * h;
    };
    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const CV q{(float(x) + 0.5f) * V, (float(y) + 0.5f) * V, (float(z) + 0.5f) * V};
                // THE TORSO: the barrel of the chest high and wide, the belly under it,
                // the pelvis; and the gorilla's great shoulders and neck
                const CV chestC = ps.chest - upN * (d.torso * 0.22f);
                float dT = sdOriented(q, chestC, upN, sideN, depN, d.torso * 0.36f, d.chestR * 1.10f, d.chestR * 0.86f);
                const CV bellyC = ps.pelvis + upN * (d.torso * 0.36f) - depN * 0.03f;
                dT = smin(dT, sdOriented(q, bellyC, upN, sideN, depN, d.torso * 0.32f, d.bellyR, d.bellyR * 0.92f), 0.06f);
                dT = smin(dT, clen(q - ps.pelvis) - d.pelvisR, 0.06f);
                const float dSh = sdCapsule(q, sh[0], sh[1], oran ? 0.075f : 0.115f, oran ? 0.075f : 0.115f);
                dT = smin(dT, dSh, 0.06f);
                // the neck: short and thick (the gorilla's barely there)
                const float dN = sdCapsule(q, ps.chest, H + (ps.chest - H) * 0.3f, oran ? 0.085f : 0.12f, oran ? 0.07f : 0.10f);
                // THE HEAD: the cranium; the gorilla's crest and heavy brow; the jaw
                float dH = sdEllipsoid(q, H, CV{hr * 0.95f, hr, hr * 1.02f});
                if (!oran) {
                    const CV brow0 = HL(-hr * 0.62f, hr * 0.62f, hr * 0.30f), brow1 = HL(hr * 0.62f, hr * 0.62f, hr * 0.30f);
                    dH = smin(dH, sdCapsule(q, brow0, brow1, hr * 0.26f, hr * 0.26f), 0.03f);
                    if (male)   // THE SAGITTAL CREST: a keel of muscle along the top, peaked behind
                        dH = smin(dH, sdOriented(q, HL(0.0f, -hr * 0.15f, hr * 0.78f), fw, hside, hup, hr * 0.72f, hr * 0.22f, hr * 0.55f), 0.03f);
                }
                const float dM = sdEllipsoid(q, muzzleC, muzzleR);
                // the ears: small and close to the head
                float dE = 1e9f;
                for (int s = -1; s <= 1; s += 2) dE = std::min(dE, clen(q - HL(float(s) * hr * 0.95f, -hr * 0.05f, hr * 0.05f)) - hr * 0.22f);
                // THE ORANGUTAN'S FLANGES and THROAT SAC
                float dF = 1e9f, dS = 1e9f;
                if (oran) {
                    for (int s = -1; s <= 1; s += 2)
                        dF = std::min(dF, sdOriented(q, HL(float(s) * hr * 1.05f, hr * 0.35f, -hr * 0.05f), fw, hside, hup, hr * 0.28f, hr * 0.85f, hr * 1.15f));
                    dS = sdEllipsoid(q, HL(0.0f, hr * 0.25f, -hr * 1.55f), CV{hr * 0.85f, hr * 0.70f, hr * 0.80f});
                }
                // THE LIMBS
                float dA = 1e9f, dL = 1e9f, dHand = 1e9f, dFoot = 1e9f;
                for (int k = 0; k < 2; ++k) {
                    dA = std::min(dA, std::min(sdCapsule(q, sh[k], el[k], d.rA, d.rA * 0.88f), sdCapsule(q, el[k], ps.hand[k], d.rF, d.rF * 0.80f)));
                    dL = std::min(dL, std::min(sdCapsule(q, hp[k], kn[k], d.rT, d.rT * 0.82f), sdCapsule(q, kn[k], ps.foot[k], d.rS, d.rS * 0.85f)));
                    dHand = std::min(dHand, sdCapsule(q, ps.hand[k], ps.tip[k], oran ? 0.040f : 0.058f, oran ? 0.030f : 0.050f));
                    dFoot = std::min(dFoot, sdCapsule(q, ps.foot[k], ps.toe[k], oran ? 0.040f : 0.055f, oran ? 0.032f : 0.048f));
                }
                // THE SHAG: hair hanging under each limb segment and the torso's sides
                float dHair = 1e9f;
                {
                    const float len = strandLen(x, y);
                    auto drape = [&](CV a, CV b, float r) {
                        // below the segment's axis only, out to its radius plus the strand
                        const CV ab = b - a;
                        const float tt = std::clamp(cdot(q - a, ab) / std::max(1e-5f, cdot(ab, ab)), 0.0f, 1.0f);
                        const CV c = a + ab * tt;
                        const CV r3 = q - c;
                        if (r3.z > 0.0f) return 1e9f;
                        const float horiz = std::sqrt(r3.x * r3.x + r3.y * r3.y);
                        if (horiz > r * 0.95f) return 1e9f;
                        return -r3.z - (r + len);   // <0 within the strand's length under the limb
                    };
                    for (int k = 0; k < 2; ++k) {
                        dHair = std::min(dHair, drape(sh[k], el[k], d.rA));
                        dHair = std::min(dHair, drape(el[k], ps.hand[k], d.rF));
                        if (oran) dHair = std::min(dHair, drape(hp[k], kn[k], d.rT));
                    }
                    if (oran) dHair = std::min(dHair, drape(ps.pelvis, ps.chest, d.bellyR * 0.9f));
                }
                float dFood = 1e9f;
                if (ps.food == 2) dFood = clen(q - ps.foodA) - 0.065f;
                float dd = smin(dT, dN, 0.05f);
                dd = smin(dd, dH, 0.04f);
                dd = std::min(dd, dM);
                dd = std::min(dd, dE);
                dd = std::min(dd, std::min(dF, dS));
                dd = smin(dd, dA, 0.04f);
                dd = smin(dd, dL, 0.04f);
                dd = std::min(dd, std::min(dHand, dFoot));
                dd = std::min(dd, dHair);
                dd = std::min(dd, dFood);
                if (dd > 0.0f) continue;
                const float own[12] = {dT, dN, dH, dM, dE, dF, dS, dA, dL, std::min(dHand, dFoot), dHair, dFood};
                int part = 0;
                for (int i = 1; i < 12; ++i)
                    if (own[i] < own[part]) part = i;
                const float h = chash(x, y, z, oran ? 0x0A47u : 0x6081u);
                const int tone = h < 0.40f ? 0 : h < 0.78f ? 1 : 2;
                uint8_t c = hair[tone];
                switch (part) {
                    case 0: {   // THE TORSO
                        const CV r = q - (ps.pelvis + (ps.chest - ps.pelvis) * 0.5f);
                        const float b = cdot(r, ps.back);
                        const float u = cdot(q - ps.pelvis, upN) / d.torso;   // 0 pelvis .. 1 shoulders
                        if (!oran) {
                            // the silverback's SADDLE, shoulders to hips; the bare chest
                            if (b > 0.06f && u > -0.25f && u < 0.92f) c = saddle[tone];
                            else if (male && b < -0.10f && u > 0.45f && u < 0.95f && std::fabs(r.x) < d.chestR * 0.75f) c = h < 0.6f ? skin2 : skin;
                        } else {
                            if (b < -0.06f && u > 0.2f && u < 0.85f) c = h < 0.5f ? skin2 : hairD;   // thin hair over the grey chest
                            else if (b > 0.04f) c = h < 0.5f ? hair[1] : hairD;                       // darker down the back
                        }
                        break;
                    }
                    case 1: c = oran ? hair[1] : (male && cdot(q - ps.chest, ps.back) > 0.03f ? saddle[1] : hair[1]); break;
                    case 2: {   // THE HEAD: the bare face, the crown
                        const CV r = q - H;
                        const float fwd = cdot(r, fw) / hr, upw = cdot(r, hup) / hr;
                        if (fwd > 0.35f && upw < 0.35f) c = h < 0.7f ? skin : skin2;   // the face
                        else if (!oran && upw > 0.15f && fwd > -0.6f) c = crown;       // the red-brown crown
                        else if (oran && upw > 0.2f) c = h < 0.6f ? crown : hair[1];
                        else c = hair[tone];
                        if (!oran && fwd > 0.45f && upw > 0.10f && upw < 0.55f) c = skin;   // the brow ridge, bare
                        break;
                    }
                    case 3: {   // THE MUZZLE: skin; the mouth when it is open; the beard
                        const CV r = q - muzzleC;
                        const float lz = cdot(r, hup), ly = cdot(r, fw);
                        c = h < 0.75f ? skin : skin2;
                        if (oran) c = lz < -hr * 0.18f ? beard : (h < 0.7f ? lip : skin);
                        if (ps.mouth > 0.5f && ly > muzzleR.y * 0.25f && lz < -hr * 0.02f && lz > -hr * 0.32f) c = mouthC;
                        if (ps.mouth > 0.5f && ly > muzzleR.y * 0.55f && lz < -hr * 0.02f && lz > -hr * 0.10f) c = tooth;
                        if (oran && ps.purse > 0.5f && ly > muzzleR.y * 0.55f && std::fabs(lz + hr * 0.05f) < hr * 0.12f) c = lip;
                        break;
                    }
                    case 4: c = skin2; break;
                    case 5: c = h < 0.8f ? flange : skin; break;
                    case 6: c = h < 0.7f ? sac : beard; break;
                    case 7: {   // ARMS: the gorilla's black, the silverback's grey above the elbow
                        c = oran ? (h < 0.5f ? hair[1] : hair[0]) : hair[tone];
                        break;
                    }
                    case 8: {   // LEGS
                        c = oran ? (h < 0.5f ? hair[1] : hairD) : hair[tone];
                        if (male && q.z > ps.pelvis.z - 0.10f && cdot(q - ps.pelvis, ps.back) > 0.0f) c = saddle[tone];   // silver to the hips
                        break;
                    }
                    case 9: c = h < 0.8f ? skin : skin2; break;   // hands and feet: bare skin
                    case 10: c = oran ? (h < 0.35f ? hairD : h < 0.75f ? hair[1] : hair[0]) : hairD; break;
                    case 11: {   // the fruit: its bitten side pale
                        c = cdot(q - ps.foodA, fw) > 0.02f && ps.bite > 0.4f ? fruitIn : (h < 0.6f ? fruit0 : fruit1);
                        break;
                    }
                    default: break;
                }
                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = c;
            }
    // -- THE THIN PARTS, RASTERISED, so no limb breaks where the grid falls --
    auto put = [&](CV b, uint8_t c, bool over) {
        const int x = int(std::floor(b.x / V)), y = int(std::floor(b.y / V)), z = int(std::floor(b.z / V));
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return;
        uint8_t &v = m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY];
        if (over || !v) v = c;
    };
    auto line = [&](CV a, CV b, uint8_t c, bool over) {
        const int n = std::max(2, int(clen(b - a) / (V * 0.5f)) + 1);
        for (int i = 0; i <= n; ++i) put(a + (b - a) * (float(i) / float(n)), c, over);
    };
    for (int k = 0; k < 2; ++k) {
        line(sh[k], el[k], hair[1], false);
        line(el[k], ps.hand[k], hair[1], false);
        line(ps.hand[k], ps.tip[k], skin, false);
        line(hp[k], kn[k], hair[1], false);
        line(kn[k], ps.foot[k], hair[1], false);
        line(ps.foot[k], ps.toe[k], skin, false);
        line(ps.chest, H, hair[1], false);
    }
    // THE EYES, deep under the brow; the gorilla's broad nostrils
    for (int s = -1; s <= 1; s += 2) {
        put(HL(float(s) * hr * 0.36f, hr * 0.90f, hr * (oran ? 0.18f : 0.10f)), eye, true);
        if (!oran) put(muzzleC + fw * (muzzleR.y * 0.92f) + hup * (muzzleR.z * 0.35f) + hside * (float(s) * hr * 0.16f), skin2, true);
    }
    // THE FOOD: the celery's stalk and its fan of leaves, eaten down from the top
    if (ps.food == 1) {
        const CV a = ps.foodA, b = ps.foodB;
        const float keep = 1.0f - 0.45f * ps.bite;
        const CV e = a + (b - a) * keep;
        line(a, e, celery, true);
        put(a + (e - a) * 0.5f + CV{V * 0.5f, 0.0f, 0.0f}, celery2, false);
        for (int s = 0; s < 4; ++s) {
            const float ang = float(s) * 1.5708f + 0.4f;
            line(e, e + CV{0.07f * std::cos(ang), 0.05f * std::sin(ang) - 0.03f, 0.05f + 0.02f * float(s & 1)}, (s & 1) ? leaf : leaf2, false);
        }
    }
    if (ps.food == 2) line(ps.foodA + CV{0.0f, 0.0f, 0.05f}, ps.foodB, stem, false);
    // THE INFANT'S WHITE TUFT, at the rump -- young gorillas carry one until weaned
    if (sp == kGorillaBaby) {
        const uint8_t tuft = add(232, 228, 220);
        const CV rump = ps.pelvis + ps.back * (d.pelvisR * 0.7f) - upN * (d.pelvisR * 0.6f);
        put(rump, tuft, true);
        put(rump + ps.back * (V * 0.8f), tuft, true);
    }
    return m;
}

// The climber's numbers for a species that climbs (the monkey and the orangutan).
inline Climber climberOf(Species sp) {
    if (sp == kOrangutan)
        return Climber{apeDims(kOrangutan).GY, kApeContactY, kApeSitY, kApeGripZ, kApeReach, kApeSwingY, kApeSwingArm, kApeClimbPerCycle};
    return Climber{kMonkeyGY, kMonkeyContactY, kMonkeySitY, kMonkeyGripZ, kMonkeySwingReach, kMonkeySwingY, kMonkeySwingArm,
                   kMonkeyClimbPerCycle};
}

// ---------------------------------------------------------------------------
// THE JAGUAR'S COAT (Wikipedia, Jaguar, fetched 2026-10-02): "pale yellow to tan
// or reddish-yellow, with a whitish underside and covered in black spots ... on
// the sides, they become ROSETTES which may include one or several dots. The
// spots on the head and neck are generally SOLID, as are those on the tail where
// they may merge to form BANDS near the end and create a BLACK TIP. They are
// ELONGATED on the middle of the back, often connecting to create a median
// stripe, and BLOTCHY on the belly" -- its rosettes "larger, darker, fewer in
// number and have thicker lines, with a small spot in the middle" than a
// leopard's. A 3-D cellular field (one jittered feature point a cell) fixed to
// the standing body -- render's `l` -- so the coat stays on the animal through
// every frame; sized to read at 10 cm: a rosette about four voxels across, its
// ring one voxel thick, BROKEN into three or four blotches as a real one is.
// The black panther is the same jaguar, melanistic: the field is drawn black on
// black, the rosettes showing only as a sheen ("ghost" rosettes).
// ---------------------------------------------------------------------------
enum CatMark : int { kCatBase = 0, kCatRing, kCatInside, kCatSpot };
inline int catMark(CV l, float cell, bool rosette, uint32_t salt) {
    const float qx = l.x / cell, qy = l.y / cell, qz = l.z / cell;
    const int ix = int(std::floor(qx)), iy = int(std::floor(qy)), iz = int(std::floor(qz));
    float best = 1e9f, fh = 0.0f;
    CV off{0.0f, 0.0f, 0.0f};
    for (int dz = -1; dz <= 1; ++dz)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const int cx = ix + dx, cy = iy + dy, cz = iz + dz;
                const CV fp{float(cx) + 0.15f + 0.7f * chash(cx, cy, cz, salt), float(cy) + 0.15f + 0.7f * chash(cx, cy, cz, salt ^ 0x9E37u),
                            float(cz) + 0.15f + 0.7f * chash(cx, cy, cz, salt ^ 0x7F4Au)};
                const CV r{qx - fp.x, qy - fp.y, qz - fp.z};
                const float dd = clen(r);
                if (dd < best) best = dd, off = r, fh = chash(cx, cy, cz, salt ^ 0x51EDu);
            }
    if (!rosette) return best < 0.26f + 0.12f * fh ? kCatSpot : kCatBase;
    const float in = 0.19f + 0.05f * fh, out = in + 0.18f;
    if (best < 0.11f && fh < 0.6f) return kCatSpot;   // the dot in the middle
    if (best < in) return kCatInside;
    if (best < out) {
        const float ang = std::atan2(off.z + 0.5f * off.x, off.y);
        return std::sin(3.0f * ang + 6.2831853f * fh) > 0.70f ? kCatInside : kCatRing;
    }
    return kCatBase;
}

// ---------------------------------------------------------------------------
// THE TROPICS' BEACH CRAB (user 2026-10-02: "procedurally generate me crabs and put
// them on the beach").
//
// HORNED GHOST CRAB, 'ohiki (Ocypode ceratophthalmus; Wikipedia "Ocypode
// ceratophthalmus" and "Ghost crab", fetched 2026-10-02): the ghost crab of Hawaii's
// sand beaches. "A box-shaped body, 6-8 centimetres across the carapace, with darker
// markings towards the rear in the shape of an H"; "pale-colored bodies that blend in
// well with the sand"; eyestalks "elongated and swollen ... with very large corneas on
// the bottom half", and in this species "extending beyond the eyes into long points"
// (the horns); "one claw being larger than the other"; it runs at "up to 2.1 metres
// per second" -- sideways, on all four pairs of walking legs, and "at higher speeds,
// the fourth pair of legs is raised off the ground". It digs deep burrows and wets
// its gills in the surf.
//
// This one: a 7 cm carapace, modelled in its own (life) metres and drawn at sizeOf
// 7 -- at the grouse's 2.5 a crab is a voxel and a half across, and at 7 it keeps
// two eyestalks, two claws and eight legs at 10 cm. Its own pose and render, like
// the grouse and the monkey. THE GRID IS TURNED A QUARTER: the crab faces +x and its
// side faces the marcher's "forward" (-y), so every march the layer gives it is a
// scuttle sideways, as a crab goes.
// ---------------------------------------------------------------------------
// ...AT THE USER'S CRAB'S SIZE (user 2026-10-02: "create a procedurally generated
// crab based off of this ones dimensions: C:/voxelbit/source/wip/tropical" -- the
// hand-made crab/base.vox, 7 across x 9 nose to tail (its claws reaching forward)
// x 3-4 tall at 10 cm, eyes on top, a cream belly). The carapace was already its
// size (5 across, 4 deep at sizeOf 7); the legs splayed to 12 cells and the
// eyestalks and horns stood 5-6 tall. Now: the legs tucked in to 7 across, the
// claws reaching forward to 9, short stalks with the eyes on top and no horns, the
// grid 9 x 7 x 4 (front-back, across, tall -- turned a quarter, as before).
inline constexpr float kCrabGX = 0.1286f, kCrabGY = 0.10f, kCrabGZ = 0.058f;   // own metres
inline constexpr float kCrabCX = 0.042857f;   // the carapace's centre, front-back (cell 3.0): room for the claws ahead
// ...CARVED (user 2026-11-21: "can you refine the crab a bit more... carve it out... its a bit blocky looking"): it was a
// solid 83-cell slab -- a rounded BOX of a shell with the legs and claws filled in against its sides. Now as the user's
// crab/base.vox is made (46 cells, mostly air): an ELLIPSOID shell (5 across at its widest, a 10-cell dome, the cream
// belly under), each leg two cells standing off the shell with a cell of air to the next, the claws an arm and an OPEN
// PINCER (the outer finger curving round to the tip, the inner one short), the eyes black on the dome's front.
// The grid's sizes in cells (V = 1/70 m at sizeOf 7):
inline constexpr float kCrabShellA = 2.1f, kCrabShellB = 2.6f, kCrabShellC = 1.55f;   // the ellipsoid's half-axes

struct CrabPose {
    float bodyZ = 0.012f;      // the carapace's underside over the sand
    float bodyX = 0.0f;        // fore-aft sway
    float pitch = 0.0f;        // nose up (+)
    CV legTip[8];              // [0..3] the -y side front to back, [4..7] the +y side
    CV clawTip[2];             // [0] the small claw (-y), [1] the big one (+y)
    float clawOpen[2] = {0.2f, 0.2f};
    float stalk = 1.0f;        // the eyestalks, 0 folded down .. 1 up
};

inline CrabPose crabPose(int clip, int f, int frames) {
    CrabPose p;
    const float cx = kCrabCX, cy = 0.5f * kCrabGY;
    const float t = float(f) / float(std::max(1, frames));
    const float ph = 2.0f * kPi * t;
    // where each leg's tip rests: out to the side, spread fore and aft
    // (CARVED, 2026-11-21: TWO cells apart -- cells 5, 3, 1 out at the side, the last pair turned back at cell 0 a cell
    //  in -- so there is air between every leg, as on the user's crab; at 1.5 cells they ran together into a wall)
    static const float kLegXc[4] = {2.5f, 0.5f, -1.5f, -2.5f}, kLegYc[4] = {3.0f, 3.0f, 3.0f, 2.0f};
    const float Vc = 0.1f / 7.0f;   // (a cell, at the crab's sizeOf)
    auto rest = [&](int k) {
        const int side = k < 4 ? -1 : 1, n = k & 3;
        return CV{cx + kLegXc[n] * Vc, cy + float(side) * kLegYc[n] * Vc, 0.4f * Vc};
    };
    for (int k = 0; k < 8; ++k) p.legTip[k] = rest(k);
    // (the claws reach FORWARD, as the user's crab's do, out to its 9 cells: the hand at cell 6, the pincer beyond)
    p.clawTip[0] = CV{cx + 2.5f * Vc, cy - 2.0f * Vc, 1.4f * Vc};
    p.clawTip[1] = CV{cx + 2.5f * Vc, cy + 2.0f * Vc, 1.4f * Vc};
    switch (clip) {
        case kClipWalk:
        case kClipRun: {
            // SIDEWAYS: the travel is -y. The legs in two alternating sets (1 and 3
            // of one side with 2 and 4 of the other), each tip planted and dragged
            // back along +y under the body, then lifted and carried forward
            const bool run = clip == kClipRun;
            const float L = run ? 0.070f : 0.040f, lift = run ? 0.020f : 0.012f;
            for (int k = 0; k < 8; ++k) {
                const int side = k < 4 ? 0 : 1, n = k & 3;
                if (run && n == 3) {   // the fourth pair held up off the sand at speed
                    p.legTip[k] = rest(k) + CV{-0.006f, 0.0f, 0.024f};
                    continue;
                }
                const bool setA = ((n & 1) == 0) == (side == 0);
                float dy = 0.0f, dz = 0.0f;
                gaitFoot(std::fmod(t + (setA ? 0.0f : 0.5f), 1.0f), 0.55f, L, lift, &dy, &dz);
                p.legTip[k] = rest(k) + CV{0.0f, dy, dz};
            }
            p.bodyZ = run ? 0.017f + 0.003f * std::fabs(std::sin(2.0f * ph)) : 0.013f + 0.002f * std::fabs(std::sin(2.0f * ph));
            p.pitch = run ? 0.10f : 0.04f;
            p.clawTip[0] = p.clawTip[0] + CV{-0.010f, 0.0f, 0.006f};   // claws tucked in to run
            p.clawTip[1] = p.clawTip[1] + CV{-0.012f, 0.0f, 0.006f};
            break;
        }
        case kClipIdle: {
            // standing, the eyestalks tipping, a claw flicking now and then
            p.stalk = 0.85f + 0.15f * std::sin(ph);
            p.bodyX = 0.002f * std::sin(ph);
            if (f >= 10 && f <= 12) p.clawTip[0] = p.clawTip[0] + CV{0.004f, -0.006f, 0.010f}, p.clawOpen[0] = 0.8f;
            break;
        }
        case kClipGraze: {
            // FEEDING: the small claws scoop at the sand and come to the mouth,
            // one then the other (ghost crabs scavenge the drift line)
            const int hand = (f / 6) & 1;
            const float u = 0.5f - 0.5f * std::cos(2.0f * kPi * std::fmod(t * 2.0f, 1.0f));   // 0 sand .. 1 mouth
            const CV sand = CV{cx + 0.060f, cy + (hand ? 0.020f : -0.020f), 0.001f};
            const CV mouth = CV{cx + 0.034f, cy + (hand ? 0.006f : -0.006f), 0.030f};
            p.clawTip[hand] = sand + (mouth - sand) * u;
            p.clawOpen[hand] = u < 0.2f ? 0.9f : 0.1f;
            p.pitch = -0.08f;
            p.bodyZ = 0.010f;
            break;
        }
        case kClipDrink: {
            // WETTING ITS GILLS: down on the wet sand, legs splayed, the body pressed low
            const float d = 0.5f - 0.5f * std::cos(ph);
            p.bodyZ = 0.012f - 0.008f * d;
            for (int k = 0; k < 8; ++k) p.legTip[k] = rest(k) + CV{0.0f, (k < 4 ? -0.010f : 0.010f) * d, 0.0f};
            p.stalk = 0.6f;
            break;
        }
        case kClipAlert: {
            // THE THREAT: up high on its legs, the claws raised and spread
            const float rise = smooth01(std::min(1.0f, float(f) / 3.0f));
            // (inside the 4-cell grid now: the rise and the raised claws are lower)
            p.bodyZ = 0.012f + 0.010f * rise;
            p.pitch = 0.18f * rise;
            const float shake = f >= 4 ? 0.003f * std::sin(float(f) * 2.4f) : 0.0f;
            // (carved 2026-11-21: raised a cell and a half, not two out and two up -- they left the grid)
            p.clawTip[0] = p.clawTip[0] + (CV{0.003f, -0.003f, 0.018f} + CV{0.0f, 0.0f, shake}) * rise;
            p.clawTip[1] = p.clawTip[1] + (CV{0.003f, 0.003f, 0.020f} + CV{0.0f, 0.0f, -shake}) * rise;
            p.clawOpen[0] = p.clawOpen[1] = 0.2f + 0.7f * rise;
            for (int k = 0; k < 8; ++k) p.legTip[k] = rest(k) + CV{0.0f, (k < 4 ? -0.003f : 0.003f) * rise, 0.0f};
            break;
        }
        default: break;
    }
    return p;
}

inline VoxModel crabFrame(int clip, int f, int frames) {
    const CrabPose ps = crabPose(clip, f, frames);
    const float size = sizeOf(kCrab), V = 0.1f / size;
    const int SX = int(kCrabGX / V + 0.5f), SY = int(kCrabGY / V + 0.5f), SZ = int(kCrabGZ / V + 0.5f);
    const float cx = kCrabCX + ps.bodyX, cy = 0.5f * kCrabGY;
    // the carapace: the ellipsoid's half-axes front-back (x), across (y), deep (z); its middle 1.5 cells up at rest
    const float hx = kCrabShellA * V, hy = kCrabShellB * V, hz = kCrabShellC * V;
    const float cz = ps.bodyZ + 0.0094f;
    const float cp = std::cos(ps.pitch), sp = std::sin(ps.pitch);
    auto toBody = [&](CV q) {   // grid -> the carapace's own frame (pitched about its centre)
        const float x = q.x - cx, z = q.z - cz;
        return CV{x * cp + z * sp, q.y - cy, z * cp - x * sp};
    };
    auto fromBody = [&](CV b) { return CV{cx + b.x * cp - b.z * sp, cy + b.y, cz + b.z * cp + b.x * sp}; };
    VoxModel m;
    m.sx = SX, m.sy = SY, m.sz = SZ;
    m.m.assign(size_t(SX) * SY * SZ, 0);
    int np = 0;
    auto add = [&](int r, int g, int b) {
        m.pal[size_t(np)] = {uint8_t(r), uint8_t(g), uint8_t(b), 255};
        return uint8_t(++np);
    };
    // RED (user 2026-10-02: "make the crab red") -- a deep red shell, the H darker
    // at the rear, a paler belly; the claws red with pale tips; dark corneas
    const uint8_t shell0 = add(196, 46, 34), shell1 = add(178, 38, 28), shell2 = add(214, 64, 44);
    // (the belly CREAM, as the user's crab's is)
    const uint8_t hMark = add(118, 22, 18), under = add(250, 238, 168);
    const uint8_t claw = add(222, 72, 50), clawTip = add(248, 226, 206), leg = add(190, 54, 38), joint = add(132, 30, 24);
    const uint8_t stalkC = add(204, 66, 44), cornea = add(30, 24, 22), horn = add(150, 40, 30);
    auto put = [&](CV b, uint8_t c, bool over) {
        const int x = int(std::floor(b.x / V)), y = int(std::floor(b.y / V)), z = int(std::floor(b.z / V));
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return;
        uint8_t &v = m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY];
        if (over || !v) v = c;
    };
    auto line = [&](CV a, CV b, uint8_t c, bool over) {
        const int n = std::max(2, int(clen(b - a) / (V * 0.4f)) + 1);
        for (int i = 0; i <= n; ++i) put(a + (b - a) * (float(i) / float(n)), c, over);
    };
    // THE CARAPACE: an ellipsoid sampled at the voxel centres (CARVED 2026-11-21 -- was a rounded box: a slab). Lit from
    // above in its colours: the dome's cells the brightest, the rim darker, the belly cream; the rear of the dome the H's
    // dark (at 10 cells of dome, the H is its back cells)
    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const CV q{(float(x) + 0.5f) * V, (float(y) + 0.5f) * V, (float(z) + 0.5f) * V};
                const CV b = toBody(q);
                const float e = (b.x / hx) * (b.x / hx) + (b.y / hy) * (b.y / hy) + (b.z / hz) * (b.z / hz);
                if (e > 1.0f) continue;
                const float h = chash(x, y, z, 0xC4ABu);
                uint8_t c;
                if (b.z < -0.5f * V) c = under;
                else if (b.z > 0.5f * V) c = b.x < -1.0f * V ? hMark : (h < 0.6f ? shell2 : shell0);
                else c = std::fabs(b.y) > 1.5f * V || std::fabs(b.x) > 1.0f * V ? shell1 : (h < 0.5f ? shell0 : shell1);
                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = c;
            }
    // THE LEGS: two cells each, standing off the shell -- the knee a cell in from the tip at the shell's widest, the tip
    // on the sand (the last pair turned back). The tip is kept inside the grid: a stride past its edge drew no foot.
    for (int k = 0; k < 8; ++k) {
        const int side = k < 4 ? -1 : 1, n = k & 3;
        CV tip = ps.legTip[k];
        tip.y = std::min(std::max(tip.y, 0.3f * V), (float(SY) - 0.3f) * V);
        tip.x = std::min(std::max(tip.x, 0.3f * V), (float(SX) - 0.3f) * V);
        // (the front pair's knee a cell back: the claw's arm has the cell in front of it; the last pair's a cell forward)
        const float kx = n == 3 ? 0.8f : n == 0 ? -0.9f : 0.0f;
        const CV knee{tip.x + kx * V, tip.y - float(side) * 0.9f * V, std::max(cz, tip.z + 0.9f * V)};
        line(knee, tip, leg, false);
        put(tip, joint, false);
    }
    // THE CLAWS: an arm from the shell's front corner to the hand, then the OPEN PINCER -- the outer finger out and round
    // to the tip, the inner one short across from it, the gap between them air (opening wider with clawOpen)
    for (int k = 0; k < 2; ++k) {
        const float side = k ? 1.0f : -1.0f;
        const bool big = k == 1;
        const CV root = fromBody(CV{hx * 0.85f, side * 1.4f * V, 0.0f});
        CV hand = ps.clawTip[k];   // (kept a finger's width inside the grid: past it the pincer's tip floated alone)
        hand.y = std::min(std::max(hand.y, 1.3f * V), (float(SY) - 1.3f) * V);
        hand.z = std::min(hand.z, (float(SZ) - 1.4f) * V);
        line(root, hand, claw, false);
        if (big) put(hand + CV{0.0f, 0.0f, 0.9f * V}, claw, false);   // (the big claw's hand a cell deeper)
        // (cell by cell, corner to corner, as the user's crab's are -- a line between them filled the gap in)
        const float open = ps.clawOpen[k];
        put(hand + CV{1.0f * V, side * 1.0f * V, 0.0f}, claw, true);   // the outer finger: out a cell,
        put(hand + CV{2.0f * V, side * 1.0f * V, 0.2f * open * V}, claw, true);   // on a cell,
        put(hand + CV{3.0f * V, -side * 0.15f * V, 0.6f * open * V}, clawTip, true);   // and round to the tip
        put(hand + CV{1.0f * V, -side * (1.0f + 0.4f * open) * V, 0.3f * open * V}, clawTip, true);   // the inner finger
    }
    // THE EYES on the dome's front -- the user's crab's, a black cell each side of the middle, a stalk's height over
    // the shell (the horns that ran on past them are gone: they stood two cells over the 3-4 cell crab)
    (void)horn, (void)stalkC;
    for (int k = 0; k < 2; ++k) {
        const float side = k ? 1.0f : -1.0f;
        put(fromBody(CV{1.5f * V, side * 1.0f * V, (0.85f + 0.45f * ps.stalk) * V}), cornea, true);
    }
    return m;
}

// ---------------------------------------------------------------------------
// THE TROPICS' GREEN IGUANA (user 2026-10-02: "add an iguana and the wild boar").
//
// GREEN IGUANA (Iguana iguana; Wikipedia, fetched 2026-10-02): "1.2 to 1.7 m in
// length from head to tail ... the tail comprises much of this length, and the
// snout-to-vent length of most green iguanas is 30 to 42 cm"; "a row of SPINES
// along their backs and tails"; "a well-developed DEWLAP"; the large round
// SUBTYMPANIC SHIELD (the pale cheek scale) below the ear; green, the tail
// ringed with dark BANDS; it basks, and its display is the dewlap extended and
// the HEAD BOBBING.
//
// This one: 0.38 m snout to vent, a 0.98 m tail. Modelled in its own (life)
// metres and drawn at sizeOf 2.5 (a lizard's body is a few centimetres deep: at 2
// it is a voxel and a half). Its own pose and render, like the crab: a lizard is
// not a four-leg rig with its legs UNDER it -- they sprawl out to the sides, and
// the walk is the trunk's S-wave with the diagonal legs stepping on its bends.
// Nose at y = 0, the body on the grid's x midline.
// ---------------------------------------------------------------------------
inline constexpr float kIguanaGX = 0.42f, kIguanaGY = 1.42f, kIguanaGZ = 0.30f;   // own metres
inline constexpr float kIguanaSVL = 0.38f, kIguanaTail = 0.98f;

struct IguanaPose {
    float lift = 0.0f;         // the body raised on straightened legs (the display)
    float wave = 0.0f;         // the trunk's S-wave phase
    float waveAmp = 0.0f;      // ...and its sweep, metres at the tail's root
    float headUp = 0.0f;       // the head raised (+) or lowered (-), metres
    float headDown = 0.0f;     // the snout to the ground (eating, drinking), 0..1
    float dewlap = 0.0f;       // 0 folded .. 1 fanned out
    float tailRaise = 0.0f;    // the tail held up off the ground at the run
    CV foot[4];                // LF, RF, LH, RH -- grid metres
};

inline IguanaPose iguanaPose(int clip, int f, int frames) {
    IguanaPose p;
    const float cx = 0.5f * kIguanaGX;
    const float t = float(f) / float(std::max(1, frames));
    const float ph = 2.0f * kPi * t;
    // where the feet rest: sprawled well out to the sides
    const float yF = 0.13f, yH = 0.36f;
    auto rest = [&](int k) {
        const bool front = k < 2, left = (k & 1) == 0;
        return CV{cx + (left ? -1.0f : 1.0f) * (front ? 0.115f : 0.125f), front ? yF - 0.02f : yH + 0.04f, 0.0f};
    };
    for (int k = 0; k < 4; ++k) p.foot[k] = rest(k);
    switch (clip) {
        case kClipWalk:
        case kClipRun: {
            // THE LIZARD'S TROT: diagonal pairs (LF with RH), each foot planted
            // and dragged back as the trunk bends toward it
            const bool run = clip == kClipRun;
            const float L = run ? 0.24f : 0.09f, lift = run ? 0.035f : 0.022f;
            p.wave = ph;
            p.waveAmp = run ? 0.035f : 0.028f;
            p.lift = run ? 0.012f : 0.004f;
            p.tailRaise = run ? 0.05f : 0.0f;
            p.headUp = run ? 0.01f : 0.0f;
            for (int k = 0; k < 4; ++k) {
                const bool pairA = (k == 0 || k == 3);
                float dy = 0.0f, dz = 0.0f;
                gaitFoot(std::fmod(t + (pairA ? 0.0f : 0.5f), 1.0f), 0.55f, L, lift, &dy, &dz);
                p.foot[k] = rest(k) + CV{0.0f, dy, dz};
            }
            break;
        }
        case kClipIdle: {
            // BASKING, flat to the ground; now and then a slow head bob
            p.lift = -0.008f;
            if (f >= 9 && f <= 13) p.headUp = 0.025f * std::sin(float(f - 9) * kPi / 2.0f);
            break;
        }
        case kClipGraze: {
            // EATING LEAVES off the ground: the head down, a bite, up to swallow
            const float u = 0.5f - 0.5f * std::cos(2.0f * ph);
            p.headDown = 0.85f * u;
            break;
        }
        case kClipDrink: {
            p.headDown = 0.9f;
            p.headUp = -0.004f * std::sin(ph * 4.0f);
            break;
        }
        case kClipAlert: {
            // THE DISPLAY: up on straight legs, the dewlap fanned, the head bobbing
            const float rise = smooth01(std::min(1.0f, float(f) / 3.0f));
            p.lift = 0.045f * rise;
            p.dewlap = rise;
            p.headUp = rise * (0.03f + (f >= 4 ? 0.03f * std::fabs(std::sin(float(f - 4) * kPi / 2.0f)) : 0.0f));
            p.tailRaise = 0.02f * rise;
            for (int k = 0; k < 4; ++k) p.foot[k] = rest(k) + CV{(k & 1) ? -0.02f : 0.02f, 0.0f, 0.0f} * rise;
            break;
        }
        default: break;
    }
    return p;
}

inline VoxModel iguanaFrame(int clip, int f, int frames) {
    const IguanaPose ps = iguanaPose(clip, f, frames);
    const float size = sizeOf(kIguana), V = 0.1f / size;
    const int SX = int(kIguanaGX / V + 0.5f), SY = int(kIguanaGY / V + 0.5f), SZ = int(kIguanaGZ / V + 0.5f);
    const float cx = 0.5f * kIguanaGX;
    // THE SPINE: snout to tail tip, along y; its height and its sideways wave
    const float yHead0 = 0.01f, yNeck = 0.085f, yVent = kIguanaSVL + 0.01f, yEnd = yVent + kIguanaTail;
    const float bodyZ = 0.050f + ps.lift;   // the belly's centre line over the ground
    auto spineX = [&](float y) {
        // the S-wave runs down the trunk and grows into the tail; the head steadies
        const float w = std::clamp((y - yNeck) / (yEnd - yNeck), 0.0f, 1.0f);
        return cx + ps.waveAmp * (0.3f + 1.4f * w) * std::sin(ps.wave - 5.0f * w) * std::min(1.0f, (y - yNeck) / 0.08f + 0.2f);
    };
    auto spineZ = [&](float y) {
        if (y < yNeck) {   // the head: raised, or down to the ground
            const float hz = bodyZ + 0.025f + ps.headUp;
            const float u = (yNeck - y) / (yNeck - yHead0);
            return hz - ps.headDown * u * (bodyZ + 0.02f);
        }
        if (y > yVent) {   // the tail settles to the ground, or is held up
            const float u = std::clamp((y - yVent) / 0.35f, 0.0f, 1.0f);
            return bodyZ + (0.010f - bodyZ + 0.012f) * u + ps.tailRaise * (y - yVent) / kIguanaTail;
        }
        return bodyZ;
    };
    // the radius along it: a wedge head, the neck, the round trunk, the long taper
    auto radiusAt = [&](float y, float *rz) {
        float r;
        if (y < yNeck) r = 0.012f + 0.022f * smooth01((y - yHead0) / (yNeck - yHead0));
        else if (y < 0.13f) r = 0.032f;
        else if (y < yVent) r = 0.032f + 0.016f * std::sin(kPi * (y - 0.13f) / (yVent - 0.13f));
        else r = 0.026f * (1.0f - 0.92f * smooth01((y - yVent) / kIguanaTail));
        *rz = r * (y < yNeck ? 0.85f : 0.8f);
        return r;
    };
    VoxModel m;
    m.sx = SX, m.sy = SY, m.sz = SZ;
    m.m.assign(size_t(SX) * SY * SZ, 0);
    int np = 0;
    auto add = [&](int r, int g, int b) {
        m.pal[size_t(np)] = {uint8_t(r), uint8_t(g), uint8_t(b), 255};
        return uint8_t(++np);
    };
    const uint8_t green0 = add(104, 150, 62), green1 = add(90, 134, 54), green2 = add(120, 166, 74);
    const uint8_t band = add(48, 62, 36), belly = add(166, 184, 112), crest = add(150, 170, 92);
    const uint8_t shield = add(204, 206, 160), eye = add(24, 18, 14), dewlapC = add(140, 170, 84), claw = add(52, 46, 40);
    auto put = [&](CV b, uint8_t c, bool over) {
        const int x = int(std::floor(b.x / V)), y = int(std::floor(b.y / V)), z = int(std::floor(b.z / V));
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return;
        uint8_t &v = m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY];
        if (over || !v) v = c;
    };
    auto line = [&](CV a, CV b, uint8_t c, bool over) {
        const int n = std::max(2, int(clen(b - a) / (V * 0.4f)) + 1);
        for (int i = 0; i <= n; ++i) put(a + (b - a) * (float(i) / float(n)), c, over);
    };
    // THE BODY: an ellipse section swept along the spine, sampled at the voxel centres
    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const CV q{(float(x) + 0.5f) * V, (float(y) + 0.5f) * V, (float(z) + 0.5f) * V};
                if (q.y < yHead0 || q.y > yEnd) continue;
                float rz = 0.0f;
                const float r = radiusAt(q.y, &rz);
                const float dx = (q.x - spineX(q.y)) / r, dz = (q.z - spineZ(q.y)) / rz;
                if (dx * dx + dz * dz > 1.0f) continue;
                const float h = chash(x, y, z, 0x16A7u);
                uint8_t c = h < 0.4f ? green0 : h < 0.75f ? green1 : green2;
                if (dz < -0.45f && q.y < yVent) c = belly;
                // THE TAIL'S BANDS, dark rings down its length
                if (q.y > yVent + 0.08f && std::fmod((q.y - yVent) / 0.085f, 1.0f) < 0.32f) c = band;
                // THE CHEEK'S SHIELD, pale and round, low behind the jaw
                if (q.y > yNeck - 0.030f && q.y < yNeck - 0.005f && dz < 0.1f && dz > -0.6f && std::fabs(dx) > 0.55f) c = shield;
                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = c;
            }
    // THE TAIL'S CORE: where the thin end swings faster than a voxel per voxel, the
    // swept section skips a cell -- a line down the spine keeps it whole
    for (float y = yVent; y < yEnd - V * 0.5f; y += V * 0.3f) {
        const float h = chash(int(y * 300.0f), 3, 5, 0x7A11u);
        put(CV{spineX(y), y, spineZ(y)}, h < 0.5f ? green0 : green1, false);
    }
    // THE LEGS: out from the shoulders and hips, the elbow/knee up, down to the toes
    for (int k = 0; k < 4; ++k) {
        const bool front = k < 2, left = (k & 1) == 0;
        const float ry = front ? 0.12f : yVent - 0.03f;
        const CV root{spineX(ry) + (left ? -1.0f : 1.0f) * 0.028f, ry, spineZ(ry) - 0.005f};
        const CV foot = ps.foot[k];
        const CV knee{(root.x + foot.x) * 0.5f + (left ? -0.02f : 0.02f), (root.y + foot.y) * 0.5f + (front ? -0.01f : 0.02f),
                      std::max(root.z, foot.z) + 0.03f + ps.lift * 0.5f};
        line(root, knee, green1, false);
        line(knee, foot, green1, false);
        line(foot, foot + CV{(left ? -1.0f : 1.0f) * 0.010f, front ? -0.020f : 0.015f, 0.0f}, claw, false);   // the long toes
    }
    // THE CREST: spines along the neck, the back and the tail's first half, tallest at the neck
    for (float y = yNeck - 0.01f; y < yVent + 0.45f; y += V * 0.8f) {
        float rz = 0.0f;
        radiusAt(y, &rz);
        const float top = spineZ(y) + rz;
        const float hgt = (y < 0.20f ? 0.024f : y < yVent ? 0.016f : 0.010f) * (0.6f + 0.4f * chash(int(y * 200.0f), 1, 2, 0xC2E5u));
        line(CV{spineX(y), y, top}, CV{spineX(y), y + 0.004f, top + hgt}, crest, false);
    }
    // THE DEWLAP: a flap under the jaw and throat, fanned out in the display
    {
        const float yd0 = yNeck - 0.035f, yd1 = yNeck + 0.040f;
        for (float y = yd0; y <= yd1; y += V * 0.5f) {
            const float u = (y - yd0) / (yd1 - yd0);
            float rz = 0.0f;
            radiusAt(y, &rz);
            const float depth = (0.012f + 0.040f * ps.dewlap) * std::sin(kPi * u);
            line(CV{spineX(y), y, spineZ(y) - rz}, CV{spineX(y), y + 0.004f * ps.dewlap, spineZ(y) - rz - depth}, dewlapC, false);
        }
    }
    // THE EYES, either side of the head
    for (int s = -1; s <= 1; s += 2) {
        float rz = 0.0f;
        const float y = yNeck - 0.040f;
        const float r = radiusAt(y, &rz);
        put(CV{spineX(y) + float(s) * r * 0.85f, y, spineZ(y) + rz * 0.35f}, eye, true);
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
    const bool wt = sp == kWhitetail || sp == kWhitetailBuck, wolf = sp == kWolf || sp == kWolfPup, beav = sp == kBeaver;
    const bool hare = sp == kHare, chip = sp == kChipmunk;
    // THE TROPICS' CATS (2026-10-02): the jaguar and the black panther -- see catMark
    const bool cat = sp == kJaguar || sp == kPanther, pan = sp == kPanther;
    const bool boar = sp == kWildBoar;   // the tropics' wild boar (2026-10-02)
    const bool ox = sp == kMuskOx, fox = sp == kFox || sp == kRedFox || wolf, cari = sp == kCaribou;
    const bool deer = sp == kDoe || sp == kBuck;   // the mule deer's own markings
    const bool heavy = bear || ox;                  // the heavy neck, the round ears
    const bool rfox = sp == kRedFox, moose = sp == kMoose;
    const bool porc = sp == kPorcupine, arma = sp == kArmadillo, rab = sp == kRabbit || sp == kSnowRabbit || hare, mouse = sp == kMouse;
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
    const float y0 = polar ? 0.08f : little ? 0.04f : (heavy || fox || cat) ? 0.02f : 0.08f;   // the grid's front margin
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
        if (boar) {
            // LONG AND BROAD, upright, a little forward
            earBase[e] = HL(s * 0.08f, -0.10f, 0.10f);
            earTip[e] = HL(s * 0.13f, -0.08f - 0.03f * ps.earBack, 0.23f);
        } else if (cat) {
            // SHORT AND ROUNDED, set wide on the square head
            earBase[e] = HL(s * 0.080f, -0.04f, 0.06f);
            earTip[e] = HL(s * 0.095f, -0.06f - 0.03f * ps.earBack, 0.115f);
        } else if (walrus) {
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
    if (boar) {
        // GRIZZLED DARK GREY-BROWN, the mane along the back near-black, the legs and
        // snout darker, the snout's disc a dull pink-grey; the tusks ivory (antler)
        coat[0] = add(78, 66, 58), coat[1] = add(64, 54, 48), coat[2] = add(92, 78, 66);
        back[0] = add(42, 36, 32), back[1] = add(34, 30, 28);
        pale[0] = add(104, 90, 78), pale[1] = add(96, 84, 72);
        white = add(120, 104, 90);
        dark = add(30, 26, 24);
        muzzle = add(56, 48, 44);
        nose = add(126, 100, 96);
        eye = add(14, 10, 8);
        earC = coat[1], earRim = back[0];
        hoof = dark, legC = add(48, 40, 36);
        antler = add(232, 224, 204), antlerTip = add(206, 196, 172);
    } else if (cat && !pan) {
        // THE JAGUAR: golden tawny, paler down the flanks, whitish beneath; the
        // spots and rosette rings black (back[0]), a rosette's middle a deeper
        // tawny (back[1]); amber eyes; the backs of the ears black
        coat[0] = add(206, 154, 74), coat[1] = add(192, 140, 64), coat[2] = add(216, 166, 86);
        back[0] = add(30, 24, 20), back[1] = add(160, 108, 50);
        pale[0] = add(236, 224, 198), pale[1] = add(224, 210, 182);
        white = add(242, 236, 222);
        dark = add(26, 22, 20);
        muzzle = add(234, 226, 208);
        nose = add(170, 108, 98);
        eye = add(200, 150, 40);
        earC = coat[1], earRim = add(34, 28, 24);
        hoof = coat[1], legC = coat[1];
        antler = antlerTip = coat[0];
    } else if (pan) {
        // THE BLACK PANTHER: black, the rosettes a darker black over a coat with a
        // brown cast where the light falls -- seen as a sheen, not a pattern; the
        // eyes yellow-green
        coat[0] = add(36, 32, 31), coat[1] = add(28, 25, 25), coat[2] = add(44, 39, 37);
        back[0] = add(12, 11, 11), back[1] = add(48, 38, 33);
        pale[0] = add(42, 38, 36), pale[1] = add(36, 33, 31);
        white = add(50, 45, 43);
        dark = add(10, 10, 10);
        muzzle = add(42, 38, 37);
        nose = add(30, 26, 26);
        eye = add(180, 176, 56);
        earC = coat[1], earRim = dark;
        hoof = coat[1], legC = coat[1];
        antler = antlerTip = coat[0];
    } else if (polar) {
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
        // TAN, WHITE BENEATH (user 2026-10-11: "make the bunny tan with white on the front/belly/underside"):
        // a warm tan coat a shade darker along the back, white over the chest, belly, throat and chin and
        // under the cotton tail, cream feet, the ears rimmed a deeper tan (was agouti grey-brown)
        coat[0] = add(201, 164, 114), coat[1] = add(189, 152, 104), coat[2] = add(212, 176, 126);
        back[0] = add(178, 140, 94), back[1] = add(168, 132, 88);
        pale[0] = add(242, 238, 228), pale[1] = add(232, 228, 216);
        white = add(246, 244, 238);
        dark = add(226, 216, 196);   // (the feet)
        muzzle = add(198, 162, 114);
        nose = add(176, 122, 112);
        eye = add(16, 12, 10);
        earC = add(206, 170, 122), earRim = add(140, 104, 70);
        hoof = dark, legC = coat[1];
        antler = antlerTip = coat[0];
        if (sp == kSnowRabbit) {   // (the snow bunny's winter white -- kSnowRabbit; the ear tips black)
            coat[0] = add(244, 243, 238), coat[1] = add(232, 231, 228), coat[2] = add(250, 249, 246);
            back[0] = add(226, 225, 222), back[1] = add(220, 219, 216);
            pale[0] = pale[1] = white = add(250, 249, 246);
            dark = add(214, 212, 208);
            muzzle = coat[0], nose = add(150, 120, 118);
            earC = coat[1], earRim = add(30, 28, 28);
            hoof = dark, legC = coat[1];
            antler = antlerTip = coat[0];
        }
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
    // THE CAT'S TAIL hangs and curls up at the end -- two bones, not one
    CV catMid = tail1;
    if (cat) {
        catMid = tail0 + tailDir * (0.72f * b.tailLen * b.sc / std::max(1e-3f, tdl));
        const CV curl = Bd(CV{0.0f, 0.75f, 0.60f + 0.4f * ps.tail});
        tail1 = catMid + curl * (0.30f * b.tailLen * b.sc / std::max(1e-3f, clen(curl)));
    }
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
                    } else if (heavy || fox || little || cat) {
                        dE = std::min(dE, clen(p - (earBase[e] + earTip[e]) * 0.5f) -
                                              (cat ? 0.045f : ox ? 0.04f : skunk ? 0.035f : squir ? 0.04f : porc || beav ? 0.03f : mouse ? 0.06f : fox ? 0.05f : 0.055f));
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
                float dTail = cat ? std::min(sdCapsule(p, tail0, catMid, 0.050f * rs, 0.043f * rs),    // hanging...
                                             sdCapsule(p, catMid, tail1, 0.043f * rs, 0.036f * rs))   // ...the tip curled up
                            : boar ? sdCapsule(p, tail0, tail1, 0.03f * rs, 0.025f * rs)    // thin, a tuft at the end
                            : wolf ? sdCapsule(p, tail0, tail1, 0.075f * rs, 0.06f * rs)    // straight and bushy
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
                            // the cap over the shoulders, then ONE white line down the middle of the back to
                            // the rump (user 2026-10-12: "keep the white line in the middle of the skunk, it keeps
                            // changing to the right and left side") -- the two stripes either side of the spine,
                            // narrower than a voxel apart, came out as one line that wandered side to side; and
                            // solid white, not speckled
                            const float ax = std::fabs(l.x);
                            if (l.z > 0.40f && ((l.y < 0.58f && ax < 0.11f) || (l.y < 1.12f && ax < 0.08f)))
                                c = white;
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
                        if (boar) {
                            // THE MANE: the near-black bristles along the spine, longest
                            // over the hump; a little paler beneath
                            if (l.z > 0.70f && std::fabs(l.x) < 0.07f) c = back[tone == 2 ? 1 : 0];
                            else if (l.z < 0.36f && std::fabs(l.x) < 0.14f) c = pale[h < 0.6f ? 0 : 1];
                            else if (h < 0.18f) c = back[0];   // grizzled
                            break;
                        }
                        if (cat) {
                            // WHITISH BENEATH with blotches; the median stripe of long
                            // spots down the back; rosettes everywhere else
                            const float ax = std::fabs(l.x);
                            if (l.z < 0.38f && ax < 0.13f) {
                                c = pale[h < 0.6f ? 0 : 1];
                                if (catMark(l, 0.22f, false, 0x7A60u) == kCatSpot) c = back[0];
                            } else if (l.z > 0.66f && ax < 0.06f && l.y > 0.45f) {
                                if (catMark(CV{l.x, l.y * 0.45f, l.z}, 0.14f, false, 0x7A61u) == kCatSpot) c = back[0];
                            } else {
                                if (l.z < 0.46f && !pan) c = coat[2];   // paler toward the belly
                                const int mk = catMark(l, 0.30f, true, 0x7A62u);
                                if (mk == kCatRing || mk == kCatSpot) c = back[0];
                                else if (mk == kCatInside) c = back[1];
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
                            else if (l.z < 0.24f) c = pale[h < 0.6f ? 0 : 1];                // the belly, underneath
                            else if (l.y < 0.50f && l.z < 0.38f && std::fabs(l.x) < 0.11f) c = pale[0];   // the white chest, in front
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
                        else if (cat) c = cdot(p - NB, CV{0.0f, 0.0f, 1.0f}) < -0.03f ? white   // the white throat
                                        : catMark(l, 0.12f, false, 0x7A63u) == kCatSpot ? back[0] : coat[tone];   // solid spots
                        else if (deer && l.z > 0.0f && cdot(p - NB, up) > 0.04f) c = back[0];
                        else if (rfox && cdot(p - NB, CV{0.0f, 0.0f, 1.0f}) < -0.02f) c = pale[0];   // the white throat
                        else if (rab && cdot(p - NB, CV{0.0f, 0.0f, 1.0f}) < -0.01f) c = pale[0];    // the white throat
                        break;
                    }
                    case kPHead: {
                        const CV r = p - H;
                        const float ly = cdot(r, fw), lz = cdot(r, up);
                        if ((deer || cari || wt) && lz > 0.02f && ly > -0.04f) c = forehead;
                        if (wolf && lz < -0.02f) c = pale[0];    // pale cheeks
                        if (cat) {
                            // SOLID SPOTS over the crown and cheeks, fixed to the head; the white chin
                            const CV hloc{cdot(r, sd), ly, lz};
                            if (lz < -0.05f) c = white;
                            else if (catMark(hloc, 0.075f, false, 0x7A64u) == kCatSpot) c = back[0];
                        }
                        if (chip && std::fabs(cdot(r, sd)) > 0.05f && lz > -0.01f && lz < 0.03f)
                            c = (lz > 0.012f) ? white : back[0];   // the pale brow stripe over the dark eye stripe
                        // the skunk's white cap, running back onto the nape
                        if (skunk && lz > 0.02f && std::fabs(cdot(r, sd)) < 0.05f) c = white;
                        if (squir && lz < -0.03f) c = pale[0];   // pale cheeks and chin
                        if (rfox && lz < -0.02f) c = pale[0];    // white cheeks
                        if (rab && lz < -0.04f) c = white;       // the white chin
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
                        else if (rab && cdot(r, up) < -0.01f) c = white;     // ...and the rabbit's
                        else if ((deer || cari || wt) && ly < 0.10f && cdot(r, up) > 0.0f) c = forehead;
                        // the whitetail's white band behind the black nose
                        if (wt && ly > b.snoutLen - 0.075f && ly <= b.snoutLen - 0.035f) c = white;
                        if (wolf && cdot(r, up) > 0.01f) c = coat[1];   // grey over the bridge
                        if (cat && cdot(r, up) > 0.015f && ly < b.snoutLen - 0.035f) c = coat[0];   // tawny over the bridge
                        break;
                    }
                    case kPEar: {
                        c = bear ? coat[1] : earC;
                        // the rabbit's dark ear rims, at the tips
                        if (rab && std::min(clen(p - earTip[0]), clen(p - earTip[1])) < (hare ? 0.045f : 0.08f) * rs) c = earRim;
                        break;
                    }
                    case kPUpLeg:
                        if (cat) c = catMark(l, 0.11f, false, 0x7A65u) == kCatSpot ? back[0] : coat[tone];
                        else if ((deer || cari) && l.z < 0.5f) c = legC;
                        else if (ox) c = coat[1];
                        else if (moose && l.z < 0.9f) c = legC;
                        break;
                    case kPLoLeg: c = cat ? (catMark(l, 0.10f, false, 0x7A66u) == kCatSpot ? back[0] : (pan ? coat[tone] : coat[2])) : legC; break;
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
                        // ...A LINE DOWN ITS MIDDLE (user 2026-10-12: "keep the line in the middle of the tail as well
                        // instead of scattered"): white along the plume's top, a voxel either side of its own centre
                        // line (the nearest point on tailP, so it follows the flick), and the white tip
                        if (skunk) {
                            CV q = tail0;
                            float qd = 1e30f;
                            for (int k = 0; k + 1 < kTP; ++k) {
                                const CV sg = tailP[k + 1] - tailP[k];
                                const float tt = std::clamp(cdot(p - tailP[k], sg) / std::max(1e-6f, cdot(sg, sg)), 0.0f, 1.0f);
                                const CV cq = tailP[k] + sg * tt;
                                if (clen(p - cq) < qd) qd = clen(p - cq), q = cq;
                            }
                            const bool line = p.z - q.z > 0.0f && std::fabs(p.x - q.x) < 0.08f * rs;
                            c = line || clen(p - tail1) < 0.12f * rs ? white : coat[tone];
                        }
                        if (wt) {
                            // BROWN ABOVE, WHITE BENEATH: hanging, the brown faces
                            // back; raised as the flag, the white does
                            const CV ax = tail1 - tail0;
                            const float tt = std::clamp(cdot(p - tail0, ax) / std::max(1e-4f, cdot(ax, ax)), 0.0f, 1.0f);
                            const bool rear = (p - (tail0 + ax * tt)).y > 0.0f;
                            c = (rear == (ps.tail < 0.5f)) ? coat[tone] : white;
                        }
                        if (wolf) c = clen(p - tail1) < 0.12f * rs ? back[1] : (h < 0.5f ? coat[tone] : back[0]);   // the black tip
                        if (cat) {
                            // SPOTS, then BANDS toward the end, and the BLACK TIP
                            const float t0 = clen(catMid - tail0), t1 = clen(tail1 - catMid);
                            const float along = sdCapsule(p, tail0, catMid, 1.0f, 1.0f) < sdCapsule(p, catMid, tail1, 1.0f, 1.0f)
                                                    ? clen(p - tail0) : t0 + clen(p - catMid);
                            const float tt = along / std::max(1e-3f, t0 + t1);
                            c = tt > 0.88f ? back[0]
                                : tt > 0.55f ? ((int(tt * 14.0f) & 1) ? back[0] : coat[tone])
                                             : (catMark(l, 0.11f, false, 0x7A67u) == kCatSpot ? back[0] : coat[tone]);
                        }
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
        if (!bear && !fox && !little && !cat) {   // (the boar's cloven hoof too)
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
        if (cat) {
            // a cat's eyes look FORWARD, set into the face over the muzzle
            put(HL(s * 0.055f, b.skullR.y * 0.80f, 0.035f), eye, true);
            continue;
        }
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
    // -- THE BOAR'S MANE AND TUSKS: a ridge of bristles stood along the spine from
    //    the poll over the hump, and the tusks curving up out of the jaw's sides --
    if (boar) {
        for (int k = 0; k < 14; ++k) {
            const float u = float(k) / 13.0f;
            const CV a = Bp(CV{0.0f, 0.46f + 0.62f * u, 0.80f - 0.16f * u});
            const float hgt = (0.09f - 0.05f * u) * rs;
            line(a, a + CV{0.0f, 0.02f, hgt}, back[1], false);
        }
        for (int e = 0; e < 2; ++e) {
            const float s = e == 0 ? -1.0f : 1.0f;
            line(HL(s * 0.06f, b.snoutLen * 0.72f, -0.06f), HL(s * 0.085f, b.snoutLen * 0.80f, 0.03f), antler, true);
            put(HL(s * 0.09f, b.snoutLen * 0.78f, 0.05f), antlerTip, true);
        }
        line(tail0, tail1, back[0], false);   // too thin for the sweep at 10 cm: a line
        line(tail1, tail1 + (tail1 - tail0) * 0.18f, dark, false);   // the tuft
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
                        // THE ADULT'S BILL ORANGE, ALL OF IT (user 2026-11-18: "on the adult penguin... keep the orange nose
                        // showing at all times... it keeps changing to black"): the stripe was the voxels under the bill's
                        // mid-line, and a bill about a voxel thick had none under it in some frames of the bob -- black
                        c = chick ? black0 : billStripe;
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

#if V2_GEN_DECL_ONLY
VoxModel frame(Species sp, int clip, int f, float vox = 0.1f, float yawRad = 0.0f, bool square = false);   // defined in platform/gen.cpp -- see core/gensplit.h
#else
V2_GEN_INLINE VoxModel frame(Species sp, int clip, int f, float vox = 0.1f, float yawRad = 0.0f, bool square = false) {
    if (sp == kPenguin || sp == kPenguinChick)
        return penguinFrame(sp == kPenguinChick, clip, f, clipSpec(sp, clip).frames);
    if (sp == kGrouse) return grouseFrame(clip, f, clipSpec(sp, clip).frames);
    if (sp == kChick) return grouseFrame(clip, f, clipSpec(sp, clip).frames, /*chick=*/true);
    if (sp == kSpiderMonkey) return monkeyFrame(clip, f, clipSpec(sp, clip).frames);
    if (apeSp(sp)) return apeFrame(sp, clip, f, clipSpec(sp, clip).frames);
    if (sp == kCrab) return crabFrame(clip, f, clipSpec(sp, clip).frames);
    if (sp == kIguana) return iguanaFrame(clip, f, clipSpec(sp, clip).frames);
    const Body b = bodyOf(sp);
    const Pose p = sp == kMuskOx ? oxPose(b, clip, f)
                   : sp == kFox  ? foxPose(b, clip, f)
                   : sp == kSkunk ? skunkPose(b, clip, f)
                   : sp == kRedFox ? foxPose(b, clip, f)
                   : sp == kMoose ? moosePose(b, clip, f)
                   : sp == kPorcupine ? porcPose(b, clip, f)
                   : sp == kArmadillo ? armaPose(b, clip, f)
                   : (sp == kRabbit || sp == kSnowRabbit) ? rabbitPose(b, clip, f)
                   : sp == kMouse ? mousePose(b, clip, f)
                   : sp == kSquirrel ? squirrelPose(b, clip, f)
                   : sp == kWalrus ? walrusPose(b, clip, f)
                   : (sp == kWhitetail || sp == kWhitetailBuck) ? whitetailPose(b, clip, f)
                   : (sp == kWolf || sp == kWolfPup || sp == kJaguar || sp == kPanther) ? wolfPose(b, clip, f)
                   : sp == kWildBoar ? boarPose(b, clip, f)
                   : sp == kBeaver ? beaverPose(b, clip, f)
                   : sp == kHare ? harePose(b, clip, f)
                   : sp == kChipmunk ? chipPose(b, clip, f)
                   : (sp == kBear || sp == kCub || sp == kPolarBear) ? bearPose(b, clip, f) : deerPose(b, clip, f);
    return render(sp, p, vox, yawRad, square);
}
#endif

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
    if (leaf == "gen_snowrabbit") return kSnowRabbit;
    if (leaf == "gen_mouse") return kMouse;
    if (leaf == "gen_whitetail") return kWhitetail;
    if (leaf == "gen_whitetailbuck") return kWhitetailBuck;
    if (leaf == "gen_wolf") return kWolf;
    if (leaf == "gen_wolfpup") return kWolfPup;
    if (leaf == "gen_beaver") return kBeaver;
    if (leaf == "gen_hare") return kHare;
    if (leaf == "gen_chipmunk") return kChipmunk;
    if (leaf == "gen_grouse") return kGrouse;
    if (leaf == "gen_monkey") return kSpiderMonkey;
    if (leaf == "gen_gorilla") return kGorilla;
    if (leaf == "gen_silverback") return kSilverback;
    if (leaf == "gen_orangutan") return kOrangutan;
    if (leaf == "gen_jaguar") return kJaguar;
    if (leaf == "gen_panther") return kPanther;
    if (leaf == "gen_gorillababy") return kGorillaBaby;
    if (leaf == "gen_crab") return kCrab;
    if (leaf == "gen_iguana") return kIguana;
    if (leaf == "gen_wildboar") return kWildBoar;
    if (leaf == "gen_chick") return kChick;
    return -1;
}

// The hook Bunnies::loadStrip asks for the WALK strip.
#if V2_GEN_DECL_ONLY
bool walkFrameFor(const std::string &dir, int f, VoxModel *out);   // defined in platform/gen.cpp -- see core/gensplit.h
#else
V2_GEN_INLINE bool walkFrameFor(const std::string &dir, int f, VoxModel *out) {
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
#endif

}  // namespace mammalgen
}  // namespace v2
