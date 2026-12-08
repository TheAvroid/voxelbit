// ---------------------------------------------------------------------------
// world_loose.cpp -- World's loose bodies: what is at a point, under a ray, a bite out of one, a body born of another.
//
// The BODIES only. World is declared in world/world.h, which keeps every
// member, every comment and every default argument -- read that first.
// tools/outline.py moved the long bodies here on 2026-10-04, so an edit to one
// of them recompiles this file instead of the whole engine.
// ---------------------------------------------------------------------------
#include "world/world.h"

namespace v2 {

bool World::debrisAim(int slot, Vec3 *outW, bool butt) const {
    if (slot < 0 || slot >= kDebrisInstances) return false;
    const Debris &d = debris_[slot];
    if (!d.live || d.vox.empty()) return false;
    int yLo = 0, yHi = d.vsy - 1;
    if (butt) {
        int first = -1, last = -1;
        for (int y = 0; y < d.vsy; ++y) {
            bool any = false;
            for (int z = 0; z < d.vsz && !any; ++z)
                for (int x = 0; x < d.vsx; ++x)
                    if (d.vox[size_t(x) + size_t(z) * size_t(d.vsx) +
                              size_t(y) * size_t(d.vsx) * size_t(d.vsz)] != mat::AIR) {
                        any = true;
                        break;
                    }
            if (!any) continue;
            if (first < 0) first = y;
            last = y;
        }
        if (first < 0) return false;
        yLo = first;
        yHi = first + maxi(1, (last - first) / 8);
    }
    double cx = 0.0, cy = 0.0, cz = 0.0;
    long n = 0;
    for (int y = yLo; y <= yHi; ++y)
        for (int z = 0; z < d.vsz; ++z)
            for (int x = 0; x < d.vsx; ++x)
                if (d.vox[size_t(x) + size_t(z) * size_t(d.vsx) +
                          size_t(y) * size_t(d.vsx) * size_t(d.vsz)] != mat::AIR) {
                    cx += x;
                    cy += y;
                    cz += z;
                    ++n;
                }
    if (!n) return false;
    (void)0;
    cx /= double(n);
    cy /= double(n);
    cz /= double(n);
    int bx = -1, by = 0, bz = 0;
    double best = 1e30;
    for (int y = yLo; y <= yHi; ++y)
        for (int z = 0; z < d.vsz; ++z)
            for (int x = 0; x < d.vsx; ++x) {
                if (d.vox[size_t(x) + size_t(z) * size_t(d.vsx) +
                          size_t(y) * size_t(d.vsx) * size_t(d.vsz)] == mat::AIR)
                    continue;
                const double e = (x - cx) * (x - cx) + (y - cy) * (y - cy) +
                                 (z - cz) * (z - cz);
                if (e < best) { best = e; bx = x; by = y; bz = z; }
            }
    if (bx < 0) return false;
    float m[9];
    quatMat3(d.quat, m);
    const float lx = d.originOff.x + (float(bx) + 0.5f) * VOXEL_M;
    const float ly = d.originOff.y + (float(by) + 0.5f) * VOXEL_M;
    const float lz = d.originOff.z + (float(bz) + 0.5f) * VOXEL_M;
    if (outW)
        *outW = Vec3{d.pos.x + m[0] * lx + m[1] * ly + m[2] * lz,
                     d.pos.y + m[3] * lx + m[4] * ly + m[5] * lz,
                     d.pos.z + m[6] * lx + m[7] * ly + m[8] * lz};
    return true;
}

int World::bodyNear(const Vec3 &p, float slackM, double *gen) const {
    int best = -1;
    float bestD2 = 0.0f;
    for (int i = 0; i < kDebrisInstances; ++i) {
        const Debris &d = debris_[i];
        if (!d.live) continue;
        // The piece's own reach, plus the slack: a shaft comes to rest at
        // the last point OUTSIDE what it hit (see Arrows::update), so it is
        // always a little proud of the surface it is standing in.
        const float r = sqrtf(d.halfM[0] * d.halfM[0] + d.halfM[1] * d.halfM[1] +
                              d.halfM[2] * d.halfM[2]) +
                        slackM;
        const float dx = p.x - d.pos.x, dy = p.y - d.pos.y, dz = p.z - d.pos.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 > r * r) continue;
        if (best >= 0 && d2 >= bestD2) continue;
        best = i;
        bestD2 = d2;
    }
    if (best >= 0 && gen) *gen = debris_[best].bornMs;
    return best;
}

bool World::debrisRay(const Vec3 &eye, const Vec3 &dir, float maxT, DebrisHit *out) const {
    if (!out || maxT <= 0.0f) return false;
    bool any = false;
    float best = maxT;
    for (int i = 0; i < kDebrisInstances; ++i) {
        const Debris &d = debris_[i];
        // A PIECE ON ITS WAY TO THE PLAYER IS NOT A TARGET. It is being
        // collected -- it has left the solver and is flying on a curve --
        // and hitting it would be hitting an animation.
        if (!d.live || d.absorbing || d.vox.empty()) continue;
        // -- NOR A TREE THAT HAS ALREADY BECOME ITS PIECES, NOR THE PIECES
        //    BEFORE IT HAS (user 2026-09-29: "I just witnessed a fallen
        //    birch duplicate again") ------------------------------------
        // The parent is held for kShatterHoldFrames after its pieces are
        // shown (see revealShatter) and was still a target: a swing in that
        // window carved it and split it into new bodies that broke AGAIN --
        // --fell-live V2_FELL_LIVE_HITS, a hit 9 ms after the reveal made
        // 32 more pieces beside the tree's 50: the tree twice. The unseen
        // pieces are the same wood, invisible, standing where the tree was
        // at the cut; a swing there carved chunks out of nothing.
        if (d.unseen || (i == shatterRetire_ && d.bornMs == shatterRetireBorn_)) continue;

        float m[9];
        quatMat3(d.quat, m);
        // World into body: the transpose, applied to the ray's origin
        // relative to the body and to its direction.
        const float rx = eye.x - d.pos.x, ry = eye.y - d.pos.y, rz = eye.z - d.pos.z;
        const float ex = m[0] * rx + m[3] * ry + m[6] * rz;
        const float ey = m[1] * rx + m[4] * ry + m[7] * rz;
        const float ez = m[2] * rx + m[5] * ry + m[8] * rz;
        const float dx = m[0] * dir.x + m[3] * dir.y + m[6] * dir.z;
        const float dy = m[1] * dir.x + m[4] * dir.y + m[7] * dir.z;
        const float dz = m[2] * dir.x + m[5] * dir.y + m[8] * dir.z;
        // ...and body into the grid, whose corner is originOff.
        const float o[3] = {(ex - d.originOff.x) / VOXEL_M, (ey - d.originOff.y) / VOXEL_M,
                            (ez - d.originOff.z) / VOXEL_M};
        const float g[3] = {dx / VOXEL_M, dy / VOXEL_M, dz / VOXEL_M};
        const int n[3] = {d.vsx, d.vsy, d.vsz};

        float th = 0.0f;
        int hv[3] = {0, 0, 0};
        // Bounded by what is already the nearest hit, so a body behind one
        // that has already answered costs six divisions and stops.
        if (!rayVoxelGrid(d.vox.data(), n, o, g, best, &th, hv)) continue;
        if (th >= best) continue;
        best = th;
        any = true;
        out->slot = i;
        out->t = th;
        out->point = Vec3{eye.x + dir.x * th, eye.y + dir.y * th, eye.z + dir.z * th};
        out->vox[0] = hv[0];
        out->vox[1] = hv[1];
        out->vox[2] = hv[2];
        out->mat = d.vox[size_t(hv[0]) + size_t(hv[2]) * size_t(d.vsx) +
                         size_t(hv[1]) * size_t(d.vsx) * size_t(d.vsz)];
        out->takes = d.takesAs;
    }
    return any;
}

