#pragma once
// ---------------------------------------------------------------------------
// oakfloorgen.h -- THE KETTLE MORAINE'S OAK-WOOD FLOOR, GROWN FROM A SEED.
//
// (user 2026-09-27: "make sure to add real bushes found in the oak forest. I
//  want you to add in the rocks to the oak forest. add in the mushrooms and
//  flowers, etc. I want real foliage in the oak forest.")
//
// THE PLACE: Kettle Moraine State Forest, Southern Unit, Wisconsin -- the
// interlobate moraine, dry-mesic oak-hickory forest on the ridges (red and
// white oak, shagbark hickory, black cherry, basswood; ironwood beneath),
// kettle ponds and sedge meadows in the hollows, glacial erratics everywhere
// (those are erraticgen.h). The WI DNR's Southern Dry-mesic Forest and the
// Kettle Moraine Red Oaks / Devil's Lake Oak Forest SNA descriptions name the
// floor this grows: hazelnut, gray and round-leaved dogwood, maple-leaved
// viburnum, witch hazel, ironwood saplings; lady and interrupted fern; mayapple,
// large-flowered trillium, jack-in-the-pulpit, false Solomon's seal, wild
// geranium; "numerous sedges" -- Pennsylvania sedge is THE oak-wood carpet.
//
//   SHRUBS AND SAPLINGS
//     AMERICAN HAZELNUT   Corylus americana. The oak-wood shrub: a clump of many
//                         slender stems 1.5-3 m arching out, broad leaves in
//                         layers, nuts in ragged leafy husks.
//     GRAY DOGWOOD        Cornus racemosa. Thicket of smooth grey stems 1.5-3 m,
//                         white berries on RED stalks (or cream flat-topped
//                         flower clusters); openings and edges.
//     PRICKLY ASH         Zanthoxylum americanum. Colonial, 1.5-3 m, dark stems,
//                         pinnate dark leaves, clusters of red-brown fruit.
//     BLACK RASPBERRY     Rubus occidentalis. Arching GLAUCOUS (purple-white)
//                         canes that tip-root; black berries; gaps and edges.
//     PRICKLY GOOSEBERRY  Ribes cynosbati. Low arching shrub 0.6-1.2 m under the
//                         canopy; small lobed leaves, spiny wine-red berries.
//     MAPLE-LEAVED VIBURNUM  Viburnum acerifolium. 1-1.8 m, few stems, leaves in
//                         flat layers; cream flat clusters or blue-black fruit.
//                         THE shade shrub of dry oak woods.
//     WITCH HAZEL         Hamamelis virginiana. Vase of smooth grey-brown stems
//                         3-5 m; yellow ribbon flowers in autumn.
//     IRONWOOD            Ostrya virginiana (hophornbeam). The sub-canopy tree:
//                         one shreddy-barked stem, flat sprays, pale "hops".
//     OAK/HICKORY SEEDLINGS  Red oak, white oak, shagbark hickory seedlings in
//                         the litter, 0.4-1.2 m.
//   FERNS, SEDGES, FORBS
//     LADY FERN           Athyrium filix-femina. Lacy vase of fronds 0.6-1 m.
//     INTERRUPTED FERN    Osmunda claytoniana. Bigger vase; the tall inner
//                         fronds are INTERRUPTED mid-way by brown fertile pinnae.
//     PENNSYLVANIA SEDGE  Carex pensylvanica. Fine arching tufts 15-30 cm in
//                         carpets through the oak litter.
//     MAYAPPLE            Podophyllum peltatum. Colonies of green umbrellas
//                         30-45 cm; a white flower under the two-leaved ones.
//     WILD GERANIUM       Geranium maculatum. Palmate clumps, pink-lavender.
//     LARGE-FLOWERED TRILLIUM  T. grandiflorum. Whorl of three leaves, one big
//                         white flower (pink with age); spring drifts.
//     JACK-IN-THE-PULPIT  Arisaema triphyllum. Two three-part leaves over a
//                         striped hooded spathe; red berry club in autumn.
//     WILD COLUMBINE      Aquilegia canadensis. Wiry stems, nodding red-and-
//                         yellow flowers; dry rocky slopes and erratics.
//     WOODLAND PHLOX      Phlox divaricata. Pale blue-lavender heads, 30 cm.
//     FALSE SOLOMON'S SEAL  Maianthemum racemosum. Arching leafy stem, cream
//                         plume (red speckled berries later).
//   KETTLE-POND EDGE
//     CATTAIL             Typha latifolia. Colonies 1.5-2.6 m, brown spikes.
//     TUSSOCK SEDGE       Carex stricta. A pedestal of old leaf bases with a
//                         fountain of blades over it.
//     BUTTONBUSH          Cephalanthus occidentalis. In the water's edge; white
//                         pincushion balls (brown later).
//     RED-OSIER DOGWOOD   Cornus sericea. Thicket of red stems, white berries.
//   FUNGI AND THE FLOOR
//     MAITAKE             Grifola frondosa (hen-of-the-woods). A grey-brown
//                         rosette of fronds at the foot of an oak.
//     GIANT PUFFBALL      Calvatia gigantea. White balls in the litter.
//     OAK LEAF LITTER     Brown oak leaves, acorns, hickory husks, twigs.
//     OAK LOG             Grey-brown furrowed bark (red / white oak), mossy
//                         top; variants carry CHICKEN-OF-THE-WOODS shelves
//                         (Laetiporus), TURKEY TAIL and OYSTER mushrooms.
//     OAK STUMP           Sawn or snapped; turkey tail, chicken, oyster, moss.
//   (Bracken on the dry ridges and moss mats are borealgen's species 11 and 18
//    -- the scatter can pick those slots on the oak side too. The fly agaric,
//    which is mycorrhizal with oak, is plantgen's mushroom set.)
//   (NOT grown: common buckthorn and the bush honeysuckles. They are real and
//    thick in the Southern Unit, but they are the invasives the DNR clears;
//    this is the native floor.)
//
// Same conventions and contract as shrubgen.h/borealgen.h (shrubGenSelfCheck):
// Z-up, 10 cm voxels, palette in bands -- wood first (g + 5 <= max(r, b)),
// leaves next (g >= max(r, b) + 8), accents last (never green) -- at most 12
// colours, the z=0 layer wood only with its centroid on the centre, one
// 26-connected piece. Built from pinegen's primitives. Loaded as decor kind 9
// with PRIVATE colours, like the boreal set. Species ids start at 22 so they
// never collide with shrubgen 0..5, borealgen 6..18/20/21 or the pads (19).
//
//     std::vector<VoxModel> generateOakFloor(uint32_t seed);  // kOfCount, slot order
//     int  oakfloorgen::ofSpeciesOf(int slot);
//     bool oakfloorgen::ofSolid(int species);                 // logs, stumps
//     const char *oakfloorgen::ofSpeciesName(int species);
// ---------------------------------------------------------------------------
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "world/pinegen.h"
#include "core/gensplit.h"   // V2_GEN_DECL_ONLY / V2_GEN_INLINE -- the generators' own translation unit

