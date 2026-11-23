// ---------------------------------------------------------------------------
// voxelworld.h -- the world as 10 cm voxels, meshed into faces for the RT cores.
//
// The terrain is quantised to the same 10 cm grid the pine models are authored
// on, so a trunk sits in ground made of the lattice the trunk is made of. A
// smooth landscape under a voxel tree reads as two different games.
//
// WHY FACES AND NOT BOXES: a voxel column stack could go into the acceleration
// structure as one procedural AABB per column, which is far less memory. It
// would also be far slower. Procedural primitives are intersected by a shader
// the SM runs, and under inline ray tracing that shader is a loop the caller
// has to run itself, which is worse again. Triangles are intersected by the RT
// cores in fixed function. On a 4070 that is most of an order of magnitude on a
// scene traced tens of millions of times a frame. So
// the surface is extracted as quads -- only faces with nothing in front of
// them. Interior voxels never become geometry at all, which is what keeps a
// 1.5-million-column patch tractable.
//
// THE FACE DIRECTION IS STORED, NOT RECONSTRUCTED, and under DXR that decision
// pays for itself twice over. The Embree engine had a geometric normal handed
// to it per hit and never stored one; OptiX could do the same, but only on a
// structure built with random vertex access, which costs memory on every
// acceleration structure in the scene to recompute a cross product for a face
// that was axis-aligned when it was emitted and is axis-aligned still.
//
// Inline ray tracing sharpens the argument. A RayQuery hands back an instance
// id, a primitive index and the barycentrics, and NOTHING ELSE -- there is no
// vertex data to ask for at all without going back to the index and vertex
// buffers by hand. Storing the direction the face was emitted in costs one byte
// per triangle, makes the normal exact by construction, and means the shader
// never reads a position or an index: the vertex buffers exist purely to build
// the acceleration structure and are never bound to anything afterwards.
//
// It is packed with the material into a single uint16 so the hit path touches
// one array, not two.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>   // meshAsset's eight-byte empty-space skip
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <atomic>
#include <climits>
#include <filesystem>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <functional>   // VoxelTerrain::groundTopVox

#include "core/noise.h"
#include "core/vecmath.h"
#include "voxel/vox.h"
#include "world/sparsegrid.h"   // a level's voxels -- meshSparseBlock

namespace v2 {

struct Solid;   // (player/collide.h -- VoxelTerrain::bodyFloorSolids hands them by pointer)

// THE COVER CACHE'S CODE KEY, set by the app before the terrain loads -- a hash
// of the cover's source (core/srcstamp.h) when it can vouch that the running
// exe was built from it, empty otherwise, and then loadCover falls back to the
// build stamp. Held here rather than computed here because srcstamp needs
// Falcor and this header must stay GPU-free for the g++ harnesses.
inline std::string &coverCodeStamp() {
    static std::string s;
    return s;
}

// The edge of a voxel, in metres. This is the number the pine assets are
// authored against -- they come out 22.5 m tall at this scale -- and every
// other length in the world follows from it.
constexpr float VOXEL_M = 0.1f;

// ---------------------------------------------------------------------------
// Materials
// ---------------------------------------------------------------------------
namespace mat {
constexpr uint8_t AIR = 0;
constexpr uint8_t ROCK = 1;
constexpr uint8_t DIRT = 2;
constexpr uint8_t MOSS = 3;
constexpr uint8_t SAND = 4;
constexpr uint8_t SILT = 5;
// THE FLOOR OF THE WORLD. Below the stone, and the last thing there is: a
// tool that reaches this finds something it cannot get through. Slot 6 was
// NEEDLE_LITTER before that became a ramp of its own below, so this is a reuse
// of a free number rather than a new one.
constexpr uint8_t BEDROCK = 6;

// GROUND COLOURS BORROWED FROM THE TREES.
//
// A single flat green for grass and a single flat brown for soil is what made
// the floor read as a painted plane under a detailed canopy: the eye finds the
// repeat instantly when a whole hillside is one value. These slots are filled
// AFTER the pines load, from the greens and browns the models actually use, so
// the ground is made of the same palette as the things standing in it -- which
// is the cheapest possible way to make a scene look like it belongs together.
// THREE RAMPS, and the mesher only ever names the bottom of one.
//
// Which SHADE a voxel takes is chosen on the device, from a hash of the voxel
// itself -- see groundShade() in Trace.cs.slang. That is why the counts live
// here and in Shared.slang both, and why the terrain no longer carries a field
// for picking between them.
constexpr uint8_t GRASS_0 = 7;
// SIX greens, sampled across the pines' own foliage entries, so the number is
// how much of the trees' range the floor gets to show.
constexpr uint8_t GRASS_COUNT = 6;   // 7..12
constexpr uint8_t SOIL_0 = 13;
// Shades of ONE brown -- see deriveGroundFromTrees.
constexpr uint8_t SOIL_COUNT = 4;    // 13..16
// The dropped-needle floor a conifer stand builds: the same brown again, at the
// dark end of it, so the canopy still browns the ground beneath it.
constexpr uint8_t LITTER_0 = 17;
constexpr uint8_t LITTER_COUNT = 3;  // 17..19
// THE STONE RAMP -- the terrain's rock, wearing the BOULDERS' OWN COLOURS.
//
// mat::ROCK is a single flat grey, and a single grey is what dug stone used
// to look like: a slab, beside twenty-seven boulder models carrying half a
// dozen real stone tones each. These six entries are filled AT LOAD from the
// rock models' own palettes (see Palette::setStoneBand), so the ground you
// dig into is made of the same stone as the rocks lying on top of it.
//
// THE HOST STILL STORES ONE ID. The mesher writes mat::ROCK and nothing else,
// which is what keeps a hillside merging into long runs; the device spreads
// that one id over this ramp per voxel, exactly as it already does for grass
// and soil. See groundShade().
constexpr uint8_t STONE_0 = 20;
constexpr uint8_t STONE_COUNT = 6;   // 20..25
// WATER, AND IT IS A VOXEL LIKE ANYTHING ELSE.
//
// Not an instance kind, not a surface anybody draws, not a second BLAS -- a
// material id written into the terrain like rock or sand. v1 does the same
// thing (its WATER_T/WATER_B are palette ids) and so does the DXR engine next
// door in v4.
//
// THIS IS ALSO WHAT MAKES THE OLD COMPACTION BUG IMPOSSIBLE RATHER THAN FIXED.
// An earlier attempt gave every chunk its own waterBlas, and recordChunkBuild
// queues a compaction under a chunk key whose drain has exactly ONE
// destination -- so two builds under one key meant the lake's flat quad
// overwrote the chunk's GROUND a frame or two after adoption. A material needs
// no second structure, so there is nothing left to collide. If anything ever
// reintroduces a per-chunk water BLAS, PendingCompact needs a bool water
// threaded through recordChunkBuild and branched in the drain.
//
// KIND_WATER in Shared.slang is left alone. It is an INSTANCE kind, its value
// is written into instance data host-side, and renumbering it shifts KIND_TREE
// and everything after it -- silently, into trees shaded as tools.
constexpr uint8_t WATER = 26;

// THE CHURNED BAND WHERE WATER MEETS LAND -- v1's shoreSurf, which is the most
// distinctive thing its lakes have and v2 had nothing of.
//
// ITS OWN MATERIAL RATHER THAN A SHADER TEST, because v2 cannot ask the GPU
// what is next door. v1 probes the voxel grid from the shader (voxAt at +-2 and
// +-4) and v2 has no grid on the device -- the water is triangles by then. So
// the decision is made where the knowledge is, on the host, and travels as a
// material id on the quad.
constexpr uint8_t FOAM = 27;
// THE SAND RAMP -- and it is the same fix the stone ramp above was.
//
// Sand was the ONLY ground material with no shade family. Grass has six, soil
// four, litter three, rock six; sand had one flat value, so a beach rendered
// as an unbroken plane of a single colour. That is exactly the failure the
// STONE_0 comment describes ("a single grey is what dug stone used to look
// like: a slab"), and on a beach it is worse, because bankShaped deliberately
// flattens the shore -- so the plane is not just uniform, it is metres wide
// and dead level, and it catches the sun square on.
//
// THAT IS WHAT "THE WHITE BANK" WAS. Not foam (that is off), and not the
// palette (mat::SAND is v1's own sRGB 203,183,145 and measures 207,187,151 in
// frame). It was a flat white-ish plane with one-voxel tan risers striping it,
// which reads as painted board rather than as sand.
//
// FOUR SHADES, AND THEIR MEAN IS EXACTLY mat::SAND, so nothing about the
// beach's overall colour moves -- only its uniformity. The blue channel swings
// wider than red and green because that is how sand actually varies: the
// darker grains are the damp ones and damp sand loses blue fastest, so the
// ramp runs warm-dark to cool-pale rather than just dim to bright.
//
// ONE ID ON THE HOST, exactly as with ROCK. The mesher writes mat::SAND for
// the whole beach so its faces still merge into long runs, and the device
// spreads that one id over these four per voxel -- see groundShade().
constexpr uint8_t SAND_0 = 28;
constexpr uint8_t SAND_COUNT = 4;  // 28..31
// THE BIRCH'S OWN GRASS. Six more greens, read off the BIRCH models the way
// GRASS_0 is read off the pines -- see deriveGroundFromTrees.
//
// A SECOND RAMP RATHER THAN A WIDER ONE, and the reason is that the two woods
// are different colours. GRASS_0 used to be filled from every foliage entry
// that loaded, pines and birches together, so the blades in both woods were a
// blend of the two and matched neither. Splitting them is the only way a birch
// meadow can be the birches' green and a pine floor the pines'.
constexpr uint8_t BGRASS_0 = 32;
constexpr uint8_t BGRASS_COUNT = 6;  // 32..37

// -- ...AND HOW MUCH OF IT THE FLOOR UNDER THE OAKS IS ALLOWED -------------
//
// (user 2026-09-17: "I want you to make the terrain in the oak forest match
//  the same green as the grass strands.")
//
// THE FLOOR AND THE BLADES WERE ALREADY THE SAME RAMP AND STILL DID NOT
// MATCH, which is the whole of this constant. topMaterial lays mat::BGRASS_0
// under the oaks and bladeMaterial grows mat::BGRASS_0 out of it, so there was
// no colour to correct -- but the two read the ramp in completely different
// ways, and they landed on disjoint halves of it:
//
//   * a BLADE reads it as a GRADIENT along its own height, one shade per
//     STRAND_ROW_STEP up from the soil. Short grass is 3 to 6 voxels, so a
//     blade tops out at shade (6-1)/2 == 2 and NEVER reaches 3, 4 or 5.
//   * the FLOOR reads it as a SCATTER, hashVoxel % BGRASS_COUNT, so half its
//     area wore the three lightest greens -- greens no blade in the wood has
//     ever shown.
//
// MEASURED over the oak band, albedo luminance, before: floor 0.3048 against
// blade 0.2358 -- THE GROUND WAS 29% BRIGHTER THAN THE GRASS STANDING IN IT.
// That is the same failure the broadleaf floor value was introduced to fix one level
// up, and the same answer: the hue was never wrong, only the value.
//
// SO THE FLOOR SCATTERS OVER WHAT THE SWARD ACTUALLY REACHES, and that is not
// a fudge -- it is what the gradient already says. The ramp encodes a light
// field over height: a blade's base is buried in its own sward and sees no
// sky, its tip sees all of it. The floor BETWEEN the blades is at exactly the
// height of their bases, in exactly that shadow, so the bottom of the ramp is
// where it belongs. Reading the whole ramp there was lighting the ground as
// if it stood at the top of the grass.
//
// STILL A SCATTER, NOT A FLAT GREEN. Three shades rather than six is plenty
// to keep the floor off a painted plane -- sand does the job on four and rock
// on six over much flatter ground -- and collapsing it to one value is the
// mistake the note at the head of this file spends a paragraph on.
//
// DERIVED, NOT PICKED. See BLADE_RAMP_REACH below: raise grassMaxRows and the
// floor follows the grass up the ramp on its own.
constexpr uint8_t BGRASS_FLOOR_COUNT = 6;  // 32..37 -- the whole ramp now

// -- WHEAT: WHAT A TALL BLADE WEARS -----------------------------------------
//
// "can you make the tall grass have a more wheat color to them. maybe at the
// tips at the top its a brown, then a lighter brown to yellow/tan on the way
// back down." (user 2026-09-14), then, the same day: "actually make the base
// of the tall wheat grass, the same green as the grass green. then from there,
// go to wheat. a lighter color overal."
//
// IT ROOTS IN THE GREEN AND DRIES ON THE WAY UP, which is the whole shape:
// shade 0 IS the wood's own GRASS_0, byte for byte, so the foot of a tuft and
// the short blades standing around it are the same colour and the tuft grows
// OUT of the sward instead of being planted in it. From there it crosses to
// straw over four shades and spends the top half of the blade there.
//
// SO THERE ARE TWO RAMPS AFTER ALL, one per wood, and the first cut of this
// had one and argued for it: "a dried seed head is not foliage, so splitting
// it would be inventing a difference". That reasoning is sound about the DRY
// end and says nothing about the wet one -- and the base is now required to
// match a green that IS per-wood. A shared ramp would put the pines' green at
// the foot of every birch tuft, which is the exact mismatch GRASS/BGRASS was
// split to stop. The dry end still agrees between them; it is reached by
// blending toward one shared straw table.
//
// TEN SHADES, AND THE COUNT IS REACH RATHER THAN RESOLUTION. The device reads
// this ramp along the blade's height from the ground -- ABSOLUTE, not
// normalised per blade; see groundShade() -- at one shade per STRAND_ROW_STEP
// voxels. A tall blade is tallGrassMinRows..tallGrassMaxRows (15..20) voxels,
// so ten shades at a step of two is exactly the reach needed to grade the whole
// of one. Six, as the green ramps have, would be spent by voxel 12 and leave
// the top third of every tuft one flat colour.
//
// IT GETS LIGHTER ALL THE WAY UP, unlike the first cut, which ran tan down to a
// dark brown and was too heavy. Green is a dark albedo and straw is a bright
// one, so a blade drying out is a blade getting lighter -- and that agrees with
// the light field the green ramps already encode, where a base buried in its
// own sward sees no sky and a tip sees all of it. The two used to pull against
// each other; now they do not. The last two shades take the warm tan-brown of a
// seed head, which is a HUE turn rather than a fall in value.
//
// See fillWheatRamp, which is the one place any of this is arithmetic.
constexpr uint8_t WHEAT_0 = 38;
constexpr uint8_t WHEAT_COUNT = 10;  // 38..47, off the pines' green
// ------------------------------------------------------- THE GROUND'S COLOUR
// RECLAIMED FROM THE BIRCH. 48..57 is BWHEAT, the birch wood's wheat ramp, and
// the world is pine -- woodMix returns pure pine at every x, so nothing reaches
// those ten entries. They are the ground's colour now, filled from the aerial
// imagery's own pixels, because "the mountains are still grey" was true and the
// reason was that all bare ground was one flat mat::ROCK. Colorado's is not
// grey: the ramp this window produced is #887858, #a89868, #988868 -- tan and
// olive, which is what decomposed granite looks like.
//
// TEN ENTRIES AND NOT ONE MORE. The palette is 232 of 255 ([[v2-palette-is-full]]),
// so minting new entries risks the silent AIR failure; reusing dead ones costs
// nothing. If the birch wood is ever turned back on, these collide -- that is
// what --all-woods has to be checked against.
constexpr uint8_t BWHEAT_0 = 48;
constexpr uint8_t BWHEAT_COUNT = 10;  // 48..57, off the birches'
// -- TURNED EARTH, WHICH THE HOE MAKES AND NOTHING ELSE DOES --------------
//
// v1 MINTS THIS AT RUNTIME and says so at length: "the one palette id in the
// game minted at RUNTIME, so the sweeps that fill solidTab/digOnlyTab/SUP.CLASS
// beside the material tables cannot see it and it has to write its own" -- and
// then has to handle a FULL table by stealing the nearest existing shade, which
// silently re-describes whatever owned it for the rest of the session.
//
// None of that is necessary here. v2's fixed ids are a compile-time block below
// TREE_BASE with room in it, so tilled earth is simply one of them: authored
// with the rest of the ground, checked by the same static_asserts, and unable
// to collide with a model's colour by construction. The palette is at 227 of
// 255 and this is the 228th -- see the kit's own warning line.
constexpr uint8_t TILLED = 58;
// ...AND THE SEED ITSELF, WHICH SITS ON THE BED RATHER THAN BEING IT.
//
// (user 2026-09-14: "planting grass turns the tilled dirt to regular dirt. this
// is wrong. I should see 3 seeds in the form of 3 voxels on the tilled dirt".)
//
// THE FIRST CUT WROTE THIS OVER THE TILLED VOXEL, which is why it read as the
// bed un-tilling itself: a sown bed was a DIFFERENT BROWN where a tilled one
// had been, so the turned earth you had just made went away the moment you
// planted in it. Two browns a shade apart is not "there is seed here", it is
// "the thing you did came undone".
//
// A SEED GOES ON TOP. The till leaves the old surface voxel as AIR -- that is
// what lowering the column means -- so there is a free voxel directly over
// every tilled column, and three of them wearing this is three seeds lying on
// the bed. Nothing about the bed changes.
// -- THREE OF THEM, AND THEY ARE THE HELD MODEL'S OWN COLOURS ----------
//
// (user 2026-09-14: "have the seeds that are planted in the ground match the
// color voxels as the seeds in hand. they are different colors.")
//
// THE FIRST CUT INVENTED A COLOUR. It was pale straw -- a reasonable guess at
// what a seed looks like, and nothing to do with the art: seeds.vox is THREE
// VOXELS IN THREE BRIGHT GREENS, sRGB (171,255,76), (110,255,84) and
// (83,255,121). Holding one thing and planting another is exactly what was
// reported.
//
// THREE IDS RATHER THAN ONE, because the model has three colours and a planting
// puts down three voxels -- so each planted seed can be one of the model's own
// voxels rather than an average of them. The ramp idiom is the engine's own:
// see GRASS_0, SOIL_0, SAND_0, every one of which is a run of shades under one
// name with an isX() predicate over it.
constexpr uint8_t SEED_0 = 59;
constexpr uint8_t SEED_COUNT = 3;   // 59..61
// ------------------------------------------------------- THE GROUND'S COLOUR
// Ten entries of its own, filled from the aerial imagery's own pixels, because
// "the mountains are still grey" was true and the cause was that all bare
// ground was one flat mat::ROCK. Colorado's is not grey: the ramp a Cheesman
// window produces runs #383828 to #b8a878, dark olive to pale tan, which is
// what decomposed granite looks like.
//
// THESE ARE NEW SLOTS, NOT RECLAIMED ONES, and that cost a whole build to
// learn. The first attempt aliased them onto BWHEAT (48..57) on the reasoning
// that the birch wood is unreachable while the world is pine -- but isWheat()
// tests the RANGE, so every voxel painted with the ground ramp came back as
// wheat: breakable, blade-rendered, and indistinguishable from a wheat field.
// A dead range is not a free range while a predicate still claims it. Ten of
// the twenty-three spare entries is the honest price.
constexpr uint8_t GROUND_0 = 62;
constexpr uint8_t GROUND_COUNT = 10;   // 62..71
// ------------------------------------------------------------------- SNOW
// (user 2026-09-18: "I want you to add snow to the tall mountain peaks.")
//
// THREE SHADES, FOR THE REASON THE GROUND RAMP GIVES ABOVE. One value over a
// whole summit reads as a painted plane because the eye finds the repeat
// instantly, and snow is the worst case for that -- it is the brightest thing
// in the world and it covers the largest unbroken surfaces.
//
// NEW SLOTS, NOT RECLAIMED ONES, and the note over GROUND_0 is why: a dead
// range is not a free range while a predicate still claims it. Three of the
// thirteen entries that were still spare, taking the table from 242 to 245.
//
// THEY SIT BETWEEN THE GROUND RAMP AND TREE_BASE so the one invariant this
// file has about ids still holds -- everything the terrain paints is below
// TREE_BASE, which is where the model palette starts allocating. The
// static_asserts in world.h check both links of that chain.
constexpr uint8_t SNOW_0 = 72;
constexpr uint8_t SNOW_COUNT = 3;   // 72..74
// -- THE CHERRY WOOD'S ONE PINK, 2026-09-19 --------------------------------
//
// (user: "have the moss on the rocks in the cherry biome pink", "make all the
//  flowers in the cherry forest pink", "make the mushrooms in the cherry
//  forest pink. keep the white base of the mushroom the same".)
//
// ONE RAMP FOR ALL THREE ASKS, and that is a decision rather than a shortcut.
// Three separate pinks would be eighteen palette entries in a table that had
// ONE free (see [[v2-palette-is-full]]) -- but the argument for sharing is not
// only the budget. A biome reads as a place when its parts agree: the moss on
// a boulder, the petals in the grass and the cap of a mushroom are the same
// six shades here, the way the four blossom pinks are the same four in every
// crown overhead.
//
// SIX, dark to light, matching GRASS_COUNT exactly -- growMoss fills a run of
// that length and this is the run it fills in the cherry band, so the two
// cannot drift. Flowers and mushrooms map onto it BY LUMINANCE, the rule
// tools/cherry_from_oak.py uses on the crowns: a nearest-colour match collapses
// a ramp onto its darkest step and throws the shading away.
//
// NOT BLOSSOM. The crowns' four pinks are declared through Palette::addBlossom,
// which forces translucency and the foliage bit -- right for a leaf, wrong for
// a boulder's moss and for the cap of a mushroom you can chop.
constexpr uint8_t CPINK_0 = 75;
constexpr uint8_t CPINK_COUNT = 6;   // 75..80
// -- THE ARCTIC'S GLACIER ICE, 2026-09-26 -----------------------------------
//
// (user: "create a new biome called the arctic ... alot of water and glaciers
//  type of terrain".)
//
// SNOW IS NOT ICE, and the arctic needs both. SNOW_0..2 is the matte white
// the summits wear; a glacier where it steepens toward the sea, and every
// calving face, is old compressed ice -- blue, because a metre of it absorbs
// the red end, and smoother than snow, because it has been scoured. Painting
// those faces snow white is what makes a glacier read as a snowfield.
//
// THREE, for the reason the snow's own note gives: one value over a whole ice
// face is a painted plane. Deep, mid and pale, dithered per column.
//
// NEW SLOTS AFTER THE PINK, and the chain of static_asserts in world.h is
// extended by one link so TREE_BASE is still "everything the terrain paints
// is below this". Three of the palette's spare entries.
constexpr uint8_t ICE_0 = 81;
constexpr uint8_t ICE_COUNT = 3;   // 81..83
constexpr uint8_t TREE_BASE = 84;  // model palette entries are allocated from here up
constexpr uint8_t COUNT = 255;
}  // namespace mat

// Everything the BSDF asks a surface for, per material id. This struct is
// uploaded to the GPU verbatim, so it stays a POD of floats with no padding
// surprises: 4 floats, 16 bytes, one aligned load in the hit program.
struct MaterialLook {
    Vec3 albedo{0.4f, 0.4f, 0.4f};
    float roughness = 0.95f;
    float specular = 0.03f;
    float translucency = 0.0f;
    // See V6Material::alpha in Shared.slang. OPAQUE BY DEFAULT and every
    // material in the world leaves it alone -- Palette::setAlpha is the only
    // writer and the fly's wing is its only subject.
    float alpha = 1.0f;
    // See V6Material::ior. 0 is "an ordinary surface", which is everything but
    // the smoke; Palette::setDielectric is the only writer.
    float ior = 0.0f;
};

inline float srgbToLinearF(float c) {
    return c <= 0.04045f ? c / 12.92f : powf((c + 0.055f) / 1.055f, 2.4f);
}

// ---------------------------------------------------------------------------
// The material table
//
// Palette entries arrive per model and are deduplicated by colour, so nine pine
// variants that share their greens share their material slots too.
//
// FOLIAGE IS CLASSIFIED FROM THE COLOUR, not from a palette index range. The
// nine assets do not agree on where in the palette their needles live, and
// hardcoding a split would put bark roughness on needles for most of them.
// ---------------------------------------------------------------------------
// HOW FAR A SHARED ENTRY'S HUE MAY BE FROM THE ONE ASKED FOR, in degrees --
// see Palette::nearestModelColor, where the number is measured against the
// cobra's tans and the olives they were landing on.
// -- 10, AND 18 WAS STILL TOO WIDE ------------------------------------------
//
// (user 2026-09-20: "fix the color palete on the gecko" / "... on the scorpion
//  too".)
//
// 18 caught the cobra's tan landing on an olive (25.4 deg out) and let both of
// these through:
//
//   scorpion  (218, 95, 61) rust  -> (224, 78, 78) crimson   13.0 deg
//   gecko     (255,240,161) yellow-> (255,221,180) peach     17.5 deg
//
// and both are the SAME failure the cobra was: the channel relationship flips.
// A rust has b well under g; the crimson it landed on has g == b exactly. Ten
// degrees refuses both with room to spare and still keeps every match that was
// already right (the cobra's tans are 0.5 deg from theirs).
inline constexpr float kModelHueDeg = 10.0f;
// ...AND BELOW THIS MUCH SPREAD BETWEEN THE CHANNELS A COLOUR IS A GREY, whose
// hue angle is two quantisation steps of noise and must not be compared.
inline constexpr int kModelGreyDelta = 12;

class Palette {
  public:
    Palette() { buildGround(); }

    // `conifer` is whether the green-dominant rule below applies to this model
    // at all, and it is true for everything the WOOD is made of -- which is
    // everything that calls this, bar one.
    //
    // A BUTTERFLY'S WING IS NOT A NEEDLE, and the lime one is the reason this
    // argument exists. The rule reads a green as foliage and gives it a
    // needle's translucency and a needle's 1.7x lift, and both are wrong twice
    // over on a wing: the JS engine was told in as many words to stop making
    // these translucent ("in the pine forest the butterflys wings seem to be
    // transparent, revert that change, they should be solid", 2026-08-16), and
    // the lift is calibrated for an authored olive that is nearly black once
    // linearised -- applied to a saturated lime it puts the albedo past one,
    // which is a surface that returns more light than reaches it.
    // -----------------------------------------------------------------------
    // NEAR-IDENTICAL COLOURS SHARE AN ENTRY.
    //
    // THE TABLE IS 255 ENTRIES AND THAT IS A FORMAT LIMIT, NOT A BUDGET. A
    // material id is eight bits of the packed triangle word (material 0-7,
    // direction 8-10, strand 11-15) and that word is full, so the ceiling
    // cannot be raised without widening every triangle in the engine.
    //
    // MEASURED WHEN THE TOOLS DISAPPEARED: the models between them asked for
    // 372 colours. 255 were served and **117 were returned as AIR** -- and
    // because the held items are the LAST thing to register, what went missing
    // was every stone head in the game. Nothing said so; Palette::overflowed()
    // had counted it since the table was written and nothing ever called it.
    //
    // So the key is QUANTISED. Voxel art routinely carries five or six shades a
    // couple of units apart -- a bass alone brought eighteen -- and at this step
    // those collapse onto one entry. The step is small enough to be invisible:
    // the worst error is half of it, which is under two per cent of a channel
    // and well inside the tone curve's own rounding.
    //
    // THE FIRST COLOUR IN A BUCKET WINS AND ITS EXACT VALUE IS WHAT RENDERS --
    // the quantisation decides only whether two colours SHARE, never what is
    // drawn. So nothing shifts hue; some things merely stop being distinct.
    //
    // WHAT IT COSTS is ramp resolution. A model's own shading ramp can lose a
    // step where two of its shades fall in one bucket, which on a six-shade
    // trunk is a trunk with five. That is the trade against a stone axe head
    // that is not drawn at all.
    //
    // -- AND AT TEN IT WAS COSTING TOO MUCH (user 2026-09-13: "the axe doesnt
    // show the right pallette", and again "keep pursuing the stone tools
    // pallete errors") -------------------------------------------------------
    //
    // MEASURED ON THE THING THAT WAS COMPLAINED ABOUT. The stone axe's head is
    // a SEVEN STEP grey ramp -- 107, 113, 120, 127, 134, 140, 147 -- hand
    // painted to give nineteen voxels a shape. Quantised at 10 it comes back as
    // FIVE: 120 merges with 127 and 140 with 147, and two of the seven steps
    // the artist drew stop existing. That is a palette error in the exact sense
    // of the word, it was introduced by the fix for the overflow, and it is
    // what "not right" is.
    //
    //     step 10   7 greys -> 5 entries
    //     step  8   7 greys -> 6
    //     step  6   7 greys -> 7      <-- the whole ramp survives
    //
    // AND SIX DOES NOT FIT. Measured, not guessed: at 6 the world asks for more
    // than the table has and the start-up report reads
    //
    //     PALETTE FULL -- 61 colours could not be registered and render as AIR
    //
    // which is the disappearing-tools bug all over again, and worse. The step
    // stays at TEN for the world, and what changes instead is that the HELD
    // ITEMS stop going through it -- see `exact` below. Twenty-odd voxels in
    // front of the eye are the art anybody actually looks at, and there are few
    // enough of them to pay for in full.
    //
    // v1 SAYS THE SAME THING FROM THE OTHER SIDE. Its note on the view-model
    // light refuses to apply the world's per-voxel grain to a held item because
    // "it scrambles hand-authored .vox gradients (the axe handle steps by
    // ~5%)". A 5% step is six units of 255 -- under this step, and over the
    // exact one. Both engines end up protecting the same thing.
    static constexpr int kQuantStep = 10;

    // -- AND A COARSER GRID FOR THE THINGS THAT MOVE ----------------------
    //
    // "The newly imported life is missing voxels" (user 2026-09-14), which is
    // this table full and forModelColor handing back AIR -- measured at 255 of
    // 255 with 16 distinct colours refused across 109 calls, and what goes
    // without is whatever loaded last, which is the newest animal.
    //
    // MEASURED, PER GROUP, off the real art (the harness counts distinct keys
    // at a range of steps):
    //
    //                                 step10  step14  step18  step24
    //     world: trees, rocks, decor      91      87      76      66
    //     the flyer band, deduplicated   158     136     113      97
    //
    // ...against a budget of about 194: the table is 255, the terrain ramps
    // take the first 38, and the held kit reserves 23 EXACTLY (see `exact`).
    // 91 + 158 does not fit and never did -- the band has been one animal away
    // from this since the fish landed.
    //
    // -- AND SNAPPING TO A COARSER GRID IS THE WRONG WAY TO GET IT ---------
    //
    // The first fix rounded a band colour onto a 24-unit lattice before
    // registering it. It fit -- and it broke the skunk, which is the one animal
    // in the wood that is black and white. Rounding each channel INDEPENDENTLY
    // pulls a near-neutral apart, because r, g and b sit near different bucket
    // edges. MEASURED on the shipped art:
    //
    //     (  0,  0,  0) -> ( 12, 12, 12)   the black body, lifted to grey
    //     ( 44, 44, 48) -> ( 36, 36, 60)   a neutral dark, gone BLUE
    //     ( 50, 49, 43) -> ( 60, 60, 36)   a warm grey, gone OLIVE
    //     (234,238,246) -> (228,228,252)   a cool white, gone blue
    //
    // A hue cast on a neutral is far more visible than a loss of gradient, and
    // that is what "the skunk colours are broke, voxels are showing but colours
    // are wrong" was.
    //
    // WHAT WORKS IS MATCHING, NOT MOVING. If a colour is within kModelMatch of
    // one the table already holds, it gets that entry -- and if it is not, it
    // is minted EXACTLY as authored. Black stays black, because nothing near
    // black is in the table until the skunk puts it there. Same measurement,
    // same art, nearest-match at 16:
    //
    //     (  0,  0,  0) -> (  0,  0,  0)   exact
    //     ( 44, 44, 48) -> ( 47, 47, 47)   still neutral
    //     worst error 12.9/255 against the snap's 20.8, and 160 entries
    //     against its 177
    //
    // THIS IS v1'S palShare TOLERANCE, and v1's own warning comes with it: an
    // id is a MATERIAL. Over there a pink bird landed 5/255 from the cactus
    // flower, inherited cactusTab, and stung the player. Here the materials
    // that MEAN something are the terrain families -- grass, soil, litter,
    // stone, sand, water, foam -- and they are all below TREE_BASE, so the
    // search starts there and can never hand a model a shade the world
    // re-rolls per voxel in groundShade.
    static constexpr int kModelMatch = 16;

