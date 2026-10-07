// ---------------------------------------------------------------------------
// chunks.cpp -- the BODIES of ChunkMesher's longer methods.
//
// Declared in world/chunks.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "world/chunks.h"
#include <map>
#include <atomic>

namespace v2 {

int ChunkMesher::tropicsModel(float x, float z, float hM, uint32_t cell) const {
    if (tropicsPalmCount != palmgen::kCount) return -1;
    const float u = hashUnit(seed + 0x15A1u, cell), u2 = hashUnit(seed + 0x15A2u, cell), u3 = hashUnit(seed + 0x15A3u, cell);
    const CoverField &cv = terrain_.cover();
    const float sd = cv.ok() ? cv.shoreDistance(x, z) : -1e9f;   // negative on land
    const bool trees = tropicsTreeCount == islandgen::kCount;
    auto palm = [&](int sp) {
        const int k = palmgen::nearest(sp, hM, u3);
        return k >= 0 ? tropicsPalmBase + k : -1;
    };
    auto tree = [&](int kind) {
        if (!trees) return palm(palmgen::kCoconut);
        const int k = islandgen::nearest(kind, hM, u3);
        return k >= 0 ? tropicsTreeBase + k : -1;
    };
    // the odd dead palm on the shore
    if (hM > 7.0f && u2 < 0.015f && sd > -120.0f) {
        const int ns = palmgen::kCount - palmgen::kLive;
        return tropicsPalmBase + palmgen::kLive + int(u3 * float(ns)) % ns;
    }
    // THE BEACH: coconuts, hala on the sand's edge, an ironwood or a hau behind
    if (nearBeach(x, z, 45.0f)) {
        if (u < 0.62f) return palm(palmgen::kCoconut);
        if (u < 0.86f || hM < 8.0f) return palm(palmgen::kHala);
        return tree(u < 0.93f ? islandgen::kIronwood : islandgen::kHau);
    }
    // THE SHORE (and the fishpond's banks): hala, hau, coconuts, ironwood windbreaks
    if (sd > -150.0f) {
        if (u < 0.28f) return palm(palmgen::kCoconut);
        if (u < 0.48f && hM < 10.0f) return palm(palmgen::kHala);
        if (u < 0.68f) return tree(islandgen::kHau);
        if (u < 0.86f) return tree(islandgen::kIronwood);
        return tree(islandgen::kMonkeypod);
    }
    // HIGH AND STEEP: the Ko'olau's native forest -- 'ohi'a, loulu on the cliffs, kukui in the gulches
    const float elev = terrain_.heightM(x, z) - terrain_.tropicsSeaM();
    if (elev > 260.0f) {
        if (u < 0.45f) return tree(islandgen::kOhia);
        if (u < 0.62f && hM < 13.0f) return palm(palmgen::kLoulu);
        return tree(islandgen::kKukui);
    }
    // THE VALLEYS: kukui down every gulch, monkeypods over the ranch's pasture,
    // planted coconuts and the odd royal palm on the flat, hau along the streams
    const bool pasture = cv.ok() && cv.at(x, z) == CoverField::Meadow;
    if (pasture) {
        if (u < 0.45f) return tree(islandgen::kMonkeypod);
        if (u < 0.60f) return palm(palmgen::kCoconut);
        if (u < 0.66f && elev < 40.0f) return palm(palmgen::kRoyal);
        if (u < 0.82f) return tree(islandgen::kKukui);
        return tree(islandgen::kHau);
    }
    if (u < 0.42f) return tree(islandgen::kKukui);
    if (u < 0.58f) return tree(islandgen::kMonkeypod);
    if (u < 0.72f) return tree(islandgen::kHau);
    if (u < 0.80f && elev < 60.0f) return palm(palmgen::kCoconut);
    if (u < 0.86f && hM < 13.0f) return palm(palmgen::kLoulu);
    if (u < 0.94f) return tree(islandgen::kOhia);
    return tree(islandgen::kIronwood);
}

int ChunkMesher::swampTreeModel(float x, float z, float hM, bool wet, uint32_t cell) const {
    static const float kDefault[6] = {0.3f, 0.2f, 0.1f, 0.3f, 0.1f, 0.0f};
    const float *mix = kDefault;
    if (const VegGroup *g = terrain_.hasVeg() ? terrain_.vegAt(x, z) : nullptr)
        if (g->has(VegGroup::kSwamp)) mix = g->oak;
    float w[5] = {mix[0], mix[1], mix[2], mix[3], mix[4]};   // palmetto is a shrub, not a crown
    if (wet) w[2] = w[3] = w[4] = 0.0f;
    if (wet && w[0] + w[1] <= 1e-4f) w[0] = 0.65f, w[1] = 0.35f;
    float tot = 0.0f;
    for (float v : w) tot += v;
    if (tot <= 1e-4f) return -1;
    float u = standU(x, z, cell, 0x5A41u) * tot;   // cypress sloughs, oak ridges -- see standU
    int col = 0;
    for (; col < 4; ++col)
        if ((u -= w[col]) < 0.0f) break;
    int sp;
    switch (col) {
        case 0: sp = swampgen::kSwCypress; break;
        case 1: sp = swampgen::kSwTupelo; break;
        case 2: sp = swampgen::kSwLiveOak; break;
        case 3: sp = swampgen::kSwBottomland; break;
        default: sp = hashUnit(seed + 0x5A42u, cell) < 0.6f ? swampgen::kSwMaple : swampgen::kSwWillow; break;
    }
    // THE GHOST CYPRESS: one crown in fourteen of the water trees is dead
    // and standing (lidar sees a snag as a crown like any other).
    if ((sp == swampgen::kSwCypress || sp == swampgen::kSwTupelo) && hashUnit(seed + 0x5A46u, cell) < 0.07f)
        sp = swampgen::kSwSnag;
    // THE NEAREST HEIGHT, LOOSELY: a random 0-3 m on each candidate's
    // distance, so a stand of 24 m cypress draws from every slot near 24 m
    // rather than all taking the one closest -- pine-level variety is
    // wasted if one height always gets one model.
    int k = -1;
    float bd = 1e30f;
    for (int m = swampTreeBase; m < swampTreeBase + swampTreeCount && m < int(pineFoot.size()); ++m) {
        if (swampgen::treeSpeciesOf(m - swampTreeBase) != sp) continue;
        const float d = fabsf(measuredH(m) - hM) + 3.0f * hashUnit(seed + 0x5A43u + uint32_t(m), cell);
        if (d < bd) bd = d, k = m;
    }
    return k;
}

int ChunkMesher::desertSmallSlot(int kind, float x, float z, uint32_t cell) const {
    using namespace desertgen;
    const float r = hashUnit(seed + 0xDE52u, cell), r2 = hashUnit(seed + 0xDE53u, cell);
    if (kind == 7) {
        float sag = 0.3f, org = 0.05f, cho = 0.4f, oco = 0.1f;
        if (const float *m = desertMixAt(x, z))
            sag = m[VegGroup::kSaguaro], org = m[VegGroup::kOrganPipe], cho = m[VegGroup::kCholla],
            oco = m[VegGroup::kOcotillo];
        const float tot = sag + org + cho + oco;
        if (tot <= 1e-4f) return -1;
        float u = r * tot;
        int sp;
        if ((u -= sag) < 0.0f) sp = r2 < 0.05f ? kDgSaguaroRibs : kDgSaguaro;
        else if ((u -= org) < 0.0f) sp = kDgOrganPipe;
        else if ((u -= cho) < 0.0f)
            sp = r2 < 0.42f ? kDgTeddyCholla : r2 < 0.64f ? kDgChainCholla : r2 < 0.84f ? kDgPricklyPear : kDgBarrel;
        else sp = kDgOcotillo;
        return slotOfSpecies(cactusSpecies, sp, hashU32(cell, 0xDE54u));
    }
    const bool rocky = terrain_.cover().ok() && terrain_.cover().at(x, z) == CoverField::Rock;
    int sp;
    if (rocky) sp = r < 0.4f ? kDgBrittlebush : r < 0.62f ? kDgJojoba : r < 0.87f ? kDgBursage : r < 0.96f ? kDgCreosote : kDgGalleta;
    else sp = r < 0.36f ? kDgCreosote : r < 0.76f ? kDgBursage : r < 0.86f ? kDgBrittlebush : r < 0.91f ? kDgJojoba : kDgGalleta;
    return slotOfSpecies(shrubSpecies, sp, hashU32(cell, 0xDE55u));
}

bool ChunkMesher::arcticShrubPlant(ChunkBuild *b, const VoxelTerrain::LidarTree &lt, int ci, int cj, int h, uint32_t cell,
                          TerrainMemo &memo, float *keepR) const {
    if (arcticShrubCount <= 0) return false;
    // -- HALF AS MANY, IN POCKETS (user 2026-09-29: "go easy on the shrubs
    //    in the arctic. make the density 50% less. also have pockets with
    //    more density and theres areas where theres nothing/sparse") ----
    // A smooth field ~170 m across (with 45 m detail) keeps a measured
    // crown with probability 0..1: measured over the block it keeps 51%,
    // 27% of the ground keeps none and 30% keeps every one.
    {
        const float nz = 0.7f * vnoise(lt.x / 170.0f, lt.z / 170.0f) +
                         0.3f * vnoise(lt.x / 45.0f + 31.0f, lt.z / 45.0f - 7.0f);
        // ...AND HALF AGAIN (user 2026-09-29: "reduce the shrubs by another
        // 50%"): 0.48 / 0.26 keeps ~25% overall, bare on over half the
        // ground, every crown in the densest ~12%.
        float t = clampf((nz - 0.48f) / 0.26f, 0.0f, 1.0f);
        t = t * t * (3.0f - 2.0f * t);
        if (hashUnit(seed + 0xAC5Fu, cell) >= t) return false;
    }
    int k = -1;
    float bd = 1e30f;
    for (int s = 0; s < arcticShrubCount; ++s) {
        const int m = arcticShrubBase + s;
        if (m < 0 || m >= int(shrubFoot.size())) continue;
        const float d = fabsf(arcticgen::kShrubH[s] - lt.h) * (1.0f + 0.35f * hashUnit(seed + 0xAC51u + uint32_t(s), cell));
        if (d < bd) bd = d, k = m;
    }
    if (k < 0) return false;
    const int yaw = treeYaw(cell);
    const Footprint &f = shrubFoot[size_t(k)];
    int extraSink = 0;
    const int bX = (yaw & 1) ? f.baseZ : f.baseX, bZ = (yaw & 1) ? f.baseX : f.baseZ;
    if (bX > 0 && bZ > 0) {
        const int base = decorSink(8, k, f.sy, seed, cell);
        int oi = 0, oj = 0;
        baseOffsetVox(f, yaw, &oi, &oj);
        extraSink = maxi(0, groundDrop(ci, cj, h, bX, bZ, memo, oi, oj) - base);
    }
    *keepR = 0.5f * float(maxi(f.sx, f.sz)) * VOXEL_M;
    b->decor.push_back({8, k, ci, cj, h, yaw, cell, 0, extraSink});
    return true;
}

bool ChunkMesher::desertLidarPlant(ChunkBuild *b, const VoxelTerrain::LidarTree &lt, int ci, int cj, int h, uint32_t cell,
                          TerrainMemo &memo, float *keepR) const {
    using namespace desertgen;
    const float crownW = 2.0f * lt.r;
    const bool slender = lt.h >= 2.2f && crownW < 0.55f * lt.h + 0.6f;
    const float *mix = desertMixAt(lt.x, lt.z);
    const float r = hashUnit(seed + 0xDE56u, cell);
    int kind = 0, k = -1;
    if (slender && !cactusSpecies.empty()) {
        const float sag = mix ? mix[VegGroup::kSaguaro] : 0.8f, org = mix ? mix[VegGroup::kOrganPipe] : 0.1f;
        const int sp = (org > 0.0f && r < org / maxf(1e-4f, sag + org)) ? kDgOrganPipe : kDgSaguaro;
        kind = 7;
        k = slotNearestHeight(cactusSpecies, cactusFoot, sp, lt.h, cell);
    } else if (lt.h < 2.5f && !shrubSpecies.empty()) {
        kind = 8;
        k = slotNearestHeight(shrubSpecies, shrubFoot, r < 0.7f ? kDgCreosote : kDgJojoba, lt.h, cell);
    } else if (desertTreeCount > 0) {
        const VegGroup *g = terrain_.hasVeg() ? terrain_.vegAt(lt.x, lt.z) : nullptr;
        const bool wash = g && g->has(VegGroup::kWet);
        const int sp = wash ? (r < 0.4f ? kDgIronwood : r < 0.75f ? kDgMesquite : kDgPaloVerde)
                            : (r < 0.65f ? kDgPaloVerde : r < 0.95f ? kDgIronwood : kDgMesquite);
        float bd = 1e30f;
        for (int m = desertTreeBase; m < desertTreeBase + desertTreeCount && m < int(pineFoot.size()); ++m) {
            if (treeSpeciesOf(m - desertTreeBase) != sp) continue;
            const float d = fabsf(measuredH(m) - lt.h) * (1.0f + 0.15f * hashUnit(seed + 0xDE57u + uint32_t(m), cell));
            if (d < bd) bd = d, k = m;
        }
    }
    if (k < 0) return false;
    const std::vector<Footprint> &foot = kind == 7 ? cactusFoot : kind == 8 ? shrubFoot : pineFoot;
    const int yaw = treeYaw(cell);
    const Footprint &f = foot[size_t(k)];
    int extraSink = 0;
    const int bX = (yaw & 1) ? f.baseZ : f.baseX, bZ = (yaw & 1) ? f.baseX : f.baseZ;
    if (bX > 0 && bZ > 0) {
        const int base = decorSink(kind, k, f.sy, seed, cell);
        int oi = 0, oj = 0;
        baseOffsetVox(f, yaw, &oi, &oj);
        const int drop = groundDrop(ci, cj, h, bX, bZ, memo, oi, oj);
        extraSink = maxi(0, drop - base);
    }
    *keepR = kind == 0 ? kTrunkKeepM : 0.5f * float(maxi(f.sx, f.sz)) * VOXEL_M;
    b->decor.push_back({kind, k, ci, cj, h, yaw, cell, 0, extraSink});
    return true;
}

float ChunkMesher::chaparralWeight(float x, float z, FbmMemo &m) const {
    if (chaparralFoot.empty() || !terrain_.sierraShrubs) return 0.0f;
    // THE ISLAND'S GROUND IS ITS OWN (islandfloorgen.h) -- see tropicsFloorWeight
    if (terrain_.hasTropicsMap() && terrain_.tropicsAt(x, z))
        return tropicsFloorCount_ > 0 ? tropicsFloorWeight(x, z, m) : 0.0f;
    const uint8_t wood = terrain_.woodBit(x, z);
    if (wood & (kWoodDesert | kWoodArctic)) return 0.0f;
    const float birchW = clampf(terrain_.birchMix(x, z), 0.0f, 1.0f);
    const float oakW = terrain_.hasOakMap() ? clampf(terrain_.oakMapAt(x, z), 0.0f, 1.0f) : 0.0f;
    const float pine = maxf(0.0f, 1.0f - birchW - oakW - clampf(terrain_.desertMix(x, z), 0.0f, 1.0f) -
                                      clampf(terrain_.swampMix(x, z), 0.0f, 1.0f));
    // THE OAK WOOD'S FLOOR (oakfloorgen.h): laurel thickets, ferns,
    // blueberry at the ponds -- the whole floor of a New England oak wood,
    // thicker under the canopy, in drifts. See oakFloorSlot.
    float oakFloor = 0.0f;
    if (oakW > 0.0f && oakFloorCount_ > 0) {
        float c = 0.8f;
        if (terrain_.usingCover()) {
            switch (terrain_.cover().at(x, z)) {
                case CoverField::Rock: c = 0.6f; break;
                case CoverField::Meadow: c = 0.7f; break;
                case CoverField::Forest: c = 1.0f; break;
                case CoverField::Snow:
                case CoverField::Water: c = 0.0f; break;
                default: break;
            }
        }
        const float p = fbm(m, x * 0.028f + 7.3f, z * 0.028f - 33.1f, 3);
        oakFloor = oakW * c * (0.4f + 1.2f * sstep(clampf((p - 0.35f) / 0.3f, 0.0f, 1.0f)));
    }
    // THE BOREAL UNDERSTORY (borealgen.h) on the birch side -- see
    // chaparralSlot. Not a thicket plant: hazel, ferns, bunchberry and the
    // litter of logs cover the whole floor of a birch-aspen wood, thinner
    // where the photo says open water or snow, in drifts rather than stands.
    float boreal = 0.0f;
    if (birchW > 0.0f && borealBase_ > 0) {
        float c = 0.8f;
        if (terrain_.usingCover()) {
            switch (terrain_.cover().at(x, z)) {
                case CoverField::Rock: c = 0.65f; break;
                case CoverField::Meadow: c = 0.75f; break;
                case CoverField::Forest: c = 0.9f; break;
                case CoverField::Snow:
                case CoverField::Water: c = 0.0f; break;
                default: break;
            }
        }
        const float p = fbm(m, x * 0.03f - 41.7f, z * 0.03f + 12.9f, 3);
        boreal = birchW * c * (0.35f + 1.1f * sstep(clampf((p - 0.35f) / 0.3f, 0.0f, 1.0f)));
    }
    if (pine <= 0.0f) return boreal + oakFloor;
    float c = 0.30f;
    // Where the lidar scanned, ITS canopy says how shaded the ground is
    // (the photo's Forest class misses half the crowns); the class still
    // says rock, meadow, snow or water.
    const float can = terrain_.lidarCanopy(x, z);
    if (terrain_.usingCover()) {
        switch (terrain_.cover().at(x, z)) {
            case CoverField::Rock: c = 0.55f; break;
            case CoverField::Meadow: c = 0.45f; break;
            case CoverField::Forest: c = can >= 0.0f ? 0.45f : 0.20f; break;
            case CoverField::Snow:
            case CoverField::Water: return 0.0f;
            default: break;
        }
    }
    if (can >= 0.0f) c = lerpf(c, 0.20f, can);
    const float p = fbm(m, x * 0.024f + 17.3f, z * 0.024f - 5.1f, 3);
    const float patch = sstep(clampf((p - 0.44f) / 0.16f, 0.0f, 1.0f));
    return pine * c * (0.12f + 1.8f * patch) + boreal + oakFloor + sierraDeadWeight(x, z);
}

float ChunkMesher::sierraDeadWeight(float x, float z) const {
    if (borealBase_ <= 0 || sierraDeadCount_ <= 0) return 0.0f;
    const float oakW = terrain_.hasOakMap() ? clampf(terrain_.oakMapAt(x, z), 0.0f, 1.0f) : 0.0f;
    const float pine = 1.0f - clampf(terrain_.birchMix(x, z), 0.0f, 1.0f) - oakW;
    if (pine <= 0.0f) return 0.0f;
    const float can = terrain_.lidarCanopy(x, z);
    float c = 0.015f;
    if (terrain_.usingCover()) {
        switch (terrain_.cover().at(x, z)) {
            case CoverField::Rock: c = 0.008f; break;
            case CoverField::Meadow: c = 0.006f; break;
            case CoverField::Forest: c = can >= 0.0f ? 0.015f : 0.06f; break;
            case CoverField::Snow:
            case CoverField::Water: return 0.0f;
            default: break;
        }
    }
    if (can >= 0.0f) c = lerpf(c, 0.085f, clampf(can, 0.0f, 1.0f));
    return pine * c;
}

int ChunkMesher::tropicsFloorSlot(float x, float z, uint32_t cell) const {
    using namespace islandfloorgen;
    float w[kIfSpeciesCount] = {};
    auto W = [&](int sp) -> float & { return w[sp - kIfFirstSpecies]; };
    // UNDER THE SEA: the reef, by how deep into a patch this is -- see reefWeight.
    // The same test scatterSmall's water gate asks (mappedWater), so a column is
    // never a coral on land or a sea oat on the sea bed.
    const bool sea = terrain_.mappedWater(x, z);
    const float patch = sea ? reefPatch(x, z) : 0.0f;
    if (sea) {
        W(kIfCoral) = 0.15f + 0.75f * patch;
        W(kIfSeaweed) = 0.45f - 0.30f * patch;
        W(kIfSeabed) = 0.40f - 0.30f * patch;
    } else
    switch (tropicsZone(x, z)) {
        case kIzRocky:
            W(kIfBasalt) = 0.86f, W(kIfPurslane) = 0.06f, W(kIfWrack) = 0.05f, W(kIfCoconutDrift) = 0.03f;
            break;
        case kIzStrand:
            W(kIfWrack) = 0.40f, W(kIfPurslane) = 0.25f, W(kIfCoconutDrift) = 0.12f, W(kIfDriftwood) = 0.08f,
            W(kIfRailroadVine) = 0.10f, W(kIfSeaOats) = 0.05f;
            break;
        case kIzDune:
            W(kIfSeaOats) = 0.42f, W(kIfRailroadVine) = 0.22f, W(kIfSeaGrape) = 0.12f, W(kIfYucca) = 0.07f,
            W(kIfOxeye) = 0.08f, W(kIfPurslane) = 0.05f, W(kIfCoconutDrift) = 0.04f;
            break;
        case kIzWet:
            W(kIfLeatherFern) = 0.35f, W(kIfCordgrass) = 0.35f, W(kIfOxeye) = 0.15f, W(kIfSawPalmetto) = 0.10f,
            W(kIfDriftwood) = 0.05f;
            break;
        default:
            W(kIfSawPalmetto) = 0.62f, W(kIfCoontie) = 0.10f, W(kIfSeaGrape) = 0.12f, W(kIfYucca) = 0.04f,
            W(kIfLeatherFern) = 0.04f, W(kIfCoconutDrift) = 0.05f, W(kIfOxeye) = 0.03f;
            break;
    }
    // ONE SPECIES TO A COLONY four times in five, on an 8 m cell
    const uint32_t patchCell = hashU32(uint32_t(int(floorf(x / 8.0f))) ^ 0x15F10A7Bu, uint32_t(int(floorf(z / 8.0f))));
    const float u = hashUnit(seed + 0x15F2u, cell) < 0.8f ? hashUnit(seed + 0x15F3u, patchCell) : hashUnit(seed + 0x15F4u, cell);
    float sum = 0.0f;
    for (float v : w) sum += v;
    float acc = 0.0f;
    int species = kIfSawPalmetto;
    for (int s = 0; s < kIfSpeciesCount; ++s) {
        acc += w[s] / sum;
        if (u < acc) { species = kIfFirstSpecies + s; break; }
    }
    const int b0 = tropicsFloorBase_, b1 = tropicsFloorBase_ + tropicsFloorCount_;
    int count = 0;
    for (int i = b0; i < b1; ++i) count += chaparralSpecies[size_t(i)] == species;
    if (count == 0) return b0;
    int pick = int(hashUnit(seed + 0x15F5u, cell) * float(count)) % count;
    for (int i = b0; i < b1; ++i)
        if (chaparralSpecies[size_t(i)] == species && pick-- == 0) return i;
    return b0;
}

int ChunkMesher::chaparralSlot(float x, float z, int hVox, uint32_t cell) const {
    const int n = int(chaparralFoot.size());
    if (n <= 0 || int(chaparralSpecies.size()) != n) return -1;
    if (tropicsFloorCount_ > 0 && terrain_.hasTropicsMap() && terrain_.tropicsAt(x, z)) return tropicsFloorSlot(x, z, cell);
    // THE BIRCH SIDE TAKES THE BOREAL SET, dithered across the ecotone on
    // the cell's own hash so the change is a drift and not a line.
    if (borealBase_ > 0 && hashUnit(seed + 0xB0E1u, cell) < terrain_.birchMix(x, z))
        return borealSlot(x, z, cell);
    // ...AND THE OAK SIDE ITS OWN FLOOR, dithered across its ecotone the
    // same way.
    if (oakFloorCount_ > 0 && terrain_.hasOakMap() && hashUnit(seed + 0x0AF1u, cell) < terrain_.oakMapAt(x, z))
        return oakFloorSlot(x, z, cell);
    // A LOG OR A STUMP, in the share sierraDeadWeight added to the weight
    // this placement was accepted on. Logs three to one: a stump is what
    // is left when the top is still standing or long since rotted away.
    if (sierraDeadCount_ > 0) {
        const float dead = sierraDeadWeight(x, z);
        if (dead > 0.0f) {
            FbmMemo fm;
            const float all = chaparralWeight(x, z, fm);
            if (all > 0.0f && hashUnit(seed + 0xDEADu, cell) * all < dead) {
                const bool stump = hashUnit(seed + 0xDEAEu, cell) < 0.25f;
                int nOf = 0;
                for (int i : sierraDeadSlots_) nOf += (chaparralSpecies[size_t(i)] == borealgen::kBgSierraStump) == stump;
                if (nOf > 0) {
                    int pick = int(hashUnit(seed + 0xDEAFu, cell) * float(nOf)) % nOf;
                    for (int i : sierraDeadSlots_)
                        if ((chaparralSpecies[size_t(i)] == borealgen::kBgSierraStump) == stump && pick-- == 0) return i;
                }
            }
        }
    }
    float w[6] = {0.30f, 0.15f, 0.25f, 0.10f, 0.15f, 0.05f};
    const float asl =
        terrain_.usingDem() ? terrain_.dem().worldToAsl(float(hVox) * VOXEL_M) : 2300.0f;
    if (asl > 2450.0f) w[1] *= 2.5f, w[2] *= 1.5f, w[0] *= 0.5f, w[4] *= 0.6f, w[5] *= 2.0f;
    if (asl < 2150.0f) w[0] *= 1.5f, w[4] *= 1.6f, w[1] *= 0.3f, w[5] *= 0.3f;
    if (terrain_.usingCover()) {
        const float shore = terrain_.cover().shoreDistance(x, z);   // negative on land
        if (shore <= 0.0f && shore > -20.0f) w[5] *= 8.0f, w[1] *= 1.5f;
        const uint8_t cls = terrain_.cover().at(x, z);
        const float can = terrain_.lidarCanopy(x, z);
        const bool shaded = can >= 0.0f ? can > 0.5f : cls == CoverField::Forest;
        if (shaded) w[3] *= 3.0f, w[1] *= 1.5f, w[0] *= 0.6f, w[4] *= 0.5f;
        if (cls == CoverField::Rock) w[2] *= 1.6f, w[1] *= 1.4f, w[3] *= 0.5f;
    }
    const uint32_t patchCell = hashU32(uint32_t(int(floorf(x / 12.0f))) ^ 0x3A11C0DEu,
                                       uint32_t(int(floorf(z / 12.0f))));
    const float u = hashUnit(seed + 0xC4A9u, cell) < 0.8f ? hashUnit(seed + 0xC4AAu, patchCell)
                                                         : hashUnit(seed + 0xC4ABu, cell);
    float sum = 0.0f;
    for (float v : w) sum += v;
    float acc = 0.0f;
    int species = 5;
    for (int s = 0; s < 6; ++s) {
        acc += w[s] / sum;
        if (u < acc) { species = s; break; }
    }
    int count = 0;
    for (int i = 0; i < n; ++i) count += chaparralSpecies[size_t(i)] == species;
    if (count == 0) return int(hashUnit(seed + 0xC4ACu, cell) * float(n)) % n;
    int pick = int(hashUnit(seed + 0xC4ACu, cell) * float(count)) % count;
    for (int i = 0; i < n; ++i)
        if (chaparralSpecies[size_t(i)] == species && pick-- == 0) return i;
    return 0;
}

int ChunkMesher::oakFloorSlot(float x, float z, uint32_t cell) const {
    constexpr int kFirst = oakfloorgen::kOfFirstSpecies, kN = oakfloorgen::kOfSpeciesCount;
    float w[kN] = {};
    auto W = [&](int sp) -> float & { return w[sp - kFirst]; };
    using namespace oakfloorgen;
    // THE SOUTHERN APPALACHIAN FLOOR (user 2026-09-27: "recreate the
    // Appalachian Oak Forests" -- Hazel Creek, Great Smoky Mountains): the
    // mountain laurel and rosebay rhododendron that wall every trail, galax
    // and Christmas fern carpeting the slopes, flame azalea and blueberry
    // where the canopy opens, flowering dogwood and witch hazel under the
    // oaks, deep leaf litter, logs. The Wisconsin / New England plants --
    // hazel, prickly ash, gooseberry, gray dogwood, Canada mayflower,
    // pepperbush -- are not drawn here.
    W(kOfLaurel) = 0.24f, W(kOfRosebay) = 0.12f, W(kOfGalax) = 0.10f, W(kOfXmasFern) = 0.07f;
    W(kOfLitter) = 0.12f, W(kOfSeedling) = 0.06f, W(kOfFlDogwood) = 0.03f, W(kOfWitchHazel) = 0.02f;
    W(kOfFlameAzalea) = 0.02f, W(kOfHighbush) = 0.03f, W(kOfViburnum) = 0.02f, W(kOfHayFern) = 0.02f;
    W(kOfTrillium) = 0.015f, W(kOfMayapple) = 0.01f, W(kOfSolomon) = 0.01f, W(kOfJack) = 0.005f;
    W(kOfLadySlipper) = 0.005f, W(kOfPennSedge) = 0.02f, W(kOfIronwood) = 0.01f, W(kOfPhlox) = 0.005f;
    W(kOfLog) = 0.06f, W(kOfStump) = 0.02f, W(kOfMaitake) = 0.01f, W(kOfPuffball) = 0.003f;
    bool wet = false, shaded = true;
    if (terrain_.hasVeg())
        if (const VegGroup *g = terrain_.vegAt(x, z)) wet = g->has(VegGroup::kWet);
    if (terrain_.usingCover()) {
        const float shore = terrain_.cover().shoreDistance(x, z);   // negative on land
        const uint8_t cls = terrain_.cover().at(x, z);
        const float can = terrain_.lidarCanopy(x, z);
        shaded = can >= 0.0f ? can > 0.5f : cls == CoverField::Forest;
        // Fontana is a reservoir: its shore is drawdown gravel and sedge, not
        // a cattail marsh -- a little sedge and dog-hobble at the waterline.
        if (shore <= 0.0f && shore > -20.0f) {
            wet = true;
            W(kOfTussock) = 0.03f, W(kOfDogHobble) = 0.06f;
        }
        if (cls == CoverField::Rock) {
            for (float &v : w) v *= 0.5f;
            W(kOfColumbine) = 0.03f, W(kOfLaurel) *= 2.0f, W(kOfGalax) *= 1.5f, W(kOfPennSedge) *= 2.0f;
        }
    }
    // THE STREAMS AND COVES: rosebay thickets and dog-hobble along every
    // wet run, ferns, trillium; laurel gives way to them.
    if (wet) {
        W(kOfRosebay) *= 4.0f, W(kOfDogHobble) = maxf(W(kOfDogHobble), 0.15f), W(kOfInterruptedFern) = 0.04f;
        W(kOfXmasFern) *= 2.0f, W(kOfTrillium) *= 2.0f, W(kOfLaurel) *= 0.5f, W(kOfGalax) *= 0.5f;
    }
    if (!shaded) {
        W(kOfFlameAzalea) *= 3.0f, W(kOfHighbush) *= 3.0f, W(kOfHayFern) *= 3.0f, W(kOfRaspberry) = 0.03f;
        W(kOfFlDogwood) *= 1.5f, W(kOfLitter) *= 0.5f, W(kOfLog) *= 0.5f, W(kOfStump) *= 0.5f;
    }
    const uint32_t patchCell = hashU32(uint32_t(int(floorf(x / 8.0f))) ^ 0x0A4FC0DEu,
                                       uint32_t(int(floorf(z / 8.0f))));
    const float u = hashUnit(seed + 0x0AF2u, cell) < 0.8f ? hashUnit(seed + 0x0AF3u, patchCell)
                                                          : hashUnit(seed + 0x0AF4u, cell);
    float sum = 0.0f;
    for (float v : w) sum += v;
    if (sum <= 0.0f) return -1;
    float acc = 0.0f;
    int species = kOfLaurel;
    for (int i = 0; i < kN; ++i) {
        acc += w[i] / sum;
        if (u < acc) { species = kFirst + i; break; }
    }
    const int e = oakFloorBase_ + oakFloorCount_;
    int count = 0;
    for (int i = oakFloorBase_; i < e; ++i) count += chaparralSpecies[size_t(i)] == species;
    if (count == 0) return -1;
    int pick = int(hashUnit(seed + 0x0AF5u, cell) * float(count)) % count;
    for (int i = oakFloorBase_; i < e; ++i)
        if (chaparralSpecies[size_t(i)] == species && pick-- == 0) return i;
    return -1;
}

int ChunkMesher::borealSlot(float x, float z, uint32_t cell) const {
    constexpr int kFirst = 6, kN = 13;
    float w[kN] = {0.20f, 0.08f, 0.02f, 0.04f, 0.06f, 0.16f, 0.10f, 0.08f, 0.06f, 0.07f, 0.04f, 0.02f, 0.07f};
    if (terrain_.usingCover()) {
        const float shore = terrain_.cover().shoreDistance(x, z);   // negative on land
        const uint8_t cls = terrain_.cover().at(x, z);
        const float can = terrain_.lidarCanopy(x, z);
        const bool shaded = can >= 0.0f ? can > 0.5f : cls == CoverField::Forest;
        if (shaded) {
            const float k[kN] = {1.3f, 2.0f, 1.0f, 0.6f, 0.4f, 0.7f, 1.5f, 1.5f, 1.5f, 1.2f, 1.0f, 0.2f, 1.3f};
            for (int i = 0; i < kN; ++i) w[i] *= k[i];
        } else {
            const float k[kN] = {1.2f, 0.4f, 1.0f, 1.5f, 2.0f, 2.0f, 0.6f, 0.8f, 0.8f, 0.8f, 1.0f, 1.0f, 0.8f};
            for (int i = 0; i < kN; ++i) w[i] *= k[i];
        }
        if (shore <= 0.0f && shore > -20.0f) {
            for (float &v : w) v *= 0.6f;
            w[2] *= 25.0f;
        }
        if (cls == CoverField::Rock) {
            const float k[kN] = {0.5f, 0.5f, 1.0f, 1.5f, 3.0f, 0.5f, 0.3f, 0.5f, 0.5f, 0.5f, 0.5f, 12.0f, 3.0f};
            for (int i = 0; i < kN; ++i) w[i] *= k[i];
        }
    }
    const uint32_t patchCell = hashU32(uint32_t(int(floorf(x / 10.0f))) ^ 0xB0E2C0DEu,
                                       uint32_t(int(floorf(z / 10.0f))));
    const float u = hashUnit(seed + 0xB0E3u, cell) < 0.8f ? hashUnit(seed + 0xB0E4u, patchCell)
                                                         : hashUnit(seed + 0xB0E5u, cell);
    float sum = 0.0f;
    for (float v : w) sum += v;
    float acc = 0.0f;
    int species = kFirst;
    for (int s = 0; s < kN; ++s) {
        acc += w[s] / sum;
        if (u < acc) { species = kFirst + s; break; }
    }
    const int n = int(chaparralFoot.size());
    int count = 0;
    for (int i = borealBase_; i < n; ++i) count += chaparralSpecies[size_t(i)] == species;
    if (count == 0) return -1;
    int pick = int(hashUnit(seed + 0xB0E6u, cell) * float(count)) % count;
    for (int i = borealBase_; i < n; ++i)
        if (chaparralSpecies[size_t(i)] == species && pick-- == 0) return i;
    return -1;
}

// -- THE SAND STAYS OPEN (user 2026-10-05: "you made the beaches covered with
//    trees, sparse the trees out on the sandy beaches") -----------------------
// ...AND THEN GRADED (same day: "increase the trees progressively towards the
// main land. on the farthest beach side, remove the trees"): none within
// kBeachBareM of the water, rising smoothly to every crown kBeachRampM further
// in -- and, on a beach too narrow to reach that, at least kBeachEdgeKeep of them
// along its land edge (within kBeachEdgeM of ground that is neither sand nor
// water), so the wood still meets the beach with a fringe. Measured crowns are
// thinned in lidarTreeStands (the ONE gate, so the far ring and the colliders
// agree) on the tree's own id; invented ones at their two call sites on their cell.
static constexpr float kBeachBareM = 6.0f, kBeachRampM = 30.0f, kBeachEdgeM = 6.0f, kBeachEdgeKeep = 0.7f;
static bool beachTreeKeeps(const VoxelTerrain &t, uint32_t seed, float x, float z, uint32_t h) {
    if (!t.hasTropicsMap() || !t.tropicsAt(x, z) || !t.tropicsBeach(x, z)) return true;
    const CoverField &cv = t.cover();
    const float inland = cv.ok() ? -cv.shoreDistance(x, z) : 1e9f;   // metres from the waterline
    float r = clampf((inland - kBeachBareM) / kBeachRampM, 0.0f, 1.0f);
    float keep = r * r * (3.0f - 2.0f * r);
    if (keep < kBeachEdgeKeep && inland > kBeachBareM)
        for (int k = 0; k < 8; ++k) {
            const float a = float(k) * 0.7853982f, px = x + cosf(a) * kBeachEdgeM, pz = z + sinf(a) * kBeachEdgeM;
            if (!t.tropicsBeach(px, pz) && !(cv.ok() && cv.at(px, pz) == CoverField::Water)) {
                keep = kBeachEdgeKeep;
                break;
            }
        }
    return hashUnit(seed + 0xBEAC4u, hashU32(h, 0xBEAC5u)) < keep;
}

bool ChunkMesher::lidarTreeStands(uint32_t t, float x, float z) const {
    if (!beachTreeKeeps(terrain_, seed, x, z, t)) return false;
    if (inMeasuredDesert(x, z)) return true;   // measured, not grown: every plant stands
    if (inMeasuredSwamp(x, z)) return true;    // ...and every swamp tree
    if (terrain_.arcticMapAt(x, z) >= 0.5f) return true;   // ...and every arctic shrub
    const float g = inOakWood(x, z) ? oakGrow
                    : (terrain_.hasBirchMap() && terrain_.birchMix(x, z) >= 0.5f) ? birchGrow
                                                                                   : pineGrow;
    // -- ...AND THE OPEN GROUND STAYS OPEN (user 2026-10-01: "clearings
    //    and meadows") -------------------------------------------------
    // A lidar crown is real wherever it stands, but drawn at forest density
    // a mapped meadow came out as more forest. Where LANDFIRE says the
    // ground is meadow, rock or brush, only some of its crowns stand -- the
    // lone pines at a meadow's edge, a few in the chaparral, the odd tree in
    // a granite crack -- and the grass, flowers and shrubs have the rest.
    // Here, in the ONE gate, so the far ring and the colliders agree.
    // V2_OPEN_KEEP_ALL=1 keeps every crown (the A/B).
    static const bool keepAll = std::getenv("V2_OPEN_KEEP_ALL") != nullptr;
    if (!keepAll && terrain_.hasVeg())
        if (const VegGroup *vg = terrain_.vegAt(x, z)) {
            const float keep = vg->forest()                 ? 1.0f   // a stand is a stand
                               : vg->has(VegGroup::kHerb)   ? kMeadowKeep   // dry meadow or fen alike
                               : vg->has(VegGroup::kBare)   ? kRockKeep
                               : vg->has(VegGroup::kShrub)  ? kBrushKeep
                                                            : 1.0f;
            if (keep < 1.0f && hashUnit(seed + 0x0E2Eu, hashU32(t, 0x0E2Fu)) >= keep) return false;
        }
    return g <= 1.0f || hashUnit(seed + 0x7417u, hashU32(t, 0x7A34u)) < 1.0f / (g * g);
}

int ChunkMesher::oakNearest(int kind, float hM, uint32_t cell, float crownM) const {
    auto pick = [&](const std::vector<int> &v) {
        int k = -1;
        float bd = 1e30f;
        for (int m : v) {
            if (m < 0 || m >= int(pineFoot.size())) continue;
            const Footprint &f = pineFoot[size_t(m)];
            const float wM = float(maxi(f.sx, f.sz)) * VOXEL_M * measuredH(m) / maxf(1e-3f, float(f.sy) * VOXEL_M);
            const float d = (fabsf(float(f.sy) * VOXEL_M - hM) + (crownM > 0.0f ? 0.6f * fabsf(wM - crownM) : 0.0f)) *
                            (1.0f + 0.3f * hashUnit(seed + 0x0A1Au + uint32_t(m), cell));
            if (d < bd) { bd = d, k = m; }
        }
        return k;
    };
    int k = (kind >= 0 && kind < 6) ? pick(oakClasses.byKind[size_t(kind)]) : -1;
    if (k < 0)
        for (const auto &v : oakClasses.byKind)
            if ((k = pick(v)) >= 0) break;
    return k;
}

int ChunkMesher::oakWoodModel(float x, float z, float hM, uint32_t cell, int pineLiveEnd, float crownM) const {
    if (!oakClasses.ok()) return -1;
    // A FEW BIRCHES (user 2026-09-27: "throw some birch trees in the oak
    // forest. just a few") -- black, gray and paper birch all grow in
    // Pachaug's oak woods. One measured tree in 25, drawn as the paper
    // birch nearest its height.
    if (hashUnit(seed + 0x0B1Cu, cell) < 0.04f) {
        const int kb = birchNearestIn(birchClasses.paper, hM, cell);
        if (kb >= 0) return kb;
    }
    const VegGroup *g = terrain_.hasVeg() ? terrain_.vegAt(x, z) : nullptr;
    if (!g || !g->has(VegGroup::kOak)) g = terrain_.hasVeg() ? terrain_.vegForestNear(x, z) : nullptr;
    if (!g || !g->has(VegGroup::kOak))
        return oakNearest(int(hashU32(seed + 0x0A1Bu, cell) % 6u), hM, cell, crownM);
    // NO PINES IN THE OAK WOOD (user 2026-09-28: "can you take the pine
    // trees out of the oak forest. make sure to replace them with oak
    // trees"). LANDFIRE's pine and hemlock groups used to hand a measured
    // tree its conifer share as a western stand-in pine; every one of them
    // is an oak now, drawn from the group's own hardwood mix -- scaled up
    // to the whole tree, since `oak[]` sums to the broadleaf share only --
    // or any oak where the group lists none (a pure pine stand).
    (void)pineLiveEnd;
    if (g->aspen > 0.0f && standU(x, z, cell, 0x0A1Eu) < g->aspen) {   // aspen in clones -- see standU
        const int ka = aspenNearest(hM, cell);
        if (ka >= 0) return ka;
    }
    float oakSum = 0.0f;
    for (int q = 0; q < VegGroup::kOakCount; ++q) oakSum += maxf(0.0f, g->oak[q]);
    const int kind = oakSum > 0.0f ? g->pickOak(standU(x, z, cell, 0x0A1Fu) * oakSum)   // oak, poplar coves -- see standU
                                   : int(hashU32(seed + 0x0A1Bu, cell) % 6u);
    return oakNearest(kind, hM, cell, crownM);
}

int ChunkMesher::birchNearest(float x, float z, float hM, uint32_t cell) const {
    const BirchClasses &bc = birchClasses;
    if (!bc.ok()) return -1;
    const float g = 0.6f * groveNoise(x, z, 70.0f, 0xA5E1u) + 0.4f * groveNoise(x, z, 28.0f, 0xA5E2u);
    // THE GROVES STAY (an aspen stand is one clone), THE SHARE IS THE MAP'S:
    // LANDFIRE's group says what part of the broadleaves are aspen -- .65 in
    // the aspen-birch forest, .35 in the northern hardwoods -- and the grove
    // field's threshold moves with it. 0.56 (about 40% aspen) off the map.
    float cut = 0.56f;
    if (const VegGroup *vg = terrain_.hasVeg() ? terrain_.vegAt(x, z) : nullptr)
        if (vg->broadleaf > 0.0f) cut = clampf(0.5f + (0.5f - vg->aspen) * 0.5f, 0.25f, 0.75f);
    const std::vector<int> &v = g > cut ? bc.aspen : bc.paper;
    int k = -1;
    float bd = 1e30f;
    auto consider = [&](int m) {
        const float d = fabsf(measuredH(m) - hM) *
                        (1.0f + 0.05f * hashUnit(seed + 0x3E1u + uint32_t(m), cell));
        if (d < bd) { bd = d; k = m; }
    };
    for (int m : v) consider(m);
    for (int m : bc.young) consider(m);
    return birchLeaf(k, cell);
}

int ChunkMesher::lidarSpecies(int hVox, float u, float x, float z) const {
    if (terrain_.hasVeg()) {
        const VegGroup *g = terrain_.vegAt(x, z);
        if (!g || !g->hasConifers()) g = terrain_.vegForestNear(x, z);
        if (g && g->hasConifers()) {
            static const int kinds[VegGroup::kConiferCount] = {
                pinegen::kPgJeffrey,  pinegen::kPgLodgepole, pinegen::kPgWhitePine, pinegen::kPgRedFir,
                pinegen::kPgSugarPine, pinegen::kPgWhitebark, pinegen::kPgHemlock};
            const int c = g->pickConifer(u);
            if (c >= 0) return kinds[c];
        }
    }
    const float asl = terrain_.usingDem() ? terrain_.dem().worldToAsl(float(hVox) * VOXEL_M) : 2300.0f;
    //                 Jeffrey lodgepole white  red fir sugar  whitebark hemlock
    static const float kLow[7]   = {0.45f, 0.08f, 0.04f, 0.25f, 0.15f, 0.00f, 0.03f};  // < 2,100 m
    static const float kMid[7]   = {0.25f, 0.25f, 0.10f, 0.30f, 0.03f, 0.00f, 0.07f};  // < 2,450 m
    static const float kHigh[7]  = {0.10f, 0.35f, 0.15f, 0.25f, 0.00f, 0.05f, 0.10f};  // < 2,650 m
    static const float kCrest[7] = {0.00f, 0.30f, 0.12f, 0.10f, 0.00f, 0.33f, 0.15f};  // above
    const float *w = asl < 2100.0f ? kLow : asl < 2450.0f ? kMid : asl < 2650.0f ? kHigh : kCrest;
    const int kinds[7] = {pinegen::kPgJeffrey,   pinegen::kPgLodgepole,  pinegen::kPgWhitePine,
                          pinegen::kPgRedFir,    pinegen::kPgSugarPine,  pinegen::kPgWhitebark,
                          pinegen::kPgHemlock};
    float acc = 0.0f;
    for (int i = 0; i < 7; ++i) {
        acc += w[i];
        if (u < acc) return kinds[i];
    }
    return kinds[1];
}

// THE BLADES OUT OF THE MESH -- see ChunkBuild::grassMesh. Re-indexed, so the
// two meshes share no vertex.
static void splitGrassBlades(ChunkBuild &b) {
    static constexpr size_t kMinBladeTris = 4000;   // under this the blades ride with the ground
    static const bool off = [] {   // V2_GRASS_SPLIT=0: the blades stay in the ground's structure (A/B)
        const char *e = std::getenv("V2_GRASS_SPLIT");
        return e && e[0] == '0';
    }();
    if (off) return;
    VoxMesh &m = b.mesh;
    const size_t nt = m.triCount();
    if (m.tri.size() != nt) return;
    size_t blades = 0;
    for (size_t t = 0; t < nt; ++t) blades += triStrand(m.tri[t]) != 0;
    if (blades < kMinBladeTris) return;
    VoxMesh ground, grass;
    ground.position.reserve(m.position.size());
    ground.index.reserve((nt - blades) * 3);
    ground.tri.reserve(nt - blades);
    grass.position.reserve(blades * 2);
    grass.index.reserve(blades * 3);
    grass.tri.reserve(blades);
    std::vector<uint32_t> gmap(m.position.size(), 0xFFFFFFFFu), bmap(m.position.size(), 0xFFFFFFFFu);
    for (size_t t = 0; t < nt; ++t) {
        const bool blade = triStrand(m.tri[t]) != 0;
        VoxMesh &o = blade ? grass : ground;
        std::vector<uint32_t> &map = blade ? bmap : gmap;
        for (int k = 0; k < 3; ++k) {
            const uint32_t v = m.index[3 * t + size_t(k)];
            if (map[v] == 0xFFFFFFFFu) {
                map[v] = uint32_t(o.position.size());
                o.position.push_back(m.position[v]);
            }
            o.index.push_back(map[v]);
        }
        o.tri.push_back(m.tri[t]);
    }
    b.mesh = std::move(ground);
    b.grassMesh = std::move(grass);
}

void ChunkMesher::run() {
#ifdef _WIN32
    // -- BELOW THE MAIN THREAD (2026-09-23) --------------------------------
    //
    // There are hardware_concurrency - 2 of these -- twenty-six on the
    // 28-thread dev machine -- and while you walk every one of them is
    // busy. At the SAME priority as the main thread, the scheduler owes the
    // frame nothing: it can hand the core to a worker for a whole quantum
    // (15.6 ms on Windows), and that showed up as a lap costing 16.6 ms
    // that is 0.1 ms on every other frame. Below normal, a worker gives the
    // core back the moment the main thread or the driver's own threads
    // want it, and still gets every cycle they leave -- a chunk arrives a
    // little later on a busy frame, and nothing a chunk does is urgent at
    // the frame scale.
    //
    // MEASURED, three interleaved pairs on one walk: the main thread's
    // BLAS work per chunk 3.26 -> 1.49 ms (it was queueing for a core),
    // the world prime 4.1 -> 2.5 s, rering's ask worst 3.8 -> 0.24 ms (a
    // worker holding inMx_ no longer sits out a quantum), the life
    // segment's worst 15.3 -> 8.2 ms. Chunks meshed per second unchanged.
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#endif
    sampleprof::registerThisThread();
    // ONE PER WORKER, for the life of the thread -- the grids and the noise
    // memo inside it are pure working storage, and rebuilding them per
    // chunk was several hundred kilobytes of allocate-and-zero per job.
    // See ChunkScratch in voxelworld.h for why reuse is safe.
    ChunkScratch scratch;
    LodScratch lodScratch;  // the far ring's, on the same terms
    // ONE PER WORKER TOO, for the same reason and one more: the stack LRU
    // inside it is warm for the chunk NEXT DOOR, whose bricks share a
    // column footprint at the seam. A store per job would throw that away
    // on every chunk. It is not shared between workers because it is not
    // thread-safe by design -- the LRU, the noise memo and the mesh
    // scratch are all mutable, and a mutex around them would serialise
    // precisely the work the threads exist to spread.
    // -- THE WORKERS SHARE THE MESHER'S TERRAIN, READ-ONLY (2026-10-02) ----
    //
    // This was `VoxelTerrain terr = terrain_;` -- a worker-local copy "so
    // the wave phase can be stamped per job", on the note that the terrain
    // "is a handful of floats". It stopped being a handful of floats when
    // the DEM and the cover field moved in: the Tahoe join is a 34000x6000
    // float DEM plus three byte grids, ~1.8 GB a copy, and there are
    // twenty-six workers. MEASURED: the boot committed 50 GB on a 32 GB
    // machine, the first four copies took 0.38 s and the rest up to 15 s
    // each because by then the copies were being paged out, and the
    // sample profile put the copy at more than half the workers' busy
    // time over a whole flight (user: "optimize the terrain generation").
    //
    // AND THE STAMP IT EXISTED FOR DOES NOTHING. waveVox -- the only reader
    // of waveTime that changed geometry -- has no callers; the crest is
    // the flat waveCeilVox lid, and ColumnStack only uses the phase to
    // decide whether to rewrite that same constant. So the stores read
    // terrain_, the one copy start() and restart() take while no worker
    // runs -- the same object meshChunkLod and scatter were already
    // reading from every worker at once.
    vox::BrickStore bricks(&terrain_, &edits);

    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lk(inMx_);
            inCv_.wait(lk, [this] { return stop_ || !pending_.empty(); });
            if (stop_) return;
            // -- NEAREST THE PLAYER, NOT OLDEST -- see the note over Job.
            //
            //    A SQUARED DISTANCE IN CHUNKS, in long long because the
            //    world is unbounded: a stale request from before a hop can
            //    be tens of thousands of chunks away, and 40000^2 does not
            //    fit in an int.
            size_t pick = 0;
            long long best = -1;
            for (size_t q = 0; q < pending_.size(); ++q) {
                const Job &p = pending_[q];
                if (p.urgent) { pick = q; break; }
                const long long dx = (long long)p.cx - centreX_;
                const long long dz = (long long)p.cz - centreZ_;
                // A FAR CHUNK WAITS BEHIND A NEAR ONE at up to twice its
                // distance: the ground you can walk on matters more than
                // a hillside half a kilometre off, and after a hop the far
                // ring would otherwise take workers from the near one.
                //
                // ...REVERSED 2026-09-27: a far job now ranks as if it were
                // HALF as far (d2 / 4). It costs a twentieth of a detail job,
                // and it is what the player sees first after a hop -- the far
                // form fills the whole view outward from the player, and the
                // detail follows it in, as Distant Horizons does it.
                const long long raw2 = dx * dx + dz * dz;
                const long long d2 = p.lodStep ? (nearFirst_ ? raw2 * 4 : raw2 / 4) : raw2;
                if (best < 0 || d2 < best) { best = d2; pick = q; }
            }
            job = pending_[pick];
            pending_.erase(pending_.begin() + long(pick));
            ++busy_;
            if (job.lodStep > 0) ++busyFar_;
        }

