// ---------------------------------------------------------------------------
// songgen.h -- THE SONGBIRDS, GROWN FROM CODE.
//
// (user 2026-09-29: "replace all of the song birds with real procedurally
//  generated song birds. for example the cardinal is the red bird. the black
//  bird is the robin. the blue bird can be a blue jay. ... make the cubes 1cm
//  instead of 10cm for testing. also build the 10cm version anyway, but hold
//  it back while testing 1cm.")
//
// FOUR SPECIES, in the slots the hand-made strips had (Birds / BirdFlock load
// by index): 0 blue jay (the blue bird), 1 American robin (the dark one),
// 2 northern cardinal (the red one), 3 pink robin (the blossom's pink one --
// Petroica rodinogaster, a real songbird that is pink).
//   BLUE JAY: blue crest, back, wings and tail; black bars across wings and
//     tail, white wing bar and tail tips; grey-white face and underparts
//     with a black necklace; black bill and legs.
//   AMERICAN ROBIN: blackish head with a broken white eye ring, yellow bill,
//     grey-brown back and wings, brick-orange breast, white under the tail.
//   NORTHERN CARDINAL: red all over, deeper on the wings and back; a tall
//     pointed crest; a black mask round a thick orange-red cone of a bill.
//   PINK ROBIN: sooty grey head, back and wings; a rose-magenta breast and
//     belly; a small black bill.
//
// MODEL METRES, SAMPLED AT ANY VOXEL. The bird is described once, as signed
// distances in its own metres (x across, y along it -- the bill at the small-y
// end, facing -y -- z up, feet on z = 0), and sampled at `vox` metres a cell:
// 0.01 for the 1 cm test build, 0.1 for the 10 cm one. The drawn size is the
// same either way -- ~0.6 m bill to tail, the game's songbird size -- so the
// 1 cm build has a hundred times the cells per face, not a smaller bird. Thin
// parts (bill, legs, toes) are also RASTERISED as lines, so at 10 cm a leg
// one cell wide is never lost to where the grid falls.
//
// THE STRIPS MATCH THE OLD ONES: PERCHED, 11 frames turning a quarter turn
// from facing -y to facing +x over frames 0..5 and holding to 10 (Birds plays
// them with its own quarter-turn index); the whole grid is square and the feet
// at its centre, so the turn is on the spot. FLIGHT, 7 frames of one wing beat
// on a fixed grid (BirdFlock places the grid's corner, so the grid must not
// change size between frames).
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

#include "ai/camelgen.h"
#include "voxel/vox.h"
#include "core/gensplit.h"   // V2_GEN_DECL_ONLY / V2_GEN_INLINE -- the generators' own translation unit