namespace v2 {
namespace oakfloorgen {
using namespace ::v2::pinegen;

enum OfSpecies : int {
    kOfHazel = 22,
    kOfGrayDogwood = 23,
    kOfPricklyAsh = 24,
    kOfRaspberry = 25,
    kOfGooseberry = 26,
    kOfViburnum = 27,
    kOfWitchHazel = 28,
    kOfIronwood = 29,
    kOfSeedling = 30,
    kOfLadyFern = 31,
    kOfInterruptedFern = 32,
    kOfPennSedge = 33,
    kOfMayapple = 34,
    kOfGeranium = 35,
    kOfTrillium = 36,
    kOfJack = 37,
    kOfColumbine = 38,
    kOfPhlox = 39,
    kOfSolomon = 40,
    kOfCattail = 41,
    kOfTussock = 42,
    kOfButtonbush = 43,
    kOfRedOsier = 44,
    kOfMaitake = 45,
    kOfPuffball = 46,
    kOfLitter = 47,
    kOfLog = 48,
    kOfStump = 49,
    // SOUTHERN NEW ENGLAND'S OWN (2026-09-27: the oak wood is Pachaug State
    // Forest, Connecticut): mountain laurel -- the state flower, the evergreen
    // thicket under the oaks that is the signature of the place -- highbush
    // blueberry and sweet pepperbush round the ponds and swamps, hay-scented
    // fern in carpets, Canada mayflower and the pink lady's slipper in the litter.
    kOfLaurel = 50,
    kOfHighbush = 51,
    kOfPepperbush = 52,
    kOfHayFern = 53,
    kOfMayflower = 54,
    kOfLadySlipper = 55,
    // THE SOUTHERN APPALACHIANS (user 2026-09-27: "recreate the Appalachian Oak
    // Forests") -- Hazel Creek's understory beyond the laurel: the rosebay
    // thickets along every stream, flame azalea on the dry slopes, dog-hobble
    // arching over the creek banks, flowering dogwood under the oaks, galax
    // and Christmas fern carpeting the ground.
    kOfRosebay = 56,
    kOfFlameAzalea = 57,
    kOfDogHobble = 58,
    kOfFlDogwood = 59,
    kOfGalax = 60,
    kOfXmasFern = 61,
};
inline constexpr int kOfFirstSpecies = kOfHazel, kOfLastSpecies = kOfXmasFern;
inline constexpr int kOfSpeciesCount = kOfLastSpecies - kOfFirstSpecies + 1;

inline const char *ofSpeciesName(int s) {
    static const char *const kN[kOfSpeciesCount] = {
        "american hazelnut", "gray dogwood",     "prickly ash",       "black raspberry",   "prickly gooseberry",
        "maple-leaved viburnum", "witch hazel",  "ironwood",          "oak/hickory seedlings", "lady fern",
        "interrupted fern",  "pennsylvania sedge", "mayapple",        "wild geranium",     "large-flowered trillium",
        "jack-in-the-pulpit", "wild columbine",  "woodland phlox",    "false solomon's seal", "cattail",
        "tussock sedge",     "buttonbush",       "red-osier dogwood", "maitake",           "giant puffball",
        "oak leaf litter",   "oak log",          "oak stump",         "mountain laurel",   "highbush blueberry",
        "sweet pepperbush",  "hay-scented fern", "canada mayflower",  "pink lady's slipper", "rosebay rhododendron",
        "flame azalea",      "dog-hobble",       "flowering dogwood", "galax",             "christmas fern"};
    return s >= kOfFirstSpecies && s <= kOfLastSpecies ? kN[s - kOfFirstSpecies] : "?";
}

struct OfSlot {
    int species;
    float size;   // height (logs: length), metres
    float wide;   // footprint across (logs: diameter), metres
    int variant;  // species-specific: flower vs fruit, red vs white oak, which fungus...
};
inline constexpr std::array<OfSlot, 104> kOfSlots{{
    // shrubs
    {kOfHazel, 1.5f, 1.6f, 0}, {kOfHazel, 2.0f, 2.2f, 1}, {kOfHazel, 2.6f, 2.6f, 1}, {kOfHazel, 3.0f, 3.0f, 0},
    {kOfGrayDogwood, 1.4f, 1.4f, 0}, {kOfGrayDogwood, 2.0f, 2.2f, 1}, {kOfGrayDogwood, 2.8f, 2.6f, 1},
    {kOfPricklyAsh, 1.6f, 1.6f, 0}, {kOfPricklyAsh, 2.6f, 2.4f, 1},
    {kOfRaspberry, 0.9f, 1.8f, 0}, {kOfRaspberry, 1.3f, 2.4f, 1}, {kOfRaspberry, 1.6f, 2.8f, 1},
    {kOfGooseberry, 0.7f, 1.2f, 0}, {kOfGooseberry, 1.1f, 1.6f, 1},
    {kOfViburnum, 0.8f, 0.9f, 0}, {kOfViburnum, 1.3f, 1.3f, 1}, {kOfViburnum, 1.8f, 1.6f, 0},
    {kOfWitchHazel, 3.2f, 2.8f, 0}, {kOfWitchHazel, 4.6f, 3.6f, 1},
    {kOfIronwood, 3.6f, 2.2f, 0}, {kOfIronwood, 5.6f, 3.2f, 1},
    {kOfSeedling, 0.5f, 1.0f, 0}, {kOfSeedling, 0.9f, 1.4f, 1}, {kOfSeedling, 1.2f, 1.6f, 2},
    // ferns, sedge carpets, forbs
    {kOfLadyFern, 0.7f, 1.2f, 0}, {kOfLadyFern, 1.0f, 1.6f, 1},
    {kOfInterruptedFern, 0.9f, 1.6f, 0}, {kOfInterruptedFern, 1.2f, 2.0f, 1},
    {kOfPennSedge, 0.2f, 1.2f, 0}, {kOfPennSedge, 0.25f, 1.8f, 1}, {kOfPennSedge, 0.3f, 2.4f, 0},
    {kOfMayapple, 0.4f, 1.2f, 0}, {kOfMayapple, 0.45f, 1.8f, 0}, {kOfMayapple, 0.45f, 2.4f, 1},
    {kOfGeranium, 0.45f, 0.8f, 0}, {kOfGeranium, 0.55f, 1.2f, 1},
    {kOfTrillium, 0.35f, 0.8f, 0}, {kOfTrillium, 0.4f, 1.2f, 1},
    {kOfJack, 0.5f, 0.6f, 0}, {kOfJack, 0.6f, 0.8f, 1},
    {kOfColumbine, 0.5f, 0.6f, 0}, {kOfColumbine, 0.7f, 0.8f, 1},
    {kOfPhlox, 0.35f, 0.6f, 0}, {kOfPhlox, 0.4f, 0.9f, 1},
    {kOfSolomon, 0.6f, 0.8f, 0}, {kOfSolomon, 0.8f, 1.1f, 1},
    // the kettle-pond edge
    {kOfCattail, 1.6f, 1.2f, 0}, {kOfCattail, 2.2f, 1.8f, 1}, {kOfCattail, 2.6f, 2.4f, 1},
    {kOfTussock, 0.8f, 1.0f, 0}, {kOfTussock, 1.1f, 1.4f, 1},
    {kOfButtonbush, 1.6f, 1.6f, 0}, {kOfButtonbush, 2.6f, 2.4f, 1},
    {kOfRedOsier, 1.8f, 1.8f, 0}, {kOfRedOsier, 2.6f, 2.6f, 1},
    // fungi and the floor
    {kOfMaitake, 0.25f, 0.4f, 0}, {kOfMaitake, 0.35f, 0.6f, 1},
    {kOfPuffball, 0.3f, 0.5f, 0}, {kOfPuffball, 0.4f, 0.7f, 1},
    {kOfLitter, 0.1f, 1.2f, 0}, {kOfLitter, 0.12f, 2.0f, 1}, {kOfLitter, 0.15f, 3.0f, 0},
    // logs: 0 mossy red oak, 1 chicken-of-the-woods, 2 turkey tail + oyster, 3 old white oak
    {kOfLog, 4.0f, 0.4f, 0}, {kOfLog, 6.0f, 0.55f, 0}, {kOfLog, 5.0f, 0.5f, 1}, {kOfLog, 7.5f, 0.65f, 2},
    {kOfLog, 9.0f, 0.75f, 3},
    // stumps: 0 sawn + moss, 1 snapped + turkey tail, 2 snapped + chicken, 3 sawn old + oyster
    {kOfStump, 0.5f, 0.5f, 0}, {kOfStump, 0.9f, 0.6f, 1}, {kOfStump, 1.3f, 0.7f, 2}, {kOfStump, 0.7f, 0.8f, 3},
    // southern New England: laurel 1 is in bloom (June), highbush 1 in fruit
    {kOfLaurel, 1.2f, 1.8f, 0}, {kOfLaurel, 1.8f, 2.6f, 1}, {kOfLaurel, 2.4f, 3.2f, 0}, {kOfLaurel, 2.8f, 3.6f, 1},
    {kOfHighbush, 1.8f, 1.6f, 0}, {kOfHighbush, 2.6f, 2.2f, 1}, {kOfHighbush, 3.2f, 2.6f, 1},
    {kOfPepperbush, 1.4f, 1.4f, 0}, {kOfPepperbush, 2.2f, 2.0f, 1},
    {kOfHayFern, 0.5f, 1.4f, 0}, {kOfHayFern, 0.6f, 2.0f, 1},
    {kOfMayflower, 0.12f, 1.0f, 0}, {kOfMayflower, 0.15f, 1.6f, 1},
    {kOfLadySlipper, 0.35f, 0.6f, 0},
    // the Southern Appalachians: rosebay 1 and flame azalea 1 in bloom (June),
    // dogwood 1 in its white bracts (April), galax 1 with its wands
    {kOfRosebay, 2.2f, 3.0f, 0}, {kOfRosebay, 3.2f, 4.2f, 1}, {kOfRosebay, 4.2f, 5.0f, 0}, {kOfRosebay, 5.0f, 6.0f, 0},
    {kOfFlameAzalea, 1.6f, 1.6f, 0}, {kOfFlameAzalea, 2.4f, 2.2f, 1}, {kOfFlameAzalea, 3.0f, 2.6f, 1},
    {kOfDogHobble, 0.9f, 1.8f, 0}, {kOfDogHobble, 1.3f, 2.6f, 1}, {kOfDogHobble, 1.6f, 3.2f, 0},
    {kOfFlDogwood, 4.5f, 4.0f, 0}, {kOfFlDogwood, 6.0f, 5.5f, 1}, {kOfFlDogwood, 7.5f, 6.5f, 0},
    {kOfGalax, 0.25f, 1.4f, 0}, {kOfGalax, 0.3f, 2.0f, 1}, {kOfGalax, 0.3f, 2.8f, 0},
    {kOfXmasFern, 0.5f, 1.0f, 0}, {kOfXmasFern, 0.6f, 1.4f, 1}, {kOfXmasFern, 0.7f, 1.8f, 0},
}};
inline constexpr int kOfCount = int(kOfSlots.size());
inline int ofSpeciesOf(int slot) { return slot >= 0 && slot < kOfCount ? kOfSlots[size_t(slot)].species : kOfHazel; }
// Logs and stumps are SOLID -- something to step over, as on the boreal floor.
// Everything else here is walked through.
inline bool ofSolid(int species) { return species == kOfLog || species == kOfStump; }

// -- colours ---------------------------------------------------------------------
// wood band: g + 5 <= max(r, b); leaf band: g >= max(r, b) + 8; accents: never green.
inline constexpr PgCol kOfDuff{92, 70, 50}, kOfLitterTan{150, 120, 88}, kOfLitterRust{122, 90, 66},
    kOfLitterDark{86, 68, 56}, kOfAcorn{150, 110, 54}, kOfTwig{112, 96, 86}, kOfStraw{164, 146, 104},
    kOfStrawDark{104, 86, 66};
inline constexpr PgCol kOfSprout0{88, 128, 52}, kOfSprout1{112, 148, 62};   // sedge / seedling greens
// shrubs
inline constexpr PgCol kOfHazelBark{126, 100, 78}, kOfHazelLeaf0{80, 116, 50}, kOfHazelLeaf1{104, 138, 58},
    kOfHazelHusk{166, 146, 94}, kOfHazelNut{128, 88, 52};
inline constexpr PgCol kOfDogBark{140, 132, 142}, kOfDogBark2{112, 104, 112}, kOfDogLeaf0{84, 120, 62},
    kOfDogLeaf1{106, 138, 76}, kOfDogBerry{240, 234, 228}, kOfDogPedicel{170, 48, 64}, kOfDogFlower{236, 228, 204};
inline constexpr PgCol kOfAshBark{92, 80, 78}, kOfAshBark2{70, 60, 60}, kOfAshLeaf0{56, 98, 44},
    kOfAshLeaf1{76, 116, 54}, kOfAshFruit{156, 58, 40};
inline constexpr PgCol kOfCane{150, 126, 160}, kOfCane2{120, 84, 112}, kOfRaspLeaf0{78, 118, 58},
    kOfRaspLeaf1{102, 136, 72}, kOfRaspBlack{44, 32, 58}, kOfRaspRed{178, 36, 52};
inline constexpr PgCol kOfGooseBark{110, 84, 70}, kOfGooseLeaf0{74, 116, 56}, kOfGooseLeaf1{96, 134, 66},
    kOfGooseBerry{132, 36, 72}, kOfGooseBerry2{164, 70, 96};
inline constexpr PgCol kOfVibBark{118, 104, 98}, kOfVibLeaf0{92, 130, 60}, kOfVibLeaf1{116, 148, 72},
    kOfVibFlower{238, 230, 212}, kOfVibFruit{52, 50, 80};
inline constexpr PgCol kOfWhBark{132, 122, 116}, kOfWhBark2{106, 96, 92}, kOfWhLeaf0{88, 124, 56},
    kOfWhLeaf1{114, 144, 68}, kOfWhFlower{228, 194, 60}, kOfWhFlower2{206, 160, 44};
inline constexpr PgCol kOfIronBark{122, 98, 80}, kOfIronBark2{150, 132, 116}, kOfIronLeaf0{74, 112, 48},
    kOfIronLeaf1{96, 130, 56}, kOfIronHop{210, 198, 152};
inline constexpr PgCol kOfBbBark{116, 96, 80}, kOfBbLeaf0{58, 106, 50}, kOfBbLeaf1{82, 126, 58},
    kOfBbBall{236, 226, 198}, kOfBbSeed{142, 98, 60};
inline constexpr PgCol kOfOsierBark{170, 44, 42}, kOfOsierBark2{132, 36, 42}, kOfOsierLeaf0{76, 114, 58},
    kOfOsierLeaf1{98, 132, 70}, kOfOsierBerry{244, 236, 230};
inline constexpr PgCol kOfSeedStem{118, 84, 62}, kOfRedOakLeaf0{64, 104, 42}, kOfRedOakLeaf1{86, 124, 50},
    kOfWhiteOakLeaf0{82, 114, 62}, kOfWhiteOakLeaf1{104, 132, 74}, kOfHickLeaf0{98, 132, 54},
    kOfHickLeaf1{122, 150, 66};
// ferns, sedges, forbs
inline constexpr PgCol kOfFernCrown{100, 74, 58}, kOfLadyStipe{134, 78, 72}, kOfLady0{100, 146, 60},
    kOfLady1{126, 166, 78}, kOfIntStipe{120, 100, 76}, kOfInt0{74, 116, 50}, kOfInt1{96, 136, 60},
    kOfIntFertile{104, 70, 44};
inline constexpr PgCol kOfSedge0{104, 142, 52}, kOfSedge1{128, 160, 64}, kOfSedgeSpike{176, 156, 84};
inline constexpr PgCol kOfForbStalk{118, 96, 70}, kOfMay0{96, 140, 50}, kOfMay1{120, 160, 64},
    kOfMayFlower{244, 238, 232}, kOfMayFruit{228, 206, 90};
inline constexpr PgCol kOfGer0{78, 118, 58}, kOfGer1{100, 136, 70}, kOfGerFlower{200, 142, 204},
    kOfGerFlower2{164, 106, 176};
inline constexpr PgCol kOfTri0{66, 110, 50}, kOfTri1{88, 128, 60}, kOfTriWhite{248, 240, 238},
    kOfTriPink{234, 172, 196};
inline constexpr PgCol kOfJack0{70, 114, 52}, kOfJack1{94, 132, 64}, kOfSpathe{112, 58, 86},
    kOfSpathe2{150, 98, 118}, kOfJackBerry{206, 36, 30};
inline constexpr PgCol kOfColStem{140, 72, 72}, kOfCol0{92, 130, 90}, kOfCol1{112, 146, 104},
    kOfColRed{208, 44, 40}, kOfColYellow{238, 202, 62};
inline constexpr PgCol kOfPhl0{80, 118, 58}, kOfPhl1{102, 136, 70}, kOfPhlBlue{152, 150, 216},
    kOfPhlBlue2{124, 114, 198};
inline constexpr PgCol kOfSol0{84, 124, 60}, kOfSol1{108, 142, 74}, kOfSolPlume{238, 230, 206},
    kOfSolBerry{188, 48, 52};
// pond edge
inline constexpr PgCol kOfCat0{96, 128, 62}, kOfCat1{118, 146, 76}, kOfCatSpike{106, 66, 40},
    kOfTus0{104, 138, 66}, kOfTus1{126, 154, 80}, kOfTusStraw{180, 162, 118};
// fungi
inline constexpr PgCol kOfMaiCore{208, 198, 184}, kOfMai0{124, 108, 96}, kOfMai1{96, 84, 78},
    kOfMaiEdge{160, 146, 132};
inline constexpr PgCol kOfPuffWhite{244, 238, 228}, kOfPuffCream{226, 214, 190}, kOfPuffTan{190, 166, 124};
// oak wood
inline constexpr PgCol kOfRedOakRidge{124, 114, 108}, kOfRedOakRidgeL{150, 142, 138},
    kOfOakFurrow{64, 54, 50}, kOfWhiteOakPlate{158, 150, 146}, kOfWhiteOakPlate2{134, 124, 118},
    kOfOakHeart{168, 126, 84}, kOfOakSap{190, 160, 120}, kOfOakWeather{138, 120, 104},
    kOfOakRot{108, 80, 60};
inline constexpr PgCol kOfMoss0{64, 104, 40}, kOfMoss1{88, 126, 50};
inline constexpr PgCol kOfChicken{238, 114, 36}, kOfChickenEdge{246, 196, 58};
inline constexpr PgCol kOfTurkeyBrown{116, 82, 58}, kOfTurkeyGrey{100, 98, 114}, kOfTurkeyCream{214, 204, 186};
inline constexpr PgCol kOfOyster{208, 200, 196};
// southern New England
inline constexpr PgCol kOfLaurelBark{116, 80, 66}, kOfLaurelBark2{92, 66, 58}, kOfLaurelLeaf0{44, 84, 40},
    kOfLaurelLeaf1{64, 104, 46}, kOfLaurelFlower{238, 204, 214}, kOfLaurelPink{214, 140, 168};
inline constexpr PgCol kOfHbBark{128, 96, 84}, kOfHbTwig{150, 82, 74}, kOfHbLeaf0{82, 120, 72}, kOfHbLeaf1{104, 140, 88},
    kOfHbBerry{60, 72, 132}, kOfHbBloom{236, 230, 222};
inline constexpr PgCol kOfPepBark{124, 110, 100}, kOfPepLeaf0{84, 126, 56}, kOfPepLeaf1{106, 146, 68},
    kOfPepSpike{244, 234, 226};
inline constexpr PgCol kOfHayStipe{150, 118, 86}, kOfHay0{128, 166, 74}, kOfHay1{154, 184, 96};
inline constexpr PgCol kOfMfl0{80, 126, 52}, kOfMfl1{102, 144, 62}, kOfMflWhite{248, 238, 232};
inline constexpr PgCol kOfSlip0{82, 118, 60}, kOfSlip1{100, 134, 70}, kOfSlipPink{220, 132, 168}, kOfSlipVein{192, 100, 142};
// the Southern Appalachians
inline constexpr PgCol kOfRbBark{104, 84, 70}, kOfRbBark2{86, 70, 60}, kOfRbLeaf0{34, 70, 36}, kOfRbLeaf1{50, 90, 42},
    kOfRbTruss{242, 226, 232}, kOfRbPink{224, 172, 196};
inline constexpr PgCol kOfAzBark{112, 92, 74}, kOfAzLeaf0{80, 122, 48}, kOfAzLeaf1{100, 142, 58}, kOfAzOrange{242, 124, 36},
    kOfAzRed{226, 82, 30};
inline constexpr PgCol kOfDhStem{128, 62, 50}, kOfDhLeaf0{36, 82, 40}, kOfDhLeaf1{58, 104, 46}, kOfDhBloom{244, 236, 226};
inline constexpr PgCol kOfDwBark{98, 86, 80}, kOfDwBark2{78, 70, 66}, kOfDwLeaf0{72, 114, 46}, kOfDwLeaf1{90, 132, 54},
    kOfDwBract{246, 238, 230}, kOfDwBerry{200, 40, 40};
inline constexpr PgCol kOfGx0{40, 84, 38}, kOfGx1{62, 100, 44}, kOfGxWand{246, 238, 230};
inline constexpr PgCol kOfXf0{30, 72, 38}, kOfXf1{46, 92, 44};

// -- helpers ----------------------------------------------------------------------
// The palette, built in its bands: wood(), then leaves(), then accent().
struct OfPal {
    PgPal pal;
    PgGrid *g;
    explicit OfPal(PgGrid &grid) : g(&grid) {}
    uint8_t wood(PgCol c) { return pal.add(c); }
    void leaves() { g->firstLeaf = uint8_t(pal.c.size() + 1); }
    uint8_t leaf(PgCol c) { return pal.add(c); }
    uint8_t acc(PgCol c) { return pal.add(c); }
};

inline float ofSqr(float v) { return v * v; }

// A porous blob of leaves (borealgen's spray), squashed vertically.
inline void ofSpray(PgGrid &g, PgRng &r, PgV3 c, float rad, float squash, uint8_t l0, uint8_t l1,
                    float fill = 0.72f) {
    const int R = int(std::ceil(rad)) + 1;
    for (int dz = -R; dz <= R; ++dz)
        for (int dy = -R; dy <= R; ++dy)
            for (int dx = -R; dx <= R; ++dx) {
                const float fx = float(dx) / rad, fy = float(dy) / rad, fz = float(dz) / std::max(0.4f, rad * squash);
                const float d = std::sqrt(fx * fx + fy * fy + fz * fz);
                if (d > 1.05f || r.f() > fill * (1.1f - 0.5f * d)) continue;
                const PgV3 q = c + PgV3{float(dx), float(dy), float(dz)};
                if (q.z < 1.0f) continue;
                g.putf(q, (fz + r.range(-0.5f, 0.5f)) > 0.1f ? l1 : l0);
            }
}

// Nothing but wood on the ground layer.
inline void ofStripGround(PgGrid &g) {
    for (int y = 0; y < g.ny; ++y)
        for (int x = 0; x < g.nx; ++x) {
            uint8_t &v = g.v[g.idx(x, y, 0)];
            if (v >= g.firstLeaf) v = 0;
        }
}

// THE BASE ON THE CENTRE, WHATEVER THE PATCH DID: every z=0 voxel gets its
// point-mirror filled with `fill` (a litter/duff colour, wood band), so the
// ground layer's centroid is exactly the centre. On an oak floor a brown voxel
// of leaf litter at ground level is what the ground already looks like.
inline void ofMirrorBase(PgGrid &g, uint8_t fill) {
    std::vector<uint8_t> add(size_t(g.nx) * size_t(g.ny), 0);
    for (int y = 0; y < g.ny; ++y)
        for (int x = 0; x < g.nx; ++x)
            if (g.v[g.idx(x, y, 0)]) {
                const int mx = 2 * g.cx - x, my = 2 * g.cy - y;
                if (mx >= 0 && my >= 0 && mx < g.nx && my < g.ny && !g.v[g.idx(mx, my, 0)])
                    add[size_t(mx) + size_t(my) * size_t(g.nx)] = 1;
            }
    for (int y = 0; y < g.ny; ++y)
        for (int x = 0; x < g.nx; ++x)
            if (add[size_t(x) + size_t(y) * size_t(g.nx)]) g.v[g.idx(x, y, 0)] = fill;
}

// A litter skin at z=0 over a noisy disc: oak leaves, the floor under a patch.
inline void ofLitterSkin(PgGrid &g, uint32_t hs, float R, float fill, const uint8_t *cols, int nCols) {
    const int iR = int(std::ceil(R)) + 1;
    for (int y = -iR; y <= iR; ++y)
        for (int x = -iR; x <= iR; ++x) {
            const float d = std::sqrt(float(x * x + y * y)) / std::max(1.0f, R);
            const float n = pgNoise3(float(x) * 0.35f, float(y) * 0.35f, 0.0f, hs);
            if (d > 0.75f + 0.35f * n) continue;
            if (pgHashF(pgHash3(x, y, 0, hs ^ 0x1177u)) > fill) continue;
            const float m = pgNoise3(float(x) * 0.5f, float(y) * 0.5f, 3.0f, hs ^ 0x33u);
            const int k = std::clamp(int(m * float(nCols) + (pgHashF(pgHash3(x, y, 1, hs)) - 0.5f)), 0, nCols - 1);
            g.put(x, y, 0, cols[k]);
        }
}

// ============================================================================
// SHRUBS: a clump of stems with leafy shoots (hazel, dogwoods, prickly ash,
// viburnum, witch hazel, buttonbush) or arching canes (raspberry, gooseberry)
// ============================================================================
enum OfAccMode : int { kAccNone, kAccHang, kAccCyme, kAccBall, kAccRibbon, kAccHusk };

inline VoxModel ofShrub(uint32_t seed, const OfSlot &sl) {
    PgRng r(seed);
    const int H = std::max(6, int(sl.size * 10.0f));
    const int half = int(sl.wide * 5.0f) + 4;
    PgGrid g(half, half, H + 3);
    OfPal P(g);
    uint8_t stem = 0, stem2 = 0, l0 = 0, l1 = 0, a0 = 0, a1 = 0;
    int nLo = 6, nHi = 10, mode = kAccNone;
    float spreadF = 0.35f, leanF = 0.2f, sprayR = 2.2f, squash = 0.75f, fill = 0.72f, accP = 0.2f, thick = 1.0f;
    bool arch = false;
    const bool v1 = sl.variant == 1;
    switch (sl.species) {
        case kOfHazel:
            stem = P.wood(kOfHazelBark), stem2 = stem;
            P.leaves(), l0 = P.leaf(kOfHazelLeaf0), l1 = P.leaf(kOfHazelLeaf1);
            if (v1) a0 = P.acc(kOfHazelHusk), a1 = P.acc(kOfHazelNut), mode = kAccHusk, accP = 0.25f;
            nLo = 9, nHi = 15, spreadF = 0.45f, leanF = 0.28f, sprayR = 2.4f, squash = 0.65f;
            break;
        case kOfGrayDogwood:
            stem = P.wood(kOfDogBark), stem2 = P.wood(kOfDogBark2);
            P.leaves(), l0 = P.leaf(kOfDogLeaf0), l1 = P.leaf(kOfDogLeaf1);
            if (v1) a0 = P.acc(kOfDogBerry), a1 = P.acc(kOfDogPedicel);
            else a0 = P.acc(kOfDogFlower);
            mode = kAccCyme, accP = 0.45f;
            nLo = 10, nHi = 16, spreadF = 0.35f, leanF = 0.15f, sprayR = 2.0f, squash = 0.7f;
            break;
        case kOfPricklyAsh:
            stem = P.wood(kOfAshBark), stem2 = P.wood(kOfAshBark2);
            P.leaves(), l0 = P.leaf(kOfAshLeaf0), l1 = P.leaf(kOfAshLeaf1);
            a0 = P.acc(kOfAshFruit), mode = kAccHang, accP = v1 ? 0.35f : 0.15f;
            nLo = 4, nHi = 7, spreadF = 0.3f, leanF = 0.2f, sprayR = 2.1f, squash = 0.55f, fill = 0.62f;
            break;
        case kOfRaspberry:
            stem = P.wood(kOfCane), stem2 = P.wood(kOfCane2);
            P.leaves(), l0 = P.leaf(kOfRaspLeaf0), l1 = P.leaf(kOfRaspLeaf1);
            a0 = P.acc(v1 ? kOfRaspBlack : kOfRaspRed), a1 = P.acc(v1 ? kOfRaspRed : kOfRaspBlack);
            mode = kAccHang, accP = 0.35f, arch = true;
            nLo = 7, nHi = 11, spreadF = 0.8f, leanF = 0.0f, sprayR = 1.7f, squash = 0.6f, fill = 0.85f;
            break;
        case kOfGooseberry:
            stem = P.wood(kOfGooseBark), stem2 = stem;
            P.leaves(), l0 = P.leaf(kOfGooseLeaf0), l1 = P.leaf(kOfGooseLeaf1);
            a0 = P.acc(kOfGooseBerry), a1 = P.acc(kOfGooseBerry2), mode = kAccHang, accP = v1 ? 0.35f : 0.15f;
            arch = true, nLo = 6, nHi = 9, spreadF = 0.7f, sprayR = 1.6f, squash = 0.6f, fill = 0.85f;
            break;
        case kOfViburnum:
            stem = P.wood(kOfVibBark), stem2 = stem;
            P.leaves(), l0 = P.leaf(kOfVibLeaf0), l1 = P.leaf(kOfVibLeaf1);
            a0 = P.acc(v1 ? kOfVibFruit : kOfVibFlower), mode = kAccCyme, accP = 0.35f;
            nLo = 4, nHi = 7, spreadF = 0.3f, leanF = 0.15f, sprayR = 2.5f, squash = 0.35f;   // flat layers
            break;
        case kOfWitchHazel:
            stem = P.wood(kOfWhBark), stem2 = P.wood(kOfWhBark2);
            P.leaves(), l0 = P.leaf(kOfWhLeaf0), l1 = P.leaf(kOfWhLeaf1);
            if (v1) a0 = P.acc(kOfWhFlower), a1 = P.acc(kOfWhFlower2), mode = kAccRibbon, accP = 0.5f;
            nLo = 4, nHi = 7, spreadF = 0.5f, leanF = 0.35f, sprayR = 2.6f, squash = 0.6f, thick = 1.8f;
            break;
        case kOfButtonbush:
            stem = P.wood(kOfBbBark), stem2 = stem;
            P.leaves(), l0 = P.leaf(kOfBbLeaf0), l1 = P.leaf(kOfBbLeaf1);
            a0 = P.acc(v1 ? kOfBbSeed : kOfBbBall), a1 = P.acc(v1 ? kOfBbBall : kOfBbSeed);
            mode = kAccBall, accP = 0.4f;
            nLo = 5, nHi = 9, spreadF = 0.45f, leanF = 0.3f, sprayR = 2.2f, squash = 0.7f, thick = 1.3f;
            break;
        case kOfLaurel:
            // MOUNTAIN LAUREL: crooked, twisting reddish stems in a dense
            // evergreen mound; leathery dark leaves in whorls at the tips; in
            // June flat-topped clusters of white-to-pink cup flowers.
            stem = P.wood(kOfLaurelBark), stem2 = P.wood(kOfLaurelBark2);
            P.leaves(), l0 = P.leaf(kOfLaurelLeaf0), l1 = P.leaf(kOfLaurelLeaf1);
            if (v1) a0 = P.acc(kOfLaurelFlower), a1 = P.acc(kOfLaurelPink), mode = kAccCyme, accP = 0.65f;
            nLo = 11, nHi = 16, spreadF = 0.55f, leanF = 0.2f, sprayR = 2.8f, squash = 0.6f, fill = 0.82f, thick = 1.5f;
            break;
        case kOfHighbush:
            // HIGHBUSH BLUEBERRY: an upright vase of many stems, red twigs,
            // small bluish leaves; white bells in spring, blue berries hanging.
            stem = P.wood(kOfHbBark), stem2 = P.wood(kOfHbTwig);
            P.leaves(), l0 = P.leaf(kOfHbLeaf0), l1 = P.leaf(kOfHbLeaf1);
            a0 = P.acc(v1 ? kOfHbBerry : kOfHbBloom), mode = kAccHang, accP = v1 ? 0.45f : 0.3f;
            nLo = 10, nHi = 16, spreadF = 0.35f, leanF = 0.35f, sprayR = 1.8f, squash = 0.7f, fill = 0.7f;
            break;
        case kOfPepperbush:
            // SWEET PEPPERBUSH: upright stems, clean leaves, erect white spikes
            // standing on the sprays in late summer.
            stem = P.wood(kOfPepBark), stem2 = stem;
            P.leaves(), l0 = P.leaf(kOfPepLeaf0), l1 = P.leaf(kOfPepLeaf1);
            a0 = P.acc(kOfPepSpike), a1 = a0, mode = kAccBall, accP = v1 ? 0.5f : 0.25f;
            nLo = 7, nHi = 11, spreadF = 0.3f, leanF = 0.15f, sprayR = 2.0f, squash = 0.7f;
            break;
        case kOfRosebay:
            // ROSEBAY RHODODENDRON: crooked grey-brown stems sprawling into a
            // dense evergreen thicket higher than a person, big leathery dark
            // leaves in whorls at the tips; in June white-to-pink trusses.
            stem = P.wood(kOfRbBark), stem2 = P.wood(kOfRbBark2);
            P.leaves(), l0 = P.leaf(kOfRbLeaf0), l1 = P.leaf(kOfRbLeaf1);
            if (v1) a0 = P.acc(kOfRbTruss), a1 = P.acc(kOfRbPink), mode = kAccCyme, accP = 0.55f;
            nLo = 12, nHi = 18, spreadF = 0.6f, leanF = 0.35f, sprayR = 3.2f, squash = 0.6f, fill = 0.88f, thick = 1.8f;
            break;
        case kOfFlameAzalea:
            // FLAME AZALEA: an open, slender, deciduous shrub; in June the
            // orange-to-red trumpets at every branch tip.
            stem = P.wood(kOfAzBark), stem2 = stem;
            P.leaves(), l0 = P.leaf(kOfAzLeaf0), l1 = P.leaf(kOfAzLeaf1);
            if (v1) a0 = P.acc(kOfAzOrange), a1 = P.acc(kOfAzRed), mode = kAccCyme, accP = 0.7f;
            nLo = 5, nHi = 8, spreadF = 0.35f, leanF = 0.2f, sprayR = 2.0f, squash = 0.7f, fill = 0.6f;
            break;
        case kOfDogHobble:
            // DOG-HOBBLE: arching red stems in a tangle along the creek banks,
            // glossy evergreen leaves, white bells hanging under in spring.
            stem = P.wood(kOfDhStem), stem2 = stem;
            P.leaves(), l0 = P.leaf(kOfDhLeaf0), l1 = P.leaf(kOfDhLeaf1);
            a0 = P.acc(kOfDhBloom), mode = kAccHang, accP = v1 ? 0.4f : 0.1f, arch = true;
            nLo = 9, nHi = 14, spreadF = 0.8f, leanF = 0.0f, sprayR = 1.8f, squash = 0.6f, fill = 0.85f;
            break;
        case kOfFlDogwood:
            // FLOWERING DOGWOOD: a small understory tree, one or two short
            // trunks and near-level branches in flat tiers; white bracts in
            // April, red berries by autumn.
            stem = P.wood(kOfDwBark), stem2 = P.wood(kOfDwBark2);
            P.leaves(), l0 = P.leaf(kOfDwLeaf0), l1 = P.leaf(kOfDwLeaf1);
            a0 = P.acc(v1 ? kOfDwBract : kOfDwBerry), mode = v1 ? kAccCyme : kAccHang, accP = v1 ? 0.6f : 0.15f;
            nLo = 3, nHi = 5, spreadF = 0.55f, leanF = 0.3f, sprayR = 3.4f, squash = 0.4f, fill = 0.85f, thick = 2.0f;
            break;
        default:   // red-osier dogwood
            stem = P.wood(kOfOsierBark), stem2 = P.wood(kOfOsierBark2);
            P.leaves(), l0 = P.leaf(kOfOsierLeaf0), l1 = P.leaf(kOfOsierLeaf1);
            a0 = P.acc(kOfOsierBerry), mode = kAccCyme, accP = v1 ? 0.4f : 0.2f;
            nLo = 8, nHi = 14, spreadF = 0.5f, leanF = 0.35f, sprayR = 2.0f, squash = 0.7f;
            break;
    }
    const float W = float(half - 3);
    const int nStem = r.irange(nLo, nHi);
    auto accent = [&](PgV3 e, float rad) {
        if (!a0 || r.f() >= accP) return;
        switch (mode) {
            case kAccHang:   // berries hanging under the spray
                g.putf(e + PgV3{r.range(-1, 1), r.range(-1, 1), -rad * 0.6f}, a0);
                if (a1 && r.f() < 0.4f) g.putf(e + PgV3{r.range(-1, 1), r.range(-1, 1), -rad * 0.4f}, a1);
                break;
            case kAccCyme: {   // a flat-topped cluster ON the spray
                const PgV3 t = e + PgV3{0, 0, std::max(1.0f, rad * squash) + 0.5f};
                g.putf(t, a0), g.putf(t + PgV3{1, 0, 0}, a0), g.putf(t + PgV3{0, 1, 0}, a0);
                if (a1) g.putf(t + PgV3{0, 0, -1}, a1);   // the red stalks under the white berries
                break;
            }
            case kAccBall: {   // a pincushion ball on its own stalk above the leaves
                const PgV3 t = e + PgV3{r.range(-1, 1), r.range(-1, 1), std::max(1.0f, rad * squash) + 1.0f};
                g.putf(t, r.f() < 0.8f ? a0 : a1), g.putf(t + PgV3{0, 0, 1}, a0);
                break;
            }
            case kAccRibbon:   // yellow ribbon flowers along the twig
                for (int k = 0; k < 3; ++k) g.putf(e + PgV3{r.range(-2, 2), r.range(-2, 2), r.range(-1, 1)}, k ? a0 : a1);
                break;
            case kAccHusk:   // a nut in its ragged husk, at a spray's edge
                g.putf(e + PgV3{r.range(-1.5f, 1.5f), r.range(-1.5f, 1.5f), -rad * 0.3f}, a0);
                g.putf(e + PgV3{r.range(-1.5f, 1.5f), r.range(-1.5f, 1.5f), -rad * 0.3f - 1.0f}, a1);
                break;
            default: break;
        }
    };
    for (int k = 0; k < nStem; ++k) {
        const float az = r.range(0.0f, 2.0f * kPgPi);
        const PgV3 dir{std::cos(az), std::sin(az), 0.0f};
        // A CLUMP, NOT A TRUNK: stems from a root crown, some of them young
        // suckers standing off to the side, leafy right down.
        const bool sucker = !arch && r.f() < 0.3f;
        const float top = float(H) * (sucker ? r.range(0.3f, 0.6f) : r.range(0.6f, 1.0f));
        const PgV3 A = dir * r.range(0.5f, std::max(1.5f, W * (sucker ? 0.4f : 0.15f)));
        PgV3 B, C;
        if (arch) {
            // A CANE: up and over, the tip coming back down toward the ground
            const float out = std::min(W - 1.0f, W * r.range(0.55f, 1.0f));
            B = A + dir * out + PgV3{0, 0, top * r.range(0.15f, 0.4f)};
            C = A + dir * (out * 0.35f) + PgV3{0, 0, top * 1.7f};
        } else {
            const float out = W * r.range(spreadF * 0.5f, spreadF) + top * leanF * r.range(0.3f, 1.0f);
            B = A + dir * std::min(W - sprayR, out) + PgV3{0, 0, top};
            C = A + dir * (out * 0.25f) + PgV3{0, 0, top * 0.6f};
        }
        const float rs = arch ? 0.0f : std::clamp(float(H) / 150.0f, 0.05f, 0.3f) * thick * r.range(0.8f, 1.2f);
        const int ns = std::max(5, int(top / 2.0f));
        PgV3 prev = A;
        for (int i = 1; i <= ns; ++i) {
            const float t = float(i) / float(ns);
            const PgV3 p = pgBez(A, C, B, t);
            const uint8_t c = (stem2 != stem && (pgHash(seed + uint32_t(k * 97 + i)) & 3u) == 0u) ? stem2 : stem;
            pgLimb(g, prev, p, rs * (1.0f - 0.6f * float(i - 1) / float(ns)), rs * (1.0f - 0.6f * t), c);
            if (arch) {
                // leaves all along a cane, in small trifoliate sprays
                if (t > 0.15f && r.f() < 0.95f) {
                    const PgV3 e = p + PgV3{r.range(-1.2f, 1.2f), r.range(-1.2f, 1.2f), r.range(0.0f, 1.0f)};
                    ofSpray(g, r, e, sprayR * r.range(0.8f, 1.2f), squash, l0, l1, fill);
                    accent(e, sprayR);
                }
            } else if (t > 0.2f && r.f() < 0.8f) {
                const float saz = az + r.range(-1.6f, 1.6f);
                const PgV3 e = p + PgV3{std::cos(saz), std::sin(saz), r.range(-0.1f, 0.6f)} * r.range(2.0f, 4.5f);
                pgLine(p, e, [&](int x, int y, int z, float) { g.put(x, y, z, stem); });
                const float rr = sprayR * r.range(0.75f, 1.15f);
                ofSpray(g, r, e, rr, squash, l0, l1, fill);
                accent(e, rr);
            }
            prev = p;
        }
        if (!arch) {
            ofSpray(g, r, B, sprayR * 1.2f, squash, l0, l1, fill);
            accent(B, sprayR * 1.2f);
        }
    }
    ofStripGround(g);
    ofMirrorBase(g, stem);
    return pgFinish(g, P.pal);
}

// ============================================================================
// IRONWOOD: one shreddy stem, flat sprays in tiers, pale hops
// ============================================================================
inline VoxModel ofIronwood(uint32_t seed, const OfSlot &sl) {
    PgRng r(seed);
    const int H = int(sl.size * 10.0f);
    const int half = int(sl.wide * 5.0f) + 3;
    PgGrid g(half, half, H + 3);
    OfPal P(g);
    const uint8_t b0 = P.wood(kOfIronBark), b1 = P.wood(kOfIronBark2);
    P.leaves();
    const uint8_t l0 = P.leaf(kOfIronLeaf0), l1 = P.leaf(kOfIronLeaf1);
    const uint8_t hop = sl.variant ? P.acc(kOfIronHop) : uint8_t(0);
    const float lean = r.range(-1.0f, 1.0f), leanY = r.range(-1.0f, 1.0f);
    const float trunkR = std::max(0.6f, float(H) / 45.0f);
    const PgV3 top{lean, leanY, float(H) * 0.9f};
    pgLimb(g, PgV3{0, 0, 0}, top, trunkR, 0.2f, b0);
    // shreddy bark: long vertical strips peel lighter
    const uint32_t hs = pgHash(seed ^ 0x1409u);
    for (int z = 0; z < g.nz; ++z)
        for (int y = 0; y < g.ny; ++y)
            for (int x = 0; x < g.nx; ++x) {
                uint8_t &v = g.v[g.idx(x, y, z)];
                if (v == b0 && pgHashF(pgHash3(x, y, z / 3, hs)) < 0.35f) v = b1;
            }
    const float W = float(half - 3);
    const int tiers = std::max(6, H / 3);
    for (int k = 0; k < tiers; ++k) {
        const float t = 0.35f + 0.6f * float(k) / float(tiers - 1);
        const PgV3 base = top * t;
        const float az = r.range(0.0f, 2.0f * kPgPi);
        // an ovoid crown: longest branches a little below the middle
        const float len = W * (0.45f + 0.55f * std::sin(kPgPi * std::min(1.0f, (t - 0.25f) / 0.8f))) * r.range(0.7f, 1.0f);
        const PgV3 dir{std::cos(az), std::sin(az), r.range(0.15f, 0.45f)};
        const PgV3 e = base + dir * len;
        pgLimb(g, base, e, 0.35f, 0.0f, b0);
        // flat sprays along the branch: hornbeam leaves lie in planes
        for (float s = len * 0.25f; s <= len; s += 2.0f) {
            const PgV3 q = base + dir * s + PgV3{r.range(-1, 1), r.range(-1, 1), 0.0f};
            ofSpray(g, r, q, 2.6f * r.range(0.8f, 1.2f), 0.45f, l0, l1, 0.8f);
            if (hop && r.f() < 0.3f) g.putf(q + PgV3{r.range(-1.5f, 1.5f), r.range(-1.5f, 1.5f), -1.0f}, hop);
        }
    }
    ofSpray(g, r, top + PgV3{0, 0, 1}, 2.4f, 0.7f, l0, l1, 0.75f);
    ofStripGround(g);
    ofMirrorBase(g, b0);
    return pgFinish(g, P.pal);
}

// ============================================================================
// SEEDLINGS: oak and hickory seedlings rising out of the litter
// ============================================================================
inline VoxModel ofSeedlings(uint32_t seed, const OfSlot &sl) {
    PgRng r(seed);
    const int H = std::max(4, int(sl.size * 10.0f + 0.5f));
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, H + 3);
    OfPal P(g);
    const uint8_t stem = P.wood(kOfSeedStem), lt = P.wood(kOfLitterTan), lr = P.wood(kOfLitterRust),
                  ld = P.wood(kOfLitterDark);
    P.leaves();
    const PgCol c0 = sl.variant == 0 ? kOfRedOakLeaf0 : (sl.variant == 1 ? kOfWhiteOakLeaf0 : kOfHickLeaf0);
    const PgCol c1 = sl.variant == 0 ? kOfRedOakLeaf1 : (sl.variant == 1 ? kOfWhiteOakLeaf1 : kOfHickLeaf1);
    const uint8_t l0 = P.leaf(c0), l1 = P.leaf(c1);
    const uint8_t lit[3] = {ld, lr, lt};
    const float R = float(half - 1);
    ofLitterSkin(g, pgHash(seed ^ 0x5EEDu), R, 0.55f, lit, 3);
    const int n = r.irange(3, 6);
    for (int k = 0; k < n; ++k) {
        const float a = r.range(0.0f, 2.0f * kPgPi), d = (k == 0 ? 0.0f : (R - 2.0f) * std::sqrt(r.f()));
        const PgV3 A{std::cos(a) * d, std::sin(a) * d, 0.0f};
        const float h = float(H) * (k == 0 ? 1.0f : r.range(0.35f, 0.9f));
        const PgV3 T = A + PgV3{r.range(-0.8f, 0.8f), r.range(-0.8f, 0.8f), h};
        pgLine(A, T, [&](int x, int y, int z, float) { g.put(x, y, z, stem); });
        // the leaves: oak -- a few lobed leaves clustered at the tip and one
        // node below; hickory -- one compound leaf of five leaflets
        const int nodes = h > 6.0f ? 2 : 1;
        for (int nd = 0; nd < nodes; ++nd) {
            const PgV3 c = nd == 0 ? T : A + (T - A) * 0.6f;
            const int nl = sl.variant == 2 ? 5 : r.irange(3, 5);
            const float baz = r.range(0.0f, 2.0f * kPgPi);
            for (int lf = 0; lf < nl; ++lf) {
                const float laz = baz + 2.0f * kPgPi * float(lf) / float(nl) + r.range(-0.3f, 0.3f);
                const PgV3 ld3{std::cos(laz), std::sin(laz), sl.variant == 2 ? 0.25f : 0.1f};
                const int len = sl.variant == 2 ? 3 : 2;
                for (int s = 1; s <= len; ++s) {
                    const PgV3 p = c + ld3 * float(s);
                    g.putf(p, s == len ? l1 : l0);
                    // lobes: a voxel either side of the midrib
                    if (s == len - 1 || len == 2) {
                        const PgV3 side{-ld3.y, ld3.x, 0.0f};
                        g.putf(p + side, l0), g.putf(p - side, l1);
                    }
                }
            }
            g.putf(c + PgV3{0, 0, 1}, l1);
        }
    }
    ofMirrorBase(g, lr);
    return pgFinish(g, P.pal);
}

// ============================================================================
// FERNS: a vase of arching fronds from one crown
// ============================================================================
inline VoxModel ofFern(uint32_t seed, const OfSlot &sl) {
    PgRng r(seed);
    // hay-scented fern is lacy like the lady fern, pale yellow-green, arching
    const bool hay = sl.species == kOfHayFern;
    const bool lady = sl.species == kOfLadyFern || hay;
    const int H = std::max(5, int(sl.size * 10.0f));
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, H + 3);
    OfPal P(g);
    const uint8_t crown = P.wood(kOfFernCrown), stipe = P.wood(hay ? kOfHayStipe : lady ? kOfLadyStipe : kOfIntStipe);
    const uint8_t duff = P.wood(kOfLitterRust);
    P.leaves();
    const bool xmas = sl.species == kOfXmasFern;   // the interrupted fern's form, evergreen and dark
    const uint8_t f0 = P.leaf(hay ? kOfHay0 : lady ? kOfLady0 : xmas ? kOfXf0 : kOfInt0),
                  f1 = P.leaf(hay ? kOfHay1 : lady ? kOfLady1 : xmas ? kOfXf1 : kOfInt1);
    const uint8_t fert = lady ? uint8_t(0) : P.acc(kOfIntFertile);
    // the crown: a knot of old stipe bases
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            g.put(x, y, 0, crown);
            if (x == 0 && y == 0) g.put(x, y, 1, crown);
        }
    const int nf = lady ? r.irange(7, 10) + sl.variant * 2 : r.irange(6, 8) + sl.variant * 2;
    const float R = float(half - 2);
    const float phase = r.range(0.0f, 2.0f * kPgPi);
    for (int k = 0; k < nf; ++k) {
        const float az = phase + 2.0f * kPgPi * float(k) / float(nf) + r.range(-0.25f, 0.25f);
        const PgV3 d{std::cos(az), std::sin(az), 0.0f};
        // inner fronds stand taller; in the interrupted fern THOSE are fertile
        const bool inner = (k % 3) == 0;
        const float h = float(H) * (inner ? r.range(0.9f, 1.0f) : r.range(0.65f, 0.9f));
        const float reach = std::min(R, h * (inner ? 0.55f : 0.9f) * r.range(0.8f, 1.0f));
        const PgV3 A{d.x * 0.8f, d.y * 0.8f, 1.0f};
        const PgV3 C = A + d * (reach * 0.2f) + PgV3{0, 0, h * 0.95f};
        const PgV3 B = A + d * reach + PgV3{0, 0, h * (inner ? 0.8f : 0.45f)};
        const float wmax = std::max(1.2f, std::min(R * 0.3f, h * (lady ? 0.15f : 0.19f)));
        const int ns = std::max(6, int(h * 1.6f));
        const bool fertile = !lady && inner && sl.species == kOfInterruptedFern;
        PgV3 prev = A;
        for (int i = 0; i <= ns; ++i) {
            const float t = float(i) / float(ns);
            const PgV3 p = pgBez(A, C, B, t);
            const PgV3 tg = pgBezTan(A, C, B, t);
            const bool stipePart = t < 0.14f;
            pgLine(prev, p, [&](int x, int y, int z, float) { g.put(x, y, z, stipePart ? stipe : f0); });
            prev = p;
            if (stipePart) continue;
            // lance-shaped: widest a little below the middle, tapering both ways
            const float u = (t - 0.14f) / 0.86f;
            const float w = wmax * std::pow(std::sin(kPgPi * std::min(1.0f, u * 0.95f + 0.05f)), 0.8f) * (1.0f - 0.35f * u);
            // across the frond, level: from the tangent, or the frond's own
            // bearing where the rachis still stands upright
            PgV3 side{-tg.y, tg.x, 0.0f};
            side = pgLen(side) > 0.3f ? pgNorm(side) : PgV3{-d.y, d.x, 0.0f};
            const bool fz = fertile && u > 0.25f && u < 0.5f;   // THE INTERRUPTION
            if (!fz && (i & 1)) continue;   // pinnae in a comb, gaps between
            for (float s = 1.0f; s <= w + 0.01f; s += 1.0f) {
                if (lady && r.f() < 0.2f) continue;   // lacy
                const PgV3 off = side * s + tg * (s * 0.25f) + PgV3{0, 0, -s * 0.22f};
                const uint8_t c = fz ? fert : (s > w * 0.55f ? f1 : f0);
                if (fz && s > w * 0.5f) continue;   // fertile pinnae are short, bunched
                g.putf(p + off, c);
                g.putf(p - side * (2.0f * s) + off, c);
            }
        }
    }
    for (int y = -2; y <= 2; ++y)
        for (int x = -2; x <= 2; ++x)
            if (!g.v[g.idx(x + g.cx, y + g.cy, 0)] && (x * x + y * y) <= 5 && r.f() < 0.6f) g.put(x, y, 0, duff);
    ofStripGround(g);
    ofMirrorBase(g, duff);
    return pgFinish(g, P.pal);
}