void World::thudWatchTick(float dt) {
    static const bool kLog = std::getenv("V2_THUD_LOG") != nullptr;
    for (size_t w = 0; w < thudWatch_.size();) {
        ThudWatch &tw = thudWatch_[w];
        tw.t += std::max(dt, 0.0f);
        // WHERE IT IS: its pieces' middle once there are any, else its body's (the grid's middle, turned -- pos is a
        // corner for a streamed tree)
        Vec3 c{0, 0, 0};
        int n = 0;
        for (int s : tw.pieces)
            if (debris_[s].live) c = c + debris_[s].pos, ++n;
        const bool pieces = n > 0;
        if (!pieces && tw.slot >= 0 && tw.slot < kDebrisInstances) {
            {
                const Debris &d = debris_[tw.slot];
                if (!d.live || !d.felled || d.bornMs != tw.born) goto noBody;
                float m[9];
                quatMat3(d.quat, m);
                const float lx = d.originOff.x + 0.5f * float(d.vsx) * VOXEL_M, ly = d.originOff.y + 0.5f * float(d.vsy) * VOXEL_M,
                            lz = d.originOff.z + 0.5f * float(d.vsz) * VOXEL_M;
                c = Vec3{d.pos.x + m[0] * lx + m[1] * ly + m[2] * lz, d.pos.y + m[3] * lx + m[4] * ly + m[5] * lz,
                         d.pos.z + m[6] * lx + m[7] * ly + m[8] * lz};
                n = 1;
            }
        noBody:;
        }
        const bool gone = n == 0 && (!tw.pieces.empty() || tw.t > 1.0f);   // (its pieces all gone, or it never was)
        if (gone || tw.t > kThudGiveUpS) {
            if (kLog) std::printf("  thudlog  %.0f m tree: no thud (%s after %.1f s)%c", double(tw.heightM), gone ? "gone" : "gave up", double(tw.t), 10);
            thudWatch_.erase(thudWatch_.begin() + std::ptrdiff_t(w));
            continue;
        }
        if (n == 0) { ++w; continue; }   // (between the body and its pieces)
        if (pieces) c = Vec3{c.x / float(n), c.y / float(n), c.z / float(n)};
        if (pieces != tw.onPieces) tw.onPieces = pieces, tw.hist.clear();   // (a different middle: start the samples again)
        if (tw.y0 > 1e29f) tw.y0 = c.y;
        const float fallen = tw.y0 - c.y;
        tw.last = c;
        tw.hist.push_back({tw.t, c.y});
        while (tw.hist.size() > 2 && tw.t - tw.hist[1][0] >= kThudSpanS) tw.hist.erase(tw.hist.begin());
        // ITS FALL SPEED over the last kThudSpanS -- not frame to frame: a frame the fixed physics step skipped would
        // read 0 m/s, a stop that never happened
        const float span = tw.t - tw.hist.front()[0];
        if (span < kThudSpanS * 0.9f) { ++w; continue; }
        const float down = (tw.hist.front()[1] - c.y) / span;
        tw.peak = std::max(tw.peak, down);
        if (kLog) std::printf("  thudlog  %.0f m tree %5.0f ms  %s  y %.2f (down %.2f)  falling %+.2f m/s (peak %.2f)%c",
                              double(tw.heightM), double(tw.t) * 1000.0, pieces ? "pieces" : "body  ", double(c.y), double(fallen),
                              double(down), double(tw.peak), 10);
        if (tw.peak >= kThudMinV && down <= kThudDrop * tw.peak &&
            fallen >= std::max(kThudFallMinM, kThudFallFrac * tw.heightM)) {
            FellSound fs;
            fs.at = c, fs.heightM = tw.heightM, fs.born = tw.born, fs.slot = tw.slot, fs.landed = true;
            fellSounds_.push_back(fs);
            if (kLog) std::printf("  thudlog  %.0f m tree (slot %d): THUD at %.0f ms (its middle down %.1f m, fell at %.2f m/s, now %.2f)%c",
                                  double(tw.heightM), tw.slot, double(tw.t) * 1000.0, double(fallen), double(tw.peak), double(down), 10);
            thudWatch_.erase(thudWatch_.begin() + std::ptrdiff_t(w));
            continue;
        }
        ++w;
    }
}

