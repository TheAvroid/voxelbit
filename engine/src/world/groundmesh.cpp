// ---------------------------------------------------------------------------
// groundmesh.cpp -- see groundmesh.h.
// ---------------------------------------------------------------------------
#include "world/groundmesh.h"
#include "world/world.h"
#include "platform/gpumark.h"   // (a name on each structure build for the crash report)

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace v2 {

using Falcor::RtAccelerationStructure;
using Falcor::RtAccelerationStructureBuildFlags;
using Falcor::RtAccelerationStructureBuildInputs;
using Falcor::RtAccelerationStructureKind;
using Falcor::RtGeometryDesc;
using Falcor::RtGeometryFlags;
using Falcor::RtGeometryType;

namespace {
constexpr uint64_t kVertBytes = uint64_t(GroundMesh::kVerts) * GroundMesh::kVerts * 3 * sizeof(float);
constexpr uint32_t kIndexCount = uint32_t(GroundMesh::kCells) * GroundMesh::kCells * 6;
uint64_t align256(uint64_t v) { return (v + 255ull) & ~255ull; }

RtAccelerationStructureBuildInputs tileInputs(RtGeometryDesc *geom, uint64_t vertAddr, uint64_t indexAddr) {
    *geom = RtGeometryDesc{};
    geom->type = RtGeometryType::Triangles;
    geom->flags = RtGeometryFlags::Opaque;
    geom->content.triangles.transform3x4 = 0;
    geom->content.triangles.vertexFormat = Falcor::ResourceFormat::RGB32Float;
    geom->content.triangles.indexFormat = Falcor::ResourceFormat::R32Uint;
    geom->content.triangles.vertexCount = uint32_t(GroundMesh::kVerts * GroundMesh::kVerts);
    geom->content.triangles.indexCount = kIndexCount;
    geom->content.triangles.vertexData = vertAddr;
    geom->content.triangles.indexData = indexAddr;
    geom->content.triangles.vertexStride = 3 * sizeof(float);
    RtAccelerationStructureBuildInputs in = {};
    in.kind = RtAccelerationStructureKind::BottomLevel;
    in.flags = RtAccelerationStructureBuildFlags::PreferFastTrace;
    in.descCount = 1;
    in.geometryDescs = geom;
    return in;
}
}  // namespace

bool GroundMesh::init(const Falcor::ref<Falcor::Device> &device, Falcor::RenderContext *ctx, DemTiles *tiles) {
    device_ = device;
    tiles_ = tiles;
    // THE SHARED TOPOLOGY: cell (i, j) is triangles 2c and 2c+1, c = j * kCells + i
    {
        std::vector<uint32_t> idx;
        idx.reserve(kIndexCount);
        for (int j = 0; j < kCells; ++j)
            for (int i = 0; i < kCells; ++i) {
                const uint32_t v00 = uint32_t(j * kVerts + i), v10 = v00 + 1, v01 = v00 + uint32_t(kVerts), v11 = v01 + 1;
                idx.insert(idx.end(), {v00, v01, v10, v10, v01, v11});
            }
        index_ = device_->createBuffer(idx.size() * sizeof(uint32_t), Falcor::ResourceBindFlags::ShaderResource,
                                       Falcor::MemoryType::DeviceLocal, idx.data());
        index_->setName("v2::groundIndex");
    }
    verts = device_->createBuffer(kVertBytes * kSlots, Falcor::ResourceBindFlags::ShaderResource,
                                  Falcor::MemoryType::DeviceLocal);
    verts->setName("v2::groundVerts");
    // ONE SIZE FITS EVERY TILE: same topology, so the same prebuild answer
    RtGeometryDesc geom;
    const RtAccelerationStructureBuildInputs in = tileInputs(&geom, verts->getGpuAddress(), index_->getGpuAddress());
    const auto pre = RtAccelerationStructure::getPrebuildInfo(device_.get(), in);
    blasStride_ = align256(pre.resultDataMaxSize);
    scratchStride_ = align256(pre.scratchDataSize);
    blasBuf_ = device_->createBuffer(blasStride_ * kSlots, Falcor::ResourceBindFlags::AccelerationStructure,
                                     Falcor::MemoryType::DeviceLocal);
    blasBuf_->setName("v2::groundBlas");
    scratch_ = device_->createBuffer(scratchStride_ * kBuildsPerFrame, Falcor::ResourceBindFlags::UnorderedAccess,
                                     Falcor::MemoryType::DeviceLocal);
    scratch_->setName("v2::groundScratch");
    stage_ = device_->createBuffer(kVertBytes * kBuildsPerFrame * kStageFrames, Falcor::ResourceBindFlags::None,
                                   Falcor::MemoryType::Upload);
    if (!index_ || !verts || !blasBuf_ || !scratch_ || !stage_) return false;
    stage_->setName("v2::groundStaging");
    stagePtr_ = static_cast<uint8_t *>(stage_->map());
    slots_.resize(kSlots);
    for (int s = 0; s < kSlots; ++s) {
        RtAccelerationStructure::Desc d;
        d.setKind(RtAccelerationStructureKind::BottomLevel);
        d.setBuffer(blasBuf_, uint64_t(s) * blasStride_, blasStride_);
        slots_[size_t(s)].as = RtAccelerationStructure::create(device_, d);
        free_.push_back(kSlots - 1 - s);
    }
    blasBytes = blasStride_ * kSlots;
    (void)ctx;
    worker_ = std::thread([this] { workerLoop(); });
    std::printf("  groundmesh %d slots of %d^2 cells (rings of %.0f/%.0f/%.0f/%.0f m cells, %d tiles a side): "
                "%.0f MB of structures, %.0f MB of vertices\n",
                kSlots, kCells, double(cellM(0)), double(cellM(1)), double(cellM(2)), double(cellM(3)), kSide,
                double(blasBytes) / 1048576.0, double(kVertBytes * kSlots) / 1048576.0);
    ok = true;
    return true;
}

GroundMesh::~GroundMesh() {
    {
        std::lock_guard<std::mutex> l(mu_);
        quit_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

// THE HEIGHTS, ON THE WORKER: a vertex is the lowest ground round it, kUnderM
// under -- read at the ring's own coarseness from the 1 m DEM's levels (the
// finer rings from the 1 m samples, the coarse ones from 4 / 16 m levels with
// a wider margin, those levels being averages).
void GroundMesh::gather(Job &j) {
    const int r = j.key.r;
    const double cell = cellM(r), tile = tileM(r);
    const double x0 = double(j.key.ti) * tile, z0 = double(j.key.tj) * tile;
    // which DEM level, the step of the min search and how far round a vertex it looks
    const int d = r <= 1 ? 0 : (r == 2 ? 2 : 4);
    const double step = double(1 << d);
    const int reach = int(std::lround(cell / step));   // samples each side
    const float extra = r <= 1 ? 0.0f : (r == 2 ? 1.0f : 3.0f);
    const double m = cell + step;
    DemTiles::View v = tiles_->view(d, x0 - m, z0 - m, x0 + tile + m, z0 + tile + m);
    // (a drained lake's depth over this view -- see drainedDepth)
    std::function<float(double, double)> lakeDepth;
    if (dropLakes && drainedDepth) lakeDepth = drainedDepth(v, x0 - m, z0 - m, x0 + tile + m, z0 + tile + m);
    j.xyz.resize(size_t(kVerts) * kVerts * 3);
    for (int b = 0; b < kVerts; ++b)
        for (int a = 0; a < kVerts; ++a) {
            const double wx = x0 + a * cell, wz = z0 + b * cell;
            float lo = 1e30f;
            for (int q = -reach; q <= reach; ++q)
                for (int p = -reach; p <= reach; ++p)
                    lo = std::min(lo, v.heightM(wx + p * step, wz + q * step));
            // ...AND WHAT WAS DUG round it, on the fine rings (a pit must not get a lid)
            if (r <= 1 && editLow) lo = std::min(lo, editLow(wx - cell, wz - cell, wx + cell, wz + cell));
            // ...AND THE EASED SAND BY THE WATER (water.bat -- see ClipGround::shoreLowM): no lid over it
            if (shoreLow) lo = std::min(lo, shoreLow(wx - cell, wz - cell, wx + cell, wz + cell));
            // ...AND A DRAINED LAKE'S, under its bed (see dropLakes): as deep as the columns dig it
            // (drainedDepth), the deepest of the vertex's neighbourhood; 600 m only with no such function
            if (dropLakes && lakeDepth) {
                float deep = 0.0f;
                for (int q = -reach; q <= reach; ++q)
                    for (int p = -reach; p <= reach; ++p) {
                        const double sx = wx + p * step, sz = wz + q * step;
                        if ((v.cover(sx, sz) >> 4) == 5) deep = std::max(deep, lakeDepth(sx, sz));
                    }
                lo -= deep;
            } else if (dropLakes && (v.cover(wx, wz) >> 4) == 5) {
                lo -= kLakeDropM;
            }
            float *o = &j.xyz[(size_t(b) * kVerts + size_t(a)) * 3];
            o[0] = float(a * cell);
            o[1] = lo - kUnderM - extra;
            o[2] = float(b * cell);
        }
}

void GroundMesh::workerLoop() {
    for (;;) {
        Job j;
        {
            std::unique_lock<std::mutex> l(mu_);
            cv_.wait(l, [this] { return quit_ || !todo_.empty(); });
            if (quit_) return;
            j = std::move(todo_.front());
            todo_.pop_front();
        }
        gather(j);
        std::lock_guard<std::mutex> l(mu_);
        done_.push_back(std::move(j));
    }
}

void GroundMesh::invalidate(double x0, double z0, double x1, double z1) {
    if (ok) redoRects_.push_back({x0, z0, x1, z1});
}

void GroundMesh::regatherAll() {
    if (!ok) return;
    redoAll_.clear();
    for (const auto &kv : live_) redoAll_.push_back(kv.first);
}

void GroundMesh::update(Falcor::RenderContext *ctx, const Vec3 &eye, double originX, double originZ, World &world) {
    if (!ok) return;
    ++frame_;
    // -- DUG: the live fine tiles over each rectangle gathered again into a new slot --
    if (!redoRects_.empty()) {
        std::lock_guard<std::mutex> l(mu_);
        for (const auto &rc : redoRects_)
            for (int r = 0; r <= 1; ++r) {
                const double T = tileM(r);
                for (int64_t tj = int64_t(std::floor((rc[1] - cellM(r)) / T)); tj <= int64_t(std::floor((rc[3] + cellM(r)) / T)); ++tj)
                    for (int64_t ti = int64_t(std::floor((rc[0] - cellM(r)) / T)); ti <= int64_t(std::floor((rc[2] + cellM(r)) / T)); ++ti) {
                        const Key key{r, ti, tj};
                        const auto it = live_.find(key);
                        if (it == live_.end() || !slots_[size_t(it->second)].live || redo_.count(key) || free_.empty()) continue;
                        const int s = free_.back();
                        free_.pop_back();
                        slots_[size_t(s)].key = key;
                        slots_[size_t(s)].busy = true;
                        redo_[key] = s;
                        Job j;
                        j.slot = s;
                        j.key = key;
                        todo_.push_front(std::move(j));   // ahead of the streaming: the player is looking at it
                    }
            }
        redoRects_.clear();
        cv_.notify_one();
    }
    // -- ...AND regatherAll's, as many as the pool has slots for (the rest next frame; a tile
    //    whose own gather is still out waits for it, which may have read the old setting) --
    if (!redoAll_.empty()) {
        std::lock_guard<std::mutex> l(mu_);
        std::vector<Key> later;
        while (!redoAll_.empty() && !free_.empty() && todo_.size() < 32) {
            const Key key = redoAll_.back();
            redoAll_.pop_back();
            const auto it = live_.find(key);
            if (it == live_.end()) continue;   // gone from the rings: whatever comes back is gathered new
            if (!slots_[size_t(it->second)].live || redo_.count(key)) { later.push_back(key); continue; }
            const int s = free_.back();
            free_.pop_back();
            slots_[size_t(s)].key = key;
            slots_[size_t(s)].busy = true;
            redo_[key] = s;
            Job j;
            j.slot = s;
            j.key = key;
            todo_.push_back(std::move(j));
        }
        redoAll_.insert(redoAll_.end(), later.begin(), later.end());
        cv_.notify_one();
    }
    const double ex = double(eye.x) + originX, ez = double(eye.z) + originZ;
    // -- WHAT IS WANTED: per ring, kSide x kSide tiles round the eye's tile,
    //    less those wholly inside the ring within (it covers them, finer) ------
    std::vector<std::pair<double, Key>> want;   // (distance, tile), nearest asked first
    for (int r = 0; r < kRings; ++r) {
        const double T = tileM(r);
        const int64_t ci = int64_t(std::floor(ex / T)), cj = int64_t(std::floor(ez / T));
        const int h = kSide / 2;
        // the ring within's square, world metres
        double ia0 = 0, ia1 = 0, ib0 = 0, ib1 = 0;
        if (r > 0) {
            const double Ti = tileM(r - 1);
            const int64_t ii = int64_t(std::floor(ex / Ti)), ij = int64_t(std::floor(ez / Ti));
            ia0 = double(ii - h) * Ti, ia1 = double(ii + h + 1) * Ti;
            ib0 = double(ij - h) * Ti, ib1 = double(ij + h + 1) * Ti;
        }
        for (int b = -h; b <= h; ++b)
            for (int a = -h; a <= h; ++a) {
                const int64_t ti = ci + a, tj = cj + b;
                const double x0 = double(ti) * T, z0 = double(tj) * T;
                // ...ONLY ONCE THE FINER RING HAS IT (user 2026-10-12, a video: "the terrain is failing to load when
                // flying fast above it"): the ring within moves with the eye, and its new tiles take a few frames to
                // gather and build -- dropping this tile the moment it was "covered" left a hole there, and a far
                // camera ray (camSoft) through it met the backs of the tiles beyond: a dark slab ahead of the flight.
                // It stays until every finer tile inside it is built; where both are, the finer lies above it.
                if (r > 0 && x0 >= ia0 && x0 + T <= ia1 && z0 >= ib0 && z0 + T <= ib1) {
                    const double Ti = tileM(r - 1);
                    const int n = int(std::lround(T / Ti));
                    const int64_t fi0 = int64_t(std::llround(x0 / Ti)), fj0 = int64_t(std::llround(z0 / Ti));
                    bool covered = true;
                    for (int q = 0; q < n && covered; ++q)
                        for (int p = 0; p < n && covered; ++p) {
                            const auto lt = live_.find(Key{r - 1, fi0 + p, fj0 + q});
                            covered = lt != live_.end() && slots_[size_t(lt->second)].live;
                        }
                    if (covered) continue;
                }
                const double dx = std::max(0.0, std::max(x0 - ex, ex - (x0 + T)));
                const double dz = std::max(0.0, std::max(z0 - ez, ez - (z0 + T)));
                want.push_back({std::sqrt(dx * dx + dz * dz) + double(r) * 1e-3, Key{r, ti, tj}});
            }
    }
    std::unordered_map<Key, bool, KeyHash> wanted;
    wanted.reserve(want.size() * 2);
    for (const auto &w : want) wanted[w.second] = true;
    // -- WHAT IS NOT WANTED ANY MORE: retired (freed once no top level names it) --
    for (auto it = live_.begin(); it != live_.end();) {
        if (wanted.count(it->first)) { ++it; continue; }
        Slot &s = slots_[size_t(it->second)];
        if (s.busy) { ++it; continue; }   // its job is out: retire it when it comes back
        if (s.live) bandDirty_ = true;
        s.live = false;
        s.freeAt = frame_ + kRetireFrames;
        it = live_.erase(it);
    }
    for (int s = 0; s < kSlots; ++s) {
        Slot &sl = slots_[size_t(s)];
        if (!sl.live && !sl.busy && sl.freeAt && frame_ >= sl.freeAt) {
            sl.freeAt = 0;
            free_.push_back(s);
        }
    }
    // -- ASK FOR THE NEW ONES, nearest first ------------------------------------
    std::sort(want.begin(), want.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    {
        std::lock_guard<std::mutex> l(mu_);
        for (const auto &w : want) {
            if (live_.count(w.second)) continue;
            if (free_.empty() || todo_.size() >= 32) break;
            const int s = free_.back();
            free_.pop_back();
            slots_[size_t(s)].key = w.second;
            slots_[size_t(s)].busy = true;
            live_[w.second] = s;
            Job j;
            j.slot = s;
            j.key = w.second;
            todo_.push_back(std::move(j));
        }
        queued = int(todo_.size());
    }
    cv_.notify_one();
    // -- BUILD WHAT CAME BACK: kBuildsPerFrame at most ----------------------------
    int built = 0;
    for (; built < kBuildsPerFrame; ++built) {
        Job j;
        {
            std::lock_guard<std::mutex> l(mu_);
            if (done_.empty()) break;
            j = std::move(done_.front());
            done_.pop_front();
        }
        const auto t0 = std::chrono::steady_clock::now();
        Slot &s = slots_[size_t(j.slot)];
        s.busy = false;
        auto it = live_.find(j.key);
        const auto rd = redo_.find(j.key);
        const bool isRedo = rd != redo_.end() && rd->second == j.slot;
        if (isRedo) redo_.erase(rd);
        if (it == live_.end() || (it->second != j.slot && !isRedo)) {   // not wanted any more: back to the pool
            s.freeAt = frame_ + kRetireFrames;
            --built;
            continue;
        }
        if (isRedo) {   // the re-gather replaces the tile: the old slot retires once the band has moved on
            Slot &old = slots_[size_t(it->second)];
            old.live = false;
            old.freeAt = frame_ + kRetireFrames;
            it->second = j.slot;
        }
        const uint64_t so = (uint64_t(frame_ % kStageFrames) * kBuildsPerFrame + uint64_t(built)) * kVertBytes;
        std::memcpy(stagePtr_ + so, j.xyz.data(), kVertBytes);
        ctx->copyBufferRegion(verts.get(), uint64_t(j.slot) * kVertBytes, stage_.get(), so, kVertBytes);
        ctx->resourceBarrier(verts.get(), Falcor::Resource::State::NonPixelShader);
        RtGeometryDesc geom;
        const RtAccelerationStructureBuildInputs in =
            tileInputs(&geom, verts->getGpuAddress() + uint64_t(j.slot) * kVertBytes, index_->getGpuAddress());
        RtAccelerationStructure::BuildDesc bd = {};
        bd.inputs = in;
        bd.source = nullptr;
        bd.dest = s.as.get();
        bd.scratchData = scratch_->getGpuAddress() + uint64_t(built) * scratchStride_;
        v2::gpuMark(ctx, L"v2 build: ground mesh BLAS");
        ctx->buildAccelerationStructure(bd, 0, nullptr);
        s.live = true;
        bandDirty_ = true;
        ++builds;
        buildWorstMs = std::max(buildWorstMs, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    if (built > 0) ctx->uavBarrier(blasBuf_.get());   // the structures are written before the top level reads them
    // -- THE BAND: when it changed (at most every few frames while tiles pour in,
    //    so the top level is not rebuilt every frame) or the origin moved ---------
    ++framesSincePublish_;
    const bool moved = originX != placedOX_ || originZ != placedOZ_;
    if (moved || (bandDirty_ && (framesSincePublish_ >= 4 || queued == 0))) publish(world, originX, originZ);
}

void GroundMesh::publish(World &world, double originX, double originZ) {
    std::vector<World::GroundInst> band;
    band.reserve(live_.size());
    tilesLive = 0;
    for (const auto &kv : live_) {
        const Slot &s = slots_[size_t(kv.second)];
        if (!s.live) continue;
        World::GroundInst g;
        g.slot = kv.second;
        g.blas = s.as->getGpuAddress();
        g.x = float(double(kv.first.ti) * tileM(kv.first.r) - originX);
        g.z = float(double(kv.first.tj) * tileM(kv.first.r) - originZ);
        band.push_back(g);
        ++tilesLive;
    }
    world.setGroundBand(band);
    placedOX_ = originX;
    placedOZ_ = originZ;
    bandDirty_ = false;
    framesSincePublish_ = 0;
}

int GroundMesh::holesAround(double x, double z, double radiusM, double stepM, double *nearestM) const {
    int holes = 0;
    double best = 1e30;
    const int n = int(radiusM / stepM);
    for (int b = -n; b <= n; ++b)
        for (int a = -n; a <= n; ++a) {
            const double px = x + a * stepM, pz = z + b * stepM;
            bool covered = false;
            for (int r = 0; r < kRings && !covered; ++r) {
                const double T = tileM(r);
                const auto it = live_.find(Key{r, int64_t(std::floor(px / T)), int64_t(std::floor(pz / T))});
                covered = it != live_.end() && slots_[size_t(it->second)].live;
            }
            if (covered) continue;
            ++holes;
            best = std::min(best, std::sqrt((px - x) * (px - x) + (pz - z) * (pz - z)));
        }
    if (nearestM) *nearestM = best;
    return holes;
}

}  // namespace v2