// ============================================================================
// PENNSYLVANIA SEDGE: fine arching tufts in a carpet through the litter
// ============================================================================
inline VoxModel ofPennSedge(uint32_t seed, const OfSlot &sl) {
    PgRng r(seed);
    const int H = std::max(2, int(sl.size * 10.0f + 0.5f));
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, H + 2);
    OfPal P(g);
    const uint8_t base = P.wood(kOfStrawDark), lt = P.wood(kOfLitterTan), lr = P.wood(kOfLitterRust);
    P.leaves();
    const uint8_t s0 = P.leaf(kOfSedge0), s1 = P.leaf(kOfSedge1);
    const uint8_t spike = P.acc(kOfSedgeSpike);
    const float R = float(half - 2);
    const uint32_t hs = pgHash(seed ^ 0x5ED6u);
    const uint8_t lit[2] = {lr, lt};
    ofLitterSkin(g, hs ^ 9u, R + 1.0f, 0.5f, lit, 2);
    for (int ty = -half; ty <= half; ty += 2)
        for (int tx = -half; tx <= half; tx += 2) {
            const float x0 = float(tx) + r.range(-0.8f, 0.8f), y0 = float(ty) + r.range(-0.8f, 0.8f);
            const float d = std::sqrt(x0 * x0 + y0 * y0) / std::max(1.0f, R);
            const float n = pgNoise3(x0 * 0.25f, y0 * 0.25f, 0.0f, hs);
            if (d > 0.7f + 0.35f * n || r.f() < 0.15f) continue;
            const PgV3 A{x0, y0, 0.0f};
            g.putf(A, base);
            const float h = float(H) * r.range(0.6f, 1.0f);
            const int blades = r.irange(4, 7);
            for (int b = 0; b < blades; ++b) {
                const float az = r.range(0.0f, 2.0f * kPgPi);
                const PgV3 dd{std::cos(az), std::sin(az), 0.0f};
                const float len = r.range(1.5f, 3.2f);
                for (float s = 0.0f; s <= len; s += 0.5f) {
                    const float u = s / len;
                    const float z = 1.0f + (h - 1.0f) * std::sin(0.5f * kPgPi * std::min(1.0f, u / 0.6f)) - (u > 0.85f ? 0.7f : 0.0f);
                    g.putf(A + dd * s + PgV3{0, 0, z}, (b & 1) ? s1 : s0);
                }
            }
            if (sl.variant == 1 ? r.f() < 0.3f : r.f() < 0.08f) g.putf(A + PgV3{0, 0, h + 0.5f}, spike);
        }
    ofStripGround(g);
    ofMirrorBase(g, lr);
    return pgFinish(g, P.pal);
}