    // The nearest MODEL entry to this colour within `tol`, or 0 for none.
    // Euclidean in sRGB, which is what the art was authored in.
    // `avoidFoliage` keeps a creature's colour off an id that carries BEHAVIOUR.
    // v1 learned this the hard way and its note is the clearest statement of it:
    // a body stamped with a foliage id "stops colliding", one wearing a cactus
    // id stings. v2's foliage bit does the same two jobs -- it is the fell
    // collider's wood/leaf classifier and it turns on translucency -- so a
    // rabbit snapped onto a leaf would go see-through and read as crown to
    // World::fellTree. Scenery may land on scenery; life may not.
    // -- THE HUE, WHICH DISTANCE IS NOT ---------------------------------
    //
    // (user 2026-09-19: "the cobras color palete is wrong. fix it.")
    //
    // MEASURED. The cobra's body tans were landing on OLIVES:
    //
    //     authored (198,168,127) -> shared (179,179,131)
    //     authored (198,162,114) -> shared (179,179,108)
    //     authored (198,154, 94) -> shared (197,153, 94)   <- and this one is right
    //
    // 26 apart in sRGB, comfortably inside the desert species' tolerance of 44
    // -- and the wrong COLOUR: r == g is a yellow-olive and the cobra is a tan
    // snake. Seven of its twenty-one entries went that way and one did not,
    // so the body came out banded olive-and-tan.
    //
    // THE NOTE UNDER nearestCanopyColor ALREADY MAKES THIS ARGUMENT for leaves
    // -- "(180,180,108), 12 away and NOT GREEN ... the question is 'which leaf'
    // and not 'which colour'" -- and solved it with a range restricted to
    // canopies. The general search needed the same idea without a range to
    // restrict to, and the thing being preserved is HUE.
    //
    // HUE ANGLE, NOT CHROMATICITY. Normalised rgb puts that tan 0.050 from the
    // right answer and 0.054 from the wrong one, which no threshold separates.
    // The hue angles are 34.6 deg, 34.4 deg and 60.0 deg -- an eighteen degree
    // window keeps the tan and refuses the olive with room on both sides.
    //
    // GREYS ARE EXEMPT, because a grey has no hue to compare: below
    // kModelGreyDelta the angle is noise off a couple of quantisation steps,
    // and gating on it would stop a white sharing with an off-white.
    //
    // AND IT CAN ONLY EVER IMPROVE A MATCH, NEVER LOSE ONE. The unguarded
    // nearest is kept as a fallback, so an entry that has no hue-true
    // neighbour still shares exactly what it shares today. That matters more
    // than the hue does: returning 0 here mints a new entry, and this table
    // has none to give ([[v2-palette-is-full]]) -- a model that fails to mint
    // renders as AIR, which is invisible and silent.
    static float hueDeg(int r, int g, int b) {
        const int mx = maxi(r, maxi(g, b)), mn = mini(r, mini(g, b));
        const int d = mx - mn;
        if (d <= 0) return -1.0f;
        float h;
        if (mx == r) h = 60.0f * float(g - b) / float(d);
        else if (mx == g) h = 60.0f * (2.0f + float(b - r) / float(d));
        else h = 60.0f * (4.0f + float(r - g) / float(d));
        if (h < 0.0f) h += 360.0f;
        return h;
    }

    // greyOnGrey: a GREY colour may only become a grey entry (the F-16, 2026-11-14 "there are pallet issues on the jet":
    // its light greys took pinkish and lilac near-whites -- the hue test below runs only for a coloured source)
    uint8_t nearestModelColor(const std::array<uint8_t, 4> &c, int tol,
                              bool avoidFoliage = false, bool greyOnGrey = false) const {
        int best = tol * tol + 1, bestAny = tol * tol + 1;
        uint8_t hit = 0, hitAny = 0;
        const int cmx = maxi(int(c[0]), maxi(int(c[1]), int(c[2])));
        const int cmn = mini(int(c[0]), mini(int(c[1]), int(c[2])));
        const bool cGrey = cmx - cmn < kModelGreyDelta;
        const float cH = hueDeg(int(c[0]), int(c[1]), int(c[2]));
        for (int id = mat::TREE_BASE; id < int(next_); ++id) {
            if (avoidFoliage && foliage_[size_t(id)]) continue;
            if (noShare_[size_t(id)]) continue;   // a light's entry -- see setNoShare
            const Vec3 a = look_[size_t(id)].albedo;
            const int r = srgbByte(a.x), g = srgbByte(a.y), b = srgbByte(a.z);
            const int dr = r - int(c[0]), dg = g - int(c[1]), db = b - int(c[2]);
            const int d = dr * dr + dg * dg + db * db;
            if (d < bestAny) {
                bestAny = d;
                hitAny = uint8_t(id);
            }
            if (cGrey && greyOnGrey) {
                const int mx = maxi(r, maxi(g, b)), mn = mini(r, mini(g, b));
                if (mx - mn >= kModelGreyDelta) continue;   // (a grey wears no hue either)
            }
            if (!cGrey) {
                const int mx = maxi(r, maxi(g, b)), mn = mini(r, mini(g, b));
                if (mx - mn < kModelGreyDelta) continue;   // grey cannot wear a hue
                float dh = hueDeg(r, g, b) - cH;
                if (dh < 0.0f) dh = -dh;
                if (dh > 180.0f) dh = 360.0f - dh;
                if (dh > kModelHueDeg) continue;
            }
            if (d < best) {
                best = d;
                hit = uint8_t(id);
            }
        }
        // -- AND IF NOTHING IN THE TABLE HAS THIS HUE, SAY SO -------------
        //
        // This used to fall back to `hitAny` -- the nearest by distance,
        // whatever its hue -- on the reasoning that returning 0 mints, and a
        // model that fails to mint renders as AIR.
        //
        // IT CANNOT. forModelColor mints only while there is room, and once
        // the table is full it SNAPS to the nearest rather than handing back
        // AIR ("the wrong colour is a bug you can see, and a wrapped id is one
        // you cannot"). So 0 here means "no entry has this hue" and the two
        // outcomes are: mint the colour as authored, or snap to the nearest --
        // which is exactly what the fallback did, only now it happens after
        // minting has been tried instead of instead of it.
        //
        // That is the whole of the scorpion fix. There is no rust in this
        // table, so the fallback shared a crimson for ever; refusing lets the
        // rust be minted, and there was room for it.
        (void)hitAny;
        (void)bestAny;
        return hit;
    }

    // -----------------------------------------------------------------------
    // THE NEAREST CANOPY ENTRY, WHICH IS A DIFFERENT QUESTION FROM THE NEAREST
    // ENTRY -- and asking the general one instead is a real bug, found here.
    //
    // The tree fruit carries three to five voxels of stem and leaf, authored
    // (171,178,100), and it should wear the crown it hangs in. Asked of
    // nearestModelColor over the whole model range it came back with
    // (180,180,108), 12 away and NOT GREEN -- a straw shade off some other
    // model that simply happens to sit closer in RGB than any leaf does. The
    // nearest canopy green is 29 away, and 29 away is the right answer,
    // because the question is "which leaf" and not "which colour".
    //
    // This is what the browser engine means by `near(fj.pal[fj.nbody],
    // OAKLEAF)`: it hands the search a LIST of canopy ids rather than the
    // table. Here the list already exists -- foliage_ is set by forModelColor
    // as each entry is classified -- so the restriction is one test.
    //
    // Returns 0 if nothing has been classified as foliage yet, which is a real
    // state (no tree model loaded) and is why every caller has a fallback.
    // -----------------------------------------------------------------------
    uint8_t nearestFoliage(const std::array<uint8_t, 4> &c) const {
        int best = 1 << 30;
        uint8_t hit = 0;
        for (int id = mat::TREE_BASE; id < int(next_); ++id) {
            if (!foliage_[size_t(id)]) continue;
            // NOT A PETAL. Its one caller asks "which leaf should this stem
            // wear", and a fruit's stem is authored a green: the nearest entry
            // to it must be a crown green, not whichever pink happens to sit
            // closer in RGB -- which is the identical trap this function was
            // written for in the first place, one hue over.
            if (blossomId_[size_t(id)]) continue;
            const Vec3 a = look_[size_t(id)].albedo;
            const int dr = srgbByte(a.x) - int(c[0]);
            const int dg = srgbByte(a.y) - int(c[1]);
            const int db = srgbByte(a.z) - int(c[2]);
            const int d = dr * dr + dg * dg + db * db;
            if (d < best) {
                best = d;
                hit = uint8_t(id);
            }
        }
        return hit;
    }

    // The exact authored colours that are petals -- see addBlossom. A set
    // rather than a range because they are whatever the art carries, and a
    // handful, and asked once per DISTINCT colour per model rather than per
    // voxel.
    std::set<uint32_t> blossom_;
    // ...and the same answer per minted ENTRY, so a reader with an id in hand
    // does not have to go back to the colour. One byte per entry, beside
    // foliage_ and for the same reason.
    std::array<uint8_t, 256> blossomId_{};

    // The inverse of what forModelColor stores. One place, so a comparison
    // against an authored colour cannot drift from the conversion that made it.
    static int srgbByte(float linear) {
        const float s = (linear <= 0.0031308f) ? linear * 12.92f
                                               : 1.055f * powf(linear, 1.0f / 2.4f) - 0.055f;
        const int q = int(s * 255.0f + 0.5f);
        return q < 0 ? 0 : (q > 255 ? 255 : q);
    }

    // WHICH KEY SPACE AN ENTRY LIVES IN. An exact key is the colour itself and
    // a quantised one is the colour over kQuantStep, and the two ranges OVERLAP
    // numerically -- (18, 24, 20) exact is the same integer as (180, 240, 200)
    // quantised. One bit above both keeps them apart, so an exact request can
    // never be handed a bucket a rougher colour opened.
    static constexpr uint32_t kExactKeyBit = 0x1000000u;

    // `exact` -- DO NOT MERGE THIS COLOUR WITH ANYTHING. For the handful of
    // models that are held in front of the eye, where a shading ramp is the
    // whole of the art and losing a step of it is visible. Everything the WORLD
    // is made of still quantises: there are 372 colours out there and 255
    // places to put them.
    // `matchTol` -- IF IT IS NOT IN THE TABLE, IS SOMETHING CLOSE ENOUGH?
    // Zero for the world, which mints what it asks for; kModelMatch for the
    // flyer band, whose 158 distinct colours do not fit beside the world's 91.
    // See the note over kModelMatch for why this and not a coarser step.
    // -----------------------------------------------------------------------
    // THESE COLOURS ARE BLOSSOM, WHATEVER THEIR HUE.
    //
    // (user 2026-09-19: "create a cherry forest biome ... the trees leaves are
    //  pink instead of green".)
    //
    // THE CLASSIFIER BELOW IS `c[1] > c[0] && c[1] > c[2]` -- green-dominant is
    // foliage, anything else on a tree is wood -- and a pink petal is
    // red-dominant by definition. Left alone, the cherry crowns would have been
    // registered as BARK, and that is not a shading nicety:
    //
    //   * foliage carries the translucency that stops a backlit canopy reading
    //     as a black cut-out, and the waxy roughness with it;
    //   * Palette::isFoliage is what World::fellTree and makeLooseBody use to
    //     decide a felled tree's COLLIDER -- "a tree's collider is its wood" --
    //     and a crown counted as wood gives the fat cone that cannot lie down,
    //     which is a measured dead end (a tree gaining spin until it tumbled
    //     out of the world at 28 m/s).
    //
    // IT ALSO TAKES THEM OUT OF THE FOLD. A blossom is minted on an EXACT key
    // and never matched against an existing entry: four shades ARE the art on a
    // crown, and the table already holds pinks (the flowers, the steak) that a
    // 30-unit tolerance or even a 10-unit quantisation bucket would happily
    // collapse them onto -- silently, and wearing that other thing's material.
    //
    // Set once at load, before any model is read. See World::loadTrees.
    // -----------------------------------------------------------------------
    void addBlossom(uint8_t r, uint8_t g, uint8_t b) {
        blossom_.insert((uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b));
    }
    bool isBlossomColor(const std::array<uint8_t, 4> &c) const {
        return !blossom_.empty() &&
               blossom_.count((uint32_t(c[0]) << 16) | (uint32_t(c[1]) << 8) | uint32_t(c[2])) != 0;
    }

    // `avoidFoliage` is passed straight to the share search -- see
    // nearestModelColor. It costs nothing at the house tolerance and it is what
    // makes a LOOSER one safe: the further a colour is allowed to travel to
    // find a neighbour, the likelier that neighbour carries behaviour. v1's
    // pink bird landed 5/255 from the cactus flower, inherited cactusTab and
    // stung the player; here a foliage id is what the fell collider reads to
    // tell wood from leaves.
    // -- ...AND `refused` IS HOW A CALLER FINDS OUT IT DID NOT GET ONE -----
    //
    // (user 2026-09-20: "What if I want each object to be on its own 256
    //  palette?")
    //
    // Set true, if the caller passes one, exactly when the table is full and
    // this call takes the snap-to-nearest path below. The RETURN VALUE cannot
    // say that: the snap deliberately hands back a real id, because "the wrong
    // colour is a bug you can see and a wrapped id is one you cannot", and the
    // counters it bumps are totals for the start-up report rather than an
    // answer about THIS colour.
    //
    // What it is for: a model with a table of its own can take the colour the
    // wood had no room for and put it in its OWN 255 instead of wearing the
    // nearest thing the wood happens to own. See World::privateModelEntry.
    uint8_t forModelColor(const std::array<uint8_t, 4> &c, bool conifer = true,
                          bool exact = false, int matchTol = 0,
                          bool avoidFoliage = false, bool *refused = nullptr) {
        // A BLOSSOM IS ITS OWN COLOUR AND NOTHING ELSE'S -- see addBlossom.
        // Both halves of that are here: the exact key space, and no fold.
        if (isBlossomColor(c)) {
            exact = true;
            matchTol = 0;
        }
        const uint32_t qr = uint32_t(c[0] / kQuantStep), qg = uint32_t(c[1] / kQuantStep),
                       qb = uint32_t(c[2] / kQuantStep);
        // -- THE CACHE REMEMBERS THE QUESTION, NOT ONLY THE COLOUR --------
        //
        // (user 2026-09-19: "the cobras color palete is wrong.")
        //
        // THIS KEY WAS THE QUANTISED COLOUR AND NOTHING ELSE, and the answer
        // it caches depends on two more things the caller passes: how far the
        // match may travel, and whether foliage is allowed. So the FIRST model
        // to ask about a bucket decided it for every model after it.
        //
        // That is how the cobra's tans became olives. Its own tolerance and
        // the hue guard below never got a say -- an earlier model had already
        // claimed bucket (19,16,12) at ITS tolerance and cached the olive, and
        // every cobra voxel in that bucket took the cached answer straight out
        // of the map. Adding the hue guard changed nothing at all, which is
        // what pointed here.
        //
        // IT IS ALSO A CORRECTNESS BUG AND NOT ONLY A COSMETIC ONE. The note
        // over nearestModelColor says life may never land on an id that
        // carries behaviour -- "a rabbit snapped onto a leaf would go
        // see-through" -- and `avoidFoliage` is exactly that guard. Cached
        // without it, a creature could inherit a foliage entry some piece of
        // scenery had cached first, and the guard would never run.
        //
        // The tolerance is 0..255 and the flag is one bit; both go above the
        // 24 bits the quantised colour uses and below kExactKeyBit's own.
        const uint32_t ask = (uint32_t(matchTol > 0 ? (matchTol & 0xFF) : 0) << 25) |
                             (avoidFoliage ? 0x2000000u : 0u);
        const uint32_t key = exact ? (kExactKeyBit | (uint32_t(c[0]) << 16) |
                                      (uint32_t(c[1]) << 8) | uint32_t(c[2]))
                                   : (ask | (qr << 16) | (qg << 8) | qb);
        auto it = index_.find(key);
        if (it != index_.end()) return it->second;
        // NOT IN ITS OWN BUCKET, BUT NEAR SOMETHING. Cached under this key, so
        // the next voxel of the same colour costs a hash lookup rather than a
        // scan of the table.
        //
        // NOT NAMED `near`. windows.h still defines near and far as empty
        // macros from the segmented-memory era, so the declaration compiles as
        // `const uint8_t = ...` and the error names neither -- the FIFTH time
        // in this project. birds.h, app.h and lake.h all carry the same note.
        if (matchTol > 0) {
            const uint8_t shared = nearestModelColor(c, matchTol, avoidFoliage);
            if (shared) {
                index_[key] = shared;
                return shared;
            }
        }
        if (next_ >= mat::COUNT) {
            // THE ONLY PLACE THIS IS SET. Everything below is the fallback,
            // and a caller that can do better than a snap wants to know it is
            // about to get one. See the note over the signature.
            if (refused) *refused = true;
            ++overflow_;
            // ...AND HOW MANY DISTINCT COLOURS THAT REALLY IS, which is not the
            // same number and is the only one worth acting on.
            //
            // overflow_ counts failed CALLS. Once the table is full, a colour
            // that would have DEDUPED fails again on every lookup -- so a single
            // refused shade that fifty models happen to share reports as fifty,
            // and the total inflates nonlinearly with how many models ask rather
            // than with how much you cannot see. Measured here: reserving the
            // held kit early moved the shortfall off the bow and the count went
            // from 14 to 240, which reads like a catastrophe and is ONE colour
            // asked for by the whole flyer band.
            //
            // The keys are already the dedup identity, so a set of the refused
            // ones is the honest count. It is bounded by how many distinct
            // colours the world wanted and cannot grow without bound.
            overflowKeys_.insert(key);
            // -- SNAP TO THE NEAREST COLOUR, DO NOT HAND BACK AIR -----------
            //
            // v1's palNearest, and its note is the argument: "the wrong colour
            // is a bug you can see, and a wrapped id is one you cannot". v2's
            // version of the invisible bug is this line returning AIR -- the
            // voxel is not drawn at all, so a model that loads once the table
            // is full comes out with HOLES in it, silently, and what you cannot
            // see is whatever loaded last.
            //
            // Snapping costs a shade. It cannot cost a voxel, and it cannot
            // cost the thing that made "the newly imported life is missing
            // voxels" take a day to find.
            //
            // THE OVERFLOW COUNTERS ARE STILL KEPT. This is a fallback, not a
            // licence: the startup line and the stderr warning still report
            // exactly how many distinct colours could not be minted, so a table
            // that has actually run out still says so loudly.
            // ...REMEMBERED (the boot pass, 2026-10-14): a refused colour was scanned against the whole table on EVERY
            // call -- 58,000 calls for 1,379 colours, a pow per entry, ~1.3 s of the boot, and most of the answers
            // thrown away for a private entry. The table is full, so the answer cannot change unless an entry does
            // (snapVer_, bumped by every writer).
            if (snapCacheVer_ != snapVer_) snapCache_.clear(), snapCacheVer_ = snapVer_;
            const uint64_t sk = (uint64_t(key) << 1) | (conifer ? 1u : 0u);
            const auto sit = snapCache_.find(sk);
            const uint8_t snapped = sit != snapCache_.end() ? sit->second : (snapCache_[sk] = nearestModelColor(c, 1 << 15, /*avoidFoliage=*/!conifer));
            return snapped ? snapped : mat::AIR;
        }

        const uint8_t id = next_++;
        ++snapVer_;
        // -- WHAT THE ART ACTUALLY CARRIED ------------------------------
        //
        // Kept because the albedo stops being an answer to that question three
        // lines below: a needle is lifted 1.7x with a floor under its blue, so
        // srgbByte(albedo) on a foliage entry hands back a green that is in no
        // .vox file anywhere and that nothing would ever match against.
        //
        // The plate written by --palette-vox exists to be authored AGAINST --
        // a colour picked off it has to land in the same kQuantStep bucket as
        // the colour that minted the entry, or the pick is only a resemblance
        // -- and the authored value is the only one that can promise that.
        src_[id] = {c[0], c[1], c[2]};
        srcExact_[id] = exact ? 1u : 0u;
        MaterialLook &m = look_[id];
        m.albedo = Vec3(srgbToLinearF(float(c[0]) / 255.0f), srgbToLinearF(float(c[1]) / 255.0f),
                        srgbToLinearF(float(c[2]) / 255.0f));

        // Green-dominant is foliage; anything else on a conifer is wood -- or
        // a petal, which is neither and is said so explicitly. See addBlossom.
        const bool bloss = isBlossomColor(c);
        const bool foliage = bloss || (conifer && (c[1] > c[0] && c[1] > c[2]));
        // ...AND THE ANSWER IS KEPT, because the physics wants it too. A felled
        // tree's collider is built from the wood and not from the crown -- see
        // World::fellTree -- and the only place in the engine that knows a
        // green from a bark is right here, where the colour is still in hand.
        // Recovering it later from the MaterialLook would be inferring a fact
        // that was already known and thrown away.
        // ...BUT WOLF LICHEN IS BARK'S (user 2026-11-22, a red fir's chartreuse patches left hanging in the air as the tree
        // came down: "theres a certain tree that doesnt tilt correctly"): pinegen's kPgWolfLichen (178, 212, 44) is green-
        // dominant, so it was a LEAF -- and the fell holds leaves by leaf touching leaf from the stump's wood, so a strip
        // of lichen up the bole stood where the trunk had been. It grows ON the bark: the wood's class for the physics,
        // the fell and the blows; its look (the needles' lift, below) stays as it was
        const bool wolfLichen = c[0] == 178 && c[1] == 212 && c[2] == 44;
        foliage_[id] = (foliage && !wolfLichen) ? 1u : 0u;
        // ...AND WHETHER IT IS A PETAL, which is a narrower fact than foliage
        // and is needed by everything that reads the canopy to build something
        // ELSE out of it. See deriveGroundFromTrees.
        blossomId_[id] = bloss ? 1u : 0u;
        if (bloss) {
            // -- A PETAL IS A LEAF THAT IS ALREADY BRIGHT ------------------
            //
            // It wants the canopy SURFACE -- thin enough to pass light, waxy,
            // and counted as foliage everywhere else in the engine -- and none
            // of the lift below it. That lift and the blue floor exist because
            // an authored needle green is very dark once linearised and a
            // crown of it reads as a black mass; a blossom is the opposite
            // problem. Measured: (248,168,195) linearises to about (0.93,
            // 0.38, 0.54) and x1.7 puts red at 1.58 -- a surface that gains
            // energy on every bounce, which kAlbedoCeil exists because of.
            m.roughness = 0.50f;
            m.specular = 0.045f;
            m.translucency = 0.45f;
        } else if (foliage) {
            // Needles are waxy and thin enough to pass light. That translucency
            // is what stops a backlit canopy from reading as a black cut-out --
            // the single most common way a rendered conifer looks wrong.
            m.roughness = 0.50f;
            m.specular = 0.045f;
            m.translucency = 0.45f;
            // The authored olive is very dark once linearised, and a canopy of
            // it reads as a black mass under its own shadow. A gentle lift
            // toward the asset's own hue keeps the colour and finds the form.
            m.albedo = m.albedo * 1.7f + Vec3(0.012f, 0.020f, 0.006f);

            // A FLOOR UNDER THE BLUE, and it is the difference between a
            // shaded canopy and a black one.
            //
            // These greens arrive from a MagicaVoxel palette, and an artist
            // picking a green picks a SATURATED one: the nine pines carry
            // needles with blue between 0.006 and 0.021. A real conifer needle
            // reflects about 0.04 in blue -- vegetation is never that pure.
            //
            // On a sunlit needle it makes no difference worth seeing. On a
            // SHADED one it is most of the picture, because the only light
            // reaching the underside of a crown is skylight, and skylight is
            // half blue by irradiance -- measured here as (3.5, 5.1, 8.8) on a
            // flat patch, the blue channel being the largest of the three. A
            // needle reflecting 0.6% of it has nothing to give back, so the
            // whole underside of the wood went to a flat dark grey-green that
            // no exposure or tone curve could recover, because the light really
            // was being absorbed.
            //
            // With the floor, what a needle returns of SKYLIGHT rises by 5 to
            // 23% -- most for the darkest needles, which are the ones that were
            // black -- while what it returns of SUNLIGHT rises 2 to 9%. It
            // lifts the shadows and leaves the highlights, which is the shape
            // the problem has.
            m.albedo.z = maxf(m.albedo.z, 0.038f);
        } else {
            m.roughness = 0.88f;  // bark is coarse
            m.specular = 0.020f;
            m.translucency = 0.0f;
        }
        index_.emplace(key, id);
        return id;
    }

    // Where the pines stopped and the rocks began.
    //
    // deriveGroundFromTrees ran over the WHOLE palette, which by the time it is
    // called also holds twenty-six rocks and six flowers. Rock grey passes a
    // "warm and unsaturated" test comfortably -- 0.048 0.047 0.041 is warm by
    // the letter of it -- so stone was being sampled as soil, and the ground
    // came out in patches of brown and patches of grey. Recording the boundary
    // is what makes the function's name true.
    void markPinesLoaded() { pineEnd_ = next_; }

    // ...AND WHERE THE BIRCHES START INSIDE THAT RANGE. loadPines() loads both
    // species into one vector, so pineEnd_ alone cannot tell a needle from a
    // birch leaf -- it only separates the trees from the rocks. Called by the
    // loader as it reaches the first birch model.
    void markBirchStart() { birchStart_ = next_; }

    // FILL THE STONE RAMP FROM THE ROCK MODELS THEMSELVES.
    //
    // Given every colour the boulder .vox files actually use, this keeps the
    // stone-looking ones and spreads six of them across the range by
    // luminance -- darkest first, so the ramp reads as one material lit
    // differently rather than as six unrelated greys.
    //
    // GREEN IS DROPPED. The rocks are grown over with moss at load, and moss
    // in the middle of a freshly dug hole would be a strange thing to find.
    void setStoneBand(std::vector<std::array<uint8_t, 4>> cols) {
        ++snapVer_;   // (see forModelColor's snap cache)
        std::vector<std::array<uint8_t, 4>> keep;
        for (const auto &c : cols) {
            const int mx = maxi(int(c[0]), maxi(int(c[1]), int(c[2])));
            const int mn = mini(int(c[0]), mini(int(c[1]), int(c[2])));
            if (mx < 8) continue;                       // black, not a stone
            if (mx - mn > mx / 3) continue;             // too saturated: moss or a runic vein
            keep.push_back(c);
        }
        if (keep.size() < size_t(mat::STONE_COUNT)) return;   // leave the defaults
        std::sort(keep.begin(), keep.end(),
                  [](const std::array<uint8_t, 4> &a, const std::array<uint8_t, 4> &b) {
                      return (a[0] * 2 + a[1] * 5 + a[2]) < (b[0] * 2 + b[1] * 5 + b[2]);
                  });
        for (int k = 0; k < mat::STONE_COUNT; ++k) {
            const size_t idx = keep.size() * size_t(k) / size_t(mat::STONE_COUNT);
            const auto &c = keep[mini(idx, keep.size() - 1)];
            set(uint8_t(mat::STONE_0 + k), srgbToLinearF(float(c[0]) / 255.0f),
                srgbToLinearF(float(c[1]) / 255.0f), srgbToLinearF(float(c[2]) / 255.0f),
                0.88f);
        }
        stoneFromRocks_ = int(keep.size());
    }
    int stoneSampleCount() const { return stoneFromRocks_; }

    // THE GROUND BAND, straight from the imagery. Ten rgb triples, most common
    // bare ground first. Called before World::build -- a colour minted after it
    // renders flat 170-grey until the table is uploaded again, which is the
    // failure in [[v2-palette-uploads-and-the-level-table]].
    void setGroundBand(const uint8_t *rgb, int n) {
        ++snapVer_;   // (see forModelColor's snap cache)
        for (int k = 0; k < mat::GROUND_COUNT; ++k) {
            const int i = (n > 0) ? (k * n / mat::GROUND_COUNT) : 0;
            const uint8_t r = rgb[i * 3 + 0], g = rgb[i * 3 + 1], b = rgb[i * 3 + 2];
            set(uint8_t(mat::GROUND_0 + k), srgbToLinearF(float(r) / 255.0f),
                srgbToLinearF(float(g) / 255.0f), srgbToLinearF(float(b) / 255.0f),
                0.90f);
        }
    }

    const MaterialLook &operator[](uint8_t id) const { return look_[id]; }

    // -- WHAT ENTRY DID THAT COLOUR REALLY END UP ON? ------------------------
    //
    // WRITTEN BECAUSE AN ASSUMPTION ABOUT IT WAS WRONG, twice in one afternoon.
    // A caller that wants a material to itself -- the firefly's glow, the fly's
    // wing -- registers its colour with `exact` and then keeps the id. That id
    // is NOT necessarily the one the model wears: exact stores under a key of
    // its own (kExactKeyBit), while the model's own voxels come back through
    // the SNAP, and nearestModelColor takes the first strictly-nearest entry it
    // finds scanning upward. An earlier entry of the same colour therefore wins
    // -- the asset deck's pure white beat a pure-white wing registered after it,
    // and the wing's material sat in the table wearing nothing.
    //
    // The symptom was nothing at all: the render was pixel-for-pixel identical
    // with the wing alpha at 0 and at 1, which is exactly what an orphaned
    // material looks like.
    //
    // So ASK, rather than assume. This is the same resolution the snap does,
    // without registering anything, and `sharing` says how many OTHER entries
    // are close enough that the answer could have gone elsewhere -- which is the
    // number that decides whether a private material is really private.
    uint8_t resolveModelColor(const std::array<uint8_t, 4> &c, int tol, int *sharing = nullptr) const {
        if (sharing) *sharing = 0;
        uint8_t hit = nearestModelColor(c, tol);
        if (sharing && hit) {
            for (int id = mat::TREE_BASE; id < int(next_); ++id) {
                const Vec3 a = look_[size_t(id)].albedo;
                const int dr = srgbByte(a.x) - int(c[0]);
                const int dg = srgbByte(a.y) - int(c[1]);
                const int db = srgbByte(a.z) - int(c[2]);
                if (dr * dr + dg * dg + db * db <= tol * tol) ++(*sharing);
            }
        }
        return hit;
    }

    // -- THE ONE WAY A MATERIAL BECOMES SEE-THROUGH --------------------------
    //
    // A SETTER RATHER THAN A FIELD ON forModelColor, because being see-through
    // is a property of one entry and not of the colour that asked for it: the
    // caller has to REGISTER ITS COLOUR EXACTLY first (see kModelMatch), or the
    // snap hands it an entry the rest of the world is already wearing and half
    // the wood goes transparent. The firefly's emissive material is claimed the
    // same way and for the same reason.
    void setAlpha(uint8_t id, float a) {
        ++snapVer_;   // (see forModelColor's snap cache)
        if (!id) return;   // AIR
        look_[size_t(id)].alpha = a;
    }
    // ...AND THE WHOLE SURFACE, for the one entry that is a DIELECTRIC rather
    // than a see-through version of an ordinary one. See kHouseflyWingAlpha:
    // being glass is four numbers that have to move together, and setting only
    // the first is what made a fly's wing read as torn paper.
    //
    // The albedo is SCALED, not replaced: the hue is what the art authored and
    // the lightness is what a dielectric is allowed to have of its own.
    // -- THE OTHER WAY TO BE SEE-THROUGH, AND THE ONE THAT IS NOT NOISY ----
    //
    // setAlpha above is a STOCHASTIC pass-through; this is water's own path, a
    // delta lobe with refraction, and it is deterministic. See V6Material::ior
    // for the measurement and for why the smoke needed it.
    //
    // THE ENTRY HAS TO BE PRIVATE, exactly as setAlpha's does and for the same
    // reason: being a dielectric belongs to the ENTRY, so anything else wearing
    // it turns to glass too.
    void setDielectric(uint8_t id, float ior, float rough = 0.0f) {
        ++snapVer_;   // (see forModelColor's snap cache)
        if (!id) return;   // AIR
        look_[size_t(id)].ior = ior;
        look_[size_t(id)].roughness = rough;
    }

    void setGlass(uint8_t id, float a, float rough, float spec, float diffuse) {
        ++snapVer_;   // (see forModelColor's snap cache)
        if (!id) return;   // AIR
        MaterialLook &m = look_[size_t(id)];
        m.alpha = a;
        m.roughness = rough;
        m.specular = spec;
        m.albedo = m.albedo * diffuse;
    }
    // Is this material id a LEAF rather than wood? False for everything that
    // is not a model colour, which is the right answer for all of them: the
    // ground, the water and the stone are none of them foliage.
    bool isFoliage(uint8_t id) const { return foliage_[id] != 0u; }
    // -- THIS ID IS A LIGHT, AND NO MODEL MAY WEAR IT (2026-10-10, user: "the life has
    //    emmissive voxels located on them. red and orange. also saw white voxels") -------
    // The shader lights a hit by its material ID alone (Tracer::addEmitter: the spark, the
    // ember, the smoke, the firefly's glow). With the palette full, a model's colours were
    // snapped to the nearest entry -- or given PRIVATE ids from 251 down -- and both could
    // land on 227..230, so a deer's orange or a chick's white burned like an ember. Marked
    // here, every model colour goes round them.
    void setNoShare(uint8_t id) { if (id != 0) noShare_[id] = 1u, ++snapVer_; }
    bool noShare(uint8_t id) const { return noShare_[id] != 0u; }
    // The narrower fact, exposed for the same reason isFoliage is: a private
    // entry has to be placed at an id whose CLASSIFICATION already matches, or
    // a reader holding a bare id gets the wrong answer. See
    // World::privateModelEntry.
    bool isBlossom(uint8_t id) const { return blossomId_[id] != 0u; }
    // -- THE COLOUR THAT ASKED FOR THIS ENTRY, as against the one it renders.
    //
    // False for everything below mat::TREE_BASE and for anything unminted: the
    // terrain band is built from linear numbers in buildGround and derived from
    // the trees afterwards, so no .vox file authored it and there is nothing
    // honest to report. Read srgbByte(albedo) for those -- they are not lifted,
    // and they are not matchable either (nearestModelColor starts at TREE_BASE).
    bool authoredColor(uint8_t id, std::array<uint8_t, 3> *out) const {
        if (id < mat::TREE_BASE || id >= next_) return false;
        if (out) *out = src_[id];
        return true;
    }
    // Was it minted unquantised? That is the held kit and nothing else -- see
    // the `exact` argument of forModelColor.
    bool authoredExact(uint8_t id) const { return srcExact_[id] != 0u; }
    const std::vector<MaterialLook> &table() const { return look_; }
    int used() const { return next_; }