        ChunkBuild b;
        b.cx = job.cx;
        b.cz = job.cz;
        b.lodStep = job.lodStep;
        const auto t0 = std::chrono::steady_clock::now();
        // AN EMPTY WORLD, ON PURPOSE. The terrain generator and the
        // scatter both still exist and both still work -- they are simply
        // not asked. This is the blank canvas the VDB world gets built
        // into, and it is a switch rather than a deletion because the
        // generator is what will FILL those grids: heightVox, materialAt,
        // the crust and the bedrock are the source data, not the renderer.
        //
        // --world brings it back for comparison.
        if (!emptyWorld && job.lodStep > 0) {
            // THE FAR RING -- see world/lodmesh.h. No edits, no bricks,
            // and only what stands tall enough to be seen from 400 m.
            b.mesh = meshChunkLod(terrain_, b.cx, b.cz, job.lodStep, lodScratch, &b.hasWater);
            scatter(&b);
            keepFarDecor(&b);
        } else if (!emptyWorld) {
            // The chunk's edits, if anybody has dug here. Null is the
            // ordinary case and costs one hash lookup per chunk.
            const std::shared_ptr<const ChunkEdits> ce = edits.get(b.cx, b.cz);
            if (useBricks) {
                b.mesh = meshChunkFromBricks(bricks, b.cx, b.cz, &b.hasWater, &b.grass);
                for (vox::GrassPatchMesh &pm : b.grass) pm.hash = vox::grassPatchHash(pm);   // here, off the main thread
            } else {
                b.mesh = terrain_.meshChunk(b.cx, b.cz, scratch, ce.get());
            }
            const auto ts = std::chrono::steady_clock::now();
            scatter(&b);
            addMs(stageMs[2], std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ts).count());
        }
        const double ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0)
                .count();
        for (double cur = meshMs.load(std::memory_order_relaxed);
             !meshMs.compare_exchange_weak(cur, cur + ms, std::memory_order_relaxed);)
            ;
        meshCount.fetch_add(1, std::memory_order_relaxed);
        if (job.lodStep > 0) {
            meshCountFar.fetch_add(1, std::memory_order_relaxed);
            for (double cur = meshMsFar.load(std::memory_order_relaxed);
                 !meshMsFar.compare_exchange_weak(cur, cur + ms, std::memory_order_relaxed);)
                ;
        }

        {   // V2_MESH_STATS: what a big near chunk's triangles are (2026-10-06 1% lows pass)
            static const bool meshStats = std::getenv("V2_MESH_STATS") != nullptr;
            static std::atomic<int> shown{0};
            const size_t nt = b.mesh.triCount();
            if (meshStats && b.lodStep == 0 && nt > 150000 && shown.fetch_add(1) < 12) {
                size_t byDir[6] = {}, strand = 0, strandUp = 0;
                std::map<int, size_t> byMat;
                for (size_t t = 0; t < b.mesh.tri.size(); ++t) {
                    const uint16_t pk = b.mesh.tri[t];
                    const int d = triFace(pk);
                    if (d < 6) ++byDir[d];
                    if (triStrand(pk)) { ++strand; if (d == face::POS_Y) ++strandUp; }
                    ++byMat[triMaterial(pk)];
                }
                std::vector<std::pair<size_t, int>> top;
                for (auto &kv : byMat) top.push_back({kv.second, kv.first});
                std::sort(top.rbegin(), top.rend());
                std::printf("meshstats %d,%d: %zu tris | +y %zu -y %zu +x %zu -x %zu +z %zu -z %zu | strand %zu (%zu up) | %zu materials, top:",
                            b.cx, b.cz, nt, byDir[0], byDir[1], byDir[2], byDir[3], byDir[4], byDir[5], strand, strandUp, top.size());
                for (size_t q = 0; q < top.size() && q < 8; ++q) std::printf(" %d:%zu", top[q].second, top[q].first);
                std::printf("\n");
            }
        }
        if (b.lodStep == 0) splitGrassBlades(b);   // on the worker -- see ChunkBuild::grassMesh
        {
            std::lock_guard<std::mutex> lk(outMx_);
            (b.lodStep > 0 ? doneFar_ : done_).push_back(std::move(b));
        }
        {
            std::lock_guard<std::mutex> lk(inMx_);
            --busy_;
            if (job.lodStep > 0) --busyFar_;
        }
    }
}

