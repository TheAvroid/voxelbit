// ---------------------------------------------------------------------------
// world.h -- the endless wood, as DXR acceleration structures.
//
// THE DESIGN QUESTION IS STILL INSTANCING. Nine pine models meshed to their
// exposed faces come to millions of triangles between them; twenty-six rocks
// and six flowers more. A stand flattened would be unbuildable, and every tree
// would still be one of the nine shapes actually authored. One bottom-level
// structure per model, referred to through a top-level instance, keeps the
// memory at one copy of each while the scene draws thousands.
//
// The terrain is instanced the same way: not one structure built at startup but
// a ring of chunk structures that follows the camera. See scene/chunks.h for
// why that is affordable; this file owns the GPU half.
//
// WHAT THE MOVE OFF OPTIX ACTUALLY CHANGED, in one place:
//
//   THE SHADER BINDING TABLE IS GONE, AND WITH IT THE SLOT ALLOCATOR. Under
//   OptiX every resident chunk had to own a hit-group record so its closest-hit
//   program could find that chunk's triangle attributes. Records are addressed
//   by index, so residency became a slot-allocation problem: a fixed pool of
//   1024 records, a free list, a hand-written publish step whenever a chunk took
//   or released a slot, and a rule that the pool must be at least as large as
//   the ring or chunks silently stop drawing.
//
//   Inline ray tracing has no table to bind, so the question "which triangle
//   array does this instance read" is answered by a NUMBER THE INSTANCE
//   CARRIES. Every instance already needed a record in a structured buffer for
//   its tint; that record now also holds an offset into one shared pool of
//   packed triangle attributes. The slot pool, the free list, the publish
//   callback and the fixed ceiling all deleted, and the thing that replaced
//   them is an integer that is written when the instance array is built and
//   never touched again.
//
//   THE INSTANCE ARRAY IS ALSO REBUILT WHOLE rather than appended to. v2 pushed
//   one entry per tree onto a vector that was never trimmed, so a long session
//   walking through the wood grew it without bound -- a slow leak that nothing
//   would ever surface, because it is only a few bytes per tree. Here the array
//   is assembled from the resident chunks each time the top-level structure is
//   rebuilt, which is exactly when it can change, so an evicted chunk's entries
//   go with it.
//
// ROTATION IS IN QUARTER TURNS ONLY, for everything. An arbitrary yaw would put
// a voxel model off the lattice its own faces are aligned to, and the crisp
// axis-aligned silhouette that makes a voxel tree look like a voxel tree would
// turn into stair-stepped mush. It also keeps every transform orthonormal,
// which is what lets the shader transform a normal with the plain 3x3 instead
// of an inverse transpose.
//
// EVERY BOTTOM-LEVEL STRUCTURE IS COMPACTED. The driver builds into a
// conservatively sized buffer and reports afterwards how much it actually
// needed; for millions of small coplanar quads the compacted structure is
// routinely half the size. With hundreds of chunks resident that is the
// difference between fitting in 12 GB and not.
// ---------------------------------------------------------------------------
#pragma once

#include "Core/API/Buffer.h"
#include "platform/framebudget.h"   // the frame's streaming slice -- the far trees' builds ask it (farDue)
#include "platform/mapchoice.h"   // the main menu's level -- see kLevelVox
#include "Core/API/Device.h"
#include "Core/API/RenderContext.h"
#include "Core/API/Fence.h"
#include "Core/API/RtAccelerationStructure.h"
#include "Core/API/NativeHandleTraits.h"   // the compacted-size emit -- see emitCompactedSize
#include "Utils/Timing/Profiler.h"   // FALCOR_PROFILE -- world_*.cpp include this header alone
#include <d3d12.h>
#include <d3d12sdklayers.h>   // the --debug info-queue reader -- see App::drainInfoQueue

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>   // UploadRing's memcpy
#include <deque>
#include <fstream>    // the arcade's .maps sidecar -- see loadLevelMaps
#include <future>     // generateModels runs its generators side by side
#include <sstream>
#include <condition_variable>
#include <deque>
#include <array>
#include <map>
#include <mutex>
#include <atomic>
#include <execution>   // the TLAS assembly's parallel copy -- see rebuildTlasNow
#include <thread>
#include <functional>   // TriPool::stage
#include <filesystem>   // the generated-model cache -- see generateModels
#include <set>
#include <unordered_set>   // wanted_ -- see the note over it
#include "world/sparsegrid.h"   // a level's voxels, sparse (earth.bat 2026-11-10: "expand the map by 4x")
#include <string>
#include <vector>

#include "../../shaders/Shared.slang"
#include "core/noise.h"
#include "core/loadtrace.h"
#include "platform/sampleprof.h"   // V2_SAMPLE_PROF (came in through chunks.h)
#include "world/voxelworld.h"   // the empty-world facade (the chunk mesher went 2026-10-09)
#include <cstdio>
#include <climits>
#include <functional>

#include "player/physics.h"
#include "player/collide.h"
#include "voxel/voxbox.h"
#include "world/sky.h"
// Everything that is not life is grown at load -- see World::generateModels.
#include "voxel/vox.h"
#include "world/voxelworld.h"
#include "core/assetroot.h"
#include "core/srcstamp.h"   // the gen-model cache's code key -- see genCacheKey

// The shader carries its own copies of these two, because Shared.slang has to
// compile as Slang and cannot include a C++ header. Neither has ever changed,
// but a silent disagreement about the voxel size would move every model
// relative to the ground it stands on, so it is checked rather than trusted.
static_assert(v2::VOXEL_M == v2::kVoxelM, "voxel size disagrees with the shader");
static_assert(v2::mat::GRASS_0 == v2::kGrass0, "grass ramp disagrees with the shader");
static_assert(v2::mat::GRASS_COUNT == v2::kGrassCount, "grass ramp disagrees with the shader");
static_assert(v2::mat::BGRASS_0 == v2::kBGrass0, "birch grass ramp disagrees with the shader");
static_assert(v2::mat::BGRASS_COUNT == v2::kBGrassCount,
              "birch grass ramp disagrees with the shader");
static_assert(v2::mat::BGRASS_FLOOR_COUNT == v2::kBGrassFloorCount,
              "the oak floor's share of the broadleaf ramp disagrees with the shader");
static_assert(v2::bladeW(0) == int(v2::kBGrassFloorW0) &&
                  v2::bladeW(1) == int(v2::kBGrassFloorW1) &&
                  v2::bladeW(2) == int(v2::kBGrassFloorW2) &&
                  v2::bladeW(3) == int(v2::kBGrassFloorW3) &&
                  v2::bladeW(4) == int(v2::kBGrassFloorW4) &&
                  v2::bladeW(5) == int(v2::kBGrassFloorW5),
              "the floor's shade odds disagree with the blade heights they are counted from");
// THE TWO STRAW RAMPS. Worth checking with the rest for a sharper reason than
// the others: they are the last families before mat::TREE_BASE, so if either
// COUNT moves without TREE_BASE moving with it, the model palette starts at a
// slot the blades are using and tall grass gets painted with whatever a tree
// registered. The chain below pins all three numbers to each other.
static_assert(v2::mat::WHEAT_0 == v2::kWheat0, "wheat ramp disagrees with the shader");
static_assert(v2::mat::WHEAT_COUNT == v2::kWheatCount, "wheat ramp disagrees with the shader");
static_assert(v2::mat::BWHEAT_0 == v2::kBWheat0, "birch wheat ramp disagrees with the shader");
static_assert(v2::mat::BWHEAT_COUNT == v2::kBWheatCount,
              "birch wheat ramp disagrees with the shader");
static_assert(v2::mat::WHEAT_0 + v2::mat::WHEAT_COUNT == v2::mat::BWHEAT_0,
              "the two wheat ramps overlap");
static_assert(v2::mat::BWHEAT_0 + v2::mat::BWHEAT_COUNT == v2::mat::TILLED,
              "the tilled-earth id overlaps the wheat ramps");
// ...AND THE HOE'S ONE ENTRY SITS BETWEEN THEM AND THE MODELS. v1 mints tilled
// earth at runtime and has to cope with a full table; here it is a fixed id, so
// the only thing that can go wrong is somebody adding a second fixed id and
// forgetting to move TREE_BASE -- which is what this line is.
static_assert(v2::mat::TILLED + 1 == v2::mat::SEED_0,
              "the seed ramp overlaps the tilled-earth id");
static_assert(v2::mat::SEED_0 + v2::mat::SEED_COUNT == v2::mat::GROUND_0,
              "the ground ramp overlaps the seed ramp");
// ...AND THE GROUND'S TEN COLOURS SIT BETWEEN THE SEEDS AND THE MODELS. Added
// with the aerial imagery: bare ground used to be one flat mat::ROCK, which is
// why Colorado came out grey. The chain of asserts above and below is the whole
// reason this was caught at compile time rather than as a wrong colour on a
// hillside -- the first attempt tried to squat on BWHEAT's dead range instead,
// and nothing would have complained, because isWheat() tests the RANGE.
static_assert(v2::mat::GROUND_0 + v2::mat::GROUND_COUNT == v2::mat::SNOW_0,
              "the snow band follows the ground ramp -- see mat::SNOW_0");
// ...AND THE CHERRY WOOD'S PINK SITS BETWEEN THEM NOW, so the chain gains a
// link rather than losing one. The invariant these asserts exist for is that
// the fixed families run UNBROKEN up to TREE_BASE and that the model palette
// begins exactly where they stop -- a new family inserted without saying so
// here would silently hand the models four ids the terrain is already using,
// which is the wrong-colour-on-a-hillside failure the note above describes.
static_assert(v2::mat::SNOW_0 + v2::mat::SNOW_COUNT == v2::mat::CPINK_0,
              "the cherry pink follows the snow band -- see mat::CPINK_0");
// ...AND THE ARCTIC'S GLACIER ICE AFTER THE PINK -- one more link, same reason.
static_assert(v2::mat::CPINK_0 + v2::mat::CPINK_COUNT == v2::mat::ICE_0,
              "the arctic's ice follows the cherry pink -- see mat::ICE_0");
static_assert(v2::mat::ICE_0 + v2::mat::ICE_COUNT == v2::mat::TREE_BASE,
              "the model palette overlaps the terrain's own ids");
static_assert(v2::mat::SOIL_0 == v2::kSoil0, "soil ramp disagrees with the shader");
static_assert(v2::mat::SNOW_0 == v2::kSnow0, "snow disagrees with the shader");
static_assert(v2::mat::SOIL_COUNT == v2::kSoilCount, "soil ramp disagrees with the shader");
static_assert(v2::mat::LITTER_0 == v2::kLitter0, "litter ramp disagrees with the shader");
static_assert(v2::mat::LITTER_COUNT == v2::kLitterCount, "litter ramp disagrees with the shader");
// The packed triangle word. A disagreement here would not paint the floor the
// wrong colour, it would hand the shader the wrong NORMAL for every face whose
// direction bits moved -- so it is checked with the rest.
static_assert(v2::TRI_DIR_SHIFT == int(v2::kTriDirShift), "tri layout disagrees with the shader");
static_assert(v2::TRI_DIR_MASK == int(v2::kTriDirMask), "tri layout disagrees with the shader");
static_assert(v2::TRI_STRAND_SHIFT == int(v2::kTriStrandShift),
              "tri layout disagrees with the shader");
static_assert(v2::TRI_STRAND_MASK == int(v2::kTriStrandMask),
              "tri layout disagrees with the shader");
static_assert(v2::STRAND_MAX_ROWS ==
                  (int(v2::kStrandRowMask) + 1) * v2::STRAND_ROW_STEP,
              "strand height disagrees with the shader");
// THE ONE THAT WOULD HAVE CAUGHT THE GREEN VOXEL. The host and the shader
// have to fold a base row onto the same phase, and nothing checked it: the
// host masked by the field (32 values) while only 31 codes exist.
static_assert(v2::STRAND_PHASES == int(v2::kStrandPhases),
              "the host and the shader disagree about how many rows a code can name");
static_assert(v2::STRAND_ROW_STEP == (1 << int(v2::kStrandRowShift)),
              "the host and the shader disagree about the ramp's step");
static_assert(v2::SUN_COS_THETA_MAX == v2::kSunCosThetaMax, "sun size disagrees with the shader");

namespace v2 {

using Falcor::Buffer;
using Falcor::Fence;
using Falcor::Device;
using Falcor::RenderContext;
using Falcor::ref;
using Falcor::ResourceBindFlags;
using Falcor::RtAccelerationStructure;
using Falcor::RtAccelerationStructureBuildFlags;
using Falcor::RtAccelerationStructureBuildInputs;
using Falcor::RtAccelerationStructureKind;
using Falcor::RtGeometryDesc;
using Falcor::RtGeometryFlags;
using Falcor::RtGeometryInstanceFlags;
using Falcor::RtGeometryType;
using Falcor::RtInstanceDesc;

// ---------------------------------------------------------------------------
// The packed-triangle pool.
//
// Every instance in the scene reads its per-triangle (material, face) uint16
// out of ONE buffer, at an offset the instance carries. That is the whole of
// what replaced the shader binding table, and it needs an allocator because
// chunks come and go at different sizes.
//
// First fit with coalescing, over a std::map keyed by offset. Deliberately the
// dumbest thing that works: allocations happen a couple of times a frame at
// most, the map never holds more than a few hundred entries, and a fancier
// allocator would be untestable code sitting under a renderer.
//
// UNITS ARE UINT16, NOT BYTES, throughout -- an offset here is added directly
// to a primitive index in the shader.
// ---------------------------------------------------------------------------
class TriPool {
  public:
    static constexpr uint32_t kInvalid = 0xFFFFFFFFu;

    void init(const ref<Device> &device, size_t units) {
        device_ = device;
        units_ = units;
        buffer_ = device_->createBuffer(units_ * sizeof(uint16_t), ResourceBindFlags::ShaderResource,
                                        Falcor::MemoryType::DeviceLocal);
        buffer_->setName("v2::TriPool");
        free_.clear();
        free_[0] = units_;
        used_ = peak_ = 0;
    }

    const ref<Buffer> &buffer() const { return buffer_; }
    size_t capacityUnits() const { return units_; }
    // A RUN KEPT ASIDE, never grown for (World::holdTriRoom): kInvalid when there is no such run free now
    uint32_t takeNoGrow(size_t count) { return count ? take(count) : kInvalid; }
    size_t largestFreeUnits() const {   // (the biggest run an upload could take without growing -- the snow layers ask)
        size_t b = 0;
        for (const auto &kv : free_) b = std::max(b, size_t(kv.second));
        return b;
    }
    size_t usedUnits() const {
        size_t f = 0;
        for (const auto &kv : free_) f += kv.second;
        return units_ - f;
    }

    // Reserve `count` uint16s and copy `data` into them. Grows the pool if it
    // has to, which costs a device-side copy of everything already in it -- so
    // the initial size is chosen from the ring radius to make that rare rather
    // than to make it impossible.
    uint32_t upload(RenderContext *ctx, const std::vector<uint16_t> &data) {
        if (data.empty()) return kInvalid;
        uint32_t off = take(data.size());
        if (off == kInvalid) {
            grow(ctx, data.size());
            off = take(data.size());
            if (off == kInvalid) return kInvalid;  // asked for more than the pool can ever hold
        }
        // THROUGH THE WORLD'S STAGING RING when it has room (2026-10-08 lows pass) --
        // updateBuffer takes an upload page from Falcor's heap per call, and the same
        // call on the TLAS's instances was 19-76 ms under memory pressure; a chunk is
        // one of these and a grass re-cut up to a few hundred. See World::stageCopy.
        const size_t bytes = data.size() * sizeof(uint16_t), dstOff = size_t(off) * sizeof(uint16_t);
        if (!stage || !stage(buffer_.get(), dstOff, data.data(), bytes))
            ctx->updateBuffer(buffer_.get(), data.data(), dstOff, bytes);
        return off;
    }
    // (set by World: copy `bytes` from `src` to `dst` at `dstOff` through its ring;
    //  false when the ring is full or the path is off -- V2_TRIPOOL_UPLOAD_OLD=1)
    std::function<bool(Buffer *dst, size_t dstOff, const void *src, size_t bytes)> stage;

    // Grow to at least `units` NOW, while a stall costs nothing -- see
    // World::reservePoolForStreaming.
    void reserve(RenderContext *ctx, size_t units) {
        if (units > units_) growTo(ctx, units);   // exactly: grow() doubles, 500 MB of VRAM nobody asked for
    }

    void release(uint32_t offset, size_t count) {
        if (offset == kInvalid || count == 0) return;
        used_ -= std::min(used_, count);
        auto it = free_.emplace(offset, count).first;

        // Coalesce with the block after, then the one before. Without this a
        // few hours of walking fragments the pool into unusable slivers even
        // though the total free space never falls.
        auto next = std::next(it);
        if (next != free_.end() && it->first + it->second == next->first) {
            it->second += next->second;
            free_.erase(next);
        }
        if (it != free_.begin()) {
            auto prev = std::prev(it);
            if (prev->first + prev->second == it->first) {
                prev->second += it->second;
                free_.erase(it);
            }
        }
    }

  private:
    ref<Device> device_;
    ref<Buffer> buffer_;
    size_t units_ = 0;
    std::map<uint32_t, size_t> free_;  // offset -> length, in uint16 units

    uint32_t take(size_t count) {
        for (auto it = free_.begin(); it != free_.end(); ++it) {
            if (it->second < count) continue;
            const uint32_t off = it->first;
            const size_t rest = it->second - count;
            free_.erase(it);
            if (rest > 0) free_[uint32_t(off + count)] = rest;
            used_ += count;
            peak_ = std::max(peak_, used_);
            return off;
        }
        return kInvalid;
    }
    size_t used_ = 0, peak_ = 0;   // units handed out now, and the most ever at once

  public:
    size_t peakUnits() const { return peak_; }

  private:
    // A QUARTER MORE, NOT DOUBLE (2026-10-05): the pool is sized to the ring
    // with its margins, so a growth is a rough patch past them -- doubling
    // would add ~600 MB of VRAM for it, and the game runs within ~1 GB of
    // its budget. The copy costs the same stall either way.
    void grow(RenderContext *ctx, size_t need) { growTo(ctx, std::max(units_ + units_ / 4, units_ + need * 2)); }
    void growTo(RenderContext *ctx, size_t want) {
        ref<Buffer> nb = device_->createBuffer(want * sizeof(uint16_t),
                                              ResourceBindFlags::ShaderResource,
                                              Falcor::MemoryType::DeviceLocal);
        nb->setName("v2::TriPool");
        ctx->copyBufferRegion(nb.get(), 0, buffer_.get(), 0, units_ * sizeof(uint16_t));
        ctx->submit(true);  // the old buffer dies with this scope; it must be done being read
        const size_t usedNow = used_;
        release(uint32_t(units_), want - units_);
        used_ = usedNow;   // that release was new room, not a hand-back
        buffer_ = nb;
        units_ = want;
        std::printf("v2: triangle pool grown to %.0f MB\n",
                    double(units_ * sizeof(uint16_t)) / (1024.0 * 1024.0));
    }
};

// THE TWO RAY MASKS, host side. Shared.slang carries the shader's copy and the
// note on what they are for; these are the same two bits, and the assert below
// is what stops them drifting.
constexpr uint8_t kMaskWorld = 0x01;
constexpr uint8_t kMaskHeld = 0x02;
constexpr uint8_t kMaskGround = 0x04;   // world/groundmesh.h
// SEEN BY SHADOW AND BOUNCE RAYS, NOT THE CAMERA'S (user 2026-10-12: "I cant see my character shadow in first
// person"): the player's body in first person -- its shadow on the ground, the eye inside its head unseen
constexpr uint8_t kMaskShadow = 0x08;
// THE E MENU'S GLASS ITEMS (setFlyerFade > 0): out of the camera's world and held traces, drawn by their own pass
constexpr uint8_t kMaskGlass = 0x10;
// THE VR SHOWCASE'S STUDIO (World::backdropSlot): the camera and the bounces see it, the shadow rays do not
constexpr uint8_t kMaskBackdrop = 0x20;
// THE SMOKE TRAIL: the camera's own rays alone (Shared.slang MASK_CAMONLY) -- no shadow, no reflection, no bounce
constexpr uint8_t kMaskCamOnly = 0x40;

// HOW MANY SHAFTS CAN BE IN THE AIR, as instances the structure reserves. It
// is here rather than in render/arrows.h because the STRUCTURE is what the
// number is really about: an update may not change how many instances there
// are, so the slots have to exist from the first build whether or not anything
// has been shot. See the note over the arrow block in rebuildTlas.
constexpr int kArrowInstances = 12;
// THE FISHING ROD'S LINE (user 2026-10-24: "make the light yellow string bendy like the grass and foilage when swaying
// in the wind"): one slot a row of it -- the string, the bobber, the hook -- after the left hand's, each placed by
// World::setLinePieceInstance where ForestApp::tickRodLine's rope has swung it
// ...AND A CAST'S WORTH OF IT (user 2026-10-24: "hold right click on the fishing rod to cast ... the string voxels should
// create more voxels to represent more string line"): a voxel of line every 10 cm out to kRodCastMaxM, the bobber and
// the hook on the end -- written into the arrays and sent up once a frame (flushLinePieces)
// (650: 63 m of line at 10 cm and the bobber -- user 2026-10-24: "go 3x the current distance", then "3x the
// distance more", then "make the fishing rod line in half", then "in half again")
constexpr int kLinePieceInstances = 650;

// ...AND HOW MANY BUTTERFLIES, for exactly the same reason and at exactly the
// same cost. The flock is a fixed pool of slots that are filled and emptied as
// their homes come into range and leave it (render/butterflies.h), so the
// number that matters to the STRUCTURE is the ceiling, not how many are flying:
// every slot exists from the first build, masked off until something is in it.
//
// SIXTY-FOUR, against a scene of about forty-two thousand instances. The whole
// band is a rounding error in the top-level structure and its refit, and it is
// three times the flock the viewer opens with -- so `--butterflies` can be
// turned up on the command line without the structure having to be told.
// -- ONE BAND, TWO POPULATIONS ----------------------------------------------
//
// The butterflies and the perched songbirds are the same KIND of thing to the
// structure -- an orthonormal basis under a uniform scale, that moves -- so
// they share the flyer band rather than each reserving one. A band is reserved
// at a FIXED size because a TLAS update may not change the instance count (see
// refitTlas), so a second band would cost its slots whether or not anything
// used them, on every frame, for ever.
//
// Divided rather than pooled: each population owns a contiguous run and writes
// every slot in it, empty ones included. A shared free list would be smaller
// and would also mean a butterfly could take a bird's slot mid-flight, which is
// a motion vector between two unrelated objects -- the one thing this band
// exists to get right.
constexpr int kButterflySlots = 64;
// DOUBLED (user 2026-09-18: "double the frequency of the perched song birds").
// This is the whole knob -- birds_ is assigned kBirdSlots and the perch search
// fills every one it can, so the band grows and the wood gets twice the birds.
// The band is a sum of these constants rather than a fixed total, so raising
// one does not have to be paid for by lowering another.
constexpr int kBirdSlots = 96;
// ...AND THE LAKE: salmon, lily pads and dragonflies, in that order. They are
// one population for the band's purposes because they are born and recycled
// together off one water field -- see render/lake.h -- but each still owns a
// contiguous run inside it, for the reason the note above gives.
// THIS NUMBER IS NOT A PREFERENCE, IT IS A CONTRACT. It has to equal exactly
// what LakeLife::publish writes, because the band is a fixed layout and every
// population after this one is addressed from the end of it. Landing the lake's
// own counts without landing this left the lake writing 44 slots into a 26-slot
// reservation: it silently overwrote nine songbirds and all three pause-room
// buttons, and the only symptom was "I dont see the buttons in the room
// anymore". A static_assert in lake.h now makes the two agree at compile time.
// 144: +54 for the lily pads, which reach the chunk ring now and needed the
// count to follow the area -- see kLilyCount. lake.h static_asserts the exact
// sum, so this number and that one move together or nothing builds.
constexpr int kLakeSlots = 756;   // + 54, THE SHALLOWS' FISH (user 2026-12-01): minnow 12->48, blue gill 6->24
// was: constexpr int kLakeSlots = 702;   // + 160, MORE FISH (user 2026-12-01): salmon 10->72, bass 6->36, catfish 6->24, cod 10->60
// was: constexpr int kLakeSlots = 542;   // + 44, the user's reef fish: blue tang 8, butterflyfish 8, clownfish 8,
                                  //   red snapper 6, royal gramma 8, angelfish 6 (2026-10-05)
// was: constexpr int kLakeSlots = 498;   // + 57, the tropics' sea: tang 14, idol 6, parrotfish 8, humuhumu 5, shark 3,
//                                        //   turtle 5, dolphin 8, stingray 4, octopus 4 (2026-10-02)
// was: constexpr int kLakeSlots = 441;   // + 12, the swamp's bowfin 6 and gar 6 (2026-09-30)
// was: constexpr int kLakeSlots = 429;   // + 256 still far lily pads (2026-09-30) -- see LakeLife::farPadTick
// was: constexpr int kLakeSlots = 173;   // + 4 loons (2026-09-30)
// was: constexpr int kLakeSlots = 169;   // + 32, the Boundary Waters' pike 6, walleye 8, lake trout 6, perch 12 (2026-09-30)
// was: constexpr int kLakeSlots = 137;   // +8 the goldfish, +4 swamp dragonflies (2026-09-29)
//   // -39: the lily pads halved (2026-09-27); was 164   // +10 for the cherry wood's betta, +10 the arctic's cod
                                 // -- the static_assert in lake.h is the authority
// ...and the songbirds that are IN THE AIR, which are a different population
// from the ones in the trees and share nothing with them but their species --
// see render/birdflock.h.
constexpr int kFlockSlots = 9;   // kFlockBirds
// ...AND THE PAUSE ROOM'S THREE BUTTONS, WHICH ARE NOT ALIVE AT ALL.
//
// They are here because the band is the engine's only route to an instance
// whose TRANSFORM changes every frame without a structure rebuild, and a button
// that presses in when you click it is exactly that. Modelling them as part of
// the room's static mesh would mean re-meshing and re-building a 68,000
// triangle box to move three of them two centimetres.
//
// THEY COST NOTHING WHEN THE ROOM IS SHUT: a slot with mask 0 is never
// traversed, and publishButtons switches them off the moment you leave.
// ...THE BUNNIES, which are the first thing in this band that walks on the
// ground. They are in it for the same reason everything else is: it is the one
// route to an instance whose transform changes every frame, and a bunny in the
// band is a bunny lit by exactly the shader that lights a pine.
// TEN, AND kBunnyCount IS FIVE. The band is a RESERVATION, not a population:
// the asset editor draws its three gizmo arrows through kBunnySlot0 + 1..3
// (see assetedit.h) and the spare descriptors cost one instance mask each.
constexpr int kBunnySlots = 10;   // >= kBunnyCount, and >= 4 for the editor
// ...AND THE SKUNKS, WHICH ARE THE SECOND LAND MAMMAL AND NOT A SECOND KIND OF
// RABBIT. They share the rabbits' file, their sensors and their spawn lattice
// and nothing else -- one hops and one marches -- so they share the band the
// same way: a run of their own, contiguous, written every frame including the
// empty ones. See kSkunkCount in render/bunnies.h, which this has to be at
// least as large as.
// TWELVE, AND THE POPULATION IS EIGHT. A reservation is not a population: the
// band is one fixed layout, so raising a species' count later would otherwise
// cost a structure rebuild, and a slot nobody writes is one instance mask the
// traversal skips. The relationship is checked at compile time where the counts
// live -- see the static_assert over Bunnies::publishSkunks.
// ...AND IT CARRIES SIX SPECIES NOW, NOT FOUR. The worm and the grass snake
// joined the march (user 2026-09-14: "import the worm in both forests",
// "import the snake to the birch"), and neither is a mammal -- what the band
// means is "an animal that walks a strip of frames along the ground", which is
// exactly what both of them do.
//
// FORTY, AND THE POPULATION IS TWENTY-NINE. A reservation is not a population,
// and raising a count must not cost a structure rebuild -- which is exactly
// what it just did cost when the four mammals went from two to six (see the
// note over kBunnyCount: at two, the median distance to the nearest one was
// 58 m and nobody ever saw one). The margin is deliberately wide enough to take
// the next raise without this number moving again. The relationship is checked
// at compile time where the counts live -- see the static_assert over
// Bunnies::publishSkunks.
//
// IT FELL FROM 33 TO 29 ON 2026-09-18 ("cut the land mammals across biomes by
// 25%") and this number did NOT follow it down, for the reason in the first
// half of this note: shrinking a band costs a structure rebuild to change your
// mind, and a mammal count that has been 2, then 6, then 5 inside four days is
// the clearest argument there is for leaving the margin where it is.
//
// ...AND IT ROSE TO 56 ON 2026-09-19, for the DESERT's own three. The table is
// 44 now (gecko, cobra and scorpion at five apiece) and 40 would not hold it --
// this is the first time the margin above was actually spent rather than
// defended. Twelve spare, which is the same two-species headroom it had before.
// ...AND TO 64 ON 2026-09-26 for the arctic: six penguins and four chicks
// took the table to 59, three over the old line -- and to 80 the same day,
// when the huddles doubled to twelve and eight (69) -- and to 96 when the
// GROUPS doubled, four huddles of six with sixteen chicks (89) -- and to 136
// when the colonies were spread over the whole arctic, eight huddles (129).
constexpr int kMarchSlots = 486;   // + 4 camel calves (2026-11-23)
// was: constexpr int kMarchSlots = 482;   // + 6 mountain goats (2026-11-20)
// was: constexpr int kMarchSlots = 476;   // + 8 snow bunnies (2026-11-20)
// was: constexpr int kMarchSlots = 468;   // + 8 turkeys (2026-11-18)
// was: constexpr int kMarchSlots = 460;   // + 6 horses (2026-10-19)
// was: constexpr int kMarchSlots = 454;   // + 12 hens grown from chicks, + 16 chicks out of eggs -- the farm; + 1, the deer
                                   //   as couples (8 + 8 pine, 6 + 6 birch) -- 2026-10-17
// was: constexpr int kMarchSlots = 425;   // + 8 cows, the tropics' (2026-10-04)
// was: constexpr int kMarchSlots = 417;   // + 6 raccoons, the green woods' (2026-10-04)
// was: constexpr int kMarchSlots = 411;   // + 8 roosters, one to a flock (2026-10-04)
// was: constexpr int kMarchSlots = 403;   // + 12 chickens, the tropics' (2026-10-04)
// was: constexpr int kMarchSlots = 391;   // + 8 elk (2026-10-02)
// was: constexpr int kMarchSlots = 383;   // + 8 iguanas and 9 wild boar (2026-10-02)
// was: constexpr int kMarchSlots = 366;   // + 5 gorilla infants and 10 ghost crabs (2026-10-02)
// was: constexpr int kMarchSlots = 351;   // + 18: the tropics' gorillas 8 + 3 silverbacks, 4 orangutans, 2 jaguars, 1 panther (2026-10-02)
// was: constexpr int kMarchSlots = 333;   // + 9 spider monkeys, the tropics' (2026-10-01)
// was: constexpr int kMarchSlots = 324;   // + 8 turtles and 6 cottonmouths, the swamp's (2026-09-30)
// was: constexpr int kMarchSlots = 310;   // + 6 alligators, the swamp's twelve (2026-09-30)
// was: constexpr int kMarchSlots = 304;   // + 41, the Boundary Waters' (whitetail 8 + 4, wolf 6, beaver 4, hare 6,
                                   //   chipmunk 8, grouse 5 -- the birch overhaul, user 2026-09-30)
// was: constexpr int kMarchSlots = 263;   // + 5 green geckos (user 2026-09-30)
// was: constexpr int kMarchSlots = 258;   // + 8 cubs (litters of 1-3, user 2026-09-30); 250 had + 37 raised caps
// was: constexpr int kMarchSlots = 250;   // + 37 raised caps (user 2026-09-30: more life); was 206
// was: constexpr int kMarchSlots = 198;   // + the squirrel's 6, 2026-09-29
// was: constexpr int kMarchSlots = 192;   // Svalbard 2026-09-29: + polar bear 4, walrus 6, musk ox out; was 176
// was: constexpr int kMarchSlots = 160;   // 151 used since 2026-09-29 (deer 6, buck 3, bear 3, cub 3); (the bear cubs fit in it too)   // +16, 2026-09-28: the pine wood's deer (4 + 2 bucks) and the bear (2)
// was: constexpr int kMarchSlots = 144;   // +8: the swamp's alligator (3) and turtle (4), 2026-09-28
// ...AND THE BEES, which are the first thing in this band that belongs to a
// PLACEMENT rather than to the ground: a bee exists because a beehive does, and
// the hives are 5% of the birches. Ten is two hives' worth at v1's five to a
// hive -- see render/bees.h.
constexpr int kBeeSlots = 10;
// 6 SINCE 2026-11-01 (user: "put the book on the esc menu ... put the globe in the esc ui too"): the four workbench
// slots, then the globe (4, the internet) and the book (5, the credits) -- see World::loadRoomButtons
constexpr int kButtonSlots = 6;
// ...AND THE FIVE SMALL ONES -- the firefly, the ant's column, the fly's
// bunch, the ladybug and the frog. They are one reservation rather than five
// because they are one file (render/critters.h) and one publish; inside it each
// still owns a contiguous run, in the order the counts are declared there, for
// the reason the note at the top of this band gives.
//
// -- IT SAID 26 "AGAINST A POPULATION OF TWENTY-TWO" AND THE POPULATION WAS
//    TWENTY-EIGHT (user 2026-09-14: "I dont see the frog on the field") ------
//
// The count in that sentence added the ant, the fly, the ladybug and the frog
// and left out the SIX FIREFLIES -- the note says "the four small ones" and
// there are five. So the run had been two slots short since the day the
// firefly was added, and Critters::publish walks its populations in order:
// firefly, ant, fly, ladybug, frog. The frog is LAST, so the frog is what fell
// off the end, and setFlyerInstance drops a slot past the band without a word.
//
// THE FROG HAD THEREFORE NEVER BEEN DRAWN, not once, in any wood. It spawned,
// it hopped, it answered /locate, it turned up in --clip-test's census -- every
// one of which reads the HOST's copy of the population. The only thing it never
// did was appear, and raising kFrogCount from 2 to 6 made that worse rather
// than better by pushing four more of them past the same edge.
//
// 40 NOW, AND THE POPULATION IS 32. Same margin the marchers carry, and
// render/critters.h static_asserts the sum against it, so the next species
// added to that file cannot repeat this quietly.
constexpr int kCritterSlots = 40;
// -- ...AND THE PARTICLES, WHICH ARE THE ONLY THING IN THIS BAND THAT IS NOT
//    AN OBJECT IN THE WORLD --------------------------------------------------
//
// v1's spark and smoke pools, ported (user 2026-09-14: "when life is killing 4
// spark voxels play", "on death the life plays smoke that rises", "everytime a
// tool hits something, play 4 sparks just like in v1").
//
// TWENTY, WHICH IS v1'S OWN NUMBER AND ITS OWN SPLIT: four sparks and sixteen
// smoke voxels. The four are stamped outright by every burst -- a second blow
// inside half a second replaces the first blow's embers, which is what v1 does
// and is invisible at that rate -- and the sixteen are taken free-first, so a
// death mid-plume adds to the column rather than deleting it.
//
// IN THE FLYER BAND rather than a pool of their own, for the reason the note at
// the top of this band gives: it is the engine's one route to an instance whose
// transform changes every frame, and that is the whole of what a particle is.
// A spark is a single voxel wearing an emissive material -- see
// V6Params::emitters -- so it costs one instance and no light.
constexpr int kParticleSparks = 4;
constexpr int kParticleSmoke = 16;
// -- ...AND FOUR TEARS (user 2026-09-15: "the babies should cry") -----------
//
// v1's own band, TEAR_LO 16 to TEAR_HI 20, and v1's own reason for the size:
// "three ducklings at CRY_GAP never need more". A tear lives 0.7 s and one is
// emitted every 260 ms, so a single weeping duckling has at most three in the
// air; three of them at once would overrun four slots, and the overflow rule is
// the same one the smoke uses -- skip this tear rather than cut a live one
// short. A missing droplet cannot be seen; one that blinks out half way down a
// cheek can.
// TEN since 2026-09-30: an orphaned bear litter weeps too (up to three cubs,
// ~3 tears alive each -- see Bunnies::cubCryTick), and four dropped most of them.
constexpr int kParticleTears = 10;
// -- ...AND THE MUZZLE FLASH (user 2026-09-30: "add muzzleflash to the guns")
// -- its own few embers after the tears, so a round's impact sparks, stamped a
// few milliseconds later, cannot cut the flash short.
constexpr int kParticleFlash = 6;
// -- ...AND A LEAPING FISH'S SPRAY (user 2026-09-30: "ripples") -- one ring
// at a time; a second leap inside half a second restamps it.
// FOUR RINGS OF EIGHT (user 2026-09-30: "the splash caused by the fish is
// still dissapearing to early. let the splash voxels land on the water before
// dissapearing") -- a leap splashes twice, out and back in half a second apart,
// and with one ring the second wiped the first in mid-air. See Particles::splash.
constexpr int kSplashRing = 8;
constexpr int kParticleSplash = 4 * kSplashRing;
// -- ...AND THE FLINT'S FALLING SPARKS (user 2026-10-26: "observe where the spark is on the flint and steel ... create
// your own using the same positions except have the spark continue downwards onto the terrain") -- each strike's spark
// thrown from the file's own spark voxel down onto the ground, where it lies glowing a moment. See Particles::fallingEmber.
constexpr int kParticleEmbers = 12;
// -- ...AND THE PLANE'S SMOKE TRAIL (user 2026-11-12: "create smoke behind the plane. the same smoke when life dies. but
// more voxels") -- the death poof's own white smoke voxel, laid along the plane's path from its tail while the engine runs.
// The oldest is taken when they are all up. See Particles::trail.
constexpr int kParticleTrail = 1280;   // (512 read as a dotted line from the chase camera)
// -- ...AND THE BLOOD (user 2026-11-21: "WHEN SHOOTING a life that takes multiple shots to kill... have the life bleed red
// voxels... have the red voxels drop on the floor where they will stay there for 30 seconds before dissapearing"): dark red
// drops off a struck, living animal, lying where they fall kBloodRestS. After the trail, the last band -- the oldest landed
// one is taken when they are all down. See Particles::bleed.
constexpr int kParticleBlood = 96;
constexpr int kParticleSlots = kParticleSparks + kParticleSmoke + kParticleTears + kParticleFlash + kParticleSplash + kParticleEmbers +
                               kParticleTrail + kParticleBlood;
// (the trail's first slot within the particles' band -- Particles::trail's `base`; its voxels cast no shadow, World's
//  slot masks)
constexpr int kParticleTrailFirst = kParticleSparks + kParticleSmoke + kParticleTears + kParticleFlash + kParticleSplash + kParticleEmbers;
// -- ...AND THE ROUNDS THE RIFLE THROWS (see render/bullets.h) -------------
//
// The band lives here with the others rather than in bullets.h because THIS is
// the file that decides how long the instance array is, and a population whose
// count is declared somewhere else is how the critter band ended up two slots
// short -- a write past the end of the flyer array is dropped without a word,
// and the frog was never drawn in any wood for as long as that lasted.
//
// The rifle fires every kBulletIntervalMs and a round lives kBulletLifeS, so at
// most about a dozen are ever up at once; twenty-four is that with room, and
// the pool takes the oldest slot rather than refusing a shot.
constexpr int kBulletRounds = 24;
// -- ...EACH DRAWN AS A TRACER STREAK (user 2026-09-30: "you seemed to have
// made the bullet from the rifle dissapear. bring the bullet back") -- at a
// real 853 m/s a round moves 14 m a frame and one voxel of it is never seen,
// so it is drawn as kTracerVox voxels trailing back along its line.
constexpr int kTracerVox = 6;
constexpr int kBulletSlots = kBulletRounds * kTracerVox;
// THE SKUNK'S GAS (2026-09-29) -- see render/gas.h. Last in the band, after the
// rounds, so nothing before it moves.
constexpr int kGasSlots = 64;
// THE BALD EAGLES OVER THE BIRCH (2026-09-30, the birch overhaul) -- see
// ai/eagles.h. Last of all, after the gas, so nothing before them moves.
constexpr int kEagleSlots = 3;
// THE 3D SOUND SLIDERS (2026-10-07, user: "experiment with turning the sound slider
// from the 2D UI into the 3D UI", then "add the master, ambient, sfx, and footsteps")
// -- a gold bar and a white knob a row. Last, after the eagles, so nothing before
// them moves. See World::publishVolumeSliders.
// SEVEN ROWS (user 2026-10-07: "give me sliders for the controls put them to the
// left of the sound sliders ... with controls put the time of day slider as well"):
// sensitivity, fov and time, then the four sound rows. Must match kGlassBoxes and
// kHoloMenus / 2 in Shared.slang.
constexpr int kSliderRows = 7;
// ...THREE A ROW since (user 2026-10-28: "the sliders transparent voxels do not look right sitting next to solid voxels"):
// the bar, the knob, and the GLASS right of the knob -- traced voxels in the camera's glass pass (MASK_GLASS, faded), no
// longer the tone map's box laid over the finished picture
constexpr int kSliderSlots = 3 * kSliderRows;
// THE MENUS' DARK GLASS: the sliders' run past the knob and the inventory's empty squares (user 2026-10-28: "restore the
// empty squares to transparent dark voxels") -- one colour, seen through by kMenuGlassFade (V6Instance::fade: 0 solid)
inline constexpr uint8_t kMenuGlassRgb[3] = {46, 48, 54};
inline constexpr float kMenuGlassFade = 0.5f;
// THE 3D SETTINGS' SWITCHES (user 2026-10-07: "make those voxels the same material
// as the gold") -- one real voxel each, red off and green on, lit like the bars.
// Last of all, after the sliders, so nothing before them moves. See
// World::publishSwitches; ForestApp::tickVolume3d's kToggles is this.
constexpr int kSwitchSlots = 6;
// THE CRAFTING GRID's cells (user 2026-10-12) -- nine, drawn as tone-map GLASS like the sliders' (kGlassCraft0
// in Shared.slang), not flyers. See ForestApp::tickCraft.
// ...TWENTY-ONE since the inventory's rows of seven (user 2026-10-25: "have each row be able to hold 7 items in the
// inventory. so 21 in total") -- three rows of seven; the crafting still draws its nine of them. (The tone map's own
// GLASS boxes stayed nine: Shared.slang kGlassBoxes -- tickCraft clears those nine.)
constexpr int kCraftSlots = 21;
// -- THE VOXEL MEMORY (user 2026-10-12: "create voxel memory in the inventory. when I fell a tree to get voxels
//    for example, I want you to keep track of exactly how many voxels were absorbed by the player. each voxel
//    will be represented as a bit") -- what an absorbed piece was made of, by kind: World::creditAbsorbed counts
//    every voxel of a piece as it reaches the player (its debris kind, the leaves out of the wood by the
//    palette, sand and snow out of the soil).
// ...AND MEAT (user 2026-10-12: "instead of life dropping meat, just drop the red chunks ... then display the
// "meat" bits in the e menu next to other materials"): a kill's pieces (World::spawnCorpsePiece), last
// ...AND STRING (user 2026-10-12: "make the bow cost 1 kb of wood and 1kb of string. make the string voxel the same
// color as the bows strings voxels") -- the bow model's own string cream
// ...AND WHEAT (user 2026-10-17: "we're going to introduce wheat voxels. wheat voxels can be turned into bread on the e
// menu"): a grown wheat plant crumbled with a click (ForestApp::harvestCrop) -- its pieces carry Debris::wheat
// ...AND VEGETABLE (user 2026-10-19: "call the carrot voxel a vegetable voxel"). The carrot and the onion it made
// were taken out again the same day ("take the carrot and onion out of the field and the crafting menu"); the kind
// stays. Nothing pays it: /vox vegetable <n>
// ...AND COAL (user 2026-10-29: "let the player craft a torch with 100 bits of coal and 100 bits of wood"): the caves' coal
// ore, taken with a pick -- its voxels counted as coal, not stone (World::noteCoalId, creditAbsorbed)
enum VoxKind : int { kVkWood, kVkLeaves, kVkStone, kVkDirt, kVkSand, kVkSnow, kVkPlant, kVkMeat, kVkString, kVkWheat, kVkVegetable, kVkCoal, kVoxKinds };
inline const char *voxKindName(int k) {
    // (kVkLeaves is called "foliage" -- user 2026-10-14: "call the leaves voxel foilage"; a saved "leaves" still loads)
    static const char *kNames[kVoxKinds] = {"wood", "foliage", "stone", "dirt", "sand", "snow", "plant", "meat", "string", "wheat", "vegetable", "coal"};
    return k >= 0 && k < kVoxKinds ? kNames[k] : "";
}
// ...and the one voxel each is shown as (the grid's placed cells, the voxel bar) -- plain palette colours
constexpr uint8_t kVoxKindRgb[kVoxKinds][3] = {{132, 92, 58},  {74, 118, 52},   {128, 128, 132}, {104, 78, 54},
                                               {214, 196, 152}, {236, 240, 246}, {178, 58, 46}, {150, 22, 24},
                                               {255, 247, 211}, {224, 180, 86},   // (wheat: the ear's gold, plWheat's k1)
                                               {230, 120, 40},    // (vegetable: a carrot's orange)
                                               {28, 27, 29}};     // (coal: the caves' near-black coal, cavegen's kCoal)
// THE CRAFTING GRID'S REAL VOXELS: one a placed cell, then the voxel bar's three at the bottom middle of the
// view. Last of all, after the switches, so nothing before them moves. See World::publishCraftVoxels.
constexpr int kCraftVoxSlots = kCraftSlots + 3;
// THE PLAYER'S OWN BODY (user 2026-10-12: "voxelize a rigged character model for our game. make sure that f5
// lets us go in 3rd person, then front facing person, then back to first person") -- Rocketbox's man, baked by
// tools/bake_player.py, drawn by player/playerbody.h. Last of all, after the crafting voxels, so nothing before
// it moves; past the eagles, so lifehit never takes it for an animal.
constexpr int kPlayerBodySlots = 16;   // the rigid limbs, one a part (15) and a spare
// THE DISCOVERY'S TROPHY (user 2026-10-13: "display trophy.vox above the discovery advancement ... have the trophy slowly
// rotate like the objects on the e menu") -- one slot, last of all, so nothing before it moves. See World::publishTrophy.
constexpr int kTrophySlots = 1;
// PLACED CAMPFIRES (user 2026-10-13: make it placeable, its flame animating) -- in the flyer band, past the trophy, so
// their spark-coloured flames glow (only a flyer's emitters do) and lifehit never takes one for an animal
constexpr int kCampfireSlots = 8;
// THE LIFE'S EYES AT NIGHT (user 2026-10-13: "at night make all the lifes eye glow green. an emmisive green like the torch
// fire voxels" / "dont add eyes during the day" / "make the coyotes eyes at night an emmisive red" / "keep the owl orange"):
// two small glowing cubes on each land animal's head, the nearest kNightEyeAnimals, after dark only. See nightEyes.
constexpr int kNightEyeAnimals = 32;
constexpr int kNightEyeSlots = 2 * kNightEyeAnimals;
inline constexpr uint8_t kNightEyeGreenRgb[3] = {70, 255, 120};
// THE F-16'S AFTERBURNER (user 2026-11-14: "create a blueish fire our the back of the jet. inside the blue fire let there he a
// yellow fire"): its reserved blue (behaviourMtl(5) -- an emitter, player/app_car.cpp prepareJetArms); the yellow inside is
// the sparks' own (behaviourMtl(0))
inline constexpr uint8_t kCarGlassRgb[3] = {200, 214, 216};   // THE CAR'S WINDOWS (behaviourMtl(6) -- a clear dielectric, ior 1.5)
// THE RED CAR'S LIGHTS (user 2026-11-18: "make the orange voxels in the front of the red car emmsive... like the lightbulb.
// also make the tail lights emmisive"): reserved colours (behaviourMtl(7) / (8)), emitters -- ForestApp::loadVehicleModel
// sends the car's authored front oranges and rear reds to them
inline constexpr uint8_t kCarFrontLightRgb[3] = {255, 150, 48};
inline constexpr uint8_t kCarTailLightRgb[3] = {230, 24, 20};
// THE BLOOD'S DARK RED (Particles::bleed; user 2026-11-21: "the blood voxels seem to be emitted light... this is wrong"):
// reserved as a SHARED id, lit as any surface -- loaded after the wood had filled the palette, the drop's colour went to its
// model's own table, and the tracer's emitter test reads the raw id, so the drop wore whatever light that id was
inline constexpr uint8_t kBloodRgb[3] = {128, 14, 16};
inline constexpr uint8_t kAfterburnerBlueRgb[3] = {60, 120, 255};
// THE CAMPFIRE FLAME'S MIDDLE AND TOP (user 2026-12-03: "3 layers in the fire: the current yellow on the bottom, orange in
// the middle, and dark orange at the top. make the orange and dark orange the same matieral properties as the yellow flame
// voxel"): reserved as the spark's gold is (behaviourMtl(10) / (11)), each an emitter -- ForestApp::tickCampfires
inline constexpr uint8_t kFlameOrangeRgb[3] = {255, 124, 26};
inline constexpr uint8_t kFlameDarkOrangeRgb[3] = {200, 66, 12};   // its reserved colour (behaviourMtl(4) -- an emitter)
// THE SPIDERS ON THEIR WEBS (user 2026-10-13: "the spider has an animation. play the animtaion. have the spider move
// around the web"): the nearest kSpiderMax webs' spiders, two parts each (body, leg) -- ForestApp::tickSpiders. Last of
// all, after the night eyes, so nothing before them moves.
constexpr int kSpiderMax = 16;
constexpr int kSpiderSlots = 2 * kSpiderMax;
// THE WHEAT THE SEEDS GROW INTO (user 2026-10-17: "have the seeds grow into wheat after 60 seconds") -- one plant a seed,
// three a bed, the oldest gone when they are all used. Last of all, after the spiders, so nothing before them moves.
// See ForestApp::tickCrops.
constexpr int kCropSlots = 400;   // (96 -> 160 2026-10-17: the wild patches share them -- ForestApp::tickWild; -> 400 2026-10-21: out to 150 m)
// ...EACH IN kCropBands BANDS OF HEIGHT (user 2026-10-17: "make the wheat subject to wind. make sure its into multiple
// pieces when swaying"): a slot a band, the bands stacked and each leaning more than the one under it
constexpr int kCropBands = 3;
// THE HENS' EGGS (user 2026-10-17: "program the chickens to lay eggs, then after 60 seconds the eggs hatch into chicks")
// -- one a slot, the oldest gone when they are all used. Last of all, after the crops. See ForestApp::tickEggs.
constexpr int kEggSlots = 32;
// A COUPLE'S HEARTS (user 2026-10-17: "when they are close together, create a procediral generated hearts out of
// voxels") -- rising over a buck and his doe. Last of all, after the eggs. See ForestApp::tickHearts.
constexpr int kHeartSlots = 16;
// THE PLACED COTTAGES (user 2026-10-21: "bring the blue cottage back to the b keybind only on run.bat") -- one a slot,
// the oldest gone when they are all used. Last of all, after the hearts. See ForestApp::tickHouses.
constexpr int kHouseSlots = 8;
// THE CAVES (user 2026-10-26: "we need caves to our terrain ... lush and green with light sources") -- one voxel model a
// cave that IS the ground over its columns (world/cavegen.h), in the flyer band so its glow worms and mushrooms glow.
// Last of all, after the cottages. See ForestApp::tickCaves.
// (A TILE A SLOT since 2026-10-26 -- user: "let me use all the stone tools to manipulate the environments within the
//  caves": one 3.2 M-triangle model could not be re-meshed under a blow; 32 x 32 columns a tile, re-meshed alone)
constexpr int kCaveSlots = 1024;
// ...AND THEIR LIFE (user 2026-10-26: "add ... mice and bats to the insides of caves"): a bat or a mouse a slot, after the
// caves' -- and their water's drops and splats ("add water that drips from the caves cieling"). See ForestApp::tickCaveLife.
constexpr int kCaveLifeSlots = 96;
// ...AND THEIR PLANTS, each its own swaying piece (user 2026-10-26: "give the vines and the foilage in the caves motion
// sway like the leaves of the trees"): a vine, fern, mushroom or blossom a slot, after the life's. See tickCaveFlora.
constexpr int kCaveFloraSlots = 2048;
// THE ASSET DECK'S TREE IN PIECES (user 2026-10-29: "the foilage isnt moving right in the asset editor"): its crown kit's
// pieces, each fluttering on its own as a near tree's in the wood do -- the still base takes kBunnySlot0. Last of all.
// >= TreeStream::kKitPieces. See ForestApp::publishDeckTree.
constexpr int kDeckKitSlots = 64;
// THE BOT (user 2026-10-30: "create me an ai bot within the game ... make this bot the bot steve with the cyan shirt"):
// his rigid limbs, one a part as the player's own body (kPlayerBodySlots). Last of all, after the deck's kit, so nothing
// before them moves; past the eagles, so lifehit never takes him for an animal. See ForestApp::tickBot.
constexpr int kBotSlots = 16;
// PLACED TORCHES (user 2026-10-30: "let me place the torch down by pressing right click on the terrain/environment. let the
// player put it anywhere"): one a torch, its flame looping. After the bot's, last of all. See ForestApp::placeTorch.
constexpr int kTorchSlots = 32;
// THE CABIN'S AXE ON ITS TABLE (user 2026-10-31: "theres an axe on a table. when the user left clicks the axe, the player
// picks it up. have it be a smoother transition") -- one a placed cabin (kHouseSlots), and its flight to the hand. After the
// torches', last of all. See ForestApp::tickHouseAxes.
constexpr int kHouseAxeSlots = kHouseSlots;
// THE OTHER PLAYERS (networking stage 1, user 2026-11-01: "go ahead and start on stage 1"): kNetPeers of them drawn at
// once, each a PlayerBody (kPlayerBodySlots). After the cabins' axes, last of all. See ForestApp::tickNet.
constexpr int kNetPeers = 6;
constexpr int kNetSlots = kNetPeers * kPlayerBodySlots;
// PLACED BARRELS (user 2026-11-02: "Put the 1 barrel on keybind 1 and the 2 barrel on keybind 2 ... I can place the barrel
// down in the world. I can right click it to pick it back up"): one a barrel, the oldest out past it. After the other
// players', last of all. See ForestApp::placeBarrel.
constexpr int kBarrelSlots = 32;
// THE COZY CABIN'S DOOR (user 2026-11-02: "make the door in the cabin be able to be opened by left clicking on it" ...
// "then left click again to close"): one a placed house (kHouseSlots), swung on its hinge. After the barrels', last of
// all. See ForestApp::tickHouseDoors.
constexpr int kHouseDoorSlots = kHouseSlots;
// THE DRIVABLE CAR (user 2026-11-10: "let the player right click on the car to enter it" + "make the wheels turn off
// grid"): its body and its four wheels, each its own turn. After the doors', last of all. See ForestApp::tickCar.
constexpr int kCarSlots = 5 + 48 + 4 + 4 + 1 + 4 + 1;   // (+1 since 2026-11-19: the DRIFT MARKS' one mesh, the last -- ForestApp::tickSkidMarks)   // the body, four wheels -- 48 jet TRACERS, 4 flying MISSILES, the 4 on its RAILS, its AFTERBURNER and 4 NVIDIA FLOW fires after them (player/app_car.cpp, 2026-11-14)
// THE MAP EDITOR'S OBJECTS (fps.bat, user 2026-11-12: "select objects, and move them around the map and rotate them"):
// one a placed object, in play as in the editor. After the car's, last of all. See ForestApp::tickEditor.
constexpr int kEditSlots = 470;   // (470 since 2026-12-02: each bench's hammer and blueprint drawn as pieces of their own, to hop -- 2 x kBenchMax more)   // (200 for the 0.9 m sapling; 450 since the spruce sapling, 370 voxels, 2026-11-29)   // (96 until 2026-11-29: the bench flies a whole sapling -- 104 voxels -- kPickVoxSlots)
// THE CLIFFS' VINES (user 2026-11-12: "make the moss look like vines instead" + "make sure they sway in the wind" + "dont
// render them in the distance"): swaying vine models hung on the cliffs near you, the nearest kCliffVineSlots. After the
// editor's, last of all. See ForestApp::tickCliffVines.
constexpr int kCliffVineFarSlots = 2400;   // (400 vines x 6 pieces since 11-12: 3x the reach -- the far ones, still)
// ...AND THE NEAR ONES STEM BY STEM (user 2026-11-13: "the vines are still swaying stiffly"): a vine within the sway
// reach is drawn as its stems, each a chain of 0.8 m pieces of its own -- kCliffVineNearBlock slots a vine (4 stems x 12)
constexpr int kCliffVineNearMax = 96, kCliffVineNearBlock = 48;
constexpr int kCliffVineSlots = kCliffVineFarSlots + kCliffVineNearMax * kCliffVineNearBlock;
// THE MAP'S BRIDGES (user 2026-11-13: "can you create a bridge here: and connect the road"): their drawn tiles, every
// one published every frame. After the vines', last of all. See ForestApp::tickBridges (world/app_bridge.cpp).
constexpr int kBridgeSlots = 512;
// THE ZOMBIES (user 2026-11-13: "create another npc that uses the same build as the character but ... texture it too look
// like a zombie ... let me spawn in a zombie with /zombie"): kZombieMax of them at once, each a PlayerBody (kPlayerBodySlots).
// After the bridges', last of all. See ForestApp::tickZombies (player/app_zombie.cpp).
// (24 since 2026-11-19 -- user: "the amount of zombies doesnt seem to reflect the round... on round 20 doesnt seem like
//  theres alot of zombies": /zombie's rounds put min(kZombieMax, 2 + round) up at once, and 8 held round 20 to 8)
constexpr int kZombieMax = 24;
constexpr int kZombieSlots = kZombieMax * kPlayerBodySlots;
// THE AI'S VEHICLES (user 2026-11-18: "add a sailboat to north cascades... without the player having to be in it... let a npc
// drive it.... same thing for the car.... same thing for the plane"): kAiVehMax of them, each its body and four more pieces
// (wheels, a propeller, sails) -- as the player's own (kCarSlot0 + 0..4). After the zombies', last of all. See
// ForestApp::tickAiVehicles (player/app_car.cpp).
constexpr int kAiVehMax = 5;   // (the car, the plane and THREE sailboats -- user 2026-11-18: "add 2 more sailboats to the north cascades lake")
constexpr int kAiVehSlots = kAiVehMax * 5;
constexpr int kFlyerInstances =kButterflySlots + kBirdSlots + kLakeSlots + kFlockSlots +
                                kBunnySlots + kMarchSlots + kBeeSlots + kButtonSlots +
                                kCritterSlots + kParticleSlots + kBulletSlots + kGasSlots + kEagleSlots +
                                kSliderSlots + kSwitchSlots + kCraftVoxSlots + kPlayerBodySlots + kTrophySlots +
                                kCampfireSlots + kNightEyeSlots + kSpiderSlots + kCropSlots * kCropBands + kEggSlots + kHeartSlots +
                                kHouseSlots + kCaveSlots + kCaveLifeSlots + kCaveFloraSlots + kDeckKitSlots + kBotSlots + kTorchSlots +
                                kHouseAxeSlots + kNetSlots + kBarrelSlots + kHouseDoorSlots + kCarSlots + kEditSlots + kCliffVineSlots +
                                kBridgeSlots + kZombieSlots + kAiVehSlots;
constexpr int kBunnySlot0 = kButterflySlots + kBirdSlots + kLakeSlots + kFlockSlots;
constexpr int kMarchSlot0 = kBunnySlot0 + kBunnySlots;
constexpr int kBeeSlot0 = kMarchSlot0 + kMarchSlots;
constexpr int kButtonSlot0 = kBeeSlot0 + kBeeSlots;
constexpr int kCritterSlot0 = kButtonSlot0 + kButtonSlots;
constexpr int kParticleSlot0 = kCritterSlot0 + kCritterSlots;
constexpr int kBulletSlot0 = kParticleSlot0 + kParticleSlots;
constexpr int kGasSlot0 = kBulletSlot0 + kBulletSlots;
constexpr int kEagleSlot0 = kGasSlot0 + kGasSlots;
constexpr int kSliderSlot0 = kEagleSlot0 + kEagleSlots;
constexpr int kSwitchSlot0 = kSliderSlot0 + kSliderSlots;
constexpr int kCraftVoxSlot0 = kSwitchSlot0 + kSwitchSlots;
constexpr int kPlayerBodySlot0 = kCraftVoxSlot0 + kCraftVoxSlots;
constexpr int kTrophySlot0 = kPlayerBodySlot0 + kPlayerBodySlots;
constexpr int kCampfireSlot0 = kTrophySlot0 + kTrophySlots;
constexpr int kNightEyeSlot0 = kCampfireSlot0 + kCampfireSlots;
constexpr int kSpiderSlot0 = kNightEyeSlot0 + kNightEyeSlots;
constexpr int kCropSlot0 = kSpiderSlot0 + kSpiderSlots;
constexpr int kEggSlot0 = kCropSlot0 + kCropSlots * kCropBands;
constexpr int kHeartSlot0 = kEggSlot0 + kEggSlots;
constexpr int kHouseSlot0 = kHeartSlot0 + kHeartSlots;
constexpr int kCaveSlot0 = kHouseSlot0 + kHouseSlots;
constexpr int kCaveLifeSlot0 = kCaveSlot0 + kCaveSlots;
constexpr int kCaveFloraSlot0 = kCaveLifeSlot0 + kCaveLifeSlots;
constexpr int kDeckKitSlot0 = kCaveFloraSlot0 + kCaveFloraSlots;
constexpr int kBotSlot0 = kDeckKitSlot0 + kDeckKitSlots;
constexpr int kTorchSlot0 = kBotSlot0 + kBotSlots;
constexpr int kHouseAxeSlot0 = kTorchSlot0 + kTorchSlots;
constexpr int kNetSlot0 = kHouseAxeSlot0 + kHouseAxeSlots;
constexpr int kBarrelSlot0 = kNetSlot0 + kNetSlots;
constexpr int kHouseDoorSlot0 = kBarrelSlot0 + kBarrelSlots;
constexpr int kCarSlot0 = kHouseDoorSlot0 + kHouseDoorSlots;
constexpr int kEditSlot0 = kCarSlot0 + kCarSlots;
constexpr int kCliffVineSlot0 = kEditSlot0 + kEditSlots;
constexpr int kBridgeSlot0 = kCliffVineSlot0 + kCliffVineSlots;
constexpr int kZombieSlot0 = kBridgeSlot0 + kBridgeSlots;
constexpr int kAiVehSlot0 = kZombieSlot0 + kZombieSlots;
static_assert(kBotSlots >= kPlayerBodySlots, "the bot wears a PlayerBody: as many slots as the player's");
// How tall the 3D sound slider's bar is, in 10 cm voxels -- a metre.
constexpr int kVolBarVox = 10;

// -- THE LIFE CANNOT SEE YOU (user 2026-09-29: "when Im in cinema mode, make me
//    invisible to the life. they should not detect me") ---------------------
// Set by the app each frame (App: cinema_). Every population still SPAWNS and
// recycles round the player -- that is where the world is loaded -- but none of
// them NOTICES you: no flight, no alarm, no alert, no charge, no bite, no bird
// leaving its branch, no fish darting off. Each place an animal asks "is the
// player close" asks this first.
inline bool gLifeIgnoresPlayer = false;
// SEEDS IN YOUR HAND (user 2026-12-01: "implement a mechanic where if the player is holding seeds in hand, the chicken, rooster, and chicks gravitate towards the player"): set by the app each
// frame; the chickens, the rooster and the chicks within kSeedLureM come to you unafraid -- Bunnies::seedLured
inline bool gSeedLure = false;

// ---------------------------------------------------------------------------
// RE-MESHING A DAMAGED MODEL, OFF THE FRAME THAT DAMAGED IT.
//
// MEASURED, because this was guessed at twice before it was measured. One pick
// blow on the biggest boulder costs, on the main thread:
//
//     re-mesh   38.5 ms      colTop   3.0 ms
//     fill       9.8 ms      collider 0.0 ms      -- 51 ms, every blow
//
// A frame is 16.7 ms. That is the hitch, and three quarters of it is the
// re-mesh: 3.2 million voxels walked to emit 1,081,436 triangles, to change the
// nine hundred voxels a pick took out.
//
// IT CANNOT BE MADE CHEAPER IN PLACE. Skipping blocks that cannot show a face
// was tried and measured at 36.7 -> 34.3 ms: a boulder is porous, so almost no
// block is fully interior and there is nothing to skip. Greedy-merging the
// surface would cut the triangle count several-fold and is ruled out by the
// renderer -- this engine has no textures and shades every voxel by hashing its
// own position, so a merged quad would flatten the grain it exists to show.
//
// So it moves. The volume is edited on the frame the blow lands, which is
// cheap; the mesh is built on a worker and swapped in when it is ready, one or
// two frames later. Nothing waits for it: the chunk that flies at the player is
// meshed from the SPOIL and appears immediately, so the blow still lands the
// instant it is struck -- what arrives late is only the hole, and a hole that
// appears 30 ms after the sound is not something anybody has ever noticed.
//
// A SEQUENCE NUMBER, not a lock. Blows land every 570 ms and a mesh takes 40,
// so a second job for the same rock while the first is in flight is unlikely
// rather than impossible -- and when it happens the older result is simply
// dropped, because the instance's seq has moved past it.
// ---------------------------------------------------------------------------
class Remesher {
  public:
    struct Job {
        std::pair<long long, int> key;
        std::vector<uint8_t> vol;
        int sx = 0, sy = 0, sz = 0;
        uint32_t seq = 0;
        // ...OR SPARSE: the template's solid indices and what each holds now,
        // unpacked into `vol` on the worker. See ModelTemplate::solidIx.
        std::shared_ptr<const std::vector<uint32_t>> ix;
        std::vector<uint8_t> mats;
    };
    struct Done {
        std::pair<long long, int> key;
        VoxMesh mesh;
        uint32_t seq = 0;
    };

    void start() {
        if (worker_.joinable()) return;
        stop_ = false;
        worker_ = std::thread([this] { run(); });
    }

    ~Remesher() {
        {
            std::lock_guard<std::mutex> lk(mx_);
            stop_ = true;
        }
        cv_.notify_all();
        if (worker_.joinable()) worker_.join();
    }

    void submit(Job &&j) {
        {
            std::lock_guard<std::mutex> lk(mx_);
            in_.push_back(std::move(j));
        }
        cv_.notify_one();
    }

    bool take(Done *out) {
        std::lock_guard<std::mutex> lk(outMx_);
        if (out_.empty()) return false;
        *out = std::move(out_.front());
        out_.pop_front();
        return true;
    }

    size_t pending() {
        std::lock_guard<std::mutex> lk(mx_);
        return in_.size();
    }

  private:
    void run() {
        for (;;) {
            Job j;
            {
                std::unique_lock<std::mutex> lk(mx_);
                cv_.wait(lk, [this] { return stop_ || !in_.empty(); });
                if (stop_) return;
                j = std::move(in_.front());
                in_.pop_front();
            }
            Done d;
            d.key = j.key;
            d.seq = j.seq;
            if (j.ix) {
                j.vol.assign(size_t(j.sx) * size_t(j.sy) * size_t(j.sz), mat::AIR);
                for (size_t k = 0; k < j.ix->size(); ++k) j.vol[(*j.ix)[k]] = j.mats[k];
            }
            d.mesh = meshVolume(j.vol, j.sx, j.sy, j.sz, VOXEL_M, false, nullptr, j.ix.get());
            {
                std::lock_guard<std::mutex> lk(outMx_);
                out_.push_back(std::move(d));
            }
        }
    }

    std::thread worker_;
    std::mutex mx_, outMx_;
    std::condition_variable cv_;
    std::deque<Job> in_;
    std::deque<Done> out_;
    bool stop_ = false;
};

// ---------------------------------------------------------------------------
// WHAT HAS COME LOOSE, and how much of it may be loose at once.
//
// Everything that breaks away from the static world becomes one of these: a
// chip off a rock, a bite of hillside, and -- when it is felled -- a tree. They
// are rigid bodies in PhysX and instances in the top-level structure, and the
// only thing that separates a chip from a log is its size and what happens at
// the end of its life. A chip is small enough to pick up and comes to you; a
// log is not and stays where it fell.
//
// A FIXED BAND, like the flyers above and for the same reason: a slot that
// always exists is a refit, and a slot that appears is a rebuild.
// ---------------------------------------------------------------------------
// 64 -> 128 (user 2026-09-19: "make the felled tree chunks smaller. do twice
// as small"). THE CHUNK SIZE IS NOT SET BY kFellChunkVox, it is set by this:
// a tree's piece count is min(voxels / kFellChunkVox, its share of the table)
// and the SHARE has been the binding term for every tree in the game -- a pine
// wants 98 pieces at the old target and gets 40. So halving the target alone
// would have changed nothing, and the honest way to halve the pieces is to
// double the slots they live in. v1 runs at 256 for the same reason.
//
// WHAT IT COSTS: 64 more instance descriptors (8 KB), and up to 64 more PhysX
// bodies and BLASes while a felled tree is lying uncollected. Measured in
// --oak --fell-test after the change; the tri pool is the number to watch.
// 128 -> 192, because kFellSlotsShare is 160 now and `room` is the smaller of
// that and the FREE slots -- at 128 the share could never be reached and the
// pieces would have come out big again.
// RAISED 192 -> 224 for the trunk pieces above. Every slot is a live instance
// in the TLAS, so this is frame budget spent deliberately: +32 bodies against
// kFellSlotsShare rising to 192 and kFellSlotsKeep still holding 4 back, so
// felling a tree still cannot leave the world unable to cut anything else.
// -- ...AND 384, WHICH IS THE ONLY LEVER THE TRUNK HAS ---------------------
//
// (user 2026-09-21: "the trunk of the wood is still too long and needs to be
//  broken into smaller chunks, everything else is fine" -- the third time.)
//
// SAYING THE NUMBER, because the note on kFellSlotsShare asks for it to be
// said: 224 -> 512 bodies, and 192 -> 448 of them are one tree's share.
// kFellSlotsKeep still holds 4 back and the margin over the share is 64, the
// same as it was, so felling a tree still cannot leave the world unable to cut
// anything else.
// -- 512 -> 1024, AND THE SHARE WITH IT (user 2026-09-22) -----------------
//
// "all trees should share the same mechanics. the pine tree is looking the
// best right now." The timers were already shared and measured identical; what
// was not shared was CHUNK SIZE, because `K` is capped at the tree's share of
// this table and an oak has 400k voxels against a pine's 35k. Swept, --oak
// --fell-test, median voxels per piece against the pine's 162:
//
//      512 /  448    447 pieces   median 929   5.7x the pine   drain 275 ms
//     1024 /  896    893          median 336   2.1x           drain 380 ms
//     2048 / 1792   1694          median 176   1.1x           drain 703 ms
//
// 2048 REACHES PARITY and is not taken, for two measured reasons: its drain
// overran the 2000 ms lead by 233 ms in the test, and 1694 rigid bodies per
// tree means two felled oaks fill the table. 1024 is most of the improvement
// for none of that -- +0.1 GB of video memory, the swap still 0 ms late, and
// no loud solver step in any wood.
// -- 1024 -> 2048, AND THE SHARE STAYS 896 (user 2026-09-22) ---------------
//
// "the cherry and oak trees seem to break on a delay ... every tree/object
// that breaks off the terrain is subject to a 5 second timer." --fell-live,
// three oaks felled six seconds apart in the real frame loop:
//
//     oak 1   896 pieces of    ~464 voxels
//     oak 2   115 pieces of  ~3,600          <- the 118 slots oak 1 left
//     oak 3     6 pieces of ~77,000          <- a tree that barely broke
//
// ONE BIG TREE HELD THE WHOLE TABLE FOR A MINUTE, so the next one came apart
// eight times coarser and the one after that hardly at all -- on exactly the
// two woods with trees that big. The share is not the problem (it is what makes
// an oak's chunks the size they are); the table is. At 2048 two big trees fit
// at full size inside the same minute, and past that the oldest pieces give way
// (see World::reclaimLoot). What it costs is per LIVE piece -- about 220 KB of
// video memory each by the measurement above, so ~0.2 GB more only while two
// felled oaks are lying in pieces; an empty slot is one masked-off instance.
constexpr int kDebrisInstances = 2048;
// How red a corpse piece stays once v1's half-second blink has run -- see
// corpseFade. Not zero, because zero is a grey lump of an animal lying in the
// wood, which is the one thing a corpse must never look like.
constexpr float kCorpseRedFloor = 0.55f;

// ---------------------------------------------------------------------------
// WHAT A LOOSE BODY IS MADE OF -- the one thing a tool has to know about it.
//
// A Solid says what it is by being standable or not; a body cannot, because a
// felled tree is lying down and a boulder that rolled is as well. So the body
// remembers what it was cut from, and toolTakes asks that. Three classes
// because the kit has three heads -- see Takes in render/helditem.h, which the
// first three mirror exactly.
//
// ...AND A FOURTH THAT MIRRORS NO HEAD AT ALL. A mushroom is neither stone nor
// wood, and the two things that follow from that are both things the kit cannot
// express:
//
//   * BOTH EDGED TOOLS CUT IT (user 2026-09-14: "let the axe take a chunk out
//     of the mushrooms just like the pick can"). Takes is one value per tool,
//     so a material that answers to two of them cannot be said in that enum.
//     toolTakes reads it off Swing::soft instead, which a standing cap already
//     carried from Solid::bouncy -- this is how a FALLEN one carries the same
//     fact. See looseSwing.
//
// AND THAT IS THE WHOLE OF WHAT IT SAYS. It is a MATERIAL, not a temperament:
// whether a given mushroom body is collected or left lying is Debris::scenery,
// which is set per body rather than per material. Both exist because the answer
// differs between two bodies made of the same thing --
//
//     the CHUNK a blow knocks out   tumbles, then flies to the player
//     the MUSHROOM cut off the ground   falls, and stays where it lands
//
// -- which the user separated in as many words (2026-09-14): "the chunks
// themselves obey the physics temporarily before getting absorbed from the
// player, just like it was before", against "when the mushroom breaks from the
// static terrain ... it should obey physics". An earlier pass had this enum
// answering both questions and so made the chunks uncollectable too.
// ---------------------------------------------------------------------------
enum DebrisTakes : uint8_t {
    kDebrisStone = 0,
    kDebrisWood = 1,
    kDebrisSoil = 2,
    kDebrisSoft = 3,
};
// ...AND WHAT EACH WEIGHS, kg/m^3 -- see core/physrules.h. Soft is an animal's
// piece or a mushroom: flesh, near water's own.
inline float densityOfTakes(uint8_t takes) {
    return takes == kDebrisWood ? kDensityWood : takes == kDebrisSoil ? kDensitySoil
         : takes == kDebrisSoft ? kDensityFlesh : kDensityStone;
}

// The first loose body under a ray, and the voxel of it that was struck. The
// VOXEL and not the point: re-deriving one from the other is a rounding away
// from the cell in front or the one behind -- carveModel's own note.
// A TREE STARTS TO FALL, OR MEETS THE GROUND (World::takeFellSounds) -- the app plays its crack, then stops it and
// plays the thud (user 2026-10-19: "I need a thud sound when the tree hits the ground, then which the crackling sound
// stops"). `born` names the tree (its body's bornMs) so the landing finds its crack; `heightM` picks a small tree's
// sounds from a big one's.
struct FellSound {
    Vec3 at{0, 0, 0};
    float heightM = 0.0f;
    double born = 0.0;
    int slot = -1;   // ...and its body's slot: trees felled on one frame (/fellall) share a bornMs
    bool landed = false;
    int kind = -1;   // a streamed one's kind (Solid::modelIndex -- TreeStream's), so the app can tell a mushroom from a tree
};

struct DebrisHit {
    int slot = -1;
    float t = 0.0f;            // metres from the eye
    Vec3 point{0, 0, 0};       // world
    int vox[3] = {0, 0, 0};    // in the body's own grid
    uint8_t mat = mat::AIR;
    uint8_t takes = kDebrisStone;
};

// HOW LONG IT LIES THERE BEFORE IT COMES TO YOU. v1 uses 450 ms (itself halved
// from 900); a full second was tried and was too long -- a chip that has
// settled sits there doing nothing for most of it. Half a second is enough to
// watch it come loose and not enough for it to go dead.
//
// absorbFly is v1's and is a DURATION rather than a rate: smoothstepped, so a
// chunk leaves the ground gently and arrives fast.
constexpr double kAbsorbWaitMs = 500.0;

// ---------------------------------------------------------------------------
// THE STONE A LOOSE PIECE FALLS AGAINST.
//
// A window of the DAMAGED model's own voxels, merged into boxes -- see
// scene/voxbox.h for why that and not a hull, a height field, or the whole
// model as a mesh. 32 cells is 3.2 m a side, which is a couple of hundred boxes
// through the face of a boulder and enough room for a chip to roll about in for
// the second it exists. It follows the piece: once the piece is this far from
// where its window was centred, the next few metres of stone are built.
constexpr int kWindowCells = 32;
// HOW FAR A LOOSE BODY MAY DRIFT FROM ITS COLLISION WINDOW BEFORE IT GETS A
// NEW ONE, and how many of those may be built in a frame.
//
// The window is kWindowCells voxels on a side -- 3.2 m -- so its half span is
// 1.6 m and a body at 1.0 m from the centre still has at least 0.6 m of solid
// world described around it in every direction. That margin is the point: the
// rebuild happens while the piece is still supported, not after it has already
// fallen out of the only geometry it knew about.
// ===========================================================================
// THE RULE: ANYTHING SEVERED FROM THE STATIC WORLD BECOMES A RIGID BODY.
//
// (user 2026-09-17: "whenever something breaks apart from the static terrain,
//  it becomes a rigid body. This needs to become a RULE in the codebase. no
//  matter what.")
//
// It applies to every kind of static geometry this engine has, and the list is
// closed: the TERRAIN (dig), a MODEL -- boulder, trunk, decor -- (carveModel),
// a body that is itself already loose (carveDebris), and the LEVEL
// (carveLevel). There is no fifth thing to cut.
//
// WHY IT KEEPS NEEDING TO BE RE-STATED. The rule is not enforced by the type
// system: each carve hands back a spoil cube and it is the CALLER that turns
// it into a body, so the rule is one deletable line away from being broken
// every time one of these sites is edited. It has been broken exactly that way
// three times now --
//
//   * terrain hangers were carved and never spawned (severed stone vanished);
//   * model hangers had the same bug in the model's own frame, which is the
//     one a player actually sees, on a boulder;
//   * the LEVEL's spawn line was deleted outright by a concurrent edit on
//     2026-09-17 and had to be put back -- see arrowChip.
//
// Each time the symptom was identical and is worth knowing by heart: THE HOLE
// APPEARS AND NOTHING COMES OUT OF IT.
//
// SO THE THREE THINGS THAT HOLD IT UP ARE:
//
//   1. kMinBodyVoxels == 1, below. There is no size at which a severed piece
//      is allowed to be discarded instead of embodied.
//   2. carveLevelToBody(), which fuses the carve and the spawn into one call
//      so the level path -- the one that has actually regressed -- has no
//      separate spawn line for an edit to drop.
//   3. --fire-frame, which shoots a real round at the map and fails loudly
//      with "CUT BUT NO BODY -- THE VOXELS JUST VANISHED" if voxels came out
//      and no slot was filled. That test is the regression alarm; run it after
//      touching any of this.
//
// See also the NOTHING FLOATS rule it is the other half of: that one says a
// severed piece may not hang in the air, this one says it may not disappear.
// ===========================================================================
constexpr int kMinBodyVoxels = 1;

// -- AND WHAT THE LEVEL'S HANGER SWEEP IS ALLOWED TO SPEND ----------------
//
// See dropLevelHangers. The flood asks whether a piece can reach the map's
// foundation, which for anything still attached to a building means walking
// most of that building -- so it is bounded, and a piece that exhausts the
// bound is treated as ATTACHED rather than cut loose.
//
// 24,000 voxels is 24 cubic metres of solid, which is far more than any pole,
// railing, sign or fence in the map and far less than a house. The SPAN is the
// second bound and the one that actually fires on walls: 96 voxels is 9.6 m,
// so a piece wider than that in any axis is a piece of building.
// TIGHTENED (user 2026-09-17: "things are glitching when they become rigid
// bodies"). A 9.6 m rigid body cut out of the middle of a building is going to
// intersect the building on the frame it is born, and a solver's answer to a
// body that starts penetrating is an impulse proportional to the depth -- so
// the bigger the piece, the worse it behaves. 4.8 m and 8,000 voxels still
// covers every pole, railing, sign and fence in the map, which is what a shot
// actually knocks down; anything larger is structure and is left standing.
constexpr int kLevelHangCap = 8000;
// -- 48 -> 12, AND THIS IS A DELIBERATE TRADE ------------------------------
//
// (user 2026-09-17, twice: "its breaking things vertically, it should only
//  leave the initial shot mark.")
//
// MEASURED: at 48 a round was still freeing a 2 x 2 x 25 piece -- a 2.5 m rod,
// 75 voxels -- which fell out of a wall and left the long vertical scar in the
// report. Every other guard passed it honestly: it WAS grounded before the
// shot, it IS disconnected now, and it is free-standing rather than let into
// the wall, so the embedded test cleared it too. It is a real severed object.
//
// IT IS ALSO NOT A SHOT MARK, and that is the instruction. 12 voxels is 1.2 m
// -- four times the bite's own diameter and no more -- so what a round can
// shake loose is now debris rather than architecture.
//
// WHAT THIS GAVE UP, AND WHY IT NO LONGER HAS TO (2026-09-18) ---------------
//
// (user: "on the nuketown map, the light pole is not being subject to gravity
//  when cut from the static terrain".)
//
// The note that stood here said the two requests -- "break a light pole and it
// falls" and "only leave the initial shot mark" -- genuinely pull opposite
// ways, and that this constant was the dial between them. That was wrong, and
// it was wrong in a specific way: THE SPAN WAS DOING TWO JOBS. It bounded what
// the flood may COST, and exhausting that bound was also taken as the VERDICT.
// A light pole is 34 voxels tall, so it blew the budget every time and was
// called attached without any of the guards below ever looking at it.
//
// Split the two and the trade disappears. kLevelIslandSpan is the cost bound;
// the verdict is taken afterwards, from what the piece turns out to BE. This
// constant keeps its old value and its old job -- the size of a shot mark --
// and now applies only to pieces that are still TOUCHING the map.
//
// MEASURED over the shipped map by tests/level_pole_test.cpp:
//
//                        posts dropped     600 bursts into walls
//   span as verdict        1 of 7          33 pieces, 41 voxels, worst span 9
//   island rule            7 of 7          33 pieces, 41 voxels, worst span 9
//
// Identical on walls, because everything a round shakes out of masonry is
// already tiny and already an island; the rule only ADDS the case walls do not
// produce. The 2 x 2 x 25 rod that caused the vertical scar is still refused,
// and now for a reason that does not depend on a threshold: it touches the
// wall it sits against, so it is not an island, and its span is over this.
constexpr int kLevelHangSpan = 12;
// -- WHAT A FLOOD MAY COST, WHICH IS NOT THE SAME QUESTION -----------------
//
// 4.8 m, which is what the span was before it was pressed into service as a
// verdict. Big enough to hold any post, sign or railing in the map whole;
// small enough that a flood escaping into a building still stops quickly, with
// kLevelHangCap behind it for the case that runs sideways instead of up.
//
// A piece that exhausts THIS is still treated as attached, for the reason the
// cap's own note gives: leaving a big piece standing is the status quo, cutting
// a house loose because a flood ran out of budget is a building falling out of
// the world.
constexpr int kLevelIslandSpan = 48;
// HOW SOLID A SEVERED PIECE HAS TO BE TO SURVIVE AS ONE BODY -- see the split
// in dropLevelHangers. Voxels over the bounding box that holds them.
//
// 0.45 is the line between a fragment whose convex hull IS the fragment and one
// whose hull is mostly the air around it. A solid brick is 1.0; an L-bracket is
// about 0.5; a thin rail running corner to corner of its own box is under 0.1,
// and a hull of that is a wedge of solid map.
constexpr float kHullFillOk = 0.45f;
// HOW MUCH OF A SEVERED PIECE MAY STILL BE TOUCHING THE MAP BEFORE IT COUNTS
// AS PART OF IT -- see the test in dropLevelHangers.
//
// A pole standing in the open has air on every side and one contact under its
// foot: a few per cent. A strip let into a wall touches that wall down its
// whole length: a third of its voxels or more. 0.15 sits well clear of both,
// and the failure it chooses is the safe one -- a thing left standing rather
// than a wall taken apart.
constexpr float kEmbeddedFrac = 0.15f;
// HOW FAR OFF THE AIM LINE A FRUIT MAY BE AND STILL BE THE ONE YOU MEANT --
// see takeFruitAlong.
//
// 0.9 m is a little over two fruit widths. That sounds slack and is not: this
// is asked at the IMPACT FRAME OF A SWING, a quarter of a second after the
// button went down and with the view carried by the animation, so the aim it
// judges is not the aim the player took. The nearest fruit still wins, so a
// wide gate costs nothing where there is only one.
constexpr float kFruitAimM = 0.9f;
// ...and how many separate pieces one shot may free. A round cuts a hole with
// two sides; more than a few components coming loose from one bite means the
// flood is finding things the shot did not cause.
constexpr int kLevelHangMax = 4;
// ...and how big a gap under the map is a gap the voxeliser LEFT rather than
// one that is there on purpose. See seatLevelOnItsFoundation, which found
// every house in nuketown hovering 20 cm over its own lawn.
constexpr int kLevelSeatVox = 4;

constexpr float kWinRecentreM = 1.0f;
constexpr int kWinRebuildsPerFrame = 2;

constexpr float kWindowFollowM = 0.8f;

// Granite, near enough. It matters: mass and inertia are what make a chip
// settle like a rock rather than drift like a prop, and PhysX derives both from
// this and the hull's volume.
constexpr float kStoneDensity = 2600.0f;

// See the note where the hull is built: the convex hull of a digital sphere
// bulges past the voxels it was made from, and a body born penetrating gets
// pushed.
constexpr float kHullShrink = 0.95f;

// HOW FAR THE DRAWN SHIVER LEANS. Six degrees: enough to read as a stone that
// has not finished moving, small enough that it never looks like the piece is
// somewhere it is not. See the note where it is applied.
constexpr float kWobbleRad = 0.105f;

// UNDER THIS MANY VOXELS A MODEL IS RE-MESHED ON THE SPOT. Measured: a 220,000
// voxel rock meshes in 4.7 ms and a 1,530 voxel one in 0.1, while the 3.2
// million voxel boulders take 38.5 -- so the line is drawn where the work stops
// fitting in a frame, and everything under it keeps the simpler path and no
// latency at all.
constexpr size_t kInlineMeshVox = 400000;


// ---------------------------------------------------------------------------
// FELLING A TREE.
//
// THE COARSENESS IS MEASURED, not chosen. A pine is 31,000 solid voxels in a
// 71 x 264 x 69 box, and greedily merging those at their own 10 cm gives 10,758
// boxes -- a branchy model merges badly, and no dynamic body wants ten thousand
// shapes. The same tree at 40 cm cells is 630 boxes and at 60 cm is 276. So the
// collider is built at 40 cm and coarsened again if that still comes out too
// heavy, which for the biggest birch (105,000 voxels) it does.
constexpr float kFellCellM = 0.4f;
constexpr size_t kFellMaxBoxes = 420;

// A FELLED TREE COLLIDES AS ITS TRUNK, AND AS NOTHING ELSE.
//
// The collider was the whole model coarsened to kFellCellM, marking a cell
// solid if ANY voxel fell in it. That is the right rule for a boulder, which is
// dense; a tree is a thin trunk inside a huge sparse canopy, and it turned that
// canopy into a nearly solid cone -- MEASURED at 3.8 to 5.7 times the volume of
// the wood, and hundreds of tonnes of it.
//
// Requiring a fill fraction helped and did not fix it. The headless trace (see
// App::runFellTest) showed why: a cone still cannot LIE DOWN. Once the tree is
// over, a large part of that shape is under the terrain, the solver pushes it
// out every step, and the energy goes into spin -- 0.79 rad/s at the landing,
// then 0.99, 1.13, 1.34, 1.64, until the tree tumbled out of the world at
// 28 m/s. A body gaining angular velocity while lying on the ground is a body
// being fed energy by its own contacts.
//
// So the collider is the TRUNK: the cells inside the model's own base footprint
// -- what measureCollider already measures as the part that meets the ground,
// offset included, so it follows a birch's trunk out from under its leaning
// crown. That is a long thin column of boxes, which is what a felled tree is:
// it lies flat, it penetrates shallowly, and it settles. The canopy is not
// given to the solver at all, and branches that pass through the ground are
// what branches do when a tree comes down on them.
constexpr float kFellFillFrac = 0.15f;
// ...AND HOW DENSE A CELL OF PURE CANOPY HAS TO BE TO COUNT AS ONE.
//
// THE CROWN IS BACK IN THE COLLIDER, and the note above says why it was left
// out, so this says why that had to change. MEASURED with --fell-test's new
// sink column: with the wood alone, 5717 of a felled pine's 64377 voxels came
// to rest UNDER THE GROUND -- 8.9% of the tree, the deepest 2.02 m down. That
// is the whole crown ploughed into the hillside, and it is what "the tree clips
// through the terrain" is. Nothing was holding it up, because a felled conifer
// does not rest on its trunk: it rests on its BRANCHES, with the trunk held
// clear of the ground.
//
// A HIGHER BAR THAN THE WOOD'S, and that is the part that keeps the old
// warning honest. The recorded failure was a convex HULL of the whole tree --
// "a fat cone that cannot lie down" -- and the way not to rebuild that is to
// take only the parts of the canopy that are actually DENSE. At this fraction
// the inner crown, where the branches are, gives boxes; the wispy outer needles
// do not, and a needle passing a few centimetres into a bank is not what
// anybody means by clipping.
//
// THE FALL IS UNAFFECTED. The trace shows 0.0% of the tree inside the ground at
// every step of the topple -- PhysX's linear CCD was never the problem here --
// so this changes only where the thing comes to rest.
constexpr float kFellCrownFrac = 0.25f;
// How far past the base footprint the trunk collider reaches, so it is a log
// rather than a wire. Never below this, for a sapling with a 2-voxel stem.
constexpr float kTrunkPadM = 0.20f;


// AND SO IS THE SEVER TEST. A flood fill from the model's bottom rows says what
// is still connected to the ground, and it is run after every axe blow -- so it
// runs on a COARSE grid: 20 cm cells cost between 0.02 and 0.79 ms on the trees
// here, and the same fill at 10 cm would be eight times that on the frame a
// blow already re-meshes and rebuilds a structure.
constexpr int kSeverCell = 2;   // voxels per cell
// ...EXCEPT ON A SMALL MODEL, which is flooded at the voxel. (user 2026-09-27:
// "cutting a mushroom off from the stem, it should fall, but it just floats".)
// "Coarse in the safe direction" means one more blow for a tree -- but on a
// fly agaric the thing a 20 cm cell bridges is the hanging ring or a gill one
// voxel from the stem stub below the cut, and no blow ever takes that away:
// measured on the old cap cut mid-stem, 1,695 voxels truly loose and 0 coarse
// cells. At 10 cm a model this size floods in well under a millisecond.
constexpr size_t kSeverFineVox = size_t(512) * 1024;
// Below this a model's dense walks are already cheap -- see solidIndexOf.
constexpr size_t kSparseMinVox = size_t(1) << 20;
inline int severCellFor(int sx, int sy, int sz) {
    return size_t(sx) * size_t(sy) * size_t(sz) <= kSeverFineVox ? 1 : kSeverCell;
}

// ...AND HOW MUCH OF IT HAS TO COME AWAY BEFORE IT IS A FELL RATHER THAN A
// NICK. Measured on the real models: a glancing blow leaves 0% of the tree
// disconnected and a cut through the trunk leaves 99%, so anything in the
// middle of that range works and none of it is delicate.
constexpr float kFellFraction = 0.40f;

// ...OR, FOR SOMETHING WITHOUT A TRUNK, simply enough of it to see. A boulder
// undercut at the base sheds a piece that is a small fraction of the rock and
// is still a rock hanging in the air.
//
// THIS WAS SIXTEEN CELLS -- about a tenth of a cubic metre -- AND A BRANCH FELL
// STRAIGHT THROUGH THE GAP. The old floor was reasoned about boulder flecks,
// where "you could not see the difference anyway" is true. It is not true of a
// branch: a two-metre limb fifteen centimetres thick is 0.045 m3, about seven
// cells, so it was under the floor. fellTree declined to give it a body, the
// hanger sweep only looks in a box around the bite, and nothing else removes
// it -- so a severed branch HUNG IN THE AIR. Reported twice.
//
// Four cells is about a thirty-centimetre cube. That is above a fleck and
// below any limb worth the name, which is the whole range that has to be
// separated here. The debris band is still protected: what this floor is for
// is stopping three stray voxels from each taking one of the sixty-four slots,
// and three voxels is well under four cells.
//
// THE RULE THIS SERVES: anything that can be broken off the static grid is
// subject to gravity. There is no size at which floating becomes acceptable --
// only a size below which the piece should be REMOVED rather than given a body
// of its own.
constexpr int kMinLooseCells = 4;

// Green timber. Roughly what a living conifer weighs once it is wet.
constexpr float kTimberDensity = 750.0f;
// a crown's voxel weighs this much of its species' solid wood (limbs, twigs, needles in a 10 cm cube of mostly air -- the
// test fir's crown ~20% of its 24 t, as a conifer's is): physics.bat's felled trees (pinegen::pgGreenDensity)
constexpr float kCrownSolidFrac = 0.08f;

// How hard it is pushed off the stump. Small on purpose: the fall is gravity
// acting on a twenty-six metre lever, and this only has to break the standing
// equilibrium -- see Physics::nudgeSpin.
constexpr float kFellNudge = 0.25f;   // rad/s
// -- ...AND IT KEEPS LEANING UNTIL IT IS COMMITTED ------------------------
//
// (user 2026-09-20, twice: "if trees are connected to each other, the dont
//  fall" and then "the trees are stilling hanging on other trees".)
//
// THE SECOND REPORT WAS NOT A COLLISION. The window filter was measured doing
// its job -- 27 to 45 neighbouring trees cut out of a felled pine's collider
// and none left in -- and all four test fells came down free. What is left is
// the SHAPE OF THE START, and the trace says it plainly:
//
//     0 ms  0.0d    500 ms  1.2d    1000 ms  3.2d    1500 ms  6.8d
//
// For the first second and a half the tree does not visibly move. A player who
// has just cut through a trunk and watches it stand there reads that as caught
// on its neighbours, and says so -- which is exactly what happened.
//
// IT IS AN INVERTED PENDULUM AND THE DAMPING WINS THE OPENING. Gravity's torque
// about the butt is proportional to the LEAN, so at zero lean it is zero; and
// the tree body carries setAngularDamping(0.55), which exists to stop the
// tumbling this file has been bitten by before. Between the two, the one-shot
// kFellNudge of 0.25 rad/s is damped away before gravity is big enough to take
// over. The measured 1.2 degrees at half a second is a quarter of what that
// nudge alone should have given.
//
// SO THE ASSIST IS AN ACCELERATION, APPLIED ONLY WHILE IT IS STILL UPRIGHT.
// Past kFellCommitUp gravity is winning on its own and this stops, so the
// middle and end of the fall -- including the over-rotation this engine
// already has -- are untouched. It buys the opening second and nothing else.
// V2_FELL_LEAN overrides it, for the same reason V2_SHATTER_BURST exists: the
// tree --fell-test picks is not the same tree twice, so both arms of a tune
// have to run in one build.
// MEASURED, on two pinned pines, pitch and `top` at 4.5 s:
//
//     off    80d / 0.21   and  35d / 0.58   <- pine 33 still in the air
//     0.35   82d / 0.21   and  77d / 0.28
//     0.55   88d / 0.10   and  82d / 0.28   <- both flat, neither over-rotates
//     0.90  121d / 0.51   and  76d / 0.23   <- pine 11 goes past centre and
//                                              bounces: top 0.14 -> 0.59
//
// 0.55 is the largest value that gets both trees DOWN inside the five seconds
// without tipping one over its own crown. Above it the assist is no longer
// breaking an equilibrium, it is throwing the tree.
constexpr float kFellLeanAcc = 0.55f;    // rad/s^2, while still near vertical
constexpr float kFellCommitUp = 0.94f;   // cos ~20 degrees: past this it is away
// ...AND IF IT IS STUCK THERE, HARDER -- see the lean assist in updateDebris.
// "Stuck" is turning slower than kFellStuckW; the push grows by kFellLeanRamp
// for every second of that, up to kFellLeanMax, and resets once it moves.
constexpr float kFellStuckW = 0.05f;     // rad/s
constexpr float kFellLeanRamp = 1.5f;    // rad/s^2 per stuck second
constexpr float kFellLeanMax = 4.0f;     // rad/s^2
// ...how its spin is smoothed before it is judged, and how long it may be
// stuck before it is sent downhill instead.
constexpr float kFellStuckTau = 0.3f;    // s
// ...and how far one that is still stuck after being turned is lifted clear.
constexpr float kFellUnjamM = 0.3f;
constexpr float kFellTurnS = 1.0f;
// -- WHAT GETS ALL OF THE ABOVE: ANYTHING LEFT BALANCED ON ITS CUT ----------
//
// (user 2026-09-23: "EVERYTHING that breaks from the static environment should
//  obey the same rules. theres shouldnt be seperate mechanics for seperate
//  objects.")
//
// The hinge, the lean and the stuck-escalation above were a TREE's, gated on
// modelKind == 0. What they are actually for is a body standing on a cut too
// narrow for it -- in equilibrium, and one PhysX will leave standing for ever.
// So the gate is that, asked of the shape of whatever was cut: the height of
// its centre of mass over the cut, against the half-width of its footing.
//
// THREE, because of kFellCommitUp. A body with its centre of mass three
// half-widths up tips past its own balance point at atan(1/3) = 18 degrees,
// which is inside the 20 the lean pushes through -- so the lean always carries
// it over. Anything squatter is stable where it lands, and pushing it would
// only ever reach the "stuck" branch and start lifting it: exactly the hop a
// cut cactus was doing, which is how this was found. Measured shapes:
// see the "fell     balance" line fellTree prints.
constexpr float kToppleRatio = 3.0f;
// How deep a footing is read, in voxels: the cut face and a little above it,
// so one stray voxel on the face does not decide the width.
constexpr int kToppleFootRows = 3;

// ---- WHAT COUNTS AS HAVING THE GROUND DUG OUT FROM UNDER YOU --------------
//
// How far a placement's base may stand above the ground before it is standing
// on air. A model is SUNK into the terrain when it is placed and its underside
// is a staircase against a height field, so a centimetre or two either way is
// meshing rather than daylight. Same 15 cm the rooted-tree probe calls level.
constexpr float kUndermineTolM = 0.15f;
// How far below a column's generated top the walk looks for stone before
// calling it a shaft. 6.4 m is deeper than any bite the pick can take.
constexpr int kUndermineDepthVox = 64;
// How far from a blow to go looking for something the blow undermined. A big
// boulder's centre can be ten metres from the hole its edge is standing over.
constexpr float kUndermineReachM = 24.0f;

// HOW FAR UNDER THE GROUND THE WHOLE OF A FELLED BODY HAS TO BE before it is
// treated as having gone through the world rather than as resting in a hollow.
// A trunk lying in a dip has its underside below the ground at the corners of
// its own bounding box every frame; nothing that is still partly above the
// surface is ever touched.
constexpr float kUnderWorldM = 0.5f;

// ---- EVERYTHING NEARBY IS SOLID, AND THIS IS WHAT THAT COSTS --------------
//
// "I saw a tree clip into a rock when it felled." It did, and it had to: a
// felled tree was given ONE 3.2 m cube of stone to fall against, built at its
// stump the moment it came down and never moved again -- see buildWindow, which
// is right for a 30 cm chip and useless for a 26 m trunk. Everything past that
// cube was empty air to the solver.
//
// So a falling body is given the models around it as real colliders: each one's
// own voxels, coarsened to this cell and merged into boxes, placed by the
// instance transform. MEASURED per model at 0.4 m -- the same cell the falling
// side uses, so the two are described at one resolution: 808 boxes for the
// largest boulder in the set, 696 for the next, 630-754 for a pine, 167 for a
// mid rock, 7 for a small one. A dozen of those is a few thousand shapes, which
// is a static actor PhysX carries without noticing.
constexpr float kStaticCellM = 0.4f;
// How much of a cell has to be wood before a standing tree is solid there. The
// boulder rule -- "any voxel" -- turns a canopy into a filled cone, and a
// felled trunk would come to rest on a needle. Same fraction the falling side
// uses on itself.
constexpr float kStaticFillFrac = 0.15f;
// The ceiling on one window. Past this the window has been asked for somewhere
// impossible -- a clearing packed with big rock -- and a partial collider is
// still a collider.
constexpr size_t kStaticMaxBoxes = 6000;
// -- THE GROUND A FELLED BODY CARRIES WITH IT -- see buildSolidWindow -------
//
// Sampled every kFellGroundStep voxels rather than per column: a 15 m window
// is 150 columns square and one box each would be 22,500 before merging. Four
// voxels is 40 cm, which is finer than anything a 26 m trunk can notice, and
// the run-merge along x takes the usual hillside down to a few dozen boxes.
//
// A METRE THICK, and that is a ceiling as much as a floor: deep enough that
// nothing at rest can be pushed through it, shallow enough that a body which
// is ALREADY buried is not sealed under a slab it can never climb out of.
constexpr int kFellGroundStep = 4;
constexpr float kFellGroundThickM = 1.0f;
// How hard a shot bulb's pieces leave, in metres per second. Enough to read as
// breaking rather than as one object falling, small enough that no fragment is
// thrown across the room -- see takeLevelBulbNear.
constexpr float kBulbBurstMs = 1.0f;
// How far past a body's own bounds the window reaches, and how far inside those
// bounds the body may travel before it is rebuilt. The gap between the two is
// what stops a rebuild every frame.
constexpr float kStaticPadM = 3.0f;
// HOW FAR BELOW ITSELF A WINDOW WILL REACH FOR THE GROUND -- see
// buildSolidWindow's reachGround. Enough for the butt of a felled oak resting
// on its crown; past it, falling out of the window and being given a new one
// is the better answer than a window that is mostly empty air.
constexpr float kWinGroundReachM = 30.0f;
// -- HOW BIG A BODY MAY BE AND STILL BE TREATED AS A CHIP ------------------
//
// (user 2026-09-18: "when things become rigid bodies on nuketown, they fall
//  endlessly and glitch out on the floor".)
//
// A chip gets a FIXED 3.2 m window of static world centred on it (kWindowCells)
// and a floor clamp that holds its ORIGIN half its own height above the ground.
// Both are right for something a few voxels across and both fail for anything
// long, in the two ways the felled-tree path was built to avoid:
//
//   * the body is wider than the window that is supposed to hold it up, so its
//     ends have no collider and it sinks through the floor;
//   * the clamp pins its origin at half-height, which for an upright 3.4 m post
//     is 1.7 m -- so it is held in the sky and fights the solver there.
//
// MEASURED, before this existed: of seven light poles cut loose, two were still
// falling after four seconds and the other five "settled" 1.5 to 2.4 m above
// the floor, which is the clamp holding them, not the ground.
//
// 1.6 m is the window's half-span. Anything longer than that cannot fit inside
// its own collider with room for the floor underneath, so it takes the same
// route a felled tree does: a window sized to its BOUNDS, rebuilt when it
// leaves them, and no origin clamp at all.
constexpr float kLongBodyM = 1.6f;
// How many cells a side buildSolidWindow may sample the LEVEL over. A 3.4 m
// post padded by kStaticPadM asks for a 9.4 m cube, which is 830,000 samples on
// the frame the post is cut -- so it is capped, and the cap is what the body
// can actually reach before its window is rebuilt around it.
constexpr int kLevelWinCells = 96;

// ---- AND THE GROUND ITSELF LEAVES NOTHING HANGING ------------------------
//
// How far around a bite to look for terrain the bite cut loose. A hole is a
// 30 cm sphere, so anything it disconnects is within a voxel or two of it and
// this is generous; the cost is a flood over the box, once per blow.
// MEASURED before it existed: 55% of dig sites left terrain standing on air,
// 448 voxels over 300 sites, the worst site 26.
constexpr int kHangBoxVox = 13;

// -- WHEN A LOOSE PIECE IS AN OBJECT RATHER THAN LITTER ---------------------
//
// (user 2026-09-17: "audit the game for floating objects".)
//
// 27 voxels is a 3x3x3 block, 30 cm on a side. Under that a piece is a needle
// cluster, a leaf, a chip of bark -- things the .vox author drew as separate
// islands and that no player has ever pointed at. At or over it, it is
// something with a shape you can see hanging in the air.
//
// NOT A LICENCE TO LEAVE THE SMALL ONES. kMinBodyVoxels is still 1 and every
// severed voxel still becomes a body. This is the AUDIT's line, so a report can
// say "four hundred needles" and "one branch" in different columns instead of
// adding them up into a number that means nothing.
constexpr int kFloatPieceVox = 27;

// ===========================================================================
// THE FLOAT WATCH -- the layer that asks again.
//
// (user 2026-09-17: "I need you to audit the game for floating objects ... we
//  have attempted this multiple times and it is not working ... create a
//  mechanic layer for this ... then when a floating voxel is detected, turns
//  into a rigid body.")
//
// IT IS NOT AN AI AND IT DOES NOT NEED TO BE. The question "is this piece of
// geometry still joined to the ground" has an exact answer -- a flood fill --
// and the only reason this engine kept getting it wrong is that it was asking
// in the wrong PLACE and at the wrong TIME. Both of those are cheap to fix and
// neither wants a model.
//
// WHAT WAS ACTUALLY BROKEN, measured by --float-sweep on the shipped build:
// hollow a room under a hillside, cut a ring through the crust around it, and
// 26,431 voxels of ground -- a disc seven metres across -- hang in the air for
// ever. Every existing sweep missed it, for two reasons that compound:
//
//   1. THEY ARE BOXES, AND THE BOX IS SMALLER THAN THE PIECE.
//      dropTerrainHangers floods 2.7 m (kHangBoxVox 13). dropModelHangers
//      floods a box round the bite. Both call anything touching the wall
//      "held from outside", which is the right call for a box that small and
//      is wrong for every piece bigger than one.
//   2. THEY RUN ONCE, IN THE FRAME OF THE BLOW, AND NEVER AGAIN. A piece
//      correctly called "held from outside" is never reconsidered when the
//      thing holding it is cut ten seconds later, because the later blow
//      floods a box that no longer contains the earlier piece. A player takes
//      a hillside apart over a hundred blows and no single one of them ever
//      sees what the hundred did.
//
// SO THIS ASKS AGAIN, BIGGER, AFTERWARDS, AND ON A BUDGET. A region marked
// dirty by an edit is re-flooded at kFloatRegionVox -- 9.6 m, wide enough to
// hold the piece that defeated the box -- some thousands of cells per frame,
// across as many frames as it takes. The piece falls a fraction of a second
// after it was cut free rather than in the same frame, which is not a
// compromise: it is what a hillside giving way looks like.
//
// IT DOES NOT REPLACE THE PER-BLOW SWEEPS. They are still the fast path and
// they still catch the ordinary case in the frame it happens. This is the
// backstop that catches what they cannot see, and the two do not conflict:
// anything they already dropped is air by the time this looks.
// ===========================================================================

// HOW WIDE THE WATCH LOOKS.
//
// 128 voxels is 12.8 m, and the margin is the point rather than the width. The
// measured failure is a 7.4 m disc -- 80 voxels -- and at 96 that left four
// voxels of slack a side, so a region centred anywhere but dead on the piece
// clipped it, the piece touched a wall, and the wall rule (correctly) declined
// to judge it. MEASURED: at 96 the second look converged at two spawns in four
// and never at the other two, because the centroid of a CLIPPED piece is not
// the centroid of the piece.
//
// At 128 an 80-voxel piece has 24 voxels of slack a side, which is more than
// the 12 a dedupe cell can be off by -- so one re-centre always lands it. The
// cost is the CUBE of this and it is not free: 2.1 M cells against 884 k. What
// makes that affordable is that the sampler works by COLUMN (16,384 of them,
// not 2.1 M voxels) -- see stepFloatSample.
constexpr int kFloatRegionVox = 128;

// HOW FAR APART TWO EDITS HAVE TO BE TO EARN THEIR OWN LOOK. A pick swing is
// ten blows in one spot and they all want the same region; snapping the dirty
// point to a 2.4 m grid collapses them into one job.
constexpr int kFloatDedupeVox = 24;

// HOW MANY REGIONS MAY BE WAITING. Past this the oldest is dropped -- a player
// digging continuously is always generating work, and a queue that grows
// without limit is a queue that never gets to the thing they just did.
constexpr int kFloatQueueMax = 24;

// HOW LONG A REGION HAS TO BE LEFT ALONE BEFORE IT IS WORTH LOOKING AT.
//
// (user 2026-09-17: "when shoveling the ground causes glitches in the terrain
//  ... whenever Im hitting the meshed terrain, it glitches out.")
//
// MEASURED: a hundred shovel bites over five metres queued ELEVEN jobs and
// cost 455 FRAMES of flooding -- 0.58 ms on every one of them, spikes of
// 4.7 ms -- to discover that a hillside is connected to itself. Eleven floods
// of the same ground, because the bites were 2.4 m apart and each one claimed
// its own region.
//
// THE ANSWER ONLY MATTERS ONCE THE DIGGING STOPS. Nothing can be hanging while
// you are still cutting, and anything that is will still be hanging in half a
// second. So a dig pushes the region's start time out instead of starting it,
// and a player holding the button down pays NOTHING until they let go -- which
// is exactly the moment the cost stopped being felt.
//
// 400 ms is about three bites at the swing rate: long enough to swallow a burst
// and short enough that a piece falls while you are still looking at the hole.
constexpr double kFloatSettleMs = 400.0;

// THE FRAME BUDGET, in columns sampled and cells flooded per step. Both were
// set so one step stays near a tenth of a millisecond on the measured region;
// see --float-sweep, which prints what a whole job costs.
constexpr int kFloatSampleCols = 700;
constexpr int kFloatFloodCells = 70000;

// HOW BIG A PIECE OF THE FALLING SLAB ONE BODY IS.
//
// EVERY BODY IN THIS ENGINE IS A CONVEX HULL -- see the note in
// dropLevelHangers -- so a seven-metre disc handed over whole would be a
// seven-metre lens, and the volume its hull invents is ground that is still
// there. Diced into 3.2 m cubes each body is nearly its own bounding box, the
// hull tells no lies, and a slab that comes apart as it falls is what a
// collapsing hillside actually does.
constexpr int kFloatDiceVox = 32;

// AND HOW MANY OF THOSE ONE PIECE MAY SPEND. kDebrisInstances is 64 for the
// whole world; one collapse must not take all of them, or nothing else in the
// game can break until it is cleaned up.
//
// ALL OF A PIECE OR NONE OF IT, AND THAT IS NOT A PREFERENCE. The first cut of
// this capped the SPAWN at six dice and then carved the whole component, so a
// 26,431-voxel lid left the world as 13,806 voxels of rigid body and 12,625
// voxels of nothing at all. That is the vanishing bug this entire rule exists
// to answer, rebuilt from scratch inside the thing built to enforce it -- see
// the RULE block over kMinBodyVoxels, which has now been broken three times by
// three different routes.
//
// So the slots are counted BEFORE anything is spawned or carved. Not enough
// free, or more dice than one piece may have: nothing happens, the region goes
// back on the queue, and the ground stays where it is until the pool drains.
// Still standing is recoverable. Deleted is not.
constexpr int kFloatDicePerPiece = 24;

// ...and how many PIECES one frame may deal with, so a collapse that frees a
// dozen of them is spread out rather than spent in one step.
constexpr int kFloatPiecesPerStep = 2;

// HOW A VOXEL IS MARKED ONCE THE TWO FLOODS HAVE RUN. 0 is the answer that
// matters: nothing reached it, so it is standing on nothing.
constexpr uint8_t kFloatGrounded = 1;   // the floor of the region reaches it
constexpr uint8_t kFloatOutside = 2;    // only a side wall does -- see stepFloatFlood

// ...AND HOW MANY SECOND LOOKS ONE REGION MAY ASK FOR. A cut hillside can
// present several ambiguous masses at once and each one is a whole job; two is
// enough for every case measured and stops a pathological region from filling
// the queue with itself.
constexpr int kFloatRecentreMax = 2;

// ...and WIDER for a model, because a model's flood is pure array work while
// the terrain's evaluates several octaves of noise per column. MEASURED over
// 1,224 blows on the real models, voxels left hanging per blow: 6.2 with no
// sweep at all, 1.6 at 13, 0.6 at 19, 0.3 at 25, 0.0 at 33 -- and the cost is
// the cube of it, so 33 is fifteen times the work of 13 to catch the last
// needle. 19 is where that curve stops being worth paying.
constexpr int kHangBoxModelVox = 19;

constexpr double kAbsorbFlyMs = 672.0;
// Above this many voxels a piece is scenery rather than loot: it stays where it
// landed until it is broken down. 600 in v1, measured against what a felled
// pine actually yields.
//
// ...UNLESS IT IS A PIECE OF A TREE YOU FELLED, which carries Debris::loot and
// is exempt. See shatterFelled for the argument -- it is v1's.
constexpr int kAbsorbSize = 600;

// ---------------------------------------------------------------------------
// WHAT A FELLED TREE BREAKS INTO -- see World::shatterFelled.
//
// THE TARGET SIZE OF A PIECE, and it is v1's number twice over: 350, itself
// halved from 700 ("we need smaller chunks to absorb by the player"), and then
// measured against what a felled pine actually yields. It is a TARGET -- the
// piece count is bounded by the free debris slots, so a big tree in a busy
// scene comes apart into fewer, bigger pieces rather than losing any of itself.
// HALVED 2026-09-19 with the pool doubling above -- both are needed, and
// neither does anything on its own.
constexpr int kFellChunkVox = 175;
// ...AND WHAT A CUT PLANT BREAKS INTO, which is a twentieth of that. A wheat
// stalk is about twenty voxels tall and shares no face with its neighbours,
// so anything near the tree's size gives one body per strand and no smaller.
// See the chunkVox note on World::shatterFelled.
// -- ...AND FOUR, WHICH IS TWICE AS MANY AGAIN -----------------------------
//
// (user 2026-09-21: "break the wheat into smaller chunks. double the small
//  chunks of the wheat".)
//
// The count is `min(voxels / this, the slot share)`, so halving the target
// doubles the pieces for as long as the share is not the binding term -- and
// for a cut tuft, which is a few hundred voxels against a 192-slot share, it
// never is. Eight put two or three pieces in a stalk; four puts five or six.
constexpr int kWheatChunkVox = 4;
// ...AND HOW LONG A PIECE MAY BE, in voxels of its own bounding box.
//
// v1's, and its own report: "the birch is leaving these long trunks in tact".
// A bole is a few voxels across, so the only direction a seed inside it can
// grow is ALONG the trunk and the quota comes out as a rod -- measured 4 x 56 x
// 7, aspect 14, against a median longest axis of 16. This is the FLOOR of the
// bound; shatterFelled raises it with the cube root of the quota, because a
// piece of a 460k-voxel oak has twenty times the volume v1's pieces had and 22
// voxels of box cannot hold one at any density.
constexpr int kFellChunkSpan = 22;
// ...AND THE SAME FLOOR FOR WOOD, HALVED. A bole spends its whole box
// allowance on length because that is the only way a seed inside it can
// grow -- see the woodSpan note in shatterFelled. Foliage keeps 22.
constexpr int kFellChunkSpanWood = 11;
// HOW NEAR YOU HAVE TO BE TO COLLECT ONE. v1's absorbR, 26 voxels -- "collected
// by walking up to it, not from across the map" -- DOUBLED to 52 on 2026-09-23
// with every other absorb reach ("anything that can be absorbed by the player,
// double the absorption distance"; see kPickupM). A chip cut by a tool keeps
// kAbsorbAnywhere, because swinging a tool puts you beside what you hit.
constexpr float kFellLootReachM = 5.2f;
// ...AND A KILL'S MEAT IS WALKED ONTO (user 2026-10-12: "currently when killing life, the red chunks are
// dissapearing?"): at the felled tree's 5.2 m every piece of a kill made from beside it flew into the player half a
// second later -- the chunks "disappeared" before they had landed. A meat piece is taken only once it lies still on
// the ground, the player has been out of this reach since it was born (Debris::meatLeft, the drops' leaveFirst rule),
// and they then come within it.
constexpr float kMeatReachM = 2.0f;
// ...AND HOW MANY SLOTS ARE HELD BACK FROM THE BREAK. A tree takes every slot
// it is offered, and a world in which nothing else can be cut loose until the
// pieces are collected is a world where the NOTHING FLOATS rule quietly stops
// being enforceable. Four is enough for a swing's spoil and a hanger or two.
constexpr int kFellSlotsKeep = 4;
// ...AND HOW MUCH OF THE POOL ONE TREE MAY TAKE.
//
// MEASURED, --fell-test: without this an oak came apart into SIXTY pieces and
// there are sixty-four slots in the world. Every tree does, whatever its size,
// because the piece count is `min(voxels / kFellChunkVox, free)` and even a
// pine wants 115 -- so the first tree felled emptied the table and the second
// could not break at all until its chunks were collected.
//
// v1 met none of this: it has 256 slots and its biggest tree is a fifth of
// these oaks, so `free` was never the binding constraint there. Here it always
// is, which makes it a SHARE rather than a limit -- a tree may have this many
// and the rest of the world keeps the remainder. Two trees felled back to back
// still both break (the second gets what is left, which is v1's own bargain:
// fewer, bigger pieces rather than losing any of itself), and a third waits for
// you to collect something, which is the honest answer and the one the player
// can act on.
// DOUBLED 80 -> 160 ("can you reduce the fellen tree chunk size in half").
//
// THE CHUNK SIZE IS NOT kFellChunkVox, which is a FLOOR. A felled oak is
// 416,281 voxels and this is what actually caps the piece count, so the size
// of a piece is count / this -- about 5,200 voxels at 80 and 2,600 at 160.
// Halving the size is doubling the count, and the floor never binds on a tree
// this size.
//
// IT PAYS FOR ITSELF IN THE SPREAD. Twice the pieces is twice the
// makeLooseBody work, which was already half the 270 ms stall -- so this lands
// together with the deferred emit (see shatterQueue_), which is what stops
// that work happening on one frame.
// -- 320, AND EVERYTHING ELSE WAS MEASURED AND FOUND NOT TO BE A LEVER -----
//
// (user 2026-09-21: "the trunk of the wood is still too long".)
//
// THE SEED SPLIT IS NOT A SIZE KNOB, and this is the measurement that settles
// it. kFellLeafSeedCap swept on one pinned oak, wood seeds against the wood
// pieces' longest edge:
//
//     cap 160   83 wood pieces   edge p50 36  p90 42  max 60
//     cap 120  110               edge p50 33  p90 42  max 56
//     cap  90  131               edge p50 33  p90 41  max 53
//     cap  60  151               edge p50 33  p90 40  max 53
//
// Nearly doubling the wood's seeds moved the typical wood chunk by THREE
// VOXELS. The reason is in the same report: each run's wood voxel total rises
// with the seed count (198k -> 364k) while voxels-per-piece stays at 2,400 --
// which IS `cap`. Every piece is capped at `count / K` whatever it is seeded
// on, so reallocating seeds changes WHICH pieces sit on wood and never how big
// one is.
//
// AND A QUOTA ON A THIN TRUNK IS A LENGTH. A bole is about eight voxels
// across, so a 2,400-voxel piece of one has nowhere to go but along it -- 48
// voxels, which is the 3.6 m the report measures. No span, no seeding and no
// ordering can make that piece shorter; only a smaller quota can, and the
// quota is count/K.
//
// SO K, AND K IS THIS NUMBER. Measured on the pinned oak, the wood pieces'
// longest edge in voxels:
//
//     192 slots   p50 36   p90 42   max 60      <- 3.6 m typical, 6.0 m worst
//     320         p50 26   p90 33   max 51
//     448         p50 23   p90 30   max 36      <- 2.3 m typical, 3.6 m worst
//
// The WORST case is where it shows: the 6 m splinter is gone, and the band
// p50..max closes from 36..60 to 23..36, which is also the honest answer to
// "are all the pieces consistent".
//
// IT IS VERY NEARLY FREE IN TIME. The shatter went 93 ms at 192 chunks to 99
// at 448 -- the partition is per-VOLUME, not per-chunk, and the bodies are
// already built a few a frame off the break (see shatterQueue_).
//
// WHAT IT COSTS, said plainly: 288 more debris slots, each able to hold a
// piece's voxels, its mesh, its BLAS and a PhysX actor, all of which sit in
// the TLAS. That is the memory the note over kDebrisInstances is about, and it
// is the whole price of this. The leaves come down with it -- they share the
// quota -- which is the direction "the leave chunks are fine" was happy in.
//
// THE PINE DOES NOT USE IT. At 36k voxels its count is set by kFellChunkVox
// long before the share binds, so it stays at 218 pieces either way.
constexpr int kFellSlotsShare = 896;
// -- WHAT THE CROWN GETS, HELD AT WHAT IT ALREADY HAD -------------------------
//
// (user 2026-09-20: "break them up more. the leave chunks are fine".)
//
// The share above went 160 -> 192 to buy smaller trunk pieces, and every one of
// those extra slots is meant for WOOD. Dealing seeds by voxel count alone would
// hand most of them back to the crown, which is four times the bole and was
// never the complaint. So the leaf seeds are dealt at the density they had at
// the OLD cap and wood takes the whole remainder: leaves stay ~101 pieces and
// wood goes ~59 -> ~91, which is a third off the length of a trunk chunk
// without touching the half that was already right.
constexpr int kFellLeafSeedCap = 160;
// -- WHEN IT BREAKS -------------------------------------------------------
//
// IMPACT IS THE FALL BEING ARRESTED and v1 spends sixty lines on detecting it
// precisely. This engine does not have to: it already knows when the tree has
// LANDED, because that is what arms the topple hinge (Debris::tipArmed, cleared
// in updateDebris on the frame the descent stops). So the test here is the
// cheap half -- the hinge has fired and the body has since gone quiet.
//
// A DWELL, NOT A FRAME. Contacts and velocity flicker on a trunk rolling to
// rest, and one quiet frame mid-topple must not fire this.
constexpr double kFellCalmMs = 400.0;
// ===========================================================================
// ...BUT THE BREAK IS THE IMPACT, AND GOING QUIET IS ONLY THE FALLBACK.
//
// (user 2026-09-19: "make it happen right on impact with the ground. it seems
//  a bit delayed. it only seems to break when it is still. this is wrong. it
//  needs to break the moment of impact.")
//
// v1 HAD ALREADY MEASURED THIS AND ITS NOTE READS LIKE THE REPORT: "AFTER that
// the body creeps and rolls for another 10-15 s at 2-3.5 vox/s, which is why
// waiting for it to go quiet broke the tree a quarter of a minute after the
// player watched it land." Our own --fell-test trace says the same thing --
// a pine that landed at 5.0 s slid 79 m down an RMNP slope and did not go
// quiet until 11.4 s.
//
// AN IMPACT IS THE FALL BEING ARRESTED, expressed as a FRACTION of the body's
// OWN peak fall speed rather than an absolute -- so the test scales with how
// far the thing had to drop and a trunk resting on its stump never arms it.
// v1's numbers, converted from its 10 cm units:
//
//     fellHitVy   8 vox/s   -> 0.8 m/s    it has to have really fallen
//     fellHitFrac 0.4                     arrested = under 40% of its peak
//     fellHitMs   60 ms                   "the arrest is ONE FRAME wide"
//
// v1 measured the arrest at one frame (-40.51 -> -2.91 m/s between consecutive
// frames) and cut its own dwell from 200 ms to 60 for exactly this ask. It is
// not zero only so a single glitched frame cannot fire it.
constexpr float kFellHitVy = 0.8f;
constexpr float kFellHitFrac = 0.4f;
constexpr double kFellHitMs = 60.0;
// ...AND WHAT SEPARATES THE TWO ARRESTS A FELLED TRUNK MAKES.
//
// It seats on its own CUT FACE while still bolt upright, and lands on the
// TERRAIN once it has leaned over. Both are arrests and only the second is the
// one the player watches. v1: "MEASURED first ground contact happens at up =
// 0.41 on a tree that bounced and at -0.15 on one that did not -- both far
// under 0.9." So while the trunk's own +Y is within ~26 degrees of vertical
// the peak is thrown away and nothing can arm; past that it is off its stump
// and whatever stops it now is the ground.
//
// v1 ALSO REQUIRES ITS TOPPLE DRIVE TO BE RUNNING and v2 has no drive -- the
// hinge here is a single nudge applied on the frame it lands (see tipArmed).
// The tilt alone is the part that carries the argument, and using it by itself
// means a trunk the hinge never rolled is still covered.
constexpr float kFellTiltUp = 0.9f;
// ...AND v1's "AT LEAST ONE CONTACT" IS NOT NEEDED HERE, WHICH TOOK MEASURING.
//
// v1's impact test also requires a recent contact (its b.cT stamp) and v2 keeps
// no such stamp on a debris body. Two gates were tried in its place and both
// were dropped, because the thing they were written to exclude does not exist:
//
//     "the fall speed dips mid-topple, so the arrest fires in the air"
//
// IT DOES DIP, ENORMOUSLY -- traced, 2.96 -> 7.07 -> 2.08 -> 7.00 m/s over four
// half-seconds -- AND THE BODY IS NOT IN THE AIR AT THOSE MOMENTS. Reading the
// positions beside the speeds settles it: at the 2.08 the trunk had moved 6 cm
// in half a second and stayed there for three more, hung up on its neighbours
// at 42 degrees. A body in free fall under gravity only ever speeds UP, so an
// arrest is a contact by construction and nothing else has to say so.
//
// THE GATE THAT WAS TRIED AND MEASURED WRONG was "how far the top still has to
// come down, as a fraction of the tree's own height" -- clean on flat ground
// (0.60 falling against 0.08 at rest) and useless on a slope, because a 25 m
// trunk lying across a hillside spans nine metres of relief and still reads
// 0.56 with every part of it resting. It blocked a real landing and pushed that
// tree back onto the calm fallback at 13.6 s, which is the report it was meant
// to fix. Recorded here so it is not re-derived.
//
// WHAT STOPS A FALSE ARREST AT THE START is what v1 uses: the peak has to reach
// kFellHitVy before anything can arm, and kFellTiltUp throws the peak away for
// as long as the trunk is still standing on its own cut face.
// ===========================================================================
// ...and a floor under the whole thing, so a tree cut at the base -- which has
// nothing to fall and is quiet on frame two -- still goes over first.
constexpr double kFellMinMs = 900.0;
// THE BACKSTOP. A trunk wedged on its neighbours never settles and never
// breaks; v1 hit exactly this ("I knocked down a birch tree and it did not
// break") and its cover expired at 15 s. A tree that breaks late is a far
// better answer than one that never does.
constexpr double kFellBreakMs = 20000.0;
// ===========================================================================
// ...AND NONE OF THE ABOVE DECIDES IT ANY MORE. IT IS A CLOCK.
//
// (user 2026-09-20: "the trees are not breaking into chunks consistently" ->
//  "can you have the trees break on a timer instead? make it a 5 second timer
//  from the moment it breaks from the static terrain" -> "apply the 5 second
//  timer to everything that breaks from the static terrain".)
//
// THE INCONSISTENCY WAS THE TRIGGER, and the whole of the block above is why.
// Three conditions raced -- an impact test, a quiet test and a backstop -- and
// each of them is a question about the WORLD rather than about the body: how
// fast was it falling, what did it land on, is it upright, has it stopped. A
// tree that slid 79 m downhill, one that hung up on its neighbours at 42
// degrees and one that was cut flush with the ground all gave different
// answers, and the measured spread was 3.5 s to 13.6 s to never. Every one of
// those readings was correct about the physics and none of them was the
// behaviour anybody wanted.
//
// A CLOCK HAS NO SUCH CASES. Five seconds from the moment the body left the
// static world, every time, whatever it landed on or failed to land on. It is
// also the only version of this that cannot be wrong about a tree that never
// comes to rest at all, which is the case the backstop existed for.
//
// AND IT IS FROM BIRTH, NOT FROM LANDING. `bornMs` is stamped when the body is
// created -- the frame the axe cut through, or the frame a blow severed it --
// which is exactly "the moment it breaks from the static terrain". Nothing has
// to detect an impact for that to be true.
constexpr double kBreakAfterMs = 5000.0;
// HOW LONG BEFORE THAT THE PIECES START BEING BUILT -- see the trigger in
// updateDebris and the hold in drainShatterQueue.
//
// LONGER THAN THE WORST DRAIN, which is what makes the wait the same for every
// tree: one that finishes early simply waits for the clock.
//
// MEASURED at 1200: birch 0 ms late, pine 0, oak 17, **cherry 167**. The
// biggest trees were still overrunning it, and a lead that is too short shows
// up as exactly the complaint it was meant to fix.
//
// -- AND 2000 WAS TOO SHORT IN THE GAME, WHILE --fell-test SAID 0 ms LATE ----
//
// (user 2026-09-22, twice: "the cherry and oak trees seem to break on a
//  delay. ... every tree/object that breaks off the terrain is subject to a
//  5 second timer".)
//
// THE DRAIN IS BUDGETED PER FRAME, SO ITS LENGTH IN GAME TIME IS FRAMES x
// FRAME TIME. --fell-live, the same fell inside the real frame loop, measured
// an oak's 896 pieces at 81 frames. 2000 ms holds 81 frames only above 40 fps;
// at a full-screen 30 fps that is 2.7 s, and the tree stood whole for most of a
// second past its five. The pine needs about 20 frames and fits at any rate,
// which is why only the big woods were late. --fell-test could never see it:
// its frames are a fixed sixtieth of a second with nothing else in them.
//
// SO THE WORK STARTS AT THE CUT. Nothing was gaining from the wait -- the
// pieces are built hidden and re-placed against the tree's pose at the swap
// (see revealShatter), so it does not matter how far the tree moves while they
// are made -- and five seconds holds 81 frames down to 16 fps. A chop into the
// trunk while they are being made starts them again (see cancelShatter), and
// a drain that is still behind near the end spends more of each frame to catch
// up (see kShatterBudgetMaxMs).
constexpr double kShatterLeadMs = kBreakAfterMs;
// HOW MANY CELLS A PIECE TAKES PER ROUND OF THE SHATTER'S SEEDED FLOOD.
// See the burst note in shatterFelled: one-at-a-time is a cache pattern,
// not a rule, and sixteen is the same growth rate at a grain the machine
// can hold. Raising it further trades piece evenness for locality.
constexpr int kShatterBurst = 16;
// What counts as still, in m/s and rad/s. Above either of these the dwell
// restarts. PhysX puts a settled body to sleep and then answers nothing at all,
// which is the same fact by a shorter route -- see the velocityOf test.
constexpr float kFellCalmLin = 0.30f;
constexpr float kFellCalmAng = 0.35f;
// The chunk arrives at the chest, not at the eye -- 12 voxels under it.
constexpr float kAbsorbY = -1.2f;
// -- HOW CLOSE YOU HAVE TO BE FOR A CHIP TO COME TO YOU ---------------------
//
// (user 2026-09-15: "dont have the chipped chunk caused by the arrow get
// absorbed by the player. only when the player is close enough".)
//
// v1's ARROW_ABSORB_R, which is 16 voxels, and v1's note is worth having in
// full because it took that engine several passes: the radius started at 30 --
// three metres, WIDER than an ordinary chunk's -- and that is backwards. "A
// piece knocked off from across the clearing should be no easier to collect
// than one you cut standing over it."
//
// A SWING NEEDS NO GATE AND DOES NOT GET ONE. Chipping with a tool puts you
// within arm's reach of the chip by construction, so every chip in the game
// until now flew to the player and that read correctly. A SHAFT breaks that
// assumption and is the only thing that does: it knocks a piece off something
// twenty-five metres away, and the piece then sailed the whole way back. So
// the default stays "no gate" and the arrow states its own reach -- see
// Debris::absorbR.
//
// DOUBLED to 3.2 m on 2026-09-23 with every other absorb reach -- see kPickupM.
// It is also the radius a stuck arrow is taken back from (takeStuckNear).
constexpr float kArrowAbsorbM = 3.2f;
// The sentinel for "from anywhere", which is every chip a tool makes.
constexpr float kAbsorbAnywhere = 1e9f;

// ...AND THE OTHER END OF THE SAME DIAL: NEVER, HOWEVER CLOSE YOU STAND.
//
// (user 2026-09-17: "in the fps map, dont have the player absorb the chunks
//  caused by the bullet. just leave them there.")
//
// A RADIUS OF ZERO IS NOT THIS, which is why it is a named sentinel rather
// than 0.0f. The reach test is `dist2 <= absorbR * absorbR`, and at zero that
// is still true for a chip lying exactly under the player -- so a piece shot
// out of a wall you then walk onto would vanish, once in a while, for no
// reason anybody could see. Negative cannot be reached by a squared distance.
constexpr float kAbsorbNever = -1.0f;

// HOW LONG A PIECE SHOT OUT OF THE LEVEL LIES THERE.
//
// (user 2026-09-17: "have them be removed after 100 seconds.")
//
// Between the two that already exist and deliberately so: kDebrisLifeMs is 30 s
// -- the lifetime of something you were going to walk over and pick up, which
// these are not any more -- and kFelledLifeMs is half an hour, which for the
// rubble of a firefight is a map that fills with litter and never empties.
constexpr double kLevelChipLifeMs = 100000.0;
// -- ...AND WHAT MAY BE RETIRED TO MAKE ROOM FOR A BIGGER PIECE -----------
//
// (user 2026-09-18: "the pole just deleted itself".)
//
// THERE IS NO CONSTANT HERE, AND ONE WAS TRIED. See World::makeRoomForBodies:
// what a severed piece may evict is anything NO BIGGER THAN ITSELF, which
// scales by construction. A fixed 32-voxel line looked ample against a
// radius-1 chip and measured wrong -- the pool does not fill with chips, it
// fills with 40-to-74-voxel fragments shaken out of the walls, none of which
// the line would have allowed to be retired.
// Nothing loose lives forever. A piece too big to absorb still stops being a
// rigid body eventually, or a morning's chopping is a thousand live actors.
// HOW SMALL A PIECE IS NOT WORTH BEING A PIECE.
//
// v1's "a lone voxel is still not a chunk", applied where a body comes apart
// rather than where one is born: the rim of a bite clips a stray voxel across a
// gap, and without a floor every third blow on a log would spend one of the
// sixty-four debris slots on a speck the size of a thumbnail. Eight voxels is
// eight cubic decimetres.
constexpr int kMinPieceVox = 8;

// -- WHEN A TRUNK IS CUT THROUGH ENOUGH TO GO OVER --------------------------
//
// (user 2026-09-17: "when cutting down a tree, the top half just floats.
//  theres something in the middle blocking it?")
//
// IT WAS ONE VOXEL. Measured with --float-sweep on an oak: 703,068 voxels in
// the model, and after twenty-six landed axe blows exactly ONE of them left
// across the cut row. The sever test is pure connectivity, so that one voxel
// is a six-connected bridge and the whole crown counts as attached -- by the
// letter of the test, correctly. The renderer draws the hole the axe made, the
// tree stands on a thread, and "something in the middle" is that thread.
//
// CONNECTIVITY IS THE WRONG QUESTION FOR A TRUNK. A real tree is felled by
// cutting until the HINGE is too thin to hold, not until the last fibre parts,
// and that is what these two say.
//
// RELATIVE TO HOW THE TREE WAS DRAWN, which is the part that has to be right.
// A pine trunk is about 0.3 m through, so its rows are only a few dozen voxels
// to begin with -- an absolute threshold would fell a birch the moment it
// loaded. bornHinge is the narrowest row the model has UNDAMAGED, and the rule
// is a fraction of that.
constexpr float kHingeFrac = 0.25f;   // a quarter of the trunk left = it goes over
// ...and a floor, so a tree drawn with a naturally thin row does not qualify on
// the frame it appears. Four voxels is 4 cubic decimetres of wood.
constexpr int kHingeFloorVox = 4;
// HOW MUCH HAS TO BE STANDING ON THE HINGE before this is worth firing. A twig
// snapping off the bottom of a sapling is not a felling.
constexpr long kHingeAboveVox = 400;

constexpr double kDebrisLifeMs = 30000.0;

// A FELLED TREE IS NOT DEBRIS. Half an hour of it lying where it fell, rather
// than the thirty seconds a chip gets -- it is scenery now, and scenery that
// blinks out while you are looking at it is worse than scenery that was never
// there. It still goes eventually: a debris slot is a fixed band of 64 and the
// wood is endless.
// -- ONE MINUTE, NOT HALF AN HOUR -----------------------------------------
//
// (user 2026-09-19: "double check that the fallen debris on the ground gets
//  cleaned up and removed in 60 seconds after starting".)
//
// IT DID NOT. This was 1,800,000 ms -- thirty minutes -- so a felled log, the
// eighty chunks it breaks into and every severed piece of scenery stayed where
// they fell for the rest of the session. The chips have always been 30 s
// (kDebrisLifeMs); this is the run that never expired in practice.
//
// It covers the FELLED tree, its chunks and `scenery` (a severed cap), which
// is the whole of what "fallen debris on the ground" means -- see the two
// reads of it, one in the chunk spawn and one in the sweep.
constexpr double kFelledLifeMs = 60000.0;
// -- ...AND WHEN A PIECE MAY FALL ASLEEP -------------------------------------
//
// (user 2026-09-21: "when cutting down a tree my screen started lagging".)
//
// A loose body is born with sleeping switched OFF, because a chip is collected
// half a second after it comes loose and one that freezes mid-wobble in that
// window reads as broken -- see Physics::addChunkBody, where that is written
// down and is correct. What it did not anticipate is FOUR HUNDRED AND FORTY
// EIGHT of them at once: kFellSlotsShare went 160 -> 448 on 2026-09-21 to make
// the chunks smaller, and a single felled tree now hands PhysX that many
// permanently-awake CCD bodies, with 8/4 solver iterations, for the full
// kFelledLifeMs -- lying still on the ground for most of it.
//
// THE WOBBLE IS OVER LONG BEFORE THE MINUTE IS. Two seconds is past every
// bounce a piece has in it and still well inside the life it goes on to have,
// so the threshold is handed over THEN rather than at birth: the first two
// seconds behave exactly as they did and the other fifty-eight cost nothing.
// A sleeping body wakes on contact, so walking into one is unchanged.
//
// The threshold is PhysX's mass-normalised kinetic energy, the same units the
// other actors in physics.h are set in: 0.05 there, a tenth of that here so a
// piece has to be genuinely still rather than merely slow.
constexpr double kDebrisSettleMs = 2000.0;
constexpr float kDebrisSleepThresh = 0.005f;
// -- ...BUT A TREE'S PIECES ARE A PILE, AND A PILE SLEEPS AS ONE --------------
//
// (user 2026-09-22: "the cherry and oak trees are significantly delayed".)
//
// PhysX puts an ISLAND to sleep -- every body touching every other -- only
// when all of them are under the threshold at once, and a felled tree's pieces
// are one island. At the chip's 0.005 an oak's 896 never got there: 860 still
// awake at fifteen seconds, the solver paying for all of them every step.
// 0.05 is the number addCompoundBody gives the felled trunk itself, and at it
// the whole pile goes to sleep about six seconds after the break (measured,
// pinned oak, 864 awake -> 0 in one step at 11 s). A sleeping piece still
// wakes on contact.
constexpr float kLootSleepThresh = 0.05f;

// ...AND WHAT HAS BEEN PUT DOWN. Eight, which is the JS engine's own cap on
// dropped items, reserved for the same reason every other band here is: an
// update may not change how many instances there are, so the slots exist from
// the first build whether or not anything has been thrown.
constexpr int kDropInstances = 16;
// ...the NINTH is the bot's rifle (fps.bat's fight, 2026-11-09: "spawn a bot into the scene with an ar") -- a held
// model standing in the world, as a dropped one is; Drops uses the first kDropSlots (8) of them
constexpr int kBotGunDrop = 8;
// ...and the next seven the team deathmatch's fighters' (player/app_team.cpp, 2026-11-14: "a 4v4 team mode")
constexpr int kTeamGunDrop0 = 9;
static_assert(kMaskWorld == uint8_t(MASK_WORLD), "ray masks disagree with the shader");
// THERE IS NO LID, and the shader is written on that assumption: it takes the
// hit point as the surface (kWaveSwellM == 0). Water meshed any higher than
// the waterline stands proud of its own beach -- see VoxelTerrain::waveVoxMax.
static_assert(v2::VoxelTerrain::kWaveVoxMaxDefault == 0,
              "the water lid is back; the tracer assumes there is none");
static_assert(kMaskHeld == uint8_t(MASK_HELD), "ray masks disagree with the shader");
static_assert(kMaskGround == uint8_t(MASK_GROUND), "ray masks disagree with the shader");
static_assert(kMaskShadow == uint8_t(MASK_SHADOW), "ray masks disagree with the shader");
static_assert(kMaskBackdrop == uint8_t(MASK_BACKDROP), "ray masks disagree with the shader");
static_assert(kMaskCamOnly == uint8_t(MASK_CAMONLY), "ray masks disagree with the shader");

// ---------------------------------------------------------------------------
// THE STAGING RING (2026-09-27): chunk vertices and indices go up through one
// persistently-mapped upload buffer instead of RenderContext::updateBuffer.
//
// After the slab heap took the compaction drain out of the worst frames of a
// flight, what was left was UPLOAD: one frame spent 28 ms in updateBuffer for a
// single detail chunk (~8 MB of positions and indices). updateBuffer stages
// through Falcor's upload heap, which makes a fresh buffer for an allocation
// past its page size -- an allocation on the frame, which is the stall this
// engine keeps meeting. A ring allocates once, at the first build.
//
// A range is live from the epoch it was recorded in until the fence has passed
// that epoch; retire() drops finished ranges from the front. Anything that does
// not fit (the load's prime asks for 48 chunks a frame) falls back to
// updateBuffer, which is correct, merely slower.
// ---------------------------------------------------------------------------
// (256 MB since 2026-11-15, the streaming core: 128 held two or three frames of a flight's uploads and no more -- a
//  re-base alone sends 120-150 MB of the trees' descs -- and what does not fit takes updateBuffer's slow road. It is
//  the upload heap: system memory, not the card's)
inline constexpr uint64_t kUpRingBytes = 256ull << 20;
struct UploadRing {
    ref<Buffer> buf;
    uint8_t *ptr = nullptr;
    uint64_t cap = 0, head = 0;
    struct Live { uint64_t off, len, epoch; };
    std::deque<Live> live;

    bool init(const ref<Device> &device, uint64_t bytes) {
        buf = device->createBuffer(bytes, ResourceBindFlags::None, Falcor::MemoryType::Upload);
        if (!buf) return false;
        buf->setName("v2::stagingRing");
        ptr = static_cast<uint8_t *>(buf->map());
        cap = ptr ? bytes : 0;
        return ptr != nullptr;
    }
    void retire(uint64_t deviceDone) {
        while (!live.empty() && live.front().epoch <= deviceDone) live.pop_front();
        if (live.empty()) head = 0;
    }
    // (the case the old test let through, counted: each one was live data handed out again)
    static void byteFull() {
        static uint64_t k = 0;
        ++k;
        if ((k & (k - 1)) == 0)   // (1, 2, 4, 8 ... -- it is common: a full ring at a re-base)
            std::printf("upload ring: an alloc would have filled it to the byte -- refused (%llu so far)\n", (unsigned long long)k), std::fflush(stdout);
    }
    // Space for `n` bytes, or false. Live ranges are [tail, head) around the ring.
    bool alloc(uint64_t n, uint64_t epoch, uint64_t *off) {
        if (!ptr) return false;
        n = (n + 255) & ~uint64_t(255);
        if (n == 0 || n > cap) return false;
        uint64_t start = head;
        if (!live.empty()) {
            const uint64_t tail = live.front().off;
            // NEVER FILLED TO THE LAST BYTE (user 2026-11-14 "game crashed" -- DEVICE REMOVED, HUNG in a structure
            // build, only in a re-base frame and only sometimes): a wrapped range that ended EXACTLY at the tail left
            // head == tail, which the next alloc read as "not wrapped" and handed out [tail, ...) -- the oldest live
            // range, still to be copied by the GPU. A re-base sends ~400 MB through this 128 MB ring in one frame, the
            // one frame that fills it to the byte; the descs the build read were then whatever came after. Strict
            // below: a full ring refuses (updateBuffer takes it), it is never mistaken for an empty one
            if (head >= tail) {
                if (start + n > cap) {   // wrap to the front, below the tail
                    if (n == tail) byteFull();
                    if (n >= tail) return false;
                    start = 0;
                }
            } else if (head + n >= tail) {
                if (head + n == tail) byteFull();
                return false;
            }
        } else if (start + n > cap) {
            start = 0;
        }
        live.push_back({start, n, epoch});
        head = start + n;
        *off = start;
        return true;
    }
};

// ---------------------------------------------------------------------------
// THE BUILDS' SCRATCH, AS A RING IN VIDEO MEMORY (2026-10-02).
//
// UploadRing's bookkeeping over a DEVICE-LOCAL, unordered-access buffer that
// nothing maps. A structure build's scratch is written by that build and read
// by nothing after it, so a range is free the moment the fence passes the
// epoch it was recorded in -- the same life the staging ring's ranges have.
// See recordBuild for why this replaced scratchPool_ on the streaming path.
// ---------------------------------------------------------------------------
struct DeviceRing {
    ref<Buffer> buf;
    uint64_t cap = 0, head = 0;
    struct Live { uint64_t off, len, epoch; };
    std::deque<Live> live;

    bool init(const ref<Device> &device, uint64_t bytes, ResourceBindFlags flags, const char *name) {
        buf = device->createBuffer(bytes, flags, Falcor::MemoryType::DeviceLocal);
        if (!buf) return false;
        buf->setName(name);
        cap = bytes;
        return true;
    }
    void retire(uint64_t deviceDone) {
        while (!live.empty() && live.front().epoch <= deviceDone) live.pop_front();
        if (live.empty()) head = 0;
    }
    bool alloc(uint64_t n, uint64_t epoch, uint64_t *off) {
        if (!buf) return false;
        n = (n + 255) & ~uint64_t(255);
        if (n == 0 || n > cap) return false;
        uint64_t start = head;
        if (!live.empty()) {
            const uint64_t tail = live.front().off;
            if (head >= tail) {   // (strict, as UploadRing::alloc: a ring full to the byte is not an empty one)
                if (start + n > cap) {
                    if (n >= tail) return false;
                    start = 0;
                }
            } else if (head + n >= tail) {
                return false;
            }
        } else if (start + n > cap) {
            start = 0;
        }
        live.push_back({start, n, epoch});
        head = start + n;
        *off = start;
        return true;
    }
};

// ---------------------------------------------------------------------------
// COMPACTED STRUCTURES LIVE IN SLABS, NOT IN A BUFFER EACH (2026-09-27).
//
// (user: "there seems to be some hitching ... when flying for example".)
//
// Measured on a flight: every one of the ten worst frames was the compaction
// drain, 25-98 ms, and the known cost inside it is ALLOCATION -- finishCompact
// made a new committed D3D12 buffer for every chunk it compacted, and with the
// far ring a flight compacts hundreds a second. (The optimisation pass of
// 2026-09-23 already named this: "a BLAS result buffer create at 48 ms ... the
// fix would be sub-allocation from a reserved heap".)
//
// So compacted structures are placed in 64 MB slabs, first fit at the 256-byte
// alignment D3D12 requires of an acceleration structure. A range goes back on
// the free list only once the device has certainly finished every frame that
// could have traced it: freed at epoch E, reusable when the fence has passed
// E + 1 (the frame that freed it rebuilt its TLAS without it; see reclaim).
// The heap is shared-owned, so a Blas outliving the World's other members
// still returns its range to something that exists.
// ---------------------------------------------------------------------------
struct AsSlabHeap : std::enable_shared_from_this<AsSlabHeap> {
    // -- WHAT LIVES IN A SLAB, BY HOW LONG IT LIVES (2026-10-08, user: "go ahead and
    //    do all 4" -- item 2) --------------------------------------------------------
    // The transient split (below) left every lasting structure in one class: a near
    // chunk's ground, a far chunk's, a chunk's blades and the grass disc's patches --
    // and the patches are re-cut every 2.5 m, the far ring turns over twice as fast
    // as the near one, so the near chunks' slabs ended up as swiss cheese of short-
    // lived holes: 750 MB empty inside the slabs after 80 s running in the pines, 0
    // slabs handed back. A range only goes in a slab of its own class now (a wholly
    // empty slab changes class), so a class's slabs drain together as the ring moves
    // on and can be handed back (World::defragAs). V2_SLAB_CLASS_OLD=1 is one
    // lasting class again, for A/B.
    static constexpr int kClsLasting = 0;     // loose pieces, flyers, held models, the horizon
    static constexpr int kClsTransient = 1;   // uncompacted structures, freed when compacted
    static constexpr int kClsNear = 2;        // a near chunk's ground
    static constexpr int kClsFar = 3;         // a far chunk's ground
    static constexpr int kClsGrass = 4;       // a chunk's blades, the grass disc's patches
    static constexpr int kClasses = 5;
    static bool classOld() {
        static const bool o = std::getenv("V2_SLAB_CLASS_OLD") != nullptr;
        return o;
    }
    struct Slab {
        ref<Buffer> buf;
        uint64_t size = 0;
        std::map<uint64_t, uint64_t> free;   // offset -> length
        bool transient = false;              // holds uncompacted structures -- see alloc
        uint8_t cls = kClsLasting;           // ...and in general, which class -- see kClsNear
        bool whole() const { return buf && free.size() == 1 && free.begin()->first == 0 && free.begin()->second == size; }
        uint64_t freeBytes() const {
            uint64_t t = 0;
            for (const auto &kv : free) t += kv.second;
            return t;
        }
    };
    ref<Device> device;
    const uint64_t *epoch = nullptr;   // World::epoch_, read when a range is freed
    std::vector<Slab> slabs;
    struct Pending { int slab; uint64_t off, len, epoch; };
    std::vector<Pending> pending;
    static constexpr uint64_t kSlab = 64ull << 20;
    static constexpr uint64_t kAlign = 256;
    uint64_t live = 0;

    // WHAT alloc COSTS, for --stats ("asheap"): the free-list scan, and a
    // slab made in the middle of a frame (2026-10-04 pass: a flight's worst
    // frames were 24-68 ms of "result", which is this function).
    struct Cost {
        size_t allocs = 0, creates = 0, spares = 0;
        double scanMs = 0.0, scanWorstMs = 0.0, createMs = 0.0, createWorstMs = 0.0;
        // World::defragAs: structures copied out of emptying slabs, and slabs given back
        size_t moved = 0, handedBack = 0;
        uint64_t movedBytes = 0, handedBackBytes = 0;
        double defragMs = 0.0, defragWorstMs = 0.0;
    };
    Cost cost;

    // -- SPARE SLABS, MADE ON A THREAD OF THEIR OWN (2026-10-04 pass) ---------
    // A 60 m/s flight made 103 slabs mid-run, 350 ms of createBuffer on the
    // main thread, worst 64 ms -- every one of the flight's worst frames ("blas
    // ... result 24-68 ms"). Creating a committed buffer is free-threaded in
    // D3D12 and Falcor's createBuffer touches nothing shared without initial
    // data, so the slab is made ahead, off the frame: the first time the heap
    // has to grow, it orders kSpares, and each one taken orders its
    // replacement. Nothing is held spare until the heap has grown once, so a
    // walk that never outgrows the load's headroom pays no VRAM for it.
    // V2_SLAB_SYNC=1 is the old in-frame path, for A/B.
    static constexpr int kSpares = 2;
    std::mutex spareMu;
    std::vector<ref<Buffer>> spare;   // under spareMu
    std::atomic<int> making{0};
    static bool sparesOff() {
        static const bool off = std::getenv("V2_SLAB_SYNC") != nullptr;
        return off;
    }
    ref<Buffer> takeSpare() {
        std::lock_guard<std::mutex> lk(spareMu);
        if (spare.empty()) return nullptr;
        ref<Buffer> b = std::move(spare.back());
        spare.pop_back();
        return b;
    }
    void topUpSpares() {
        if (sparesOff()) return;
        int have = 0;
        {
            std::lock_guard<std::mutex> lk(spareMu);
            have = int(spare.size());
        }
        for (int want = kSpares - have - making.load(); want > 0; --want) {
            making.fetch_add(1);
            std::thread([self = shared_from_this()] {
                ref<Buffer> b = self->device->createBuffer(kSlab, ResourceBindFlags::AccelerationStructure,
                                                           Falcor::MemoryType::DeviceLocal);
                if (b) {
                    b->setName("v2::blasSlab");
                    std::lock_guard<std::mutex> lk(self->spareMu);
                    self->spare.push_back(std::move(b));
                }
                self->making.fetch_sub(1);
            }).detach();
        }
    }

    // -- THE UNCOMPACTED STRUCTURES IN SLABS OF THEIR OWN (2026-10-06 lows
    //    pass, user: "implement all 4" -- item 1, VRAM headroom) ------------
    // A chunk's uncompacted structure is up to 32 MB and lives a few frames;
    // its compacted copy is ~a third of that and lives as long as the chunk.
    // First fit over ONE list mixed them: the big short-lived range left a big
    // hole between long-lived ones, the next uncompacted range needed a big
    // hole again, and the heap grew while 600-865 MB sat free in slivers (the
    // asfree line, every 9 m/s run). Now a `transient` range only goes in a
    // transient slab and a lasting one only in a lasting slab -- a WHOLLY
    // EMPTY slab changes sides -- so the transient slabs empty out whole as
    // the compactions finish and World::shedVram can hand them back. (Handing
    // them back every 2 s while playing was tried: 2.3 GB of slabs released
    // and made again over a run, the same 97 at the end -- the free space is
    // in the LASTING slabs, holes left by the chunks behind you.) The free-list
    // scan also got 4x cheaper (468 -> 114 ms a run): a transient range no longer
    // walks every lasting slab's slivers. V2_SLAB_MIXED=1 is the old single list.
    static bool mixedOld() {
        static const bool m = std::getenv("V2_SLAB_MIXED") != nullptr || std::getenv("V2_LOWS_OLD") != nullptr;
        return m;
    }
    static bool firstFitOld() {   // V2_SLAB_FIRSTFIT=1: alloc's old first-fit order, for A/B
        static const bool f = std::getenv("V2_SLAB_FIRSTFIT") != nullptr;
        return f;
    }
    // `cls` (kClsNear ...) picks the class; -1 is transient or lasting by the flag.
    // `avoid` is a slab not to use (the one being emptied -- World::defragAs), and
    // `noGrow` refuses rather than adding a slab (a move that would grow the heap
    // is not worth making).
    bool alloc(uint64_t want, int *slabOut, uint64_t *offOut, bool transient = false, int cls = -1, int avoid = -1,
               bool noGrow = false) {
        if (mixedOld()) transient = false;   // (V2_LOWS_OLD=1: this pass's three changes off, for A/B)
        if (cls < 0) cls = transient ? kClsTransient : kClsLasting;
        if (cls != kClsTransient && (mixedOld() || classOld())) cls = kClsLasting;
        transient = cls == kClsTransient;
        const uint64_t len = (want + kAlign - 1) & ~(kAlign - 1);
        const auto t0 = std::chrono::steady_clock::now();
        const auto scanned = [&] {
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            cost.allocs += 1;
            cost.scanMs += ms;
            cost.scanWorstMs = std::max(cost.scanWorstMs, ms);
        };
        // its own side first, then a wholly empty slab of the other side
        // -- THE FULLEST SLAB THAT FITS, NOT THE FIRST (user 2026-10-07: "the three free
        //    memory savings ... packing"): first fit kept topping up whichever slab
        //    came first, and the 10-07 census at 3820x1990 in the pines had 3-5 slabs
        //    over 90% free, each held by a few lasting ranges, 300-430 MB that
        //    releaseEmpty could never take. Filling the fullest slab with room leaves a
        //    nearly empty one alone, so it drains as its chunks go and becomes whole --
        //    and World::shedVram hands it back. V2_SLAB_FIRSTFIT=1 is the old order.
        for (int pass = 0; pass < 2; ++pass) {
            size_t pick = slabs.size();
            uint64_t pickFree = ~0ull;
            std::map<uint64_t, uint64_t>::iterator pickIt;
            for (size_t si = 0; si < slabs.size(); ++si) {
                Slab &sl = slabs[si];
                if (int(si) == avoid) continue;
                if (pass == 0 ? int(sl.cls) != cls : (int(sl.cls) == cls || !sl.whole())) continue;
                auto &fr = sl.free;
                uint64_t total = 0;
                auto fit = fr.end();
                for (auto it = fr.begin(); it != fr.end(); ++it) {
                    total += it->second;
                    if (fit == fr.end() && it->second >= len) fit = it;
                }
                if (fit == fr.end() || total >= pickFree) continue;
                pick = si, pickFree = total, pickIt = fit;
                if (firstFitOld() || pass == 1) break;   // the old order; and any whole slab is as good as another
            }
            if (pick == slabs.size()) continue;
            Slab &sl = slabs[pick];
            const uint64_t off = pickIt->first, rest = pickIt->second - len;
            sl.free.erase(pickIt);
            if (rest) sl.free[off + len] = rest;
            sl.transient = transient;
            sl.cls = uint8_t(cls);
            *slabOut = int(pick);
            *offOut = off;
            live += len;
            scanned();
            return true;
        }
        scanned();
        if (noGrow) return false;
        Slab s;
        s.size = std::max(kSlab, len);
        // A SPARE MADE OFF THE MAIN THREAD, if there is one -- and order the
        // next. Only a slab-sized request can take one.
        if (s.size == kSlab) {
            s.buf = takeSpare();
            topUpSpares();
            if (s.buf) cost.spares += 1;
        }
        if (!s.buf) {
            const auto c0 = std::chrono::steady_clock::now();
            s.buf = device->createBuffer(s.size, ResourceBindFlags::AccelerationStructure,
                                         Falcor::MemoryType::DeviceLocal);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - c0).count();
            cost.creates += 1;
            cost.createMs += ms;
            cost.createWorstMs = std::max(cost.createWorstMs, ms);
            if (!s.buf) return false;
            s.buf->setName("v2::blasSlab");
        }
        if (s.size > len) s.free[len] = s.size - len;
        s.transient = transient;
        s.cls = uint8_t(cls);
        // a slot releaseEmpty gave back is taken first, so the indices the
        // live ranges hold never move
        size_t at = slabs.size();
        for (size_t i = 0; i < slabs.size(); ++i)
            if (!slabs[i].buf) { at = i; break; }
        if (at == slabs.size()) slabs.push_back(std::move(s));
        else slabs[at] = std::move(s);
        *slabOut = int(at);
        *offOut = 0;
        live += len;
        return true;
    }
    // At least `bytes` free across the slabs, adding whole slabs until there
    // is -- see World::reserveAsHeadroom.
    // -- ...AND WHOLE EMPTY SLABS GO BACK (2026-10-06 VRAM census) ---------
    //
    // The heap only ever grew: it is sized by the prime's peak, when ~576 MB
    // of uncompacted structures stand beside the compacted ones, and after the
    // walk it held 725 MB free in 95 slabs -- three of them wholly empty.
    // A slab whose free list is the whole slab, with no release still waiting
    // on the device, holds nothing the GPU can be reading; its buffer goes and
    // its SLOT stays (a tombstone, size 0), because live ranges hold slab
    // indices. alloc reuses the slot. Keeps `keepFree` bytes of free space.
    uint64_t releaseEmpty(uint64_t keepFree) {
        std::vector<char> waiting(slabs.size(), 0);
        for (const Pending &p : pending)
            if (p.slab >= 0 && size_t(p.slab) < waiting.size()) waiting[size_t(p.slab)] = 1;
        uint64_t freeB = 0;
        for (const Slab &sl : slabs)
            for (const auto &kv : sl.free) freeB += kv.second;
        uint64_t freed = 0;
        for (size_t i = slabs.size(); i-- > 0;) {
            Slab &sl = slabs[i];
            if (waiting[i] || !sl.whole()) continue;
            if (freeB < keepFree + sl.size) break;
            freeB -= sl.size;
            freed += sl.size;
            sl.buf = nullptr;
            sl.free.clear();
            sl.size = 0;
        }
        return freed;
    }
    int reserveFree(uint64_t bytes) {
        uint64_t freeB = 0;
        for (const Slab &sl : slabs)
            for (const auto &kv : sl.free) freeB += kv.second;
        int added = 0;
        while (freeB < bytes) {
            Slab sl;
            sl.size = kSlab;
            sl.buf = device->createBuffer(sl.size, ResourceBindFlags::AccelerationStructure,
                                          Falcor::MemoryType::DeviceLocal);
            if (!sl.buf) break;
            sl.buf->setName("v2::blasSlab");
            sl.free[0] = sl.size;
            slabs.push_back(std::move(sl));
            freeB += kSlab;
            ++added;
        }
        return added;
    }
    void release(int slab, uint64_t off, uint64_t want) {
        const uint64_t len = (want + kAlign - 1) & ~(kAlign - 1);
        pending.push_back({slab, off, len, epoch ? *epoch : 0});
        live -= len;
    }
    // Give back every range the device is certainly finished with, merging
    // neighbours so the slab does not fragment into slivers.
    void reclaim(uint64_t deviceDone) {
        size_t w = 0;
        for (size_t r = 0; r < pending.size(); ++r) {
            const Pending &p = pending[r];
            if (p.epoch + 1 > deviceDone) { pending[w++] = p; continue; }
            auto &fr = slabs[size_t(p.slab)].free;
            uint64_t off = p.off, len = p.len;
            auto nx = fr.lower_bound(off);
            if (nx != fr.end() && off + len == nx->first) { len += nx->second; nx = fr.erase(nx); }
            if (nx != fr.begin()) {
                auto pv = std::prev(nx);
                if (pv->first + pv->second == off) { off = pv->first; len += pv->second; fr.erase(pv); }
            }
            fr[off] = len;
        }
        pending.resize(w);
    }
};

// A loose build bigger than this keeps its own buffer: a whole felled tree
// lying in a slab would pin 64 MB until the last of its pieces is picked up.
constexpr uint64_t kLooseSlabMaxBytes = 8ull << 20;
// ...and a CHUNK's uncompacted structure, up to this, takes a range too
// (2026-10-02) -- see recordBuild. Half a slab, so one never strands most of
// a slab behind it; the rare bigger one falls back to rawPool_.
constexpr uint64_t kRawSlabMaxBytes = 32ull << 20;

// The range a compacted structure occupies; handing it back is its destructor.
struct AsRange {
    std::shared_ptr<AsSlabHeap> heap;
    int slab = -1;
    uint64_t off = 0, len = 0;
    ~AsRange() { if (heap && slab >= 0) heap->release(slab, off, len); }
};

// A bottom-level structure and the buffer under it.
struct Blas {
    ref<Buffer> buffer;
    ref<RtAccelerationStructure> as;
    std::shared_ptr<AsRange> range;   // set when `buffer` is a shared slab -- see AsSlabHeap
    bool valid() const { return as != nullptr; }
    // THE DEVICE ADDRESS, KEPT BESIDE THE POINTER (2026-10-06 TLAS pass). The
    // plan reads ~4,000 of these a rebuild, and as->getGpuAddress() is a trip
    // into the structure object (a cache miss each, on a loop that measured
    // 0.5-7.5 ms for the same work). Remembered against the object it came
    // from: a Blas whose `as` is replaced -- or that is copied or moved, the
    // pair travels together -- asks again. An object's address never changes.
    uint64_t gpuAddress() const {
        if (addrOf_ != as.get()) addr_ = as ? as->getGpuAddress() : 0, addrOf_ = as.get();
        return addr_;
    }
    mutable const RtAccelerationStructure *addrOf_ = nullptr;
    mutable uint64_t addr_ = 0;
};

// THE SEVER FLOOD'S GRID, AS A GRAPH OF THE CELLS THAT CAN EVER BE SOLID.
//
// The 72 m tulip poplar's coarse grid is 4.16 M cells and 46 k of them hold
// wood; touching all 4.16 M twice a blow (clear, fill, clear, flood) was 5 ms
// of every axe blow. A blow only takes voxels away, so no cell outside the
// template's own solid ones can ever be solid -- this is those cells, their
// six neighbours precomputed, and which cell every solidIx entry falls in.
// Built once per model on its first blow, beside solidIx.
struct SeverGraph {
    std::vector<uint32_t> cellOf;   // per ModelTemplate::solidIx entry: its cell
    std::vector<uint32_t> dense;    // per cell: its index in looseFraction's dense grid
    std::vector<int32_t> nbr;       // 6 per cell (+x -x +y -y +z -z), -1 = never solid
    std::vector<uint32_t> ground;   // the cells in row zero, where the flood starts
};

// One instanced model: a pine, a rock, a flower. They differ only in what
// scatters them and how deep it sinks them.
struct ModelTemplate {
    Blas blas;
    // WHERE THIS MODEL'S OWN 255 ENTRIES START IN gMaterials. 0 until
    // World::assignModelTables has run, and 0 for ever if it never does --
    // see V6Instance::matBase, which reads 0 as "take the place's table".
    // Copied into every instance of this model by makeInstance, so a
    // thousand pines carry one number between them.
    uint32_t matBase = 0;
    // COLOURS THE WOOD HAD NO ROOM FOR, IN THIS MODEL'S OWN TABLE. Local id
    // and the entry to write at it; uploadMaterials lays these over the copy
    // of the wood's table in this model's region. Empty for almost every
    // model -- see World::privateModelEntry.
    std::vector<std::pair<uint8_t, MaterialLook>> priv;
    uint32_t triOffset = TriPool::kInvalid;
    size_t tris = 0;
    int sx = 0, sy = 0, sz = 0;
    // What a body runs into, measured off this model's own voxels at load time.
    // See scene/collide.h for why it is measured rather than chosen.
    ModelCollider col;
    // Only filled for pines: every voxel in the crown a cone could rest on.
    std::vector<Perch> perches;
    // Anchors wide enough for a beehive -- see the clearW note on
    // collectPerches. Only filled for the birch wood; a pine has no use for
    // them and computing them is a 5x5 sweep per candidate voxel.
    std::vector<Perch> hivePerches;
    // The top of every column, for the collider. See columnTops.
    std::vector<int16_t> colTop;

    // ---------------------------------------------------------------------
    // THE MODEL'S VOXELS, AND ALL OF THEM -- the inside as well as the shell.
    //
    // The mesher takes this asset, emits the faces where solid meets air, and
    // drops everything else on the floor; that is why a rock is a hollow shell
    // and why breaking into one has nothing to show. The .vox file has always
    // held the interior. This is simply keeping it.
    //
    // ONE ARRAY PER MODEL, NOT PER INSTANCE. Twenty-five pines share one pine.
    // The last attempt at voxels copied every placement into a world grid --
    // 28,800 models, 4.58M voxels, re-copied whenever the window moved. An
    // instance here is a transform and a pointer, and stays that way until
    // something damages it and it needs a private copy.
    //
    // Stored as GLOBAL material ids, not palette entries: idOfEntry is local to
    // the load and every consumer wants an id.
    // ---------------------------------------------------------------------
    std::vector<uint8_t> volume;   // sx*sy*sz, 0 = empty, VoxAsset layout
    // How many of `volume` are solid, counted where it is filled (on the mesh
    // pool) so World::reportVolumes need not walk 1.4 GB on the main thread
    // to print one line. -1 = not counted; the report counts it then.
    long long solidCount = -1;

    // ---------------------------------------------------------------------
    // HOW MUCH OF THIS MODEL WAS ALREADY LOOSE WHEN IT WAS DRAWN.
    //
    // The sever rule asks how many coarse cells are no longer connected to the
    // model's bottom, and a floor on that count is what makes an undercut
    // boulder drop its top. That floor was measured against ZERO, and no model
    // starts at zero: MEASURED with the shipped 2-voxel fill, before any axe
    // lands, pine_2 is already 21 cells adrift, pine_3 is 51 and pine_9 is 16 --
    // against a floor of 16. Those three pines were felled by their FIRST blow,
    // wherever it landed, and pine_8 sat one needle short at 15.
    //
    // It is not damage, it is how the models are drawn: a pine is 774 separate
    // six-connected pieces, most of them needle clusters hanging in air, and
    // BIG_1_BiG_0 is a boulder resting on its own base plate across a one-voxel
    // gap -- 95% of it adrift at voxel resolution, which is what the coarse
    // cells are there to bridge.
    //
    // So the floor is measured against THIS, and the question becomes what the
    // BLOW disconnected rather than what the artist did. Computed once, on the
    // first blow the model ever takes, and kept for the life of the world.
    // ---------------------------------------------------------------------
    mutable int bornLoose = -1;    // < 0 until asked for
    mutable long bornVoxLoose = -1;   // ...and the same count per voxel, for the probe
    // The narrowest row this model has UNDAMAGED -- see kHingeFrac. Measured
    // once, on the template, because the rule is a fraction of it.
    mutable int bornHinge = -1;

    // THIS MODEL AS A COLLIDER, in its own frame, metres from its (0,0,0)
    // voxel corner. Built once, on the first body that has to fall past one of
    // these, and then shared by every placement of it -- a quarter turn takes
    // an axis-aligned box to an axis-aligned box, so an instance is this list
    // with its centres turned and its half extents swapped. See kStaticCellM.
    mutable std::vector<VoxBox> staticBoxes;
    mutable bool staticBuilt = false;

    // EVERY SOLID VOXEL'S INDEX INTO `volume`, ascending -- so y-major.
    //
    // (user 2026-09-27: "the hitching seems to happen when hitting the big
    //  trees with the axe".) A 72 m tulip poplar is 218 x 720 x 211: 33.1 M
    // voxels of box and ~200 k of wood, and every blow walked the whole box
    // three times -- the sever flood's cell fill (15-18 ms), the hinge rows
    // and the column tops (5 ms) -- and copied it once more for the worker
    // (4 ms). ~27 ms a blow, measured. A damaged instance is only ever this
    // volume with voxels TAKEN AWAY (carve, hangers, the stump split), so this
    // list is a superset of what any instance still holds, and a blow walks it
    // instead. Built on the first blow, shared by every placement; empty on a
    // model that is more than an eighth solid (a boulder), which keeps the
    // dense walks -- there the list would be bigger than the box.
    mutable std::shared_ptr<const std::vector<uint32_t>> solidIx;
    mutable bool solidIxBuilt = false;
    mutable std::shared_ptr<const SeverGraph> sevGraph;   // see SeverGraph
};

// ...and building it: nullptr for a dense model. A word at a time, because the
// box is almost all air and a zero word is eight voxels skipped.
inline const std::vector<uint32_t> *solidIndexOf(const ModelTemplate &t) {
    if (!t.solidIxBuilt) {
        t.solidIxBuilt = true;
        const size_t n = t.volume.size();
        if (n > kSparseMinVox && n < (size_t(1) << 32)) {
            auto v = std::make_shared<std::vector<uint32_t>>();
            const uint8_t *a = t.volume.data();
            const size_t cap = n / 8;
            size_t i = 0;
            bool dense = false;
            for (; i + 8 <= n && !dense; i += 8) {
                uint64_t w;
                std::memcpy(&w, a + i, 8);
                if (!w) continue;
                for (size_t k = 0; k < 8; ++k)
                    if (a[i + k] != mat::AIR) v->push_back(uint32_t(i + k));
                dense = v->size() > cap;
            }
            for (; i < n && !dense; ++i)
                if (a[i] != mat::AIR) v->push_back(uint32_t(i));
            if (!dense) {
                v->shrink_to_fit();
                t.solidIx = std::move(v);
            }
        }
    }
    return t.solidIx ? t.solidIx.get() : nullptr;
}

// ...and the sever graph over it, on severCellFor's grid. nullptr for a dense
// model, which floods the dense grid as it always has.
inline std::shared_ptr<const SeverGraph> severGraphOf(const ModelTemplate &t) {
    if (t.sevGraph) return t.sevGraph;
    const std::vector<uint32_t> *six = solidIndexOf(t);
    if (!six) return nullptr;
    const int f = severCellFor(t.sx, t.sy, t.sz);
    const int nx = (t.sx + f - 1) / f, ny = (t.sy + f - 1) / f, nz = (t.sz + f - 1) / f;
    const size_t plane = size_t(t.sx) * size_t(t.sz);
    auto g = std::make_shared<SeverGraph>();
    std::vector<int32_t> toC(size_t(nx) * size_t(ny) * size_t(nz), -1);   // once, then dropped
    g->cellOf.resize(six->size());
    for (size_t k = 0; k < six->size(); ++k) {
        const uint32_t i = (*six)[k];
        const int y = int(i / plane);
        const int r = int(i - size_t(y) * plane);
        const int z = r / t.sx, x = r - z * t.sx;
        const size_t d = size_t(x / f) + size_t(z / f) * size_t(nx) + size_t(y / f) * size_t(nx) * size_t(nz);
        if (toC[d] < 0) {
            toC[d] = int32_t(g->dense.size());
            g->dense.push_back(uint32_t(d));
        }
        g->cellOf[k] = uint32_t(toC[d]);
    }
    g->nbr.assign(g->dense.size() * 6, -1);
    for (size_t c = 0; c < g->dense.size(); ++c) {
        const size_t d = g->dense[c];
        const int i = int(d % size_t(nx));
        const int k = int((d / size_t(nx)) % size_t(nz));
        const int j = int(d / (size_t(nx) * size_t(nz)));
        if (j == 0) g->ground.push_back(uint32_t(c));
        const int off[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        for (int o = 0; o < 6; ++o) {
            const int a = i + off[o][0], b = j + off[o][1], e = k + off[o][2];
            if (a < 0 || b < 0 || e < 0 || a >= nx || b >= ny || e >= nz) continue;
            g->nbr[c * 6 + size_t(o)] =
                toC[size_t(a) + size_t(e) * size_t(nx) + size_t(b) * size_t(nx) * size_t(nz)];
        }
    }
    t.sevGraph = std::move(g);
    return t.sevGraph;
}

// ---------------------------------------------------------------------------
// A recycling pool for the buffers a structure build needs and then discards.
//
// WHY IT EXISTS. Four device buffers are created per chunk -- vertices,
// indices, build scratch and the uncompacted result -- and a profile of a
// flight put 2.5 seconds of a 4-second streaming cost in the RECORDING pass,
// not in either of the two device waits everyone assumes is the problem.
// Creating a buffer is a driver-side heap allocation, twelve hundred of them
// get made while crossing a wood, and every one is the same handful of sizes
// because every chunk is the same 65 536 columns of the same terrain.
//
// So they are kept and handed back out. SIZES ARE ROUNDED UP TO A GRANULE so
// the pool converges on a few dozen buffers instead of one per distinct byte
// count -- without that it is a leak with extra steps.
//
// NOTHING HERE EVER BLOCKS TO FIND OUT WHETHER A BUFFER IS FREE. A slot
// carries the fence value its last user was submitted under, and it is
// reusable once the device has passed that value -- which is a poll, not a
// wait. That is the whole reason this can sit on the frame's own thread.
// ---------------------------------------------------------------------------
class TransientPool {
  public:
    void init(const ref<Device> &d, ResourceBindFlags flags, const char *name) {
        device_ = d;
        flags_ = flags;
        name_ = name;
    }

    // HIT OR MISS, AND HOW FAR THE SCAN WENT -- temporary, see the drain
    // report. 82 ms of a 202 ms drain is spent in this function and the two
    // candidate explanations want opposite fixes: a MISS is a device
    // allocation and wants a finer granule, a HIT that costs anything is the
    // linear scan below and wants an index.
    size_t hits_ = 0, misses_ = 0, scanned_ = 0;
    double allocMs_ = 0.0;
    ref<Buffer> acquire(size_t bytes, uint64_t deviceDone) {
        bytes = granule(bytes);
        Slot *best = nullptr;
        scanned_ += slots_.size();
        for (Slot &s : slots_) {
            if (s.busy || s.freeAt > deviceDone || s.size < bytes) continue;
            // Smallest that fits, so a 12 MB request cannot consume the one
            // 40 MB buffer the next model needs and force a new allocation.
            if (!best || s.size < best->size) best = &s;
        }
        if (!best) {
            const auto a0 = std::chrono::steady_clock::now();
            slots_.push_back({});
            best = &slots_.back();
            best->buf = device_->createBuffer(bytes, flags_, Falcor::MemoryType::DeviceLocal);
            best->buf->setName(name_);
            best->size = bytes;
            bytes_ += bytes;
            ++misses_;
            allocMs_ += std::chrono::duration<double, std::milli>(
                            std::chrono::steady_clock::now() - a0).count();
        } else {
            ++hits_;
        }
        best->busy = true;
        return best->buf;
    }

    // Hand a buffer back, unusable again until the device has passed `at`.
    // `frameNo` is only ever read by trim, which ages on frames rather than on
    // the fence -- see the note where it is called.
    void release(const ref<Buffer> &b, uint64_t at, uint64_t frameNo) {
        if (!b) return;
        for (Slot &s : slots_)
            if (s.buf.get() == b.get()) {
                s.busy = false;
                s.freeAt = at;
                s.freeFrame = frameNo;
                return;
            }
    }

    size_t bytes() const { return bytes_; }
    size_t count() const { return slots_.size(); }

    void poolStats(const char *what, uint64_t deviceDone) {
        size_t busy = 0, fence = 0, freeNow = 0;
        const double alloc = allocMs_;
        allocMs_ = 0.0;
        uint64_t oldest = ~0ull;
        for (const Slot &s : slots_) {
            if (s.busy) { ++busy; continue; }
            if (s.freeAt > deviceDone) { ++fence; oldest = s.freeAt < oldest ? s.freeAt : oldest; }
            else ++freeNow;
        }
        std::printf("  drain    pool %-7s %4zu slot(s) %5.0f MB   %4zu hit  %4zu MISS   "
                    "%zu busy  %zu fenced  %zu FREE NOW   %.1f ms in createBuffer\n",
                    what, slots_.size(), double(bytes_) / (1024.0 * 1024.0), hits_, misses_,
                    busy, fence, freeNow, alloc);
        hits_ = misses_ = scanned_ = 0;
    }

  private:
    struct Slot {
        ref<Buffer> buf;
        size_t size = 0;
        uint64_t freeAt = 0;     // device fence value that makes it reusable
        uint64_t freeFrame = 0;  // frame it was handed back, for ageing out
        bool busy = false;
    };
    // THREE SIGNIFICANT BITS, in megabytes. A buffer is at most an eighth
    // bigger than it needed to be, and -- far more usefully -- there are only
    // a handful of distinct sizes for the pool to keep one of. At a flat
    // megabyte the classes were as fine-grained as the mesh sizes themselves,
    // so almost every request missed and the pool became a list of every size
    // a chunk had ever happened to be.
    // -- ...AND POWERS OF TWO BELOW THAT, DOWN TO 64 KB ------------------
    //
    // (user 2026-09-22: "its still freezing as well before it turns into
    //  chunks".)
    //
    // A MEGABYTE WAS THE FLOOR AND A SHATTER PIECE NEEDS EIGHT KILOBYTES.
    // Measured on a 220-piece oak: 222 slots holding 226 MB in each of three
    // pools -- two thirds of a gigabyte of device memory for a few megabytes of
    // actual triangles -- and 300 misses per pool per tree, every one of them a
    // one-megabyte device allocation. That is 95 ms of the 218 ms drain, which
    // is most of the second the tree spends standing whole before it comes
    // apart.
    //
    // THE FLOOR WAS WRITTEN FOR CHUNKS, which are megabytes each and for which
    // it is exactly right. Debris was not a thing this pool was sized for when
    // it was written, and a tree makes hundreds of pieces at once.
    //
    // THE CLASS COUNT IS STILL SMALL, which is the property the note above is
    // really defending: four classes below a megabyte, not the continuum a flat
    // granularity would give. And the two populations now stop competing --
    // a piece can no longer take the slot a chunk was about to need, because
    // they no longer ask for the same size.
    static size_t granule(size_t b) {
        if (b <= (1u << 20)) {
            size_t k = 1u << 16;   // 64 KB, the smallest worth keeping one of
            while (k < b) k <<= 1;
            return k;
        }
        size_t mb = (b + (1u << 20) - 1) >> 20;
        size_t step = 1;
        while ((mb >> 3) >= step) step <<= 1;  // keep the top three bits
        mb = ((mb + step - 1) / step) * step;
        return mb << 20;
    }

  public:
    // Give back what nobody has asked for in a while. Called once a frame, so
    // the pool is sized by what the streamer is CURRENTLY doing rather than by
    // the worst thing it ever did -- the prime asks for far more at once than
    // flying ever does, and without this the whole prime's peak stayed resident
    // for the session.
    //
    // A slot handed back on frame 0 -- during the LOAD -- reads as never
    // released here and is never trimmed; trimIdle below is for that.
    // Idle slots, largest first, until the pool is under `cap` bytes.
    void trimToBytes(size_t cap, uint64_t deviceDone) {
        while (bytes_ > cap) {
            size_t best = slots_.size();
            for (size_t i = 0; i < slots_.size(); ++i) {
                const Slot &s = slots_[i];
                if (s.busy || s.freeAt > deviceDone) continue;
                if (best == slots_.size() || s.size > slots_[best].size) best = i;
            }
            if (best == slots_.size()) return;   // everything left is in use
            bytes_ -= slots_[best].size;
            slots_.erase(slots_.begin() + ptrdiff_t(best));
        }
    }
    // -- A FLOOR THE TRIMS DO NOT GO UNDER ---------------------------------
    //
    // (user 2026-09-30: "the hitching is currently really bad".) Measured on
    // a 25 m/s walk: the load handed back all but 220 MB of these, and the walk
    // then created 1,299 buffers -- 600 ms of committed-resource creates, the
    // "acquire" spikes of 7-22 ms -- growing them back to 900 MB. The trims
    // now keep kFloor of idle buffers per pool: the walking working set is
    // ready the moment you move, after the load and after standing still.
    static constexpr size_t kFloor = size_t(128) << 20;
    // ...PER POOL (2026-10-06 VRAM census): the walk's working set is not the
    // same in all four. Measured over a 4.5 m/s walk the vertex and index
    // pools took ~4,000 buffers each and need their 128 MB; the scratch pool
    // took 686 (the scratch RING serves the streaming builds) and the raw pool
    // 22 -- their 128 MB floors were 256 MB held idle for nothing.
    size_t floor_ = kFloor;
    void setFloor(size_t bytes) { floor_ = bytes; }
    // `all`: the floor goes too -- only when the device is short of memory
    // (World::shedVram); the buffers are made again when the walk wants them.
    size_t trimIdle(uint64_t deviceDone, bool all = false) {
        const size_t before = bytes_;
        for (size_t i = slots_.size(); i-- > 0;) {
            const Slot &s = slots_[i];
            if (s.busy || s.freeAt > deviceDone) continue;
            if (!all && bytes_ - s.size < floor_) continue;   // see kFloor
            bytes_ -= s.size;
            slots_.erase(slots_.begin() + ptrdiff_t(i));
        }
        return before - bytes_;
    }
    void trim(uint64_t beforeFrame) {
        for (size_t i = slots_.size(); i-- > 0;) {
            const Slot &s = slots_[i];
            if (s.busy || s.freeFrame == 0 || s.freeFrame > beforeFrame) continue;
            if (bytes_ - s.size < floor_) continue;   // see kFloor
            bytes_ -= s.size;
            slots_.erase(slots_.begin() + ptrdiff_t(i));
        }
    }

  private:

    ref<Device> device_;
    ResourceBindFlags flags_ = ResourceBindFlags::None;
    const char *name_ = "v2::transient";
    std::vector<Slot> slots_;
    size_t bytes_ = 0;
};

// A chunk that is resident on the GPU. Its mesh is already in world space, so
// its own instance is an identity transform that exists only to carry the
// triangle offset; the decor it holds is placed.
// One decor placement, as the rest of the engine needs to find it again.
struct DecorAt {
    uint8_t kind = 0;   // 0 pine, 1 rock, 2 flower, 3 mushroom, 4 cone, 5 hive
    // -- ...AND WHICH OF THAT KIND, so a placement can be rebuilt from the
    //    model it was stamped from. See dropScatterUndermined: a flower left
    //    hanging in the air has to become a body, and a body is made of
    //    voxels, and the only copy of those is the template's.
    uint16_t index = 0;
    // -- AND THIS IS THE MODEL'S CORNER, WHICH IS THE TRAP -----------------
    //
    // makeInstance puts the model's (0,0,0) voxel at `placement - half the
    // model`, and this is that translation. So a caller asking "is this
    // placement inside my disc" is really asking about a point up to half a
    // model away from where the thing stands.
    //
    // IT HAS BITTEN AGAIN (user 2026-09-14: "the flowers are still not
    // dissapering when being tilled under"). The bees get away with it because
    // their radii are metres; a hoe's bite is half a metre, which is the same
    // order as the offset, so most of the flowers in a tilled disc tested as
    // being outside it. The old note said "a caller that wants the middle of
    // the thing has to say so itself, because decorAt does not carry the model
    // and cannot know how big it is" -- so now it carries it.
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float hx = 0.0f, hz = 0.0f;   // half the model, in world metres
    // Where it actually stands.
    float midX() const { return x + hx; }
    float midZ() const { return z + hz; }
};

// -- AN ALLOCATOR THAT DOES NOT ZERO WHAT IS ABOUT TO BE WRITTEN ------------
//
// The TLAS instance arrays are resized to the world's instance count on every
// rebuild and then written end to end (see rebuildTlasNow): a std::vector
// value-initialises the new range first, which for 50k instances was 6.7 MB of
// zeros laid down only to be overwritten. Default-initialising leaves them as
// the struct's own constructor does -- RtInstanceDesc and V6Instance are plain
// data, so that is nothing at all.
template <class T>
struct DefaultInitAlloc : std::allocator<T> {
    template <class U>
    struct rebind {
        using other = DefaultInitAlloc<U>;
    };
    DefaultInitAlloc() noexcept = default;
    template <class U>
    DefaultInitAlloc(const DefaultInitAlloc<U> &) noexcept {}
    template <class U>
    void construct(U *p) noexcept(std::is_nothrow_default_constructible<U>::value) {
        ::new (static_cast<void *>(p)) U;
    }
    template <class U, class... A>
    void construct(U *p, A &&...a) {
        ::new (static_cast<void *>(p)) U(std::forward<A>(a)...);
    }
};

// A patch of grass tips cut out of a chunk near the eye (voxel/grasscut.h): its
// own structure, in world metres, drawn from the sway band (world_sway.cpp).
struct GrassPatch {
    Blas blas;
    uint32_t tri = TriPool::kInvalid;
    size_t tris = 0;
    float ax = 0.0f, ay = 0.0f, az = 0.0f;
    int pi = 0, pj = 0;
    int layer = 0;        // which of the blade's layers (voxel/grasscut.h)
    float frac = 1.0f;    // ...and how far up the moving blade, 0..1
    uint64_t hash = 0;    // its mesh's: a re-cut keeps a patch whose blades are unchanged
};

struct Chunk {
    int cx = 0, cz = 0;
    Blas blas;
    uint32_t triOffset = TriPool::kInvalid;
    // ITS GRASS BLADES, a structure of their own (ChunkBuild::grassMesh): built
    // with the ground, or a frame or two after it (World::grassQ_). `grassSerial`
    // ties a queued build to THIS adoption of the chunk, never a later one.
    Blas grassBlas;
    uint32_t grassTri = TriPool::kInvalid;
    size_t grassTris = 0;
    uint64_t grassSerial = 0;
    std::vector<GrassPatch> grass;   // its cut grass tips, when it was meshed inside the cut
    size_t tris = 0;
    std::vector<RtInstanceDesc> decorDesc;
    std::vector<V6Instance> decorInfo;
    // WHAT EACH SLOT IS AND WHERE IT STANDS, parallel to decorDesc.
    //
    // decorDesc is a transform and decorInfo is a shading record; neither says
    // "this one is a pinecone". Something that removes a TREE has to be able to
    // find the cones and the hive that were hung in it, and they are separate
    // placements with no link back -- so this is the link, and it is three
    // floats and a byte per placement.
    std::vector<DecorAt> decorAt;
    // The trees and rocks of this chunk as things to walk into. Held per chunk
    // rather than in one world-wide list so eviction is free: the colliders go
    // when the chunk does, and nothing has to be searched to remove them.
    std::vector<Solid> solids;
    // Placements by kind -- pine, rock, flower. Held per chunk so eviction
    // keeps the totals honest without anything having to be searched.
    // pine, rock, flower, mushroom, cone, hive, fruit
    int decorKind[7] = {0, 0, 0, 0, 0, 0, 0};
    // World::terrainTableAt for this chunk, kept -- see rebuildTlasNow's plan
    mutable uint32_t tableAt = 0xFFFFFFFFu, tableKey = 0;   // ...and the table ids it was asked against
    // how many of its decor are not cones, for decor of this size -- see the plan
    mutable size_t nonCone = 0, nonConeOf = size_t(-1);
    // Whether this chunk drew water. The wave scheduler walks only these, and
    // on this world under one chunk in a hundred is wet.
    bool hasWater = false;
};

// ---------------------------------------------------------------------------
// A CHUNK OF THE FAR RING -- see world/lodmesh.h.
//
// Kept apart from Chunk on purpose. Forty-odd places ask chunks_ "is this
// loaded" and mean "can I walk on it, fell it, dig it, spawn on it" -- a far
// chunk is none of those. It is geometry and the tall decor on it, drawn only
// while the full-detail chunk with the same key is NOT resident.
// ---------------------------------------------------------------------------
struct FarChunk {
    int cx = 0, cz = 0;
    int step = 0;  // the cell it was meshed at, in voxels
    Blas blas;
    uint32_t triOffset = TriPool::kInvalid;
    size_t tris = 0;
    std::vector<RtInstanceDesc> decorDesc;
    std::vector<V6Instance> decorInfo;
    int decorKind[10] = {};  // placements by kind, for the load report
    mutable uint32_t tableAt = 0xFFFFFFFFu, tableKey = 0;   // see Chunk::tableAt
};

inline long long chunkKey(int cx, int cz) {
    // Packed so a std::map can order them; 21 bits each side is +/- a million
    // chunks, which at 25.6 m is a world about 50 000 km across.
    return (static_cast<long long>(cx) << 21) ^ static_cast<long long>(cz);
}

// ---------------------------------------------------------------------------
class World {
  public:
    VoxelTerrain terrain;
    Sky sky;
    Palette palette;

    std::string pineDir = asset("game/assets/foilage/pine9");
    std::string decorDir = asset("game/assets/decoration");
    // The birch wood's sixteen trees. Same 10 cm grid as the pines.
    std::string birchDir = asset("game/assets/foilage/birch_trees");
    static constexpr int kOldBirchCount = 16;   // birch_trees/1.vox .. 16.vox, hand-made -- see loadPines
    // ...and the oak wood's seven, from v1's own asset folder.
    std::string oakDir = asset("game/assets/foilage/oak_trees");
    // ...AND THE SAME THREE OAKS IN BLOSSOM. Written by
    // tools/cherry_from_oak.py, which copies oak_N.vox and rewrites four
    // palette entries -- byte-identical geometry, so a cherry and an oak have
    // the same footprint, the same perches and the same collider. That is what
    // "the cherry forest uses the same trees as the oak forest" means here.
    std::string cherryDir = asset("game/assets/foilage/cherry_trees");
    // v1's desert scatters -- nine cacti and six scrub bushes. See loadDesert.
    std::string cactusDir = asset("game/assets/foilage/cactus");
    // Print the colour mapping for models whose name contains this -- see
    // addFlyerModel. Empty means silent, which is every ordinary run.
    std::string palProbe;
    std::string shrubDir = asset("game/assets/foilage/desert_shrub");
    int viewChunks = 12;  // ring radius, in chunks -- app_load.inl sets it
    // THE FAR RING (2026-09-27): chunks from viewChunks out to farChunks are
    // drawn at farStep voxels a cell -- see world/lodmesh.h. farChunks <=
    // viewChunks turns it off. app_load.inl sets both.
    int farChunks = 30;
    // THE HORIZON (2026-10-01): coarse tiles past the far ring out to this many
    // metres -- see lodmesh.h meshHorizonTile and updateHorizon. 0 = off.
    float horizonM = 0.0f;   // set from Options::horizonM at load; off by default
    int farStep = 4;
    // The far ring starts this many chunks INSIDE the near disc's edge, so a
    // chunk leaving the near disc already has its far form resident and never
    // shows a hole. Drawn only where the near chunk is not -- see rebuildTlas.
    static constexpr int kFarMargin = 2;
    // Far chunks adopted per frame. One is ~4k triangles against a near
    // chunk's ~216k (tests/lod_mesh_test.cpp, Tahoe spawn, 0.4 m cells), so
    // eight of them cost a sixth of one near adopt.
    //
    // THREE, NOT EIGHT (measured): each far BLAS still costs ~0.5 ms of main
    // thread to record -- acquire, upload, prebuild -- whatever its size, so
    // eight a frame put 3-4 ms on every streaming frame of a walk. A chunk
    // crossing asks for ~60 far chunks; three a frame lands them in a third of
    // a second, long before the next crossing.
    static constexpr int kFarBudget = 3;
    // What one far chunk is budgeted in the tri pool, in uint16 units -- the
    // pool grows if the ground is rougher, so this sizes for "rare".
    static constexpr size_t kFarUnits = 12000;

    // HOW MANY CHUNKS A RADIUS ACTUALLY HOLDS, counted rather than approximated.
    //
    // rering walks a DISC (i*i + j*j <= R*R), so anything that sizes itself off
    // the view radius has to count the same lattice points or it is describing a
    // different world than the one that will be resident. The square (2R+1)^2
    // over-states it by 21% and pi*R*R is wrong in BOTH directions depending on
    // R -- 452 against 441 at R=12, 707 against 709 at R=15 -- so neither is a
    // substitute for the count.
    //
    // It is a couple of thousand iterations, run once at build and once per
    // chunk crossing, against a hash insert per point in the loop it sizes.
    // What one chunk is budgeted in the tri pool, in uint16 units. A chunk over
    // this terrain meshes to roughly 200k triangles and carries one unit each,
    // so this is that with about 30% on top.
    static constexpr size_t kChunkUnits = 260000;
    // ...and what the WHOLE pool carries on top of the disc it is sized for.
    // Growing means copying the pool device-side, so this buys "rare" -- the
    // per-chunk margin above is what buys "a rough chunk still fits".
    static constexpr double kPoolSlack = 1.15;

    static size_t discChunks(int r) {
        const int R = r < 1 ? 1 : r;
        const int R2 = R * R;
        size_t n = 0;
        for (int j = -R; j <= R; ++j)
            for (int i = -R; i <= R; ++i)
                if (i * i + j * j <= R2) ++n;
        return n;
    }
    float treeDensity = 0.3210f;
    // The oak's own share of the lattice, kept separate because an oak_7 is
    // seventeen metres across and the spacing rejection throws away far more of
    // what this offers than the pine's does. app_load pushes Options::oakDensity
    // in here; ChunkMesher::oakDensity is the default if nothing does.
    float oakDensity = 0.0975f;
    float rockDensity = 0.010f;
    float flowerDensity = 0.45f;
    float mushroomDensity = 0.015f;
    int pineconesPerTree = 14;
    uint32_t seed = 20260904u;
    int meshThreads = 0;

    int loadedPines = 0, loadedRocks = 0, loadedFlowers = 0, loadedMushrooms = 0;
    int loadedPinecones = 0;
    int mushroomBig0 = 0;
    size_t uniqueTris = 0;

    // A ref rather than a raw pointer: ShaderVar::setAccelerationStructure
    // takes one, and it is the only thing the tracer needs from here.
    // (flushes a rebuild that has been asked for -- see rebuildTlas)
    const ref<RtAccelerationStructure> &tlasRef() const {
        if (tlasWanted_) const_cast<World *>(this)->rebuildTlasNow();
        return tlas_;
    }
    // ...AND THE FAR TREES' (see the split at treePacked_): never null once anything was built
    const ref<RtAccelerationStructure> &tlasFarRef() const {
        if (tlasWanted_) const_cast<World *>(this)->rebuildTlasNow();
        if (!tlasFar_) const_cast<World *>(this)->buildFarTlas();
        return tlasFar_;
    }
    // the tree layer's slots (TreeStream, every update) and the eye (LOCAL m) the near set is taken round
    void setFarTreeRange(int lo, int hi);
    // THE SHORT-RANGE PLANT LAYERS' SLOTS (TreeStream's flowers, mushrooms, shrubs, boulders): each slot written in
    // [lo, hi) wears `flags` in its V6Instance::treeFlags -- the layer's fade class (TraceRadiance treeFarSkipM: bits 6-7
    // 1 the flowers', 2 the mushrooms', 3 the shrubs'; bit 2 the boulders'). i: 0..3
    void setPlantFadeRange(int i, int lo, int hi, uint32_t flags) {
        if (i < 0 || i >= 4) return;
        plantFadeLo_[i] = lo, plantFadeHi_[i] = hi, plantFadeFlags_[i] = flags;
    }
    int plantFadeLo_[4] = {0, 0, 0, 0}, plantFadeHi_[4] = {0, 0, 0, 0};
    uint32_t plantFadeFlags_[4] = {0u, 0u, 0u, 0u};
    void setTlasEye(float x, float z) { eyeX_ = x, eyeZ_ = z; }
    // the far structure's builds so far, and whether there is one (TreeStream's limbo_: a freed block waits for a build)
    uint32_t farBuilds() const { return farBuildCount_; } bool farGhostsWaiting() const { return !farGhosts_.empty(); }   // (a build forced late in a frame -- the near copies full -- passes WITHOUT writing the ghosts: the blocks wait on)
    bool farSplitOn() const { return farLo_ < farHi_ && !level_ && !stage_; }
    // how many trees the layer will hold once every region is in (0: not known) -- the far structure's buffers are
    // made that size once, not grown build by build through a load (each growth a second copy for a while)
    void setFarTreeReserve(uint32_t n) { farReserve_ = n + n / 10; }
    // (what TreeStream thins the far trees to: each of the background build's two far structures holds farAsyncCap_ --
    //  0 before the first build, or with the background build off)
    uint32_t farStreamCap() const { return farAsyncCap_; }
    // THE HOLE the far trees' structure is not asked in (LOCAL m): x, z its middle, R^2, 1 when there is one
    void farHole(float out[4]) const {
        out[0] = anchorX_, out[1] = anchorZ_, out[2] = kNearR * kNearR;
        out[3] = (farLo_ < farHi_ && !level_ && !stage_ && anchorX_ < 1e29f) ? 1.0f : 0.0f;
    }
    const ref<Buffer> &triPool() const { return pool_.buffer(); }
    const ref<Buffer> &instanceBuffer() const { return instanceInfo_; }
    const ref<Buffer> &materialBuffer() const { return materials_; }

    // -- THIS ENTRY IS WORN BY SOMETHING YOU CARRY THROUGH [O] --------------
    //
    // The mask World::buildLevelPalette reserves out of the ARCADE's own
    // table: one id has to mean one thing in the wood and in a map, and the
    // held kit is the only thing drawn in both. Called by
    // HeldItem::prewarmColors as it mints, which is before the arcade asks for
    // anything -- see the note there for what reading it too late looked like.
    void noteHeldMtl(uint8_t id) {
        if (id != mat::AIR) heldMtl_[size_t(id)] = 1;
    }

    // What the kept volumes cost, per kind. Reported at load rather than
    // guessed: the rocks are upscaled twice and are the whole budget.
    // THE MODEL LOAD, BROKEN DOWN. Printed under --load-trace, because the
    // phase total says six and a half seconds and not which of four things
    // they are -- and those four want four different fixes.
    void reportLoad() const {
        std::printf("  [load] models  read %.2fs  toWorld %.2fs  mesh %.2fs  BLAS %.2fs  "
                    "upload %.2fs  colliders %.2fs  volume copy %.2fs  PALETTE %.2fs\n",
                    loadReadMs_ * 0.001, loadVoxMs_ * 0.001, loadMeshMs_ * 0.001,
                    loadBlasMs_ * 0.001, loadUploadMs_ * 0.001, loadSideMs_ * 0.001,
                    loadVolMs_ * 0.001, loadPalMs_ * 0.001);
        std::printf("  [load] models  fillCavities %.2fs  growMoss %.2fs\n", loadFillMs_ * 0.001,
                    loadMossMs_ * 0.001);
        std::printf("  [load] models  mesh-stage CPU: mesh %.2fs  perches %.2fs  column tops %.2fs  "
                    "volume %.2fs  collider %.2fs;  load thread waited %.2fs on it\n",
                    double(loadCpuMeshUs_.load()) * 1e-6, double(loadCpuPerchUs_.load()) * 1e-6,
                    double(loadCpuColTopUs_.load()) * 1e-6, double(loadCpuVolUs_.load()) * 1e-6,
                    double(loadCpuColliderUs_.load()) * 1e-6, loadMeshWaitMs_ * 0.001);
        printBlasSince("models", blasSnapBuild_);
        std::printf("  [load] models  BLAS drain + wait %.2fs\n", loadBlasDrainMs_ * 0.001);
        std::fflush(stdout);
    }

    void reportVolumes() const;

    // -----------------------------------------------------------------------
    // THE TOOL IN THE PLAYER'S HAND, as geometry.
    //
    // Loaded exactly the way a rock is -- the same .vox reader, the same
    // Palette::forModelColor for every colour it uses, the same mesher, the
    // same triangle pool, the same bottom-level structure. It is a decor model
    // that happens to be placed by the camera instead of by the scatter, and
    // everything downstream of here treats it as one.
    //
    // MESHED AT ONE UNIT PER VOXEL, not at VOXEL_M. A held tool's voxels are a
    // few millimetres, the size depends on the pose and on the field of view,
    // and both move on a slider -- so the size lives in the instance transform
    // as a uniform scale rather than baked into vertices that would have to be
    // re-meshed every time the slider twitched. It is the only instance in this
    // scene carrying a scale, which is why KIND_HELD exists: the shader has to
    // normalise the normal it transforms. See Trace.cs.slang.
    //
    // Returns the grid's extents so the caller can build a pose around the
    // model's own box; false if the file will not load, which is not fatal --
    // an engine that refuses to start over a missing viewmodel would be a worse
    // bug than the missing viewmodel.
    // -----------------------------------------------------------------------
    int addHeldModel(const std::string &path, int *sx, int *sy, int *sz,
                     int selfMergeTol = 0) {
        VoxModel mo;
        std::string err;
        if (!voxLoad(path, &mo, &err)) {
            std::fprintf(stderr, "v2: held item %s: %s -- skipped\n", path.c_str(), err.c_str());
            return -1;
        }
        return addHeldVox(mo, path, sx, sy, sz, selfMergeTol);
    }

    // The same, for a model that was COMPOSED rather than read. The bow's draw
    // frames are cut out of one file by render/bow.h and never exist on disk as
    // models of their own, so there is nothing for addHeldModel to open; `what`
    // is only ever printed.
    // -- ...AND FOOD IS ALLOWED TO SHARE -------------------------------------
    //
    // `matchTol` of 0 is the old behaviour and is what every TOOL wants: a held
    // colour never merges, because the two dozen voxels in front of the eye are
    // the ones a player looks at closest. A tolerance instead lets a model snap
    // onto colours the table already holds, exactly as the flyer band does.
    //
    // IT EXISTS BECAUSE THE STEAK WOULD NOT FIT. The raw meat is nine colours
    // in two smooth ramps -- five reds twelve apart and four pinks -- and
    // registering all nine exactly took the palette to 255 of 255 and started
    // handing AIR to whatever loaded after it. Which model that was depended on
    // the world seed, which is the worst possible form of this bug: it moved.
    // At kModelMatch the ramps collapse onto each other and onto reds the wood
    // already owns, and a twelve-unit shift on a lump of meat is not a thing
    // anybody can see. See [[v2-palette-is-full]].
    // -- ...AND A MODEL MAY MERGE ITS OWN RAMPS, WHICH IS NOT THE SAME THING --
    //
    // `selfMergeTol` of 0 is the old behaviour and is what every TOOL wants: a
    // held colour never merges, because the two dozen voxels in front of the
    // eye are the ones a player looks at closest.
    //
    // ABOVE 0 IT MERGES WITHIN THIS MODEL AND ONLY WITHIN IT, then registers
    // each survivor EXACTLY. That is the important distinction, and getting it
    // wrong is what this parameter replaced: asking forModelColor for a
    // tolerance merges against the WHOLE TABLE, so a steak's red can be handed
    // a colour the wood already owns -- a shared entry, with whatever alpha or
    // emission that entry carries, and no way to tell from the outside.
    //
    // THE STEAK IS WHY. Raw meat is nine colours in two smooth ramps -- five
    // reds twelve apart and four pinks -- and nine exact entries is more than
    // this palette can spare for a thing the size of a hand. Merged against the
    // world it cost five and wore borrowed colours; merged against ITSELF it
    // costs the same five and wears its own. The ramp loses a step it did not
    // need: twelve units is under half of what the eye resolves on a surface
    // that small.
    int addHeldVox(const VoxModel &mo, const std::string &path, int *sx, int *sy, int *sz,
                   int selfMergeTol = 0);

    // -----------------------------------------------------------------------
    // Rebuild a held model that already exists, keeping its index.
    //
    // FOR TUNING, and the bow's arrow is the only caller: nudging it recomposes
    // all fourteen frames of the strip, and adding fourteen more models on
    // every nudge would grow the pool and the structure list for the rest of
    // the session. Same index in, same index out, so every Tool that names it
    // and every instance that points at it stay correct.
    //
    // THE NEW SLICE IS UPLOADED BEFORE THE OLD ONE IS RELEASED. Released first,
    // the allocator is free to hand the same bytes straight back -- and a frame
    // still in flight would then read this model's NEW attributes at the old
    // offset. Doing it in this order costs one slice of pool for the length of
    // the call and cannot alias.
    //
    // The structures underneath are Falcor resources, and Falcor defers a
    // resource's destruction to its frame fence, so dropping the old one here
    // does not pull it out from under a frame that is still reading it.
    // -----------------------------------------------------------------------
    bool replaceHeldVox(int index, const VoxModel &mo, const std::string &what, int *sx, int *sy,
                        int *sz);

    bool heldLoaded() const { return !held_.empty(); }
    int heldModelCount() const { return int(held_.size()); }

    // -- WHAT TABLE A HELD MODEL ACTUALLY DRAWS FROM ---------------------
    //
    // (user 2026-09-21, the fourth report: "this is what the hand held wheat
    //  still looks like: fix it", with a blue band where a red voxel is.)
    //
    // The palette entry is provably correct -- V2_HELD_LOOK prints it stored
    // byte for byte as rgb(193,56,56) at id 251, private. So the colour is
    // not the question any more; WHICH TABLE THE SHADER READS IT OUT OF is,
    // and that is matBase. A model whose matBase is 0 has no table of its
    // own, layPrivate skips it (see the guard there), and the shader falls
    // back to the wood's entry 251 -- which is a pale blue nothing drew on
    // purpose. Exposed so the load can print it rather than be reasoned
    // about for a fourth time.
    // a flyer model's colour table (0: none -- its private colours read the wood's)
    uint32_t flyerMatBase(int i) const { return (i >= 0 && i < int(flyers_.size())) ? flyers_[size_t(i)].matBase : 0u; }
    // ...and its kept voxels (addFlyerModel keepVoxels; empty otherwise), x + z*sx + y*sx*sz -- the [B] cottage's
    // hologram and its walls (ForestApp::loadBuildHouse)
    const std::vector<uint8_t> &flyerVoxels(int i) const {
        static const std::vector<uint8_t> kNone;
        return (i >= 0 && i < int(flyers_.size())) ? flyers_[size_t(i)].vol : kNone;
    }
    // ...and the id a flyer model's .vox palette entry e (1-based) was given (mat::AIR when none) -- a body built from
    // the model's own voxels (ForestApp::harvestCrop) wears its colours
    uint8_t flyerId(int i, int e) const {
        if (i < 0 || i >= int(flyers_.size()) || e < 0 || e >= int(flyers_[size_t(i)].ids.size())) return mat::AIR;
        return flyers_[size_t(i)].ids[size_t(e)];
    }
    uint32_t heldMatBase(int i) const {
        return (i >= 0 && i < int(held_.size())) ? held_[size_t(i)].matBase : 0u;
    }
    size_t heldPrivCount(int i) const {
        return (i >= 0 && i < int(held_.size())) ? held_[size_t(i)].priv.size() : 0u;
    }

    // -----------------------------------------------------------------------
    // A FLYER'S FRAME, as geometry, and it is deliberately not the held path.
    //
    // Everything a tool loads through -- the reader, the palette, the mesher,
    // the pool, the structure -- is the same. ONE number differs and it is the
    // one that decides which of two worlds the model lives in:
    //
    //   A HELD MODEL IS MESHED AT ONE UNIT PER VOXEL and shrunk by its instance
    //   transform, because a viewmodel's size is a slider and re-meshing on
    //   every twitch of it is absurd.
    //
    //   A FLYER IS MESHED AT VOXEL_M, so its vertices are already in metres and
    //   the instance transform is a TURN AND A TRANSLATION -- the same shape
    //   every tree and rock in this world carries. That is what keeps it on the
    //   terrain's own path: the tracer's note over the normal transform says
    //   every 3x3 in this scene is orthonormal, and a butterfly's is, where a
    //   voxel-scaled one would not have been.
    //
    // (The fade a flyer materialises through does put a scale back into that
    // 3x3 -- see KIND_FLYER. It is a uniform one, so the transform stays a
    // rotation times a number, and one normalise in the tracer covers it.)
    //
    // WHOLE, NOT TRIMMED, for the same reason a bow's draw frames are: the
    // eight flap frames are one animation and have to share an origin, and
    // trimming each to its own occupied bounds would shift the body sideways
    // every time a wing came up.
    // -----------------------------------------------------------------------
    // -- ...AND HOW HARD THIS ONE MAY SHARE -------------------------------
    //
    // kModelMatch is the house tolerance and the note over it is the argument
    // for the number. It is not the argument for it being the SAME number for
    // every animal: a gecko is seven voxels of one green ramp and a cobra
    // eighteen shades of the same tan, and at arm's length neither shows a
    // gradient at all. The table has 255 entries, the desert's three arrived
    // into 255 of 255, and seven colours went to AIR.
    //
    // So a species that can afford to share says so, and pays the foliage
    // guard for the privilege -- see Palette::forModelColor.
    // -- THE DEFAULT IS THE LIFE BAND'S, NOT THE HOUSE NUMBER -------------
    //
    // Every caller of this function is an animal, a particle or an editor
    // gizmo -- there is no terrain and no tree on this path -- and the note
    // over the loop below already says what that band costs: "between them they
    // wanted 158 of the ~194 entries this palette has to give, which is what
    // put it at 255 of 255 and started handing AIR to whatever loaded last".
    //
    // kModelMatch is 16 and its own note argues for the NUMBER on the evidence
    // of a SKUNK -- a 1.3 m animal whose neutral greys go blue if they are
    // moved. That argument is about moving a colour, not about sharing one, and
    // it gets weaker the smaller the animal: a butterfly is five voxels across
    // and a minnow is three.
    //
    // 28 IS STILL WELL INSIDE "the same shade". It is 11% of the range in one
    // channel, and the alternative was not a prettier duck -- it was the cherry
    // wood's pinks rendering as AIR, because the table had one entry left. A
    // caller that genuinely cannot share says so by passing 16.
    //
    // AND avoidFoliage COMES WITH IT, for the reason in Palette::forModelColor:
    // the further a colour may travel to find a neighbour, the likelier that
    // neighbour carries behaviour.
    static constexpr int kLifeMatch = 28;
    int addFlyerModel(const VoxModel &mo, const std::string &what, int *sx, int *sy, int *sz,
                      bool keepVoxels = false, int matchTol = kLifeMatch,
                      bool avoidFoliage = true);
    // ...ITS COLOURS ONLY, claimed ahead of it in the palette (addFlyerModel's first pass -- see world_held.cpp)
    void premintFlyerColours(const VoxModel &mo, int matchTol = kLifeMatch, bool avoidFoliage = true);
    // -- A RUN OF MODELS ON EVERY CORE (the boot pass, 2026-10-11) -------------
    // Between these two, addFlyerModel only takes each model's colours -- in order, so every id
    // is the one it always was -- and hands back the index it WILL have; its whole-world voxels
    // were made up front on every core (beginFlyerDefer, for `models`) and its mesh is made at
    // endFlyerDefer on every core, then each is uploaded and built in order. The tree loader's
    // ~4,000 models spent ~1.3 s of the boot on one core doing exactly those two steps.
    void beginFlyerDefer(const std::vector<const VoxModel *> &models);
    int endFlyerDefer();   // the models finished; how many

    bool flyersLoaded() const { return !flyers_.empty(); }
    size_t flyerTris(int model) const { return model >= 0 && model < int(flyers_.size()) ? flyers_[size_t(model)].triCount : 0; }   // (its mesh: what the BLAS holds)
    // ...its palette ENTRY -> material id table (HeldModel::ids), for a caller that meshes the model again itself (meshAsset
    // with it, then replaceFlyerMesh -- the caves' dug tiles, world/app_cave.cpp); null for no such model
    const std::vector<uint8_t> *flyerEntryIds(int model) const { return model >= 0 && model < int(flyers_.size()) ? &flyers_[size_t(model)].ids : nullptr; }
    // ...and the structure built again next frame (a replaced mesh is a new BLAS -- pumpStreamMeshes does the same)
    void requestTlasRebuild(const char *why = __builtin_FUNCTION()) { rebuildTlas(why); }

    // -- GIVE A FLYER MODEL'S GPU MEMORY BACK (2026-10-04) --------------------
    // (user: "Load a model 2 only when you press backslash", "Keep only the
    // parrot look that's being worn" -- the looks nobody is wearing were held in
    // VRAM for the whole session.) Its BLAS and its triangles are freed
    // kFlyerReleaseFrames frames later -- every instance is re-published each
    // frame, so by then nothing draws it -- and its index stays, empty, so no
    // other model's number moves. Never pass a model something still wears.
    // A MODEL'S STRUCTURE BYTES (its slab range; its own buffer otherwise), 0 when given back -- /vram's model census
    uint64_t flyerBlasBytes(int i) const {
        if (i < 0 || i >= int(flyers_.size()) || flyers_[size_t(i)].released) return 0;
        const Blas &b = flyers_[size_t(i)].blas;
        return b.range ? b.range->len : (b.buffer ? b.buffer->getSize() : 0);
    }
    int flyerCount() const { return int(flyers_.size()); }
    void releaseFlyerModel(int i) {
        if (i < 0 || i >= int(flyers_.size()) || flyers_[size_t(i)].released) return;
        flyerRelease_.push_back({i, frameNo_ + kFlyerReleaseFrames});
    }
    void drainFlyerReleases() {
        // NOT WHILE A TREE STILL WEARS IT (user 2026-11-13: "terrain is turning red" -- stands of one kind of tree, a blob on
        // a slope, a strip along a shore, going red as the game went on): a model given back takes its colour table with
        // it to the next model made (assignModelTables -- a cave's hundreds of pieces as you pass), and every tree slot
        // still pointing at it drew THAT model's colours. The tree band is asked first, once, for the models due: one a
        // slot still wears is kept -- structure, triangles and table -- and asked again later; said in the log
        bool anyDue = false;
        for (const auto &r : flyerRelease_)
            if (r.second <= frameNo_) { anyDue = true; break; }
        std::vector<uint32_t> worn;
        if (anyDue) {
            std::vector<uint8_t> due(flyers_.size(), 0);
            for (const auto &r : flyerRelease_)
                if (r.second <= frameNo_ && r.first >= 0 && size_t(r.first) < due.size()) due[size_t(r.first)] = 1;
            worn.assign(flyers_.size(), 0u);
            for (const TreeSlot &ts : treeSlots_)
                if (ts.model >= 0 && size_t(ts.model) < due.size() && due[size_t(ts.model)]) ++worn[size_t(ts.model)];
        }
        for (size_t k = 0; k < flyerRelease_.size();) {
            if (flyerRelease_[k].second > frameNo_) { ++k; continue; }
            if (!worn.empty() && size_t(flyerRelease_[k].first) < worn.size() && worn[size_t(flyerRelease_[k].first)] > 0) {
                static int told = 0;
                if (told < 24)
                    ++told, std::printf("v2: model %d given back while %u tree slot(s) still wear it -- kept, asked again later\n",
                                        flyerRelease_[k].first, worn[size_t(flyerRelease_[k].first)]);
                flyerRelease_[k].second = frameNo_ + 120;
                ++k;
                continue;
            }
            HeldModel &fm = flyers_[size_t(flyerRelease_[k].first)];
            if (!fm.released) {
                if (fm.tri != TriPool::kInvalid) pool_.release(fm.tri, fm.triCount);
                fm.tri = TriPool::kInvalid;
                looseRawPool_.release(fm.blas.buffer, epoch_, frameNo_);   // (a clone's own structure -- see below)
                fm.blas = Blas{};
                std::vector<uint8_t>().swap(fm.vol);
                fm.released = true;
                // ...AND ITS COLOUR TABLE FOR THE NEXT MODEL (user 2026-10-27, the caves streamed in and out: each
                // visit's hundreds of models took new tables and the material buffer only grew) -- assignModelTables
                // (never a table BORROWED from a base -- cloneFlyerMesh: the base and every other clone still read it, and
                //  the next model given it would recolour all of them -- the caves' tiles, 2026-10-28)
                if (fm.matBase != 0u && !fm.tableBorrowed) freeTables_.push_back(fm.matBase);
                fm.matBase = 0u;
            }
            flyerRelease_[k] = flyerRelease_.back();
            flyerRelease_.pop_back();
        }
        // ...AND THE MESHES A WORKED TREE'S BLOWS REPLACED (replaceFlyerMesh)
        for (size_t k = 0; k < flyerMeshRetire_.size();) {
            if (flyerMeshRetire_[k].frame > frameNo_) { ++k; continue; }
            if (flyerMeshRetire_[k].tri != TriPool::kInvalid) pool_.release(flyerMeshRetire_[k].tri, flyerMeshRetire_[k].triCount);
            // ...AND ITS STRUCTURE'S BUFFER BACK TO THE LOOSE POOL (2026-11-08, user: "as I play the game, the game gets
            // progressively laggier"). recordLooseBuild takes a result over kLooseSlabMaxBytes -- a whole cabin's -- from
            // looseRawPool_, which marks the slot busy until someone releases it, and only sweepLoose (a falling BODY)
            // ever did: every hammer blow's re-mesh of the cabin took a NEW ~17 MB buffer and the old one stayed busy for
            // good. The user's log: VRAM 9.1 -> 13.3 GB over a 10.3 GB budget while mending, 47 -> 18 rendered fps.
            // Fenced at this epoch, so nothing reuses it while a frame in flight still traces it; a buffer the pool
            // never issued (a slab range) is not found and nothing happens.
            looseRawPool_.release(flyerMeshRetire_[k].blas.buffer, epoch_, frameNo_);
            flyerMeshRetire_[k] = std::move(flyerMeshRetire_.back());
            flyerMeshRetire_.pop_back();
        }
    }

    // THE MODELS SHARE THE TRIANGLE POOL WITH THE CHUNKS, and the pool was
    // sized for the chunks alone (user 2026-09-27: "the game is really laggy
    // and stuttering ... its hitching bad"). With the trees grown past their
    // measured size (pinegen kPgGrow, oakgen/birchgen kGrow) the models took
    // ~240 MB of it, the ring filled the rest while you walked, and the pool
    // grew mid-game: a device-side copy and a blocking submit, a 427 ms frame
    // in `stream`. Called once after the models load: room for everything
    // loaded so far PLUS the whole ring, so streaming never grows it.
    // ROOM FOR THE RING TO MOVE, MADE AT LOAD (user 2026-09-27: the hitching).
    // A compacted chunk structure goes into a 64 MB slab, and a new slab was
    // created on whichever frame ran out -- 100 ms of one frame while flying
    // (the `drain` column), with VRAM near its budget. The prime fills the
    // slabs to exactly what the first ring needs; this adds headroom for the
    // ring's churn so a flight draws on slabs that already exist.
    const AsSlabHeap *asHeap() const { return asHeap_.get(); }
    void reserveAsHeadroom(uint64_t bytes);
   // see ChunkMesher

    // ROOM IN THE TRIANGLE POOL FOR WHAT WILL COME LATER (user 2026-11-22, the snow's first-fall hitch: the snowy copies
    // grew the pool 160 -> 200 MB mid-game -- a new buffer, a copy of everything and a WAITED submit, 168 ms in one
    // frame). Grown here, at load, behind the loading screen, when the free room is under `extraUnits`
    // ...and the biggest run of it free now: what one more model could take without the pool growing (TreeStream's snow
    // layers -- user 2026-11-25 test: a growth under a full card, 173 -> 216 MB, was a 243 ms frame as the snow began)
    size_t triPoolLargestFree() const { return pool_.largestFreeUnits(); }
    // ...AND A RUN OF IT KEPT FOR THEM (the same test, the next run: the streaming had taken the snow's room by the time
    // it snowed, so not one layer fitted): taken at load behind the loading screen, given back to the pool the moment the
    // snow layers start (their models then go into it without a growth), taken again once they have melted
    void holdTriRoom(size_t units) {
        if (heldTri_ != TriPool::kInvalid) return;
        heldTri_ = pool_.takeNoGrow(units);
        heldTriUnits_ = heldTri_ != TriPool::kInvalid ? units : 0;
    }
    void freeHeldTriRoom() {
        if (heldTri_ == TriPool::kInvalid) return;
        pool_.release(heldTri_, heldTriUnits_);
        heldTri_ = TriPool::kInvalid, heldTriUnits_ = 0;
    }
    uint32_t heldTri_ = TriPool::kInvalid;
    size_t heldTriUnits_ = 0;
    void reserveTriHeadroom(size_t extraUnits) {
        const size_t cap = pool_.capacityUnits(), used = pool_.usedUnits();
        if (ctx_ && cap - std::min(cap, used) < extraUnits) pool_.reserve(ctx_, used + extraUnits);
    }

    void reservePoolForStreaming(RenderContext *ctx) {
        // THE RING ONCE, NOT x1.2 (2026-10-05, the VRAM pass). The 1.2 was for
        // a [G], which holds the player's small disc as well as the destination
        // ring -- but measured peaks (tripool in the shutdown line) were 289 MB
        // over five hops against 431 walking and 455 flying the Tahoe pines, in a
        // 709 MB pool; rocky 335 and Lauterbrunnen 358 of 613. kChunkUnits and
        // kPoolSlack already carry ~30% and 15%. ~100 MB back.
        // ...AND 85% OF THE STREAMING ROOM (user 2026-10-07: "the three free memory
        // savings ... triangle pool"): measured at 3820x1990 the pines walk peaked at
        // 383 MB of 613, the Tahoe flight at 455 -- the ring's own estimate already
        // carries kChunkUnits' ~30% and kPoolSlack's 15%. ~60 MB back; a pool that
        // does run short grows (copying itself, a rare one-off).
        pool_.reserve(ctx, pool_.usedUnits() + poolStreamUnits_ * 85 / 100);
        // ...AND HAND BACK WHAT BUILDING THE MODELS BORROWED. The staging
        // buffers of the biggest trees -- vertices, indices, scratch and the
        // uncompacted structure, sixteen builds to a generation -- were sized
        // for 60 m crowns and were released on frame 0, which trim() never
        // reclaims: VRAM held all session that the streaming then allocated
        // around (BLAS `acquire` spikes of 30-90 ms, measured). The ring's own
        // builds re-grow what they actually need.
        drainCompactions(true);
        const size_t freed = vertPool_.trimIdle(deviceDone_) + idxPool_.trimIdle(deviceDone_) +
                             scratchPool_.trimIdle(deviceDone_) + rawPool_.trimIdle(deviceDone_);
        std::printf("  blas     %.0f MB of model staging handed back\n", double(freed) / (1024.0 * 1024.0));
    }

    // -- THE MATERIAL TABLE, UPLOADED ONCE PER BATCH (user 2026-09-29: "go
    //    ahead and implement everything" -- the boot-time pass) -------------
    //
    // uploadMaterials rebuilds and uploads the WHOLE table: the wood, the
    // arcade and one copy per model that has a table, which after the world's
    // assignModelTables is ~1,800 copies, 14 MB. addFlyerModel called it once
    // per animation frame and addHeldVox once per held frame -- ~1,500 times
    // between them, gigabytes of host fill and upload, and nothing reads the
    // device copy until the first frame is drawn. Measured on the --tahoe boot
    // (43.3 s warm): "life: bunnies" 9.6 s, the whole life band 14.7 s, the
    // held kit 1.7 s.
    //
    // Nested and counted. The table on the device after the outermost end is
    // the one the last unbatched call would have left, because the final call
    // IS uploadMaterials, over the same host state.
    void beginMaterialBatch() { ++matBatch_; }
    void endMaterialBatch() {
        if (matBatch_ <= 0) return;
        if (--matBatch_ == 0 && matPending_) {
            matPending_ = false;
            uploadMaterials();
        }
    }
    // Where addFlyerModel's time goes, for --load-trace. Printed at the end of
    // the flyer batch, which is the only moment it all adds up.
    void reportFlyerLoad() const {
        std::printf("  [load] flyers  %d models  toWorld %.2fs  palette %.2fs (shared %.2fs)  mesh %.2fs  "
                    "upload %.2fs  BLAS %.2fs\n",
                    flyerLoadN_, flyerToWorldMs_ / 1000.0, flyerPalMs_ / 1000.0, flyerPal1Ms_ / 1000.0,
                    flyerMeshMs_ / 1000.0, flyerUploadMs_ / 1000.0, flyerBlasMs_ / 1000.0);
        printBlasSince("flyers", blasSnapFlyer_);
        std::fflush(stdout);
    }
    // -- THE CREATURES' STRUCTURES, BUILT AS ONE BATCH (user 2026-09-27:
    //    "speed up ... the initial loading screen") -------------------------
    // addFlyerModel built each structure with buildBlas: record, submit, WAIT
    // for the device, compact -- a full GPU round trip for every one of the
    // ~450 animation frames, 4.1 s of the boot. Between begin and end each is
    // recorded the way a chunk's is and lands compacted in the one drain at
    // the end. Until then a model's Blas is its uncompacted structure, so an
    // instance written in between points at a buffer the drain recycles:
    // endFlyerBatch re-points the whole flyer band at the compacted ones.
    void beginFlyerBatch() {
        flyerBatch_ = true;
        beginMaterialBatch();
        blasSnap(blasSnapFlyer_);
    }
    void endFlyerBatch() {
        if (!flyerBatch_) return;
        flyerBatch_ = false;
        endMaterialBatch();
        if (loadTraceOn) reportFlyerLoad();
        drainCompactions(true);
        repointFlyerBand();
    }
    // (every slot of the flyer band at its model's structure AS IT IS NOW -- a batch's models were drawn uncompacted and
    //  the drain has just swapped the compacted ones in)
    void repointFlyerBand() {
        flyerLanded_ = false;
        if (flyers_.empty() || flyerBase_ < 0) return;
        for (int slot = 0; slot < kFlyerInstances; ++slot) {
            const size_t idx = size_t(flyerBase_ + slot);
            if (idx >= instanceDescs_.size()) break;
            const int mi = flyerModel_[size_t(slot)];
            size_t m = (mi >= 0 && mi < int(flyers_.size())) ? size_t(mi) : 0;
            if (!flyers_[m].blas.as) m = 0;   // a released model -- see releaseFlyerModel
            instanceDescs_[idx].accelerationStructure = flyers_[m].blas.as->getGpuAddress();
        }
        flyersDirty_ = true;
    }
    // ...AND A BATCH ENDED WITH NO WAIT ON THE DEVICE (the streaming core, 2026-11-15: the bridges' tiles). endFlyerBatch
    // drains with a sync point -- the frame stops until the GPU has run everything it was given, ~a frame's length in
    // play. Here the models simply go on being drawn uncompacted, as a chunk's were for its first frames, and their
    // compactions land in World::update's own drain a few frames on -- which re-points the band (flyerLanded_, at the
    // end of drainCompactions) and has the top level rebuilt, before that frame's structure is built. For models whose
    // only instances are flyer-band slots (never a tree's model: the tree band keeps addresses of its own).
    void endFlyerBatchLazy() {
        if (!flyerBatch_) return;
        flyerBatch_ = false;
        endMaterialBatch();
    }
    // (while on, a model added brings the material table up again only if it minted a colour -- see addFlyerModel)
    void setLazyMaterials(bool on) { matLazy_ = on; }
    // -----------------------------------------------------------------------
    // Where a dropped item is this frame.
    //
    // It draws a HELD model -- the axe you were carrying is the axe on the
    // ground -- so `model` indexes held_, not flyers_. Same batching as the
    // flock: written into the host's copy here and sent in one range by
    // flushDropInstances, because eight instances that all move is eight
    // driver calls a frame otherwise.
    // -----------------------------------------------------------------------
    //  is {axisX, axisY, axisZ, radians}, as setFlyerInstance takes it: a
    // dropped item TURNS while it hovers, and a turn about its own axis moves
    // its surface without moving the transform enough to describe it. Optional,
    // so a caller with nothing to say passes nothing.
    void setDropInstance(int slot, int model, const float *m, float tx, float ty, float tz,
                         bool show, const float *spin = nullptr);

    void flushDropInstances() {
        if (!dropsDirty_ || dropBase_ < 0 || !instanceDescBuf_ || !instanceInfo_) return;
        dropsDirty_ = false;
        const size_t base = size_t(dropBase_);
        const size_t n = std::min(size_t(kDropInstances), instanceDescs_.size() - base);
        if (n == 0) return;
        ctx_->updateBuffer(instanceDescBuf_.get(), &instanceDescs_[base],
                           base * sizeof(RtInstanceDesc), n * sizeof(RtInstanceDesc));
        ctx_->updateBuffer(instanceInfo_.get(), &instanceInfos_[base], base * sizeof(V6Instance),
                           n * sizeof(V6Instance));
    }
    int flyerModelCount() const { return int(flyers_.size()); }
    // How many slots of the flyer band the structure actually reserved. Not the
    // constant: a write past the end is dropped silently by setFlyerInstance,
    // so the two being equal is worth being able to check rather than assume.
    int flyerBandSlots() const {
        if (flyerBase_ < 0 || size_t(flyerBase_) >= instanceDescs_.size()) return 0;
        return int(std::min(size_t(kFlyerInstances), instanceDescs_.size() - size_t(flyerBase_)));
    }

    // -----------------------------------------------------------------------
    // Where one butterfly is this frame.
    //
    // `m` is the 3x3 row-major, the fade scale folded in; `tx/ty/tz` the
    // translation; `px/py/pz` how far it moved since the last frame, which the
    // motion vector needs and nothing else reads (see KIND_FLYER); `flap` how
    // far its wings rose inside that -- inner, tips, and the model's own centre
    // to measure "how far out along the wing" from (see V6Instance::flap).
    //
    // NOTHING GOES UP THE BUS HERE. Unlike the tool and the shafts, which are
    // one instance each and upload themselves, a flock is up to sixty-four
    // instances that ALL move on every frame -- and sixty-four ten-byte-ish
    // writes into a mapped buffer is a hundred and twenty-eight driver calls a
    // frame to move six kilobytes. So these write the host's own copy and
    // flushFlyerInstances sends the whole band in one go, twice.
    // -----------------------------------------------------------------------
    // `spin`, when given, is {axisX, axisY, axisZ, radians}: the instance turned
    // in place about that world axis by that angle since the last frame, which
    // no transform of it describes. See V6Instance::flapPad. It replaces the
    // `flap` reading rather than adding to it -- nothing has both.
    // `anchor`, when given, is a world point FIXED TO THE ANIMAL that the
    // motion vector is measured at instead of the model's own box centre --
    // which on a strip whose frames are different sizes is not fixed to
    // anything. See place().
    // `zSweep` true reads `flap` as a sweep along the model's own Z instead of
    // a rise along world Y -- see V6Instance::treeFlags.
    // the player's body slots (kPlayerBodySlot0..) as kMaskShadow -- first person: a shadow, no body in view
    bool playerBodyShadowOnly = false;
    // the flyer slot holding the vr showcase's studio (vr.bat), as kMaskBackdrop -- seen, lit, but casting no shadow; -1 none
    int backdropSlot = -1;
    // ...and the one holding its SHADOW-ONLY shell (kMaskShadow: the sun and the moon stopped, nothing seen); -1 none
    int shadowOnlySlot = -1;
    void setFlyerInstance(int slot, int model, const float *m, float tx, float ty, float tz,
                          const float *flap, bool show, const float *spin = nullptr,
                          const float *anchor = nullptr, bool zSweep = false);
    // THE 3D MENUS' FLYER SLOTS (user 2026-10-18: nothing in the world may block them): the ESC menu's buttons, the
    // settings' sliders and switches (and the loading bar on the first row), the crafting grid's voxels and item, and
    // the discovery's trophy. setFlyerInstance gives them kMaskHeld -- see the note there.
    static bool uiSlot(int slot) {
        return (slot >= kButtonSlot0 && slot < kButtonSlot0 + kButtonSlots) ||
               (slot >= kSliderSlot0 && slot < kCraftVoxSlot0 + kCraftVoxSlots) ||
               (slot >= kTrophySlot0 && slot < kTrophySlot0 + kTrophySlots);
    }
    // ...and whether any of them is drawn now: the tracer runs the camera's held trace for them (Tracer heldOn)
    bool uiShown() const {
        if (flyerBase_ < 0) return false;
        for (int s : {kButtonSlot0, kSliderSlot0, kTrophySlot0}) {
            const int n = s == kButtonSlot0 ? kButtonSlots
                        : s == kSliderSlot0 ? kCraftVoxSlot0 + kCraftVoxSlots - kSliderSlot0 : kTrophySlots;
            for (int i = 0; i < n; ++i) {
                const size_t idx = size_t(flyerBase_ + s + i);
                if (idx < instanceDescs_.size() && instanceDescs_[idx].instanceMask != 0) return true;
            }
        }
        return false;
    }

    // -----------------------------------------------------------------------
    // WHERE A DRAWN FLYER IS AND HOW BIG IT IS.
    //
    // `at` IS THE MIDDLE OF THE MODEL BOX, and it used to be `wasAt_` -- see
    // flyerMid_ for what that field turned into and how far under a rabbit it
    // put this answer. Everything that asks "where is this animal" gets the
    // animal now: the aim test, the arrow, the corpse burst and /locate.
    //
    // `r` is the MEAN half-extent, which is v1's own choice for its aim test
    // and it says why: "a sphere drawn around the corners of the box is far
    // wider than the animal actually looks, and that generosity is the
    // complaint being fixed." It is kept for RANKING and for reach -- how near
    // is the nearest bunny -- and is no longer what a hit is decided against.
    // See flyerBox.
    //
    // A SLOT WITH MASK 0 ANSWERS FALSE. That is the whole of "is this animal
    // on the field" as far as anything outside the population is concerned --
    // it is what --locate-test already reads through flyerShown.
    // -----------------------------------------------------------------------
    bool flyerAt(int slot, Vec3 *at, float *r) const {
        if (slot < 0 || slot >= kFlyerInstances || flyerBase_ < 0) return false;
        const size_t idx = size_t(flyerBase_ + slot);
        if (idx >= instanceDescs_.size() || !instanceDescs_[idx].instanceMask) return false;
        if (flyerModel_[size_t(slot)] < 0) return false;
        if (at) *at = flyerMid_[size_t(slot)];
        if (r) *r = flyerR_[size_t(slot)];
        return true;
    }
    // ...AND THE MOTION ITS INSTANCE REPORTS NOW (the guides' "moved since last frame" -- a TEST read, 2026-10-30)
    Vec3 flyerMotion(int slot) const {
        if (slot < 0 || slot >= kFlyerInstances || flyerBase_ < 0) return Vec3(0.0f, 0.0f, 0.0f);
        const size_t idx = size_t(flyerBase_ + slot);
        if (idx >= instanceInfos_.size()) return Vec3(0.0f, 0.0f, 0.0f);
        const float3 m = instanceInfos_[idx].prevOffset;
        return Vec3(m.x, m.y, m.z);
    }

    // -----------------------------------------------------------------------
    // ...AND THE BOX ITSELF, WHICH IS WHAT A HIT IS DECIDED AGAINST.
    //
    // A SPHERE OF THE MEAN HALF-EXTENT IS WRONG IN BOTH DIRECTIONS AT ONCE and
    // the grass snake is the clearest case: 0.5 x 1.7 m drawn, so the mean is
    // 0.37 m -- a ball that does not reach either end of the animal and sticks
    // out past both its sides. Shooting the head or the tail of a snake missed;
    // shooting the grass beside its middle hit. Measured over the band, the
    // mean half-extent is 0.4 to 2.6 times the true half extent depending on
    // the axis and the species, and the species it is WORST for are the long
    // thin ones a player has to aim at carefully.
    //
    // The box is the honest shape and the caller tests against it directly --
    // a point for an arrow, a segment for a shaft between two frames, a ray for
    // the crosshair. See ai/lifehit.h, which does all three.
    // -----------------------------------------------------------------------
    // THE TRANSFORM A FLYER SLOT IS DRAWN WITH, row-major 3x3 and translation
    // -- for an arrow standing in an animal (user 2026-09-28: "make the arrows
    // stick to the life, then they move with the arrow"). See Arrows::lifeStep.
    bool flyerTransform(int slot, float m[9], float t[3]) const {
        if (slot < 0 || slot >= kFlyerInstances || flyerBase_ < 0) return false;
        const size_t idx = size_t(flyerBase_ + slot);
        if (idx >= instanceDescs_.size() || !instanceDescs_[idx].instanceMask) return false;
        if (flyerModel_[size_t(slot)] < 0) return false;
        const auto &T = instanceDescs_[idx].transform;
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) m[r * 3 + c] = T[r][c];
            t[r] = T[r][3];
        }
        return true;
    }
    // ...AND IS THIS WORLD POINT INSIDE ONE OF ITS VOXELS -- the animal's own
    // body, not the box a hit is decided against, which for a camel is metres
    // of air round it.
    bool flyerSolidAt(int slot, const Vec3 &p) const {
        float m[9], t[3];
        if (!flyerTransform(slot, m, t)) return false;
        const int mi = flyerModel_[size_t(slot)];
        if (mi < 0 || mi >= int(flyers_.size())) return false;
        const HeldModel &fm = flyers_[size_t(mi)];
        if (fm.vol.empty()) return false;
        const float a = m[0], b = m[1], c = m[2], d = m[3], e = m[4], f = m[5], g = m[6], h = m[7], k = m[8];
        const float det = a * (e * k - f * h) - b * (d * k - f * g) + c * (d * h - e * g);
        if (fabsf(det) < 1e-12f) return false;
        const float id = 1.0f / det;
        const float q0 = p.x - t[0], q1 = p.y - t[1], q2 = p.z - t[2];
        const float lx = ((e * k - f * h) * q0 + (c * h - b * k) * q1 + (b * f - c * e) * q2) * id;
        const float ly = ((f * g - d * k) * q0 + (a * k - c * g) * q1 + (c * d - a * f) * q2) * id;
        const float lz = ((d * h - e * g) * q0 + (b * g - a * h) * q1 + (a * e - b * d) * q2) * id;
        const int x = int(floorf(lx / VOXEL_M)), y = int(floorf(ly / VOXEL_M)), z = int(floorf(lz / VOXEL_M));
        if (x < 0 || y < 0 || z < 0 || x >= fm.sx || y >= fm.sy || z >= fm.sz) return false;
        return fm.vol[size_t(x) + size_t(z) * size_t(fm.sx) + size_t(y) * size_t(fm.sx) * size_t(fm.sz)] != 0;
    }

    // A world point in a flyer's own grid, in VOXELS -- flyerSolidAt's inverse,
    // shared by the two body queries below.
    bool flyerLocalVox(int slot, const Vec3 &p, float l[3], int *modelOut) const {
        float m[9], t[3];
        if (!flyerTransform(slot, m, t)) return false;
        const int mi = flyerModel_[size_t(slot)];
        if (mi < 0 || mi >= int(flyers_.size())) return false;
        const HeldModel &fm = flyers_[size_t(mi)];
        if (fm.vol.empty()) return false;
        const float a = m[0], b = m[1], c = m[2], d = m[3], e = m[4], f = m[5], g = m[6], h = m[7], k = m[8];
        const float det = a * (e * k - f * h) - b * (d * k - f * g) + c * (d * h - e * g);
        if (fabsf(det) < 1e-12f) return false;
        const float id = 1.0f / (det * VOXEL_M);
        const float q0 = p.x - t[0], q1 = p.y - t[1], q2 = p.z - t[2];
        l[0] = ((e * k - f * h) * q0 + (c * h - b * k) * q1 + (b * f - c * e) * q2) * id;
        l[1] = ((f * g - d * k) * q0 + (a * k - c * g) * q1 + (c * d - a * f) * q2) * id;
        l[2] = ((d * h - e * g) * q0 + (b * g - a * h) * q1 + (a * e - b * d) * q2) * id;
        if (modelOut) *modelOut = mi;
        return true;
    }

    // UP TO maxN OF ITS SOLID VOXELS' CENTRES, in the world as drawn -- evenly
    // through the model -- for V2_HITBOX_AUDIT (ui/app_cinema.inl).
    int flyerVoxelSamples(int slot, std::vector<Vec3> *out, int maxN) const;

    // ...AND BACK: a point in the animal's own voxel grid, in the world as it
    // stands NOW -- what a round steers to (see Bullets::steer).
    bool flyerWorldOf(int slot, const float l[3], Vec3 *out) const {
        float m[9], t[3];
        if (!flyerTransform(slot, m, t)) return false;
        const float x = l[0] * VOXEL_M, y = l[1] * VOXEL_M, z = l[2] * VOXEL_M;
        *out = Vec3{t[0] + m[0] * x + m[1] * y + m[2] * z, t[1] + m[3] * x + m[4] * y + m[5] * z,
                    t[2] + m[6] * x + m[7] * y + m[8] * z};
        return true;
    }

    // THE AIMED VOXEL, IN THE POSE DRAWN NOW. A round follows the voxel it was
    // aimed at (App::steerRounds), held in the model's grid -- and a pose swap
    // can leave that cell AIR: a bear aimed at on all fours and reared by the
    // time the round arrives had its chest a metre further back, and the round
    // was steered through the empty cell in front of it (user 2026-09-30:
    // "when im shooting at the bear when its standing up, my bullets are going
    // straight through them"). So an empty cell is moved to the nearest solid
    // one within `reach` voxels. False if there is none.
    bool flyerSolidNear(int slot, float l[3], int reach = 16) const;

    // -- THE SEGMENT a..b AGAINST THE ANIMAL'S OWN VOXELS, EXACTLY (user
    //    2026-09-29: "hitting the camel is inconsistent ... double check that
    //    all life has consistent hitboxes") -----------------------------------
    //
    // A voxel walk (Amanatides-Woo) in the model's grid, in the pose it is
    // drawn with. The 5 cm march it replaces could step clean past a 10 cm
    // voxel crossed near an edge -- a leg, a neck, an ear -- which is a click
    // on the animal that did nothing. Returns the parameter in [0, 1] where
    // the segment first enters a solid voxel.
    bool flyerRayBody(int slot, const Vec3 &a, const Vec3 &b, float *tHit) const;

    // THE MIDDLE OF THE ANIMAL'S VOXELS, in the world -- where a test should
    // aim, since a big animal's box middle can be the air between its legs.
    bool flyerBodyMid(int slot, Vec3 *out) const;

    // HOW FAR A WORLD POINT IS FROM THE ANIMAL'S NEAREST SOLID VOXEL, in
    // metres, looked for out to maxM (anything further answers past maxM).
    // The near miss for a body too big to be judged by its box.
    float flyerBodyDist(int slot, const Vec3 &p, float maxM) const;

    // DOES A WORLD BOX HOLD ANY OF THE ANIMAL'S VOXELS, as it is drawn now (user 2026-10-19: the player's collision
    // with the life, "voxel accurate ... hugging the life")? lo..hi a world-axis box. Every solid voxel of the model
    // whose cell the box's corners reach is carried through the instance's turn and scale and tested as a cube of its
    // own drawn size about its centre -- the legs, the neck, the gap under the belly, not the box round them.
    // ...and HOW MANY of them, up to `cap` -- the walk judges a step by whether it goes deeper (Player::moveAxis)
    int flyerBoxCount(int slot, const Vec3 &lo, const Vec3 &hi, int cap) const;
    bool flyerBoxBody(int slot, const Vec3 &lo, const Vec3 &hi) const { return flyerBoxCount(slot, lo, hi, 1) > 0; }

    // A FLYER MODEL'S BOX, in voxels (addFlyerModel's sx/sy/sz) -- false for no such model
    bool flyerModelDims(int model, int *sx, int *sy, int *sz) const {
        if (model < 0 || model >= int(flyers_.size())) return false;
        *sx = flyers_[size_t(model)].sx, *sy = flyers_[size_t(model)].sy, *sz = flyers_[size_t(model)].sz;
        return true;
    }
    // ...AND THE BOX AS IT IS TURNED, NOT ITS WORLD-AXIS BOUNDS: its middle and its three half axes -- the model's x, up
    // and z, each carried through the instance's turn and scale (the player's collision with the life rides a deer's
    // own length, not the square round a deer standing at 45 degrees -- ForestApp::walkWorldWithLife)
    bool flyerAxes(int slot, Vec3 *mid, Vec3 ax[3]) const {
        float m[9], t[3];
        if (!flyerTransform(slot, m, t)) return false;
        const HeldModel &fm = flyers_[size_t(flyerModel_[size_t(slot)])];
        const float h[3] = {0.5f * float(fm.sx) * VOXEL_M, 0.5f * float(fm.sy) * VOXEL_M, 0.5f * float(fm.sz) * VOXEL_M};
        for (int c = 0; c < 3; ++c) ax[c] = Vec3(m[0 + c] * h[c], m[3 + c] * h[c], m[6 + c] * h[c]);
        if (mid) *mid = flyerMid_[size_t(slot)];
        return true;
    }
    bool flyerBox(int slot, Vec3 *mid, Vec3 *half) const {
        if (slot < 0 || slot >= kFlyerInstances || flyerBase_ < 0) return false;
        const size_t idx = size_t(flyerBase_ + slot);
        if (idx >= instanceDescs_.size() || !instanceDescs_[idx].instanceMask) return false;
        if (flyerModel_[size_t(slot)] < 0) return false;
        if (mid) *mid = flyerMid_[size_t(slot)];
        if (half) *half = flyerHalf_[size_t(slot)];
        return true;
    }

    // -----------------------------------------------------------------------
    // THIS ANIMAL HAS JUST BEEN STRUCK, AND BY HOW MUCH IT IS STILL GLOWING.
    //
    // See V6Instance::hurt for what the shader does with it. Written straight
    // into the host's copy and picked up by the next flushFlyerInstances, which
    // the population's own publish already calls every frame -- so a flash
    // costs one float and no extra upload.
    //
    // WRITTEN AFTER THE POPULATION'S PUBLISH, not before: setFlyerInstance does
    // not touch this field, but a slot that stops being drawn keeps whatever it
    // last held, and a recycled slot would then be born bleeding. LifeHits
    // clears it to zero when the blink ends for exactly that reason.
    // -----------------------------------------------------------------------
    void setFlyerHurt(int slot, float k) {
        if (flyerBase_ < 0 || slot < 0 || slot >= kFlyerInstances) return;
        const size_t idx = size_t(flyerBase_ + slot);
        if (idx >= instanceInfos_.size()) return;
        if (instanceInfos_[idx].hurt == k) return;   // nothing changed: no upload
        instanceInfos_[idx].hurt = k;
        flyersDirty_ = true;
    }

    // ...and how much of it the camera sees through (V6Instance::fade, 0 solid -- the E menu's side items)
    void setFlyerFade(int slot, float k) {
        if (flyerBase_ < 0 || slot < 0 || slot >= kFlyerInstances) return;
        const size_t idx = size_t(flyerBase_ + slot);
        if (idx >= instanceInfos_.size()) return;
        // ...AND A FADED ONE ON THE GLASS MASK (user 2026-10-25: "the transparent items ... very jittery"): the camera's
        // traces never meet it -- its own unjittered pass draws it (Trace.cs.slang, MASK_GLASS). Every frame: the
        // slot's publish has just put back its usual mask. A hidden slot (mask 0) stays hidden.
        if (k > 0.0f && idx < instanceDescs_.size() && instanceDescs_[idx].instanceMask != 0 &&
            instanceDescs_[idx].instanceMask != kMaskGlass) {
            instanceDescs_[idx].instanceMask = kMaskGlass;
            flyersDirty_ = true;
        }
        if (instanceInfos_[idx].fade == k) return;
        instanceInfos_[idx].fade = k;
        flyersDirty_ = true;
    }

    // The quarter turn the slot is drawn with. Only the yaw: see shatterFlyer.
    float flyerYaw(int slot) const {
        if (slot < 0 || slot >= kFlyerInstances || flyerBase_ < 0) return 0.0f;
        const size_t idx = size_t(flyerBase_ + slot);
        if (idx >= instanceDescs_.size()) return 0.0f;
        return std::atan2(instanceDescs_[idx].transform[0][2], instanceDescs_[idx].transform[0][0]);
    }

    // -----------------------------------------------------------------------
    // AND IT COMES APART -- v1'S phShatter, ON THE BAND.
    //
    // (user 2026-09-14: "when killing life, the life breaks apart into multiple
    // pieces".)
    //
    // EIGHT OCTANTS OF THE MODEL'S OWN BOX, which is v1's rule and its own
    // reason: "the 2x2x2 split of the body's own local bbox is what makes them
    // read as broken parts rather than confetti -- each piece is a contiguous
    // quadrant of the animal." A lone voxel is litter, not a piece, and
    // spawnDebris already refuses those (count < 2).
    //
    // THE CUBE IS THE MODEL, CENTRED. spawnDebris takes an n-cube and places
    // the body at the voxels' own centre of mass measured from that cube's
    // middle -- so handing it the SAME centre for all eight, with each octant's
    // voxels in their own part of the cube, puts every piece exactly where that
    // part of the animal was. Nothing has to work out where a quadrant goes.
    //
    // YAW ONLY, AND THAT IS A SIMPLIFICATION worth naming. A walking animal is
    // drawn with a yaw and nothing else, so for the mammals, the frog and the
    // ant this is exact. A butterfly or a fish also rolls and pitches, and its
    // pieces are born square to the world instead. They are tumbling within a
    // frame -- omega is up to 3.5 rad/s -- so what it costs is the first
    // frame's orientation, and what it buys is not carrying a second rotation
    // convention through a path that has never needed one.
    //
    // Returns how many pieces actually made it into the world.
    // -----------------------------------------------------------------------
    // The two rolls a shatter needs. A corpse coming apart is the one thing in
    // this file that WANTS to differ run to run, so it takes the ordinary
    // generator rather than the world hash everything else here is built on:
    // the hash exists so a place looks the same every time you walk to it, and
    // a death is not a place.
    static float unitRand() { return float(std::rand()) / float(RAND_MAX); }
    static float jitter(float span) { return (unitRand() - 0.5f) * span; }

    // V2_KILL_PROF=1 (2026-10-04, user: "when killing life ... really bad
    // hitching"): where a shatterFlyer's milliseconds go -- see spawnPiece.
    double killProfMesh_ = 0.0, killProfBlas_ = 0.0, killProfBody_ = 0.0, killProfSplit_[5] = {};
    // whole: NOT broken -- the animal as one loot body in its own colours (a fish landed on the rod, user 2026-10-24:
    // "when the player catches a fish, dont break it up into meat peices, keep it in its fish form")
    int shatterFlyer(Physics &ph, int slot, const Vec3 &awayFrom, double nowMs,
                     uint8_t takesAs = kDebrisSoft, bool whole = false);
    // ...ITS CORE, for any volume (the player's own body on its death -- PlayerBody::bakeVolume): vol sx x sy x sz in a
    // model's x + z*sx + y*sx*sz layout, its middle at `at`, turned by `yaw`
    // chunkVox: the pieces' target (the partition every felled tree goes through); a body under two of them breaks in
    // octants. The player's own is smaller (kPlayerChunkVox -- see the death in app_actions.cpp)
    int shatterVolume(Physics &ph, const std::vector<uint8_t> &vol, int sx, int sy, int sz, uint32_t volBase,
                      const Vec3 &at, float yaw, const Vec3 &awayFrom, double nowMs, uint8_t takesAs = kDebrisSoft,
                      int chunkVox = kFellChunkVox, bool whole = false, bool wreck = false);
    // A WRECK (user 2026-11-14: "if the plane crashes into the ground in breaks into chunks. much like the trees when the
    // get felled"): a kept flyer model (a vehicle's body -- addFlyerModel keep) through shatterVolume in its OWN colours,
    // tree-sized pieces built as a felled tree's (makeLooseBody), not meat, not loot; flung along `vel` (the vehicle's
    // own, a share of it) with a bigger pop than a corpse's. -> the pieces made
    int shatterWreck(Physics &ph, int model, const Vec3 &at, float yaw, const Vec3 &vel, double nowMs);
    Vec3 wreckVel_{0.0f, 0.0f, 0.0f};   // (shatterVolume's wreck: the vehicle's velocity, for the pieces' fling)
    float wreckBurst_ = 1.0f;           // (...and its burst out of the middle, times this -- a missile's crater, 3)
    // -- A BIG CORPSE COMES APART OVER A FEW FRAMES (user 2026-10-11: "when I shot a moose and the
    //    red chunks appeared, my game hitched hard") ---------------------------------------------
    // The moose is 3,824 voxels = 183 tree-sized pieces (the one chunk rule), and every piece is a
    // mesh, a structure and a hull -- all of it on the kill's frame, and 183 new bodies landing on
    // one solver step. shatterFlyer still decides every piece on that frame (its cube, where, how
    // fast: cheap); the pieces are BUILT from corpseQ_ against kCorpseBudgetMs a frame (at least
    // kCorpseMinPerFrame), the rest the frames after -- ~6 frames for a moose. Small animals' few
    // pieces all go on the kill's frame, as before. pumpCorpse runs at the top of updateDebris.
    struct CorpsePiece {
        std::vector<uint8_t> cube;
        int m = 0;
        Vec3 mid, vel, spin;
        float yaw = 0.0f;
        uint8_t takesAs = 0;
        uint32_t matBase = 0;
        int win = -1;          // the corpse's shared window (-2: none needed) -- see spawnPiece
        double killMs = 0.0;   // its bleeding starts at the kill, not at its build (corpseFade)
        bool ownColours = false;   // the whole animal (shatterVolume's whole): loot as meat is, NOT recoloured red
        bool wreck = false;        // a vehicle's piece (shatterWreck): its own colours, not meat, not loot
        double meatLife = 0.0;     // >0: roadkill's own life (meatLifeOverride at the kill -- the piece may be built frames later)
    };
    std::deque<CorpsePiece> corpseQ_;
    std::unordered_map<int, int> corpseWinLeft_;   // window -> its pieces still queued (the queue's hold)
    static constexpr double kCorpseBudgetMs = 2.5;
    static constexpr int kCorpseMinPerFrame = 6;
    int spawnCorpsePiece(Physics &ph, CorpsePiece &p, double nowMs);
    int spawnLootBody(Physics &ph, CorpsePiece &p, uint32_t matBase, double nowMs);   // a kill's meat, as a tree's piece
    void pumpCorpse(Physics &ph, double nowMs);

    // -----------------------------------------------------------------------
    // WHAT EACH DEBRIS SLOT WAS DRAWN WITH LAST FRAME -- for its motion.
    //
    // (user 2026-09-22: "the trees are flickering when the player chops them
    //  down", reported twice.)
    //
    // THE MOTION VECTOR OF A LOOSE BODY WAS ITS CENTRE'S, AND NOTHING ELSE.
    // place() hands the tracer how far the instance's box centre travelled,
    // and the tracer moves every surface of the instance by that. Right for a
    // chip sliding; wrong for anything that TURNS -- and a felled tree does
    // nothing but turn: a 26 m trunk going over about its butt was reported to
    // Ray Reconstruction as moving its butt half as far as its crown really
    // did, and its crown half as far. Every pixel of a falling tree carried a
    // motion vector that was wrong by up to half its real motion, which is the
    // lie DLSS turns into smearing and flicker -- the songbird perch bug over
    // again (see place), at the size of a tree. The oak and the cherry are the
    // biggest and slowest-turning, and were the ones that looked worst.
    //
    // So a debris instance carries its rotation too: `cur` is what this frame
    // wrote, `drawn` is what the last frame uploaded (copied across once a
    // frame in flushDebrisInstances), and setDebrisInstance sends the
    // difference -- the translation of the instance ORIGIN in prevOffset and
    // the turn as an axis-angle in V6Instance::flap, which only flyers
    // otherwise read. Trace.cs.slang reprojects each hit through both.
    // -----------------------------------------------------------------------
    struct SlotXf {
        float m[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        float t[3] = {0, 0, 0};
        bool valid = false;
    };
    std::array<SlotXf, kDebrisInstances> debrisCurXf_{}, debrisDrawnXf_{};
    // The rotation taking a vector of the body NOW back to where it pointed
    // THEN, as axis * angle: Delta = was * now^T, whose skew part is
    // 2 sin(theta) [k]x.
    static float3 rotationSince(const float *was, const float *now) {
        float dm[9];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                dm[r * 3 + c] = was[r * 3 + 0] * now[c * 3 + 0] + was[r * 3 + 1] * now[c * 3 + 1] +
                                was[r * 3 + 2] * now[c * 3 + 2];
        const float vx = 0.5f * (dm[7] - dm[5]), vy = 0.5f * (dm[2] - dm[6]),
                    vz = 0.5f * (dm[3] - dm[1]);
        const float sn = sqrtf(vx * vx + vy * vy + vz * vz);
        const float cs = 0.5f * (dm[0] + dm[4] + dm[8] - 1.0f);
        if (sn < 1e-7f) return float3(0.0f, 0.0f, 0.0f);
        const float k = atan2f(sn, cs) / sn;
        return float3(vx * k, vy * k, vz * k);
    }

    // The loose band, in two writes, once a frame and before the refit.
    void flushDebrisInstances() {
        // WHAT IS UPLOADED THIS FRAME IS "LAST FRAME" TO THE NEXT ONE -- see
        // SlotXf. Before the dirty test: a frame that changed nothing still
        // ends with cur and drawn equal, which is what it drew.
        debrisDrawnXf_ = debrisCurXf_;
        if (!debrisDirty_ || debrisBase_ < 0 || !instanceDescBuf_ || !instanceInfo_) return;
        debrisDirty_ = false;
        const size_t base = size_t(debrisBase_);
        if (base >= instanceDescs_.size()) return;
        const size_t n = std::min(size_t(kDebrisInstances), instanceDescs_.size() - base);
        if (n == 0) return;
        ctx_->updateBuffer(instanceDescBuf_.get(), &instanceDescs_[base],
                           base * sizeof(RtInstanceDesc), n * sizeof(RtInstanceDesc));
        ctx_->updateBuffer(instanceInfo_.get(), &instanceInfos_[base], base * sizeof(V6Instance),
                           n * sizeof(V6Instance));
    }

    // One loose body's instance: the solver's pose, as a transform.
    // A BODY'S ROTATION AS A MATRIX, row major, body axes into world.
    //
    // Written out three times before this: here to draw with, in debrisClip to
    // ask where the shapes are, and in the swing ray to go the other way. One
    // of the three being wrong is a thing you see rather than a thing you can
    // debug, so there is one of them now.
    static void quatMat3(const float *q, float *m) {
        const float x = q[0], y = q[1], z = q[2], w = q[3];
        m[0] = 1.0f - 2.0f * (y * y + z * z);
        m[1] = 2.0f * (x * y - z * w);
        m[2] = 2.0f * (x * z + y * w);
        m[3] = 2.0f * (x * y + z * w);
        m[4] = 1.0f - 2.0f * (x * x + z * z);
        m[5] = 2.0f * (y * z - x * w);
        m[6] = 2.0f * (x * z - y * w);
        m[7] = 2.0f * (y * z + x * w);
        m[8] = 1.0f - 2.0f * (x * x + y * y);
    }

    void setDebrisInstance(int slot, const Vec3 &p, const float *q);

    // v1's blink, as a fade: full at the cut, out after kHurtMs, and nothing at
    // all for every ordinary chip -- hurtT0 stays at its birth sentinel unless
    // shatterFlyer sets it.
    // THE TIME RATHER THAN THE BODY, because a member function's SIGNATURE has
    // to name types that are already declared and Debris is four thousand lines
    // below this. The body could have said d.hurtT0 quite happily.
    // -- RED FOR AS LONG AS IT EXISTS, AND THAT IS THE WHOLE RULE --------
    //
    // (user 2026-09-15: "you also seems to have 2 different versions of the
    // dead life, you have the red peices but also regular peices. there should
    // be no regular peices when a life dies. just red ones.")
    //
    // THE TWO VERSIONS WERE THE SAME PIECES, BEFORE AND AFTER. This faded to
    // ZERO at 500 ms -- v1's blink -- but v1 also DELETES its pieces at 500 ms,
    // so the fade ending and the piece ending are one moment there. Here the
    // pieces now lie on the ground for half a second after they settle, which
    // is longer: so for the rest of that time they were ordinary grey debris
    // sitting where an animal died. Two versions of the dead life, exactly as
    // described, and both of them this one.
    //
    // So the blink runs as v1 steps it -- twelve phases over the first half
    // second -- and then HOLDS rather than reaching zero. A corpse piece is
    // never not red; it is only ever less red.
    static float corpseFade(double hurtT0, double nowMs) {
        if (hurtT0 < -1e8) return 0.0f;
        const double e = (nowMs - hurtT0) / 500.0;   // kHurtMs, and see lifehit.h
        if (e < 0.0) return 0.0f;
        if (e >= 1.0) return kCorpseRedFloor;
        const int phase = int(e * 12.0);   // twelve phases, as v1 steps it
        const float f = 1.0f - float(phase) / 12.0f;
        return f < kCorpseRedFloor ? kCorpseRedFloor : f;
    }

    // -----------------------------------------------------------------------
    // A STATIC WINDOW MAY BE SHARED -- see the windows at the end of
    // revealShatter. Every place that used to removeStatic a body's window
    // hands it back through here instead: a shared one goes when its LAST
    // holder lets go, anything else goes at once, exactly as before.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // A SETTLED PIECE IS TAKEN OUT OF THE SOLVER -- AND PUT BACK THE MOMENT
    // ANYTHING UNDER IT CHANGES.
    //
    // (user 2026-09-22: "the cherry and oak trees seem to break on a delay",
    //  the third time.)
    //
    // --fell-live, four oaks felled six seconds apart in the real frame loop:
    // the piles NEVER went to sleep. 1,650 of 1,766 bodies were still awake
    // twenty seconds after the last break, the solver took 85 ms of every
    // frame, and the game ran at 11 fps for as long as anyone watched. The
    // headless test had shown one isolated pile asleep at 13 s; in play the
    // piles merge, and PhysX only puts an ISLAND to sleep when every one of its
    // bodies is still at once -- with thousands in one island, one of them
    // always shivers. Longer frames then run more substeps, and it spirals.
    //
    // SO A PIECE THAT HAS BEEN STILL FOR kFreezeAfterMs GOES KINEMATIC: it
    // keeps its place, stays solid for everything else, and costs the solver
    // nothing -- and a kinematic body is not part of any island, so the piles
    // around it fall apart into small ones that can sleep. You collect it the
    // same way (the absorb makes it kinematic anyway).
    //
    // NOTHING FLOATS, SO TWO RULES:
    //   * it freezes only on something FIXED -- a static or another frozen
    //     piece, straight down (Physics::supportBelow). One lying on a piece
    //     that is still free to slide waits for that one first.
    //   * anything that could take its support away THAWS what is near it:
    //     a dig, a carve, a tree felled, a piece collected, retired or broken.
    //     They queue here (the callers do not all hold the Physics) and are
    //     applied at the top of the next updateDebris.
    // -----------------------------------------------------------------------
    static constexpr double kFreezeAfterMs = 1000.0;
    static constexpr float kFreezeLin = 0.15f;   // m/s -- slower than this is "still"
    static constexpr double kRestMs = 300.0;      // ...for this long, on support: it rests (updateDebris -- every loose body)
    // a body turning in place: its angular damping (updateDebris). 20, not 4 (user 2026-10-13: "the rock that gets
    // seperated from the base is rocking too. can you completely remove this rocking effect from unstatic objects"):
    // at 4 a piece balanced on an edge kept rocking for two seconds, gravity re-pushing it each swing; at 20 a swing
    // is gone in a fifth of a second. A body really rolling (0.4 m/s or more along) keeps its spin.
    static constexpr float kBrakeAngDamp = 20.0f;
    static constexpr float kFreezeAng = 0.30f;   // rad/s
    static constexpr float kThawPadM = 1.5f;     // a stack's worth above what changed
    // ...and a loose piece's: ONE VOXEL. A change that takes its floor
    // meets its own box, and whatever rests on it the solver wakes in turn.
    // 0.3 m still woke pieces lying beside a hole, and a chip goes to sleep at
    // kDebrisSleepThresh while it is still creeping (~0.1 m/s), so a needless
    // wake is a visible 3 cm roll on every round -- measured, --chip-hold-test.
    static constexpr float kWakePadM = VOXEL_M;
    struct ThawAt {
        Vec3 at;
        float r;
        double t0;   // anything born after this was built from the world as it now is
        bool world;  // the STATIC world changed here, so windows over it are stale
    };
    std::vector<ThawAt> thawQueue_;
    int frozenNow_ = 0, thawedTotal_ = 0;
    // WHERE THE LAST updateDebris WENT -- for --fell-live's hitch lines.
    double udDrainMs_ = 0.0, udThawMs_ = 0.0, udStumpMs_ = 0.0, udWakeMs_ = 0.0;
    std::chrono::steady_clock::time_point udLoopT0_{};
    void debrisPhases(double *drain, double *thaw, double *stump, double *wake) const {
        *drain = udDrainMs_;
        *thaw = udThawMs_;
        *stump = udStumpMs_;
        *wake = udWakeMs_;
    }
    // WHY THE REST ARE NOT FROZEN, counted over the last updateDebris.
    int whyMoving_ = 0, whyOnNothing_ = 0, whyOnMoving_ = 0;
    void freezeWhy(int *moving, int *onNothing, int *onMoving) const {
        *moving = whyMoving_; *onNothing = whyOnNothing_; *onMoving = whyOnMoving_;
    }
    // `world`: the static world itself changed here (a dig, a carve, a tree
    // leaving it), so every window over the spot is stale too. False when only
    // a loose body went -- windows never hold loose bodies.
    void thawAt(const Vec3 &at, float r, bool world = false) {
        thawQueue_.push_back(ThawAt{at, r + kThawPadM, lastDebrisMs_, world});
    }
    int frozenPieces() const { return frozenNow_; }
    // WHAT A PIECE IS RESTING ON -- Physics::supportBelow's answer, for tests.
    int debrisSupport(const Physics &ph, int slot) const {
        if (slot < 0 || slot >= kDebrisInstances || !debris_[slot].live) return -1;
        const Debris &d = debris_[slot];
        return ph.supportBelow(d.phys, d.pos,
                               maxf(d.halfM[0], maxf(d.halfM[1], d.halfM[2])) + 0.35f);
    }
    // --fell-live's axe: strike the newest felled trunk through carveDebris,
    // the door a swing uses, a quarter of the way up its own box and nearest
    // its middle column -- the trunk, not the crown. Returns the slot hit.
    int testHitFelled(Physics &ph, double nowMs, int radiusVox);
    // --fell-live: A CENSUS OF EVERYTHING THAT IS THAT TREE (user 2026-09-30: "I
    // saw a tree fall, break into pieces, but there was a duplicate that stayed
    // behind"). Within r of where it stood: every live body, split by what it
    // is -- a WHOLE felled trunk (not a piece: one of these still alive after
    // the break is a duplicate), the visible pieces, the unseen ones -- every
    // STANDING tree instance still drawn there (near and far), and the shatter
    // hand-off state. One line; the test prints it each second.
    void felledCensus(Physics &ph, double nowMs, float x, float z, float r, std::string *out) const;
    // --fell-live V2_FELL_LIVE_HIT_REVEAL: a blow on the tree in the frames it is
    // held after its pieces are shown -- the window that made the tree twice
    // (see debrisRay). -2 when nothing is held; else whether the blow carved.
    int testHitRetiringParent(Physics &ph, double nowMs, int radiusVox) {
        const int p = shatterRetire_;
        if (p < 0 || p >= kDebrisInstances || !debris_[p].live || debris_[p].vox.empty()) return -2;
        const Debris &d = debris_[p];
        DebrisHit h;
        h.slot = p;
        h.vox[0] = -1;
        for (int y = d.vsy / 4; y < d.vsy && h.vox[0] < 0; ++y)
            for (int z = 0; z < d.vsz && h.vox[0] < 0; ++z)
                for (int x = 0; x < d.vsx; ++x)
                    if (d.vox[size_t(x) + size_t(z) * size_t(d.vsx) + size_t(y) * size_t(d.vsx) * size_t(d.vsz)] !=
                        mat::AIR) {
                        h.vox[0] = x, h.vox[1] = y, h.vox[2] = z;
                        break;
                    }
        if (h.vox[0] < 0) return -2;
        h.takes = d.takesAs;
        return carveDebris(ph, h, radiusVox, nowMs) ? 1 : 0;
    }
    // HOW MANY LIVE, SHOWN PIECES ARE MASKED OFF IN THE INSTANCE ARRAY RIGHT
    // NOW -- i.e. would be missing from a frame drawn at this moment. Zero
    // between updates is the promise rebuildTlas keeps; see --chip-hold-test.
    int debrisMissingFromTlas() const {
        if (debrisBase_ < 0) return 0;
        int n = 0;
        for (int i = 0; i < kDebrisInstances; ++i) {
            const Debris &d = debris_[i];
            if (!d.live || d.unseen || d.absorbing) continue;
            const size_t idx = size_t(debrisBase_ + i);
            if (idx < instanceDescs_.size() && instanceDescs_[idx].instanceMask == 0) ++n;
        }
        return n;
    }
    // EVERY LIVE PIECE, for the app's splash into water (user 2026-11-18: "when chunks fell into the water.. have them create
    // a splash effect"): f(slot, its body's position, when it was born -- a reused slot is a new piece)
    template <class F> void forEachLiveDebris(F &&f) const {
        for (int i = 0; i < kDebrisInstances; ++i) {
            const Debris &d = debris_[i];
            if (d.live && !d.absorbing && !d.unseen) f(i, d.pos, d.bornMs);
        }
    }
    int debrisShownCount() const {
        int n = 0;
        for (int i = 0; i < kDebrisInstances; ++i)
            if (debris_[i].live && !debris_[i].unseen && !debris_[i].absorbing) ++n;
        return n;
    }
    bool debrisFrozen(int slot) const {
        return slot >= 0 && slot < kDebrisInstances && debris_[slot].live && debris_[slot].frozen;
    }
    // -- ...AND ITS FLOOR IS CUT AGAIN FROM THE GROUND AS IT IS NOW ----------
    //
    // THAWING ALONE WOULD NOT HAVE BEEN ENOUGH, and this was true before any
    // piece was ever frozen: a loose body stands on its WINDOW, which is a
    // snapshot of the terrain taken when it was cut, and nothing ever re-cut
    // one after a dig. A chip, a log or a piece resting over ground the player
    // then dug away stayed up on the ground that used to be there. So every
    // body near a change also gives its window up -- a shared one is struck off
    // the join list at once, so nobody joins the stale copy -- and updateDebris
    // hands it a fresh one on the next pass, the ordinary way.
    void applyThaws(Physics &ph);
    std::map<int, int> winRefs_;   // static id -> holders, for shared windows only
    // WHILE A CORPSE COMES APART: the one window all its pieces stand in (a shared
    // window, in winShared_), -2 when there was nothing near enough to cut one, -1
    // otherwise -- spawnPiece reads it. See shatterFlyer.
    int pieceWindow_ = -1;
    // ...AND WHAT EACH SHARED ONE COVERS, and when it was cut -- see shareWindow.
    struct SharedWin {
        Vec3 lo{0, 0, 0}, hi{0, 0, 0};
        double bornMs = 0.0;
    };
    std::map<int, SharedWin> winShared_;
    int winSharedBuilt_ = 0, winSharedJoined_ = 0;   // for --fell-test
    int winSharedTried_ = 0;   // cuts attempted, found something or not -- see shareWindow
    std::vector<long long> winFailCells_;   // cells whose cut came back empty at winFailAtMs_
    double winFailAtMs_ = -1.0;
    // HOW MANY TIMES THE FLOOR BACKSTOP HAS LIFTED A PIECE -- see updateDebris.
    // A piece resting on the ground must never be one of them.
    int floorClamps_ = 0;
    int floorClamps() const { return floorClamps_; }
    void sharedWindowStats(int *alive, int *built, int *joined) const {
        *alive = int(winShared_.size());
        *built = winSharedBuilt_;
        *joined = winSharedJoined_;
    }
    void dropWindow(Physics &ph, int &w, bool wakeTouching = true) {
        if (w < 0) return;
        const auto it = winRefs_.find(w);
        if (it != winRefs_.end()) {
            if (--it->second > 0) { w = -1; return; }
            winRefs_.erase(it);
            winShared_.erase(w);
        }
        ph.removeStatic(w, wakeTouching);
        w = -1;
    }

    // -----------------------------------------------------------------------
    // PUT A PIECE ON A SHARED WINDOW: one that already covers it, or a new one
    // cut to a kWinShareCellM cell that the next piece to arrive can join.
    //
    // (user 2026-09-22: "the trees are flickering when the player chops them
    //  down. the cherry and oak trees are significantly delayed".)
    //
    // WHY THIS AND NOT ONE WINDOW A PIECE. Measured on a felled oak, 896
    // pieces: with a window each, the solver ran 1.0-1.5 s PER SECOND for as
    // long as anyone watched -- 60 steps a second over 20 ms, 860 bodies still
    // awake at fifteen seconds -- against ~100 ms for the pine's 218. The
    // counters named it: 300 static actors and 56,000 static boxes, most of
    // them copies of the same few square metres of ground. A piece that
    // rolled out of its window cut a private 3.2 m one and cut it again every
    // metre it moved, and REMOVING A STATIC WAKES EVERYTHING TOUCHING IT -- so
    // the pile kept waking itself, never slept, and every waking body met
    // every overlapping copy of the ground.
    //
    // A SHARED WINDOW IS ONLY JOINED WHILE IT IS FRESH (kWinShareAgeMs). It is
    // a snapshot of the world when it was cut, and a piece arriving much later
    // should see the ground as it is now -- dug, felled or built on since.
    // `mayBuild` is the per-frame budget: joining is free, cutting is not.
    // -----------------------------------------------------------------------
    bool shareWindow(Physics &ph, int slot, double nowMs, bool mayBuild);
    // ...AND WHEN THE STATIC WORLD IN A BOX CHANGES UNDER THEM (a house struck down -- ForestApp::houseCollapse): every
    // window that overlaps it is a snapshot of what stood there, so none may be joined again and every body holding one
    // cuts a fresh one (user 2026-12-13, a picture: the cabin's chunks hanging in the air where the lookout had stood --
    // they had joined a window cut round its base by the bite chunks minutes before, the tower still in it). See the .cpp
    void staleWindowsIn(Physics &ph, const Vec3 &lo, const Vec3 &hi);

    void retireDebris(Physics &ph, int slot);
    void creditAbsorbed(int slot);   // the voxel memory takes a piece that reached the player -- see VoxKind


    // The whole band, in two writes. Called once a frame, before refitTlas.
    // ...AND NOW ONLY THAT ONCE (2026-11-28, the optimisation pass: ~30 places call this, each to put up what it just
    // published -- and each call sent the WHOLE band, ~16 k slots, ~2 MB. The inventory alone called it once a cell every
    // frame with the menu shut: --profile put 3.1 ms of GPU and 1.2 ms of CPU a frame there). A call marks it; the band
    // goes up once, at refitTlas / rebuildTlasNow's start and again before the trace if anything was published between
    // (flushFlyerInstancesNow) -- every publish still reaches the frame it was made in. V2_FLYER_FLUSH_OLD=1: at once
    void flushFlyerInstances() {
        static const bool kOld = std::getenv("V2_FLYER_FLUSH_OLD") != nullptr;
        if (kOld) flushFlyerInstancesNow();
    }
    void flushFlyerInstancesNow() {
        if (!flyersDirty_ || flyerBase_ < 0 || !instanceDescBuf_ || !instanceInfo_) return;
        flyersDirty_ = false;
        const size_t base = size_t(flyerBase_);
        const size_t n = std::min(size_t(kFlyerInstances), instanceDescs_.size() - base);
        if (n == 0) return;
        withStageMask([&] {
            ctx_->updateBuffer(instanceDescBuf_.get(), &instanceDescs_[base],
                               base * sizeof(RtInstanceDesc), n * sizeof(RtInstanceDesc));
        });
        ctx_->updateBuffer(instanceInfo_.get(), &instanceInfos_[base], base * sizeof(V6Instance),
                           n * sizeof(V6Instance));
    }

    // -- THE DECK IS A LEVEL OF ITS OWN (user 2026-10-23: "there are life and wheat and other assets in the asset
    //    editor? ... There should be nothing in the asset editor other then the platform, and the trees") ------------
    // The life, the wheat, the campfires, the bees... publish into this band round the PLAYER, and the player is on the
    // deck. While staged, every flyer slot but the deck's tree (kBunnySlot0), the player's own body (F5) and the 3D
    // menus goes to the device MASKED OFF -- the host copy keeps its mask, so stepping off the deck shows them again
    // with no republish (setStage rebuilds, and the rebuild uploads the host copy whole).
    static bool stageSlot(int slot) {
        return slot == kBunnySlot0 || (slot >= kDeckKitSlot0 && slot < kDeckKitSlot0 + kDeckKitSlots) || uiSlot(slot) ||
               (slot >= kPlayerBodySlot0 && slot < kPlayerBodySlot0 + kPlayerBodySlots);
    }
    // ...and the cave slots too, on the 1 cm deck (1cm.bat): its tree's blocks are drawn in them (ForestApp::publishDeck1cm)
    bool stageCaveSlots = false;
    // ...and the barrels' on redstone.bat's deck (its barrel of iron and diamond tools -- ui/app_redstone.cpp)
    bool stageBarrelSlots = false;
    template <class F>
    void withStageMask(F &&upload) {
        if (!stage_ || flyerBase_ < 0) {
            upload();
            return;
        }
        std::vector<std::pair<size_t, uint32_t>> kept;
        for (int s = 0; s < kFlyerInstances; ++s) {
            const size_t i = size_t(flyerBase_ + s);
            if (i >= instanceDescs_.size()) break;
            if (stageSlot(s) || (stageCaveSlots && s >= kCaveSlot0 && s < kCaveSlot0 + kCaveSlots) ||
                (stageBarrelSlots && s >= kBarrelSlot0 && s < kBarrelSlot0 + kBarrelSlots) ||
                instanceDescs_[i].instanceMask == 0)
                continue;
            kept.push_back({i, uint32_t(instanceDescs_[i].instanceMask)});
            instanceDescs_[i].instanceMask = 0;
        }
        upload();
        for (const auto &k : kept) instanceDescs_[k.first].instanceMask = k.second;
    }

    // -----------------------------------------------------------------------
    // Where the tool is this frame, and a REFIT rather than a rebuild.
    //
    // `m` is the 3x3 in row-major order, scale included; `tx/ty/tz` the
    // translation. `show` false hides it by zeroing the instance mask, which is
    // how a hidden tool costs nothing: the traversal rejects it before it looks
    // at the geometry, and the slot stays in the structure so the refit below
    // still has the same instance count it was built with.
    //
    // A REFIT, AND THAT IS THE WHOLE REASON THIS IS AFFORDABLE. Rebuilding the
    // top-level structure costs 1.15 ms on this scene -- measured, over 31
    // rebuilds at 42 000 instances -- against a 3.28 ms median frame, so doing
    // it every frame to move one 19-voxel model would have been a third of the
    // frame rate. An update reuses the tree and only moves the box that
    // changed, which is exactly the case it is designed for: one instance
    // moving a little, every other one standing still.
    //
    // AND ONLY 64 BYTES GO UP THE BUS. The held item is instance ZERO, always,
    // so its descriptor sits at offset 0 and the other forty-two thousand are
    // left alone. Uploading the whole array every frame would have cost more
    // than the refit.
    // -----------------------------------------------------------------------
    // inWorld (user 2026-10-12: "the hand held items dont show in third person. make them show"): in F5 the tool is
    // in the body's fist, an ordinary thing in the world -- MASK_WORLD and KIND_FLYER, its motion tracked like the
    // shafts' -- not the camera's own held trace, which wins its pixel over everything (the body, the trees).
    void setHeldInstance(int model, const float *m, float tx, float ty, float tz, bool show, bool inWorld = false);

    // -----------------------------------------------------------------------
    // One shaft, in the slot it was given. `m` null hides it.
    //
    // The arrow slots follow the held one, so slot i is instance 1 + i and its
    // descriptor is at a fixed offset like the tool's. Same 64-byte write, same
    // refit -- see setHeldInstance for why that is what makes any of this
    // affordable.
    //
    // `px/py/pz` is how far the shaft travelled since the last frame, and it is
    // the whole of what stops it ghosting: see the note over the reserve below
    // for what the static-world formula does to something moving this fast, and
    // V6Instance::prevOffset for what the tracer does with this. Zero while it
    // stands in the ground, which is the honest answer there.
    // -----------------------------------------------------------------------
    // `fresh`: a NEW tenant of the slot (a shot that took a landed arrow's slot, a shaft moved by a re-base) -- no
    // motion from where the last one stood (user 2026-10-30: "sometimes in game, my arrows stop working and start
    // losing control")
    void setArrowInstance(int slot, int model, const float *m, float tx, float ty, float tz,
                          bool show, bool fresh = false);
    // THE LEFT HAND (user 2026-10-12: the torch): one held model in its own slot after the shafts -- see
    // rebuildTlas. Same 64-byte write and refit as the right hand's.
    void setOffHandInstance(int model, const float *m, float tx, float ty, float tz, bool show);
    // ...AND ONE ROW OF THE ROD'S LINE (see kLinePieceInstances): MASK_HELD with the first-person tool, MASK_WORLD with
    // the tool in the F5 body's fist (inWorld, as setHeldInstance's)
    void setLinePieceInstance(int slot, int model, const float *m, float tx, float ty, float tz, bool show,
                              bool inWorld);
    // ...the band's slots [0, n) to the GPU in one write each (the set above only fills the arrays)
    void flushLinePieces(int n);

    // -----------------------------------------------------------------------
    // Fold this frame's writes into the structure.
    //
    // ONE UPDATE FOR ALL OF THEM. The tool and every shaft are written first
    // and the tree is walked once afterwards; refitting per instance would pay
    // the traversal thirteen times for the same frame.
    // -----------------------------------------------------------------------
    void refitTlas();

    // -----------------------------------------------------------------------
    // The palette, as the shader's material table.
    //
    // A SEPARATE FUNCTION BECAUSE THE TABLE CAN GAIN ENTRIES AFTER init(). Every
    // model registers its colours through Palette::forModelColor as it loads,
    // and until the axe there was nothing that loaded outside this class -- so
    // the upload sat inline at the end of init() and the table was final the
    // moment it ran. render/helditem.h registers the held model's colours the
    // same way and then asks for this, which is the whole of what it needs from
    // the world: the tool indexes the same table as every rock, so it is shaded
    // by the same materials rather than by a set of its own.
    //
    // The palette is a fixed 255 entries whose fields line up one for one with
    // the shader's material record, but they are separate structs on purpose:
    // MaterialLook belongs to the world builder and V6Material to the pipeline,
    // and the day one of them gains a field the other does not need, this loop
    // is the only thing that has to know.
    // Set one entry's alpha and push the table again. The fly's wing is the
    // only caller -- see Critters::load.
    void setMaterialAlpha(uint8_t id, float a) {
        palette.setAlpha(id, a);
        uploadMaterials();
    }

    // ...and the whole dielectric surface at once -- see Palette::setGlass.
    void setMaterialGlass(uint8_t id, float a, float rough, float spec, float diffuse) {
        palette.setGlass(id, a, rough, spec, diffuse);
        uploadMaterials();
    }

    // -- TWO TABLES IN ONE BUFFER, AND NOTHING IS EVER SWAPPED --------------
    //
    // (user 2026-09-18: "cant you give me seperate tables? one palete table
    // for the sandbox world and one for the arcade with the fps maps".)
    //
    // THE WOOD'S mat::COUNT ENTRIES ARE THE LOWER HALF AND THE LEVEL'S ARE THE
    // UPPER HALF. Both go up together, every time, from every caller this
    // function already had. Which half a ray reads is `V6Params::matBase` --
    // 0 in the wood, mat::COUNT in the level -- one uint in a constant buffer
    // that is rewritten every frame anyway. The material id in the mesh stays
    // a uint8 and nothing about the geometry, the BLAS or the collider changes.
    //
    // THIS IS THE THIRD ATTEMPT AT A PER-PLACE TABLE AND THE FIRST THAT WORKS,
    // for one reason: it does not do the thing the other two did. Both of
    // those kept a single 255-entry buffer and SWAPPED ITS CONTENTS at the
    // door -- once by rebuilding the buffer, once by updating it in place --
    // and neither ever reached the screen. That was measured hard at the time:
    // entry 243 was forced to pure magenta, the upload printed (1,0,1) going
    // in, the level's mesh really did carry id 243 on 552,327 voxels, and the
    // map still rendered in the WOOD's colours. Nobody found out why, and this
    // does not need anybody to: THERE IS NO SWAP. The buffer is written with
    // both tables in it by the same start-up calls that always wrote it, and
    // the door does not touch it.
    //
    // WHY IT IS SAFE TO GIVE THE LEVEL A WHOLE TABLE: the wood is not in the
    // acceleration structure while the level is open (see setLevel), so the
    // two can never disagree on screen about what entry 243 means.
    void uploadMaterials();
    bool uploadMaterialsGrow(uint32_t oldTables, const std::vector<uint32_t> &reused);   // (only new / reused tables up -- false: the full path)

    // How many chunks the last edit asked to be re-meshed -- for --swing-log.
    int lastRemesh = 0;

    // ONE TURNED COLUMN, and everything needed to put it back exactly -- v1's
    // `tilled` array by another name. `y` is the voxel that came away; y-1 is
    // the one that became tilled earth.
    struct Till {
        int i = 0, j = 0, y = 0;
        uint8_t prevTop = 0, prevBelow = 0;
        float at = 0.0f;
        // ...AND WHETHER A SEED WENT IN IT. See plantAt: this is the whole of
        // what planting means here, and it is what stops the revert.
        bool planted = false;
        // ...AND WHETHER A SEED IS OWED BACK WHEN THIS BED GOES. Set on ONE
        // column of a planting -- see plantAt.
        bool seeded = false;
        // The scatter this bite put away, as chunk key + decor slot. Only the
        // FIRST column of a bite carries the list -- one bite is one disc and
        // one set of flowers, and hanging a copy off all eighty-one columns
        // would show them again on the first column to come back rather than
        // the last. See hideScatterOn.
        std::vector<std::pair<long long, int>> hidden;
    };
    std::vector<Till> tilled_;
    // v1's TILL_MS, in seconds.
    static constexpr float kTillSec = 45.0f;

    // -----------------------------------------------------------------------
    // IS THIS FLYER SLOT ACTUALLY BEING DRAWN?
    //
    // THE ONE QUESTION EVERY TEST IN THIS ENGINE HAD BEEN UNABLE TO ASK. A
    // population lives on the host -- it spawns, it steps, /locate finds it,
    // --clip-test counts it -- and the ONLY thing that puts it on the screen is
    // a publish into this band. setFlyerInstance drops a slot outside the band
    // without a word, so a run that is two short is a species that exists
    // everywhere except in front of you, and nothing anywhere would say so.
    //
    // That is what happened to the frog. See kCritterSlots.
    // -----------------------------------------------------------------------
    bool flyerShown(int slot) const {
        if (flyers_.empty() || flyerBase_ < 0 || slot < 0 || slot >= kFlyerInstances) return false;
        const size_t idx = size_t(flyerBase_ + slot);
        if (idx >= instanceDescs_.size()) return false;
        return instanceDescs_[idx].instanceMask != 0;
    }

    size_t chunkCount() const { return chunks_.size(); }

    // WHERE ONE LOOSE PIECE IS AND WHAT IT IS DOING. For the headless fell
    // test, which is the only way this engine can be watched without opening a
    // window over whatever the user is doing -- see App::runFellTest.
    // IS THIS PIECE STILL FALLING, OR IS IT ON ITS WAY TO THE PLAYER.
    //
    // For --shaft-test, and it exists because the first run of that test
    // reported a chip "thrown to the surface" that was doing nothing of the
    // kind: it was being COLLECTED. An absorb is a kinematic lerp to the eye
    // with no collision in it, so a chip four metres down rises through solid
    // ground at fifteen metres a second and looks exactly like an ejection.
    bool debrisAbsorbing(int slot) const {
        if (slot < 0 || slot >= kDebrisInstances) return false;
        return debris_[slot].live && debris_[slot].absorbing;
    }

    // The solver's handle for a loose piece, so a test can ask the physics
    // about it directly. See --kill-test's corpse trace.
    // The piece's own half extents, for the corpse trace: a thin slab and a
    // cube behave very differently against a height field.
    void debrisHalf(int slot, float *hx, float *hy, float *hz) const {
        if (slot < 0 || slot >= kDebrisInstances) return;
        *hx = debris_[slot].halfM[0];
        *hy = debris_[slot].halfM[1];
        *hz = debris_[slot].halfM[2];
    }

    int debrisBody(int slot) const {
        return (slot < 0 || slot >= kDebrisInstances) ? -1 : debris_[slot].phys;
    }
    // (a test's read -- /stonego report) the piece's window, -1 none; its half-size, the largest axis
    int debrisWindow(int slot) const { return (slot < 0 || slot >= kDebrisInstances) ? -1 : debris_[slot].window; }
    float debrisHalfM(int slot) const {
        return (slot < 0 || slot >= kDebrisInstances) ? 0.0f
                                                      : maxf(debris_[slot].halfM[0], maxf(debris_[slot].halfM[1], debris_[slot].halfM[2]));
    }

    bool debrisPose(int slot, Vec3 *p, float *quat) const {
        if (slot < 0 || slot >= kDebrisInstances || !debris_[slot].live) return false;
        if (p) *p = debris_[slot].pos;
        if (quat)
            for (int k = 0; k < 4; ++k) quat[k] = debris_[slot].quat[k];
        return true;
    }

    // -----------------------------------------------------------------------
    // A POINT ON A BODY THAT IS ACTUALLY MADE OF SOMETHING.
    //
    // The bounding box of a felled tree is mostly air -- it is a long thin
    // thing lying at an angle inside a big box -- so "the middle of its bounds"
    // is a point in space beside the log about as often as it is the log. Same
    // trap runFellTest hit aiming at a standing birch, and it is solved the
    // same way: find where the model is SOLID and aim at that.
    //
    // The solid voxel nearest the solid centroid, as a world point. For the
    // test harness, which has to stand somewhere and swing.
    // -----------------------------------------------------------------------
    // `butt` NARROWS IT TO THE THICK END -- the model's own lowest solid rows,
    // which for a felled tree is the cut face and the bare trunk under the
    // branches. That is where a person chops a log, and it is the only aim that
    // asks the question "can this be cut IN HALF" rather than "can a branch be
    // knocked off": the centroid of a pine's voxels is out in the needles.
    bool debrisAim(int slot, Vec3 *outW, bool butt = false) const;

    // HOW MUCH OF A BODY IS LEFT -- for --fell-test's chop phase, which is the
    // only way to watch a log being broken up without opening a window over
    // whatever the user is doing. -1 if that slot holds nothing.
    int debrisVoxels(int slot) const {
        if (slot < 0 || slot >= kDebrisInstances || !debris_[slot].live) return -1;
        int n = 0;
        for (uint8_t v : debris_[slot].vox)
            if (v != mat::AIR) ++n;
        return n;
    }

    void debrisVel(Physics &ph, int slot, Vec3 *lin, Vec3 *ang) const {
        if (slot < 0 || slot >= kDebrisInstances || !debris_[slot].live) return;
        ph.velocityOf(debris_[slot].phys, lin, ang);
    }

    // -- WHAT THE LOOSE POOL IS HOLDING, BY KIND -------------------------
    //
    // For --kill-test. "There should only be the broken up red peices" is a
    // claim about two populations in one pool, and counting them apart is the
    // only way to tell a corpse from a chip: a corpse piece is scenery (so the
    // player cannot absorb it) and carries hurtT0 (so it draws red), and an
    // ordinary chip is neither.
    void debrisKinds(int *red, int *plain) const {
        *red = 0;
        *plain = 0;
        for (const Debris &d : debris_) {
            if (!d.live) continue;
            if (d.hurtT0 > -1e8 && d.scenery) ++(*red);
            else ++(*plain);
        }
    }

    int looseCount() const {
        int k = 0;
        for (const Debris &d : debris_)
            if (d.live) ++k;
        return k;
    }

    // -----------------------------------------------------------------------
    // WHICH LOOSE BODY IS AT THIS POINT -- for a shaft that has just struck.
    //
    // (user 2026-09-20: "have the arrow go with whatever it landed on ... it
    //  should fall with the chunk for example, or go with the lifes peices.")
    //
    // `gen` comes back as the body's birth stamp and it is not decoration: a
    // slot is recycled, and without a generation a shaft goes on riding
    // whatever piece lands in the slot its own piece vacated. v1 uses the same
    // trick for the same reason and says so -- "B.born is stamped fresh on
    // every placement, so it doubles as a generation number".
    //
    // NEAREST WINS rather than first, because a kill spawns a dozen pieces at
    // once and the shaft belongs in the one it is actually touching.
    // -----------------------------------------------------------------------
    int bodyNear(const Vec3 &p, float slackM, double *gen) const;

    // -----------------------------------------------------------------------
    // EVERY LOOSE BODY, FOR A TEST TO LOOK AT.
    //
    // bodyNear above answers "is there one HERE", which is the question the
    // swing and the arrow ask and the wrong one for a harness: a body spawned
    // in the wrong PLACE is invisible to a search that already assumes the
    // right place. That is exactly how a transposed spoil cube survived two
    // rounds of fixing -- see World::mow. This hands back where they all are,
    // so a test can say "three sheaves, and one of them is 3 km up".
    //
    // Fills at most `maxOut` and returns how many are live, which may be more.
    // -----------------------------------------------------------------------
    int debrisLive(Vec3 *out, int maxOut) const {
        int n = 0;
        for (int i = 0; i < kDebrisInstances; ++i) {
            if (!debris_[i].live) continue;
            if (out && n < maxOut) out[n] = debris_[i].pos;
            ++n;
        }
        return n;
    }

    // Where that body is NOW, or false if it has gone or been recycled.
    bool bodyPose(int i, double gen, Vec3 *pos, float q[4]) const {
        if (i < 0 || i >= kDebrisInstances) return false;
        const Debris &d = debris_[i];
        if (!d.live || d.bornMs != gen) return false;
        if (pos) *pos = d.pos;
        if (q) {
            q[0] = d.quat[0];
            q[1] = d.quat[1];
            q[2] = d.quat[2];
            q[3] = d.quat[3];
        }
        return true;
    }

    // -----------------------------------------------------------------------
    // THE FIRST LOOSE BODY UNDER A RAY -- THE OTHER HALF OF THE SWING.
    //
    // "when a tree falls, or something that was static and is now a rigid body,
    // the player is unable to interact with that felled object."
    //
    // They could not, and no amount of aiming would have helped. swingRayModels
    // walks `w.solids`, which is the list of things PLACED in the world, and the
    // instant a tree is felled it stops being one of those: it is a rigid body
    // in the debris band, drawn from a different instance band, and it was never
    // under the crosshair as far as the tool was concerned. The tree you can see
    // lying in front of you was, to every question the swing asked, not there.
    //
    // So the bodies are asked directly, and asked THE SAME WAY the standing ones
    // are -- the ray is turned into each body's frame and marched through its
    // own voxels. That is what makes an axe land on the trunk and pass between
    // two branches, and it is the same function the standing tree gets: see
    // rayVoxelGrid, which was lifted out of rayModelVoxels for this.
    //
    // A BODY WEARS A FULL ROTATION and a placement wears a quarter turn, which
    // is the only real difference: a felled tree comes to rest at whatever angle
    // the ground gave it. The inverse of a rotation is its transpose, so the
    // change of frame is nine multiplies and no trigonometry.
    //
    // THE VOXELS AND NOT THE COLLIDER. The boxes the solver has are the trunk at
    // forty centimetre cells with the canopy left out -- swing at those and you
    // strike air a third of a metre off the bark, and cannot touch a branch at
    // all. See Debris::vox.
    // -----------------------------------------------------------------------
    bool debrisRay(const Vec3 &eye, const Vec3 &dir, float maxT, DebrisHit *out) const;

    // -- A FALLING TREE ON THE PLAYER (user 2026-10-19: "add a mechanic where if the tree falls down on the player,
    //    the player takes damage") -----------------------------------------------------------------------------------
    // The felled body (Debris::felled) whose VOXELS are in the world box lo..hi -- the player's -- and how fast the
    // wood there is moving, from its pose last call (so call it every frame: it keeps that pose for every felled body,
    // in or out of the box). -1 for none. A log lying still answers ~0 m/s; a crown coming down, metres a second.
    int felledCrush(const Vec3 &lo, const Vec3 &hi, float dt, Vec3 *point, float *speed, double *born);
    // -- A TREE STARTS TO GO (user 2026-10-19: "find a high quality tree cracking noises that indicate that a tree is
    //    falling. so when the tree fells a tree it plays the sound") ----------------------------------------------------
    // Each tree that started down since the last call (from its cut, a man's height up), and each that has met the
    // ground (from the middle of its trunk lying there) -- see FellSound. A stump coming away is not one.
    // -- THE THUD IS WHEN IT STOPS FALLING (user 2026-10-19: "the "thud" still isnt at the right time. it needs to
    //    happen right as the tree hits the ground") --------------------------------------------------------------------
    // The tilt's "met the terrain" was the wrong moment: the FIRST point of the tree's whole outline to touch -- a
    // bough on a rise, the crown on a slope -- and a 7 m tree measured "landing" at 12 degrees, with all of its fall
    // still to come under the solver. So every felled tree is watched instead (thudWatch_, from its fell): the middle of
    // its body, then of its pieces once it has broken, and its fall speed over kThudSpanS -- the thud is the frame that
    // speed collapses after a real fall (kThudMinV, to under kThudDrop of its peak) once its middle has come down at
    // least kThudFallFrac of its height (a notched top settling onto its stump stops too, a few cm in). One that never falls that hard
    // (a stump dropping into its notch) never thuds; one watched past kThudGiveUpS is let go silent.
    void thudWatchTick(float dt);
    void takeFellSounds(std::vector<FellSound> *out) {
        out->swap(fellSounds_);
        fellSounds_.clear();
    }
    // (the test's hand, /crushgo): a felled body still tipping over -- the ground point 60% of its height out along
    // its fall, where its upper trunk comes down. False when none is tipping.
    bool felledLanding(Vec3 *out, float frac = 0.6f) const {
        for (int i = 0; i < kDebrisInstances; ++i) {
            const Debris &d = debris_[i];
            if (!d.live || !d.felled || d.tilt != 1 || d.unseen) continue;
            const Vec3 fall{-d.tipAxis.z, 0.0f, d.tipAxis.x};
            *out = Vec3{d.tiltPivot.x + fall.x * frac * d.tiltH, d.tiltPivot.y, d.tiltPivot.z + fall.z * frac * d.tiltH};
            return true;
        }
        return false;
    }
    // ...and every felled body's distance from a point, for the crush log: how many are live, the nearest's centre
    int felledNear(const Vec3 &p, float *nearestM) const {
        int n = 0;
        float best = 1e30f;
        for (int i = 0; i < kDebrisInstances; ++i) {
            const Debris &d = debris_[i];
            if (!d.live || !d.felled) continue;
            ++n;
            const float dx = d.pos.x - p.x, dy = d.pos.y - p.y, dz = d.pos.z - p.z;
            best = std::min(best, std::sqrt(dx * dx + dy * dy + dz * dz));
        }
        if (nearestM) *nearestM = best;
        return n;
    }

    // -----------------------------------------------------------------------
    // A BITE OUT OF A LOOSE BODY.
    //
    // carveModel, asked of a body instead of an instance, and deliberately the
    // same shape of function: a sphere of radiusVox around the struck voxel,
    // the material of everything removed kept as spoil, and the spoil handed
    // back so the caller can throw it as a chunk the player can collect. What
    // an axe does to a standing trunk it now does to the one on the ground, and
    // it does it with the same numbers.
    // -----------------------------------------------------------------------
    bool carveDebris(Physics &ph, const DebrisHit &h, int radiusVox, double nowMs,
                     std::vector<uint8_t> *spoil = nullptr, int *spoilN = nullptr,
                     Vec3 *spoilAt = nullptr, float *spoilYaw = nullptr);

    // -----------------------------------------------------------------------
    // WHAT IS LEFT OF A BODY AFTER A BITE -- AND HOW MANY THINGS IT IS.
    //
    // "...and it break even when felled on the ground." This is the break.
    //
    // A bite is only a hole until it reaches the far side of the trunk. On the
    // blow that does, the wood is two six-connected pieces, and they are made
    // into two bodies wearing the pose and the motion of the one they came out
    // of -- so the log is in half, both halves keep rolling if it was rolling,
    // and neither of them snaps upright.
    //
    // THE SHAPE DECIDES, NOT A COUNT OF BLOWS. Exactly as fellTree decides what
    // comes down by what is no longer standing on the ground rather than by how
    // many times it has been hit. A log chopped at one end gives a short piece
    // and a long one; chopped in the middle it gives two of a length; chopped
    // where a branch forks it gives you the branch. Nothing anywhere holds a
    // hit point.
    //
    // A LONE VOXEL IS STILL NOT A CHUNK -- v1's rule, and the reason the floor
    // below exists: the rim of a sphere clips a stray voxel across a gap, and
    // without a floor every third blow would spend a debris slot on a speck.
    //
    // -----------------------------------------------------------------------
    // AND A PIECE ONLY COMES OFF WHERE THE AXE CUT IT.
    //
    // This is the whole of `cutVox`, and it is not a refinement -- without it
    // the feature is broken. MEASURED: one blow at the base of a felled pine
    // turned it into EIGHTEEN BODIES. The model is not one six-connected solid
    // as authored; its canopy is a scatter of leaf clumps that touch the
    // branches diagonally or not at all, and they had been travelling with the
    // tree only because nothing had ever asked. The first bite asked, and
    // seventeen clumps of forty voxels each took seventeen of the sixty-four
    // debris slots and rained out of the sky.
    //
    // fellTree meets the same fact and answers it the same way -- see
    // ModelTemplate::bornLoose, which is what three pines falling over on their
    // first blow cost to find: what a BLOW did is the difference between now
    // and how the model was drawn, never the state of the model on its own.
    //
    // So a piece separates only if the bite is touching it. Everything else
    // stays in the body it was in, still disconnected, exactly as it has been
    // since it was authored. A log cut through gives two logs because both ends
    // are at the cut; a pine chopped at the butt keeps its canopy, because a
    // clump twelve metres up is not something an axe at the butt has touched.
    // -----------------------------------------------------------------------
    bool breakDebris(Physics &ph, int slot, double nowMs, const int cutVox[3], int cutR);

    // -----------------------------------------------------------------------
    // THE MESH FOLLOWS THE VOXELS, and nothing else changes.
    //
    // The bite has to be VISIBLE on the frame it lands -- that is the whole of
    // a tool feeling like it works -- and it is the only thing this does.
    //
    // IT COSTS WHAT FELLING COSTS, and it is worth writing the number down:
    // --fell-test measures 22.7 ms for a blow on a felled pine, bite, re-mesh
    // and break together. That is one frame and a half, once per swing, and it
    // is the same work fellTree does on the blow that brings the tree down --
    // the whole volume meshed and a structure built over it.
    //
    // A SMALL BODY IS FREE. The cost is the model BOX, and a pine's is 99 x 260
    // x 95 whatever is left in it; a piece chopped off one is trimmed to its own
    // extents when it is born (see breakDebris) and re-meshes in microseconds.
    // So the expensive case is the first few blows on a whole tree, and it gets
    // cheaper as the tree comes apart.
    //
    // carveModel's answer to the same problem is Remesher -- queue it, keep
    // drawing the previous mesh for a frame. That is not available here: a job
    // is keyed by chunk and decor slot and adopted into a placed INSTANCE, and
    // a body is neither. Worth doing if a hitch per swing is ever felt.
    // -----------------------------------------------------------------------
    bool remeshDebris(int slot);

    // -----------------------------------------------------------------------
    // A BODY BORN OUT OF ANOTHER ONE.
    //
    // fellTree makes the first body of a tree's life out of an INSTANCE; this
    // makes the ones after that out of a body, which is a different set of
    // knowns: there is no placement to read a quarter turn off, no chunk to
    // leave a stump in, and a rotation that is whatever the ground gave it.
    // What it shares with fellTree is everything that matters -- greedy boxes
    // off the piece's own voxels rather than a convex hull, timber's density
    // and a mass taken from the boxes, and the surrounding world as a static to
    // rest on.
    // -----------------------------------------------------------------------
    bool makeLooseBody(Physics &ph, int slot, std::vector<uint8_t> &&vox, int sx, int sy, int sz,
                       const Vec3 &originOff, const Vec3 &pos, const float *quat, const Vec3 &lin,
                       const Vec3 &ang, bool felled, bool scenery, uint8_t takesAs,
                       const float3 &tint, double bornMs, double nowMs,
                       bool withWindow = true,
                       // THE COLLIDER'S FIRST CELL. kFellCellM for everything cut
                       // out of a tree; spawnCutPlant starts at one voxel.
                       float cell0 = kFellCellM,
                       // ...AND A SKIN off every box, metres (a boulder's piece: see finishStreamFell)
                       float skinM = 0.0f);

    // =======================================================================
    // A FELLED TREE BREAKS WHEN IT LANDS, AND THE PIECES ARE LOOT.
    //
    // (user 2026-09-19: "implement the mechanic from v1 where when the tree
    //  lands on the ground it breaks up into smaller chunks that can then be
    //  absorbed by the player".)
    //
    // v1's phShatterTree, which was itself written to the same instruction --
    // "can you make the trees break in pieces when it falls over? not at the
    // moment the player chomps the tree down, but the moment the tree hits the
    // terrain. Then the player can just absorb the tree all in one go." Both
    // halves are here: the break, and `loot`, which is what turns a felled
    // trunk from scenery into something you can carry.
    //
    // ---- WHY THE PIECES ARE GROWN AND NOT DICED --------------------------
    //
    // A SPATIAL GRID CANNOT MAKE THEM THE SAME SIZE. A crown is dense in the
    // middle and thin at the rim, so equal BOXES hold wildly unequal numbers of
    // voxels -- v1 measured a 4x spread out of cells that were all the same
    // shape. Counting is the only way to make the size the constant.
    //
    // A PIECE MUST ALSO BE ONE CONNECTED LUMP. v1: "make it where chunks voxels
    // have to be touching eachother and cannot be seperated by air" -- a piece
    // holding two blobs bound together only by the body transform leaves the far
    // one hanging in mid air, which is a floating voxel by another name and this
    // engine has a rule about those.
    //
    // So all K pieces grow AT ONCE from K seeds spread through a Morton
    // ordering, claiming ONE cell each per round. v1 arrived at exactly this
    // after two attempts that each got one of the two properties:
    //
    //   * growing pieces one at a time lets a greedy blob take its quota and
    //     walk past cells that then have nobody to join;
    //   * claiming a whole SHELL per round is not a fixed amount of growth --
    //     a seed inside a solid trunk claims 26 cells in the round a seed out
    //     on a one-voxel branch claims two, so the frontiers advance at the
    //     same rate in ROUNDS and wildly different rates in VOXELS.
    //
    // One cell per piece per round makes the growth RATE the constant, so every
    // piece still growing has the same count at every moment.
    //
    // ---- ...AND BOUNDED IN EXTENT, NOT ONLY IN COUNT ---------------------
    //
    // Also v1's, also measured: "the birch is leaving these long trunks in
    // tact". A bole is a few voxels across, so the only direction a seed inside
    // it can grow is ALONG the trunk and the same 300 voxels come out as a rod
    // -- 4 x 56 x 7, against a median longest axis of 16. A cell that would push
    // a piece's bounding box past `span` on any axis is refused; refusing is not
    // discarding, because the fill pass below picks it up.
    //
    // THE SPAN SCALES WITH THE PIECE, which v1's fixed 22 did not have to. v1
    // had 256 body slots and its biggest tree was 86k voxels; this engine has
    // 64 and its oaks are 460k, so a piece here is up to twenty times the size
    // and 22 voxels of box could not hold one however dense it was. The cube
    // root of the quota is the honest scale for a lump of that many voxels, and
    // 3x it is loose enough that a piece can be a log rather than a die.
    //
    // ---- WHAT THE SLOT TABLE COSTS ---------------------------------------
    //
    // K IS BOUNDED BY THE FREE SLOTS and that is the whole budget. A tree
    // therefore comes apart into FEWER, BIGGER pieces in a busy scene rather
    // than losing any of itself, and kFellSlotsKeep is held back so that felling
    // a tree does not leave the world unable to cut anything else.
    //
    // ...AND EVERY PIECE IS COLLECTABLE WHATEVER ITS SIZE. kAbsorbSize is 600
    // voxels and a piece of a 460k-voxel oak is thousands, so on size alone
    // every one of them would be refused -- v1 hit this exactly ("I want the
    // player to be able to absorb the entire tree that fell") and answered it
    // the same way: the limit exists to stop someone pocketing a hillside, and
    // a tree they have just felled is the one mass they are owed. Debris::loot
    // is that exemption. It is NOT a licence to vacuum: the pieces also carry
    // kFellLootReachM, so they are walked up to rather than drawn in from
    // across the clearing.
    // =======================================================================
    // The worst shatter this run, so the console says what it cost rather
    // than the player having to feel it. Only a new record prints.
    // -----------------------------------------------------------------------
    // CHUNKS WAITING TO BE BUILT -- the deferred half of a shatter.
    //
    // (user 2026-09-19: "can you continue to optimize the hitching caused by
    //  the chunks breaking apart".)
    //
    // MEASURED, and the measurement is why the fix is a queue rather than a
    // faster loop: a felled oak took 271 ms, of which the flood-fill partition
    // was 110 ms and BUILDING THE BODIES was 135 -- a mesh and a BLAS each,
    // 1.7 ms a piece, eighty times over. Three attempts to make the partition
    // cheaper bought 9 ms between them (see [[v2-shatter-cost]]); the bodies
    // are irreducible work, and there are twice as many of them now that a
    // chunk is half the size.
    //
    // So they are not all built on the frame the tree lands. The partition
    // still happens at once -- it has to, it is one pass over the whole volume
    // -- and the pieces it produces are drained a few per frame. A tree comes
    // apart over about a second instead of stopping the game for a sixth of
    // one, and the player sees it break up rather than blink.
    //
    // EACH ENTRY CARRIES ITS PARENT'S MOTION, because by the time it is built
    // the parent slot has been retired and there is nothing left to ask. That
    // is also why the velocity is copied and not re-read: the pieces of one
    // tree should fly apart as one tree did, not as whatever the physics is
    // doing several frames later.
    // -----------------------------------------------------------------------
    struct PendingChunk {
        std::vector<uint8_t> vox;
        int sx = 0, sy = 0, sz = 0;
        Vec3 off{0, 0, 0}, pos{0, 0, 0}, lin{0, 0, 0}, ang{0, 0, 0};
        float3 tint{1.0f, 1.0f, 1.0f};
        float quat[4] = {0, 0, 0, 1};
        uint8_t takesAs = 0;
        uint32_t matBase = 0;   // the parent's colour table -- see spawnDebris
        double bornMs = 0.0;
        bool absorbNow = false;   // see Debris::absorbNow
        bool wheat = false;       // see Debris::wheat
        bool asFoliage = false;   // see Debris::asFoliage
        bool asString = false;    // see Debris::asString
        // -- WHAT THE PARENT WAS, WHICH THE PIECES INHERIT -------------
        //
        // (user 2026-09-20, the FOURTH report: "the wheat still doesnt break
        //  into peices".)
        //
        // THE PIECES WERE BORN LOOT, WITH A 2.6 m REACH, and you are standing
        // directly over the wheat you just cut. Sixteen of them appeared and
        // every one was absorbed on the frame it appeared -- which on screen
        // is the plant vanishing, which is the report. It is the identical
        // failure the first version of this had at kArrowAbsorbM (1.6 m), one
        // layer deeper, and the engine already had it written down: "it also
        // undid markScenery: the chunks are born `loot`, which is v1's 'the
        // player seems to absorb the life when it breaks into chunks' all
        // over again".
        //
        // LOOT IS A TREE'S RULE, NOT THE SHATTER'S. A felled oak's chunks are
        // firewood and collecting them is the point; a cut plant already paid
        // its wheat and its seed as drops, so a body that could also be
        // collected pays twice for one swing. So the piece takes its parent's
        // answer instead of the tree's.
        //
        // -- ...AND THAT ANSWER IS GONE: EVERY PIECE IS LOOT (2026-09-23) --
        //
        // (user: "I cant absorb the mushroom chunks like I can the tree
        //  chunks".)
        //
        // THE WHEAT THAT NEEDED IT NO LONGER USES IT. It stopped marking its
        // sheaf scenery on 2026-09-21 (markAbsorbNow instead), and its body is
        // off behind kWheatBreakBody anyway. A corpse is scenery but never
        // reaches a shatter (the `corpse` gate in updateDebris). That left ONE
        // scenery body that breaks: the MUSHROOM CAP a stem cut frees
        // (markScenery in the swing's hanger spawn). So the inheritance did
        // exactly one thing, and it was this report -- the cap broke on its
        // clock and every chunk lay there, scenery, forever.
        //
        // SCENERY IS ABOUT THE WHOLE BODY, NOT ITS PIECES -- the same split a
        // tree has between `felled` (never collected) and its loot. A cap that
        // is not flown at you while it falls, and whose chunks are, is the
        // same rule a tree follows.
    };
    std::vector<PendingChunk> shatterQueue_;

    // =======================================================================
    // WHAT THE PARTITION TAKES, WHAT IT GIVES BACK, AND WHAT RUNS IT.
    // =======================================================================
    //
    // See the note over shatterFelled. The three types below exist so that the
    // 175 ms partition can run on a thread: everything it reads is in the Job,
    // everything it produces is in the Done, and neither holds a pointer into
    // anything the main thread can retire underneath it.
    //
    // ONE PIECE OF A TREE. This was a local struct inside shatterFelled called
    // `Cut`; it is named at class scope now only so a result can carry a vector
    // of them.
    struct ShatterCut {
        std::vector<uint8_t> vox;
        int sx = 0, sy = 0, sz = 0;
        Vec3 off{0, 0, 0};
        int n = 0;
        // Wood or leaf, carried from the seed -- see woodSpan. The report
        // splits on it, because ONE "longest edge" over both cannot say
        // whether the bole came apart or only the crown did, and the bole is
        // the whole question.
        bool wood = false;
    };

    struct ShatterJob {
        // THE VOLUME IS A COPY AND THAT IS THE POINT -- see shatterFelled.
        std::vector<uint8_t> vox;
        // ...OR, FOR A FELLED TREE, ITS WOOD: every index that can be solid and
        // what each holds now, unpacked into `vox` on the worker. A 33 MB copy
        // on the frame after the fell was 11 ms. See Debris::voxIx.
        std::shared_ptr<const std::vector<uint32_t>> ix;
        std::vector<uint8_t> mats;
        int nx = 0, ny = 0, nz = 0;
        int room = 0;       // decided at submit, where debrisFree() means something
        int chunkVox = 0;
        int edgeMax = 12;   // shatterEven's longest-edge rule (kChunkEdgeMax); a wreck's is longer -- see shatterWreck
        // The palette's foliage bit, snapshot at submit: the worker may not
        // hold a reference to a live Palette.
        bool foliage[256] = {};
        // ---- the parent, carried through untouched -----------------------
        int slot = -1;
        double parentBorn = 0.0;   // the birthday that proves it is still it
        double bornMs = 0.0;       // when the break fired
        Vec3 pos{0, 0, 0}, oOff{0, 0, 0}, lin{0, 0, 0}, ang{0, 0, 0};
        float3 tint{1.0f, 1.0f, 1.0f};
        float quat[4] = {0, 0, 0, 1};
        uint32_t matBase = 0;   // the parent's colour table -- see spawnDebris
        uint8_t takesAs = 0;
        bool absorbNow = false;
        bool wheat = false;   // see Debris::wheat
        bool asFoliage = false;   // see Debris::asFoliage
        bool asString = false;    // see Debris::asString
    };

    struct ShatterDone {
        std::vector<ShatterCut> cuts;
        // A REFUSAL THAT WILL NOT CHANGE -- see Debris::noBreak. The worker
        // cannot set a flag on a body, so it says so here.
        bool noBreak = false;
        int K = 0, cap = 0, span = 0, woodSpan = 0;
        int cells = 0, box = 0;
        double walkMs = 0.0, sortMs = 0.0, floodMs = 0.0;
        double growMs = 0.0, joinMs = 0.0, isleMs = 0.0, totalMs = 0.0;
        // ---- the parent, echoed back -------------------------------------
        int slot = -1;
        double parentBorn = 0.0, bornMs = 0.0;
        Vec3 pos{0, 0, 0}, lin{0, 0, 0}, ang{0, 0, 0};
        float3 tint{1.0f, 1.0f, 1.0f};
        float quat[4] = {0, 0, 0, 1};
        uint32_t matBase = 0;   // the parent's colour table -- see spawnDebris
        uint8_t takesAs = 0;
        bool absorbNow = false;
        bool wheat = false;   // see Debris::wheat
        bool asFoliage = false;   // see Debris::asFoliage
        bool asString = false;    // see Debris::asString
    };

    // ONE THREAD, ONE JOB AT A TIME -- the same shape as Remesher, and for the
    // same reason it is that shape. There is no queue to speak of: the
    // one-batch rule in shatterFelled means at most one job is ever in flight,
    // so the deques hold zero or one and the condition variable is what stops
    // the thread spinning.
    class Shatterer {
      public:
        void start() {
            if (worker_.joinable()) return;
            stop_ = false;
            worker_ = std::thread([this] { run(); });
        }
        ~Shatterer() {
            {
                std::lock_guard<std::mutex> lk(mx_);
                stop_ = true;
            }
            cv_.notify_all();
            if (worker_.joinable()) worker_.join();
        }
        void submit(ShatterJob &&j) {
            {
                std::lock_guard<std::mutex> lk(mx_);
                in_.push_back(std::move(j));
            }
            cv_.notify_one();
        }
        bool take(ShatterDone *out) {
            std::lock_guard<std::mutex> lk(outMx_);
            if (out_.empty()) return false;
            *out = std::move(out_.front());
            out_.pop_front();
            return true;
        }

      private:
        void run() {
            for (;;) {
                ShatterJob j;
                {
                    std::unique_lock<std::mutex> lk(mx_);
                    cv_.wait(lk, [this] { return stop_ || !in_.empty(); });
                    if (stop_) return;
                    j = std::move(in_.front());
                    in_.pop_front();
                }
                if (j.ix) {
                    j.vox.assign(size_t(j.nx) * size_t(j.ny) * size_t(j.nz), mat::AIR);
                    for (size_t k = 0; k < j.ix->size(); ++k) j.vox[(*j.ix)[k]] = j.mats[k];
                }
                ShatterDone d;
                shatterEven(std::move(j), &d);   // the one chunk rule -- see shatterEven
                {
                    std::lock_guard<std::mutex> lk(outMx_);
                    out_.push_back(std::move(d));
                }
            }
        }
        std::thread worker_;
        std::mutex mx_, outMx_;
        std::condition_variable cv_;
        // TWO TYPES, TWO DEQUES. Remesher declares its pair on one line
        // because its Job and Done are separate types too -- copying that line
        // is what put ShatterDones into a deque of ShatterJobs here.
        std::deque<ShatterJob> in_;
        std::deque<ShatterDone> out_;
        bool stop_ = false;
    };
    Shatterer shatterer_;

    // -- THE STUMPS WAITING TO COME AWAY -- see the tail of fellTree ------
    //
    // ONE FRAME OF DELAY AND NO MORE. This is not a timer: the entry is drained
    // on the next update, and it exists only because fellTree cannot re-enter
    // itself while it is holding the shared volume scratch.
    // HOW MANY PIECES A STUMP COMES APART INTO -- see the note in fellTree.
    // Six is enough to read as "it broke" from standing over it, and few
    // enough that a stump does not spend a tree's worth of debris slots.
    static constexpr int kStumpPieces = 6;
    // ...and the smallest piece worth making one of. Under this they are
    // litter rather than firewood.
    static constexpr int kStumpMinVox = 48;

    struct PendingStump {
        long long chunk = 0;
        int slot = -1;
        Vec3 at{0, 0, 0};
        // The tree's own chunk target, so the stump's pieces match the ones the
        // trunk came apart into -- see Debris::chunkVox.
        int chunkVox = 0;
        // -- WHICH TREE IT IS WAITING FOR ------------------------------
        //
        // (user 2026-09-22: "when cutting down the tree, you have the stump
        //  break apart instantly, this is wrong. it needs to stay put like it
        //  was before, except when the tree breaks into chunks, thats when the
        //  stump also should break into chunks".)
        //
        // THE STUMP IS THE PLACED INSTANCE UNTIL THIS BODY IS GONE. It came
        // away on the next frame before, which turned a thing bolted to the
        // ground into a loose body for the five seconds the trunk spends lying
        // there -- and a felled body has no floor backstop, so it also sank.
        // The trunk's OWN break is the moment the ask names, and it is a
        // moment this can watch for nothing: the parent slot is retired when
        // its pieces are revealed, so "the tree has become chunks" is "that
        // slot is no longer that body".
        //
        // A BIRTHDAY, NOT JUST A SLOT, for the reason every other wait in this
        // file carries one: a debris slot is reused within seconds, so an
        // index alone would fire against a stranger.
        int treeSlot = -1;
        double treeBorn = 0.0;
    };
    std::vector<PendingStump> stumpQueue_;
    std::vector<Solid> stumpSolids_;   // scratch for the lookup below

    // Called once a frame, beside the shatter drain.
    void pumpStumps(Physics &ph, double nowMs);
    // IS A PARTITION RUNNING. shatterParent_ alone cannot say: it is set from
    // the submit and stays set through the drain, and the reveal fires on "the
    // queue is empty and there is a parent" -- which is true for the whole time
    // the worker is running, and would retire the tree with no pieces at all.
    // WHERE THE LAST FREE-SLOT SEARCH STOPPED -- see the drain. A hint, never
    // a claim: every read of it is still followed by a `live` test.
    int debrisCursor_ = 0;
    double drainCompact0_ = 0.0;
    // WHAT THE REVEAL FRAME COSTS -- the one frame every piece goes dynamic and
    // the structure is rebuilt. See revealShatter.
    double revealMs_ = 0.0, revealTlasMs_ = 0.0;
    // THE FURTHEST ANY PIECE HAD TO BE MOVED AT THE REVEAL -- see the
    // re-place. Zero means every piece was already where the tree is.
    float revealSkewM_ = 0.0f;
    int revealN_ = 0;
    // THE SHARED WINDOWS THE REVEAL BUILT, and what they cost -- see the end
    // of revealShatter. The count is the thing to watch: it is what used to be
    // one per piece.
    int revealWinN_ = 0;
    double revealWinMs_ = 0.0;
    std::vector<int> revealed_;   // scratch: this reveal's pieces
    // HOW BIG A PATCH OF PIECES ONE SHARED WINDOW COVERS. Eight metres puts a
    // pine in two or three and an oak in a dozen or so; each is that cell plus
    // the pieces' own extent plus kStaticPadM, so neighbours overlap by the pad
    // and a piece near a cell edge still has ground on both sides of it.
    static constexpr float kWinShareCellM = 8.0f;
    // HOW LONG A SHARED WINDOW MAY BE JOINED AFTER IT WAS CUT. Long enough for
    // a tree's worth of pieces to scatter and settle into it; short enough that
    // a piece arriving later meets the ground as it is now. See shareWindow.
    static constexpr double kWinShareAgeMs = 20000.0;
    static constexpr double kWinRetryMs = 150.0;   // see shareWindow
    double drainWall0_ = 0.0;
    // PIECES THE DRAIN COULD NOT BUILD -- see the else branch, which used to
    // not exist.
    int drainLost_ = 0;
    int revWatch_ = 0;
    const char *looseFail_ = nullptr;   // why the last makeLooseBody said no
    int looseVox_ = 0;
    // HOW MANY FRAMES THE TREE STANDS IN FOR ITS OWN PIECES AFTER THEY ARE
    // SHOWN -- see the note in drainShatterQueue.
    static constexpr int kShatterHoldFrames = 3;
    int shatterHold_ = 0;
    // THE PIECES SHOWN BUT NOT YET HANDED TO GRAVITY -- see the reveal.
    // A PIECE WAITING ITS TURN, AND THE MOTION IT IS OWED. See the reveal:
    // setVelocity on a kinematic body does nothing, so the velocity travels
    // with the entry and is applied on the frame the body actually goes
    // dynamic. (user 2026-09-22: "make all of the chunks obey physics from the
    // original tree/object".)
    struct Waking {
        int slot = -1;
        double bornMs = 0.0;
        Vec3 lin{0.0f, 0.0f, 0.0f}, ang{0.0f, 0.0f, 0.0f};
        bool atRest = false;   // ...and whether it may sleep as soon as it stops
    };
    std::vector<Waking> wake_;
    // HOW MANY OF THEM PER FRAME. Sixty is about an eighth of a big oak, so a
    // still tree is fully loose in eight frames -- an eighth of a second in
    // which nothing has visibly moved, because nothing has.
    // HOW MANY PIECES RE-ENTER THE SIMULATION PER FRAME.
    //
    // MEASURED: all 448 at once is a 23.1 ms solver step, because the
    // broadphase takes every one of them in the same tick. At 64 a big oak is
    // fully live in seven frames -- an eighth of a second, during which every
    // piece is already DRAWN and none has moved from where it is drawn.
    //
    // The number is a solver-cost knob and nothing else. It used to be 160,
    // set when the queue only cleared a kinematic flag; it now also re-inserts
    // the actor, which is the part that costs.
    static constexpr int kShatterWakePerFrame = 64;
    // How much of the swing a tree struck the ground with its pieces carry on
    // with -- see the reveal and tiltTick's landing.
    static constexpr float kImpactCarry = 0.3f;
    // -- WHAT ONE BLAS RECORD IS MADE OF -- see the drain report.
    double blasAcquireMs_ = 0.0, blasUpdateMs_ = 0.0, blasPrebuildMs_ = 0.0;
    double blasResultMs_ = 0.0, blasCreateMs_ = 0.0;
    int blasRecordN_ = 0;
    // -- THE DRAIN'S OWN PHASE TIMERS -- see the report in drainShatterQueue.
    double drainMs_ = 0.0, drainSlotMs_ = 0.0, drainWorstMs_ = 0.0;
    int drainFrames_ = 0, drainBuilt_ = 0;
    double bodyMeshMs_ = 0.0, bodyBlasMs_ = 0.0, bodyUploadMs_ = 0.0, bodyPhysMs_ = 0.0;
    bool shatterJobLive_ = false;
    double shatterJobT0_ = 0.0;
    // WHEN THIS BATCH LAST BUILT SOMETHING. The give-up is a stall detector and
    // this is what it measures against -- see kShatterGiveUpMs.
    double shatterProgressMs_ = 0.0;
    // HOW LONG A PARTITION MAY RUN before the latch is forced open. The worker
    // always finishes, so this is not about a hang -- it is about a job whose
    // result nothing ever collects, which would otherwise stop every tree in
    // the world from breaking for the rest of the session.
    static constexpr double kShatterJobGiveUpMs = 10000.0;
    // THE BODY STANDING IN FOR THE BATCH, and the birthday that proves it is
    // still the same body -- a slot can be retired and reused by anything while
    // the queue drains, and retiring an innocent stranger at the reveal would
    // delete a piece of the world at random. -1 when nothing is coming apart.
    int shatterParent_ = -1;
    double shatterParentBorn_ = 0.0;
    // ...and the same pair for the one frame between showing the pieces and
    // retiring the tree they came out of -- see revealShatter.
    int shatterRetire_ = -1;
    double shatterRetireBorn_ = 0.0;
    // The slots built so far for this batch, all of them unseen until the last.
    std::vector<int> shatterShown_;

    // =======================================================================
    // HOW MANY A FRAME, AND WHY IT IS FOUR.
    // =======================================================================
    //
    // (user 2026-09-22: "theres bad lag" when a tree breaks.)
    //
    // THE DRAIN IS WHAT IS LEFT. The partition went to a worker thread and the
    // break frame is a memcpy; everything the player still feels is in here.
    // Measured on the pinned oak, at 24 a frame:
    //
    //     drain 448 piece(s) over 19 frames   worst frame 29.5 ms
    //           mesh 33   blas 445   upload 2   phys 61
    //
    // Nineteen frames at thirty milliseconds is the lag, and the BLAS is 80%
    // of it. Broken down further, a record is almost entirely DEVICE BUFFER
    // ALLOCATION -- four of them per piece, 1792 per tree:
    //
    //     per piece   vert+idx acquire 0.59   prebuild+scratch 0.25
    //                 result buffer    0.21   AS create        0.003
    //
    // The pools cannot recycle inside a burst: acquire only reuses a block the
    // DEVICE has finished with, and nineteen frames is not long enough for the
    // frame that released one to have retired. So every piece allocates fresh,
    // and a per-piece cost of about 1.2 ms is the floor until that is fixed.
    //
    // SO IT IS SPREAD, WHICH IS THE ONE LEVER THAT WORKS TODAY. Swept on one
    // tree out of one build (V2_DRAIN_PER_FRAME):
    //
    //     24 a frame   19 frames   worst 29.5 ms
    //     12           38          worst 14.0
    //      6           75          worst 10.2
    //      4          112          worst  6.4
    //
    // The total does not move -- it is the same work either way -- so this
    // trades a stutter for a mild, sustained cost. FOUR puts the drain under
    // half a 16.7 ms frame, which is what it has to be with frame generation
    // taking its own share.
    //
    // WHAT IT COSTS IS TIME NOBODY CAN SEE. 112 frames is 1.9 s, and for every
    // one of them the tree is standing in for its own pieces (see
    // revealShatter) -- so the tree comes apart at 6.9 s after the cut instead
    // of 5.0, with nothing on screen to count against. The old note here
    // worried that "much longer would read as the tree ignoring it"; that was
    // written when the pieces arrived a few at a time and the tree was already
    // gone, which is the arrangement the stand-in replaced.
    //
    // V2_DRAIN_PER_FRAME overrides it, for the same reason V2_SHATTER_BURST
    // exists: --fell-test does not chop the same tree twice, so both arms of a
    // sweep have to come out of one build.
    static constexpr int kShatterPerFrame = 4;
    // HOW LONG A DRAIN FRAME MAY SPEND BUILDING PIECES -- see the loop, which
    // takes as many as fit rather than a fixed count. Six milliseconds is
    // about a third of a 16.7 ms frame, which is what is left once frame
    // generation has taken its share.
    //
    // 6 -> 3 (user 2026-09-28: "theres hitching right after a tree gets
    // seperated and starts falling. especially on bigger trees"). The drain
    // runs during the fall, and the 72 m trees' 880 pieces kept 6 ms of every
    // frame of it. They take ~260 ms of work and have five seconds; at 3 ms a
    // frame that is ~1.5 s at 60 fps, and the late rate below still makes sure
    // of the five seconds on a slow machine.
    static constexpr double kShatterBudgetMs = 3.0;
    // ...AND THE MOST IT MAY SPEND WHEN IT IS RUNNING LATE. The six is what
    // a frame can spare; this is what it will spare rather than miss the five
    // seconds. The drain works out, each frame, how many pieces a frame it
    // still needs at the rate this frame is going and what a piece has cost so
    // far, and spends up to this to make it. With the work starting at the cut
    // (see kShatterLeadMs) it is only reached when a tree's batch had to queue
    // behind another's, or the game is running very slowly.
    static constexpr double kShatterBudgetMaxMs = 14.0;
    // Pieces past a batch's first frame before its cost may raise the budget
    // -- see the late-rate block in drainShatterQueue.
    static constexpr int kDrainJudgeN = 32;
    double drainFirstMs_ = 0.0;
    int drainFirstN_ = 0;
    double drainPrevNowMs_ = 0.0;
    // HOW LONG A BATCH MAY GO WITHOUT BUILDING ANYTHING before it is
    // abandoned -- see the give-up in drainShatterQueue.
    //
    // -- IT USED TO BE HOW LONG THE BATCH HAD EXISTED, AND THAT BROKE IT ----
    //
    // (user 2026-09-22: "when knocking over an oak tree, it never broke into
    //  chunks. instead its glitching and dissapearing briefly".)
    //
    // THE OLD NOTE'S ARITHMETIC WAS RIGHT AND ITS PREMISE EXPIRED. It said
    // "two seconds is far longer than the seven frames a healthy drain takes",
    // which was true at kShatterPerFrame = 24. At 4 a 448-piece oak drains over
    // 112 frames -- 1.9 s at 60 fps, and MORE THAN TWO SECONDS at anything
    // slower. So a perfectly healthy drain started tripping a timer written for
    // a jammed one, and what the give-up does is exactly the report:
    //
    //   * it clears the queue and RETIRES every piece built so far, which on an
    //     oak is hundreds of bodies destroyed on one frame -- the freeze;
    //   * it lifts `noBreak`, so the break fires again, partitions again, and
    //     gives up again two seconds later, for ever -- never breaks;
    //   * and the churn of building and retiring hundreds of bodies a cycle is
    //     what flickers.
    //
    // IT IS NOT A DEADLINE, IT IS A STALL DETECTOR. The thing it was written to
    // catch is a full debris table -- the drain asks for a slot, gets none, and
    // sits. That state builds NOTHING, so measuring time since the last piece
    // was built catches it just as fast and cannot be tripped by a drain that
    // is merely long. See shatterProgressMs_.
    static constexpr double kShatterGiveUpMs = 2000.0;
    // HOW STILL A FELLED BODY HAS TO BE for its pieces to be allowed to sleep
    // as soon as they settle -- see the reveal. A quarter of a metre a second
    // and a tenth of a radian a second: below that nothing on screen is moving,
    // and above it the pieces have somewhere to be and must stay awake to get
    // there.
    static constexpr float kShatterRestLin = 0.25f;
    static constexpr float kShatterRestAng = 0.10f;

    // Builds up to kShatterPerFrame of them. Called once a frame from update.
    void drainShatterQueue(Physics &ph, double nowMs);

    // -----------------------------------------------------------------------
    // THE SUBSTITUTION: the tree goes and its pieces arrive, in one frame.
    //
    // Called the moment the queue runs dry. Everything here is a flag flip and
    // an instance write -- the expensive half was paid a few frames ago, spread
    // out, which is the whole point of the arrangement.
    //
    // THE PARENT IS CHECKED, NOT ASSUMED. Its slot may have been retired and
    // handed to something else while the queue drained (the ring unloaded its
    // chunk, its life ran out, the player absorbed it), so the birthday has to
    // match or the retire is skipped. Getting this wrong deletes a body chosen
    // at random from the world.
    // -----------------------------------------------------------------------
    void revealShatter(Physics &ph, double nowMs);

    // ...AND THE FRAME AFTER THAT, THE TREE GOES. See revealShatter: the two
    // are deliberately a frame apart so there is never a frame with neither.
    //
    // THE BIRTHDAY IS CHECKED, NOT ASSUMED -- the slot may have been retired
    // and handed to something else in the meantime, and retiring a stranger
    // deletes a body chosen at random from the world.
    // -----------------------------------------------------------------------
    // THE TREE WAS CHOPPED WHILE ITS PIECES WERE BEING MADE.
    //
    // The partition works on a COPY of the voxels taken at the submit, so a
    // bite taken out of the trunk afterwards is not in it: the pieces would put
    // back wood the player had just cut away, and a chop that splits the trunk
    // retires the parent and leaves its hidden pieces to be revealed, stale,
    // beside the two new halves. With the work starting at the cut (see
    // kShatterLeadMs) the whole fall is that window, so the batch is thrown
    // away and asked for again from the voxels as they now are. The clock is
    // the parent's birthday and does not restart; see kShatterBudgetMaxMs for
    // how a late restart still makes the five seconds.
    // -----------------------------------------------------------------------
    bool shatterDiscard_ = false;   // the worker's result is stale; drop it
    void cancelShatter(Physics &ph);

    void retireShatterParent(Physics &ph) {
        const int p = shatterRetire_;
        shatterRetire_ = -1;
        if (p >= 0 && p < kDebrisInstances && debris_[p].live &&
            debris_[p].bornMs == shatterRetireBorn_)
            retireDebris(ph, p);
    }
    // -- A SECOND REVEAL INSIDE THE FIRST ONE'S HOLD (user 2026-10-17: "it falls and breaks, but theres one left
    //    behind" / "the tree is lying down") ---------------------------------------------------------------------
    // shatterRetire_ holds ONE parent for kShatterHoldFrames, and the one-tree-at-a-time latch (shatterParent_) is let
    // go AT the reveal -- so a small body waiting its turn (a stump, a little tree, a chopped log: a partition of ~15 ms
    // and a one-frame drain) could be revealed inside those three frames, and revealShatter overwrote shatterRetire_:
    // the first tree was never retired and lay there WHOLE beside its own pieces, for good (and its stump, waiting on
    // that body, never came away). The earlier parent now moves here with the frames it had left, and is retired on
    // its own clock.
    struct RetireLater {
        int slot = -1;
        double born = 0.0;
        int hold = 0;
    };
    std::vector<RetireLater> retireLater_;
    void retireLaterTick(Physics &ph) {
        for (size_t k = 0; k < retireLater_.size();) {
            RetireLater &r = retireLater_[k];
            if (--r.hold > 0) { ++k; continue; }
            if (r.slot >= 0 && r.slot < kDebrisInstances && debris_[r.slot].live && debris_[r.slot].bornMs == r.born)
                retireDebris(ph, r.slot);
            retireLater_.erase(retireLater_.begin() + std::ptrdiff_t(k));
        }
    }
    // ...AND A WATCH for any felled body still lying WHOLE well past its break (kBreakAfterMs + 15 s): one line in the
    // log each, so another way of being left behind shows itself the next time it happens
    std::vector<std::pair<int, double>> lyingWarned_;
    double lyingWatchMs_ = 0.0;
    void lyingWholeWatch(double nowMs);

    // Where the model load's seconds go -- see --load-trace and reportLoad().
    double loadMeshMs_ = 0.0, loadBlasMs_ = 0.0, loadUploadMs_ = 0.0, loadSideMs_ = 0.0;
    double loadReadMs_ = 0.0, loadVoxMs_ = 0.0, loadVolMs_ = 0.0, loadPalMs_ = 0.0;
    double loadFillMs_ = 0.0, loadMossMs_ = 0.0;
    // THE MESH STAGE'S OWN STEPS, as CPU time summed over the pool (us), and
    // how long the load thread stood waiting on the pool -- the only one of
    // these that is on the critical path. See reportLoad.
    std::atomic<long long> loadCpuMeshUs_{0}, loadCpuPerchUs_{0}, loadCpuColTopUs_{0}, loadCpuVolUs_{0},
        loadCpuColliderUs_{0};
    double loadMeshWaitMs_ = 0.0;
    // recordBuild's clocks at the start of World::build and of the flyer
    // batch, so each report can print its own share -- see blasSnap
    double blasSnapBuild_[5] = {}, blasSnapFlyer_[5] = {};
    double loadBlasDrainMs_ = 0.0;
    void blasSnap(double *o) const {
        o[0] = blasAcquireMs_, o[1] = blasUpdateMs_, o[2] = blasPrebuildMs_, o[3] = blasResultMs_,
        o[4] = blasCreateMs_;
    }
    void printBlasSince(const char *what, const double *o) const {
        std::printf("  [load] %s  BLAS record: acquire %.2fs  upload %.2fs  prebuild+scratch %.2fs  "
                    "result %.2fs  create %.2fs\n",
                    what, (blasAcquireMs_ - o[0]) * 0.001, (blasUpdateMs_ - o[1]) * 0.001,
                    (blasPrebuildMs_ - o[2]) * 0.001, (blasResultMs_ - o[3]) * 0.001,
                    (blasCreateMs_ - o[4]) * 0.001);
    }
    double shatterWorstMs_ = 0.0;
    // WHAT THE BREAK FRAME ITSELF COSTS, now that it only copies and submits.
    // Reported once, when it is worse than it has been -- the same rule the
    // phase report follows, and the thing to watch if the copy ever matters.
    double shatterSubmitMs_ = 0.0;
    // THE PHASE TIMERS ARE ShatterDone's NOW, not members. They were written
    // by shatterFelled and read by the report on the same frame, which stopped
    // being one thread's business when the partition moved off it -- a member
    // would be a data race for exactly as long as a job runs. See ShatterDone.
    // WHAT THE LAST WINDOW HELD -- see buildSolidWindow's skipTrees. A
    // felled tree that still hangs on its neighbours is either a filter
    // that is not running or a collider that is not the window, and one
    // counter tells the two apart.
    int winTreesCut_ = 0, winTreesIn_ = 0, winBoxes = 0;
    // Seconds since the previous updateDebris -- see kFellLeanAcc.
    float debrisDt_ = 0.0f;
    // THE FLOOD'S OWN THREE PHASES are in ShatterDone with the rest -- one
    // total cannot find a hitch, which is the same lesson --hitch exists for,
    // and splitting this one into grow/join/isle is what finally named the
    // cost. Keep the split; it moved threads, it did not go away.

    // WHY THE LAST THING CAME APART, for shatterFelled's own report. The
    // tree sets it from which of its three tests fired; anything else that
    // borrows the shatter says so here, or the line prints whatever felled
    // the last oak. A literal, so there is nothing to own.
    void setFellWhy(const char *why) { fellWhy_ = why ? why : "?"; }

    // `chunkVox` IS HOW BIG A PIECE WANTS TO BE, and it is an argument
    // because a tree and a wheat plant do not agree about it.
    //
    // (user 2026-09-20: "it is however making each strand its own rigid body
    //  which is a move in the right direction. also break up the wheat
    //  strands as well.")
    //
    // WHY EACH STALK CAME OUT WHOLE. K is count/chunkVox, so a 430-voxel tuft
    // at the tree's 175 asks for three seeds -- and the stalks are not
    // CONNECTED to each other, so the leftover pass gives every one of them a
    // piece of its own and stops. Sixteen bodies, one per strand, each still
    // its full twenty voxels. That is the report exactly: the tuft came apart
    // and the strands did not.
    //
    // A SMALL chunkVox IS THE WHOLE FIX. It raises K, so the partition plants
    // several seeds along one stalk, and it lowers `cap`, so a bucket stops
    // growing before it has eaten the whole thing. A tree keeps 175 because a
    // bole broken that finely is sawdust.
    // -----------------------------------------------------------------------
    // THE PARTITION RUNS OFF THE FRAME THAT BREAKS THE TREE.
    //
    // (user 2026-09-22: "theres hitching at the moment a tree breaks into
    //  chunks from cutting it down. optimize this and remove the hitching.")
    //
    // MEASURED FIRST, on the pinned oak this file has used all along
    // (`--fell-test --oak --no-dem --spawn 4242`, 462,493 cells):
    //
    //     shatter 174.7 ms   walk 17.8  sort 17.2
    //                        flood 129.4 (grow 119.0  join 7.4  isle 3.0)
    //
    // Ten frames, in one frame. [[v2-shatter-cost]] is a long list of attempts
    // to make that number smaller and the honest summary of it is that the
    // grow is memory-bound on a sixteen-megabyte array and has not moved for
    // array size, push count or round granularity. It said what to do instead
    // -- "both halves are inherent work at this scale, so the answer is not to
    // do them in one frame" -- and half of that was already done: the BODIES
    // (mesh + BLAS, another 133 ms) went to a queue that drains a few a frame.
    //
    // THE OTHER HALF GOES TO A THREAD, NOT TO A QUEUE, and the reason is that
    // it can. Draining is what the bodies needed because building one touches
    // the GPU, the triangle pool and PhysX, none of which is safe off the main
    // thread. The partition touches NONE of them: it reads a volume and writes
    // a list of smaller volumes. That is the same shape as Remesher, which has
    // been doing exactly this for the 38 ms re-mesh since it was measured, so
    // this is that pattern applied to the one piece of work left.
    //
    // SO THE FUNCTION IS IN THREE PARTS NOW:
    //
    //   shatterFelled   (here)  validates, snapshots the parent, copies the
    //                           volume, submits. About a millisecond.
    //   shatterWork   (static)  the whole partition, on the worker. Every line
    //                           of it is the code that was here, with `d.vox`
    //                           reading the job's copy and the phase timers
    //                           writing the result instead of a member.
    //   pumpShatter     (here)  takes the finished cuts, prints the report and
    //                           fills shatterQueue_, which drains as before.
    //
    // WHY THE VOLUME IS COPIED. Eight megabytes and about a millisecond, and it
    // buys the only thing that makes the thread safe: the job stops depending
    // on the parent entirely. A felled trunk can be chopped again while the job
    // runs, and it can be absorbed, retired and its slot handed to something
    // else -- `d.vox` is cleared by retireDebris and reallocated by the next
    // occupant, so a worker reading it directly would be reading freed memory.
    // The parent is still consulted at the REVEAL, for its live pose, and that
    // read is already guarded by the birthday check drainShatterQueue carries.
    //
    // WHAT THE PLAYER SEES IS UNCHANGED, which is the point of the existing
    // stand-in rule: the tree is not retired until its last piece is ready, so
    // the partition taking 175 ms on a thread looks exactly like it taking 175
    // ms on the frame -- minus the stall. The break is still on kBreakAfterMs.
    // -----------------------------------------------------------------------
    int shatterFelled(Physics &ph, int slot, double nowMs, int chunkVox = kFellChunkVox);

    // -----------------------------------------------------------------------
    // ...AND THE CUTS COME BACK HERE. Called once a frame, before the drain.
    //
    // THE REPORT IS PRINTED ON THIS THREAD and not on the worker, which is not
    // tidiness: two threads writing stdout interleave mid-line, and these lines
    // are read by --fell-test.
    // -----------------------------------------------------------------------
    void pumpShatter(Physics &ph, double nowMs);

    // -----------------------------------------------------------------------
    // THE WHOLE PARTITION, ON THE WORKER.
    //
    // STATIC, WHICH IS THE ENFORCEMENT rather than a style: it cannot reach a
    // World member by accident, so every input is in the job and every output
    // is in the result. `mini`, `maxi`, `mat::AIR` and the kFell constants are
    // file scope and const; nothing else from this class is visible.
    //
    // Every line below is the code that used to run on the break frame. What
    // changed is the three names the transformation needed: `d.vox` is the
    // job's copy, `palette.isFoliage` is the snapshot table, and the phase
    // timers write the result.
    // -----------------------------------------------------------------------
    // -- ONE RULE FOR EVERY CHUNK: NOT LONGER THAN kChunkEdgeMax (user
    //    2026-09-30: "make the camels death chunks smaller. all the chunks in
    //    the game should follow the same rule: chunks are all similar in
    //    size") -----------------------------------------------------------
    // A voxel COUNT is not a size. The camel's 161-voxel pieces were 2.1 m
    // sticks of neck and leg; a felled pine's trunk piece was 833 voxels and
    // 5.2 m. So every partition -- a tree's, an animal's -- is asked the
    // longest edge it produced, and while any piece is longer than
    // kChunkEdgeMax the count per piece is halved and it is cut again. It
    // stops at kChunkVoxMin or when the pieces would outrun the debris room.
    static constexpr int kChunkEdgeMax = 12;   // voxels -- 1.2 m, a tree's leaf piece at p50
    static constexpr int kChunkVoxMin = 20;
    static void shatterEven(ShatterJob j, ShatterDone *out) {
        shatterWork(j, out);
        for (int tries = 0; tries < 5; ++tries) {
            if (out->noBreak || out->cuts.empty()) return;
            int edge = 0;
            for (const ShatterCut &c : out->cuts) edge = maxi(edge, maxi(c.sx, maxi(c.sy, c.sz)));
            if (edge <= maxi(kChunkEdgeMax, j.edgeMax) || j.chunkVox <= kChunkVoxMin) return;
            if (int(out->cuts.size()) >= j.room) return;   // no slots for more
            j.chunkVox = maxi(kChunkVoxMin, j.chunkVox / 2);
            ShatterDone again;
            shatterWork(j, &again);
            if (again.noBreak || again.cuts.size() < out->cuts.size()) return;
            *out = std::move(again);
        }
    }
    static void shatterWork(const ShatterJob &j, ShatterDone *out);


    // -----------------------------------------------------------------------
    // SET A PIECE OF THE WORLD LOOSE.
    //
    // A BALL OF ONE MATERIAL, not a copy of the voxels that were removed. What
    // a swing takes out is a sphere three voxels across of whatever it hit, and
    // rebuilding the exact removed set would mean carrying a second volume
    // through the carve for a difference nobody can see on something that is
    // tumbling and gone in a second.
    //
    // -- AND THE SHADE HAS TO BE RESOLVED HERE, WHICH THIS NOTE USED TO DENY --
    //
    // It said "the shade still varies per voxel -- that happens on the device,
    // in groundShade, from the voxel coordinate". It does not, and the line
    // that stops it is three words long: Trace.cs.slang picks
    //
    //     (inst.kind == KIND_LOOSE) ? triMaterial(packed) : groundShade(...)
    //
    // and it is RIGHT to -- groundShade hashes the WORLD voxel a face is on, so
    // a tumbling body would re-roll its own colours every frame it moved.
    //
    // So a chip of terrain stone was drawn at mat::ROCK's own entry, which is
    // one flat mid grey, while the hole it came out of wears the six-shade
    // ramp taken from the boulders' own palettes (309 usable colours at last
    // count). Against that, flat grey reads as WHITE -- reported as "when
    // hitting stone in the ground with a pick, it turns white, instead of the
    // rock thats in the terrain".
    //
    // ONE ROLL, AT THE SPAWN, from the bite's own cell -- so the piece is a
    // fixed colour off the same ramp for its whole life, which is what a chunk
    // of stone is.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // ONE BODY PER BITE, AND ONLY ONE.
    //
    // v1 splits a bite into 6-connected pieces so an axe through a canopy
    // throws one chunk per branch. A pick taking a single bite out of solid
    // stone is not that case: the rim of the sphere clips a stray voxel across
    // a gap and a second little body flies out beside the real one. The
    // splitting rule belongs with felling, where there are genuinely two
    // branches to separate.
    //
    // A LONE VOXEL IS STILL NOT A CHUNK -- v1's rule, and that one does apply:
    // single specks tumbling off every swing read as litter, not debris.
    // -----------------------------------------------------------------------
    // `takesAs` IS WHAT THE PIECE IS MADE OF, and it is on the signature
    // because only the caller knows. The materials in the spoil are the
    // MODEL's palette ids -- a boulder's grey is not mat::ROCK -- so nothing
    // here could work it out, and a body has no `standable` to fall back on
    // the way a placement does. It decides one thing: which tool can break the
    // piece once it is lying there. See DebrisTakes.
    // THE MEAT (user 2026-10-12: "instead of life dropping meat, just drop the red chunks. dont make the chunks
    // emmisive. make them a solid red color. just keep the chunks on the ground until the player picks them up,
    // similar to how the tree chunks work"): a shattered animal's pieces (spawnCorpsePiece) are its meat -- solid
    // meat red, the voxel memory's own meat voxel's material and table (meatMaterial), lying where they land until
    // taken within the felled tree's reach (kFellLootReachM) into the memory as meat (creditAbsorbed).
    bool meatMaterial(uint8_t *id, uint32_t *matBase) const { return voxKindMaterial(kVkMeat, id, matBase); }
    bool voxKindMaterial(int kind, uint8_t *id, uint32_t *matBase) const;   // ...any kind's voxel's (the string's too)
    // THE SPIDER WEB'S SILK IS STRING (user 2026-10-13, TreeStream::enableWebs): the web's model, whose silk (its entry 1,
    // on its table) the voxel memory takes as string whatever the piece came off as -- a chip, a hanger, a felled part
    void setWebSilkModel(int model) { webSilkModel_ = model; }
    // -- A WORKED TREE / BOULDER / BUSH KEPT BETWEEN LAUNCHES (user 2026-10-13: "have the world remember the world we left
    //    behind") ----------------------------------------------------------------------------------------------------
    // streamHurtRemoved: the voxels the player took out of TreeStream handle `h` -- indices into its world-layout volume
    // where the kind's pristine template has one and the worked copy has air; false for a handle never cut. Cached by
    // handle and redone only for ones changed since (startStreamMesh marks them), so a periodic save does not rescan.
    // restoreStreamHurt: the handle's copy grown again and those voxels taken out of it, meshed as a blow's would be.
    bool streamHurtRemoved(int h, std::vector<uint32_t> *out);
    bool restoreStreamHurt(int h, const std::vector<uint32_t> &removed);
    // ...AND ONE BLOW BREAKS A WEB (user 2026-10-13: "have it break apart into peices when the player hits it just once,
    // just like the tree when it falls and breaks into chunks"): the web's voxels `vm` (.vox axes, its drawn model's
    // entries) as a FELLED body where its slot drew it -- corner (tx, tz) LOCAL, bottom baseY, quarter turn `turn` --
    // that breaks at once (Debris::breakNow) into a tree's loot pieces. False if there was no room.
    bool shatterWeb(Physics &ph, const VoxModel &vm, int model, float tx, float tz, float baseY, int turn, double nowMs, bool silk = false);
    // ...AND THE DECK'S TREE FELLS ITSELF (asset.bat [F] -- user 2026-12-07: "if I press [a key], the tree auto fells on the
    // platform"): the shown tree's voxels `vm` (.vox axes, its drawn model `model`'s entries) as ONE felled body standing
    // where the deck draws it -- its foot at `foot`, `groundVox` rows under it -- cut clean through at the foot, with
    // physics.bat's raw rules: its own green weight (`rho` kg/m^3 for the wood, kCrownSolidFrac of it for the crown), a
    // lean of `leanRad` toward (dx, dz), and nothing else -- gravity takes it over. -1 if there was no room
    int fellDeckTree(Physics &ph, const VoxModel &vm, int model, const Vec3 &foot, int groundVox, float rho, float leanRad,
                     float dx, float dz, double nowMs);
    // ...AND A BEEHIVE RIDES ITS FALLING TREE (user 2026-10-14: "when knocking over a tree with a beehive, the beehive
    // just floats and does not go with the tree"): the hive's voxels as a body where its slot drew it (as shatterWeb),
    // out of the solver and posed every frame with the felled body in debris slot `rideOn` (updateDebris) -- until that
    // body comes apart or goes, when the hive is let go at the speed it was moving and falls and breaks as any felled body
    bool rideHive(Physics &ph, const VoxModel &vm, int model, float tx, float tz, float baseY, int turn, int rideOn,
                  double nowMs);
    bool stepRide(Physics &ph, int slot, double nowMs);   // updateDebris: true while it is still on (posed this frame)
    // ...WITH A TEXTURE (user 2026-10-12: "can you give the meat chunks more texture"): kMeatShades shades of meat on
    // one table -- the marbling a piece's voxels are dealt from (spawnCorpsePiece); false if the swatch is missing
    static constexpr int kMeatShades = 5;
    bool meatShades(uint8_t *ids, uint32_t *matBase) const;
    // ANY KEPT SWATCH THE SAME WAY (the ground's chunks -- ForestApp's earth swatch, user 2026-10-18: "when I hit the dirt
    // with my fist, the chunks color does not match the terrains color"): voxel i of `model`'s kept volume -> its
    // material id, on the model's table (matBase); false without the voxels or a table
    bool modelVoxelIds(int model, std::vector<uint8_t> *ids, uint32_t *matBase) const;
    // ...that swatch's table, set by the app: a soil piece on it is dirt to the voxel memory, never sand or snow by id
    uint32_t earthMatBase = 0;
    // a live body's table (0 for the wood's) -- a chip carved off it keeps its colours
    uint32_t debrisMatBase(int slot) const {
        return slot >= 0 && slot < kDebrisInstances && debris_[size_t(slot)].live ? debris_[size_t(slot)].matBase : 0u;
    }
    int meatLoose() const;   // how many meat pieces lie loose now (the kill test counts them)
    // ...AND THE ONES LYING LONGER THAN ageMs GO (fps.bat, 2026-11-09: "make the death chunks clean up after 5 seconds
    // meaning they dissapear") -- retired, as [\]'s fresh start retires them; how many went
    int retireMeatOlderThan(Physics &ph, double nowMs, double ageMs);
    // ROADKILL GOES (user 2026-11-12: "the meat from the roadkill is not dissapearing"): >0, the meat the next shatter makes
    // lies this long and then sinks away (sinkExpiredMeat) -- set around a vehicle's kill only; a hunt's meat is food and
    // keeps kFelledLifeMs
    double meatLifeOverride = 0.0;
    int sinkExpiredMeat(Physics &ph, double nowMs);
    int spawnDebris(Physics &ph, const std::vector<uint8_t> &vol, int n, const Vec3 &centre,
                    const Vec3 &vel, const Vec3 &spin, double nowMs, float yawRad = 0.0f,
                    const Solid *src = nullptr, uint8_t takesAs = kDebrisStone,
                    float absorbR = kAbsorbAnywhere, uint32_t matBase = 0,
                    // DID THIS COME OFF THE STATIC WORLD -- see Debris::severed
                    // and kBreakAfterMs. TRUE BY DEFAULT because that is what
                    // this door is for; the callers that build a body out of
                    // something already broken say so.
                    bool severed = true);

    // -----------------------------------------------------------------------
    // THAT BODY IS SCENERY -- said AFTER it is spawned, and on purpose.
    //
    // spawnDebris already carries nine arguments and the last three are
    // positional bools and enums that the compiler cannot tell apart; the note
    // over loadModelSet's `solidify` records what inserting one more into that
    // kind of list costs. This takes the slot spawnDebris just returned, so it
    // cannot be passed in the wrong position and cannot be passed silently.
    //
    // See Debris::scenery for what it means and why it is not `felled`.
    // -----------------------------------------------------------------------
    // HOW MANY BODIES THE WORLD CAN STILL TAKE. The float watch asks before it
    // commits: see kFloatDicePerPiece, and the 12,625 voxels that were deleted
    // when it did not.
    // -----------------------------------------------------------------------
    // MAKE ROOM FOR A BREAK BY RETIRING THE OLDEST LOOT -- see the note at the
    // room check in shatterFelled. Pieces only (`loot`, not a felled trunk or a
    // chip), never one still hidden, flying to the player, or younger than
    // kFellReclaimAgeMs; oldest first. Returns how many went.
    // -----------------------------------------------------------------------
    static constexpr double kFellReclaimAgeMs = 15000.0;
    int reclaimLoot(Physics &ph, int need, double nowMs, int keepSlot);

    int debrisFree() const {
        int n = 0;
        for (int i = 0; i < kDebrisInstances; ++i)
            if (!debris_[i].live) ++n;
        return n;
    }

    // -----------------------------------------------------------------------
    // LITTER MAKES WAY FOR A BIGGER THING. Frees slots until `want` of them
    // are, or until there is nothing small enough left to retire. Returns how
    // many are free.
    //
    // (user 2026-09-18: "on nuketown, the pole just deleted itself, instead of
    // being subject to physics.")
    //
    // A FULL POOL USED TO BE A DELETION. The level's debris is the whole of the
    // problem: nobody collects it (markLeftLying) and it lasts
    // kLevelChipLifeMs, a hundred seconds, so a couple of magazines of rifle
    // fire owns all sixty-four slots for the next minute and a half. The next
    // thing severed -- a light pole, a sign, a railing -- was carved out of the
    // grid and then refused a body. See the reservation in dropLevelHangers.
    //
    // `maxVox` IS THE SIZE OF THE THING ASKING, AND THAT IS THE WHOLE RULE: a
    // piece may take the slot of anything no bigger than itself. It scales by
    // construction and needs no threshold --
    //
    //   * a 248-voxel post takes the slot of a bullet chip or a wall fragment;
    //   * a 7-voxel chip takes the slot of another chip, oldest first, so the
    //     rubble of a firefight is a rolling window rather than the first
    //     sixty-four holes for ever;
    //   * nothing ever takes the slot of a piece of the map BIGGER than it, so
    //     a post that has already come down cannot be deleted out from under
    //     the player to land the next one.
    //
    // A FIXED THRESHOLD WAS TRIED FIRST AND MEASURED WRONG. `kLitterVox = 32`
    // looked ample against a radius-1 chip's seven voxels -- and the pool does
    // not fill with chips. It fills with what the rounds shake out of the
    // walls: measured over 256 rounds into the map, every one of the 64 live
    // bodies was a 40-to-74-voxel fragment, so nothing was evictable and the
    // post was refused a slot exactly as before.
    //
    // OLDEST FIRST, AND WHAT IS ALREADY STILL BEFORE WHAT IS IN THE AIR. These
    // pieces are on a clock already, so the oldest is the one nearest to going
    // of its own accord -- and a piece that has come to rest disappearing is
    // the thing the player is least likely to be looking at, whereas one still
    // bouncing is exactly the thing they are.
    //
    // NOT THE WOOD'S DEBRIS: absorbR of kAbsorbNever is what says nobody is
    // coming to collect this, and a chip the player is walking over to pick up
    // has a radius and is left alone. `absorbing` is the same fact once it is
    // already on its way; `felled` and `longBody` are trees and posts, which
    // are not litter at any size.
    // -----------------------------------------------------------------------
    int makeRoomForBodies(Physics &ph, int want, int maxVox);

    void markScenery(int slot) {
        if (slot < 0 || slot >= kDebrisInstances) return;
        debris_[slot].scenery = true;
    }

    // -----------------------------------------------------------------------
    // A PLANT CUT FREE -- a mushroom cap off its stem, the top of a small
    // cactus or shrub -- AS THE KIND OF BODY A PIECE OF A FELLED TREE IS.
    //
    // (user 2026-09-23: "when cutting a mushroom down from its stem, it gets
    //  slingshot everywhere. fix the physics of the mushrooms. make it more
    //  natural.")
    //
    // IT WAS A CHIP. A model smaller than dropModelHangers' 39-voxel box comes
    // off whole as hangers -- both mushroom models are, at 0.7 and 1.4 m -- and
    // the swing spawned that through spawnDebris: ONE 24-vertex convex hull,
    // 0.02 angular damping, no turn-rate cap. Right for a pebble. The hull of
    // a cap on a stub of stem is a cone standing on its point, so it balanced
    // on the stump, went over, and rolled away on its rim like a wheel.
    // Measured with --fell-test (V2_FELL_KIND=3), a 0.7 m cap: rolled 2 m,
    // bounced three times at up to 4.6 m/s, spun at 9 r/s and came to rest
    // upside down.
    //
    // makeLooseBody IS WHAT A TREE'S PIECE IS: greedy boxes off its own voxels
    // and addCompoundBody's damping (0.55) and turn cap (2.5 r/s), whose note
    // calls them "the difference between a tree coming down and a tree being
    // thrown". Two things differ from a tree piece, both because this is small:
    //
    //   * ONE-VOXEL CELLS. A box is a whole cell and kFellCellM is 0.4 m, so a
    //     0.7 m cap would be a slab overhanging its own voxels by up to 0.3 m.
    //     makeLooseBody coarsens by itself if that comes to too many boxes.
    //   * THE CHIP'S WINDOW (buildWindow), which samples the stump voxel for
    //     voxel. buildSolidWindow places models as kStaticCellM boxes, and the
    //     top one of a cut stem reaches up to 0.4 m past the wood -- into the
    //     gap the bite left, which is exactly where the cap is sitting.
    //
    // Scenery, as the chip was: the CAP is not flown at you while it falls;
    // its chunks are, when it breaks (see PendingChunk). Returns the slot, or
    // -1 -- spawnHangerBody then falls back to a chip, because a cut that did
    // not become a body is a cut that vanished.
    // -----------------------------------------------------------------------
    int spawnCutPlant(Physics &ph, const std::vector<uint8_t> &vol, int n, const Vec3 &centre,
                      float yawRad, uint8_t takesAs, double nowMs, uint32_t matBase = 0);

    // WHAT A BLOW CUT FREE, AS A BODY -- the swing's hanger spawn, here so the
    // swing and --fell-test run the same lines. A plant (Swing::soft) is
    // spawnCutPlant's; anything else, or a plant it refused, is a chip, and a
    // plant that became a chip is still scenery.
    int spawnHangerBody(Physics &ph, const std::vector<uint8_t> &vol, int n, const Vec3 &centre,
                        float yawRad, uint8_t takesAs, bool plant, double nowMs, uint32_t matBase = 0);

    // ...AND THIS ONE IS COLLECTED THE MOMENT IT EXISTS -- see
    // Debris::absorbNow. Set on the PARENT before the shatter, because that is
    // what the pieces inherit.
    void markAbsorbNow(int slot) {
        if (slot < 0 || slot >= kDebrisInstances) return;
        debris_[slot].absorbNow = true;
    }
    // Debris::wheat, on the parent before the shatter as absorbNow is (the pieces inherit it)
    void markWheat(int slot) {
        if (slot < 0 || slot >= kDebrisInstances) return;
        debris_[slot].wheat = true;
        // ...AND IT COMES APART ON THE CLICK: no felled tree's five seconds lying whole first (a stump's rule, breakNow)
        debris_[slot].breakNow = true;
    }
    // ...and Debris::asFoliage the same way (a broken lily pad, user 2026-10-18: "let the lillypads be broken and absorbed")
    void markFoliage(int slot) {
        if (slot < 0 || slot >= kDebrisInstances) return;
        debris_[slot].asFoliage = true;
        debris_[slot].breakNow = true;
    }
    // ...and Debris::asString (a cut reed, user 2026-10-18: "make reeds count towards string voxels" -- it was wheat)
    void markString(int slot) {
        if (slot < 0 || slot >= kDebrisInstances) return;
        debris_[slot].asString = true;
        debris_[slot].breakNow = true;
    }

    // -----------------------------------------------------------------------
    // THIS ONE IS NOT PICKED UP, AND IT GOES ON ITS OWN CLOCK.
    //
    // (user 2026-09-17: "in the fps map, dont have the player absorb the chunks
    //  caused by the bullet. just leave them there. have them be removed after
    //  100 seconds.")
    //
    // A SETTER RATHER THAN TWO MORE ARGUMENTS, for the reason markScenery gives
    // above it: spawnDebris already carries nine, the last three of which are
    // positional bools and enums the compiler cannot tell apart. This takes the
    // slot spawnDebris just returned, so it cannot be passed in the wrong
    // position and cannot be passed silently.
    // -----------------------------------------------------------------------
    void markLeftLying(int slot, double lifeMs) {
        if (slot < 0 || slot >= kDebrisInstances) return;
        debris_[slot].absorbR = kAbsorbNever;
        debris_[slot].lifeMs = lifeMs;
    }

    // One connected piece, as a body. See spawnDebris for the split above.
    int spawnPiece(Physics &ph, const std::vector<uint8_t> &vol, int n, int count,
                   const Vec3 &centre, const Vec3 &vel, const Vec3 &spin, double nowMs,
                   float yawRad, uint8_t takesAs = kDebrisStone,
                   float absorbR = kAbsorbAnywhere, uint32_t matBase = 0);

    // -----------------------------------------------------------------------
    // THE STONE NEAR A POINT, AS A STATIC BODY.
    //
    // Everything nearby that has voxels -- the boulder the piece came out of
    // and any of its neighbours -- sampled over a world-aligned grid and merged
    // into boxes. World-aligned works because placements are snapped to the
    // voxel grid and turned only by quarter turns, so one world grid lines up
    // with every model's own.
    //
    // THE DAMAGED ARRAY IS WHAT IS SAMPLED, through Solid::vol, so the bite is
    // absent from the collider the way it is absent from the rock. That one
    // sentence is the whole difference from every previous attempt at this.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // A MODEL AS BOXES, IN ITS OWN FRAME.
    //
    // The same greedy merge the falling side uses on itself, so a trunk and the
    // rock it lands on are described to the solver at one resolution and in one
    // language. Trees need a fill fraction and rocks do not -- see
    // kStaticFillFrac.
    // -----------------------------------------------------------------------
    static void modelBoxes(const std::vector<uint8_t> &vol, int sx, int sy, int sz,
                           const ModelCollider *trunk, std::vector<VoxBox> *out);

    // ...and this instance\'s copy of them, which is the DAMAGED array when
    // there is one. A rock somebody has been digging into must not put the
    // stone back for the tree coming down beside it.
    const std::vector<VoxBox> &boxesFor(const Solid &s);

    // -----------------------------------------------------------------------
    // EVERYTHING SOLID INSIDE A BOX, AS ONE STATIC ACTOR.
    //
    // For a body big enough that a 3.2 m window is a joke. The models around it
    // are placed whole rather than resampled onto a world grid: their boxes are
    // already merged, a quarter turn keeps them axis aligned, and the cost of
    // an instance is a copy rather than a hundred thousand voxel lookups.
    // -----------------------------------------------------------------------
    // -- A FELLED TREE DOES NOT REST ON ANOTHER TREE -------------------
    //
    // (user 2026-09-20: "if trees are connected to each other, the dont fall.
    //  fix this. trees should not be connected. they should operate as
    //  seperate entities".)
    //
    // THE WINDOW IS WHERE THEY WERE CONNECTED. A felled trunk is a `longBody`,
    // so it carries a static window cut to its own bounds -- and that window is
    // built from every Solid near it, which in a wood is the neighbours whose
    // crowns it is standing in. The trunk comes down onto three other trees'
    // branches and stops, which this engine's own break trace has measured
    // twice: "the trunk had moved 6 cm in half a second and stayed there for
    // three more, hung up on its neighbours at 42 degrees".
    //
    // `skipTrees` leaves the TERRAIN, the rocks and the level in the window and
    // takes the other trees out, so a tree that has been cut through falls to
    // the actual ground however thick the wood is. That is less a physics cheat
    // than a statement about what a tree is here: scenery whose instances are
    // independent, not a canopy that holds itself up.
    //
    // ONLY FOR THE THING THAT IS FALLING. Chips, boulders and the player still
    // collide with trees, and a felled tree's own PIECES do too -- by then they
    // are not `felled`.
    // -- ...AND `reachGround` TAKES IT DOWN TO THE TERRAIN ---------------
    //
    // For a window built around things that are still IN THE AIR -- a felled
    // oak comes to rest on its crown with the butt seventeen metres up, and its
    // pieces are shown where the wood is. A window of their bounds plus
    // kStaticPadM has no ground in it, so every piece fell out of the bottom of
    // its window, waited its turn for a new one (two a frame), and in the
    // meantime went through the terrain and was hauled back up by the floor
    // backstop, over and over. With the floor inside the window they land.
    // The lowered bottom is handed back through `loOut` so the holder's own
    // "am I still inside" test agrees with what was built. Not in the level,
    // whose floor is sampled from `lo` and whose terrain is 640 m further down.
    // `skipStumps` leaves out every stump queued to come away (stumpQueue_):
    // a shatter's pieces are shown a few frames before their own stump goes,
    // and a window holding it would be a stale stump the moment it did.
    // `skipSlot` / `skipChunk` name ONE placement to leave out: a toppling
    // body's own stump -- see Debris::topples. A tree's was always left out,
    // with every other tree; this is the same thing for anything else.
    // WHERE A FELLED TREE STANDS: under its centre of mass, at the bottom of its
    // collider -- the point a hinge turns it about. See Physics::spinAbout.
    // -----------------------------------------------------------------------
    // THE CLASSIC TILT AND FALL (user 2026-09-30: "I want the trees to have a
    // classic, 'tilt and fall' mechanic. gravity is not working properly on
    // the felled trees").
    //
    // THE FALL IS A HINGE, NOT A PILE OF CONTACTS. Handed to the solver whole,
    // a felled tree was a long box on a height field: it wedged on the steps,
    // propped itself on its crown at 57 degrees, and every assist added to get
    // it moving (the lean push, the stuck ramp, the downhill turn, the lift)
    // was one more way for it to be thrown. So from the moment it stands on
    // its cut, the tree is KINEMATIC and goes over on its hinge -- the edge of
    // the stump on the side it falls -- the way a pole tipping on its base
    // does, at the one gravity (core/physrules.h):
    //
    //     phi'' = (3 g / 2 H) sin(phi)       a uniform pole of height H
    //
    // slow at first, then fast; a 32 m pine is flat in ~2.7 s, a 15 m birch in
    // ~2 s, both inside the 5 s break clock. When any part of it reaches the
    // ground (its trunk line, and its crown's reach over the upper part) it
    // stops there -- a small rebound off a hard hit -- and settles, and only
    // then is it handed back to the solver, at rest, for the break.
    // V2_FELL_PHYSICS=1 brings back the old physics fall for an A/B.
    // -----------------------------------------------------------------------
    // V2_FELL_RAW=1 (physics.bat, user 2026-11-28: "remove the scripted fall"): with V2_FELL_PHYSICS, no push off the stump
    // (kFellNudge) and no lean assist (kFellLeanAcc) -- a cut tree falls by gravity and what it touches, or stands
    // V2_RAW_PHYSICS=1 (physics.bat on PhysX, user 2026-11-28: "I want raw physics" -> "do everything but 1"): what Jolt
    // already does without -- no freezing of resting pieces, no floor backstop or felled-tree teleport out of the ground,
    // no corpse snapped down and sunk, timber not held under kTimberMaxRise (Physics::rawPhysics), and a felled tree
    // weighed trunk and crown apart (computeStreamFell's fresh collider). The absorb's flight is NOT in it (user's call)
    static bool rawPhysics() {
        static const bool on = std::getenv("V2_RAW_PHYSICS") && std::atoi(std::getenv("V2_RAW_PHYSICS")) == 1;
        return on;
    }
    static bool fellRaw() {
        static const bool on = std::getenv("V2_FELL_RAW") && std::atoi(std::getenv("V2_FELL_RAW")) == 1;
        return on;
    }
    static bool classicFell() {
        static const bool physics = std::getenv("V2_FELL_PHYSICS") != nullptr;
        return !physics;
    }
    static constexpr float kTiltKick = 0.35f;      // rad/s: the cut's push off the stump
    static constexpr float kTiltRebound = 0.28f;   // of the landing's spin, back up -- the one bounce
    static constexpr float kBounceMinW = 0.2f;     // a landing slower than this does not bounce
    static constexpr float kTiltMaxPhi = 2.0f;     // ~115 degrees: over a drop, never past
    static constexpr float kTiltFlatPhi = 1.4f;    // ~80 degrees: under it, it landed propped -- see tiltTick
    // THE CROWN CRUSHING (see tiltTick's contact): how far a limb may be driven
    // into the ground before it counts as the impact, how hard it brakes the
    // fall meanwhile, and the swing under which a propped tree has stalled.
    static constexpr float kCrushM = 0.6f, kCrushDamp = 2.5f, kCrushStallW = 0.12f;
    static void quatMul(const float *a, const float *b, float *o) {
        o[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
        o[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
        o[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
        o[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
    }
    static Vec3 quatRot(const float *q, const Vec3 &v) {
        const Vec3 u{q[0], q[1], q[2]};
        const Vec3 t = cross(u, v) * 2.0f;
        return v + t * q[3] + cross(u, t);
    }
    template <class D>   // a template: Debris is declared further down the class
    void startTilt(Physics &ph, D &d) {
        Vec3 lo{0, 0, 0}, hi{0, 0, 0}, com{0, 0, 0};
        if (!ph.boundsOf(d.phys, &lo, &hi) || !ph.centreOfMass(d.phys, &com)) return;
        ph.poseOf(d.phys, &d.pos, d.quat);
        const Vec3 fall{-d.tipAxis.z, 0.0f, d.tipAxis.x};   // tipAxis x up: where +phi takes the top
        d.tiltH = maxf(2.0f, hi.y - lo.y);
        d.tiltCrown = 0.5f * maxf(hi.x - lo.x, hi.z - lo.z);
        // THE OLD GUESS, for a body with no voxels to ask: under the centre of
        // mass, a little toward the fall, at the COLLIDER's bottom -- which on
        // the Tahoe pine was 0.55 m under the cut face, inside the stump
        const float rootR = minf(0.4f, 0.25f * minf(hi.x - lo.x, hi.z - lo.z));
        d.tiltPivot = Vec3{com.x + fall.x * rootR, lo.y, com.z + fall.z * rootR};
        d.tiltP0 = d.pos;
        for (int k = 0; k < 4; ++k) d.tiltQ0[k] = d.quat[k];
        buildTiltHull(d, fall);
        buildTiltStump(d, fall);
        // -- WHERE THE TOP ACTUALLY RESTS, AND A NOTCHED ONE FALLS ONTO IT ----
        //
        // (user 2026-09-30: "when I take out a notch in the tree to fell it,
        //  when it tilts its floating ... have the top part of tree be subject
        //  to gravity and fall and hit the bottom trunk".)
        //
        // The hinge was a guess -- the centre, 0.4 m toward the fall, at the
        // collider's bottom -- and it turned the top about a point inside the
        // stump, over the notch, so the top swung in the air above the gap and
        // never came down into it. Now its own underside is asked (tiltFoot)
        // against the stump's own top (tiltStump) and the ground: the top drops
        // the smallest gap there is, at the one gravity, onto whatever it meets
        // first; and the hinge is the contact furthest toward the fall -- the
        // front of the wood it stands on. See tiltTick for the notch closing.
        d.tiltDrop = 0.0f;
        d.tiltDropV = 0.0f;
        d.tiltPhi = 0.0f;
        d.tiltPhiBase = 0.0f;
        if (!d.tiltFoot.empty()) {
            float minGap = 1e30f;
            for (size_t k = 0; k + 2 < d.tiltFoot.size(); k += 3) {
                const float u = d.tiltFoot[k], f = d.tiltFoot[k + 1], sa = d.tiltFoot[k + 2];
                const float x = d.tiltPivot.x + fall.x * f + d.tipAxis.x * sa;
                const float z = d.tiltPivot.z + fall.z * f + d.tipAxis.z * sa;
                minGap = minf(minGap, d.tiltPivot.y + u - tiltSupport(d, fall, x, z));
            }
            const float drop = maxf(0.0f, minGap);
            float bu = 0.0f, bf = -1e30f;
            for (size_t k = 0; k + 2 < d.tiltFoot.size(); k += 3) {
                const float u = d.tiltFoot[k], f = d.tiltFoot[k + 1], sa = d.tiltFoot[k + 2];
                const float x = d.tiltPivot.x + fall.x * f + d.tipAxis.x * sa;
                const float z = d.tiltPivot.z + fall.z * f + d.tipAxis.z * sa;
                const float gap = d.tiltPivot.y + u - tiltSupport(d, fall, x, z);
                if (gap - drop < kTiltContactM && f > bf) bf = f, bu = u;
            }
            if (bf > -1e29f) tiltRebase(d, fall, bu, bf, 0.0f);
            if (drop > 0.05f) d.tiltDrop = drop;
            if (fellWhy()) {
                // WHAT IS AHEAD OF THE HINGE: the notch the top has to close
                int n = 0;
                float fMax = 0.0f, gMin = 1e30f, gMax = -1e30f;
                for (size_t k = 0; k + 2 < d.tiltFoot.size(); k += 3) {
                    const float u = d.tiltFoot[k], f = d.tiltFoot[k + 1], sa = d.tiltFoot[k + 2];
                    if (f <= kTiltContactM) continue;
                    const float x = d.tiltPivot.x + fall.x * f + d.tipAxis.x * sa;
                    const float z = d.tiltPivot.z + fall.z * f + d.tipAxis.z * sa;
                    const float g = d.tiltPivot.y - drop + u - tiltSupport(d, fall, x, z);
                    ++n, fMax = maxf(fMax, f), gMin = minf(gMin, g), gMax = maxf(gMax, g);
                }
                std::printf("  fellwhy  ahead of the hinge: %d underside points out to %.2f m, %.2f..%.2f m over "
                            "what is under them\n", n, double(fMax), double(n ? gMin : 0.0f), double(n ? gMax : 0.0f));
            }
            if (fellWhy())
                std::printf("  fellwhy  the top rests %.2f m over its stump/ground (%zu underside points, "
                            "%zu stump cells); the hinge %.2f m %s of the old guess%s\n",
                            double(minGap), d.tiltFoot.size() / 3, d.tiltStump.size(), double(std::fabs(bf)),
                            bf >= 0.0f ? "ahead" : "behind", drop > 0.05f ? " -- notched, it drops first" : "");
        }
        d.tiltW = kTiltKick;
        d.tiltBounces = 0;
        d.tilt = 1;
        ph.stopBody(d.phys);
        ph.setKinematic(d.phys, true);
        if (fellWhy())
            std::printf("  fellwhy  tilt begins: %.1f m tall, crown %.1f m, pivot (%.2f %.2f %.2f)\n",
                        double(d.tiltH), double(d.tiltCrown), double(d.tiltPivot.x), double(d.tiltPivot.y),
                        double(d.tiltPivot.z));
    }
    // A point of the underside counts as resting on something within this
    static constexpr float kTiltContactM = 0.06f;
    // -- THE HINGE MOVES: the pose at lean phi becomes the new upright, and
    // the point (u, f) of the body at that lean -- in the old frame -- the new
    // pivot. Every stored point is carried into the new frame, which is the
    // world's (up, fall, hinge) about the new pivot, so the rest of the fall
    // is the same formula about a different line. See tiltTick.
    template <class D>
    void tiltRebase(D &d, const Vec3 &fall, float u, float f, float phi) {
        const float sn = sinf(phi), cs = cosf(phi);
        const float dh = u * cs - f * sn, dF = u * sn + f * cs;
        const float s = sinf(0.5f * phi), c = cosf(0.5f * phi);
        const float qr[4] = {d.tipAxis.x * s, d.tipAxis.y * s, d.tipAxis.z * s, c};
        float q[4];
        quatMul(qr, d.tiltQ0, q);
        d.tiltP0 = d.tiltPivot + quatRot(qr, d.tiltP0 - d.tiltPivot);
        for (int k = 0; k < 4; ++k) d.tiltQ0[k] = q[k];
        d.tiltPivot = Vec3{d.tiltPivot.x + fall.x * dF, d.tiltPivot.y + dh, d.tiltPivot.z + fall.z * dF};
        auto carry = [&](std::vector<float> &v) {
            for (size_t k = 0; k + 2 < v.size(); k += 3) {
                const float uu = v[k], ff = v[k + 1];
                v[k] = uu * cs - ff * sn - dh;
                v[k + 1] = uu * sn + ff * cs - dF;
            }
        };
        carry(d.tiltHull);
        carry(d.tiltFoot);
        d.tiltPhiBase += phi;
        d.tiltPhi = 0.0f;
    }
    // -- THE STUMP'S OWN TOP, for the top to land on and roll over ----------
    //
    // Each column of what is left standing, over the trunk's footprint and
    // half a metre round it, as the world height of its highest voxel -- keyed
    // by where it is along the fall (F) and along the hinge (S), so the
    // support under any point of the top is one lookup. A column is entered
    // at its four corners, so a grid turned by the tree's yaw leaves no holes.
    static constexpr float kTiltStumpBinM = 0.1f;
    static long long tiltStumpKey(float F, float S) {
        return (long long)std::floor(F / kTiltStumpBinM) * 1000003LL + (long long)std::floor(S / kTiltStumpBinM);
    }
    template <class D>
    void buildTiltStump(D &d, const Vec3 &fall) {
        d.tiltStump.clear();
        // A STREAMED TREE'S STUMP (user 2026-10-11: "when the tree tilts, it first clips through the bottom
        // trunk"): the tilt is kinematic and stands the top on THIS map, else on the ground -- and a streamed
        // tree has no chunk, so the map was empty and the top dropped 0.92 m to the ground through its stump
        // (--fell-test: 131 voxels inside it). Its own stump's voxels, column by column, the same way.
        if (d.srcChunk == kStreamTreeOwner) {
            const auto it = streamHurt_.find(d.srcSlot);
            if (it == streamHurt_.end() || it->second.stumpTop < 0) return;
            const StreamHurt &sh = it->second;
            const int sx = sh.a.sx, sy = sh.a.sy, sz = sh.a.sz;
            if (sh.a.a.size() != size_t(sx) * size_t(sy) * size_t(sz)) return;
            const size_t pl = size_t(sx) * size_t(sz);
            const int yTop = mini(sy - 1, sh.stumpTop);
            for (int z = 0; z < sz; ++z)
                for (int x = 0; x < sx; ++x) {
                    int top = -1;
                    for (int y = yTop; y >= 0; --y)
                        if (sh.a.a[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * pl] != mat::AIR) { top = y; break; }
                    if (top < 0) continue;
                    const float topY = sh.stumpSo.baseY + float(top + 1) * VOXEL_M;
                    for (int c = 0; c < 4; ++c) {
                        const float lx = (float(x) + ((c & 1) ? 0.95f : 0.05f)) * VOXEL_M;
                        const float lz = (float(z) + ((c & 2) ? 0.95f : 0.05f)) * VOXEL_M;
                        float wx = 0.0f, wz = 0.0f;
                        solidWorldSpace(sh.stumpSo, lx, lz, &wx, &wz);
                        const long long key = tiltStumpKey(wx * fall.x + wz * fall.z, wx * d.tipAxis.x + wz * d.tipAxis.z);
                        auto st = d.tiltStump.find(key);
                        if (st == d.tiltStump.end()) d.tiltStump.emplace(key, topY);
                        else st->second = maxf(st->second, topY);
                    }
                }
            return;
        }
        const auto ch = chunks_.find(d.srcChunk);
        if (ch == chunks_.end()) return;
        const Solid *sl = nullptr;
        for (const Solid &s : ch->second.solids)
            if (int(s.decorSlot) == d.srcSlot) { sl = &s; break; }
        if (!sl) return;
        const ModelTemplate &t = templateFor(sl->modelKind, sl->modelIndex);
        const auto dit = damaged_.find({sl->ownerChunk, int(sl->decorSlot)});
        if (dit == damaged_.end()) return;
        const std::vector<uint8_t> &vol = dit->second.vol;
        const int sx = t.sx, sy = t.sy, sz = t.sz;
        if (sx <= 0 || sy <= 0 || sz <= 0 || vol.size() != size_t(sx) * size_t(sy) * size_t(sz)) return;
        const float bcx = float(sx) * VOXEL_M * 0.5f + t.col.baseCX;
        const float bcz = float(sz) * VOXEL_M * 0.5f + t.col.baseCZ;
        const float bhx = float(t.col.baseX) * VOXEL_M * 0.5f + 0.5f;
        const float bhz = float(t.col.baseZ) * VOXEL_M * 0.5f + 0.5f;
        const int i0 = maxi(0, int(std::floor((bcx - bhx) / VOXEL_M)));
        const int i1 = mini(sx - 1, int(std::ceil((bcx + bhx) / VOXEL_M)) - 1);
        const int k0 = maxi(0, int(std::floor((bcz - bhz) / VOXEL_M)));
        const int k1 = mini(sz - 1, int(std::ceil((bcz + bhz) / VOXEL_M)) - 1);
        const size_t pl = size_t(sx) * size_t(sz);
        for (int z = k0; z <= k1; ++z)
            for (int x = i0; x <= i1; ++x) {
                int top = -1;
                for (int y = sy - 1; y >= 0; --y)
                    if (vol[size_t(x) + size_t(z) * size_t(sx) + size_t(y) * pl] != mat::AIR) { top = y; break; }
                if (top < 0) continue;
                const float topY = sl->baseY + float(top + 1) * VOXEL_M;
                for (int c = 0; c < 4; ++c) {
                    const float lx = (float(x) + ((c & 1) ? 0.95f : 0.05f)) * VOXEL_M;
                    const float lz = (float(z) + ((c & 2) ? 0.95f : 0.05f)) * VOXEL_M;
                    float wx = 0.0f, wz = 0.0f;
                    solidWorldSpace(*sl, lx, lz, &wx, &wz);
                    const long long key = tiltStumpKey(wx * fall.x + wz * fall.z, wx * d.tipAxis.x + wz * d.tipAxis.z);
                    auto it = d.tiltStump.find(key);
                    if (it == d.tiltStump.end()) d.tiltStump.emplace(key, topY);
                    else it->second = maxf(it->second, topY);
                }
            }
    }
    // What holds a point of the top up: the stump under it, else the ground.
    template <class D>
    float tiltSupport(const D &d, const Vec3 &fall, float x, float z) const {
        float g = float(terrain.heightVox(int(std::floor(x / VOXEL_M)), int(std::floor(z / VOXEL_M))) + 1) * VOXEL_M;
        const auto it = d.tiltStump.find(tiltStumpKey(x * fall.x + z * fall.z, x * d.tipAxis.x + z * d.tipAxis.z));
        if (it != d.tiltStump.end()) g = maxf(g, it->second);
        return g;
    }
    // -- THE TREE'S OWN OUTLINE, FOR THE TOUCH TEST --------------------------
    //
    // (user 2026-09-30: "when the tree tilts over, it freezes for a second
    //  before being subject to gravity again. smooth that out.")
    //
    // The touch test guessed the crown as its widest half-width all the way
    // to the top. A pine is a cone: its tip is a metre across, not nineteen,
    // so the guess had the tip 8 m under the trunk line and the fall STOPPED
    // IN THE AIR -- measured, a 51 m Tahoe pine held at 64 degrees from 3.5 s
    // until the 5 s break dropped its pieces the rest of the way. That hold is
    // the freeze.
    //
    // So the test asks the voxels themselves. In the hinge's frame -- u up
    // the trunk, f the way it falls, s along the hinge -- a lean of phi puts a
    // point at height u cos(phi) - f sin(phi) over the pivot, so of all the
    // voxels at one (u, s) the one furthest along f is always the lowest.
    // Binned 0.75 m in u and s, that is a few hundred points per tree.
    //
    // ...AND ITS UNDERSIDE, for the stump (see startTilt): per 0.2 m of (f, s)
    // the lowest voxel's bottom, over the butt's first metre -- tiltFoot.
    static constexpr float kTiltHullBinM = 0.75f;
    static constexpr float kTiltFootBinM = 0.2f;
    template <class D>
    void buildTiltHull(D &d, const Vec3 &fall) {
        d.tiltHull.clear();
        d.tiltFoot.clear();
        if (d.vox.empty() || d.vsx <= 0 || d.vsy <= 0 || d.vsz <= 0) return;
        float m[9];
        quatMat3(d.quat, m);
        const Vec3 ax = d.tipAxis;
        const size_t pl = size_t(d.vsx) * size_t(d.vsz);
        std::unordered_map<long long, std::array<float, 3>> best, foot;
        d.tiltFootY = 1e30f;
        auto take = [&](size_t i) {
            if (d.vox[i] == mat::AIR) return;
            const int y = int(i / pl);
            const int r = int(i - size_t(y) * pl);
            const int z = r / d.vsx, x = r - z * d.vsx;
            const float lx = d.originOff.x + (float(x) + 0.5f) * VOXEL_M;
            const float ly = d.originOff.y + (float(y) + 0.5f) * VOXEL_M;
            const float lz = d.originOff.z + (float(z) + 0.5f) * VOXEL_M;
            const Vec3 w{d.pos.x + m[0] * lx + m[1] * ly + m[2] * lz, d.pos.y + m[3] * lx + m[4] * ly + m[5] * lz,
                         d.pos.z + m[6] * lx + m[7] * ly + m[8] * lz};
            d.tiltFootY = minf(d.tiltFootY, w.y - 0.5f * VOXEL_M);
            const Vec3 q = w - d.tiltPivot;
            const float u = q.y, f = q.x * fall.x + q.z * fall.z, sa = q.x * ax.x + q.z * ax.z;
            {
                const long long fk = (long long)(std::floor(f / kTiltFootBinM)) * 100003LL +
                                     (long long)(std::floor(sa / kTiltFootBinM));
                const float ub = u - 0.5f * VOXEL_M;   // its underside
                auto it = foot.find(fk);
                if (it == foot.end()) foot.emplace(fk, std::array<float, 3>{ub, f, sa});
                else if (ub < it->second[0]) it->second = {ub, f, sa};
            }
            // the butt turns on the pivot itself: what is under 1.5 m is the
            // cut face, not something that lands (the old test's own floor)
            if (u < 1.5f) return;
            const long long key = (long long)(std::floor(u / kTiltHullBinM)) * 100003LL +
                                  (long long)(std::floor(sa / kTiltHullBinM));
            auto it = best.find(key);
            if (it == best.end()) best.emplace(key, std::array<float, 3>{u, f, sa});
            else if (f > it->second[1]) it->second = {u, f, sa};
        };
        if (d.voxIx && d.voxIxOf == d.vox.data())
            for (const uint32_t i : *d.voxIx) take(size_t(i));
        else
            for (size_t i = 0; i < d.vox.size(); ++i) take(i);
        d.tiltHull.reserve(best.size() * 3);
        for (const auto &kv : best) d.tiltHull.insert(d.tiltHull.end(), kv.second.begin(), kv.second.end());
        // THE UNDERSIDE IS THE BUTT'S: a column whose lowest voxel is a branch
        // two metres up is not something the top stands on
        const float footU = d.tiltFootY - d.tiltPivot.y;
        for (const auto &kv : foot)
            if (kv.second[0] <= footU + 1.0f) d.tiltFoot.insert(d.tiltFoot.end(), kv.second.begin(), kv.second.end());
    }
    // HOW FAR ITS OUTLINE IS INTO THE GROUND at lean phi (m; <= 0 clear), and
    // whether the TRUNK -- the line up its middle, not a branch tip -- has met
    // it. See tiltTick's contact.
    template <class D>
    float tiltPenetration(const D &d, float phi, const std::function<float(float, float)> &terrainAt,
                          bool *trunk) const {
        *trunk = false;
        if (!terrainAt) return d.tiltPhiBase + phi >= 1.5708f ? 1.0f : -1.0f;
        const Vec3 fall{-d.tipAxis.z, 0.0f, d.tipAxis.x};
        const float sn = sinf(phi), cs = cosf(phi);
        float pen = -1e30f;
        for (size_t k = 0; k + 2 < d.tiltHull.size(); k += 3) {
            const float u = d.tiltHull[k], f = d.tiltHull[k + 1], sa = d.tiltHull[k + 2];
            const float y = d.tiltPivot.y + u * cs - f * sn;
            const float h = u * sn + f * cs;
            const float x = d.tiltPivot.x + fall.x * h + d.tipAxis.x * sa;
            const float z = d.tiltPivot.z + fall.z * h + d.tipAxis.z * sa;
            pen = maxf(pen, terrainAt(x, z) - y);
        }
        // THE TRUNK LINE: its own up, leaned by everything so far -- the
        // reference frame of a moved hinge is already tilted by tiltPhiBase
        // (see tiltRebase) -- with half a metre of trunk round it
        const float lean = d.tiltPhiBase + phi;
        const float upY = cosf(lean), upF = sinf(lean);   // the trunk's up, in (height, fall)
        for (float a = 2.0f; a <= 0.92f * d.tiltH; a += 1.0f) {
            const float y = d.tiltPivot.y + a * upY;
            const float h = a * upF;
            if (y - 0.5f <= terrainAt(d.tiltPivot.x + fall.x * h, d.tiltPivot.z + fall.z * h)) {
                *trunk = true;
                break;
            }
        }
        return pen;
    }
    // IS ANY OF IT IN THE GROUND at lean phi? Its own outline (see
    // buildTiltHull); failing that, the trunk line from the pivot, and over
    // its upper part the crown's reach below that line.
    template <class D>
    bool tiltTouches(const D &d, float phi, const std::function<float(float, float)> &terrainAt) const {
        if (!terrainAt) return d.tiltPhiBase + phi >= 1.5708f;
        if (!d.tiltHull.empty()) {
            const Vec3 fall{-d.tipAxis.z, 0.0f, d.tipAxis.x};
            const float sn = sinf(phi), cs = cosf(phi);
            for (size_t k = 0; k + 2 < d.tiltHull.size(); k += 3) {
                const float u = d.tiltHull[k], f = d.tiltHull[k + 1], sa = d.tiltHull[k + 2];
                const float y = d.tiltPivot.y + u * cs - f * sn;
                const float h = u * sn + f * cs;
                const float x = d.tiltPivot.x + fall.x * h + d.tipAxis.x * sa;
                const float z = d.tiltPivot.z + fall.z * h + d.tipAxis.z * sa;
                if (y <= terrainAt(x, z)) return true;
            }
            return false;
        }
        const float s = sinf(0.5f * phi), c = cosf(0.5f * phi);
        const float qr[4] = {d.tipAxis.x * s, d.tipAxis.y * s, d.tipAxis.z * s, c};
        const Vec3 up = quatRot(qr, Vec3{0.0f, 1.0f, 0.0f});
        for (float a = 1.5f; a <= d.tiltH; a += 0.75f) {
            const Vec3 pt = d.tiltPivot + up * a;
            // 0.9 of the crown's half-width: 0.6 let an oak's branches sink 2.3 m into the hill
            const float reach = a > 0.4f * d.tiltH ? 0.9f * d.tiltCrown * minf(1.0f, (a - 0.4f * d.tiltH) / (0.3f * d.tiltH)) : 0.4f;
            if (pt.y - maxf(0.4f, reach) <= terrainAt(pt.x, pt.z)) return true;
        }
        return false;
    }
    // THE UNDERSIDE AHEAD OF THE HINGE, INTO THE STUMP OR THE GROUND at lean
    // phi: the point furthest along the fall that has met something, or false.
    // That is the notch closing -- the top's face coming down on the stump's --
    // and after it the stump's front edge.
    template <class D>
    bool tiltFootHits(const D &d, const Vec3 &fall, float phi, float *hu, float *hf) const {
        const float sn = sinf(phi), cs = cosf(phi);
        float bf = kTiltContactM;
        bool hit = false;
        for (size_t k = 0; k + 2 < d.tiltFoot.size(); k += 3) {
            const float u = d.tiltFoot[k], f = d.tiltFoot[k + 1], sa = d.tiltFoot[k + 2];
            if (f <= bf) continue;
            const float y = d.tiltPivot.y + u * cs - f * sn;
            const float h = u * sn + f * cs;
            const float x = d.tiltPivot.x + fall.x * h + d.tipAxis.x * sa;
            const float z = d.tiltPivot.z + fall.z * h + d.tipAxis.z * sa;
            if (y < tiltSupport(d, fall, x, z) - 0.01f) bf = f, *hu = u, *hf = f, hit = true;
        }
        return hit;
    }
    template <class D>
    void tiltTick(Physics &ph, D &d, const std::function<float(float, float)> &terrainAt) {
        // THE DROP ONTO THE STUMP -- see startTilt. Straight down at the one
        // gravity, the pivot and the pose going with it; the hinge starts on
        // the frame it lands, with the cut's own push.
        if (d.tiltDrop > 0.0f) {
            d.tiltDropV += kGravity * debrisDt_;
            const float step = minf(d.tiltDrop, d.tiltDropV * debrisDt_);
            d.tiltDrop -= step;
            d.tiltPivot.y -= step;
            d.tiltP0.y -= step;
            if (d.tiltDrop <= 1e-4f) {
                d.tiltDrop = 0.0f;
                if (fellWhy())
                    std::printf("  fellwhy  the top hit its stump at %.1f m/s -- now it goes over\n",
                                double(d.tiltDropV));
            }
            ph.setPose(d.phys, d.tiltP0, d.tiltQ0);
            d.pos = d.tiltP0;
            for (int k = 0; k < 4; ++k) d.quat[k] = d.tiltQ0[k];
            return;
        }
        const Vec3 fall{-d.tipAxis.z, 0.0f, d.tipAxis.x};
        const int sub = 4;
        const float h = debrisDt_ / float(sub);
        for (int i = 0; i < sub && d.tilt == 1; ++i) {
            const float acc = 1.5f * kGravity / d.tiltH * sinf(maxf(d.tiltPhiBase + d.tiltPhi, 0.02f));
            const float w = d.tiltW + acc * h;
            const float phi = d.tiltPhi + w * h;
            // THE NOTCH CLOSES: the underside ahead of the hinge comes down on
            // the stump (or the ground), and the hinge moves forward to it --
            // the top rolls over the stump's face instead of turning in the air
            // above it. A little of the swing goes into the knock.
            float hu = 0.0f, hf = 0.0f;
            if (w > 0.0f && tiltFootHits(d, fall, phi, &hu, &hf)) {
                tiltRebase(d, fall, hu, hf, d.tiltPhi);
                d.tiltW = w * 0.85f;
                if (fellWhy())
                    std::printf("  fellwhy  the underside met the stump at %.1f degrees -- the hinge moves %.2f m forward\n",
                                double(d.tiltPhiBase * 57.29578f), double(hf));
                continue;
            }
            // -- THE CROWN CRUSHES, THE TRUNK LANDS -------------------------
            //
            // (user 2026-09-30: "some of the trees are breaking into chunks
            //  before they hit the ground. the trees are freezing mid air
            //  before breaking".) The first needle of the outline to touch the
            //  terrain was the "impact": a tree whose lowest limb tip grazed a
            //  slope broke with its trunk still high in the air, and over a
            //  drop the tilt limit counted as a landing too. Now a branch
            //  touching only SLOWS it -- the crown giving way -- and the
            //  impact is the TRUNK meeting the ground, or the crown driven in
            //  past kCrushM, or the fall stalling on its limbs. Reaching the
            //  tilt limit with nothing under it hands it to the solver to keep
            //  falling, unbroken (the 5 s clock is its backstop then).
            // ON THE WAY BACK UP FROM THE BOUNCE it is leaving the ground --
            // nothing to meet until it turns and comes down again
            if (w < 0.0f) {
                d.tiltW = w;
                d.tiltPhi = maxf(0.0f, phi);
                continue;
            }
            bool trunkIn = false;
            const float pen = tiltPenetration(d, phi, terrainAt, &trunkIn);
            const bool overEdge = d.tiltPhiBase + phi >= kTiltMaxPhi;
            if (pen > 0.0f && !trunkIn && pen < kCrushM && w > kCrushStallW && !overEdge) {
                d.tiltW = w * expf(-kCrushDamp * h);   // the crown giving way
                d.tiltPhi = maxf(0.0f, phi);
                continue;
            }
            // -- ...AND IT BOUNCES ONCE (user 2026-09-30: "when the tree lands
            //    on the terrain, have it bounce once") -- the first real impact
            //    throws a part of the swing back up; it comes down again, and
            //    that second landing is the one it breaks on.
            if (pen > 0.0f && d.tiltBounces == 0 && w > kBounceMinW) {
                d.tiltW = -kTiltRebound * w;
                ++d.tiltBounces;
                continue;
            }
            if (pen > 0.0f || overEdge) {
                d.tiltImpact = pen > 0.0f;   // over the edge with nothing hit is not an impact
                // -- IT HITS THE GROUND, AND THAT IS THE BREAK ----------------
                //
                // (user 2026-09-30: "can you detect when the tree collides
                //  with the terrain after tilting over ... replace the chunk
                //  mechanics with that vs the currently 5 second timer".) The
                //  first substep any of its own outline meets the terrain is
                //  the impact: no rebound (it used to bounce up to twice and
                //  break on the 5 s clock), the swing it has is handed to the
                //  solver, and breakNow lets the pieces go at once -- they
                //  carry the fall on into the ground. See onTheClock.
                d.tiltLandW = maxf(0.0f, w);
                d.tiltW = 0.0f;
                d.tilt = 2;
                continue;
            }
            d.tiltW = w;
            // (never back past the upright it started this hinge from)
            d.tiltPhi = maxf(0.0f, phi);
        }
        const float s = sinf(0.5f * d.tiltPhi), c = cosf(0.5f * d.tiltPhi);
        const float qr[4] = {d.tipAxis.x * s, d.tipAxis.y * s, d.tipAxis.z * s, c};
        float q[4];
        quatMul(qr, d.tiltQ0, q);
        const Vec3 p = d.tiltPivot + quatRot(qr, d.tiltP0 - d.tiltPivot);
        ph.setPose(d.phys, p, q);
        d.pos = p;
        for (int k = 0; k < 4; ++k) d.quat[k] = q[k];
        if (d.tilt == 2) {
            // DOWN: back to the solver for the break and the axe -- WITH THE
            // SWING IT STILL HAS, about the same hinge. Stopped dead here, a
            // tree whose needles had met the ground before its wood hung
            // still for a beat and then started down again from nothing.
            // -- BACK TO THE SOLVER WITH ITS SWING ----------------------------
            //
            // (user 2026-09-30: "the trees are freezing mid air before
            //  breaking".) It was held still here until its pieces were ready
            //  -- up to a second and a half for a tree whose pieces were still
            //  being made -- frozen wherever it had touched. It keeps falling
            //  now; it is stopped only on the frame its pieces replace it (the
            //  reveal), which is what keeps the swap from showing two trees.
            ph.setKinematic(d.phys, false);
            ph.stopBody(d.phys);
            if (d.tiltLandW > 0.0f) {
                const Vec3 ang = d.tipAxis * d.tiltLandW;
                ph.setVelocity(d.phys, cross(ang, d.pos - d.tiltPivot), ang);
            }
            d.tiltHull.clear();
            d.tiltHull.shrink_to_fit();
            d.tiltFoot.clear();
            d.tiltFoot.shrink_to_fit();
            d.tiltStump.clear();
            const float lean = d.tiltPhiBase + d.tiltPhi;
            // -- IT BREAKS ON THE IMPACT, ALWAYS ---------------------------------
            //
            // Propped on its limbs at 60 degrees or lying flat, the moment it
            // meets the terrain is the moment it comes apart (user 2026-09-30,
            // above). A propped one used to stand still until the 5 s clock --
            // the "freeze" -- and a flat one lay whole until it.
            d.breakNow = d.tiltImpact;   // (over a drop, unbroken: the clock decides)
            if (fellWhy())
                std::printf("  fellwhy  it hit the terrain at %.1f degrees, %.2f rad/s, %.2f s after the cut -- it breaks now\n",
                            double(lean * 57.29578f), double(d.tiltLandW), (lastDebrisMs_ - d.bornMs) / 1000.0);
        }
    }

    static Vec3 fellFoot(const Physics &ph, int phys, const Vec3 &fallback) {
        Vec3 c{0, 0, 0}, lo{0, 0, 0}, hi{0, 0, 0};
        if (!ph.centreOfMass(phys, &c)) return fallback;
        if (!ph.boundsOf(phys, &lo, &hi)) return c;
        return Vec3{c.x, lo.y, c.z};
    }

    // A CUT TREE'S STUMP AS ONE BOX, in world space: the trunk's cross-section
    // at the cut (the solid voxels of its top three layers inside the footing,
    // half a voxel in from the bark), from under the ground up to kStumpGapM
    // below the cut face. False if nothing of it stands. See the note in
    // buildSolidWindow over its one caller.
    static constexpr float kStumpGapM = 0.05f;
    bool stumpBox(const Solid &sl, VoxBox *out) const;

    int buildSolidWindow(Physics &ph, const Vec3 &loIn, const Vec3 &hi, bool skipTrees = false,
                         bool reachGround = false, Vec3 *loOut = nullptr,
                         bool skipStumps = false, long long skipChunk = 0, int skipSlot = -1,
                         bool skipGround = false);   // (the car's window inside the solver's ground patch -- ForestApp::carRbWindow)

    // -----------------------------------------------------------------------
    // HOW MUCH OF A FALLEN BODY IS INSIDE SOMETHING IT SHOULD NOT BE.
    //
    // "I saw a tree clip into a rock when it felled." This is that question,
    // asked of the shape the solver was given: every box of the body's own
    // collider, put where the body is now, and its centre asked of the voxels
    // of every model nearby. A number greater than zero is a trunk inside a
    // boulder. Diagnostic only -- --fell-test prints it.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // HOW MUCH OF A LOOSE BODY IS INSIDE THE MAP.
    //
    // (user 2026-09-17: "the physics is completely bugged on nuketown. audit
    //  the physics system on nuketown. things are glitching when they become
    //  rigid bodies.")
    //
    // debrisClip beside this asks the same question of MODELS -- it walks
    // collidersNear, which is trunks and boulders, and in the level there are
    // none. So it answers 0 for every body in nuketown however buried it is,
    // which is a true number about the wrong world.
    //
    // A BODY THAT IS BORN PENETRATING IS THE WHOLE OF THE GLITCH. A solver's
    // first duty to one is to get it out, and it does that with an impulse
    // proportional to how deep it is -- so a piece that starts a voxel inside a
    // wall twitches and a piece that starts a metre inside one is fired across
    // the room. Counting the overlap is the only way to tell those apart from
    // the outside, and to tell either from a body that is simply falling.
    //
    // THE BODY'S OWN VOXELS, TURNED THE WAY IT IS TURNED, asked of levelVol_.
    // Not the bounding box: a bounding box round a tilted piece overlaps walls
    // it is nowhere near, which would report a glitch on every body that ever
    // rested against anything.
    // -----------------------------------------------------------------------
    int debrisInLevel(int slot) const;

    // Every live body, and how deep into the map they are between them. For
    // --fire-frame: one number that says whether the bodies a shot made are
    // resting on the world or fighting it.
    void levelPenetration(int *bodies, int *voxelsInside, int *worst, int *worstSlot = nullptr,
                          Vec3 *worstAt = nullptr, int *worstVox = nullptr,
                          bool *worstFelled = nullptr, int *worstDims = nullptr) const;

    // HOW MANY OF A FELLED BODY'S OWN VOXELS ARE INSIDE A STUMP -- its own
    // or any other still standing in stumpQueue_. What "the top half of the
    // tree clips through the bottom trunk" looks like, as a number.
    int debrisInStump(int slot);
    // ...and how many of its voxels lie inside one streamed BOULDER's stone (of `*total`) -- /chiptest's measure
    int debrisInRock(int slot, Solid rock, int *total);
    int debrisClip(int slot);

    // -----------------------------------------------------------------------
    // HOW MUCH OF A BODY IS UNDER THE GROUND -- ASKED OF WHAT YOU CAN SEE.
    //
    // debrisClip above asks the SOLVER's shape whether it is inside a rock.
    // This asks the DRAWN one whether it is inside the hillside, and the
    // difference between those two questions is the whole of the reported bug:
    // a felled tree's collider is its TRUNK, with the canopy deliberately left
    // out (see kFellFillFrac), so the solver can be perfectly happy while half
    // the branches are buried in the slope. Nothing was ever asking about the
    // branches.
    //
    // PER VOXEL, AND PER COLUMN. The terrain is a height field, so "is this
    // voxel under the ground" is one comparison at that voxel's own (x, z) --
    // which is what makes this immune to the mistake the first reading of
    // --fell-test made. Taking the ground at the CORNERS of a 26 m body's
    // bounding box and comparing it with the body's lowest point measures the
    // SLOPE, not the sinking: a log lying across a hillside is metres below the
    // ground at its uphill corner and perfectly on the surface all along its
    // length.
    //
    // Diagnostic, and slow by design -- it walks every voxel of the model box.
    // Only --fell-test calls it.
    // -----------------------------------------------------------------------
    struct Sink {
        int under = 0;      // voxels whose centre is below the surface
        int solid = 0;      // voxels there are
        float worst = 0.0f; // metres, the deepest one
        float worstAt[3] = {0.0f, 0.0f, 0.0f};
    };

    Sink debrisSink(int slot, const std::function<float(float, float)> &terrainAt) const;

    // -----------------------------------------------------------------------
    // HOW MANY OF THIS INSTANCE'S VOXELS ARE STANDING ON NOTHING -- per voxel,
    // and as a DELTA against how the model was drawn.
    //
    // Diagnostic, and slow on a big rock by design: it floods the whole model
    // rather than a box, which is what makes it an independent check on
    // dropModelHangers rather than a copy of it. Only --float-test calls it.
    //
    // The delta matters. BIG_1_BiG_0 is TWO six-connected pieces as authored --
    // a base plate, a one-voxel gap, and the boulder on top -- so 95% of an
    // untouched one is "loose" to a per-voxel rule. What a blow DID is the
    // difference between now and then.
    // -----------------------------------------------------------------------

    // =======================================================================
    // THE FLOAT WATCH. See the block over kFloatRegionVox for why it exists.
    // =======================================================================

    // AN EDIT HAPPENED HERE, SO ASK AGAIN ABOUT IT. Cheap by design -- it
    // snaps to a grid and pushes a key -- because it is called from inside
    // every dig and must not add to the cost of a swing.
    static long long floatKeyOf(const Vec3 &at) {
        const int gi = int(std::floor(at.x / (VOXEL_M * float(kFloatDedupeVox))));
        const int gj = int(std::floor(at.z / (VOXEL_M * float(kFloatDedupeVox))));
        const int gy = int(std::floor(at.y / (VOXEL_M * float(kFloatDedupeVox))));
        return (long long(gi) & 0x1FFFFF) | ((long long(gj) & 0x1FFFFF) << 21) |
               ((long long(gy) & 0x1FFFFF) << 42);
    }

    void markFloatDirty(const Vec3 &at) {
        const long long key = floatKeyOf(at);
        // ALREADY WAITING: push its start time out rather than adding a second
        // entry -- see kFloatSettleMs. This is what collapses a burst of bites
        // into one look.
        for (FloatWait &w : fQueue_)
            if (w.key == key) {
                w.readyMs = floatNowMs_ + kFloatSettleMs;
                return;
            }
        if (fJobKey_ == key && fJob_.live) return;   // already being looked at
        if (fQueue_.size() >= size_t(kFloatQueueMax)) fQueue_.erase(fQueue_.begin());
        fQueue_.push_back(FloatWait{key, floatNowMs_ + kFloatSettleMs});
    }

    struct FloatWatchStat {
        long jobsDone = 0;
        long piecesDropped = 0;
        long voxelsDropped = 0;
        long bodies = 0;
        long queued = 0;
        long biggest = 0;
        // Pieces that ran out of region and were sent round for a second look
        // centred on themselves -- see the re-centre in stepFloatHarvest.
        long deferred = 0;
        // ...and pieces that could not be spawned this time and were left
        // STANDING rather than deleted. A non-zero here is the pool being
        // busy, not geometry being lost.
        long refused = 0;
        // Pieces that would want more than kFloatDicePerPiece bodies. These
        // are the honest limit of the layer and the one thing it does not fix.
        long tooBig = 0;
        // Where the time actually goes. The first build of this cost 170 ms a
        // step and the flood was not the reason -- see the note in
        // dropFloatPiece.
        double spawnMs = 0.0;
        double fillMs = 0.0;
    };
    FloatWatchStat floatStat() const {
        FloatWatchStat s = fStat_;
        s.queued = long(fQueue_.size()) + (fJob_.live ? 1 : 0);
        return s;
    }

    // ONE STEP. Called every frame; does a bounded slice of whatever job is
    // open, or opens the next one. Returns how many bodies it spawned.
    int stepFloatWatch(Physics &ph, double nowMs);

  private:
    struct FloatJob {
        bool live = false;
        int i0 = 0, j0 = 0, y0 = 0, n = 0;
        std::vector<uint8_t> sol, seen;
        std::vector<int> st;
        std::vector<uint8_t> piece;   // the cube handed to spawnDebris
        TerrainMemo memo;
        int phase = 0;   // 0 sample, 1 flood, 2 harvest, 3 drop
        bool wallPass = false;   // which of the two floods is running
        int cur = 0;     // how far the sample/harvest cursor has walked
        long solid = 0;
        // ---- phase 3: ONE PIECE, DROPPED A DICE AT A TIME ----------------
        //
        // Staged rather than done in the harvest step, and MEASURED is why: a
        // 26,431-voxel lid spawned in one go cost 153 ms, which is nine frames
        // of hitch at the exact moment the player is watching a hillside give
        // way. One body per step is 8 ms.
        //
        // The component is bucketed into dice ONCE. Written as a scan of the
        // whole component per dice it was O(dice * voxels) -- 317,000 passes
        // for this piece, and the shape of it is invisible until the piece is
        // big, which is the only time this code runs at all.
        std::vector<int> comp;
        std::vector<std::vector<int>> dice;
        std::vector<int> diceAt;   // packed cx | cy<<10 | cz<<20
        size_t diceCur = 0;
        int diceMade = 0;
        long diceVox = 0;
    };
    FloatJob fJob_;
    long long fJobKey_ = -1;
    int fPieces_ = 0;   // pieces dealt with in this step -- see kFloatPiecesPerStep
    // A region and the moment it is worth looking at -- see kFloatSettleMs.
    struct FloatWait {
        long long key = 0;
        double readyMs = 0.0;
    };
    std::vector<FloatWait> fQueue_;
    // The last time stepFloatWatch was called. markFloatDirty is reached from
    // inside dig(), which has no clock of its own and must not grow one for
    // this -- a few milliseconds of staleness cannot matter to a 400 ms wait.
    double floatNowMs_ = 0.0;
    FloatWatchStat fStat_;

    size_t fIx(int a, int b, int c) const {
        return size_t(a) + size_t(c) * size_t(fJob_.n) +
               size_t(b) * size_t(fJob_.n) * size_t(fJob_.n);
    }


    void beginFloatJob(long long key);

    // ---- phase 0: what is solid in here, a slice of columns at a time -----
    //
    // BY COLUMN, NOT BY VOXEL, AND THAT IS THE DIFFERENCE BETWEEN THIS BEING
    // AFFORDABLE AND NOT. Written as a TerrainProbe::solid per voxel it was
    // 884,736 lookups a region and 8 ms a step -- half a frame, every frame,
    // for ever.
    //
    // AN UNEDITED COLUMN IS SOLID FROM BEDROCK TO ITS HEIGHT, by construction:
    // nothing has been taken out of it, so there is nothing to look up. One
    // heightVox answers the whole column. Only the rows somebody has actually
    // dug need asking, and ChunkEdits::col already records exactly that span
    // per column -- it is what meshChunk uses to keep unedited columns on the
    // fast heightmap path, and it does the same job here.
    //
    // THE EDIT POINTER IS CACHED PER CHUNK, not fetched per voxel:
    // EditStore::get takes a lock, and a 9.6 m region touches four chunks at
    // worst. dropTerrainHangers found the same thing and says so.
    int stepFloatSample();

    // ---- phase 1: two floods -- what the GROUND reaches, then what the
    //      WALLS reach of whatever is left ---------------------------------
    //
    // PASS ONE IS THE VERDICT. Anything the floor reaches is standing on the
    // world and is nobody's problem.
    //
    // PASS TWO IS THE ADMISSION OF IGNORANCE. Of what is left, whatever
    // touches a side wall may be held by something just outside the region --
    // this look cannot say, and dropping it would be the one unrecoverable
    // mistake here: a hillside cut in half because the ruler was too short.
    // Those are marked kFloatOutside, left alone, and sent round for a second
    // look centred on themselves.
    //
    // WHAT IS LEFT AFTER BOTH is unreachable from the ground and touches
    // nothing outside the region. That is floating, with no qualification.
    int stepFloatFlood();

    // ---- phase 2: and out they come ---------------------------------------
    int stepFloatHarvest(Physics &ph, double nowMs);

    // ONE FLOATING COMPONENT, BUCKETED INTO DICE AND QUEUED.
    //
    // Returns the number of dice it will take, or 0 if the piece cannot be
    // dropped now -- too big, or the debris pool is busy. NOTHING IS SPAWNED
    // AND NOTHING IS CARVED HERE: see the note on FloatJob::comp.
    int stageFloatPiece(const std::vector<int> &comp, const int lo[3], const int hi[3]);

    // ---- phase 3: one body per step, then the hole ------------------------
    int stepFloatDrop(Physics &ph, double nowMs);

  public:
    // WHAT THE SEVER TEST ITSELF SEES, as opposed to what the mesher draws.
    //
    // (user 2026-09-17: "when cutting down a tree, the top half just floats.
    //  theres something in the middle blocking it? maybe by the axe hitting the
    //  wood, makes it dissapear on the renderer but is still there in memory?")
    //
    // THE TWO ANSWERS ARE ALLOWED TO DIFFER AND THAT IS THE SUSPECT.
    // looseFraction floods COARSE cells of kSeverCell voxels, and a cell counts
    // as solid if ANY voxel in it is -- so a one-voxel bridge the mesher has
    // already stopped drawing still carries the coarse flood across, fellTree
    // says the trunk is attached, and the top hangs there looking severed
    // because it IS severed everywhere except in the test.
    //
    // --float-test has warned about this gap for weeks and calls it never
    // attempted. This is the accessor that lets a harness put the two numbers
    // on one line and find out whether it is actually what is happening here.
    bool coarseLoose(const Solid &s, int *cells, int *born, float *frac) {
        if (s.modelKind < 0 || !s.vol) return false;
        const ModelTemplate &t = templateFor(s.modelKind, s.modelIndex);
        if (t.volume.empty()) return false;
        const auto dit = damaged_.find({s.ownerChunk, int(s.decorSlot)});
        const std::vector<uint8_t> &vol = (dit == damaged_.end()) ? t.volume : dit->second.vol;
        if (t.bornLoose < 0) {
            looseFraction(t.volume, t.sx, t.sy, t.sz);
            t.bornLoose = fell_.sevLooseCells_;
        }
        looseFraction(vol, t.sx, t.sy, t.sz);
        if (cells) *cells = fell_.sevLooseCells_;
        if (born) *born = t.bornLoose;
        if (frac) *frac = fell_.sevLooseFrac_;
        return true;
    }

    // HOW MUCH OF THIS INSTANCE IS LEFT, AND HOW MUCH OF IT IS IN THE WAY.
    //
    // (user 2026-09-17: "when cutting down a tree, the top half just floats.
    //  theres something in the middle blocking it?")
    //
    // `cutY` is a world height; the row it lands on is the one the axe has been
    // working at. A trunk that still has a hundred voxels across that row has
    // not been cut through, however deep the notch looks from outside -- and
    // that is a different fault from a sever test that cannot see a cut, so the
    // two have to be told apart before either is fixed.
    bool modelSolidProfile(const Solid &s, float cutY, int *total, int *atCut, int *row);

    long looseVoxelsNow(const Solid &s) {
        if (s.modelKind < 0 || !s.vol) return 0;
        const ModelTemplate &t = templateFor(s.modelKind, s.modelIndex);
        if (t.volume.empty()) return 0;
        const auto dit = damaged_.find({s.ownerChunk, int(s.decorSlot)});
        const std::vector<uint8_t> &vol = (dit == damaged_.end()) ? t.volume : dit->second.vol;
        if (t.bornVoxLoose < 0) t.bornVoxLoose = long(fineLoose(t.volume, t.sx, t.sy, t.sz));
        const long now = long(fineLoose(vol, t.sx, t.sy, t.sz));
        return now - t.bornVoxLoose;
    }

    // -----------------------------------------------------------------------
    // ...AND WHAT THOSE LOOSE VOXELS ACTUALLY ARE.
    //
    // (user 2026-09-17: "I need you to audit the game for floating objects".)
    //
    // A COUNT CANNOT TELL A SEVERED BRANCH FROM LEAF LITTER, and until now that
    // is all there was. 31,450 loose voxels is a canopy that came off its trunk
    // if it is one piece and a scatter of needles if it is four hundred, and
    // the two want opposite responses -- one is the bug the nothing-floats rule
    // exists for, the other is how the .vox was drawn.
    //
    // So this labels the components instead: how many, how big the worst is,
    // and how many are big enough to be worth calling an object. Everything
    // else in this file that decides whether a piece should FALL can then be
    // argued about with the right number in hand.
    // -----------------------------------------------------------------------
    struct LooseReport {
        long voxels = 0;     // loose voxels in total
        int pieces = 0;      // ...in this many six-connected components
        long largest = 0;    // the biggest one
        long chunky = 0;     // pieces of kFloatPieceVox or more -- real objects
        long chunkyVox = 0;  // and how many voxels are in those
    };

    static LooseReport fineLooseReport(const std::vector<uint8_t> &vol, int sx, int sy, int sz);

    // WHAT THIS INSTANCE LOOKS LIKE NOW AND WHAT IT LOOKED LIKE WHEN IT WAS
    // DRAWN. Both, because only the difference is anybody's fault -- see the
    // note over looseVoxelsNow, and the boulder that is 95% loose untouched.
    bool looseReportNow(const Solid &s, LooseReport *born, LooseReport *now) {
        if (s.modelKind < 0 || !s.vol) return false;
        const ModelTemplate &t = templateFor(s.modelKind, s.modelIndex);
        if (t.volume.empty()) return false;
        const auto dit = damaged_.find({s.ownerChunk, int(s.decorSlot)});
        const std::vector<uint8_t> &vol = (dit == damaged_.end()) ? t.volume : dit->second.vol;
        if (born) *born = fineLooseReport(t.volume, t.sx, t.sy, t.sz);
        if (now) *now = fineLooseReport(vol, t.sx, t.sy, t.sz);
        return true;
    }

    static size_t fineLoose(const std::vector<uint8_t> &vol, int sx, int sy, int sz);

    // Where a loose body's shapes actually are, in the world -- diagnostic.
    // The pose is the model's ORIGIN CORNER, which for a felled tree is metres
    // from the wood and says nothing about whether the thing is on the ground;
    // this is what does.
    bool debrisBounds(Physics &ph, int slot, Vec3 *lo, Vec3 *hi) const {
        if (slot < 0 || slot >= kDebrisInstances) return false;
        const Debris &d = debris_[slot];
        if (!d.live || d.phys < 0) return false;
        return ph.boundsOf(d.phys, lo, hi);
    }

    // How many boxes the static window round a body is holding -- diagnostic.
    int debrisWindowBoxes() const { return int(winBoxes_.size()); }

    int buildWindow(Physics &ph, const Vec3 &centre);

    // -----------------------------------------------------------------------
    // EVERY LOOSE PIECE, ONCE A FRAME -- WHICH IS NOW A READ-BACK.
    //
    // NOTHING IS INTEGRATED HERE ANY MORE. The piece is a PxRigidDynamic with
    // granite's mass and inertia, falling against the stone around it, and this
    // asks the solver where it ended up and hands that to the renderer. The
    // five hand-written versions of this that came before -- each with its own
    // gravity, its own footprint test, its own idea of a lip -- are gone.
    //
    // WHAT MADE THAT POSSIBLE was giving the solver a shape with the hole in
    // it. See buildWindow: a few metres of the DAMAGED model's own voxels,
    // merged into boxes. Every earlier attempt handed PhysX a convex hull of
    // the whole boulder, a hull cannot have a dent, and so the piece was always
    // born buried in solid stone and always ground its way down through it.
    //
    // THE ONE FORCE LEFT is the player pulling it in. That is not a fall and
    // the solver has nothing useful to say about it, so at that moment the body
    // goes kinematic and is driven along a curve by hand -- and the drag of the
    // curve is the last thing in this function that is not gravity or contact.
    // -----------------------------------------------------------------------
    void updateDebris(Physics &ph, const Vec3 &eye, double nowMs,
                      const std::function<float(float, float)> &terrainAt);
    // THE BOT GATHERS TOO (user 2026-10-30: "/bot wood, to start felling trees and collecting wood"): while botCollect is
    // set (the app, each frame), a piece of WOOD the player is not taking that lies within kFellLootReachM of botCollectAt
    // (his chest) flies to him on the player's own curve, and its voxels go to HIS memory (botVox), not the player's
    bool botCollect = false;
    Vec3 botCollectAt{0.0f, 0.0f, 0.0f};
    uint64_t botVox(int k) const { return k >= 0 && k < kVoxKinds ? botMem_[k] : 0u; }
    // ...AND WHAT IS LEFT TO GATHER (user 2026-10-30: "the bot isnt collecting chunks"): the nearest loose piece of WOOD
    // within r of `at` he could take (shown, on its way to nobody, not a whole felled trunk); false: none. *whole: a felled
    // body still lying whole within r (it breaks on its own -- worth waiting for)
    bool botPieceNear(const Vec3 &at, float r, uint8_t takes, Vec3 *out, bool *whole) const;   // (takes: kDebrisWood / kDebrisStone)
    // ...handed over to the player's memory (/bot give): what he had of each kind is added to theirs and he is emptied
    void botGive() {
        for (int k = 0; k < kVoxKinds; ++k) voxMem_[k] += botMem_[k], botMem_[k] = 0u;
    }
    // NOTHING COMES TO THE PLAYER WHILE THEY ARE DEAD (set by the app each frame): a body broken into meat on its death
    // (PlayerBody::bakeVolume) would otherwise fly up into the eye rising off it
    bool absorbPaused = false;

    // -----------------------------------------------------------------------
    // HAS THE AXE CUT THROUGH IT, AND IF SO, DOWN IT COMES.
    //
    // WHAT "CUT THROUGH" MEANS, exactly: flood fill the model's voxels from its
    // bottom rows, and ask whether its HIGHEST solid voxel is still reachable.
    // That is the honest question -- a trunk with a hole in it is still a tree,
    // and a trunk with no wood left across any horizontal line is not -- and it
    // needs no rule about how many blows or how wide the cut is. The fill runs
    // on 20 cm cells because it runs after every axe blow; see kSeverCell for
    // what that costs.
    //
    // NOT "anything disconnected falls", which is the version that looks right
    // and is not: measured on these models, the FIRST blow anywhere on a pine
    // disconnects seven cells out of ten thousand -- a twig -- and a rule that
    // fired on that would drop a whole tree for a scratch.
    //
    // WHAT FALLS IS THE WHOLE TREE, geometry and all, and it costs nothing to
    // draw because it borrows the structure and triangles the standing tree was
    // already using. Meshing the felled half would be a quarter of a million
    // triangles and a structure build on the frame the blow lands.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // WHATEVER IS NO LONGER STANDING ON ANYTHING COMES DOWN.
    //
    // NOT A TREE RULE. It began as one -- cut a trunk through and the tree
    // falls -- but the rule was never about trees: it is that a voxel not
    // connected to the ground has nothing holding it up. A boulder undercut at
    // its base should drop the same way, and so should the top of one carved
    // through the middle, and neither of those was happening: they hung in the
    // air exactly where the pick left them.
    //
    // So the flood fill runs after EVERY carve, on whatever was carved. What it
    // finds still connected to the model's bottom stays as the placed instance;
    // what it does not becomes a rigid body. A tree is then just the case where
    // the disconnected part is most of the model.
    //
    // TERRAIN IS NOT COVERED BY THIS AND CANNOT BE. The ground is an endless
    // height field with an edit layer over it: "connected to the ground" has no
    // bottom to fill from, so a dug overhang stays put. That is a different
    // problem and it is worth saying plainly rather than half-solving.
    // -----------------------------------------------------------------------
    // `chunkVoxHint` IS FOR THE SECOND HALF OF A TREE. Zero -- every caller
    // but one -- means "work it out from what is standing here", which is right
    // for the first fell and wrong for the stump that fell leaves: a stump is a
    // hundredth of the tree, so its own answer is a sixth the size. pumpStumps
    // passes the tree's. See Debris::chunkVox.
    // `breakAtOnce` IS FOR A STUMP and for nothing else -- see
    // Debris::breakNow, which carries the measurement.
    // -----------------------------------------------------------------------
    // THE WHOLE PLACEMENT COMES AWAY -- IN ITS OWN BOX, NOT THE MODEL'S.
    //
    // (user 2026-09-22: "the trees are flickering when the player chops them
    //  down", and the hitch --fell-live put a number on: 60 ms on ONE frame,
    //  three frames after every tree came apart, in every wood.)
    //
    // THAT FRAME WAS THE STUMP. pumpStumps fells it `whole`, and fellTree did
    // every step of that over the TREE MODEL'S box -- 171 x 250 x 182 voxels
    // for an oak, 7.8 million cells: a ground-connectivity flood whose answer a
    // whole fell throws away, a solid count, two full-size copies, a mesh of
    // the whole box, a collider search of the whole box, a copy into the body
    // and a second mesh of the (empty) stump left behind -- to move the few
    // hundred voxels of stump sitting in its bottom rows.
    //
    // So a whole fell crops to the solid voxels first and does the same work
    // on that: the body's voxels, mesh and collider are the crop, and
    // `originOff` carries where the crop sits in the model -- the same
    // arrangement every shatter piece already uses. For a stump it is a few
    // hundred cells instead of millions; for an undermined tree it is most of
    // the model and costs what it did. Nothing is left standing, so the
    // placement is simply dropped.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // IS WHAT WAS CUT BALANCED ON ITS CUT? -- see Debris::topples, kToppleRatio.
    //
    // The same question for every placement there is, answered from its own
    // voxels: the height of its centre of mass above its lowest row, over the
    // half-width of that row's footing. `ratio` is handed back for the report.
    // -----------------------------------------------------------------------
    static bool toppleShape(const std::vector<uint8_t> &v, int sx, int sy, int sz,
                            float *ratio);

    // ...THE SAME QUESTION OFF A LIST OF THE SHAPE'S SOLID VOXELS, rows
    // ascending (a mirror flip keeps y, and a footprint's width is the same
    // either way round). See fellTree.
    // ...ON THE BOLE (bole = {x, z, r^2} in voxels, a streamed tree's trunk -- user 2026-10-21, a ground-sweeping fir:
    // "this tree never tilted over when cut down"): the footing and the height are taken from the TRUNK's cut face, not
    // from the lowest voxels of all -- its drooping bough tips hung below the cut and spread the footing over the skirt
    static bool toppleShapeIx(const std::vector<uint32_t> &ix, int sx, int sz, float *ratio, const float *bole = nullptr);

    // -- A BIG FELLED TREE'S TWO MESHES, WHEN THE WORKER HAS THEM -------------
    //
    // See asyncMesh in fellTree. Both go in on the same frame -- the body's and
    // the stump's -- so there is never a frame with the tree twice or not at
    // all. Either half is dropped if what it was for has moved on: the body
    // retired or re-meshed by a blow of its own, the stump edited or evicted.
    void pumpFellMeshes();

    bool fellWhole(Physics &ph, const Solid &so, Chunk &c, const ModelTemplate &t,
                   const std::vector<uint8_t> &vol, double nowMs, int chunkVoxHint,
                   bool breakAtOnce);

    // V2_FELL_WHY=1: say why a cut model stayed standing (or fell) -- the
    // floating mushroom cap (user 2026-09-27) was a refusal nothing printed.
    static bool fellWhy() {
        static const bool on = [] { const char *e = std::getenv("V2_FELL_WHY"); return e && *e == '1'; }();
        return on;
    }
    bool fellTree(Physics &ph, const Solid &so, const Vec3 &swingDir, double nowMs,
                  bool whole = false, int chunkVoxHint = 0, bool breakAtOnce = false);

    // Hide the cones and hives that were hung in this tree's canopy.
    //
    // They are separate placements with no link back to the tree they belong
    // to, so they are found the way you would find them by eye: a cone-or-hive
    // slot standing inside this model's footprint and above its base was hung
    // on this tree. Recorded in fellSlots_ with the tree, so a chunk that is
    // evicted and re-adopted does not put them back in the air.
    void dropHangers(Chunk &c, const Solid &so, const ModelTemplate &t);
    // -- THE CROP A FELLED TREE SHED -- see dropHangers ----------------------
    struct FallenFruit {
        Vec3 at;
        int kind;   // 0 apple, 1 orange -- the placement's index, as takeFruitAlong returns
    };
    std::vector<FallenFruit> fallenFruit_;
    bool takeFallenFruit(Vec3 *at, int *kind) {
        if (fallenFruit_.empty()) return false;
        *at = fallenFruit_.back().at;
        *kind = fallenFruit_.back().kind;
        fallenFruit_.pop_back();
        return true;
    }
    // ...AND ONE THE DROPS HAD NO ROOM FOR: the fruit's own voxels as a
    // falling body, in its own colours -- dropScatterUndermined's arrangement,
    // with the model's table passed through (see Debris::matBase).
    void spawnFruitBody(Physics &ph, const Vec3 &at, int kind, double nowMs);

    // HOW MUCH OF THE TREE IS NO LONGER STANDING ON ANYTHING    // HOW MUCH OF THE TREE IS NO LONGER STANDING ON ANYTHING -- as a fraction
    // of it, from 0 (all connected to the ground) to 1 (none of it is).
    //
    // NOT "IS THE TOPMOST VOXEL REACHABLE", which is the version this shipped
    // with for one build and which felled a tree on its FIRST blow. The top of
    // a birch is a leaf cluster with air around it, so it is not six-connected
    // to the trunk at any coarseness and the answer was already "no" before the
    // axe ever landed. The same is true of every isolated needle and twig in
    // the model.
    //
    // A FRACTION SEPARATES THEM CLEANLY, and measurably so: on these models a
    // blow that merely nicks a pine disconnects 7 cells out of 10,068 -- 0% --
    // while a cut through a birch's trunk disconnects 3,818 out of 3,846, which
    // is 99%. Nothing lands between those, so the threshold is not delicate.
    //
    // Six-connected over cells of kSeverCell voxels, and coarse in the SAFE
    // direction: a cell counts as solid if any voxel in it is, so the fill can
    // only ever find MORE connection than there really is. The failure mode is
    // a tree that needs one more blow, not one that falls when it should not.
    // -----------------------------------------------------------------------
    // THE NARROWEST ROW THROUGH THE LOWER HALF, AND WHAT IS STANDING ON IT.
    //
    // See kHingeFrac. Rows only, not cells: a hinge is a horizontal section and
    // the question is how much wood crosses it, which is exactly a row count.
    //
    // THE LOWER HALF ONLY. A crown is full of gaps and some row up in the
    // foliage is always nearly empty; felling on one of those would drop a
    // tree because its branches are sparse. A cut is made at chest height, so
    // that is where this looks.
    // -----------------------------------------------------------------------
    // -- `orig`: ONLY A ROW THAT WAS CUT CAN BE THE HINGE ----------------------
    //
    // (user 2026-09-22: "the birch trees are getting 'hung' in the air ...
    //  theyre not tilting over when they get stuck".)
    //
    // Without it this is the narrowest row of the lower half, full stop -- and
    // a birch HAS a naturally thin row, eight metres up where the trunk narrows
    // before it forks, four voxels across. Four is kHingeFloorVox, so on the
    // first blow ANYWHERE the tree was "hinged" at that row: the top half came
    // off 8 m up, dropped onto an 8 m stump it is not allowed to collide with,
    // and jammed there upright. Measured on --fell-test --birch --spawn 6: one
    // blow at chest height, felled wood starting 8.2 m up the model.
    //
    // Given the undamaged volume, a row qualifies only if it has LOST voxels,
    // and the pick is the row with the least of ITS OWN wood left; `origCount`
    // hands back what that row started with, so the caller can ask "is a
    // quarter or less of this trunk left" of the right trunk.
    static void hingeRow(const std::vector<uint8_t> &vol, int sx, int sy, int sz, int *row,
                         int *count, long *above, const std::vector<uint8_t> *orig = nullptr,
                         int *origCount = nullptr, const std::vector<uint32_t> *solidIx = nullptr, bool bole = false);
    // bole: count each row's voxels inside the TRUNK only -- a disc round the template's bole at its foot (its middle and
    // girth off `orig`) -- so a fir whose boughs sweep out round the cut still reads its trunk cut through (user
    // 2026-10-13: "this tree is clearly cut in half, but is not falling down ... a certain type of tree"); `above` stays
    // the whole tree's

    // The compact flood's answer as the dense grid fellTree's split reads by
    // cell index. A no-op after a dense flood, which wrote it already.
    void sevSeenDense() const {
        if (!fell_.sevGraph_) return;
        fell_.sevSeen_.assign(fell_.sevCells_, 0);
        for (size_t c = 0; c < fell_.sevSeenC_.size(); ++c)
            if (fell_.sevSeenC_[c]) fell_.sevSeen_[fell_.sevGraph_->dense[c]] = 1;
        fell_.sevGraph_.reset();
    }

    float looseFraction(const std::vector<uint8_t> &vol, int sx, int sy, int sz,
                        const std::vector<uint32_t> *solidIx = nullptr,
                        const std::shared_ptr<const SeverGraph> &graph = nullptr) const;

    // Hand a loose structure (and its slice of the triangle pool) over to be
    // freed once the device is finished with it -- see RetiredLoose.
    void retireLoose(Blas &&b, uint32_t triOffset, size_t tris) {
        if (!b.valid() && triOffset == TriPool::kInvalid) return;
        RetiredLoose r;
        r.blas = std::move(b);
        r.triOffset = triOffset;
        r.tris = tris;
        r.at = epoch_;
        retiredLoose_.push_back(std::move(r));
    }

    // ...and actually free the ones it has passed. Once a frame.
    void sweepLoose() {
        for (size_t i = 0; i < retiredLoose_.size();) {
            if (retiredLoose_[i].at > deviceDone_) { ++i; continue; }
            if (retiredLoose_[i].triOffset != TriPool::kInvalid && retiredLoose_[i].tris)
                pool_.release(retiredLoose_[i].triOffset, retiredLoose_[i].tris);
            // ...AND THE STRUCTURE'S BUFFER, BACK TO THE LOOSE POOL. This is
            // the only place it may happen: the test above is precisely "the
            // device has finished with this body", which is the guarantee the
            // pool needs and the one a compaction drain could not give.
            // A buffer this pool never issued is not found and nothing
            // happens, so a Blas from anywhere else passes through harmlessly.
            looseRawPool_.release(retiredLoose_[i].blas.buffer, retiredLoose_[i].at, frameNo_);
            retiredLoose_[i] = std::move(retiredLoose_.back());
            retiredLoose_.pop_back();
        }
    }

    // Put every remembered break back onto a chunk that has just been rebuilt.
    // A chunk returning from the mesher is built from the TEMPLATES, so every
    // boulder in it is pristine again -- and chunks come back for reasons that
    // have nothing to do with the player. Decor slots are positional and the
    // scatter is deterministic, so a slot means the same instance across a
    // rebuild, which makes this a re-point rather than a search.
    // -- A FELLED TREE IS KNOWN BY WHERE IT STOOD, NOT ONLY BY ITS SLOT ---------
    //
    // (user 2026-10-04: "a palm tree fell then created a copy and broke into
    // chunks ... this was highlighted before".) fellSlots_ names a tree by its
    // (chunk, slot), and a slot only means the same tree while the scatter
    // that numbers them comes out the same. It stopped doing so the moment the
    // GROUND under it changed: the live build re-reads a terrain tool's new
    // heights into a running game (platform/livereload.h), the beach the palms
    // stand on moved, the scatter re-numbered -- and on the re-mesh the felled
    // palm came back standing beside its own falling body, while the "felled"
    // flag hid whichever tree had taken its slot.
    //
    // So every felling also records the tree's middle, kind and model, and
    // reapplyDamage finds it AGAIN by those, moving the slot with it.
    //
    // A FUNCTION-LOCAL STATIC, NOT A MEMBER, so that adding it does not change
    // World's layout -- which is the one kind of edit live reload (live.bat)
    // cannot put into a running game. There is one World.
    struct FellMark {
        int slot;
        float x, z;   // the tree's middle (DecorAt::midX/midZ), metres
        int kind, index;
    };
    static std::multimap<long long, FellMark> &fellMarks() {
        static std::multimap<long long, FellMark> marks;
        return marks;
    }
    static constexpr float kFellMarkReachM = 0.35f;   // half a voxel of rounding, with room
    static bool fellMarkAt(const FellMark &m, int kind, int index, float midX, float midZ) {
        return kind == m.kind && index == m.index && std::fabs(midX - m.x) < kFellMarkReachM &&
               std::fabs(midZ - m.z) < kFellMarkReachM;
    }
    // Every "this tree is down" goes through here, so the mark is never missed.
    void markFelled(const Chunk &c, long long key, int slot) {
        fellSlots_.insert({key, slot});
        if (slot >= 0 && size_t(slot) < c.decorAt.size()) {
            const DecorAt &q = c.decorAt[size_t(slot)];
            fellMarks().insert({key, FellMark{slot, q.midX(), q.midZ(), int(q.kind), int(q.index)}});
        }
    }
    // Is this far-ring placement a tree that was felled? (Its middle is its
    // column.) EVERY mark, not just this key's: a far chunk is not promised to
    // share the near grid's keys, and there are only ever a handful of marks.
    bool felledAt(long long /*key*/, const Placement &p) const {
        for (const auto &kv : fellMarks())
            if (fellMarkAt(kv.second, p.kind, p.index, float(p.ci) * VOXEL_M, float(p.cj) * VOXEL_M)) return true;
        return false;
    }

    void reapplyDamage(Chunk &c, long long key);

    void clearDebris(Physics &ph) {
        for (int i = 0; i < kDebrisInstances; ++i)
            if (debris_[i].live) retireDebris(ph, i);
    }
    // ...AND EVERYTHING ON ITS WAY TO BEING LOOSE ([\]'s fresh start -- user 2026-10-21: "it needs to reset the world as
    // if the player first opened it. any chunks on the ground need to be cleaned up"): a shatter being made, the fells
    // and stumps queued, the parents held for retiring -- then every body, falling or lying, and every piece
    void clearLoose(Physics &ph) {
        cancelShatter(ph);
        pendingFells_.clear();   // (waits out a fell job still running)
        stumpQueue_.clear();
        retireLater_.clear();
        shatterRetire_ = -1;
        clearDebris(ph);
    }

    // ---------------------------------------------------------------------
    // TAKE A BITE OUT OF THE WORLD, at a point in world METRES.
    //
    // This is the whole edit path, and it is three steps: write the hole into
    // the edit layer, ask the mesher for the chunks it touched, and let the
    // ordinary streaming machinery carry the result home. There is no second
    // renderer and no device-side mutation anywhere in it -- a dig is the
    // same work the engine already does every time you walk into a new chunk,
    // triggered by a swing instead of by a footstep.
    //
    // The old chunk keeps drawing until the new one lands, which is what
    // makes this safe to do mid-frame: nothing is torn down here.
    // ---------------------------------------------------------------------
    // WHAT THE LAST BITE CUT LOOSE FROM THE STATIC GROUND, if anything.
    //
    // Returned rather than spawned here for the reason the spoil is: this
    // class has no Physics, and threading one in for a body it does not own
    // would put the simulation inside the world's geometry. The caller has
    // both and does the spawning -- see App, beside the spoil's own spawn.
    //
    // TAKE, not peek: the flag clears, so one freed piece becomes one body
    // however many times this is asked.
    bool takeHangers(const std::vector<uint8_t> **vol, int *n, Vec3 *at, float *yaw) {
        if (!hangHave_) return false;
        hangHave_ = false;
        *vol = &hangVol_;
        *n = hangN_;
        *at = hangAt_;
        *yaw = hangYaw_;
        return true;
    }
    // ...WHERE THEY ARE, for a bite the app took itself (dropModelHangers over a [B] house's voxels -- houseCarve):
    // the bite's middle in world metres, as carveStreamTree sets it
    void setHangAt(const Vec3 &at, float yaw) {
        if (hangHave_) hangAt_ = at, hangYaw_ = yaw;
    }
    // A STRUCTURE CUT OFF FROM THE GROUND (user 2026-10-30: "implement physics on the tower if the player decides to
    // knock it over ... it is subject as a rigid body, and then crumbles into chunks like the trees do"): `vox` (ids on
    // table `matBase`, x + z*sx + y*sx*sz) as ONE body standing where it stood -- its middle `mid`, unturned -- felled and
    // severed, so it falls, and on the trees' clock comes apart into their size of chunks (shatterFelled). -1: no slot
    // `away`: the way it goes OVER (a felled tree's: away from the axe), horizontal; zero -- it only drops
    int spawnSeveredBody(Physics &ph, std::vector<uint8_t> &&vox, int sx, int sy, int sz, const Vec3 &mid, uint32_t matBase,
                         uint8_t takesAs, double nowMs, const Vec3 &away = Vec3{0.0f, 0.0f, 0.0f});

    // -----------------------------------------------------------------------
    // TURN THE EARTH OVER -- v1'S HOE, WHOLE.
    //
    // (user 2026-09-14: "import the hoe from v1. import all of the hoes
    // mechanics. let it till dirt.")
    //
    // WHAT v1 DOES, and every line of it is here: a disc of columns round the
    // aim point; only SOIL turns, and SAND is explicitly not soil ("it is in
    // digOnlyTab because the SHOVEL moves it, which is a different question
    // from whether a hoe can make a seed bed out of a beach"); the surface
    // voxel comes away and the one under it becomes tilled earth, so the ground
    // drops by one and what you are left standing on is turned soil; the
    // strands on top go with it; a column already turned is not turned again
    // ("the hoe cannot dig itself deeper"); and after TILL_MS it all grows back
    // because nothing was ever planted in it.
    //
    // WHAT v2 GETS FOR FREE, and it is most of the fiddly half:
    //
    //   the strands   StrandColumns grows nothing on an edited column, so the
    //                 grass over a tilled square disappears without this
    //                 function touching a blade. v1 lifts them by hand into
    //                 `str` and lays them back down on the revert; here the
    //                 edit going away IS the grass coming back.
    //   the palette   mat::TILLED is a fixed id (see its note), so there is no
    //                 runtime mint and no full-table fallback that quietly
    //                 repaints iron ore.
    //   the height    the edit layer already overlays the height field for
    //                 every reader -- the walk, the swing, the probe, the
    //                 mesher -- so lowering a column is two voxel writes and
    //                 nothing has to be told.
    //
    // Returns the number of columns turned, 0 if none -- which is a swing at
    // rock, at sand, or at ground somebody has already been over.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // WHAT WAS STANDING ON THE GROUND THAT JUST CAME AWAY.
    //
    // (user 2026-09-14: "have flowers dissapear when the hoe destroys the grass
    // underneath it.")
    //
    // THE GRASS ALREADY WENT AND THE FLOWERS DID NOT, and the difference is
    // what each one IS. A blade is generated per column, so an edit on that
    // column stops it being generated -- StrandColumns' own rule, and the till
    // gets it free. A flower is a MODEL INSTANCE placed by the scatter, with a
    // transform of its own; nothing about editing the dirt under it reaches it,
    // so it went on standing in the air over turned soil.
    //
    // v1 does this by hand and says so: "the strands on top go with it -- grass
    // tufts, flowers, twigs and cones stand ON the surface voxel that just came
    // away and carry no support of their own."
    //
    // NOT fellSlots_, WHICH IS FOREVER. That set is for a tree you cut down and
    // it survives eviction on purpose. A till grows back in forty-five seconds
    // and the flowers have to come back with it, so the hiding is recorded on
    // the Till itself and undone by the revert.
    //
    // MUSHROOMS AND PINECONES TOO. Everything the scatter stands on the floor
    // is in the same position; a cap left hanging over a seed bed is the same
    // picture as a flower. Trees and rocks are NOT -- kinds 0 and 1 are things
    // with a footprint that a hoe has no business moving.
    // -----------------------------------------------------------------------
    // TAKE THE FRUIT YOU ARE LOOKING AT.
    //
    // (user 2026-09-17: "import the apple/oranges pick up mechanic. so they
    //  need to be a handheld now.")
    //
    // A RAY, WALKED, NOT A COLLIDER. A fruit is `walkThrough` on purpose -- it
    // hangs several metres up in a crown and a 40 cm collider there is a thing
    // to snag on -- so it is on no Solid list and `swingRay` cannot see it.
    // Giving 1,848 of them colliders to make one reachable would be paying for
    // the feature everywhere to use it in one place.
    //
    // So this samples along the aim and asks the decor directly. Cheap for the
    // same reason hideScatterOn is: decorAt is a flat array per chunk with the
    // kind in it, and only the handful of chunks the reach crosses are looked
    // at.
    //
    // NEAREST ALONG THE RAY WINS, not nearest to the eye -- two apples on one
    // branch should be taken front to back, which is what stepping outward and
    // stopping at the first hit gives for free.
    //
    // REMEMBERED OFF THE CHUNK. `adoptMany` rebuilds every decor instance from
    // the scatter with its mask back on, so a fruit that is only masked here
    // grows back on the next re-mesh -- which is the bug hideScatterOn's own
    // note says was reported three times. hiddenScatter_ is replayed by
    // reapplyDamage and is what makes a picked apple stay picked.
    //
    // Returns which fruit it was (the index into the fruit templates: 0 apple,
    // 1 orange) or -1 for nothing in reach.
    // -----------------------------------------------------------------------
    // THE LOWEST-HANGING FRUIT WITHIN A HORIZONTAL RADIUS, which is exactly
    // the phrase's literal meaning: the one a player could actually walk up to
    // and take. For --food-test, which otherwise picks an arbitrary fruit and
    // fails on the ones eight metres up a giant oak -- a true report about the
    // wrong fruit.
    bool lowestFruitNear(const Vec3 &p, float maxR, Vec3 *atOut) const;

    int takeFruitAlong(const Vec3 &eye, const Vec3 &dir, float reachM, Vec3 *atOut = nullptr,
                       float *missedByM = nullptr);

    void hideScatterOn(const Vec3 &p, float radiusM, std::vector<std::pair<long long, int>> *out);

    // -----------------------------------------------------------------------
    // THE MUSHROOM GIVES UNDER YOU (user 2026-09-30: "can you animate the red
    // mushroom when a person bounces on it").
    //
    // ON THE GRID, NOT SCALED -- everything is 10 cm voxels, and a squashed
    // instance would draw 8 cm ones. So a bounce plays FRAMES: the model
    // re-meshed with whole rows taken out of the middle of its stem (the cap
    // pressed down) or repeated (the cap thrown up past rest), and the
    // instance's structure is swapped through them -- pressed by the landing,
    // springing past rest as it throws you, and settling. Rows come out of
    // the STEM only, found as the low rows under a quarter of the cap's
    // widest row, so the cap keeps its shape and never meets the ground.
    //
    // A frame is meshed the first time a model needs it (one a tick, so the
    // first bounce on a new size is spread over frames, not one hitch) and
    // kept for the run: six models, a handful of frames each. A damaged
    // mushroom has its own structure and is left alone.
    // -----------------------------------------------------------------------
    struct BounceFrames {
        int stemH = 0, amp = 0;   // stem rows; frames span -amp .. +amp rows
        std::vector<Blas> blas;   // index off + amp; the rest frame is the template
        std::vector<uint32_t> tri;
        std::vector<size_t> tris;
        std::vector<char> tried;
    };
    struct Bouncing {
        long long chunk = 0;
        int slot = -1, model = 0, shown = 0;
        double t0 = 0.0;
    };
    std::unordered_map<int, BounceFrames> bounceFrames_;
    std::vector<Bouncing> bouncing_;
    static constexpr double kBounceAnimSec = 0.5;

    static double bounceNowSec() {
        return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    // The rows of the stem, and how far a bounce may press it.
    BounceFrames &bounceFramesFor(int model);

    // Mesh one frame: `off` rows out of (< 0) or into (> 0) the stem's middle.
    bool buildBounceFrame(int model, BounceFrames &bf, int off);

    // V2_MUSH_TEST: the nearest standing mushroom to `p`, bounced.
    bool bounceNearestMushroom(const Vec3 &p);

    // The player landed on this mushroom.
    void bounceMushroom(long long chunk, int slot) {
        auto it = chunks_.find(chunk);
        if (it == chunks_.end() || slot < 0) return;
        const Chunk &c = it->second;
        if (size_t(slot) >= c.decorAt.size() || size_t(slot) >= c.decorDesc.size()) return;
        if (c.decorAt[size_t(slot)].kind != 3 || !c.decorDesc[size_t(slot)].instanceMask) return;
        if (damaged_.count({chunk, slot})) return;   // its own structure -- leave it be
        const int model = int(c.decorAt[size_t(slot)].index);
        if (bounceFramesFor(model).amp <= 0) return;
        for (Bouncing &b : bouncing_)
            if (b.chunk == chunk && b.slot == slot) { b.t0 = bounceNowSec(); return; }   // again: from the top
        bouncing_.push_back(Bouncing{chunk, slot, model, 0, bounceNowSec()});
    }

    // Once a frame: each bouncing mushroom shown at its row offset now.
    void tickBounces();

    // HOW MANY OF THE FLOOR SCATTER IN THIS DISC ARE STILL DRAWN.
    //
    // For --hoe-test, and it exists because "the flowers are still not
    // dissapering" was reported TWICE -- the first fix compared the till centre
    // against the model's CORNER and missed most of them, and nothing in the
    // engine could have said so. Counting what is still masked on is the only
    // statement about this that is not somebody looking at a screen.
    int scatterShownNear(const Vec3 &p, float radiusM) const;

    // ...and put them back, which is the half a permanent set would not need.
    void showScatter(const std::vector<std::pair<long long, int>> &slots) {
        for (const auto &s : slots) {
            // OUT OF THE REPLAY SET FIRST, and unconditionally -- a chunk that
            // is not resident still has to come back with its flowers up.
            hiddenScatter_.erase(s);
            auto it = chunks_.find(s.first);
            if (it == chunks_.end()) continue;   // evicted; the scatter rebuilds it standing
            Chunk &c = it->second;
            if (s.second < 0 || size_t(s.second) >= c.decorDesc.size()) continue;
            // A FELLED SLOT STAYS FELLED. The two sets can name the same slot --
            // a flower under a tree that came down while the ground was turned
            // -- and the permanent one wins.
            if (fellSlots_.count({s.first, s.second})) continue;
            c.decorDesc[size_t(s.second)].instanceMask = kMaskWorld;
        }
        rebuildTlas();
    }

    size_t till(const Vec3 &p, float radiusM, double nowSec);

    // -----------------------------------------------------------------------
    // ...AND IT GROWS BACK OVER, since nothing was ever planted in it.
    //
    // v1's own reason, in its own words. Called every frame; the list is in
    // time order because nothing is ever inserted out of order, so this walks
    // from the front and stops at the first one that is not ready.
    //
    // A COLUMN SOMEBODY HAS SINCE DUG IS LEFT ALONE -- v1's "something was
    // built or dug here since". The test is that the two voxels still say what
    // the till left them saying; if they do not, the record is dropped without
    // touching anything, because putting the old dirt back would be undoing
    // somebody else's hole.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // SOMETHING HAS BEEN PLANTED IN THIS BED.
    //
    // Which is not a crop and not a voxel: it is the REVERT being cancelled.
    // Turned earth grows back over after kTillSec "since nothing was ever
    // planted in it", so planting is that clock stopping. See App::plantSeed.
    //
    //  FALSE STILL COUNTS AS A PLANTING and deliberately changes nothing:
    // a bed out of reach of water reverts on its own clock, which is what the
    // ask says it should. The return is how many columns were found either way,
    // so the caller can tell a planting from a click at the sky.
    //
    // MATCHED BY COLUMN, not by the click point: one till is eighty-one columns
    // and a seed goes in the BED, not in the voxel under the crosshair.
    // -----------------------------------------------------------------------
    size_t plantAt(const Vec3 &p, float radiusM, bool keep);

    // `seedsBack` collects the spots where a seed has to pop out of the ground
    // -- see Till::seeded. The caller owns the drop pool, so it does the
    // spilling; this only says where.
    void tillRevert(double nowSec, std::vector<Vec3> *seedsBack = nullptr);

    size_t tilledCount() const { return tilled_.size(); }

    // -----------------------------------------------------------------------
    // CUT THE BLADES HERE, AND ONLY THE BLADES.
    //
    // (user 2026-09-14: "when the player left clicks the wheat, the wheat
    // breaks, and the seeds and wheat drop.")
    //
    // WHY THIS IS NOT dig(). A bite is a sphere of whatever it encloses, and a
    // tuft of wheat stands ON ground you are not trying to move -- swinging at
    // waist-high straw and leaving a crater in the soil is not breaking the
    // wheat, it is digging a hole that happens to remove some. So this walks
    // the COLUMNS in reach and takes each one's blade band, which is the span
    // between the soil and the tip. Nothing below the surface is touched and
    // no spoil is produced: a blade is not a chunk of anything.
    //
    // THE EDIT IS THE WHOLE MECHANISM, and it is one the mesher already had.
    // "A COLUMN ANYBODY HAS EDITED GROWS NOTHING" is StrandColumns' own rule in
    // voxel/columns.h -- a blade is placed from a hash on the column rather
    // than stored anywhere, so the way to remove one is to mark the column, not
    // to find the voxel and erase it. Writing AIR over the band does both: it
    // marks the column AND leaves the probe agreeing with the screen (see
    // TerrainProbe::bladeCut).
    //
    // THE RADIUS IS IN METRES AND THE CALLER SETS IT FROM THE PLANT, not from
    // the tool. A fixed bite is what made one patch pay out over and over:
    // 0.5 m is smaller than a tuft, so there was always more of the same plant
    // left to swing at. See App::breakWheat, which measures the tuft and hands
    // its whole radius over -- after which a second swing finds nothing,
    // because there IS nothing, which is a better rule than any tally.
    //
    // Returns how many blade voxels were taken, which is zero when you swing at
    // a column with nothing growing on it -- the caller uses that to decide
    // whether anything actually broke.
    // -----------------------------------------------------------------------
    // -- ...AND WHAT WAS CUT COMES AWAY AS STALKS ------------------------
    //
    // (user 2026-09-20: "when hitting the wheat with the hoe, have it break
    //  into peices instead of just making it dissapear".)
    //
    // THE SPOIL IS dig()'s, VERBATIM -- an n-cube of the voxels actually
    // removed, in the layout spawnDebris expects, with the centre of the cut
    // beside it. A second convention for "here is what came out" is a second
    // thing to keep in step with the chip path, and the wheat wants exactly
    // what the chip already does with it.
    // -- ...AND A HARVEST TAKES THE CROP, NOT THE LAWN ------------------
    //
    // (user 2026-09-20: "now the wheat turns green and shakes".)
    //
    // THE GREEN WAS NOT THIS, AND THE MEASUREMENT IS WHY THIS NOTE SAYS SO.
    // The first reading was that a tuft's radius holds more short green grass
    // than wheat, so the sheaf came away mostly lawn -- plausible, and wrong:
    // --wheat-test puts 430 of 553 voxels in the stalks. Four fifths of it
    // was already wheat and it was green anyway. See bladeShadeFor for what
    // it actually was.
    //
    // THE FILTER STAYS, on its own merit rather than that one. A harvest
    // takes the CROP: leaving the lawn standing is what a cut wheat patch
    // looks like, and it keeps the body made of one plant -- which matters
    // for the SHAKE, the half of the report that was about geometry.
    // spawnPiece trims to the occupied box and stands the body at its CENTRE
    // OF MASS, so a few tall stalks in a carpet of short grass put the mass
    // near the bottom of a box 2.7 m tall and the collider reached into the
    // ground, where the solver spent every frame pushing it back out.
    //
    // `only` defaults to every blade, so the other caller is unchanged.
    size_t mow(const Vec3 &p, float radiusM, std::vector<uint8_t> *spoil = nullptr,
               int *spoilN = nullptr, Vec3 *spoilAt = nullptr,
               bool (*only)(uint8_t) = nullptr);

    size_t dig(const Vec3 &p, int radiusVox, std::vector<uint8_t> *spoil = nullptr,
               int *spoilN = nullptr, Vec3 *spoilAt = nullptr);

    // -----------------------------------------------------------------------
    // ...AND THE GROUND THE BITE CUT LOOSE COMES DOWN WITH IT.
    //
    // The old note here said the terrain could not be asked this, because a
    // height field has no bottom to flood from. It has one: everything below
    // the LOWEST hole in a column is contiguous stone all the way to bedrock,
    // because that is what a height field with a hole map over it means. So
    // those voxels are the seeds, the flood runs six ways through the stone
    // around the bite, and whatever it does not reach is standing on nothing.
    //
    // WHAT HAPPENS TO IT. It is taken out of the world and put into the SPOIL
    // -- the piece the blow already frees, which is a rigid body under gravity
    // a moment later. That is the honest answer to "subject to gravity" for a
    // voxel or two of dirt: it comes away with the pick rather than being left
    // in the air, and it is not worth a body of its own. MEASURED: a dig site
    // leaves 1.5 such voxels on average, and the worst of 300 left 26.
    //
    // BOUNDED, and it has to be: this runs on every blow. The box is
    // kHangBoxVox around the bite, which is wider than anything a 30 cm sphere
    // can cut loose.
    // -----------------------------------------------------------------------
    void dropTerrainHangers(int ci, int cj, int cy, int radiusVox, std::vector<uint8_t> *spoil,
                            int spoilN);

    // -----------------------------------------------------------------------
    // ...AND THE CHIPS THE BITE CUT LOOSE COME AWAY WITH IT.
    //
    // The sever fill is the answer for a piece big enough to be a body: 16
    // coarse cells, or 40% of the model. Below that the disconnected voxels
    // were simply left in the air. MEASURED with float_probe over 1,224 blows
    // on the real models, counting only what each blow itself disconnected:
    // SIX VOXELS PER BLOW left hanging, nearly all of it needles and leaf
    // clusters off the trees -- the rocks leave none worth naming.
    //
    // Same shape as dropTerrainHangers and for the same reason: a blow can only
    // cut loose what is near it, so the flood is a box around the bite rather
    // than the whole model. A boulder is three million voxels and flooding one
    // per swing would put the hitch straight back.
    //
    // ANCHORED IS THE BOX WALL. Anything solid on the surface of the box is
    // assumed to be held from outside, which is the safe direction: the failure
    // mode is a chip that stays a moment longer, not a rock that dissolves.
    // -----------------------------------------------------------------------
    void dropModelHangers(std::vector<uint8_t> &vol, int sx, int sy, int sz, int mx, int my,
                          int mz, std::vector<uint8_t> *spoil, int spoilN, int radiusVox);

    // ---------------------------------------------------------------------
    // BREAK ONE BOULDER, AND ONLY THAT ONE.
    //
    // A rock is not terrain. Twenty-five placements of the same model share a
    // single acceleration structure and differ only by a transform, which is
    // exactly what makes a forest of them affordable -- and exactly what makes
    // damaging one awkward: editing the template would chip every boulder in
    // the world in the same place.
    //
    // So the instance leaves the template on FIRST DAMAGE and not before. It
    // takes a private copy of the model's voxels, loses the bite out of that,
    // is re-meshed on its own, and gets its own structure. Everything nobody
    // has touched keeps sharing, and the cost is bounded by what the player has
    // actually broken rather than by the size of the world. This is what
    // ModelTemplate::volume was kept for.
    // ---------------------------------------------------------------------
    // -- THE FIRST BLOW'S ONE-TIME WORK, STARTED AT THE CLICK ---------------
    //
    // (user 2026-09-27: "the hitching seems to happen when hitting the big
    //  trees with the axe".) The first blow on a big model builds its solid
    // index and sever graph (once per MODEL) and copies its volume into a
    // private one (once per TREE): ~30 ms on the 72 m tulip poplar, on the
    // impact frame. The blow lands 250 ms after the button goes down, so the
    // swing asks for this when it starts and a worker does it in the wind-up.
    // One at a time; everything that reads the template's index joins it.
    void prepareCarve(const Solid &so);
    void joinPrep() {
        if (fell_.prepF_.valid()) fell_.prepF_.get();
    }

    // V2_HIT_TIMING: one line per blow on a model -- where the main thread's
    // time went (user 2026-09-27: "the hitching seems to happen when hitting
    // the big trees with the axe").
    static bool hitTiming() {
        static const bool on = std::getenv("V2_HIT_TIMING") != nullptr;
        return on;
    }
    static double msSince(std::chrono::steady_clock::time_point t) {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    }
    bool carveModel(const Solid &so, const Vec3 &eye, const Vec3 &dir, float reach,
                    int radiusVox, std::vector<uint8_t> *spoil = nullptr,
                    int *spoilN = nullptr, Vec3 *spoilAt = nullptr,
                    float *spoilYaw = nullptr);

    // -- THE STREAMED WOOD'S TREES, WORKED AS v1.6's DECOR TREES WERE (user 2026-10-11: "import the
    //    chunking mechanics from the axe, pick, etc. then bring back the tree tilting mechanic. then
    //    when the tree falls break it up into chunks to be absorbed by the player ... a clean port") --
    // TreeStream's trunks come to the swing as Solids owned by kStreamTreeOwner, decorSlot = the band
    // slot. On the first blow the tree's voxels are grown again (TreeStream::regenVoxels -- the same
    // seed, so the same tree), mapped through its model's colour ids (HeldModel::ids) and kept here
    // per tree; every blow is v1.6's carveModel over that copy, drawn as the tree's OWN model (a clone
    // of the kind's colours, its mesh replaced in place each blow) in the tree's slot. TreeStream keeps
    // the tree's model (and later its felling) across its region streaming out and back.
    static constexpr long long kStreamTreeOwner = -0x5EED00000000LL;
    struct StreamTreeHooks {
        std::function<int(int slot)> handleOf;     // the tree in this band slot (a handle made)
        std::function<int(int slot)> findHandle;   // ...or -1, making nothing
        std::function<int(int handle)> kindOf;
        std::function<int(int kind)> baseModel;    // the kind's flyer model
        std::function<bool(int kind, VoxModel *out)> regen;
        std::function<void(int handle, int model)> setModel;
        // A BITTEN PLANT KEEPS SWAYING (user 2026-10-19: "when I hit a bush, it immediatly freezes up and stops waving"):
        // a plant kind's sway kit (TreeStream::Kind::kitBase + pieces) as {model, ox, oh, oz} -- the base first, at
        // 0,0,0 -- so its carved copy can be cut on the same boxes (startStreamMesh); false for anything else
        std::function<bool(int kind, std::vector<std::array<int, 4>> *kit)> plantKit;
        // ...and the rule its base was cut on (TreeStream KitCut::rule: .vox axes -- x, y = the world's z, z = up)
        std::function<bool(int kind, float rule[4])> plantKitRule;
        // ...and that copy's own kit models (base first, -1 a piece carved to nothing) handed back as they land
        std::function<void(int handle, const std::vector<int> &models)> setKit;
        std::function<void(int handle)> felled;    // gone from the band and the walk
        // ...its BEEHIVE onto the falling body `bodySlot`, if it hung above the stump (TreeStream::toppleHive)
        std::function<void(int handle, int bodySlot, float stumpTopM, Physics &ph, double nowMs)> toppleHive;
        std::function<void(int handle, float topM)> setTrunkTop;   // its trunk collider, metres over its base
        // A WORKED BOULDER'S COLUMN TOPS (user 2026-10-13: "clean up the physics on the rocks"): after every cut, its
        // own voxels' tops (x + z * sx, voxels over its base; 0 an empty column) -- the walk and a body's ground read
        // them (TreeStream::rockTopVox / rockBaseVox), not the stone as it was grown. isRockKind says which to send.
        std::function<bool(int kind)> isRockKind;
        // a kind's species (pinegen's PgKind; -1 none) -- its wood's weight on physics.bat (pinegen::pgGreenDensity)
        std::function<int(int kind)> speciesOfKind;
        std::function<void(int handle, std::vector<int16_t> &&colTop)> setColTop;
        // the streamed trees' trunk Solids round a LOCAL point (TreeStream::trunksNear) -- set by the app
        std::function<void(const Vec3 &c, float reach, std::vector<Solid> *out)> solidsNear;
        // ...and the BUSHES AND MUSHROOMS round it (TreeStream::shrubsNear, toolOnly) -- every body's window holds them
        // too, voxel for voxel (user 2026-10-19: "the chunking system should be the same across the game")
        std::function<void(const Vec3 &c, float reach, std::vector<Solid> *out)> plantsNear;
    } streamTrees;
    // -- THE STREAMED TREES ARE IN EVERY BODY'S WINDOW (user 2026-10-11: "the chunk when taken out by the
    //    axe, it then falls through the tree. give the chunk a hitbox in relation to the tree. this should
    //    be a rule" / "when the tree tilts, it first clips through the bottom trunk") ---------------------
    // A window gathers World's colliders, and the streamed wood was never among them: a chip fell through
    // the tree it came off, a felled top swung through its own stump. Now both window builders take the
    // trees in the window too -- a worked tree as its OWN carved voxels (exact, so a chip born in its bite
    // is not inside it, and the top lands on its cut face and hinges on its edge), an untouched one as its
    // trunk column (v1.6's "what stops a falling log is another trunk"). Leaves hold nothing up.
    // plants: the bushes and mushrooms as well (a body's world); the swing's own world adds them itself
    void streamSolidsNear(const Vec3 &c, float reach, std::vector<Solid> *out, bool plants = true);
    // an UNTOUCHED small streamed solid (a boulder, a bush, a mushroom) given its kind's pristine voxels, kept once a kind
    void pristineStreamSolid(Solid &so);
    void appendStreamTreeBoxes(const Solid &sl, const Vec3 &lo, const Vec3 &hi);
    // THE NEIGHBOURS' WHOLE SHAPE FOR A FALLING TREE (V2_RAW_PHYSICS, physics.bat -- user 2026-11-28: "make sure the felled
    // trees hit other trees and break when hitting other object. they are currently clipping through eachother"): an
    // untouched streamed tree in a raw felled tree's window gives its trunk only up to Trunk::top -- about half its height --
    // and no crown, so a falling crown went through it. For that window (winCrownBody_ >= 0, the falling body) its whole
    // model goes in as kCrownCellVox-voxel cells (each in at kStaticFillFrac of its voxels), the kind's boxes made once
    // (crownBoxes_), into winCrown_ -- put on the window last, with the crown's soft contact (Physics::addStaticBoxes
    // softFrom). A box the falling tree is already inside is left out (born overlapping, it would kick it)
    void appendCrownBoxes(const Solid &sl, const Vec3 &lo, const Vec3 &hi);
    static constexpr int kCrownCellVox = 5;   // (0.5 m)
    int winCrownBody_ = -1;
    std::vector<VoxBox> winCrown_;
    std::vector<VoxBox> winTreeTrunk_;   // (...its trunk's core: rigid, word1 3 -- v2BranchPair)
    std::unordered_map<int, std::vector<VoxBox>> crownBoxes_;
    std::unordered_map<int, ModelTemplate> streamTemplates_;   // by kind: the pristine model (fellStreamTree)
    // by kind: an UNTOUCHED boulder's own voxels, for the bodies' windows (decorateStreamSolid) -- the drawn
    // model's ids, as StreamHurt::a. Node-based, so a Solid's vol pointer into it stays good.
    std::unordered_map<int, VoxAsset> streamRockPristine_;
    // ...AND A TREE'S, for the SWING's world only (decorateSwingTree): by kind (kSnowKindBit included)
    std::unordered_map<int, VoxAsset> streamTreePristine_;
    const ModelTemplate *streamTemplateFor(int kind);
    bool fellStreamTree(Physics &ph, const Solid &so, const Vec3 &swingDir, double nowMs);
    // THE FELL IN TWO HALVES (2026-10-12, user: "the tree is still hitching right when it starts to tilt and
    // fall"): fellStreamTree decides on the blow and hands the split, the fall's mesh and its collider to a
    // worker (computeStreamFell, from copies); updateDebris finishes it when it is ready (pumpPendingFells
    // -> finishStreamFell: the structure, the body, the stump, the window). The tree stands a frame or two
    // longer; the axe leaves it alone meanwhile (fellPending).
    struct StreamFellIn {
        std::vector<uint8_t> vol, seen;   // the tree's voxels; the dense sever map (a cut-through fell)
        std::vector<uint32_t> six;        // the template's solid index (hasSix)
        bool hasSix = false;
        int sx = 0, sy = 0, sz = 0, sevCell = 1, hingeCut = -1;
        std::array<uint8_t, 256> foliage{};   // palette.isFoliage, copied
    };
    struct StreamFellJob {
        std::vector<uint8_t> fallVol, stumpVol;
        std::vector<uint32_t> fallIx;
        int woodLo = INT_MAX, woodHi = INT_MIN, stumpTop = -1;
        long fallN = 0, stayN = 0;
        VoxMesh fallMesh;
        bool topples = false, ok = false;
        float toppleRatio = 0.0f;
        std::vector<VoxBox> boxes;
        int crownFrom = -1;   // (V2_JOLT_TREES_FRESH: boxes from here on are the CROWN -- kCrownDensity, not timber)
        long trunkVox = 0;
        long crownVox = 0;   // (...and the crown's: limbs, twigs, needles -- its own weight, physics.bat)    // (...and how many of its voxels are the trunk's -- the body's mass is weighed off them)
        double splitMs = 0.0, meshMs = 0.0, boxMs = 0.0;
    };
    struct PendingFell {
        int handle = -1;
        Solid so;
        Vec3 swingDir{0.0f, 0.0f, 0.0f};
        double nowMs = 0.0, testMs = 0.0;
        bool hinged = false;
        int wholeCap = 0;
        bool stump = false;   // the STUMP coming away after its tree broke (fellStreamStump): all of it, broken at once
        std::future<StreamFellJob> job;
        std::chrono::steady_clock::time_point queued = std::chrono::steady_clock::now();   // (V2_FELL_WHY: the wait)
    };
    std::vector<PendingFell> pendingFells_;
    static StreamFellJob computeStreamFell(StreamFellIn in);
    bool finishStreamFell(Physics &ph, PendingFell &p, StreamFellJob &j);
    // THE STUMP COMES AWAY TOO (user 2026-10-12: "the trunk wood of the tree doesnt break apart like it did in v1.6.
    // it stays put after the tree is felled"): v1.6's pumpStumps for a streamed tree -- once the felled half has
    // broken into chunks, what is left standing goes through the same fell worker with nothing standing, and breaks
    // at once (Debris::breakNow). True when it is done with (started, or nothing to do); false to be asked again.
    bool fellStreamStump(Physics &ph, int handle, double nowMs, int chunkVoxHint);
    void pumpPendingFells(Physics &ph);
    bool fellPending(int handle) const;
    bool anyPendingFell() const { return !pendingFells_.empty(); }   // (--fell-test: wait for the worker before the clock runs)
    struct StreamHurt {
        VoxAsset a;          // the tree's own voxels: WORLD layout, palette ids (the drawn model's)
        int model = -1;      // its own flyer model (cloneFlyerMesh), -1 until the first blow lands
        int base = -1, kind = -1;
        // ITS MESH IS MADE OFF THE FRAME (v1.6's Remesher, user 2026-09-27: "the hitching seems to happen
        // when hitting the big trees with the axe") -- ~19 ms for a 26 m pine's 3.4 M-voxel box. The
        // collider is the volume and changes on the blow; the drawing follows a frame or two later.
        std::future<VoxMesh> meshF;
        // ...AND A PLANT'S SWAY KIT, CUT FROM IT ON THE SAME WORKER (streamTrees.plantKit): the kind's boxes, the meshes
        // of the carved voxels in each (base first), and the models they are drawn with
        // ONLY WHAT A BITE CHANGED IS MESHED AGAIN (trees too, user 2026-10-19: "fix the trees too"): each kit part is
        // compared with the voxels it had at the last kit (kitPrev -- the kind's pristine ones first), and an untouched
        // one keeps the kind's own model (kitOwn false) or its last mesh -- an axe on a trunk remeshes the base alone
        bool kitAsked = false;
        std::vector<std::array<int, 4>> kitSrc;
        struct KitMesh {
            bool changed = false;
            VoxMesh mesh;
        };
        std::future<std::vector<KitMesh>> kitF;
        std::vector<int> kitModel;
        std::vector<char> kitOwn;   // kitModel[i] is ours (cloneFlyerMesh), not the kind's
        VoxAsset kitPrev;
        float kitRule[4] = {0.0f, 0.0f, -1.0f, -1.0f};   // the base's rule (plantKitRule); zc < 0: none -- boxes alone
        bool remeshAgain = false;   // edited while a mesh was on the worker: one more when it lands
        bool goneAfter = false;     // the stump meshed to nothing: the tree leaves when it lands
        // ...AND, ONCE FELLED, WHERE ITS STUMP STANDS -- the tilt reads it (buildTiltStump)
        Solid stumpSo;
        int stumpTop = -1;          // the stump's highest row, model voxels
    };
    void startStreamMesh(int handle, StreamHurt &d);
    void pumpStreamMeshes();        // the landed meshes into their trees (top of updateDebris)
    std::unordered_map<int, StreamHurt> streamHurt_;   // by TreeStream handle
    std::unordered_map<int, std::vector<uint32_t>> streamRemoved_;   // streamHurtRemoved's answers, by handle
    std::unordered_set<int> streamRemovedStale_;                     // ...and the handles changed since
    std::future<void> streamPrepF_;                    // the wind-up's regrow (prepareCarve)
    int streamPrepHandle_ = -1;
    StreamHurt streamPrep_;
    StreamHurt *streamHurtFor(int handle);             // made on the first ask (joins the wind-up)
    bool buildStreamHurt(int handle, StreamHurt *out); // the regrow itself (any thread)
    bool carveStreamTree(const Solid &so, const Vec3 &eye, const Vec3 &dir, float reach, int radiusVox,
                         std::vector<uint8_t> *spoil, int *spoilN, Vec3 *spoilAt, float *spoilYaw);
    // /rockcut's SAW (a test): every voxel of a streamed tree's or boulder's rows [y0, y1] taken out, the model
    // re-meshed and the windows over it thawed -- what a run of blows across it would leave. Voxels removed.
    int sawStreamSolid(const Solid &so, int y0, int y1, int radiusVox = -1);   // (radiusVox >= 0: only that near the middle -- a trunk cut)
    // the swing marches a worked tree's carved voxels, not its trunk's cylinder (walkWorld calls it)
    void decorateStreamSolid(Solid &so);
    // THE SWING'S TREE: an untouched streamed tree as its OWN voxels (its kind's, kept once), so a blow, an arrow or a round
    // lands on a leaf or a bough and not only on the trunk column -- for wideWalkWorld; the walk and the windows keep the
    // column (user 2026-10-13: "this tree for example could not be hit with the fist")
    void decorateSwingTree(Solid &so);
    uint32_t streamTreeMatBase(const Solid &so) const;
    // A FLYER MODEL'S MESH, REPLACED IN PLACE: a clone wears its base's colour table (matBase, no
    // private entries of its own -- the base lays them); a replaced mesh's triangles and structure
    // are handed back kFlyerReleaseFrames later, as releaseFlyerModel's are
    int cloneFlyerMesh(int base, const VoxMesh &mesh, int sx, int sy, int sz);
    // ...AND ONE THAT IS COMPACTED (2026-11-20, "my game says 20 fps": the bridges' and houses' tiles as clones kept their
    // UNCOMPACTED structures -- ~2.5 GB more on North Cascades, over budget, frame generation off). A mesh made elsewhere
    // (on a worker, with `base`'s colour table) put in as a model of its own whose structure is built the way
    // addFlyerModel's is: recorded in a flyer batch and compacted by its drain (or built and compacted now, outside one)
    int addFlyerMesh(int base, const VoxMesh &mesh, int sx, int sy, int sz);
    // -- THE VR HEADSET'S SURFACES (vr.bat, ui/vrheadset.h; user 2026-11-05) -----------------------------------------
    // What one authored palette entry of a flyer model became (addFlyerModel's idOfEntry, kept in HeldModel::ids) --
    // the material byte a mesh cloned off that model writes -- and a gloss for it: the model's OWN private entry when
    // the wood had no room for the colour, else the shared one (an exact colour only that model mints). Call
    // uploadMaterials after. Methods only -- no member added, so nothing in the class moves.
    uint8_t flyerEntryId(int model, int entry) const {
        if (model < 0 || model >= int(flyers_.size()) || entry <= 0) return 0;
        const std::vector<uint8_t> &ids = flyers_[size_t(model)].ids;
        return size_t(entry) < ids.size() ? ids[size_t(entry)] : uint8_t(0);
    }
    bool flyerOwnsEntry(int model, uint8_t id) const {
        if (model < 0 || model >= int(flyers_.size())) return false;
        for (const auto &p : flyers_[size_t(model)].priv)
            if (p.first == id) return true;
        return false;
    }
    void setFlyerLook(int model, uint8_t id, float rough, float spec) {
        if (model < 0 || model >= int(flyers_.size()) || id == 0) return;
        for (auto &p : flyers_[size_t(model)].priv)
            if (p.first == id) {
                p.second.roughness = rough;
                p.second.specular = spec;
                return;
            }
        palette.setGlass(id, 1.0f, rough, spec, 1.0f);
    }
    // A CLONE'S BUILD BORROWS A LooseRing SLOT (recordLooseBuild) and the ring never waits: past kLooseRing builds in one
    // device frame a slot is reused -- its buffers rewritten or regrown -- under a build not yet run, and the device is
    // removed ("INVALID CALL", 2026-10-28: the caves' tiles and plants cloned a few hundred a frame). Callers keep to
    // kLooseBuildsPerFrame a frame; at LOAD time only, loadSyncPoint lets them go on (everything recorded run, waited for)
    static constexpr int kLooseBuildsPerFrame = 24;
    // ...COUNTED HERE, FOR EVERY CALLER TOGETHER (2026-11-20: the snow's clones and the bridges' tiles each kept to 24 on
    // their own -- 48 in one device frame would lap the 64-slot ring): what is left of this device frame's share
    int looseBuildsLeft() const { return looseEpoch_ == epoch_ ? std::max(0, kLooseBuildsPerFrame - looseUsed_) : kLooseBuildsPerFrame; }
    void loadSyncPoint() { syncPoint(); }
    void replaceFlyerMesh(int model, const VoxMesh &mesh);
    struct RetiredMesh {
        uint64_t frame = 0;
        uint32_t tri = TriPool::kInvalid;
        size_t triCount = 0;
        Blas blas;
    };
    std::vector<RetiredMesh> flyerMeshRetire_;

    size_t instanceCount() const { return instanceDescs_.size(); }
    // Where the first fruit of the run landed, or a zero vector if the
    // orchard pass placed none. Read once, by the load report.
    Vec3 firstFruit() const { return fruitSeen_.empty() ? Vec3(0, 0, 0) : fruitSeen_[0]; }
    // What the last level hanger sweep freed, for --fire-test. -1 means no
    // body: voxels removed with no slot is exactly the failure the RULE over
    // kMinBodyVoxels exists to make loud.
    // -----------------------------------------------------------------------
    // WHAT IN THIS MAP IS ALREADY STANDING ON NOTHING.
    //
    // (user 2026-09-17: "audit for floating voxels and make them subject to
    //  physics.")
    //
    // ONE FLOOD FROM THE FOUNDATION, and everything it does not reach is
    // floating by definition. The voxeliser lays solid ground under the whole
    // footprint, so y == 0 is a complete and exact seed -- there is no
    // sampling and no tolerance in this answer.
    //
    // A DIAGNOSTIC, NOT A SWEEP, and deliberately so. dropLevelHangers deals
    // with what the PLAYER cuts loose, which is the case that was reported.
    // What this finds is different in kind: geometry the .fbx was authored
    // with that never touched the ground in the first place -- a sign on a
    // bracket, an awning, a wire. Turning all of that into rigid bodies at
    // load would rain the map's own props on the floor the moment [O] is
    // pressed, which is not what anybody means by nothing floats.
    //
    // So this REPORTS, and a person decides. --float-audit.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // THE MAP DID NOT REACH ITS OWN GROUND.
    //
    // (user 2026-09-17: "nothing in the world should be floating ... audit for
    //  floating voxels and make them subject to physics.")
    //
    // AND THE AUDIT FOUND SOMETHING PHYSICS MUST NOT BE THE ANSWER TO.
    // --float-audit reported 1,108,956 voxels -- 13.04% of the map -- in 610
    // pieces that no flood from the foundation can reach, the largest of them
    // 182,155 voxels and 18.4 m tall. That is a BUILDING. Turning it into a
    // rigid body because it is unsupported would not stop it floating, it
    // would drop the map.
    //
    // THE ONE NUMBER THAT SAID WHOSE FAULT IT WAS: that building sits at row
    // 14 with solid TWO ROWS beneath it. Twenty centimetres. It is not
    // suspended in the air, it is standing just short of the floor -- the .fbx
    // models the houses sitting on a lawn slab that is half a voxel thick, the
    // foundation is laid to the MEASURED lawn row, and between the two there
    // is a gap nothing fills. Every house in the map is hovering.
    //
    // SO THE FIX IS TO CLOSE THE GAP, NOT TO SIMULATE IT. Walk each column up
    // from the foundation, and where the next solid above it is within
    // kLevelSeatVox, fill the air between with what is already underneath. The
    // geometry added is under the buildings and is never seen; what changes is
    // that they are attached to the world, which is what nothing floats means
    // for a static map.
    //
    // BOUNDED, AND THAT IS WHAT KEEPS IT HONEST. Four rows is 40 cm -- enough
    // for a slab that was rounded away, not enough to grow a pillar under a
    // sign hanging two metres up. Anything still floating after this is
    // floating on purpose, and --float-audit will say so.
    // -----------------------------------------------------------------------
    void seatLevelOnItsFoundation();

    // -----------------------------------------------------------------------
    // WHAT THE MAP HELD UP BEFORE ANYBODY SHOT AT IT.
    //
    // (user 2026-09-17: "its breaking things vertically, it should only leave
    //  the initial shot mark ... things are glitching when they become rigid
    //  bodies.")
    //
    // dropLevelHangers asks CAN THIS REACH THE GROUND, and on its own that is
    // the wrong question for a map that was never fully grounded to begin
    // with. --float-audit measures 489 pieces and 4.74% of the voxels that no
    // flood from the foundation reaches even before a round is fired -- roofs
    // and upper storeys with real gaps in the source model. Shoot anywhere
    // near one of those and the sweep correctly observes that it cannot reach
    // the ground, and cuts the whole thing loose. THAT is the vertical
    // breaking: a post or a panel that was always floating, turned into a
    // rigid body by a shot that happened to pass it.
    //
    // SO THE QUESTION BECOMES: DID THIS SHOT DISCONNECT IT. This is the
    // before picture -- every voxel the foundation held up at load -- and a
    // component is severed only if it USED to be in here. Something that was
    // already floating stays exactly where the map author left it.
    //
    // A BIT PER CELL. 136 M cells is 17 MB resident, which is the price of the
    // sweep being able to tell a thing it broke from a thing it found broken.
    // -----------------------------------------------------------------------
    void markLevelGrounded();

    struct FloatAudit {
        long long solid = 0;     // solid voxels in the map
        long long grounded = 0;  // ...reachable from the foundation
        long long floating = 0;  // ...not
        int pieces = 0;          // how many separate floating components
        int largest = 0;         // voxels in the biggest one
        int tallest = 0;         // and how many voxels tall it stands
        // -- AND THE ONE NUMBER THAT SAYS WHOSE FAULT IT IS ---------------
        //
        // How far the biggest floating piece's underside is above the nearest
        // solid beneath it. ONE means it is resting on something and the flood
        // simply could not step across -- a gap the voxeliser left, and a data
        // problem. A large number means it is genuinely suspended in air.
        // Without this the audit cannot tell a broken map from a broken test.
        int largestBaseY = 0;    // the lowest row the biggest piece occupies
        int largestGapY = -1;    // ...and the drop from it to the next solid
    };

    // -----------------------------------------------------------------------
    // WHERE THE FREE-STANDING POSTS ARE -- the light poles, the signs, the
    // fence uprights. Used by --pole-test, which is the acceptance test for
    // "break a light pole and it falls".
    //
    // A POST IS A RUN THAT STANDS CLEAR. It starts above the column's own
    // ground run, it is at least minH tall, and the 9x9 of map around its
    // middle is nearly all air -- which is what separates a lamp post from a
    // wall, and is measured rather than assumed because a wall column passes
    // every other description of a post.
    //
    // Returns the world position of each post's FOOT.
    void findLevelPosts(int minH, std::vector<Vec3> *out) const;

    // -----------------------------------------------------------------------
    // IS ANYTHING DIRECTLY ABOVE THIS POINT NOW STANDING ON AIR?
    //
    // The verdict --pole-test needs, and the only one that cannot be gamed.
    // "Did the sweep drop something" is the wrong question: most columns in
    // this map are walls, a cut does not sever them, and dropping nothing is
    // the RIGHT answer there. The question that matches the rule is whether the
    // cut left anything hanging -- so this floods the piece above the cut and
    // reports its size if it cannot reach the foundation, and 0 if it can.
    //
    // If the sweep did its job the piece is already gone from the grid and this
    // finds nothing, which is also 0. Both good outcomes answer 0; only a piece
    // still present AND disconnected answers non-zero.
    //
    // Bounded by maxVox, and a flood that exhausts it is reported as 0 -- that
    // is a piece of building, not a hanger, and the caps in dropLevelHangers
    // make the same call for the same reason.
    int levelHangingAbove(const Vec3 &at, int maxVox) const;

    FloatAudit auditLevelFloaters() const;

    int lastHangVox() const { return lastHangVox_; }
    int lastHangSlot() const { return lastHangSlot_; }
    void clearHangReport() {
        lastHangVox_ = 0;
        lastHangWorst_ = 0;
        lastHangPieces_ = 0;
        lastHangDim_[0] = lastHangDim_[1] = lastHangDim_[2] = 0;
        lastHangSlot_ = -1;
    }
    int lastHangWorst() const { return lastHangWorst_; }
    int lastHangPieces() const { return lastHangPieces_; }
    // THE SHAPE OF THE BIGGEST ONE, because a voxel count cannot tell a chip
    // from a rip. "its breaking things vertically" is a statement about
    // DIMENSIONS -- 2 x 2 x 25 is the report, 5 x 4 x 5 is a chip -- and the
    // report had no way to say which had happened.
    void lastHangDims(int *w, int *h, int *d) const {
        if (w) *w = lastHangDim_[0];
        if (h) *h = lastHangDim_[1];
        if (d) *d = lastHangDim_[2];
    }

    size_t decorCount(int kind) const {
        size_t n = 0;
        for (const auto &kv : chunks_) n += size_t(kv.second.decorKind[kind]);
        return n;
    }
    size_t residentTris() const { return residentTris_; }
    size_t farChunkCount() const { return 0; }   // no far ring since the terrain went
    // THE BUILD POOLS' MISSES -- a miss is a committed-resource create on the
    // frame, the "acquire" spikes in --hitch. For --stats.
    void poolMisses(size_t *hits, size_t *misses, double *allocMs, double *mb) const {
        const TransientPool *ps[4] = {&vertPool_, &idxPool_, &scratchPool_, &rawPool_};
        *hits = *misses = 0;
        *allocMs = *mb = 0.0;
        for (const TransientPool *q : ps)
            *hits += q->hits_, *misses += q->misses_, *allocMs += q->allocMs_, *mb += double(q->bytes()) / 1048576.0;
    }
    // ...and per pool, for --stats.
    void poolBreakdown() const {
        const TransientPool *ps[4] = {&vertPool_, &idxPool_, &scratchPool_, &rawPool_};
        const char *nm[4] = {"verts", "idx", "scratch", "raw"};
        for (int i = 0; i < 4; ++i)
            std::printf("  bpool     %-8s %6zu hits %6zu misses %8.1f ms  %6.0f MB in %zu\n", nm[i], ps[i]->hits_,
                        ps[i]->misses_, ps[i]->allocMs_, double(ps[i]->bytes()) / 1048576.0, ps[i]->count());
    }
    // Snow-dressed trees are worth growing only where the peaks carry snow.
    bool treeSnowWanted() const { return terrain.peakSnow && terrain.usingDem(); }
    size_t farTris() const { return farTris_; }

    // -----------------------------------------------------------------------
    // HOW MANY CHUNKS THE RING HAS ASKED FOR AND NOT YET GOT.
    //
    // wanted_ is the disc rering() last drew and chunks_ is what is actually
    // resident, so the difference is exactly "the world is still coming in".
    // chunkAt() answers the same question for ONE column, which is all the
    // spawn check needs; the door out of the pause room needs the whole ring,
    // because the player is about to be put down in the middle of it and look
    // around.
    // -----------------------------------------------------------------------
    size_t missingChunks() const {
        size_t n = 0;
        for (long long k : wanted_)
            if (chunks_.find(k) == chunks_.end()) ++n;
        return n;
    }

    // Where the deck sits in the world. Far from the wood so nothing streams
    // into view behind it, and at a round height so a model's own numbers are
    // easy to read off it.
    static Vec3 stageOrigin() { return Vec3(kStageAtX, kStageAtY, kStageAtZ); }
    static Vec3 stageCentre() {
        return Vec3(kStageAtX + float(kStageVox) * VOXEL_M * 0.5f, kStageAtY + VOXEL_M,
                    kStageAtZ + float(kStageVox) * VOXEL_M * 0.5f);
    }

    // -- THE DECK, FOR THE PLAYER TO STAND ON -------------------------------
    //
    // The same numbers the room needs, for the same reason and after the same
    // fault: the walk collider reads the TERRAIN, and what the terrain says is
    // under you here is six hundred and forty metres of nothing. See
    // App::clampToStage -- and the pause room had the same six planes until it
    // stopped being a place you travelled to.
    //
    // THE TOP OF THE DECK, NOT ITS ORIGIN. It is one voxel thick and placed at
    // kStageAtY, so the surface is one voxel up -- which is the same height
    // stageCentre() reports, because the subject is standing on it too.
    static float stageFloorY() { return kStageAtY + VOXEL_M; }
    static float stageMinX() { return kStageAtX; }
    static float stageMaxX() { return kStageAtX + float(kStageVox) * VOXEL_M; }
    static float stageMinZ() { return kStageAtZ; }
    static float stageMaxZ() { return kStageAtZ + float(kStageVox) * VOXEL_M; }
    // the player's own room (test.bat's ESC -- buildStage, gHomeRoom): its ceiling's underside, and how far in from the
    // stage's edges its walls' inner faces stand
    static float homeCeilingY() { return kStageAtY + float(kHomeRoomVoxH - 1) * VOXEL_M; }
    static float homeWallIn() { return VOXEL_M; }

    // WHERE A BUTTON IS is the app's to say now -- see App::panelButtonAt. What
    // stays here is what a button IS: how big it is, what it is called, what
    // colour it wears and how far it travels when it is pressed.
    static float buttonRadiusM() { return float(kBtnR) * VOXEL_M; }
    // ...and how far apart the three of them stand. It was the room's own
    // kBtnX spacing, kept as a metre so a panel in the open world does not have
    // to know about a wall's voxel lattice.
    // 0.975 since 2026-10-07 (user: "bring them inwards by 25%") -- was 1.30.
    static constexpr float kBtnSpacingM = 0.975f;
    // -- HOW FAR UNDER THE GREEN ONE THE FOURTH SITS ----------------------
    //
    // NOT kBtnSpacingM. Dropping it a full 1.30 m put the sphere down in the
    // grass -- the row hangs about chest high, and a metre and a third below
    // that is the foliage, where a 50 cm ball is half buried and reads as
    // scenery rather than as a control.
    //
    // 1.05 IS THE FLOOR, NOT A TASTE. The word hangs kBtnLabelRiseM (0.52 m)
    // over its own button, so the label of the fourth rises to 0.53 m under
    // the panel line while the green ball's underside is 0.25 m under it --
    // any less drop and the settings label is written across the button it
    // hangs from. That leaves 28 cm of clear air, which is the whole budget.
    static constexpr float kBtnDropM = 1.05f;
    // How far DOWN a press pushes a tool. More than App::kBtnHoverM, so a full
    // press ends below where the tool rests rather than merely un-hovering.
    static constexpr float kBtnTravelM = 0.12f;

    // -- WHAT EACH BUTTON IS CALLED, AND WHERE THE WORD HANGS ---------------
    //
    // The label is a plane of light standing in the air in front of the wall --
    // see V2Holo in Shared.slang -- and everything about where it is comes from
    // the button it names, for the reason buttonAt exists at all: two
    // descriptions of one object drift.
    //
    // A COLOUR IS A BUTTON'S PROPERTY, NOT A MODEL'S. kBtnRgb used to be a local
    // table inside loadRoomButtons, which was fine while the only thing that
    // wanted it was the palette it tinted the model with. The word over the
    // button wants the same red, so it moved out here rather than being typed a
    // second time -- a green "quit" is the exact bug this prevents.
    // -- ...AND A FOURTH, IN GREY (user 2026-09-21: "add a setting sphere in
    //    the in-game menu ... make this sphere grey").
    //
    //    NEUTRAL ON PURPOSE. The other three are a traffic light -- red ends
    //    the session, green returns to it, purple leaves for somewhere else --
    //    and a fourth saturated colour would join a scheme it has no business
    //    in. Settings does not act on the world; grey says so.
    // -- ...AND THE GLOBE'S SKY BLUE AND THE BOOK'S PARCHMENT (user 2026-11-01) --
    static constexpr uint8_t kBtnRgb[kButtonSlots][3] = {
        {214, 58, 58}, {64, 196, 92}, {122, 96, 232}, {150, 156, 166}, {72, 150, 236}, {222, 176, 104}};

    static const char *buttonLabel(int b) {
        static const char *kWords[kButtonSlots] = {"quit", "back", "discord", "settings", "internet", "credits"};
        return kWords[b];
    }

    // ONE GLYPH PIXEL, 2.1 cm (user 2026-09-13: a quarter smaller than the 2.8
    // it landed at). The CEILING on it is geometry rather than taste and is
    // worth writing down, because it is the number a future change will walk
    // into: "discord" is seven glyphs at six cells of advance, so 41 cells wide,
    // and "back" beside it is 23 -- half of each is 32 cells of the gap between
    // their two buttons. At the ten-voxel spacing those buttons started on that
    // capped the cell at 3.1 cm; at thirteen it is 4.0 cm. 2.1 leaves 63 cm of
    // clear wall between the two words.
    // -- 1.6 cm NOW, THE SETTINGS' OWN (user 2026-10-07: "shrink the main menu words
    //    to 16 mm") -- the sliders' and the keybind list's cell, so all the menu's
    //    text is one size.
    static constexpr float kBtnLabelCellM = 0.016f;
    // How far above the button's CENTRE the middle of the word sits. The model
    // is five voxels tall, so its top is 25 cm up; this leaves about a hand's
    // width of dark wall between the two, which is what makes the label read as
    // belonging to the button rather than sitting on it.
    static constexpr float kBtnLabelRiseM = 0.52f;
    // WHERE THE WORD HANGS is the app's too, for the reason the button's own
    // place is: both come off the panel's pose, and deriving one of them here
    // and one of them there is the drift this note has warned about twice.
    // App::panelLabelMid is the reader of kBtnLabelRiseM.
    // WHICH WAY THE WORD FACES is the panel's to say -- App::setRoomLabel reads
    // panelRight_ and panelUp_. It used to be these two constants, and it could
    // be, while the wall the words hung on never moved.

    // -----------------------------------------------------------------------
    // WHERE THE THREE BUTTONS ARE THIS FRAME.
    //
    // A hovered tool rises and a pressed one is pushed DOWN by kBtnTravelM --
    // translations only, no squash, no rotation; App::publishPanel works both
    // out and hands the result in.
    //
    // CALLED EVERY FRAME, room or not. The band is a fixed set of slots and a
    // slot nobody writes keeps whatever was in it, so "switched off" has to be
    // published too -- this is the same rule the butterflies' empty slots obey.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // THE THREE BUTTONS, WHEREVER THE CALLER PUT THEM.
    //
    // They used to be nailed to a wall four kilometres up -- buttonAt() read
    // the room's own corner and this wrote the instance straight out of it.
    // There is no room any more (user 2026-09-14: "remove the esc room from the
    // sky. instead put the 3 balls in front of the player IN GAME"), so the
    // panel is a POSE the app hands in: three centres and the basis they stand
    // on, worked out from where the player was looking when they pressed the
    // key.
    //
    // `into` is the direction a pressed button travels, which is away from the
    // player -- the press is 2 cm of real movement along it, not a scale or a
    // flash, and it has to follow the panel or a button pressed from the south
    // would sink sideways.
    // -----------------------------------------------------------------------
    // THE CALLER HANDS IN WHERE EACH ONE IS THIS FRAME, hover and press
    // already in it -- App::publishPanel owns both motions now (user
    // 2026-09-26: "when the player hovers over the object, have it hover,
    // then when the user left clicks to select, it presses down"), so this is
    // placement and nothing else.
    // ...EACH TURNING SLOWLY ABOUT THE PANEL'S UP (user 2026-11-01: "have all the icons on the middle esc menu, turns
    // slowly"): `spin` radians, about its own centre -- the inventory items' kCraftSpinRad turn, the caller's clock
    void publishButtons(bool show, const Vec3 *centre, const Vec3 &right, const Vec3 &up,
                        const Vec3 &into, float spin = 0.0f);
    // THE 3D SOUND SLIDERS (2026-10-07): a row is a gold bar of kVolBarVox voxels and
    // a white one-voxel knob, each placed by its CENTRE on the row's own axes (so a
    // row can sway) -- the same placement publishButtons does. The BAR's model
    // stands up its y, so a row lying across the view passes (-up, right, into).
    // ForestApp::tickVolume3d decides where.
    // ...ONLY THE FILLED PART IS GOLD since 2026-10-07 (the rest is glass, drawn by
    // the tone map -- see V2Glass): `gold` voxels from the bar's left end, 0..kVolBarVox,
    // and `bar` is the CENTRE OF THAT RUN.
    struct SliderRow {
        Vec3 bar, knob;
        Vec3 right, up, into;
        int gold = kVolBarVox;
        Vec3 glass{0.0f, 0.0f, 0.0f};   // the glass run's centre, past the knob (2026-10-28) --
        int glassN = 0;                 // ...and its voxels: 0, none (the loading bar keeps the tone map's)
    };
    void publishVolumeSliders(bool show, const SliderRow *rows, int n);
    // THE SWITCHES' VOXELS: `n` one-voxel bodies by their centres, on[i] picking
    // green over red, on the panel's axes. Hidden, each keeps a live model.
    void publishSwitches(bool show, const Vec3 *centre, const bool *on, int n, const Vec3 &right,
                         const Vec3 &up, const Vec3 &into);
    // THE CRAFTING GRID'S AND THE VOXEL BAR'S REAL VOXELS (kCraftVoxSlots): kind[i] -1 hides slot i
    void publishCraftVoxels(const int *kind, const Vec3 *centre, const Vec3 &right, const Vec3 &up, const Vec3 &into);
    // THE CRAFTING SHOWCASE'S ITEM (ForestApp::tickCraft): `model` (sx x sy x sz voxels) by its middle at `centre`,
    // turned to right / up / into, in the grid's old middle slot; and its red flash (0..1, the animals' hurt)
    // ...IN ANY OF THE OLD GRID'S kCraftSlots CELLS (user 2026-10-25: three items a row, two rows): `cell` 0..8, `fade`
    // the camera's see-through share (V6Instance::fade: 0.5 the side items, 0 the main one)
    void publishCraftItem(bool show, int model, int sx, int sy, int sz, const Vec3 &centre, const Vec3 &right,
                          const Vec3 &up, const Vec3 &into, int cell = 4, float fade = 0.0f);
    void setCraftItemHurt(float k, int cell = 4) { setFlyerHurt(kCraftVoxSlot0 + cell, k); }
    // ...and the voxel bar's j-th voxel (0..2), the same red (ForestApp::tickCraft: only a kind there is not enough of)
    void setCraftBarHurt(int j, float k) {
        if (j >= 0 && j < kCraftVoxSlots - kCraftSlots) setFlyerHurt(kCraftVoxSlot0 + kCraftSlots + j, k);
    }
    // THE DISCOVERY'S TROPHY (kTrophySlot0): the same, in its own slot -- shown over the discovery's words
    void publishTrophy(bool show, int model, int sx, int sy, int sz, const Vec3 &centre, const Vec3 &right, const Vec3 &up,
                       const Vec3 &into);
    // ANY ONE-MODEL PROP in a flyer slot, by its middle, turned to right / up / into (the trophy's and a campfire's)
    void publishProp(int slot, bool show, int model, int sx, int sy, int sz, const Vec3 &centre, const Vec3 &right,
                     const Vec3 &up, const Vec3 &into, bool flush = true);
    // THE NIGHT EYES: for every drawn flyer slot in [slot0, slot0 + n), its model's two eye points (eyesOfModel: the
    // front of its head, just under the top, one each side) in world metres, nearest `centre` first, at most `max`
    struct NightEye { Vec3 eye[2]; int slot = -1; float d2 = 0.0f; float size = 0.05f; float upFrac = 0.0f, fwdFrac = 0.0f; };
    void nightEyes(int slot0, int n, const Vec3 &centre, int max, std::vector<NightEye> *out);
    bool eyesOfModel(int model, float out[2][3]);   // local metres, cached; false: no head to find
    std::unordered_map<int, std::array<float, 7>> modelEyes_;   // (ok, eye0 xyz, eye1 xyz)
    // THE VOXEL MEMORY (see VoxKind): how many voxels of each kind the player has absorbed, less what the
    // crafting grid has used
    uint64_t voxMem(int k) const { return k >= 0 && k < kVoxKinds ? voxMem_[k] : 0u; }
    void setVoxMem(int k, uint64_t n) {
        if (k >= 0 && k < kVoxKinds) voxMem_[k] = n;
    }
    bool takeVox(int k, uint64_t n = 1u) {
        if (voxMem(k) < n) return false;
        voxMem_[k] -= n;
        return true;
    }
    void giveVox(int k, uint64_t n = 1u) {
        if (k >= 0 && k < kVoxKinds) voxMem_[k] += n;
    }
    // THE LOADING BAR (2026-10-07): the first slider row's bar slot drawing `gold` of
    // kVolBarVox gold voxels from `left` along `right` -- no knob (its slot hidden).
    // Only while the settings are closed; they take the slot back when they open.
    void publishLoadBar(bool show, const Vec3 &left, const Vec3 &right, const Vec3 &up, const Vec3 &into, int gold);

    // -----------------------------------------------------------------------
    // SWITCH A RUN OF THE FLYER BAND OFF.
    //
    // A slot nobody writes keeps whatever was last put in it, so a population
    // that simply stops ticking does not go away -- it stands still wherever it
    // was. That is fine four kilometres away inside a sealed box, and it is
    // still one traversed instance per animal for a room that has none. This is
    // the one call that says "nothing of yours is here": mask 0, which the
    // structure never visits.
    // -----------------------------------------------------------------------
    void hideFlyerBand(int slot0, int count) {
        for (int i = 0; i < count; ++i)
            setFlyerInstance(slot0 + i, -1, nullptr, 0.0f, 0.0f, 0.0f, nullptr, false);
        flushFlyerInstances();
    }

    // -----------------------------------------------------------------------
    // LOAD THE THREE BUTTONS NOW, BEFORE ANYTHING IS PRESSED -- AND THE
    // PALETTE IS WHY.
    //
    // loadRoomButtons asks Palette::forModelColor for three entries it cannot
    // do without, one per button colour. forModelColor returns AIR when the
    // table is full, and the table holds 255.
    //
    // Built lazily on the first ESC, the pause menu was therefore the LAST
    // thing in the program to ask for colours -- after every pine, rock,
    // flower, fish and tool, and after the asset editor's models, which alone
    // overrun the table by fourteen. Measured on a plain start: 250 of 255 used
    // with six wanted; open the editor once first and it is 255 of 255 with
    // none left. What the user saw was exactly that arithmetic -- "the esc room
    // is gone, 2 of 3 buttons are gone", only the one button whose colour
    // fitted in the last free slot surviving.
    //
    // So they are loaded at START-UP instead, before the held tools, where
    // three colours are cheap and certain. The pause menu is a fixture of the
    // interface and not scenery: it must not be served out of whatever the
    // world left over.
    //
    // IT WAS SIX COLOURS AND A 66,032-TRIANGLE BLAS when the menu was a room --
    // the shell white, the bulb's glass and its flex went with the room. The
    // three models are the whole of it now, and they ride the flyer band.
    // -----------------------------------------------------------------------
    void prewarmRoom() {
        loadRoomButtons();
        loadVolumeSlider();
        loadPauseCompass();
    }

    // THE SHOWCASE'S DARK FLOOR (vr.bat, user 2026-11-06: "set it up exactly like the current webgpu scene"): the deck
    // built in the page's near-black, no grid -- set before the first setStage(true), as buildStage builds it once
    bool stageDark = false;
    // In the editor, or in the wood.
    void setStage(bool on) {
        if (on == stage_) return;
        if (on) buildStage();
        stage_ = on;
        rebuildTlas();
    }
    bool staged() const { return stage_; }

    // -- THE BUILDING LEVEL, THE SAME DOOR THE DECK HAS ----------------------
    bool setLevel(bool on);
    bool levelOn() const { return level_; }
    // -- WHICH HALF OF gMaterials THIS PLACE READS --------------------------
    //
    // 0 in the wood, mat::COUNT in the level. Read by V2Tracer once a frame
    // into V6Params::matBase; see uploadMaterials for why the two tables live
    // in one buffer and nothing is swapped. It is derived from `level_` rather
    // than stored, so there is no state that can disagree with which place the
    // acceleration structure is holding.
    uint32_t matBase() const { return level_ ? uint32_t(mat::COUNT) : 0u; }
    bool levelReady() const { return levelLoaded_; }
    static Vec3 levelOrigin() { return Vec3(kLevelAtX, kLevelAtY, kLevelAtZ); }

    // IS THERE ANYTHING AT THIS WORLD POINT IN THE MAP? For --rip-test, which
    // fires on a lattice and must not spend its budget on open air. Asks both
    // grids, the same pair carveLevel cuts.
    bool levelSolidAtM(const Vec3 &at) const {
        if (levelVol_.empty() || levelDisplay_.a.empty()) return false;
        const int SX = levelAsset_.sx, SY = levelAsset_.sy, SZ = levelAsset_.sz;
        const int x = int((at.x - kLevelAtX) / VOXEL_M);
        const int y = int((at.y - kLevelAtY) / VOXEL_M);
        const int z = int((at.z - kLevelAtZ) / VOXEL_M);
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return false;
        return levelVol_.get(x, y, z) != mat::AIR || levelDisplay_.a.get(x, y, z) != mat::AIR;
    }
    // HOW MUCH MAP THERE IS, as one number. For --level-reset-test, which
    // has to compare the map before a carve with the map after a reset and
    // cannot do that through levelSolidAtM one point at a time.
    size_t levelSolidCount() const {
        size_t n = 0;
        levelVol_.forEachBrick([&](int, int, int, const uint8_t *d) {
            for (int c = 0; c < SparseGrid::kB3; ++c) n += d[c] != mat::AIR ? 1 : 0;
        });
        return n;
    }
    float levelMinX() const { return kLevelAtX; }
    float levelMaxX() const { return kLevelAtX + float(levelAsset_.sx) * VOXEL_M; }
    float levelMinZ() const { return kLevelAtZ; }
    float levelMaxZ() const { return kLevelAtZ + float(levelAsset_.sz) * VOXEL_M; }

    // -- WHERE YOU ARRIVE: A FRONT YARD, LOOKING DOWN THE MAP ----------------
    //
    // MEASURED, NOT WRITTEN DOWN. The model's own origin is nothing in
    // particular, so a spawn in level metres would have to be re-derived by
    // hand every time the asset moved. Everything here comes off the asset's
    // own extent and its own heightfield, so a re-voxelised map takes the
    // arrival with it.
    //
    // -- WHY THIS IS NOT THE BUILDING'S CORNER ANY MORE ----------------------
    //
    // It used to be "two metres in from the far corner", and that was right for
    // what it was: a building is a thing you photograph, the far corner is the
    // longest sightline a 33 m pad has, and the whole of it including the mast
    // fits in the frame from there. A MAP is not a thing you photograph. You
    // stand in one, and the corner of Nuketown is the strip of foundation
    // outside the fence, facing across the short axis at the back of a house.
    //
    // So the spawn is down the LONG axis instead -- the map is 16.4 x 32.7 m
    // and that axis is yard, house, street, house, yard -- standing in a front
    // yard at one end, looking the full 32.7 m down it. That is the view the
    // map is built around.
    //
    // AND IT IS SEARCHED RATHER THAN NAMED. The ideal point is the middle of
    // the width, four metres in from the end; what is actually AT that point
    // depends on the asset, and on this one it can be a hedge or a porch. So
    // the ideal is a starting point for a ring search over the asset's own
    // heightfield, and the first open column wins. "Open" is a column with
    // less than kOpenM of anything in it -- the foundation and its painted
    // slab and nothing else. A fence, a car, a wall or a roof all fail it.
    //
    // THE FALLBACK IS THE IDEAL POINT, unsearched. It is reached only if the
    // asset has no open ground anywhere near the end of it, which would mean
    // the level is not what this function was written for -- and a spawn that
    // is merely wrong is better than one that returns nothing.
    // WHAT ROW THE ARCADE'S FLOOR IS ON -- the most common column top, because
    // a map is mostly floor. Factored out of levelSpawn when levelMapSpawn
    // needed the same answer: it is the one question both arrivals ask, and two
    // copies of a histogram is two things to get wrong.
    int levelGroundRow() const {
        std::vector<int> hist;
        for (int16_t v : levelColTop_) {
            if (v <= 0) continue;
            if (size_t(v) >= hist.size()) hist.resize(size_t(v) + 1, 0);
            ++hist[size_t(v)];
        }
        int best = 0, ground = 0;
        for (size_t i = 1; i < hist.size(); ++i)
            if (hist[i] > best) {
                best = hist[i];
                ground = int(i);
            }
        return ground;
    }

    Vec3 levelSpawn() const;
    // ...AND FACING THE MIDDLE OF IT, worked out FROM the spawn rather than
    // written down beside it: two descriptions of one aim drift apart, and
    // this one would drift silently into a wall.
    //
    // YAW IS atan2(aim.x, -aim.z) IN DEGREES. That is v2's convention rather
    // than a guess -- App::teleportToLife is the one place that inverts it and
    // this is that line read forwards. Worth stating because the sign is not
    // obvious and the first version of this spawn faced the empty sky.
    // -- ...AT THE MIDDLE OF THE MAP YOU LANDED IN, NOT OF THE GRID --------
    //
    // These were the same point while one slab filled the grid and the maps
    // were laid along it. With the maps as ISLANDS the grid's middle is a
    // hundred metres of open air between them, and aiming at it is aiming at
    // nothing -- it happens to still point down nuketown today, which is
    // exactly the kind of accident that stops being true when a map is added
    // or the order changes. levelMapAt is the same question clampToLevel asks.
    //
    // The grid is still the fallback, for the one case that has no maps in it:
    // a level asset with no .maps sidecar beside it. That is the old layout,
    // and the old answer was right for it.
    float levelSpawnYaw() const {
        const Vec3 s = levelSpawn();
        const LevelMap *m = levelMapAt(s.x, s.z);
        const float cx = m ? (levelMapMinX(*m) + levelMapMaxX(*m)) * 0.5f
                           : kLevelAtX + float(levelAsset_.sx) * VOXEL_M * 0.5f;
        const float cz = m ? (levelMapMinZ(*m) + levelMapMaxZ(*m)) * 0.5f
                           : kLevelAtZ + float(levelAsset_.sz) * VOXEL_M * 0.5f;
        return atan2f(cx - s.x, -(cz - s.z)) * 180.0f / PI;
    }

    // -----------------------------------------------------------------------
    // THE MAPS INSIDE THE ARCADE, AND WHERE EACH ONE STARTS
    //
    // (user 2026-09-18: "I want to be able to type /locate (map name) for
    // example.")
    //
    // THE ARCADE IS ONE GRID WITH SEVERAL MAPS LAID OUT IN IT -- the engine has
    // exactly one level asset and that has not changed -- so "which map" is a
    // RECTANGLE of that grid and nothing more. The voxelizer knows those
    // rectangles because it placed them, and it writes them beside the .vox as
    // a three-line text file rather than anybody restating them here.
    //
    // WHY IT IS A SIDECAR AND NOT A CONSTANT: every number that describes where
    // a map sits is decided by tools/voxelize_arcade.py -- how many maps, how
    // big each source model came out, how far apart they stand. A constant here
    // is a second description of that, and the two drift the first time a map
    // is re-voxelised. The .maps file is written by the same run that writes
    // the voxels, so it cannot be stale unless the .vox is too.
    struct LevelMap {
        std::string name;
        int x0 = 0, z0 = 0, x1 = 0, z1 = 0;   // voxel bounds, half-open
        // WHERE YOU ARRIVE, when the .maps names it ("name x0 z0 x1 z1 sx sz", voxels; -1: levelSpawn's ring search) --
        // earth.bat's live-data maps (user 2026-11-10): a real town's flat roof is the commonest column top, so the
        // search took it for the ground and stood you on the roof
        int spawnX = -1, spawnZ = -1;
    };
    const std::vector<LevelMap> &levelMaps() const { return levelMaps_; }
    const LevelMap *findLevelMap(const std::string &name) const {
        for (const LevelMap &m : levelMaps_)
            if (m.name == name) return &m;
        return nullptr;
    }

    // -- WHICH MAP A POSITION IS STANDING IN, OR NOTHING -------------------
    //
    // (user 2026-09-18: "the grey platform that shares both maps is still
    //  there. remove it.")
    //
    // The maps used to sit on one slab that ran the length of the grid, so
    // "outside a map" was still somewhere -- it was the paved walk between
    // them. tools/voxelize_arcade.py cuts the foundation to each map's own
    // rectangle now, so the answer here is genuinely nullptr for everything
    // between them, and that is the air an island has around it.
    //
    // ASKED BY POSITION AND NOT REMEMBERED. A "current map" would have to be
    // set by both doors ([O] and /locate), kept right across a teleport, and
    // would be wrong for exactly as long as it was stale. The rectangles are
    // disjoint and the fence keeps you inside the one you are in, so the
    // position IS the answer and there is nothing to keep in step.
    const LevelMap *levelMapAt(float wx, float wz) const {
        const int x = int(floorf((wx - kLevelAtX) / VOXEL_M));
        const int z = int(floorf((wz - kLevelAtZ) / VOXEL_M));
        for (const LevelMap &m : levelMaps_)
            if (x >= m.x0 && x < m.x1 && z >= m.z0 && z < m.z1) return &m;
        return nullptr;
    }
    // ...and its edges in world metres, so no caller repeats the conversion.
    float levelMapMinX(const LevelMap &m) const { return kLevelAtX + float(m.x0) * VOXEL_M; }
    float levelMapMaxX(const LevelMap &m) const { return kLevelAtX + float(m.x1) * VOXEL_M; }
    float levelMapMinZ(const LevelMap &m) const { return kLevelAtZ + float(m.z0) * VOXEL_M; }
    float levelMapMaxZ(const LevelMap &m) const { return kLevelAtZ + float(m.z1) * VOXEL_M; }

    // WHERE YOU ARRIVE IN ONE OF THEM -- levelSpawn's ring search, over that
    // map's own rectangle instead of the whole grid. Same test for what counts
    // as open ground and the same reason for it: see levelSpawn, which is the
    // place that argument is written down, and which this deliberately does not
    // duplicate any of beyond the loop itself.
    Vec3 levelMapSpawn(const LevelMap &m) const;
    Vec3 levelMapSpawnNear(const LevelMap &m, int ax, int az) const;   // ...searched from (ax, az) -- V2_LEVEL_ARRIVE
    // ...AND FACING THE MIDDLE OF THAT MAP, on levelSpawnYaw's argument: two
    // descriptions of one aim drift apart, so the aim is derived from the
    // arrival rather than written beside it.
    float levelMapYaw(const LevelMap &m) const {
        const Vec3 s = levelMapSpawn(m);
        const float cx = kLevelAtX + (float(m.x0 + m.x1) * 0.5f) * VOXEL_M;
        const float cz = kLevelAtZ + (float(m.z0 + m.z1) * 0.5f) * VOXEL_M;
        return atan2f(cx - s.x, -(cz - s.z)) * 180.0f / PI;
    }

    // -- THE LAMPS -----------------------------------------------------------
    //
    // WHICH MATERIAL IS THE GLASS -- also the tracer's on switch, so a level
    // with no bulb art returns mat::AIR here and the caller leaves the light
    // off rather than lighting a material that nothing wears.
    uint8_t levelBulbMtl() const { return levelGlassMtl_; }
    uint8_t levelScreenMtl() const { return levelScreenMtl_; }   // (mat::AIR: no screens in this level)

    // -- THE LEVEL'S FLOOR, FOR ANYTHING FALLING IN IT ---------------------
    //
    // updateDebris clamps every loose piece above "the one floor nothing may
    // ever be under", and in the wood that is the TERRAIN. The level has no
    // terrain -- it is four kilometres away and 640 m below -- so a chip cut
    // out of a wall here had nothing under it and fell out of the world. This
    // is the heightfield the walk already stands on, and carveLevel keeps it up
    // to date so a hole shot in a floor is a hole a chip can fall through.
    // -- ...AND WHY THAT IS THE WRONG QUESTION FOR A FALLING BODY ---------
    //
    // (user 2026-09-17: "the chunking mechanic caused by the bullet is not
    //  obeying physics correctly. the chunks teleport to the top of the
    //  building where they proceed to endlessly fall forever.")
    //
    // levelGroundM below answers WHAT IS THE TOP OF THIS COLUMN, which is the
    // right question for a walk -- you stand on top of things -- and a
    // catastrophic one for the debris backstop, because indoors there is
    // geometry ABOVE you. A chip cut out of a wall on the ground floor asked
    // it and got the ROOF, four metres over its head; the clamp in
    // updateDebris then fired (the piece is far below that floor) and
    // teleported the body onto the roof. It fell off, dropped below the roof
    // line again, and was clamped straight back up -- once per frame, for
    // ever. That is the report, exactly: teleport to the top of the building,
    // then fall endlessly.
    //
    // In the wood the same code is harmless only because a heightfield IS the
    // ceiling there: nothing is ever above the terrain, so "the top of this
    // column" and "the floor under this body" are the same number. A building
    // is the case that distinction was always waiting for.
    //
    // SO THIS ASKS DOWNWARD FROM THE BODY. The first solid voxel at or below
    // the body's own height, and its TOP face -- which is the floor it would
    // land on. Starting the scan at the body's centre rather than at its top
    // is deliberate and is the safe end to be wrong at: a body whose centre
    // has sunk INTO a slab starts on a solid voxel and is lifted back onto
    // that slab, while starting from its top could find a CEILING just above
    // it and clamp the body up through it -- the same class of bug in the
    // other direction.
    //
    // Falls through to kLevelAtY, the underside of the foundation, which is
    // the one height in this map that genuinely has nothing below it.
    float levelFloorBelowM(float wx, float wy, float wz) const {
        if (levelVol_.empty()) return kLevelAtY;
        const int SX = levelAsset_.sx, SY = levelAsset_.sy, SZ = levelAsset_.sz;
        const int x = int((wx - kLevelAtX) / VOXEL_M);
        const int z = int((wz - kLevelAtZ) / VOXEL_M);
        if (x < 0 || z < 0 || x >= SX || z >= SZ) return kLevelAtY;
        int y = int((wy - kLevelAtY) / VOXEL_M);
        if (y >= SY) y = SY - 1;
        for (; y >= 0; --y) {
            if (levelVol_.get(x, y, z) != mat::AIR) return kLevelAtY + float(y + 1) * VOXEL_M;
        }
        return kLevelAtY;
    }

    float levelGroundM(float wx, float wz) const {
        if (levelColTop_.empty()) return kLevelAtY;
        const int x = int((wx - kLevelAtX) / VOXEL_M);
        const int z = int((wz - kLevelAtZ) / VOXEL_M);
        if (x < 0 || z < 0 || x >= levelAsset_.sx || z >= levelAsset_.sz) return kLevelAtY;
        return kLevelAtY +
               float(levelColTop_[size_t(x) + size_t(z) * size_t(levelAsset_.sx)]) * VOXEL_M;
    }
    // ...AND WHICH ONE TO LIGHT FROM.
    //
    // THE SHADER HAS EXACTLY ONE POINT LIGHT. bulbPos is a single position and
    // sampleBulbSplit traces one shadow ray at it, so a map with six pendants
    // in it cannot have six lights without a renderer-wide change (see the
    // note in Shared.slang, which weighed that and said no for one room).
    //
    // What it CAN have is six glowing bulbs and one of them lighting the room
    // you are standing in, because the material test is per-voxel and free:
    // every bulb renders at bulbRadiance whatever this returns. So the light
    // follows the eye to the nearest glass, and the others are lamps you can
    // see but that do not cast. You are in one room at a time; the seam is
    // outdoors, between rooms, where the sun is doing the work anyway.
    // ...AND WHERE EVERY ONE OF THEM IS.
    //
    // ALL OF THEM, not the nearest. An earlier cut here answered "which bulb
    // should light the world this frame" and that question has no good answer:
    // whichever it picked, the rooms it did not pick went dark, which is a
    // light that follows the player around. The shader chooses per SHADING
    // POINT out of this list instead -- see kBulbSlots in Shared.slang.
    const std::vector<Vec3> &levelBulbs() const { return levelBulbs_; }

    // -----------------------------------------------------------------------
    // PLACING AND PULLING DOWN LAMPS BY HAND.
    //
    // (user 2026-09-17: "left click to remove the bulb and right click to place
    // a bulb".)
    //
    // EACH EDIT REBUILDS THE LEVEL, and that is affordable exactly because it
    // is an edit: meshing this map measures ~380 ms (printed by buildLevelBlas)
    // and a click is a deliberate act a third of a second apart at worst. The
    // same cost per BULLET is what stops the rounds carving this place -- see
    // the note over carveLevel.
    //
    // THE CEILING IS FOUND FROM THE HIT, not from the aim: a lamp goes on the
    // slab above wherever you pointed, so pointing at the floor of a room still
    // hangs it from that room's ceiling.
    bool placeLevelBulb(const Vec3 &at);

    // ...AND THE NEAREST ONE WITHIN `reach` COMES DOWN. Nearest to a POINT
    // rather than the first along a ray: a bulb is five voxels of glass on a
    // ceiling and asking a ray to hit it exactly is asking the player to be
    // precise about something they cannot quite see.
    // -----------------------------------------------------------------------
    // A BULB COMES OUT, AND IT DOES NOT COST THE WHOLE MAP.
    //
    // (user 2026-09-17: "when shooting a bulb it just dissapears. make the
    //  lightbulb break into peices and fall due to gravity. also it spikes bad
    //  when shooting the bulb. optimize it.")
    //
    // THE SPIKE AND THE DISAPPEARANCE WERE ONE LINE. This used to erase the
    // bulb from the light list and call rebuildLevelBlas() -- which releases
    // every block's triangles, CLEARS levelDisplay_ ENTIRELY, and meshes the
    // whole map again. That is the 621 ms the boot report prints for building
    // the level, paid on a trigger pull. And because the removal was a rebuild
    // rather than a carve, there were never any voxels to hand to physics: the
    // bulb was simply absent from the next mesh.
    //
    // SO IT IS A CARVE NOW, and the same carve the rounds already use: clear
    // the voxels, re-mesh only the blocks they were in, hand the voxels to
    // spawnDebris. One block instead of a hundred and twenty-eight.
    //
    // ONLY THE GLASS IS IDENTIFIED BY MATERIAL, and that is not fussiness --
    // levelCordMtl_ IS mat::ROCK (see loadLevelBulb), so scanning for the cord
    // would match every stone in the box. The flex stays on the ceiling, which
    // is also what a shot-out bulb leaves behind.
    //
    // THE BULB IS IN THE DISPLAY GRID AND NOT THE COLLIDER -- dressLevel
    // stamps into the copy buildLevelBlas meshes, never into levelVol_ -- so
    // there is no collider to keep in step and nothing to fix in levelColTop_.
    //
    // `shatter` is the difference between shooting one and unscrewing one. A
    // round breaks it into pieces that fall; the lamp in hand takes it whole.
    // -----------------------------------------------------------------------
    bool takeLevelBulbNear(Physics *ph, const Vec3 &at, float reach, double nowMs,
                           bool shatter);

    // The lamp in hand takes one whole -- see takeLevelBulbNear.
    bool removeLevelBulbNear(const Vec3 &at, float reach) {
        return takeLevelBulbNear(nullptr, at, reach, 0.0, /*shatter=*/false);
    }

    // Throw the level's geometry away and mesh it again. The only way to see an
    // edit: the map is ONE structure, so there is no smaller unit to rebuild.
    void rebuildLevelBlas() {
        for (size_t i = 0; i < levelBlocks_.size(); ++i) {
            if (levelBlockTri_[i] == TriPool::kInvalid) continue;
            pool_.release(levelBlockTri_[i], levelBlockTris_[i]);
            levelBlockTri_[i] = TriPool::kInvalid;
        }
        levelBlocks_.clear();
        levelBlockTri_.clear();
        levelBlockTris_.clear();
        levelDisplay_.a.clear();
        levelTris_ = 0;
        buildLevelBlas();
        rebuildTlas();
    }

    // -----------------------------------------------------------------------
    // THE MAP, WHOLE AGAIN -- [G] IN THE LEVEL.
    //
    // (user 2026-09-21: "when pressing g on the nuketown/fps mode. have it
    //  reset the map/level".)
    //
    // [G] IN THE WOOD ALREADY MEANT THIS. refreshWorld drops the edits and
    // re-scatters the life, so the key has one meaning in both places -- "put
    // it back the way you found it" -- and the level is the half that had no
    // implementation. It could not borrow the wood's: refreshWorld rebuilds
    // TERRAIN CHUNKS out of an edit layer and then calls chooseSpawn, and the
    // map is neither a chunk nor somewhere chooseSpawn can send you.
    //
    // FOUR KINDS OF DAMAGE, AND ONLY ONE OF THEM IS STORED.
    //
    //   1. THE HOLES. carveLevel clears levelVol_ AND levelDisplay_.a in
    //      place. levelVol_ is the one with no other source -- see
    //      levelPristine_ -- so it is restored by copy.
    //   2. THE COLUMN TOPS, which the carve recomputes as it goes so the
    //      collider knows what it can fall through. Restored by copy for the
    //      reason given at levelColTopPristine_.
    //   3. THE LAMPS. A shot bulb is erased from levelBulbs_ and the list is
    //      the PLAYER'S after the first dress -- see levelBulbsSeeded_, which
    //      is exactly what has to be un-set here, or the map comes back with
    //      its glass still missing.
    //   4. THE PIECES THAT FELL OFF, which are physics bodies and not map at
    //      all. Left alone they survive the rebuild and litter a map that has
    //      otherwise just been made new.
    //
    // EVERYTHING ELSE FALLS OUT OF rebuildLevelBlas: it releases the
    // triangles, clears levelDisplay_, and buildLevelBlas re-copies from the
    // restored levelVol_ and re-dresses -- so the grass, the flowers and the
    // re-seeded lamps are all back without being named here.
    //
    // Returns false when there is no map loaded to reset.
    // -----------------------------------------------------------------------
    bool resetLevel(Physics &ph) {
        if (!levelLoaded_ || levelPristine_.empty()) return false;
        levelVol_ = levelPristine_;
        levelColTop_ = levelColTopPristine_;
        // WHAT CAN REACH THE GROUND HAS CHANGED BACK. dropLevelHangers reads
        // this and nothing else to decide what is still standing, so a stale
        // one would call a restored wall severed the next time it was shot.
        markLevelGrounded();
        levelBulbs_.clear();
        levelBulbsSeeded_ = false;
        clearLevelDebris(ph);
        rebuildLevelBlas();
        return true;
    }

    // THE BODIES INSIDE THE MAP'S OWN BOX, and it has to be a box rather than
    // "every live body": the wood is ENDLESS and therefore exists at the
    // level's x and z as well, so a felled pine could be sitting at the same
    // ground coordinates. The level is 640 m up and the wood is not, which is
    // what actually separates the two -- hence the y test, and hence its
    // being the first one written.
    void clearLevelDebris(Physics &ph) {
        const float y0 = kLevelAtY - 8.0f;
        const float y1 = kLevelAtY + float(levelAsset_.sy) * VOXEL_M + 64.0f;
        for (int i = 0; i < kDebrisInstances; ++i) {
            if (!debris_[i].live) continue;
            const Vec3 &q = debris_[i].pos;
            if (q.y < y0 || q.y > y1) continue;
            if (q.x < levelMinX() - 8.0f || q.x > levelMaxX() + 8.0f) continue;
            if (q.z < levelMinZ() - 8.0f || q.z > levelMaxZ() + 8.0f) continue;
            retireDebris(ph, i);
        }
    }

    // Give the level its own material table, once the kit is loaded. Called
    // from App's start-up; see buildLevelPalette for why the order is fixed.
    bool prepareLevelPalette() { return buildLevelPalette(); }

    // -- ONE TABLE PER MODEL, AND IT IS THE WOOD'S UNTIL A MODEL MINTS ------
    //
    // (user 2026-09-20: "What if I want each object to be on its own 256
    //  palette?")
    //
    // Hands every loaded model a 255-entry region of its own in gMaterials and
    // writes the offset onto the model, where makeInstance and the two band
    // setters copy it into each instance. uploadMaterials fills those regions
    // with a COPY of the wood's table, so nothing on screen changes yet -- see
    // the note there for why identity first is the point rather than a
    // half-measure.
    //
    // IDEMPOTENT AND INCREMENTAL, WHICH IS NOT TIDINESS. It has to be called
    // TWICE, at two points that cannot be merged:
    //
    //   * from World::build, after the last decor loader and before a single
    //     chunk is adopted -- because a decor instance's record is written
    //     ONCE, by makeInstance at adopt, and rebuildTlas replays the stored
    //     record rather than rebuilding it. A pine whose chunk was adopted
    //     before its model had a base would keep base 0 until something
    //     re-adopted that chunk. See [[v2-decor-is-rebuilt-on-adopt]].
    //   * from app_load, after every loader in the program -- the held kit and
    //     the whole flyer band load long after the world, and their instances
    //     are rewritten every frame anyway, so they pick a base up at once.
    //
    // A model that already has one keeps it: 0 is the only "unassigned", and
    // the first slot is 2 * mat::COUNT, so no assigned model can read as one.
    //
    // THE FRAMES EACH TAKE A TABLE AND THAT IS DELIBERATE. Thirteen salmon
    // frames are thirteen models here and get thirteen tables, which duplicates
    // the same twenty colours thirteen times. Grouping them would save 100 KB
    // and cost a grouping key threaded through every loader -- at 255 * 32
    // bytes a table the duplication is not worth one.
    uint32_t assignModelTables();
    uint32_t modelTableCount() const { return modelTables_; }
    long long oakSeenCount() const { return oakSeen_; }
    long long oakDarkCount() const { return oakDark_; }
    long long tlasTreeFlaggedCount() const { return tlasTreeFlagged_; }

    // -- THE MATERIALS THAT ARE LOOKED UP BY COLOUR, MINTED BEFORE THE BAND --
    //
    // (user 2026-09-20, after exact-per-model broke all five: "continue".)
    //
    // The spark, the ember, the smoke and the firefly's glow are not found by
    // id. Particles::one and Critters ask the palette for the NEAREST entry to
    // an authored colour and use whatever id comes back, and the shader then
    // tests `h.mtl` against it. Two things have to be true for that to work:
    // the colour has to be IN THE WOOD (a private table is invisible to a
    // lookup that returns a global id), and it has to be PRIVATE (nothing else
    // wearing it, or that thing sparks too).
    //
    // Exact-per-model breaks the first: the wood fills with authored colours,
    // the particles load last, and theirs are refused into a private table --
    // measured `materials 0/0/0`. Minting them HERE, before the band, is what
    // fixes it.
    //
    // AND IT IS ONLY SAFE UNDER EXACT MINTING, which is why the caller gates
    // it. Under the old tolerance this reservation DEFEATS Particles::one --
    // its candidate search asks `freeColour`, "is this colour's neighbourhood
    // empty", and a reservation is exactly a neighbour, so every candidate is
    // rejected and it returns AIR. That was measured too, and it is the same
    // 0/0/0 from the opposite cause. Under exact minting an id is shared only
    // by BYTE-IDENTICAL colours, so privacy comes for free and the search is
    // not needed.
    void reserveBehaviourMaterials(const std::array<uint8_t, 4> *colours, int n) {
        behaviourN_ = 0;
        for (int i = 0; i < n && i < kBehaviourMax; ++i) {
            const uint8_t id = palette.forModelColor(colours[i], /*conifer=*/false,
                                                     /*exact=*/true);
            behaviourMtl_[i] = id;
            // NOTED so the arcade's top-down allocator cannot land on it -- the
            // same reservation the emitters already needed. See
            // [[v2-arcade-has-its-own-palette]].
            if (id != mat::AIR) noteHeldMtl(id);
            palette.setNoShare(id);   // ...and no model may wear it -- see Palette::setNoShare
            ++behaviourN_;
        }
        // THE CAR'S GLASS (user 2026-11-17: "make the grey glass on the red car a transparent glass material. only for the
        // wind shield and door windows. and back window"): the seventh entry is clear glass -- water's own refracting
        // path (Palette::setDielectric), private to the windows that wear kCarGlassRgb
        // ...SEE-THROUGH, NOT WATER (the houses' windows, 11-17: a dielectric here is drawn as the LAKE is -- its glacial
        // turquoise medium behind the surface -- so every pane read as a fish tank): the stochastic pass-through instead,
        // 12% stopped at the pane (Trace.cs: a ray goes on through a hit with alpha < 1), glossy
        if (behaviourN_ > 6 && behaviourMtl_[6] != mat::AIR) palette.setGlass(behaviourMtl_[6], 0.12f, 0.05f, 0.9f, 1.0f);
        uploadMaterials();
    }
    // 0 if nothing was reserved, which is the signal to take the old path.
    // A COLOUR SENT STRAIGHT TO A MATERIAL in every flyer model loaded after this (addFlyerModel): the owl's eye
    // colour to the sparks' own id, so its eyes are spark voxels (songgen::kOwlEyeGlowRgb, user 2026-10-12)
    void forceModelColour(uint8_t r, uint8_t g, uint8_t b, uint8_t id) {
        forcedColour_.push_back({uint32_t(r) << 16 | uint32_t(g) << 8 | uint32_t(b), id});
    }
    std::vector<std::pair<uint32_t, uint8_t>> forcedColour_;
    uint8_t behaviourMtl(int k) const {
        return (k >= 0 && k < behaviourN_) ? behaviourMtl_[k] : uint8_t(0);
    }
    // -- ON BY DEFAULT SINCE 2026-09-20 -------------------------------------
    //
    // (user: "can you remap the colors across the game. make sure every vox
    //  file in game, has the same authored colors from their own vox file".)
    //
    // Every loader -- the flyer band, the held kit, decor and the trees --
    // registers its colours EXACTLY and puts what the wood cannot hold in the
    // model's own table. Measured on the default world at spawn 1234:
    //
    //     snapped   54 colours, 30 models, 182 voxels
    //     exact   3998 colours, 364 models, 10791 voxels, 1.27% of the frame
    //
    // V2_SNAP_MODELS restores v1's palShare tolerance. It is kept because the
    // whole reason the tolerance existed -- one table of 255 for the world --
    // is a decision that could come back, and because an A/B off one build is
    // the only thing that settled any of this.
    // READ ONCE: asked per palette entry of every model at load -- ~30,000
    // times -- and getenv locks and walks the whole environment on each call
    // (the boot-time pass, 2026-09-29). The flag is fixed for the run.
    static bool exactModels() {
        static const bool exact = std::getenv("V2_SNAP_MODELS") == nullptr;
        return exact;
    }

    // -- A COLOUR THE WOOD REFUSED, PUT IN THE MODEL'S OWN TABLE ------------
    //
    // (user 2026-09-20: "What if I want each object to be on its own 256
    //  palette?")
    //
    // Called by a loader when Palette::forModelColor sets `refused` -- the
    // wood is full and the shared table was about to hand back the nearest
    // thing it happens to own. The model has 255 entries of its own and is
    // using perhaps twenty of them, so it can simply have the colour.
    //
    // THE ENTRY IS BUILT BY forModelColor ITSELF, in a side Palette that
    // nothing renders. That is the whole reason overflowPal_ exists: turning a
    // .vox colour into a MaterialLook is eighty lines of foliage
    // classification, the needle lift and the blue floor, and a second copy of
    // that would be a second thing to keep in step. This asks the real one.
    // The side pool never fills -- only colours the WOOD refused reach it, and
    // there were four in the whole load.
    //
    // THE SLOT IS TAKEN FROM 251 DOWNWARD, WHICH IS NOT 254. 252, 253 and 254
    // are the spark, the ember and the smoke, and 252 is also the firefly's
    // glow -- `V6Params::emitters` and `V6Params::glowMtl` test `h.mtl`
    // against them BY ID, and the shader cannot know which table is in force.
    // A private colour landing on one of those would glow. That is not a
    // guess: it is the cliff face the canyon lit up, see
    // [[v2-arcade-has-its-own-palette]].
    //
    // ...AND IT SKIPS WHAT THIS MODEL ALREADY WEARS, because within one table
    // an id means one thing. `used` is the set of ids this model's own voxels
    // resolved to.
    //
    // Returns mat::AIR if there is genuinely no room, which would take a model
    // wearing 170 distinct colours and has not happened.
    // -- BEFORE YOU WIRE THIS INTO loadModelSet, READ THIS ------------------
    //
    // Only the flyer band and the held kit call this. Decor and TREES do not,
    // and that is a precondition rather than an omission:
    //
    //   * `Palette::foliage_` and `blossomId_` are set by forModelColor as it
    //     MINTS, and a private entry is minted in overflowPal_, so the wood's
    //     bit at that id belongs to an unrelated colour. `isFoliage(id)` takes
    //     a bare id and cannot know. World::fellTree builds a felled trunk's
    //     collider from the WOOD and not the crown by asking exactly that, so
    //     a tree with a private entry would classify part of itself wrongly --
    //     [[v2-fell-collider-is-wood]] is what that looks like.
    //   * `deriveGroundFromTrees` samples the tree entries to tint a hillside
    //     and would not see a private one.
    //
    // Wiring decor therefore means carrying the foliage and blossom bits on
    // the private entry and teaching those two readers to ask the MODEL first.
    //
    // AND IT WOULD RESCUE NOTHING TODAY: measured 2026-09-20, the table is at
    // 209 of 255 when the kit prewarm finishes and only reaches 255 during the
    // flyer band, so no decor colour is ever refused. Trees load first and
    // always fit.
    uint8_t privateModelEntry(const std::array<uint8_t, 4> &c, bool conifer, bool exact,
                              const std::vector<uint8_t> &used,
                              std::vector<std::pair<uint8_t, MaterialLook>> *priv);
    int privateEntryCount() const { return privateEntries_; }
    int privateLaidCount() const { return privateLaid_; }
    int privateModelCount() const { return privateModels_; }
    long long privateVoxelCount() const { return privateVoxels_; }

    // Take a chip out of the map -- see the definition for why the level needs
    // its own carve and cannot use dig() or carveModel().
    bool carveLevelAt(const Vec3 &at, int radiusVox, std::vector<uint8_t> *spoil = nullptr,
                      int *spoilN = nullptr, Vec3 *spoilAt = nullptr) {
        return carveLevel(at, radiusVox, spoil, spoilN, spoilAt);
    }

    // -- ...AND THE SAME CUT WITH THE RULE BUILT IN ----------------------
    //
    // CARVE AND BODY IN ONE CALL. See the RULE block over kMinBodyVoxels: the
    // level is the path that has actually regressed -- its spawn line was
    // deleted by a concurrent edit and the map went back to holes that nothing
    // comes out of -- and the reason it could regress is that the carve and
    // the spawn were two statements. They are one now, so the only way to cut
    // the map without producing a body is to stop calling this, which is not a
    // thing an edit does by accident.
    //
    // Returns the debris slot, or -1 if nothing was cut. `nVox` reports what
    // came out so a caller (and --fire-frame) can tell "the round missed" from
    // "the round cut and the voxels vanished" -- two failures that look
    // identical from in front of the wall.
    int carveLevelToBody(Physics &ph, const Vec3 &at, int radiusVox, double nowMs,
                         float absorbR, int *nVox = nullptr, Vec3 *atOut = nullptr);

    // The level AS A COLLIDER. One Solid over the whole asset, borrowing the
    // voxels rather than copying them -- the same contract a ModelTemplate has
    // with the placements that share it, and safe for the same reason: these
    // arrays are filled once at load and never touched again.
    //
    // yaw 0 and the translation at the model's own corner, so solidModelSpace
    // is the identity minus an offset; there is one of these and it has no
    // reason to be turned.
    bool levelSolid(Solid *out) const;

    double buildMs() const { return buildMs_; }

    // -- where the main thread goes while the world streams -------------------
    // Meshing is off-thread and cannot stall a frame; everything below is
    // recorded on the frame's own thread and therefore can.
    struct Profile {
        double blasMs = 0.0;   // structure builds, including any device wait
        double poolMs = 0.0;   // triangle-attribute uploads
        double tlasMs = 0.0;   // top-level rebuilds
        // ...split: the instance list, its two uploads, and the build record
        double tlasAsmMs = 0.0, tlasUpMs = 0.0, tlasBuildMs = 0.0;
        double tlasBandMs = 0.0, tlasPlanMs = 0.0, tlasCopyMs = 0.0;   // ...of the list
        size_t tlasInstances = 0;   // at the last rebuild
        uint32_t tlasFarBuilds = 0, tlasFarInstances = 0, tlasFarHeld = 0;   // the far trees' structure: builds, its instances at the last
        double meshMs = 0.0;   // worker time, for context only
        size_t blasCalls = 0, tlasCalls = 0, adopted = 0, meshed = 0;
        // THE WASTE: finished meshes thrown away because the player moved on
        // first (near: evicted while queued; far: a different step or gone),
        // and the far ring's own share of the meshing.
        size_t nearDropped = 0, farDropped = 0, farAdopted = 0, meshedFar = 0;
        size_t farHeld = 0;   // frames the far ring waited for its compactions -- see World::update
        size_t nearHeld = 0;  // ...and the near ring
        double meshMsFar = 0.0;
        double stageMs[3] = {0, 0, 0};   // near: bricks, expand, scatter
        double brickMs[4] = {0, 0, 0, 0};   // ...the bricks: gather, ground, water, grass
        double uncompactedMb = 0.0, compactedMb = 0.0;
        // What the recycling pools ended up holding, which is the price of not
        // allocating per chunk and the number to watch if it ever looks wrong.
        double poolMb = 0.0;
        size_t poolBuffers = 0, pendingCompactions = 0;
        double drainMs = 0.0, takeMs = 0.0, reringMs = 0.0;
        size_t drains = 0, forcedDrains = 0;
        // THE SIZE READ INSIDE THE DRAIN, on its own -- see finishCompact. A
        // drain that is mostly this is a drain that is mostly a device wait.
        double compactReadMs = 0.0, compactReadWorst = 0.0;
        size_t compactReads = 0;
        // ...AND WHAT A STRUCTURE BUILD SPENT ITS TIME ON, cumulative -- see
        // recordBuild's own clock: pool acquire, upload, prebuild + scratch,
        // result buffer, structure create. For the hitch report's worst frames.
        double bAcq = 0.0, bUpd = 0.0, bPre = 0.0, bRes = 0.0, bCre = 0.0;
        // the biggest chunk structure recorded since the last takeBiggestBuild,
        // triangles and which chunk (2026-10-04 pass: the 90 ms GPU build)
        size_t bigTris = 0;
        int bigCx = 0, bigCz = 0;
        bool bigFar = false;
        // rering's two halves -- see rering: evicting what left the disc, and
        // asking for what entered it. Worst single call of each.
        double evictWorst = 0.0, askWorst = 0.0;
        size_t evicted = 0;
        // Compactions dropped because their chunk was REBUILT first -- each one
        // a moment the ground would have reverted -- or evicted first, which
        // was only wasted work.
        size_t staleCompactions = 0, evictedCompactions = 0;
    };
    // -- IS A BODY COMING APART RIGHT NOW ---------------------------------
    //
    // True from the moment a partition is submitted to the frame its last
    // piece is retired. Read by the frame loop, which is the only place a
    // freeze that happens on the RENDER path can be seen at all: --fell-test
    // measures the drain at 0.84 ms a frame and no headless run has ever
    // reproduced the freeze that gets reported, because headless does not
    // render. See the warning in app_frame.inl.
    bool shatterBusy() const {
        return shatterJobLive_ || !shatterQueue_.empty() || shatterRetire_ >= 0;
    }

    Profile profile() const;
    void resetProfile() { prof_ = Profile{}; }
    bool streamingBusy() { return false; }   // nothing streams since the terrain went
    size_t poolBytes() const { return pool_.capacityUnits() * sizeof(uint16_t); }
    // What of it the resident ring actually occupies. Printed beside the
    // capacity at load, because a pool sized off a formula is only right
    // for as long as nobody changes what a chunk meshes to.
    size_t poolUsedBytes() const { return pool_.usedUnits() * sizeof(uint16_t); }
    std::string triPoolReport() const {
        const double mb = 1024.0 * 1024.0;
        char buf[160];
        std::snprintf(buf, sizeof buf, "%.0f MB, peak used %.0f, used now %.0f, near chunks %zu",
                      double(pool_.capacityUnits() * 2) / mb, double(pool_.peakUnits() * 2) / mb,
                      double(pool_.usedUnits() * 2) / mb, chunks_.size());
        return buf;
    }

    // -----------------------------------------------------------------------
    bool build(const ref<Device> &device, RenderContext *ctx);

    // -----------------------------------------------------------------------
    // Bring the resident ring in line with the camera, then take delivery of
    // however many finished chunks the budget allows.
    //
    // The budget is on STRUCTURE BUILDS, not on meshes taken: the build is the
    // part recorded on this thread and therefore the part that can stall a
    // frame. Returns true if the set changed and the launch needs a new
    // top-level handle.
    // -----------------------------------------------------------------------
    bool update(Vec3 camPos, int buildBudget = 2, bool rebuildTop = true,
                int farBudget = kFarBudget);

    // -----------------------------------------------------------------------
    // Everything solid within `reach` metres of a point.
    //
    // Gathered into a list once a tick rather than answered per test: the
    // player asks six times a tick, a chunk holds about forty solids, and at
    // that size any structure worth building costs more than the scan it saves.
    //
    // The CHUNKS looked at reach further than `reach` does, because a solid
    // belongs to the chunk holding its centre and the big rocks are four metres
    // across -- one centred just over the border can still be underfoot.
    // -----------------------------------------------------------------------
    // IS THE CHUNK UNDER THIS POINT ACTUALLY HERE? Asked by the spawn, which
    // otherwise checks itself against a world that has not been streamed.
    bool chunkAt(Vec3 p) const {
        const int cx = floorDiv(int(floorf(p.x / VOXEL_M)), CHUNK_VOX);
        const int cz = floorDiv(int(floorf(p.z / VOXEL_M)), CHUNK_VOX);
        return chunks_.find(chunkKey(cx, cz)) != chunks_.end();
    }

    // -----------------------------------------------------------------------
    // THE TOP OF A COLUMN AS IT IS NOW, which is not what the height field says.
    //
    // heightVox is the terrain as generated. The edit layer is the holes people
    // have dug in it, and a column whose top has been dug away holds nothing up
    // any more -- so the walk starts at the generated top and steps down past
    // every voxel the edits have turned to air.
    //
    // BOUNDED, because it is asked per column of a footprint and an unbounded
    // walk down a mine shaft would be paid on every one. Past the cap the
    // answer is "far below whatever is standing here", which is all any caller
    // needs to know.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // THE GROUND PATCH PhysX FALLS ONTO, WITH THE HOLES IN IT.
    //
    // The patch was sampled straight from heightVox, which is the terrain as
    // GENERATED -- so every hole the player has dug was invisible to the
    // solver. Two things came of that, and both were measured with
    // --float-test: a chip that rolls into a pit rests on the pit's phantom
    // lid, and a model whose ground has just been dug away is born INSIDE that
    // lid and is thrown upward out of it. The undermined pine climbed three
    // metres in five seconds instead of dropping into its own hole.
    //
    // So the patch asks the same question the renderer and the player's feet
    // ask. The edit set is fetched ONCE PER CHUNK rather than once per column:
    // EditStore::get takes a lock, and 25,600 of those per rebuild is a
    // different cost from 25,600 array reads.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // `ri0..rj1` LIMITS THE RE-SAMPLE TO A WORLD-VOXEL RECT.
    //
    // (user 2026-09-17: "keep pursuing the hoe glitch".)
    //
    // A hoe bite is 28 voxels across -- seven of these cells by seven, out of
    // 25,600 -- and the patch was re-sampled WHOLE for it because the dirty
    // flag could not say where. Handed the box (see markGroundDirty), the loop
    // walks only the rows and columns that overlap it and leaves the rest of
    // `out` exactly as the caller had it.
    //
    // THE CALLER MUST HAVE THE PREVIOUS PATCH, which is the one precondition:
    // this writes a subset now, so a partial call is only valid when `out`
    // already holds the last full sample AT THE SAME ORIGIN. App::
    // rebuildGroundPatch checks the origin and asks for everything when it has
    // moved. Defaulted to the whole world, so every other caller is unchanged.
    void groundPatch(int16_t *out, int n, int i0, int j0, int step, int ri0 = INT_MIN,
                     int rj0 = INT_MIN, int ri1 = INT_MAX, int rj1 = INT_MAX) const;

    // Has anything been dug since the patch was last built? Read-and-clear:
    // the floor the solver stands on has to be rebuilt when the ground under
    // it changes, and a dig is the only thing that changes it.
    // A PEEK, because the decision to rebuild and the act of clearing the flag
    // are not the same moment any more -- see App::maybeRebuildGroundPatch.
    bool groundDirty() const { return groundDirty_; }

    bool takeGroundDirty() {
        const bool d = groundDirty_;
        groundDirty_ = false;
        return d;
    }

    // -----------------------------------------------------------------------
    // ...AND *WHERE* IT GOT DIRTY, IN WORLD VOXELS.
    //
    // (user 2026-09-17, still on the hoe: "keep pursuing the hoe glitch".)
    //
    // THE FLAG ALONE COSTS A WHOLE PATCH. rebuildGroundPatch re-samples 25,600
    // cells because the flag cannot say which of them moved, and a hoe bite is
    // twenty-eight voxels across -- seven cells by seven. So every swing paid
    // for the wood when it had changed a doormat. With the sweep fixed that is
    // down to ~4.4 ms a swing, which is no longer a stall but is still the
    // largest thing a till does.
    //
    // UNIONED, NOT REPLACED, because several edits can land between two
    // rebuilds -- a till, the revert of an older bed, and a dig are all
    // possible in one frame and all of them must be re-sampled.
    void markGroundDirty(int i0, int j0, int i1, int j1) {
        if (!groundDirty_) {
            gdI0_ = i0;
            gdJ0_ = j0;
            gdI1_ = i1;
            gdJ1_ = j1;
        } else {
            gdI0_ = mini(gdI0_, i0);
            gdJ0_ = mini(gdJ0_, j0);
            gdI1_ = maxi(gdI1_, i1);
            gdJ1_ = maxi(gdJ1_, j1);
        }
        groundDirty_ = true;
    }
    // The union since the last take, or false if nothing is pending. Read
    // BEFORE takeGroundDirty, which is what clears the flag.
    bool groundDirtyBox(int *i0, int *j0, int *i1, int *j1) const {
        if (!groundDirty_) return false;
        *i0 = gdI0_;
        *j0 = gdJ0_;
        *i1 = gdI1_;
        *j1 = gdJ1_;
        return true;
    }

    // -- THE VOXEL GROUND'S REACH (Jolt only -- physics.bat): the square of local voxel columns [i0..i1] x [j0..j1]
    // where the solver has the ground as 10 cm height tiles (ForestApp::joltGroundTiles). Inside it a window carries no
    // ground boxes and the floor backstop does not teleport -- the tiles ARE the ground. Empty (i1 < i0) = nowhere.
    void setVoxelGroundRect(int i0, int j0, int i1, int j1) { vgI0_ = i0, vgJ0_ = j0, vgI1_ = i1, vgJ1_ = j1; }
    bool onVoxelGround(float x0, float z0, float x1, float z1) const {
        if (vgI1_ < vgI0_) return false;
        return int(std::floor(x0 / VOXEL_M)) >= vgI0_ && int(std::floor(x1 / VOXEL_M)) <= vgI1_ &&
               int(std::floor(z0 / VOXEL_M)) >= vgJ0_ && int(std::floor(z1 / VOXEL_M)) <= vgJ1_;
    }
    int vgI0_ = 0, vgJ0_ = 0, vgI1_ = -1, vgJ1_ = -1;
    // -- A TREE ON ITS HINGE IS NOT IN ITS OWN STUMP (Jolt only -- user 2026-11-26: "the tree seems to 'reset' the moment
    // it gets severed. like it 'jumps'" / "the tree tilts slightly then stops"). The stump's carved voxels go in every
    // window exactly; the fallen part's collider is coarser, so where the axe's notch interlocks them the two overlapped:
    // the solver shoved the trunk out of its stump on its first step (the jump) and it jammed there a few degrees over.
    // The hinge carries it, so these streamed trees' own stumps are left out of every window from the cut until the wood
    // tears (77 degrees) or it breaks -- then they are back, for the butt to slide off. {stream handle, band slot}: the
    // window knows a tree by its SLOT (Solid::decorSlot), the body by its handle (Debris::srcSlot) -- the first cut kept
    // handles only and never matched a window's tree: the stump stayed in, and a tree with no push stuck at 3 degrees
    std::vector<std::pair<int, int>> joltOwnStumpOff_;

    // WHERE THE HOLES ARE, for anything that has to ask outside this class.
    //
    // The swing ray is the caller that made this necessary: it lives in
    // render/helditem.h, marches the ground itself, and was doing it against
    // the generator alone -- so it could not see a pit the player had just dug.
    // It takes this through WalkWorld now and reads it with TerrainProbe.
    //
    // CONST, AND THAT IS THE WHOLE CONTRACT. Carving goes through dig() so the
    // re-mesh and the physics rebuild cannot be skipped; this hands out the
    // right to LOOK and nothing else.
    const EditStore &editStore() const { return edits_; }

    // Is there ground at this voxel right now -- generated, then edited.
    // The one place anything asks that question, so nothing can disagree
    // about where the holes are.
    //
    // THE ANSWER MOVED to TerrainProbe (scene/voxelworld.h) when the swing ray
    // needed it too and could not reach into this class for it. This keeps the
    // signature its callers were written against and delegates, so there is
    // still one implementation and the sentence above is still true.
    bool terrainSolidAt(int i, int j, int y, TerrainMemo &memo) const {
        TerrainProbe probe(&terrain, &edits_, memo);
        return probe.solid(i, j, y);
    }

    // THE ANSWER MOVED to TerrainProbe, the same way terrainSolidAt's did and
    // for the same reason: the player walks on this now and render/player.h
    // cannot reach into this class. One implementation, so the floor the body
    // stands on and the floor the mesher draws cannot disagree about a hole.
    int terrainTopAt(int i, int j, TerrainMemo &memo) const {
        TerrainProbe probe(&terrain, &edits_, memo);
        return probe.topVox(i, j);
    }
    // ...AS A LOOSE BODY'S WINDOW LAYS IT (user 2026-10-13: "clean up the physics on the rocks"): the ground without
    // the boulders' tops the walk stands on (VoxelTerrain::bodyGroundTopVox) -- the window holds the boulders
    // themselves; their tops as a metre-deep floor box were born inside a rock's cut-off top and held it in the air
    // ...a body's floor in metres from height y: a cave's under it (bodyCaveTopVox) where there is one, else `terrainAt`'s
    // (updateDebris' backstop -- the column's ground in a cave is the hillside over it, and lifted chips onto nothing)
    float caveOrTerrainM(float x, float y, float z, const std::function<float(float, float)> &terrainAt) const {
        if (terrain.bodyCaveTopVox) {
            const int c = terrain.bodyCaveTopVox(int(std::floor(x / VOXEL_M)), int(std::floor(z / VOXEL_M)), int(std::floor(y / VOXEL_M)));
            if (c != INT_MIN) return float(c + 1) * VOXEL_M;
        }
        return terrainAt(x, z);
    }
    // (yVox: the body's height, when it is known -- in a cave the floor is the one under it, VoxelTerrain::bodyCaveTopVox)
    int bodyTerrainTopAt(int i, int j, TerrainMemo &memo, int yVox = INT_MIN) const {
        if (yVox != INT_MIN && terrain.bodyCaveTopVox && !level_) {
            const int c = terrain.bodyCaveTopVox(i, j, yVox);
            if (c != INT_MIN) return c;
        }
        return terrain.bodyGroundTopVox ? terrain.bodyGroundTopVox(i, j) : terrainTopAt(i, j, memo);
    }

    // -----------------------------------------------------------------------
    // ...AND WHETHER THIS PLACEMENT STILL HAS ANY OF IT UNDER IT.
    //
    // Every column the model's own row zero stands on, against the ground as it
    // is now. ONE column still holding it up is enough -- so the loop is an
    // early-out, and in the ordinary case where the player has dug a hole
    // beside a boulder rather than under it, it costs one lookup.
    //
    // The expensive path is the one where the answer is "nothing", and that is
    // the path where the model is about to become a rigid body anyway.
    // -----------------------------------------------------------------------
    bool standsOnNothing(const Solid &s) const {
        if (!s.vol || s.msx <= 0 || s.msz <= 0) return false;
        TerrainMemo memo;
        const float need = s.baseY - kUndermineTolM;
        for (int mz = 0; mz < s.msz; ++mz)
            for (int mx = 0; mx < s.msx; ++mx) {
                if (s.vol[size_t(mx) + size_t(mz) * size_t(s.msx)] == mat::AIR) continue;
                float wx = 0.0f, wz = 0.0f;
                solidWorldSpace(s, (float(mx) + 0.5f) * VOXEL_M, (float(mz) + 0.5f) * VOXEL_M, &wx,
                                &wz);
                const int top = terrainTopAt(int(std::floor(wx / VOXEL_M)),
                                             int(std::floor(wz / VOXEL_M)), memo);
                if (float(top + 1) * VOXEL_M >= need) return false;   // still standing on this
            }
        return true;
    }

    // -----------------------------------------------------------------------
    // DIG THE GROUND OUT FROM UNDER SOMETHING AND IT COMES DOWN.
    //
    // The sever fill answers what a carve left standing on nothing WITHIN one
    // model, and it seeds from that model's own bottom row -- which quietly
    // assumes there is ground under that row. Dig the ground away and the
    // assumption is false, and nothing anywhere asked: MEASURED with
    // float_probe, digging a metre out from under forty trees left forty of
    // them hanging, the worst by a full metre, and thirty of thirty-seven
    // boulders. The model's own rule cannot fire, because the dig never touched
    // its voxels.
    //
    // So a terrain dig asks the placements around it, and any that have nothing
    // left under them fall as one body -- the same path a felled tree takes,
    // with the sever step skipped because there is no stump to leave.
    //
    // ALL OF IT OR NONE. A half-undermined boulder should lean and topple, and
    // this does not do that: it waits until the last column under the model has
    // gone. That is the conservative direction -- a rock stands a little longer
    // than it might -- and toppling wants a contact model this does not have.
    // -----------------------------------------------------------------------
    bool dropUndermined(Physics &ph, const Vec3 &at, double nowMs) {
        if (!ph.available()) return false;
        collidersNear(at, kUndermineReachM, &underSolids_);
        bool any = false;
        for (const Solid &s : underSolids_) {
            if (s.decorSlot < 0 || s.modelKind < 0 || !s.vol) continue;
            if (fellSlots_.count({s.ownerChunk, int(s.decorSlot)})) continue;   // already down
            if (!standsOnNothing(s)) continue;
            if (fellTree(ph, s, Vec3{0.0f, 0.0f, 0.0f}, nowMs, true)) any = true;
        }
        return any;
    }

    // -----------------------------------------------------------------------
    // ...AND THE SCATTER THE BITE LEFT IN THE AIR.
    //
    // (user 2026-09-14: "flowers are still floating sometimes. investigate and
    // fix this.")
    //
    // WHY dropUndermined NEVER SAW THEM. That function walks `c.solids`, and a
    // flower is not in it -- adoptMany pushes a Solid only for placements that
    // are NOT walkThrough, which is kinds 0, 1 and 3. Flowers (2), cones (4)
    // and hives (5) are drawn and walked through, so they have no collider, so
    // they are invisible to every query built on colliders. A mushroom falls
    // when you dig under it and the flower beside it does not, and the reason
    // is a list it was never on.
    //
    // KINDS 2 AND 4 ONLY. The mushroom is a solid and dropUndermined already
    // has it; running both over the same placement would fell it twice. A hive
    // hangs in a crown and is dropped with its tree by dropHangers.
    //
    // IT FALLS RATHER THAN VANISHING, which is the house rule: anything
    // severable from the static grid falls. The body is built from the
    // template's own voxels -- the same route a killed animal's corpse takes --
    // so what lands is the flower, in its own colours.
    //
    // PERMANENT, via fellSlots_. Chunk decor is regenerated from the scatter on
    // every adopt (see reapplyDamage), so a flower that is merely masked off
    // stands straight back up the next time the chunk comes back.
    // -----------------------------------------------------------------------
    // Set by --soil-test while it is asking why a flower did not fall.
    bool undermineLog = false;
    int dropScatterUndermined(Physics &ph, const Vec3 &at, float radiusM, double nowMs);

    // withToolOnly: include the bushes (Solid::toolOnly) -- only the player's
    // own WalkWorld asks, so its swing can hit them; its movement skips them.
    void collidersNear(Vec3 p, float reach, std::vector<Solid> *out, bool withToolOnly = false) const;

    // -----------------------------------------------------------------------
    // A COLLIDER WITH NOTHING DRAWN AT IT -- the invisible barrier check.
    //
    // (user 2026-09-22: "still when cutting down a tree, Im getting invisible
    //  barriers to the player".)
    //
    // THE PLAYER WALKS INTO `Solid`s AND NOTHING ELSE. collidersNear gathers
    // them out of the chunks and collide.h tests them; debris bodies are not in
    // that list at any point, so a barrier the player can feel and not see is a
    // Solid whose instance is no longer drawn. That is one comparison, and it
    // is exactly what this reports.
    //
    // dropSolid is what SHOULD have zeroed it -- it sets hx/hz to zero and the
    // pointers to null -- so anything this finds is a slot that was hidden
    // down one path and released down another.
    //
    // A DIAGNOSTIC, NOT A FIX. It names the slot, so the next question is which
    // code path hid the instance without dropping its collider.
    // -----------------------------------------------------------------------
    int ghostColliders(bool verbose);

    // -----------------------------------------------------------------------
    // WHERE THE DECOR OF ONE KIND IS, near a point.
    //
    // collidersNear's sibling, and it exists because a bee has to be able to
    // find a beehive and a flower. Both are PLACEMENTS rather than colliders --
    // a hive hangs several metres up in a crown and a flower is walked through,
    // so neither is in `solids` -- but every placement is recorded in decorAt
    // with its kind and where it stands, which is exactly the question.
    //
    // A HIDDEN SLOT IS NOT THERE. dropHangers clears the instance mask of a
    // hive whose tree has been felled, and fellSlots_ keeps it clear across a
    // re-adopt; asking decorAt alone would send bees to a hive that is on the
    // ground in pieces. The mask is the one place that knows.
    //
    // THE POSITION IS THE TRANSFORM'S, WHICH IS A CORNER. See World::place and
    // the three times that has bitten in this project -- a caller that wants
    // the middle of the thing has to say so itself, because decorAt does not
    // carry the model and cannot know how big it is.
    // -----------------------------------------------------------------------
    void decorNear(int kind, Vec3 p, float reach, std::vector<Vec3> *out) const;

    // -----------------------------------------------------------------------
    // THE NEAREST APPLE, OR THE NEAREST ORANGE.
    //
    // (user 2026-09-19: "give me a /locate apple command along with the orange
    // too" -- "teleports me to the nearest apple".)
    //
    // decorNear's sibling rather than a call to decorNear, and the two
    // differences are both about a fruit in particular:
    //
    //   * KIND 6 IS BOTH FRUITS. Which one it is lives in DecorAt::index --
    //     0 apple, 1 orange, loadFruit's own order, the same number
    //     takeFruitAlong returns and pickFruit turns into a kit slot. decorNear
    //     filters on the kind alone, so asking it would answer "an apple or an
    //     orange, whichever is nearer", which is not the question.
    //   * decorNear ANSWERS WITH THE CORNER, which its own note warns about.
    //     /locate AIMS at what it finds, and a fruit is 40 cm hanging in a
    //     crown: the corner puts the crosshair off its edge and, worse, at its
    //     BASE, which is a metre of leaves. The same fix takeFruitAlong makes
    //     -- midX/midZ, and half the model up.
    //
    // XZ ONLY, like every nearest() the life tables call: a fruit eight metres
    // up the tree you are standing under must not rank behind one at head
    // height across the clearing.
    //
    // A PICKED FRUIT IS NOT THERE. takeFruitAlong clears the instance mask and
    // hiddenScatter_ keeps it clear across a re-mesh, so the mask is the one
    // place that knows -- exactly as it is for a felled tree's hive above.
    // -----------------------------------------------------------------------
    bool nearestFruit(int index, const Vec3 &p, float reach, Vec3 *at) const;


    void reloadWorld();



    void primeBlocking(Vec3 camPos) {
        beginPrime(camPos);
        finishPrime(camPos);
    }
    // THE PRIME: nothing streams in since the terrain went (2026-10-09) -- one
    // pass of update for the compactions, then the top level
    bool primeBudgeted(Vec3 camPos, double maxMs) {
        (void)maxMs;
        update(camPos, 0, false);
        drainCompactions(true);
        rebuildTlas();
        return true;
    }
    // THE TREE BAND (world/treestream.h): one slot a tree, a region's trees in
    // one block; model -1 is an empty slot. Laid into the top level after the
    // moving bands at the next rebuild, which this asks for.
    struct TreeSlot {
        int model = -1;           // in flyers_
        uint8_t turn = 0;         // quarter turns about y
        float x = 0, y = 0, z = 0;   // the model's corner, LOCAL metres
        // A FAR TREE STANDING FOR THE ONES LEFT OUT (user 2026-11-13: "your still painting the distance moutains green
        // instead of filling it with trees"): a thinned region draws every 2^wide-th of its trees (TreeStream::treeStepAt)
        // -- one in 8 at 9 km, one in 32 at 18 -- and the slope between them was the painted floor. The one drawn is as
        // WIDE as the crowns it stands for cover together (2^(wide/2), at most 8x) and a little taller: the canopy's
        // cover is kept, in trees. 0: as it is. x and z are the corner of the model so scaled (TreeStream::fill)
        uint8_t wide = 0;
        // (`wide` in QUARTER halvings since 2026-11-21 -- TreeStream::kThinLevels: the kept trees widen as smoothly as they thin)
        // (...AND A LITTLE PAST THE CROWNS' OWN COVER -- user 2026-11-24, a shot from the jet: "theres still sparseness at a
        //  distance ... should you double the tree detail distance?" -- no room for that on a 12 GB card; the kept trees
        //  spread instead: kFarWideK of a halving a step (0.5 is their cover exactly). V2_FAR_WIDE_K: the exponent)
        static float farWideK() {
            static const float k = std::getenv("V2_FAR_WIDE_K") ? float(std::atof(std::getenv("V2_FAR_WIDE_K"))) : 0.75f;   // (0.5 = the crowns' cover exactly, as before 11-24)
            return k;
        }
        static float wideXZ(int b) { return b <= 0 ? 1.0f : std::min(8.0f, std::pow(2.0f, farWideK() * float(b) / 4.0f)); }
        static float wideY(int b) { return b <= 0 ? 1.0f : std::min(1.6f, 1.0f + 0.12f * float(b) / 4.0f); }
    };
    // THE SLOTS CHANGED: [first, end) ranges of them (all of them when `all`).
    // Each slot is its own instance at a fixed place in the band, kept between
    // rebuilds -- only what changed is written and uploaded (see world_tlas.cpp).
    // `soft`: nothing in `dirty` moved far (the swaying grass re-picked, a crown kit opened or
    // closed) -- with V2_BAND_REFIT on, the slots go straight into the live band and the frame's
    // refit takes them; a full rebuild is still taken, at most every kSoftRebuildFrames
    // A RE-BASE, AND ONLY THAT (2026-11-13, the frame-budget pass: the 4 km re-base sent the whole band through setTreeBand
    // -- every slot copied, scanned and written again, 78-107 ms): every tree moved by the same (dx, dz) and nothing else
    // about it changed, so the band's positions, its descs, the near copies and the near set's anchor are shifted where
    // they are (on every core), the descs alone go up, and the far structure is built. False: not taken (no band yet, or
    // V2_REBASE_OLD=1) -- the caller sends the band whole, as before
    bool rebaseTreeBand(float dx, float dz, const std::vector<std::pair<uint32_t, uint32_t>> *ranges = nullptr);
    void setTreeBand(const std::vector<TreeSlot> &slots, const std::vector<std::pair<int, int>> &dirty, bool all,
                     bool soft = false);
    // THE GRASS BLADES' MODELS (TreeStream's swaying grass): their slots carry treeFlags bit 8, so the snow that lies
    // passes over them (Hit::blade). Marked once, at load.
    void markGrassModel(int m) {
        if (m < 0) return;
        if (grassModelFlag_.size() <= size_t(m)) grassModelFlag_.resize(size_t(m) + 1, 0);
        grassModelFlag_[size_t(m)] = 1;
    }
    // the tree band's slots [a, b) copied into the LIVE instance buffers (false: no live band)
    bool putTreeRangeLive(size_t a, size_t b);
    // A TREE-BAND SLOT THAT WALKED (the lake bed's crabs, user 2026-12-01: "the crabs ... are glitching out"): its
    // travel since the last frame -- moves[i] = (slot, metres) -- into its instance's prevOffset, so its motion vector
    // carries the step (setTreeBand writes every slot it is given as standing still). Slots in `stop` are zeroed --
    // the ones that moved last frame and not this one. Sent live, run by run
    void setTreeMotion(const std::vector<std::pair<int, float3>> &moves, const std::vector<int> &stop);
    // THE TREES SWAY (Lake Tahoe, 2026-10-10, user: "can you also port v1.6 wind from nvidia
    // flow"): slot slots[i] leans (lx[i], lz[i]) metres for every metre up -- a shear from its
    // base, smooth (the rule: wind sway is smooth), its motion since the last call sent as the
    // instance's `flap` so Ray Reconstruction reprojects the crown, not the ground under it.
    // Uploaded straight into the live band, ahead of the frame's refit (TreeStream::sway).
    // ...and a crown PIECE also moves (ox[i], oz[i]) metres whole (TreeStream's kits): sent as
    // prevOffset, its shift since the last call
    void swayTrees(const std::vector<int> &slots, const std::vector<float> &lx, const std::vector<float> &lz,
                   const std::vector<float> &ox, const std::vector<float> &oz);
    // THE GROUND BAND (world/groundmesh.h): one instance a tile of the ground
    // mesh, under kMaskGround, after the tree band. Rewritten whole on a change
    // (a few hundred instances); the next rebuild lays it in.
    struct GroundInst {
        int slot = 0;            // its slot in GroundMesh::verts (the shader's triOffset)
        uint64_t blas = 0;       // its structure's address
        float x = 0, z = 0;      // the tile's corner, LOCAL metres
    };
    void setGroundBand(const std::vector<GroundInst> &band);
    // THE STREAMED GROUND'S DIG (ClipGround::dig, set by the app): World::dig asks it
    std::function<size_t(const Vec3 &, int)> groundDig;
    // ...ITS HOE AND ITS SEEDS (ClipGround::till / plant): World::till and World::plantAt ask them
    std::function<size_t(const Vec3 &, int)> groundTill;
    std::function<size_t(const Vec3 &, int, bool)> groundPlant;
    std::function<void(std::vector<Vec3> *)> groundTillRevert;   // ClipGround::tillRevert (and the grass back)
    size_t treeInstances() const { return treeDrawn_; }
    void beginPrime(Vec3 camPos) {
        primingBlocking_ = true;
        update(camPos, 0, false);
        primingBlocking_ = false;
    }
    void finishPrime(Vec3 camPos);

  private:
    // -- what the streaming pipeline is made of --------------------------------
    // Declared here rather than beside the code that uses them, because the
    // member block below names them and a member declaration cannot look ahead.

    // One recorded build and everything it borrowed to get recorded.
    struct Staged {
        ref<Buffer> verts, idx, scratch, uncompacted;
        ref<RtAccelerationStructure> as;
        uint64_t uncompactedSize = 0;
        // set when `uncompacted` is a range of an AsSlabHeap slab -- a loose
        // build's result, see recordBuild's ownResult
        std::shared_ptr<AsRange> range;
        uint64_t uncompactedOff = 0;
        // THE INPUTS MAY BE RANGES OF THE TWO RINGS -- see recordBuild. Then the
        // buffers above are the rings' own, offsets say where, and the pools
        // are never handed them back.
        uint64_t vertsOff = 0, idxOff = 0, scratchOff = 0;
        bool inputsInRing = false, scratchInRing = false;
        uint32_t query = 0;
        // THE COMPACTED SIZE WAS EMITTED INTO THE GROUP'S READBACK -- see
        // emitCompactedSize. False when the emit could not get the native list;
        // finishCompact then clones at full size rather than read a slot that
        // nothing wrote.
        bool sizeKnown = false;
    };

    // A structure that is built and in use, but not yet compacted.
    struct PendingCompact {
        Staged staged;
        long long key = 0;       // the chunk to hand the compacted structure to
        bool farRing = false;    // ...in far_ rather than chunks_
        int horizonSub = -1;     // ...or sub-mesh `horizonSub` of horizon_[key]
        int part = 0;            // ...a chunk's ground (0) or its grass blades (1) -- see Chunk::grassBlas
        Blas *direct = nullptr;  // ...or, at load time, this Blas
        // ...or a held model, by index, REBUILT WHILE THE GAME RAN. See
        // recordHeldBuild. The generation is what makes that safe: the same
        // index can be rebuilt again before this compaction lands, and handing
        // a slot the compacted form of geometry it no longer has would put the
        // model back a version. A stale one is dropped instead.
        int held = -1;
        uint32_t heldGen = 0;
        // ...or a flyer, by index, loaded inside a batch -- see beginFlyerBatch.
        int flyer = -1;
        // ...or a level block (World::meshLevelBlock, live), by index and generation -- the held model's way: a block
        // re-meshed again before this lands has a newer generation, and the stale compaction is dropped
        int levelBlock = -1;
        uint32_t levelGen = 0;
    };

    // A key no chunk can have, for a build whose compacted form nobody wants.
    static constexpr long long kNoOwner = (-9223372036854775807LL - 1);

    // One generation: the builds that share a size buffer, and the fence value
    // by which all of them have run.
    struct CompactGroup {
        // -- WHERE ITS COMPACTED SIZES LAND, READ WITHOUT A WAIT ----------------
        //
        // See emitCompactedSize. sizeGpu is written by the device, one uint64 a
        // build; sizeCpu is its readback copy, recorded in the same command
        // list, mapped by the drain once the fence says the group is done.
        ref<Buffer> sizeGpu, sizeCpu;
        // VULKAN (2026-10-17): its compacted sizes come from a query pool, written by the build itself and
        // copied into sizeGpu -- the slot emitCompactedSize's D3D12 call writes directly. One per group,
        // recycled with the buffers and reset only then, when the GPU is done with every query in it.
        ref<Falcor::RtAccelerationStructurePostBuildInfoPool> vkPool;
        std::vector<PendingCompact> items;
        uint64_t epoch = 0;    // highest epoch any item was recorded under
        uint64_t opened = 0;   // the epoch it started, so age can close it
        bool sealed = false;
        bool inputsFreed = false;  // vertices, indices and scratch handed back
        // HOW MANY OF ITS ITEMS ARE ALREADY COMPACTED. A generation is drained
        // a few items at a time now rather than whole -- see the budget in
        // drainCompactions -- so it has to remember where it got to.
        size_t next = 0;
    };

    // How many builds share a group, and how many epochs an unfilled one may
    // stay open before it is sealed and becomes eligible to be read.
    static constexpr size_t kGroupSize = 16;
    // ...and how many of them one ordinary frame will compact. See
    // drainCompactions for why this is counted in builds.
    // TWO, not four: four still left 12 to 14 ms on a frame, because each
    // build cost a blocking size readback. Two halves that again and still
    // drains fifteen builds a second against a mesher that delivers two.
    // (The readback stopped being a wait on 2026-09-23 -- see
    // emitCompactedSize. What is left per build is a buffer creation and a
    // structure copy, 3-4 ms, which is what two a frame still protects.)
    static constexpr int kDrainPerFrame = 2;
    static constexpr uint64_t kGroupAge = 6;

    // HOW MUCH UNCOMPACTED STRUCTURE IS WORTH HOLDING RATHER THAN STALLING FOR.
    //
    // Reading a compacted size USED TO cost a device drain -- Falcor's query
    // pool flushes on its first read and there is no way to ask it not to --
    // and a drain waits for the frame currently on the GPU. (It no longer does:
    // see emitCompactedSize. The budget stays, because a compaction is still a
    // buffer and a structure copy per build.) Measured at about eleven
    // milliseconds a time, which is a whole frame, and doing it every eight
    // chunks was 3.7 seconds of a 5.6-second streaming cost on a long flight:
    // once the buffer allocations were fixed, THIS became the stutter.
    //
    // So compaction stopped being scheduled and became opportunistic. It
    // happens when the streamer has nothing else to do -- which in a game is
    // most of the time, because people stop and look at things -- and otherwise
    // only when the uncompacted structures have piled up this far. Sprinting in
    // a straight line for a minute is the case that pays, and it pays in memory
    // instead of in frames.
    static constexpr size_t kUncompactedBudget = size_t(320) << 20;
    // -- ...AND THE VALVE DRAINS A BOUNDED AMOUNT --------------------------
    //
    // (user 2026-09-30: "the hitching is currently really bad".) Its plain
    // drain had no cap: on a 25 m/s walk it compacted every finished group
    // on one frame -- 53 ms and 38 ms frames, "drain" all of them, with the
    // forced count unchanged (so not a GPU wait at all). It now compacts
    // kValveDrainItems a call, the way the per-frame drain always has, and
    // blocks only once the uncompacted memory is kValveHardOver past the
    // budget -- sustained flight, where the old valve would have blocked too.
    static constexpr int kValveDrainItems = 8;
    static constexpr size_t kValveHardOver = size_t(256) << 20;
    static constexpr size_t kRawPoolCap = size_t(512) << 20;   // see rawPool_.trimToBytes in update

    // How many epochs a pooled buffer may sit unwanted before it is released.
    // An epoch is a frame that recorded something, so this is a few seconds of
    // walking -- long enough that crossing a chunk boundary never re-allocates,
    // short enough that standing still gives the prime's peak back.
    static constexpr uint64_t kPoolIdle = 240;

    ref<Device> device_;
    RenderContext *ctx_ = nullptr;
    std::vector<TreeSlot> treeSlots_;   // see setTreeBand
    size_t treeDrawn_ = 0;
    // THE TREE BAND, KEPT (2026-10-09, "double the tree render distance": ~4x
    // the trees, and listing + uploading every one on every rebuild was ~26 ns
    // + 112 bytes a tree -- 10-17 ms at 300k). Slot s is instance treeBase_ + s.
    std::vector<RtInstanceDesc> treeDescs_;
    std::vector<V6Instance> treeInfos_;
    std::vector<std::pair<int, int>> treeDirty_;   // slot ranges written since the last upload
    bool treeUpAll_ = true;                       // ...or all of them
    bool treeDescsAll_ = false;                   // ...or every desc, the infos as they are (a re-base -- rebaseTreeBand)
    int treeBase_ = -1;                           // the band's first instance at the last upload
    // THE BAND PACKED (2026-10-11, the perf pass): the top level is built over the RUNS of the band
    // that hold something, not its every slot -- each pool (pieces, grass, flowers, shrubs) is sized
    // for its worst case and mostly empty. A slot's instance ID (its info) stays treeBase_ + slot;
    // its desc sits at treeBase_ + treePos_[slot] (-1: not in the top level). V2_TLAS_PACK=0: off.
    // ...KEPT WHERE THEY ARE (user 2026-10-28: "when flying over the last map in colorado, it was very laggy"): a run
    // found since the last build goes on the END of the packed descs, a run gone empty stays (a hole of mask-0 descs)
    // -- re-packing in slot order shifted every desc after the first change, and flying (fills and frees every frame)
    // that was the whole band up every rebuild, ~600k descs, 3.2 ms of the main thread. Packed afresh only when the
    // holes pass a quarter of it.
    std::vector<std::pair<uint32_t, uint32_t>> treeRuns_;   // [a, b) slot runs in the top level, in slot order
    std::vector<int32_t> treePos_;
    std::vector<uint8_t> treeLive_;               // per slot: drawn (writeTreeSlot keeps it)
    size_t treeLiveN_ = 0;                        // ...how many
    std::vector<uint32_t> treeUncovered_;         // slots drawn since the last build that no run holds
    // -- see beginFlyerDefer --
    struct PendingFlyer {
        VoxAsset a;
        std::vector<uint8_t> ids;
        std::vector<std::pair<uint8_t, MaterialLook>> priv;
        bool keepVoxels = false;
        std::string what;
    };
    bool flyerDefer_ = false;
    std::unordered_map<const VoxModel *, VoxAsset> flyerPre_;
    std::unordered_map<const VoxModel *, std::vector<uint32_t>> flyerPreCount_;   // ...and each one's colour count
    std::vector<PendingFlyer> flyerPending_;
    int finishFlyer(VoxAsset &a, const VoxMesh &mesh, std::vector<std::pair<uint8_t, MaterialLook>> &&priv, bool keepVoxels,
                    const std::string &what, const std::vector<uint8_t> &ids);
    uint32_t treePacked_ = 0;                     // descs the runs hold (the near band's: see the split below)
    // -- THE TOP LEVEL IN TWO (2026-11-12 night, user: "THE GAME IS running terrible. pursue deep optimizations" -> "go
    //    ahead and implement bullet points 1 and 2") ------------------------------------------------------------------
    // The one structure held every tree and was UPDATED every frame for the few things that move: ~2 ms of GPU at a
    // million instances, 57 ms at 4.6 M -- the cost of a tree was paid every frame for good. Now two:
    //   * tlas_ (gScene): the moving bands, the ground mesh, the band's near layers (grass, flowers, shrubs, rocks),
    //     and a COPY of each tree within kNearR + kNearPad of an anchor near the eye, leaning as the wind has it --
    //     updated every frame as before, a tenth the size;
    //   * tlasFar_ (gSceneFar): EVERY tree of the tree layer -- slots [farLo_, farHi_) -- standing straight, built
    //     only when one of them changes (a region in or out, a tree worked). Never because the eye moved: the rays
    //     themselves leave out a HOLE in it, the upright cylinder of kNearR round the anchor (farHole -> the shaders'
    //     farSpans), where the copies stand instead. The pad is a crown's reach: a tree just outside the hole whose
    //     boughs lean into it is in both, the same shape in the same place.
    //     A TREE THAT CHANGED SINCE THAT BUILD IS DRAWN RIGHT WITHOUT ONE (farStaleMark_): what the structure holds of
    //     it is passed through by the rays -- its info carries kTreeFarStale, which only gSceneFar's queries read -- and
    //     the tree as it is now stands as a copy in tlas_, wherever it is (the gap holds kNearCap; a region streaming
    //     in is more than that, and waits). So nothing forces a build in the frame it happens: one is taken farEvery
    //     frames apart while trees wait undrawn, kFarLazyFrames apart while all that changed is drawn right. A slot
    //     written back to what was built (a crown kit opening and closing as the eye passes) is forgotten.
    // instanceDescBuf_: [prefix][ground, kGroundCap][the near trees' copies, kNearCap][the near band, packed];
    // farDescBuf_: the tree layer, packed on its own. A tree slot's desc in treeDescs_ is its FAR view -- upright, no
    // lean (the copy gets the lean, uploadNearCopies). A slot's instance ID (its info) is treeBase_ + slot in both.
    // V2_TLAS_SPLIT=0: no far range -- everything in tlas_, as before.
    // (kNearCap: the copies' gap; kForceBuild copies standing for changed far trees, or kStaleNow far instances marked
    //  stale -- a re-base marks them all -- build the far structure that frame. See the crash, 11-13, split_fix2)
    static constexpr int kGroundCap = 1024, kNearCap = 131072, kForceBuild = 65536, kStaleNow = 65536, kFarLazyFrames = 3600;
    static constexpr uint32_t kTreeFarStale = 32u;   // V6Instance::treeFlags: its instance in gSceneFar is not it any more
    static constexpr float kNearR = 300.0f, kNearPad = 16.0f, kNearHyst = 96.0f, kFarSoftM = 1500.0f;   // (a lean lasts to 170 m from the eye: 170 + 96 + a crown < 300)
    int farLo_ = 0, farHi_ = 0;
    uint32_t packedB_ = 0;                        // the far band's descs
    uint32_t bandDescBase_ = 0, tlasN0_ = 0;      // the near band's first desc; the prefix's length at the last build
    ref<Buffer> farDescBuf_, tlasFarBuffer_, tlasFarScratch_;
    ref<RtAccelerationStructure> tlasFar_;
    std::vector<uint8_t> nearMask_, nearIn_;      // per slot: its mask while it has a copy; listed in nearList_ (to look at)
    std::vector<uint32_t> nearList_;              // slots whose copy may have changed since the last upload
    std::vector<int32_t> nearPos_;                // per slot: its copy's place in the gap (-1 none)
    std::vector<uint32_t> nearSlotAt_, nearFreeIdx_, nearDirty_;   // per place: its slot (~0u free); free places; places to upload
    std::vector<RtInstanceDesc> nearMirror_;      // the gap as uploaded
    uint32_t nearHigh_ = 0;                       // places ever used (the free ones below it in nearFreeIdx_)
    uint64_t nearFillAs_ = 0;                     // the structure the gap's reservations name
    size_t nearSeenN_ = 0;                        // the band's length at the last upload
    uint32_t nearUsed_ = 0, farCount_ = 0, farBuiltN_ = 0, farReserve_ = 0;
    uint32_t farBufFor_ = 0;                      // the instances tlasFarBuffer_/tlasFarScratch_ were sized for (buildFarTlas)
    bool nearGapClean_ = false, reanchorPending_ = false;
    float anchorX_ = 1e30f, anchorZ_ = 1e30f, eyeX_ = 0.0f, eyeZ_ = 0.0f;
    std::atomic<bool> farNow_{true}, farSoft_{false}, farLazy_{false};   // a build: now; trees wait undrawn; trees changed, drawn right
    std::atomic<int> forcedN_{0};                             // copies in tlas_ that stand for a changed far tree
    std::atomic<int> staleN_{0};                              // far instances marked stale since the last far build
    // GHOSTS (2026-11-13, "they unload and load again"): a far tree that went, out past kFarSoftM, is LEFT AS BUILT -- its
    // slot's desc, info and live mark untouched, so the far structure goes on drawing it -- until the next far build
    // writes the slot as it now is (finalizeFarGhosts, first thing in that build's frame). The trees that came in its
    // place wait for the same build: the swap is one frame. TreeStream holds the freed block back until then (farBuilds)
    std::vector<uint8_t> farGhost_;                           // per slot: 1 = a ghost
    std::vector<uint32_t> farGhosts_;                         // ...listed
    uint32_t farBuildCount_ = 0;
    // -- THE FAR BUILD IN THE BACKGROUND (user 2026-11-23: the hitch push -> "yes") ---------------------------------------
    // A far build was ~33 ms of GPU in the frame it ran (2.6 M instances on the 4070), every 1.2-2 s while far regions
    // streamed in -- THE hitch after a flight. Now it is built on a D3D12 COMPUTE QUEUE into the OTHER of two far
    // structures while the frames go on tracing the one bound; swapped in the frame its fence says it is done:
    //   * the request (farAsyncRequest, the build's frame R): the far descs as uploaded this frame are its input; the
    //     ghosts written (finalizeFarGhosts) keep their OLD infos on the GPU (farHeldInfo_) and the marks of what changed
    //     since the last build stay (farReqMarked_) -- the bound structure still draws what it was built with;
    //   * the kick (farAsyncKick, the next frame's top): the graphics queue signals the frame R work, the compute queue
    //     waits on it, builds, signals its own fence;
    //   * in flight: the far descs' uploads wait (farDescPending_); a far slot whose desc changes is remembered with its
    //     desc as built (farTouched_, farReqDesc_);
    //   * the swap (farAsyncPoll -> farAsyncSwap): bound, the held infos up, the marks taken again against the new build,
    //     the copies that stood for built trees let go, the far build counted (TreeStream's ghost blocks free).
    // A forced build (farNow_: a re-base, the instance IDs moved, the copies' gap full) waits for one in flight and is
    // built at once, as before. Each far structure holds farAsyncCap_ (V2_FAR_ASYNC_SHARE of the reserve's buffer,
    // TreeStream thins to it). V2_FAR_ASYNC=0 (or Vulkan): one structure, built in the frame, as before.
    struct FarAsync;                                          // (world_tlas.cpp: the compute queue, its list, its fence)
    ref<Buffer> tlasFarBufs_[2];
    ref<RtAccelerationStructure> tlasFarAs_[2];
    int farCur_ = 0;                                          // the one bound (tlasFar_ / tlasFarBuffer_)
    uint64_t farFreeAt_[2] = {0, 0};                          // a structure is free to build into once deviceDone_ >= it
    bool farNeedSignal_ = false;                              // (frameMark signals the epoch the old one waits on)
    bool farInFlight_ = false, farKickPending_ = false, farGhostNow_ = false;
    int farTarget_ = -1;
    uint32_t farFlightCnt_ = 0, farAsyncCap_ = 0;
    uint64_t farFlightIdx_ = 0;                               // (the in-flight build's number, its fence value)
    uint64_t farFlightFrame_ = 0;                             // (the frame it was asked for in)
    ref<Buffer> farFlightDesc_, farFlightScratch_;            // (held while the compute queue reads/writes them)
    std::vector<uint32_t> farReqMarked_;                      // slots marked (farStaleMark_ != 0) at the request
    std::vector<uint8_t> farTouched_;                         // per slot: its far desc changed in flight
    std::vector<uint32_t> farTouchedList_;
    std::unordered_map<uint32_t, RtInstanceDesc> farReqDesc_; // ...its desc at the request (the build's)
    std::vector<std::pair<uint32_t, V6Instance>> farHeldInfo_;// ghosts written at the request: their new info, at the swap
    std::vector<std::pair<uint32_t, uint32_t>> farDescPending_;   // far slot runs whose descs wait to go up
    std::vector<std::pair<uint32_t, uint32_t>> farDescOnly_;      // runs whose DESCS go up at the next rebuild, not their
                                                                  // infos (empty ghosts at a background build's request)
    uint64_t farAsyncBuilds_ = 0, farAsyncSync_ = 0;          // (counted for the profile line)
  public:
    uint64_t farBuildsDone() const { return farAsyncBuilds_ + farAsyncSync_ + uint64_t(prof_.tlasFarBuilds); }   // (V2_HITCH_LIVE)
    std::string benchBandWrite(int k);   // /bandbench -- the threaded write against one thread, same slots, and the same result?
  private:
    double farAsyncWaitMs_ = 0.0;
    bool farAsyncTried_ = false;
    void farAsyncInit();
    // (a build due THIS frame: forced (farNow_), or the ghosts written for it (farGhostNow_ -- may go to the background).
    //  A change in such a frame is not marked: the build takes it as it is)
    bool farDueNow() const { return farNow_ || farGhostNow_; }
    void uploadFarDescRuns(const std::vector<std::pair<uint32_t, uint32_t>> &runs);   // (a cancelled request's: now)
    bool farAsyncOn() const;                                  // V2_FAR_ASYNC and D3D12, and the queue made
    bool farAsyncCan(uint32_t cnt) const;                     // ...and this build may go there
    void farAsyncKick();
    bool farAsyncPoll(bool wait);
    void farAsyncSwap();
    void farAsyncCancel();
    void uploadInfoSlots(std::vector<uint32_t> &slots);       // treeInfos_ of these slots up, as runs
    // (LAST of these: destroyed first -- it waits for its build. shared_ptr: its deleter made where FarAsync is whole,
    //  world_tlas.cpp -- World is destroyed in units that never see it)
    std::shared_ptr<FarAsync> farAsync_;
    bool farDue() const {
        // (one in flight: only a forced build -- which waits for it first)
        if (farInFlight_) return bool(farNow_);
        if (!tlasFar_ || farNow_ || farGhostNow_) return true;
        const bool soft = farSoft_ && farFramesSince_ >= farEvery(), lazy = farLazy_ && farFramesSince_ >= kFarLazyFrames;
        if (!soft && !lazy) return false;
        // ...IN A FRAME WITH ROOM (platform/framebudget.h): one whose streaming slice is spent passes it on -- up to twice
        // the wait, then it is built anyway (2026-11-13, the hitch pass: a far build on a streaming frame was 19-75 ms)
        return !gFrameBudget.spent() || farFramesSince_ >= 2 * farEvery();
    }
    void finalizeFarGhosts();
    std::unordered_map<uint32_t, RtInstanceDesc> farStale_;   // slot -> its desc in the far structure as built (changed since, in the hole)
    std::vector<uint8_t> farStaleMark_;                       // per slot: 0 as built; 1 it came since (nothing built); 2 changed (in farStale_)
    std::mutex farStaleMx_;                                   // (writeTreeSlots writes on every core)
    static bool sameFarDesc(const RtInstanceDesc &a, const RtInstanceDesc &b) {
        if (a.instanceMask == 0 && b.instanceMask == 0) return true;   // (neither is drawn)
        return a.instanceMask == b.instanceMask && a.accelerationStructure == b.accelerationStructure &&
               std::memcmp(a.transform, b.transform, sizeof a.transform) == 0;
    }
    // (the wait between builds for trees that came: longer the more there are -- a build is ~11 ns an instance)
    // (MEASURED 2026-11-13, dia50 thinned: every ~85 frames a 1.4 M build was 107 builds a load and 8% hitches -- the far
    //  trees streaming in now come in batches, 4-10 s apart; nothing near waits on it: a change near you has its copy)
    // THE WAIT BETWEEN FAR BUILDS WHILE TREES WAIT UNDRAWN -- SECONDS, AND SHORTER THE MORE THERE ARE (user 2026-11-13, a video: a valley bare for seconds after a fast flight, then every tree at once): it was 240..600 FRAMES whatever waited -- 6 s at 40 fps, 13 s at the recorder's 19 -- and at 400 m/s 290-390 thousand trees stood loaded and undrawn. farWaitN_: the trees that came with no copy + the ghosts, since the last build; farFrameMs_: the frame, smoothed (refitTlas)
    // ...ONLY WHAT WOULD BE BARE IS URGENT (user 2026-11-24: "theres still some major hitching in the game"): every far build
    // is ~30-40 ms of GPU however little changed -- on the compute queue it still stretches the frame it shares to 55-75 ms
    // -- and after a flight they came every ~1.5 s for minutes, standing still: ~170 k trees "waiting" at each, nearly all
    // of them regions ALREADY DRAWN being filled in finer, and the ghosts (gone trees, still drawn) of the same. Neither
    // leaves anything bare, so they count in farRefillN_, on a slow clock (8 s, 4 s past 400 k); a NEW region's trees
    // (farWaitN_ -- the bare valley after a flight, 11-13) keep the quick one. V2_FAR_REFILL_URGENT=1: all urgent, as before
    int farEvery() const {
        const uint32_t w = farWaitN_.load(std::memory_order_relaxed), r = farRefillN_.load(std::memory_order_relaxed);
        const float secs = w >= 100000u ? 1.2f : w >= 20000u ? 2.0f : w >= 2000u ? 3.0f : r >= 400000u ? 4.0f : r > 0u ? 8.0f : 6.0f;   /* (0.6 / 1.2 / 2.5 / 5 s put a far build every 15-20 frames of a load, each writing up to 156k replaced slots: 19-75 ms frames -- 11-13 hitch pass) */
        return std::max(8, int(secs * 1000.0f / std::max(farFrameMs_, 4.0f)));
    }
    std::atomic<uint32_t> farWaitN_{0};
    std::atomic<uint32_t> farRefillN_{0};   // (the trees of regions filled in again finer + the ghosts, since the last build -- farEvery)
    std::vector<uint8_t> farRefill_;        // per slot: written by a region filling in again (markFarRefill) -- not urgent
    float farFrameMs_ = 22.0f;
    int farFramesSince_ = 1000;
    bool isFarSlot(size_t s) const { return s >= size_t(farLo_) && s < size_t(farHi_); }
    uint64_t fillerAs() const;
    void tlasRescanNear();
    void uploadNearCopies(bool whole);
    void buildFarTlas();
    // the runs from the slots: 0 unchanged, 1 runs added at the end (*fresh: theirs, to go up whole), 2 packed afresh
    int repackTrees(std::vector<std::pair<uint32_t, uint32_t>> *fresh);
    void uploadTreeDescs(size_t a, size_t b, const std::function<void(bool, uint64_t, const void *, uint64_t)> &put);   // (far, at, src, bytes)
    std::vector<int> treeModels_;                 // the models the band uses
    std::vector<uint64_t> treeAsSeen_;            // their structures' addresses when written (compaction moves them)
    uint32_t tlasCount_ = 0;                      // instances in the last build (the refit's count)
    std::vector<char> grassModelFlag_;   // see markGrassModel
    void writeTreeSlot(size_t s, bool keepPlace = false);   // keepPlace: an emptied slot stays where it was (a refit)
    // ...ON A WORKER (writeTreeSlots): the live count's change and the slots newly drawn kept by the caller, not in the
    // shared members -- many threads write their own slots at once
    // THE THREADED WRITE'S JOURNAL (2026-12-02, the lossless pass -- "restructure how the per-slot write tracks distant trees, so
    // it can run on several cores"): what writeTreeSlotOn changes in the far trees' SHARED bookkeeping (farStale_, the
    // ghosts, the touched list, the counters) is kept per thread instead of under farStaleMx_ / on shared atomics, and
    // applied once after the threads join (applySlotJournal), in slot order. Null: changed at once, as ever
    struct SlotJournal {
        std::vector<std::pair<uint32_t, RtInstanceDesc>> touched, staleAdd;
        std::vector<uint32_t> ghosts, staleErase;
        uint32_t ghostMade = 0, ghostEarly = 0, farChanged = 0, refillN = 0, waitN = 0;
        int staleN = 0, forcedN = 0;
        bool farSoft = false, farLazy = false;
    };
    void applySlotJournal(SlotJournal &j);
    void writeTreeSlotOn(size_t s, bool keepPlace, long long *liveDelta, std::vector<uint32_t> *uncovered, std::vector<uint32_t> *nearAdd,
                         SlotJournal *jr = nullptr);
    void writeTreeSlots(const std::vector<uint32_t> &which);   // these slots on every core
    std::vector<float> treeLeanX_, treeLeanZ_;   // see swayTrees: each slot's lean, metres a metre
    std::vector<float> treeOffX_, treeOffZ_;     // ...and its shift, metres (a crown piece)
    std::vector<int> swayLast_;                  // the slots the last swayTrees moved
    std::vector<uint32_t> swayStamp_;
    uint32_t swayGen_ = 0;
    std::vector<RtInstanceDesc> groundDescs_;   // see setGroundBand
    std::vector<V6Instance> groundInfos_;
    EditStore edits_;   // what was dug -- empty since the terrain went (2026-10-09); the probes read it
    TriPool pool_;
    size_t poolStreamUnits_ = 0;
    // MinimizeMemory for a build, when set. TRIED on the static models
    // (2026-09-27, the grown trees): VRAM 8.4 -> 7.9 GB, but a worse BVH under
    // the crowns every camera ray walks through -- frames over 33 ms 5 -> 16
    // on the same walk. Left unset; kept so the trade can be measured again.
    bool blasMinimize_ = false;   // what the resident ring can hold at once -- see reservePoolForStreaming
    Remesher remesh_;

    std::vector<ModelTemplate> pines_, rocks_, flowers_, mushrooms_, pinecones_;
    // -- EVERYTHING THAT IS NOT LIFE IS GENERATED (user 2026-09-26: "everything
    // is now procedurally generated with the exception of the life") --------
    //
    // "gen:..." names -> models grown at load by world/pinegen.h, stonegen.h
    // and plantgen.h. loadModelSet serves a name found here instead of reading
    // a file, so every set is still built by the one path the .vox assets took
    // (the assets stay on disk, unread). Filled by generateModels() before the
    // first set loads; cleared once the last one is built.
    std::unordered_map<std::string, std::vector<VoxModel>> genModels_;
    // v1's desert, imported 2026-09-19 -- see ChunkMesher::cactusFoot.
    std::vector<ModelTemplate> cacti_, shrubs_;
    // The Sierra's montane chaparral, decor kind 9 (shrubgen.h) -- then the
    // Boundary Waters' understory (borealgen.h) and the lily pads, whose
    // counts generateModels records so loadChaparral can lay out the ranges.
    std::vector<ModelTemplate> chaparral_;
    int chapBoreal_ = 0, chapLily_ = 0, chapOak_ = 0;
    int chapTropics_ = 0;   // the island's ground plants, last in the kind-9 set (islandfloorgen.h)
    // While true, loadModelSet mints nothing in the wood's shared table -- see
    // loadChaparral.
    bool privateOnly_ = false;
    // The beehives. One model, and only the birch wood plants it -- see
    // loadHives and the hive pass in scene/chunks.h.
    std::vector<ModelTemplate> hives_;
    // THE BUILDINGS THE PLAYER CAN PUT DOWN ([B], kStructureKind) -- see
    // loadStructures and placeStructure. structureGround_ is each model's own
    // ground level in voxels (its plinth's top layer), which goes INTO the
    // terrain so the paving sits flush; placed_ is every one put down, oldest
    // first, replayed onto its chunk on every adopt (reapplyDamage).
    std::vector<ModelTemplate> structures_;
    std::vector<int> structureGround_;
    struct PlacedStructure {
        long long key = 0;   // the owning chunk
        Placement p{};
        int slot = -1;       // its index in that chunk's decor, while resident
    };
    std::vector<PlacedStructure> placed_;
    // The apple and the orange -- see loadFruit and the fruit pass in
    // scene/chunks.h, which hangs a crop in one bearing oak in seven.
    std::vector<ModelTemplate> fruit_;
    // The first few fruit the ring adopted -- see the note at the push.
    std::vector<Vec3> fruitSeen_;
    // What the last level hanger sweep freed -- see lastHangVox().
    // The before picture -- see markLevelGrounded. One bit per cell.
    SparseGrid levelGrounded_;   // (sparse since 2026-11-10 -- a byte a cell where anything stands; see sparsegrid.h)
    // Which row the hinge gave at, or -1 when the flood decided. Set inside
    // fellTree and read by the split a few lines later; see kHingeFrac.
    int hingeCut_ = -1;
    int lastHangVox_ = 0;
    int lastHangWorst_ = 0, lastHangPieces_ = 0;
    int lastHangDim_[3] = {0, 0, 0};
    int lastHangSlot_ = -1;
    Blas waterBlas_;
    // The editor's floor -- see buildStage.
    // -----------------------------------------------------------------------
    // THE PAUSE MENU'S THREE BUTTONS.
    //
    // WHAT WAS HERE: a white box 6.2 m square at (-4096, 2048, -4096), a second
    // stage on the editor deck's model -- somewhere the world was REPLACED
    // rather than hidden -- with the three buttons set into its -Z wall and a
    // pendant bulb lighting it, because a sealed box in a path tracer with two
    // outside lights renders as an empty frame.
    //
    // It is gone (user 2026-09-14: "remove the esc room from the sky. instead,
    // put the 3 balls in front of the player IN GAME"). The buttons stand in
    // the wood in front of the player now, on the flyer band, lit by the same
    // sun as everything else -- so the room's shell, its bulb, its BLAS, its
    // six palette entries, its floor-and-walls collider and the teleport at
    // each end of it are all deleted, and what is left below is what a BUTTON
    // is rather than where the wall put it. App::panelButtonAt has the where.
    // -----------------------------------------------------------------------    // -- THE BUTTONS ARE BALLS NOW, NOT DISCS -----------------------------
    //
    // "make the buttons 3x3 spheres, but move the faces to outwards. so its
    // really a 5x5 sphere but its smooth." That is a recipe for a voxel sphere
    // rather than a size: a cube with its faces pushed out is what a rounded
    // radius test draws, and dx^2+dy^2+dz^2 <= R^2 + R is exactly that test --
    // the half-voxel of slack is what fills the six flat patches a bare R^2
    // leaves, which are the thing that makes a small voxel ball read as a die.
    //
    // kBtnR IS THE SAME 6 IT WAS, because the disc's size was never what was
    // wrong with it. What changed is that it is a solid ball rather than a
    // patch painted on a wall -- and there is no wall left to paint.
    // kBtnR is the PICK radius -- what the crosshair has to be inside -- and it
    // is the button's own half-width plus a little grace, not a shape that
    // exists in the geometry at all.
    static constexpr int kBtnR = 4;                   // 0.4 m: the pick radius


    // -- A SMALL PLATFORM, AND IT IS SMALL ON PURPOSE ---------------------
    //
    // 8 m square, down from 16. The deck is a place to stand a model up and
    // walk round it; at sixteen metres most of it was empty floor, and empty
    // floor is the one thing on an asset stage that is never the subject. The
    // gridlines are still a metre apart, so it is eight of them a side and you
    // can read a model's size straight off the deck.
    // ...AND ABOUT TWICE THAT FLOOR AGAIN (user 2026-10-23: "double the surface area of the asset editor platform"),
    // for the trees that stand on it now -- 111 voxels, NOT 113: "the platform should only be made out of squares", and
    // 113 left a 3-voxel strip at the far edge. 111 = eleven whole metre squares a side, ruled on all four edges (a
    // line every 10 voxels, 0 through 110): 123 m2 against 64, 1.9x.
    // ...AND DOUBLED AGAIN (user 2026-10-23: "double the surface area of the platform again"): 161 = sixteen whole
    // squares a side, 259 m2 against 123 (2.1x; fifteen would be 228, 1.85x).
    static constexpr int kStageVox = 161;          // 16.1 m square
    // THE PLAYER'S OWN ROOM (test.bat's ESC -- buildStage, gHomeRoom): the stage's square, this many voxels floor to
    // ceiling inclusive (4.9 m clear inside), and a lamp panel this many voxels square in the ceiling's middle
    static constexpr int kHomeRoomVoxH = 51;
    static constexpr int kHomeLampVox = 12;
    static constexpr float kStageAtX = 4096.0f;    // well clear of the wood
    // -- ...SUSPENDED IN THE SKY, UNDER THE CLOUDS ------------------------
    //
    // 640 m. Clouds.slang puts the deck of cloud at CLOUD_LO = 760 and the tops
    // at 1080, so this is a hundred and twenty metres of clear air below the
    // nearest of them -- high enough that there is nothing but sky in any
    // direction, close enough that the cloud base is plainly overhead rather
    // than an abstraction. The terrain never reaches it: the generator's
    // ceiling is far below, which is what makes this a place rather than a
    // platform over a landscape.
    static constexpr float kStageAtY = 640.0f;
    static constexpr float kStageAtZ = 4096.0f;
    // A LAZY ACCESSOR, NOT A constexpr. The path is only known once the data
    // root has been resolved (see core/assetroot.h), which cannot happen at
    // compile time. Returning the c_str of a function-local static keeps every
    // call site exactly as it was -- one pair of brackets -- so voxLoad and the
    // %s in the error beside it are both untouched.
    static const char *kButtonVox() {
        static const std::string p = asset("game/assets/stone_tools/workbench.vox");
        return p.c_str();
    }
    // ...AND THE GLOBE'S AND THE BOOK'S FILES (user 2026-11-01): each one's object named "ui" is its button
    static const char *kGlobeVox() {
        static const std::string p = asset("game/assets/decoration/globe.vox");
        return p.c_str();
    }
    static const char *kBookVox() {
        static const std::string p = asset("game/assets/technology/book_quil.vox");
        return p.c_str();
    }
    int btnModel_[kButtonSlots] = {-1, -1, -1, -1, -1, -1};
    int btnSx_[kButtonSlots] = {}, btnSy_[kButtonSlots] = {}, btnSz_[kButtonSlots] = {};
    // THE 3D SLIDERS' MODELS -- see loadVolumeSlider: the gold run at every length
    // (index = voxels, 1..kVolBarVox; 0 unused) and the knob
    int volBarModel_[kVolBarVox + 1] = {}, volKnobModel_ = -1;
    int volBarSx_[kVolBarVox + 1] = {}, volBarSy_[kVolBarVox + 1] = {}, volBarSz_[kVolBarVox + 1] = {};
    // ...and the GLASS run past the knob at every length (2026-10-28 -- kMenuGlassRgb, drawn faded)
    int volGlassModel_[kVolBarVox + 1] = {};
    int volGlassSx_[kVolBarVox + 1] = {}, volGlassSy_[kVolBarVox + 1] = {}, volGlassSz_[kVolBarVox + 1] = {};
    int volKnobSx_ = 0, volKnobSy_ = 0, volKnobSz_ = 0;
    // ...and the switches' two: [0] red (off), [1] green (on)
    int switchModel_[2] = {-1, -1};
    int meatTexModel_ = -1;   // the meat's shades, one voxel each, kept (meatShades)
    int webSilkModel_ = -1;   // the spider web's model (setWebSilkModel)
    int voxKindModel_[kVoxKinds] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};   // the voxel memory's one voxel a kind
    int voxKindSquare_[kVoxKinds] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};  // ...and its 3 x 3 square, one deep (a placed cell)
    // THE COAL'S IDS (caveDig: the coal ore's ids on the hit tile's colour table) -- matBase << 8 | id; a stone piece's
    // voxel with one of them is coal to the memory (creditAbsorbed)
    std::unordered_set<uint64_t> coalIds_;
  public:
    void noteCoalId(uint32_t matBase, uint8_t id) { coalIds_.insert(uint64_t(matBase) << 8 | id); }
  private:
    uint64_t voxMem_[kVoxKinds] = {};                              // see voxMem
    uint64_t botMem_[kVoxKinds] = {};                              // see botVox
    int switchSx_[2] = {}, switchSy_[2] = {}, switchSz_[2] = {};
    Blas stageBlas_;
    uint32_t stageTri_ = TriPool::kInvalid;
    bool stage_ = false;
    uint32_t waterTriOffset_ = TriPool::kInvalid;

    // -----------------------------------------------------------------------
    // -- THE LEVEL: NUKETOWN ------------------------------------------------
    //
    // A place, in the sense the asset deck above is one and for the same
    // reason (user: "this level is in a seperate world from the main world").
    // The wood is not in the acceleration structure while you are here -- no
    // chunks, no water, no decor -- so a ray that misses the map finds the
    // sky, and there is nothing of the forest to walk back into by accident.
    //
    // IT IS ITS OWN CORNER OF THE COORDINATE SPACE, not a second space. This
    // engine has one, and "a separate world" is built out of distance plus a
    // structure that only holds one of them at a time: the deck is at +4096 and
    // this is at -4096, eight kilometres apart, both at 640 m where the
    // terrain generator's ceiling cannot reach. The pause panel used to be a
    // third at (-4096, 2048, -4096) before it came down into the wood; nothing
    // is there now, and this takes the same quarter at the stage's height.
    //
    // -- IT WAS THE BUILDING UNTIL 2026-09-17 -------------------------------
    //
    // (user: "take nuket.fbx, voxelize it to the 10cm voxel framework. I want
    // you to replace the current building on the o keybind with this new
    // nuketown map.")
    //
    // building.vox and tools/voxelize_building.py are both still here and both
    // still work -- the swap is this one line, and the tools are siblings
    // rather than one having replaced the other. What the change cost the rest
    // of the engine is worth writing down, because it was NOTHING: the level is
    // an asset behind a path, so a map that is 16 x 33 m where the building was
    // 33 x 36 m needed no edit to the collider, the fence, the streamer or the
    // BLAS. levelSpawn is the one thing that moved, and it moved because a
    // CORNER is the right place to photograph a building from and the wrong
    // place to stand in a map. See its own note.
    //
    // THE ASSET IS THE ARCADE, and it is more than one map now: several FPS
    // maps laid out in ONE grid with a hundred metres of apron between them,
    // voxelised at the engine's own 10 cm by tools/voxelize_arcade.py. Which
    // maps, and where each one sits in the grid, is read from the .maps sidecar
    // beside it -- see loadLevelMaps and the LevelMap struct. Nothing in the
    // engine knows a map's name until it reads that file.
    //
    // That tool's header carries the decisions worth knowing about: how the
    // cavity rule tells a solid box's inside from a room, and that these models
    // bring no ground with them, so the tool lays a foundation under the whole
    // footprint. Without that last one this is a level you fall out of.
    // ...OR ANOTHER ONE (user 2026-11-08: fps.bat -- "create me a call of duty style map made of the 10cm cubes"):
    // V2_LEVEL_VOX names the level a launcher wants instead (relative to the data root, e.g.
    // game/assets/level/fps1.vox from tools/fps_map.py); its .maps sidecar is the one beside it (loadLevelMaps).
    static const char *kLevelVox() {
        static const std::string p = [] {
            // ...OR THE ONE THE MAIN MENU'S CLICK NAMES (fps.bat, 2026-12-18 -- platform/mapchoice.h): waited for here,
            // the first time anything asks for the level, while the rest of the game loads behind the menu
            const std::string chosen = mapchoice::wait();
            if (!chosen.empty()) return asset(chosen);
            const char *e = std::getenv("V2_LEVEL_VOX");
            return (e && *e) ? asset(e) : asset("game/assets/level/arcade.vox");
        }();
        return p.c_str();
    }
    static constexpr float kLevelAtX = -4096.0f;
    static constexpr float kLevelAtY = 640.0f;
    static constexpr float kLevelAtZ = -4096.0f;
    // THE LEVEL'S SIZE, AND AFTER loadLevel NOTHING ELSE. Its `a` is cleared
    // the moment levelVol_ has been built out of it -- see the note there --
    // so this is sx/sy/sz and an empty vector. Read it for dimensions; the
    // voxels are levelVol_.
    VoxAsset levelAsset_;
    // THE FILE'S OWN PALETTE ENTRIES, SPARSE, while it loads (2026-11-10 -- levelAsset_ keeps only the dimensions; this is
    // read once by buildLevelPalette into levelVol_ and freed)
    SparseGrid levelSrc_;
    SparseGrid levelVol_;     // global material ids, VoxAsset layout (sparse since 2026-11-10 -- sparsegrid.h)
    std::vector<int16_t> levelColTop_;
    std::vector<int16_t> levelColBot_;   // each column's lowest solid row at load: its foundation (markLevelGrounded)
    // THE MAP AS IT BOOTED -- see the note where these are taken, and
    // resetLevel, which is their only reader.
    SparseGrid levelPristine_;   // (shares levelVol_'s bricks until a carve -- sparsegrid.h)
    std::vector<int16_t> levelColTopPristine_;
    // The maps laid out inside that one grid -- see LevelMap and loadLevelMaps.
    std::vector<LevelMap> levelMaps_;
    // -- THE PENDANT IN THE DARK ROOMS -- see loadLevelBulb and dressLevel ---
    //
    // The pause room's own lamp, at the path its buildRoom used.
    static const char *kLevelBulbVox() {
        static const std::string p = asset("source/wip/technology/lightbulb.vox");
        return p.c_str();
    }
    // The ceiling on how many a place may have. The shader lights the nearest
    // kBulbSlots of them (see Shared.slang) and every one past that is geometry
    // that glows but does not cast -- still worth having, but not without a
    // limit, because each one is also triangles and a rebuild.
    static constexpr int kLevelBulbMax = 64;

    // -----------------------------------------------------------------------
    // -- WHERE THE LAMPS ARE, BAKED -----------------------------------------
    //
    // PASTE HERE. Place them in the game with the lightbulb in hand -- right
    // click hangs one, left click takes the nearest one down -- then press
    // CTRL+C and paste what lands on the clipboard between the braces below.
    // That is the whole round trip, and it is the same one the asset editor's
    // [C] and the pose panel's "copy pose" use: this engine bakes by pasting,
    // because a tuned number that only exists in a running process is a number
    // that dies with it.
    //
    // WORLD METRES, absolute. They carry kLevelAtX/Y/Z in them, so they are
    // only meaningful for THIS level at THIS origin -- which is also why they
    // can be pasted back without being converted.
    //
    // EMPTY ON PURPOSE (user 2026-09-17: "I want you to also remove every
    // lightbulb from the world, I will place them manually"). The survey that
    // used to fill this is gone; see the note where it stood in dressLevel.
    // A FUNCTION AND NOT AN ARRAY, for one dull reason: C++ has no zero-length
    // array, and this list starts empty and is MEANT to. An initializer list
    // may be empty, so the braces below take a paste of nought entries or forty
    // without the shape of the declaration changing.
    // -- ...AND THEY ARE RELATIVE TO THEIR MAP, NOT TO THE WORLD -------------
    //
    // (user 2026-09-18: "also remove the lightbulbs from the canyons map".)
    //
    // THEY WERE ABSOLUTE WORLD METRES AND THAT BROKE THE MOMENT A SECOND MAP
    // ARRIVED. These eight are nuketown's house lamps, placed by hand when
    // nuketown WAS the level and sat at the grid's own origin. Laying the
    // arcade out moved nuketown 194 m down the grid -- and left the bake where
    // it was, which is now the middle of the CANYON. Eight lightbulbs hanging
    // in a desert, and nothing anywhere said so.
    //
    // So an entry names its MAP and gives metres from that map's own corner,
    // at its own ground. `dressLevel` resolves it through findLevelMap, so a
    // re-layout carries the lamps with the map they belong to and an entry for
    // a map that is not in the arcade is simply skipped.
    //
    // THE PASTE STILL WORKS: App's CTRL+C writes absolute world metres, which
    // is what the running engine knows. Convert on the way in -- subtract the
    // map's origin -- or the next re-layout strands them again.
    struct BulbSeed {
        const char *map;
        float x, y, z;      // metres from that map's corner, y above its ground
    };
    static std::vector<BulbSeed> levelBulbSeed() {
        return {
            // PLACED BY HAND 2026-09-17 and pasted back in from CTRL+C. Two
            // lamps a room, on two floors, in each of the two houses.
            // Converted to map-local 2026-09-18 by subtracting the level
            // origin and nuketown's own ground row (11 voxels = 1.10 m).
            { "nuketown", 24.25f, 3.95f, 36.15f },
            { "nuketown", 22.95f, 3.95f, 28.35f },
            { "nuketown", 22.55f, 8.75f, 26.85f },
            { "nuketown", 22.95f, 8.75f, 35.95f },
            { "nuketown", 17.75f, 4.05f, 60.25f },
            { "nuketown", 18.15f, 8.95f, 67.15f },
            { "nuketown", 18.45f, 8.95f, 60.05f },
            { "nuketown", 17.95f, 4.05f, 67.15f },
        };
    }
    // v1's FLWPATCH: how far one flower species runs before the next takes
    // over. 96 voxels, 9.6 m. A LENGTH, so it does not scale with the map.
    static constexpr int kFlowerPatchVox = 96;
    // The bulb's art, already resolved to GLOBAL material ids -- so stamping it
    // is a copy and the palette is not touched at [O] time.
    VoxAsset levelBulbAsset_;
    uint8_t levelGlassMtl_ = mat::AIR;   // ...and the tracer's bulbMtl
    uint8_t levelScreenMtl_ = mat::AIR;  // ...and its animated screens' material (the (1, 1, 254) marker -- buildLevelPalette)
    uint8_t levelCordMtl_ = mat::AIR;
    // The file's own palette, kept between loadLevel and buildLevelPalette --
    // see the note on why those are two functions. VoxModel::pal's own type,
    // so this is a copy and not a conversion.
    std::array<std::array<uint8_t, 4>, 255> levelPal_{};
    bool levelPaletteReady_ = false;
    // EVERY ENTRY A HELD MODEL WEARS. Filled by addHeldVox as the kit loads and
    // read once by buildLevelPalette; the kit is the one thing that is drawn in
    // both places, so these are the ids the level's table may not reuse.
    std::array<uint8_t, 256> heldMtl_{};
    // Where every bulb ended up, world metres. The tracer lights ONE point, so
    // App points it at whichever of these is nearest the eye -- see the note
    // there. Filled by dressLevel, so empty until the first [O].
    std::vector<Vec3> levelBulbs_;
    // THE LEVEL'S TREES (<level>.trees, tools/fps_map7.py -- user 2026-11-14: "make sure the trees tilt over when they get
    // seperated just like in run.bat"): each pine's trunk in grid voxels -- x, z, its foot's row, its top's row, its crown's
    // radius -- so a cut one comes down WHOLE (fellLevelTrees). The hanger sweep's flood caps at 8,000 voxels / 4.8 m and
    // called a cut 15 m pine "attached": it stood on in the air
    struct LevelTree { int x = 0, z = 0, base = 0, top = 0, r = 0; bool down = false; };
    std::vector<LevelTree> levelTrees_;
    bool levelTreesTried_ = false;
    // Whether the baked seed has been taken. After that the list above is the
    // player's -- see the note at the bulb pass in dressLevel.
    bool levelBulbsSeeded_ = false;
    // -- THE LEVEL IN BLOCKS -- see buildLevelBlas for why it is not one ----
    //
    // 32 voxels square, full height: 3.2 m columns. WAS 64 until 2026-11-14: fps.bat's 3 v 3 fires a round into a wall
    // several times a second, and one 64-voxel column of the 25 m compound re-meshed in ~6 ms a round (headless
    // tdm_prof, after its BLAS stopped syncing the device -- see meshLevelBlock's live). A quarter of the voxels a
    // re-mesh; ~2,700 structures for the 304 x 90 m fpsmaps, which the TLAS does not notice.
    static constexpr int kLevelBlockVox = 32;

  public:
    // One line per chip, under --swing-log. Off by default: a burst is five a
    // second and each would print.
    bool carveLog = false;
    double chipCarveMs = 0.0, chipHangMs = 0.0;   // (V2_CHIP_PROF: carveLevelToBody's two halves, summed)

  private:
    // The identity material map the block mesher reads -- mat::COUNT long, built
    // on first use. See meshLevelBlock for what a 256-long one did to [O].
    decltype(VoxAsset::a) levelIdent_;
    std::vector<Blas> levelBlocks_;
    std::vector<uint32_t> levelBlockTri_;
    std::vector<size_t> levelBlockTris_;
    std::vector<uint32_t> levelBlockGen_;   // which re-mesh each block is on (see PendingCompact::levelBlock)
    uint32_t levelGenSeq_ = 0;
    int levelBX_ = 0, levelBZ_ = 0;
    // The DRESSED grid -- the map plus its grass, flowers and lamps. Resident
    // while the level is open because a block rebuild has to re-read it.
    SparseAsset levelDisplay_;   // (sparse since 2026-11-10)
    size_t levelTris_ = 0;
    bool level_ = false;
    bool levelLoaded_ = false;
    // The level's file, read on a thread while the models load -- see build.
    struct LevelPrefetch {
        bool ok = false;
        VoxModel mo;   // (its palette only)
        SparseGrid src;   // the file's palette entries, the world's way up, sparse (loadLevelSparse)
        int sx = 0, sy = 0, sz = 0;
        std::string err;
    };
    std::future<LevelPrefetch> levelPrefetch_;

    std::map<long long, Chunk> chunks_;

    // ONE ENTRY PER BROKEN INSTANCE, and none at all for a world nobody has
    // swung at. Keyed by the chunk that holds it and its decor slot inside
    // that chunk -- see Solid::decorSlot.
    // One loose thing: its own geometry, its own body, and the clock that
    // decides when it stops being the simulation's problem and becomes loot.
    struct Debris {
        // EVERY INDEX OF `vox` THAT CAN BE SOLID, for a felled tree -- see
        // ShatterJob::ix. Good only while `vox` is the buffer it was made for,
        // which is what voxIxOf proves: anything that replaces the volume
        // changes its data(), and the shatter falls back to the copy.
        std::shared_ptr<const std::vector<uint32_t>> voxIx;
        const uint8_t *voxIxOf = nullptr;
        Blas blas;
        uint32_t triOffset = TriPool::kInvalid;
        size_t tris = 0;           // pool units held, to hand back on retire
        int phys = -1;             // the PhysX handle, or -1
        float halfM[3] = {0, 0, 0};
        int voxels = 0;
        double bornMs = 0.0;
        int tiltSaid = -1;         // (V2_FELL_WHY on physics.bat: the last second its tilt was printed)
        // WHEN THIS PIECE WAS CUT OFF A LIVING THING, or the sentinel for
        // every ordinary chip of stone. See corpseFade.
        double hurtT0 = -1e9;
        // ...and when it stopped moving, which is when its half second on the
        // ground starts. Sentinel means "still going".
        double restT0 = -1e9;
        // ...and when it began to SINK into the ground, and from where (user
        // 2026-10-06: "when the red shattered life peices break apart and
        // dissapear, have them dissapear smoothly, not instantly"). Sentinel
        // means "not sinking".
        double sinkT0 = -1e9;
        Vec3 sinkFrom{0, 0, 0};
        bool live = false;
        bool absorbing = false;
        bool toBot = false;   // ...and it is flying to the BOT, not the player (set with `absorbing` -- see botCollect)
        // How near the player has to be before this one will come to them. See
        // kArrowAbsorbM; kAbsorbAnywhere is the default and is what a tool's
        // chip has always had.
        float absorbR = kAbsorbAnywhere;
        // HOW LONG THIS ONE LASTS, or the sentinel for "whatever its kind
        // lasts". Per body rather than per kind because the level's chips want
        // their own number and are otherwise ordinary debris -- see
        // kLevelChipLifeMs.
        double lifeMs = -1.0;
        double absorbT0 = 0.0;
        Vec3 from{0, 0, 0};
        // WHERE THE MESH SITS RELATIVE TO THE BODY. The body's position is
        // the voxels' CENTRE OF MASS -- see spawnDebris -- and the mesh's own
        // origin is its corner, so this carries one to the other. Getting it
        // wrong is not subtle: the piece rotates about a point that is not its
        // middle, which reads as orbiting rather than tumbling.
        Vec3 originOff{0, 0, 0};
        // -- ...AND WHERE THIS BODY'S CENTRE SITS IN ITS PARENT'S FRAME -----
        //
        // (user 2026-09-22: "it looks like the tree goes back in time and then
        //  breaks".)
        //
        // A SHATTER'S PIECES ARE BUILT OVER MANY FRAMES AND THE PARENT KEEPS
        // MOVING. Each piece is placed at the parent's pose AT THE MOMENT IT
        // WAS BUILT and then frozen, so by the reveal they are smeared across
        // the whole drain -- forty frames of a rolling trunk -- and the set of
        // them reads as the tree jumping back to where it used to be. Caught on
        // video: flat on the ground one frame, risen and tilted the next.
        //
        // This is what makes the pose recoverable. It is the piece's centre in
        // the parent's LOCAL frame, which does not change as the parent moves,
        // so the reveal can work out where the piece belongs from whatever pose
        // the parent has reached by then. See revealShatter.
        Vec3 bornLocal{0, 0, 0};
        double lastMs = 0.0;
        // IT IS A RIGID BODY. `phys` is a PxRigidDynamic -- a convex hull of
        // this piece's own voxels, with granite's density, friction and
        // inertia -- and `window` is the static it falls against: the stone
        // around it, WITH the hole it just made. Nothing here is integrated by
        // hand any more; pos and quat are read back off the solver each frame
        // and exist only to draw with.
        // GEOMETRY IT DOES NOT OWN. A felled tree is the tree that was already
        // standing there -- same model, same structure, same triangles -- so it
        // borrows them rather than meshing a quarter of a million triangles and
        // building a second structure over them on the frame the axe lands.
        // Borrowed from the TEMPLATE, which lives for the run: the damaged copy
        // of an instance goes when its chunk does, and this outlives that.
        uint64_t borrowAs = 0;
        uint32_t borrowTri = TriPool::kInvalid;
        // -- WHICH TABLE THESE VOXELS' IDS MEAN ANYTHING IN ------------------
        //
        // A loose body is built from somebody else's voxels, and a model's
        // volume holds GLOBAL material ids -- see ModelTemplate::volume. Once
        // a model has a table of its own those ids are ITS ids, so a corpse
        // drawn on base 0 reads them out of the wood's table instead and wears
        // whatever the wood keeps at 250 and 251.
        //
        // 0 for everything cut out of the world or the level, and that is not
        // an oversight: 0 means "take the place's table" (see
        // V6Instance::matBase), which is the wood in the wood and the arcade
        // in the arcade -- exactly right for a chip off a rock or a map.
        uint32_t matBase = 0;
        float3 tint{1.0f, 1.0f, 1.0f};
        bool felled = false;
        // -------------------------------------------------------------------
        // BUILT, BUT NOT YET SHOWN.
        //
        // (user 2026-09-19: "when the chunks break, they seem to grow from a
        //  tiny point ... the existing object TURNS INTO chunks. not destroyed
        //  then create".)
        //
        // A tree's pieces cost more than one frame to build (see
        // drainShatterQueue), so they arrive over about seven. Shown as they
        // arrive, the tree is gone on frame one and its pieces accumulate --
        // which is exactly the "grows from a point" that was reported, and it
        // is the DESTROYED-THEN-CREATED the user is objecting to.
        //
        // So a piece waits. It is live, it is simulated, it simply is not
        // drawn, and the whole batch is revealed on the frame the last one is
        // ready -- with the parent tree still standing in until then. One flag
        // and one line in setDebrisInstance; every other loop over debris_ goes
        // on treating it as the ordinary live body it is.
        // -------------------------------------------------------------------
        bool unseen = false;
        // Too long for a chip's fixed window and clamp -- see kLongBodyM.
        // Not the same thing as `felled`: a light pole is neither a tree
        // nor a chip, and before this there was no third answer.
        bool longBody = false;
        // -------------------------------------------------------------------
        // IT IS SCENERY: IT IS NOT COMING TO YOU.
        //
        // Everything small enough to carry lifts off after kAbsorbWaitMs and
        // curves into the player's hands (see the absorb in updateDebris), and
        // "small" is the only question asked. That is right for a chip and
        // wrong for anything that is small and still a THING -- a mushroom cut
        // off its stem is a couple of hundred voxels, so it fell correctly for
        // half a second and then flew at the player. Reported as "when cutting
        // the mushroom from the static terrain it just flies".
        //
        // NOT `felled` ABOVE, WHICH WOULD HAVE BEEN THE EASY REUSE. That flag
        // also means KIND_TREE shading, a mesh whose shades are NOT resolved
        // per voxel, a per-frame static window, and no floor backstop -- four
        // things a cap does not want. This is the one bit that was actually
        // meant.
        //
        // NOT A PROPERTY OF THE MATERIAL EITHER -- see kDebrisSoft. Two bodies
        // of the same mushroom differ: the bite is loot, the cap is scenery.
        // It is set where the body is BORN, because that is the only place that
        // knows which of the two this one is.
        // -------------------------------------------------------------------
        bool scenery = false;
        // -------------------------------------------------------------------
        // IT IS A PIECE OF A TREE THE PLAYER FELLED, AND IT IS OWED TO THEM.
        //
        // The one thing this says is that kAbsorbSize does not apply. v1's own
        // words for why: "PH.absorbSize is 200 voxels and a crown chunk is
        // thousands, so every piece was being marked tooBig and left as scenery
        // however finely it was cut ... the limit exists to stop someone
        // pocketing a hillside, and a tree they have just felled is the one
        // mass they are OWED -- so the pieces of a fell carry an exemption
        // instead of the number being lowered for everything."
        //
        // NOT `scenery` INVERTED and not `felled` cleared: those two already
        // mean other things (a mushroom cap, and KIND_TREE shading with a
        // per-frame static window). This is the one bit that was meant. It is
        // set where the piece is BORN -- see shatterFelled.
        //
        // It does NOT waive the reach. The piece also carries kFellLootReachM,
        // so it is walked up to like a dropped steak.
        // -------------------------------------------------------------------
        bool loot = false;
        // ...AND THE OTHER ANSWER shatterFelled CAN GIVE, which is that this
        // body is not worth breaking -- a severed twig of two voxels, or a
        // partition that came back as one lump. That is a fact about the SHAPE
        // and it will be just as true in four hundred milliseconds, so without
        // somewhere to write it down the break clock re-sorts the same voxels
        // every dwell for the body's whole half-hour life. Distinct from "no
        // room", which is a fact about the world and does want re-asking.
        bool noBreak = false;
        bool meat = false;   // a kill's piece (spawnCorpsePiece): the memory takes it as meat
        bool wheat = false;  // a crumbled wheat plant or a piece of one (markWheat; the shatter passes it on): wheat voxels
        bool asFoliage = false;   // ...a broken lily pad or a piece of one (markFoliage, 2026-10-18): foliage voxels
        bool asString = false;    // ...a cut reed or a piece of one (markString, 2026-10-18): string voxels
        // ITS POSE HALF A SECOND AGO, and whether it has gone nowhere since (updateDebris' freeze): a body the solver
        // keeps shaking or rocking in place reads fast and goes nowhere -- still, for the freeze, by its net motion
        Vec3 netRef{0.0f, 0.0f, 0.0f};
        float netRefQ[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        double netRefT = -1e9;
        bool netStill = false;
        bool braked = false;   // its angular damping raised: turning in place (updateDebris)
        bool meatLeft = false;   // ...and the player has been out of its reach since it was born (kMeatReachM)
        // -- HOW BIG THIS BODY'S PIECES SHOULD BE, when the default is wrong --
        //
        // (user 2026-09-22: "when the tree falls, make sure the trunk thats
        //  still in the ground also breaks into chunks as well. make sure they
        //  are the same sized chunks as everything else".)
        //
        // 0 MEANS kFellChunkVox, which is every body in the game except the two
        // halves of a felled tree. Those two are the whole reason this exists:
        // a piece's size is `cap = count / K` and `K` is capped by the slot
        // share, so a 462,000-voxel trunk comes apart into 448 pieces of 1,033
        // while the 6,000-voxel stump beside it would come apart into 34 of
        // 175 -- a sixth the size, out of the same tree, five seconds apart.
        //
        // fellTree computes the cap ONCE from the whole standing tree and
        // stamps it on both halves, so the two agree by construction rather
        // than by both happening to be large. See kFellChunkVox for what the
        // number means and shatterFelled for how `cap` is derived from it.
        int chunkVox = 0;
        // -- ...AND WHETHER IT MAY SKIP THE FIVE SECONDS ------------------
        //
        // MEASURED, AND THE STUMP IS WHY IT EXISTS. A stump turned loose sank
        // 3.6 m straight through the terrain and came to rest two metres under
        // it -- 438 of 438 voxels below ground, which --fell-test prints. That
        // is not the solver failing: a `felled` body is EXEMPT from the floor
        // backstop in updateDebris, deliberately, because a 26 m trunk's origin
        // is its base CORNER and clamping that would hold the tree in the air.
        // The exemption is right for a tree and wrong for the thing a tree
        // leaves behind, which is born already standing IN the ground.
        //
        // SO THE STUMP IS NOT LEFT LYING THERE. It comes apart on the frame it
        // is made, and its PIECES are ordinary chunks -- not felled, so the
        // backstop holds them up, which is why the trunk's 448 chunks all rest
        // at 0.0% under the ground while the body they came out of did not.
        //
        // NOTHING ELSE SETS THIS. The five seconds is what makes the break
        // consistent (see kBreakAfterMs, and the three-way race it replaced),
        // and the stump is the one body in the game the player never watched
        // fall -- there is nothing for it to be consistent WITH.
        bool breakNow = false;
        // RIDING another body (World::rideHive): its slot, its birth stamp and its PhysX handle when this was put on it
        // (all three must still hold, or the ride is over), and where this sits in its frame; rideVel is the speed it
        // had last frame, which it keeps when it is let go
        int rideOn = -1, ridePhys = -1;
        double rideGen = 0.0;
        Vec3 rideRel{0, 0, 0}, rideVel{0, 0, 0};
        float rideQ[4] = {0, 0, 0, 1};
        // ...AND WHETHER IT HAS BEEN ALLOWED TO SLEEP YET. A piece is born
        // unsleepable on purpose -- see Physics::allowSleep -- and is handed
        // the threshold once, when it is old enough that nobody is waiting to
        // pick it out of the air. One bool so the call happens once per body
        // rather than once per body per frame.
        bool sleepy = false;
        // -------------------------------------------------------------------
        // IT CAME OFF THE STATIC WORLD, AND HOW BIG IT WAS WHEN IT DID.
        //
        // (user 2026-09-20: "apply the 5 second timer to everything that
        //  breaks from the static terrain".)
        //
        // Stamped at spawnDebris -- the one door that rule is enforced at, per
        // the note in that function -- so a hillside a blow cut loose, a chunk
        // off a boulder and a felled tree all answer the same question the
        // same way. The three internal callers that build a body out of
        // something already broken pass severed=false.
        //
        // THE COUNT IS TAKEN AT BIRTH because the break gate needs a size and
        // `vox` is a VOLUME, most of it air: counting it per body per frame is
        // a sweep of the whole box for a number that cannot change.
        // -------------------------------------------------------------------
        bool severed = false;
        int voxSolid = 0;
        // -------------------------------------------------------------------
        // IT COMES TO YOU THE MOMENT IT EXISTS.
        //
        // (user 2026-09-21: "then make the player absorb it instantly".)
        //
        // kAbsorbWaitMs holds every other body back half a second before it can
        // be collected, which is right for a chip you knocked off a boulder --
        // it should land and be seen to land first. Cut wheat is the opposite:
        // the swing IS the collection, and a stalk that lies there for half a
        // second reads as a swing that missed. This waives the wait for that
        // one case rather than lowering it for everything.
        //
        // NOT `loot`, which waives the SIZE limit and nothing else, and not
        // absorbR, which is the reach. Three different questions.
        // -------------------------------------------------------------------
        bool absorbNow = false;
        // WHEN THIS BODY LAST HAD ANY SPEED IN IT, for the break clock above --
        // see kFellCalmMs. The sentinel means "it has not been still yet".
        double calmT0 = -1e9;
        // THE FASTEST THIS BODY HAS EVER FALLEN, and when its fall was
        // arrested -- the impact test, see kFellHitVy. The peak is the body's
        // OWN so the threshold scales with how far it had to come down.
        float fellPeak = 0.0f;
        float fellPeakW = 0.0f;    // (V2_RAW_PHYSICS: its fastest turn yet, rad/s -- a hit is the turn checked; see byHit)
        double hitT0 = -1e9;
        // THE FELLING HINGE, HELD UNTIL THE PIECE LANDS. v1's tipArm/tipAx:
        // the topple is ARMED at the cut and applied on the frame the trunk
        // has actually come down on its own stump, so it drops square instead
        // of rotating through the wood underneath it. See fellTree.
        bool tipArmed = false;
        Vec3 tipAxis{1, 0, 0};
        // -- THE CLASSIC TILT AND FALL -- see tiltTick. 0 not begun, 1 going
        //    over on the hinge, 2 down (handed back to the solver).
        int tilt = 0;
        float tiltPhi = 0.0f, tiltW = 0.0f, tiltH = 0.0f, tiltCrown = 0.0f;
        int tiltBounces = 0;
        float tiltLandW = 0.0f;          // the swing at the last touch -- handed to the solver
        // HELD WHERE IT STRUCK until its pieces replace it -- see tiltTick's
        // landing; tiltLandMs is when, for the fallback in updateDebris
        bool impactHeld = false;   // (unused since 2026-09-30 -- see the reveal)
        bool tiltImpact = false;   // the tilt ended on the ground, not over an edge
        double tiltLandMs = -1.0;
        float tiltFootY = 0.0f;          // its lowest voxel's underside, world y -- see buildTiltHull
        std::vector<float> tiltFoot;     // (u, f, s) of its underside -- see buildTiltHull
        std::unordered_map<long long, float> tiltStump;   // the stump's top by (F, S) -- see buildTiltStump
        float tiltPhiBase = 0.0f;        // the lean before the hinge last moved -- see tiltRebase
        float tiltDrop = 0.0f, tiltDropV = 0.0f;   // the gap under a notched top, and its fall -- see startTilt
        std::vector<float> tiltHull;     // (u, f, s) triples -- see buildTiltHull
        Vec3 tiltPivot{0, 0, 0}, tiltP0{0, 0, 0};
        float tiltQ0[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        // -- IT IS LEFT STANDING ON ITS OWN CUT, SO IT GOES OVER ----------
        //
        // (user 2026-09-23: "EVERYTHING that breaks from the static
        //  environment should obey the same rules. theres shouldnt be
        //  seperate mechanics for seperate objects.")
        //
        // THIS USED TO BE "IS IT A TREE" (modelKind == 0), and a cactus
        // answered no: no hinge, no lean, its own stump left in its window --
        // and the lean ran anyway, against the default axis above, found it
        // not turning, and LIFTED IT 0.3 m EVERY SECOND for twenty seconds.
        // Measured: "travelled 0.64 m and got 0.03 m" per second. That hop
        // is the jitter in the report.
        //
        // NOW IT IS A FACT ABOUT THE SHAPE, asked of whatever was cut: is its
        // centre of mass more than kToppleRatio of its footing's half-width
        // above the cut. A trunk, a saguaro and a pillar are; a slab off a
        // boulder and a mushroom cap sitting on its own face are not, and they
        // are left to gravity, which is all the solver needs for something
        // that would stand there on its own anyway. See toppleShape.
        bool topples = false;
        // THE PLACEMENT IT CAME OFF, so a toppling body's window can leave out
        // its OWN stump -- which is what a tree's already did, by leaving out
        // every tree. -1: not cut from a placement.
        long long srcChunk = 0;
        int srcSlot = -1;
        // Which way the drawn shiver leans -- its own axis per slot, so two
        // chips off the same swing never rock together.
        Vec3 wobbleAxis{1, 0, 0};

        int window = -1;
        // A CHANGE REACHED THIS PIECE AND WOKE IT: re-cut its window on the
        // next pass whatever the budget says -- see applyThaws.
        bool winNow = false;
        // A SHATTER PIECE, WHICH ONLY EVER HOLDS SHARED WINDOWS -- see
        // World::shareWindow. Everything else keeps a window of its own.
        bool sharesWin = false;
        // NOT BEFORE THIS, a window cut that found nothing -- see shareWindow.
        double winRetryMs = -1e18;
        // SETTLED AND TAKEN OUT OF THE SOLVER -- see kFreezeAfterMs. Kinematic
        // while true; `stillT0` is when it last stopped moving (-1: it is not
        // still).
        bool frozen = false;
        double stillT0 = -1.0;
        // HOW LONG A FELLED TREE HAS STOOD NEAR VERTICAL WITHOUT TURNING -- see
        // kFellLeanRamp. A new occupant starts from Debris{} or from retire.
        float leanStuckS = 0.0f;
        float leanW = 0.0f;          // its spin along tipAxis, smoothed
        bool leanTurned = false;     // already sent downhill once
        Vec3 winCentre{0, 0, 0};
        // WHAT THE STATIC WINDOW ACTUALLY COVERS, for a body too big for a
        // fixed cube. Rebuilt when the body leaves the inner box -- see
        // kStaticPadM.
        Vec3 winLo{0, 0, 0}, winHi{0, 0, 0};
        // THE BODY'S OWN COLLIDER, kept so "is any of it inside a rock" can be
        // asked of the shape the solver has rather than of a bounding box.
        // See debrisClip, and --fell-test, which prints it.
        std::vector<VoxBox> boxes;
        // -------------------------------------------------------------------
        // ...AND ITS OWN VOXELS, WHICH ARE WHAT A TOOL MEETS.
        //
        // The boxes are the SOLVER's shape -- forty centimetre cells, no
        // canopy, a fill fraction. Swinging at that would be swinging at a
        // fattened cartoon of the log: you would hit air a third of a metre off
        // the bark and miss a branch entirely. These are the real thing, in the
        // body's own axes with `originOff` as their corner, and they are what
        // the swing marches (debrisRay) and what a bite removes (carveDebris).
        //
        // Held rather than borrowed back off the model because the model is no
        // longer the truth about this object: the instance it came from is a
        // stump now, and by the second blow this volume has holes the template
        // never had.
        // -------------------------------------------------------------------
        std::vector<uint8_t> vox;
        int vsx = 0, vsy = 0, vsz = 0;
        // Stone, wood or soil -- see DebrisTakes. What a Solid answers with
        // `standable` and a body cannot, because a felled tree is lying down.
        uint8_t takesAs = kDebrisStone;
        Vec3 pos{0, 0, 0};
        float quat[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    };

    // felledCrush's poses of each body (pos, quat, the clock when taken): an OLDER one at least kCrushSpanS behind the
    // newer, so the speed is measured over a span the fixed physics step cannot zero (a frame on which the body did not
    // step read 0 m/s against last frame's pose) -- and whose they were (bornMs; -1 none)
    std::vector<FellSound> fellSounds_;   // see takeFellSounds
    struct ThudWatch {
        double born = 0.0;
        int slot = -1;                     // its body (with born: see FellSound::slot)
        float heightM = 0.0f, t = 0.0f, peak = 0.0f;
        float y0 = 1e30f;                  // its middle's height when first seen -- the fall is measured from it
        std::vector<int> pieces;           // its pieces, once revealed (revealShatter)
        bool onPieces = false;             // ...and whether the samples below are theirs (a switch restarts them)
        std::vector<std::array<float, 2>> hist;   // (t, centre y), the last kThudSpanS and a little
        Vec3 last{0, 0, 0};
    };
    std::vector<ThudWatch> thudWatch_;
    static constexpr float kThudSpanS = 0.05f, kThudMinV = 1.0f, kThudDrop = 0.35f, kThudGiveUpS = 10.0f;
    static constexpr float kThudFallFrac = 0.1f, kThudFallMinM = 0.5f;
    std::vector<std::array<float, 8>> crushOld_, crushNew_;
    std::vector<double> crushPrevBorn_;
    float crushClock_ = 0.0f;

    struct Damaged {
        std::vector<uint8_t> vol;
        Blas blas;
        uint32_t triOffset = TriPool::kInvalid;
        // HOW MUCH OF THE TRIANGLE POOL THIS IS HOLDING, so the previous copy
        // can be given back before the next one is taken. Without it every blow
        // on a boulder leaked a whole re-meshed rock -- 151,000 triangles a
        // swing -- until the pool had to GROW, and growing does a blocking
        // submit and swaps the buffer the shader is reading from, in the middle
        // of a frame. That is the device removal.
        size_t tris = 0;
        // THE COLLIDER HAS TO BE BROKEN TOO. Solid::col is a bare pointer that
        // normally borrows the TEMPLATE's column heightfield -- fine while every
        // instance is identical, and wrong the moment one of them is not. This
        // is the damaged instance's own, and the Solid points here instead.
        // It must outlive the Solid, which is why it lives in the map and not
        // on the stack of the blow that made it.
        std::vector<int16_t> colTop;
        // WHICH EDIT THIS MESH IS OF. Bumped on every bite; a result that comes
        // back off the worker carrying an older one is a mesh of a rock that
        // has been hit again since, and is dropped.
        uint32_t seq = 0;
        uint32_t meshed = 0;
        // ...AND ITS OWN COLLIDER BOXES, so a rock with a bite out of it is a
        // rock with a bite out of it to everything falling past. Rebuilt when
        // `seq` moves past `boxSeq`.
        std::vector<VoxBox> boxes;
        uint32_t boxSeq = 0xffffffffu;
    };
    std::map<std::pair<long long, int>, Damaged> damaged_;

    // BELOW `Damaged`, AND THAT IS NOT A STYLE CHOICE. A member function's BODY
    // is compiled as though it came after the whole class, so it may name
    // anything the class declares; its PARAMETER TYPES are not, and these take
    // a `Damaged &`. Declared above the struct they do not parse, and the error
    // says "'d': undeclared identifier" pointing at the body.
    // Put a freshly built mesh onto an instance, whoever built it.
    // `c` is null for a chunk that has been evicted: the mesh is still TAKEN
    // into `d`, because reapplyDamage draws d.blas when the chunk comes back,
    // and a mesh dropped here left it drawing the one from before -- for a
    // felled tree, the whole tree standing next to the one on the ground.
    // False only when no structure could be built; nothing changed then.
    bool adoptMesh(Chunk *c, const std::pair<long long, int> &key, Damaged &d, const VoxMesh &mesh);

    // ...AND THE ONES THE WORKER FINISHED. Once a frame, from updateDebris.
    void pumpRemesh();

    // Scratch for buildWindow. Members rather than locals: a blow is not the
    // frame to be allocating a thousand boxes and a solid list from scratch.
    std::vector<Solid> winSolids_;
    std::vector<Solid> underSolids_;
    bool groundDirty_ = false;
    // The world-voxel box of what moved since the last patch rebuild -- see
    // markGroundDirty. Only meaningful while groundDirty_ is set.
    int gdI0_ = 0, gdJ0_ = 0, gdI1_ = 0, gdJ1_ = 0;
    // Scratch for dropTerrainHangers, kept so a blow allocates nothing.
    std::vector<uint8_t> hangSolid_, hangSeen_;
    std::vector<int> hangStack_;
    // THE GROUND A BITE CUT LOOSE, AS VOXELS WAITING TO BECOME A BODY.
    // Filled by dropTerrainHangers in the same (2r+1) cube layout meshVolume
    // and spawnDebris read, and taken by the caller -- see takeHangers.
    std::vector<uint8_t> hangVol_;
    int hangN_ = 0;
    Vec3 hangAt_{0.0f, 0.0f, 0.0f};
    // A MODEL'S CUBE IS IN THE MODEL'S OWN FRAME, so the body has to be born
    // wearing the model's quarter turn -- the same yaw the spoil is given.
    // Zero for terrain, which has no frame of its own.
    float hangYaw_ = 0.0f;
    bool hangHave_ = false;
    std::vector<const Solid *> winNear_;
    std::vector<VoxBox> winBoxes_;
    // A BIG FELLED TREE'S MESHES, MADE ON A WORKER -- see asyncMesh in fellTree.
    struct FellMeshes {
        VoxMesh fall, stump;
    };
    struct FellMeshJob {
        int slot = -1;             // the body...
        double bornMs = 0.0;       // ...while it is still that body
        std::pair<long long, int> key{0, -1};   // the stump's instance...
        uint32_t seq = 0;          // ...while it is still that edit
        bool hide = false;         // no stump: the instance goes when the body shows
        std::future<FellMeshes> fut;
        // A structure that could not be built is tried again -- see pumpFellMeshes
        FellMeshes res;
        bool got = false, bodyDone = false, stumpDone = false;
        int tries = 0;
    };
    // -----------------------------------------------------------------------
    // THE AXE'S WORKING STATE, AS ONE OBJECT (2026-10-04) -- the sever test's
    // flood, the two halves a fell makes, the meshes made on a worker and the
    // carve prepared ahead of the blow. All of it belongs to felling and
    // severing (world_debris.cpp, world_edits.cpp, world_shatter.cpp), none of it
    // to the rest of World. Declared HERE, where its members always were, so
    // construction and destruction order did not move: prepF_ and the mesh
    // jobs' futures still finish before anything declared above them dies.
    // `mutable` inside it still works from const methods (sever tests are).
    // -----------------------------------------------------------------------
    struct FellScratch {
        // Scratch for the sever test, which runs on every axe blow.
        mutable std::vector<uint8_t> sevSolid_, sevSeen_;
        // the compact flood's own state -- see SeverGraph and sevSeenDense
        mutable std::vector<uint8_t> sevAlive_, sevSeenC_;
        mutable std::shared_ptr<const SeverGraph> sevGraph_;
        mutable size_t sevCells_ = 0;
        // The two halves a fell makes. Members so cutting a tree does not allocate
        // two megabytes on the frame the axe lands.
        std::vector<uint8_t> fallVol_, stumpVol_;
        std::vector<uint32_t> fallIx_, stumpIx_;   // each half's solid voxels -- see the split
        std::vector<uint8_t> flipMats_;   // the falling voxels, lifted out for a mirror flip
        std::vector<FellMeshJob> fellMeshJobs_;
        bool fallZero_ = false, stumpZero_ = false;   // all AIR, made so by prepareCarve
        std::vector<uint8_t> cellAny_;             // the fell collider's occupied cells
        std::vector<uint32_t> cellWood_, cellAnyN_;   // ...and what each holds
        // prepareCarve's worker and the private copy it makes for prepKey_
        std::future<void> prepF_;
        std::pair<long long, int> prepKey_{0, -1};
        std::vector<uint8_t> prepCopy_;
        mutable std::vector<int> sevStack_;
        // What the last fill found loose: as cells, and as a fraction of the model.
        mutable int sevLooseCells_ = 0;
        mutable float sevLooseFrac_ = 0.0f;
    } fell_;
    // Which placements are on the ground. Outlives the chunks they were in --
    // see reapplyDamage.
    std::set<std::pair<long long, int>> fellSlots_;
    // -----------------------------------------------------------------------
    // ...AND THE SCATTER A TILL PUT AWAY, WHICH HAS TO SURVIVE THE REBUILD.
    //
    // (user 2026-09-14, reported THREE times: "the flowers are still not
    // dissapering when being tilled under".)
    //
    // THE FIX WAS RIGHT AND IT WAS UNDONE ONE FRAME LATER. hideScatterOn
    // clears the instance mask, but a till EDITS THE GROUND, and editing the
    // ground re-meshes the chunk -- so a second or so afterwards adoptMany
    // rebuilds decorDesc from the deterministic scatter, every mask back on,
    // and the flowers stand up again over the turned earth. Nothing was wrong
    // with the hiding; it was being thrown away by the thing that asked for it.
    //
    // WHICH IS WHY --hoe-test PASSED TWICE ON A BROKEN ENGINE: it counted the
    // masks in the same breath as the till, before the mesher had answered.
    //
    // SO IT IS KEPT HERE, off the chunk, and replayed by reapplyDamage exactly
    // as fellSlots_ is. Unlike fellSlots_ it is NOT forever -- showScatter
    // takes slots back out of it when the bed grows back.
    // -----------------------------------------------------------------------
    std::set<std::pair<long long, int>> hiddenScatter_;
    // -----------------------------------------------------------------------
    // NOTHING LOOSE IS FREED WHILE THE DEVICE MIGHT STILL BE READING IT.
    //
    // A structure the top-level acceleration structure pointed at last frame is
    // still being read for as long as that frame is in flight. Dropping a Blas
    // the moment it is replaced destroys its buffer underneath the GPU, and the
    // device goes -- which surfaces later, at whatever API call happens next,
    // wearing a stack that has nothing to do with the cause.
    //
    // That is the same rule the buffer pools already keep with `freeAt >
    // deviceDone`; loose builds simply do not go through those pools, so they
    // need their own version of it. Stamped with the epoch they were retired
    // in and released once the device has passed it.
    // -----------------------------------------------------------------------
    struct RetiredLoose {
        Blas blas;
        uint32_t triOffset = TriPool::kInvalid;
        size_t tris = 0;
        uint64_t at = 0;
    };
    std::vector<RetiredLoose> retiredLoose_;

    Debris debris_[kDebrisInstances];
    int debrisBase_ = -1;        // first instance of the band, -1 while unbuilt
    bool debrisDirty_ = false;
    // -- A SET, AND A FLAT ONE (user 2026-09-15: "its hitching") ------------
    //
    // This was a std::map -- a red-black tree -- holding nothing but keys, and
    // rering() CLEARS AND REFILLS IT on every chunk boundary the player crosses.
    // At the default ring radius that is a disc of about 450 chunks, so every
    // crossing paid 450 node allocations and 450 rebalances to rebuild a set
    // that is only ever asked "is this key in you".
    //
    // Measured on a walk, rering ran 3 to 9.4 ms and it is one of the few costs
    // here that lands EXACTLY when the player is moving -- crossing boundaries
    // is what walking IS. Nothing needs the ordering: the three readers are two
    // count() tests and one iteration that does not care what order it gets.
    std::unordered_set<long long> wanted_;
    std::set<long long> requested_;
    // THE FAR RING'S THREE: what is resident, what is wanted (and at which
    // cell), and what has been asked for (and at which cell). Keyed by the
    // same chunkKey as the near ring -- a key can be in both at once, which is
    // what lets the far form stay until the near one arrives.
    // The subset of farWanted_ that is a placeholder inside the detail disc --
    // dropped (and no longer wanted) the moment its detail chunk is resident.
    bool primingBlocking_ = false;   // see primeBlocking
    size_t farTris_ = 0;
    bool lingerCheck_ = false;   // a rering happened: re-ask the lingerers
    // The subset of `requested_` that an EDIT asked for, which update() adopts
    // without waiting for the streaming budget. See remesh().
    std::set<long long> urgent_;

    ref<Buffer> materials_, instanceInfo_, instanceDescBuf_, tlasBuffer_, tlasScratch_;
    ref<RtAccelerationStructure> tlas_;
    std::vector<RtInstanceDesc, DefaultInitAlloc<RtInstanceDesc>> instanceDescs_;   // see DefaultInitAlloc
    // EVERY tool that can be in the hand: one bottom-level structure each, its
    // slice of the triangle pool, and the grid it was meshed from. They share a
    // single top-level slot -- see setHeldInstance -- because only one of them
    // is ever held at a time, and an instance count that changed with the
    // selection would cost a full rebuild on every scroll of the wheel.
    struct HeldModel {
        Blas blas;
        // The same per-model table offset ModelTemplate carries -- the kit and
        // the whole flyer band are models too. See World::assignModelTables.
        uint32_t matBase = 0;
        // The same private entries ModelTemplate carries. See privateModelEntry.
        std::vector<std::pair<uint8_t, MaterialLook>> priv;
        uint32_t tri = TriPool::kInvalid;
        size_t triCount = 0;     // what pool_.release hands back -- see releaseFlyerModel
        bool released = false;   // its GPU memory given back (releaseFlyerModel)
        bool tableBorrowed = false;   // matBase is its base's (cloneFlyerMesh): never handed on when it goes
        bool sway = false;       // a sway kit's piece -- its slots re-read it every frame
        int sx = 0, sy = 0, sz = 0;
        // -- AND THE VOXELS THEMSELVES, FOR THE ONES THAT CAN DIE ----------
        //
        // (user 2026-09-14: "when killing life, the life breaks apart into
        // multiple pieces".)
        //
        // A model is uploaded as TRIANGLES and that is all anything needed
        // until something had to come apart: a corpse is built from the
        // animal's own voxels, in the pose it was last drawn, exactly as v1
        // rebuilds a trace-injected creature's ragdoll from its item model.
        // There is no route back from a BLAS to a grid, so the grid is kept.
        //
        // KEPT ONLY WHERE IT IS ASKED FOR. addFlyerModel takes a flag: the
        // twenty-odd animals want it (a few KB each -- the biggest is a duck at
        // 20 x 14 x 12) and the held tools, the kit and the pause room's
        // buttons do not.
        //
        // WORLD LAYOUT, x + z*sx + y*sx*sz, which is what VoxAsset is and what
        // spawnDebris wants -- see shatterFlyer.
        std::vector<uint8_t> vol;
        // WHAT EACH AUTHORED ENTRY BECAME (addFlyerModel's idOfEntry, 256): a streamed tree's
        // voxels, grown again when it is first hit, are mapped through this so its carved copy
        // means what the drawn one does (see carveStreamTree)
        std::vector<uint8_t> ids;
    };
    std::vector<HeldModel> held_;
    std::vector<size_t> heldTris_;  // pool units per model -- see replaceHeldVox
    std::vector<uint32_t> heldGen_;  // ...and which rebuild it is on
    int heldModel_ = -1;  // which of them the slot currently points at
    bool heldInWorld_ = false;   // the slot is the third person's tool in the fist (setHeldInstance inWorld)
    int offHandIdx_ = -1;  // the left hand's instance slot (setOffHandInstance), -1 until a rebuild reserves it
    int linePieceIdx_ = -1;  // ...and the rod line's first (setLinePieceInstance), kLinePieceInstances of them
    // Set on the frame the held slot changes model, cleared by the reader.
    // See setHeldInstance and what it is for.
    // EVERY FRAME OF EVERY COLOUR the flock can wear: six colours of eight, so
    // forty-eight structures of ten voxels each. They are separate structures
    // rather than one model posed, because that is what a voxel animation IS --
    // see render/butterflies.h on why the flap is on the grid and the turn is
    // not. Which one a slot points at is a 64-byte write, exactly as swapping
    // the tool in the hand is.
    // WHERE EVERY PLACEABLE INSTANCE WAS LAST FRAME, and whether it was on
    // screen at all. Only the dynamic prefix -- the hand, the shafts, the
    // dropped tools and the flock, which are pushed before the water and the
    // chunks and so keep their indices whatever the ring does. The forty-odd
    // thousand chunk and decor instances behind them never move, so the
    // static-world reprojection is already exact for every one of them and
    // there is nothing to remember. See place().
    std::vector<float3> wasAt_;
    std::vector<uint8_t> wasShown_;
    int dynEnd_ = 0;  // one past the last instance place() may be called for
    bool tlasWanted_ = false;   // a rebuild has been asked for -- see rebuildTlas
    const char *tlasWhy_ = "";   // ...by whom, first this frame (V2_TLAS_WHY)
    int tlasProfFlags_ = 0;      // (V2_TLAS_PROF: what the last rebuild sent whole -- rebuildTlasNow)
    // REFITS SINCE THE LAST FULL BUILD -- see refitTlas's refresh (2026-10-07)
    int refitsSinceBuild_ = 0;
    int bandSig_ = -1;          // the moving bands' layout at the last rebuild -- see keepPrefix


    std::vector<HeldModel> flyers_;
    double lastDebrisMs_ = 0.0;   // see corpseFade
    int flyerBase_ = -1;        // first instance of the band, -1 while unbuilt
    // What each slot of the band is drawing, and how big it is -- see
    // setFlyerInstance, where both are written, and flyerAt, which is why.
    std::vector<int16_t> flyerModel_ = std::vector<int16_t>(size_t(kFlyerInstances), -1);
    std::vector<float> flyerR_ = std::vector<float>(size_t(kFlyerInstances), 0.0f);
    // The 3x3 each slot was drawn with LAST publish -- see flyerTurn. Kept
    // here and not read back off instanceDescs_, because rebuildTlas resets
    // the band's transforms to identity while wasShown_ survives it: reading
    // the descriptor would report a turn from identity on every ring step.
    std::vector<std::array<float, 9>> flyerWasM_ =
        std::vector<std::array<float, 9>>(size_t(kFlyerInstances), std::array<float, 9>{});
    // -----------------------------------------------------------------------
    // ...AND WHERE THE ANIMAL ACTUALLY IS, WHICH wasAt_ STOPPED BEING.
    //
    // (user 2026-09-19: "adjust the hitboxes of the life and make sure they
    //  are accurate. I feel like Im shooting an arrow and its hitting the life
    //  but its not registering.")
    //
    // flyerAt read `wasAt_`, and the note over it still says "place() already
    // records the model's world centre there, because a motion vector needs
    // exactly that". THAT STOPPED BEING TRUE on 2026-09-14, when place() grew
    // an `anchor` -- a point fixed to the ANIMAL, passed so a bird whose pose
    // strip changes footprint does not report 15 cm of phantom travel a frame.
    // Seven of the band's callers pass one, and for three of them the anchor
    // is deliberately NOT the middle of anything:
    //
    //     perched birds   the perch, plus this frame's lift -- its FEET
    //     the flock       the model's CORNER, no half-box subtracted at all
    //     bunnies         the animal's position with the vertical half NOT
    //                     taken off, because a rabbit stands on the ground
    //
    // So the sphere every hit test in the game is built on was centred at a
    // rabbit's feet and at a songbird's toes, with a radius of the model's
    // MEAN half-extent -- and half of it was underground. An arrow through the
    // animal's body passed above the sphere entirely and reported a miss,
    // which is the report. (shatterFlyer reads the same field and its comment
    // says "the model, centred in an n-cube": the corpse of every one of those
    // species was born half a body low, and the birth-lift added afterwards
    // was covering for this.)
    //
    // The motion anchor is right for what it is for and must not move. This is
    // the OTHER question, asked separately and written at the same moment: the
    // world-space box the instance is actually drawn in. Mid is its centre and
    // half is the half extent of the AABB of the turned model -- so for
    // anything drawn with a yaw, which is every walker, it is exact.
    // -----------------------------------------------------------------------
    // WHICH TRIGGER BROKE THE LAST TREE -- see the break clock in updateDebris.
    const char *fellWhy_ = "?";
    std::vector<Vec3> flyerMid_ = std::vector<Vec3>(size_t(kFlyerInstances), Vec3{0, 0, 0});
    std::vector<Vec3> flyerHalf_ = std::vector<Vec3>(size_t(kFlyerInstances), Vec3{0, 0, 0});
    bool flyersDirty_ = false;  // anything written since the last flush
    bool flyerBatch_ = false;   // see beginFlyerBatch
    bool flyerLanded_ = false;  // a flyer model's compacted structure was swapped in: the band is re-pointed (repointFlyerBand)
    bool matLazy_ = false;      // addFlyerModel sends the material table only if the model minted a colour (setLazyMaterials)
    static constexpr int kFlyerDrainEvery = 128;   // see addFlyerModel
    int flyerSinceDrain_ = 0;
    int matBatch_ = 0;          // see beginMaterialBatch
    bool matPending_ = false;
    // addFlyerModel's clock, cumulative -- see reportFlyerLoad
    int flyerLoadN_ = 0;
    double flyerPal1Ms_ = 0.0;   // the palette's first pass (the shared table) -- see reportFlyerLoad
    double flyerToWorldMs_ = 0.0, flyerPalMs_ = 0.0, flyerMeshMs_ = 0.0, flyerUploadMs_ = 0.0,
           flyerBlasMs_ = 0.0;
    int dropBase_ = -1;         // ...and the same pair for what has been put down
    bool dropsDirty_ = false;
    ref<Buffer> tlasUpdateScratch_;
    // HOW MANY PER-MODEL TABLES gMaterials CARRIES past the wood's and the
    // arcade's. 0 until assignModelTables has run. See uploadMaterials.
    static constexpr int kBehaviourMax = 12;  // spark, ember, smoke, glow, the night eyes' green, the jet's afterburner blue, car glass,
                                              // the car's front and tail lights (2026-11-18), the blood (2026-11-21, not a light)
    uint8_t behaviourMtl_[kBehaviourMax] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    int behaviourN_ = 0;
    // How many oaks were placed and how many took the dark variant --
    // reported at start-up, because "I dont see any darker oak trees" and
    // "the split is wrong" are different bugs and the counts tell them apart.
    long long oakSeen_ = 0, oakDark_ = 0;
    long long tlasTreeFlagged_ = 0;
    uint32_t modelTables_ = 0;
    std::vector<uint32_t> freeTables_;   // released flyers' tables (matBase), handed out again first -- assignModelTables
    // -- THE DESERT'S GROUND IS ITS OWN (2026-09-28) --------------------------
    //
    // The measured Sonoran block kept its OWN ten ground colours through the
    // join (vbjoin --keep-west-ramp), because the palette is full and the one
    // shared ramp is Tahoe's granite: desert tans snapped onto it came out
    // grey. So the desert's TERRAIN draws through a table of its own -- the
    // wood's, with GROUND_0..9 replaced by that block's ramp -- and a chunk
    // reads it when its centre is in the desert (terrainTableAt). Decor keeps
    // its model tables; only the ground band differs.
    uint32_t desertTable_ = 0;
    uint32_t arcticTable_ = 0;   // the Lyngen block's own ramp, the same way (2026-09-29)
    uint32_t tropicsTable_ = 0;   // Sanibel's sand and leaf litter, the same way (2026-10-01)
    uint32_t terrainTableAt(int cx, int cz) const {
        if (desertTable_ == 0u && arcticTable_ == 0u && tropicsTable_ == 0u) return 0u;
        const float x = (float(cx) + 0.5f) * CHUNK_M, z = (float(cz) + 0.5f) * CHUNK_M;
        if (arcticTable_ != 0u && terrain.arcticMapAt(x, z) >= 0.5f) return arcticTable_;
        if (tropicsTable_ != 0u && terrain.tropicsAt(x, z)) return tropicsTable_;
        return (desertTable_ != 0u && terrain.desertMapAt(x, z) >= 0.5f) ? desertTable_ : 0u;
    }
    // A PALETTE NOTHING RENDERS. It exists only so privateModelEntry can ask
    // the real forModelColor to build a MaterialLook for a colour the wood had
    // no room for; the id it returns is an index into THIS table and never
    // reaches a mesh. See privateModelEntry.
    Palette overflowPal_;
    int privateEntries_ = 0;
    // How many of those actually reached the buffer on the last upload,
    // and across how many models. A private entry on a model whose
    // matBase is still 0 is silently dropped by layPrivate, and that is
    // the failure this pair exists to make visible.
    int privateLaid_ = 0;
    int privateModels_ = 0;
    // ...and how many voxels wear a private id, across the whole load.
    long long privateVoxels_ = 0;
    std::vector<V6Instance, DefaultInitAlloc<V6Instance>> instanceInfos_;

    size_t residentTris_ = 0;
    double buildMs_ = 0.0;
    Profile prof_;
    int lastCx_ = 0, lastCz_ = 0;
    bool primed_ = false;

    // -- the streaming pipeline's clock ---------------------------------------
    //
    // ONE FENCE, TICKED ONCE PER FRAME THAT RECORDS ANYTHING. `epoch_` is the
    // value this frame's work will signal; `deviceDone_` is the value the queue
    // has actually reached, polled and never waited on. Everything else in the
    // streamer -- when a pooled buffer is reusable, when a post-build query may
    // be read -- is a comparison between those two numbers.
    ref<Fence> fence_;
    uint64_t epoch_ = 1;
    uint64_t deviceDone_ = 0;
    std::shared_ptr<AsSlabHeap> asHeap_;   // the compacted structures' slabs -- see AsSlabHeap
    UploadRing upRing_;                    // chunk geometry's staging -- see UploadRing
    bool upRingTried_ = false;
    DeviceRing scratchRing_;               // the builds' scratch -- see DeviceRing
    bool scratchRingTried_ = false;
    static constexpr uint64_t kScratchRingBytes = 256ull << 20;
    uint64_t frameNo_ = 0;
    // flyer models to free, and the frame from which it is safe -- see releaseFlyerModel
    std::vector<std::pair<int, uint64_t>> flyerRelease_;
    static constexpr uint64_t kFlyerReleaseFrames = 8;
    size_t lastAdopted_ = 0;
    bool streamIdle_ = false;
    bool recorded_ = false;  // did this frame put anything on the queue

    std::deque<CompactGroup> groups_;
    // ...and the size buffers, recycled with their group -- see CompactGroup.
    std::vector<std::pair<ref<Buffer>, ref<Buffer>>> freeSizeBufs_;
    std::vector<ref<Falcor::RtAccelerationStructurePostBuildInfoPool>> freeVkPools_;   // ...and Vulkan's query pools
    TransientPool vertPool_, idxPool_, scratchPool_, rawPool_;
    // ...AND THE ONE A LOOSE BODY'S STRUCTURE LIVES IN -- see recordBuild.
    // Released only by sweepLoose, which is what makes it safe.
    TransientPool looseRawPool_;
    // The always-alive structure an empty debris slot points at. See the
    // note where the band is reserved, and retireDebris.
    uint64_t debrisSafeAs_ = 0;

    // ------------------------------------------------------------ structures
    //
    // THE STREAMING HITCH LIVED HERE, and the shape of the fix is the shape of
    // what was actually wrong rather than what it looked like.
    //
    // The old path built a chunk's structure the way the textbook describes:
    // record the build, WAIT, read back how small the compacted form would be,
    // record the compact, WAIT again. Two full device drains, on the frame's
    // own thread, every time a chunk arrived. A drain is not merely a submit --
    // it waits for everything already queued, which includes the path trace and
    // the reconstruction of the frame being drawn. So taking delivery of a
    // chunk cost a whole frame of rendering, paid twice, in whichever frame was
    // unlucky enough to be holding the parcel.
    //
    // Measured on a flight across the wood: 4.0 s of a 9 s run inside this
    // function, a QUARTER of all frames over twice the median, and a p99 of
    // 38 ms against a 7 ms median. That is the stutter, exactly.
    //
    // Three things changed, and only the last is the one anybody expects:
    //
    //   1. THE BUFFERS ARE RECYCLED. 2.5 of those 4 seconds were in neither
    //      wait -- they were in CREATING four device buffers per chunk, which
    //      is four driver-side heap allocations of the same few sizes, twelve
    //      hundred times over. See TransientPool.
    //
    //   2. COMPACTION IS DEFERRED, not abandoned. It is worth 60% of the
    //      structure memory here -- a radius-12 ring is 2.9 GB compacted
    //      against 7.3 GB raw, and the second number does not fit on the card
    //      -- so it has to happen. Nothing forces it to happen in the frame the
    //      chunk arrives, though: the chunk enters the world immediately in its
    //      uncompacted form and is compacted a few frames later, when the
    //      answer is already sitting in memory and reading it costs nothing.
    //
    //   3. NOTHING WAITS. Readiness is a FENCE VALUE THAT GETS POLLED. Work
    //      recorded during a frame is stamped with the value the queue will
    //      reach once it has run, and anything stamped at or below what the
    //      device has actually reached is finished. That is what makes it safe
    //      both to recycle a buffer and to read a post-build query without
    //      draining anything, and it is the difference between asking the
    //      device a question and stopping to hear the answer.
    // -----------------------------------------------------------------------

    // -----------------------------------------------------------------------
    // Record one build. Nothing is waited on and nothing is read back.
    //
    // The geometry description is a local because the build is recorded before
    // this returns -- the API reads it during the call and not afterwards.
    // -----------------------------------------------------------------------
    // The generation currently being written. A pool is written once and read
    // once, so a full or elderly one is sealed and a fresh one opened.
    CompactGroup &openGroup();

    // `ownResult`: put the finished structure in a buffer of ITS OWN rather
    // than one from the recycling pool. See recordLooseBuild, which is the only
    // caller that needs it and explains why.
    //
    // `group` MAY BE NULL, and that means the structure will never be
    // compacted: no AllowCompaction on the build, no post-build-info query, and
    // no membership of a group. See recordLooseBuild for who wants that and
    // why it is worth a branch.
    // `ring`: build out of THESE three buffers instead of the pools, and do
    // not hand them back. See LooseRing, and recordLooseBuild which is the only
    // caller that passes one.
    // -----------------------------------------------------------------------
    // THE SCRATCH A LOOSE BUILD IS MADE OUT OF, ALLOCATED ONCE.
    //
    // (user 2026-09-22: "it freezes right before it turns into chunks... also
    //  the cherry trees and oak trees break into chunks very late".)
    //
    // THE WHOLE COST OF A SHATTER WAS THREE createBuffer CALLS PER PIECE.
    // Measured on a felled oak -- 448 pieces, V2_POOL_STATS=1:
    //
    //     drain  448 piece(s) over 112 frame(s)  435.5 ms   (blas 349.2)
    //     blas   acquire 177.3  prebuild 76.7  resultbuf 73.0
    //     pool   verts    450 slot(s)  1132 hit  514 MISS  143.9 ms in createBuffer
    //     pool   idx      450 slot(s)  1133 hit  513 MISS  113.2 ms in createBuffer
    //     pool   scratch  450 slot(s)  1131 hit  515 MISS  121.5 ms in createBuffer
    //
    // **450 slots for 448 pieces, and 378 of the 435 ms inside createBuffer.**
    // One pool slot per piece: across a whole drain not one buffer was reused.
    // The shared TransientPool is sized and fenced for the chunk streamer,
    // which asks for a few big buffers a frame and gets them back two frames
    // later; a shatter asks for hundreds of small ones in a burst and the pool
    // simply grows to the size of the tree.
    //
    // SO A SHATTER STOPS ASKING. This is a small ring of its own -- three
    // buffers a slot, grown to the biggest piece ever seen and then never
    // allocated again. The first tree of a session pays kLooseRing * 3
    // allocations; every tree after it pays NONE.
    //
    // FENCED THE SAME WAY the pool fences, and that is the part that has to be
    // right: a slot is reusable only once the device has passed the submit its
    // build was recorded into. A ring long enough to cover the few frames a
    // build is in flight therefore never waits, and never has to be asked to.
    struct LooseRing {
        struct Slot {
            Falcor::ref<Buffer> verts, idx, scratch;
            size_t vbytes = 0, ibytes = 0, sbytes = 0;
            uint64_t at = 0;   // the epoch its last build was recorded into

            // GROWN, NEVER SHRUNK. A piece bigger than anything before it
            // replaces the buffer; everything smaller reuses it as it is, which
            // is the whole point. Rounded up so a run of slightly-growing
            // pieces does not reallocate on every one of them.
            static size_t grow(size_t want) {
                size_t k = size_t(64) << 10;
                while (k < want) k <<= 1;
                return k;
            }
            void fit(const Falcor::ref<Device> &dev, size_t vb, size_t ib) {
                if (!verts || vbytes < vb) {
                    vbytes = grow(vb);
                    verts = dev->createBuffer(vbytes, ResourceBindFlags::ShaderResource,
                                              Falcor::MemoryType::DeviceLocal);
                    verts->setName("v2::looseVerts");
                }
                if (!idx || ibytes < ib) {
                    ibytes = grow(ib);
                    idx = dev->createBuffer(ibytes, ResourceBindFlags::ShaderResource,
                                            Falcor::MemoryType::DeviceLocal);
                    idx->setName("v2::looseIndices");
                }
            }
            void fitScratch(const Falcor::ref<Device> &dev, size_t sb) {
                if (!scratch || sbytes < sb) {
                    sbytes = grow(sb);
                    scratch = dev->createBuffer(sbytes, ResourceBindFlags::UnorderedAccess,
                                                Falcor::MemoryType::DeviceLocal);
                    scratch->setName("v2::looseScratch");
                }
            }
        };
        std::vector<Slot> slots;
        size_t cursor = 0;
    };
    // LONG ENOUGH THAT A SLOT IS ALWAYS PAST THE FENCE by the time it comes
    // round again. The device runs about a frame behind, the drain builds a
    // handful of pieces a frame, and this is several frames of them.
    static constexpr size_t kLooseRing = 64;
    uint64_t looseEpoch_ = ~0ull;   // (the device frame looseUsed_ counts -- looseBuildsLeft)
    int looseUsed_ = 0;
    LooseRing looseRing_;

    // A copy into the upload ring, split over a few threads once it is big
    // enough to be worth it: a grown pine is tens of MB of vertices, and the
    // model load's "upload" was 0.7 s of single-threaded memcpy (the boot-time
    // pass, 2026-09-29). Byte-for-byte the same copy.
    static void copyWide(void *dst, const void *src, size_t n) {
        constexpr size_t kWide = size_t(8) << 20;
        if (n < kWide) {
            std::memcpy(dst, src, n);
            return;
        }
        const int nt = 4;
        std::thread pool[nt - 1];
        auto part = [&](int t) {
            const size_t a = n * size_t(t) / nt, b = n * size_t(t + 1) / nt;
            std::memcpy(static_cast<uint8_t *>(dst) + a, static_cast<const uint8_t *>(src) + a, b - a);
        };
        for (int t = 1; t < nt; ++t) pool[t - 1] = std::thread(part, t);
        part(0);
        for (std::thread &th : pool) th.join();
    }
    Staged recordBuild(const VoxMesh &m, CompactGroup *group, bool ownResult = false,
                       LooseRing::Slot *ring = nullptr);
    // The slab class an OWN-RESULT build takes (AsSlabHeap::kClsGrass for a grass
    // patch); -1 is the general lasting class. Set around the call, never left set.
    int asClassNext_ = -1;

    // -- THE SLABS DEFRAGMENTED AND HANDED BACK WHILE PLAYING (2026-10-08, user:
    //    "go ahead and do all 4" -- item 1) -------------------------------------
    // See World::defragAs (world_accel.cpp).
    void defragAs(bool rebuilding);   // `rebuilding`: this frame rebuilds the TLAS anyway
    bool relocateBlas(Blas &b, int cls, int avoid);
    uint64_t lastDefragFrame_ = 0;
    double bladeRecMs_ = 0.0, bladeUpMs_ = 0.0;   // this update's blade builds, split (V2_DEBRIS_PROF)

    // -----------------------------------------------------------------------
    // THE COMPACTED SIZE, EMITTED WHERE THE CPU CAN READ IT WITHOUT WAITING.
    //
    // (2026-09-23, "prevent hitching across the game".) The size used to come
    // back through Falcor's post-build-info pool, and reading it is a device
    // WAIT: getElement does submit(true) on the first read after every reset,
    // every group has a freshly reset pool, and gfx's own getResult waits too
    // (reading the gfx pool directly was tried and measured the same, 0.31
    // against 0.32 ms a read). On a walk that read was the single worst thing
    // in the streamer -- 14 to 25 ms on the frame a group drained.
    //
    // D3D12 does not need any of that. The structure's size is written by
    // EmitRaytracingAccelerationStructurePostbuildInfo into an ordinary buffer,
    // a copy in the SAME command list takes it to a readback buffer, and the
    // drain -- which already refuses a group the fence has not passed -- maps
    // that and reads it. Nothing waits: by the time anything reads the value,
    // the device has provably written it.
    //
    // FALCOR DOES EVERY BARRIER AND THE COPY, so its state tracker stays the
    // single owner of every resource state; the only native call is the emit,
    // which Falcor has no entry point for. The uavBarrier on the structure is
    // what orders the build before the emit reads it.
    //
    // Returns false if the native list cannot be had -- the build then carries
    // no size, and finishCompact clones it at full size rather than guessing.
    // -----------------------------------------------------------------------
    // -- ...AND A BATCH OF THEM AT ONCE (2026-10-04 pass, user: "flight's GPU
    //    spends 5.4 ms a frame building terrain") ---------------------------
    // emitCompactedSize after EVERY build put a UAV barrier, a transition of the
    // group's size buffer to UAV, the emit, and a copy that turns the same
    // buffer to COPY_SOURCE between one build and the next -- so the device ran
    // a flight's 8-24 chunk builds a frame strictly one after another. While a
    // chunk batch records (adoptFar, adoptMany), the emits are queued instead
    // and flushEmits puts them after the whole batch: the builds back to back,
    // one sync, then every size and copy. Same command list, same epoch, so
    // the drain's fence test still covers them. D3D12 only (the native emit);
    // V2_EMIT_EACH=1 is the old order, for A/B.
    struct PendingEmit {
        uint64_t as = 0;
        ref<Buffer> structure, sizeGpu, sizeCpu;
        uint32_t query = 0;
    };
    std::vector<PendingEmit> emitQ_;
    bool deferEmit_ = false;
    bool beginEmitBatch() {
        static const bool each = std::getenv("V2_EMIT_EACH") != nullptr;
        if (each || deferEmit_ || device_->getType() != Falcor::Device::Type::D3D12) return false;
        deferEmit_ = true;
        return true;
    }
    void flushEmits();

    bool emitCompactedSize(const Staged &g, CompactGroup &grp) {
        // VULKAN: the build already wrote the size into grp.vkPool (recordBuild) -- copy it to where D3D12's
        // EmitRaytracingAccelerationStructurePostbuildInfo puts it, and the rest of compaction is the same
        if (device_->getType() == Falcor::Device::Type::Vulkan) {
            if (!grp.vkPool) return false;
            ctx_->resourceBarrier(grp.sizeGpu.get(), Falcor::Resource::State::CopyDest);
            ctx_->getLowLevelData()->getResourceCommandEncoder()->resolveQuery(
                grp.vkPool->getGFXQueryPool(), gfx::GfxIndex(g.query), 1, grp.sizeGpu->getGfxBufferResource(),
                gfx::Offset(uint64_t(g.query) * sizeof(uint64_t)));
            ctx_->copyBufferRegion(grp.sizeCpu.get(), uint64_t(g.query) * sizeof(uint64_t),
                                   grp.sizeGpu.get(), uint64_t(g.query) * sizeof(uint64_t),
                                   sizeof(uint64_t));
            return true;
        }
        ctx_->uavBarrier(g.uncompacted.get());
        ctx_->resourceBarrier(grp.sizeGpu.get(), Falcor::Resource::State::UnorderedAccess);
        ID3D12GraphicsCommandList *base =
            ctx_->getLowLevelData()->getCommandBufferNativeHandle().as<ID3D12GraphicsCommandList *>();
        ID3D12GraphicsCommandList4 *cl = nullptr;
        if (!base || FAILED(base->QueryInterface(IID_PPV_ARGS(&cl))) || !cl) return false;
        D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC d = {};
        d.DestBuffer = grp.sizeGpu->getGpuAddress() + uint64_t(g.query) * sizeof(uint64_t);
        d.InfoType = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE;
        const D3D12_GPU_VIRTUAL_ADDRESS src = g.as->getGpuAddress();
        cl->EmitRaytracingAccelerationStructurePostbuildInfo(&d, 1, &src);
        cl->Release();
        ctx_->copyBufferRegion(grp.sizeCpu.get(), uint64_t(g.query) * sizeof(uint64_t),
                               grp.sizeGpu.get(), uint64_t(g.query) * sizeof(uint64_t),
                               sizeof(uint64_t));
        return true;
    }

    // -----------------------------------------------------------------------
    // Turn a finished build into its compacted form and give it to its owner.
    //
    // The size is READ, not waited for: the caller has already established that
    // the device passed the build. The plausibility test is not paranoia about
    // that -- a driver is entitled to report a compacted size no smaller than
    // the original, and cloning is the right answer when it does.
    // -----------------------------------------------------------------------
    void finishCompact(PendingCompact &p, CompactGroup &grp);

    // THE BUILD INPUTS DIE BEFORE THE STRUCTURE DOES.
    //
    // Vertices, indices and scratch are read by the build and by nothing after
    // it, so they are free the moment the device has passed the build -- which
    // is several frames before the group is sealed and compacted. Holding them
    // until then was three quarters of what the pools were carrying, for no
    // reason beyond it being the tidier place to write the code.
    void releaseBuildInputs() {
        for (CompactGroup &g : groups_) {
            if (g.inputsFreed || g.epoch > deviceDone_) continue;
            for (PendingCompact &p : g.items) {
                if (!p.staged.inputsInRing) {   // a ring range retires on its own
                    vertPool_.release(p.staged.verts, epoch_, frameNo_);
                    idxPool_.release(p.staged.idx, epoch_, frameNo_);
                }
                if (!p.staged.scratchInRing) scratchPool_.release(p.staged.scratch, epoch_, frameNo_);
                p.staged.verts = p.staged.idx = p.staged.scratch = nullptr;
            }
            g.inputsFreed = true;
        }
    }

    // What is left once a structure has been compacted: the uncompacted form it
    // was copied from, reusable once the device passes THIS frame -- the
    // compacting copy is still only recorded.
    void recyclePending(Staged &g) {
        if (!g.inputsInRing) {   // a ring range retires on its own
            vertPool_.release(g.verts, epoch_, frameNo_);
            idxPool_.release(g.idx, epoch_, frameNo_);
        }
        if (!g.scratchInRing) scratchPool_.release(g.scratch, epoch_, frameNo_);
        if (g.range) g.range.reset();   // a slab range: AsRange hands it back, fenced
        else rawPool_.release(g.uncompacted, epoch_, frameNo_);
        g.verts = g.idx = g.scratch = g.uncompacted = nullptr;
        g.as = nullptr;
    }

    // Draw a line under everything recorded so far and wait for it. The fence
    // is moved with it, so the pools and the pending list go on measuring
    // readiness the same way whether the line was drawn here or reached
    // naturally by frames going past.
    //
    // Load time and the memory valve only -- never while a frame is displayed.
    void syncPoint() {
        ctx_->submit(true);
        ctx_->signal(fence_.get(), epoch_);
        deviceDone_ = epoch_;
        ++epoch_;
        recorded_ = false;
        ++submitsSinceFrame_;
        endDeviceFrameIfDue();
    }

    // -----------------------------------------------------------------------
    // A RUN OF UPDATES WITH NO FRAME BETWEEN THEM STILL HAS TO END ONE.
    //
    // (2026-09-23. --kill-test and --locate-test lost the device on every run,
    //  "INVALID CALL", and the debug layer's only words were "Command lists
    //  must be successfully closed before execution" -- nothing recorded into
    //  the list was illegal. It ran out of memory.)
    //
    // Falcor reclaims per-frame memory in Device::endFrame and NOWHERE ELSE:
    // the staging copy behind every updateBuffer and the command allocator
    // live in gfx's transient heap, which is reset only there; and every
    // buffer this class drops is only really released there
    // (executeDeferredReleases). The game ends a frame after every present, so
    // it never sees this. But the load prime, a teleport's catch-up and every
    // test harness call update() over and over INSIDE one frame -- the kill
    // test streams a fresh ring 120 updates at a time for eighteen species --
    // and all three kinds of memory grow until a command list cannot close.
    // It is also the likely end of the 2026-09-20 "load the world in before
    // teleportation" crash, which died the same way inside one frame.
    //
    // So World ends the device frame itself once it has recorded more since
    // the app's last one (frameMark) than a frame ever does: an ordinary frame
    // is one submit and a few megabytes. It costs a wait only on the frame
    // three device frames back, which in a burst like this is the point.
    // -----------------------------------------------------------------------
    static constexpr int kSubmitsPerDeviceFrame = 16;
    static constexpr size_t kStagedPerDeviceFrame = size_t(256) << 20;
    int submitsSinceFrame_ = 0;
    size_t stagedSinceFrame_ = 0;
    size_t deviceFramesForced_ = 0;
    void endDeviceFrameIfDue() {
        if (submitsSinceFrame_ < kSubmitsPerDeviceFrame && stagedSinceFrame_ < kStagedPerDeviceFrame)
            return;
        device_->endFrame();
        submitsSinceFrame_ = 0;
        stagedSinceFrame_ = 0;
        ++deviceFramesForced_;
    }

  public:
    // The app's frame boundary -- see endDeviceFrameIfDue. Once per frame,
    // before anything that may call update().
    void frameMark() {
        submitsSinceFrame_ = 0;
        stagedSinceFrame_ = 0;
        if (!framesMarked_++) deviceFramesAtLoad_ = deviceFramesForced_;
        ringSignalAtFrame();
        // THE FAR BUILD IN THE BACKGROUND (see farAsync_): a request of the last frame goes to the compute queue now --
        // the last frame's work, its far descs' uploads with it, all submitted -- and a swapped-out structure's last
        // frames are told to the fence (farFreeAt_)
        if (farKickPending_ || farNeedSignal_) farAsyncKick();
    }
    void ringSignalAtFrame();      // the staging ring's epoch told to the fence (world_stream.cpp)
    static int ringSignalMode();   // V2_RING_SIGNAL
    // ...split at the first frame, because the load prime is SUPPOSED to hit
    // it and a walk is supposed not to.
    size_t deviceFramesForced() const { return deviceFramesForced_; }
    size_t deviceFramesAtLoad() const { return framesMarked_ ? deviceFramesAtLoad_ : deviceFramesForced_; }
    size_t framesMarked_ = 0, deviceFramesAtLoad_ = 0;

  private:

    // -----------------------------------------------------------------------
    // Compact whatever the device has finished building.
    //
    // `force` is the memory valve and the load-time path: it drains the device
    // first, which makes every outstanding build finished by definition. It is
    // never taken while a frame is being displayed.
    // -----------------------------------------------------------------------
    // The uncompacted structures currently being held, in bytes.
    size_t uncompactedBytes() const {
        size_t n = 0;
        for (const CompactGroup &g : groups_)
            for (const PendingCompact &p : g.items) n += size_t(p.staged.uncompactedSize);
        return n;
    }

    // -- HOW MANY GENERATIONS ONE CALL MAY COMPACT ---------------------------
    //
    // (user 2026-09-15: "just as im walking around the environment its
    // hitching".)
    //
    // THE DRAIN WAS UNBOUNDED and that is the hitch. Compaction is
    // opportunistic -- it runs when the streamer goes idle, on the reasoning
    // that idle time is free -- but a group only becomes eligible once the
    // DEVICE has finished it, so while you walk they pile up unread, and the
    // moment the streamer draws breath every one of them lands on the same
    // frame. Each carries up to kGroupSize builds, and each build cost a
    // blocking size readback plus a buffer creation (the readback is no longer
    // a wait -- see emitCompactedSize).
    //
    // MEASURED on a walk, on frames that adopted NO chunks at all:
    //
    //     61.5 ms      51.9 ms      43.1 ms      31.3 ms      29.5 ms
    //
    // A FEW BUILDS A FRAME is the whole fix. The work is identical and the
    // total is identical; it is simply not allowed to arrive all at once.
    //
    // COUNTED IN BUILDS RATHER THAN GENERATIONS, because a generation is up to
    // kGroupSize of them and each one cost a blocking size readback plus a
    // buffer creation: capping at one generation still left 23 ms frames.
    // Sixteen builds is what a group holds and four a frame drains one in four
    // frames -- fifteen a second, against a mesher that delivers two.
    //
    // -1 IS UNLIMITED and is what every non-frame caller keeps: the prime and
    // buildBlas both need the queue genuinely empty when they return, and both
    // are already synchronous by design.
    bool drainCompactions(bool force, int maxItems = -1);

    size_t pendingItems() const {
        size_t n = 0;
        for (const CompactGroup &g : groups_) n += g.items.size();
        return n;
    }

    // A chunk build that is no longer the chunk's -- see the drain. Loads
    // (`direct`), held models (their own generation check) and owner-less
    // loose builds answer false and keep their own rules.
    bool staleChunkBuild(const PendingCompact &p) const {
        (void)p;
        return false;   // no chunk builds since the terrain went (2026-10-09)
    }

    // -----------------------------------------------------------------------
    // Record a batch of chunk builds. Returns immediately with the UNCOMPACTED
    // structures, which are perfectly good structures -- they are simply bigger
    // than they need to be, and that is a problem for three frames from now.
    // -----------------------------------------------------------------------
    Blas recordHorizonBuild(const VoxMesh &m, long long key, int sub);

    size_t bigTris_ = 0;
    int bigCx_ = 0, bigCz_ = 0;
    bool bigFar_ = false;
  public:
    void takeBiggestBuild() { bigTris_ = 0; }
  private:
    Blas recordChunkBuild(const VoxMesh &m, long long key, bool farRing = false, int part = 0);

    // -- THE BLADES, A FRAME OR TWO AFTER THE GROUND (ChunkBuild::grassMesh) --
    struct GrassBuild {
        long long key = 0;
        uint64_t serial = 0;
        VoxMesh mesh;
    };
    std::deque<GrassBuild> grassQ_;

    // -- ONE BUILD BUDGET A FRAME (2026-10-06, user: "anything else we can do
    //    for running?" -- "implement 1 and 2") ------------------------------
    // The near ground, the queued blades and the far ring each had a budget of
    // their own, and on a run they landed on the same frame: in the slowest 2%
    // of frames "stream" was ~4 ms of GPU on top of the trace. Every build
    // recorded in a frame counts here (recordBuild); the near ground takes
    // first, the blades and the far ring what is left -- never less than one
    // of each a frame, so nothing starves. The load and a hop are not held.
    static constexpr size_t kBuildTrisFrame = 200000;
    // V2_BUILD_TRIS=<n> overrides it, for the 1% lows A/B (2026-10-08); and
    // V2_GRASS_AHEAD=<n> the grass patches built ahead a frame (tickGrassStages)
    static size_t buildTrisCap() {
        static const size_t c = std::getenv("V2_BUILD_TRIS") ? size_t(std::atoll(std::getenv("V2_BUILD_TRIS")))
                                                              : kBuildTrisFrame;
        return c;
    }
    static size_t grassAheadOverride() {
        static const size_t g = std::getenv("V2_GRASS_AHEAD") ? size_t(std::atoll(std::getenv("V2_GRASS_AHEAD"))) : 0;
        return g;
    }
    size_t buildTrisFrame_ = 0;
    // V2_STREAM_OLD=1: the 2026-10-08 streaming speed-ups off -- one near chunk a
    // frame, four only from 24 ready at 1x the budget, 160 grass patches a frame,
    // the blade queue's extra builds off (its one-a-frame and nearest-first stay:
    // those fixed grass that never came). For the A/B of item 4 of "do all 4".
    static bool streamOld() {
        static const bool o = std::getenv("V2_STREAM_OLD") != nullptr;
        return o;
    }
    static bool buildBudgetOff() {   // V2_BUDGET_OFF=1: each kind on its own budget, as before (A/B)
        static const bool off = std::getenv("V2_BUDGET_OFF") != nullptr;
        return off;
    }
    // -- ...AND THE RING CENTRED A LITTLE AHEAD OF A MOVING EYE (option 2) --
    // see World::update: up to one chunk ahead along the smoothed velocity, so
    // the next row is asked for -- and built, inside the budget -- before the
    // eye reaches it. V2_LEAD_OFF=1 centres it on the eye as before.
    Vec3 leadPrev_{0, 0, 0};
    std::chrono::steady_clock::time_point leadT_{};
    bool leadHave_ = false;
    float leadVx_ = 0.0f, leadVz_ = 0.0f;
    uint64_t grassSerialNext_ = 1;
    void buildChunkGrass(Chunk &c, long long key, const VoxMesh &m);
    bool tickChunkGrass();             // World::update: the queue, one or two a frame
    void releaseChunkGrass(Chunk &c);  // the blades' triangle range back (the structure goes with the Chunk)

  public:
    // -----------------------------------------------------------------------
    // THE SWELL, ONE CHUNK AT A TIME.
    //
    // A wave step re-meshes every water chunk, and the meshing is not the cost:
    // the heights never move, so a re-mesh reuses the cached ColumnStack and
    // only recomputes the crests -- two sines a column, about 0.04 ms a brick.
    // What is expensive is the STRUCTURE. Measured at load, 655 ms to build 625
    // chunks, so **1.05 ms per chunk BLAS**, and it is main-thread work.
    //
    // THAT IS WHY THIS IS STAGGERED RATHER THAN SYNCHRONOUS. A 5,000 m2 lake
    // covers about eight chunks; re-meshing all of them on one tick is 8.4 ms
    // of BLAS in a single frame -- half a 60 fps budget, arriving ten times a
    // second as a visible hitch. Spread over frames at chunksPerTick each, the
    // same work costs about a millisecond a frame and the whole lake still
    // completes a step at waveHz.
    //
    // The swell then travels across a big lake instead of the entire surface
    // snapping between two shapes, which is both cheaper and more like water.
    //
    // NOT A NEW PATH. A wave tick is exactly a re-request, the same call an
    // edit makes -- so it inherits the worker pool, the adoption batching, the
    // compaction queue and every guard those already have.
    // -----------------------------------------------------------------------
    // ----------------------------------------------------------------
    // OFF, AND THE REASON IS NOT THE COST.
    //
    // This works and is cheap enough -- 8.17 ms of worker mesh and 1.05 ms of
    // main-thread BLAS a chunk, about 6% of the main thread staggered at one
    // chunk a frame. It is off because of how it LOOKS.
    //
    // A crest is 0..waveVoxMax voxels, so at 10 cm a column has three
    // possible heights. Moving the phase does not animate the lake, it cuts
    // between still frames of it, and no update rate changes that -- the
    // states are discrete. Worse, staggering across chunks means neighbours
    // hold different phases, so the surface tears at every chunk seam.
    //
    // The continuous motion lives in the shading normal instead (see the
    // water branch in Trace.cs.slang), which is free and cannot tear. The
    // geometry's job is the silhouette, and a static crest does that just as
    // well as a moving one.
    //
    // Kept rather than deleted: if the voxels ever get small enough, or an
    // amplitude of eight-plus voxels is wanted, this is the machinery and it
    // is measured.
    // ----------------------------------------------------------------
    float waveHz = 9.7f;      // v4 derived this from the wave spectrum
    int chunksPerTick = 1;    // how much BLAS to spend on the swell per frame
    bool wavesAnimate = false;

    void tickWaves(float dt);

    size_t waterChunks() const {
        size_t n = 0;
        for (const auto &kv : chunks_) if (kv.second.hasWater) ++n;
        return n;
    }

  private:
    float waveClock_ = 0.0f;
    std::vector<std::pair<int, int>> waveRing_;
    size_t waveCursor_ = 0;

    // -----------------------------------------------------------------------
    // A held model's structure, RECORDED RATHER THAN BUILT, so it is legal
    // inside a frame.
    //
    // This is recordChunkBuild with a different destination, and it exists
    // because buildBlas below is not usable here and says so: it is the load
    // path, it forces a compaction drain and two blocking submits, and the note
    // over drainCompactions is explicit that the forced path "is never taken
    // while a frame is being displayed". Calling it from a running frame while
    // the streamer also had work in flight took the device out -- present
    // returned E_FAIL after about a hundred rebuilds.
    //
    // What comes back is the UNCOMPACTED structure, which is a perfectly good
    // structure and is exactly what a chunk is handed for its first few frames.
    // The compacted one replaces it whenever the group it belongs to is drained,
    // by the ordinary unforced path, on a frame that can afford it.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // A STRUCTURE FOR SOMETHING THAT CAME LOOSE, BUILT DURING A FRAME.
    //
    // buildBlas below CANNOT be called here and says so: it forces a compaction
    // drain and two blocking submits, and doing that from a running frame while
    // the streamer had work in flight took the device out -- present returned
    // E_FAIL after about a hundred rebuilds. A chip off a rock happens several
    // times a second, so that path was a crash with a fuse on it.
    //
    // This records exactly as a chunk does and hands back the UNCOMPACTED
    // structure, which is a perfectly good structure -- it is what every chunk
    // draws with for its first few frames. The compaction still happens on a
    // frame that can afford it, and its result is DROPPED: the item carries no
    // owner, so the drain finds no chunk for it and releases it, which that
    // code already treats as ordinary. The cost is a little memory for a body
    // that is about to be absorbed anyway.
    // -----------------------------------------------------------------------
    Blas recordLooseBuild(const VoxMesh &m);

    Blas recordFlyerBuild(const VoxMesh &m, int index) {
        CompactGroup &grp = openGroup();
        Staged g = recordBuild(m, &grp);
        Blas raw;
        raw.buffer = g.uncompacted;
        raw.as = g.as;
        raw.range = g.range;   // a slab range, when it got one -- freed when both let go

        PendingCompact p;
        p.staged = std::move(g);
        p.flyer = index;
        grp.epoch = epoch_;
        grp.items.push_back(std::move(p));
        return raw;
    }

    Blas recordHeldBuild(const VoxMesh &m, int index) {
        CompactGroup &grp = openGroup();
        Staged g = recordBuild(m, &grp);
        Blas raw;
        raw.buffer = g.uncompacted;
        raw.as = g.as;
        raw.range = g.range;   // a slab range, when it got one -- freed when both let go

        PendingCompact p;
        p.staged = std::move(g);
        p.held = index;
        p.heldGen = heldGen_[size_t(index)];
        grp.epoch = epoch_;
        grp.items.push_back(std::move(p));
        return raw;
    }

    // -----------------------------------------------------------------------
    // One structure, synchronously. The models and the water only.
    //
    // Load time has no frame to protect, so this takes the simple road: record,
    // drain, compact. It goes through the same recording and compaction code as
    // a chunk so there is one build path and not two that can drift apart.
    // -----------------------------------------------------------------------
    Blas buildBlas(const VoxMesh &m) {
        Blas result;
        CompactGroup &grp = openGroup();
        PendingCompact p;
        p.staged = recordBuild(m, &grp);
        p.direct = &result;
        grp.epoch = epoch_;
        grp.items.push_back(std::move(p));
        drainCompactions(true);
        // The compacting copy is only RECORDED by the drain, and the buffers it
        // reads have already gone back to the pools. A second sync point is
        // what makes their release honest now rather than at whatever frame
        // boundary happens to come next.
        syncPoint();
        return result;
    }

    // ------------------------------------------------------------ templates
    void loadModelSet(const std::vector<std::string> &paths, std::vector<ModelTemplate> *out,
                      bool multiModel, bool quiet, uint32_t mossSeed = 0,
                      bool perches = false, int upscale = 0,
                      // Every colour these models actually use, for the caller
                      // that wants to paint something else in the same stone.
                      std::vector<std::array<uint8_t, 4>> *colourSink = nullptr,
                      // NON-ZERO REPLACES THIS MODEL'S GREENS with that
                      // material instead of minting palette entries for them.
                      // A flower's stem is grass, and saying so here means it
                      // wears the grass RAMP -- the same six shades, picked per
                      // voxel on the device -- rather than one authored green
                      // that matches nothing it is standing in.
                      uint8_t stemId = mat::AIR,
                      // ...AND THIS ONE IS LAST FOR A REASON. Inserting it into
                      // the middle of this list renumbered every positional
                      // argument after it, and the rock loaders pass colourSink
                      // and stemId positionally -- which the compiler caught,
                      // but only because the types happened to disagree.
                      bool solidify = false,
                      // ...AND SO IS THIS ONE, for the same reason. See above.
                      //
                      // HOW HARD THIS SET FOLDS ITS COLOURS ONTO THE TABLE.
                      // Zero is what every set shipped with: each colour gets
                      // its own entry, subject only to the quantised bucket
                      // forModelColor already dedupes on. Non-zero lets a colour
                      // SHARE an entry already in the table within that
                      // distance.
                      //
                      // ONLY THE OAK PASSES ONE, and only because the table has
                      // no room -- see the note at its call. Folding is not free
                      // and it is not a default: a shared entry carries the
                      // MATERIAL of whatever minted it, so a set that folds is
                      // a set that has agreed to wear another's surface.
                      int matchTol = Palette::kModelMatch,
                      // -- ...AND THE OTHER HALF OF stemId, 2026-09-19 -----
                      //
                      // (user: "make all the flowers in the cherry forest
                      //  pink", "make the mushrooms in the cherry forest pink.
                      //  keep the white base of the mushroom the same".)
                      //
                      // stemId catches a model's GREEN and hands it to a ramp.
                      // This catches its COLOUR -- the bloom of a flower, the
                      // cap of a mushroom -- and hands it to another, so the
                      // cherry wood's decorations are pink with no second set
                      // of .vox files existing anywhere.
                      //
                      // WHAT IT LEAVES ALONE IS THE POINT. The test is
                      // "chromatic, and not green", so a mushroom's white stem
                      // and a flower's grey are exactly as authored -- which is
                      // the ask in the user's own words.
                      //
                      // BY LUMINANCE over the set, the rule the crowns use --
                      // see tools/cherry_from_oak.py. A nearest-colour match
                      // would collapse every petal onto one pink.
                      //
                      // APPENDED, NOT INSERTED. See the two notes above about
                      // what putting a parameter in the middle of this list
                      // did to the rock loaders.
                      uint8_t bloomBase = mat::AIR,
                      uint8_t bloomCount = mat::CPINK_COUNT,
                      // ...AND WHICH RAMP THE MOSS ON THESE ROCKS IS GROWN
                      // FROM. See growMoss: the cherry wood's copy of the rock
                      // set passes mat::CPINK_0 and is otherwise the same load.
                      uint8_t mossBase = mat::GRASS_0,
                      // WHICH KIND OF 2x `upscale` MEANS. False duplicates
                      // every voxel into a 2x2x2 block (upscale2x) -- the same
                      // shape drawn coarser, which is what the big mushrooms
                      // want. True RESAMPLES the shape at the finer grain
                      // (revoxel2x), which is what "revoxelise it at 2x" means
                      // and what the cacti take. Appended, never inserted --
                      // see the two notes above about this list.
                      bool revoxel = false,
                      // -- IS THIS SET A CONIFER? ----------------------------
                      //
                      // (user 2026-09-20: "the cactus shrub pallete is
                      //  rendering the wrong color", "reload their color
                      //  palette completely".)
                      //
                      // TRUE FOR EVERY SET SINCE THIS FUNCTION WAS WRITTEN, and
                      // for a wood that is right: forModelColor's `conifer`
                      // turns any GREEN-DOMINANT colour into pine foliage --
                      // albedo x1.7, translucency 0.45, a floor under the blue
                      // -- which is what stops a needle crown reading as a
                      // black mass under its own shadow.
                      //
                      // A CACTUS IS NOT A CONIFER. Its authored greens are
                      // olive (106,123,46 down to 83,107,36 -- read out of the
                      // .vox), and the needle treatment lifts them into a pale,
                      // washed green that matches nothing in the file. That is
                      // the "wrong colour", and it is not the palette being
                      // stale: the art has no black and no pale green in it.
                      //
                      // APPENDED, NOT INSERTED -- see the two notes above.
                      bool conifer = true);

    // ------------------------------------------------------------------------
    // THE TREES, WHICHEVER WOOD THIS IS.
    //
    // Birches load into pines_ and that is not a shortcut -- it is the point.
    // Everything downstream of this vector is model agnostic: the scatter picks
    // an index, the collider is measured off the asset, the perch finder walks
    // the voxels looking for somewhere a thing could hang. None of it knows
    // what species it is holding, so a second vector would need a second copy
    // of all of it to say the same thing twice.
    //
    // perches=true for both. In a pine those anchors carry cones; in a birch
    // they carry the beehives -- same question asked of the crown ("a solid
    // voxel with air under it"), different thing hung from the answer.
    // ------------------------------------------------------------------------
    int solidVox = 0;   // how many sealed-in voxels fillCavities filled, for the report

    bool loadPines();

    // The 26 rocks, each its own file. The names are listed rather than
    // globbed: a fixed list means a missing file is a warning about that file
    // rather than a scene that silently has fewer rocks in it than it should.
    void loadRocks();

    // ONE FILE, TWO SETS -- the pine wood's flowers and the birch wood's, the
    // same models with their stems painted out of the two grass ramps. The
    // scatter picks the half that matches the blade it is standing in; see
    // mesher_.flowerBirch0, and loadMushrooms for the same shape.
    void loadFlowers();

    // TWO SETS FROM ONE FILE: the models as authored, then the same models
    // revoxelised at 2x. The small ones come first and mushroomBig0 is the
    // boundary, so the scatter can weight the draw between them.
    void loadMushrooms();


    // THE SIERRA'S CHAPARRAL -- kind 9, grown at load (shrubgen.h) and only in
    // a world that asks for it (VoxelTerrain::sierraShrubs). Authored colours,
    // flat, the way the desert's scrub is: a manzanita leaf is leathery and
    // bright, not a backlit needle, and the needle lift would wash it pale.
    //
    // PRIVATE ONLY. The wood's 255 shared entries were down to their last few
    // when this landed, and the chaparral's fifty-odd new colours took them --
    // so the butterflies, which load later and register into the same table,
    // lost 500 colours to the nearest shade. Every model has a table of its
    // own now, so these take nothing shared and the wood stays as it was.
    void loadChaparral();



    void loadDesert();

    // The beehive. Birch only -- see the hive pass in scene/chunks.h, which
    // hangs one in a hundredth of the trees.
    void loadHives() {
        if (!terrain.birch()) return;
        loadModelSet({decorDir + "/beehive.vox"}, &hives_, false, true);
    }

    // -- THE BUILDINGS ([B] build mode, 2026-10-04) --------------------------
    //
    // (user: "get the cottage.vox file on my desktop in let me put it in the
    //  game with the b keybind ... pressing enter to put the house in its
    //  place. I can do ctrl + z to undo".)
    //
    // game/assets/build/*.vox, each ONE model (tools/flatten_vox.py composes a
    // MagicaVoxel scene, rotations included -- this loader honours none). Own
    // palettes, like every model. Loaded with the rest so their colour tables
    // are laid out with everyone else's: a colour minted after World::build
    // renders flat.
    void loadStructures();

  public:
    int structureCount() const { return int(structures_.size()); }
    const ModelTemplate &structureTemplate(int i) const { return structures_[size_t(i)]; }

    // Where structure `index` would stand with its middle over (x, z), turned
    // `yaw` quarter turns -- exactly the Placement placeStructure would make,
    // so the hologram and the house can never disagree about where it is.
    Placement structurePlacement(int index, float x, float z, int yaw) {
        Placement p{};
        p.kind = kStructureKind;
        p.index = index;
        p.ci = int(std::floor(x / VOXEL_M));
        p.cj = int(std::floor(z / VOXEL_M));
        p.h = terrain.heightVox(p.ci, p.cj);
        p.yaw = yaw & 3;
        p.cell = 0u;
        // THE WHOLE FOUNDATION STANDS, ITS FOOT 5 VOXELS IN THE GROUND (user
        // 2026-10-04: "you are cutting the foundation off in the cottage.vox
        // file. give me all of the foundation and push it down like 5 voxels
        // into the sand" -- it was sunk to its plinth's top, structureGround_).
        // makeInstance stands it at (h + 1 - decorSink - extraSink) voxels and
        // the sink for this kind is 1, so the bottom layer starts 5 under the
        // terrain's top.
        p.extraSink = kStructureFootVox - 1;
        return p;
    }

    // The hologram's transform: three rows taking a WORLD point to the model's
    // VOXEL coordinates -- the inverse of the instance makeInstance would make.
    void structureHoloRows(const Placement &p, float rows[12]) {
        V6Instance info{};
        // the model's quarter turn about its column, as makeInstance laid it (no
        // decor band since the terrain went: the transform is made here)
        (void)info;
        static const float kRot[4][9] = {{1, 0, 0, 0, 1, 0, 0, 0, 1}, {0, 0, 1, 0, 1, 0, -1, 0, 0},
                                         {-1, 0, 0, 0, 1, 0, 0, 0, -1}, {0, 0, -1, 0, 1, 0, 1, 0, 0}};
        RtInstanceDesc inst = {};
        writeTransform(inst, kRot[p.yaw & 3], float(p.ci) * VOXEL_M, float(p.h + p.yOff - p.extraSink) * VOXEL_M,
                       float(p.cj) * VOXEL_M);
        // world = R * local + T, local in metres; voxel = local / VOXEL_M
        for (int r = 0; r < 3; ++r) {
            float tdot = 0.0f;
            for (int c = 0; c < 3; ++c) {
                rows[r * 4 + c] = inst.transform[c][r] / VOXEL_M;   // R transposed
                tdot += inst.transform[c][r] * inst.transform[c][3];
            }
            rows[r * 4 + 3] = -tdot / VOXEL_M;
        }
    }

    // Put one down. It belongs to the chunk under its middle; if that chunk is
    // resident it shows at once, and it comes back on every adopt after.
    void placeStructure(const Placement &p) {
        PlacedStructure ps;
        ps.p = p;
        ps.key = chunkKey(floorDiv(p.ci, CHUNK_VOX), floorDiv(p.cj, CHUNK_VOX));
        placed_.push_back(ps);   // (nothing to draw it into since the terrain went)
    }

    // Ctrl+Z: take the newest one away. Hidden in place (mask and collider),
    // exactly as a felled tree is, and gone from placed_ so no adopt brings it
    // back. Returns false when there is nothing to undo.
    bool undoStructure() {
        if (placed_.empty()) return false;
        const PlacedStructure ps = placed_.back();
        placed_.pop_back();
        if (auto it = chunks_.find(ps.key); it != chunks_.end() && ps.slot >= 0) {
            Chunk &c = it->second;
            if (size_t(ps.slot) < c.decorDesc.size()) c.decorDesc[size_t(ps.slot)].instanceMask = 0;
            for (Solid &sl : c.solids)
                if (sl.decorSlot == ps.slot && sl.modelKind == kStructureKind) {
                    sl.hx = sl.hz = 0.0f;
                    sl.col = nullptr;
                    sl.vol = nullptr;
                }
            rebuildTlas();
        }
        return true;
    }
    int placedCount() const { return int(placed_.size()); }

  private:
    // One placed structure onto its (just adopted, or resident) chunk: the
    // instance, its DecorAt, and its voxel collider, at the END of the decor so
    // no scatter slot moves.
    void appendStructure(Chunk &c, PlacedStructure &ps);

    // -- THE TREE FRUIT: AN APPLE AND AN ORANGE ---------------------------
    //
    // (user 2026-09-17: "add apples and oranges to some of the trees in the
    //  oak forest. import the v1 mechanics of this.")
    //
    // OAK ONLY, and the gate is the same one loadHives uses: no model set
    // means no pass, with no second flag to keep in step.
    //
    // A FRUIT'S CROWN IS TWO THINGS: a BLADE and a STALK, and they are not
    // the same colour. Each fruit is 19 voxels of flesh and 3 to 5 of crown;
    // of those the apple's (1,1,3) and (0,1,4) are the stalk, authored
    // (143,95,74), and the rest is blade, authored (178,199,107).
    //
    // THE BLADE WEARS THE OAK'S OWN CANOPY, WHICH IS WHAT stemId IS FOR.
    // That green belongs to the bake rather than to this wood; handed to
    // stemId it is replaced by the crown's own entry instead of minting a
    // fourth green, which is exactly what the browser engine does with
    // `near(fj.pal[fj.nbody], OAKLEAF)`, and exactly what a flower's stem
    // already does with the grass ramp.
    //
    // THE STALK DOES NOT, AND THAT IS THE POINT (user 2026-09-18: "the
    // apples stem is not brown but green"). stemId only claims a model's
    // GREEN-DOMINANT colours, so a brown walks past it into forModelColor
    // and mints an entry of its own -- and forModelColor classifies a
    // non-green as bark, which is the look a stalk wants: rough, opaque, no
    // canopy translucency. Two voxels is far under the fell collider's
    // kFellFillFrac (9 of 64 in a 0.4 m cell), so calling them wood there
    // cannot add a box, which is the one thing the foliage bit decides.
    //
    // THE SPLIT IS NOT VISIBLE FROM fruit.json -- the bake pools stalk and
    // blade into one voxel-weighted mean and three greens outvote two
    // browns, so it arrives olive. tools/vox_from_fruit_json.py recovers it
    // from apple/00.vox, the same way and by the same hue rule the browser
    // engine's assets/bow.js does. If a stem ever goes green again, that is
    // the tool to run, not this function to change.
    //
    // SO THE FRUIT COSTS THREE PALETTE ENTRIES: one red, one orange, one
    // brown. All three are minted at tolerance 0 rather than folded,
    // because a fruit that shares an entry with something near it is a
    // fruit you cannot see in a crown.
    void loadFruit() {
        if (!terrain.oak()) return;
        // THE NEAREST CANOPY entry to the blade's authored green -- not the
        // nearest entry, which is a different question and gave a wrong
        // answer here. See Palette::nearestFoliage for the measurement.
        const uint8_t leaf = palette.nearestFoliage({178, 199, 107, 255});
        loadModelSet({decorDir + "/fruit_apple.vox", decorDir + "/fruit_orange.vox"},
                     &fruit_, false, true, 0u, /*perches=*/false, /*upscale=*/0,
                     /*colourSink=*/nullptr, /*stemId=*/leaf ? leaf : mat::AIR,
                     /*solidify=*/false, /*matchTol=*/0);
    }

    void loadPinecones() {
        loadModelSet({decorDir + "/pinecone.vox"}, &pinecones_, true, false);
        loadedPinecones = int(pinecones_.size());
        genModels_.clear();   // the last set that reads a generated model -- see generateModels
    }

    // -- GROW EVERY MODEL THAT IS NOT LIFE --------------------------------
    //
    // (user 2026-09-26: "remove the 26 rocks from the world and generate new
    //  realistic rocks that would be believable in the pine forest ...
    //  procedurally generate the pine trees. dont remove the assets from the
    //  files ... everything is now procedurally generated with the exception
    //  of the life.")
    //
    // Each generated model is registered under the PATH of the asset it
    // replaces, so every loader -- and every second load of the same file
    // (the birch-stem flowers, the upscaled mushrooms, the desert's stones) --
    // gets the generated one without a single call site knowing. Slot sizes
    // match the assets, so the scatter's tuning (spacing, burial depth, the
    // small-rock cut) holds. Fixed seeds: the same world grows the same things.
    std::string desertCactusPath(int i) const { return cactusDir + "/cactus_gen_" + std::to_string(i + 1) + ".vox"; }
    std::string desertShrubPath(int i) const { return shrubDir + "/shrub_gen_" + std::to_string(i + 1) + ".vox"; }
    std::string desertTreePath(int i) const { return decorDir + "/desert/tree_gen_" + std::to_string(i + 1) + ".vox"; }
    std::string desertStonePath(int i) const { return decorDir + "/rocks/desert_gen_" + std::to_string(i + 1) + ".vox"; }
    std::string swampTreePath(int i) const { return decorDir + "/swamp/tree_gen_" + std::to_string(i + 1) + ".vox"; }
    std::string tropicsPalmPath(int i) const { return decorDir + "/island/palm_gen_" + std::to_string(i + 1) + ".vox"; }
    std::string tropicsTreePath(int i) const { return decorDir + "/island/tree_gen_" + std::to_string(i + 1) + ".vox"; }
    std::string swampShrubPath(int i) const { return decorDir + "/swamp/shrub_gen_" + std::to_string(i + 1) + ".vox"; }
    std::string arcticShrubPath(int i) const { return decorDir + "/arctic/shrub_gen_" + std::to_string(i + 1) + ".vox"; }
    // -- THE GENERATED MODELS, CACHED ON DISK (user 2026-09-28: "make the game
    //    load faster") ----------------------------------------------------------
    //
    // Every generator is a pure function of its seed and of this build's code,
    // so the ~400 models are the same on every boot of the same build -- and
    // growing them was 6.5 s of a 38.7 s warm boot. They are written once, run-
    // length encoded (a tree's box is mostly air), to %TEMP%/voxelbit-cache/
    // genmodels.bin, and read back on the next boot instead of grown.
    //
    // THE KEY IS THE BUILD AND THE WORLD'S SWITCHES -- the cover cache's rule:
    // __DATE__ __TIME__ changes on every build, so no cache ever outlives the
    // code that grew it, and the flags below decide which sets exist at all.
    // Anything wrong with the file -- key, size, truncation -- is a miss, and a
    // miss is only the old path.
    //
    // ...AND THE DIRECTORIES (user 2026-09-28: "I see old tree assets and old
    // rock assets"). Every entry is stored under its FULL PATH, and the loaders
    // look a model up by the path THEY were handed -- so a cache written by a
    // launch whose asset dirs were spelled "C:/voxelbit/game/..." and read by
    // run.bat's "C:\voxelbit\game\..." was a HIT whose ~350 paths matched
    // nothing: every generated pine, birch, oak and rock fell back to the old
    // .vox on disk, and the tree list's bases shifted so oaks stood in the
    // birch wood. The dirs are in the key now, and the file is named by a hash
    // of the key, so two launchers keep two caches instead of fighting over one.
    //
    // ...AND THE BUILD STAMP ONLY WHEN THE SOURCE CANNOT BE VOUCHED FOR (user
    // 2026-09-29, the boot-time pass). __DATE__ __TIME__ went cold on every
    // build of anything, which is ~7 s on most development launches. The
    // generators are self-contained headers, so a hash of them -- plus this
    // file's registration and cache code, from genCacheKey to the end of
    // generateModels -- is the code's whole share of the key. See
    // core/srcstamp.h for when it refuses and the stamp comes back.
    static const std::string &genCodeStamp();
    std::string genCacheKey() const {
        char buf[200];
        std::snprintf(buf, sizeof buf, "GENMODELS5|%s|%d%d%d%d%d%d", genCodeStamp().c_str(), int(treeSnowWanted()),
                      int(terrain.sierraShrubs), int(terrain.hasOakMap()), int(terrain.birch()),
                      int(terrain.hasDesertMap()),
                      int(terrain.hasSwampMap()) + 2 * int(terrain.hasArcticMap()) + 4 * int(terrain.hasTropicsMap()));
        return std::string(buf) + "|" + pineDir + "|" + decorDir + "|" + birchDir + "|" + oakDir + "|" +
               cactusDir + "|" + shrubDir;
    }
    std::string genCachePath() const {
        uint64_t h = 1469598103934665603ull;   // FNV-1a of the key
        for (const char c : genCacheKey()) h = (h ^ uint8_t(c)) * 1099511628211ull;
        char name[48];
        std::snprintf(name, sizeof name, "genmodels-%016llx.bin", static_cast<unsigned long long>(h));
        std::error_code ec;
        return (std::filesystem::temp_directory_path(ec) / "voxelbit-cache" / name).string();
    }
    static void genPut32(std::vector<uint8_t> &b, uint32_t v) {
        for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k)));
    }
    static bool genGet32(const std::vector<uint8_t> &b, size_t &o, uint32_t *v) {
        if (o + 4 > b.size()) return false;
        *v = uint32_t(b[o]) | uint32_t(b[o + 1]) << 8 | uint32_t(b[o + 2]) << 16 | uint32_t(b[o + 3]) << 24;
        o += 4;
        return true;
    }
    void saveGenCache() const;
    bool loadGenCache();

  public:
    // -- THE GENERATED MODELS, STARTED EARLY (the boot-time pass, 2026-09-29) -
    //
    // generateModels is a function of the asset dirs and the terrain's flags
    // (snow, shrubs, which regions exist) and of nothing about the spawn, so
    // the app starts it on a thread once those are final and the spawn search
    // runs beside it -- 0.75 s of cache read (or the whole generation, cold)
    // that the load thread no longer waits for. build() collects it. It
    // writes only genModels_ and the chaparral counts, which nothing reads
    // before build.
    void prefetchGenerated() {
        // (no generated models since the terrain went)
    }

  private:
    std::future<void> genPrefetch_;
    void generateModels();

    // -----------------------------------------------------------------------
    // THE ASSET EDITOR'S STAGE -- a white floor under an empty sky.
    //
    // Built once, on the first U, and kept: it is a fixed object with no
    // streaming behind it, which is the whole point of the editor. The wood is
    // not unloaded when you step onto it -- the ring keeps its chunks resident
    // so that coming back is instant -- it is simply not put in the structure.
    // See rebuildTlas.
    //
    // MADE OF 10 cm VOXELS, like everything else here, and that is not
    // decoration: the editor exists to look at models at the size they will be
    // in the world, so its floor has to be the same lattice they sit on. A
    // quad with a grid texture would have been a tenth of the triangles and a
    // lie about scale.
    //
    // THE GRIDLINES ARE VOXELS TOO, one metre apart -- every tenth column, in
    // both directions. A metre is the unit a model gets judged in ("is that
    // bird too big for a branch"), and ten voxels is what a metre IS here, so
    // the line falls on the lattice rather than across it.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // THE FOUR TOOLS OFF THE WORKBENCH.
    //
    // (user 2026-09-26: "replace the current 3D ui with different objects ...
    //  use the assets in workbench.vox". Quit is the red pliers, back the
    //  hammer, settings the wrench, Discord the pencil.)
    //
    // They were one button.vox loaded four times and TINTED -- every voxel of
    // it one red, so a palette swap was a colour change. The tools are painted
    // (a grey ramp on the heads, wood on the handles, yellow and pink on the
    // pencil) so they keep the file's own palette and nothing is tinted. The
    // WORD over each still wears kBtnRgb; it is how the four are told apart at
    // a glance and the red one is still the one that ends the session.
    //
    // PIECES BY SCENE-GRAPH INDEX, and that is the fragile part. workbench.vox
    // is six separate shapes -- 0 hammer, 1 saw, 2 wrench, 3 ruler, 4 pencil,
    // 5 pliers -- and nothing in the format names them. Re-author the file and
    // the order may move; the start-up line prints each tool's size so a swap
    // shows up there rather than as a hammer labelled "discord".
    //
    // Each tool is ONE VOXEL THICK in file y, which toWorldWhole turns into the
    // panel's `into` -- so they stand flat, face on to the player, 5 voxels
    // tall like the ball they replace.
    //
    // EXACT COLOURS (matchTol 0). The heads are the same seven-step grey ramp
    // as the held stone kit (107..147), and at kLifeMatch it would come back as
    // whatever grey the wood already held -- the quantiser trap in the .vox
    // notes. Anything the shared table refuses goes to the model's own table.
    // -----------------------------------------------------------------------
    static constexpr int kToolPiece[4] = {5, 0, 4, 2};   // pliers, hammer, pencil, wrench
    static constexpr int kToolButtons = 4;               // ...the workbench's; 4 and 5 are the globe and the book
    void loadRoomButtons();
    void loadVolumeSlider();   // the 3D sound slider's two models -- world_level.cpp
    void loadPauseCompass();   // the animated compass in the wrench's slot -- world_arcade.cpp

    void buildStage();

    // -----------------------------------------------------------------------
    // THE LEVEL'S VOXELS AND ITS COLOURS -- at start-up, with everything else.
    //
    // WHY THIS IS NOT LAZY, when the deck it sits beside is. Palette entries are
    // served FIRST COME and there are 255 of them for the whole world; whatever
    // registers last is what gets handed mat::AIR and silently stops being
    // drawn. A level built on the keypress that opens it would be asking after
    // the trees, the rocks, the flowers, the ground ramps and the held kit --
    // last in the queue, for an asset that wants twenty-odd entries at once.
    // That is the exact shape of the bug that took the stone tools and then the
    // pause room; HeldItem::prewarmColors is the fix both times and this is the
    // same move. See the palette notes in scene/voxelworld.h.
    //
    // THE STRUCTURE IS STILL LAZY, and that is the half worth deferring: half a
    // million voxels is half a million triangles and a BLAS to match, and most
    // runs never press the key. buildLevelBlas does that on arrival.
    //
    // A MISSING FILE IS A WARNING, NOT A FAILURE. The .fbx it is voxelised from
    // is gitignored, so a fresh clone has no map until tools/voxelize_arcade.py
    // is run, and refusing to start the wood over that would be absurd.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // WHICH MAPS ARE IN THE ARCADE -- read beside the .vox, never named here.
    //
    // See the LevelMap struct for why this is a sidecar. The format is one map
    // a line, "name x0 z0 x1 z1" in VOXELS of the level grid, '#' to end of
    // line is a comment. Written by tools/voxelize_arcade.py in the same run
    // that writes the voxels.
    //
    // A MISSING FILE IS NOT AN ERROR. It means an asset built before this
    // existed, or by hand -- /locate then has no map names to offer and
    // everything else works exactly as it did. Saying so once is worth more
    // than failing to load a level over it.
    // -----------------------------------------------------------------------
    void loadLevelMaps();

    bool loadLevel();

    // -----------------------------------------------------------------------
    // THE LEVEL'S OWN PALETTE -- after the kit, and that is not negotiable.
    //
    // (user 2026-09-17: "surely we can have multiple color paletes for multiple
    // worlds?")
    //
    // Palette::beginLevelTable says what a second table is and why the level is
    // allowed one. This is the caller that decides WHAT IS STILL SHARED, which
    // is the only judgement in the whole thing:
    //
    //   * the fixed mat:: band, 0 .. TREE_BASE. The level borrows BGRASS_0 for
    //     its lawns and ROCK for the bulb's flex, and every ramp the device
    //     spreads in groundShade() lives in there.
    //   * every entry the HELD KIT wears (heldMtl_). You carry the axe and the
    //     rifle through [O] and they must not change colour on the way.
    //   * every entry the WOOD'S FLOWERS wear, because dressLevel stamps those
    //     models' own voxels into the map -- wood art standing in a level.
    //
    // Everything else the wood owns -- every tree, rock, animal, butterfly and
    // bird -- is invisible from inside the level, so its entries are free. That
    // is roughly 130 of them against the dozen the map wants, which is the
    // difference between a table that is full and one that is not.
    // -----------------------------------------------------------------------
    bool buildLevelPalette();

    // -----------------------------------------------------------------------
    // THE PENDANT'S ART AND ITS TWO COLOURS -- at start-up, with the level.
    //
    // (user 2026-09-17: "use the same lightbulb from the original ui white
    // box".) That box is the pause room, which was deleted -- but the ART
    // survives on disk and the tracer's hook for it survives in the shader, so
    // this is the room's own bulb put somewhere new rather than a new one. The
    // glass colour, the saturation split, the cap-down flip and the flex are
    // all buildRoom's, recovered from the commit that removed the room.
    //
    // THE COLOURS ARE MINTED HERE AND THE GEOMETRY IS STAMPED LATER, which is
    // the same split the level itself runs on and for the same reason: palette
    // entries are served first-come, dressLevel does not run until the first
    // [O], and a colour asked for at that point is a colour handed mat::AIR.
    // The glass going AIR would be a room with an invisible light in it.
    //
    // AND THE GLASS IS ALSO THE SWITCH. V6Params::bulbMtl is one field for
    // "which material is the bulb" and "is the bulb on", so there is no state
    // where one is set and the other is not -- see the note in Shared.slang.
    void loadLevelBulb();

    // -----------------------------------------------------------------------
    // WHAT GROWS ON THE MAP, AND WHAT HANGS IN IT -- stamped into a COPY.
    //
    // (user 2026-09-17: "I also want to have grass strands with flowers on the
    // grass as well in nuketown" / "put a lightbulb in the dark rooms".)
    //
    // -- THE COPY IS THE WHOLE DESIGN, NOT AN IMPLEMENTATION DETAIL ---------
    //
    // This runs on `a`, the display asset buildLevelBlas is about to mesh, and
    // NEVER on levelVol_. levelVol_ is the COLLIDER (see levelSolid, which
    // hands the walk both it and levelColTop_), so a blade of grass written
    // there is a blade of grass you climb: `blocked()` tests the body's box
    // against those voxels and `solidColumnTopBelow` would stand you on top of
    // the sward. The wood does not have this problem because its blades are
    // terrain geometry and its collider is a heightfield; here one array is
    // both, so the only place to put scenery is a copy of it.
    //
    // levelColTop_ is therefore also LEFT ALONE, and is read here rather than
    // recomputed -- it already says where the ground is, and the ground is the
    // one thing none of this may move.
    //
    // ONCE, LAZILY, on the first [O]. Everything it spends is already paid for:
    // the grass is mat::BGRASS_0 (the level's own greens map onto it at load),
    // the flowers are the wood's flower models with their palettes long since
    // registered, and the bulb's two colours were minted at start-up for the
    // reason written over levelGlassMtl_.
    // -----------------------------------------------------------------------
    void dressLevel(SparseAsset *a);

    // The pause room's pendant, rebuilt where the room's own buildRoom put it.
    //
    // THE MODEL IS AUTHORED CAP-DOWN and is read bottom-up here for it -- the
    // room's note is worth keeping because the symptom was a glowing ball with
    // its screw cap hanging underneath and the flex growing out of the glass.
    //
    // GLASS AND CAP ARE TOLD APART BY SATURATION, not by palette index, so a
    // re-authored bulb still splits the same way. Same test the level's greens
    // use, and the butterflies' yellow before either of them.
    // -- WHERE A LAMP GOES, AND IT IS AGAINST THE CEILING ----------------
    //
    // (user 2026-09-17: "have the lightbulbs attach to the cieling ... try to
    // put the lightbulbs in the center of the room at the top of the cieling".)
    //
    // The pause room hung its pendant 40 cm down on a flex, which is right for
    // a 6 m room with nothing else in it and wrong for a house: the bulbs stood
    // in mid-air with a string over them. So the model's TOP voxel sits on the
    // ceiling row and there is no flex to speak of -- the fitting is the thing
    // touching the slab.
    //
    // NOTE, DO NOT STAMP. This only records a position; stampBulbWorld draws
    // whatever is in the list. The two are separate so the player's edits and
    // the survey's findings go through the same door -- see dressLevel.
    void noteBulb(int bx, int bz, int ceilY, int SX, int SZ, int SY) {
        if (bx < 2 || bz < 2 || bx >= SX - 2 || bz >= SZ - 2) return;
        if (ceilY < 3 || ceilY >= SY - 1) return;
        if (int(levelBulbs_.size()) >= kLevelBulbMax) return;
        const int h = levelBulbAsset_.sx > 0 ? levelBulbAsset_.sy : 5;
        const int by = ceilY - h / 2;
        if (by < 2) return;
        levelBulbs_.push_back(Vec3(kLevelAtX + (float(bx) + 0.5f) * VOXEL_M,
                                   kLevelAtY + (float(by) + 0.5f) * VOXEL_M,
                                   kLevelAtZ + (float(bz) + 0.5f) * VOXEL_M));
    }

    // ...AND DRAW ONE THE LIST ALREADY HOLDS. The ceiling is found again here
    // rather than stored beside the position, so a lamp the player put under a
    // different slab still gets its fitting drawn against the right one.
    void stampBulbWorld(SparseAsset *a, const Vec3 &w) {
        const int SX = a->sx, SY = a->sy, SZ = a->sz;
        const int bx = int((w.x - kLevelAtX) / VOXEL_M);
        const int by = int((w.y - kLevelAtY) / VOXEL_M);
        const int bz = int((w.z - kLevelAtZ) / VOXEL_M);
        if (bx < 0 || by < 0 || bz < 0 || bx >= SX || by >= SY || bz >= SZ) return;
        auto solid = [&](int y) {
            return a->a.get(bx, y, bz) != mat::AIR;
        };
        int roof = by;
        while (roof + 1 < SY && !solid(roof + 1)) ++roof;
        stampBulb(a, bx, by, bz, roof);
    }

    void stampBulb(SparseAsset *a, int bx, int by, int bz, int roof);

    // -----------------------------------------------------------------------
    // THE LEVEL'S GEOMETRY, IN BLOCKS.
    //
    // (user 2026-09-17, three times: "the bullets are not making impact on the
    // terrain ... the bullets should be taking small chunks out of the
    // environment like the bow does".)
    //
    // IT WAS ONE BLAS AND THAT IS WHY IT COULD NOT BE CARVED. A chip has to
    // re-mesh whatever it damaged, and whatever it damaged was 136 M cells --
    // MEASURED at 383 ms, which is not a hitch, it is a stall. So a round hit
    // the map, `arrowChip` ran, `carveModel` refused it (the level's collider
    // has no chunk and no decor slot) and nothing happened at all. Three
    // reports, one cause, and the cause was the shape of the asset.
    //
    // CUT INTO 64-VOXEL COLUMNS -- full height, 6.4 m square -- the map is 128
    // blocks and one of them is about 1.2 M cells, which meshes in a few
    // milliseconds. That is a cost a weapon can pay.
    //
    // THE SEAMS COST NOTHING, and that is the one thing that had to be got
    // right: meshAssetBlock loops over the block and tests NEIGHBOURS against
    // the whole grid, so a face is emitted where solid meets air and never
    // where solid meets the next block. See its note.
    //
    // levelDisplay_ STAYS RESIDENT, which the single-BLAS version did not need:
    // a block rebuild has to re-read the dressed grid -- the grass, the flowers
    // and the lamps -- and re-dressing the map to carve a hole in a wall would
    // be the 383 ms back again. 130 MB for a level that is open, freed with the
    // rest of it when it is not.
    void buildLevelBlas();

    // -----------------------------------------------------------------------
    // NOTHING IN THE LEVEL FLOATS EITHER.
    //
    // (user 2026-09-17: "im breaking a light pole from the static terrain and
    //  its floating. nothing in the world should be floating. everything that
    //  gets disconnected from the static terrain becomes a rigid body.")
    //
    // THE LEVEL WAS THE ONE STATIC THING WITH NO HANGER SWEEP. The terrain has
    // dropTerrainHangers and a model has dropModelHangers; the map had nothing
    // at all, so carveLevel cut voxels and never asked what the cut had left
    // standing on air. Shoot through a light pole and the whole pole above the
    // hole simply stayed where it was.
    //
    // WHY A LOCAL BOX CANNOT DO THIS, which is what makes it a different
    // problem from the terrain's. dropTerrainHangers works inside a 27-voxel
    // cube and calls anything touching the boundary still attached. A light
    // pole is four metres of geometry: cut its base and the severed piece runs
    // straight out of any such box, so that test would call it attached every
    // time -- which is exactly the bug being reported.
    //
    // SO THE QUESTION IS ASKED PROPERLY: CAN THIS REACH THE GROUND. The
    // voxeliser lays a solid foundation under the entire footprint (see
    // tools/voxelize_arcade.py, BASE_M, and its note about there being no
    // ground outside the painted slabs), so grounded has an exact meaning here
    // that it does not have in the terrain: the flood reaches y == 0. Anything
    // that cannot is severed, whatever shape it is.
    //
    // BOUNDED BY A CAP, NOT BY A BOX. A flood out of a cut wall reaches the
    // whole building and would cost the map; it stops at kLevelHangCap and the
    // piece is then treated as ATTACHED. The two ways of being wrong are not
    // equal -- leaving a big piece standing is what the map does today, while
    // cutting a house loose because a flood ran out of budget is a building
    // falling out of the world.
    //
    // Returns how many pieces came away.
    // -----------------------------------------------------------------------
    int dropLevelHangers(Physics &ph, const Vec3 &at, int radiusVox, double nowMs);
    int fellLevelTrees(Physics &ph, const Vec3 &at, double nowMs);   // a listed tree cut through at `at`: over, whole
    void loadLevelTrees();                                             // <level>.trees, once

  public:
    bool levelTreeFoot(const Vec3 &from, Vec3 *foot);                  // the nearest standing level tree's trunk foot
  private:

    // One block, from the dressed grid. Returns how many triangles it holds.
    // Releasing first is what makes this callable again on a block that already
    // has geometry -- which is the whole point of it.
    // live = IN PLAY (a round's chip, a hanger, a felled tree, a bulb shot out): the structure recorded into this
    // frame with no wait and compacted later (recordLevelBuild), not buildBlas's full device sync -- that sync was
    // 10 ms a round, the fps.bat lag with six fighters firing (user 2026-11-14: "fps.bat is lagging hard. maybe its
    // the bullets being fired"). The load meshes every block at once and keeps the synchronous road.
    size_t meshLevelBlock(int bi, bool live = false);
    Blas recordLevelBuild(const VoxMesh &m, int bi);

    // -----------------------------------------------------------------------
    // TAKE A CHIP OUT OF THE MAP.
    //
    // BOTH GRIDS, and that is not a duplicate: levelVol_ is what the BODY walks
    // into and levelDisplay_ is what the EYE sees, and a hole that is only in
    // one of them is either a wall you can see through and not walk through or
    // the other way round. dressLevel's note explains why they are two arrays.
    //
    // A SPHERE, like every other carve in this engine -- see World::dig, whose
    // radius this shares so a bullet hole and an arrow's chip are the same size.
    //
    // ONLY THE BLOCKS IT TOUCHED are rebuilt, which is normally one and at a
    // corner is four.
    bool carveLevel(const Vec3 &at, int radiusVox, std::vector<uint8_t> *spoil = nullptr,
                    int *spoilN = nullptr, Vec3 *spoilAt = nullptr);

    void buildWater();

    // -------------------------------------------------------------- the ring
    //
    // A DISC, NOT A SQUARE (user 2026-09-13: "make the terrain renderer into
    // that of a circle instead of a square").
    //
    // It was called a ring everywhere in this file and was never one: the two
    // loops below walked [-R, R] squared, so the world reached R chunks ahead
    // along an axis and R*sqrt(2) along a diagonal. Standing still and turning
    // on the spot, the far edge of the world therefore MOVED IN AND OUT by 41%
    // -- which is what you actually see, because the edge is where the fog
    // meets nothing.
    //
    // The test is on the chunk INDEX, which makes the boundary a staircase of
    // whole chunks rather than a true circle; at 25.6 m a chunk that is exactly
    // right, because a chunk is the unit that exists or does not.
    //
    // WHAT IT COSTS, AND IT IS NEGATIVE. A disc of radius R holds pi/4 of the
    // square -- at R = 12, 441 chunks against 625 -- so this is 29% FEWER
    // chunks to mesh, upload and keep in the TLAS for the same view distance
    // straight ahead. The corners it drops were the furthest, haziest and most
    // expensive part of the frame.
    std::vector<std::pair<int, int>> askScratch_;   // see rering's request batch

    // -- THE DESTINATION, LOADED BEFORE THE PLAYER GOES THERE ----------------
    //
    // (user 2026-09-27: "when pressing g to respawn, load in the world first,
    //  then teleport the player".)
    //
    // A SECOND DISC IN THE WANTED SET, NOT A PRIME. Priming the destination in
    // the key press is what this did on 2026-09-20, and it took the device out:
    // a whole ring adopted at once is a whole ring of compaction queries read
    // back on the next frame (DXGI_ERROR_DEVICE_REMOVED in finishCompact). So
    // the destination's disc is simply ADDED to what the streamer wants: it is
    // asked for after the player's own ring, meshed by the same workers (the
    // pick is nearest the player, so it fills in once the ring is idle) and
    // adopted at the same per-frame budget as any walk -- spread, like
    // everything else. The player's ring is untouched, so the world round them
    // stays up while the other one loads. prefetchMissing() says when it is in;
    // clearPrefetch() is called at the jump, and the next rering keeps what
    // the new disc wants and lets the rest go.
    int prefCx_ = 0, prefCz_ = 0, prefR_ = 0;
    bool prefFar_ = false;   // see setPrefetch
    // HOW FAR OUT the destination's far ring is fetched before a [G] jump: 16
    // chunks, 410 m. The whole of it (30, 768 m) was 2,800 more far chunks
    // and 0.8 GB, and growing the structure heap for them mid-load cost frames
    // of 90-208 ms; past 410 m is haze, and fills in after the jump.
    static constexpr int kPrefFarChunks = 16;
    int prefFarR() const { return mini(farChunks, kPrefFarChunks); }
    int nearR_ = 0;   // see setNearRadius
public:
    // `withFar`: the destination's WHOLE far ring as well (0.4 / 0.8 m cells out
    // to farChunks) -- see prefetchFarMissing and the [G] note in app_locate.
    void setPrefetch(float x, float z, int radiusChunks, bool withFar = false) {   // not `far`: a Windows macro
        prefCx_ = floorDiv(int(floorf(x / VOXEL_M)), CHUNK_VOX);
        prefCz_ = floorDiv(int(floorf(z / VOXEL_M)), CHUNK_VOX);
        prefR_ = maxi(0, radiusChunks);
        prefFar_ = withFar;
    }
    void clearPrefetch() { prefR_ = 0; prefFar_ = false; }
    // WHAT ONE RESIDENT DETAIL CHUNK COSTS, measured: the compacted structures'
    // live slab bytes over the chunks holding them. 0 before there is a ring.
    // [G] sizes the destination's detail disc with it -- see hopTo.
    // ...and the build buffers nobody is using, handed back before [G] sizes
    // its disc: 780 MB of them sat idle at a measured press.
    // Returns the bytes let go -- they leave the device's count a frame later,
    // so the caller credits them itself.
    size_t trimIdleBuildPools(bool all = false) {
        return vertPool_.trimIdle(deviceDone_, all) + idxPool_.trimIdle(deviceDone_, all) +
               scratchPool_.trimIdle(deviceDone_, all) + rawPool_.trimIdle(deviceDone_, all);
    }
    // WHEN WINDOWS CUTS THE GAME'S VIDEO MEMORY (2026-10-06, user: "when I
    // record a video, then come back into the game, my game lags hard"). Another
    // app -- the player the take was watched in -- took ~2.5 GB, the budget fell
    // from 10.6 to 7.85 GB under the game's 9.5, WDDM paged the game out and it
    // ran at 23-31 fps for two minutes. What can go without changing a pixel
    // goes: the uncompacted copies (a forced drain), every idle build buffer
    // INCLUDING the pools' floors, and every sway kit no plant is wearing.
    // Returns the bytes let go (they leave the device's count a frame later).
    size_t shedVram(bool hard = true);   // !hard: the pools keep their floors -- see app_frame
    // THESE SLOTS ARE A REGION ALREADY DRAWN, FILLED IN AGAIN (TreeStream::update): their far trees are not urgent -- the
    // region shows its old trees until the next far build (farEvery's slow clock). V2_FAR_REFILL_URGENT=1: ignored
    void markFarRefill(int start, int n) {
        static const bool kOff = std::getenv("V2_FAR_REFILL_URGENT") != nullptr;
        if (kOff || start < 0 || n <= 0) return;
        if (farRefill_.size() < size_t(start + n)) farRefill_.resize(size_t(start + n) + 65536, 0);
        std::fill(farRefill_.begin() + start, farRefill_.begin() + start + n, uint8_t(1));
    }
    double bytesPerNearChunk() const {
        if (!asHeap_ || chunks_.empty()) return 0.0;
        return double(asHeap_->live) / double(chunks_.size());
    }
    int prefetchFarTotal() const {
        if (prefR_ <= 0 || !prefFar_ || farChunks <= prefR_) return 0;
        return int(discChunks(prefFarR()) - discChunks(maxi(1, prefR_ - kFarMargin)));
    }
    // -- THE PLAYER'S RING, HELD SMALL WHILE A DESTINATION LOADS -------------
    //
    // (user 2026-09-27: "have the loading text with the bar stay on the screen
    // without taking the player away from the game".) Playing on while the
    // destination's whole ring loads means two rings at once, and two did not
    // fit: 12.3 GB of video memory against a 10.1 GB budget, frames of 100-250
    // ms as the card paged. So while [G] loads, the player's own FULL-DETAIL
    // disc is cut to `r` chunks; past it the far ring takes over (its inner
    // edge follows nearRadius, and a near chunk lingers until its far form is
    // in -- nearMustLinger), so the land round the player turns to the 0.4 m
    // form behind the haze rather than to holes. 0 restores viewChunks.
    // `now` false: only set it, for the jump -- the old centre must not be
    // re-asked for its whole disc; the next update re-rings where they land.
    void setNearRadius(int r, bool now = true) {
        const int was = nearRadius();
        nearR_ = maxi(0, r);
        (void)was, (void)now;   // (no ring to re-ask since the terrain went)
    }
    int nearRadius() const { return maxi(1, nearR_ > 0 ? mini(nearR_, viewChunks) : viewChunks); }
    // Chunks of the destination's disc not resident yet; 0 when it is all in
    // (or when nothing is being prefetched).
    int prefetchMissing() const {
        if (prefR_ <= 0) return 0;
        int n = 0;
        for (int j = -prefR_; j <= prefR_; ++j)
            for (int i = -prefR_; i <= prefR_; ++i)
                if (i * i + j * j <= prefR_ * prefR_ && !chunks_.count(chunkKey(prefCx_ + i, prefCz_ + j))) ++n;
        return n;
    }
    int prefetchTotal() const { return prefR_ > 0 ? int(discChunks(prefR_)) : 0; }
    // THE WHOLE RING ROUND (x, z), for [G] (user 2026-09-27: "make sure that
    // you load all of the terrain before you load the player in"): how many
    // chunks of the resident disc there are not in yet, and whether anything
    // -- near or far ring -- is still being meshed or waiting to be. The
    // streamer must already be pointed at (x, z); see the hop in app_locate.
    int ringMissingAt(float x, float z) const {
        const int cx = floorDiv(int(floorf(x / VOXEL_M)), CHUNK_VOX);
        const int cz = floorDiv(int(floorf(z / VOXEL_M)), CHUNK_VOX);
        const int R = maxi(1, viewChunks);
        int n = 0;
        for (int j = -R; j <= R; ++j)
            for (int i = -R; i <= R; ++i)
                if (i * i + j * j <= R * R && !chunks_.count(chunkKey(cx + i, cz + j))) ++n;
        return n;
    }
    int ringTotal() const { return int(discChunks(maxi(1, viewChunks))); }
    // WHERE THE VIDEO MEMORY IS, in MB: the compacted structures' slabs (size
    // and live), the build pools, the triangle pool (size and used), the
    // uncompacted structures waiting, and the chunks resident. For [G]'s report.
    std::string memReport() const {
        double slab = 0.0, live = 0.0;
        if (asHeap_) {
            for (const auto &sl : asHeap_->slabs) slab += double(sl.size);
            live = double(asHeap_->live);
        }
        const double mb = 1024.0 * 1024.0;
        const double pools = double(vertPool_.bytes() + idxPool_.bytes() + scratchPool_.bytes() + rawPool_.bytes());
        char buf[400];
        std::snprintf(buf, sizeof buf,
                      "slabs %.0f (live %.0f)  build pools %.0f (v %.0f i %.0f s %.0f r %.0f)  tri pool %.0f (used %.0f)  "
                      "uncompacted %.0f  chunks %zu near / %zu far",
                      slab / mb, live / mb, pools / mb, double(vertPool_.bytes()) / mb, double(idxPool_.bytes()) / mb,
                      double(scratchPool_.bytes()) / mb, double(rawPool_.bytes()) / mb, double(pool_.capacityUnits() * 2) / mb,
                      double(pool_.usedUnits() * 2) / mb, double(uncompactedBytes()) / mb, size_t(0), size_t(0));
        return buf;
    }
private:

    bool rering(int cx, int cz);

    // -----------------------------------------------------------------------
    // THE FAR RING'S RERING -- the same disc walk, over an annulus.
    //
    // Wanted: every chunk with (R - kFarMargin)^2 < d2 <= F^2. The inner edge
    // sits INSIDE the near disc so that a chunk the near ring is about to drop
    // already has its far form; it is drawn only while the near chunk is
    // absent, so the overlap costs memory for a two-chunk band and nothing on
    // screen. See rebuildTlas.
    //
    // THE SAME RULE AS THE NEAR RING ABOUT `farRequested_`: it is not cleared on
    // a jump, because clearing does not cancel a job already queued. A result
    // for a chunk nobody wants any more is dropped at adopt.
    // -----------------------------------------------------------------------
    std::vector<std::pair<int, int>> farAsk_;
    // TWO BANDS, THE DISTANT HORIZONS RULE: the cell doubles where a pixel
    // does. Past 22 chunks (563 m) an internal pixel -- 995 rows at DLSS
    // performance over 90 degrees -- is over a metre across, so 0.8 m cells are
    // still under one, at a quarter of the triangles of the 0.4 m band.
    static constexpr int kFarBand2 = 22;
    // Pinecones are listed in the TLAS only this many chunks out -- see the
    // note in rebuildTlas.
    static constexpr int kConeChunks = 6;
    int farStepFor(int d2) const {
        return (d2 > kFarBand2 * kFarBand2 && farStep < 16) ? farStep * 2 : farStep;
    }
    bool reringFar(int cx, int cz);


    // -----------------------------------------------------------------------
    // THE HORIZON (2026-10-01) -- land past the far ring, kilometres of it.
    //
    // (user, at Kualoa: "I want to see mountains and cliffs".) Two levels of
    // world-fixed tile: 819.2 m TILES (8192 voxels) meshed whole at 12.8 m
    // cells within 3.5 km and 25.6 m past it, and, within kHorizonSplitM of the
    // camera, each tile SPLIT into sixteen 204.8 m SUBTILES at 6.4 m. A subtile
    // that lies wholly inside the far ring is not drawn (the ring is the ground
    // there); one that reaches past it is, and where it overlaps the ring it is
    // buried -- meshHorizonTile puts it under the true ground. Subtiles keep the
    // overlap within ~290 m of the ring's edge, never near the player's water.
    //
    // Tiles are meshed once on two threads of their own and kept while in
    // range; walking only changes which are DRAWN. A tile that is waiting for
    // its replacement (whole -> split, or the other way) keeps drawing.
    // -----------------------------------------------------------------------
    static constexpr int kHorizonTileVox = 8192, kHorizonSubVox = 2048;
    static constexpr float kHorizonSplitM = 1600.0f, kHorizonMidM = 3500.0f;
    static long long horizonKey(int level, int tx, int tz) {
        return ((long long)level << 56) ^ ((long long)(uint32_t(tx) & 0xFFFFFFu) << 28) ^ (long long)(uint32_t(tz) & 0xFFFFFFFu);
    }
    size_t horizonTris() const { return 0; }
    size_t horizonTiles() const { return 0; }


    // `rebuilding`: the TLAS is being rebuilt this frame anyway. A horizon tile
    // is adopted ONLY then (or every eighth frame, so a still camera fills),
    // three at a time -- measured 2026-10-01 at Tahoe, adopting one a frame on
    // its own rebuild took the walk from 474 TLAS rebuilds to 1,280 and cost
    // 2.3 ms a frame; the GPU never noticed the horizon at all.
    bool updateHorizon(int cx, int cz, bool rebuilding);

    // THE LINGERERS, re-asked every frame -- rering runs only on a chunk
    // crossing, and the far form they wait for lands between crossings.
    bool settleLingering();



    // The colour table a model's ids mean -- 0 for the shared one. See the
    // note in spawnDebris.
public:
    // ...AND THE STREAMED WOOD'S (user 2026-10-17: "when I knocked down a red mushroom it turned purple"): a streamed
    // tree, bush or mushroom has no modelKind -- its table is its kind's model's (streamTreeMatBase). Without it a cap cut
    // free fell as a body on table 0 and read its private ids in the WOOD's table: purple.
    uint32_t matBaseOf(const Solid &s) const {
        if (s.modelKind >= 0) return templateFor(s.modelKind, s.modelIndex).matBase;
        return s.ownerChunk == kStreamTreeOwner ? streamTreeMatBase(s) : 0u;
    }
private:
    const ModelTemplate &templateFor(int kind, int index) const {
        const std::vector<ModelTemplate> &v =
            (kind == 0)   ? pines_
            : (kind == 1) ? rocks_
            : (kind == 2) ? flowers_
            : (kind == 3) ? mushrooms_
            : (kind == 7) ? cacti_
            : (kind == 8) ? shrubs_
            : (kind == 9) ? chaparral_
            : (kind == kStructureKind) ? structures_
            : (kind == 5) ? hives_
            : (kind == 6) ? fruit_
                          : pinecones_;
        return v[size_t(index) % v.size()];
    }

    RtInstanceDesc makeInstance(const Placement &p, V6Instance *info, Solid *solidOut);

    // -----------------------------------------------------------------------
    // RE-MEASURE A BROKEN INSTANCE'S COLLIDER, so what you can walk into
    // matches what you can see.
    //
    // measureCollider and columnTops both work off nothing but VoxAsset::at and
    // the three dimensions, and a damaged volume has exactly that shape -- so
    // they are REUSED over a view of it rather than reimplemented. A second
    // copy of this measurement would be free to disagree with the one every
    // undamaged rock in the world is using.
    // -----------------------------------------------------------------------
    void refitSolid(Chunk &c, const Solid &so, const ModelTemplate &t, Damaged &d);

    // Nothing left to walk into.
    void dropSolid(Chunk &c, const Solid &so) {
        for (Solid &sl : c.solids)
            if (sl.decorSlot == so.decorSlot) {
                sl.hx = 0.0f;
                sl.hz = 0.0f;
                sl.col = nullptr;
                sl.vol = nullptr;
            }
    }

    // A few percent of per-tree hue. Nine models over thousands of trees would
    // otherwise show their repeat.
    float3 tintFor(uint32_t cell) const {
        const float t = hashUnit(seed + 19u, cell);
        const float v = 0.90f + 0.20f * hashUnit(seed + 20u, cell);
        return float3(lerpf(0.94f, 1.06f, t) * v, 1.0f * v, lerpf(1.05f, 0.92f, t) * v);
    }

    // -----------------------------------------------------------------------
    // PLACE AN INSTANCE -- AND DERIVE ITS MOTION VECTOR FROM HAVING DONE SO.
    //
    // THIS EXISTS BECAUSE THE OTHER WAY ROUND DOES NOT WORK. Every moving thing
    // in this scene used to hand its own motion in: the flock passed p - prev,
    // and the shafts and the dropped tools passed nothing at all, because
    // nobody remembered they had to. That is not a bug those two subsystems
    // had, it is a bug the API had -- a parameter you can leave out is a
    // parameter that will be left out, and what you get for leaving it out is
    // an object reprojected as though it were nailed to the world. An arrow at
    // forty-eight metres a second was, and it smeared the length of the shot.
    //
    // So it is not asked for any more. The instance's transform IS where it is,
    // this array still holds where it WAS -- nothing has overwritten it yet --
    // and the difference of those two is the motion vector, every time, for
    // everything that comes through here. There is no longer a way to place a
    // moving object and forget to say that it moved.
    //
    // THE CENTRE, NOT THE CORNER. A voxel mesh runs from its own corner, so the
    // translation handed in is the object's centre less its half-box carried
    // through the turn -- and differencing THAT would fold the turn into the
    // vector: a butterfly banking on the spot would be reported as having
    // travelled. Carrying the half-box back through the same matrix recovers
    // the centre, which is the point the object actually turns about. The
    // half-box is in the MODEL'S OWN units, because the matrix is what converts
    // them -- voxels for a held-item mesh, metres for a flyer's. Each caller
    // has already computed exactly this to place the thing at all.
    //
    // WHAT IT STILL DOES NOT COVER, and neither did the hand-written version:
    // the turn itself. A point off the centre moves by (M - Mprev) * its offset
    // as well, which no single translation can express -- see the measurements
    // in render/arrows.h and render/butterflies.h for why that term is small
    // against the travel in every case this scene has. Nor does it cover a
    // model whose GEOMETRY changed under a fixed transform; that is the flap,
    // and it has its own vector -- see V6Instance::flap.
    //
    // A SLOT THAT WAS HIDDEN LAST FRAME GETS NOTHING, and that is the right
    // answer rather than a guard: an arrow slot recycled for a new shot, or a
    // butterfly that has just materialised, was not on screen last frame at
    // all. It has no history to describe, and telling Ray Reconstruction it
    // flew in from wherever the last tenant died would be worse than telling it
    // nothing.
    // -----------------------------------------------------------------------
    // -- WHAT THE MOTION VECTOR IS MEASURED FROM, AND WHY IT IS A PARAMETER -
    //
    // prevOffset is "how far did this instance travel since the last frame",
    // and the point it is measured at is the centre of the model's BOUNDING
    // BOX. That is right for anything whose box is a property of the object --
    // which is everything that keeps one mesh.
    //
    // IT IS WRONG FOR ANYTHING ANIMATED BY SWAPPING MESHES, and the songbirds
    // are the worst case in the engine. Their eleven frames are a quarter turn,
    // so the FOOTPRINT turns with them -- measured on all three species, frame
    // 00 is 3 x 7 x 6 voxels and frame 05 is 6 x 7 x 3. publish() compensates
    // the translation so the BODY stays centred on its perch, and then this
    // adds half of a box that just changed size back on: the box centre moves
    // up to 0.15 m in x and 0.15 m in z at every pose step, fifteen times a
    // second, about a bird that is sitting perfectly still.
    //
    // A tenth of a metre of motion vector on a bird twenty metres away is
    // several pixels of it, pointing at the sky behind it. DLSS then resolves
    // the bird against whatever is there, and the report is exactly what that
    // looks like: "the perched song birds are flickering ... when I put DLSS on
    // with no upscale the flickering goes away" -- at DLAA every output pixel
    // has a sample of its own this frame and the bad history is outvoted; at
    // Balanced it is 58% of them and the history is most of the answer.
    //
    // So a caller that knows a point FIXED TO THE ANIMAL passes it: the perch
    // for a bird, the body centre for a fish. The pose may then change shape
    // however it likes and the instance still reports the motion the animal
    // actually had. The turn inside the art is described separately, by the
    // spin channel -- see setFlyerInstance and V6Instance::flapPad.
    void place(size_t idx, const float *m, float tx, float ty, float tz, uint32_t mask, bool show,
               float hx, float hy, float hz, bool track = true, const float *anchor = nullptr) {
        RtInstanceDesc &inst = instanceDescs_[idx];
        writeTransform(inst, m, tx, ty, tz);
        inst.instanceMask = show ? mask : 0;
        inst.instanceID = uint32_t(idx);

        const float3 at = anchor ? float3(anchor[0], anchor[1], anchor[2])
                                 : float3(tx + m[0] * hx + m[1] * hy + m[2] * hz,
                                          ty + m[3] * hx + m[4] * hy + m[5] * hz,
                                          tz + m[6] * hx + m[7] * hy + m[8] * hz);
        const bool had = track && show && idx < wasShown_.size() && wasShown_[idx] != 0;
        instanceInfos_[idx].prevOffset = had ? (at - wasAt_[idx]) : float3(0.0f, 0.0f, 0.0f);
        if (idx < wasShown_.size()) {
            wasAt_[idx] = at;
            wasShown_[idx] = (track && show) ? uint8_t(1) : uint8_t(0);
        }
    }

    // -----------------------------------------------------------------------
    // HOW FAR A 3x3 TURNED BETWEEN TWO PUBLISHES, as axis * angle.
    //
    // The rotation that takes a vector of the body NOW back to where it pointed
    // THEN -- Rd = Mwas * Mnow^-1 -- which is the convention the loose-body
    // branch of Trace.cs.slang rotates by. Both are row-major, as
    // setFlyerInstance takes them.
    //
    // THE FADE IS DIVIDED OUT. A flyer's 3x3 is a turn times the uniform scale
    // it fades in through, so each is normalised by the cube root of its own
    // determinant first; Mnow^-1 is then its transpose. A mirrored model keeps
    // its sign on both sides and the product is still a rotation -- a product
    // that is NOT one (a mirror that came or went) answers zero rather than a
    // turn that means nothing.
    //
    // ZERO PAST ~170 DEGREES, deliberately. Near a half turn the axis is
    // ill-conditioned, and a body that flipped round in one frame has no
    // history worth fetching whichever way it is described.
    // -----------------------------------------------------------------------
    static float3 flyerTurn(const float *was, const float *now);

    // `r` turned by axis * angle `rv` -- Rodrigues, exactly as the shader does
    // it, so the host's re-basing of prevOffset and the tracer agree.
    static float3 rotateBy(float3 rv, float3 r) {
        const float th = std::sqrt(rv.x * rv.x + rv.y * rv.y + rv.z * rv.z);
        if (th <= 0.0f) return r;
        const float kx = rv.x / th, ky = rv.y / th, kz = rv.z / th;
        const float c = std::cos(th), s = std::sin(th);
        const float kr = kx * r.x + ky * r.y + kz * r.z;
        const float cx = ky * r.z - kz * r.y, cy = kz * r.x - kx * r.z, cz = kx * r.y - ky * r.x;
        return float3(r.x * c + cx * s + kx * kr * (1.0f - c),
                      r.y * c + cy * s + ky * kr * (1.0f - c),
                      r.z * c + cz * s + kz * kr * (1.0f - c));
    }

    static void writeTransform(RtInstanceDesc &inst, const float *m, float tx, float ty, float tz) {
        inst.transform[0][0] = m[0]; inst.transform[0][1] = m[1]; inst.transform[0][2] = m[2];
        inst.transform[0][3] = tx;
        inst.transform[1][0] = m[3]; inst.transform[1][1] = m[4]; inst.transform[1][2] = m[5];
        inst.transform[1][3] = ty;
        inst.transform[2][0] = m[6]; inst.transform[2][1] = m[7]; inst.transform[2][2] = m[8];
        inst.transform[2][3] = tz;
    }

    static float halfOf(int voxels) { return float(voxels) * VOXEL_M * 0.5f; }

    // ------------------------------------------------------------------ TLAS
    // -- ASKED FOR MANY TIMES, BUILT ONCE A FRAME ----------------------------
    //
    // (user 2026-09-30: "the hitching is currently really bad".) Measured on a
    // 25 m/s walk: 1391 rebuilds in 1770 frames at 3.6 ms each -- 2.6 of it
    // assembling 57,831 instances -- and up to three on one frame (9.4 ms of
    // tlas in a 40 ms frame): every adopt, every remesh, every fell asked for
    // its own. Now a call only asks; the rebuild happens once, when the TLAS
    // is next needed -- refitTlas, or anything that reads tlasRef -- so a frame
    // pays for one however many things changed in it.
    // (WHO ASKED -- V2_TLAS_WHY=1 counts the rebuilds by it, every 10 s: the 2026-11-01 profile found one in 8 frames standing
    //  still. The asker's own function by default -- MSVC's __builtin_FUNCTION)
    void rebuildTlas(const char *why = __builtin_FUNCTION()) {
        if (!tlasWanted_) tlasWhy_ = why;
        tlasWanted_ = true;
    }
    bool inFrameStream_ = false;   // World::update with a frame on screen (not the load, not a hop)
    std::chrono::steady_clock::time_point tlasSwayT0_{};   // V2_TLAS_PROF -- see rebuildTlasNow
    double tlasSwayMs_ = 0.0;
    double tlasBandLast_ = 0.0, tlasPlanLast_ = 0.0, tlasCopyLast_ = 0.0, tlasNearLast_ = 0.0, tlasFarLast_ = 0.0;   // V2_TLAS_PROF
    double tlasFarMcyLast_ = 0.0;   // ...the far loop's own thread cycles, millions
    void flushTlas() {
        if (tlasWanted_) rebuildTlasNow();
    }
    void rebuildTlasNow();

    void ensureBuffer(ref<Buffer> &b, size_t bytes, ResourceBindFlags flags, const char *name) {
        bytes = std::max<size_t>(bytes, 256);
        if (b && b->getSize() >= bytes) return;
        // GROWN BY HALF AGAIN AGAIN, not to the byte: the instance list and the
        // TLAS scratch grow a chunk at a time as the ring fills, and a buffer
        // exactly the size asked for was re-created on nearly every rebuild --
        // a committed resource, 10-30 ms under ~7 GB of VRAM (measured as the
        // "publish + refit" spikes once the rebuild moved there).
        if (b) bytes += bytes / 2;
        b = device_->createBuffer(bytes, flags, Falcor::MemoryType::DeviceLocal);
        b->setName(name);
    }
};

}  // namespace v2

// (2026-10-30 12:40: a full recompile forced -- a first-frame crash after lock-failed links, see stale-objects-after-lock-failures)