    // -----------------------------------------------------------------------
    // -- A SECOND TABLE, FOR A PLACE THE WOOD IS NEVER ON SCREEN WITH -------
    //
    // (user 2026-09-17: "can you make sure that the nuketown map is using a
    // different color palette from the real world one? They exist in seperate
    // levels so surely we can have multiple color paletes for multiple
    // worlds?")
    //
    // YES, AND IT IS THE ONLY REAL ANSWER TO A TABLE THAT KEEPS FILLING UP.
    // 255 is a FORMAT limit -- eight bits of the packed triangle word, see the
    // note over forModelColor -- so it cannot be raised. But it is 255 entries
    // PER TABLE, and the level is a separate place by construction: the wood is
    // not in the acceleration structure while you are there, so its trees, its
    // animals and its flowers cannot be on screen to disagree about what entry
    // 200 means. Two tables, swapped at the door, and the level stops competing
    // with the wood for colours it will never be seen beside.
    //
    // WHAT MUST STILL AGREE, and this is the whole of the danger: anything
    // drawn in BOTH places. That is the held kit (you carry it through the
    // door), the fixed mat:: band the level borrows -- BGRASS for the lawns,
    // ROCK for the flex -- and the wood's FLOWER models, whose voxels are
    // stamped into the level. The caller passes those in as `reserved` and this
    // allocator never touches them.
    //
    // TOP-DOWN, so the level's own colours land as far from the fixed band as
    // the table allows and a reserved range low down is never in the way.
    //
    // MERGING IS AGAINST THE LEVEL'S OWN ENTRIES ONLY. Two colours that would
    // have shared in the wood's table share here too; what does not happen any
    // more is a level colour being bent onto a TREE's green because the tree
    // got there first.
    void beginLevelTable(const std::vector<uint8_t> &reserved) {
        levelLook_ = look_;
        levelReserved_ = reserved;
        levelReserved_.resize(256, 0);
        levelIndex_.clear();
        // THE LAST REAL ENTRY, WHICH IS 254 AND NOT 255. The table is
        // mat::COUNT long and mat::COUNT IS 255, so the ids run 0..254 -- a
        // top-down allocator that starts at the count writes one past the end
        // on its very first colour. It did, and the symptom named nothing: the
        // heap corruption sat quiet through the whole of start-up and the
        // engine then died between the last line it prints and its first frame,
        // with no error on either stream and nothing in the log to say which of
        // the day's changes had done it.
        levelNext_ = int(levelLook_.size()) - 1;
        levelMinted_ = 0;
        levelOverflow_ = 0;
        // -- WHICH ENTRIES ARE ACTUALLY THE LEVEL'S -- and it is NOT "all of
        // them". levelLook_ starts as a COPY of the wood's table, so most of it
        // is the wood's colours frozen at this instant, and a frozen copy is
        // wrong for anything registered later that is drawn in BOTH places --
        // the held kit above all. World::uploadMaterials reads this mask and
        // takes the wood's LIVE entry wherever the level never minted one, so
        // the only thing that differs between the two tables is what the level
        // itself put there.
        levelOwn_.assign(256, 0);
        haveLevel_ = true;
    }

    // A LEVEL ENTRY'S LOOK SET BY HAND (World::buildLevelPalette's screen marker: dark glass, not its marker blue)
    void setLevelLook(uint8_t id, const Vec3 &albedo, float roughness, float specular) {
        MaterialLook &m = levelLook_[id];
        m.albedo = albedo;
        m.roughness = roughness;
        m.specular = specular;
    }
    uint8_t forLevelColor(const std::array<uint8_t, 4> &c) {
        if (!haveLevel_) return forModelColor(c, false);
        const uint32_t key = (uint32_t(c[0] / kQuantStep) << 16) |
                             (uint32_t(c[1] / kQuantStep) << 8) | uint32_t(c[2] / kQuantStep);
        auto it = levelIndex_.find(key);
        if (it != levelIndex_.end()) return it->second;
        while (levelNext_ > int(mat::TREE_BASE) && levelReserved_[size_t(levelNext_)]) --levelNext_;
        if (levelNext_ <= int(mat::TREE_BASE)) {
            ++levelOverflow_;
            return mat::AIR;
        }
        const uint8_t id = uint8_t(levelNext_--);
        MaterialLook &m = levelLook_[id];
        m = MaterialLook{};
        m.albedo = Vec3(srgbToLinearF(float(c[0]) / 255.0f), srgbToLinearF(float(c[1]) / 255.0f),
                        srgbToLinearF(float(c[2]) / 255.0f));
        // A LEVEL IS BUILT, NOT GROWN. There is no conifer rule here and there
        // should not be: the foliage branch in forModelColor exists to stop a
        // pine canopy reading as a black cut-out, and a green wall in a map is
        // a green wall. Bark's roughness for everything, which is what that
        // function gives anything that is not a needle.
        m.roughness = 0.88f;
        m.specular = 0.020f;
        m.translucency = 0.0f;
        levelIndex_.emplace(key, id);
        levelOwn_[id] = 1;
        ++levelMinted_;
        return id;
    }

    // Lend the level an entry it must NOT allocate for itself -- the bulb's
    // glass, which is the tracer's emitter test and has to be one known id.
    const std::vector<MaterialLook> &levelTable() const { return levelLook_; }
    bool hasLevelTable() const { return haveLevel_; }
    // Did the LEVEL mint this entry, as against inheriting it from the wood?
    // See beginLevelTable, and World::uploadMaterials, which is the only
    // caller and the reason this exists.
    bool levelOwns(uint8_t id) const {
        return haveLevel_ && id < levelOwn_.size() && levelOwn_[id] != 0;
    }
    int levelMinted() const { return levelMinted_; }
    int levelOverflowed() const { return levelOverflow_; }
    // How many entries the level could still take. Printed at start-up so the
    // day this one fills up is a number rather than a surprise, exactly as the
    // wood's own line is.
    int levelFree() const {
        int n = 0;
        for (int i = int(mat::TREE_BASE) + 1; i <= levelNext_; ++i)
            if (!levelReserved_[size_t(i)]) ++n;
        return n;
    }
    int overflowed() const { return overflow_; }
    // HOW MANY COLOURS YOU ACTUALLY CANNOT SEE, as against how many times the
    // table said no. Prefer this one in any report a human reads: overflowed()
    // is call count and inflates with the number of models that share a refused
    // shade. See the overflow branch in forModelColor.
    int overflowedColors() const { return int(overflowKeys_.size()); }
    // How many model entries have been handed out. Read by World::replaceHeldVox
    // to tell "this model brought a new colour" from "it brought the same ones
    // it did last time", which decides whether the GPU's copy of the table is
    // stale at all.
    int minted() const { return next_; }

    // -----------------------------------------------------------------------
    // Fill the ground slots from the colours the pines turned out to use.
    //
    // Called once, after every model has been through forModelColor and before
    // the terrain is meshed -- which is the whole reason loadPines() now runs
    // BEFORE buildTerrain(). The greens are sampled spread across the foliage
    // entries rather than taken consecutively: adjacent palette entries in a
    // MagicaVoxel model are usually a shading ramp of one hue, so the first
    // four would have been four barely-different greens.
    // -----------------------------------------------------------------------
    // HOW MUCH OF THE CANOPY'S VALUE THE FLOOR UNDER IT KEEPS.
    //
    // "make the grass/grass strands in the oak forest match the colors of the
    //  oak trees foilage"                                  -- user, 2026-09-17
    //
    // THE HUE ALREADY MATCHED AND THE VALUE DID NOT, which is the only reason
    // this is one number rather than a new ramp. Measured off the running
    // engine before changing anything -- the broadleaf foliage entries against
    // the ramp built from them, both as sRGB bytes:
    //
    //     foliage   (110,151, 66) (137,185, 71) (140,183,102) (173,215,116)
    //     BGRASS    ( 83,115, 51) ( 97,129, 68) (105,138, 73) (130,162, 87)
    //
    // Same hue family throughout, uniformly about 27% down in sRGB. And the
    // oak has no quarrel with the BIRCH here either: an oak green lands within
    // 14 of a birch one and the oak set loads at matchTol 30, so the oaks mint
    // almost nothing and wear the birches' entries -- the ramp built from those
    // entries is already the oak's own colour. There was nothing to correct
    // except how dark it is.
    //
    // WHY IT IS SCALED AT ALL, AND WHY 0.52 WAS NEARLY RIGHT. A foliage entry
    // is not the authored colour: forModelColor lifts it 1.7x with a floor
    // under the blue, because a needle sits inside its own crown in shade. So
    // 1/1.7 = 0.588 is "undo the shade lift", and 0.52 is just under it -- the
    // old shared constant was, in effect, the sunlit reading of the canopy
    // colour, and defensible.
    //
    // WHY THE BROADLEAF WOODS GET MORE ANYWAY. The lift's premise is a closed
    // crown, and it is strongest exactly where it is least true: a birch and an
    // oak wood are bright, open-floored and lit through the leaves rather than
    // under them. Pushing the broadleaf floor above "undo the lift" is reading
    // that transmitted light into the albedo, which is the cheap way to get it
    // -- there is no subsurface term here to get it honestly.
    //
    // THE CONIFER FLOOR IS LEFT ALONE at the old value. A pine wood's floor is
    // needle duff in deep shade; it is dark because it is, and the note under
    // GRASS_0 about the floor glowing under a dark canopy is about this ramp.
    // Sharing one constant would have brightened it for a complaint that was
    // never about it.
    // -- ...AND THEN THE ASK BECAME "MATCH THE TREES" -----------------
    //
    // (user 2026-09-20: "how about for the grass/strands, you have it match
    //  the color of the trees. with the exception of the cherry forest.")
    //
    // WHICH IS 1.0, AND THE NOTE ABOVE IS WHY THAT IS THE LITERAL ANSWER. A
    // foliage ENTRY is what the canopy is drawn with -- forModelColor has
    // already done its 1.7x shade lift by the time it lands in the table --
    // so "the colour of the trees" is that entry's albedo, unscaled. Every
    // number below 1 was an argument about LIGHTING (a needle sits in shade, a
    // blade stands in the sun) dressed up as an argument about colour, and the
    // ask is about colour.
    //
    // ONE CONSTANT NOW, NOT TWO. The pine floor and the broadleaf floor were
    // 0.52 and 0.72 because the two woods wanted different amounts of that
    // lighting correction; with the correction gone there is nothing left for
    // them to disagree about. The woods still differ -- they are built from
    // different foliage sets, which is the difference that was always real.
    //
    // THE CHERRY EXCEPTION IS ALREADY STRUCTURAL and needs no number: the
    // blossom entries are skipped where the foliage sets are gathered (see
    // blossomId_), so the cherry wood's floor is built from the same green
    // leaf litter the oak's is and matching harder cannot turn it pink.
    //
    // WHAT THIS GIVES UP is the standing warning under GRASS_0 about the
    // conifer floor glowing under a dark canopy. It is a real risk and the
    // old value was defensible; it is also exactly what was asked for, and the
    // one number to move to undo it is here.
    static constexpr float kFloorMatchV = 1.0f;
    // -- HOW FAR APART THE SHADES OF A BLADE STAND --------------------
    //
    // THIS HAS BEEN ASKED FOR THREE TIMES IN THREE DAYS, twice in opposite
    // directions, and the whole history is worth one paragraph because it is
    // what the design below is FOR:
    //
    //   2026-09-17  "in the oak forest, I want more contrast between the
    //               terrain/grass voxels ... it looks like one color"
    //   2026-09-20  "lower the contrast of the grass strands across biomes.
    //               keep them to the lighter side"
    //   2026-09-20  "now all the grass is the same color this is wrong"
    //
    // TWO OF THOSE THREE ARE THE SAME REPORT, and the middle one was never a
    // request for LESS separation -- it was a request for the separation to
    // sit higher up. Answering it with an exponent under one did both at once
    // and undid the first. That is why value and colour are two knobs now:
    //
    //   kGrassSpread     how many times brighter the top of the ramp is than
    //                    its bottom. VALUE only, anchored at the light end.
    //   kGrassDarkTrim   which part of the source the hues come from, so the
    //                    ramp is built out of lighter foliage rather than the
    //                    near-black. COLOUR only.
    //
    // BOTH WOODS, which is what "across biomes" asks for -- fillGrassRamp is
    // the one fill and the pine ramp goes through it too. The floor scatters
    // over the same entries and the straw ramps are built FROM them
    // (fillWheatRamp), so the terrain follows without a second edit.
    // -- ...AND THEN IT MEASURED AS ONE COLOUR AGAIN ------------------
    //
    // (user 2026-09-20: "now all the grass is the same color this is wrong.
    //  use a nice light green gradient on the grass strands and a nice grass
    //  gradient on the terrain as well.")
    //
    // 0.72 WAS CHOSEN BY REASONING AND IT WAS WRONG BY A FACTOR OF TWO.
    // Measured with V2_GRASS_RAMP, both ramps came out at a 1.29x spread
    // across the six shades a blade can reach -- FLATTER than the 1.53x that
    // was reported as "it looks like one color" in the first place. An
    // exponent has no meaning without the source's own spread beside it, and
    // nothing was measuring that.
    //
    // AND AN EXPONENT COULD NOT HAVE FIXED IT ANYWAY. Measured, shades 0 and
    // 1 of the broadleaf ramp were 0.3309 and 0.3315 -- a fifth of a percent
    // apart. That is not the contrast control failing, it is the SOURCE:
    // sampling six points across a sorted list of foliage albedos lands two
    // of them on the same colour wherever that list has a flat stretch, and
    // no power about any pivot separates two numbers that are already equal.
    // "every voxel going upwards is a different shade" cannot be built on a
    // transform of the source's distribution; it has to be built on a ramp
    // that states its own.
    //
    // SO THE SHADES ARE PLACED, NOT DERIVED. kGrassSpread is how many times
    // brighter the top of the ramp is than the bottom, and the shades between
    // are spaced GEOMETRICALLY across it -- equal ratios, which is what the
    // eye reads as equal steps. Every shade differs from its neighbour by
    // construction, whatever the art happens to contain.
    //
    // 2.1 IS THE SPREAD, not the brightness: it is anchored at the TOP, so
    // the lightest shade is exactly the light green the ramp already ends on
    // and the expansion is spent entirely below it. That is both halves of
    // what has been asked twice -- the light end is kept and the gradient
    // comes back -- and it is why this pivots on the last entry rather than
    // the middle. Over six shades it is a 15.7% step, which is several times
    // the smallest difference the eye resolves at these values.
    //
    // kGrassDarkTrim is UNCHANGED and does a different job: it decides which
    // part of the source the HUES are drawn from, so the ramp is built out of
    // the lighter foliage rather than the near-black. The spread then says
    // how far apart to place them. Trimming is about colour, spread is about
    // value, and conflating the two is what produced 0.72.
    static constexpr float kGrassSpread = 2.1f;
    static constexpr float kGrassDarkTrim = 0.38f;
    // The most any of these may reflect. A leaf is not a mirror and an albedo
    // over 1 is not a bright surface, it is a broken one -- see the cap in
    // fillGrassRamp's contrast block.
    static constexpr float kAlbedoCeil = 0.85f;

    // -----------------------------------------------------------------------
    // ONE RAMP FILL, USED BY BOTH WOODS. The pines' greens become GRASS_0 and
    // the birches' BGRASS_0; everything about how a ramp is built is here once
    // so the two cannot drift apart.
    // `valueScale` is how much of the FOLIAGE's value the floor keeps; see
    // kFloorMatchV for why it is 1.0 for both woods now, and for what the
    // two numbers it replaced were actually correcting for.
    void fillGrassRamp(uint8_t base, uint8_t count, std::vector<uint8_t> src,
                       float valueScale, float spread = 1.0f) {
        ++snapVer_;   // (see forModelColor's snap cache)
        std::sort(src.begin(), src.end(), [this](uint8_t a, uint8_t b) {
            return luminance(look_[a].albedo) < luminance(look_[b].albedo);
        });

        for (int k = 0; k < int(count); ++k) {
            MaterialLook &m = look_[base + k];
            if (src.empty()) {
                // No models loaded: a plain green, so the world still renders.
                m.albedo = Vec3(0.14f + 0.04f * k, 0.26f + 0.05f * k, 0.10f + 0.02f * k);
            } else {
                // THE DARK END IS TRIMMED OFF -- see kGrassDarkTrim. `u` is
                // where this shade sits across the ramp; the source is then
                // sampled over [trim, 1] of its own range rather than all of
                // it, so the darkest foliage no longer reaches the floor.
                const float u =
                    (int(count) > 1) ? float(k) / float(int(count) - 1) : 0.0f;
                const float t = (kGrassDarkTrim + (1.0f - kGrassDarkTrim) * u) *
                                float(src.size() - 1);
                const size_t i0 = size_t(t);
                const size_t i1 = mini(int(src.size()) - 1, int(i0) + 1);
                const float f = t - float(i0);
                const Vec3 c = look_[src[i0]].albedo * (1.0f - f) +
                               look_[src[i1]].albedo * f;
                // THE SAME HUE AS THE NEEDLES, ONLY DARKER -- and the "only"
                // is the whole change. This used to scale the three channels
                // by 0.45, 0.44 and 0.32, which is a scale plus a shove
                // towards yellow, and a shove towards yellow is a DIFFERENT
                // COLOUR. The floor came out its own shade of olive standing
                // under trees that were green, which reads as two materials
                // that happen to be near each other rather than one wood.
                //
                // Scaling all three by the same number cannot change the hue
                // by construction: it is the pine's green at a lower value,
                // which is exactly what grass under conifers is.
                //
                // WHY IT IS SCALED AT ALL is lighting, not colour. The foliage
                // albedo is tuned for needles sitting inside their own crown,
                // in shadow most of the day; grass stands in the open taking
                // full sun, so the same albedo renders far brighter. Reading it
                // across literally is what once made the floor glow under a
                // dark canopy.
                m.albedo = c * valueScale + Vec3(0.006f, 0.008f, 0.005f);
            }
            m.roughness = 0.88f;
            m.specular = 0.022f;
            // Thin blades, lit from behind at a low sun -- the same reason the
            // needles have it. Without it a strand is a black stick at dawn.
            // Kept well below the needles' 0.45: grass caught the sun from
            // every angle at that value and the whole floor glowed.
            m.translucency = 0.22f;
        }

        // -- ...AND THEN PULLED APART, BECAUSE IT READ AS ONE COLOUR -------
        //
        // (user 2026-09-17: "in the oak forest, I want more contrast between
        //  the terrain/grass voxels. basically all of the grass. it looks like
        //  one color.")
        //
        // AND IT MEASURED AS ONE COLOUR. Everything green in the oak wood --
        // the floor and every blade standing on it -- lives in shades 0..2 of
        // this ramp, because a blade reads it as a gradient at one shade per
        // STRAND_ROW_STEP and short grass is only 3 to 6 voxels tall. Those
        // three shades spanned luminance 0.1944 to 0.2982: a range of 1.53x,
        // or sRGB (96,132,59) to (122,160,85). They are close enough that the
        // eye reads a single flat green, which is the report.
        //
        // The SOURCE is narrow to begin with -- broadleaf foliage is a tight
        // family of greens -- so interpolating along it faithfully, which is
        // what the loop above does, cannot produce contrast that is not in the
        // art. This puts it there.
        //
        // A POWER ABOUT A PIVOT, NOT A STRETCH ABOUT THE MEAN, and the
        // difference is the whole reason this works. The shades in use are the
        // BOTTOM of the ramp, so expanding about the ramp's own mean drags all
        // of them down and the wood just gets darker. Pivoting on the middle
        // shade the wood actually SHOWS holds the visible brightness still and
        // spends the expansion entirely on spread: measured, 0.1944..0.2982
        // becomes 0.1285..0.3738 -- 2.91x instead of 1.53x -- while the mean
        // of the three moves 0.2497 -> 0.2529.
        //
        // ONE SCALAR PER SHADE, so the hue cannot move. That is the identical
        // argument valueScale makes a few lines up, and it is why this can be
        // a contrast control rather than a recolour.
        // -- ...AND THE SHADES ARE THEN PLACED, NOT SAMPLED --------------
        //
        // See kGrassSpread for why this replaces the power-about-a-pivot that
        // was here: an exponent transforms whatever spacing the source has,
        // and the source has two shades that are the same colour.
        //
        // GEOMETRIC, NOT LINEAR. Equal RATIOS of luminance are what the eye
        // reads as equal steps, so the tenth of the ramp nearest the ground
        // gets as much visible separation as the tenth at the tip. Linear
        // spacing would crowd every step into the dark end and the bottom
        // third of a blade would read as one colour -- which is the report,
        // arrived at a different way.
        //
        // ANCHORED AT THE TOP. The last entry keeps the luminance the source
        // gave it and everything below is placed under it, so the light green
        // the ramp ends on is not something this decides -- it is still the
        // wood's own foliage at the floor's value.
        //
        // ONE SCALAR PER SHADE, so the hue cannot move -- the identical
        // argument valueScale makes above, and the reason this is a value
        // control rather than a recolour.
        if (spread > 1.0f && count > 1) {
            const float hi = luminance(look_[base + int(count) - 1].albedo);
            if (hi > 1e-5f) {
                const float lo = hi / spread;
                for (int k = 0; k < int(count); ++k) {
                    MaterialLook &m = look_[base + k];
                    const float l = luminance(m.albedo);
                    if (l <= 1e-5f) continue;
                    const float u = float(k) / float(int(count) - 1);
                    const float want = lo * powf(spread, u);
                    m.albedo = m.albedo * (want / l);
                    // ...AND NOTHING MAY REFLECT MORE THAN IT RECEIVES.
                    // Anchoring at the top means nothing is lifted past where
                    // the source put it, so this cannot fire today -- it is
                    // kept because the anchor is a choice and the ceiling is
                    // not. Scaled by the WHOLE colour rather than clamped per
                    // channel, or the cap would pull green down toward red and
                    // blue and turn the top of the ramp grey.
                    const float mx = maxComp(m.albedo);
                    if (mx > kAlbedoCeil) m.albedo = m.albedo * (kAlbedoCeil / mx);
                }
            }
        }

        // -- WHAT THE RAMP ACTUALLY CAME OUT AS -------------------------
        //
        // (user 2026-09-20: "now all the grass is the same color this is
        //  wrong" -- after a contrast of 0.72 was set from reasoning rather
        //  than from measurement.)
        //
        // A CONTRAST CONSTANT CANNOT BE CHOSEN WITHOUT THE NUMBERS. The
        // source is whatever foliage the models happen to carry, so the same
        // exponent gives a different spread in each wood and "about 0.7"
        // means nothing on its own. This prints the shades and the RATIO
        // across the ones a short blade can reach, which is the quantity the
        // report is actually about -- see the 1.53x that read as one colour.
        //
        // Env-gated rather than a flag: main.cpp's arg chain is at MSVC's
        // nesting limit (see the v2-water-panel note) and this is a bench
        // instrument, not a feature.
        if (std::getenv("V2_GRASS_RAMP")) {
            std::printf("[ramp] base %3d  count %2d  spread %.2f  trim %.2f\n",
                        int(base), int(count), double(spread), double(kGrassDarkTrim));
            float lo = 1e9f, hi = -1e9f;
            for (int k = 0; k < int(count); ++k) {
                const Vec3 a = look_[base + k].albedo;
                const float l = luminance(a);
                // THE FIRST SIX ARE THE MEASUREMENT. A short blade is 3 to 6
                // voxels and reads one shade per voxel, so those are the only
                // entries the floor and the grass on it ever wear.
                if (k < 6) {
                    lo = minf(lo, l);
                    hi = maxf(hi, l);
                }
                std::printf("        %2d  rgb %.3f %.3f %.3f   srgb %3d %3d %3d   lum %.4f\n",
                            k, double(a.x), double(a.y), double(a.z),
                            int(255.0f * powf(clampf(a.x, 0.0f, 1.0f), 1.0f / 2.2f) + 0.5f),
                            int(255.0f * powf(clampf(a.y, 0.0f, 1.0f), 1.0f / 2.2f) + 0.5f),
                            int(255.0f * powf(clampf(a.z, 0.0f, 1.0f), 1.0f / 2.2f) + 0.5f),
                            double(l));
            }
            std::printf("        visible 0..5: %.4f .. %.4f = %.2fx\n", double(lo),
                        double(hi), double(hi / maxf(lo, 1e-6f)));
            std::fflush(stdout);
        }
    }

    // -----------------------------------------------------------------------
    // A TALL BLADE'S RAMP: THIS WOOD'S GREEN AT THE FOOT, DRYING TO STRAW.
    //
    // Run once per wood, right after that wood's grass ramp, and it READS that
    // ramp -- which is the whole point. "make the base of the tall wheat grass,
    // the same green as the grass green": shade 0 is a copy of `grassBase`, so
    // the foot of a tuft is the same colour as the short blades round it
    // whatever the pines or the birches turned out to be. Authoring a green
    // here instead would be a third opinion about what this wood's grass is,
    // and it would be wrong the first time an artist re-exported a tree.
    //
    // THE STRAW END IS AUTHORED AND SHARED. Green belongs to the wood; straw
    // does not -- grass that has gone over is the same colour whatever is
    // growing near it -- so the two woods blend toward one table and only their
    // wet ends differ. That is also why this is one function called twice.
    //
    // THE CROSSFADE IS OVER SHADES 1..5, so at STRAND_ROW_STEP = 2 a tall blade
    // is green for its bottom ~4 voxels, turning over the next ~8, and straw for
    // the top half. Short grass never sees any of it: a short blade tops out at
    // row 3 and this family is only ever written on a tall one -- see
    // bladeMaterial.
    //
    // IT RISES IN VALUE THE WHOLE WAY, which is both halves of the brief at
    // once ("a lighter color overal"). Green is a dark albedo and straw is a
    // bright one, so drying out IS getting lighter, and that now agrees with
    // the light field the green ramps encode rather than fighting it. The last
    // two shades turn warm for the seed head -- a change of HUE, not a fall in
    // value.
    // -----------------------------------------------------------------------
    void fillWheatRamp(uint8_t base, uint8_t count, uint8_t grassBase, uint8_t grassCount) {
        ++snapVer_;   // (see forModelColor's snap cache)
        // WHAT A DRY BLADE IS, in sRGB because these are picked by eye and sRGB
        // is what a colour picker shows. Only shades 2 and up are really used --
        // 0 and 1 are almost entirely the green -- but the table is full length
        // so the blend has something to aim at from the first step.
        static const uint8_t kStraw[10][3] = {
            {150, 150,  96},   // 0  (barely reached -- the green wins here)
            {166, 162, 100},   // 1
            {186, 176, 108},   // 2  the turn
            {202, 188, 118},   // 3
            {214, 197, 128},   // 4
            {222, 203, 136},   // 5  straw
            {226, 206, 141},   // 6
            {228, 207, 144},   // 7  the palest of it
            // -- THE HEAD, AND IT IS A HUE TURN RATHER THAN A FALL -----------
            //
            // The first cut of this ran the top third down to a dark brown and
            // read as heavy, which is what "a lighter color overal" was about.
            // These two are still the ripe tan the request asks for -- r/g
            // climbs from 1.24 at the peak to 1.36 here, so they are visibly
            // browner -- while giving up only about an eighth of the value.
            // Measured rather than judged: tests/wheat_grass_test.cpp pins the
            // tip at no less than 0.85 of the peak and requires it to be warmer.
            {226, 200, 138},   // 8  the head: warmer, barely darker
            {222, 193, 133},   // 9  ...and a light tan-brown at the very tip
        };
        for (int k = 0; k < int(count); ++k) {
            // HOW DRY THIS SHADE IS. 0 at the soil, 1 from shade 5 up.
            const float w = clampf((float(k) - 1.0f) / 4.0f, 0.0f, 1.0f);
            const MaterialLook &g = look_[grassBase + mini(k, int(grassCount) - 1)];
            const int s = mini(k, 9);
            const Vec3 dry(srgbToLinearF(float(kStraw[s][0]) / 255.0f),
                           srgbToLinearF(float(kStraw[s][1]) / 255.0f),
                           srgbToLinearF(float(kStraw[s][2]) / 255.0f));
            MaterialLook &m = look_[base + k];
            m.albedo = g.albedo * (1.0f - w) + dry * w;
            // Straw is drier and stiffer than a living blade, so it roughens and
            // loses some of the back-lit glow -- but it is still a thin blade
            // and must not become a black stick at dawn. Both eased on the same
            // w, so a shade cannot be green-coloured and straw-surfaced.
            m.roughness = g.roughness * (1.0f - w) + 0.95f * w;
            m.specular = g.specular;
            m.translucency = g.translucency * (1.0f - w) + 0.16f * w;
        }
    }