void ChunkMesher::keepFarDecor(ChunkBuild *b) const {
    std::vector<Placement> &decor = b->decor;
    b->farSlot.clear();
    size_t w = 0;
    for (size_t r = 0; r < decor.size(); ++r) {
        const Placement &p = decor[r];
        // ONE CHAPARRAL IN FOUR. Measured 2026-09-27: the far ring carried
        // 26,700 decor instances, most of them Sierra shrubs, and that
        // tripled the top-level rebuild (2.1 -> 6.5 ms) the walk pays on
        // every adopt. A thicket is a patch of colour at 500 m, and the
        // ground under it is already painted from the photograph. Chosen
        // by the placement's own hash, so the same quarter every time.
        const bool shrubKept = p.kind == 9 && ((p.cell >> 7) & 3u) == 0u;
        // THE ARCTIC'S WINTER SHRUBS, EVERY ONE, AS FAR AS THE GROUND IS
        // DRAWN (user 2026-09-29: "make the shrub load with the terrain.
        // make it infinite distance"). They are the only thing standing on
        // that snow, so a ring without them read as bare ground popping
        // into scrub at 384 m. At a quarter of the measured crowns (see
        // arcticShrubPlant) it is a few thousand instances.
        const bool arcticKept = p.kind == 8 && arcticShrubCount > 0 && p.index >= arcticShrubBase &&
                                p.index < arcticShrubBase + arcticShrubCount;
        const bool keep = p.kind == 0 || p.kind == 7 || shrubKept || arcticKept ||
                          (p.kind == 1 && p.index % kRockSetSize < kRockBigMidEnd);
        if (!keep) continue;
        decor[w++] = p;
        b->farSlot.push_back(int(r));
    }
    decor.resize(w);
}