// ============================================================================
// FORB PATCHES: mayapple, geranium, trillium, jack, columbine, phlox, Solomon's seal
// ============================================================================
inline VoxModel ofForbs(uint32_t seed, const OfSlot &sl) {
    PgRng r(seed);
    const int H = std::max(3, int(sl.size * 10.0f + 0.5f));
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, H + 3);
    OfPal P(g);
    const uint8_t stalk = P.wood(kOfForbStalk), lr = P.wood(kOfLitterRust), lt = P.wood(kOfLitterTan);
    uint8_t colStem = 0;
    if (sl.species == kOfColumbine) colStem = P.wood(kOfColStem);
    P.leaves();
    uint8_t l0 = 0, l1 = 0, a0 = 0, a1 = 0;
    const bool v1 = sl.variant == 1;
    float perM2 = 8.0f;
    switch (sl.species) {
        case kOfMayapple:
            l0 = P.leaf(kOfMay0), l1 = P.leaf(kOfMay1), a0 = P.acc(v1 ? kOfMayFruit : kOfMayFlower), perM2 = 22.0f;
            break;
        case kOfGeranium:
            l0 = P.leaf(kOfGer0), l1 = P.leaf(kOfGer1), a0 = P.acc(kOfGerFlower), a1 = P.acc(kOfGerFlower2), perM2 = 7.0f;
            break;
        case kOfTrillium:
            l0 = P.leaf(kOfTri0), l1 = P.leaf(kOfTri1), a0 = P.acc(kOfTriWhite), a1 = P.acc(kOfTriPink), perM2 = 14.0f;
            break;
        case kOfJack:
            l0 = P.leaf(kOfJack0), l1 = P.leaf(kOfJack1);
            if (v1) a0 = P.acc(kOfJackBerry), a1 = P.acc(kOfSpathe);
            else a0 = P.acc(kOfSpathe), a1 = P.acc(kOfSpathe2);
            perM2 = 8.0f;
            break;
        case kOfColumbine:
            l0 = P.leaf(kOfCol0), l1 = P.leaf(kOfCol1), a0 = P.acc(kOfColRed), a1 = P.acc(kOfColYellow), perM2 = 9.0f;
            break;
        case kOfPhlox:
            l0 = P.leaf(kOfPhl0), l1 = P.leaf(kOfPhl1), a0 = P.acc(kOfPhlBlue), a1 = P.acc(kOfPhlBlue2), perM2 = 14.0f;
            break;
        case kOfMayflower:
            l0 = P.leaf(kOfMfl0), l1 = P.leaf(kOfMfl1), a0 = P.acc(kOfMflWhite), perM2 = 40.0f;
            break;
        case kOfLadySlipper:
            l0 = P.leaf(kOfSlip0), l1 = P.leaf(kOfSlip1), a0 = P.acc(kOfSlipPink), a1 = P.acc(kOfSlipVein), perM2 = 6.0f;
            break;
        case kOfGalax:
            l0 = P.leaf(kOfGx0), l1 = P.leaf(kOfGx1), a0 = P.acc(kOfGxWand), perM2 = 30.0f;
            break;
        default:   // false Solomon's seal
            l0 = P.leaf(kOfSol0), l1 = P.leaf(kOfSol1), a0 = P.acc(v1 ? kOfSolBerry : kOfSolPlume), perM2 = 7.0f;
            break;
    }
    const float R = float(half - 2);
    const uint8_t lit[2] = {lr, lt};
    ofLitterSkin(g, pgHash(seed ^ 0xF0Bu), R + 1.0f, 0.3f, lit, 2);
    const float area = kPgPi * sl.wide * sl.wide * 0.25f;
    const int n = std::max(3, int(area * perM2 * r.range(0.8f, 1.2f)));
    for (int k = 0; k < n; ++k) {
        const float a = r.range(0.0f, 2.0f * kPgPi), d = (k == 0 ? 0.0f : R * 0.85f * std::sqrt(r.f()));
        const PgV3 A{std::round(std::cos(a) * d), std::round(std::sin(a) * d), 0.0f};
        const float h = float(H) * r.range(0.7f, 1.0f);
        g.putf(A, stalk);
        auto rise = [&](PgV3 from, PgV3 to, uint8_t c) {
            pgLine(from, to, [&](int x, int y, int z, float) { g.put(x, y, z, z < 1 ? stalk : c); });
        };
        switch (sl.species) {
            case kOfMayapple: {
                // a green stalk and an umbrella leaf, deeply lobed, its rim drooping
                const bool twin = r.f() < 0.3f;
                const PgV3 top = A + PgV3{0, 0, h};
                rise(A, top, l0);
                const int nu = twin ? 2 : 1;
                const float uaz = r.range(0.0f, 2.0f * kPgPi);
                for (int u = 0; u < nu; ++u) {
                    const PgV3 c = twin ? top + PgV3{std::cos(uaz + kPgPi * float(u)) * 1.6f, std::sin(uaz + kPgPi * float(u)) * 1.6f, 0.0f}
                                        : top;
                    if (twin) pgLine(top - PgV3{0, 0, 1}, c, [&](int x, int y, int z, float) { g.put(x, y, z, l0); });
                    const float ur = r.range(1.4f, 2.4f), ph = r.range(0.0f, 6.28f);
                    const int iu = int(std::ceil(ur));
                    for (int dy = -iu; dy <= iu; ++dy)
                        for (int dx = -iu; dx <= iu; ++dx) {
                            const float dd = std::sqrt(float(dx * dx + dy * dy));
                            if (dd > ur) continue;
                            const float th = std::atan2(float(dy), float(dx));
                            if (dd > ur * 0.55f && std::cos(7.0f * th + ph) < -0.55f) continue;   // the lobes' notches
                            g.putf(c + PgV3{float(dx), float(dy), dd > ur * 0.7f ? -1.0f : 0.0f}, dd < ur * 0.45f ? l0 : l1);
                        }
                }
                // the flower (or the yellow fruit) under the fork of a two-leaved one
                if (twin) g.putf(top + PgV3{0, 0, -1.4f}, a0), g.putf(top + PgV3{1, 0, -1.4f}, a0);
                break;
            }
            case kOfGeranium: {
                const int ns = r.irange(3, 6);
                for (int s = 0; s < ns; ++s) {
                    const float az = r.range(0.0f, 2.0f * kPgPi);
                    const PgV3 T = A + PgV3{std::cos(az) * 1.2f, std::sin(az) * 1.2f, h * r.range(0.75f, 1.0f)};
                    rise(A, T, l0);
                    // palmate leaves on petioles at mid-height
                    const PgV3 m = A + (T - A) * 0.5f + PgV3{std::cos(az) * 1.2f, std::sin(az) * 1.2f, 0.0f};
                    g.putf(m, l0), g.putf(m + PgV3{1, 0, 0}, l1), g.putf(m + PgV3{0, 1, 0}, l1), g.putf(m + PgV3{-1, 0, 0}, l0),
                        g.putf(m + PgV3{0, -1, 0}, l1);
                    g.putf(T + PgV3{0, 0, 1}, r.f() < 0.7f ? a0 : a1);
                    if (r.f() < 0.5f) g.putf(T + PgV3{1, 0, 0}, a0);
                }
                break;
            }
            case kOfTrillium: {
                // stalk, a whorl of three broad leaves, one white flower above
                const float hl = h * 0.65f;
                const PgV3 w = A + PgV3{0, 0, hl};
                rise(A, w + PgV3{0, 0, 1}, l0);
                const float baz = r.range(0.0f, 2.0f * kPgPi);
                for (int lf = 0; lf < 3; ++lf) {
                    const float laz = baz + 2.094f * float(lf);
                    const PgV3 ld3{std::cos(laz), std::sin(laz), 0.0f};
                    g.putf(w + ld3, l0), g.putf(w + ld3 * 2.0f + PgV3{0, 0, -0.4f}, l1);
                    g.putf(w + ld3 * 1.6f + PgV3{-ld3.y, ld3.x, 0.0f}, l1);
                }
                const uint8_t fl = (v1 && r.f() < 0.4f) ? a1 : a0;
                const PgV3 f = w + PgV3{0, 0, std::max(2.0f, h - hl)};
                g.putf(f, fl), g.putf(f + PgV3{std::cos(baz), std::sin(baz), 0}, fl);
                g.putf(f + PgV3{std::cos(baz + 2.094f), std::sin(baz + 2.094f), 0}, fl);
                break;
            }
            case kOfJack: {
                const PgV3 top = A + PgV3{0, 0, h};
                if (v1 && r.f() < 0.6f) {
                    // autumn: the leaves down, a club of red berries on the stalk
                    const PgV3 b = A + PgV3{0, 0, h * 0.55f};
                    rise(A, b, l0);
                    for (int q = 0; q < 5; ++q) g.putf(b + PgV3{float(q & 1), float((q >> 1) & 1), float(q >> 2) + 1.0f}, a0);
                    g.putf(b + PgV3{1, 0, -1}, l1), g.putf(b + PgV3{2, 0, -2}, l1);   // one leaf flagging
                } else {
                    rise(A, top, l0);
                    const float baz = r.range(0.0f, 2.0f * kPgPi);
                    for (int arm = 0; arm < 3; ++arm) {   // three leaflets
                        const float aaz = baz + 2.094f * float(arm);
                        const PgV3 e = top + PgV3{std::cos(aaz) * 2.0f, std::sin(aaz) * 2.0f, -0.4f};
                        pgLine(top, e, [&](int x, int y, int z, float) { g.put(x, y, z, l0); });
                        g.putf(e + PgV3{-std::sin(aaz), std::cos(aaz), 0}, l1), g.putf(e + PgV3{std::sin(aaz), -std::cos(aaz), 0}, l1);
                    }
                    // the pulpit: a striped hooded spathe below the leaves
                    const PgV3 s = A + PgV3{std::cos(baz + 1.0f), std::sin(baz + 1.0f), h * 0.5f};
                    g.putf(s + PgV3{0, 0, -1}, a0), g.putf(s, a1), g.putf(s + PgV3{0, 0, 1}, a0);
                    g.putf(s + PgV3{-std::cos(baz + 1.0f) * 0.7f, -std::sin(baz + 1.0f) * 0.7f, 2.0f}, a0);   // the hood
                }
                break;
            }
            case kOfColumbine: {
                // a low mound of leaves, wiry red stems arching up, nodding flowers
                g.putf(A + PgV3{1, 0, 1}, l0), g.putf(A + PgV3{-1, 0, 1}, l1), g.putf(A + PgV3{0, 1, 1}, l1),
                    g.putf(A + PgV3{0, -1, 1}, l0), g.putf(A + PgV3{0, 0, 2}, l1);
                const int ns = r.irange(2, 4);
                for (int s = 0; s < ns; ++s) {
                    const float az = r.range(0.0f, 2.0f * kPgPi);
                    const PgV3 dd{std::cos(az), std::sin(az), 0.0f};
                    const PgV3 T = A + dd * 2.0f + PgV3{0, 0, h};
                    const PgV3 Cc = A + dd * 0.3f + PgV3{0, 0, h * 1.1f};
                    PgV3 prev = A + PgV3{0, 0, 1};
                    for (int i = 1; i <= 8; ++i) {
                        const PgV3 p = pgBez(A + PgV3{0, 0, 1}, Cc, T, float(i) / 8.0f);
                        pgLine(prev, p, [&](int x, int y, int z, float) { g.put(x, y, z, i < 3 ? colStem : l0); });
                        prev = p;
                    }
                    g.putf(T + PgV3{0, 0, -1}, a0), g.putf(T + dd + PgV3{0, 0, -1}, a0), g.putf(T + PgV3{0, 0, -2}, a1);
                }
                break;
            }
            case kOfPhlox: {
                const int ns = r.irange(2, 4);
                for (int s = 0; s < ns; ++s) {
                    const PgV3 T = A + PgV3{r.range(-1.0f, 1.0f), r.range(-1.0f, 1.0f), h * r.range(0.8f, 1.0f)};
                    rise(A, T, l0);
                    for (float z = 1.5f; z < T.z - 1.0f; z += 1.5f) {   // narrow paired leaves
                        const PgV3 p = A + (T - A) * (z / T.z);
                        g.putf(p + PgV3{1, 0, 0}, l1), g.putf(p + PgV3{-1, 0, 0}, l1);
                    }
                    g.putf(T + PgV3{0, 0, 1}, a0), g.putf(T + PgV3{1, 0, 1}, a0), g.putf(T + PgV3{0, 1, 1}, a1),
                        g.putf(T + PgV3{-1, 0, 1}, r.f() < 0.5f ? a0 : a1);
                }
                break;
            }
            case kOfMayflower: {
                // CANADA MAYFLOWER: a carpet of little two-leaved plants, a
                // short spike of white stars on the flowering ones
                const float az = r.range(0.0f, 2.0f * kPgPi);
                const PgV3 dd{std::cos(az), std::sin(az), 0.0f};
                rise(A, A + PgV3{0, 0, h}, l0);
                g.putf(A + dd + PgV3{0, 0, h * 0.6f}, l1), g.putf(A - dd + PgV3{0, 0, h * 0.5f}, l0);
                if (r.f() < 0.4f) g.putf(A + PgV3{0, 0, h + 1.0f}, a0);
                break;
            }
            case kOfLadySlipper: {
                // PINK LADY'S SLIPPER: two broad ribbed leaves flat on the
                // litter, one leafless stalk, a nodding pink pouch
                const float az = r.range(0.0f, 2.0f * kPgPi);
                const PgV3 dd{std::cos(az), std::sin(az), 0.0f}, sd{-dd.y, dd.x, 0.0f};
                for (float t = 1.0f; t <= 3.0f; t += 1.0f) {
                    g.putf(A + dd * t + PgV3{0, 0, 1}, t < 2.5f ? l0 : l1), g.putf(A + dd * t + sd + PgV3{0, 0, 1}, l1);
                    g.putf(A - dd * t + PgV3{0, 0, 1}, t < 2.5f ? l0 : l1), g.putf(A - dd * t - sd + PgV3{0, 0, 1}, l1);
                }
                const PgV3 T = A + PgV3{0, 0, h};
                rise(A, T, l0);
                const PgV3 pouch = T + sd + PgV3{0, 0, -1};
                g.putf(pouch, a0), g.putf(pouch + PgV3{0, 0, -1}, a1), g.putf(pouch + sd, a0), g.putf(T + sd, l1);
                break;
            }
            case kOfGalax: {
                // GALAX: round glossy evergreen leaves on long stalks, a carpet
                // of them; on a flowering one a slender wand of white above
                for (int k2 = 0; k2 < 3; ++k2) {
                    const float az = r.range(0.0f, 2.0f * kPgPi);
                    const PgV3 dd{std::cos(az), std::sin(az), 0.0f}, sd{-dd.y, dd.x, 0.0f};
                    const PgV3 L = A + dd * r.range(0.8f, 1.8f) + PgV3{0, 0, std::max(2.0f, h * 0.7f)};
                    rise(A, L, l0);   // the long leaf stalk: nothing may float (pgFinish keeps what touches the ground)
                    g.putf(L, l0), g.putf(L + dd, l1), g.putf(L + sd, l1), g.putf(L + dd + sd, l0);
                }
                if (v1 && r.f() < 0.5f) {
                    const PgV3 T = A + PgV3{0, 0, h * 2.2f + 2.0f};
                    rise(A, T, l0);
                    g.putf(T + PgV3{0, 0, 1}, a0), g.putf(T + PgV3{0, 0, 2}, a0), g.putf(T, a0);
                }
                break;
            }
            default: {   // false Solomon's seal: arching leafy stem, plume at the tip
                const float az = r.range(0.0f, 2.0f * kPgPi);
                const PgV3 dd{std::cos(az), std::sin(az), 0.0f};
                const float len = std::min(R * 0.9f, h * 0.9f);
                const PgV3 C0 = A + dd * (len * 0.15f) + PgV3{0, 0, h * 1.35f};
                const PgV3 T = A + dd * len + PgV3{0, 0, h * 0.7f};
                const PgV3 side{-dd.y, dd.x, 0.0f};
                PgV3 prev = A;
                for (int i = 1; i <= 12; ++i) {
                    const float t = float(i) / 12.0f;
                    const PgV3 p = pgBez(A, C0, T, t);
                    pgLine(prev, p, [&](int x, int y, int z, float) { g.put(x, y, z, z < 1 ? stalk : l0); });
                    if (t > 0.3f && t < 0.95f) {   // alternate leaves, two voxels long
                        const float sg = (i & 1) ? 1.0f : -1.0f;
                        g.putf(p + side * sg, l1), g.putf(p + side * (2.0f * sg) + dd * 0.5f + PgV3{0, 0, -0.5f}, l0);
                    }
                    prev = p;
                }
                g.putf(T + dd, a0), g.putf(T + dd + PgV3{0, 0, -1}, a0), g.putf(T + dd * 2.0f + PgV3{0, 0, -1}, a0);
                break;
            }
        }
    }
    ofStripGround(g);
    ofMirrorBase(g, lr);
    return pgFinish(g, P.pal);
}