    void deriveGroundFromTrees() {
        ++snapVer_;   // (see forModelColor's snap cache)
        std::vector<uint8_t> foliage, bfoliage, bark;
        const int end = pineEnd_ > mat::TREE_BASE ? pineEnd_ : next_;
        const int bstart = (birchStart_ > mat::TREE_BASE) ? birchStart_ : end;
        for (int i = mat::TREE_BASE; i < end; ++i) {
            // SPLIT BY WHICH WOOD MINTED THE ENTRY. Colours are deduplicated
            // across models, so a green both species use is minted by whichever
            // loaded first -- the pines -- and stays in their set. Only greens
            // the birches alone carry land in theirs, which is exactly the
            // difference we want to draw.
            if (look_[i].translucency > 0.0f) {
                // -- A PETAL IS NOT A GREEN AND IS NOT A FLOOR --------------
                //
                // (user 2026-09-19, on the first cherry build: the crowns were
                //  right and the GRASS was pink.)
                //
                // This function is what makes a wood's ground its own colour:
                // it reads the entries the trees minted and fills GRASS_0 and
                // BGRASS_0 out of them, and everything else follows -- the
                // floor scatter, the blades, the straw ramp the tall grass
                // dries to, the flower stems. The test for "is this a leaf" is
                // TRANSLUCENCY, which blossom has, and must have (see
                // Palette::addBlossom for why it cannot simply be classified
                // as bark instead). So the cherry band's four pinks walked
                // straight into the broadleaf grass ramp and painted the whole
                // wood -- lawn, tufts, wheat and flowers -- pink.
                //
                // The wood's floor is its LEAF LITTER and a cherry sheds the
                // same green-to-brown as any other broadleaf; the petals are
                // the one part of the tree that is not on the ground. Nothing
                // else in the engine reads the ramp differently, so excluding
                // them here is the whole of it.
                if (blossomId_[size_t(i)]) continue;
                if (i >= bstart) bfoliage.push_back(uint8_t(i));
                else foliage.push_back(uint8_t(i));
                continue;
            }

            // NOT EVERY NON-GREEN ENTRY IS BARK. forModelColor classifies by
            // green dominance, so "bark" is really "everything else" -- and a
            // pine's palette carries reds and near-whites for cut ends and
            // highlights. Sampling those as soil painted scarlet and chalk-white
            // patches across whole hillsides, which is exactly what showed up.
            //
            // Soil has to be warm, mid-dark and BROWN. The old test asked for
            // warm and unsaturated, and a grey satisfies both: r >= g >= b is
            // true of almost any near-neutral, and a near-neutral is by
            // definition unsaturated. So a saturation FLOOR does most of the
            // work here -- it is the line between a brown and a stone.
            const Vec3 c = look_[i].albedo;
            const float lum = luminance(c);
            const bool warm = c.x >= c.y && c.y >= c.z && c.x > c.z * 1.5f;
            const float sat = maxComp(c) > 0.0f ? (maxComp(c) - minf(c.x, minf(c.y, c.z))) /
                                                      maxComp(c)
                                                : 0.0f;
            if (warm && lum > 0.015f && lum < 0.30f && sat > 0.35f && sat < 0.80f)
                bark.push_back(uint8_t(i));
        }

        // SORTED INTO A RAMP, then read ALONG it rather than sampled from it.
        //
        // The nine pines share a palette and it holds only five greens, so
        // picking a nearest entry per slot handed two slots the same colour --
        // six materials, five of them distinct, and the duplicate did nothing
        // but cost a patch boundary with no colour change across it. Reading
        // between the entries gives six greens that are all still the pines'
        // own, because every one of them is on the line between two needles.
        //
        // Sorted by luminance first: the palette's order is the artist's, and
        // it is not monotonic, so interpolating along it unsorted would walk
        // back and forth across the ramp instead of up it.
        // PIVOTED AT THE LIGHTEST SHADE, which is what "keep them to the
        // lighter side" means as an instruction to this function. A power about
        // the MIDDLE compresses both ends toward it, so the top comes down with
        // the bottom and the ramp gets flatter AND darker at its brightest --
        // half the ask, backwards. About the last entry the lightest shade is
        // its own pivot and cannot move; everything below it is drawn up.
        fillGrassRamp(mat::GRASS_0, mat::GRASS_COUNT, foliage, kFloorMatchV, kGrassSpread);
        // THE BIRCHES' OWN, from the entries only they carry. Falls back to
        // the pines' set if no birch model loaded, so a pine-only world still
        // has grass rather than the built-in default green.
        // THE FALLBACK TAKES THE CONIFER VALUE WITH IT. If no birch or oak
        // model loaded there is no broadleaf green to be brighter than, and
        // this ramp is the pines' set -- lifting it then would just be a
        // second, paler pine floor. Measured: --oak alone reports 0 broadleaf
        // greens and takes this branch.
        // ...AND PULLED APART. See the contrast block in fillGrassRamp: the
        // broadleaf woods read as one flat green without it, because the only
        // part of this ramp they ever show is its bottom third.
        //
        // THE PIVOT IS THE MIDDLE OF WHAT IS SHOWN, derived rather than
        // picked -- mat::BGRASS_FLOOR_COUNT is already the number of shades a
        // blade can reach (and the number the floor scatters over), so the
        // middle of it is the one shade that must not move.
        //
        // THE PINE RAMP IS DELIBERATELY LEFT FLAT. Needle duff in deep shade
        // genuinely is close to one colour, the request was about the oak, and
        // the note over kFloorMatchV is a standing warning about brightening
        // that floor.
        fillGrassRamp(mat::BGRASS_0, mat::BGRASS_COUNT,
                      bfoliage.empty() ? foliage : bfoliage, kFloorMatchV, kGrassSpread);

        // -- AND WHAT THE TALL BLADES DRY TO, one ramp per wood ---------------
        //
        // AFTER the greens, and that order is load-bearing rather than tidy:
        // shade 0 of each of these is a COPY of that wood's GRASS_0, so running
        // it first would root every tuft in whatever the slot held before the
        // trees were read. See fillWheatRamp.
        // -- WHAT THE TWO GRASS RAMPS ACTUALLY CAME OUT AS ----------------
        //
        // The one number that says whether "lower the contrast, keep the light
        // side" happened: the darkest and lightest shade of each ramp, and the
        // ratio between them. A render answers this badly -- the floor is lit,
        // shadowed and half covered in flowers -- and these are the albedos
        // themselves, before any of that.
        for (int w = 0; w < 2; ++w) {
            const uint8_t b0 = w ? mat::BGRASS_0 : mat::GRASS_0;
            const uint8_t cN = w ? mat::BGRASS_COUNT : mat::GRASS_COUNT;
            float lo = 1e9f, hi = -1e9f;
            for (int k = 0; k < int(cN); ++k) {
                const float l = luminance(look_[b0 + k].albedo);
                lo = minf(lo, l);
                hi = maxf(hi, l);
            }
            std::printf("  grass    %-9s %d shades, luminance %.3f .. %.3f  (spread %.2fx)\n",
                        w ? "broadleaf" : "conifer", int(cN), double(lo), double(hi),
                        double(lo > 1e-5f ? hi / lo : 0.0f));
        }
        fillWheatRamp(mat::WHEAT_0, mat::WHEAT_COUNT, mat::GRASS_0, mat::GRASS_COUNT);
        fillWheatRamp(mat::BWHEAT_0, mat::BWHEAT_COUNT, mat::BGRASS_0, mat::BGRASS_COUNT);

        // -- ONE BROWN, IN SEVERAL SHADES ------------------------------------
        //
        // This used to take a DIFFERENT bark entry per soil slot, spread across
        // whatever browns the pines happened to carry. A pine's palette holds
        // several genuinely different browns -- a grey-brown for weathered bark,
        // a red-brown for the cut, a yellow-brown for lit sapwood -- so the
        // ground came out in patches of visibly different colours, which reads
        // as three soils rather than as soil.
        //
        // A TRUNK does not look like that, and it is the thing being copied: a
        // trunk is one hue at several values, a shading ramp. So one base is
        // chosen and the slots are that base scaled. A pure multiply cannot
        // move the hue, so the ramp is a brown by construction, and every patch
        // boundary is a change of light rather than a change of material.
        //
        // The base is the MEDIAN of the accepted barks by luminance, not the
        // mean: averaging several browns together gives a grey, because that is
        // what averaging colours does.
        Vec3 soilBase(0.26f, 0.19f, 0.13f);
        if (!bark.empty()) {
            std::vector<uint8_t> byLum = bark;
            std::sort(byLum.begin(), byLum.end(), [this](uint8_t a, uint8_t b) {
                return luminance(look_[a].albedo) < luminance(look_[b].albedo);
            });
            const Vec3 c = look_[byLum[byLum.size() / 2]].albedo;
            // Darker than the trunk it came from -- bark read literally makes
            // the ground look like decking.
            soilBase = c * 0.85f + Vec3(0.018f, 0.014f, 0.010f);
        }
        for (int k = 0; k < mat::SOIL_COUNT; ++k) {
            MaterialLook &m = look_[mat::SOIL_0 + k];
            // 0.74 to 1.22 across the slots, centred on the base. Wide enough
            // that the ground is not flat, narrow enough that no step reads as
            // a different material.
            const float f =
                0.74f + 0.48f * (float(k) / float(maxi(1, int(mat::SOIL_COUNT) - 1)));
            m.albedo = soilBase * f;
            m.roughness = 0.95f;
            m.specular = 0.020f;
            m.translucency = 0.0f;
        }

        // The needle floor under a thick stand: the same brown again, at the
        // dark end of it. A ramp rather than the single colour it used to be,
        // because a flat patch of one brown sitting in ground that is scattered
        // across six is the only thing on the floor that would still look
        // painted on.
        for (int k = 0; k < mat::LITTER_COUNT; ++k) {
            MaterialLook &m = look_[mat::LITTER_0 + k];
            const float f =
                0.58f + 0.30f * (float(k) / float(maxi(1, int(mat::LITTER_COUNT) - 1)));
            m.albedo = soilBase * f;
            m.roughness = 0.97f;
            m.specular = 0.020f;
            m.translucency = 0.0f;
        }
    }

  private:
  public:
    // THE GROUND'S FAMILIES WITHOUT TREES (2026-10-09, the column ground --
    // world/ground.h). deriveGroundFromTrees fills grass, soil and litter from
    // the loaded pines' foliage; with no trees loaded nothing does, and the
    // ground rendered white. So: the SOIL is the imagery's own bare ground --
    // the cover file's ramp, most common colour first -- and the grass and the
    // needle litter are a Sierra summer's, until the trees are back to derive
    // them.
    void fillBareGround(const uint8_t *ramp, int n) {
        ++snapVer_;   // (see forModelColor's snap cache)
        if (ramp && n > 0) {
            setGroundBand(ramp, n);
            for (int k = 0; k < int(mat::SOIL_COUNT); ++k) {
                const int i = mini(k, n - 1) * 3;
                set(uint8_t(mat::SOIL_0 + k), srgbToLinearF(float(ramp[i]) / 255.0f),
                    srgbToLinearF(float(ramp[i + 1]) / 255.0f), srgbToLinearF(float(ramp[i + 2]) / 255.0f), 0.93f);
            }
        }
        static const uint8_t kGrass[mat::GRASS_COUNT][3] = {{0x5f, 0x6e, 0x34}, {0x6b, 0x7a, 0x3a}, {0x7a, 0x85, 0x40},
                                                           {0x8a, 0x8c, 0x48}, {0x93, 0x90, 0x4f}, {0xa1, 0x9a, 0x5c}};
        for (int k = 0; k < int(mat::GRASS_COUNT); ++k)
            set(uint8_t(mat::GRASS_0 + k), srgbToLinearF(kGrass[k][0] / 255.0f), srgbToLinearF(kGrass[k][1] / 255.0f),
                srgbToLinearF(kGrass[k][2] / 255.0f), 0.92f);
        static const uint8_t kLitter[mat::LITTER_COUNT][3] = {{0x5a, 0x46, 0x32}, {0x6b, 0x52, 0x38}, {0x7a, 0x60, 0x43}};
        for (int k = 0; k < int(mat::LITTER_COUNT); ++k)
            set(uint8_t(mat::LITTER_0 + k), srgbToLinearF(kLitter[k][0] / 255.0f),
                srgbToLinearF(kLitter[k][1] / 255.0f), srgbToLinearF(kLitter[k][2] / 255.0f), 0.95f);
    }

  private:

    void set(uint8_t id, float r, float g, float b, float rough) {
        ++snapVer_;   // (see forModelColor's snap cache)
        look_[id].albedo = Vec3(r, g, b);
        look_[id].roughness = rough;
        look_[id].specular = 0.025f;
        look_[id].translucency = 0.0f;
    }

    void buildGround() {
        // Deliberately desaturated: a path tracer bounces light between these
        // surfaces many times, and a saturated ground compounds into a colour
        // cast over everything above it.
        // These are LINEAR albedos already -- an earlier pass ran them through
        // the sRGB decode a second time and produced a forest floor four times
        // too dark to read.
        set(mat::ROCK, 0.42f, 0.41f, 0.39f, 0.88f);
        set(mat::DIRT, 0.29f, 0.22f, 0.15f, 0.95f);
        set(mat::MOSS, 0.24f, 0.34f, 0.16f, 0.92f);
        // -- ...AND THE CHERRY WOOD'S SIX, dark to light. See mat::CPINK_0.
        //
        // LINEAR, like everything else in this table -- these are the sRGB
        // ramp (198,104,134) .. (255,226,237) decoded once, which is the trap
        // the note above this block exists for.
        //
        // THE DARK END IS THE MOSS END and the light end is the petal end,
        // which falls out of the luminance mapping rather than being arranged:
        // moss sits in shadow under a canopy and a flower is the brightest
        // thing on the floor, so each one lands where it belongs on a ramp
        // that was never told which was which.
        {
            static const float kPink[mat::CPINK_COUNT][3] = {
                {0.55f, 0.13f, 0.22f}, {0.66f, 0.19f, 0.30f}, {0.75f, 0.27f, 0.39f},
                {0.84f, 0.38f, 0.50f}, {0.92f, 0.55f, 0.65f}, {1.00f, 0.76f, 0.83f}};
            for (int k = 0; k < int(mat::CPINK_COUNT); ++k)
                set(uint8_t(mat::CPINK_0 + k), kPink[k][0], kPink[k][1], kPink[k][2], 0.92f);
        }
        // v1'S SAND, CONVERTED. Its palette is sRGB (203, 183, 145); this
        // table is LINEAR (see the note above about decoding twice), so that
        // is (0.60, 0.47, 0.28).
        //
        // What was here -- (0.68, 0.61, 0.45) -- is brighter and much less
        // saturated, and the blue channel is the tell: 0.45 against 0.28 is
        // half again as much blue, which is exactly what turns tan into pale
        // grey. In sunlight it read as a white beach rather than a sandy one.
        set(mat::SAND, 0.60f, 0.47f, 0.28f, 0.85f);
        // ...AND THE FOUR GRAINS THE DEVICE SPREADS IT OVER. See mat::SAND_0
        // for why sand needs a ramp at all. The multipliers average 1.0, so
        // the beach keeps v1's colour and gains only its variation.
        {
            const float k[mat::SAND_COUNT] = {0.86f, 0.95f, 1.05f, 1.14f};
            for (int i = 0; i < int(mat::SAND_COUNT); ++i) {
                // Blue moves 1.6x as far as red and green: damp sand is the
                // dark sand, and what it loses is blue.
                const float f = k[i];
                const float fb = 1.0f + (f - 1.0f) * 1.6f;
                set(uint8_t(mat::SAND_0 + i), 0.60f * f, 0.47f * f, 0.28f * fb, 0.85f);
            }
        }
        // THE WHEAT RAMPS ARE NOT AUTHORED HERE ANY MORE. They start at their
        // wood's own GRASS_0, so they cannot be built until the trees have been
        // read -- see fillWheatRamp, called from deriveGroundFromTrees. What
        // stood here was a hand-typed sRGB table, which was the right shape
        // while straw was one colour for the whole world and the wrong one the
        // moment its foot had to match a green this file does not choose.
        // v1'S TILLED EARTH, CONVERTED. Its sRGB (150, 116, 76) decoded to
        // linear, the way mat::SAND above is -- "a DARKER brown than the first
        // pass (user) -- turned soil, not dust". Rougher than the sand it sits
        // beside, because broken ground scatters in every direction.
        set(mat::TILLED, 0.30f, 0.17f, 0.07f, 0.98f);
        // THE HELD MODEL'S THREE GREENS, CONVERTED. seeds.vox is sRGB
        // (171,255,76), (110,255,84), (83,255,121) and this table is LINEAR --
        // see the note over the sand, which is the same conversion and the same
        // trap. A seed on the ground and a seed in your hand are now one fact.
        set(mat::SEED_0 + 0, 0.407f, 1.000f, 0.072f, 0.92f);
        set(mat::SEED_0 + 1, 0.156f, 1.000f, 0.089f, 0.92f);
        set(mat::SEED_0 + 2, 0.087f, 1.000f, 0.191f, 0.92f);
        set(mat::SILT, 0.22f, 0.20f, 0.16f, 0.95f);
        // -- SNOW ---------------------------------------------------------
        // Near white, and NOT pure white: snow lit by a blue sky carries that
        // blue in its shadowed facets, and 1.0 across all three channels is the
        // one value that cannot show a shadow at all. The three shades are a
        // couple of percent apart, which is invisible as a colour difference
        // and is exactly enough to stop a summit reading as one flat plane.
        //
        // ROUGH -- the last argument is the roughness, and old snow is matte.
        // A specular highlight on a mountainside would read as ice.
        // THREE PERCENT APART, NOT NINE. The first cut of these ran 0.86 to
        // 0.94 -- which is what "a couple of percent" above was meant to mean
        // and is not what it was -- and on a snowfield that is not a subtle
        // variation, it is confetti. The per-column hash puts a different shade
        // on neighbouring columns, and on the one-voxel risers between terraces
        // the darker one faces you square on, so an 8% step reads as blue flecks
        // scattered over the whole mountain. White ground is the least
        // forgiving surface there is for this: there is no texture to hide a
        // step in and nothing darker nearby to judge it against.
        set(mat::SNOW_0 + 0, 0.930f, 0.945f, 0.970f, 0.95f);
        set(mat::SNOW_0 + 1, 0.945f, 0.955f, 0.975f, 0.95f);
        set(mat::SNOW_0 + 2, 0.915f, 0.935f, 0.965f, 0.95f);
        // -- GLACIER ICE, LINEAR -- sRGB (122,176,214), (160,204,232) and
        // (196,226,244) decoded once, the trap the note over the sand is about.
        // Bluer the deeper, which is what ice is. 0.45 rough: scoured and wet
        // enough to take a soft highlight -- the one thing that separates an ice
        // face from the snow above it once the colour is bleached by the sun.
        set(mat::ICE_0 + 0, 0.195f, 0.434f, 0.672f, 0.45f);
        set(mat::ICE_0 + 1, 0.352f, 0.604f, 0.807f, 0.45f);
        set(mat::ICE_0 + 2, 0.552f, 0.760f, 0.904f, 0.45f);
        // WATER, AS A PLACEHOLDER TONE AND NOTHING MORE. A lake is a dielectric
        // and wants the delta lobe and the Beer-Lambert depth term that v1 and
        // v4 both carry in the tracer; none of that is here yet. This entry is
        // only so the geometry reads as water rather than as black while the
        // shading is still to come -- a deep blue-green, smooth enough to take
        // a specular highlight.
        set(mat::WATER, 0.06f, 0.16f, 0.21f, 0.06f);
        // Churned water is WHITE and ROUGH -- it is air in water, not a
        // mirror, so it must not take the dielectric's sheen.
        set(mat::FOAM, 0.92f, 0.95f, 0.96f, 0.85f);
        // Darker and flatter than ROCK, so the change of layer reads as a
        // change of material rather than a change of light.
        set(mat::BEDROCK, 0.17f, 0.17f, 0.18f, 0.97f);
        // A GREY RAMP UNTIL THE ROCKS ARE LOADED. setStoneBand replaces these
        // with the boulders' real tones; these are only what stone looks like
        // if that never happens, and they bracket mat::ROCK rather than
        // wandering off it.
        for (int k = 0; k < mat::STONE_COUNT; ++k) {
            const float t = float(k) / float(mat::STONE_COUNT - 1);
            // (0.20..0.30: real granite talus -- 0.34..0.50 drew the Kebler prototype's
            // Ruby Range near white in full sun, 2026-10-10)
            const float g = 0.20f + 0.10f * t;
            set(uint8_t(mat::STONE_0 + k), g, g * 0.99f, g * 0.94f, 0.88f);
        }

    }

    std::vector<MaterialLook> look_ = std::vector<MaterialLook>(mat::COUNT);
    // One bit per id: was this colour classified as a leaf when it was minted?
    std::vector<uint8_t> foliage_ = std::vector<uint8_t>(mat::COUNT, 0u);
    std::vector<uint8_t> noShare_ = std::vector<uint8_t>(256, 0u);   // see setNoShare
    // ...and the colour that minted it, before the foliage lift touched it.
    // 768 bytes to make the table authorable -- see authoredColor.
    std::vector<std::array<uint8_t, 3>> src_ =
        std::vector<std::array<uint8_t, 3>>(mat::COUNT, std::array<uint8_t, 3>{{0, 0, 0}});
    std::vector<uint8_t> srcExact_ = std::vector<uint8_t>(mat::COUNT, 0u);
    std::map<uint32_t, uint8_t> index_;
    uint8_t next_ = mat::TREE_BASE;
    // -- THE LEVEL'S OWN TABLE -- see beginLevelTable ----------------------
    //
    // A full copy of look_ with the level's colours written over the entries
    // the level does not need the wood's meaning of. Allocated TOP-DOWN, so
    // levelNext_ walks toward TREE_BASE rather than away from it.
    std::vector<MaterialLook> levelLook_;
    std::vector<uint8_t> levelReserved_;
    std::vector<uint8_t> levelOwn_;
    std::map<uint32_t, uint8_t> levelIndex_;
    int levelNext_ = 255;
    int levelMinted_ = 0;
    int levelOverflow_ = 0;
    bool haveLevel_ = false;
    int pineEnd_ = 0;
    int birchStart_ = 0;
    int stoneFromRocks_ = 0;
    int overflow_ = 0;
    // The refused keys, deduped -- see forModelColor's overflow branch for why
    // the call count on its own is misleading.
    std::unordered_set<uint32_t> overflowKeys_;
    // a refused colour's snap, by (key, conifer) -- valid while snapVer_ (every writer bumps it) is what it was
    std::unordered_map<uint64_t, uint8_t> snapCache_;
    uint32_t snapVer_ = 0, snapCacheVer_ = 0;
};

inline bool isGrass(uint8_t m) { return m >= mat::GRASS_0 && m < mat::GRASS_0 + mat::GRASS_COUNT; }
inline bool isBGrass(uint8_t m) {
    return m >= mat::BGRASS_0 && m < mat::BGRASS_0 + mat::BGRASS_COUNT;
}
// A TALL BLADE, WHICH IS STILL GRASS -- see mat::WHEAT_0. Kept out of isGrass()
// on purpose: that one means "the pines' green ramp" and is asked by code that
// cares which RAMP it is holding, not what the plant is.
// EITHER WOOD'S STRAW. Two ramps, one question -- nothing that asks this cares
// which wood a tall blade dried out in.
inline bool isWheat(uint8_t m) {
    return (m >= mat::WHEAT_0 && m < mat::WHEAT_0 + mat::WHEAT_COUNT) ||
           (m >= mat::BWHEAT_0 && m < mat::BWHEAT_0 + mat::BWHEAT_COUNT);
}
// ...and the question "is this a blade of anything", for the callers that mean
// the plant. All four ramps, both woods, green and gone-over.
inline bool isBlade(uint8_t m) { return isGrass(m) || isBGrass(m) || isWheat(m); }
// A BEACH IS NOT A SEED BED. v1 is explicit that sand is in its dig table
// because the SHOVEL moves it, "which is a different question from whether a
// hoe can make a seed bed out of a beach" -- so the hoe asks this and the
// shovel does not. Both the single id and the four grains the device spreads it
// over, because either can be the surface of a shore.
// A SEED LYING ON TURNED EARTH. Three shades, one question.
inline bool isSeed(uint8_t m) {
    return m >= mat::SEED_0 && m < mat::SEED_0 + mat::SEED_COUNT;
}

inline bool isSand(uint8_t m) {
    return m == mat::SAND || (m >= mat::SAND_0 && m < mat::SAND_0 + mat::SAND_COUNT);
}
inline bool isSoil(uint8_t m) { return m >= mat::SOIL_0 && m < mat::SOIL_0 + mat::SOIL_COUNT; }
inline bool isSnow(uint8_t m) { return m >= mat::SNOW_0 && m < mat::SNOW_0 + mat::SNOW_COUNT; }
inline bool isIce(uint8_t m) { return m >= mat::ICE_0 && m < mat::ICE_0 + mat::ICE_COUNT; }
// THE BARE GROUND THE AERIAL IMAGERY PAINTS -- ten shades of decomposed
// granite, dark olive to pale tan. See mat::GROUND_0. It had no predicate at
// all, which is how it stayed out of every question a tool asks.
inline bool isGround(uint8_t m) {
    return m >= mat::GROUND_0 && m < mat::GROUND_0 + mat::GROUND_COUNT;
}
inline bool isLitter(uint8_t m) {
    return m >= mat::LITTER_0 && m < mat::LITTER_0 + mat::LITTER_COUNT;
}

// ---------------------------------------------------------------------------
// Face directions. The index is stored per triangle and turned back into a
// normal by a six-entry table on the device.
// ---------------------------------------------------------------------------
namespace face {
constexpr uint8_t POS_Y = 0, NEG_Y = 1, POS_X = 2, NEG_X = 3, POS_Z = 4, NEG_Z = 5;
}

// Kept next to the constants above so the two cannot drift apart. Indexed by a
// face:: value; used on the device to expand a stored direction into a normal.
inline Vec3 faceNormal(uint8_t dir) {
    switch (dir) {
        case face::POS_Y: return Vec3(0.0f, 1.0f, 0.0f);
        case face::NEG_Y: return Vec3(0.0f, -1.0f, 0.0f);
        case face::POS_X: return Vec3(1.0f, 0.0f, 0.0f);
        case face::NEG_X: return Vec3(-1.0f, 0.0f, 0.0f);
        case face::POS_Z: return Vec3(0.0f, 0.0f, 1.0f);
        default:          return Vec3(0.0f, 0.0f, -1.0f);
    }
}

// ---------------------------------------------------------------------------
// THE PACKED TRIANGLE WORD.
//
//     bits  0..7   material
//     bits  8..10  face direction (0..5)
//     bits 11..14  strand code: 0 for everything that is not a grass blade,
//                  otherwise 1 + (the blade's base row & 7)
//     bit   15     spare
//
// THE STRAND CODE IS A GRADIENT THAT COSTS NO GEOMETRY, and that is the whole
// reason it is here rather than in the material byte.
//
// A blade wants to be dark where it meets the ground and light at its tip --
// six voxels, six greens. The obvious way to say that is to name a shade per
// row, and a material is per QUAD, so it means one quad per voxel instead of
// one quad per uncovered span. Measured over 49 chunks of this terrain that
// takes the strands from 51k triangles a chunk to 187k, and strands are
// already 46% of the terrain's geometry -- a 2.2x on the whole floor to change
// a colour.
//
// So the quads stay merged and the SHADE IS DRAWN PER VOXEL ON THE DEVICE, the
// same way the ground's own scatter already is: groundShade() knows the voxel
// the ray landed in, and the only thing it is missing is where that blade
// started. Three bits of the base row are enough to recover it -- a strand is
// at most sixteen voxels tall, so `(v.y - base) & 15` is its row above the soil
// -- and the +1 is what distinguishes a blade from the ground it stands in,
// since a base row of zero is a real base row.
//
// The dir field is three bits wide now rather than a whole byte, so anything
// reading it MUST mask. See triFace here and faceNormal in Trace.cs.slang.
// ---------------------------------------------------------------------------
constexpr int TRI_DIR_SHIFT = 8, TRI_DIR_MASK = 0x7;
constexpr int TRI_STRAND_SHIFT = 11, TRI_STRAND_MASK = 0x1F;
// -----------------------------------------------------------------------
// THE RAMP STEPS TWO VOXELS, AND THAT IS WHAT BUYS 15-20 TALL GRASS.
//
// The field stores `1 + (base row & mask)` and the device recovers
// `row = v.y - base`, so the MASK is the tallest blade that can be told apart.
// Four bits of row is sixteen voxels, and the packed triangle word has no
// seventeenth bit left -- bits 0..7 are the material, 8..10 the direction,
// 11..15 this. The word is full.
//
// AND THE ZERO CANNOT BE RECLAIMED. It is the sentinel for "not a blade", and
// it is load-bearing for something that is not obvious: a FLOWER'S STEM is
// mapped onto the grass ramp (see loadModelSet's stemId), so a model voxel can
// wear kGrass0 with no strand code at all. Drop the sentinel and every flower
// stem in the world is shaded as a blade at some arbitrary row.
//
// So the RESOLUTION is spent instead of the range: the base row is stored
// HALVED, and the device halves v.y the same way, which doubles what four bits
// reach -- 32 voxels, or 3.2 m of grass.
//
// WHAT IT COSTS, stated plainly:
//
//   * The gradient steps every TWO voxels rather than every one. There are six
//     shades in the ramp and `min(row, count-1)` clamps, so the gradient was
//     spent by row 5 and is now spent by row 11. On a 20-voxel blade that is
//     better, not worse -- the old encoding ran out of gradient in the bottom
//     quarter of the strand.
//   * A blade's first shade depends on the PARITY of its base row, because
//     floor(y/2) - floor(base/2) is off by one when the two disagree. It is
//     constant along any one blade, so a strand simply starts on shade 0 or
//     shade 1. In a sward of six close greens that reads as sward.
//
// BOTH SIDES MUST FLOOR THE SAME WAY. `>>` on a signed int is an arithmetic
// shift in C++ and in Slang, which IS floor division by two, so they agree --
// including below y = 0, which no blade reaches anyway (the lowest ground in
// the world is 1.8 m, and grass grows above it).
// -----------------------------------------------------------------------
// FIVE BITS OF STRAND, NOT FOUR -- and this spends the word's last spare bit.
//
// The field is `1 + (base row & mask)`, so the mask is what the device can
// tell apart and the +1 is what distinguishes a blade from the ground it
// stands in (a base row of zero is a real base row). Four bits meant three
// bits of row, which is eight voxels, and the note that used to be here said
// so as a format limit.
//
// TALL GRASS ASKED FOR 10-13 (user 2026-09-13), and there was no way to give
// it inside eight: a blade thirteen tall would have its ninth row recovered as
// row 1, so the top of every tall strand would wear the DARKEST green in the
// ramp -- the gradient would run bright, then snap black, twice.
//
// bit 15 was the only thing left in the word and this is what it is for.
// Sixteen rows is 1.6 m of grass, which is past anything that has been asked
// for; there is nothing after it, so the next height request is a wider word.
// -----------------------------------------------------------------------
// 32 voxels: sixteen values of the stored half-row, two voxels each.
constexpr int STRAND_MAX_ROWS = 32;

// -- ...AND HOW MANY OF THOSE THE CODE CAN ACTUALLY SAY -----------------
//
// (user 2026-09-21: "the wheat is sometimes discolored, theres a green voxel
//  where there shouldnt be".)
//
// THIRTY-ONE, NOT THIRTY-TWO, AND THE DIFFERENCE WAS A BUG. The strand field
// is five bits and ZERO MEANS "not a blade" -- the sentinel a flower stem
// rides on -- so there are 31 codes left to say WHICH ROW a blade starts on,
// not 32. strandCodeFor stored `1 + (baseRow & 31)`, which is 1..32, and 32
// does not fit in five bits: every ground row at 31 mod 32 packed to 0 and
// came back reading "not a blade".
//
// WHAT THAT LOOKED LIKE. The shader gates the whole height gradient on
// `strand != 0`, so those stalks skipped it and fell through to the scatter,
// which picks a shade anywhere in the ramp by hash. On grass that is green
// scattered over green and invisible. On WHEAT the ramp runs green at the
// root to straw at the tip, so a scattered shade is a green voxel partway up
// a straw stalk -- one column in thirty-two, which is exactly "sometimes".
//
// A PHASE, NOT A HEIGHT. This only has to exceed the tallest blade (20) for
// the wrap to be unambiguous, which 31 does with room to spare.
constexpr int STRAND_PHASES = 31;
static_assert(STRAND_PHASES <= TRI_STRAND_MASK,
              "the strand code must fit the field with 0 left for the sentinel");
static_assert(STRAND_PHASES > 20, "the wrap must clear the tallest blade");
// How many voxels one step of the stored row covers. See the note above.
// -- ONE SHADE PER VOXEL -------------------------------------------------
//
// (user 2026-09-20: "make sure each of the grass strands contains a smooth
//  gradient where every voxel going upwards is a different shade. with the
//  lightest shade on the top".)
//
// TWO ONCE, AND THAT IS WHAT WAS WRONG WITH IT: at a step of two a six-voxel
// blade wore three shades in pairs, so half the voxels going up matched the one
// below them. One shade per voxel is what the ask says and what a six-shade
// ramp over a three-to-six voxel blade is FOR.
//
// THE ENCODING STILL FITS. strandCodeFor stores the blade's base row divided by
// this step in TRI_STRAND_MASK's five bits, so the shader's row arithmetic is
// correct as long as the wrap -- STRAND_MAX_ROWS voxels -- is longer than the
// tallest blade. At a step of one that wrap is 32 voxels against a tall tuft's
// 20, so it still clears it.
//
// THE STRAW RAMPS KEEP THE PAIRING, in the shader rather than here: ten shades
// over a 20-voxel tuft only reaches the tip at one shade per two voxels, and
// running out halfway up is the thing that ramp's own note argues against. See
// the wheat branch in strandShade.
constexpr int STRAND_ROW_STEP = 1;

// -- HOW TALL SHORT GRASS STANDS, AND WHAT THAT MAKES THE FLOOR ------------
//
// AT NAMESPACE SCOPE, AND THAT IS NOT A STYLE CHOICE. These were members of
// VoxelTerrain and a constexpr member function cannot be CALLED to initialise
// a constexpr member of the same class -- the class is not complete yet, and
// the error says so in exactly those words. They belong out here anyway: they
// are properties of the grass, and both the terrain and the shader's contract
// read them.
//
// The ceiling is a constant rather than a literal in the member because
// mat::BGRASS_FLOOR_COUNT is DERIVED from it -- the floor under the oaks
// scatters over exactly the shades the sward standing on it can reach, so the
// two cannot be changed independently without the ground and the grass
// drifting apart again. The static_asserts are the whole of that contract.
//
// The BIRCH ceiling is the shorter of the two (birchGrassMaxRows 5), so the
// pine's is the reach for both: a shorter blade cannot reach a shade a taller
// one misses.
constexpr int kGrassMinRows = 3;
constexpr int kGrassMaxRows = 6;
// One shade per STRAND_ROW_STEP, counting the shade AT the soil -- see
// groundShade()'s gradient, which is floor(row / step) clamped.
constexpr int kBladeRampReach = (kGrassMaxRows - 1) / STRAND_ROW_STEP + 1;
static_assert(int(mat::BGRASS_FLOOR_COUNT) == kBladeRampReach,
              "the oak floor scatters over shades no blade reaches, or misses some it does");
static_assert(int(mat::BGRASS_FLOOR_COUNT) <= int(mat::BGRASS_COUNT),
              "the floor cannot use more of the ramp than the ramp has");

// -- ...AND IN WHAT PROPORTION A BLADE ACTUALLY WEARS THEM -----------------
//
// (user 2026-09-17: "again, I want you to take the terrain grass, and make it
//  match the same colors as the grass strand grass".)
//
// THE FLOOR AND THE BLADES ALREADY USED THE SAME THREE GREENS AND STILL DID
// NOT MATCH, because they mix them in different proportions -- and a different
// mix of the same paints is a different colour. The floor scattered them
// uniformly, 33/33/33; a blade lays them down its own height, two voxels per
// shade from the soil up, so a 3-voxel blade never reaches shade 2 at all and
// the aggregate is weighted to the dark end. Measured, the floor was 15.5%
// brighter than the grass standing in it -- worse than the 5.9% it started at,
// because widening the ramp for contrast also widened the gap this opens.
//
// SO THE WEIGHTS ARE COUNTED, NOT CHOSEN. Every blade height the oak grows,
// every voxel row in it, binned by the shade groundShade would give it:
//
//     rows 3   0 0 1          rows 5   0 0 1 1 2
//     rows 4   0 0 1 1        rows 6   0 0 1 1 2 2
//
// which is 8 / 7 / 3 out of 18 -- 44.4%, 38.9%, 16.7%, the measured
// distribution to a tenth of a per cent. Deal the floor those odds and the two
// average to the same green by construction.
//
// DERIVED AT COMPILE TIME so raising the grass moves the floor with it. The
// shader mirrors the three numbers and is asserted against them in world.h.
constexpr int bladeShadeWeight(int shade) {
    int n = 0;
    for (int r = kGrassMinRows; r <= kGrassMaxRows; ++r)
        for (int v = 0; v < r; ++v) {
            const int k = v / STRAND_ROW_STEP;
            const int c = int(mat::BGRASS_FLOOR_COUNT) - 1;
            if ((k > c ? c : k) == shade) ++n;
        }
    return n;
}
// ONE WEIGHT PER SHADE THE SWARD REACHES, and at a step of one that is the
// whole ramp. Written as an array rather than three named constants because
// the count is now derived -- kBladeRampReach moves with the step and with the
// grass height, and three hand-named entries could not follow it.
constexpr int bladeW(int k) { return bladeShadeWeight(k); }
constexpr int kBladeWTotal = bladeW(0) + bladeW(1) + bladeW(2) + bladeW(3) +
                             bladeW(4) + bladeW(5);
static_assert(mat::BGRASS_FLOOR_COUNT == 6,
              "the floor's weight table is written for six shades");
static_assert(kBladeWTotal > 0, "a blade with no voxels has no colour");


// The value the mesher stores for a blade standing on surface voxel `hc` --
// its base row is the one above. Never 0, which is what marks a face as a
// blade at all.
// -----------------------------------------------------------------------
// THE SHADE A BLADE VOXEL ACTUALLY WEARS -- the host's copy of strandShade.
//
// (user 2026-09-20: "now the wheat turns green".)
//
// bladeMaterial RETURNS THE RAMP'S BASE, NOT A SHADE. Nothing on the terrain
// path needs more: the mesher writes that one id, the column carries a strand
// code beside it, and strandShade turns the pair into a per-voxel gradient ON
// THE DEVICE. So every query that asks the host what a stalk is made of gets
// the same answer for its foot and its ear.
//
// A LOOSE BODY HAS NO COLUMN AND NO STRAND CODE. Trace.cs.slang draws it with
//     (inst.kind == KIND_LOOSE) ? triMaterial(packed) : groundShade(...)
// -- the stored id, exactly -- which is right, because a piece that moves
// cannot go on hashing its world position. But it means a cut stalk wears its
// BASE for its whole length, and the base of a straw ramp is "this wood's
// green at the foot" (see fillWheatRamp). Cut wheat came away GREEN, all of
// it, and no amount of filtering which blades were cut would have changed
// that -- the grass in the tuft was a fifth of the voxels.
//
// SO THE SHADE IS RESOLVED WHERE THE COLUMN IS STILL IN HAND, which is the
// same argument meshVolume's `resolved` makes for the families it handles --
// and this is the one it does not, because a blade is a GRADIENT and not a
// hash. `lo` is bladeSpan's, which is what strandCodeFor encodes.
//
// THE HALVING BELONGS TO THE STRAW and is deliberately the shader's line
// again, not an approximation of it: ten shades over a twenty-voxel tuft
// would otherwise reach the tip halfway up and stand there.
// -----------------------------------------------------------------------
inline uint8_t bladeShadeFor(uint8_t base, int lo, int y) {
    int count = 0;
    if (base == mat::GRASS_0) count = mat::GRASS_COUNT;
    else if (base == mat::BGRASS_0) count = mat::BGRASS_COUNT;
    else if (base == mat::WHEAT_0) count = mat::WHEAT_COUNT;
    else if (base == mat::BWHEAT_0) count = mat::BWHEAT_COUNT;
    else return base;   // not a strand ramp: it has no rows to walk
    int row = (y - lo) / STRAND_ROW_STEP;
    if (base == mat::WHEAT_0 || base == mat::BWHEAT_0) row >>= 1;
    if (row < 0) row = 0;
    if (row > count - 1) row = count - 1;
    return uint8_t(int(base) + row);
}

inline uint8_t strandCodeFor(int baseRow) {
    // DIVIDED BY THE STEP, not by a literal two: the two were the same number
    // until the step became one, and a hard-coded shift here would have left
    // the host storing halves while the shader read wholes.
    //
    // MODULO STRAND_PHASES, NOT MASKED BY THE FIELD. See the note over
    // STRAND_PHASES: masking gave 1..32 and the field holds 0..31, so one row
    // in thirty-two packed onto the sentinel and lost its gradient.
    //
    // THROUGH uint32 ON PURPOSE, because the shader reads the row as a uint
    // and a negative row has to fold to the same phase on both sides. A
    // signed % would round toward zero here and the shader would not agree.
    return uint8_t(1 + (uint32_t(baseRow / STRAND_ROW_STEP) % uint32_t(STRAND_PHASES)));
}

inline uint16_t packTri(uint8_t material, uint8_t dir, uint8_t strand = 0) {
    return uint16_t(material) | (uint16_t(dir) << TRI_DIR_SHIFT) |
           (uint16_t(strand) << TRI_STRAND_SHIFT);
}
inline uint8_t triMaterial(uint16_t p) { return uint8_t(p & 0xFFu); }
inline uint8_t triFace(uint16_t p) { return uint8_t((p >> TRI_DIR_SHIFT) & TRI_DIR_MASK); }
inline uint8_t triStrand(uint16_t p) {
    return uint8_t((p >> TRI_STRAND_SHIFT) & TRI_STRAND_MASK);
}

// ---------------------------------------------------------------------------
// A meshed voxel surface: quads, plus what each triangle is and which way it
// faces.
// ---------------------------------------------------------------------------
struct VoxMesh {
    std::vector<Vec3> position;
    std::vector<uint32_t> index;
    std::vector<uint16_t> tri;  // packTri(material, face, strand), one per triangle