void ChunkMesher::scatter(ChunkBuild *b) {
    if (terrain_.flatWorld) return;  // the blank world plants nothing -- see VoxelTerrain::flatWorld
    const int I0 = b->cx * CHUNK_VOX, J0 = b->cz * CHUNK_VOX;
    // THE BAND'S WATERLINE, ONCE PER CHUNK. These gates keep trees, rocks
    // and flowers out of the shallows, and the line they measure against is
    // now per band -- the birch wood has none, so its gate must not reject
    // anything. Asked at the chunk's CENTRE column rather than per scatter
    // cell: a chunk is 25.6 m and the band seam is far wider than that, so
    // the only columns this can answer differently from a per-cell query
    // are within one chunk of a seam that has no water on one side of it
    // anyway. kNoWaterVox makes every gate below fall through.
    const int wl = terrain_.waterVoxAt(terrain_.wx(b->cx * CHUNK_VOX + CHUNK_VOX / 2),
                                               terrain_.wx(b->cz * CHUNK_VOX + CHUNK_VOX / 2));
    // The scatter grids are coarse -- 2.4 m for trees, 0.9 for flowers --
    // so a memo hits far less often here than in the mesher. It still hits:
    // the height field's slowest octave is eighty metres across, and these
    // rows walk a chunk twenty-five metres wide.
    TerrainMemo memo;

    struct Placed { float x, z, r; };
    std::vector<Placed> placed;

    // ---- trees ---------------------------------------------------------
    // THE LIDAR'S TREES, WHEN THERE ARE ANY -- see VoxelTerrain::LidarTree.
    // Every one is a tree the laser found, so none of the lattice's
    // inventing applies: no stand table, no spacing, no species roll and
    // no slope limit (Alpine spruce stands on ground the invented wood
    // refuses). What is kept is what a model needs to stand right: the
    // water gates, the flush sink, the pinecones. The model is the pine
    // nearest the measured height; below 4 m it is a shrub and skipped.
    if (!pineFoot.empty() && terrain_.lidarCoversChunk(b->cx, b->cz)) {
        // the bare pines only: the snowy copies come from snowSwap below
        const int pineEnd = snowCount_ > 0 ? snowBase_ : birchBase > 0 ? birchBase : int(pineFoot.size());
        if (const std::vector<uint32_t> *list = terrain_.lidarTreesIn(b->cx, b->cz))
            for (const uint32_t t : *list) {
                const VoxelTerrain::LidarTree &lt = terrain_.lidarTree(t);
                if (lt.h < lidarMinH(lt.x, lt.z)) continue;
                if (!lidarTreeStands(t, lt.x, lt.z)) continue;
                const int ci = int(floorf(lt.x / VOXEL_M));
                const int cj = int(floorf(lt.z / VOXEL_M));
                if (ci < I0 || ci >= I0 + CHUNK_VOX || cj < J0 || cj >= J0 + CHUNK_VOX) continue;
                const int h = terrain_.heightVox(ci, cj, memo);
                if (h <= wl + 8) continue;
                // THE SWAMP'S CROWNS STAND IN ITS WATER -- see swampTreeModel.
                const bool swampHere = swampTreeCount > 0 && inMeasuredSwamp(lt.x, lt.z);
                const bool wet = terrain_.mappedWater(lt.x, lt.z);
                if (wet && !swampHere) continue;
                const uint32_t cell = hashU32(t, 0x7A33u);
                if (swampHere) {
                    const int k = swampTreeModel(lt.x, lt.z, lt.h, wet, cell);
                    if (k < 0) continue;
                    const int yaw = treeYaw(cell);
                    const Footprint &f = pineFoot[size_t(k)];
                    int extraSink = 0;
                    const int bX = (yaw & 1) ? f.baseZ : f.baseX, bZ = (yaw & 1) ? f.baseX : f.baseZ;
                    if (bX > 0 && bZ > 0) {
                        const int base = decorSink(0, k, f.sy, seed, cell);
                        int oi = 0, oj = 0;
                        baseOffsetVox(f, yaw, &oi, &oj);
                        extraSink = maxi(0, groundDrop(ci, cj, h, bX, bZ, memo, oi, oj) - base);
                    }
                    placed.push_back({lt.x, lt.z, kTrunkKeepM});
                    b->decor.push_back({0, k, ci, cj, h, yaw, cell, 0, extraSink});
                    continue;
                }
                // THE ARCTIC'S MEASURED SHRUBS -- see arcticShrubPlant.
                if (terrain_.arcticMapAt(lt.x, lt.z) >= 0.5f) {
                    float keepR = 0.0f;
                    if (arcticShrubPlant(b, lt, ci, cj, h, cell, memo, &keepR)) placed.push_back({lt.x, lt.z, keepR});
                    continue;
                }
                // THE DESERT'S MEASURED PLANTS -- see desertLidarPlant.
                if (inMeasuredDesert(lt.x, lt.z)) {
                    float keepR = 0.0f;
                    if (desertLidarPlant(b, lt, ci, cj, h, cell, memo, &keepR)) placed.push_back({lt.x, lt.z, keepR});
                    continue;
                }
                // THE ISLAND'S MEASURED CROWNS -- see tropicsModel.
                if (inTropics(lt.x, lt.z)) {
                    const int k = tropicsModel(lt.x, lt.z, lt.h, cell);
                    if (k < 0) continue;
                    const int yaw = treeYaw(cell);
                    const Footprint &f = pineFoot[size_t(k)];
                    int extraSink = 0;
                    const int bX = (yaw & 1) ? f.baseZ : f.baseX, bZ = (yaw & 1) ? f.baseX : f.baseZ;
                    if (bX > 0 && bZ > 0) {
                        const int base = decorSink(0, k, f.sy, seed, cell);
                        int oi = 0, oj = 0;
                        baseOffsetVox(f, yaw, &oi, &oj);
                        extraSink = maxi(0, groundDrop(ci, cj, h, bX, bZ, memo, oi, oj) - base);
                    }
                    placed.push_back({lt.x, lt.z, kTrunkKeepM});
                    b->decor.push_back({0, k, ci, cj, h, yaw, cell, 0, extraSink});
                    continue;
                }
                // THE SPECIES FROM THE ELEVATION, THEN THE HEIGHT. With
                // fifty slots nearest-height alone makes species an
                // accident of the slot table; the lidar says where and how
                // tall, not what. So the zone rolls the species -- see
                // lidarSpecies -- and that species' nearest height is
                // taken, unless it cannot reach this tree (a 45 m stem
                // rolled lodgepole, whose tallest slot is 33 m), when the
                // nearest of any species is.
                const bool bySpecies = pineEnd == pinegen::kPgPineCount;
                // the LIVE slots: a snag is chosen by snagFor below, never by height
                const int liveEnd = (bySpecies && snagCount_ > 0) ? snagBase_ : pineEnd;
                const int want = bySpecies ? lidarSpecies(h, standU(lt.x, lt.z, cell, 0x5BEC1u), lt.x, lt.z) : -1;   // see standU
                // THE JITTER IS 30%, NOT 5% (user 2026-09-27: harder-to-spot
                // repeats). At 5% the nearest slot always won, so every tree
                // of a height in a species was the same model; at 30% two
                // slots within a few metres trade places tree by tree,
                // while one that is far off in height still never wins.
                // THE WIND-FLAGGED AND ONE-SIDED FORMS ONLY WHERE THE WIND
                // IS (user 2026-09-27: "some pine trees look cut in
                // half"). Eight of the fifty live slots carry their limbs on
                // one side (kPgFlag, kPgOneSide) -- real on an exposed ridge
                // or at treeline, but picked by height they stood anywhere,
                // ~16% of the wood, and in a sheltered stand a flagged tree
                // reads as half a tree. Above 2,550 m (the subalpine band of
                // this window) they stay; below it the others are drawn.
                const bool exposed =
                    !terrain_.usingDem() || terrain_.dem().worldToAsl(float(h) * VOXEL_M) >= 2550.0f;
                auto nearest = [&](int kind) {
                    int kk = -1;
                    float bd = 1e30f;
                    for (int m = 0; m < liveEnd; ++m) {
                        if (kind >= 0 && pinegen::kPgSlots[size_t(m)].kind != kind) continue;
                        // ...and THE PRONGS (user 2026-09-27: "some of the pine
                        // trees now have prongs coming out the top of them"): a
                        // dead spike top, a candelabra of new leaders, a broken
                        // top's bush of new tips -- lightning and snow-break,
                        // which is the exposed ridge again. Forks stay.
                        if (bySpecies && pineProngs(m)) continue;
                        if (!exposed && bySpecies &&
                            (pinegen::kPgSlotSpecs[size_t(m)].tr & (pinegen::kPgFlag | pinegen::kPgOneSide)))
                            continue;
                        const float d = fabsf(measuredH(m) - lt.h) *
                                        (1.0f + 0.3f * hashUnit(seed + 0x3E1u + uint32_t(m), cell));
                        if (d < bd) { bd = d; kk = m; }
                    }
                    return std::pair<int, float>(kk, bd);
                };
                auto [k, bestD] = nearest(want);
                if (k < 0 || bestD > maxf(2.5f, 0.2f * lt.h)) k = nearest(-1).first;
                if (k < 0) continue;
                k = snagFor(k, lt.h, h, cell);   // some of the measured stems are dead
                // NO ASPENS IN THE PINE FOREST (user 2026-09-28: "take birch
                // trees out of the pine forest. there wasnt alot, but take
                // the few of them that are there out"). LANDFIRE's aspen and
                // riparian cells used to hand their `broadleaf` share of the
                // measured trees the nearest aspen -- which is the birch
                // wood's own model set, so it read as a birch among the
                // pines. Every measured tree here keeps the pine it rolled.
                // IN THE OAK WOOD IT IS THE OAK WOOD'S TREE -- LANDFIRE says
                // which (see oakWoodModel); the pine the zone rolled above
                // is only kept where the map says conifer.
                if (inOakWood(lt.x, lt.z)) {
                    const int ko = oakWoodModel(lt.x, lt.z, lt.h, cell, liveEnd, 2.0f * lt.r);
                    if (ko >= 0) k = ko;
                }
                // ON THE BIRCH SIDE OF THE LINE IT IS A BIRCH. The scan's
                // extent is a rectangle and the birch region's edge wanders,
                // so a measured tree can stand in the birch wood; it keeps
                // its place and height and takes the nearest birch model --
                // the same hard line the invented scatter draws.
                if (terrain_.hasBirchMap() && oakBase > birchBase &&
                    terrain_.birchMix(lt.x, lt.z) >= 0.5f) {
                    // A MATURE STAND (user 2026-09-27: "go ahead and mature
                    // the birch stand"). The Boundary Waters scan is regrowth
                    // since the 1999 blowdown and the 2006-2011 fires (median
                    // 12.5 m) and was flown leaf-off and sparse, which reads a
                    // crown low; x kMatureBirch puts the median at ~18 m, a
                    // mature paper birch / aspen stand, every tree still on
                    // its measured spot and in its measured rank.
                    const int kb = birchNearest(lt.x, lt.z, lt.h * kMatureBirch, cell);
                    float bd = kb >= 0 ? -1.0f : 1e30f;
                    if (kb >= 0) k = kb;
                    for (int m = birchBase; m < oakBase && bd >= 0.0f; ++m) {
                        const float d = fabsf(measuredH(m) - lt.h) *
                                        (1.0f + 0.05f * hashUnit(seed + 0x3E1u + uint32_t(m), cell));
                        if (d < bd) { bd = d; k = m; }
                    }
                }
                k = snowSwap(k, lt.x, lt.z);
                const int yaw = treeYaw(cell);
                const Footprint &f = pineFoot[size_t(k)];
                int extraSink = 0;
                {
                    const int bX = (yaw & 1) ? f.baseZ : f.baseX;
                    const int bZ = (yaw & 1) ? f.baseX : f.baseZ;
                    if (bX > 0 && bZ > 0) {
                        const int base = decorSink(0, k, f.sy, seed, cell);
                        int oi = 0, oj = 0;
                        baseOffsetVox(f, yaw, &oi, &oj);
                        const int drop = groundDrop(ci, cj, h, bX, bZ, memo, oi, oj);
                        extraSink = maxi(0, drop - base);
                    }
                }
                placed.push_back({lt.x, lt.z, kTrunkKeepM});
                b->decor.push_back({0, k, ci, cj, h, yaw, cell, 0, extraSink});
                hangPinecones(b, k, ci, cj, h, yaw, cell, extraSink);
                hangHive(b, k, ci, cj, h, yaw, cell, extraSink);
                hangFruit(b, k, ci, cj, h, yaw, cell, extraSink);
            }
    } else if (!pineFoot.empty()) {
        // Whichever wood this is, the SHAPE of the scatter is identical --
        // same jitter, same stand-density gate, same spacing rejection.
        // Only the grid pitch and how much of it fills changes.
        // THE GRID IS THE COARSER OF THE TWO, WORLD-WIDE. A scatter grid
        // has to be one lattice or trees would be generated twice over near
        // a seam -- once on each pitch -- and neither pass would know about
        // the other's spacing rejections. So the birch's 4.4 m is the grid
        // and each band fills its own share of it -- the birch 0.84, the
        // pine 0.3210 -- which is what lets one lattice serve both.
        const bool anyBirch = birchBase < int(pineFoot.size());
        const float tStride = anyBirch ? birchStride : treeStride;
        const int steps = int(CHUNK_M / tStride);
        // PASS 0 IS THE WOOD AS IT WAS. Every later pass is birch-only,
        // and runs after it so that nothing it adds can displace a tree
        // that was already there -- the spacing test rejects the newcomer,
        // never the incumbent. See birchPasses.
        const int passes = anyBirch ? 1 + int(ceilf(birchExtra)) : 1;
        for (int pass = 0; pass < passes; ++pass)
            for (int j = 0; j <= steps; ++j) {
                for (int i = 0; i <= steps; ++i) {
                    const float bx = float(I0) * VOXEL_M + float(i) * tStride;
                    const float bz = float(J0) * VOXEL_M + float(j) * tStride;
                    const uint32_t cellBase = hashU32(uint32_t(int(bx * 16.0f)),
                                                      uint32_t(int(bz * 16.0f)) ^ 0x9E37u);
                    const uint32_t cell =
                        pass ? hashU32(cellBase, kBirchPassSalt + uint32_t(pass)) : cellBase;
                    // The fraction, spent on the LAST pass only: the whole
                    // passes under it offer a candidate in every cell, and
                    // this one offers it in that share of them. Tested here,
                    // before the jitter, because it is the cheapest of the
                    // three rejections a later pass can fail.
                    if (pass != 0) {
                        const float want = birchExtra - float(pass - 1);
                        if (want < 1.0f && hashUnit(seed + 0x71u, cell) >= want)
                            continue;
                    }

                    const float x = bx + (hashUnit(seed + 11u, cell) - 0.5f) * tStride * 1.8f;
                    const float z = bz + (hashUnit(seed + 12u, cell) - 0.5f) * tStride * 1.8f;

                    // The birch-only test, cheap half. birchMix is a pure
                    // function of x with no noise and no memo behind it,
                    // so a pine band leaves here rather than paying for
                    // the height and slope lookups below.
                    if (pass != 0 && terrain_.birchMix(x, z) <= 0.0f) continue;

                    const int ci = int(floorf(x / VOXEL_M));
                    const int cj = int(floorf(z / VOXEL_M));
                    if (ci < I0 || ci >= I0 + CHUNK_VOX || cj < J0 || cj >= J0 + CHUNK_VOX)
                        continue;  // it belongs to a neighbour

                    const int h = terrain_.heightVox(ci, cj, memo);
                    if (h <= wl + 8) continue;
                    // -- AND THE LAKES THE PHOTOGRAPH FOUND ------------
                    //
                    // (user 2026-09-18, looking down on a lake: "the water
                    // is missing ... looks like the terrain under the water
                    // is missing".)
                    //
                    // `wl` is the per-BAND procedural line, and on a DEM
                    // world waterVoxAt returns kNoWaterVox -- so `h <= wl +
                    // 8` falls through and there is NO WATER GATE AT ALL.
                    // Trees, rocks and flowers were being scattered across
                    // every mapped lake in the window, standing on the bed
                    // with five metres of water over them, which from above
                    // reads as a dark speckled pit where the lake should be.
                    //
                    // It was always wrong and it used to be nearly
                    // invisible: the imagery only had a lake where it
                    // happened to classify one. The DEM water pass in
                    // naip2cov.py then added 136,367 samples of lake to this
                    // window, and what had been a few boulders became the
                    // report.
                    //
                    // mappedWater is the SAME DOOR heightM carves the bed
                    // through and lakeLineAt puts the surface back through,
                    // so a site this rejects is exactly a site that is under
                    // water. It costs one bilinear read on dry land, which
                    // is where all but 1.6% of these calls land.
                    if (terrain_.mappedWater(x, z)) continue;

                    const int slope = maxi(absi(terrain_.heightVox(ci + 1, cj, memo) -
                                                terrain_.heightVox(ci - 1, cj, memo)),
                                           absi(terrain_.heightVox(ci, cj + 1, memo) -
                                                terrain_.heightVox(ci, cj - 1, memo)));
                    if (slope >= VoxelTerrain::kTreeSlope) continue;
                    if (terrain_.treeRejectedByAltitude(ci, cj, terrain_.heightVox(ci, cj, memo))) continue;
                    if (!terrain_.coverAllowsTree(terrain_.wx(ci), terrain_.wx(cj))) continue;

                    // WHICH WOOD IS THIS COLUMN IN. Asked at the tree's own
                    // jittered position rather than at the cell base, so a tree
                    // that jitters across the seam is the species of where it
                    // actually stands.
                    // -- ONE ROLL, THREE OUTCOMES --------------------
                    //
                    // A CATEGORICAL DRAW off the band weights, which is what
                    // the two-wood test already was: `bmix > r` reads as
                    // "birch if r falls in the birch's share of [0,1)". Three
                    // shares generalise that by laying them end to end.
                    //
                    // THE BIRCH KEEPS THE BOTTOM OF THE RANGE, and that is
                    // not arbitrary -- it is what makes this change invisible
                    // to every world that already existed. Order the
                    // cumulative pine-first and each cell draws a DIFFERENT
                    // species than it used to for the same seed, which would
                    // silently re-roll every tree in both existing woods and
                    // move every reference render in the repository. With
                    // the oak weighing nothing this is the old line, value
                    // for value.
                    //
                    // ONE hash, not three: three independent rolls would not
                    // be a partition and the species would stop matching the
                    // band's own proportions.
                    //
                    // RENORMALISED OVER WHAT IS LOADED, because --pine and
                    // --birch and --oak each load one set and the other two
                    // weights then have nowhere to go. Without this a forced
                    // run plants nothing through most of the world.
                    // -- NOTHING GROWS IN THE SAND -------------------
                    //
                    // The three wood weights sum to 1 MINUS the desert's
                    // (see VoxelTerrain::desertWeight), so they carry the
                    // thinning for every density in the engine -- but NOT
                    // for this one, and the reason is three lines down: if
                    // the three sum to nothing this scatter still picks a
                    // species ("plant whatever there IS rather than leaving
                    // a bald strip") and then reads a CONSTANT density for
                    // it. Correct for a world pinned to one wood, and in
                    // the desert it would plant a pine forest on the dunes.
                    //
                    // So this is the one place the desert is named. It is
                    // also the shape v1 uses at every one of its thirteen
                    // scatters -- `if (desertM(wx, wz) > 0.5) return null`
                    // -- and the halfway point is its rule too, so the
                    // treeline thins across the rim rather than stopping on
                    // a line.
                    if (terrain_.desertMix(x, z) >= 0.5f) continue;
                    // ...and the ice, for the same reason: its weights sum
                    // to nothing too, and a forced species on the glacier
                    // is a pine wood standing on the Antarctic Peninsula.
                    if (terrain_.arcticMix(x, z) >= 0.5f) continue;
                    if (terrain_.arcticMapAt(x, z) >= 0.5f) continue;   // the MEASURED arctic (Lyngen): above the treeline, no pines in Norway
                    float wPine = 0.0f, wBirch = 0.0f, wOak = 0.0f;
                    terrain_.woodMix(x, z, &wPine, &wBirch, &wOak);
                    // NO PINES IN THE BIRCH WOOD AND NO BIRCHES IN THE PINE
                    // (user 2026-09-27: "can you take pine trees out of the
                    // birch forest and vice versa"). In a measured forest
                    // with a birch region the species is a HARD side of the
                    // ecotone line; the blend itself stays for the ground,
                    // water and grass (woodMix feeds the terrain too).
                    // collectTrees makes the same call -- keep them paired.
                    if (terrain_.hasBirchMap()) {
                        wBirch = (wBirch >= 0.5f * (wPine + wBirch)) ? 1.0f : 0.0f;
                        wPine = 1.0f - wBirch;
                    }
                    const bool haveP = birchBase > 0;
                    const bool haveB = oakBase > birchBase;
                    const bool haveO = int(pineFoot.size()) > oakBase;
                    if (!haveP) wPine = 0.0f;
                    if (!haveB) wBirch = 0.0f;
                    if (!haveO) wOak = 0.0f;
                    const float wSum = wPine + wBirch + wOak;
                    int species;   // 0 pine, 1 birch, 2 oak
                    if (wSum <= 1e-6f) {
                        // This band wants a wood nothing loaded. Plant
                        // whatever there IS rather than leaving a bald strip.
                        species = haveP ? 0 : haveB ? 1 : 2;
                    } else {
                        const float roll = hashUnit(seed + 0x2C1Du, cell) * wSum;
                        species = (roll < wBirch)          ? 1
                                  : (roll < wBirch + wOak) ? 2
                                                           : 0;
                    }
                    const bool isBirch = species == 1;
                    const bool isOak = species == 2;
                    // And the exact half. Inside the ninety-metre seam
                    // the species roll can still come up pine, and a pine
                    // planted by the birch's own sweep is a pine the wood
                    // did not ask for.
                    if (pass != 0 && !isBirch) continue;
                    const float tDensity = isBirch  ? birchDensity
                                           : isOak  ? oakDensity
                                                    : treeDensity;

                    // -- AND HOW FULL THE STAND TABLE WANTS THIS LATTICE --
                    //
                    // stemFill is this elevation's own demand as a multiple
                    // of what the pipeline delivers -- see
                    // VoxelTerrain::stemFill. It used to be a separate
                    // rejection further up (treeRejectedByDensity), which
                    // could only ever THIN. Folded into the acceptance it
                    // fills as well, which is what true scale needs: the
                    // stand table asks for 1,750 stems a hectare at 2,900 m
                    // and the old rule had no way to ask for more than the
                    // 146 this scatter happened to deliver.
                    //
                    // A PRODUCT OVER 1.0 SATURATES ON ITS OWN, because no
                    // hash in [0,1) is ever greater than it. No second
                    // clamp to keep in step with the first.
                    const float fill = terrain_.stemFill(x, z, terrain_.heightVox(ci, cj, memo));
                    const float dens = terrain_.standDensity(x, z, memo.stand);
                    if (hashUnit(seed + 13u, cell) > standGate(dens) * tDensity * fill)
                        continue;
                    // ...AND THEN THINNED, by a roll of its own -- see
                    // VoxelTerrain::standThin. After the product above,
                    // which saturates at true scale, so this removes the
                    // share it says. The rock twin (collectTrees) does not
                    // replay it: skipping a rejection there only reserves
                    // room for a tree that is not there, never the reverse.
                    if (terrain_.standThin < 1.0f && hashUnit(seed + 0x7417u, cell) >= terrain_.standThin)
                        continue;

                    // The model comes from that species' own range.
                    const int lo = isBirch ? birchBase : isOak ? oakBase : 0;
                    const int hi = isBirch ? oakBase : isOak ? cherryBase : (snagCount_ > 0 ? snagBase_ : snowCount_ > 0 ? snowBase_ : birchBase);
                    const int span = maxi(1, hi - lo);
                    int k = (isBirch && birchClasses.ok()) ? birchModel(x, z, cell)   // groves; both passes
                                                 : lo + (int(hashUnit(seed + 15u, cell) * float(span)) % span);
                    // never a prong form -- see pineProngs (the scatter and its trunk replay alike)
                    if (!isBirch && !isOak && snagCount_ > 0)
                        for (int t = 0; t < span && pineProngs(k); ++t) k = lo + (k - lo + 1) % span;
                    if (!isBirch && !isOak) k = snowSwap(snagFor(k, measuredH(k), terrain_.heightVox(ci, cj, memo), cell), x, z);   // both passes
                    // ...AND IN THE CHERRY BAND IT IS THE SAME TREE IN
                    // BLOSSOM. See cherryBase: the roll above already chose
                    // WHICH oak, and this only changes which palette it is
                    // wearing, so the two woods are the same wood.
                    //
                    // -- ANY CHERRY AT ALL, NOT HALF OF ONE -------------
                    //
                    // (user 2026-09-21: "Im finding lone oak trees in
                    //  between the pine forest and cherry forest. remove
                    //  them from that area".)
                    //
                    // THIS TESTED `>= 0.5f` AND THAT IS WHERE THEY CAME
                    // FROM. `wOak` above is the THREE-WAY view, and that
                    // view folds the cherry into the oak -- woodWeights
                    // ends with `*oak += ch`. So through the pine|cherry
                    // seam the oak weight is entirely the CHERRY's, the
                    // species roll comes up "oak" in proportion to it,
                    // and then a half-threshold refused to dress it: a
                    // literal oak, standing alone in a seam that has no
                    // oak band anywhere near it.
                    //
                    // THE BANDS ARE WHY `> 0` IS EXACT RATHER THAN A
                    // TIGHTENING. The tiling is birch|oak|pine|cherry|
                    // desert and only ADJACENT bands mix, so the oak and
                    // the cherry -- one and three, with the pine between
                    // them -- can never both be non-zero at one x. A
                    // non-zero cherry weight therefore means the whole of
                    // the oak weight here IS the cherry, and every tree
                    // it plants is one. In the real oak band cherryMix is
                    // exactly zero and nothing changes.
                    if (isOak && cherryBase < int(pineFoot.size()) &&
                        terrain_.cherryMix(x, z) > 0.0f) {
                        k += cherryBase - oakBase;
                        // ...AND HALF OF THEM ARE THE PALE ONE. Its own
                        // hash, not a reuse of the species roll: that one
                        // picks WHICH of the three models and is already
                        // spoken for, so sharing it would tie shade to
                        // shape -- every cherry_2 pale, every cherry_1
                        // dark, in a wood of three trees. A separate salt
                        // over the same cell is an independent coin, so
                        // the two halves interleave.
                        // THE FIELD THE GROUND READS TOO -- see
                        // VoxelTerrain::cherryPale. This was a coin tossed
                        // on the tree's own cell, which nothing outside
                        // this function could reproduce; the petals under
                        // the tree have to agree with it, so the answer
                        // moved somewhere both can ask.
                        if (cherryLightBase > cherryBase &&
                            cherryLightBase < int(pineFoot.size()) &&
                            VoxelTerrain::cherryPale(x, z))
                            k += cherryLightBase - cherryBase;
                    }
                    // THE ISLAND'S, where nothing was measured: the same rule as a measured crown
                    if (inTropics(x, z)) {
                        if (!beachTreeKeeps(terrain_, seed, x, z, cell)) continue;   // the sand stays open
                        const int ki = tropicsModel(x, z, tropicsInventedH(cell), cell);
                        if (ki < 0) continue;
                        k = ki;
                    }
                    const int yaw = treeYaw(cell);
                    const Footprint &f = pineFoot[size_t(k)];
                    const float footX = float((yaw & 1) ? f.sz : f.sx) * VOXEL_M;
                    const float footZ = float((yaw & 1) ? f.sx : f.sz) * VOXEL_M;
                    // -- A CLOSED STAND HAS INTERLOCKING CANOPIES -----
                    //
                    // The spacing was a share of the model's own FOOTPRINT,
                    // which is the canopy -- and a canopy is the wrong thing
                    // to hold apart in a thick wood. Real lodgepole at the
                    // 1,450 stems a hectare the stand table asks for at
                    // 2,900 m is trunks about 2.6 m apart with the crowns
                    // growing through one another; spacing by the crown caps
                    // the wood at a couple of hundred, and it did -- with the
                    // lattice offering 1,500 sites a hectare this test was
                    // throwing away nine of every ten.
                    //
                    // SO IT RELAXES WITH THE DEMAND. `fill` is precisely how
                    // closed the stand table says this ground should be, so
                    // it is the right thing to divide by: an open savanna at
                    // fill well under one keeps the full crown spacing and
                    // reads as parkland, and a closed stand at fill three or
                    // four falls to the floor and packs.
                    //
                    // THE FLOOR IS THE TRUNK, and it is not negotiable --
                    // two boles cannot stand in the same ground however
                    // thick the wood is.
                    const float canopy = 0.30f * maxf(footX, footZ);
                    const float keep = maxf(kTrunkKeepM, canopy / maxf(1.0f, fill));

                    bool clash = false;
                    for (const Placed &q : placed) {
                        const float dx = q.x - x, dz = q.z - z;
                        if (dx * dx + dz * dz < maxf(keep, q.r) * maxf(keep, q.r)) {
                            clash = true;
                            break;
                        }
                    }
                    if (clash) continue;

                    // SIT IT FLUSH. The slope test above is a gradient at the
                    // trunk and rejects the steep sites; this measures the
                    // ground under the whole base and sinks the trunk until
                    // nothing of it is standing clear. A pine passes the slope
                    // test on ground that still falls a few voxels across two
                    // metres of trunk, and that was enough to show daylight
                    // under the uphill side.
                    //
                    // The tree's own footprint, not the crown's: f.baseX/baseZ
                    // is where the model MEETS the ground -- a trunk -- and
                    // sinking a pine to clear the lowest ground under its
                    // twelve-metre canopy would put it underground.
                    int extraSink = 0;
                    {
                        const int bX = (yaw & 1) ? f.baseZ : f.baseX;
                        const int bZ = (yaw & 1) ? f.baseX : f.baseZ;
                        if (bX > 0 && bZ > 0) {
                            const int base = decorSink(0, k, f.sy, seed, cell);
                            int oi = 0, oj = 0;
                            baseOffsetVox(f, yaw, &oi, &oj);
                            const int drop = groundDrop(ci, cj, h, bX, bZ, memo, oi, oj);
                            extraSink = maxi(0, drop - base);
                        }
                    }

                    placed.push_back({x, z, keep});
                    b->decor.push_back({0, k, ci, cj, h, yaw, cell, 0, extraSink});
                    hangPinecones(b, k, ci, cj, h, yaw, cell, extraSink);
                    hangHive(b, k, ci, cj, h, yaw, cell, extraSink);
                    hangFruit(b, k, ci, cj, h, yaw, cell, extraSink);
                }
            }
    }

    // ---- rocks and flowers --------------------------------------------
    // Both are scattered on a finer grid than the trees and take whatever
    // ground is left; a rock may sit on rock or soil, a flower only on
    // grass.
    //
    // NOTHING SMALL STANDS INSIDE A TRUNK ANY MORE. The note that used to
    // sit here said flowers and mushrooms ignore the trees entirely "and
    // should: growing under a canopy is what they do" -- which is right
    // about the CANOPY and was being used to excuse the trunk. Those are
    // different objects and collectTrees only ever measured the second: a
    // box a third of a metre across at the foot of the tree, not the
    // twelve-metre crown over it. Growing under the branches is still
    // exactly what they do; there is simply no longer a mushroom inside
    // the wood of the tree.
    //
    // THREE THINGS WERE WRONG AND ALL THREE HAD TO GO, which is why the
    // first two fixes each left a residue:
    //
    //   1. The small passes never consulted the trees at all -- this
    //      block.
    //   2. collectTrees centred its disc on the model's BOUNDING BOX, and
    //      a birch model is centred on its crown: birch 7 and 10 carry
    //      their trunks 4.8 and 4.95 m off that centre, so the guard was
    //      five metres from the trunk.
    //   3. The disc INSCRIBED the trunk's square footprint, leaving the
    //      four corners open, and the test was asked at the jittered
    //      position rather than at the column the model is stamped on.
    //
    // MEASURED PER VOXEL, not per bounding box: every placed model's own
    // occupancy mask laid down where the scatter put it, against the
    // columns the trees' base slabs occupy, over the 625-chunk ring at
    // 400, 0. "Sharing a column with a trunk" is the strictest reading of
    // the complaint there is.
    //
    //                    birch wood              pine wood
    //     mushrooms   156/1414 -> 0/1194     156/1373 -> 0/1142
    //     flowers     276/22396 -> 0/21753   162/10681 -> 0/10276
    //     rocks        36/802  -> 4/787       12/779  -> 1/764
    //
    // Zero, and it costs 15% of the mushrooms, 3% of the flowers and 2% of
    // the stones -- every one of them a model that was standing in a tree.
    //
    // THE FOUR REMAINING ROCKS ARE THE SHAPE OF A ROCK, not a bug in the
    // spacing: a boulder asks with a CIRCLE of its mean half extent, which
    // is the honest shape for something lumpy and round, and a long
    // irregular stone can still put a corner into bark. Worst case 25
    // columns, a quarter of a square metre against a twelve-metre
    // boulder, and it reads as a stone leaning on a tree.
    //
    // ROCKS NO LONGER DO. The note that used to sit here said a boulder
    // half under a canopy is what a real wood looks like, and that was
    // right for a three-metre stone. At twelve to twenty-two metres a
    // boulder does not sit under the canopy, it stands where the tree is.
    // THE ROCKS ARE COLLECTED BEFORE ANYTHING SMALL IS SCATTERED, so the
    // flowers and mushrooms can be kept out of them. A mushroom growing out
    // of the middle of a boulder was the reported symptom; the cause is
    // that each kind was spaced only against ITSELF -- different salt,
    // different stride, no idea the other existed.
    //
    // Collected rather than tested against b->decor, because a boulder
    // three metres across can overhang a chunk boundary and the mushroom it
    // swallows may belong to the neighbour. See collectRocks.
    std::vector<Disc> rocks;
    collectRocks(b, &rocks);
    // THE ROCKS KEEP OUT OF THE PINES. Collected across the 3x3 chunk
    // neighbourhood on each neighbour's own lattice -- see collectTrees for
    // why they cannot be re-derived from this one's.
    std::vector<Disc> trees;
    collectTrees(b, &trees, memo);
    scatterSmall(b, 1, rockFoot, rockDensity, kRockStride, false, &trees);
    // ONE LIST FOR THE SMALL PASSES, because a mushroom has to clear both
    // and scatterSmall takes a single set to avoid. Concatenated rather
    // than passed as two, so the rejection stays the one loop it was: a
    // chunk's neighbourhood holds a couple of dozen stones and a hundred or
    // so trunks, and the scan runs only for a candidate every other test
    // has already accepted.
    std::vector<Disc> solid = rocks;
    solid.insert(solid.end(), trees.begin(), trees.end());
    // -- FANNED OUT BY HALF AGAIN (user 2026-09-07) --------------------
    //
    // 0.9 -> 1.35 m of grid. The stride is BOTH the spacing and the jitter
    // -- a candidate is placed at its cell and thrown up to half a stride
    // either way -- so widening it spreads the bed and loosens the lattice
    // in one move, which is what "fan them out" asks for. A jitter alone
    // would have made them noisier at the same spacing.
    //
    // It thins them too, and deliberately: area goes as the square, so a
    // flower bed is now a little over half as crowded. Raising the density
    // to hold the count would have put the spacing straight back.
    // v1's FLWCELL, 8 voxels -- see flowerStrideM. It used to be 1.35 m,
    // which is one candidate per 182 columns against v1's 64.
    scatterSmall(b, 2, flowerFoot, flowerDensity, flowerStrideM, true, &solid);
    scatterSmall(b, 3, mushroomFoot, mushroomDensity, 1.3f, true, &solid);
    // -- AND THE DESERT'S OWN TWO -----------------------------------
    //
    // grassOnly FALSE, which is the one argument that matters here: that
    // flag asks for a forest floor (soil, litter, the broadleaf green) and
    // the whole point of these is that they stand on SAND. Everything else
    // is the flower scatter's -- a lattice, a stride, and the solids
    // already placed in this chunk to keep out of.
    //
    // The cactus stride is wider than the shrub's because a saguaro is a
    // metre across and a scrub bush is a third of that; two kinds on one
    // stride would put every cactus in a bush.
    scatterSmall(b, 7, cactusFoot, cactusDensity, 3.2f, false, &solid);
    scatterSmall(b, 8, shrubFoot, shrubDensity, 1.8f, false, &solid);
    // THE SIERRA'S CHAPARRAL -- off (empty) unless the world asked for it.
    // Not spaced against itself: a thicket's shrubs do grow into each
    // other. Kept out of the rocks and the trunks like everything small.
    scatterSmall(b, 9, chaparralFoot, chaparralDensity, kChaparralStride, false, &solid);
    // -- WINDFALL APPLES ON THE OAK WOOD'S FLOOR ----------------------
    //
    // (user 2026-09-30: "put apples in the oak forest. make them somewhat
    //  rare. let the apple be able to be picked up and eaten. put the
    //  apples on the ground, not in the trees.")
    //
    // The orchard's own apple model (kind 6, index 0), so picking and
    // eating are the crop's: takeFruitAlong finds any kind-6 placement,
    // wherever it lies, and the kit slot it becomes is food. ON THE
    // GROUND: no yOff, sunk a voxel like any small thing. Not grassOnly
    // -- the floor under the oaks is litter, not blades. Somewhat rare:
    // one 3 m cell in about 67 (kAppleGroundDensity), about one apple per
    // 600 m2 of oak floor, kept off trunks and stones.
    if (!fruitFoot.empty())
        scatterSmall(b, 6, fruitFoot, kAppleGroundDensity, kAppleGroundStride, false, &solid);
    scatterPads(b);
}