// ============================================================================
// KETTLE-POND EDGE: cattails and tussock sedge
// ============================================================================
inline VoxModel ofCattail(uint32_t seed, const OfSlot &sl) {
    PgRng r(seed);
    const int H = int(sl.size * 10.0f);
    const int half = int(sl.wide * 5.0f) + 3;
    PgGrid g(half, half, H + 3);
    OfPal P(g);
    const uint8_t base = P.wood(kOfStrawDark), straw = P.wood(kOfStraw);
    P.leaves();
    const uint8_t c0 = P.leaf(kOfCat0), c1 = P.leaf(kOfCat1);
    const uint8_t spike = P.acc(kOfCatSpike);
    const float R = float(half - 3);
    const int n = std::max(5, int(sl.wide * sl.wide * 7.0f * r.range(0.8f, 1.2f)));
    for (int k = 0; k < n; ++k) {
        const float a = r.range(0.0f, 2.0f * kPgPi), d = (k == 0 ? 0.0f : R * 0.9f * std::sqrt(r.f()));
        const PgV3 A{std::round(std::cos(a) * d), std::round(std::sin(a) * d), 0.0f};
        g.putf(A, base), g.putf(A + PgV3{0, 0, 1}, base);
        const float h = float(H) * r.range(0.7f, 1.0f);
        const int nl = r.irange(2, 4);
        for (int lf = 0; lf < nl; ++lf) {
            // a strap: nearly upright, leaning out and curving over at the top
            const float az = r.range(0.0f, 2.0f * kPgPi);
            const PgV3 dd{std::cos(az), std::sin(az), 0.0f};
            const float lh = h * r.range(0.75f, 1.05f), lean = r.range(0.05f, 0.18f);
            const bool deadTip = r.f() < 0.12f;
            PgV3 prev = A + PgV3{0, 0, 1};
            for (float z = 2.0f; z <= lh; z += 1.0f) {
                const float u = z / lh;
                const PgV3 p = A + dd * (lean * z + 0.12f * h * u * u * u) + PgV3{0, 0, z};
                const uint8_t c = (deadTip && u > 0.85f) ? straw : ((lf & 1) ? c1 : c0);
                pgLine(prev, p, [&](int x, int y, int zz, float) { g.put(x, y, zz, c); });
                prev = p;
            }
        }
        if (r.f() < (sl.variant ? 0.45f : 0.3f)) {
            // the flower stalk and its brown cigar, a dry spike tip above it
            const float hs = h * r.range(0.82f, 1.05f);
            const PgV3 T = A + PgV3{r.range(-0.5f, 0.5f), r.range(-0.5f, 0.5f), hs};
            pgLine(A + PgV3{0, 0, 1}, T, [&](int x, int y, int z, float) { g.put(x, y, z, c0); });
            g.putf(T + PgV3{0, 0, -2}, spike), g.putf(T + PgV3{0, 0, -1}, spike), g.putf(T, spike);
            g.putf(T + PgV3{1, 0, -1}, spike), g.putf(T + PgV3{0, 1, -2}, spike);   // a cigar, not a wire
            g.putf(T + PgV3{0, 0, 1}, straw), g.putf(T + PgV3{0, 0, 2}, straw);
        }
    }
    ofMirrorBase(g, base);
    return pgFinish(g, P.pal);
}