    size_t triCount() const { return index.size() / 3; }

    void addQuad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, uint8_t m, uint8_t dir, uint8_t strand = 0) {
        const uint32_t base = uint32_t(position.size());
        position.push_back(a);
        position.push_back(b);
        position.push_back(c);
        position.push_back(d);
        index.insert(index.end(), {base, base + 1, base + 2});
        index.insert(index.end(), {base, base + 2, base + 3});
        const uint16_t p = packTri(m, dir, strand);
        tri.push_back(p);
        tri.push_back(p);
    }
};

// ---------------------------------------------------------------------------
// Face extraction for a dense grid -- used for the pine models.
//
// The six directions are walked separately and a face is emitted only where the
// neighbour is empty. For a conifer that is most of them: the canopy is nearly
// all surface, which is why a tree of 30k voxels still costs a few hundred
// thousand triangles.
// ---------------------------------------------------------------------------
// MOSS ON THE ROCKS -- REAL VOXELS, written into the model before it is meshed.
//
// This has now been three things. First a material swap on the rock's own top
// face, which reads as a stain: the silhouette never changed, so from any angle
// where the top was foreshortened there was nothing to see. Then a slab of
// geometry standing 0.45 of a voxel proud, which looked right and was wrong in
// two ways -- it is not a voxel, in a world whose entire visual grammar is 10 cm
// cubes, and the COLLIDER NEVER KNEW ABOUT IT. Column heights are measured off
// the asset, so the moss was invisible to the feet and you stood inside it.
//
// The moss is now a voxel like every other voxel: written into the VoxAsset
// before meshAsset and columnTops ever see it, so the mesh, the collider and
// anything else added later all agree by construction rather than by being kept
// in step. There is no moss code in the mesher at all any more.
//
// PATCHY AT TWO SCALES. One hash per voxel is speckle, and speckle at 10 cm
// reads as noise rather than moss. The coarse term makes patches about half a
// metre across and the fine one breaks up their edges.
//
// The colour is `base` + k -- GRASS_0 by default, the same ramp the ground
// grass is built from, so the moss is the wood's own green. Those materials
// need palette entries the model does not already use -- hence the search for
// free ones, and the quiet return if a model somehow uses all 255.
//
// -- ...AND THE CHERRY WOOD PASSES ITS OWN, 2026-09-19 --------------------
//
// (user: "have the moss on the rocks in the cherry biome pink".)
//
// A RAMP ARGUMENT RATHER THAN A BIOME TEST, because this function runs at LOAD
// and a rock does not know where it will be put. The cherry band gets its pink
// moss the way it gets its pink crowns: a SECOND COPY of the model set with a
// different ramp written into it, and a scatter that picks the copy. See
// mat::CPINK_0 and ChunkMesher::rockCherry0.
//
// The run is `count` long and both ramps are six, so the patchiness below --
// which indexes shades 0..count-1 -- is identical in either wood.
inline void growMoss(VoxAsset *a, std::vector<uint8_t> *idOfEntry, uint32_t seed,
                     uint8_t base = mat::GRASS_0, uint8_t count = mat::GRASS_COUNT) {
    if (!seed || a->sx <= 0) return;

    std::vector<bool> used(256, false);
    for (uint8_t v : a->a) used[v] = true;

    uint8_t tintEntry[mat::GRASS_COUNT];
    if (count > mat::GRASS_COUNT) count = mat::GRASS_COUNT;   // the buffer above
    int tints = 0;
    for (int e = 1; e <= 255 && tints < int(count); ++e)
        if (!used[e]) {
            tintEntry[tints] = uint8_t(e);
            (*idOfEntry)[e] = uint8_t(base + tints);
            ++tints;
        }
    if (tints == 0) return;

    auto solid = [&](int x, int y, int z) -> bool {
        const uint8_t v = a->at(x, y, z);
        return v != 0 && (*idOfEntry)[v] != mat::AIR;
    };

    // Decided against the ORIGINAL model, then written. Growing moss as we go
    // would let a voxel just placed count as the rock under the next one, and
    // the moss would climb the boulder a layer per pass.
    struct Spot { int x, y, z; uint8_t e; };
    std::vector<Spot> spots;
    for (int y = 0; y < a->sy; ++y)
        for (int z = 0; z < a->sz; ++z)
            for (int x = 0; x < a->sx; ++x) {
                if (!solid(x, y, z) || solid(x, y + 1, z)) continue;
                const float coarse = hashUnit(uint32_t(x >> 2) * 73856093u ^ seed,
                                              uint32_t(z >> 2) ^ uint32_t(y >> 2) * 2654435761u);
                if (coarse > 0.72f) continue;
                const float fine = hashUnit(uint32_t(x) * 19349663u ^ seed,
                                            uint32_t(z) * 83492791u ^ uint32_t(y));
                if (fine > 0.82f) continue;
                const uint32_t t = hashU32(uint32_t(x) ^ seed,
                                           uint32_t(z) * 2654435761u ^ uint32_t(y));
                spots.push_back({x, y + 1, z, tintEntry[t % uint32_t(tints)]});
            }
    if (spots.empty()) return;

    // One more layer, because moss on the model's topmost voxel has nowhere to
    // go otherwise. y is the slowest axis, so the new layer is simply zeros on
    // the end of the vector.
    a->a.resize(size_t(a->sx) * size_t(a->sz) * size_t(a->sy + 1), 0);
    a->sy += 1;

    for (const Spot &sp : spots)
        a->a[size_t(sp.x) + size_t(sp.z) * size_t(a->sx) +
             size_t(sp.y) * size_t(a->sx) * size_t(a->sz)] = sp.e;
}


// THE TOP OF EVERY COLUMN IN A MODEL, in voxels above its base.
//
// This is what makes standing on a rock accurate. The collider it replaces was
// an elliptic cylinder with ONE height -- the model's highest voxel -- so a
// boulder was a flat-topped drum the size of its own bounding ellipse. You
// could stand on thin air a metre out from the stone, and the domed top you
// could see was not the surface you landed on.
//
// A column height per (x, z) is the actual surface, to the voxel. It is not
// the general solution -- an overhang has two surfaces in one column and this
// keeps the upper one -- but a boulder is a heightfield from above, which is
// the only direction a walking body meets it from.
//
// Zero means the column is empty, which is why the value stored is the top
// index PLUS ONE: a single voxel sitting on the base is 1, and its top surface
// is one voxel above the model's base.
// PLANE BY PLANE, TOP DOWN, rather than a column at a time: y is the slowest
// axis of the grid, so walking one column strode a whole x-z plane per step --
// on the 560 x 293 x 2877 level that was 1.2 s of cache misses at every boot.
// A column's top is the first plane from above that holds it, which is the
// same answer. Bands of z rows go to separate threads once the grid is big.
inline std::vector<int16_t> columnTops(const VoxAsset &a,
                                       const std::vector<uint8_t> &idOfEntry) {
    const size_t plane = size_t(a.sx) * size_t(a.sz);
    std::vector<int16_t> t(plane, 0);
    auto band = [&](int z0, int z1) {
        const size_t k0 = size_t(z0) * size_t(a.sx), k1 = size_t(z1) * size_t(a.sx);
        size_t left = k1 - k0;
        for (int y = a.sy - 1; y >= 0 && left; --y) {
            const uint8_t *row = a.a.data() + size_t(y) * plane;
            for (size_t k = k0; k < k1; ++k) {
                const uint8_t v = row[k];
                if (v != 0 && t[k] == 0 && idOfEntry[v] != mat::AIR) {
                    t[k] = int16_t(y + 1);
                    --left;
                }
            }
        }
    };
    const unsigned hw = std::thread::hardware_concurrency();
    const int nt = (plane * size_t(a.sy) < (size_t(1) << 24)) ? 1 : std::max(1, std::min(a.sz, int(hw ? hw : 4u)));
    std::vector<std::thread> pool;
    for (int i = 1; i < nt; ++i) pool.emplace_back(band, int(int64_t(a.sz) * i / nt), int(int64_t(a.sz) * (i + 1) / nt));
    band(0, int(int64_t(a.sz) / nt));
    for (std::thread &th : pool) th.join();
    return t;
}

// REVOXELISE A MODEL AT TWICE THE SIZE.
//
// Every voxel becomes a 2x2x2 block, so the result is a genuine voxel model at
// the SAME 10 cm grid as everything else -- twice as tall, twice as wide, and
// still made of cubes the size of every other cube in the world.
//
// NOT A SCALE FACTOR ON THE MESH, which is the tempting one-liner. meshAsset
// takes a scale and passing it 2 * VOXEL_M would produce a model twice as big
// out of voxels twice as big, which reads as the same mushroom seen closer up
// rather than as a bigger mushroom. It would also silently break every piece of
// placement arithmetic in makeInstance, all of which assumes a model's voxels
// are VOXEL_M across.
// ---------------------------------------------------------------------------
// REVOXELISE AT TWICE THE RESOLUTION -- which is not what upscale2x does.
//
// (user 2026-09-19: "you were supposed to revoxelize the cactus. not make the
//  existing voxel one bigger. revoxelize the cactus at 2x the size of the
//  original one".)
//
// upscale2x below turns every voxel into a 2x2x2 BLOCK. The model is twice the
// size and has exactly the same silhouette, drawn in bricks twice as coarse --
// a saguaro's arm gets blockier, not better. That is the right tool for the
// big mushrooms, which want to be chunky, and the wrong one here.
//
// THIS RESAMPLES THE SHAPE. The coarse model is read as a continuous solid --
// occupancy 1 inside a voxel and 0 outside -- and each fine voxel asks what
// that solid is doing at ITS OWN CENTRE, trilinearly. A flat face stays flat, a
// right angle comes back rounded over one fine voxel, and a stair step becomes
// a half-step. The result has genuine detail at the finer grain instead of the
// same detail drawn larger.
//
// THE THRESHOLD IS BELOW A HALF, and that is the one number worth explaining.
// At exactly 0.5 a feature one coarse voxel thick samples 0.5 along its centre
// line and survives only by rounding -- a cactus spine would come and go. 0.42
// keeps anything a whole voxel thick while still cutting the corners off, which
// is the trade this function exists to make.
//
// THE COLOUR IS THE NEAREST SOLID SOURCE VOXEL, never a blend: these palettes
// are ramps with meaning (see Palette::forModelColor), and averaging two
// entries gives a colour that is not in the model.
// ---------------------------------------------------------------------------
inline VoxAsset revoxel2x(const VoxAsset &a) {
    VoxAsset o;
    o.sx = a.sx * 2;
    o.sy = a.sy * 2;
    o.sz = a.sz * 2;
    o.a.assign(size_t(o.sx) * size_t(o.sy) * size_t(o.sz), 0);
    const auto solid = [&](int x, int y, int z) -> float {
        if (x < 0 || y < 0 || z < 0 || x >= a.sx || y >= a.sy || z >= a.sz) return 0.0f;
        return a.at(x, y, z) ? 1.0f : 0.0f;
    };
    for (int y = 0; y < o.sy; ++y)
        for (int z = 0; z < o.sz; ++z)
            for (int x = 0; x < o.sx; ++x) {
                // The fine voxel's centre, in COARSE voxel-centre coordinates.
                const float fx = (float(x) + 0.5f) * 0.5f - 0.5f;
                const float fy = (float(y) + 0.5f) * 0.5f - 0.5f;
                const float fz = (float(z) + 0.5f) * 0.5f - 0.5f;
                const int x0 = int(std::floor(fx)), y0 = int(std::floor(fy)),
                          z0 = int(std::floor(fz));
                const float tx = fx - float(x0), ty = fy - float(y0), tz = fz - float(z0);
                float occ = 0.0f;
                for (int dy = 0; dy < 2; ++dy)
                    for (int dz = 0; dz < 2; ++dz)
                        for (int dx = 0; dx < 2; ++dx) {
                            const float w = (dx ? tx : 1.0f - tx) * (dy ? ty : 1.0f - ty) *
                                            (dz ? tz : 1.0f - tz);
                            occ += w * solid(x0 + dx, y0 + dy, z0 + dz);
                        }
                if (occ < 0.42f) continue;
                // ...and its colour from the nearest solid source voxel, with
                // the eight corners as the fallback ring.
                uint8_t v = a.at(mini(maxi(int(std::lround(fx)), 0), a.sx - 1),
                                 mini(maxi(int(std::lround(fy)), 0), a.sy - 1),
                                 mini(maxi(int(std::lround(fz)), 0), a.sz - 1));
                if (!v)
                    for (int dy = 0; dy < 2 && !v; ++dy)
                        for (int dz = 0; dz < 2 && !v; ++dz)
                            for (int dx = 0; dx < 2 && !v; ++dx) {
                                const int cx = x0 + dx, cy = y0 + dy, cz = z0 + dz;
                                if (cx < 0 || cy < 0 || cz < 0 || cx >= a.sx || cy >= a.sy ||
                                    cz >= a.sz)
                                    continue;
                                v = a.at(cx, cy, cz);
                            }
                if (!v) continue;
                o.a[size_t(x) + size_t(z) * o.sx + size_t(y) * size_t(o.sx) * size_t(o.sz)] = v;
            }
    return o;
}

inline VoxAsset upscale2x(const VoxAsset &a) {
    VoxAsset o;
    o.sx = a.sx * 2;
    o.sy = a.sy * 2;
    o.sz = a.sz * 2;
    o.a.assign(size_t(o.sx) * size_t(o.sy) * size_t(o.sz), 0);
    for (int y = 0; y < o.sy; ++y)
        for (int z = 0; z < o.sz; ++z)
            for (int x = 0; x < o.sx; ++x)
                o.a[size_t(x) + size_t(z) * o.sx + size_t(y) * size_t(o.sx) * size_t(o.sz)] =
                    a.at(x / 2, y / 2, z / 2);
    return o;
}

// WHERE A PINECONE MAY SIT, in the pine model's own voxel coordinates.
struct Perch {
    int16_t x, y, z;
};

// Every spot in a pine where a cone can HANG: an empty voxel with solid wood
// directly ABOVE it.
//
// A cone is attached to the branch by its TOP -- it dangles. The first version
// tested the voxel BELOW and stood the cone on the branch like a bird, which
// prevents floating just as well and is the wrong way up.
//
// Testing the neighbour is still what makes floating impossible by
// construction. The alternative -- scatter cones through the crown and nudge
// them until something is hit -- has a tolerance in it, and a tolerance is a
// thing that is eventually wrong.
//
// ONLY THE CROWN, because below a third of the model's height a pine is bare
// trunk.
//
// AND ONLY WHERE IT CAN BE SEEN FROM BELOW, which is the condition that took a
// measurement to find. Nearly every voxel with wood above it is an interior gap
// sealed inside the crown by needles on every side; cones there are real,
// correct and completely invisible. Requiring the column BENEATH the perch to
// be clear to the bottom of the model leaves the undersides of the lowest
// branches -- which is exactly where you see cones from the ground.
// `clearW` widens the empty column the anchor needs, and it is the whole
// difference between an anchor for a CONE and an anchor for a BEEHIVE.
//
// A cone is one voxel across, so a one-voxel clear column is the right question
// and the default. A beehive is 5 x 5 x 5, and hung on a cone's anchor its
// SIDES sit in the leaves either side of that single clear column -- the model
// is technically unobstructed and visually buried, which is what the first
// birch render showed. Asking for the whole footprint to be clear is the same
// rule the browser engine's BIRCH_BANCH uses, and it costs a wider inner loop
// on a list built once per model at load.
//
// -- ASKED OF EACH COLUMN ONCE, NOT OF EACH VOXEL (user 2026-09-29: "go ahead
//    and implement everything" -- the boot-time pass) -----------------------
//
// The rule is unchanged and so is the list, entry for entry and in the same
// order. What changed is how it is found: the old loop walked the whole column
// beneath EVERY air voxel with wood over it, which in a crown is most of them
// -- 22 s of CPU across the --tahoe boot's trees, three times the meshing.
//
// "Air here, wood directly above, nothing solid anywhere below" can only be
// true one voxel under a column's LOWEST solid voxel, so each column has at
// most one candidate; and "nothing solid below in the clearW footprint" is the
// footprint's lowest solid voxel being at or above it. Both are one pass over
// the volume. The candidates come out in (z, x) order per height and are
// stably sorted by height, which is the old y-z-x walk's order exactly.
inline std::vector<Perch> collectPerches(const VoxAsset &a,
                                         const std::vector<uint8_t> &idOfEntry,
                                         int clearW = 1) {
    std::vector<Perch> out;
    const int sx = a.sx, sy = a.sy, sz = a.sz;
    if (sx <= 0 || sy <= 0 || sz <= 0 || a.a.size() < size_t(sx) * size_t(sy) * size_t(sz)) return out;
    bool isSolid[256];
    for (int i = 0; i < 256; ++i)
        isSolid[i] = i != 0 && size_t(i) < idOfEntry.size() && idOfEntry[size_t(i)] != mat::AIR;
    // The lowest solid voxel of every column, INT_MAX where there is none.
    const size_t cols = size_t(sx) * size_t(sz);
    std::vector<int> low(cols, INT_MAX);
    size_t open = cols;   // columns still without one -- stop when none are left
    for (int y = 0; y < sy && open > 0; ++y) {
        const uint8_t *plane = a.a.data() + size_t(y) * cols;
        for (size_t c = 0; c < cols; ++c)
            if (low[c] == INT_MAX && isSolid[plane[c]]) {
                low[c] = y;
                --open;
            }
    }
    const int r = (clearW - 1) / 2;
    const int y0 = sy / 3;
    struct Cand {
        int y;
        Perch p;
    };
    std::vector<Cand> cand;
    for (int z = 0; z < sz; ++z)
        for (int x = 0; x < sx; ++x) {
            const int l = low[size_t(x) + size_t(z) * size_t(sx)];
            if (l == INT_MAX) continue;
            const int y = l - 1;   // air, with this column's lowest wood right above it
            if (y < y0) continue;
            // Nothing solid below y across the footprint. A column off the
            // grid holds nothing, exactly as at() answered for it.
            bool clear = true;
            for (int dz = -r; dz <= r && clear; ++dz)
                for (int dx = -r; dx <= r && clear; ++dx) {
                    const int cx = x + dx, cz = z + dz;
                    if (cx < 0 || cz < 0 || cx >= sx || cz >= sz) continue;
                    if (low[size_t(cx) + size_t(cz) * size_t(sx)] < y) clear = false;
                }
            if (clear) cand.push_back({y, {int16_t(x), int16_t(y), int16_t(z)}});
        }
    std::stable_sort(cand.begin(), cand.end(), [](const Cand &p, const Cand &q) { return p.y < q.y; });
    out.reserve(cand.size());
    for (const Cand &c : cand) out.push_back(c.p);
    return out;
}

// ---------------------------------------------------------------------------
// WHERE FRUIT HANGS IN AN OAK -- the same anchors, RINGED instead of scattered.
//
// (user 2026-09-17: "add apples and oranges to some of the trees in the oak
//  forest. import the v1 mechanics of this.")
//
// collectPerches already answers the hard question -- a cell with wood over it
// and clear air below, so nothing can hang inside the dome or float near a
// branch instead of on one -- and a fruit wants exactly that cell. What it does
// NOT answer is WHICH of them, and for a crop that matters in a way it does not
// for cones.
//
// A PINE DROPS FOURTEEN CONES AND AN OAK CARRIES SIX TO EIGHTEEN APPLES. The
// cones are drawn uniformly and there are enough of them that clumping averages
// out; six fruit drawn the same way land in whatever corner of the crown the
// hash happens to favour, and a tree with all its apples on one side reads as a
// mistake rather than as a tree. The browser engine hit this first and its
// answer is the one worth copying: sort the anchors by ANGLE about the crown's
// centre, and take the j-th fruit out of the j-th angular sector. The crop then
// rings the crown by construction, at any count, with no rejection loop.
//
// EVENLY SAMPLED TO A CAP, which is the second half of the same trick. These
// crowns offer hundreds of anchors and a list that long costs memory per model
// for no placement freedom -- 96 sectors is more than five times the most fruit
// any tree carries. Sampling AFTER the sort spreads the survivors around the
// crown; sampling before it would keep one arc and throw the rest away.
//
// ITS OWN LIST RATHER THAN A SORT IN PLACE. `perches` is shared with the
// pinecones, which draw uniformly and do not care about order -- but they do
// care about WHICH index a hash lands on, so permuting the list they read would
// move every cone in the pine wood for a change that has nothing to do with
// pines. Cheaper to be wrong about memory than about that.
// ---------------------------------------------------------------------------
inline std::vector<Perch> fruitAnchors(const std::vector<Perch> &src, int sx, int sz,
                                       int cap = 96) {
    const float cx = float(sx) * 0.5f, cz = float(sz) * 0.5f;
    auto ang = [&](const Perch &p) { return atan2f(float(p.z) - cz, float(p.x) - cx); };
    // THE ANGLE ONCE PER ANCHOR, NOT TWICE PER COMPARISON (the boot-time pass,
    // 2026-09-29): the sort called atan2f ~30 times per anchor, and a grown
    // crown has 14,000 of them. The comparisons see the same floats, so the
    // sort makes the same moves and the order is the one it always was.
    std::vector<std::pair<float, Perch>> keyed;
    keyed.reserve(src.size());
    for (const Perch &p : src) keyed.push_back({ang(p), p});
    std::sort(keyed.begin(), keyed.end(),
              [](const std::pair<float, Perch> &p, const std::pair<float, Perch> &q) { return p.first < q.first; });
    std::vector<Perch> a;
    a.reserve(keyed.size());
    for (const auto &k : keyed) a.push_back(k.second);
    if (int(a.size()) <= cap) return a;
    std::vector<Perch> out;
    out.reserve(size_t(cap));
    // The half-step keeps the samples off both ends of the sorted run, so the
    // first and last survivors are a sector apart like every other pair rather
    // than adjacent across the wrap.
    for (int i = 0; i < cap; ++i)
        out.push_back(a[size_t((float(i) + 0.5f) / float(cap) * float(a.size()))]);
    return out;
}

// ---------------------------------------------------------------------------
// WHAT IS IN EACH BLOCK OF A MODEL: nothing, some of it, or all of it.
//
// A COARSE SUMMARY THAT PAYS FOR ITSELF TWICE. Re-meshing a damaged boulder
// costs 33.8 ms because it walks all 3.2 million of its voxels and asks each
// one about its six neighbours -- and the answer is the same for almost all of
// them. A voxel deep inside the rock has six solid neighbours and emits
// nothing; a voxel out in the air has nothing to emit either. Only the shell
// matters, and the shell is a few per cent of the model.
//
// So the volume is summarised in blocks of kBlockVox, once, and the mesher
// skips any block that provably cannot emit a face: an EMPTY one, and a FULL
// one whose six neighbouring blocks are also full. What is left is the
// boundary, which is what was wanted all along.
//
// The same summary answers the connectivity question -- see World::looseFraction
// -- so a damaged instance keeps one of these and updates only the blocks a
// bite touched, and neither of the two costs the walk again.
// ---------------------------------------------------------------------------
constexpr int kBlockVox = 8;

enum : uint8_t { BLOCK_EMPTY = 0, BLOCK_MIXED = 1, BLOCK_FULL = 2 };

inline void blockDims(int sx, int sy, int sz, int *bx, int *by, int *bz) {
    *bx = (sx + kBlockVox - 1) / kBlockVox;
    *by = (sy + kBlockVox - 1) / kBlockVox;
    *bz = (sz + kBlockVox - 1) / kBlockVox;
}

inline void blockSummary(const std::vector<uint8_t> &vol, int sx, int sy, int sz,
                         std::vector<uint8_t> *out) {
    int bx = 0, by = 0, bz = 0;
    blockDims(sx, sy, sz, &bx, &by, &bz);
    out->assign(size_t(bx) * size_t(by) * size_t(bz), BLOCK_EMPTY);
    // Counted rather than tested, so a block that runs off the edge of the
    // model is MIXED rather than FULL -- the faces on that edge are real.
    std::vector<uint32_t> solid(out->size(), 0), total(out->size(), 0);
    for (int y = 0; y < sy; ++y)
        for (int z = 0; z < sz; ++z) {
            const size_t row = size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz);
            const int bj = y / kBlockVox, bk = z / kBlockVox;
            for (int x = 0; x < sx; ++x) {
                const size_t bi = size_t(x / kBlockVox) + size_t(bk) * size_t(bx) +
                                  size_t(bj) * size_t(bx) * size_t(bz);
                ++total[bi];
                if (vol[row + size_t(x)] != mat::AIR) ++solid[bi];
            }
        }
    const int full = kBlockVox * kBlockVox * kBlockVox;
    for (size_t i = 0; i < out->size(); ++i) {
        if (solid[i] == 0) (*out)[i] = BLOCK_EMPTY;
        else if (solid[i] == uint32_t(full) && total[i] == uint32_t(full)) (*out)[i] = BLOCK_FULL;
        else (*out)[i] = BLOCK_MIXED;
    }
}