void ChunkMesher::scatterPads(ChunkBuild *b) {
    if (padCount_ <= 0 || terrain_.flatWorld) return;
    constexpr float kStep = 1.6f;
    const int I0 = b->cx * CHUNK_VOX, J0 = b->cz * CHUNK_VOX;
    const int n = int(CHUNK_M / kStep);
    TerrainMemo memo;
    FbmMemo fm;
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            const float bx = float(I0) * VOXEL_M + (float(i) + 0.5f) * kStep;
            const float bz = float(J0) * VOXEL_M + (float(j) + 0.5f) * kStep;
            const uint32_t cell = hashU32(uint32_t(int(bx * 16.0f)) ^ 0x11E0u, uint32_t(int(bz * 16.0f)));
            const float x = bx + (hashUnit(seed + 0x11E1u, cell) - 0.5f) * kStep * 0.8f;
            const float z = bz + (hashUnit(seed + 0x11E2u, cell) - 0.5f) * kStep * 0.8f;
            const int ci = int(floorf(x / VOXEL_M)), cj = int(floorf(z / VOXEL_M));
            if (ci < I0 || ci >= I0 + CHUNK_VOX || cj < J0 || cj >= J0 + CHUNK_VOX) continue;
            // a colony here at all? (cheapest first)
            const float col = fbm(fm, x * 0.04f + 7.3f, z * 0.04f - 19.1f, 2);
            if (col < 0.52f) continue;
            // HALF AS MANY (user 2026-09-27: "theres way to many lilly pads
            // here: reduce them in half") -- the same colonies, half the fill.
            if (hashUnit(seed + 0x11E3u, cell) > 0.5f * (0.35f + 1.6f * (col - 0.52f))) continue;
            // no lily pads on the winter arctic's lakes
            if (terrain_.arcticMapAt(x, z) >= 0.5f) continue;
            const int line = terrain_.lakeLineAt(terrain_.wx(ci), terrain_.wx(cj), memo);
            if (line == VoxelTerrain::kNoWaterVox) continue;
            const int h = terrain_.heightVox(ci, cj, memo);
            if (!terrain_.wetColumn(ci, cj, h, line, memo)) continue;
            const int depth = line - h;
            if (depth < 2 || depth > 20) continue;
            if (terrain_.usingCover() && terrain_.cover().shoreDistance(x, z) > 35.0f) continue;
            const int k = padBase_ + int(hashUnit(seed + 0x11E4u, cell) * float(padCount_)) % padCount_;
            const int yaw = int(hashUnit(seed + 0x11E5u, cell) * 4.0f) & 3;
            b->decor.push_back({9, k, ci, cj, line, yaw, cell, /*yOff=*/1, 0});
        }
}

auto ChunkMesher::colonyAt(float x, float z, int speciesCount, FbmMemo &wobMemo) const -> Colony {
    Colony best;
    if (speciesCount <= 0) return best;

    // ---- THE PATCH PICKS A COLOUR, IT DOES NOT PICK A PLACE -----------
    //
    // The whole ground is in a patch, which is v1's structure: what reads
    // as "grouped" is a drift of one colour into another, not a clump of
    // plants in bare ground.
    //
    // NEAREST SITE, NOT A FLOOR (user 2026-09-13: "dont mix different types
    // of flowers together. make sure to keep them seperate in their own
    // groups"). v1 uses `Math.floor(cx / FLWPATCH)`, which tiles the world
    // into axis-aligned SQUARES of one species. v1 gets away with it -- its
    // own note says "nothing draws the boundary, ~11 scattered plants do"
    // -- but a square grid puts four species round every lattice corner and
    // a straight seam between each pair, and at v2's larger patch that is
    // exactly what "mixed together" looks like: two colours a metre apart
    // along a ruled line, four of them meeting at a point.
    //
    // A jittered Voronoi has neither property. Every point belongs to
    // exactly ONE site, so a region is one species by construction; the
    // regions are irregular convex blobs rather than tiles; and two of them
    // meet along one wandering line instead of a cross.
    //
    // A 3x3 OF SITES IS ENOUGH, and it has to be: a site sits in the middle
    // half of its own cell, so the furthest a point can be from its own
    // site is under one cell and no site outside the ring can be nearer.
    //
    // The lobed-disc machinery below still runs when colonyCoverage is
    // turned down from 1; at 1 it cannot reject anything, so this is the
    // path every flower in the world takes.
    {
        const int gx = int(floorf(x / colonyCellM));
        const int gz = int(floorf(z / colonyCellM));
        float bestD = 1e30f;
        for (int dj = -1; dj <= 1; ++dj)
            for (int di = -1; di <= 1; ++di) {
                const uint32_t pc =
                    hashU32(uint32_t(gx + di) ^ 0x9E3779B9u, uint32_t(gz + dj));
                const float sx =
                    (float(gx + di) + 0.25f + 0.50f * hashUnit(seed + 62u, pc)) * colonyCellM;
                const float sz =
                    (float(gz + dj) + 0.25f + 0.50f * hashUnit(seed + 63u, pc)) * colonyCellM;
                const float dx = x - sx, dz = z - sz;
                const float d2 = dx * dx + dz * dz;
                if (d2 >= bestD) continue;
                bestD = d2;
                // BARREN OR NOT, decided by the SITE and not by the point,
                // so a dead region is dead all the way to its own
                // boundaries rather than fading out. See colonyCoverage.
                best.w = (hashUnit(seed + 61u, pc) < colonyCoverage) ? 1.0f : 0.0f;
                best.species =
                    int(hashUnit(seed + 65u, pc) * float(speciesCount)) % speciesCount;
            }
        return best;
    }

    const int gi = int(floorf(x / colonyCellM));
    const int gj = int(floorf(z / colonyCellM));

    // The radius is modulated by a ~five-metre noise, sampled at the QUERY
    // point rather than the site, so the outline is lobed and irregular
    // instead of a disc -- a circle of flowers is as obviously authored as
    // no flowers at all.
    const float wob = 0.70f + 0.60f * fbm(wobMemo, x * 0.19f + 133.7f, z * 0.19f + 91.4f, 2);

    for (int dj = -1; dj <= 1; ++dj) {
        for (int di = -1; di <= 1; ++di) {
            const uint32_t c = hashU32(uint32_t(gi + di) ^ 0x9E3779B9u, uint32_t(gj + dj));
            // Most of the ground has no colony on it at all. Without this
            // the patches tile and the wood is uniformly flowered again,
            // just in lumps.
            if (hashUnit(seed + 61u, c) > colonyCoverage) continue;

            const float sx = (float(gi + di) + 0.25f + 0.50f * hashUnit(seed + 62u, c)) *
                             colonyCellM;
            const float sz = (float(gj + dj) + 0.25f + 0.50f * hashUnit(seed + 63u, c)) *
                             colonyCellM;
            const float rad = (3.0f + 4.0f * hashUnit(seed + 64u, c)) * wob;
            const float dx = x - sx, dz = z - sz;
            const float d = sqrtf(dx * dx + dz * dz);
            if (d >= rad) continue;

            // Full density through the middle, fading over the outer third
            // so a patch thins out at its edge the way a spreading plant
            // does.
            const float w = sstep(saturate((rad - d) / (0.34f * rad)));
            if (w <= best.w) continue;
            best.w = w;
            best.species = int(hashUnit(seed + 65u, c) * float(speciesCount)) % speciesCount;
        }
    }
    return best;
}