int World::felledCrush(const Vec3 &lo, const Vec3 &hi, float dt, Vec3 *point, float *speed, double *born) {
    if (crushOld_.size() != size_t(kDebrisInstances)) {
        crushOld_.assign(size_t(kDebrisInstances), std::array<float, 8>{});
        crushNew_.assign(size_t(kDebrisInstances), std::array<float, 8>{});
        crushPrevBorn_.assign(size_t(kDebrisInstances), -1.0);
    }
    static constexpr float kCrushSpanS = 1.0f / 30.0f;
    crushClock_ += std::max(dt, 0.0f);
    const Vec3 mid{0.5f * (lo.x + hi.x), 0.5f * (lo.y + hi.y), 0.5f * (lo.z + hi.z)};
    const float boxR = 0.5f * std::sqrt((hi.x - lo.x) * (hi.x - lo.x) + (hi.y - lo.y) * (hi.y - lo.y) + (hi.z - lo.z) * (hi.z - lo.z));
    int best = -1;
    float bestV = -1.0f;
    for (int i = 0; i < kDebrisInstances; ++i) {
        const Debris &d = debris_[i];
        if (!d.live || !d.felled || d.absorbing || d.vox.empty() || d.unseen) {
            crushPrevBorn_[size_t(i)] = -1.0;
            continue;
        }
        const std::array<float, 8> now = {d.pos.x, d.pos.y, d.pos.z, d.quat[0], d.quat[1], d.quat[2], d.quat[3], crushClock_};
        const bool hadPrev = crushPrevBorn_[size_t(i)] == d.bornMs;
        if (!hadPrev) crushOld_[size_t(i)] = crushNew_[size_t(i)] = now;
        else if (crushClock_ - crushNew_[size_t(i)][7] >= kCrushSpanS) crushOld_[size_t(i)] = crushNew_[size_t(i)], crushNew_[size_t(i)] = now;
        const std::array<float, 8> prev = crushOld_[size_t(i)];
        crushPrevBorn_[size_t(i)] = d.bornMs;
        // (the farthest its grid reaches from pos: a body nowhere near the box costs this and nothing else)
        const float ext[3] = {float(d.vsx) * VOXEL_M, float(d.vsy) * VOXEL_M, float(d.vsz) * VOXEL_M};
        const float o3[3] = {d.originOff.x, d.originOff.y, d.originOff.z};
        float r2 = 0.0f;
        for (int c = 0; c < 3; ++c) {
            const float a = std::max(std::fabs(o3[c]), std::fabs(o3[c] + ext[c]));
            r2 += a * a;
        }
        const float dx = mid.x - d.pos.x, dy = mid.y - d.pos.y, dz = mid.z - d.pos.z, rr = std::sqrt(r2) + boxR;
        if (dx * dx + dy * dy + dz * dz > rr * rr) continue;
        float m[9];
        quatMat3(d.quat, m);
        // the box's corners in the body's grid (world into body is the transpose, then off the grid's corner)
        float a[3] = {1e30f, 1e30f, 1e30f}, b[3] = {-1e30f, -1e30f, -1e30f};
        for (int k = 0; k < 8; ++k) {
            const float rx = ((k & 1) ? hi.x : lo.x) - d.pos.x, ry = ((k & 2) ? hi.y : lo.y) - d.pos.y,
                        rz = ((k & 4) ? hi.z : lo.z) - d.pos.z;
            const float l[3] = {(m[0] * rx + m[3] * ry + m[6] * rz - o3[0]) / VOXEL_M,
                                (m[1] * rx + m[4] * ry + m[7] * rz - o3[1]) / VOXEL_M,
                                (m[2] * rx + m[5] * ry + m[8] * rz - o3[2]) / VOXEL_M};
            for (int c = 0; c < 3; ++c) a[c] = std::min(a[c], l[c]), b[c] = std::max(b[c], l[c]);
        }
        const int n[3] = {d.vsx, d.vsy, d.vsz};
        int i0[3], i1[3];
        bool empty = false;
        for (int c = 0; c < 3; ++c) {
            i0[c] = std::max(0, int(floorf(a[c])) - 1);
            i1[c] = std::min(n[c] - 1, int(floorf(b[c])) + 1);
            empty |= i0[c] > i1[c];
        }
        static const bool kCrushLog = std::getenv("V2_CRUSH_LOG") != nullptr;
        if (kCrushLog) {
            int solid = 0;
            for (int y = std::max(0, i0[1]); y <= i1[1]; ++y)
                for (int z = std::max(0, i0[2]); z <= i1[2]; ++z)
                    for (int x = std::max(0, i0[0]); x <= i1[0]; ++x)
                        if (x < d.vsx && y < d.vsy && z < d.vsz && d.vox[size_t(x) + size_t(z) * size_t(d.vsx) + size_t(y) * size_t(d.vsx) * size_t(d.vsz)])
                            ++solid;
            std::printf("    crush body %d: tilt %d phi %.2f, grid %dx%dx%d, box in grid x %.1f..%.1f y %.1f..%.1f z %.1f..%.1f, %s, %d solid in range\n",
                        i, d.tilt, double(d.tiltPhi), d.vsx, d.vsy, d.vsz, double(a[0]), double(b[0]), double(a[1]), double(b[1]),
                        double(a[2]), double(b[2]), empty ? "OUTSIDE its grid" : "inside", solid);
        }
        if (empty) continue;
        const float hv = 0.5f * VOXEL_M;
        const size_t sx = size_t(d.vsx), sxz = size_t(d.vsx) * size_t(d.vsz);
        bool hit = false;
        Vec3 at{0, 0, 0}, loc{0, 0, 0};
        for (int y = i0[1]; y <= i1[1] && !hit; ++y)
            for (int z = i0[2]; z <= i1[2] && !hit; ++z)
                for (int x = i0[0]; x <= i1[0]; ++x) {
                    if (d.vox[size_t(x) + size_t(z) * sx + size_t(y) * sxz] == mat::AIR) continue;
                    const float px = (float(x) + 0.5f) * VOXEL_M + o3[0], py = (float(y) + 0.5f) * VOXEL_M + o3[1],
                                pz = (float(z) + 0.5f) * VOXEL_M + o3[2];
                    const float wx = m[0] * px + m[1] * py + m[2] * pz + d.pos.x;
                    const float wy = m[3] * px + m[4] * py + m[5] * pz + d.pos.y;
                    const float wz = m[6] * px + m[7] * py + m[8] * pz + d.pos.z;
                    if (wx + hv > lo.x && wx - hv < hi.x && wy + hv > lo.y && wy - hv < hi.y && wz + hv > lo.z && wz - hv < hi.z) {
                        hit = true, at = Vec3{wx, wy, wz}, loc = Vec3{px, py, pz};
                        break;
                    }
                }
        if (!hit) continue;
        // HOW FAST THAT WOOD MOVES: where the same point of the body stood last call
        float v = 0.0f;
        if (hadPrev && crushClock_ - prev[7] > 1e-4f) {
            float pm[9];
            quatMat3(&prev[3], pm);
            const float qx = pm[0] * loc.x + pm[1] * loc.y + pm[2] * loc.z + prev[0];
            const float qy = pm[3] * loc.x + pm[4] * loc.y + pm[5] * loc.z + prev[1];
            const float qz = pm[6] * loc.x + pm[7] * loc.y + pm[8] * loc.z + prev[2];
            v = std::sqrt((at.x - qx) * (at.x - qx) + (at.y - qy) * (at.y - qy) + (at.z - qz) * (at.z - qz)) / (crushClock_ - prev[7]);
        }
        if (v > bestV) {
            bestV = v, best = i;
            if (point) *point = at;
            if (speed) *speed = v;
            if (born) *born = d.bornMs;
        }
    }
    return best;
}