// ---------------------------------------------------------------------------
// THE SAME SURFACE EXTRACTION, over a volume of GLOBAL MATERIAL IDS.
//
// meshAsset below works on a VoxAsset -- palette entries plus the table that
// maps them -- which is what a freshly loaded .vox is. A DAMAGED instance is
// not that: it is ModelTemplate::volume, already resolved to global ids, with
// the voxels a pick took out set to AIR. Same rule either way, and it is the
// rule this whole engine runs on: emit a face where solid meets air, and keep
// everything else.
// ---------------------------------------------------------------------------
// `solidIx`: WALK ONLY THESE VOXELS -- every index that can be solid, a
// superset of what is (see ModelTemplate::solidIx). A 72 m tree is a 33 M-voxel
// box around ~200 k of wood, and walking the box was the frame it fell on.
// Ascending indices give exactly the dense walk's mesh; any order gives the
// same surface.
inline VoxMesh meshVolume(const std::vector<uint8_t> &vol, int sx, int sy, int sz, float scale,
                          bool resolveShades = false, const std::vector<uint8_t> *blocks = nullptr,
                          const std::vector<uint32_t> *solidIx = nullptr) {
    VoxMesh m;
    const float s = scale;
    // THE SHADE IS DECIDED HERE, NOT ON THE DEVICE.
    //
    // A family id -- grass, soil, litter -- is normally turned into one exact
    // shade by hashing the voxel's WORLD position, which works because voxels
    // do not move. This mesh belongs to something that does: the hash re-rolls
    // as the piece drifts across cell boundaries, and a voxel straddling one
    // draws two shades at once. That is moss on a broken-off chunk crawling and
    // splitting while it is in the air.
    //
    // Resolved once here, from the piece's OWN coordinates, it is fixed for as
    // long as the piece exists. KIND_LOOSE is what tells the device not to roll
    // it again.
    // ONLY FOR SOMETHING THAT MOVES. A damaged ROCK is re-meshed through here
    // too, and it does not move -- its shades must keep coming from the world
    // position hash like every other static voxel, or the moss it still carries
    // changes colour the moment it is re-meshed. Resolving is for the loose
    // piece alone. See KIND_LOOSE.
    auto resolved = [resolveShades](uint8_t id, int x, int y, int z) -> uint8_t {
        if (!resolveShades) return id;
        uint8_t base = 0, count = 0;
        if (id >= mat::GRASS_0 && id < mat::GRASS_0 + mat::GRASS_COUNT) {
            base = mat::GRASS_0;
            count = mat::GRASS_COUNT;
        } else if (id >= mat::SOIL_0 && id < mat::SOIL_0 + mat::SOIL_COUNT) {
            base = mat::SOIL_0;
            count = mat::SOIL_COUNT;
        } else if (id >= mat::LITTER_0 && id < mat::LITTER_0 + mat::LITTER_COUNT) {
            base = mat::LITTER_0;
            count = mat::LITTER_COUNT;
        } else {
            return id;
        }
        // The same avalanche the device uses, on the piece's own voxel.
        uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 1103515245u +
                     uint32_t(z) * 668265263u;
        h = (h ^ (h >> 13)) * 1274126177u;
        h ^= h >> 16;
        return uint8_t(base + h % uint32_t(count));
    };
    auto at = [&](int x, int y, int z) -> uint8_t {
        if (x < 0 || y < 0 || z < 0 || x >= sx || y >= sy || z >= sz) return mat::AIR;
        // VOXASSET (WORLD) LAYOUT, which is x + z*sx + y*sx*sz and NOT the
        // x + y*sx + z*sx*sy of the raw model struct beside it in vox.h. The
        // two differ only by which axis strides furthest, so getting it wrong
        // does not crash -- it transposes the boulder, which is a great deal
        // harder to notice. ModelTemplate::volume is filled from VoxAsset.
        return vol[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * size_t(sx) * size_t(sz)];
    };
    // WHICH BLOCKS CAN EMIT ANYTHING AT ALL -- see blockSummary. Without the
    // summary every voxel is walked, which on a boulder is 3.2 million of them
    // to change the nine hundred a pick took out.
    int bx = 0, by = 0, bz = 0;
    blockDims(sx, sy, sz, &bx, &by, &bz);
    auto blockAt = [&](int i, int j, int k) -> uint8_t {
        if (i < 0 || j < 0 || k < 0 || i >= bx || j >= by || k >= bz) return BLOCK_EMPTY;
        return (*blocks)[size_t(i) + size_t(k) * size_t(bx) +
                         size_t(j) * size_t(bx) * size_t(bz)];
    };
    auto skipBlock = [&](int i, int j, int k) {
        if (!blocks) return false;
        const uint8_t b = blockAt(i, j, k);
        if (b == BLOCK_EMPTY) return true;   // nothing in it to have a face
        if (b != BLOCK_FULL) return false;
        // Solid, and walled in on all six sides by solid: every voxel in it has
        // six solid neighbours, so not one of them can show a face.
        return blockAt(i - 1, j, k) == BLOCK_FULL && blockAt(i + 1, j, k) == BLOCK_FULL &&
               blockAt(i, j - 1, k) == BLOCK_FULL && blockAt(i, j + 1, k) == BLOCK_FULL &&
               blockAt(i, j, k - 1) == BLOCK_FULL && blockAt(i, j, k + 1) == BLOCK_FULL;
    };

    auto emit = [&](VoxMesh &mm, int x, int y, int z) {
                const uint8_t id = resolved(at(x, y, z), x, y, z);
                if (id == mat::AIR) return;
                const float x0 = float(x) * s, x1 = x0 + s;
                const float y0 = float(y) * s, y1 = y0 + s;
                const float z0 = float(z) * s, z1 = z0 + s;
                if (at(x, y + 1, z) == mat::AIR)
                    mm.addQuad({x0,y1,z0},{x0,y1,z1},{x1,y1,z1},{x1,y1,z0}, id, face::POS_Y);
                if (at(x, y - 1, z) == mat::AIR)
                    mm.addQuad({x0,y0,z0},{x1,y0,z0},{x1,y0,z1},{x0,y0,z1}, id, face::NEG_Y);
                if (at(x + 1, y, z) == mat::AIR)
                    mm.addQuad({x1,y0,z0},{x1,y1,z0},{x1,y1,z1},{x1,y0,z1}, id, face::POS_X);
                if (at(x - 1, y, z) == mat::AIR)
                    mm.addQuad({x0,y0,z0},{x0,y0,z1},{x0,y1,z1},{x0,y1,z0}, id, face::NEG_X);
                if (at(x, y, z + 1) == mat::AIR)
                    mm.addQuad({x0,y0,z1},{x1,y0,z1},{x1,y1,z1},{x0,y1,z1}, id, face::POS_Z);
                if (at(x, y, z - 1) == mat::AIR)
                    mm.addQuad({x0,y0,z0},{x0,y1,z0},{x1,y1,z0},{x1,y0,z0}, id, face::NEG_Z);
    };
    if (solidIx) {
        const size_t plane = size_t(sx) * size_t(sz);
        auto walk = [&](VoxMesh &mm, size_t k0, size_t k1) {
            for (size_t k = k0; k < k1; ++k) {
                const uint32_t i = (*solidIx)[k];
                const int y = int(i / plane);
                const int r = int(i - size_t(y) * plane);
                const int z = r / sx;
                emit(mm, r - z * sx, y, z);
            }
        };
        // IN SLICES, SIDE BY SIDE, THEN JOINED IN ORDER -- so the mesh is the
        // one a single walk makes. A 72 m tree is 650 k triangles, and that was
        // 46 ms of the frame it fell on (user 2026-09-28: "theres hitching
        // right after a tree gets seperated and starts falling").
        const size_t n = solidIx->size();
        const unsigned hw = std::thread::hardware_concurrency();
        const size_t nt = n < 40000 ? 1 : std::min<size_t>(8, hw ? hw : 4);
        if (nt == 1) {
            walk(m, 0, n);
            return m;
        }
        std::vector<VoxMesh> part(nt);
        std::vector<std::thread> pool;
        for (size_t t = 1; t < nt; ++t)
            pool.emplace_back(walk, std::ref(part[t]), n * t / nt, n * (t + 1) / nt);
        walk(part[0], 0, n / nt);
        for (std::thread &th : pool) th.join();
        size_t np = 0, ni = 0, nq = 0;
        for (const VoxMesh &pm : part) { np += pm.position.size(); ni += pm.index.size(); nq += pm.tri.size(); }
        m.position.reserve(np);
        m.index.reserve(ni);
        m.tri.reserve(nq);
        for (const VoxMesh &pm : part) {
            const uint32_t base = uint32_t(m.position.size());
            m.position.insert(m.position.end(), pm.position.begin(), pm.position.end());
            for (const uint32_t ix : pm.index) m.index.push_back(ix + base);
            m.tri.insert(m.tri.end(), pm.tri.begin(), pm.tri.end());
        }
        return m;
    }
    for (int y = 0; y < sy; ++y)
        for (int z = 0; z < sz; ++z) {
            const int bj = y / kBlockVox, bk = z / kBlockVox;
            for (int x = 0; x < sx; ++x) {
                if (blocks && skipBlock(x / kBlockVox, bj, bk)) {
                    // Straight to the end of this block's run along x.
                    x = (x / kBlockVox + 1) * kBlockVox - 1;
                    continue;
                }
                emit(m, x, y, z);
            }
        }
    return m;
}

// -- THE SAME MESH, FASTER (user 2026-09-29: "go ahead and implement
//    everything" -- the boot-time pass) ---------------------------------------
//
// BYTE-IDENTICAL TO THE LOOP IT REPLACED: y, then z, then x, and per voxel the
// six faces in the order +Y -Y +X -X +Z -Z with the same vertex arithmetic.
// What changed is only how it gets there:
//
//   * EMPTY SPACE IS SKIPPED EIGHT BYTES AT A TIME. A tree's box is 1.8% solid
//     (the load report's own figure), so the old loop spent almost all of its
//     1.4 G iterations asking at() -- with its bounds test -- about air.
//   * TWO PASSES: count the faces, reserve exactly, emit. The old loop grew
//     three vectors by doubling -- 81 M tree triangles is ~3 GB written, and
//     the regrowth copied most of it again.
//   * A BIG MODEL IS MESHED IN Y-SLABS SIDE BY SIDE AND JOINED IN ORDER, which
//     is exactly the mesh one walk makes (the rebasing below is the `base` a
//     single walk would have had). The load meshes a batch of models on every
//     core, and a batch used to wait on its one biggest tree meshing alone.
// WHEN A VOXEL OF A TREE'S SNOW COMES (user 2026-10-19: "it needs to be one snow voxel at a time accumulatively"):
// the snow's voxels are mat::SNOW_0..2, the row over the surface they lie on (TreeStream::addSnowStages), and each is
// shown once the cover x 196608 passes this -- its column's (x, z in the model) arrival in the first 70% of the fall,
// then its rows in order. INTEGER, and the tracer's treeSnowMoment (TraceRadiance.slang) is the same arithmetic, so the
// mesher and the tracer never disagree about which of two neighbours comes first.
inline uint32_t treeSnowMoment(int x, int z, int row) {
    uint32_t h = uint32_t(x) * 73856093u ^ uint32_t(z) * 19349663u;
    h = (h ^ (h >> 16)) * 0x7FEB352Du;
    h = (h ^ (h >> 15)) * 0x846CA68Bu;
    h ^= h >> 16;
    const uint32_t arrive = ((h & 0xFFFFu) * 7u) / 10u;   // 0..45874 of 65536
    return 3u * arrive + uint32_t(row) * (65536u - arrive);
}

inline VoxMesh meshAsset(const VoxAsset &a, const std::vector<uint8_t> &idOfEntry, float scale) {
    const float s = scale;
    const int sx = a.sx, sy = a.sy, sz = a.sz;
    VoxMesh m;
    if (sx <= 0 || sy <= 0 || sz <= 0 || a.a.size() < size_t(sx) * size_t(sy) * size_t(sz)) return m;
    // The face records below hold each coordinate in 16 bits -- 6.5 km of
    // voxels, far past anything that is meshed whole.
    if (sx > 0xFFFF || sy > 0xFFFF || sz > 0xFFFF) {
        std::fprintf(stderr, "v2: meshAsset %dx%dx%d is past 65535 voxels on a side -- not meshed\n", sx, sy, sz);
        return m;
    }
    // The resolved id of every palette entry, AIR for "not solid" -- entry 0 is
    // air whatever the table says, exactly as `v != 0 &&` made it before.
    uint8_t lut[256];
    for (int i = 0; i < 256; ++i)
        lut[i] = (i == 0 || size_t(i) >= idOfEntry.size()) ? mat::AIR : idOfEntry[size_t(i)];
    const uint8_t *vol = a.a.data();
    const size_t plane = size_t(sx) * size_t(sz);
    auto solid = [&](int x, int y, int z) -> bool {
        if (x < 0 || y < 0 || z < 0 || x >= sx || y >= sy || z >= sz) return false;
        return lut[vol[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * plane]] != mat::AIR;
    };
    // Visits every solid voxel of [y0, y1) in the original order with its six
    // face bits, +Y first in bit 0.
    auto walk = [&](int y0, int y1, auto &&visit) {
        for (int y = y0; y < y1; ++y)
            for (int z = 0; z < sz; ++z) {
                const uint8_t *row = vol + size_t(z) * size_t(sx) + size_t(y) * plane;
                int x = 0;
                while (x < sx) {
                    if (x + 8 <= sx) {
                        uint64_t w;
                        std::memcpy(&w, row + x, 8);
                        if (w == 0) {
                            x += 8;
                            continue;
                        }
                    }
                    const uint8_t v = row[x];
                    const uint8_t id = lut[v];
                    if (id != mat::AIR) {
                        // A TREE'S SNOW COMES A VOXEL AT A TIME (user 2026-10-19: "it needs to be one snow voxel at a time
                        // accumulatively"): its voxels (mat::SNOW_0..2, which no model colour reaches but the trees'
                        // forced snow -- TreeStream::addSnowStages) are shown by the tracer only from their own moment
                        // (treeSnowMoment), so a face is hidden only by a neighbour that is ALWAYS there when it is:
                        // the bough keeps its face under snow not yet come, and of two snow voxels side by side only
                        // the one that comes FIRST keeps its face between them (user, same day: "some voxels seem to be
                        // missing sides") -- the later one is never seen without it, and no two faces share a plane
                        const bool selfSnow = isSnow(id);
                        const uint32_t selfAt = selfSnow ? treeSnowMoment(x, z, id - mat::SNOW_0) : 0u;
                        auto covers = [&](int X, int Y, int Z) -> bool {
                            if (!solid(X, Y, Z)) return false;
                            const uint8_t n = lut[vol[size_t(X) + size_t(Z) * size_t(sx) + size_t(Y) * plane]];
                            if (!isSnow(n)) return true;    // the wood, the stone: always there
                            if (!selfSnow) return false;    // snow over the wood: the wood keeps its face
                            return selfAt >= treeSnowMoment(X, Z, n - mat::SNOW_0);
                        };
                        unsigned f = 0;
                        if (!covers(x, y + 1, z)) f |= 1u;
                        if (!covers(x, y - 1, z)) f |= 2u;
                        if (!covers(x + 1, y, z)) f |= 4u;
                        if (!covers(x - 1, y, z)) f |= 8u;
                        if (!covers(x, y, z + 1)) f |= 16u;
                        if (!covers(x, y, z - 1)) f |= 32u;
                        if (f) visit(x, y, z, id, f);
                    }
                    ++x;
                }
            }
    };
    // Pass one records every voxel that shows a face -- x, y, z 16 bits each,
    // the id and the six bits -- and counts the quads; pass two reserves
    // exactly and emits from the records, so the neighbour tests run once.
    // A record is 8 bytes against the 76 its quads cost, so this is small.
    auto slab = [&](VoxMesh &mm, int y0, int y1) {
        size_t quads = 0;
        std::vector<uint64_t> rec;
        walk(y0, y1, [&](int x, int y, int z, uint8_t id, unsigned f) {
            for (unsigned b = f; b; b &= b - 1u) ++quads;
            rec.push_back(uint64_t(uint16_t(x)) | uint64_t(uint16_t(y)) << 16 | uint64_t(uint16_t(z)) << 32 |
                          uint64_t(id) << 48 | uint64_t(f) << 56);
        });
        mm.position.reserve(quads * 4);
        mm.index.reserve(quads * 6);
        mm.tri.reserve(quads * 2);
        for (const uint64_t r : rec) {
            const int x = int(r & 0xFFFFu), y = int((r >> 16) & 0xFFFFu), z = int((r >> 32) & 0xFFFFu);
            const uint8_t id = uint8_t((r >> 48) & 0xFFu);
            const unsigned f = unsigned(r >> 56);
            const float x0 = float(x) * s, x1 = x0 + s;
            const float y0f = float(y) * s, y1f = y0f + s;
            const float z0 = float(z) * s, z1 = z0 + s;
            // Wound counter-clockwise seen from outside, so the winding and
            // the stored direction agree about which way is out.
            if (f & 1u)
                mm.addQuad({x0, y1f, z0}, {x0, y1f, z1}, {x1, y1f, z1}, {x1, y1f, z0}, id, face::POS_Y);
            if (f & 2u)
                mm.addQuad({x0, y0f, z0}, {x1, y0f, z0}, {x1, y0f, z1}, {x0, y0f, z1}, id, face::NEG_Y);
            if (f & 4u)
                mm.addQuad({x1, y0f, z0}, {x1, y1f, z0}, {x1, y1f, z1}, {x1, y0f, z1}, id, face::POS_X);
            if (f & 8u)
                mm.addQuad({x0, y0f, z0}, {x0, y0f, z1}, {x0, y1f, z1}, {x0, y1f, z0}, id, face::NEG_X);
            if (f & 16u)
                mm.addQuad({x0, y0f, z1}, {x1, y0f, z1}, {x1, y1f, z1}, {x0, y1f, z1}, id, face::POS_Z);
            if (f & 32u)
                mm.addQuad({x0, y0f, z0}, {x0, y1f, z0}, {x1, y1f, z0}, {x1, y0f, z0}, id, face::NEG_Z);
        }
    };
    // 2 M voxels is a mid tree's box and a few ms of walking; below it a
    // thread costs more than it buys.
    const size_t cells = plane * size_t(sy);
    const unsigned hw = std::thread::hardware_concurrency();
    const int nt = (cells < (size_t(2) << 20) || sy < 16) ? 1 : mini(mini(8, int(hw ? hw : 4u)), sy / 8);
    if (nt <= 1) {
        slab(m, 0, sy);
        return m;
    }
    std::vector<VoxMesh> part(static_cast<size_t>(nt));
    {
        std::vector<std::thread> pool;
        for (int t = 1; t < nt; ++t)
            pool.emplace_back([&, t] { slab(part[size_t(t)], sy * t / nt, sy * (t + 1) / nt); });
        slab(part[0], 0, sy / nt);
        for (std::thread &th : pool) th.join();
    }
    size_t np = 0, ni = 0, nq = 0;
    for (const VoxMesh &pm : part) np += pm.position.size(), ni += pm.index.size(), nq += pm.tri.size();
    m.position.reserve(np);
    m.index.reserve(ni);
    m.tri.reserve(nq);
    for (const VoxMesh &pm : part) {
        const uint32_t base = uint32_t(m.position.size());
        m.position.insert(m.position.end(), pm.position.begin(), pm.position.end());
        for (const uint32_t ix : pm.index) m.index.push_back(ix + base);
        m.tri.insert(m.tri.end(), pm.tri.begin(), pm.tri.end());
    }
    return m;
}