void ChunkMesher::collectTrees(ChunkBuild *b, std::vector<Disc> *out, TerrainMemo &memo) const {
    // THE SAME GRID THE TREE PASS USED, biome and all. If these two ever
    // disagree the rocks avoid trees that are not there and stand in ones
    // that are -- which is exactly the bug this function exists to fix,
    // reintroduced silently in the other wood.
    const bool anyBirch = birchBase < int(pineFoot.size());
    const float tStride = anyBirch ? birchStride : treeStride;
    if (pineFoot.empty()) return;
    // THE LIDAR'S TREES, when the scatter planted those instead -- the
    // same list and the same 4 m floor, each trunk a 1 m box (every pine
    // base fits inside one, so this can only over-reserve).
    //
    // PER NEIGHBOUR, because the scan may cover only part of the world
    // (see VoxelTerrain::lidarCoversChunk): a covered neighbour reserves
    // its measured trunks, an uncovered one replays the invented lattice
    // below -- exactly the split scatter() made when it planted them.
    bool allCovered = terrain_.hasLidarTrees();
    if (terrain_.hasLidarTrees()) {
        for (int nz = -1; nz <= 1; ++nz)
            for (int nx = -1; nx <= 1; ++nx) {
                if (!terrain_.lidarCoversChunk(b->cx + nx, b->cz + nz)) {
                    allCovered = false;
                    continue;
                }
                if (const std::vector<uint32_t> *list = terrain_.lidarTreesIn(b->cx + nx, b->cz + nz))
                    for (const uint32_t t : *list) {
                        const VoxelTerrain::LidarTree &lt = terrain_.lidarTree(t);
                        if (lt.h >= lidarMinH(lt.x, lt.z) && lidarTreeStands(t, lt.x, lt.z))
                            out->push_back({lt.x, lt.z, 0.0f, 0.5f, 0.5f});
                    }
            }
    }
    if (allCovered) return;
    // The band's waterline, as in scatter() -- see the note there.
    const int wl = terrain_.waterVoxAt(terrain_.wx(b->cx * CHUNK_VOX + CHUNK_VOX / 2),
                                               terrain_.wx(b->cz * CHUNK_VOX + CHUNK_VOX / 2));
    const int steps = int(CHUNK_M / tStride);
    const int passes = anyBirch ? 1 + int(ceilf(birchExtra)) : 1;
    for (int nz = -1; nz <= 1; ++nz)
        for (int nx = -1; nx <= 1; ++nx) {
            if (terrain_.lidarCoversChunk(b->cx + nx, b->cz + nz)) continue;   // reserved above
            const int I0 = (b->cx + nx) * CHUNK_VOX, J0 = (b->cz + nz) * CHUNK_VOX;
            // THE SECOND BIRCH SWEEP TOO. If this walk and the placing
            // one ever disagree about how many candidates a cell offers,
            // the rocks avoid birches that are not there and grow through
            // the ones that are.
            for (int pass = 0; pass < passes; ++pass)
                for (int j = 0; j <= steps; ++j)
                    for (int i = 0; i <= steps; ++i) {
                        const float bx = float(I0) * VOXEL_M + float(i) * tStride;
                        const float bz = float(J0) * VOXEL_M + float(j) * tStride;
                        const uint32_t cellBase = hashU32(uint32_t(int(bx * 16.0f)),
                                                          uint32_t(int(bz * 16.0f)) ^ 0x9E37u);
                        const uint32_t cell =
                            pass ? hashU32(cellBase, kBirchPassSalt + uint32_t(pass)) : cellBase;
                        if (pass != 0) {
                            const float want = birchExtra - float(pass - 1);
                            if (want < 1.0f && hashUnit(seed + 0x71u, cell) >= want)
                                continue;
                        }
                        const float x =
                            bx + (hashUnit(seed + 11u, cell) - 0.5f) * tStride * 1.8f;
                        const float z =
                            bz + (hashUnit(seed + 12u, cell) - 0.5f) * tStride * 1.8f;
                        if (pass != 0 && terrain_.birchMix(x, z) <= 0.0f) continue;
                        const int ci = int(floorf(x / VOXEL_M));
                        const int cj = int(floorf(z / VOXEL_M));
                        // A tree belongs to the chunk holding its own column --
                        // the same test the placing pass makes, so a tree is
                        // counted once and by the chunk that will actually
                        // place it.
                        if (ci < I0 || ci >= I0 + CHUNK_VOX || cj < J0 || cj >= J0 + CHUNK_VOX)
                            continue;
                        const int h = terrain_.heightVox(ci, cj, memo);
                        // The band line, then the mapped lakes -- see the
                        // note in the first sweep.
                        if (h <= wl + 8) continue;
                        if (terrain_.mappedWater(x, z)) continue;
                        const int slope = maxi(absi(terrain_.heightVox(ci + 1, cj, memo) -
                                                    terrain_.heightVox(ci - 1, cj, memo)),
                                               absi(terrain_.heightVox(ci, cj + 1, memo) -
                                                    terrain_.heightVox(ci, cj - 1, memo)));
                        if (slope >= VoxelTerrain::kTreeSlope) continue;
                        if (terrain_.treeRejectedByAltitude(ci, cj, terrain_.heightVox(ci, cj, memo))) continue;
                        if (!terrain_.coverAllowsTree(terrain_.wx(ci), terrain_.wx(cj))) continue;
                        // THE SAME CATEGORICAL DRAW scatter() MAKES, line
                        // for line. The note at the top of this function is
                        // the reason it is copied rather than approximated:
                        // if these two disagree the rocks avoid trees that
                        // are not there and stand in ones that are, and the
                        // oak is the widest thing in the world to stand a
                        // boulder inside of.
                        // THE SAME GATE scatter's twin makes -- see the
                        // note there. collectTrees mirrors that function
                        // deliberately, to keep rocks out of trunks, and a
                        // trunk it believes in that the scatter never
                        // planted is exactly the disagreement it exists to
                        // prevent.
                        if (terrain_.desertMix(x, z) >= 0.5f) continue;
                        if (terrain_.arcticMix(x, z) >= 0.5f) continue;
                        if (terrain_.arcticMapAt(x, z) >= 0.5f) continue;   // the MEASURED arctic (Lyngen): above the treeline, no pines in Norway
                        float wPine = 0.0f, wBirch = 0.0f, wOak = 0.0f;
                        terrain_.woodMix(x, z, &wPine, &wBirch, &wOak);
                        // The hard species line -- the scatter's own, above.
                        if (terrain_.hasBirchMap()) {
                            wBirch = (wBirch >= 0.5f * (wPine + wBirch)) ? 1.0f : 0.0f;
                            wPine = 1.0f - wBirch;
                        }
                        const bool haveP = birchBase > 0;
                        const bool haveB = oakBase > birchBase;
                        const bool haveO = int(pineFoot.size()) > oakBase;
                        if (!haveP) wPine = 0.0f;
                        if (!haveB) wBirch = 0.0f;
                        if (!haveO) wOak = 0.0f;
                        const float wSum = wPine + wBirch + wOak;
                        int species;   // 0 pine, 1 birch, 2 oak
                        if (wSum <= 1e-6f) {
                            species = haveP ? 0 : haveB ? 1 : 2;
                        } else {
                            const float roll = hashUnit(seed + 0x2C1Du, cell) * wSum;
                            species = (roll < wBirch)          ? 1
                                      : (roll < wBirch + wOak) ? 2
                                                               : 0;
                        }
                        const bool isBirch = species == 1;
                        const bool isOak = species == 2;
                        if (pass != 0 && !isBirch) continue;
                        const float tDensity = isBirch  ? birchDensity
                                               : isOak  ? oakDensity
                                                        : treeDensity;
                        // -- AND HOW FULL THE STAND TABLE WANTS THIS LATTICE --
                        //
                        // stemFill is this elevation's own demand as a multiple
                        // of what the pipeline delivers -- see
                        // VoxelTerrain::stemFill. It used to be a separate
                        // rejection further up (treeRejectedByDensity), which
                        // could only ever THIN. Folded into the acceptance it
                        // fills as well, which is what true scale needs: the
                        // stand table asks for 1,750 stems a hectare at 2,900 m
                        // and the old rule had no way to ask for more than the
                        // 146 this scatter happened to deliver.
                        //
                        // A PRODUCT OVER 1.0 SATURATES ON ITS OWN, because no
                        // hash in [0,1) is ever greater than it. No second
                        // clamp to keep in step with the first.
                        const float fill = terrain_.stemFill(x, z, terrain_.heightVox(ci, cj, memo));
                        const float dens = terrain_.standDensity(x, z, memo.stand);
                        if (hashUnit(seed + 13u, cell) > standGate(dens) * tDensity * fill)
                            continue;
                        const int lo = isBirch ? birchBase : isOak ? oakBase : 0;
                        const int hi = isBirch ? oakBase : isOak ? cherryBase : (snagCount_ > 0 ? snagBase_ : snowCount_ > 0 ? snowBase_ : birchBase);
                        const int span = maxi(1, hi - lo);
                        int k = (isBirch && birchClasses.ok()) ? birchModel(x, z, cell)   // groves; both passes
                                                 : lo + (int(hashUnit(seed + 15u, cell) * float(span)) % span);
                        // never a prong form -- see pineProngs (the scatter and its trunk replay alike)
                        if (!isBirch && !isOak && snagCount_ > 0)
                            for (int t = 0; t < span && pineProngs(k); ++t) k = lo + (k - lo + 1) % span;
                        if (!isBirch && !isOak) k = snowSwap(snagFor(k, measuredH(k), terrain_.heightVox(ci, cj, memo), cell), x, z);   // both passes
                        // THE SAME SHIFT collectTrees' twin makes. This
                        // function mirrors scatter deliberately -- its own
                        // note says letting the two disagree is the bug it
                        // exists to fix -- and a cherry that is a different
                        // MODEL from the oak the other pass placed would be
                        // exactly that disagreement, because the footprint
                        // is what keeps rocks out of trunks.
                        // `> 0`, NOT `>= 0.5` -- and it has to match the
                        // scatter's copy exactly, for the reason this
                        // whole function exists. The long note there says
                        // why any cherry weight at all claims the tree.
                        if (isOak && cherryBase < int(pineFoot.size()) &&
                            terrain_.cherryMix(x, z) > 0.0f) {
                            k += cherryBase - oakBase;
                            // THE SAME COIN scatter's twin flips -- see the
                            // note there. These two functions are mirrored
                            // on purpose and a model they disagree about is
                            // exactly the fault that mirroring prevents:
                            // the footprint is what keeps rocks out of
                            // trunks, so a light cherry here and a dark one
                            // there is a boulder inside a tree.
                            // THE SAME FIELD scatter's twin reads -- see
                            // VoxelTerrain::cherryPale.
                            if (cherryLightBase > cherryBase &&
                                cherryLightBase < int(pineFoot.size()) &&
                                VoxelTerrain::cherryPale(x, z))
                                k += cherryLightBase - cherryBase;
                        }
                        // THE ISLAND'S, where nothing was measured: the same rule as a measured crown
                        if (inTropics(x, z)) {
                            if (!beachTreeKeeps(terrain_, seed, x, z, cell)) continue;   // the sand stays open
                            const int ki = tropicsModel(x, z, tropicsInventedH(cell), cell);
                            if (ki < 0) continue;
                            k = ki;
                        }
                        const int yaw = treeYaw(cell);
                        const Footprint &f = pineFoot[size_t(k)];
                        // THE TRUNK, not the crown. baseX/baseZ is what meets
                        // the ground; measuring the canopy would push rocks a
                        // full twelve metres from every pine and empty the wood
                        // of them. A boulder under branches is still fine -- it
                        // is a boulder through a TRUNK that is not.
                        const int bxv = (yaw & 1) ? f.baseZ : f.baseX;
                        const int bzv = (yaw & 1) ? f.baseX : f.baseZ;
                        if (bxv <= 0 || bzv <= 0) continue;
                        // ON THE TRUNK, NOT ON THE BOUNDING BOX. This used
                        // to sit at the tree's own (x, z), which is where
                        // the MODEL is centred -- and a birch model is
                        // centred on its crown. Birch 7 and 10 carry their
                        // trunks 4.8 and 4.95 m off that centre, so a
                        // half-metre disc was landing five metres from the
                        // thing it was meant to be guarding: the trunk was
                        // wide open and an empty patch of ground beside it
                        // was fenced off instead. That is a mushroom
                        // growing out of a birch, which is what was
                        // reported, and it was a rock growing out of one
                        // just as often.
                        //
                        // The column, not the jittered position, because
                        // that is where makeInstance actually stamps the
                        // model -- and then the model-space offset turned
                        // by the placement's own quarter turn, which is the
                        // 2x2 of the kRot matrix that function uses.
                        float ox = (yaw & kYawMirror) ? -f.cx : f.cx, oz = f.cz;
                        switch (yaw & 3) {
                            case 1: { const float t = ox; ox = oz; oz = -t; break; }
                            case 2: { ox = -ox; oz = -oz; break; }
                            case 3: { const float t = ox; ox = -oz; oz = t; break; }
                            default: break;
                        }
                        // AS A BOX, not as a circle: see Disc. The base
                        // footprint is what the trunk occupies, and a
                        // circle drawn inside it leaves the corners open.
                        out->push_back({float(ci) * VOXEL_M + ox, float(cj) * VOXEL_M + oz,
                                        0.0f, float(bxv) * VOXEL_M * 0.5f,
                                        float(bzv) * VOXEL_M * 0.5f});
                    }
        }
}

int ChunkMesher::rockVariety(float bx, float bz, float x, float z, uint32_t c, int base,
                    int ordinary) const {
    // V2_ROCK_VARIETY=0 turns the shift off, so "did the variety rule break
    // this" is one run rather than a rebuild off an old commit. Both
    // callers read the same flag, so the pair cannot disagree because of
    // it -- which is the one way a debug switch here could cause the very
    // bug it is meant to rule out.
    static const bool on = [] {
        const char *e = std::getenv("V2_ROCK_VARIETY");
        return !(e && e[0] == '0');
    }();
    if (!on || ordinary <= 1) return base;
    const int apart = int(ceilf(kRockSameApartM / kRockStride)) + 1;
    for (int t = 0; t < ordinary; ++t) {
        const int want = (base + t) % ordinary;
        bool taken = false;
        for (int dj = -apart; dj <= apart && !taken; ++dj)
            for (int di = -apart; di <= apart; ++di) {
                if (!di && !dj) continue;
                const RockAt n = rockAtBase(bx + float(di) * kRockStride,
                                            bz + float(dj) * kRockStride, ordinary);
                if (!n.any || n.model != want) continue;
                const float nx = n.x - x, nz = n.z - z;
                if (nx * nx + nz * nz >= kRockSameApartM * kRockSameApartM) continue;
                if (n.prio > c || (n.prio == c && (n.x < x || (n.x == x && n.z < z)))) {
                    taken = true;
                    break;
                }
            }
        if (!taken) return want;
    }
    return base;
}

void ChunkMesher::collectRocks(ChunkBuild *b, std::vector<Disc> *out) const {
    if (rockFoot.empty() || rockDensity <= 0.0f) return;
    float maxRad = 0.0f;
    for (const Footprint &f : rockFoot)
        maxRad = maxf(maxRad, 0.25f * float(f.sx + f.sz) * VOXEL_M);

    const int I0 = b->cx * CHUNK_VOX, J0 = b->cz * CHUNK_VOX;
    const int steps = int(CHUNK_M / kRockStride);
    const int margin = int(ceilf(maxRad / kRockStride)) + 1;

    for (int j = -margin; j <= steps + margin; ++j)
        for (int i = -margin; i <= steps + margin; ++i) {
            const float bx = float(I0) * VOXEL_M + float(i) * kRockStride;
            const float bz = float(J0) * VOXEL_M + float(j) * kRockStride;
            const uint32_t c = hashU32(uint32_t(int(bx * 16.0f)) ^ kRockSalt,
                                       uint32_t(int(bz * 16.0f)));
            if (hashUnit(seed + 41u, c) >= rockDensity) continue;
            const float x = bx + (hashUnit(seed + 42u, c) - 0.5f) * kRockStride;
            const float z = bz + (hashUnit(seed + 43u, c) - 0.5f) * kRockStride;
            // THE ORDINARY SET, exactly as the scatter draws it -- see
            // rockOrdinary(). Rolling over the whole list here picked a
            // different stone from the one that will be PLACED, so the
            // disc reserved at this site was the wrong size.
            const int ord = rockOrdinary();
            const int base = int(hashUnit(seed + 44u, c) * float(ord)) % ord;
            // THE SAME SHIFT THE PLACING SITE APPLIES -- see rockVariety.
            const int k = rockOakShift(rockVariety(bx, bz, x, z, c, base, ord), x, z);
            const Footprint &f = rockFoot[size_t(k)];
            // -- THE WHOLE STONE, NOT A CIRCLE THROUGH ITS MIDDLE ------
            //
            // (user 2026-09-19: "I saw a cactus clip into a rock. it was
            //  spawned that way".)
            //
            // This pushed a disc of the MEAN half-extent and left hx/hz
            // zero, so Disc::reaches tested a circle. A boulder is not a
            // circle: one three metres long and one wide has a mean radius
            // of one, and everything from the middle of that stone out to
            // its ends was ground the scatter believed was free. A cactus
            // dropped there is inside the rock on the frame it is born.
            //
            // A SQUARE OF THE LONGER SIDE, which is deliberately more than
            // the stone needs. The model is YAWED at the placing site (see
            // the `yaw & 1` swap in scatterSmall) and this function does
            // not draw that roll, so an exact hx/hz pair would be exact
            // for one orientation in two. The square encloses the stone
            // whichever way it lands, and the cost is decor kept a little
            // further off a long rock's short side.
            const float hm = 0.5f * float(maxi(f.sx, f.sz)) * VOXEL_M;
            out->push_back({x, z, 0.0f, hm, hm});
        }
}

void ChunkMesher::hangPinecones(ChunkBuild *b, int pineIndex, int ci, int cj, int h, int yaw,
                       uint32_t cell, int treeExtraSink) {
    // A BIRCH DROPS NO CONES, and now that both species stand in one world
    // that is a question about THIS TREE rather than about the world. The
    // first version asked the world and hung fifty-five thousand pine cones
    // through the birch wood.
    if (pineIndex >= birchBase && birchBase < int(pineFoot.size())) return;
    if (pineconeFoot.empty() || pineconesPerTree <= 0) return;
    if (isSnag(pineIndex)) return;   // a dead tree bears no cones
    if (pineIndex < 0 || size_t(pineIndex) >= pinePerch.size()) return;
    const std::vector<Perch> &pp = pinePerch[size_t(pineIndex)];
    if (pp.empty()) return;

    const Footprint &pf = pineFoot[size_t(pineIndex)];
    const int treeSink = decorSink(0, pineIndex, pf.sy, seed, cell);

    for (int n = 0; n < pineconesPerTree; ++n) {
        const uint32_t r = hashU32(seed + 0x9E37u + uint32_t(n), cell);
        const Perch &q = pp[r % pp.size()];

        // Offset from the model centre, in voxels, then the same quarter
        // turn kRot applies to the tree itself.
        int rx = 0, rz = 0;
        perchOffset(q, pf, yaw, &rx, &rz);

        const int k = int(hashU32(seed + 0x5177u + uint32_t(n), cell) % pineconeFoot.size());
        const int cyaw = int(hashU32(seed + 0x2B3Du + uint32_t(n), cell) & 3u);
        // h is still the TREE's ground height and treeSink its sink, so the
        // cone's world height comes out as the tree's base plus the perch.
        // THE PERCH IS WHERE THE CONE'S TOP GOES, and makeInstance places
        // a model by its BASE, so the base is one model-height lower. The
        // -1 is because a cone `sy` voxels tall occupying rows
        // [base .. base + sy - 1] has its top row at base + sy - 1.
        const int coneTop = int(q.y);
        const int coneBase = coneTop - (pineconeFoot[size_t(k)].sy - 1);
        if (coneBase < 0) continue;
        b->decor.push_back({4, k, ci + rx, cj + rz, h, cyaw, cell, coneBase - treeSink,
                            treeExtraSink});
    }
}

void ChunkMesher::hangHive(ChunkBuild *b, int treeIndex, int ci, int cj, int h, int yaw, uint32_t cell,
                  int treeExtraSink) {
    if (hiveFoot.empty() || birchHiveRate <= 0.0f) return;
    if (treeIndex < 0 || size_t(treeIndex) >= pineHivePerch.size()) return;
    if (treeIndex < birchBase) return;  // a pine carries no hive
    if (treeIndex >= oakBase && oakClasses.ok()) return;   // nor the measured oak wood's oaks (the birch's hives)

    // THE ELIGIBILITY TEST COMES BEFORE THE DRAW, and the order is the
    // difference between 1% and 0.76%.
    //
    // Drawn first, the rate is 1% of ALL birches -- and then every tree
    // whose crown offers nowhere to hang anything silently drops out
    // afterwards, so what actually reaches the wood is 1% times whatever
    // fraction of the sixteen models can carry a hive at all. Measured:
    // 0.76%. Asking "could this tree hold one" first makes the rate mean
    // what it says.
    // THE WIDE ANCHORS, not the cone ones -- a hive hung on a one-voxel
    // clear column has its four sides in the leaves.
    const std::vector<Perch> &pp = pineHivePerch[size_t(treeIndex)];
    if (pp.empty()) return;
    if (hashUnit(seed + 0xB33Fu, cell) >= birchHiveRate) return;

    const Footprint &pf = pineFoot[size_t(treeIndex)];
    const int treeSink = decorSink(0, treeIndex, pf.sy, seed, cell);

    // Four draws, keep the highest.
    const Perch *best = nullptr;
    for (int n = 0; n < 4; ++n) {
        const Perch &q = pp[hashU32(seed + 0x51EEu + uint32_t(n), cell) % pp.size()];
        if (!best || q.y > best->y) best = &q;
    }

    int rx = 0, rz = 0;
    perchOffset(*best, pf, yaw, &rx, &rz);

    const int k = int(hashU32(seed + 0x77A1u, cell) % hiveFoot.size());
    const int hyaw = int(hashU32(seed + 0x1D0Bu, cell) & 3u);
    // The perch is where the hive's TOP goes; makeInstance places by the
    // base, so drop it by the model's own height less one -- the same
    // arithmetic the cones use.
    const int top = int(best->y);
    const int base = top - (hiveFoot[size_t(k)].sy - 1);
    if (base < 0) return;
    b->decor.push_back({5, k, ci + rx, cj + rz, h, hyaw, cell, base - treeSink,
                        treeExtraSink});
}

void ChunkMesher::hangFruit(ChunkBuild *b, int treeIndex, int ci, int cj, int h, int yaw, uint32_t cell,
                   int treeExtraSink) {
    if (fruitFoot.empty() || oakFruitRate <= 0.0f) return;
    if (treeIndex < oakBase || size_t(treeIndex) >= oakFruitPerch.size()) return;
    // THE MEASURED OAK WOOD IS A WILD ONE: no orchard fruit on its oaks.
    if (oakClasses.ok()) return;
    // ...AND NOT ON A TREE THAT IS IN FLOWER. The cherry models share the
    // oaks' perch lists by construction, so without this every cherry in
    // the band would hang apples and oranges. A crop of cherries is its own
    // model and its own palette entry and nobody has asked for one; blossom
    // and fruit are different seasons anyway.
    if (cherryBase < int(pineFoot.size()) && treeIndex >= cherryBase) return;

    const Footprint &pf = pineFoot[size_t(treeIndex)];
    // THE BUSH TIER, AS A HEIGHT. The oak set is a size ladder -- 2.1 m,
    // then 11 m and up -- so any line between the two is the same line;
    // saying it in metres is what makes it survive a new model.
    if (pf.sy < kFruitMinTreeVox) return;

    const std::vector<Perch> &pp = oakFruitPerch[size_t(treeIndex)];
    if (pp.empty()) return;
    if (hashUnit(seed + 0xF2A7u, cell) >= oakFruitRate) return;

    // ONE SPECIES, ON ITS OWN SALT.
    const int kind = int(hashU32(seed + 0x3C91u, cell) & 1u) % int(fruitFoot.size());
    const Footprint &ff = fruitFoot[size_t(kind)];

    // HOW BIG A CROP THIS CROWN CARRIES. The browser engine's expression,
    // verbatim in shape -- 2 * (3 + footprint / D), capped at 20 -- with D
    // re-derived for v2's own models rather than carried across as a
    // number. Its 2000 was calibrated against ITS oak set; v2's were
    // revoxelised half again as large on 2026-09-16 and are a different
    // ladder besides, so the constant that reproduces its documented
    // 6 / 6 / 8 / 10 / 16 / 18 ramp here is 10000. Solved rather than
    // guessed: each tier pins D to an interval and the six intersect at
    // (9702, 10213].
    //
    // THE x2 WRAPS THE WHOLE EXPRESSION, which is also the browser
    // engine's and also deliberate: folding it into the divisor instead
    // flattens the ramp's low end, and the doubling was asked for because
    // the BIG trees were carrying too few.
    const int foot = pf.sx * pf.sz;
    const int n = mini(kFruitMax, 2 * (3 + foot / kFruitFootDiv));

    const int treeSink = decorSink(0, treeIndex, pf.sy, seed, cell);

    // One fruit per column. A crop is at most 20, so a linear scan over
    // what has been placed is cheaper than any structure that could
    // replace it -- and it keeps the whole pass allocation-free.
    int takenI[kFruitMax], takenJ[kFruitMax];
    int taken = 0;

    for (int j = 0; j < n; ++j) {
        // THE j-TH FRUIT OUT OF THE j-TH ANGULAR SECTOR, jittered inside
        // it. oakFruitPerch is angle-sorted (see fruitAnchors), so this is
        // what rings the crop around the crown instead of clumping it.
        // The jitter spans 0.7 of a sector so two neighbours cannot swap
        // order and leave a gap.
        const float u = (float(j) + 0.15f +
                         hashUnit(seed + 0x6D2Bu + uint32_t(j) * 977u, cell) * 0.7f) /
                        float(n);
        const size_t a = size_t(u * float(pp.size())) % pp.size();
        const Perch &q = pp[a];

        // Offset from the model centre, then the tree's own quarter turn --
        // the same four cases as kRot, exactly as the cones do it. Get
        // this wrong and the crop hangs in the next tree along.
        int rx = 0, rz = 0;
        perchOffset(q, pf, yaw, &rx, &rz);

        bool clash = false;
        for (int t = 0; t < taken && !clash; ++t)
            if (takenI[t] == rx && takenJ[t] == rz) clash = true;
        if (clash) continue;

        // The perch is where the fruit's TOP goes and makeInstance places
        // by the base, so drop it by the model's height less one -- the
        // cones' arithmetic, unchanged.
        const int base = int(q.y) - (ff.sy - 1);
        if (base < 0) continue;

        takenI[taken] = rx;
        takenJ[taken] = rz;
        ++taken;
        const int fyaw = int(hashU32(seed + 0x44B9u + uint32_t(j) * 613u, cell) & 3u);
        b->decor.push_back({6, kind, ci + rx, cj + rz, h, fyaw, cell, base - treeSink,
                            treeExtraSink});
    }
}