bool World::carveDebris(Physics &ph, const DebrisHit &h, int radiusVox, double nowMs,
                     std::vector<uint8_t> *spoil, int *spoilN,
                     Vec3 *spoilAt, float *spoilYaw) {
    if (h.slot < 0 || h.slot >= kDebrisInstances) return false;
    Debris &d = debris_[h.slot];
    if (!d.live || d.absorbing || d.vox.empty()) return false;
    // ...and never a tree already shown as its pieces, nor a piece not yet
    // shown -- see debrisRay. Asked again here because a swing's hit is
    // taken at the wind-up and carved at the impact, and the reveal can
    // land between the two.
    if (d.unseen || (h.slot == shatterRetire_ && d.bornMs == shatterRetireBorn_)) return false;

    const int sn = radiusVox * 2 + 1;
    if (spoil && spoilN) {
        *spoilN = sn;
        spoil->assign(size_t(sn) * size_t(sn) * size_t(sn), mat::AIR);
    }
    const int r2 = radiusVox * radiusVox;
    size_t removed = 0;
    for (int dy = -radiusVox; dy <= radiusVox; ++dy)
        for (int dz = -radiusVox; dz <= radiusVox; ++dz)
            for (int dx = -radiusVox; dx <= radiusVox; ++dx) {
                if (dx * dx + dy * dy + dz * dz > r2) continue;
                const int x = h.vox[0] + dx, y = h.vox[1] + dy, z = h.vox[2] + dz;
                if (x < 0 || y < 0 || z < 0 || x >= d.vsx || y >= d.vsy || z >= d.vsz)
                    continue;
                uint8_t &v = d.vox[size_t(x) + size_t(z) * size_t(d.vsx) +
                                   size_t(y) * size_t(d.vsx) * size_t(d.vsz)];
                if (v == mat::AIR) continue;
                if (spoil && spoilN)
                    (*spoil)[size_t(dx + radiusVox) + size_t(dz + radiusVox) * size_t(sn) +
                             size_t(dy + radiusVox) * size_t(sn) * size_t(sn)] = v;
                v = mat::AIR;
                ++removed;
            }
    if (removed == 0) return false;   // the swing missed the body's own voxels
    // ITS PIECES ARE BEING MADE FROM THE VOXELS THIS JUST CHANGED -- see
    // cancelShatter.
    if (h.slot == shatterParent_ && d.bornMs == shatterParentBorn_) cancelShatter(ph);
    // ...AND WHAT WAS RESTING ON IT MAY HAVE LOST ITS FOOTING.
    thawAt(d.pos, maxf(d.halfM[0], maxf(d.halfM[1], d.halfM[2])));

    // WHERE THE BITE LANDED, in world metres: the struck voxel's centre
    // carried out through the body's own rotation. Not the point the swing
    // reported -- carveModel's note applies here word for word.
    float m[9];
    quatMat3(d.quat, m);
    const float lx = d.originOff.x + (float(h.vox[0]) + 0.5f) * VOXEL_M;
    const float ly = d.originOff.y + (float(h.vox[1]) + 0.5f) * VOXEL_M;
    const float lz = d.originOff.z + (float(h.vox[2]) + 0.5f) * VOXEL_M;
    if (spoilAt)
        *spoilAt = Vec3{d.pos.x + m[0] * lx + m[1] * ly + m[2] * lz,
                        d.pos.y + m[3] * lx + m[4] * ly + m[5] * lz,
                        d.pos.z + m[6] * lx + m[7] * ly + m[8] * lz};
    // THE CHIP KEEPS THE BODY'S YAW AND NOT ITS TILT, which is the one
    // place this is less exact than a carve on a standing model. A spoil
    // cube is spawned as a yaw-only placement (spawnPiece), a log lying on
    // the ground is a quarter turn out of that, and the difference is the
    // orientation of a three-voxel blob that is tumbling before the frame
    // is over. Carrying the tilt would mean a quaternion through
    // spawnDebris and addChunkBody to describe a pebble.
    if (spoilYaw) *spoilYaw = std::atan2(-m[6], m[0]);

    return breakDebris(ph, h.slot, nowMs, h.vox, radiusVox);
}