// ---------------------------------------------------------------------------
// ONE BLOCK OF A BIG ASSET, MESHED AGAINST THE WHOLE OF IT.
//
// meshAsset's sibling, and the difference is the only interesting thing about
// it: the LOOP runs over the block, and the NEIGHBOUR TEST reads the full grid.
// Mesh a block as an asset in its own right and every one of its six faces
// comes out walled, because the voxels on the other side of the cut are simply
// not in the asset -- 128 blocks of a map would gain the surface area of 128
// boxes, all of it buried inside solid rock and all of it traced.
//
// WHY BLOCKS AT ALL: a bullet takes a chip out of the level, and the level is
// 136 M cells that take 383 ms to mesh in one piece. Nothing can carve that.
// Cut into 64-voxel columns it is 3-4 ms for the block the round hit, which a
// weapon can afford. See World::carveLevel.
//
// Vertices are RELATIVE to the block's own corner, so the instance transform
// places it -- exactly as every other asset in this engine is placed.
// ---------------------------------------------------------------------------
inline VoxMesh meshAssetBlock(const VoxAsset &a, const std::vector<uint8_t> &idOfEntry, float scale,
                              int bx0, int by0, int bz0, int bsx, int bsy, int bsz) {
    VoxMesh m;
    const float s = scale;
    auto solid = [&](int x, int y, int z) -> bool {
        const uint8_t v = a.at(x, y, z);      // at() answers 0 outside the grid
        return v != 0 && idOfEntry[v] != mat::AIR;
    };
    const int x1e = mini(bx0 + bsx, a.sx), y1e = mini(by0 + bsy, a.sy), z1e = mini(bz0 + bsz, a.sz);
    for (int y = by0; y < y1e; ++y)
        for (int z = bz0; z < z1e; ++z)
            for (int x = bx0; x < x1e; ++x) {
                const uint8_t v = a.at(x, y, z);
                if (!v) continue;
                const uint8_t id = idOfEntry[v];
                if (id == mat::AIR) continue;
                const float x0 = float(x - bx0) * s, x1 = x0 + s;
                const float y0 = float(y - by0) * s, y1 = y0 + s;
                const float z0 = float(z - bz0) * s, z1 = z0 + s;
                if (!solid(x, y + 1, z))
                    m.addQuad({x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, id,
                              face::POS_Y);
                if (!solid(x, y - 1, z))
                    m.addQuad({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}, id,
                              face::NEG_Y);
                if (!solid(x + 1, y, z))
                    m.addQuad({x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1}, id,
                              face::POS_X);
                if (!solid(x - 1, y, z))
                    m.addQuad({x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, id,
                              face::NEG_X);
                if (!solid(x, y, z + 1))
                    m.addQuad({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, id,
                              face::POS_Z);
                if (!solid(x, y, z - 1))
                    m.addQuad({x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {x1, y0, z0}, id,
                              face::NEG_Z);
            }
    return m;
}

// ...AND A LEVEL'S BLOCK OFF ITS SPARSE GRID (user 2026-11-10, earth.bat: "expand the map by 4x"): the same quads as
// meshAssetBlock, but only the 16^3 bricks that hold anything are walked -- a city block's column is mostly sky.
inline VoxMesh meshSparseBlock(const SparseAsset &a, const std::vector<uint8_t> &idOfEntry, float scale,
                               int bx0, int by0, int bz0, int bsx, int bsy, int bsz) {
    VoxMesh m;
    const float s = scale;
    auto solid = [&](int x, int y, int z) -> bool {
        const uint8_t v = a.at(x, y, z);      // at() answers 0 outside the grid
        return v != 0 && idOfEntry[v] != mat::AIR;
    };
    const int x1e = mini(bx0 + bsx, a.sx), y1e = mini(by0 + bsy, a.sy), z1e = mini(bz0 + bsz, a.sz);
    constexpr int B = SparseGrid::kB;
    // GREEDY, A BRICK AT A TIME (2026-11-10: Times Square's 100 m was 34.6 M triangles, 1.8 GB of BLAS -- every voxel face
    // two triangles; 4x the map would not fit a 12 GB card). Each face direction, each of the brick's 16 slices: the faces
    // there as a 16 x 16 mask of material ids, merged into the fewest rectangles of one id. The corners of each merged
    // quad are the one-voxel quad's (the same order and winding), only longer -- the shading keys on the hit point's
    // voxel (VoxelKey.slang), not on the triangle, so nothing downstream can tell.
    // dir: 0 +Y, 1 -Y, 2 +X, 3 -X, 4 +Z, 5 -Z; the normal axis n, the slice's own axes (u, v) -- see quad() below
    static const int kN[6] = {1, 1, 0, 0, 2, 2}, kU[6] = {0, 0, 2, 2, 0, 0}, kV[6] = {2, 2, 1, 1, 1, 1};
    static const int kS[6] = {1, -1, 1, -1, 1, -1};
    for (int gy = by0 / B; gy * B < y1e; ++gy)
        for (int gz = bz0 / B; gz * B < z1e; ++gz)
            for (int gx = bx0 / B; gx * B < x1e; ++gx) {
                const uint8_t *d = a.a.brickData(gx, gy, gz);
                if (!d) continue;
                const int o[3] = {gx * B, gy * B, gz * B};
                auto idAt = [&](int lx, int ly, int lz) -> uint8_t {   // (the brick's own cell, as a material id)
                    const uint8_t v = d[size_t(SparseGrid::cell(lx, ly, lz))];
                    return v ? idOfEntry[v] : uint8_t(mat::AIR);
                };
                auto solidG = [&](int x, int y, int z) -> bool {    // (any cell, the brick's own read directly)
                    if (x >= o[0] && x < o[0] + B && y >= o[1] && y < o[1] + B && z >= o[2] && z < o[2] + B)
                        return idAt(x - o[0], y - o[1], z - o[2]) != mat::AIR;
                    return solid(x, y, z);
                };
                uint8_t mask[B][B];
                for (int dir = 0; dir < 6; ++dir) {
                    const int n = kN[dir], u = kU[dir], v = kV[dir], sg = kS[dir];
                    for (int t = 0; t < B; ++t) {
                        bool any = false;
                        for (int jv = 0; jv < B; ++jv)
                            for (int iu = 0; iu < B; ++iu) {
                                int l[3];
                                l[n] = t, l[u] = iu, l[v] = jv;
                                const int x = o[0] + l[0], y = o[1] + l[1], z = o[2] + l[2];
                                uint8_t id = mat::AIR;
                                if (x >= bx0 && x < x1e && y >= by0 && y < y1e && z >= bz0 && z < z1e) {
                                    id = idAt(l[0], l[1], l[2]);
                                    if (id != mat::AIR) {
                                        int q[3] = {x, y, z};
                                        q[n] += sg;
                                        if (solidG(q[0], q[1], q[2])) id = mat::AIR;
                                    }
                                }
                                mask[jv][iu] = id;
                                any = any || id != mat::AIR;
                            }
                        if (!any) continue;
                        for (int jv = 0; jv < B; ++jv)
                            for (int iu = 0; iu < B;) {
                                const uint8_t id = mask[jv][iu];
                                if (id == mat::AIR) {
                                    ++iu;
                                    continue;
                                }
                                int w = 1;
                                while (iu + w < B && mask[jv][iu + w] == id) ++w;
                                int h = 1;
                                for (; jv + h < B; ++h) {
                                    bool row = true;
                                    for (int k = 0; k < w && row; ++k) row = mask[jv + h][iu + k] == id;
                                    if (!row) break;
                                }
                                for (int hh = 0; hh < h; ++hh)
                                    for (int k = 0; k < w; ++k) mask[jv + hh][iu + k] = mat::AIR;
                                // the rectangle's box, in the block's own metres
                                int lo[3], hi[3];
                                lo[n] = o[n] + t, hi[n] = o[n] + t + 1;
                                lo[u] = o[u] + iu, hi[u] = o[u] + iu + w;
                                lo[v] = o[v] + jv, hi[v] = o[v] + jv + h;
                                const float x0 = float(lo[0] - bx0) * s, x1 = float(hi[0] - bx0) * s;
                                const float y0 = float(lo[1] - by0) * s, y1 = float(hi[1] - by0) * s;
                                const float z0 = float(lo[2] - bz0) * s, z1 = float(hi[2] - bz0) * s;
                                switch (dir) {
                                case 0: m.addQuad({x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, id, face::POS_Y); break;
                                case 1: m.addQuad({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}, id, face::NEG_Y); break;
                                case 2: m.addQuad({x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1}, id, face::POS_X); break;
                                case 3: m.addQuad({x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}, id, face::NEG_X); break;
                                case 4: m.addQuad({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}, id, face::POS_Z); break;
                                default: m.addQuad({x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}, {x1, y0, z0}, id, face::NEG_Z); break;
                                }
                                iu += w;
                            }
                    }
                }
            }
    return m;
}

// ---------------------------------------------------------------------------
// The terrain
//
// A heightfield, so the world is a pure function of (i, j) and never has to be
// stored: one integer height and one surface material per column.
// ---------------------------------------------------------------------------
// One chunk is this many voxel columns on a side. 256 columns is 25.6 m, which
// is the balance the numbers actually push you to: big enough that a chunk's
// build amortises the fixed cost of an acceleration structure, small enough
// that meshing one is a few tens of milliseconds and the ring around the camera
// can be extended a chunk at a time without a visible hitch.
constexpr int CHUNK_VOX = 256;
constexpr float CHUNK_M = float(CHUNK_VOX) * VOXEL_M;

// Floor division and modulo that stay correct at negative coordinates -- the
// world runs in both directions from the origin, and C's truncating / and %
// fold the negative side onto the positive one, which puts a seam through 0.
inline int floorDiv(int a, int b) { return (a >= 0) ? a / b : -(((-a) + b - 1) / b); }


inline int floorMod(int a, int b) { const int m = a % b; return m < 0 ? m + b : m; }

// ---------------------------------------------------------------------------
// One memo per noise CALL SITE in the terrain.
//
// Meshing walks the chunk in rows, and a row of 10 cm columns crosses a lattice
// cell of the coarsest octave about every eight hundred samples -- so the four
// corner hashes of every octave are, overwhelmingly, the same four numbers as
// last column. This is where they are kept. See NoiseCell in noise.h for why it
// is bit-exact and why that matters here in particular.
//
// One per site rather than one shared: a memo checks the cell before trusting
// it, so sharing would still be CORRECT, it would simply miss every time and
// pay a branch for the privilege.
// ---------------------------------------------------------------------------
// WHERE A MODEL STANDS, in world column coordinates (it lived in chunks.h with
// the mesher; kept when the terrain went, 2026-10-09: build mode's structures
// and the fell marks still describe a model's place this way).
struct Placement {
    int kind;   // 0 pine, 1 rock, 2 flower, 3 mushroom, 4 pinecone
    int index;  // which model of that kind
    int ci, cj;  // world column
    int h;       // ground height there, in voxels
    int yaw;     // quarter turns
    uint32_t cell;  // hash stream for tint and sink
    int yOff = 0;       // voxels ABOVE the model's own base (a perched cone)
    int extraSink = 0;  // voxels BELOW decorSink's sink, so no underside shows
};

struct TerrainMemo {
    FbmMemo warpX, warpZ, roll, swell, basin, fine;  // heightM, the pine's own
    FbmMemo detail;  // the sub-metre roughness laid over measured ground
    FbmMemo rough;   // ...and the PER-CLASS roughness, which is not the same thing
    // THE BIRCH'S ROLL AND SWELL ARE ITS OWN NOW, and only a column inside
    // the seam ever asks for them alongside the pine's -- see heightM. They
    // replace the ridge memo rather than adding to the struct, the ridged
    // octave having gone with it.
    FbmMemo birchRoll, birchSwell;
    // ...and the oak's, on the same terms: only a column inside a seam ever
    // asks for a second wood's field alongside its own.
    FbmMemo oakA, oakB;
    // ...and the DESERT's two, on exactly those terms. Sharing the pine's roll
    // and swell would have been free everywhere except the one place it
    // matters: a column in the pine|desert seam asks BOTH fields at the same
    // point, and an fbm memo is a cache keyed on nothing -- the second caller
    // would be handed the first one's value.
    FbmMemo duneA, duneB;
    // ...and the RIPPLE that is laid over them -- see duneHeight. Its own for
    // the same reason, and doubly so: it is the one octave in the terrain
    // asked at a sub-metre stride, so a memo it shared would miss every time.
    FbmMemo duneR;
    FbmMemo stand, litter, grassMask;                       // topMaterial
    FbmMemo petal;   // ...and the fallen blossom, which is litter's twin
    // The tall-grass field had an FbmMemo here. It is a jittered site lattice
    // now (see tuftAt), which is hashes alone -- no noise, nothing to cache.
    FbmMemo bankGrain;                                      // bankShaped
};

// ---------------------------------------------------------------------------
// The working storage a chunk is meshed through -- ONE PER WORKER, not one per
// chunk.
//
// These three grids never leave meshChunk: they are filled, read by the quad
// loops, and dropped. Allocating them per chunk cost about 400 KB of malloc and
// free every time -- and, less obviously but worse, 400 KB of value
// initialisation that the fill loops immediately overwrote. A worker meshes
// thousands of chunks over a walk, so that is the same four hundred kilobytes
// zeroed and thrown away thousands of times to hold numbers that were about to
// be written anyway.
//
// Reusing them across chunks is safe for a reason worth stating: every element
// is written before it is read, on every chunk. The heights and materials are
// filled over their whole padded extent, and the strand rows now assign zero on
// the paths that used to `continue` -- so there is no stale value from the last
// chunk that anything can see. resize() is a no-op after the first call, which
// is where the zeroing went.
//
// THE MEMO COMES ALONG, and reusing that is safe for a different reason: it is
// a cache that validates itself. Every lookup compares the cell it wants
// against the cell it holds, so an entry left over from the previous chunk is
// either genuinely the right cell -- which happens at the shared edge, and is
// then a free hit -- or a miss that recomputes. It cannot be wrong.
//
// HEIGHTS ARE int16. The field runs from about -10 voxels in a cut basin to
// about 940 at the top of the relief, against a range of +-32767, so the margin
// is three orders of magnitude and the assert below is there to notice if the
// amplitudes in heightM are ever raised far enough to matter. Halving the array
// is worth having in the slope pass, which reads four neighbours per column and
// is the one loop here whose speed is a question of how much of the grid is in
// cache.
// ---------------------------------------------------------------------------
struct ChunkScratch {
    TerrainMemo memo;
    std::vector<int16_t> h;    // padded by two: a slope reaches one past a material
    std::vector<uint8_t> top;  // padded by one
    std::vector<uint8_t> sr;   // padded by one
};

// ---------------------------------------------------------------------------
// WHICH WOOD THIS IS.
//
// One field, read in three places -- the height field, the surface material,
// and which tree the scatter plants. Everything else in the engine is biome
// blind: the chunk mesher, the colliders, the perch system that hangs things in
// crowns, the streamer and the whole renderer never ask.
//
// That is deliberate and it is why this is an enum on the terrain rather than a
// second world class. The two woods differ in their LANDFORM and their PALETTE,
// not in how a voxel becomes a triangle.
// ---------------------------------------------------------------------------
// -- WHICH WOODS A SPECIES LIVES IN, as a set. See VoxelTerrain::woodBit.
//
// One bit per band so a table can say "both broadleaf bands" (kWoodBroad),
// which is what the mouse, the grass snake and the frog all want and which no
// single index can express.
inline constexpr uint8_t kWoodPine = 1u;
inline constexpr uint8_t kWoodBirch = 2u;
inline constexpr uint8_t kWoodOak = 4u;
// THE CHERRY IS A BROADLEAF BAND AND IS IN kWoodBroad. It is the oak wood with
// pink crowns and its own two species (see Butterflies and Birds), so anything
// that lives in "the broadleaf woods" lives there too -- the mouse, the grass
// snake and the frog all carry kWoodBroad and all belong in a cherry orchard
// for exactly the reasons they belong in an oak one.
inline constexpr uint8_t kWoodCherry = 8u;
// ...AND THE DESERT, WHICH IS NOT A WOOD AND IS NOT IN kWoodBroad.
//
// Every other entry here names a stand of trees and the bits are read by life
// tables meaning "which forest does this animal live in". The desert is the
// first band that is none of them: nothing that gates on kWoodBroad or
// kWoodPine belongs on open sand, and leaving it out of both is what makes
// "the forest life is not here" the default rather than a list of exceptions.
inline constexpr uint8_t kWoodDesert = 16u;
// ...AND THE ARCTIC, WHICH IS NOT A WOOD EITHER (user 2026-09-26). Ice, sea
// and bare rock: no tree grows in it and no forest animal belongs in it, so it
// is in no forest mask -- which, as with the desert, makes "the forest life is
// not here" the default rather than a list of exceptions. Its one animal, the
// penguin, names this bit and nothing else does.
inline constexpr uint8_t kWoodArctic = 32u;
// ...AND THE CYPRESS SWAMP (Lake Fausse Pointe, 2026-09-28): a WOOD, and a
// broadleaf one -- the frog, the snake, the armadillo and the mouse live in
// the Atchafalaya -- so it joins the forest masks below.
inline constexpr uint8_t kWoodSwamp = 64u;
// ...AND THE ISLAND (Sanibel, Florida, 2026-10-01): palms, mangroves and the
// Gulf beach, in NO forest mask -- its roster is named by this bit, so no
// Sierra or Minnesota creature turns up on it by default. The LAST bit.
inline constexpr uint8_t kWoodTropics = 128u;
inline constexpr uint8_t kWoodBroad = kWoodBirch | kWoodOak | kWoodCherry | kWoodSwamp;
inline constexpr uint8_t kWoodAll =
    kWoodPine | kWoodBirch | kWoodOak | kWoodCherry | kWoodDesert | kWoodArctic | kWoodSwamp | kWoodTropics;
// -- ...AND "EVERY WOOD", WHICH IS NO LONGER THE SAME SET -------------------
//
// kWoodAll does double duty: it is the full mask AND the sentinel every life
// gate tests for ("anywhere -- do not even ask the terrain"). Both readings
// were the same set while every band was a forest. The desert broke that, and
// broke it SILENTLY: the rows that say kWoodAll say it to mean "in any wood",
// and on the day the sand appeared they went on meaning "and in the sand".
//
// The first render of Death Valley had five rabbits, five skunks and six worms
// marching over it.
//
// So the two readings get two names. kWoodAll stays the full mask and the
// sentinel; a population that lives in the trees says THIS, pays one call to
// woodBit per candidate site, and is refused on the dunes.
//
// v1 has the same rule and states it the other way round -- every forest
// creature takes the `dmS > BIO_FOREST` end of its spawn gate, which is
// "refuse if there is any sand here at all".
inline constexpr uint8_t kWoodForest = kWoodPine | kWoodBirch | kWoodOak | kWoodCherry | kWoodSwamp;
// -- ...AND "EVERY WOOD THAT IS NOT IN BLOSSOM", 2026-09-19 ----------------
//
// (user: "remove all life that isnt pink in the cherry forest. only the worm,
//  pink bird, flamingos and pink butterflies should be in the cherry forest".)
//
// THE THIRD READING OF "all the woods", and it arrives for the same reason the
// second did: a band appeared that the existing mask silently included. The
// cherry wood is a forest, so kWoodForest is true of it and every rabbit,
// skunk, firefly, ant and ladybug in the engine belonged there.
//
// The blossom's roster is a SHORT LIST rather than a long one, which is why
// this is a mask and not four exclusions: four species are named in, and
// everything else in the engine asks for this instead.
//
// v1 reaches the same place from its own side -- its cherry band is a
// sub-region of the oak and every ground creature's spawn gate carries
// `cherryM(sx, sz) < BIO_DESERT` to stay out of it.
inline constexpr uint8_t kWoodGreen = kWoodPine | kWoodBirch | kWoodOak | kWoodSwamp;
// The two broadleaf woods WITHOUT the blossom -- the frog, the grass snake and
// the mouse, which were kWoodBroad and so were in the cherry by inclusion.
inline constexpr uint8_t kWoodBroadGreen = kWoodBirch | kWoodOak | kWoodSwamp;

enum class Biome : uint8_t {
    Pine,   // the original: high relief, ridges, basins, a needle floor
    Birch,  // low rounded hills, one light green everywhere, beehives
    // -- ...AND THE OAK, IMPORTED FROM v1 (user 2026-09-16) -----------------
    //
    // A THIRD KIND OF PLACE, not a third set of trees in one of the first two.
    // v1 gives its oak forest its own mask (oakM), its own height field (oakH)
    // and its own floor, and the shape of the wood is what makes it read as
    // somewhere else: a pine is a spire and a birch is a column, and an oak is
    // WIDER THAN IT IS TALL. Measured off the seven models --
    //
    //     oak_1   2.1 m tall,  3.4 m across   (a bush)
    //     oak_4  10.7 m tall,  8.9 m across
    //     oak_7  17.1 m tall, 17.0 m across
    //
    // -- against birches that are 18 to 30 m of near-vertical trunk. A stand of
    // oaks closes overhead rather than striping the view.
    Oak,
    // -- ...AND THE CHERRY, WHICH IS THE OAK IN BLOSSOM --------------------
    //
    // (user 2026-09-19: "create a cherry forest biome. have it be identical to
    //  the oak forest biome. the difference is the life and the trees leaves
    //  are pink instead of green", then "the cherry forest uses the same trees
    //  as the oak forest, except recolor them to pink".)
    //
    // NOT A THIRD KIND OF PLACE, and that is the point of it. Every other entry
    // here brings its own landform, its own waterline and its own floor; this
    // one brings a palette and two species. VoxelTerrain::woodWeights folds its
    // weight into the oak's, so the ground under a cherry orchard is the oak's
    // ground by construction rather than by being tuned to match it.
    //
    // v1 keeps its cherries as a sub-region INSIDE its oak mask for the same
    // reason. A band of its own is the one difference, and it buys somewhere
    // for /locate to send you.
    Cherry,
    // -- ...AND THE DESERT, v1's OPEN SAND -------------------------------
    //
    // (user 2026-09-19: "import the desert assets from v1 ... basically create
    //  the desert biome now.")
    //
    // THE ONE BAND THAT IS NOT A FOREST. Every other entry here is a stand of
    // trees over the same broadleaf or conifer floor; this one has its own
    // landform (dunes), its own floor (sand), no water at all and no forest
    // life. v1 keeps it as a mask rather than a band and gates thirteen
    // scatters on it one at a time -- ferns, mushrooms, pinecones, twigs,
    // logs, boulders -- and the note on every one of them is the same
    // sentence: this is pine-forest litter.
    //
    // HERE IT FALLS OUT OF THE WEIGHTS INSTEAD. woodWeights leaves the desert
    // OUT of the three-way view, so through the sand the three wood weights
    // sum to zero and every density that lerps on them is already zero. The
    // forest thins into the rim and stops, with no gate written anywhere.
    Desert,
    // -- ...AND THE ARCTIC, WHICH IS MEASURED ANTARCTICA ---------------------
    //
    // (user 2026-09-26: "create a new biome called the arctic ... get real data
    //  from earth from somewhere in the artic. I want to have alot of water and
    //  glaciers ... a place where penguins naturally live ... obeys the same
    //  biome rules as everything else ... the player automatically spawns in
    //  the arctic now.")
    //
    // PENGUINS DO NOT LIVE IN THE ARCTIC, so the two halves of that ask point
    // at opposite poles. The ground is ANTARCTIC and the biome keeps the name
    // it was asked for. Since the afternoon of the same day ("gather new data
    // for the arctic, I dont like the layout") it is DECEPTION ISLAND in the
    // South Shetlands -- the flooded caldera of Port Foster, Whalers Bay, a
    // chinstrap colony at Baily Head -- set whole into every arctic piece of
    // the puzzle. See VoxelTerrain::carveWorld.
    //
    // THE DESERT'S SHAPE, NOT THE CHERRY'S: its own floor (ice, snow, rock),
    // its own water (the island's sea), no forest life, and OUT of the
    // three-way view, so every forest density falls to zero through it with
    // no gate written.
    Arctic,
};

// ---------------------------------------------------------------------------
// THE EDIT LAYER -- the world is procedural(seed) + edits, and this is the
// second term.
//
// AN UNTOUCHED WORLD IS ZERO BYTES. Only voxels somebody has actually changed
// are stored, keyed by world voxel coordinate, so a forest nobody has swung at
// costs nothing at all. That is what makes this affordable where a full mutable
// grid was not: the previous attempts sized storage by the WORLD, and this one
// sizes it by the DAMAGE.
//
// PUBLISHED BY COPY, NEVER MUTATED IN PLACE. The mesher runs on worker threads
// and must never observe a half-written edit. A swing builds the chunk's new
// edit set on the main thread and publishes it as a shared_ptr<const>; a worker
// takes that pointer under a brief lock and then reads it with no lock at all.
// An edit is rare and a mesh is not, so the contention sits on the rare side.
// ---------------------------------------------------------------------------
struct ChunkEdits {
    // World voxel -> material. mat::AIR is a hole somebody dug.
    std::unordered_map<uint64_t, uint8_t> vox;
    // The columns touched, each with the y span worth re-examining. meshChunk
    // voxel-meshes exactly these and leaves every other column on the fast
    // heightmap path -- see the note over the voxel pass.
    std::unordered_map<uint64_t, std::pair<int, int>> col;

    // -----------------------------------------------------------------------
    // THE BOUNDING BOX OF THE EDITED COLUMNS, IN WORLD VOXELS.
    //
    // (user 2026-09-17: "when tilling the land, the terrain glitches out".)
    //
    // THE GROUND PATCH ASKED THE WRONG QUESTION AND IT COST 25 ms A REBUILD.
    // World::groundPatch skips its fifteen-neighbour sweep where nothing has
    // been dug, and it decided that per CHUNK -- but a chunk is hundreds of
    // cells and a hoe bite is one, so the first till turned the sweep back on
    // for the whole chunk and every cell in it paid the lookups again. MEASURED
    // over the same walk, with and without the hoe in hand:
    //
    //     sampling   2-4 ms, 4 rebuilds      ->   20-31 ms, 35 rebuilds
    //
    // -- 25 ms landing on the frame of every swing, and that is what "the
    // terrain glitches out" is: a stall, not a hole.
    //
    // A BOX IS THE RIGHT GRANULARITY. Four ints, exact for the one shape an
    // edit ever has (a disc or a sphere), and it answers "is this 4x4 cell
    // anywhere near an edit" in four comparisons instead of sixteen hash
    // lookups. It is never SHRUNK -- a revert leaves it as it was, which costs
    // a sweep over ground that no longer needs one and can never miss one that
    // does.
    int ei0 = INT_MAX, ej0 = INT_MAX, ei1 = INT_MIN, ej1 = INT_MIN;

    void noteColumn(int i, int j) {
        if (i < ei0) ei0 = i;
        if (j < ej0) ej0 = j;
        if (i > ei1) ei1 = i;
        if (j > ej1) ej1 = j;
    }
    // Does [a0,a1] x [b0,b1] (world voxels) touch anything edited here?
    bool touchesRect(int a0, int b0, int a1, int b1) const {
        return ei0 <= ei1 && a1 >= ei0 && a0 <= ei1 && b1 >= ej0 && b0 <= ej1;
    }

    static uint64_t vkey(int i, int j, int y) {
        return (uint64_t(uint32_t(i) & 0x1fffffu) << 42) |
               (uint64_t(uint32_t(j) & 0x1fffffu) << 21) |
               uint64_t(uint32_t(y) & 0x1fffffu);
    }
    static uint64_t ckey(int i, int j) {
        return (uint64_t(uint32_t(i) & 0x1fffffu) << 21) | uint64_t(uint32_t(j) & 0x1fffffu);
    }
    bool voxel(int i, int j, int y, uint8_t *out) const {
        const auto it = vox.find(vkey(i, j, y));
        if (it == vox.end()) return false;
        *out = it->second;
        return true;
    }
    bool column(int i, int j, int *lo, int *hi) const {
        const auto it = col.find(ckey(i, j));
        if (it == col.end()) return false;
        *lo = it->second.first;
        *hi = it->second.second;
        return true;
    }
};

// The edit sets of every chunk that has any, and the one thing that writes them.
class EditStore {
  public:
    // -----------------------------------------------------------------------
    // FORGET EVERY EDIT THE PLAYER HAS MADE.
    //
    // (user 2026-09-17: "let me press q to refresh the game" -- G, in the end.)
    //
    // Every pit, every tilled bed, every planted seed. The generator is a pure
    // function of (x, z), so the wood that comes back is the one it always
    // described -- this map IS the difference between the world as generated
    // and the world as played in, and dropping it is the whole of a reload.
    //
    // THE CHUNKS HAVE TO GO WITH IT. A meshed chunk already has these edits
    // baked into its geometry, so clearing this alone would leave every hole on
    // screen until something happened to re-mesh it. See World::reloadWorld,
    // which is the only caller and does both.
    void clear() {
        std::lock_guard<std::mutex> lk(mx_);
        byChunk_.clear();
        rev_.fetch_add(1, std::memory_order_release);
    }
    // BUMPED ON EVERY WRITE, so a reader can remember "this chunk has no
    // edits" without taking the lock per question -- see ColumnCache. Read
    // without the lock: a stale value only means one more trip to get().
    uint64_t revision() const { return rev_.load(std::memory_order_acquire); }

    std::shared_ptr<const ChunkEdits> get(int cx, int cz) const {
        std::lock_guard<std::mutex> lk(mx_);
        const auto it = byChunk_.find(ChunkEdits::ckey(cx, cz));
        return it == byChunk_.end() ? nullptr : it->second;
    }

    // Take a bite of radius r (in voxels) out of the world at a voxel centre,
    // and report which chunks now need re-meshing. COPY ON WRITE: each touched
    // chunk's set is copied, added to, and republished, so any worker already
    // reading the old one keeps a consistent view until it finishes.
    std::vector<std::pair<int, int>> carve(int ci, int cj, int cy, int r) {
        std::map<std::pair<int, int>, std::shared_ptr<ChunkEdits>> touched;
        const int r2 = r * r;
        std::lock_guard<std::mutex> lk(mx_);
        for (int dy = -r; dy <= r; ++dy)
            for (int dj = -r; dj <= r; ++dj)
                for (int di = -r; di <= r; ++di) {
                    if (di * di + dj * dj + dy * dy > r2) continue;
                    const int i = ci + di, j = cj + dj, y = cy + dy;
                    // A HOLE IS VISIBLE FROM THE CHUNK NEXT DOOR. The rock
                    // beside it needs a face pointing in, and that rock may
                    // belong to another chunk -- which has its own edit set and
                    // would otherwise never learn the hole exists. So each
                    // carved voxel is published to every chunk whose column
                    // ring reaches it, and each of those columns is marked for
                    // the voxel pass. Nine writes at a chunk seam, one anywhere
                    // else, and no seam left open either way.
                    for (int rj = -1; rj <= 1; ++rj)
                        for (int ri = -1; ri <= 1; ++ri) {
                            const int ni = i + ri, nj = j + rj;
                            const int cx = floorDiv(ni, CHUNK_VOX), cz = floorDiv(nj, CHUNK_VOX);
                            auto &slot = touched[{cx, cz}];
                            if (!slot) {
                                const auto it = byChunk_.find(ChunkEdits::ckey(cx, cz));
                                slot = it == byChunk_.end()
                                           ? std::make_shared<ChunkEdits>()
                                           : std::make_shared<ChunkEdits>(*it->second);
                            }
                            slot->vox[ChunkEdits::vkey(i, j, y)] = mat::AIR;
                            slot->noteColumn(ni, nj);
                    auto &span = slot->col[ChunkEdits::ckey(ni, nj)];
                            if (span.first == 0 && span.second == 0) span = {y, y + 1};
                            else {
                                span.first = mini(span.first, y);
                                span.second = maxi(span.second, y + 1);
                            }
                        }
                }
        return publish(touched);
    }

    // -----------------------------------------------------------------------
    // ...AND THE SAME EDIT OVER A LIST SOMEBODY ELSE CHOSE.
    //
    // carve() above decides its own shape -- a sphere -- which is right for a
    // tool head and wrong for anything that has to pick its voxels by what they
    // are MADE OF. EditStore has no terrain to ask, so the choosing cannot
    // happen in here; World::mow does it and hands the answer over.
    //
    // Everything else is carve()'s, including the part that matters: each cell
    // is published to every chunk whose column ring reaches it, so a blade cut
    // at a chunk seam is cut in both of them.
    // -----------------------------------------------------------------------
    std::vector<std::pair<int, int>> carveCells(const std::vector<std::array<int, 3>> &cells) {
        std::map<std::pair<int, int>, std::shared_ptr<ChunkEdits>> touched;
        std::lock_guard<std::mutex> lk(mx_);
        for (const std::array<int, 3> &c : cells) {
            const int i = c[0], j = c[1], y = c[2];
            for (int rj = -1; rj <= 1; ++rj)
                for (int ri = -1; ri <= 1; ++ri) {
                    const int ni = i + ri, nj = j + rj;
                    const int cx = floorDiv(ni, CHUNK_VOX), cz = floorDiv(nj, CHUNK_VOX);
                    auto &slot = touched[{cx, cz}];
                    if (!slot) {
                        const auto it = byChunk_.find(ChunkEdits::ckey(cx, cz));
                        slot = it == byChunk_.end() ? std::make_shared<ChunkEdits>()
                                                    : std::make_shared<ChunkEdits>(*it->second);
                    }
                    slot->vox[ChunkEdits::vkey(i, j, y)] = mat::AIR;
                    slot->noteColumn(ni, nj);
                    auto &span = slot->col[ChunkEdits::ckey(ni, nj)];
                    if (span.first == 0 && span.second == 0) span = {y, y + 1};
                    else {
                        span.first = mini(span.first, y);
                        span.second = maxi(span.second, y + 1);
                    }
                }
        }
        return publish(touched);
    }

    // -----------------------------------------------------------------------
    // ...AND THE SAME EDIT WITH A MATERIAL IN IT RATHER THAN AIR.
    //
    // THE FORMAT ALWAYS ALLOWED THIS and nothing had ever used it: ChunkEdits
    // maps a voxel to a `uint8_t`, and voxel/columns.h's applyEdits already
    // reads it both ways -- "if (m == mat::AIR) clear the bit; else set it" --
    // so an edit that PUTS something there meshes correctly with no change to
    // the mesher at all. Every writer so far has been a carve, so every edit so
    // far has been AIR.
    //
    // The hoe is the first thing that adds rather than removes. See World::till.
    // -----------------------------------------------------------------------
    std::vector<std::pair<int, int>> writeCells(
        const std::vector<std::pair<std::array<int, 3>, uint8_t>> &cells) {
        std::map<std::pair<int, int>, std::shared_ptr<ChunkEdits>> touched;
        std::lock_guard<std::mutex> lk(mx_);
        for (const auto &cm : cells) {
            const int i = cm.first[0], j = cm.first[1], y = cm.first[2];
            for (int rj = -1; rj <= 1; ++rj)
                for (int ri = -1; ri <= 1; ++ri) {
                    const int ni = i + ri, nj = j + rj;
                    const int cx = floorDiv(ni, CHUNK_VOX), cz = floorDiv(nj, CHUNK_VOX);
                    auto &slot = touched[{cx, cz}];
                    if (!slot) {
                        const auto it = byChunk_.find(ChunkEdits::ckey(cx, cz));
                        slot = it == byChunk_.end() ? std::make_shared<ChunkEdits>()
                                                    : std::make_shared<ChunkEdits>(*it->second);
                    }
                    slot->vox[ChunkEdits::vkey(i, j, y)] = cm.second;
                    slot->noteColumn(ni, nj);
                    auto &span = slot->col[ChunkEdits::ckey(ni, nj)];
                    if (span.first == 0 && span.second == 0) span = {y, y + 1};
                    else {
                        span.first = mini(span.first, y);
                        span.second = maxi(span.second, y + 1);
                    }
                }
        }
        return publish(touched);
    }

    // -----------------------------------------------------------------------
    // ...AND TAKING AN EDIT BACK, which is what "it grows back over" needs.
    //
    // THE COLUMN SPAN HAS TO GO WITH THE VOXELS OR THE GRASS NEVER RETURNS.
    // `col` is not bookkeeping -- StrandColumns reads it as "this column has
    // been touched, grow nothing" and meshChunk reads it as "voxel-mesh this
    // one". Erasing the voxels and leaving the span behind would put the dirt
    // back and leave the tuft that was standing on it gone for ever, which is
    // the revert half-working in the way that looks like it worked.
    //
    // REBUILT FROM WHAT IS LEFT rather than narrowed by arithmetic: a chunk's
    // edit set is small, the spans overlap in ways that do not subtract, and a
    // span that is merely nearly right is a seam that meshes one way on one
    // side. See tillRevert.
    // -----------------------------------------------------------------------
    std::vector<std::pair<int, int>> eraseCells(const std::vector<std::array<int, 3>> &cells) {
        std::map<std::pair<int, int>, std::shared_ptr<ChunkEdits>> touched;
        std::lock_guard<std::mutex> lk(mx_);
        for (const std::array<int, 3> &c : cells) {
            const int i = c[0], j = c[1], y = c[2];
            for (int rj = -1; rj <= 1; ++rj)
                for (int ri = -1; ri <= 1; ++ri) {
                    const int cx = floorDiv(i + ri, CHUNK_VOX), cz = floorDiv(j + rj, CHUNK_VOX);
                    auto &slot = touched[{cx, cz}];
                    if (!slot) {
                        const auto it = byChunk_.find(ChunkEdits::ckey(cx, cz));
                        if (it == byChunk_.end()) continue;
                        slot = std::make_shared<ChunkEdits>(*it->second);
                    }
                    slot->vox.erase(ChunkEdits::vkey(i, j, y));
                }
        }
        for (auto &kv : touched) {
            if (!kv.second) continue;
            ChunkEdits &ce = *kv.second;
            ce.col.clear();
            for (const auto &v : ce.vox) {
                const uint64_t k = v.first;
                const int i = int((k >> 42) & 0x1fffffu), j = int((k >> 21) & 0x1fffffu);
                const int y = int(k & 0x1fffffu);
                const int si = (i & 0x100000) ? i - 0x200000 : i;
                const int sj = (j & 0x100000) ? j - 0x200000 : j;
                const int sy = (y & 0x100000) ? y - 0x200000 : y;
                for (int rj = -1; rj <= 1; ++rj)
                    for (int ri = -1; ri <= 1; ++ri) {
                        ce.noteColumn(si + ri, sj + rj);
                        auto &span = ce.col[ChunkEdits::ckey(si + ri, sj + rj)];
                        if (span.first == 0 && span.second == 0) span = {sy, sy + 1};
                        else {
                            span.first = mini(span.first, sy);
                            span.second = maxi(span.second, sy + 1);
                        }
                    }
            }
        }
        return publish(touched);
    }

    // Floor division: chunk -1 must hold voxel -1, not voxel 0.
    static int floorDiv(int a, int b) { return (a >= 0) ? (a / b) : -(((-a) + b - 1) / b); }

  private:
    // The tail every writer above shares: republish the copies and say which
    // chunks moved. Called with the lock already held.
    std::vector<std::pair<int, int>> publish(
        std::map<std::pair<int, int>, std::shared_ptr<ChunkEdits>> &touched) {
        std::vector<std::pair<int, int>> out;
        out.reserve(touched.size());
        for (auto &kv : touched) {
            if (!kv.second) continue;
            byChunk_[ChunkEdits::ckey(kv.first.first, kv.first.second)] = kv.second;
            out.push_back(kv.first);
        }
        rev_.fetch_add(1, std::memory_order_release);
        return out;
    }

    std::atomic<uint64_t> rev_{0};
    mutable std::mutex mx_;
    std::unordered_map<uint64_t, std::shared_ptr<const ChunkEdits>> byChunk_;
};
// IS THIS MATERIAL STONE -- the question a pick asks before it bites.
// BEDROCK is deliberately NOT stone here: it is the floor of the world and
// nothing is meant to get through it. See mat::BEDROCK.
// ...AND THE STONE RAMP IS STONE (user 2026-10-18: "identify the stone in the terrain and let the pickaxe take chunks
// out of it"): the streamed ground (clipSpoil) writes its rock as STONE_0 -- the ramp the device shades mat::ROCK over
// -- and this answered ROCK alone, so on the Tahoe map no ground was ever stone to the pick (the hand took it only
// because the hand takes everything).
inline bool isStoneMat(uint8_t m) { return m == mat::ROCK || (m >= mat::STONE_0 && m < mat::STONE_0 + mat::STONE_COUNT); }

// IS THIS MATERIAL SOIL -- the question a shovel asks before it bites.
//
// THE LOOSE GROUND, AND EVERY RAMP THAT IS MADE OF IT. Grass, the soil under
// it, the needle litter a conifer stand drops, the shore sand and the silt
// below the water are one family to a shovel: they are what a blade moves
// rather than what a head breaks. That is also exactly the set the tool sounds
// already call silent (see toolsound.h) -- the same split, arrived at from the
// other side.
//
// THE RAMPS ARE ASKED THROUGH THEIR OWN PREDICATES rather than by comparing
// against STONE_0 and trusting the numbering never to move. mat::DIRT is in
// here too: the terrain does not currently place it, but it is the id anything
// building soil by hand would reach for, and a shovel that could not take it
// would be a trap for whatever does that next.
//
// ROCK AND BEDROCK ARE DELIBERATELY OUT. A shovel that took stone would be a
// pick, and the two exist to be different. See isStoneMat above.
inline bool isSoilMat(uint8_t m) {
    // TILLED EARTH IS STILL SOIL. A shovel that could not move ground a hoe had
    // just turned over would be the one patch of dirt in the world you cannot
    // dig, which is a trap rather than a rule.
    // -- AND THE BROADLEAF GREEN, WHICH IS THE OAK'S WHOLE FLOOR ------------
    //
    // (user 2026-09-16: "when planting a seed or tilling the land with a hoe,
    // the terrain glitches out".)
    //
    // isGrass WAS HERE AND isBGrass WAS NOT, and that gap became the oak wood's
    // entire surface the day its floor was made green. Everything that asks
    // "can a tool move this ground" runs through here -- toolTakes(Takes::Soil),
    // the hoe's till, the shovel's dig -- so in the oak the hoe found no soil
    // under the crosshair at all. --hoe-test said it plainly once it was run
    // there: "the swing found no ground to aim at".
    //
    // isGrass itself is vestigial -- the pine and birch floors have been soil
    // and litter since the green paint was removed -- but it is the exact slot
    // this needed, and leaving it while adding the other ramp keeps the rule
    // honest: a green FLOOR is diggable ground whichever wood painted it.
    // -- ...AND THE IMAGERY'S BARE GROUND, WHICH IS MOST OF A DEM WORLD ----
    //
    // (user 2026-09-19: "not all terrain is editable with the shovel. make all
    //  terrain that is not rock be able to be edited with a shovel. I see sandy
    //  terrain that is not editable.")
    //
    // THE SANDY TERRAIN IS mat::GROUND_0..9 and it was in no tool's list. Ten
    // entries filled from the aerial imagery's own pixels -- "#383828 to
    // #b8a878, dark olive to pale tan, which is what decomposed granite looks
    // like" -- added when the mountains were still grey, and the predicates
    // were never told. MEASURED with a census over the real terrain, share of
    // what a swing RAY MEETS that answered to no tool at all:
    //
    //     window centre   15.50%      of which GROUND is 3.0 and SNOW 12.6
    //     oak band        69.11%      GROUND, nearly all of it
    //     pine band        0.31%
    //
    // Sixty-nine per cent of the oak band. It is invisible without a DEM
    // loaded, which is why the bare terrain tests never saw it: the generator's
    // own floor is grass, soil and litter, all of which were already here.
    //
    // SNOW GOES IN WITH IT. A shovel is the one tool in the world that is
    // actually FOR snow, and the peaks are a twelfth of the ground you walk on.
    //
    // AND THE SAND RAMP, NOT JUST THE FAMILY ID. mat::SAND is one id the device
    // spreads over SAND_0..3, so the terrain only ever stores the family -- but
    // spawnDebris resolves it the moment a piece comes loose, and anything that
    // writes a resolved shade back would land in the same hole GROUND was in.
    // isSand() covers both by construction; this is the one place that matters.
    //
    // ROCK AND BEDROCK ARE STILL OUT, which is the instruction: everything that
    // is not rock, and rock is the pick's.
    return m == mat::DIRT || m == mat::MOSS || m == mat::SILT || m == mat::TILLED ||
           isSand(m) || isSeed(m) || isGrass(m) || isBGrass(m) || isSoil(m) ||
           isLitter(m) || isGround(m) || isSnow(m) || isIce(m);
}

// WHAT THE PICK BREAKS IN THE TERRAIN (user 2026-10-18: "anything in the terrain that is not dirt/grass. let the pick
// take chunks out of it"): the stone, and every hard or granular ground that is not dirt or grass -- the imagery's
// decomposed granite (GROUND), sand, snow and ice (the shovel keeps those too). Not the dirt, soil, litter, moss, silt,
// tilled or sown earth, nor the grass. Never BEDROCK, the world's floor.
inline bool pickTakesMat(uint8_t m) {
    if (m == mat::AIR || m == mat::BEDROCK) return false;
    return isStoneMat(m) || isGround(m) || isSand(m) || isSnow(m) || isIce(m);
}

// ---------------------------------------------------------------------------
// ...AND WHICH OF THAT A HOE CAN TURN INTO A SEED BED, WHICH IS LESS OF IT.
//
// v1 is explicit that sand is in its DIG table because the shovel moves it,
// "which is a different question from whether a hoe can make a seed bed out of
// a beach". That exception was written inline at the till, and the moment the
// shovel's list grew it needed two more of exactly the same kind -- you cannot
// sow decomposed granite and you cannot sow a snowfield.
//
// So it is a predicate rather than a growing `||` chain at one call site: the
// next thing added to the ground has to answer BOTH questions, and a list that
// lives beside the other one is the only way that stays obvious.
// ---------------------------------------------------------------------------
inline bool isTillableMat(uint8_t m) {
    return isSoilMat(m) && !isSand(m) && !isGround(m) && !isSnow(m) && !isIce(m);
}

class VoxelTerrain {
    // ------------------------------------------------------------------
    // THE EMPTY WORLD (2026-10-09, "rip out the terrain completely"). This
    // was 8,300 lines of DEM, cover, biomes, lakes and generators; what is
    // left is every question the engine still asks of the ground, each
    // answering "nothing here" -- generated by facade.py from the old class,
    // signatures intact. THE SEAM: a new voxel store answers these for real.
    // ------------------------------------------------------------------
  public:
    bool reloadDemSamples(const std::string &path) { return {}; }
    bool loadDem(const std::string &path, float baseM = 20.0f, float shrink = 1.0f, float exag = 1.0f) { return {}; }
    static constexpr float kTimberlineAslM = 3505.0f;
    float timberlineWorldM = -1.0f;
    static constexpr float kTimberlineFadeAslM = 180.0f;
    float timberlineFadeM = kTimberlineFadeAslM;
    float demDetailM = 0.0f;
    float demRoughM = 0.0f;
    float kLakeDepthM = 5.0f;
    float kSeaGradeW = 0.015f;
    float kSeaDepthM = 8.0f;
    float kDitherFlat = 0.004f;
    float kDitherSteep = 0.30f;
    float kDitherVox = 0.55f;
    float kWarpFlat = 0.0012f;
    float kWarpFull = 0.0036f;
    float kWarpVox = 0.90f;
    float kWarpCellM = 5.0f;
    float terraceDitherWeight(float grade) const { return {}; }
    float terraceWarpWeight(float grade) const { return {}; }
    float terraceBreakM(float x, float z, float grade) const { return {}; }
struct RoughClass { float ampM, cellM; };
    static RoughClass roughFor(uint8_t cc) { return {}; }
    float roughPostingFactor(float postingM) const { return {}; }
    float demRoughnessM(float x, float z, TerrainMemo &memo, float grade) const { return {}; }
    bool aboveTimberlineVox(int hVox) const { return {}; }
    bool mountainForWheat(int i, int j, TerrainMemo &memo) const { return {}; }
    static constexpr float kSnowlineAslM = 3770.0f;
    static constexpr float kSnowFadeAslM = 220.0f;
    static constexpr float kSnowDeepM = 2.0f;
    static constexpr float kSnowHoldGrade = 0.35f;
    static constexpr float kSnowShedGrade = 0.80f;
    static float snowNoise(float x, float z) { return {}; }
    bool snowOn = false;
    float snowLay = 0.0f;
    bool peakSnow = true;
    static constexpr float kPeakReliefFrac = 0.14f;
    static constexpr float kPeakFadeM = 45.0f;
    static constexpr float kPeakAspectM = 140.0f;
    static constexpr float kPeakHollowM = 900.0f;
    static constexpr float kPeakDeepM = 1.2f;
    float peakSnowDepth(float x, float z, float bareY) const { return {}; }
    float snowDepthAt(float x, float z, float bareY) const { return {}; }
    float weatherSnowDepth(float x, float z, float bareY) const { return {}; }
    float snowDepthM(float x, float z) const { return {}; }
    bool snowAt(int i, int j) const { return {}; }
    uint8_t snowShade(int i, int j) const { return {}; }
    bool treeRejectedByAltitude(int i, int j, int hVox) const { return {}; }
    bool plantableSpot(float x, float z) const { return {}; }
    bool usingDem() const { return {}; }
    bool loadCover(const std::string &path) { return {}; }
    static constexpr float kLakeCellM = 8.0f;
    static constexpr float kLakeFlatM = 0.35f;
struct LakeLevels {
        float x0 = 0.0f, z0 = 0.0f;
        int nx = 0, nz = 0;
        std::vector<float> level;   
    };
    std::shared_ptr<const LakeLevels> lakeLevels_;
    void buildLakeLevels() {}
    float lakeLevelAt(float x, float z) const { return {}; }
    bool usingCover() const { return {}; }
struct LidarTree { float x, z, h, r; };
struct LidarForest {
        std::vector<LidarTree> trees;
        std::unordered_map<int64_t, std::vector<uint32_t>> byChunk;
        
        
        
        
        float x0 = 0.0f, x1 = 0.0f, z0 = 0.0f, z1 = 0.0f;
        
        
        
        
        
        static constexpr float kCanopyCell = 2.0f;
        std::vector<uint8_t> canopy;
        int cw = 0, ch = 0;
    };
    std::shared_ptr<const LidarForest> lidar_;
    static int64_t lidarKey(int cx, int cz) { return {}; }
    bool loadLidarTrees(const std::string &path) { return {}; }
    static void finishForest(LidarForest &Fo) {}
    bool hasLidarTrees() const { return {}; }
    float lidarCanopy(float x, float z) const { return {}; }
    bool lidarCoversChunk(int cx, int cz) const { return {}; }
    size_t lidarTreeCount() const { return {}; }
    const std::vector<uint32_t> *lidarTreesIn(int cx, int cz) const { return {}; }
    const LidarTree &lidarTree(uint32_t i) const { static LidarTree d{}; return d; }
    bool loadVeg(const std::string &path) { return {}; }
    bool hasVeg() const { return {}; }
    std::vector<uint8_t> siteGrid_;
    int sgCx0_ = 0, sgCz0_ = 0, sgW_ = 0, sgH_ = 0;
    static constexpr uint8_t kSiteUndecided = 255u;
    Biome siteBiomeByGround(int cx, int cz, bool *have) const { return {}; }
    int assignBiomesByGround() { return {}; }
    static constexpr float kLevelCellM = 30.0f;
    static constexpr float kLevelLowRadiusM = 90.0f;
    static constexpr float kLevelBlurM = 180.0f;
    std::vector<float> levelGrid_;
    std::vector<float> seaGrid_;
    std::vector<float> lowGrid_;
    int lgW_ = 0, lgH_ = 0;
    float lgX0_ = 0.0f, lgZ0_ = 0.0f;
    void buildWaterLevels() {}
    float waterLevelAsl(float x, float z) const { return {}; }
    static constexpr float kArcticEaseM = 400.0f;
    int settleWaterLevels() { return {}; }
struct CarveReport {
        bool ok = false;
        long channel = 0, coast = 0, arcticLand = 0, arcticSea = 0, lakesDried = 0;
        int threads = 0;
    };
    static constexpr float kCoastGrade = 0.3f;
    static constexpr float kCoastMinM = 30.0f;
    static constexpr float kCoastMaxM = 220.0f;
    static constexpr float kBeachShelfM = 16.0f;
    static constexpr float kBeachLiftM = 0.5f;
    static constexpr float kBeachShelfMaxM = kBeachShelfM * 1.65f;
    static float beachShelfAt(float x, float z) { return {}; }
    static constexpr float kArcticShrink = 14.0f;
    float arcticIsleX = 0.0f, arcticIsleZ = 0.0f;
    static constexpr float kArcticSeaAslM = 0.5f;
    bool carved = false;
struct CarveCell { float asl; uint8_t kind; };
    bool coverAllowsTree(float x, float z) const { return {}; }
    bool coverGround = true;
    static float realStemsPerHa(float aslM) { return {}; }
    static constexpr float kScatterStemsPerWorldHa = 146.0f;
    float stemDiv = 0.0f;
    float stemTargetPerWorldHa(float aslM) const { return {}; }
    float stemFill(float x, float z, int hVox) const { return {}; }
    static constexpr float kPetalStand = 0.40f;
struct CanopyLattice {
        bool ok = false;          
        float strideM = 4.4f;     
        uint32_t seed = 0;        
        float density = 0.0975f;  
        float knee = 0.30f, span = 0.32f, gain = 1.20f, floorV = 0.262f;  
        
        
        
        
        
        
        
        
        
        
        
        
        
        
        
        
        
        
        
        float radiusM = 6.4f;
    } canopy;
    bool underCanopy(float x, float z, TerrainMemo &memo) const { return {}; }
    bool canopyNear(float x, float z, float fill, TerrainMemo &memo, float *outX = nullptr, float *outZ = nullptr) const { return {}; }
    static constexpr float kPetalOdds = 0.10f;
    static constexpr float kDesertFloorM = 38.0f;
    static constexpr float kDuneM = 22.0f;
    static constexpr float kDuneRippleM = 0.70f;
    static constexpr float kDuneRippleF = 1.25f;
    static constexpr float kDuneRippleA = 3.0f;
    static constexpr float kPieceM = 1200.0f;
    static constexpr float kPieceJitter = 0.80f;
    static constexpr float kBandBlend = 90.0f;
    static constexpr float kWarpBroadM = 260.0f;
    static constexpr float kWarpBroadF = 1.0f / 1100.0f;
    static constexpr float kWarpKnobM = 42.0f;
    static constexpr float kWarpKnobF = 1.0f / 270.0f;
    static constexpr float kChannelHalfM = 40.0f;
    static constexpr float kMeanderM = 55.0f;
    static constexpr float kMeanderF = 1.0f / 320.0f;
    static constexpr float kMeanderFineM = 20.0f;
    static constexpr float kMeanderFineF = 1.0f / 110.0f;
    static constexpr float kChannelBeachM = 60.0f;
    static int bandIndex(Biome b) { return {}; }
    static Biome biomeOfIndex(int k) { return {}; }
struct RegionPin { int cx = 0, cz = 0; Biome biome = Biome::Pine; };
    static constexpr int kMaxPins = 24;
    RegionPin pins_[kMaxPins];
    int pinCount_ = 0;
    uint32_t regionKey_ = 0x9E3779B9u;
    static float regionNoise(float x, float z, uint32_t salt) { return {}; }
    static void regionWarp(float x, float z, float *px, float *pz) {}
    static void siteOfCell(int cx, int cz, float *sx, float *sz) {}
    Biome siteBiome(int cx, int cz) const { return {}; }
    void nearestSite(float x, float z, int *outCx, int *outCz) const {}
    bool pinRegion(float x, float z, Biome b) { return {}; }
struct RegionHit {
        Biome self = Biome::Pine;
        Biome other = Biome::Pine;   
        float border = 1e9f;         
        float edge = 1e9f;           
                                     
        int cx = 0, cz = 0;          
        int ocx = 0, ocz = 0;        
        
        
        
        float border2 = 1e9f;
        float border0 = 1e9f;        
        int o2cx = 0, o2cz = 0;
        int mcx = 0, mcz = 0;        
    };
    RegionHit regionAt(float x, float z) const { return {}; }
    static constexpr float kLevelSwitchM = 60.0f;
    static void pieceSite(int cx, int cz, float *x, float *z) {}
    static void pieceCentre(int cx, int cz, float *x, float *z) {}
    bool nearestPiece(Biome b, float fx, float fz, float lim, float *outX, float *outZ, int *outCx = nullptr, int *outCz = nullptr) const { return {}; }
    void woodWeights(float x, float z, float *pine, float *birch, float *oak, float *cherry, float *desert, float *arctic = nullptr) const {}
    void woodWeights(float x, float z, float *pine, float *birch, float *oak) const {}
    float weightOf(Biome b, float x, float z) const { return {}; }
    float blendM() const { return {}; }
    float cherryWeight(float x, float z) const { return {}; }
    float desertWeight(float x, float z) const { return {}; }
    float arcticWeight(float x, float z) const { return {}; }
    float birchWeight(float x, float z) const { return {}; }
    float oakWeight(float x, float z) const { return {}; }
    float bandDist(float x, float z) const { return {}; }
    bool forced = false;
    Biome biome = Biome::Pine;
    bool flatWorld = true;
    bool groundless = true;   // no ground: see the note at the top of the class
    // THE GROUND'S OWN ANSWER (the streamed ground, world/clipground.h): the top
    // voxel of LOCAL column (i, j) -- its surface is (top + 1) * VOXEL_M. Set,
    // every height question here goes to it: the walk, landing, rounds and
    // arrows meeting the ground (2026-10-09: "make the ground solid to step on").
    std::function<int(int, int)> groundTopVox;
    // ...AND THE GROUND A LOOSE BODY LIES ON (user 2026-10-13: "the chunks when hit by hand, just fall through"):
    // groundTopVox WITHOUT the boulders' tops the walk stands on (ClipGround::bodyTopVox) -- a body has the boulders
    // themselves, voxel for voxel, in its window (World::streamSolidsNear), and their tops as ground were a second,
    // coarse floor that lifted every chip on a rock off the stone. Unset: groundTopVox. See World::bodyGroundTopVox.
    std::function<int(int, int)> bodyGroundTopVox;
    // ...AND IN A CAVE, WHICH ONE HEIGHT A COLUMN CANNOT SAY (user 2026-10-27: "when hitting rock in the caves, the chunks
    // are falling through ... the chunk should stay in place like it does in the rest of the game"): column (i, j) asked
    // from height yVox -- the top of the cave's rock under it if yVox is in the cave's air, the top of the rock it is in if
    // it is in the rock (a wall); INT_MIN where no cave is (the column's ground answers). World::bodyTerrainTopAt
    std::function<int(int, int, int)> bodyCaveTopVox;
    // ...AND EVERYTHING ELSE THE WALK STANDS ON (user 2026-10-27: "the chunks are falling through on the mushrooms ... this
    // needs to be fixed across the entire game and also on any future implementations"): the app's standable solids near
    // a LOCAL point (the woods' mushrooms, a cave's), handed to every loose body's window (World::buildWindow) as the
    // walk is handed them. A new kind of floor joins this one list -- ForestApp::bodyFloorSolids -- and chunks land on it
    std::function<void(const Vec3 &, float, std::vector<Solid> *)> bodyFloorSolids;
    // ...and whether a boulder stands on LOCAL column (i, j) -- a body's window lays its floor there column by column
    // (World::buildSolidWindow). Cheap: a grid lookup (TreeStream::rockBaseVox).
    std::function<bool(int, int)> underBoulder;
    // ...and the lowest ground line of a boulder within rVox columns of LOCAL column (i, j) (INT_MAX: none)
    std::function<int(int, int, int)> boulderBaseNear;
    // ...and A LAKE over it: the top WATER voxel of LOCAL column (i, j), or
    // kNoWaterVox -- what lakeAt (player.h) swims in (2026-10-09, the streamed lakes)
    std::function<int(int, int)> lakeTopVox;
    static constexpr float kGroundlessM = -2000.0f;
    bool lushMeadows = false;
    bool sierraShrubs = false;
    static constexpr float kSierraForestGrass = 0.30f, kSierraRockGrass = 0.20f;
    float standThin = 1.0f;
    static constexpr float kFlatM = 40.0f;
struct BirchMap {
        int w = 0, h = 0;
        float cell = 4.0f, x0 = 0.0f, z0 = 0.0f;   
        std::vector<uint8_t> v;                     
    };
    std::shared_ptr<const BirchMap> birchMap_;
    bool hasBirchMap() const { return {}; }
    float birchMapAt(float x, float z) const { return {}; }
    static float regionMapAt(const BirchMap &B, float x, float z) { return {}; }
    static float regionMapRead(const BirchMap &B, float x, float z) { return {}; }
    void buildBirchMap(float share = 0.22f) {}
    template <class Row> static size_t regionRows(int h, Row row) { return {}; }
    void buildBirchRegion(float seamX, float ecotoneM = 500.0f) {}
    float birchSeamX_ = 0.0f, birchEcotoneM_ = 500.0f;
    std::shared_ptr<const BirchMap> desertMap_;
    float desertSeamX_ = 0.0f;
    bool hasDesertMap() const { return {}; }
    float desertMapAt(float x, float z) const { return {}; }
    float desertSeamX() const { return {}; }
    void buildDesertRegion(float seamX, float ecotoneM = 400.0f) {}
    std::shared_ptr<const BirchMap> swampMap_;
    float swampSeamX_ = 0.0f;
    static constexpr float kSwampDepthM = 0.8f;
    bool hasSwampMap() const { return {}; }
    float swampMapAt(float x, float z) const { return {}; }
    float swampMix(float x, float z) const { return {}; }
    bool swampAt(float x, float z) const { return {}; }
    void buildSwampRegion(float seamX, float ecotoneM = 400.0f) {}
    std::shared_ptr<const BirchMap> arcticMap_;
    float arcticSeaM_ = 0.0f;
    float arcticSeamX_ = 0.0f;
    static constexpr int kArcticIce = 15;
    bool hasArcticMap() const { return {}; }
    float arcticMapAt(float x, float z) const { return {}; }
    void buildArcticRegion(float seamX, float ecotoneM = 400.0f) {}
    std::shared_ptr<const BirchMap> tropicsMap_;
    float tropicsSeamX_ = 0.0f;
    bool hasTropicsMap() const { return {}; }
    float tropicsMapAt(float x, float z) const { return {}; }
    bool tropicsAt(float x, float z) const { return {}; }
    bool tropicsBeach(float x, float z) const { return {}; }
    bool tropicsPasture(float x, float z) const { return {}; }
    bool tropicsBasalt(float x, float z) const { return {}; }
    float tropicsSeamX() const { return {}; }
    float tropicsSeaM() const { return {}; }
    float tropicsSeaM_ = 0.0f;
    void buildTropicsRegion(float seamX, float ecotoneM = 120.0f) {}
    std::shared_ptr<const BirchMap> oakMap_;
    float oakSeamX_ = 0.0f;
    bool hasOakMap() const { return {}; }
    float oakMapAt(float x, float z) const { return {}; }
    float oakSeamX() const { return {}; }
    void buildOakRegion(float seamX, float ecotoneM = 500.0f) {}
struct JoinBlock {
        std::string name, role;       
        float x0 = 0.0f, x1 = 0.0f;   
    };
    std::vector<JoinBlock> joinBlocks_;
struct JoinRamp {
        std::string name;
        uint8_t rgb[30] = {};
    };
    std::vector<JoinRamp> joinRamps_;
    const JoinRamp *joinRamp(const std::string &name) const { return {}; }
    bool loadJoin(const std::string &path) { return {}; }
    const std::vector<JoinBlock> &joinBlocks() const { static std::vector<JoinBlock> d{}; return d; }
    const JoinBlock *joinBlock(const char *role) const { return {}; }
    bool nearestBirch(float x, float z, float *ox, float *oz) const { return {}; }
    bool birchAt(float x, float z) const { return {}; }
    float birchMix(float x, float z) const { return {}; }
    bool oakAt(float x, float z) const { return {}; }
    const char *woodName(float x, float z) const { return ""; }
    uint8_t woodBit(float x, float z) const { return kWoodPine; }
    static constexpr float kCherryPaleCellM = 14.0f;
    static bool cherryPale(float x, float z) { return {}; }
    float cherryMix(float x, float z) const { return {}; }
    float desertMix(float x, float z) const { return {}; }
    bool desertAt(float x, float z) const { return {}; }
    float arcticMix(float x, float z) const { return {}; }
    bool arcticAt(float x, float z) const { return {}; }
    float arcticAny(float x, float z) const { return {}; }
    bool cherryAt(float x, float z) const { return {}; }
    float oakMix(float x, float z) const { return {}; }
    void woodMix(float x, float z, float *pine, float *birch, float *oak) const {}
    bool birch() const { return {}; }
    bool oak() const { return {}; }
    bool cherry() const { return {}; }
    bool desert() const { return {}; }
    bool arctic() const { return {}; }
    static constexpr float kNoWater = -1.0e9f;
    static constexpr int kNoWaterVox = -1000000000;
    float pineWater = 36.0f;
    float waterSeamEdgeM = 0.0f;
    float waterSeamFadeM = 120.0f;
    float waterSeamDropM = 30.0f;
    float birchWater = 6.0f;
    float oakWater = 6.0f;
    float arcticWater = 46.0f;
    float basinT = 0.40f;
    float basinBed = 4.5f;
    float birchBasinBed = 6.0f;
    float basinGateOver = 14.0f;
    float basinGateRamp = 14.0f;
    float puddleT = 0.50f;
    float puddleFade = 0.0f;
    float puddleCapM = 4.0f;
    float bankRiseM = 5.0f;
    float bankRiseMinM = 1.5f;
    float bankFlat = 0.50f;
    float bankCoreMax = 0.75f;
    float bankBroadRiseM = 6.0f;
    float bankBroadFlat = 0.25f;
    float bankGrainM = 0.09f;
    float bankGrainF = 1.10f;
    float bankBroadGrainM = 0.0f;
    static constexpr int kWaveVoxMaxDefault = 0;
    int waveVoxMax = kWaveVoxMaxDefault;
    int foamDepthVox = 6;
    int foamLiftVox = 0;
    float foamCrestTongue = 0.55f;
    float foamCrestFill = 0.62f;
    int waveCeilVox() const { return {}; }
    float waveTime = 0.0f;
    int waveVox(float x, float z) const { return {}; }
    float sandRiseM = 0.9f;
    float birchSandRiseM = 0.5f;
    int bankRiseVox() const { return {}; }
    float sandRiseAt(float x, float z) const { return {}; }
    int sandRiseVoxAt(float x, float z) const { return {}; }
    float bankShaped(float h, float wlm, float basin, float x, float z, float fine, TerrainMemo &memo) const { return {}; }
    float waterAt(float x, float z) const { return kNoWater; }
    float waterSeamFade(float x, float z) const { return {}; }
    float waterSurfaceAt(float x, float z) const { return kNoWater; }
    int waterVoxAt(float x, float z) const { return kNoWaterVox; }
    bool anyWater() const { return {}; }
    float wx(int i) const { return (float(i) + 0.5f) * VOXEL_M; }   // a column's middle (lakeAt asks with it)
    static constexpr float kOakF1 = 0.01055f;
    static constexpr float kOakF2 = 0.02170f;
    static constexpr float kOakFloorM = 8.0f;
    static constexpr float kOakDropM = 3.0f;
    static constexpr float kOakHillM = 24.0f;
    static constexpr float kOakBowlM = 2.5f;
    float exteriorRelief(float x, float z, TerrainMemo &memo) const { return {}; }
    static constexpr float kArcticFloorM = 14.0f;
    static float arcticHeight(float x, float z, TerrainMemo &memo) { return {}; }
    static float duneHeight(float x, float z, TerrainMemo &memo) { return {}; }
    static float oakHeight(float x, float z, TerrainMemo &memo, float floorM = kOakFloorM) { return {}; }
    void heightParts(float x, float z, float out[8]) const {}
    float heightM(float x, float z, TerrainMemo &memo) const { return heightM(x, z); }
    float puddleFilled(float h, float wlm, float basin) const { return {}; }
    float heightM(float x, float z) const {
        if (!groundTopVox) return kGroundlessM;
        return float(groundTopVox(int(std::floor(x / VOXEL_M)), int(std::floor(z / VOXEL_M))) + 1) * VOXEL_M;
    }
    int heightVox(int i, int j, TerrainMemo &memo) const { return heightVox(i, j); }
    int heightVox(int i, int j) const { return groundTopVox ? groundTopVox(i, j) : int(kGroundlessM / VOXEL_M); }
    static constexpr int kRockSlope = 36;
    static constexpr int kTreeSlope = 30;
    static constexpr int kWheatSlope = kTreeSlope / 2;
    float grassDensity = 0.307f;
    float grassPatchM = 24.0f;
    float grassPatchGain = 3.1f;
    float grassSparse = 0.12f;
    float grassFull = 1.76f;
    float flowerChance = 0.035f;
    int grassMinRows = kGrassMinRows, grassMaxRows = kGrassMaxRows;
    float tuftCellM = 13.0f;
    float tuftCoverage = 0.55f;
    float tuftRadMinM = 0.6f;
    float tuftRadMaxM = 1.1f;
    float tuftStrandsMin = 15.0f, tuftStrandsMax = 30.0f;
    int tallGrassMinRows = 15, tallGrassMaxRows = 20;
    bool wheatTufts = false;
    float birchGrassDensity = 0.155f;
    float oakGrassDensity = 0.20f;
    int birchGrassMinRows = 1;
    int birchGrassMaxRows = 5;
    uint32_t strandSeed = 20260904u;
    int kBedrockVox = 100;
    int crustMin = 7, crustMax = 11;
    uint32_t crustSeed = 20260907u;
    float standDensity(float x, float z, FbmMemo &m) const { return {}; }
    float standDensity(float x, float z) const { return {}; }
    float channelSandAt(float x, float z, int h, int slope, float border) const { return {}; }
    static constexpr float kShoreSandReachM = 24.0f;
    bool shoreLakeLevel(float x, float z, float landM, float *level) const { return {}; }
    static constexpr float kShoreEaseM = 8.0f, kShoreLipM = 0.05f, kShoreEaseUpM = 1.5f;
    static constexpr float kShelfGrade = 0.10f;
    float shoreEase(float x, float z, float g) const { return {}; }
    float shoreSandAt(float x, float z, int h, int slope, float landM) const { return {}; }
    uint8_t topMaterial(int i, int j, int h, int slope, TerrainMemo &memo) const { return {}; }
    uint8_t topMaterial(int i, int j, int h, int slope) const { return {}; }
    static constexpr float kArcticIceGrade = 0.45f;
    static constexpr float kArcticRockGrade = 1.10f;
    static constexpr float kArcticBeachM = 4.0f;
    static constexpr float kArcticTidewaterM = 12.0f;
    uint8_t arcticIce(int i, int j) const { return {}; }
    uint8_t arcticFloor(int i, int j, int h, int slope) const { return {}; }
    int crustVox(int i, int j) const { return {}; }
    static constexpr float kBasinF = 0.0020f;
    static constexpr int kBasinOct = 2;
    float basinAt(float x, float z, TerrainMemo &memo) const { return {}; }
    static constexpr float kLakeGradeMax = 0.20f;
    static constexpr float kLakeInteriorM = 6.0f;
    static constexpr float kExtBankM = 60.0f;
    float exteriorLakeGround(float x, float z, float g) const { return {}; }
    bool mappedWater(float x, float z) const { return {}; }
    int lakeLineAt(float x, float z, TerrainMemo &memo) const {
        if (!lakeTopVox) return kNoWaterVox;
        const int v = lakeTopVox(int(std::floor(x / VOXEL_M)), int(std::floor(z / VOXEL_M)));
        return v <= -1000000000 ? kNoWaterVox : v;
    }
    static constexpr int kWetMinVox = 2;
    bool deepWet(int h, int line) const { return {}; }
    bool fringeWet(int h, int line) const { return {}; }
    bool wetColumn(int i, int j, int h, int line, TerrainMemo &memo) const { return line != kNoWaterVox && h < line; }
    // A LAKE COLUMN, off the streamed ground (the Lake Tahoe build, 2026-10-10, user: "port
    // v1.6 water into this engine"): the template's stub said "no water" everywhere, so
    // v1.6's water grid (render/watergrid.h -- the 10 cm water columns, the raised foam
    // at the banks, the wet sand) measured 0 wet even on Tahoe's beach. lakeTopVox is the
    // top WATER voxel (ClipGround: top + water - 1), so the line -- the surface's face,
    // in voxels -- is one above it.
    bool lakeColumn(int i, int j, TerrainMemo &memo, int *waterY) const {
        (void)memo;
        static const bool kNoLakeGrid = std::getenv("V2_NO_LAKE_GRID") != nullptr;   // the A/B: v1.6's grid sees no lake
        if (!lakeTopVox || kNoLakeGrid) return false;
        const int v = lakeTopVox(i, j);
        if (v <= -1000000000 || v == kNoWaterVox) return false;
        if (waterY) *waterY = v + 1;
        return true;
    }
    bool tuftAt(float x, float z, float *radOut, float *wantOut, float *atX = nullptr, float *atZ = nullptr) const { return {}; }
    bool tallStrand(int rows) const { return {}; }
    bool petalColumn(int i, int j, uint8_t top, TerrainMemo &memo) const { return {}; }
    bool petalColumn(int i, int j, uint8_t top, TerrainMemo &memo, float *treeX, float *treeZ) const { return {}; }
    static constexpr float kBorealForestGrass = 0.35f;
    static constexpr float kMeadowGrass = 1.8f;
    float grassDensityAt(int i, int j, uint8_t top, TerrainMemo &memo, float *loOut, float *hiOut) const { return {}; }
    static constexpr float kTropicsFloor = 0.06f;
    static constexpr float kTropicsPasture = 0.24f;
    uint8_t strandRows(int i, int j, uint8_t top, TerrainMemo &memo) const { return {}; }
    uint8_t strandRows(int i, int j, uint8_t top) const { return {}; }
    uint8_t bladeMaterial(int i, int j) const { return {}; }
    uint8_t bladeMaterial(int i, int j, int rows, uint8_t top, TerrainMemo &memo) const { return {}; }
    uint8_t bladeMaterial(int i, int j, int rows) const { return {}; }
enum class Above : uint8_t { None = 0, Blade = 1, Water = 2 };
    static void bladeSpan(int h, int rows, int *lo, int *hi) {}
    static void waterSpan(int h, int line, int *lo, int *hi, int crest = 0) {}
    bool foamCrest(int i, int j) const { return {}; }
    bool foamColumn(int h, int line) const { return {}; }
    int waterTopVox(int i, int j, int h, int line, int crest, bool wet) const { return kNoWaterVox; }
    static Above aboveAt(int y, int h, int rows, int waterTop) { return {}; }
    uint8_t materialAt(int i, int j, int y, int h, uint8_t top) const { return {}; }
    uint8_t topMaterial(int i, int j, int h, TerrainMemo &memo) const { return {}; }
    uint8_t topMaterial(int i, int j, int h) const { return {}; }
    VoxMesh meshChunk(int cx, int cz, ChunkScratch &scratch, const ChunkEdits *ed = nullptr) const { return {}; }
};


// ---------------------------------------------------------------------------
// THE WORLD AS IT IS NOW: GENERATED, THEN DUG.
//
// The terrain is a height field and answers "is there ground here" in one
// comparison, which is why every gameplay query in this engine was written
// against it directly. The moment a tool could take a bite that stopped being
// the whole answer: the second term is the edit layer, and a query that skips
// it is looking at a world that no longer exists.
//
// WHAT THAT COST BEFORE THIS EXISTED. The swing ray marched the height field
// alone, so a hole was invisible to it -- the ray stopped at the ORIGINAL
// surface, hanging in the air above the pit, and reported the material that
// used to be there. One bite per column and every bite after it carved air and
// handed back a chunk of ground that was not there. A pick chipping a rock
// face never showed it, because a boulder is a model and models keep their own
// edited volume; it is the terrain half that was blind, and a shovel -- whose
// whole job is to dig the same spot until there is a pit -- shows it on the
// second swing.
//
// ONE PLACE THAT KNOWS WHERE THE HOLES ARE. World::terrainSolidAt used to be
// that place and said so; it is this now, and that one delegates, so there is
// still exactly one answer.
//
// THE CHUNK IS CACHED, NOT THE VOXEL. EditStore::get takes a lock, and a ray
// march asks up to four thousand times. A ray crosses one or two chunks, so
// remembering the last one asked for turns those four thousand locks into two
// -- and an untouched chunk answers nullptr once and costs nothing after that.
// ---------------------------------------------------------------------------
struct TerrainProbe {
    const VoxelTerrain *terrain = nullptr;
    // Null is legal and means "nobody has dug anything": every answer then
    // comes from the generator, which is what the world looked like before the
    // edit layer existed.
    const EditStore *edits = nullptr;

    TerrainProbe(const VoxelTerrain *t, const EditStore *e) : terrain(t), edits(e), memo_(&own_) {}
    // ...OR BORROW A MEMO THE CALLER IS ALREADY KEEPING WARM. A probe made per
    // call inside a loop would throw away the generator's octave cache on every
    // iteration and recompute the same lattice cells for the same column -- see
    // TerrainMemo. Handing one in costs nothing and keeps the loop's cache.
    TerrainProbe(const VoxelTerrain *t, const EditStore *e, TerrainMemo &m)
        : terrain(t), edits(e), memo_(&m) {}
    // NOT COPYABLE: memo_ points into own_ for the default constructor, and a
    // copy would leave the new probe reading the old one's cache.
    TerrainProbe(const TerrainProbe &) = delete;
    TerrainProbe &operator=(const TerrainProbe &) = delete;

    // -----------------------------------------------------------------------
    // THE TOP OF THIS COLUMN AS IT IS NOW -- generated, then dug out.
    //
    // THE ONE THING EVERY WALKING QUERY WAS MISSING. heightVox answers the
    // GENERATOR's top in one comparison and cannot see an edit, so the player,
    // the arrows and the fliers all stood on the surface that used to be there:
    // dig a pit, walk into it, and you hover over the hole on the floor that is
    // no longer drawn. The renderer, the mesher and the swing ray had all been
    // moved onto the edit layer; the body had not.
    //
    // CAPPED AT kUndermineDepthVox, which is what makes it affordable. With
    // edits the top is a downward scan rather than a comparison, and the walk
    // asks this several times a frame per contact point -- so the scan is
    // bounded at 6.4 m, deeper than any bite the pick can take, and a column
    // with no edits in its chunk costs the same one comparison it always did.
    //
    // The cap is the same one World::terrainTopAt uses, and that function now
    // delegates here so the two cannot answer differently.
    // -----------------------------------------------------------------------
    static constexpr int kTopScanVox = 64;

    int topVox(int i, int j) {
        const int h = terrain ? terrain->heightVox(i, j, *memo_) : 0;
        if (!edits) return h;
        const std::shared_ptr<const ChunkEdits> ce =
            edits->get(EditStore::floorDiv(i, CHUNK_VOX), EditStore::floorDiv(j, CHUNK_VOX));
        if (!ce) return h;
        int y = h;
        for (int n = 0; n < kTopScanVox; ++n, --y) {
            uint8_t m = mat::AIR;
            if (!ce->voxel(i, j, y, &m)) return y;   // no edit here: still stone
            if (m != mat::AIR) return y;             // filled back in
        }
        return y;
    }

    // The cheap half, for the step of a march: solid or not, and no material.
    bool solid(int i, int j, int y) {
        uint8_t m = mat::AIR;
        if (edited(i, j, y, &m)) return m != mat::AIR;
        return terrain && y <= terrain->heightVox(i, j, *memo_);
    }

    // ...and the whole answer, which is worth asking once, where the ray
    // stopped. mat::AIR for anything that is not there.
    //
    // THE VOXEL, NOT THE COLUMN'S SURFACE. This used to report topMaterial, and
    // the note beside it argued that the march stops on the top of a column, so
    // the surface IS what was hit. That holds for a floor and for nothing else:
    // look at a hillside and the ray stops on the SIDE of a taller column,
    // metres below its top, where the mesher drew the bands materialAt
    // describes -- grass over soil over rock. Reporting the grass there told a
    // pick that a bare rock face was turf, and would tell a shovel that a stone
    // cliff was diggable. materialAt is what the mesher itself asks, so this
    // cannot disagree with what is on the screen.
    uint8_t material(int i, int j, int y) {
        uint8_t m = mat::AIR;
        if (edited(i, j, y, &m)) return m;
        if (!terrain) return mat::AIR;
        const int h = terrain->heightVox(i, j, *memo_);
        const uint8_t top = terrain->topMaterial(i, j, h, *memo_);
        if (y <= h) return terrain->materialAt(i, j, y, h, top);

        // ABOVE THE GROUND IS NOT AUTOMATICALLY AIR, and it used to be. This
        // returned mat::AIR for every voxel over the surface, which meant a
        // lake was empty space to everything that was not the mesher -- the
        // swing ray, the held item, and any gameplay query that ever asks what
        // is here. The renderer knew about the water and nothing else did.
        //
        // Composed through VoxelTerrain::aboveAt so the answer cannot drift
        // from the one the mesher draws; tests/voxel_probe_test.cpp checks the
        // two against each other face by face.
        const int line = terrain->lakeLineAt(terrain->wx(i), terrain->wx(j), *memo_);
        const int wTop = terrain->waterTopVox(i, j, h, line, terrain->waveCeilVox(),
                                              terrain->wetColumn(i, j, h, line, *memo_));
        // ASKED ONCE AND USED TWICE. The height decides whether there is a
        // blade here AND, since tall grass is straw, which ramp it wears -- and
        // calling strandRows twice would be two chances for them to disagree.
        const int sr = terrain->strandRows(i, j, top);
        switch (VoxelTerrain::aboveAt(y, h, sr, wTop)) {
            // GRASS, not the floor, and WHICH grass -- the mesher says the
            // same, and tests/voxel_probe_test.cpp checks the two face by face.
            // ...AND A COLUMN SOMEBODY HAS EDITED GROWS NOTHING, which is
            // StrandColumns' rule (see voxel/columns.h) and has to be this
            // one's too. The mesher stops drawing a blade the moment an edit
            // lands within one column of it; this used to go on reporting the
            // blade for ever, so a mown tuft was gone from the screen and
            // still there to every query -- which is a wheat plant that pays
            // out a drop every time you swing at the air where it used to be.
            //
            // THE SAME 3x3, not an approximation of it. A rule that is nearly
            // the mesher's is the shape of bug this whole comment is about.
            case VoxelTerrain::Above::Blade:
                return bladeCut(i, j) ? mat::AIR : terrain->bladeMaterial(i, j, sr);
            // The churned band is its own material on the quad, so the probe
            // has to answer with it too or the renderer and the query disagree
            // about what a voxel of shore is.
            case VoxelTerrain::Above::Water:
                return terrain->foamColumn(h, line) ? mat::FOAM : mat::WATER;
            default: return mat::AIR;
        }
    }

    // IS THIS VOXEL UNDER WATER -- the question a body wants, and the one that
    // could not be asked at all before. Deliberately not folded into solid():
    // water does not stop a body or a swing, and conflating "there is something
    // here" with "it stops you" is what left the lake with nowhere to live.
    bool inWater(int i, int j, int y) {
        const uint8_t m = material(i, j, y);
        return m == mat::WATER || m == mat::FOAM;  // foam is water, churned
    }

    // Has anything been dug within one column of this one? See the Blade case.
    bool bladeCut(int i, int j) {
        if (!edits) return false;
        for (int dj = -1; dj <= 1; ++dj)
            for (int di = -1; di <= 1; ++di) {
                const int wi = i + di, wj = j + dj;
                const int cx = EditStore::floorDiv(wi, CHUNK_VOX);
                const int cz = EditStore::floorDiv(wj, CHUNK_VOX);
                // The probe's own one-chunk cache, reused -- a blade band
                // straddles at most two chunks and this is asked once a swing.
                if (!have_ || cx != cx_ || cz != cz_) {
                    ce_ = edits->get(cx, cz);
                    cx_ = cx;
                    cz_ = cz;
                    have_ = true;
                }
                int lo = 0, hi = 0;
                if (ce_ && ce_->column(wi, wj, &lo, &hi)) return true;
            }
        return false;
    }

  private:
    bool edited(int i, int j, int y, uint8_t *out) {
        if (!edits) return false;
        const int cx = EditStore::floorDiv(i, CHUNK_VOX), cz = EditStore::floorDiv(j, CHUNK_VOX);
        if (!have_ || cx != cx_ || cz != cz_) {
            ce_ = edits->get(cx, cz);
            cx_ = cx;
            cz_ = cz;
            have_ = true;
        }
        return ce_ && ce_->voxel(i, j, y, out);
    }
    std::shared_ptr<const ChunkEdits> ce_;
    TerrainMemo own_;
    TerrainMemo *memo_ = nullptr;
    int cx_ = 0, cz_ = 0;
    bool have_ = false;
};

}  // namespace v2