inline VoxModel ofTussock(uint32_t seed, const OfSlot &sl) {
    PgRng r(seed);
    const int H = int(sl.size * 10.0f);
    const int half = int(sl.wide * 5.0f) + 2;
    PgGrid g(half, half, H + 3);
    OfPal P(g);
    const uint8_t dark = P.wood(kOfStrawDark), straw = P.wood(kOfTusStraw), mid = P.wood(kOfStraw);
    P.leaves();
    const uint8_t t0 = P.leaf(kOfTus0), t1 = P.leaf(kOfTus1);
    const float rp = std::max(1.8f, sl.wide * 2.2f);
    const int hp = std::max(2, int(float(H) * 0.4f));
    const uint32_t hs = pgHash(seed ^ 0x7055u);
    // THE PEDESTAL: old leaf bases packed into a column, flaring at the foot
    const int ir = int(std::ceil(rp)) + 1;
    for (int z = 0; z <= hp; ++z)
        for (int y = -ir; y <= ir; ++y)
            for (int x = -ir; x <= ir; ++x) {
                const float rr = rp * (z == 0 ? 1.1f : 1.0f - 0.08f * float(z) / float(hp));
                if (float(x * x + y * y) > rr * rr) continue;
                const float n = pgNoise3(float(x) * 0.6f, float(y) * 0.6f, float(z) * 0.9f, hs);
                g.put(x, y, z, n < 0.5f ? dark : (n < 0.8f ? mid : straw));
            }
    // THE FOUNTAIN: long blades up out of the top and over the sides
    const int nb = int(rp * rp * 16.0f);
    const float reach = float(half - 1);
    for (int b = 0; b < nb; ++b) {
        const float az = r.range(0.0f, 2.0f * kPgPi), rr = rp * std::sqrt(r.f()) * 0.8f;
        const PgV3 A{std::cos(az) * rr, std::sin(az) * rr, float(hp)};
        const PgV3 dd{std::cos(az + r.range(-0.4f, 0.4f)), std::sin(az + r.range(-0.4f, 0.4f)), 0.0f};
        const float rise = float(H - hp) * r.range(0.6f, 1.0f);
        const float out = std::max(1.0f, (reach - rr) * r.range(0.5f, 1.0f));
        const PgV3 C = A + dd * (out * 0.35f) + PgV3{0, 0, rise * 1.5f};
        const PgV3 B = A + dd * out + PgV3{0, 0, rise * r.range(-0.2f, 0.5f)};
        const bool dead = r.f() < 0.12f;
        PgV3 prev = A;
        for (int i = 1; i <= 10; ++i) {
            const PgV3 p = pgBez(A, C, B, float(i) / 10.0f);
            pgLine(prev, p, [&](int x, int y, int z, float) { g.put(x, y, std::max(1, z), dead ? straw : ((b & 1) ? t1 : t0)); });
            prev = p;
        }
    }
    ofStripGround(g);
    ofMirrorBase(g, dark);
    return pgFinish(g, P.pal);
}