namespace v2 {
namespace songgen {

using camelgen::CV;
using camelgen::cdot;
using camelgen::chash;
using camelgen::clen;
using camelgen::sdCapsule;
using camelgen::sdEllipsoid;
using camelgen::smin;

// kToucan (2026-10-01) is the tropics' -- see the note in bird(); always grown,
// whatever grown() says: it has no hand-made strip to fall back to.
// The PARROTS (2026-10-02) are the tropics' too, and grown the same way -- see the
// note in bird(): the scarlet macaw (the red), the blue-and-yellow (the blue), the
// great green (the green), and the sulphur-crested cockatoo.
// ...AND THE RUFOUS-TAILED HUMMINGBIRD (2026-10-02, "add a hummingbird"), last.
enum Kind : int { kBlueJay = 0, kRobin, kCardinal, kPinkRobin, kToucan, kScarletMacaw, kBlueMacaw, kGreenMacaw, kCockatoo,
                  kHummingbird,
                  // ...AND THE GREAT HORNED OWL (user 2026-10-12: "add a procedurally generated owl ... at night"),
                  // the Sierra's own -- see the note in bird()
                  kGreatHornedOwl, kKindCount };
inline bool parrotKind(int k) { return k >= kScarletMacaw && k <= kCockatoo; }
// HOW FAR BELOW ITS FEET A PERCHED BIRD HANGS, metres: a macaw's tail is half its
// length and hangs under the branch, so its grid reaches below the perch and the
// perched bird is placed this much lower (Birds::publish).
inline float perchDrop(Kind k) {
    // (the cockatoo's shorter tail too: without the room it was cut off at the feet)
    // (and the grown cardinal's, at its 1.6: the tail tip just under the feet)
    return (k == kScarletMacaw || k == kBlueMacaw || k == kGreenMacaw) ? 1.1f : k == kCockatoo ? 0.5f : k == kCardinal ? 0.2f
         : k == kGreatHornedOwl ? 0.25f : 0.0f;
}
inline constexpr int kPerchFrames = 11, kFlightFrames = 7;
// THE OWL'S EYES GLOW (user 2026-10-12: "make the owls eyes glow like the spark voxels. use the same voxel"): drawn
// in this colour, which no other model uses, and the app has World::forceModelColour send it to the sparks' own
// material -- so each eye IS a spark voxel, lit and lighting as an ember does
inline constexpr uint8_t kOwlEyeGlowRgb[3] = {255, 201, 95};

// THE VOXEL, metres: 10 cm, the game's rule (user 2026-09-29, the last word
// of three: "bring back the 10cm song birds"). V2_SONGBIRD_1CM=1 brings back
// the 1 cm build, grid-locked -- see gridLock.
inline float voxelM() {
    static const float v = std::getenv("V2_SONGBIRD_1CM") ? 0.01f : 0.1f;
    return v;
}

// ARE THE SONGBIRDS GROWN AT ALL? Not by default: the user's hand-made birds
// are back (user 2026-09-29: "bring back my song birds. Add the landing
// mechanic to the song birds") -- life/<name>/rotate and /flight, an exception
// to the one-generation rule by the user's word. V2_SONGBIRD_GEN=1 grows these
// again (and V2_SONGBIRD_1CM only means anything with it).
inline bool grown() {
    static const bool v = std::getenv("V2_SONGBIRD_GEN") != nullptr;
    return v;
}

// An ellipsoid along an arbitrary frame: centre c, unit axes a (long), b, n.
inline float sdFrame(CV p, CV c, CV a, CV b, CV n, float ra, float rb, float rn) {
    const CV d = p - c;
    const CV q{cdot(d, a) / ra, cdot(d, b) / rb, cdot(d, n) / rn};
    return (clen(q) - 1.0f) * std::min(ra, std::min(rb, rn));
}
inline CV cnorm(CV v) {
    const float l = clen(v);
    return l > 1e-6f ? v * (1.0f / l) : CV{0.0f, 0.0f, 1.0f};
}
inline CV ccross(CV a, CV b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

struct Look {
    uint8_t r[3][3];   // three tones of each: [0] main body, [1] back/wings, [2] breast/belly
};

// The bird at rest, in its own metres (feet at the origin's height, the body
// centre over y = 0.30). `flight` spreads the wings to `flap` (radians, +up)
// and levels the body; perched it sits tilted, head up, tail down.
// `fold` (flight only): the wings folded to the body -- the glide of a songbird's
// bounding flight. `legsDown` (flight only): the feet let down to land.
// `paintAs` (>= 0): the body is k's, the COLOURS another kind's -- palette and markings (user
// 2026-10-11: "use the hummingbird as the base, and recolor the humming bird to resemeble a cardinal,
// a blue bird, and a robin")
inline VoxModel bird(Kind k, bool flight, float flap, float yawRad, float vox, bool fold = false,
                     bool legsDown = false, int paintAs = -1) {
    const Kind pk = paintAs >= 0 ? Kind(paintAs) : k;   // whose colours (k's shape)
    // -- THE KEEL-BILLED TOUCAN (user 2026-10-01: "also procedurally generate a
    //    toucan") ---------------------------------------------------------------
    // Ramphastos sulfuratus, Wikipedia, fetched 2026-10-01: 42-55 cm with the
    // bill, the BILL 12-15 cm -- a third of the bird -- "green coloring with a
    // red tip and orange sides"; "mainly black plumage with a yellow neck and
    // chest, red under-tail coverts, and a narrow red band at the base of the
    // yellow on the chest", blue feet, red at the tip of the tail; flies "slow
    // and undulating", six to ten quick beats and a glide; calls a croaking
    // "rrrk". Here: the songbird's body grown 2x about its feet (the game's
    // birds are drawn about twice life), a bill 0.29 m deep-keeled and slightly
    // decurved, the lime-green bare skin round the eye.
    const bool tou = k == kToucan;
    // -- THE PARROTS (user 2026-10-02: "procedurally generate me parrots. a red
    //    macaw, a blue macaw, and a green macaw, and a cockatoo") -------------
    // Wikipedia, fetched 2026-10-02:
    //   SCARLET MACAW (Ara macao): ~84 cm, "more than half ... the pointed,
    //     graduated tail"; mostly scarlet, the RUMP and tail coverts LIGHT BLUE,
    //     the greater upper wing coverts YELLOW, the flight feathers DARK BLUE as
    //     are the tail's ends; BARE WHITE SKIN round the eye to the bill; the
    //     upper mandible pale horn, the lower black; light yellow eyes.
    //   BLUE-AND-YELLOW MACAW (Ara ararauna): 81-91 cm; "bright aqua blue ... on
    //     the top", the forehead LIME green, "the bottom ... a rich, deep
    //     yellow/light orange"; a black bill and a black band under the chin; the
    //     white face "nearly no feathers besides a few black ones ... forming a
    //     striped pattern around the eyes"; grey feet.
    //   GREAT GREEN MACAW (Ara ambiguus): 85-90 cm, shorter-tailed; "mainly green
    //     ... a reddish forehead and pale blue lower back, rump and upper tail";
    //     the tail "brownish-red tipped with very pale blue"; the bare face lined
    //     with small dark feathers.
    //   SULPHUR-CRESTED COCKATOO (Cacatua galerita): 44-55 cm; "overall white",
    //     the underwing and -tail "tinged yellow", "the expressive crest is
    //     yellow"; black bill, grey legs, a whitish eye-ring.
    // A parrot sits UPRIGHT on a branch (not a songbird's lean), with a big head
    // and the HOOKED bill: a deep upper mandible curving down over a smaller
    // lower one. Grown like the toucan, the songbird's body at S about its feet:
    // 2.0 for the macaws (the tail hanging below the perch -- see perchDrop) and
    // 1.7 for the cockatoo, which is two-thirds of a macaw's length.
    const bool par = parrotKind(k), mac = par && k != kCockatoo, cock = k == kCockatoo;
    // -- THE RUFOUS-TAILED HUMMINGBIRD (user 2026-10-02: "add a hummingbird") --
    // Amazilia tzacatl, Wikipedia, fetched 2026-10-02: 9-11 cm, ~5 g; "a green head
    // and upperparts", "the tail is also mostly CHESTNUT-BROWN, giving the species
    // its English name", "the throat, upper breast, and sides are green ... the
    // lower breast is gray, the belly white, and the undertail coverts chestnut";
    // the bill RED, its outer half black above and its tip black below. Open
    // country, clearings, garden edges -- Kualoa's pasture edges. Long narrow
    // wings, a long straight bill, tiny feet. The smallest bird here: the
    // songbird's frame at S 0.78 (a songbird's two-and-a-half times as long in
    // life, drawn not quite twice -- below that it is a cell and a bill), the bill
    // a third of its length, never a glide (see Birds' beat).
    const bool hum = k == kHummingbird;
    // -- THE NORTHERN CARDINAL, GROWN (user 2026-10-10: "generate the cardinal like you
    //    generated the humming bird. replace the current cardinal with the new one") --
    // Cardinalis cardinalis, Wikipedia, fetched 2026-10-10: 21-23.5 cm, the male
    // "brilliant crimson red", "duller and darker on the back and wings"; "a black face
    // mask over the eyes, extending to the upper chest"; the prominent crest; the bill
    // "bright coral", "cone-shaped and strong". Here: the songbird's frame at S 1.6 --
    // the rigged cardinal it replaces stood a metre long, and at 1.0 the mask, crest
    // and bill were lost between 21 voxels -- sat a little more upright, the crest
    // tall and swept back, the mask and the eyes drawn in (see the thin parts).
    const bool card = k == kCardinal;
    // -- THE GREAT HORNED OWL (user 2026-10-12: "add high quality owl sounds at night. also add a procedurally
    //    generated owl") -- Bubo virginianus, Wikipedia, fetched 2026-10-12: 43-64 cm, a wingspan of 101-153 cm;
    //    "a large, thickset bird" that perches UPRIGHT, "a large head" with prominent feathered EAR TUFTS, a
    //    "rufous, brown, or gray" FACIAL DISC "with a blackish border", "yellow eyes", a WHITE THROAT patch;
    //    "mottled grayish-brown" above, the underparts pale with "brown horizontal barring"; a short dark hooked
    //    bill; broad rounded wings and a short tail; "the most common owl" of North America, the Sierra's woods
    //    included, and wholly of the night. Here: the songbird's frame at S 2.6 (the game draws its birds at about
    //    twice life), sitting up like a parrot, the head big and round on no neck, the tufts two short capsules.
    const bool owl = k == kGreatHornedOwl;
    const float S = tou ? 2.0f : mac ? 2.0f : cock ? 1.7f : hum ? 0.78f : card ? 1.6f : owl ? 1.7f : 1.0f;   // the scale, about the feet
    // (the owl 2.6 -> 1.7, user 2026-10-17: "redesign the owl, make it smaller" -- it stood 1.4 m, a real one 0.55)
    const float drop = flight ? 0.0f : perchDrop(k);                 // the hanging tail's room, metres
    // -- the grid ---------------------------------------------------------
    const float half = tou ? (flight ? 0.46f : 0.36f) * 2.3f
                     : mac ? (flight ? 0.82f : 0.40f) * S
                     : cock ? (flight ? 0.52f : 0.36f) * S
                     : card ? (flight ? 0.50f : 0.38f) * S
                     : owl ? (flight ? 0.56f : 0.38f) * S
                            : (flight ? 0.46f : 0.36f);   // x half-width (perched: square, for the turn)
    const float lenY = flight ? 0.70f : 0.72f;
    const float H = (flight ? (card ? 0.70f : 0.62f) : (par ? 0.66f : owl ? 0.74f : 0.60f)) * S + drop;
    const int SX = std::max(3, int(2.0f * half / vox + 0.5f));
    // SQUARE in plan, flight too: a bird re-voxelised at 45 degrees must fit
    // (see gridLock -- the 1 cm build turns by re-sampling, never by rotating)
    (void)lenY;
    const int SY = std::max(3, int(2.0f * half / vox + 0.5f));
    const int SZ = std::max(3, int(H / vox + 0.5f));
    // where the model's own (0, 0.30, 0) -- the feet -- sits in the grid
    const float fx = 0.5f * float(SX) * vox;
    const float fy = 0.5f * float(SY) * vox;
    const float fz = flight ? 0.30f - 0.22f : drop;
    const float ca = std::cos(yawRad), sa = std::sin(yawRad);
    // grid point -> bird point: undo the turn about the feet (facing -y at 0,
    // +x at a quarter turn)
    // (the toucan's 2x is undone here, about the feet: everything below is the
    //  songbird's own metres, and the grid is S times larger)
    auto toBird = [&](CV g) {
        const float dx = g.x - fx, dy = g.y - fy;
        const CV b{dx * ca + dy * sa, 0.30f + (-dx * sa + dy * ca), g.z - fz};
        return CV{b.x / S, 0.30f + (b.y - 0.30f) / S, b.z / S};
    };
    auto toGrid = [&](CV b0) {
        const CV b{b0.x * S, 0.30f + (b0.y - 0.30f) * S, b0.z * S};
        const float dx = b.x, dy = b.y - 0.30f;
        return CV{fx + dx * ca - dy * sa, fy + dx * sa + dy * ca, b.z + fz};
    };

    // -- the shape --------------------------------------------------------
    // (the hummingbird in the air HANGS, body raised: the hover's posture)
    // (the toucan sits up too -- the user's toucan.vox stands 10 cells tall, its
    // bill 5 long and 2-3 deep: see the palette, billLen and billR)
    const float tilt = flight ? (hum ? 0.55f : 0.0f) : par ? 0.95f : owl ? 1.20f : tou ? 0.92f : hum ? 0.70f : card ? 0.60f : 0.45f;   // body axis up from level, toward the head (a parrot sits up)
    const CV bodyC{0.0f, 0.30f, flight ? 0.22f : 0.20f};
    const CV ax = cnorm(CV{0.0f, -std::cos(tilt), std::sin(tilt)});   // toward the head
    const CV up = cnorm(ccross(CV{1.0f, 0.0f, 0.0f}, ax) * -1.0f);
    const float fat = k == kCardinal ? 1.05f : k == kPinkRobin ? 0.92f : tou ? 1.08f : mac ? 1.14f : cock ? 1.12f : hum ? 0.92f
                    : owl ? 1.22f : 1.0f;
    // A PARROT IS NARROW ACROSS (user 2026-10-02: "make that parrot skinnier on
    // the sides. its too fat"): the body, the folded wings' set and the head
    // drawn in side to side only -- the depth and the height are as they were.
    // The macaws went from 6 cells across to 4.
    // ...AND THE TOUCAN, to the user's toucan.vox: 3 cells across (it was 5)
    const float sideK = par ? 0.72f : tou ? 0.62f : 1.0f, headSq = par ? 0.80f : tou ? 0.75f : 1.0f;
    const CV headC = owl ? bodyC + ax * 0.16f + up * 0.01f   // the owl's: down on its shoulders, no neck
                         : bodyC + ax * (par ? 0.17f : 0.15f) + up * (par ? 0.02f : 0.06f) + CV{0.0f, par && !flight ? -0.03f : 0.0f, 0.0f};
    const float headR = k == kPinkRobin ? 0.078f : par ? 0.094f : owl ? 0.128f : 0.085f;   // (the owl's big round head)
    // the bill: along the facing, level
    const CV fwd{0.0f, -1.0f, 0.0f};
    const float billLen = k == kRobin ? 0.085f : k == kCardinal ? 0.06f : k == kBlueJay ? 0.07f : tou ? 0.22f : hum ? 0.26f
                        : owl ? 0.035f : 0.045f;
    const float billR = k == kCardinal ? 0.036f : k == kBlueJay ? 0.026f : k == kRobin ? 0.018f : tou ? 0.064f : hum ? 0.012f
                      : owl ? 0.018f : 0.016f;
    const CV bill0 = headC + fwd * (headR * 0.75f) + CV{0.0f, 0.0f, -0.012f};
    const CV bill1 = bill0 + fwd * billLen + CV{0.0f, 0.0f, tou ? -0.03f : hum ? -0.02f : owl ? -0.035f : -0.012f};   // (the owl's hooks down)
    // the toucan's bill is a KEEL: deep and narrow, an ellipsoid along the facing
    const CV tbC = (bill0 + bill1) * 0.5f + CV{0.0f, 0.0f, 0.004f};
    const CV tbA = cnorm(bill1 - bill0), tbUp = cnorm(ccross(CV{1.0f, 0.0f, 0.0f}, tbA) * -1.0f);
    const bool crest = k == kCardinal || k == kBlueJay || cock;
    const CV crest0 = headC + CV{0.0f, cock ? 0.03f : 0.01f, headR * 0.8f};
    // the cockatoo's crest sweeps up and back, its tip curling forward (see the line below)
    // (the cardinal's tall, swept well back: the crest a cardinal is known by)
    // (...and laid back flat in flight)
    const CV crest1 = headC + CV{0.0f, cock ? 0.10f : card ? (flight ? 0.13f : 0.11f) : 0.085f,
                                 headR * 0.8f + (cock ? 0.14f : card ? (flight ? 0.04f : 0.10f) : 0.065f)};
    // THE PARROT'S HOOKED BILL: the upper mandible a deep ellipsoid along the
    // facing, the lower a smaller one under it, the hook drawn as a line
    const CV pb = headC + fwd * (headR * 0.86f) + CV{0.0f, 0.0f, -0.018f};
    const CV pbLow = pb + CV{0.0f, 0.012f, -0.030f};
    const CV pbHook0 = pb + fwd * 0.040f + CV{0.0f, 0.0f, 0.020f}, pbHook1 = pb + fwd * 0.052f + CV{0.0f, 0.0f, -0.045f};
    // the tail: back and down from the rump (perched), straight back (flight)
    const CV rump = bodyC - ax * 0.14f;
    // (a parrot's tail hangs nearly straight down from its upright body)
    const CV tailDir = flight ? cnorm(CV{0.0f, 1.0f, 0.05f}) : par ? cnorm(CV{0.0f, 0.32f, -0.95f}) : cnorm(CV{0.0f, 0.75f, -0.66f});
    // THE MACAW'S TAIL is over half of it: long, graduated, pointed
    const float tailLen = k == kBlueJay ? 0.26f : k == kRobin ? 0.21f : k == kCardinal ? 0.24f : tou ? 0.22f
                        : k == kScarletMacaw ? 0.64f : k == kBlueMacaw ? 0.60f : k == kGreenMacaw ? 0.52f : cock ? 0.30f
                        : hum ? 0.20f : owl ? 0.15f : 0.17f;
    const CV tailC = rump + tailDir * (tailLen * 0.5f);
    const CV tailN = cnorm(ccross(tailDir, CV{1.0f, 0.0f, 0.0f}));
    // wings
    struct Wing { CV c, a, b, n; float ra, rb, rn; };
    Wing wing[2];
    for (int s = 0; s < 2; ++s) {
        const float sx = s ? 1.0f : -1.0f;
        if (flight && !fold) {
            // rooted at the shoulder, spread along x, beaten about the body axis
            const CV root{sx * 0.07f, 0.26f, bodyC.z + 0.03f};
            const CV span = cnorm(CV{sx * std::cos(flap), 0.08f, std::sin(flap)});
            const float wl = mac ? 1.25f : cock ? 1.10f : hum ? 1.35f : owl ? 1.10f : 1.0f;   // a macaw's long pointed wing (a hummingbird's longer yet)
            wing[s] = {root + span * (0.19f * wl), span, cnorm(CV{0.0f, 1.0f, 0.0f}), cnorm(ccross(span, CV{0.0f, 1.0f, 0.0f})),
                       0.20f * wl, owl ? 0.105f : 0.075f, 0.016f};   // (the owl's broad rounded wing)
        } else {
            // folded along the side, tips over the tail
            const CV c = bodyC + CV{sx * 0.088f * fat * sideK, 0.0f, 0.0f} - ax * (par ? 0.06f : 0.04f) + up * 0.02f;
            wing[s] = {c, ax * -1.0f, up, CV{1.0f, 0.0f, 0.0f}, par ? 0.20f : 0.17f, 0.075f, 0.028f};
        }
    }

    // -- the palette --------------------------------------------------------
    VoxModel m;
    m.sx = SX, m.sy = SY, m.sz = SZ;
    m.m.assign(size_t(SX) * SY * SZ, 0);
    int np = 0;
    auto add = [&](int r, int g, int b) {
        m.pal[size_t(np)] = {uint8_t(r), uint8_t(g), uint8_t(b), 255};
        return uint8_t(++np);
    };
    auto tri = [&](int r, int g, int b, uint8_t *o) {   // three shades, lit to shadowed
        o[0] = add(std::min(255, r * 108 / 100), std::min(255, g * 108 / 100), std::min(255, b * 108 / 100));
        o[1] = add(r, g, b);
        o[2] = add(r * 88 / 100, g * 88 / 100, b * 88 / 100);
    };
    uint8_t main_[3], back[3], belly[3], face[3], bar[3], white[3], billC[3], legC[3], eyeC[3], mask[3], accent[3];
    // THE COLOURS ARE pk's FROM HERE ON (see paintAs): the markings below ask humC / cardC, not the shape's hum / card
    const bool humC = pk == kHummingbird, cardC = pk == kCardinal;
    switch (pk) {
        case kBlueJay:
            tri(84, 134, 196, main_); tri(62, 108, 178, back); tri(214, 216, 220, belly);
            tri(226, 228, 230, face); tri(26, 30, 42, bar); tri(242, 244, 246, white);
            tri(30, 30, 34, billC); tri(44, 44, 50, legC); tri(14, 14, 18, eyeC); tri(24, 26, 34, mask);
            tri(96, 150, 214, accent);
            break;
        case kRobin:
            tri(92, 86, 80, main_); tri(96, 88, 80, back); tri(196, 92, 44, belly);
            tri(34, 32, 32, face); tri(56, 52, 50, bar); tri(236, 234, 228, white);
            tri(232, 186, 48, billC); tri(120, 96, 70, legC); tri(12, 12, 12, eyeC); tri(30, 28, 28, mask);
            tri(212, 108, 54, accent);
            break;
        // THE CARDINAL: main_ the crimson, back the duller darker back, bar the wings
        // and tail darker still, face the head's red, mask the black face, billC coral
        case kCardinal:
            tri(204, 30, 34, main_); tri(158, 30, 34, back); tri(214, 44, 42, belly);
            tri(206, 34, 36, face); tri(132, 26, 30, bar); tri(214, 60, 54, white);
            tri(240, 112, 76, billC); tri(150, 92, 80, legC); tri(12, 10, 10, eyeC); tri(18, 14, 14, mask);
            tri(224, 60, 52, accent);
            break;
        case kToucan:
            // THE USER'S TOUCAN (user 2026-10-02: "create me a procedurally generated
            // toucan based off of this one located here: C:/voxelbit/source/wip/life/
            // birds ... replace it with the current one"): toucan.vox, a toco-style
            // bird 3 x 12 x 10 cells -- black, a WHITE bib, a great ORANGE bill
            // tipped black, pink bare skin by the eye, blue feet; no red anywhere.
            // Its colours, from the file. (Was the keel-billed toucan: a green
            // bill tipped red, a yellow bib with a red band, red under the tail.)
            // (white[] still carries the bib's band -- now the bib's own white --
            // and accent the tail tip and the bill's tip, both black)
            tri(38, 38, 38, main_); tri(28, 28, 28, back); tri(33, 33, 33, belly);
            tri(248, 248, 248, face); tri(23, 23, 23, bar); tri(242, 242, 242, white);
            tri(255, 145, 0, billC); tri(103, 165, 227, legC); tri(0, 0, 0, eyeC); tri(243, 154, 174, mask);
            tri(42, 42, 42, accent);
            break;
        // THE PARROTS. The slots mean: main_ the body, back the back and wing
        // coverts, belly beneath, face the bare face, bar a band (the scarlet's
        // yellow coverts, the lines on a blue's and a green's face, the
        // cockatoo's crest), white the light blue rump (the macaws), billC the
        // upper mandible, mask the lower one / the throat band, accent the
        // flight feathers and the tail's end
        case kScarletMacaw:
            tri(214, 34, 32, main_); tri(200, 28, 30, back); tri(206, 32, 34, belly);
            tri(238, 234, 230, face); tri(250, 204, 46, bar); tri(104, 176, 228, white);
            tri(232, 220, 192, billC); tri(96, 90, 88, legC); tri(14, 12, 12, eyeC); tri(34, 34, 38, mask);
            tri(36, 74, 176, accent);
            break;
        case kBlueMacaw:
            tri(36, 122, 204, main_); tri(30, 106, 194, back); tri(248, 194, 44, belly);
            tri(238, 236, 232, face); tri(28, 28, 32, bar); tri(124, 194, 64, white);
            tri(30, 30, 32, billC); tri(116, 116, 118, legC); tri(14, 12, 12, eyeC); tri(22, 22, 24, mask);
            tri(26, 72, 156, accent);
            break;
        case kGreenMacaw:
            tri(72, 152, 62, main_); tri(60, 138, 52, back); tri(88, 164, 72, belly);
            tri(232, 210, 204, face); tri(212, 44, 40, bar); tri(132, 192, 222, white);
            tri(58, 56, 54, billC); tri(104, 100, 98, legC); tri(14, 12, 12, eyeC); tri(110, 44, 44, mask);
            tri(44, 84, 176, accent);
            break;
        // THE HUMMINGBIRD: main_ the green, back the bronze-green back and wings, belly
        // the grey lower breast, face the green head, white the white belly, billC the
        // red bill (mask its black outer half), accent the chestnut tail and vent
        case kHummingbird:
            tri(70, 150, 76, main_); tri(86, 132, 62, back); tri(150, 154, 150, belly);
            tri(64, 146, 80, face); tri(52, 46, 50, bar); tri(232, 232, 228, white);
            tri(206, 52, 48, billC); tri(34, 30, 30, legC); tri(10, 10, 10, eyeC); tri(24, 20, 20, mask);
            tri(156, 78, 40, accent);
            break;
        // THE GREAT HORNED OWL: main_ the mottled grey-brown, back the darker brown above, belly the pale buff
        // underparts (barred with bar, the dark brown), face the rufous facial disc, mask its blackish border,
        // white the throat patch, billC the dark grey bill, eyeC the yellow eye, accent the tawny flight feathers
        case kGreatHornedOwl:
            tri(122, 100, 78, main_); tri(92, 74, 58, back); tri(198, 178, 146, belly);
            tri(182, 118, 66, face); tri(58, 44, 34, bar); tri(236, 232, 220, white);
            tri(54, 52, 52, billC); tri(176, 156, 126, legC); tri(236, 186, 34, eyeC); tri(30, 24, 20, mask);
            tri(156, 120, 84, accent);
            break;
        case kCockatoo:
            tri(244, 244, 238, main_); tri(236, 236, 230, back); tri(246, 246, 240, belly);
            tri(244, 244, 238, face); tri(250, 218, 58, bar); tri(240, 230, 168, white);
            tri(36, 36, 38, billC); tri(112, 112, 114, legC); tri(22, 16, 16, eyeC); tri(226, 234, 240, mask);
            tri(242, 232, 160, accent);
            break;
        default:   // pink robin
            tri(70, 66, 70, main_); tri(62, 58, 64, back); tri(214, 96, 154, belly);
            tri(66, 62, 66, face); tri(50, 46, 52, bar); tri(206, 204, 208, white);
            tri(22, 20, 22, billC); tri(40, 36, 40, legC); tri(12, 12, 12, eyeC); tri(40, 38, 42, mask);
            tri(226, 112, 168, accent);
            break;
    }

    // the toucan's bill flash (only it pays for the entries)
    uint8_t orange[3] = {billC[0], billC[1], billC[2]};
    if (tou) tri(255, 125, 0, orange);   // the bill's deeper orange
    if (k == kGreenMacaw) tri(176, 72, 52, orange);   // the great green's brownish-red tail
    // -- the fill -----------------------------------------------------------
    const float blend = std::max(0.02f, vox * 1.5f);
    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const CV g{(float(x) + 0.5f) * vox, (float(y) + 0.5f) * vox, (float(z) + 0.5f) * vox};
                const CV p = toBird(g);
                float dB = sdFrame(p, bodyC, ax, up, CV{1.0f, 0.0f, 0.0f}, 0.19f, 0.12f * fat, 0.105f * fat * sideK);
                const float dH = (par || tou) ? sdEllipsoid(p, headC, CV{headR * headSq, headR, headR})
                               : owl ? sdEllipsoid(p, headC, CV{headR, headR * 0.82f, headR * 0.92f})   // the flat face
                                     : clen(p - headC) - headR;
                dB = smin(dB, dH, 0.05f);
                const float dW = std::min(sdFrame(p, wing[0].c, wing[0].a, wing[0].b, wing[0].n, wing[0].ra, wing[0].rb, wing[0].rn),
                                          sdFrame(p, wing[1].c, wing[1].a, wing[1].b, wing[1].n, wing[1].ra, wing[1].rb, wing[1].rn));
                const float spread = (flight && !fold) ? 1.6f : 1.0f;
                // A PARROT'S TAIL is a long taper from the rump to a point -- an
                // ellipsoid that long is a hair's width at its root, so a capsule
                const float dT = par ? sdCapsule(p, rump - tailDir * 0.02f, rump + tailDir * tailLen, (mac ? 0.055f : 0.048f) * (flight ? spread * 0.8f : 1.0f), 0.014f)
                                     : sdFrame(p, tailC, tailDir, tailN, CV{1.0f, 0.0f, 0.0f}, tailLen * 0.5f, card ? 0.028f : 0.012f,
                                               (card ? 0.065f : 0.045f) * spread);   // (the cardinal's long broad tail)
                const float dBill = tou ? sdFrame(p, tbC, tbA, tbUp, CV{1.0f, 0.0f, 0.0f}, 0.5f * billLen + 0.012f, billR, billR * 0.62f)
                                  : par ? std::min(sdEllipsoid(p, pb, CV{0.034f, 0.042f, 0.046f}), sdEllipsoid(p, pbLow, CV{0.030f, 0.030f, 0.024f}))
                                        : sdCapsule(p, bill0, bill1, billR, std::max(0.004f, billR * 0.15f));
                float dC = crest ? sdCapsule(p, crest0, crest1, cock ? 0.05f : 0.04f, cock ? 0.012f : 0.006f) : 1e9f;
                // THE OWL'S EAR TUFTS: two, one over each eye, leaning out and a little back
                if (owl)
                    for (int e = -1; e <= 1; e += 2)
                        dC = std::min(dC, sdCapsule(p, headC + CV{float(e) * headR * 0.55f, 0.0f, headR * 0.70f},
                                                    headC + CV{float(e) * headR * 0.85f, 0.03f, headR * 0.70f + 0.085f}, 0.035f, 0.010f));
                float d = std::min(dB, dW);
                d = smin(d, dT, 0.015f);
                d = std::min(d, dBill);
                if (crest || owl) d = smin(d, dC, 0.02f);   // (smin with a 1e9 sentinel cancels to 0)
                if (d > 0.0f) continue;
                (void)blend;
                // who owns it, and its colour
                const float own[5] = {dB, dW, dT, dBill, dC};
                int part = 0;
                for (int q = 1; q < 5; ++q)
                    if (own[q] < own[part]) part = q;
                const float h = chash(x, y, z, 0x50A6u + uint32_t(pk));
                const int t = h < 0.35f ? 0 : h < 0.8f ? 1 : 2;
                uint8_t c = main_[t];
                const CV r = p - bodyC;
                const float along = cdot(r, ax), vert = cdot(r, up);
                const bool isHead = dH < dB + 0.012f && part == 0;
                if (part == 0) {
                    if (isHead) {
                        const CV hr = p - headC;
                        c = face[t];
                        // the eye, and a ring round it for the robin
                        const float ex = std::fabs(hr.x) - headR * headSq * 0.78f;   // (on the narrowed head's side)
                        const float ed = std::sqrt(ex * ex + (hr.y + headR * 0.35f) * (hr.y + headR * 0.35f) +
                                                   (hr.z - 0.012f) * (hr.z - 0.012f));
                        if (owl) {
                            // THE FACIAL DISC: the front of the head rufous, ringed black; the crown and nape the
                            // body's mottle; the white throat under the bill (the eyes are drawn in, below)
                            // (2026-10-17 redesign: the disc reaches further round and its rim is only the very
                            //  edge, so at 10 cm the face reads as one pale round plate with a dark ring)
                            const float fr = -hr.y / headR;   // 1 at the face, -1 at the nape
                            const float rr = std::sqrt(hr.x * hr.x + hr.z * hr.z) / headR;
                            c = h < 0.5f ? main_[t] : back[t];
                            if (fr > 0.05f) c = rr > 0.88f ? mask[t] : face[t];
                            if (fr > 0.0f && hr.z < -headR * 0.55f && std::fabs(hr.x) < headR * 0.45f) c = white[t];
                        } else if (ed < 0.016f) c = eyeC[0];
                        else if (par) {
                            // THE BARE FACE: round the eye forward to the bill (a macaw's,
                            // white -- striped black on the blue, lined red-dark on the
                            // green); the cockatoo's only a ring
                            const bool faceP = mac ? (hr.y < headR * 0.25f && hr.z < headR * 0.45f && hr.z > -headR * 0.55f &&
                                                      std::fabs(hr.x) > headR * 0.35f)
                                                   : ed < 0.030f;
                            if (faceP) {
                                c = cock ? mask[0] : face[t];
                                if ((k == kBlueMacaw || k == kGreenMacaw) && std::fmod(std::fabs(hr.z) * 90.0f + 0.3f, 2.0f) < 0.55f)
                                    c = k == kBlueMacaw ? bar[0] : mask[0];
                            } else if (k == kBlueMacaw && hr.z > headR * 0.35f && hr.y < headR * 0.2f) c = white[t];   // the lime forehead
                            else if (k == kGreenMacaw && hr.z > headR * 0.30f && hr.y < -headR * 0.15f) c = bar[t];   // the red forehead
                            else if (k == kBlueMacaw && hr.z < -headR * 0.45f && hr.y < headR * 0.3f) c = mask[t];    // the black chin band
                            else c = k == kBlueMacaw ? main_[t] : main_[t];
                        }
                        else if (tou && ed < 0.034f) c = mask[t];                              // the pink bare skin by the eye
                        else if (tou) c = (hr.z < headR * 0.25f && hr.y < headR * 0.45f) ? face[t] : main_[t];   // the white cheeks and throat
                        else if (pk == kRobin && ed < 0.027f && hr.z > 0.0f) c = white[0];
                        else if (pk == kCardinal && hr.y < -headR * 0.35f && hr.z < 0.02f) c = mask[t];   // the mask
                        else if (pk == kBlueJay) {
                            if (hr.z > headR * 0.2f && hr.y > -headR * 0.3f) c = main_[t];   // blue crown
                            else if (hr.y < -headR * 0.5f && hr.z < 0.0f) c = mask[t];      // the bridle
                        } else if (pk == kRobin && hr.z < -headR * 0.55f) c = white[t];      // the white chin
                    } else {
                        // the body: back above, breast/belly below and in front
                        c = vert > 0.02f ? back[t] : belly[t];
                        if (pk == kBlueJay && along > 0.10f && vert < 0.0f && vert > -0.05f) c = mask[t];   // the necklace
                        if (pk == kRobin && along < -0.08f && vert < -0.02f) c = white[t];   // white under the tail
                        if (pk == kPinkRobin && vert < 0.01f) c = belly[t];
                        if (pk == kCardinal && vert > 0.04f) c = back[t];
                        // the mask runs down the throat to the upper chest
                        if (cardC && along > 0.07f && vert < -0.01f) c = mask[t];
                        if (par) {
                            c = vert > 0.03f ? back[t] : belly[t];
                            // the macaws' LIGHT BLUE lower back and rump
                            if (mac && k != kBlueMacaw && along < -0.08f && vert > -0.02f) c = white[t];
                            if (k == kBlueMacaw && vert > -0.01f) c = main_[t];
                        }
                        if (humC) {
                            // green over the back, the throat and upper breast; the lower
                            // breast grey, the belly white, the vent chestnut
                            c = (vert > 0.0f || along > 0.06f) ? (vert > 0.03f ? back[t] : main_[t])
                              : along < -0.10f ? accent[t] : along < -0.02f ? white[t] : belly[t];
                        }
                        if (owl) {
                            // mottled above; the pale underparts BARRED across in dark brown
                            // (2026-10-17 redesign: FLECKED, not banded -- at 10 cm the bars were stripes three
                            //  voxels deep that read as a belt; a dark fleck in one voxel of five reads as barring)
                            c = vert > 0.0f ? (h < 0.45f ? back[t] : main_[t]) : belly[t];
                            if (vert <= 0.0f && chash(x, y, z, 0x0771u) < 0.20f) c = bar[t];
                        }
                        if (tou) {
                            c = main_[t];
                            if (along > 0.07f && vert < 0.07f) c = face[t];                     // the white bib
                            else if (along > 0.035f && vert < 0.05f) c = white[t];              // ...its lower edge
                        }
                    }
                } else if (part == 1) {   // wings
                    c = back[t];
                    if (pk == kBlueJay) {
                        const float u = along * 40.0f;   // black bars across the blue
                        if (std::fmod(std::fabs(u), 2.0f) < 0.45f) c = bar[0];
                        if (along < -0.10f && along > -0.14f) c = white[0];   // the white wing bar
                    }
                    if (pk == kCardinal) c = bar[t];
                    if (pk == kRobin) c = bar[t];
                    if (owl) {
                        // the coverts mottled, the flight feathers tawny and BARRED dark across
                        const int wi = std::fabs(p.x - wing[0].c.x) < std::fabs(p.x - wing[1].c.x) ? 0 : 1;
                        const float u = cdot(p - wing[wi].c, wing[wi].a) / wing[wi].ra;   // -1 root .. +1 tip
                        c = u > 0.0f ? (std::fmod((u + 1.0f) * 6.0f, 2.0f) < 0.6f ? bar[t] : accent[t]) : (h < 0.5f ? back[t] : main_[t]);
                    }
                    if (par) {
                        // shoulder to tip: the coverts, (the scarlet's yellow band), the
                        // flight feathers -- folded or spread, the wing's own axis runs that way
                        const int wi = std::fabs(p.x - wing[0].c.x) < std::fabs(p.x - wing[1].c.x) ? 0 : 1;
                        const float u = cdot(p - wing[wi].c, wing[wi].a) / wing[wi].ra;   // -1 root .. +1 tip
                        c = cock ? (u > 0.3f && h < 0.5f ? white[t] : back[t])
                            : u > 0.05f ? accent[t]
                            : (k == kScarletMacaw && u > -0.35f) ? bar[t] : back[t];
                    }
                } else if (part == 2) {   // tail
                    const float tu = cdot(p - rump, tailDir) / tailLen;   // 0 at the rump .. 1 at the tip
                    c = pk == kCardinal ? bar[t] : pk == kRobin ? mask[t] : back[t];
                    if (tou) c = bar[t];   // black
                    if (owl) c = std::fmod(tu * 8.0f, 2.0f) < 0.6f ? bar[t] : accent[t];   // tawny, barred
                    if (k == kScarletMacaw) c = tu > 0.72f ? accent[t] : main_[t];          // red, the end blue
                    if (k == kBlueMacaw) c = main_[t];                                      // blue above
                    if (k == kGreenMacaw) c = tu > 0.80f ? white[t] : orange[t];            // brownish-red, tipped pale blue
                    if (cock) c = tu > 0.5f && h < 0.6f ? white[t] : main_[t];              // white, washed yellow beneath
                    if (humC) c = tu > 0.85f && h < 0.4f ? back[t] : accent[t];              // chestnut, bronze-green at the tips
                    if (pk == kBlueJay) {
                        if (std::fmod(tu * 12.0f, 2.0f) < 0.45f) c = bar[0];
                        if (tu > 0.88f) c = white[0];
                    }
                } else if (part == 3) {
                    c = billC[t];
                    if (par && cdot(p - pbLow, CV{0.0f, 0.0f, 1.0f}) < 0.004f && sdEllipsoid(p, pbLow, CV{0.030f, 0.030f, 0.024f}) < 0.0f)
                        c = mask[0];   // the lower mandible
                    if (tou) {
                        // orange, deeper along the lower edge, the TIP BLACK (the user's toucan)
                        const float u = cdot(p - bill0, tbA) / std::max(1e-3f, billLen);
                        const float v = cdot(p - tbC, tbUp) / billR;
                        if (u > 0.78f) c = accent[0];
                        else if (v < -0.30f) c = orange[1];
                    }
                } else {
                    c = cock ? bar[t] : owl ? (h < 0.5f ? back[t] : bar[t]) : main_[t];   // crest (the cockatoo's sulphur yellow; the owl's tufts dark)
                }
                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = c;
            }

    // -- the thin parts, rasterised ------------------------------------------
    auto put = [&](CV b, uint8_t c, bool over) {
        const CV g = toGrid(b);
        const int x = int(std::floor(g.x / vox)), y = int(std::floor(g.y / vox)), z = int(std::floor(g.z / vox));
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return;
        uint8_t &v = m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY];
        if (over || !v) v = c;
    };
    auto line = [&](CV a, CV b, uint8_t c, bool over) {
        const int n = std::max(2, int(clen(b - a) / (vox * 0.5f)) + 1);
        for (int i = 0; i <= n; ++i) put(a + (b - a) * (float(i) / float(n)), c, over);
    };
    if (owl) {
        // THE EYES, YELLOW, set FORWARD in the facial disc (an owl looks ahead, not to the sides), each a
        // voxel's width off the middle; the short dark bill hooked down between and below them
        const uint8_t glowEye = add(kOwlEyeGlowRgb[0], kOwlEyeGlowRgb[1], kOwlEyeGlowRgb[2]);   // the spark's (see above)
        for (int e = -1; e <= 1; e += 2)
            put(headC + CV{float(e) * headR * 0.42f, -headR * 0.68f, 0.018f}, glowEye, true);   // (set INTO the disc --
                                                                                                // at -0.86 it stood proud of the face and read as a yellow bill)
        line(bill0, bill1, billC[1], true);
        line(rump, rump + tailDir * tailLen, accent[1], false);
    } else if (par) {
        line(pbHook0, pbHook1, billC[1], true);   // THE HOOK, over the lower mandible
        // THE EYES, black, one voxel each side set into the face -- drawn, not left to the
        // fill: an eye smaller than a voxel came and went with where the grid fell (the
        // scarlet macaw's pale eye in its white face had none at all)
        // (on the narrowed head's side -- see sideK)
        for (int e = -1; e <= 1; e += 2)
            put(headC + CV{float(e) * headR * headSq * 0.93f, -headR * 0.35f, 0.012f}, eyeC[0], true);
        // the tail's spine, so its point is never lost between voxels
        line(rump, rump + tailDir * tailLen, mac ? (k == kGreenMacaw ? orange[1] : k == kBlueMacaw ? main_[1] : main_[1]) : main_[1], false);
        if (cock) {
            line(crest0, crest1, bar[0], false);
            line(crest1, crest1 + CV{0.0f, -0.05f, 0.03f}, bar[0], false);   // the crest's tip curls forward
        }
    } else if (hum) {
        // THE LONG BILL: red, its outer half black; the eyes set in as the parrots' are
        // (the black tip first, then the red over the cells they share: from the side
        // it reads red at the base and black at the end, as the mandible is)
        // ...EXCEPT THE CARDINAL'S AND THE ROBIN'S, all bill colour (user 2026-10-11: "on the
        // cardinal and robin, remove the black voxel at the top of the beak in exchange for their
        // beak color. so cardinal has 2 orange beak voxels and the robin has 2 yellow voxels. the
        // blue bird stays the same")
        const bool wholeBill = pk == kCardinal || pk == kRobin;
        line(bill0 + (bill1 - bill0) * 0.6f, bill1, wholeBill ? billC[1] : mask[0], true);
        line(bill0, bill0 + (bill1 - bill0) * 0.6f, billC[1], true);
        for (int e = -1; e <= 1; e += 2)
            put(headC + CV{float(e) * headR * 0.93f, -headR * 0.35f, 0.012f}, eyeC[0], true);
        // (the tail's spine in the tail's own colour -- see paintAs)
        line(rump, rump + tailDir * tailLen,
             humC ? accent[1] : pk == kCardinal ? bar[1] : pk == kRobin ? mask[1] : back[1], false);
    } else if (card) {
        // THE MASK, set in as the eyes are: the black ring round the bill's base,
        // through each eye, and down the throat -- drawn first, so the bill and the
        // crest are laid over it
        const CV chin = headC + CV{0.0f, -headR * 0.55f, -headR * 0.85f};
        for (int e = -1; e <= 1; e += 2) {
            const CV eye = headC + CV{float(e) * headR * 0.93f, -headR * 0.35f, 0.012f};
            line(eye, bill0 + CV{float(e) * billR, 0.0f, 0.0f}, mask[0], true);
            line(eye, chin, mask[0], true);
            put(eye, eyeC[0], true);
        }
        line(bill0, chin, mask[0], true);
        line(chin, chin + up * -0.06f + ax * -0.02f, mask[0], true);   // onto the upper chest
        // THE CONE BILL, coral, over the mask; the crest's spine and the tail's
        line(bill0, bill1, billC[1], true);
        line(crest0, crest1, main_[1], false);
        line(rump, rump + tailDir * tailLen, bar[1], false);
    } else if (tou) {
        // the centre line too, its last fifth BLACK -- in orange it stood a cell
        // proud of the black tip
        const CV tip0 = bill0 + (bill1 - bill0) * 0.78f;
        line(bill0, tip0, billC[1], false);
        line(tip0, bill1, accent[0], true);
    } else {
        line(bill0, bill1, billC[1], false);
    }
    // AT 10 cm A SPREAD WING IS THINNER THAN A CELL: drawn as a line root to tip
    if (flight && vox >= 0.05f)
        for (int s = 0; s < 2; ++s) line(wing[s].c - wing[s].a * wing[s].ra, wing[s].c + wing[s].a * wing[s].ra, back[1], false);
    if (!flight || legsDown) {
        for (int s = 0; s < 2; ++s) {
            const float sx = s ? 1.0f : -1.0f;
            const CV hip{sx * 0.035f, 0.31f, 0.11f}, ankle{sx * 0.035f, 0.30f, 0.012f};
            line(hip, ankle, legC[1], false);
            line(ankle, ankle + CV{sx * 0.012f, -0.05f, -0.008f}, legC[1], false);   // front toes
            line(ankle, ankle + CV{0.0f, 0.035f, -0.008f}, legC[1], false);          // the hind toe
            // at 1 cm the leg is a capsule too, not a single line of cells
            if (vox < 0.05f)
                for (int z = 0; z < SZ; ++z)
                    for (int y = 0; y < SY; ++y)
                        for (int x = 0; x < SX; ++x) {
                            const CV p = toBird(CV{(float(x) + 0.5f) * vox, (float(y) + 0.5f) * vox, (float(z) + 0.5f) * vox});
                            if (p.z > 0.13f) continue;
                            if (sdCapsule(p, hip, ankle, 0.011f, 0.008f) < 0.0f)
                                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = legC[1];
                        }
        }
    }
    return m;
}

// Frame f of the perched turn: 0..5 a smooth quarter turn, 6..10 holding.
#if V2_GEN_DECL_ONLY
VoxModel perchFrame(Kind k, int f);   // defined in platform/gen.cpp -- see core/gensplit.h
#else
V2_GEN_INLINE VoxModel perchFrame(Kind k, int f) {
    const float u = std::min(1.0f, float(f) / 5.0f);
    const float s = u * u * (3.0f - 2.0f * u);
    return bird(k, false, 0.0f, 1.5707963f * s, voxelM());
}
#endif
// THE HAND-MADE BIRD'S TURN, FROM ITS FRAME 0 (user 2026-10-11: "take the base song bird frame
// (frame 0) and rotate it like you rotate the perched hummingbird"): perchFrame's schedule -- 0..5 a
// smoothstep quarter turn from facing -y to facing +x (the way the hand-made strip turns), 6..10
// holding -- with frame 0's own voxels re-sampled at each heading about its box's centre (Birds
// centres every frame on its own box, so that is the spot it turns on). The quarter turn is exact
// (the box's sx and sy swapped); between, a box round the turned one, of the parity of the side it
// mostly came from, so cells stay on cell centres.
// `turnEnd`: the frame the quarter turn completes on (5 as perchFrame; 10 for the birds' slowed turn)
inline VoxModel turnFrame(const VoxModel &f0, int f, int turnEnd = 5) {
    const float u = std::min(1.0f, float(f) / float(std::max(1, turnEnd)));
    const float s = u * u * (3.0f - 2.0f * u);
    if (s <= 0.0f) return f0;
    const float a = 1.5707963f * s, ca = s >= 1.0f ? 0.0f : std::cos(a), sa = s >= 1.0f ? 1.0f : std::sin(a);
    int DX = f0.sy, DY = f0.sx;
    if (s < 1.0f) {
        const bool along = ca >= sa;
        const int px = along ? f0.sx : f0.sy, py = along ? f0.sy : f0.sx;
        DX = int(std::ceil(ca * float(f0.sx) + sa * float(f0.sy) - 1e-3f));
        DY = int(std::ceil(sa * float(f0.sx) + ca * float(f0.sy) - 1e-3f));
        if ((DX - px) & 1) ++DX;
        if ((DY - py) & 1) ++DY;
    }
    VoxModel m = f0;
    m.sx = DX, m.sy = DY;
    m.m.assign(size_t(DX) * size_t(DY) * size_t(f0.sz), 0);
    const float cx = 0.5f * float(f0.sx), cy = 0.5f * float(f0.sy);
    for (int y = 0; y < DY; ++y)
        for (int x = 0; x < DX; ++x) {
            // this cell's centre about the pivot, turned back to frame 0
            const float ox = float(x) + 0.5f - 0.5f * float(DX), oy = float(y) + 0.5f - 0.5f * float(DY);
            const int sx = int(std::floor(cx + ox * ca + oy * sa)), sy = int(std::floor(cy - ox * sa + oy * ca));
            if (sx < 0 || sy < 0 || sx >= f0.sx || sy >= f0.sy) continue;
            for (int z = 0; z < f0.sz; ++z)
                m.m[size_t(x) + size_t(y) * DX + size_t(z) * DX * DY] = f0.m[size_t(sx) + size_t(sy) * f0.sx + size_t(z) * f0.sx * f0.sy];
        }
    return m;
}
// Frame f of the wing beat: down fast, up slower -- at a heading `yawRad`
// turned from facing -y toward +x, RE-SAMPLED at that heading (see gridLock).
#if V2_GEN_DECL_ONLY
VoxModel flightFrame(Kind k, int f, float yawRad = 0.0f);   // defined in platform/gen.cpp -- see core/gensplit.h
#else
V2_GEN_INLINE VoxModel flightFrame(Kind k, int f, float yawRad = 0.0f) {
    static const float kFlap[kFlightFrames] = {1.05f, 0.55f, -0.10f, -0.65f, -0.35f, 0.25f, 0.75f};
    return bird(k, true, kFlap[f % kFlightFrames], yawRad, voxelM());
}
#endif

// -- THE 1 cm BIRDS STAY ON THE GRID (user 2026-09-29: "I want all of the
//    voxels that make up the birds stick to the grid AT ALL times. they CAN NOT
//    rotate off the grid. so if the bird turns, every voxels turns on the
//    grid") ---------------------------------------------------------------
// A quarter turn and a translation by whole cells map the grid onto itself;
// nothing else does. So in the 1 cm build a bird is never drawn rotated by
// any other angle: its heading is quantised to 16 (22.5 degrees), the part
// under a quarter turn is BAKED into the voxels (kGridYaws re-sampled models
// per frame), the rest is a quarter turn of the instance, and the position is
// snapped to the 1 cm lattice of the world. No bank, no pitch.
inline bool gridLock() { return grown() && voxelM() < 0.05f; }

// -- THE PERCHED BIRD'S OWN FLIGHT (user 2026-09-29: "program the song birds to
//    be able to land on trees and perch, and perched birds can leave the trees
//    and fly away") --------------------------------------------------------
// Nine poses a species: 0..6 the wing beat, 7 the GLIDE (wings folded -- the
// dip of a songbird's bounding flight), 8 the FLARE (wings high, feet down --
// the last metre of a landing).
inline constexpr int kAirFrames = 9, kAirGlide = 7, kAirFlare = 8;
#if V2_GEN_DECL_ONLY
VoxModel airFrame(Kind k, int f, float yawRad = 0.0f);   // defined in platform/gen.cpp -- see core/gensplit.h
#else
V2_GEN_INLINE VoxModel airFrame(Kind k, int f, float yawRad = 0.0f) {
    if (f == kAirGlide) return bird(k, true, 0.0f, yawRad, voxelM(), /*fold=*/true);
    if (f == kAirFlare) return bird(k, true, 1.25f, yawRad, voxelM(), false, /*legsDown=*/true);
    return flightFrame(k, f, yawRad);
}
#endif
// -- ONE BODY, ANOTHER BIRD'S COLOURS (user 2026-10-11: "use the hummingbird as the base, and
//    recolor the humming bird to resemeble a cardinal, a blue bird, and a robin") -- see bird's
//    paintAs. The perched turn: perchFrame's smoothstep quarter turn, done on `turnEnd`, held after.
inline VoxModel perchFrameAs(Kind body, Kind paint, int f, int turnEnd = 5) {
    const float u = std::min(1.0f, float(f) / float(std::max(1, turnEnd)));
    const float s = u * u * (3.0f - 2.0f * u);
    return bird(body, false, 0.0f, 1.5707963f * s, voxelM(), false, false, int(paint));
}
// ...and its nine poses in the air (airFrame's: the beat, the glide, the flare)
inline VoxModel airFrameAs(Kind body, Kind paint, int f, float yawRad = 0.0f) {
    static const float kFlap[kFlightFrames] = {1.05f, 0.55f, -0.10f, -0.65f, -0.35f, 0.25f, 0.75f};
    if (f == kAirGlide) return bird(body, true, 0.0f, yawRad, voxelM(), true, false, int(paint));
    if (f == kAirFlare) return bird(body, true, 1.25f, yawRad, voxelM(), false, true, int(paint));
    return bird(body, true, kFlap[f % kFlightFrames], yawRad, voxelM(), false, false, int(paint));
}
// ---------------------------------------------------------------------------
// THE BALD EAGLE (user 2026-09-30, the birch overhaul: "procedurally generate
// any life that does [naturally go there]") -- the Boundary Waters' raptor.
// Wikipedia: 70-102 cm long, a 1.8-2.3 m wingspan, "mainly brown with a white
// head and tail", the "yellow beak ... large and hooked". This one is modelled
// in its OWN metres (a 2.0 m span) and grown at 5 cm a voxel, so drawn at the
// game's 10 cm it soars at twice life -- the rest of the wood's scale. A SOARING
// bird, not a songbird: the wings are long broad planks, drawn point by point
// (a plank five centimetres thick would fall between voxels as an ellipsoid),
// the primaries splayed at the tips like fingers.
// ONE CYCLE, SIXTEEN FRAMES, AND FRAME 0 IS THE SOAR (user 2026-09-30: "when
// the bald eagle is flying the wings are glitching and unstable. smooth out the
// wings"). It was seven beat frames and a separate soar pose, with nothing
// joining them: every change between soaring and beating jumped the wings to a
// new angle. Now the soar is the rest point of a smooth sine beat -- the wings
// level with a little dihedral -- so starting and stopping a beat is seamless.
// ---------------------------------------------------------------------------
inline constexpr int kEagleFrames = 16, kEagleSoar = 0;
inline float eagleFlapOf(int f) {
    // level plus a little dihedral at rest; a beat of 0.36 rad each way from it
    return 0.08f + 0.36f * std::sin(6.2831853f * float(f % kEagleFrames) / float(kEagleFrames));
}
#if V2_GEN_DECL_ONLY
VoxModel eagleFrame(int f);   // defined in platform/gen.cpp -- see core/gensplit.h
#else
V2_GEN_INLINE VoxModel eagleFrame(int f) {
    const float flap = eagleFlapOf(f);
    constexpr float vox = 0.05f;
    const float half = 1.08f, lenY = 1.00f, H = 1.90f;
    const int SX = int(2.0f * half / vox + 0.5f), SY = int(lenY / vox + 0.5f), SZ = int(H / vox + 0.5f);
    const float fx = 0.5f * float(SX) * vox, fz = 0.5f * float(SZ) * vox;   // the body's centre height
    auto toGrid = [&](CV b) { return CV{fx + b.x, b.y, fz + b.z}; };       // bird: x across, y nose->tail, z up

    VoxModel m;
    m.sx = SX, m.sy = SY, m.sz = SZ;
    m.m.assign(size_t(SX) * SY * SZ, 0);
    int np = 0;
    auto add = [&](int r, int g, int b) {
        m.pal[size_t(np)] = {uint8_t(r), uint8_t(g), uint8_t(b), 255};
        return uint8_t(++np);
    };
    const uint8_t brown0 = add(74, 50, 34), brown1 = add(62, 42, 28), brown2 = add(88, 60, 40);
    const uint8_t white0 = add(242, 240, 234), white1 = add(228, 226, 220), yellow = add(234, 186, 44);
    const uint8_t eyeC = add(10, 9, 9), tip = add(40, 28, 20);   // black eyes (user 2026-09-30)
    auto put = [&](CV b, uint8_t c, bool over) {
        const CV g = toGrid(b);
        const int x = int(std::floor(g.x / vox)), y = int(std::floor(g.y / vox)), z = int(std::floor(g.z / vox));
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return;
        uint8_t &v = m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY];
        if (over || !v) v = c;
    };
    // -- the body, head and tail, sampled
    const CV bodyC{0.0f, 0.42f, 0.0f}, headC{0.0f, 0.15f, 0.03f};
    const CV tailC{0.0f, 0.76f, -0.01f};
    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const CV g{(float(x) + 0.5f) * vox, (float(y) + 0.5f) * vox, (float(z) + 0.5f) * vox};
                const CV p{g.x - fx, g.y, g.z - fz};
                if (std::fabs(p.x) > 0.25f) continue;   // the wings are drawn below
                const float dB = sdEllipsoid(p, bodyC, CV{0.11f, 0.27f, 0.10f});
                const float dH = clen(p - headC) - 0.078f;
                const float dT = sdEllipsoid(p, tailC, CV{0.13f, 0.15f, 0.03f});
                const float dBill = sdCapsule(p, CV{0.0f, 0.085f, 0.02f}, CV{0.0f, 0.03f, 0.0f}, 0.032f, 0.014f);
                float d = smin(dB, dH, 0.05f);
                d = std::min(d, dT);
                d = std::min(d, dBill);
                if (d > 0.0f) continue;
                const float h = chash(x, y, z, 0xEA61u);
                uint8_t c = h < 0.4f ? brown0 : h < 0.8f ? brown1 : brown2;
                if (dBill <= std::min(dB, std::min(dH, dT))) c = yellow;
                else if (dH < dB || p.y < 0.24f) c = h < 0.6f ? white0 : white1;   // the white head and neck
                else if (dT < dB) c = h < 0.6f ? white0 : white1;                  // the white tail
                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = c;
            }
    // -- the hooked tip of the bill, the eyes, the yellow feet tucked under the tail
    put(CV{0.0f, 0.060f, -0.020f}, yellow, true);   // the hook, under the bill's end (at 0.028 it floated a cell in front)
    for (int s = -1; s <= 1; s += 2) {
        put(CV{float(s) * 0.072f, 0.13f, 0.045f}, eyeC, true);
        put(CV{float(s) * 0.045f, 0.62f, -0.08f}, yellow, false);
    }
    // -- THE WINGS: a plate from the shoulder, broad at the root and narrowing,
    //    swept back a little, beaten about the body's axis; five fingers at the
    //    tip, spread and curled up.
    //
    //    SAMPLED AT THE VOXEL CENTRES AS A SOLID, NOT DRAWN POINT BY POINT. The
    //    wing was a lattice of points put into cells, one voxel thick: as the
    //    angle changed frame to frame a different staircase of cells lit, holes
    //    opened and closed in it, and from the ground at sixty metres a one-voxel
    //    sheet shimmers under the denoiser. Now each wing is a plate TWO voxels
    //    thick (a 0.06 m half-thickness at 5 cm voxels), and every cell whose
    //    centre is inside it is set -- the same plate at every angle, never a
    //    hole in it. Its colour is sampled the same way, so the pattern holds
    //    still on the wing as it beats instead of crawling.
    struct WingF { CV root, span, chordAx, nrm; };
    WingF wf[2];
    const float L = 0.92f, halfT = 0.06f;
    for (int s = 0; s < 2; ++s) {
        const float sx = s ? 1.0f : -1.0f;
        wf[s].root = CV{sx * 0.09f, 0.36f, 0.03f};
        wf[s].span = cnorm(CV{sx * std::cos(flap), 0.0f, std::sin(flap)});
        wf[s].chordAx = CV{0.0f, 1.0f, 0.0f};
        wf[s].nrm = cnorm(ccross(wf[s].span, wf[s].chordAx));
    }
    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                uint8_t &cell = m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY];
                if (cell) continue;
                const CV p{(float(x) + 0.5f) * vox - fx, (float(y) + 0.5f) * vox, (float(z) + 0.5f) * vox - fz};
                for (int s = 0; s < 2; ++s) {
                    const WingF &w = wf[s];
                    const CV r = p - w.root;
                    const float u = cdot(r, w.span);
                    if (u < -0.02f || u > L + 0.18f) continue;
                    const float t = std::fabs(cdot(r, w.nrm));
                    const float un = std::clamp(u / L, 0.0f, 1.0f);
                    const float v = cdot(r, w.chordAx) - 0.08f * un;   // swept back toward the tip
                    if (u <= L) {
                        const float chord = 0.34f * (1.0f - un) + 0.24f * un;
                        if (t > halfT || std::fabs(v) > 0.5f * chord) continue;
                        // the trailing edge a shade darker; mottled, fixed to the WING
                        const float h = chash(int(u * 25.0f), int((v + 0.3f) * 25.0f), s, 0xEA62u);
                        cell = v > 0.30f * chord ? brown1 : (h < 0.5f ? brown0 : brown2);
                    } else {
                        // THE FINGERS: five primaries splayed across the tip, curling up
                        const float du = u - L;
                        for (int k = 0; k < 5; ++k) {
                            const float fv = -0.12f + 0.06f * float(k) + 0.15f * du * (float(k) - 2.0f) / 2.0f;
                            const float curl = (0.10f + 0.03f * float(k)) * du;
                            if (std::fabs(v - fv) < 0.030f && std::fabs(cdot(r, w.nrm) - curl) < halfT) {
                                cell = tip;
                                break;
                            }
                        }
                    }
                    if (cell) break;
                }
            }
    return m;
}
#endif
// ---------------------------------------------------------------------------
// THE COMMON RAVEN (user 2026-10-30: "crreate me raven in game in the canyons") -- the Grand Canyon's own black bird,
// soaring the walls in pairs and tumbling on the updrafts. Wikipedia / Sibley: 56-69 cm long, a 1.0-1.5 m wingspan, glossy
// black all over with a blue-purple sheen, a heavy black bill, a shaggy throat, and -- its mark against a crow in the air
// -- a WEDGE-SHAPED tail, longest in the middle. Built as the eagle is (eagleFrame, above): its own metres (a 1.3 m span)
// at 5 cm a voxel, so drawn at the game's 10 cm at twice life with the rest; the same sixteen-frame beat, frame 0 the
// soar; wings sampled as solid plates two voxels thick, five fingered primaries at the tips (a raven's are as splayed).
// ---------------------------------------------------------------------------
#if V2_GEN_DECL_ONLY
VoxModel ravenFrame(int f);   // defined in platform/gen.cpp -- see core/gensplit.h
#else
V2_GEN_INLINE VoxModel ravenFrame(int f) {
    const float flap = eagleFlapOf(f);
    constexpr float vox = 0.05f;
    const float half = 0.74f, lenY = 0.80f, H = 1.30f;
    const int SX = int(2.0f * half / vox + 0.5f), SY = int(lenY / vox + 0.5f), SZ = int(H / vox + 0.5f);
    const float fx = 0.5f * float(SX) * vox, fz = 0.5f * float(SZ) * vox;
    auto toGrid = [&](CV b) { return CV{fx + b.x, b.y, fz + b.z}; };   // bird: x across, y nose->tail, z up

    VoxModel m;
    m.sx = SX, m.sy = SY, m.sz = SZ;
    m.m.assign(size_t(SX) * SY * SZ, 0);
    int np = 0;
    auto add = [&](int r, int g, int b) {
        m.pal[size_t(np)] = {uint8_t(r), uint8_t(g), uint8_t(b), 255};
        return uint8_t(++np);
    };
    // glossy black: three blacks, one with the blue-purple sheen; the bill a duller black; the eye black (all life's eyes)
    const uint8_t black0 = add(16, 16, 20), black1 = add(24, 22, 32), black2 = add(10, 10, 13), sheen = add(34, 36, 58);
    const uint8_t billC = add(22, 21, 22), eyeC = add(6, 6, 6), tip = add(12, 12, 15);
    auto put = [&](CV b, uint8_t c, bool over) {
        const CV g = toGrid(b);
        const int x = int(std::floor(g.x / vox)), y = int(std::floor(g.y / vox)), z = int(std::floor(g.z / vox));
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return;
        uint8_t &v = m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY];
        if (over || !v) v = c;
    };
    // -- the body, the head with its shaggy throat, the heavy bill, the wedge tail
    const CV bodyC{0.0f, 0.30f, 0.0f}, headC{0.0f, 0.11f, 0.025f}, throatC{0.0f, 0.15f, -0.025f};
    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                const CV g{(float(x) + 0.5f) * vox, (float(y) + 0.5f) * vox, (float(z) + 0.5f) * vox};
                const CV p{g.x - fx, g.y, g.z - fz};
                if (std::fabs(p.x) > 0.16f) continue;   // the wings are drawn below
                const float dB = sdEllipsoid(p, bodyC, CV{0.075f, 0.20f, 0.07f});
                const float dH = clen(p - headC) - 0.058f;
                const float dThroat = sdEllipsoid(p, throatC, CV{0.045f, 0.05f, 0.04f});   // the shaggy hackles
                // the heavy bill: thick at the base, deep, a little down-curved at the end
                const float dBill = sdCapsule(p, CV{0.0f, 0.075f, 0.024f}, CV{0.0f, 0.005f, 0.012f}, 0.026f, 0.010f);
                // the WEDGE: a flat tail from the body's end, widening to ~0.11 m and then drawn to a point at its tip
                float dT = 1e9f;
                if (p.y > 0.44f && p.y < 0.72f) {
                    const float t = (p.y - 0.44f) / 0.28f;
                    const float w = 0.11f * std::min(1.0f, t / 0.35f) * (1.0f - std::max(0.0f, (t - 0.55f) / 0.45f) * 0.85f);
                    dT = std::max(std::fabs(p.x) - w, std::fabs(p.z + 0.01f) - 0.022f);
                }
                float d = smin(dB, dH, 0.04f);
                d = std::min(d, smin(dThroat, dH, 0.02f));
                d = std::min(d, dT);
                d = std::min(d, dBill);
                if (d > 0.0f) continue;
                const float h = chash(x, y, z, 0x2A7Eu);
                uint8_t c = h < 0.35f ? black0 : h < 0.65f ? black1 : h < 0.9f ? black2 : sheen;
                if (dBill <= std::min(dB, std::min(dH, dT))) c = billC;
                m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY] = c;
            }
    // -- the eyes, either side of the head (black on black, as a raven's are), the dark feet tucked under the tail
    for (int s = -1; s <= 1; s += 2) {
        put(CV{float(s) * 0.052f, 0.095f, 0.04f}, eyeC, true);
        put(CV{float(s) * 0.03f, 0.47f, -0.06f}, billC, false);
    }
    // -- THE WINGS: as the eagle's, smaller and a touch narrower -- the shoulder, a broad plate swept back a little,
    //    five fingers at the tip; the sheen along the coverts near the body
    struct WingF { CV root, span, chordAx, nrm; };
    WingF wf[2];
    const float L = 0.56f, halfT = 0.05f;
    for (int s = 0; s < 2; ++s) {
        const float sx = s ? 1.0f : -1.0f;
        wf[s].root = CV{sx * 0.06f, 0.26f, 0.025f};
        wf[s].span = cnorm(CV{sx * std::cos(flap), 0.0f, std::sin(flap)});
        wf[s].chordAx = CV{0.0f, 1.0f, 0.0f};
        wf[s].nrm = cnorm(ccross(wf[s].span, wf[s].chordAx));
    }
    for (int z = 0; z < SZ; ++z)
        for (int y = 0; y < SY; ++y)
            for (int x = 0; x < SX; ++x) {
                uint8_t &cell = m.m[size_t(x) + size_t(y) * SX + size_t(z) * SX * SY];
                if (cell) continue;
                const CV p{(float(x) + 0.5f) * vox - fx, (float(y) + 0.5f) * vox, (float(z) + 0.5f) * vox - fz};
                for (int s = 0; s < 2; ++s) {
                    const WingF &w = wf[s];
                    const CV r = p - w.root;
                    const float u = cdot(r, w.span);
                    if (u < -0.02f || u > L + 0.13f) continue;
                    const float t = std::fabs(cdot(r, w.nrm));
                    const float un = std::clamp(u / L, 0.0f, 1.0f);
                    const float v = cdot(r, w.chordAx) - 0.06f * un;   // swept back toward the tip
                    if (u <= L) {
                        const float chord = 0.24f * (1.0f - un) + 0.16f * un;
                        if (t > halfT || std::fabs(v) > 0.5f * chord) continue;
                        const float h = chash(int(u * 25.0f), int((v + 0.3f) * 25.0f), s, 0x2A7Fu);
                        cell = (un < 0.35f && v < 0.0f && h < 0.45f) ? sheen : v > 0.30f * chord ? black2 : (h < 0.5f ? black0 : black1);
                    } else {
                        // THE FINGERS: five primaries splayed across the tip, curling up a little
                        const float du = u - L;
                        for (int k = 0; k < 5; ++k) {
                            const float fv = -0.08f + 0.04f * float(k) + 0.12f * du * (float(k) - 2.0f) / 2.0f;
                            const float curl = (0.08f + 0.02f * float(k)) * du;
                            if (std::fabs(v - fv) < 0.025f && std::fabs(cdot(r, w.nrm) - curl) < halfT) {
                                cell = tip;
                                break;
                            }
                        }
                    }
                    if (cell) break;
                }
            }
    return m;
}
#endif

inline constexpr int kGridYaws = 4;
inline float snapGrid(float v) {
    const float g = voxelM();
    return std::round(v / g) * g;
}

}  // namespace songgen
}  // namespace v2