void ChunkMesher::scatterSmall(ChunkBuild *b, int kind, const std::vector<Footprint> &foot, float density,
                      float stride, bool grassOnly, const std::vector<Disc> *avoid) {
    if (foot.empty() || density <= 0.0f) return;
    TerrainMemo memo;
    FbmMemo wobMemo;
    const int I0 = b->cx * CHUNK_VOX, J0 = b->cz * CHUNK_VOX;
    // The band's waterline, as in scatter() -- see the note there.
    const int wl = terrain_.waterVoxAt(terrain_.wx(b->cx * CHUNK_VOX + CHUNK_VOX / 2),
                                               terrain_.wx(b->cz * CHUNK_VOX + CHUNK_VOX / 2));
    const int steps = int(CHUNK_M / stride);
    // A DISTINCT SALT PER KIND, so the hash streams do not line up. Two
    // kinds sharing a salt land on exactly the same cells and every
    // mushroom grows out of the middle of a flower.
    const uint32_t salt = (kind == 7)   ? 0x51F3A7C5u
                          : (kind == 8) ? 0x2D9B4E11u
                          : (kind == 9) ? 0x6C0FFEE5u
                          : (kind == 1) ? kRockSalt
                          : (kind == 3) ? 0x9E3779B1u
                          : (kind == 6) ? 0xA9917E5Du
                                        : 0x27D4EB2Fu;

    // ── NOTHING GROWS THROUGH ANYTHING ELSE OF ITS OWN KIND ────────────
    //
    // The scatter grid is FINER THAN THE THINGS ON IT. Rocks sit on a 1.6 m
    // grid and jitter by half of it, so two neighbouring cells can put
    // their centres under a metre apart -- and a boulder is four or five
    // metres across. Adjacent cells therefore produced stones standing
    // inside one another as a matter of course, and the same for the big
    // mushrooms on their 1.3 m grid.
    //
    // Fixed by rejection rather than by widening the grid, because widening
    // it would thin the wood out everywhere to fix the few places two
    // neighbours happened to collide. A candidate looks at the cells around
    // it, and where two would overlap the one with the higher cell hash
    // survives. That rule is symmetric -- both cells reach the same verdict
    // about the pair without either knowing the other was considered -- and
    // it depends only on world position, so it is identical either side of
    // a chunk boundary. Two chunks meshed in different orders, or one
    // meshed alone, all agree.
    //
    // The neighbour test is deliberately HASH-ONLY: it re-derives where a
    // neighbour would go and how big it would be, but not whether the
    // terrain under it would have accepted it. Re-running the height,
    // material and slope tests per neighbour would cost far more than the
    // scatter itself, and being wrong in this direction only ever drops a
    // stone that a rejected neighbour would have left room for.
    // -- HOW MANY OF THESE ARE THE ORDINARY SET -----------------------
    //
    // The cherry wood's copies are APPENDED (see rockCherry0), so the list
    // handed in is twice as long as the one this scatter is meant to draw
    // from. Rolling over the whole of it is wrong twice over:
    //
    //   * it puts PINK-MOSSED STONES IN THE PINE WOOD, which is the copy
    //     being reachable from a band that is not the cherry;
    //   * and it changes the roll itself. `int(hash * n) % n` with n
    //     doubled picks a different model at every site in the world, so
    //     the first build of this moved every rock in every biome -- the
    //     clip test found geckos standing in trees in the DESERT, four
    //     bands away from anything that had been edited.
    //
    // So the draw is over the ordinary set and the cherry shift is applied
    // afterwards, which also makes the shift free to be a single `+=`.
    // THE FIRST COPY IS THE CEILING, whichever it is: a pinned world may
    // load the bare set without the pink one, so this cannot assume the
    // cherry base is the boundary.
    // (kind 6, the windfall apples: the apple alone -- fruitFoot is
    // apple then orange, and no orange falls in an oak wood)
    const int ordinary =
        (kind == 6) ? mini(1, int(foot.size())) :
        (kind == 8 && shrubCherry0 > 0 && shrubCherry0 < int(foot.size())) ? shrubCherry0
        : (kind == 1) ? rockOrdinary()
                         : (kind == 2 && flowerCherry0 > 0 && flowerCherry0 < int(foot.size()))
                             ? flowerCherry0
                         : (kind == 3 && mushroomCherry0 > 0 &&
                            mushroomCherry0 < int(foot.size()))
                             ? mushroomCherry0
                             : int(foot.size());
    const bool spaced = (kind == 1 || kind == 3);
    float maxRad = 0.0f;
    if (spaced)
        for (const Footprint &f : foot)
            maxRad = maxf(maxRad, 0.25f * float(f.sx + f.sz) * VOXEL_M);
    // Far enough that nothing outside it could reach this candidate.
    const int look = spaced ? int(ceilf(2.0f * maxRad / stride)) : 0;

    // Where the cell based at (bx, bz) would put its model, and how wide.
    // Returns false when that cell places nothing.
    auto candidate = [&](float bx, float bz, float *ox, float *oz, float *orad,
                         uint32_t *oprio) -> bool {
        const uint32_t c = hashU32(uint32_t(int(bx * 16.0f)) ^ salt,
                                   uint32_t(int(bz * 16.0f)));
        // THE SWAMP'S DOUBLED MUSHROOMS -- the same factor as the weight
        // below, or the spacing would be judged against half of them.
        const float dm = (kind == 3) ? 1.0f + clampf(terrain_.swampMix(bx, bz), 0.0f, 1.0f) : 1.0f;
        if (hashUnit(seed + 41u, c) >= density * dm) return false;
        *ox = bx + (hashUnit(seed + 42u, c) - 0.5f) * stride;
        *oz = bz + (hashUnit(seed + 43u, c) - 0.5f) * stride;
        // OVER THE ORDINARY SET, and this lambda only wants the RADIUS --
        // the cherry copy is the same geometry, so it never needs the
        // shift the placing site applies. What it does need is to draw the
        // SAME index that site draws, which is what `ordinary` guarantees.
        int kk = int(hashUnit(seed + 44u, c) * float(ordinary)) % ordinary;
        if (kind == 3 && mushroomBig0 > 0 && mushroomBig0 < ordinary) {
            const bool big = hashUnit(seed + 0x8B1Du, c) < 0.25f;
            const int lo = big ? mushroomBig0 : 0;
            const int hi = big ? ordinary : mushroomBig0;
            kk = lo + (int(hashUnit(seed + 0x3C7Fu, c) * float(hi - lo)) % (hi - lo));
        }
        const Footprint &f = foot[size_t(kk)];
        *orad = 0.25f * float(f.sx + f.sz) * VOXEL_M;
        *oprio = c;
        return true;
    };

    for (int j = 0; j <= steps; ++j) {
        for (int i = 0; i <= steps; ++i) {
            const float bx = float(I0) * VOXEL_M + float(i) * stride;
            const float bz = float(J0) * VOXEL_M + float(j) * stride;
            const uint32_t cell =
                hashU32(uint32_t(int(bx * 16.0f)) ^ salt, uint32_t(int(bz * 16.0f)));
            // Only the flowers colonise; a rock is where a rock is. Asked
            // at the CELL BASE, not at the jittered position below, so
            // every flower in a patch answers from the same colony.
            Colony col;
            if (kind == 2) {
                // THE ORDINARY SET, for the reason written over it: a
                // colony picks a SPECIES, and the cherry copies are the
                // same species in a different palette. Counting them would
                // both double the roll and let a pine meadow draw a pink
                // one.
                col = colonyAt(bx, bz, ordinary, wobMemo);
                if (col.w <= 0.0f) continue;
            }
            float w = (kind == 2) ? col.w : 1.0f;
            // SCALED WHERE IT STANDS, not per chunk. A chunk near a seam
            // holds both woods, so a single factor for the whole chunk
            // would draw a straight edge in the mushrooms that the trees
            // and the ground around them do not have. birchMix is the same
            // 0..1 the terrain and the species selection read, so all three
            // cross the seam together.
            //
            // The CELL BASE rather than the jittered position: the jitter is
            // 1.3 m and a band is 800, so the difference cannot change the
            // answer, and asking here keeps it before the gate it feeds.
            if (kind == 3) w *= lerpf(1.0f, birchMushroomScale, terrain_.birchMix(bx, bz));
            // TWICE AS MANY IN THE SWAMP (user 2026-09-28: "double the rate
            // of the mushrooms in the swamp"), by its mix so the seam fades.
            if (kind == 3) w *= 1.0f + clampf(terrain_.swampMix(bx, bz), 0.0f, 1.0f);
            // -- NOTHING FLOWERS AND NOTHING FRUITS ON THE ICE --------
            // A weight AND a gate, the cactus's pair below for the same
            // reason: the fade thins the meadow into the seam and the gate
            // stops a flower 200 m out on the glacier on the other side.
            if (kind == 2 || kind == 3)
                w *= (terrain_.woodBit(bx, bz) & kWoodArctic) ? 0.0f
                                                          : 1.0f - terrain_.arcticMix(bx, bz);
            // ...and no Sierra toadstools in the island's sand (2026-10-01)
            if (kind == 3 && terrain_.hasTropicsMap() && terrain_.tropicsAt(bx, bz)) w = 0.0f;
            // THE DESERT'S TWO EXIST ONLY IN THE SAND. Multiplying by the
            // weight rather than testing it is what gives the rim its
            // fade: a cactus at the treeline is rare, one a hundred metres
            // in is ordinary, and nothing here has to know where the edge
            // is. See cactusFoot for why this is a density and not a gate.
            // -- ...AND NOT ONE STEP OUT OF IT ---------------------
            //
            // (user 2026-09-19: "I found a cactus in the cherry forest.
            //  remove it across the biome. make sure to keep the
            //  respective biomes assets within their biome.")
            //
            // THE FADE IS WHY IT LEAKED. desertMix does not stop at the
            // seam, it tapers through it -- that is the whole point of the
            // note above, and it is right about the rim looking better for
            // it. What it is wrong about is the OTHER side: a weight of
            // 0.3 two hundred metres inside the blossom is a real cactus
            // standing under a cherry tree, and no amount of rarity makes
            // that the right picture.
            //
            // So the fade stays and a GATE goes in front of it: woodBit is
            // the engine's one answer to "which wood is this column", the
            // same answer /locate and the moss on the boulder give, so the
            // sand's plants stop exactly where the sand stops being what
            // this place is called. Inside the desert nothing changes --
            // the taper toward the rim is the same taper it always was.
            if (kind == 7)
                w *= (terrain_.woodBit(bx, bz) & kWoodDesert) ? terrain_.desertMix(bx, bz) : 0.0f;
            // THE BUSH GROWS IN TWO BANDS NOW. The sand has it as scrub
            // and the blossom has it as a flowering bush -- same models,
            // different bloom (see World::loadCherryBush) -- so the weight
            // is whichever of the two this column is, and it still thins
            // to nothing through every other wood.
            // ...AND THE BUSH IS GATED THE SAME WAY, ON WHICHEVER OF ITS
            // TWO BANDS THIS IS. Same argument as the cactus above: the
            // scrub taper belongs inside the sand and the flowering one
            // inside the blossom, and neither belongs in the pine between
            // them. Asked once, because woodBit is a single bit.
            // -- THE SCRUB IS THE SAND'S, AND ONLY THE SAND'S --------
            //
            // (user 2026-09-20: "I still see cactus bushes in the cherry
            //  forest, remove them".)
            //
            // THIS REVERSES "load v1's bush into the cherry forest
            // recoloured pink" (2026-09-19), and the reason it reads as a
            // cactus bush is that it IS one: the blossom's bush and the
            // desert's scrub are the same model in two palettes -- see
            // World::loadCherryBush -- so recolouring it pink made a pink
            // prickly pear rather than a woodland shrub.
            //
            // The cherry copies stay loaded and shrubCherry0 stays valid;
            // nothing else needs unpicking, and putting them back is this
            // one line.
            if (kind == 8)
                w *= (terrain_.woodBit(bx, bz) & kWoodDesert) ? terrain_.desertMix(bx, bz) : 0.0f;
            // THE MEASURED DESERT IS FULLER, by what LANDFIRE says grows there.
            if ((kind == 7 && !cactusSpecies.empty()) || (kind == 8 && !shrubSpecies.empty()))
                if (w > 0.0f) w *= desertScatterScale(kind, bx, bz);
            // ...AND THE SWAMP'S PALMETTO AND BUTTONBUSH, in its own block.
            if (kind == 8 && swampShrubCount > 0 && inMeasuredSwamp(bx, bz))
                w = clampf(terrain_.swampMix(bx, bz), 0.0f, 1.0f) * 1.2f;
            if (kind == 9) w *= chaparralWeight(bx, bz, wobMemo);
            // THE MEASURED OAK WOOD'S FLOWERS ARE ITS OWN (oakfloorgen:
            // trillium, lady's slipper, mayflower, jack-in-the-pulpit,
            // columbine...), so the Sierra meadow set stays out of it.
            if (kind == 2 && terrain_.hasOakMap()) w *= 1.0f - clampf(terrain_.oakMapAt(bx, bz), 0.0f, 1.0f);
            // ...AND NO SIERRA CHAPARRAL OR MEADOW FLOWERS ON THE ISLAND (2026-10-01)
            if ((kind == 2 || (kind == 9 && tropicsFloorCount_ == 0)) && terrain_.hasTropicsMap())
                w *= 1.0f - clampf(terrain_.tropicsMapAt(bx, bz), 0.0f, 1.0f);
            // -- HALF THE STONE IN THREE OF THE FIVE BANDS -------------
            //
            // (user 2026-09-19: "reduce the rock density in the desert by
            //  half", and "in the cherry forest, cut down the rocks by
            //  50%. if the oak forest matches the density of the cherry
            //  forest, then reduce it by 50% as well".)
            //
            // THE OAK AND THE CHERRY DO MATCH, and not by coincidence --
            // the cherry band's weight folds into the oak's, so every
            // density in the engine answers in the cherry with the number
            // it gives in the oak, by construction. That is the whole of
            // [[v2-cherry-forest]]'s fold, and it is why the second half
            // of the ask is a yes: they are the same number, so halving
            // one halves the other whether you meant it or not. oakMix
            // covers both bands for exactly that reason.
            //
            // A WEIGHT, NOT A TEST, like everything else on this line: the
            // stone thins across the rim instead of halving on a line, and
            // a column that is half oak and half pine gets three quarters.
            if (kind == 1)
                w *= 1.0f - 0.5f * clampf(maxf(rockOakThin(bx, bz),
                                               terrain_.desertMix(bx, bz)),
                                          0.0f, 1.0f);
            // -- AND NO STONES ON THE ICE (user 2026-09-26: "remove the
            //    rocks from the arctic") ------------------------------
            // The same weight-and-gate pair as the flowers above, and the
            // SAME expression rockAtBase uses, so the disc collectRocks
            // reserves and the stone placed here cannot disagree.
            if (kind == 1) w *= arcticRockKeep(bx, bz);
            // WINDFALL APPLES ARE THE OAK WOOD'S, AND ONLY ITS -- see the
            // kind-6 pass in scatter()
            if (kind == 6) w *= (terrain_.woodBit(bx, bz) & kWoodOak) ? 1.0f : 0.0f;
            if (hashUnit(seed + 41u, cell) >= density * w) continue;

            const float x = bx + (hashUnit(seed + 42u, cell) - 0.5f) * stride;
            const float z = bz + (hashUnit(seed + 43u, cell) - 0.5f) * stride;
            const int ci = int(floorf(x / VOXEL_M));
            const int cj = int(floorf(z / VOXEL_M));
            if (ci < I0 || ci >= I0 + CHUNK_VOX || cj < J0 || cj >= J0 + CHUNK_VOX) continue;

            // WHERE THE MODEL ACTUALLY LANDS, which is not (x, z). The
            // jittered position picks a COLUMN and the model is then
            // centred on that column -- makeInstance offsets by
            // halfOf(fx), which puts the bounding-box centre exactly on
            // ci * VOXEL_M. So x and z are up to half a voxel out, and the
            // "is this inside something" tests below have to be asked at
            // the place the thing is drawn or they answer about a position
            // nothing occupies. Measured: that half voxel was the whole of
            // the residue left after the trunk discs were re-centred --
            // 0.3-0.5% of the small decor still grazing a trunk by up to
            // 9 cm, which this takes to zero.
            const float px = float(ci) * VOXEL_M, pz = float(cj) * VOXEL_M;

            const int h = terrain_.heightVox(ci, cj, memo);
            // The band line, then the mapped lakes -- see the note in the
            // tree sweep. Asked at px/pz, where the model actually lands.
            // ...EXCEPT THE TROPICS' REEF, which is the one thing that grows
            // under the water (2026-10-05) -- see ChunkMesher::reefAt.
            if (h <= wl + 2 || terrain_.mappedWater(px, pz))
                if (!(kind == 9 && reefAt(px, pz, h, memo))) continue;
            const uint8_t top = terrain_.topMaterial(ci, cj, h, memo);
            // ---------------------------------------------------------
            // A FLOWER STANDS IN THE GRASS, so it asks whether there IS
            // any -- not whether the FLOOR is green.
            //
            // The old test was `isGrass(top)`, and it was right while the
            // ground itself was painted mat::GRASS_0 over half the world.
            // The floor is soil and litter everywhere now and the grass is
            // only the blades, so that test answered false on every column
            // in the world and the flowers silently stopped being placed
            // -- 0 of them, where the note further up this file records
            // 276 in the same sweep.
            //
            // Asking for a BLADE is the same question the old test was
            // really asking, and it is a better one: a flower now grows
            // where grass actually grows, in both woods, rather than
            // wherever a paint happened to be.
            // ---------------------------------------------------------
            const int rows = grassOnly ? terrain_.strandRows(ci, cj, top, memo) : 0;
            if (grassOnly && rows <= 0) continue;
            // ...BUT NOT ON A TALL ONE (user 2026-09-14: "dont put flowers
            // on tall grass"). yLift below puts the bloom on TOP of the
            // blade it grows in, and a tuft blade is 15-20 voxels, so this
            // was a flower floating up to two metres over the floor with
            // nothing under it -- the stem is a few voxels long and the
            // grass it was supposed to be standing in is a separate model.
            //
            // The COLUMN is refused rather than the lift being capped: a
            // flower lying at the foot of grass twice its height is not
            // what a flower does either. Tufts are a few per cent of the
            // floor, so this costs almost nothing in bloom count -- see
            // tests/tall_grass_test.cpp, which counts both.
            if (kind == 2 && terrain_.tallStrand(rows)) continue;

            // The species is the COLONY's, not this cell's: that is the
            // whole point of the patch.
            // OVER THE ORDINARY SET, never the cherry copy -- see the
            // note over `ordinary`. The shift into the copy is applied
            // below, after the wood's own half-pick has had its say.
            int k = (kind == 2)
                        ? col.species
                        : int(hashUnit(seed + 44u, cell) * float(ordinary)) % ordinary;
            // ...AND A ROCK DOES NOT REPEAT ITS NEIGHBOUR -- see
            // rockVariety, which collectRocks calls with the same
            // arguments so the disc it reserved is this stone's box and
            // not some other stone's.
            if (kind == 1) k = rockVariety(bx, bz, x, z, cell, k, ordinary);
            if (kind == 9) {
                k = chaparralSlot(px, pz, h, cell);
                if (k < 0) continue;
            }
            if (kind == 8 && swampShrubCount > 0 && inMeasuredSwamp(px, pz)) {
                k = swampSmallSlot(px, pz, cell);
                if (k < 0) continue;
            } else if ((kind == 7 && !cactusSpecies.empty()) || (kind == 8 && !shrubSpecies.empty())) {
                k = desertSmallSlot(kind, px, pz, cell);
                if (k < 0) continue;
            }
            // WHICH WOOD'S STEM. The colony picked a species out of the
            // first half; the second half is the same flowers wearing the
            // birch's green. Dithered on the column hash exactly as
            // bladeMaterial is, so the two do not disagree about a column
            // and the changeover is not a straight line.
            if (kind == 2 && flowerBirch0 > 0 && k < flowerBirch0 &&
                terrain_.bladeMaterial(ci, cj) == mat::BGRASS_0)
                k += flowerBirch0;

            // -- ...AND IN THE CHERRY BAND IT IS THE PINK COPY ---------
            //
            // AFTER the birch half above and BEFORE the mushroom size draw
            // below, and both orderings are load-bearing. The half above
            // decides WHICH flower and this only decides which palette it
            // wears, so running it first would shift into the copy and then
            // the half-adjust would shift straight back out of it. The draw
            // below picks from foot.size(), which includes this copy, so it
            // has to do its own shift rather than inherit one.
            if (ordinary < int(foot.size()) && k < ordinary) {
                // -- ASK WHICH WOOD THIS IS, ONCE -----------------------
                //
                // (user 2026-09-19: "I see rocks in the desert that have
                //  pink moss".)
                //
                // THIS TESTED cherryMix >= 0.5 AND THEN desertMix >= 0.5,
                // and at the cherry|desert seam BOTH ARE EXACTLY 0.5 --
                // measured at x = 3200. Cherry was asked first, so a two
                // hundred metre strip of ground that is already half sand,
                // and that woodName and /locate both call DESERT, was
                // getting the pink-mossed stones.
                //
                // woodBit is the engine's one answer to "which wood is
                // this": it returns a SINGLE bit, picked by the largest
                // weight, so two bands can no longer both claim a column.
                // Using it also means the stone agrees with the name --
                // whatever /locate calls the ground you are standing on is
                // the moss on the boulder beside you.
                const uint8_t wood = terrain_.woodBit(px, pz);
                // -- HALF THE BIG STONES IN THE SAND ------------------
                //
                // (user 2026-09-19: "reduce the desert big/med rocks in
                //  half".)
                //
                // NOT a second density: the count is already halved out
                // here and halving it again would empty the dunes. This is
                // about the MIX -- a big or a mid rock is sent to the
                // pebble range half the time, so the sand keeps its stones
                // and loses half its boulders.
                //
                // Its own hash stream, so the swap cannot correlate with
                // which model was drawn: sharing seed+44 would send the
                // same four boulders every time and keep the other one.
                // THE MEASURED DESERT'S BOULDERS ARE ON ITS ROCK (Organ
                // Pipe, 2026-09-28): the Ajo bajada is gravel and cobbles,
                // the volcanic blocks are up on the outcrops -- so off the
                // cover's Rock class nearly every big one is a small one.
                const bool bajada = inMeasuredDesert(px, pz) &&
                                    !(terrain_.cover().ok() && terrain_.cover().at(px, pz) == CoverField::Rock);
                if (kind == 1 && (wood & kWoodDesert) && rockSmall0 > 0 &&
                    rockSmall0 < ordinary && k < rockSmall0 &&
                    hashUnit(seed + 0x5A17u, cell) < (bajada ? 0.97f : 0.5f)) {
                    const int span = ordinary - rockSmall0;
                    k = rockSmall0 + (int(hashUnit(seed + 0x5A18u, cell) * float(span)) % span);
                }
                // ...AND THE ICE TAKES THE SAME BARE STONES. Moss is a
                // thing that grows, and nothing does out there -- a green
                // or a pink cap on a boulder beside a glacier would be the
                // one living colour in the band.
                //
                // `>=`, NOT `>`: in a world pinned to the sand or the ice
                // no pink set loads, so the bare set IS the first copy and
                // rockOrdinary() ends exactly where it begins. `>` skipped
                // the shift there and every stone on a pinned desert or a
                // pinned arctic wore the green moss -- found on the first
                // render of --arctic, and true of --desert since the bare
                // set landed.
                if (kind == 1 && (wood & (kWoodDesert | kWoodArctic)) && rockDesert0 > 0 &&
                    rockDesert0 >= ordinary && rockDesert0 + k < int(foot.size()))
                    k += rockDesert0;
                else if (kind == 1 && rockOak0 > 0 && inOakWood(px, pz))
                    k = rockOakShift(k, px, pz);   // collectRocks makes the same shift
                // Only kind 1 has a third range -- the flowers and the
                // mushrooms do not grow out in the sand at all.
                // -- ...AND PINK MOSS NEEDS BLOSSOM OVERHEAD ---------
                //
                // (user 2026-09-19, reported three times: "pink moss rocks
                //  are still spawning outside the cherry forest".)
                //
                // THE BAND WAS NEVER THE WHOLE QUESTION. A diagnostic on
                // every placed stone found ZERO columns where the range
                // disagreed with woodBit, in five bands and in the measured
                // world -- the rule was being followed exactly. What it was
                // being asked was wrong: the cherry BAND runs up the
                // mountain, and above the timberline it has no cherries in
                // it. So the pink stones were real, correct by the rule,
                // and sitting on bare alpine grass under snow with not a
                // blossom in sight. That is what the report is.
                //
                // Petals already ask this question (see petalColumn) and
                // they ask it of the stand field, so the two now agree
                // about what "under the trees" means: where there is no
                // canopy there is no fallen blossom and no pink moss.
                // -- AND A MOSSED STONE HAS TO BE UNDER AN ACTUAL TREE --
                //
                // (user 2026-09-21: "if the pink moss large rocks are not
                //  inside the tree line, remove the pink moss".)
                //
                // FOURTH REPORT, AND THE GATE WAS THE PROXY. This asked
                // `standDensity > kPetalStand` -- the sixty-metre fbm --
                // which says "thick wood somewhere around here" and not
                // "there is a cherry over this stone". A boulder on the
                // open edge of a stand passed it, and that is the pink rock
                // outside the tree line.
                //
                // underCanopy replays the mesher's own tree lattice, so it
                // answers about TREES. The petals moved to the same test in
                // the same batch -- the note below about the two agreeing
                // is still the rule, it is just on the right question now.
                else if ((wood & kWoodCherry) &&
                         (kind != 1 || terrain_.underCanopy(px, pz, memo)) &&
                         (kind != 1 || (rockCherry0 > 0 && rockCherry0 < int(foot.size()))))
                    k += (kind == 1) ? rockCherry0 : ordinary;
            }

            // -- A STONE MUST WEAR THE WOOD IT STANDS IN -------------
            //
            // (user 2026-09-19, third report: "pink moss rocks are still
            //  spawning outside the cherry forest".)
            //
            // Twice now the logic has read correctly and the world has
            // disagreed, so this stops arguing and MEASURES: every placed
            // stone checks the range it landed in against the wood under
            // it, and a mismatch names its coordinate. If it never fires,
            // the pink stones are inside the blossom and the report is
            // about the seam; if it does, it says where.

            // TWO SIZES OF MUSHROOM, one in four of them the big one. The
            // draw is a separate hash stream from the species pick above:
            // sharing one would tie "which mushroom" to "how big", so every
            // big one would always be the same model.
            if (kind == 3 && mushroomBig0 > 0 && mushroomBig0 < int(foot.size())) {
                // THE CHERRY COPY IS NOT PART OF THE SIZE DRAW. `hi` used
                // to be the whole array, which was the whole array while
                // the array was small-then-big; with a pink duplicate on
                // the end that range spans the seam, so a "big" draw could
                // land on a small pink one. The ceiling is the copy's base
                // when there is one -- and the shift back into the copy is
                // re-applied below, because this assignment overwrites the
                // k the block above had already shifted.
                const int capTop =
                    (mushroomCherry0 > mushroomBig0 && mushroomCherry0 < int(foot.size()))
                        ? mushroomCherry0
                        : int(foot.size());
                const bool big = hashUnit(seed + 0x8B1Du, cell) < 0.25f;
                const int lo = big ? mushroomBig0 : 0;
                const int hi = big ? capTop : mushroomBig0;
                k = lo + (int(hashUnit(seed + 0x3C7Fu, cell) * float(hi - lo)) % (hi - lo));
                // THE SAME QUESTION EVERY OTHER DECORATION ASKS. This
                // read `cherryMix >= 0.5`, which is a second opinion about
                // where the blossom is -- and a chain of `mix >= 0.5` tests
                // is exactly what put pink moss in the sand at the
                // cherry|desert seam, where both are exactly a half. See
                // the shift block above, and woodBit.
                if (capTop < int(foot.size()) && (terrain_.woodBit(px, pz) & kWoodCherry))
                    k += capTop;
                // ...AND IN THE SWAMP, SEVEN IN TEN ARE ITS BROWN BOLETE.
                else if (mushroomSwamp0 > 0 && mushroomSwamp0 + capTop <= int(foot.size()) &&
                         (terrain_.woodBit(px, pz) & kWoodSwamp) && hashUnit(seed + 0xB01Eu, cell) < 0.7f)
                    k += mushroomSwamp0;
            }
            const int yaw = int(hashUnit(seed + 45u, cell) * 4.0f) & 3;
            // ON TOP OF THE BLADE. yOff is exactly this mechanism -- see
            // Placement, where a pinecone uses it for the branch it is
            // perched on. One voxel down into the sward so the stem meets
            // the blade rather than floating a hair above it.
            const int yLift = (kind == 2 && rows > 0) ? maxi(0, rows - 1) : 0;
            int extraSink = 0;

            // ---- SIT IT FLUSH, OR DO NOT PLACE IT AT ALL ----------------
            //
            // A MODEL IS PLACED ON ONE COLUMN AND SPANS MANY. Its base sits
            // `sink` voxels below the height of that column; if the terrain
            // falls away further than that anywhere under its footprint,
            // that corner leaves the ground and you can see daylight under
            // a five-metre boulder.
            //
            // This used to be a yes/no test with a fixed sink, and it was
            // switched off -- kNoRockSlopeTest -- because rejecting every
            // site that was not flat enough for a constant burial depth
            // threw away most of the good ones too. The depth was the wrong
            // thing to hold constant.
            //
            // So the sink is MEASURED instead. groundDrop finds the lowest
            // ground under the base, and the model goes down far enough to
            // meet it; on flat ground that is decorSink's number and
            // nothing changes, and on a fall-away it is however much deeper
            // it takes. Rejection is now the exception rather than the rule,
            // and only for the two cases sinking cannot fix:
            //
            //   * it would BURY the thing. Past a fraction of its own
            //     height there is no longer a rock on the ground, there is
            //     a rock in a hole.
            //   * it is a DOUBLED BOULDER on ground that is not flat. Those
            //     are the eleven biggest models in the world and the only
            //     ones whose burial reads as landscape rather than as
            //     detail, so they are held to a real flatness bar rather
            //     than being sunk into compliance.
            //
            // Ground that RISES is not tested and never was: it buries the
            // model deeper, which is what half-embedded in a bank looks
            // like, and is fine.
            // A BOULDER THAT CANNOT SIT HERE BECOMES A SMALL STONE, it does
            // not become nothing. Rejecting outright was the first version
            // and it quietly did two jobs at once: it steered the big rocks
            // onto flat ground, which was asked for, and it also thinned the
            // rocks by a further third on top of the density cut, which was
            // not. Measured over a 5 km square, the share of sites flat
            // enough for a doubled boulder is
            //
            //   base width   2.0 m   3.5 m   5.0 m   7.0 m
            //   drop <=  8    71%     39%     24%     15%
            //   drop <= 12    91%     62%     42%     27%
            //
            // -- so at eight voxels the largest models would have found a
            // home on one site in seven, and eleven of the twenty-six models
            // are now boulders. Re-rolling into the small half of the set
            // keeps the rock COUNT at the density that was asked for and
            // lets the flatness rule decide only WHICH rock stands where.
            // THE WHOLE STONE, not its contact patch, decides whether a
            // site is flat enough -- those are two different questions and
            // they want two different footprints:
            //
            //   * SEATING asks about the part that touches the ground, so
            //     the block below uses baseX/baseZ, the bottom 0.6 m slab.
            //   * STEEPNESS asks about the whole silhouette. kBaseHeightM
            //     is a fixed 0.6 m, so on a 4x boulder the contact patch is
            //     the bottom six voxels of a model over a hundred tall -- a
            //     slice that says nothing about where the ground has got to
            //     by the time it reaches an overhang twelve metres out.
            //     Measuring it would happily cantilever a twenty-metre
            //     stone off the side of a hill.
            if (kind == 1 && k < kRockBigMidEnd) {
                const Footprint &bf = foot[size_t(k)];
                const int bX = (yaw & 1) ? bf.sz : bf.sx;
                const int bZ = (yaw & 1) ? bf.sx : bf.sz;
                // THE BAR IS FLOORED AT THE STONE'S OWN SINK, and that is
                // the whole of what makes this usable at 4x.
                //
                // A big rock is already buried forty voxels -- four metres
                // -- before the terrain is consulted at all, so a fall of
                // anything up to forty is hidden by burial it was going to
                // have anyway. Holding a sixteen-metre stone to a flat
                // twelve voxels is asking for a 6% slope, which almost
                // nothing in this landscape is: measured over a 5 km
                // square, only ~10% of sites qualify at a 14 m footprint,
                // and with big five of twenty-six models they stopped
                // appearing at all.
                //
                // So "too steep" means the drop beats what the sink would
                // have hidden regardless. That is still a real bar, it
                // still refuses genuinely steep ground, and it rescales
                // itself when the classes are rescaled instead of needing a
                // new constant every time.
                const int allow = maxi(bigRockFlatVox, decorSink(1, k, bf.sy, seed, cell));
                bool refuse = bX > 0 && bZ > 0 &&
                              groundDrop(ci, cj, h, bX, bZ, memo) > allow;

                // AND IT MUST NOT SWALLOW A TREE. Tested here, against the
                // BOULDER's own footprint, rather than left to the generic
                // check further down -- because the answer for a boulder
                // has to be "put a smaller stone here", not "put nothing
                // here".
                //
                // The difference is the whole wood. A twenty-metre stone
                // has a ten-metre radius, a pine stand runs about one tree
                // per 29 m2, and a disc that size therefore covers a dozen
                // trunks almost everywhere. Refusing outright would mean big
                // rocks appear only in clearings AND take a rock off the
                // ground every time they do not. Re-rolling means the
                // clearing decides which SIZE of stone stands there, which
                // is the same rule the flatness bar already follows.
                if (!refuse && avoid) {
                    const float br = 0.25f * float(bf.sx + bf.sz) * VOXEL_M;
                    for (const Disc &d : *avoid)
                        if (d.reaches(px, pz, br)) { refuse = true; break; }
                }

                // -- AND NO BOULDERS UNDER THE OAKS ---------------------
                //
                // (user 2026-09-16: "remove the huge rocks in the oak
                // forest".)
                //
                // BIG AND MID BOTH, and the measurements are why. The
                // first cut took only the big five on the reasoning that
                // "huge" meant the twenty-metre stones -- and left a mossy
                // eight-metre boulder standing over the grass in the middle
                // of the very first render. Measured across the set:
                //
                //     big    0..4    12.4 .. 22.2 m across
                //     mid    5..10    6.7 ..  8.4 m across
                //     runic 11..17    0.8 m
                //     small 18..25    1.7 m
                //
                // There is no ambiguity about where "huge" stops: the step
                // from mid to runic is a factor of EIGHT. Anything the
                // re-roll below can reach is under two metres, so the oak
                // keeps stones you walk around and loses the ones you walk
                // under.
                //
                // REFUSED RATHER THAN SKIPPED, which is why this sits here
                // and not at the top of the loop. Refusing re-rolls the
                // model into the small range a few lines down -- the same
                // path a spot too steep for a boulder already takes -- so
                // the oak keeps its rock COUNT and loses only the size. A
                // `continue` would have taken a stone off the ground every
                // time, and thinned the wood instead of changing it.
                //
                // DITHERED ON THE COLUMN, not switched at oakMix = 0.5.
                // Boulders thin out across the seam rather than stopping on
                // a line of constant x, which is the same trick the floor
                // and the blades use a few hundred lines away.
                // HALF AS MANY MID AND BIG ROCKS (user 2026-09-18). Refused, not
                // skipped, for the reason the note above gives: refusing re-rolls the
                // model down into the small range, so the ground keeps its rock COUNT
                // and loses only the SIZE. A `continue` here would thin the field
                // instead, which is a different request.
                //
                // ITS OWN HASH SALT, so this composes with the oak's dither rather
                // than fighting it, and the rocks that survive keep the positions and
                // models they already had.
                if (!refuse && k < kRockBigMidEnd && hashUnit(seed + 0x5B19u, cell) < 0.5f)
                    refuse = true;
                // AND THE BIGGEST ONES AGAIN (user 2026-09-18: "reduce the frequency of
                // big rocks in half"). kRockBigEnd is one past Big_5, so this catches
                // only the true boulders and leaves the Mid_ range to the pass above.
                // Compounded deliberately: a Big rock now has to survive both rolls.
                if (!refuse && k < kRockBigEnd && hashUnit(seed + 0x6C2Du, cell) < 0.5f)
                    refuse = true;
                if (!refuse && k < kRockBigMidEnd &&
                    terrain_.oakMix(px, pz) > hashUnit(seed + 0x0A4Bu, cell))
                    refuse = true;

                if (refuse) {
                    // -- INTO THE ORDINARY SMALL STONES, AND ONLY THOSE --
                    //
                    // (user 2026-09-19, the FOURTH report: "there are STILL
                    //  pink moss rocks outside the cherry forest".)
                    //
                    // THIS IS WHERE THEY CAME FROM, AND IT IS WHY THREE
                    // FIXES ABOVE ALL READ CORRECTLY. The band shift two
                    // hundred lines up chooses the range for the wood and
                    // gets it right; this re-roll then throws that away and
                    // draws from `foot.size()`, which is the WHOLE list --
                    // the ordinary stones, the cherry wood's pink copies
                    // and the desert's bare ones, end to end.
                    //
                    // So any boulder in any wood that was refused a site --
                    // for steepness, or by either of the two halving
                    // dithers, or by the oak's -- was re-rolled across all
                    // three sets. In the pine that is a pink stone under
                    // green trees a hundred metres outside the blossom,
                    // which is precisely the report.
                    //
                    // THE DIAGNOSTIC MISSED IT BY TWO HUNDRED LINES. The
                    // ROCK MISMATCH check that reported zero sat ABOVE this
                    // and measured the k the band shift had just set -- the
                    // value that was always right. It is below now.
                    //
                    // THE CEILING IS `ordinary`, which is the base of the
                    // first copy (see rockOrdinary). No band shift has to
                    // be re-applied afterwards: this block only runs when
                    // `k < kRockBigMidEnd`, and any shift would have put k
                    // far above that -- so a column that reaches here is
                    // one the shift declined.
                    //
                    // The mushroom draw has the same note for the same
                    // reason, one screen down: "with a pink duplicate on
                    // the end that range spans the seam".
                    const int smallTop =
                        (ordinary > kRockBigMidEnd && ordinary <= int(foot.size()))
                            ? ordinary
                            : int(foot.size());
                    const int nSmall = smallTop - kRockBigMidEnd;
                    if (nSmall <= 0) continue;
                    k = kRockBigMidEnd +
                        (int(hashUnit(seed + 0x5A17u, cell) * float(nSmall)) % nSmall);
                }
            }

            // -- A PINK STONE MUST BE IN THE BLOSSOM ------------------
            //
            // BELOW EVERYTHING THAT PICKS A MODEL, which is the whole
            // lesson of the fourth report: the first version of this check
            // sat above the boulder re-roll, measured the one value that
            // was always correct, printed nothing, and was read as proof
            // the placement was right.
            //
            // ONE-DIRECTIONAL, and that is not laziness. A PLAIN stone in
            // the cherry band is legitimate -- above the timberline the
            // band has no cherries in it and the pink is gated on the stand
            // field (see the shift above) -- so only the other direction is
            // a fault.
            if (kind == 1 && rockCherry0 > 0 && rockCherry0 < int(foot.size())) {
                const bool pink =
                    k >= rockCherry0 && (rockDesert0 <= rockCherry0 || k < rockDesert0);
                if (pink && !(terrain_.woodBit(px, pz) & kWoodCherry) &&
                    rockWarn_.fetch_add(1) < 8) {
                    std::printf("  ROCK MISMATCH  k %d of %d at (%.0f, %.0f) -- "
                                "pink stone in the %s wood\n",
                                k, int(foot.size()), double(px), double(pz),
                                terrain_.woodName(px, pz));
                    std::fflush(stdout);
                }
            }

            // Whatever model it ended up as, sink it until it meets the
            // ground -- and refuse only if that would swallow it.
            {
                const Footprint &f = foot[size_t(k)];
                // -- A ROCK IS SUNK OVER ITS WHOLE FOOTPRINT, NOT ITS BASE
                //    (user 2026-09-30: "you have a boulder ontop of a little
                //    rock ... only the boulder should be there") --------------
                // `baseX/baseZ` is the model's BOTTOM slab. While a rock's
                // buried part was its widest outline carried straight down,
                // that slab WAS the whole footprint. Since the buried part
                // narrows with depth (stonegen::sgBuryTapered, same day), the
                // bottom slab is a small patch: the drop was measured under
                // that patch alone, the ground falling away under the wide
                // body was never counted, and a boulder stood up on its own
                // exposed root. The full box is what the old slab measured.
                const bool rock = kind == 1;
                const int footX = rock ? ((yaw & 1) ? f.sz : f.sx) : ((yaw & 1) ? f.baseZ : f.baseX);
                const int footZ = rock ? ((yaw & 1) ? f.sx : f.sz) : ((yaw & 1) ? f.baseX : f.baseZ);
                if (footX > 0 && footZ > 0) {
                    const int base = decorSink(kind, k, f.sy, seed, cell);
                    int oi = 0, oj = 0;
                    if (!rock) baseOffsetVox(f, yaw, &oi, &oj);   // the full box is centred
                    const int drop = groundDrop(ci, cj, h, footX, footZ, memo, oi, oj);
                    const int total = maxi(base, drop);
                    if (f.sy > 0 && float(total) > maxBuryFrac * float(f.sy)) continue;
                    extraSink = maxi(0, total - base);
                }
            }

            // The overlap rejection described above. Last, so it only
            // runs for a placement everything else has already accepted.
            if (spaced) {
                float mx = 0.0f, mz = 0.0f, mr = 0.0f;
                uint32_t mp = 0u;
                bool clear = true;
                if (candidate(bx, bz, &mx, &mz, &mr, &mp)) {
                    for (int dj = -look; dj <= look && clear; ++dj)
                        for (int di = -look; di <= look; ++di) {
                            if (di == 0 && dj == 0) continue;
                            float nx = 0.0f, nz = 0.0f, nr = 0.0f;
                            uint32_t np = 0u;
                            if (!candidate(bx + float(di) * stride,
                                           bz + float(dj) * stride, &nx, &nz, &nr, &np))
                                continue;
                            // Ties broken on the hash, so the pair agrees.
                            if (np <= mp) continue;
                            const float ddx = nx - mx, ddz = nz - mz;
                            // 0.9, not 1.0: two stones may touch. It is
                            // standing INSIDE one another that looks wrong.
                            const float reach = (mr + nr) * 0.9f;
                            if (ddx * ddx + ddz * ddz < reach * reach) {
                                clear = false;
                                break;
                            }
                        }
                }
                if (!clear) continue;
            }

            // NOTHING SMALL GROWS OUT OF A BOULDER -- OR OUT OF A
            // TRUNK. Last of all the tests, so it only runs for a placement
            // everything else has already accepted, and a linear scan
            // because a chunk's neighbourhood holds a couple of dozen rocks
            // and a hundred or so trees at most.
            //
            // No slack here, unlike the same-kind spacing above, which
            // allows a 0.9 overlap so two stones may touch. A mushroom is
            // not touching a rock, it is INSIDE it, and there is no
            // distance at which that reads as intentional.
            if (avoid) {
                const Footprint &sf = foot[size_t(k)];
                const float mr = 0.25f * float(sf.sx + sf.sz) * VOXEL_M;
                bool inside = false;
                for (const Disc &d : *avoid)
                    if (d.reaches(px, pz, mr)) { inside = true; break; }
                if (inside) continue;
            }

            b->decor.push_back({kind, k, ci, cj, h, yaw, cell, yLift, extraSink});
        }
    }
}

}  // namespace v2