// ============================================================================
// FUNGI: maitake at an oak's foot, giant puffballs in the litter
// ============================================================================
inline VoxModel ofMaitake(uint32_t seed, const OfSlot &sl) {
    PgRng r(seed);
    const int H = std::max(2, int(sl.size * 10.0f + 0.5f));
    const float Rw = sl.wide * 5.0f;
    const int half = int(Rw) + 2;
    PgGrid g(half, half, H + 3);
    OfPal P(g);
    const uint8_t core = P.wood(kOfMaiCore), lr = P.wood(kOfLitterRust), lt = P.wood(kOfLitterTan);
    P.leaves();
    const uint8_t s0 = P.leaf(kOfSprout0), s1 = P.leaf(kOfSprout1);
    const uint8_t m0 = P.acc(kOfMai0), m1 = P.acc(kOfMai1), me = P.acc(kOfMaiEdge);
    const uint8_t lit[2] = {lr, lt};
    ofLitterSkin(g, pgHash(seed ^ 0x3A1u), Rw + 1.5f, 0.6f, lit, 2);
    // a branched pale core, the fronds on its branch tips
    for (int z = 0; z <= H - 1; ++z)
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x)
                if (z < H - 1 || (x == 0 && y == 0)) g.put(x, y, z, core);
    const int nf = int(Rw * Rw * 3.0f) + 8;
    for (int k = 0; k < nf; ++k) {
        // a ROSETTE: the lower the frond, the further out
        const float zf = r.range(1.0f, float(H));
        const float out = (Rw - 0.5f) * (1.05f - 0.6f * (zf - 1.0f) / std::max(1.0f, float(H - 1))) * r.range(0.6f, 1.0f);
        const float az = r.range(0.0f, 2.0f * kPgPi);
        const PgV3 dd{std::cos(az), std::sin(az), 0.0f};
        const PgV3 c = dd * out + PgV3{0, 0, zf};
        pgLine(PgV3{0, 0, zf - 1.0f}, c, [&](int x, int y, int z, float) { g.put(x, y, z, core); });
        // the frond: a small curled fan, dark on top, paler at its rim
        const PgV3 side{-dd.y, dd.x, 0.0f};
        g.putf(c, m0), g.putf(c + side, m1), g.putf(c - side, m0);
        g.putf(c + dd, me), g.putf(c + dd + side * 0.7f, me), g.putf(c + dd - side * 0.7f, m1);
        g.putf(c + PgV3{0, 0, 1} - dd * 0.4f, m1);
    }
    // grass and sedge at the edge
    for (int k = 0; k < 10; ++k) {
        const float az = r.range(0.0f, 2.0f * kPgPi);
        const PgV3 p{std::cos(az) * (Rw + 1.0f), std::sin(az) * (Rw + 1.0f), 0.0f};
        g.putf(p, lr), g.putf(p + PgV3{0, 0, 1}, s0), g.putf(p + PgV3{0.4f, 0, 2}, s1);
    }
    ofMirrorBase(g, lr);
    return pgFinish(g, P.pal);
}

inline VoxModel ofPuffball(uint32_t seed, const OfSlot &sl) {
    PgRng r(seed);
    const float Rw = sl.wide * 5.0f;
    const int half = int(Rw) + 2;
    PgGrid g(half, half, int(sl.size * 10.0f) + 4);
    OfPal P(g);
    const uint8_t lr = P.wood(kOfLitterRust), lt = P.wood(kOfLitterTan), ld = P.wood(kOfLitterDark);
    P.leaves();
    const uint8_t s0 = P.leaf(kOfSprout0), s1 = P.leaf(kOfSprout1);
    const uint8_t w0 = P.acc(kOfPuffWhite), w1 = P.acc(kOfPuffCream), tn = P.acc(kOfPuffTan);
    const uint8_t lit[3] = {ld, lr, lt};
    ofLitterSkin(g, pgHash(seed ^ 0x9FFu), Rw + 1.0f, 0.7f, lit, 3);
    const int nb = sl.variant ? 2 : 1;
    for (int b = 0; b < nb; ++b) {
        const float rb = std::max(1.3f, sl.size * 5.0f * (b ? 0.6f : 1.0f));
        const float bx = b ? rb + 1.5f : (nb > 1 ? -1.0f : 0.0f), by = b ? r.range(-1.0f, 1.0f) : 0.0f;
        const bool cracked = sl.variant && b == 0;
        const int ir = int(std::ceil(rb)) + 1;
        for (int dz = 0; dz <= 2 * ir; ++dz)
            for (int dy = -ir; dy <= ir; ++dy)
                for (int dx = -ir; dx <= ir; ++dx) {
                    // a ball, a little flattened, resting on the litter
                    const float fz = (float(dz) - rb * 0.85f) / (rb * 0.85f);
                    const float d = std::sqrt(ofSqr(float(dx) / rb) + ofSqr(float(dy) / rb) + fz * fz);
                    if (d > 1.0f) continue;
                    const int x = int(std::lround(bx)) + dx, y = int(std::lround(by)) + dy, z = dz + 1;
                    uint8_t c = fz > 0.3f ? w0 : w1;
                    if (cracked && fz > 0.2f && pgHashF(pgHash3(x, y, z, seed)) < 0.3f) c = tn;
                    g.put(x, y, z, c);
                }
        // the cord it grows from, into the litter
        g.put(int(std::lround(bx)), int(std::lround(by)), 0, lr);
    }
    for (int k = 0; k < 14; ++k) {   // grass through the litter round it
        const float az = r.range(0.0f, 2.0f * kPgPi), d = r.range(Rw * 0.5f, Rw + 1.0f);
        const PgV3 p{std::cos(az) * d, std::sin(az) * d, 0.0f};
        g.putf(p, lr), g.putf(p + PgV3{0, 0, 1}, s0);
        if (r.f() < 0.5f) g.putf(p + PgV3{0, 0, 2}, s1);
    }
    ofMirrorBase(g, lr);
    return pgFinish(g, P.pal);
}

// ============================================================================
// OAK LEAF LITTER: leaves, acorns, hickory husks, a twig, a sprout or two
// ============================================================================
inline VoxModel ofLitter(uint32_t seed, const OfSlot &sl) {
    PgRng r(seed);
    const float R = sl.wide * 5.0f;
    const int half = int(R) + 2;
    PgGrid g(half, half, 5);
    OfPal P(g);
    const uint8_t lt = P.wood(kOfLitterTan), lr = P.wood(kOfLitterRust), ld = P.wood(kOfLitterDark),
                  ac = P.wood(kOfAcorn), tw = P.wood(kOfTwig);
    P.leaves();
    const uint8_t s0 = P.leaf(kOfSprout0), s1 = P.leaf(kOfSprout1);
    const uint8_t lit[3] = {ld, lr, lt};
    const uint32_t hs = pgHash(seed ^ 0x117u);
    ofLitterSkin(g, hs, R, 0.92f, lit, 3);
    // curled leaves lying on the layer, drifts where the noise piles them
    const int ir = half;
    for (int y = -ir; y <= ir; ++y)
        for (int x = -ir; x <= ir; ++x) {
            if (!g.v[g.idx(x + g.cx, y + g.cy, 0)]) continue;
            const float n = pgNoise3(float(x) * 0.3f, float(y) * 0.3f, 7.0f, hs ^ 5u);
            const float u = pgHashF(pgHash3(x, y, 1, hs));
            if (u < 0.15f + 0.5f * std::max(0.0f, n - 0.5f)) g.put(x, y, 1, u < 0.07f ? lr : lt);
            if (n > 0.72f && u < 0.2f) g.put(x, y, 2, lr);
            if (u > 0.97f) g.put(x, y, 1, ac);                  // acorns
            else if (sl.variant && u > 0.955f) g.put(x, y, 1, ld);  // hickory husks, split
        }
    // a fallen twig or two
    for (int k = 0; k < 1 + sl.variant + int(R / 8.0f); ++k) {
        const float a = r.range(0.0f, 2.0f * kPgPi), d = r.range(0.0f, R * 0.5f), L = r.range(3.0f, std::max(4.0f, R * 0.7f));
        const PgV3 p{std::cos(a) * d, std::sin(a) * d, 1.0f};
        const float b = r.range(0.0f, 2.0f * kPgPi);
        pgLine(p, p + PgV3{std::cos(b) * L, std::sin(b) * L, 0.0f}, [&](int x, int y, int z, float) {
            if (g.v[g.idx(std::clamp(x + g.cx, 0, g.nx - 1), std::clamp(y + g.cy, 0, g.ny - 1), 0)]) g.put(x, y, z, tw);
        });
    }
    // sprouts: sedge tufts, an oak seedling's first leaves
    const int ns = 2 + int(R / 5.0f);
    for (int k = 0; k < ns; ++k) {
        const float a = r.range(0.0f, 2.0f * kPgPi), d = R * 0.7f * std::sqrt(r.f());
        const int x = int(std::lround(std::cos(a) * d)), y = int(std::lround(std::sin(a) * d));
        g.put(x, y, 0, ld);
        g.put(x, y, 1, s0), g.put(x + 1, y, 2, s1), g.put(x - 1, y, 2, s0);
    }
    ofMirrorBase(g, lr);
    return pgFinish(g, P.pal);
}

// ============================================================================
// OAK DEADWOOD: logs and stumps, with the fungi that eat them
// ============================================================================
// Oak bark by angle: long furrowed ridges. Red oak's ridges carry flat, lighter
// "ski-track" stripes; white oak is paler, in loose plates.
inline uint8_t ofOakBark(bool whiteOak, float along, float phi, float rad, uint32_t hs, uint8_t ridge,
                         uint8_t ridgeL, uint8_t furrow) {
    const float nR = std::max(5.0f, rad * 1.3f);   // ridges round the circumference
    const float wob = pgNoise3(along * (whiteOak ? 0.25f : 0.08f), 0.0f, 0.0f, hs) * (whiteOak ? 1.4f : 0.7f);
    float f = phi / (2.0f * kPgPi) * nR + wob;
    f -= std::floor(f);
    if (f < (whiteOak ? 0.22f : 0.3f)) return furrow;
    if (!whiteOak && f > 0.55f && f < 0.8f) return ridgeL;   // the flat shiny stripe
    return pgNoise3(along * 0.3f, phi * 3.0f, 1.0f, hs ^ 0x55u) > 0.62f ? ridgeL : ridge;
}

struct OfFungusCols {
    uint8_t chick = 0, chickEdge = 0, tBrown = 0, tGrey = 0, tCream = 0, oyster = 0;
};

// Chicken-of-the-woods: overlapping orange shelves with yellow margins, stacked
// in tiers out of a flank. `p` is a surface point, `out` the horizontal normal.
inline void ofChickenShelves(PgGrid &g, PgRng &r, PgV3 p, PgV3 out, const OfFungusCols &fc) {
    const int tiers = r.irange(2, 4);
    const PgV3 side{-out.y, out.x, 0.0f};
    for (int t = 0; t < tiers; ++t) {
        const float w = r.range(2.0f, 3.6f) * (1.0f - 0.15f * float(t));
        const PgV3 c = p + PgV3{0, 0, 2.0f * float(t)} + side * r.range(-1.0f, 1.0f);
        const int iw = int(std::ceil(w)) + 1;
        for (int a = -iw; a <= iw; ++a)
            for (int b = 0; b <= iw; ++b) {
                const float e = std::sqrt(ofSqr(float(a) / (w * 1.25f)) + ofSqr(float(b) / w));
                if (e > 1.0f) continue;
                const PgV3 q = c + side * float(a) + out * float(b) + PgV3{0, 0, -0.25f * float(b)};
                if (q.z < 1.0f) continue;
                g.putf(q, e > 0.7f ? fc.chickEdge : fc.chick);
            }
    }
}

// Turkey tail: thin banded brackets in overlapping rows.
inline void ofTurkeyTail(PgGrid &g, PgRng &r, PgV3 p, PgV3 out, const OfFungusCols &fc) {
    const PgV3 side{-out.y, out.x, 0.0f};
    const int n = r.irange(3, 6);
    for (int k = 0; k < n; ++k) {
        const PgV3 c = p + side * r.range(-2.5f, 2.5f) + PgV3{0, 0, r.range(-1.5f, 1.5f)};
        if (c.z < 1.5f) continue;
        g.putf(c + out * 0.6f, fc.tBrown);
        g.putf(c + out * 1.4f, fc.tGrey);
        g.putf(c + out * 1.4f + side, fc.tBrown);
        g.putf(c + out * 2.2f, fc.tCream);
    }
}