bool World::breakDebris(Physics &ph, int slot, double nowMs, const int cutVox[3], int cutR) {
    if (slot < 0 || slot >= kDebrisInstances) return false;
    Debris &d = debris_[slot];
    if (!d.live || d.vox.empty()) return false;
    const int nx = d.vsx, ny = d.vsy, nz = d.vsz;
    auto ix = [&](int x, int y, int z) {
        return size_t(x) + size_t(z) * size_t(nx) + size_t(y) * size_t(nx) * size_t(nz);
    };

    // ---- the six-connected pieces --------------------------------------
    struct Piece {
        int count = 0;
        int lo[3] = {0, 0, 0};
        int hi[3] = {0, 0, 0};
        bool cut = false;   // does the bite touch this piece
    };
    // A voxel the bite could have been in contact with. The bite is a
    // sphere of cutR around cutVox, so anything it separated has a voxel
    // within one of that rim; two is the same answer with a margin.
    const int reach2 = (cutR + 2) * (cutR + 2);
    auto atCut = [&](int x, int y, int z) {
        const int dx = x - cutVox[0], dy = y - cutVox[1], dz = z - cutVox[2];
        return dx * dx + dy * dy + dz * dz <= reach2;
    };
    std::vector<Piece> pieces;
    // ONE LABEL PER VOXEL, and it is worth the megabyte: two pieces can
    // share a bounding box -- a branch lying across a log does -- so
    // copying a piece out by its box would put each of them inside both.
    std::vector<int32_t> lab(d.vox.size(), -1);
    std::vector<int> st;
    static const int off[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                  {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
    for (int y = 0; y < ny; ++y)
        for (int z = 0; z < nz; ++z)
            for (int x = 0; x < nx; ++x) {
                const size_t i0 = ix(x, y, z);
                if (d.vox[i0] == mat::AIR || lab[i0] >= 0) continue;
                const int32_t id = int32_t(pieces.size());
                Piece p;
                p.lo[0] = p.hi[0] = x;
                p.lo[1] = p.hi[1] = y;
                p.lo[2] = p.hi[2] = z;
                lab[i0] = id;
                st.clear();
                st.push_back(int(i0));
                while (!st.empty()) {
                    const int q = st.back();
                    st.pop_back();
                    const int qx = q % nx, qz = (q / nx) % nz, qy = q / (nx * nz);
                    ++p.count;
                    if (!p.cut && atCut(qx, qy, qz)) p.cut = true;
                    p.lo[0] = mini(p.lo[0], qx);
                    p.hi[0] = maxi(p.hi[0], qx);
                    p.lo[1] = mini(p.lo[1], qy);
                    p.hi[1] = maxi(p.hi[1], qy);
                    p.lo[2] = mini(p.lo[2], qz);
                    p.hi[2] = maxi(p.hi[2], qz);
                    for (const int *o : off) {
                        const int ax = qx + o[0], ay = qy + o[1], az = qz + o[2];
                        if (ax < 0 || ay < 0 || az < 0 || ax >= nx || ay >= ny || az >= nz)
                            continue;
                        const size_t a = ix(ax, ay, az);
                        if (d.vox[a] == mat::AIR || lab[a] >= 0) continue;
                        lab[a] = id;
                        st.push_back(int(a));
                    }
                }
                pieces.push_back(p);
            }

    // ---- CHOPPED TO NOTHING --------------------------------------------
    if (pieces.empty()) {
        retireDebris(ph, slot);
        rebuildTlas();
        return true;
    }

    // ---- STILL ONE THING: THE HOLE IS JUST A HOLE ----------------------
    //
    // Re-meshed, and the collider left alone. The solver's shape is this
    // body's voxels at forty centimetre cells and a bite is three voxels
    // across, so rebuilding it would hand PhysX the same shape again having
    // thrown away every contact the log was resting on -- which is a log
    // that twitches every time you hit it.
    {
        // WHAT THE BLOW SEPARATED: the pieces the bite is touching, big
        // enough to be pieces. One of those is a hole; two or more is a
        // cut. Everything else stays where it was -- see the note above.
        std::vector<size_t> at;
        for (size_t k = 0; k < pieces.size(); ++k)
            if (pieces[k].cut && pieces[k].count >= kMinPieceVox) at.push_back(k);
        if (at.size() < 2) {
            int live = 0;
            for (const Piece &p : pieces) live += p.count;
            d.voxels = live;
            return remeshDebris(slot);
        }
        // The biggest of them keeps the slot AND everything the blow did
        // not touch; the rest leave. Sorted so that if the debris slots run
        // out it is the smallest offcut that is lost.
        std::sort(at.begin(), at.end(),
                  [&](size_t a, size_t b) { return pieces[a].count > pieces[b].count; });

        // ---- IT CAME APART -------------------------------------------
        //
        // Everything the new bodies inherit is read BEFORE the old one is
        // retired, because retiring it clears all of it.
        const bool felled = d.felled;
        const bool scenery = d.scenery;
        const uint8_t takesAs = d.takesAs;
        const uint32_t matBaseP = d.matBase;
        const float3 tint = d.tint;
        const double born = d.bornMs;
        // A FELLED TREE CHOPPED MID-FALL STAYS A FALLING TREE (user 2026-12-07: "the most recent tree didnt break when it
        // should have" -- a chop at 0.6 s split it, the halves came back without `topples`, and on raw physics a felled
        // body that does not topple has no break rule at all: it lay whole). Its piece size and its fall so far carry over.
        const bool topplesP = d.topples, breakNowP = d.breakNow;
        const int chunkVoxP = d.chunkVox;
        const float fellPeakP = d.fellPeak, fellPeakWP = d.fellPeakW;
        const double hitT0P = d.hitT0;
        const Vec3 pos = d.pos, oOff = d.originOff;
        float quat[4];
        for (int k = 0; k < 4; ++k) quat[k] = d.quat[k];
        Vec3 lin{0, 0, 0}, ang{0, 0, 0};
        if (d.phys >= 0) ph.velocityOf(d.phys, &lin, &ang);

        // WHICH LABEL GOES WHERE. Group 0 is the body that stays -- the
        // biggest piece at the cut, plus every piece the blow never
        // touched, which is the canopy of a pine and the far half of
        // nothing else. Group n is the nth offcut.
        std::vector<int> group(pieces.size(), 0);
        for (size_t k = 1; k < at.size(); ++k) group[at[k]] = int(k);

        // The volumes, cut out and trimmed to their own extents while the
        // parent's voxels are still there to read.
        struct Cut {
            std::vector<uint8_t> vox;
            int sx = 0, sy = 0, sz = 0;
            Vec3 off{0, 0, 0};
        };
        std::vector<Cut> cuts;
        for (size_t g = 0; g < at.size(); ++g) {
            int glo[3] = {nx, ny, nz}, ghi[3] = {-1, -1, -1};
            for (size_t k = 0; k < pieces.size(); ++k) {
                if (group[k] != int(g)) continue;
                for (int a = 0; a < 3; ++a) {
                    glo[a] = mini(glo[a], pieces[k].lo[a]);
                    ghi[a] = maxi(ghi[a], pieces[k].hi[a]);
                }
            }
            if (ghi[0] < 0) continue;
            Cut c;
            c.sx = ghi[0] - glo[0] + 1;
            c.sy = ghi[1] - glo[1] + 1;
            c.sz = ghi[2] - glo[2] + 1;
            c.off = Vec3{oOff.x + float(glo[0]) * VOXEL_M, oOff.y + float(glo[1]) * VOXEL_M,
                         oOff.z + float(glo[2]) * VOXEL_M};
            c.vox.assign(size_t(c.sx) * size_t(c.sy) * size_t(c.sz), mat::AIR);
            for (int y = glo[1]; y <= ghi[1]; ++y)
                for (int z = glo[2]; z <= ghi[2]; ++z)
                    for (int x = glo[0]; x <= ghi[0]; ++x) {
                        const size_t a = ix(x, y, z);
                        const int32_t id = lab[a];
                        if (id < 0 || group[size_t(id)] != int(g)) continue;
                        c.vox[size_t(x - glo[0]) + size_t(z - glo[2]) * size_t(c.sx) +
                              size_t(y - glo[1]) * size_t(c.sx) * size_t(c.sz)] = d.vox[a];
                    }
            cuts.push_back(std::move(c));
        }
        if (cuts.empty()) {
            retireDebris(ph, slot);
            rebuildTlas();
            return true;
        }

        retireDebris(ph, slot);
        int made = 0;
        for (size_t k = 0; k < cuts.size(); ++k) {
            int use = slot;
            if (k > 0) {
                use = -1;
                for (int i = 0; i < kDebrisInstances; ++i)
                    if (!debris_[i].live) { use = i; break; }
                if (use < 0) break;   // the world is as busy as it is allowed to be
            }
            if (makeLooseBody(ph, use, std::move(cuts[k].vox), cuts[k].sx, cuts[k].sy,
                              cuts[k].sz, cuts[k].off, pos, quat, lin, ang, felled, scenery,
                              takesAs, tint, born, nowMs)) {
                debris_[use].matBase = matBaseP;
                Debris &n = debris_[use];
                n.topples = topplesP;
                n.breakNow = breakNowP;
                if (chunkVoxP > 0) n.chunkVox = chunkVoxP;
                n.fellPeak = fellPeakP;
                n.fellPeakW = fellPeakWP;
                n.hitT0 = hitT0P;
                ++made;
            }
        }
        rebuildTlas();
        return made > 0;
    }
}

bool World::remeshDebris(int slot) {
    Debris &d = debris_[slot];
    // resolveShades follows the KIND the instance is drawn with -- see
    // setDebrisInstance. A felled tree is KIND_TREE and re-rolls its shades
    // per world cell the way the standing one did; a chip is KIND_LOOSE and
    // has them baked. Meshing one the other way round flattens its bark.
    const VoxMesh mesh = meshVolume(d.vox, d.vsx, d.vsy, d.vsz, VOXEL_M, !d.felled);
    if (mesh.triCount() == 0) return false;
    Blas b = recordLooseBuild(mesh);
    if (!b.valid()) return false;
    retireLoose(std::move(d.blas), d.triOffset, d.tris);
    d.blas = std::move(b);
    d.triOffset = pool_.upload(ctx_, mesh.tri);
    d.tris = mesh.tri.size();
    // The instance is pointed at the new structure NOW, so nothing is ever
    // built over the address that has just been handed back.
    //
    // AND NO TOP-LEVEL REBUILD. The slot already exists, so a new
    // structure address is a REFIT -- the band's own rule, and the one the
    // shatter's reveal relies on. The rebuild this used to end with blanked
    // every debris slot in the world, cost ~20 ms a blow, and was half of
    // "everytime I hit the tree as it is falling, it flickers" (see the
    // publish at the break trigger in updateDebris for the other half).
    setDebrisInstance(slot, d.pos, d.quat);
    looseFail_ = nullptr;   // got all the way here
    return true;
}

// THE LEAVES OF A BODY WHOSE COLOURS ARE ITS OWN (World::fellDeckTree): ids the palette does not mark foliage -- a deck
// tree wears private ids -- but that are leaves all the same. Set for one makeLooseBody, null otherwise
const uint8_t *gLooseLeafIds = nullptr;

bool World::makeLooseBody(Physics &ph, int slot, std::vector<uint8_t> &&vox, int sx, int sy, int sz,
                       const Vec3 &originOff, const Vec3 &pos, const float *quat, const Vec3 &lin,
                       const Vec3 &ang, bool felled, bool scenery, uint8_t takesAs,
                       const float3 &tint, double bornMs, double nowMs,
                       bool withWindow,
                       // THE COLLIDER'S FIRST CELL. kFellCellM for everything cut
                       // out of a tree; spawnCutPlant starts at one voxel.
                       float cell0, float skinM) {
    // WHICH EXIT THIS TOOK, for the drain's LOST report -- four ways to
    // return false and no way to tell them apart was how 69 of a birch's
    // 336 pieces went missing without a word.
    looseFail_ = "bad slot or size";
    if (slot < 0 || slot >= kDebrisInstances || sx <= 0 || sy <= 0 || sz <= 0) return false;
    int count = 0;
    for (uint8_t v : vox)
        if (v != mat::AIR) ++count;
    looseFail_ = "no voxels in the box";
    looseVox_ = 0;
    if (count <= 0) return false;
    looseVox_ = count;

    const auto mb0 = std::chrono::steady_clock::now();
    const VoxMesh mesh = meshVolume(vox, sx, sy, sz, VOXEL_M, !felled);
    looseFail_ = "meshed to no triangles";
    if (mesh.triCount() == 0) return false;
    const auto mb1 = std::chrono::steady_clock::now();
    Blas b = recordLooseBuild(mesh);
    looseFail_ = "no acceleration structure";
    if (!b.valid()) return false;
    const auto mb2 = std::chrono::steady_clock::now();
    bodyMeshMs_ += std::chrono::duration<double, std::milli>(mb1 - mb0).count();
    bodyBlasMs_ += std::chrono::duration<double, std::milli>(mb2 - mb1).count();
    struct PhysTick {
        double *acc;
        std::chrono::steady_clock::time_point t;
        ~PhysTick() {
            *acc += std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - t).count();
        }
    } physTick{&bodyPhysMs_, mb2};

    // -------------------------------------------------------------------
    // THE BODY STANDS AT ITS OWN MIDDLE, NOT AT ITS PARENT'S ORIGIN.
    //
    // The caller hands over the parent's pose and an offset from it, which
    // is the honest way to describe where these voxels ARE -- and it is not
    // a place to put a body. Everything in updateDebris that asks a
    // question about a piece asks it of `pos`: how near is the player, what
    // is the ground under it, is it still inside the ring. A felled tree's
    // origin is the model's base CORNER, so a crown chunk twelve metres up
    // and eight metres along reported all three of those about the stump.
    //
    // MEASURED, --fell-test: 23 pieces of a felled pine, player standing
    // 1.6 m from one of them with kFellLootReachM at 2.6 -- "19 pieces left
    // of 19, WRONG, nothing was collected". Every piece was measuring its
    // distance from the butt of the tree. The same field is the anchor the
    // absorb FLIGHT lerps, so a piece that had been collected would have
    // flown its own offset past the player's head.
    //
    // NOTHING MOVES. The origin steps to the box centre and the offset
    // steps back by the same vector in the same frame, so the drawn mesh
    // and the collider boxes -- which are built from the offset below --
    // land exactly where they were. See breakDebris, whose log halves get
    // this for free: their floor backstop was wrong in the same way and
    // nobody could see it, because a chopped log is `felled` and a felled
    // body is exempt from the clamp.
    // -------------------------------------------------------------------
    const float hxM = 0.5f * float(sx) * VOXEL_M, hyM = 0.5f * float(sy) * VOXEL_M,
                hzM = 0.5f * float(sz) * VOXEL_M;
    const Vec3 mid{originOff.x + hxM, originOff.y + hyM, originOff.z + hzM};
    float rot[9];
    quatMat3(quat, rot);
    const Vec3 at{pos.x + rot[0] * mid.x + rot[1] * mid.y + rot[2] * mid.z,
                  pos.y + rot[3] * mid.x + rot[4] * mid.y + rot[5] * mid.z,
                  pos.z + rot[6] * mid.x + rot[7] * mid.y + rot[8] * mid.z};
    const Vec3 off{-hxM, -hyM, -hzM};

    // ---- ...and as a collider ------------------------------------------
    //
    // THE CELL IS HALVED WHEN IT IS TOO COARSE TO HOLD ANYTHING, which is
    // the case felling never had: a tree is always bigger than kFellCellM
    // and a two metre offcut can be thinner than one of its cells. Without
    // it a chopped-off branch comes back with no boxes and therefore no
    // body, and simply disappears.
    // -- ...AND A CHUNK OF CROWN IS NOT A CROWN -----------------------
    //
    // (user 2026-09-22: "the trees are now dissapearing briefly again...
    //  the birch forest froze again, and then broke down... the pine trees
    //  look fine. make sure every tree shares the same fellen/chunk
    //  mechanic as the pine tree".)
    //
    // THE WOOD-ONLY RULE BELOW IS RIGHT FOR A TREE AND WRONG FOR A PIECE OF
    // ONE. Skipping foliage is what stops a standing crown becoming a fat
    // cone that cannot lie down -- but a SHATTER piece cut out of that
    // crown is often nothing but leaves, and for those the filter leaves
    // the box builder with no occupied cells at all. No boxes, no body,
    // and makeLooseBody returns false: the piece is dropped and never
    // drawn. Silently, until the drain was made to count them.
    //
    // MEASURED, a felled birch: **398 pieces drained, 303 revealed** --
    // ninety-five leaf chunks thrown away, every one of them reported
    // "no collider boxes" with four to seven hundred solid voxels in it.
    // That is a quarter of the tree failing to arrive, which is exactly
    // "the tree disappears" and exactly why a PINE, which shatters mostly
    // into wood, looked fine while the birch did not.
    //
    // SO THE FILTER IS A PREFERENCE, NOT A REQUIREMENT. Wood first, because
    // for anything with wood in it that is still the better collider; and
    // if that yields nothing, the same search again counting every solid
    // voxel. A clump of leaves then gets a clump-of-leaves collider, which
    // is the right answer for something the size of a bush.
    bool woodOnly = takesAs == kDebrisWood;
    const bool wasWood = woodOnly;
    float cell = cell0;
    for (int tries = 0; tries < 16; ++tries) {
        const int q = maxi(1, int(cell / VOXEL_M + 0.5f));
        const int cx = (sx + q - 1) / q, cy = (sy + q - 1) / q, cz = (sz + q - 1) / q;
        const int need = maxi(1, int(float(q * q * q) * kFellFillFrac));
        // ...LAID AT THE SIZE IT WAS SAMPLED AT: q whole voxels (2026-10-13). `cell` grows by 1.5 on a retry and q
        // rounds it, so 0.15 m was laid as 0.15 m boxes over 0.2 m blocks (the collider 75% of the stone) and 0.225 m
        // as 0.225 over 0.2 (12% bigger -- pushing into whatever it lay on)
        greedyBoxes(
            cx, cy, cz, off, float(q) * VOXEL_M,
            [&](int i, int j, int k) {
                // A TREE'S COLLIDER IS ITS WOOD -- fellTree's rule, and the
                // same reason: a crown collider is a fat cone that cannot
                // lie down. The palette classified every colour as foliage
                // or bark when the model was loaded.
                int n = 0;
                for (int b2 = 0; b2 < q; ++b2)
                    for (int a2 = 0; a2 < q; ++a2)
                        for (int e2 = 0; e2 < q; ++e2) {
                            const int x = i * q + e2, y = j * q + b2, z = k * q + a2;
                            if (x >= sx || y >= sy || z >= sz) continue;
                            const uint8_t mv = vox[size_t(x) + size_t(z) * size_t(sx) +
                                                   size_t(y) * size_t(sx) * size_t(sz)];
                            if (mv == mat::AIR) continue;
                            if (woodOnly && (palette.isFoliage(mv) || (gLooseLeafIds && gLooseLeafIds[mv]))) continue;
                            if (++n >= need) return true;
                        }
                return false;
            },
            &winBoxes_, kFellMaxBoxes * 4);
        if (winBoxes_.empty() && cell > VOXEL_M * 1.01f) {
            cell *= 0.5f;
            continue;
        }
        // NOTHING EVEN AT ONE VOXEL: it is all foliage. Drop the filter and
        // start the search again rather than dropping the piece.
        if (winBoxes_.empty() && woodOnly) {
            woodOnly = false;
            cell = cell0;
            continue;
        }
        if (winBoxes_.size() <= kFellMaxBoxes) break;
        cell *= 1.5f;
    }
    if (winBoxes_.empty()) {
        looseFail_ = "no collider boxes";
        retireLoose(std::move(b), TriPool::kInvalid, 0);
        return false;
    }

    // A SKIN, when asked for: a collider a hair inside its voxels, so a piece cut flush out of a pocket is not wedged
    // in it by contacts on faces it only touches (a boulder's cut-off top, sunk in a hillside: finishStreamFell)
    if (skinM > 0.0f)
        for (VoxBox &bx : winBoxes_) {
            bx.hx = maxf(0.25f * VOXEL_M, bx.hx - skinM);
            bx.hy = maxf(0.25f * VOXEL_M, bx.hy - skinM);
            bx.hz = maxf(0.25f * VOXEL_M, bx.hz - skinM);
        }
    // IT IS BORN WEARING THE ROTATION ITS PARENT HAD. A half of a log that
    // was lying down has to be lying down -- see addCompoundBody's quat.
    const int phys =
        ph.addCompoundBody(winBoxes_.data(), int(winBoxes_.size()), at, 0.0f,
                           wasWood ? kTimberDensity : densityOfTakes(takesAs), quat, -1, 0.0f, true);   // (a piece -- kPieceIters)
    if (phys < 0) {
        looseFail_ = "PhysX refused the body";
        retireLoose(std::move(b), TriPool::kInvalid, 0);
        return false;
    }
    // (A piece keeps addCompoundBody's 16/8 solver iterations. PhysX's
    //  default 4/1 was tried on the pinned oak: a quarter cheaper while
    //  the pile is awake, and the pile then never went to sleep at all --
    //  an under-solved pile shivers, and a shivering island stays awake.
    //  See kLootSleepThresh.)
    if (wasWood) {
        // FROM THE BOXES THE SOLVER ACTUALLY HAS -- fellTree's note: left
        // to the shape volume at timber density a pine weighed 128 tonnes.
        double logVol = 0.0;
        for (const VoxBox &bx : winBoxes_) logVol += 8.0 * double(bx.hx) * bx.hy * bx.hz;
        ph.setBodyMass(phys, maxf(10.0f, float(logVol * kTimberDensity)));
    }
    // ...AND THE MOTION IT HAD. A log cut while it is still rolling keeps
    // rolling; both halves do.
    ph.setVelocity(phys, lin, ang);

    Debris &d = debris_[slot];
    d = Debris{};
    d.live = true;
    d.felled = felled;
    // HALF A CAP IS STILL A CAP. Chopping scenery into two makes two pieces
    // of scenery, not two collectables -- the way to collect a mushroom is
    // the CHUNKS, which come off the spoil path and never through here.
    d.scenery = scenery;
    d.takesAs = takesAs;
    d.tint = tint;
    // ITS PARENT'S BIRTHDAY, NOT ITS OWN. Otherwise a log could be kept in
    // the world for ever by chopping a piece off it every half hour.
    d.bornMs = bornMs;
    d.lastMs = nowMs;
    d.boxes = winBoxes_;   // before buildSolidWindow reuses the scratch
    d.phys = phys;
    d.blas = std::move(b);
    const auto up0 = std::chrono::steady_clock::now();
    d.triOffset = pool_.upload(ctx_, mesh.tri);
    bodyUploadMs_ += std::chrono::duration<double, std::milli>(
                         std::chrono::steady_clock::now() - up0).count();
    d.tris = mesh.tri.size();
    d.voxels = count;
    d.vox = std::move(vox);
    d.vsx = sx;
    d.vsy = sy;
    d.vsz = sz;
    d.originOff = off;
    d.halfM[0] = hxM;
    d.halfM[1] = hyM;
    d.halfM[2] = hzM;
    d.pos = at;
    for (int k = 0; k < 4; ++k) d.quat[k] = quat[k];
    // KEPT, so a piece that is going to wait can be re-placed against the
    // parent's LATER pose -- see Debris::bornLocal and revealShatter.
    //
    // AFTER the `d = Debris{}` above, which is why it is down here rather
    // than beside the line that computes `mid`: the reset wipes the struct,
    // and a field written before it is a field that was never written.
    d.bornLocal = mid;
    d.winCentre = at;
    // -------------------------------------------------------------------
    // ...AND IT IS A LONG BODY IF IT IS LONG, WHICH THIS PATH NEVER SAID.
    //
    // (user 2026-09-19: "felled items still glitch on the ground. this was
    //  addressed with the light pole on the nuketown map.")
    //
    // AND IT IS THE SAME BUG, EXACTLY. kLongBodyM's own note lists the two
    // ways a long body treated as a chip fails, and both of them apply to
    // every piece this function has ever made:
    //
    //   * updateDebris re-centres a chip's collider on the FIXED 3.2 m cube
    //     (buildWindow) the moment it drifts kWinRecentreM. The bounds
    //     window built five lines below is correct at birth and is thrown
    //     away on the first re-centre, so a 5.8 m chunk of oak ends up with
    //     colliders under its middle and none under its ends.
    //   * the floor backstop clamps its ORIGIN half its own height above
    //     the ground -- 2.9 m for that chunk -- which holds it in the air
    //     and leaves it fighting the solver there.
    //
    // spawnPiece has set this since the light poles were fixed; this
    // function was written before it existed and was never told. A felled
    // tree's own body is exempt by `felled`, which is why the whole thing
    // only shows once the tree has BROKEN and the pieces stop being felled.
    // -------------------------------------------------------------------
    d.longBody = 2.0f * maxf(hxM, maxf(hyM, hzM)) > kLongBodyM;
    // -- A SHATTER PIECE IS BUILT WITH NO WINDOW AT ALL ------------------
    //
    // (user 2026-09-22: "the trees are flickering when the player chops
    //  them down. the cherry and oak trees are significantly delayed ...
    //  the pine tree looks the best".)
    //
    // A WINDOW IS A LIVE STATIC ACTOR, AND IT COLLIDES WITH EVERYTHING.
    // A shatter piece is out of the simulation while it waits (see the
    // drain), but the window built for it here was not: it went into the
    // scene at the piece's stale pose, holding the terrain AND THE
    // NEIGHBOURING TREES -- which the falling trunk's own window leaves out
    // on purpose -- for the whole of the drain. And at the reveal every
    // piece is re-placed against the tree's pose on that frame, up to 30 m
    // from where it was built, so the window it was given was somewhere
    // else entirely. The pieces get SHARED windows at the reveal instead,
    // cut where they actually are. See revealShatter and shareWindow.
    //
    // (NOT the cause of a pine hanging at 30 degrees before it breaks, or
    //  of an oak going over past flat -- both measured unchanged with this
    //  in. That is the STILL OPEN over-rotation in the fell itself.)
    if (withWindow) {
        Vec3 lo{0, 0, 0}, hi{0, 0, 0};
        if (ph.boundsOf(phys, &lo, &hi)) {
            d.winLo = Vec3{lo.x - kStaticPadM, lo.y - kStaticPadM, lo.z - kStaticPadM};
            d.winHi = Vec3{hi.x + kStaticPadM, hi.y + kStaticPadM, hi.z + kStaticPadM};
            d.window = buildSolidWindow(ph, d.winLo, d.winHi, d.felled, /*reachGround=*/true, &d.winLo);
        }
    }
    setDebrisInstance(slot, d.pos, d.quat);
    debrisDirty_ = true;
    return true;
}

}  // namespace v2