// Oyster mushrooms: a cluster of pale overlapping fans.
inline void ofOysters(PgGrid &g, PgRng &r, PgV3 p, PgV3 out, const OfFungusCols &fc) {
    const PgV3 side{-out.y, out.x, 0.0f};
    for (int k = 0; k < r.irange(3, 5); ++k) {
        const PgV3 c = p + side * r.range(-1.5f, 1.5f) + PgV3{0, 0, r.range(-1.0f, 2.0f)};
        if (c.z < 1.5f) continue;
        g.putf(c + out * 0.7f, fc.oyster), g.putf(c + out * 1.6f, fc.oyster);
        g.putf(c + out * 1.6f + side * 0.8f, fc.oyster), g.putf(c + out * 1.6f - side * 0.8f, fc.oyster);
    }
}

inline VoxModel ofLog(uint32_t seed, const OfSlot &sl) {
    PgRng r(seed);
    const int L = int(sl.size * 10.0f);
    const float rad = sl.wide * 5.0f;
    const bool whiteOak = sl.variant == 3;
    const int half = L / 2 + 2, hy = int(rad) + 7;
    PgGrid g(half, hy, int(rad * 2.0f) + 6);
    OfPal P(g);
    const uint8_t ridge = P.wood(whiteOak ? kOfWhiteOakPlate2 : kOfRedOakRidge),
                  ridgeL = P.wood(whiteOak ? kOfWhiteOakPlate : kOfRedOakRidgeL), furrow = P.wood(kOfOakFurrow);
    const uint8_t heart = P.wood(kOfOakHeart), weather = P.wood(kOfOakWeather), rot = P.wood(kOfOakRot);
    P.leaves();
    const uint8_t mo0 = P.leaf(kOfMoss0), mo1 = P.leaf(kOfMoss1);
    OfFungusCols fc;
    if (sl.variant == 1) fc.chick = P.acc(kOfChicken), fc.chickEdge = P.acc(kOfChickenEdge);
    if (sl.variant == 2)
        fc.tBrown = P.acc(kOfTurkeyBrown), fc.tGrey = P.acc(kOfTurkeyGrey), fc.tCream = P.acc(kOfTurkeyCream),
        fc.oyster = P.acc(kOfOyster);
    const float bow = r.range(-1.0f, 1.0f), sink = rad * 0.28f;
    const float cz = rad - sink;
    // how far gone: bark missing in patches, moss over the top
    const float old = whiteOak ? r.range(0.7f, 1.0f) : r.range(0.3f, 0.8f);
    const uint32_t hs = pgHash(seed ^ 0x0A1Cu);
    for (int x = -L / 2; x <= L / 2; ++x) {
        const float t = float(x + L / 2) / float(L);
        const float rr = rad * (1.0f - 0.22f * t) * (1.0f + 0.12f * std::exp(-t * 12.0f));   // butt swell
        const float yc = bow * std::sin(kPgPi * t);
        const bool jag = t > 0.97f;
        for (int z = 0; z <= int(cz + rr) + 1; ++z)
            for (int y = int(yc - rr) - 1; y <= int(yc + rr) + 1; ++y) {
                const float dy = float(y) - yc, dz = float(z) - cz;
                const float d = std::sqrt(dy * dy + dz * dz);
                if (d > rr + 0.3f) continue;
                if (jag && pgHashF(pgHash3(x, y, z, hs)) < 0.5f) continue;
                const float n = pgNoise3(float(x) * 0.12f, float(y) * 0.3f, float(z) * 0.3f, hs);
                uint8_t c;
                if (x == -L / 2 || x == L / 2) {
                    // END GRAIN: sapwood ring, rings in the heartwood, rot at the pith
                    c = d > rr - 1.3f ? furrow : (d < rr * 0.3f ? rot : ((int(d * 0.7f) & 1) ? heart : weather));
                } else if (d < rr - 1.2f) {
                    c = rot;
                } else if (old > 0.5f && n < 0.12f + 0.25f * (old - 0.5f)) {
                    c = weather;   // bark fallen away: grey weathered wood
                } else {
                    c = ofOakBark(whiteOak, float(x), std::atan2(dz, dy), rr, hs, ridge, ridgeL, furrow);
                }
                g.put(x, y, z, c);
                if (dz > rr * 0.5f && d > rr - 0.8f && n > 0.62f - 0.3f * old)
                    g.put(x, y, z + 1, n > 0.7f ? mo1 : mo0);
            }
        if (x > -L / 2 + 4 && x < L / 2 - 4 && r.f() < 0.035f) {   // a broken limb stub
            const float az = r.range(0.3f, 2.8f);
            const PgV3 p{float(x), yc + std::cos(az) * rr, cz + std::sin(az) * rr};
            pgLimb(g, p, p + PgV3{r.range(-1.0f, 1.0f), std::cos(az) * 3.5f, std::sin(az) * 3.5f}, 0.6f, 0.3f, ridge);
        }
    }
    g.putf(PgV3{0.0f, bow, cz + rad * 0.95f + 1.0f}, mo0);   // at least one patch of moss
    // the fungi, out of the flanks
    const int clusters = sl.variant == 1 ? r.irange(2, 3) : (sl.variant == 2 ? r.irange(4, 7) : 0);
    for (int k = 0; k < clusters; ++k) {
        const float t = r.range(0.15f, 0.85f);
        const float x = -float(L) * 0.5f + t * float(L);
        const float rr = rad * (1.0f - 0.22f * t);
        const float yc = bow * std::sin(kPgPi * t);
        const float sg = r.f() < 0.5f ? -1.0f : 1.0f;
        const float ang = r.range(-0.1f, 0.5f);   // up the flank from the equator
        const PgV3 p{x, yc + sg * std::cos(ang) * (rr - 0.2f), cz + std::sin(ang) * rr};
        const PgV3 out{0.0f, sg, 0.0f};
        if (sl.variant == 1) ofChickenShelves(g, r, p, out, fc);
        else if (k == 0) ofOysters(g, r, p, out, fc);
        else ofTurkeyTail(g, r, p, out, fc);
    }
    ofMirrorBase(g, furrow);
    return pgFinish(g, P.pal);
}

inline VoxModel ofStump(uint32_t seed, const OfSlot &sl) {
    PgRng r(seed);
    const int H = int(sl.size * 10.0f);
    const float rad = sl.wide * 5.0f;
    const bool sawn = sl.variant == 0 || sl.variant == 3;
    const int half = int(rad) + 7;
    PgGrid g(half, half, H + 4);
    OfPal P(g);
    const bool whiteOak = sl.variant == 3;
    const uint8_t ridge = P.wood(whiteOak ? kOfWhiteOakPlate2 : kOfRedOakRidge),
                  ridgeL = P.wood(whiteOak ? kOfWhiteOakPlate : kOfRedOakRidgeL), furrow = P.wood(kOfOakFurrow);
    const uint8_t heart = P.wood(kOfOakHeart), sap = P.wood(kOfOakSap), rot = P.wood(kOfOakRot);
    P.leaves();
    const uint8_t mo0 = P.leaf(kOfMoss0), mo1 = P.leaf(kOfMoss1);
    OfFungusCols fc;
    if (sl.variant == 1) fc.tBrown = P.acc(kOfTurkeyBrown), fc.tGrey = P.acc(kOfTurkeyGrey), fc.tCream = P.acc(kOfTurkeyCream);
    if (sl.variant == 2) fc.chick = P.acc(kOfChicken), fc.chickEdge = P.acc(kOfChickenEdge);
    if (sl.variant == 3) fc.oyster = P.acc(kOfOyster);
    const uint32_t hs = pgHash(seed ^ 0x57A1u);
    const float tilt = r.range(-0.08f, 0.08f);   // a saw cut is never quite level
    for (int y = -half; y <= half; ++y)
        for (int x = -half; x <= half; ++x) {
            const float d = std::sqrt(float(x * x + y * y));
            const float phi = std::atan2(float(y), float(x));
            // root flare: buttresses where the big roots leave
            const float but = 0.5f + 0.5f * std::cos(4.0f * phi + float(hs & 7u));
            float lip;
            if (sawn) lip = float(H) + tilt * float(x);
            else lip = float(H) * (0.7f + 0.3f * (float(x) / std::max(1.0f, rad))) + (pgHashF(pgHash3(x, y, 0, hs)) - 0.5f) * 5.0f;
            for (int z = 0; z < H + 3; ++z) {
                const float flare = rad + (1.2f + 2.3f * but) * std::exp(-float(z) / 2.5f);
                if (d > flare || float(z) > lip) continue;
                uint8_t c;
                if (float(z) > lip - 1.2f && d < flare - 1.0f) {
                    // THE TOP: growth rings round a darker, rotting heart; radial checks
                    const bool check = sawn && std::fabs(std::remainder(phi * 3.0f + float(hs % 5u), 2.0f * kPgPi)) < 0.12f;
                    c = check ? furrow : (d < rad * 0.25f ? rot : (d > rad - 1.5f ? sap : ((int(d * 0.8f) & 1) ? heart : sap)));
                } else if (d < flare - 1.3f) {
                    c = d < rad * 0.3f && !sawn ? rot : heart;   // solid oak inside
                } else {
                    c = ofOakBark(whiteOak, float(z), phi, rad, hs, ridge, ridgeL, furrow);
                }
                g.put(x, y, z, c);
            }
        }
    // moss: creeping up the foot, and over the rim of an old top
    for (int k = 0; k < int(rad * 10.0f); ++k) {
        const float a = r.range(0.0f, 2.0f * kPgPi);
        const float z = float(r.irange(1, 3));
        const float fl = rad + 2.0f * std::exp(-z / 2.5f);
        g.putf(PgV3{std::cos(a) * (fl + 0.5f), std::sin(a) * (fl + 0.5f), z}, r.f() < 0.5f ? mo0 : mo1);
    }
    if (sawn)
        for (int k = 0; k < int(rad * (whiteOak ? 12.0f : 5.0f)); ++k) {
            const float a = r.range(0.0f, 2.0f * kPgPi), dd = rad * std::sqrt(r.f()) * 0.9f;
            const float x = std::cos(a) * dd;
            g.putf(PgV3{x, std::sin(a) * dd, float(H) + tilt * x + 1.0f}, r.f() < 0.5f ? mo0 : mo1);
        }
    // the fungi
    const int nfung = sl.variant == 0 ? 0 : r.irange(2, 4);
    for (int k = 0; k < nfung; ++k) {
        const float a = r.range(0.0f, 2.0f * kPgPi);
        const float z = r.range(2.0f, std::max(2.5f, float(H) * 0.75f));
        const PgV3 out{std::cos(a), std::sin(a), 0.0f};
        const PgV3 p = out * (rad - 0.2f) + PgV3{0, 0, z};
        if (sl.variant == 1) ofTurkeyTail(g, r, p, out, fc);
        else if (sl.variant == 2) ofChickenShelves(g, r, p, out, fc);
        else ofOysters(g, r, p, out, fc);
    }
    if (sl.variant == 1) {   // and turkey tail in rosettes on the snapped top
        for (int k = 0; k < 6; ++k) {
            const float a = r.range(0.0f, 2.0f * kPgPi), dd = r.range(rad * 0.4f, rad - 1.0f);
            const int x = int(std::lround(std::cos(a) * dd)), y = int(std::lround(std::sin(a) * dd));
            int top = 0;
            for (int z = g.nz - 1; z >= 0; --z)
                if (g.v[g.idx(x + g.cx, y + g.cy, z)]) { top = z; break; }
            g.put(x, y, top + 1, fc.tGrey), g.put(x + 1, y, top + 1, fc.tBrown), g.put(x, y + 1, top + 1, fc.tCream);
        }
    }
    ofMirrorBase(g, furrow);
    return pgFinish(g, P.pal);
}

inline VoxModel ofGrow(uint32_t seed, int slot) {
    const OfSlot &sl = kOfSlots[size_t(slot)];
    const uint32_t s = pgHash(seed * 31u + 0x0A4Fu + uint32_t(slot));
    switch (sl.species) {
        case kOfIronwood: return ofIronwood(s, sl);
        case kOfSeedling: return ofSeedlings(s, sl);
        case kOfLadyFern:
        case kOfHayFern:
        case kOfInterruptedFern:
        case kOfXmasFern: return ofFern(s, sl);
        case kOfPennSedge: return ofPennSedge(s, sl);
        case kOfMayapple:
        case kOfGeranium:
        case kOfTrillium:
        case kOfJack:
        case kOfColumbine:
        case kOfPhlox:
        case kOfSolomon:
        case kOfMayflower:
        case kOfLadySlipper:
        case kOfGalax: return ofForbs(s, sl);
        case kOfCattail: return ofCattail(s, sl);
        case kOfTussock: return ofTussock(s, sl);
        case kOfMaitake: return ofMaitake(s, sl);
        case kOfPuffball: return ofPuffball(s, sl);
        case kOfLitter: return ofLitter(s, sl);
        case kOfLog: return ofLog(s, sl);
        case kOfStump: return ofStump(s, sl);
        default: return ofShrub(s, sl);   // hazel, dogwoods, prickly ash, raspberry, gooseberry, viburnum, witch hazel, buttonbush
    }
}

}  // namespace oakfloorgen

// The eighty-five, in slot order (see oakfloorgen::kOfSlots).
#if V2_GEN_DECL_ONLY
std::vector<VoxModel> generateOakFloor(uint32_t seed);   // defined in platform/gen.cpp -- see core/gensplit.h
#else
V2_GEN_INLINE std::vector<VoxModel> generateOakFloor(uint32_t seed) {
    std::vector<VoxModel> out;
    out.reserve(size_t(oakfloorgen::kOfCount));
    for (int i = 0; i < oakfloorgen::kOfCount; ++i) out.push_back(oakfloorgen::ofGrow(seed, i));
    return out;
}
#endif

}  // namespace v2
