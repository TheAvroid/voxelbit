// ---------------------------------------------------------------------------
// helditem.cpp -- the BODIES of HeldItem's longer methods.
//
// Declared in player/helditem.h, which keeps every member, every comment and every
// default argument -- read that first. tools/outline.py moved the bodies here
// on 2026-10-04 so that an edit to one recompiles this file, not the engine.
// ---------------------------------------------------------------------------
#include "player/helditem.h"

namespace v2 {

// THE MENU'S HAND STEPPING ASIDE (see xform): which slot, and how far down, 0..1 of the swap's drop. Written by
// ForestApp::tickCraft each frame of a flight to the hand. Plain values: a live reload starting them over only lets
// the arm back up.
int gHeldRetractTool = -1;
float gHeldRetractK = 0.0f;

bool HeldItem::add(World &world, const char *name, const std::string &voxPath, const HeldPose &pose,
             Takes takes, int selfMergeTol,
             const HeldPose *adsPose) {
    Tool t;
    t.name = name;
    t.takes = takes;
    t.pose = pose;
    // An adsPose is what makes a tool aimable -- there is no second flag to
    // disagree with it. See Tool::ads.
    if (adsPose) {
        t.ads = true;
        t.adsPose = *adsPose;
    }
    t.path = voxPath;
    const int m = world.addHeldModel(voxPath, &t.sx, &t.sy, &t.sz, selfMergeTol);
    if (m < 0) return false;
    {   // its handle, for the third-person fist (Tool::gripX)
        VoxModel vm;
        std::string gerr;
        if (voxLoadRef(voxPath, &vm, &gerr)) measureGrip(t, vm);
    }
    // THE BOX'S OWN MIDDLE, which is what muzzle() used to take for
    // everything. Right for a model that fills its box, and nothing here
    // is a strip -- a gun goes through addGun, which measures instead.
    t.tipLo[0] = t.tipHi[0] = 0.5f * float(t.sx);
    t.tipLo[1] = t.tipHi[1] = 0.5f * float(t.sy);
    t.tipLo[2] = 0.0f;
    t.tipHi[2] = float(t.sz);
    t.models.push_back(m);
    tools_.push_back(t);
    return true;
}

int HeldItem::prewarmColors(World &world, const std::vector<std::string> &toolPaths,
                             const std::string &bowPath) {
    const int before = world.palette.used();
    // The same walk addHeldVox does: only the entries some voxel actually
    // wears, and `exact` because a held colour never merges. See the note
    // there for why the whole kit is exempt and not just the stone greys.
    auto mint = [&](const VoxModel &mo, int tol) {
        std::vector<bool> used(256, false);
        for (uint8_t v : mo.m) used[v] = true;
        // THE SAME FOLD addHeldVox WILL DO, so the reservation is exactly
        // what the load will ask for -- see mergeTolFor.
        std::vector<int> reps;
        for (int e = 1; e <= 255; ++e) {
            if (!used[size_t(e)]) continue;
            const std::array<uint8_t, 4> &c = mo.pal[size_t(e) - 1];
            bool merged = false;
            if (tol > 0)
                for (int r : reps) {
                    const std::array<uint8_t, 4> &q = mo.pal[size_t(r) - 1];
                    const int dr = int(q[0]) - int(c[0]), dg = int(q[1]) - int(c[1]),
                              db = int(q[2]) - int(c[2]);
                    if (dr * dr + dg * dg + db * db <= tol * tol) {
                        merged = true;
                        break;
                    }
                }
            if (merged) continue;
            reps.push_back(e);
            // conifer=false, exactly as addHeldVox does -- the two
            // have to agree or the reservation stores a needle and
            // the load asks for a seed.
            // -- AND THE ID IS RECORDED, WHICH IT WAS NOT ---------------
            //
            // heldMtl_ is the mask World::buildLevelPalette reserves out
            // of the ARCADE's own table, because the kit walks through [O]
            // with you and one id has to mean one thing in both places.
            // It was only ever written by addHeldVox -- the LOAD -- and
            // the load happens after the arcade has already minted, so the
            // mask read empty and the arcade reserved nothing: measured at
            // "reserved 0 held-kit entries". It survived on luck, because
            // the arcade allocates top-down from 254 and the wood had only
            // reached 183. Recorded HERE instead, where the ids are minted
            // and before anything else asks for one.
            world.noteHeldMtl(world.palette.forModelColor(c, /*conifer=*/false,
                                                          /*exact=*/true));
        }
    };
    for (const std::string &p : toolPaths) {
        if (p.empty()) continue;
        VoxModel mo;
        std::string err;
        // SILENT ON FAILURE, and deliberately: this is a reservation, not a
        // load. A path that will not open is reported with its reasons by
        // the real load a few hundred lines later, and saying it twice
        // would only make the start-up look like it failed twice.
        // EXACTLY, FOR EVERY MEMBER OF THE KIT. A held colour never
        // merges -- see the note over World::addHeldVox, and the steak,
        // which was the one exception to that for a day and was banded by
        // it. `matchTol` survives on the signature because the capability
        // is worth having; nothing in the kit uses it now.
        if (voxLoad(p, &mo, &err)) mint(mo, mergeTolFor(p));
    }
    // THE BOW IS COMPOSED, NOT READ, so it has to be cut here to be asked
    // about -- parseBowStrip touches no device and the strip is thrown away
    // again. Both halves: the bare frames carry a colour the nocked ones do
    // not need to have claimed for them, and it was one of the two that
    // went missing.
    if (!bowPath.empty()) {
        std::string err;
        const BowStrip strip = parseBowStrip(bowPath, &err);
        // THE BOW IS A TOOL: exact, like the rest of the kit.
        for (const VoxModel &m : strip.withArrow) mint(m, 0);
        for (const VoxModel &m : strip.bowOnly) mint(m, 0);
    }
    return world.palette.used() - before;
}

auto HeldItem::biteFrame(const VoxModel &m, int f) -> VoxModel {
    VoxModel out = m;
    // Every solid cell, in one list, so the bite ORDER is a sort rather
    // than a rule repeated per frame.
    struct Cell { int i; float d2; int x, y, z; };
    std::vector<Cell> cl;
    cl.reserve(m.m.size() / 4);
    // The bite point: one top corner of the model's own box. `by` is the
    // middle of the depth axis, which is where a mouth meets a ball.
    const float bx = float(m.sx - 1), by = 0.5f * float(m.sy - 1), bz = float(m.sz - 1);
    for (int z = 0; z < m.sz; ++z)
        for (int y = 0; y < m.sy; ++y)
            for (int x = 0; x < m.sx; ++x) {
                const int i = x + y * m.sx + z * m.sx * m.sy;
                if (i >= int(m.m.size()) || !m.m[size_t(i)]) continue;
                const float dx = float(x) - bx, dy = float(y) - by, dz = float(z) - bz;
                cl.push_back({i, dx * dx + dy * dy + dz * dz, x, y, z});
            }
    std::sort(cl.begin(), cl.end(), [](const Cell &a, const Cell &b) {
        if (a.d2 != b.d2) return a.d2 < b.d2;
        if (a.z != b.z) return a.z < b.z;
        if (a.x != b.x) return a.x < b.x;
        return a.y < b.y;
    });
    // How many have been eaten by this frame.
    //
    // ...AND THE LAST FRAME KEEPS ONE VOXEL, WHICH IS NOT A TASTE
    // DECISION. v1 eats a food down to nothing on its final frame and says
    // why ("make sure the food dissapears properly" -- a scrap that blinks
    // out reads as the model being switched off). Here an EMPTY model
    // cannot be registered at all: World::addHeldVox meshes it to nothing
    // and skips it, addFood then fails, and the whole food is left out of
    // the kit. Measured -- all three foods came back "meshed to nothing --
    // skipped" and every food slot was -1, which is the feature silently
    // absent rather than visibly wrong.
    //
    // The crumb costs nothing to look at: the last frame is reached at
    // progress 1.0, which is the same instant wantEat takes the food off
    // the stack, so it is replaced by the next item in the hand on that
    // frame rather than shown.
    const int gone =
        (kEatFrames < 2)
            ? 0
            : mini(int(cl.size()) - 1,
                   int(float(cl.size()) * float(f) / float(kEatFrames - 1) + 0.5f));
    for (int k = 0; k < gone && k < int(cl.size()); ++k) out.m[size_t(cl[size_t(k)].i)] = 0;
    return out;
}

bool HeldItem::addFood(World &world, const char *name, const std::string &voxPath,
                 const HeldPose &pose, int selfMergeTol) {
    VoxModel m;
    std::string err;
    if (!voxLoadRef(voxPath, &m, &err)) {   // ("base.vox#raw": one named piece of the file)
        std::fprintf(stderr, "v2: food %s: %s -- skipped\n", voxPath.c_str(),
                     err.c_str());
        return false;
    }
    Tool t;
    t.name = name;
    t.pose = pose;
    t.path = voxPath;
    t.food = true;
    t.takes = Takes::Nothing;   // you do not mine with an apple
    for (int f = 0; f < kEatFrames; ++f) {
        const VoxModel bit = biteFrame(m, f);
        const int i = world.addHeldVox(bit, voxPath, &t.sx, &t.sy, &t.sz, selfMergeTol);
        if (i < 0) return false;
        t.models.push_back(i);
    }
    tools_.push_back(t);
    std::printf("v2: food %s  %d bite frames, %dx%dx%d\n", voxPath.c_str(), kEatFrames,
                t.sx, t.sy, t.sz);
    std::fflush(stdout);
    return true;
}

bool HeldItem::addBow(World &world, const char *name, const std::string &voxPath,
                const HeldPose &pose) {
    std::string err;
    const BowStrip strip = parseBowStrip(voxPath, &err);
    if (!strip.ok()) {
        std::fprintf(stderr, "v2: bow %s: %s -- skipped\n", voxPath.c_str(),
                     err.empty() ? "no strip" : err.c_str());
        return false;
    }

    Tool t;
    t.name = name;
    t.pose = pose;
    t.path = voxPath;
    t.bow = true;
    for (const VoxModel &m : strip.withArrow) {
        const int i = world.addHeldVox(m, voxPath + " (nocked)", &t.sx, &t.sy, &t.sz);
        if (i < 0) return false;
        t.models.push_back(i);
    }
    for (const VoxModel &m : strip.bowOnly) {
        const int i = world.addHeldVox(m, voxPath + " (bare)", &t.sx, &t.sy, &t.sz);
        if (i < 0) return false;
        t.models.push_back(i);
    }
    bowFrames_ = strip.frames;
    // THE RISER, FOUND BY LOOKING (see Tool::bowGrip): the draw moves the STRING and the front stands still (bow.h's
    // "the front is fixed"), so of the bare bow's two ends along the shaft (the file's y, the model's z) the one that
    // does not move between rest and the full pull is the front -- and the hand closes on it.
    {
        const auto span = [](const VoxModel &m, int *lo, int *hi) {
            *lo = 1 << 30, *hi = -1;
            for (int z = 0; z < m.sz; ++z)
                for (int y = 0; y < m.sy; ++y)
                    for (int x = 0; x < m.sx; ++x)
                        if (m.at(x, y, z)) *lo = std::min(*lo, y), *hi = std::max(*hi, y);
        };
        int lo0 = 0, hi0 = 0, lo2 = 0, hi2 = 0;
        span(strip.bowOnly[0], &lo0, &hi0);
        span(strip.bowOnly[size_t(std::min(2, strip.frames - 1))], &lo2, &hi2);
        if (hi0 >= 0) {
            const bool frontHigh = hi0 == hi2 && lo0 != lo2;
            t.bowFront = frontHigh ? 1.0f : -1.0f;
            t.bowGrip = float(frontHigh ? hi0 : lo0) + 0.5f;
            std::printf("v2: bow grip at depth %.1f of %d, front toward %s z%c", double(t.bowGrip), t.sz,
                        frontHigh ? "high" : "low", 10);
        }
    }
    tools_.push_back(t);
    std::printf("v2: bow %s  %d frames, %dx%dx%d\n", voxPath.c_str(), strip.frames, t.sx,
                t.sy, t.sz);
    std::fflush(stdout);
    return true;
}

std::vector<std::string> HeldItem::stripFiles(const std::string &dir) {
    std::vector<std::pair<long long, std::string>> found;
    std::error_code ec;
    const std::filesystem::path root(dir);
    for (const auto &e : std::filesystem::directory_iterator(root, ec)) {
        if (ec) break;
        if (!e.is_regular_file(ec)) continue;
        std::string ext = e.path().extension().string();
        for (char &c : ext) c = char(std::tolower(int(uint8_t(c))));
        if (ext != ".vox") continue;
        const std::string stem = e.path().stem().string();
        const bool numeric =
            !stem.empty() && stem.find_first_not_of("0123456789") == std::string::npos;
        found.emplace_back(numeric ? std::atoll(stem.c_str()) : (1LL << 40),
                           e.path().string());
    }
    // ...AND THE SHIPPED ARCHIVE'S, which is where an installed game's strips
    // are -- see core/assetpak.h. (The dev tree has no archive; an install has
    // no loose files. Never both.)
    if (found.empty())
        for (const std::string &name : assetPakList(dir)) {
            if (name.size() < 4 || name.compare(name.size() - 4, 4, ".vox") != 0) continue;
            const std::string stem = name.substr(0, name.size() - 4);
            const bool numeric =
                !stem.empty() && stem.find_first_not_of("0123456789") == std::string::npos;
            found.emplace_back(numeric ? std::atoll(stem.c_str()) : (1LL << 40), dir + "/" + name);
        }
    std::sort(found.begin(), found.end());
    std::vector<std::string> out;
    out.reserve(found.size());
    for (auto &f : found) out.push_back(f.second);
    return out;
}

void HeldItem::foldStrip(std::vector<VoxModel> &frames, int tol) {
    if (tol <= 0 || frames.empty()) return;
    std::vector<bool> used(256, false);
    for (const VoxModel &f : frames)
        for (uint8_t v : f.m) used[v] = true;
    std::vector<int> repOf(256, 0), reps;
    for (int e = 1; e <= 255; ++e) {
        if (!used[size_t(e)]) continue;
        const std::array<uint8_t, 4> &c = frames[0].pal[size_t(e) - 1];
        int hit = 0;
        for (int r : reps) {
            const std::array<uint8_t, 4> &q = frames[0].pal[size_t(r) - 1];
            const int dr = int(q[0]) - int(c[0]), dg = int(q[1]) - int(c[1]),
                      db = int(q[2]) - int(c[2]);
            if (dr * dr + dg * dg + db * db <= tol * tol) {
                hit = r;
                break;
            }
        }
        if (hit) {
            repOf[size_t(e)] = hit;
        } else {
            reps.push_back(e);
            repOf[size_t(e)] = e;
        }
    }
    for (VoxModel &f : frames)
        for (uint8_t &v : f.m)
            if (v) v = uint8_t(repOf[size_t(v)]);
}

int HeldItem::fitFrame(const VoxModel &a, const VoxModel &b, int *ox, int *oy, int *oz) {
    int best = -1, bx = 0, by = 0, bz = 0, bestCost = 0;
    for (int sz = -(b.sz - 1); sz <= a.sz - 1; ++sz)
        for (int sy = -(b.sy - 1); sy <= a.sy - 1; ++sy)
            for (int sx = -(b.sx - 1); sx <= a.sx - 1; ++sx) {
                const int n = stripOverlap(a, b, sx, sy, sz);
                if (n <= 0) continue;
                const int cost = abs(sx) + abs(sy) + abs(sz);
                if (n > best || (n == best && cost < bestCost)) {
                    best = n;
                    bestCost = cost;
                    bx = sx;
                    by = sy;
                    bz = sz;
                }
            }
    *ox = bx;
    *oy = by;
    *oz = bz;
    return best;
}

void HeldItem::fitStrip(std::vector<VoxModel> *frames) {
    if (!frames || frames->empty()) return;
    std::vector<VoxModel> &f = *frames;
    std::vector<int> ox(f.size(), 0), oy(f.size(), 0), oz(f.size(), 0);
    for (size_t i = 1; i < f.size(); ++i)
        fitFrame(f[0], f[i], &ox[i], &oy[i], &oz[i]);
    int lo[3] = {0, 0, 0}, hi[3] = {f[0].sx, f[0].sy, f[0].sz};
    for (size_t i = 0; i < f.size(); ++i) {
        lo[0] = mini(lo[0], ox[i]);
        lo[1] = mini(lo[1], oy[i]);
        lo[2] = mini(lo[2], oz[i]);
        hi[0] = maxi(hi[0], ox[i] + f[i].sx);
        hi[1] = maxi(hi[1], oy[i] + f[i].sy);
        hi[2] = maxi(hi[2], oz[i] + f[i].sz);
    }
    const int W = hi[0] - lo[0], H = hi[1] - lo[1], D = hi[2] - lo[2];
    for (size_t i = 0; i < f.size(); ++i) {
        VoxModel out;
        out.sx = W;
        out.sy = H;
        out.sz = D;
        out.pal = f[i].pal;
        out.m.assign(size_t(W) * size_t(H) * size_t(D), 0);
        const int px = ox[i] - lo[0], py = oy[i] - lo[1], pz = oz[i] - lo[2];
        for (int z = 0; z < f[i].sz; ++z)
            for (int y = 0; y < f[i].sy; ++y)
                for (int x = 0; x < f[i].sx; ++x)
                    out.m[size_t(x + px) + size_t(y + py) * size_t(W) +
                          size_t(z + pz) * size_t(W) * size_t(H)] = f[i].at(x, y, z);
        f[i] = std::move(out);
    }
}

void HeldItem::measureTips(const VoxModel &m, Tool *t) {
    if (!t) return;
    // The box's middle, which is what every non-gun keeps.
    t->tipLo[0] = t->tipHi[0] = 0.5f * float(m.sx);
    t->tipLo[1] = t->tipHi[1] = 0.5f * float(m.sz);
    t->tipLo[2] = 0.0f;
    t->tipHi[2] = float(m.sy);
    for (int dir = 0; dir < 2; ++dir) {
        for (int step = 0; step < m.sy; ++step) {
            const int y = dir ? (m.sy - 1 - step) : step;
            double ax = 0.0, az = 0.0;
            int n = 0;
            for (int z = 0; z < m.sz; ++z)
                for (int x = 0; x < m.sx; ++x)
                    if (m.at(x, y, z)) {
                        ax += double(x) + 0.5;
                        az += double(z) + 0.5;
                        ++n;
                    }
            if (!n) continue;
            float *o = dir ? t->tipHi : t->tipLo;
            o[0] = float(ax / double(n));
            o[1] = float(az / double(n));
            o[2] = dir ? float(y + 1) : float(y);
            break;
        }
    }
}

bool HeldItem::addGun(World &world, const char *name, const std::string &voxPath,
                const std::string &reloadDir, const HeldPose &pose, int selfMergeTol,
                const HeldPose *adsPose, float reloadMs,
                int reloadRounds, const std::string &fireDir,
                float fireMs) {
    std::string err;
    std::vector<VoxModel> frames(1);
    if (!voxLoad(voxPath, &frames[0], &err)) {
        std::fprintf(stderr, "v2: gun %s: %s -- skipped\n", voxPath.c_str(), err.c_str());
        return false;
    }
    for (const std::string &p : stripFiles(reloadDir)) {
        // base.vox is the MagicaVoxel SCENE the frames were cut from (the
        // hunting rifle's folders carry one) -- not a frame of the strip
        if (std::filesystem::path(p).stem() == "base") continue;
        VoxModel m;
        if (!voxLoad(p, &m, &err)) {
            std::fprintf(stderr, "v2: gun reload frame %s: %s -- skipped\n", p.c_str(),
                         err.c_str());
            continue;
        }
        // IT HAS TO BE THE SAME GUN, and overlapping the rest pose at all is
        // the test -- see fitStrip, which finds WHERE it overlaps. A frame
        // that cannot be laid on the rest pose anywhere is not a frame of
        // this animation, and padding it into the shared box would put a
        // second gun in the hand for a tenth of a second.
        int fx = 0, fy = 0, fz = 0;
        if (fitFrame(frames[0], m, &fx, &fy, &fz) <= 0) {
            std::fprintf(stderr,
                         "v2: gun reload frame %s (%dx%dx%d) shares no voxel with the rest"
                         " pose -- skipped\n",
                         p.c_str(), m.sx, m.sy, m.sz);
            continue;
        }
        frames.push_back(std::move(m));
    }
    // -- THE FIRE STRIP, AFTER THE RELOAD, IN THE SAME GRID AND PALETTE --
    // Folded and fitted with the rest so the bolt lines up with the gun
    // it is part of; counted separately so reloadFrames still means the
    // reload.
    const int nReload = int(frames.size()) - 1;
    if (!fireDir.empty())
        for (const std::string &p : stripFiles(fireDir)) {
            if (std::filesystem::path(p).stem() == "base") continue;   // the scene, not a frame
            VoxModel m;
            int fx = 0, fy = 0, fz = 0;
            if (!voxLoad(p, &m, &err) || fitFrame(frames[0], m, &fx, &fy, &fz) <= 0) {
                std::fprintf(stderr, "v2: gun fire frame %s -- skipped\n", p.c_str());
                continue;
            }
            frames.push_back(std::move(m));
        }
    const int nFire = int(frames.size()) - 1 - nReload;
    // THE BOX WITHOUT THE FIRE STRIP, fitted on its own first -- where its
    // middle lands in the full box is the pose's anchor (see Tool::anchor),
    // found from where the rest pose's lowest solid corner sits in each.
    auto restMin = [](const VoxModel &m, int out[3]) {
        out[0] = out[1] = out[2] = 1 << 20;
        for (int z = 0; z < m.sz; ++z)
            for (int y = 0; y < m.sy; ++y)
                for (int x = 0; x < m.sx; ++x)
                    if (m.at(x, y, z))
                        out[0] = mini(out[0], x), out[1] = mini(out[1], y), out[2] = mini(out[2], z);
    };
    float anchorA[3] = {-1.0f, -1.0f, -1.0f};
    int minA[3] = {0, 0, 0};
    if (nFire > 0) {
        std::vector<VoxModel> base(frames.begin(), frames.begin() + 1 + nReload);
        fitStrip(&base);
        anchorA[0] = 0.5f * float(base[0].sx), anchorA[1] = 0.5f * float(base[0].sy),
        anchorA[2] = 0.5f * float(base[0].sz);
        restMin(base[0], minA);
    }
    foldStrip(frames, selfMergeTol);
    // ONE GRID FOR THE WHOLE STRIP, with every frame laid where it lines up
    // with the rest pose. After this they are all the same size, which is
    // what the pose below is measured against.
    fitStrip(&frames);

    Tool t;
    if (nFire > 0) {
        int minB[3] = {0, 0, 0};
        restMin(frames[0], minB);
        for (int k = 0; k < 3; ++k) t.anchor[k] = anchorA[k] + float(minB[k] - minA[k]);
        std::printf("v2: gun %s anchor %.1f %.1f %.1f (rest at %d %d %d without the fire strip, %d %d %d with; box %dx%dx%d)\n",
                    name, t.anchor[0], t.anchor[1], t.anchor[2], minA[0], minA[1], minA[2], minB[0], minB[1],
                    minB[2], frames[0].sx, frames[0].sy, frames[0].sz);
    }
    t.name = name;
    t.takes = Takes::Nothing;
    t.pose = pose;
    if (adsPose) {
        t.ads = true;
        t.adsPose = *adsPose;
    }
    t.path = voxPath;
    t.reloadMs = reloadMs;
    t.reloadRounds = reloadRounds;
    // AFTER fitStrip, so the numbers are in the SHARED box the pose is
    // measured against -- see measureTips and HeldItem::muzzle.
    measureTips(frames[0], &t);
    for (size_t f = 0; f < frames.size(); ++f) {
        // EXACTLY, because foldStrip has already done the merging -- see
        // its note. Passing the tolerance on here would fold every frame a
        // second time, against itself.
        const int i = world.addHeldVox(frames[f],
                                       f ? (voxPath + " (reload)") : voxPath, &t.sx, &t.sy,
                                       &t.sz, 0);
        if (i < 0) return false;
        t.models.push_back(i);
    }
    t.reloadFrames = nReload;
    t.fireFrames = nFire;
    t.fireMs = nFire > 0 ? fireMs : 0.0f;
    // WHERE THE OPENING STOPS AND THE ROUND STARTS -- see Tool::reloadLead
    // for why this is measured off the art rather than written down, and
    // why only a gun that loads round by round is split at all.
    t.reloadLead = reloadRounds > 0 ? measureLead(frames) : 0;
    tools_.push_back(t);
    std::printf("v2: gun %s  %d reload frames (%d opening), %d fire frames, %dx%dx%d\n",
                voxPath.c_str(), t.reloadFrames, t.reloadLead, t.fireFrames, t.sx, t.sy, t.sz);
    std::fflush(stdout);
    return true;
}

int HeldItem::consumeSelected() {
    if (!ready() || !tools_[size_t(sel_)].carried) return -1;
    if (tools_[size_t(sel_)].models.empty()) return -1;
    const int gone = sel_;
    // ONE OF THE PILE, NOT THE PILE. Eating the top apple of nine leaves
    // eight in the hand and the hand where it was -- only the LAST one
    // takes the slot out of the wheel and moves the selection on.
    if (tools_[size_t(gone)].stack > 1) {
        --tools_[size_t(gone)].stack;
        drawing_ = false;
        loosed_ = false;
        return gone;
    }
    tools_[size_t(gone)].stack = 0;
    tools_[size_t(gone)].carried = false;
    drawing_ = false;
    loosed_ = false;
    // -- ...AND NEITHER A BITE NOR A RELOAD SURVIVES THIS -------------
    //
    // (user 2026-09-21: "when planting seeds, when planting the last
    //  seed, I had a steak in my hand, and the player ate it while the
    //  player placed the last seed".)
    //
    // THE LAST ONE OF A STACK MOVES THE HAND, and this moves it by
    // writing sel_ directly -- so it goes round cycle() and select(),
    // which are the two places that knew to cancel. The note over
    // eating_ already states the rule this was breaking: a clock that
    // survives the item it was started on finishes a bite on whatever is
    // now in the hand.
    //
    // AND eating_ IS NOT CLEARED BY LETTING GO. Start a bite on the
    // steak, release before it finishes, scroll to the seeds, plant them
    // -- the last seed hands the steak back to a clock that ran out
    // minutes ago, and wantEat swallows it on the very next frame. That
    // is the report, exactly: one seed planted, one steak eaten.
    cancelEat();
    cancelReload();
    const int n = int(tools_.size());
    for (int i = 1; i <= n; ++i) {
        const int j = (gone + i) % n;
        if (tools_[size_t(j)].carried) {
            sel_ = j;
            swapT0_ = nowMs_;
            shown = true;
            return gone;
        }
    }
    // NOTHING LEFT: the bare arm (setBare), Minecraft's empty hand -- the slot is not carried, so the wheel still
    // skips it and the next pickup takes the hand (give)
    if (bareTool_ >= 0) {
        sel_ = bareTool_;
        swapT0_ = nowMs_;
        return gone;
    }
    shown = false;  // an empty hand
    return gone;
}

void HeldItem::give(int tool) {
    if (tool < 0 || tool >= int(tools_.size())) return;
    Tool &t = tools_[size_t(tool)];
    // A SECOND ONE STACKS; THE FIRST ONE IS A PICKUP. Walking over wheat
    // while already carrying some must not reset the pile to one, which is
    // what the bare `carried = true` did -- every stalk you gathered was
    // the only stalk you had.
    int pile = 1;
    if (size_t(tool) < pendingStack_.size() && pendingStack_[size_t(tool)] > 0) {
        pile = pendingStack_[size_t(tool)];
        pendingStack_[size_t(tool)] = 0;
    }
    // -- ...BUT ONLY WHAT IS MEANT TO STACK (user 2026-09-30: "on death and
    //    on respawn, the player has duplicate items in hand") ------------
    // The respawn gives the kit back -- the stone axe and the hunting rifle
    // -- and the kit is never spilled, so it was still carried: every death
    // stacked another axe and another rifle onto the ones in the hand. A
    // tool is one of a kind; only food, wheat and seeds pile up. So giving
    // a carried tool again is a no-op, whichever path asks.
    if (!stacks(tool)) pile = 1;
    t.stack = t.carried ? (stacks(tool) ? mini(kStackMax, t.stack + pile) : 1) : pile;
    tools_[size_t(tool)].carried = true;
    if (!shown || sel_ == bareTool_ || !tools_[size_t(sel_)].carried) {   // ...or only the bare arm in it
        sel_ = tool;
        swapT0_ = nowMs_;
        shown = true;
    }
}

bool HeldItem::wantEat(bool down, double nowMs) {
    nowMs_ = nowMs;
    const bool pressed = down && !eatWasDown_;
    eatWasDown_ = down;
    if (!down) eatChain_ = false;
    if (!holdingFood()) {
        eating_ = false;
        eatChain_ = false;
        return false;
    }
    if (!eating_) {
        // A FRESH PRESS STARTS ONE -- or, with the button still held after
        // a swallow, the next mouthful (see eatChain_).
        if (!pressed && !eatChain_) return false;
        eating_ = true;
        eatT0_ = nowMs;
        bitNow_ = true;   // the caller's cue to play the chew -- see bitNow
        return false;
    }
    if (nowMs - eatT0_ < double(kEatMs)) return false;
    // ...AND IT IS SWALLOWED. One from the stack, and the clock is reset
    // rather than left finished, or holding the button would eat the whole
    // stack in one press.
    eating_ = false;
    eatChain_ = true;   // still held: the next bite follows -- see eatChain_
    consumeSelected();
    return true;
}

bool HeldItem::retuneArrow(World &world, const ArrowOffset &off) {
    // THE BOW, NOT WHATEVER IS IN THE HAND. This asked the SELECTED tool at
    // first, which is right whenever the panel is showing the rows -- they
    // only appear with a bow held -- and silently wrong everywhere else.
    // --arrow-pos applies at load, and at load the hand holds the axe, so
    // the whole thing returned false and did nothing without saying so.
    // The arrow belongs to the bow however the request arrived.
    int bi = -1;
    for (size_t i = 0; i < tools_.size(); ++i)
        if (tools_[i].bow) {
            bi = int(i);
            break;
        }
    if (bi < 0) return false;
    Tool &t = tools_[size_t(bi)];
    std::string err;
    const BowStrip strip = parseBowStrip(t.path, &err, off);
    if (!strip.ok() || strip.frames != bowFrames_) {
        std::fprintf(stderr, "v2: bow %s: %s -- arrow not moved\n", t.path.c_str(),
                     err.empty() ? "the strip changed shape" : err.c_str());
        return false;
    }
    if (int(t.models.size()) < strip.frames * 2) return false;
    for (int f = 0; f < strip.frames; ++f) {
        world.replaceHeldVox(t.models[size_t(f)], strip.withArrow[size_t(f)],
                             t.path + " (nocked)", &t.sx, &t.sy, &t.sz);
        world.replaceHeldVox(t.models[size_t(strip.frames + f)], strip.bowOnly[size_t(f)],
                             t.path + " (bare)", &t.sx, &t.sy, &t.sz);
    }
    arrow_ = off;
    return true;
}

bool HeldItem::reloadDone() {
    if (!reloading_) return false;
    for (;;) {
        const double ms = double(reloadPhaseMs());
        if (ms > 0.0 && nowMs_ - reloadT0_ < ms) return false;
        reloadT0_ += ms;
        if (reloadPhase_ == RPhase::Opening) {
            reloadPhase_ = RPhase::Loading;
            continue;
        }
        if (reloadPhase_ == RPhase::Closing) {
            reloading_ = false;
            return false;
        }
        // A ROUND IS IN. Stay in Loading while there are chambers left --
        // that is the strip's loading frames playing again, from a gun that
        // is already open.
        if (--reloadLeft_ > 0) return true;
        if (reloadLeadFrames() > 0) reloadPhase_ = RPhase::Closing;
        else reloading_ = false;
        return true;
    }
}

bool HeldItem::muzzle(const V6Camera &cam, float bobPhase, float bobAmp, Vec3 *out) const {
    if (!out || !ready()) return false;
    const HeldXform hx = xform(cam, bobPhase, bobAmp);
    if (!hx.show) return false;
    const Tool &t = tools_[size_t(sel_)];
    const Vec3 colX(hx.m[0], hx.m[3], hx.m[6]);
    const Vec3 colY(hx.m[1], hx.m[4], hx.m[7]);
    const Vec3 colZ(hx.m[2], hx.m[5], hx.m[8]);
    // -- THE BARREL, NOT THE MIDDLE OF THE BOX -------------------------
    //
    // (user 2026-09-18: "the bullets seem to come from 1 voxel underneath
    // the tip of the guns point".)
    //
    // AND IT IS EXACTLY ONE VOXEL, WHICH IS THE PADDING. This used to take
    // the box's own middle -- 0.5 * sx, 0.5 * sy -- which is the right
    // point only for a model that fills its box. A gun does not: its frames
    // share a box sized to the WHOLE STRIP (see fitStrip), and the rifle's
    // is two rows deeper than the gun because the magazine drops out of the
    // bottom during the reload. So the box's middle sits a voxel below the
    // gun, and the round left from under the barrel.
    //
    // MEASURED OFF THE REST POSE INSTEAD, at load: `tipLo` and `tipHi` are
    // the centre of the first non-empty SLICE from each end of the depth
    // axis, in box voxels, with the depth of that slice's outer face. That
    // is the barrel's own tip whatever the box around it is doing, and it
    // is right for the pistol too, whose box is a row longer than the gun
    // at one end because a reload frame reaches further.
    const Vec3 base(hx.tx, hx.ty, hx.tz);
    const Vec3 a2 = base + colX * t.tipLo[0] + colY * t.tipLo[1] + colZ * t.tipLo[2];
    const Vec3 b2 = base + colX * t.tipHi[0] + colY * t.tipHi[1] + colZ * t.tipHi[2];
    const Vec3 eye(cam.pos.x, cam.pos.y, cam.pos.z);
    *out = lengthSq(a2 - eye) > lengthSq(b2 - eye) ? a2 : b2;
    return true;
}

int HeldItem::model() const {
    if (!ready()) return -1;
    // THE ONE THAT IS ON SCREEN -- see drawnTool. A tool on its way out
    // keeps its own model until it has left, which is the whole of why the
    // change of geometry is no longer something an upscaler ever sees.
    const Tool &t = tools_[size_t(drawnTool())];
    if (t.models.empty()) return t.bare;   // the empty hand's bare arm, or nothing
    // -- A FOOD SHOWS HOW MUCH OF IT IS LEFT ---------------------------
    //
    // Picked from the bite's PROGRESS rather than from a frame clock of
    // its own -- see kEatFrames for why that is the whole difference from
    // v1 here. Not eating is frame 0, which is the whole food, so this is
    // also the ordinary held model and the two can never disagree.
    if (t.food) {
        const float k = eating_ ? clampf(float((nowMs_ - eatT0_) / double(kEatMs)), 0.0f, 1.0f)
                                : 0.0f;
        const size_t f = size_t(mini(kEatFrames - 1, int(k * float(kEatFrames - 1) + 0.5f)));
        return t.models[f < t.models.size() ? f : 0];
    }
    // -- A GUN SHOWS THE MAGAZINE COMING OUT AND GOING BACK IN ---------
    //
    // STEPPED OFF THE CYCLE'S OWN CLOCK, exactly as the bow's draw is: the
    // frame is PICKED, never tweened, so nine drawn frames read as nine
    // drawn frames. `reloading_` is the whole gate -- at rest, and for any
    // tool with no strip, this falls through to models[0] like everything
    // else in the kit.
    //
    // int(k * n) RATHER THAN A ROUND, so each of the n frames owns an equal
    // slice of the cycle and the last one is on screen until the magazine
    // is actually full. Rounding would give the first and last frames half
    // a slice each, which is a reload that starts and ends on a flicker.
    if (reloading_ && t.reloadFrames > 0) {
        // THE PHASE'S OWN CLOCK, and reloadT0_ is the start of the phase
        // that is running -- so this line never has to know how many rounds
        // are left, only which third of the strip it is in.
        const size_t i = size_t(1 + reloadStrip());
        return t.models[i < t.models.size() ? i : 0];
    }
    // -- ...AND AFTER A SHOT, THE BOLT -- stepped off the recoil's clock,
    //    once, like the reload: see Tool::fireFrames --------------------
    if (t.fireFrames > 0 && fireTool_ == sel_ && nowMs_ - recoilT0_ < double(t.fireMs)) {
        const float k = clampf(float((nowMs_ - recoilT0_) / double(t.fireMs)), 0.0f, 0.999f);
        const size_t i = size_t(1 + t.reloadFrames + mini(t.fireFrames - 1, int(k * float(t.fireFrames))));
        return t.models[i < t.models.size() ? i : 0];
    }
    if (t.loopFrames > 1 && t.loopFrameMs > 0.0f)   // (the campfire's flame)
        return t.models[size_t(int64_t(nowMs_ / double(t.loopFrameMs)) % int64_t(t.loopFrames)) % t.models.size()];
    if (!t.bow || bowFrames_ <= 0) return t.models[0];

    int f = 0;
    if (drawing_) {
        const float k = float((nowMs_ - bowT0_) / double(kBowDrawMs));
        f = mini(2, int(clampf(k, 0.0f, 1.0f) * 3.0f));
    } else {
        const float e = float((nowMs_ - bowRel_) / double(kBowRelMs));
        if (e >= 0.0f && e < 1.0f)
            f = mini(bowFrames_ - 1, 3 + int(e * float(bowFrames_ - 3)));
    }
    const bool bare = loosed_ && f > 0;
    const size_t i = size_t(f) + (bare ? size_t(bowFrames_) : 0);
    return t.models[i < t.models.size() ? i : 0];
}

bool HeldItem::update(float dt, bool swingHeld, float bobAmp, bool drawHeld,
                float *draw) {
    nowMs_ += double(dt) * 1000.0;

    // -- the draw --------------------------------------------------------
    //
    // THREE MOMENTS AND NOT ONE, because the bow's voices need all three --
    // the string starts creaking when the pull begins, the creak is cut the
    // instant it is released whether or not a shaft left, and the re-nock
    // speaks when the bow settles back to rest. That is the JS engine's
    // ui/audio.js exactly: playBowStretch on the mousedown, stopBowStretch
    // on the mouseup, playBowReload from the tick that sees bowAtRest.
    // Reported as edges rather than as state so a caller cannot fire one of
    // them twice by reading it on two frames.
    bool loosedNow = false;
    drewNow_ = false;
    nockedNow_ = false;
    // -- AIMING DOWN THE SIGHTS, ON THE SAME BUTTON AS THE DRAW ----------
    //
    // Eased rather than switched: a gun that teleports to the eye reads as
    // a glitch, and every other movement in this file is a curve. 90 ms up
    // and the same down, which is about as fast as a viewmodel can travel
    // without the eye losing it -- kSwapMs is 240 and that is a change of
    // hands, a bigger thing than this.
    //
    // EXPONENTIAL, FRAME-RATE INDEPENDENT. `1 - exp(-dt/tau)` rather than a
    // fixed step per frame, or the aim is twice as fast at 120 fps as it is
    // at 60 -- which is the bug the bob amplitudes above were written to
    // avoid and it would be a shame to reintroduce it one function later.
    {
        // THE BUTTON OR THE PANEL'S TOGGLE -- see adsHold. Both mean
        // "bring it up", so they are one condition rather than two states
        // that could disagree about where the gun is.
        const bool wantAds =
            (drawHeld || adsHold) && shown && ready() && tools_[size_t(sel_)].ads;
        const float tau = 0.090f;
        const float k = 1.0f - expf(-maxf(0.0f, dt) / tau);
        ads_ += ((wantAds ? 1.0f : 0.0f) - ads_) * k;
        if (ads_ < 0.001f) ads_ = 0.0f;
        if (ads_ > 0.999f) ads_ = 1.0f;
    }
    const bool wantDraw = drawHeld && shown && holdingBow();
    if (wantDraw && !drawing_) {
        drawing_ = true;
        loosed_ = false;
        bowT0_ = nowMs_;
        drewNow_ = true;
    } else if (!wantDraw && drawing_) {
        drawing_ = false;
        bowRel_ = nowMs_;
        loosed_ = true;
        loosedNow = true;
        // HOW FAR IT WAS PULLED, and the shot is worth exactly that: the
        // JS engine's dk, clamped 0..1 over the same kBowDrawMs the frames
        // step through, so a snatched release carries less than a held one.
        if (draw) {
            const float f = clampf(float((nowMs_ - bowT0_) / double(kBowDrawMs)), 0.0f, 1.0f);
            *draw = (f * f + 2.0f * f) / 3.0f;   // (see kBowDrawMs)
        }
    }
    // Back at rest: the bow is nocked again and the arrow is on it.
    if (loosed_ && !drawing_ && nowMs_ - bowRel_ >= double(kBowRelMs)) {
        loosed_ = false;
        nockedNow_ = true;
    }

    if (shown != wasShown_) {
        // A tool that has just come into the hand rises into frame rather
        // than appearing. Also what a swap would use, when there is ever a
        // second thing to hold.
        wasShown_ = shown;
        if (shown) swapT0_ = nowMs_;
    }

    // (the bow swings too while it is not drawn -- user 2026-10-17: "let me hit with ... any hand held item")
    if (swingHeld && shown && (!holdingBow() || (!drawing_ && !loosed_)) && nowMs_ - swingStart_ >= double(kSwingMs)) {
        swingStart_ = nowMs_;
        impactAt_ = nowMs_ + double(kImpactMs);
    }

    // -- THE IDLE SWAY IS GATED, AND THE FILM IS WHY --------------------
    //
    // The JS engine's hand drifts on two slow sine waves for ever, because
    // a held arm does. Ported straight it would move the tool by a few
    // pixels EVERY frame, and this renderer accumulates: on the route
    // without reconstruction a still camera converges over a few hundred
    // samples, and a viewmodel that never stops moving is one smeared
    // across all of them -- or, if the film were invalidated for it, one
    // that stops the whole frame ever converging.
    //
    // It costs a top-level refit per frame as well now, which is cheap but
    // not free. So the sway lives only while something is already moving:
    // the walk bob, or a swing. Both come with the film being thrown away
    // anyway -- the bob moves the eye, the swing is over in 570 ms -- so
    // the sway costs nothing that was not already being paid. Stand still
    // and the tool settles, which is exactly the state a screenshot wants.
    const float target = maxf(bobAmp, (nowMs_ - swingStart_ < double(kSwingMs) || drawing_)
                                          ? 1.0f
                                          : 0.0f);
    live_ += (target - live_) * (1.0f - expf(-6.0f * dt));

    if (impactAt_ > 0.0 && nowMs_ >= impactAt_) {
        impactAt_ = 0.0;
        swungNow_ = true;
    } else {
        swungNow_ = false;
    }
    return loosedNow;
}

auto HeldItem::xform(const V6Camera &cam, float bobPhase, float bobAmp) const -> HeldXform {
    HeldXform out;
    out.show = shown && ready();
    if (!out.show) return out;
    const Tool &tool = tools_[size_t(drawnTool())];
    // -- THE HIP POSE, OR SOMEWHERE ON THE WAY TO THE SIGHTED ONE --------
    //
    // A plain lerp of all seven numbers. The two rotations a gun uses are
    // identical between its poses so nothing here has to think about angle
    // wrap-around; if an aimable tool is ever given poses that differ in
    // yaw by more than half a turn, this is the line that would need to
    // shortest-arc them.
    HeldPose posed = tool.pose;
    if (tool.ads && ads_ > 0.0f) {
        const HeldPose &a = tool.adsPose;
        const float u = ads_;
        auto mix = [u](float from, float to) { return from + (to - from) * u; };
        posed.x = mix(tool.pose.x, a.x);
        posed.y = mix(tool.pose.y, a.y);
        posed.z = mix(tool.pose.z, a.z);
        posed.yaw = mix(tool.pose.yaw, a.yaw);
        posed.pitch = mix(tool.pose.pitch, a.pitch);
        posed.roll = mix(tool.pose.roll, a.roll);
        posed.scale = mix(tool.pose.scale, a.scale);
    }
    if (nudgeTool >= 0 && nudgeTool == drawnTool()) {   // the rod's cast, the spear's throw -- see nudgeTool
        posed.x += nudgeX;
        posed.y += nudgeY;
        posed.z += nudgeZ;
        posed.pitch += nudgePitch;
    }
    const HeldPose &pose = posed;
    // AND THE HAND GOES STILL WHILE IT IS UP. The stride bob and the idle
    // breath are what make a carried thing read as carried; down the sights
    // they read as a wobble you cannot aim through. Damped to a sixth
    // rather than to nothing, so the gun is steady without being welded to
    // the screen.
    const float steady = 1.0f - 0.85f * ads_;
    bobAmp *= steady;

    // -- the swing ------------------------------------------------------
    //
    // WINDUP raises the tool up and back over the first 35%; the STRIKE
    // slams it down to the middle of the screen over the next 20%,
    // accelerating; then it eases back to rest across the remaining 45%.
    // Smoothstep in, quadratic through the blow, smoothstep out.
    const float t = float((nowMs_ - swingStart_) / double(kSwingMs));
    float wind = 0.0f, chop = 0.0f;
    if (t < 1.0f) {
        if (t < 0.35f) {
            const float k = t / 0.35f;
            wind = k * k * (3.0f - 2.0f * k);
        } else if (t < 0.55f) {
            const float k = (t - 0.35f) / 0.2f;
            wind = 1.0f - k;
            chop = k * k;
        } else {
            const float k = (t - 0.55f) / 0.45f;
            chop = 1.0f - k * k * (3.0f - 2.0f * k);
        }
    }

    // The windup tips the head back and up; the strike drives it down and
    // forward, and drags the anchor most of the way to the screen centre.
    float swPitch = -0.9f * wind + 1.35f * chop;
    float hx = pose.x * (1.0f + 0.06f * wind - 0.85f * chop);
    float hy = pose.y + 0.22f * wind - 0.18f * chop;
    float hz = pose.z - 0.05f * wind + 0.18f * chop;

    // -- ...AND THE RECOIL, WHICH IS A THIRD CURVE ON THE SAME THREE -----
    //
    // (user 2026-09-17: "give the gun recoil when it shoots".)
    //
    // SHARP OUT, SLOW BACK, which is the whole of what recoil looks like:
    // the gun is thrown back and up in kRecoilOutS -- about two frames, so
    // it reads as an impulse rather than a movement -- and then eases home
    // over five times that. A symmetric curve reads as a bounce, which is
    // the swap's job and not this one.
    //
    // IT RIDES ON TOP OF THE SWING rather than replacing it, because the
    // two are independent: nothing stops a tool being swung and fired, and
    // if anything ever is, adding the two displacements is the answer that
    // does not need a rule.
    //
    // THE PITCH IS THE PART YOU SEE. Moving the anchor alone slides the gun
    // about the screen; tipping its nose up is what reads as a gun going
    // off, and it is one term because swPitch is already in the rotation
    // below.
    {
        const float rt = float(nowMs_ - recoilT0_) * 0.001f;
        if (rt >= 0.0f && rt < kRecoilOutS + kRecoilBackS) {
            const float env = rt < kRecoilOutS
                                  ? rt / kRecoilOutS
                                  : 1.0f - (rt - kRecoilOutS) / kRecoilBackS;
            const float e = env * env * (3.0f - 2.0f * env);   // smooth both ends
            hz -= kRecoilBackVox * e;   // back toward the eye
            hy += kRecoilUpVox * e;     // ...and up
            swPitch -= kRecoilPitch * e;
        }
    }

    // -- the swap, which bounces -----------------------------------------
    // See kSwapW: this is the spring's step response, and the sign is what
    // makes it a bounce rather than a rise -- the term is SUBTRACTED, so
    // x(t) crossing zero carries the pose up past where it rests before it
    // comes back down onto it.
    const float swapT = float(nowMs_ - swapT0_) * 0.001f;
    float swapF = 0.0f;
    // ...AND NOT BEFORE IT STARTS. armSwap puts this clock in the FUTURE by
    // the length of the drop, so swapT is negative for every frame of it --
    // and the spring's exp(-zeta*w*t) is exp(+...) there, which does not
    // taper off, it detonates. The drop owns those frames; the bounce takes
    // over at zero.
    if (swapT >= 0.0f && swapT < kSwapSettleMs * 0.001f) {
        const float wd = kSwapW * sqrtf(1.0f - kSwapZeta * kSwapZeta);
        swapF = expf(-kSwapZeta * kSwapW * swapT) *
                (cosf(wd * swapT) + (kSwapZeta * kSwapW / wd) * sinf(wd * swapT));
    }
    // TWICE THE TRAVEL (user 2026-09-07: "double the switch bounce
    // depth"). 0.62 -> 1.24, and the overshoot doubles with it because the
    // spring's shape is a ratio -- z alone decides how far past the pose it
    // goes, as a FRACTION of the drop, so scaling the drop scales the whole
    // movement and the bounce keeps its proportions rather than becoming a
    // deeper dip with the same little hop on the end.
    // DOUBLED AGAIN (user 2026-09-07). 0.62 -> 1.24 -> 2.48. The spring's
    // shape is untouched by this: z alone sets how far past the pose it
    // rides, as a fraction of the drop, so the whole movement scales and
    // the overshoot keeps its proportion of it.
    hy -= 2.48f * swapF;
    // -- ...AND THE OTHER HALF OF IT, WHICH IS THE TOOL LEAVING ---------
    //
    // See kSwapOutMs. EASED IN rather than linear: a tool that starts
    // falling at full speed reads as dropped, and what this is animating is
    // a hand being lowered. k*k is the first half of the same smoothstep
    // the rest of this file uses and is the right half -- it leaves slowly
    // and is moving fastest as it goes off the bottom, where nothing can
    // see it stop.
    const float outK = swapOutK();
    float outDrop = outK >= 0.0f ? outK * outK : 0.0f;
    // ...OR THE MENU'S HAND STEPPING ASIDE FOR WHAT FLIES INTO IT (user 2026-12-03: "when the player picks up an item and
    // the hand held item smoothly goes to the hand (like from the barrel for example) have the hand smoothly retract from
    // the screen instead of instantly dissapearing"): tickCraft lowers the empty arm (or the hammer) over the item's
    // flight, so it is already off the bottom when the item lands -- and stays there through the swap's own drop
    if (gHeldRetractTool >= 0 && drawnTool() == gHeldRetractTool) outDrop = maxf(outDrop, gHeldRetractK);
    hy -= kSwapOutVox * outDrop;
    // The forward part does NOT overshoot -- only the lift does. A tool that
    // also swung toward the camera and back read as being shoved rather than
    // bounced, and the ask was for one of those. maxf clips the spring's
    // negative half without changing the half that rises.
    hz -= 0.40f * maxf(0.0f, swapF);

    // -- the bob and the breath -----------------------------------------
    //
    // THE BOB AMPLITUDES ARE DOUBLED, and it is the same correction
    // player.h already made to the camera's own bob for the same reason:
    // this engine walks at twice the JS engine's speed, so the bob was
    // halved in RATE to keep it a gait rather than a tremor, and the swing
    // has to double to cover the same ground over that longer stride. The
    // two are read off the same bobPhase, so the head and the hand cannot
    // drift apart.
    //
    // DOUBLED AGAIN, BOB AND BREATH BOTH (user 2026-09-08: "double the
    // movement of the hand items, double the motion sway"). Every
    // amplitude on these two lines is twice what it was -- 0.150 -> 0.300
    // and 0.056 -> 0.112 on the stride, and the four breathing terms with
    // them -- which is how the JS engine has always taken this ask too:
    // its own comment beside the same four numbers reads "idle breathing
    // sway (tripled)". Scaling the constants is the whole change, because
    // the SHAPE is in the phases and the periods and none of those move.
    //
    // The breath is still gated on live_ and the stride still on bobAmp,
    // so a tool held still is held still and a screenshot still converges
    // -- see the note above on why that gate exists at all. This makes the
    // movement bigger, not more frequent and not more often.
    //
    // ...AND THE WHOLE OF IT IS SCALED BY `sway` -- see the member. The
    // constants below stay the 1.0 reference, so what is written here is
    // still the tuned shape and the gain says how much of it is used.
    const float ms = float(nowMs_);
    hx += (sinf(bobPhase) * 0.300f * bobAmp +
           (sinf(ms * 0.0013f) * 0.0138f + sinf(ms * 0.00073f + 1.7f) * 0.0078f) *
               live_) *
          sway * steady;
    hy += (-fabsf(cosf(bobPhase)) * 0.112f * bobAmp +
           (sinf(ms * 0.0017f + 0.9f) * 0.0138f + sinf(ms * 0.00091f) * 0.0072f) *
               live_) *
          sway * steady;

    // -- the three axes, in CAMERA space --------------------------------
    //
    // R = Rx(pitch) . Ry(yaw) . Rz(roll), pitch OUTERMOST -- which puts the
    // gimbal singularity at yaw +-90 degrees, a long way from any pose
    // anyone has tuned, so all three sliders stay independent.
    const float cy = cosf(pose.yaw), sy = sinf(pose.yaw);
    const float cp = cosf(pose.pitch + swPitch), sp = sinf(pose.pitch + swPitch);
    const float cr = cosf(pose.roll), sr = sinf(pose.roll);
    const Vec3 ax(cr * cy, sr * cp + cr * sy * sp, sr * sp - cr * sy * cp);
    const Vec3 ay(-sr * cy, cr * cp - sr * sy * sp, cr * sp + sr * sy * cp);
    const Vec3 az(sy, -cy * sp, cy * cp);

    // -- into this renderer's units ------------------------------------
    // NO FIELD-OF-VIEW TERM ANYWHERE. See the note over HeldPose: this is a
    // real object at the world's own voxel size, so neither where it is nor
    // how big it is depends on the lens.
    const Vec3 anchor(hx * VOXEL_M, hy * VOXEL_M, hz * VOXEL_M);
    const float voxel = pose.scale * VOXEL_M;

    // -- camera space to world ------------------------------------------
    //
    // The pose is expressed against the camera's own axes; the structure is
    // in the world. This is the one place the two meet, and it is a change
    // of basis and nothing more -- the camera's three vectors are
    // orthonormal, so no inverse and no transpose are involved.
    const Vec3 cu(cam.u.x, cam.u.y, cam.u.z);
    const Vec3 cv(cam.v.x, cam.v.y, cam.v.z);
    const Vec3 cw(cam.w.x, cam.w.y, cam.w.z);
    const float iz = 1.0f / maxf(1.0f, viewZoom);   // the zoom undone across the screen -- see viewZoom
    auto toWorldDir = [&](const Vec3 &v) { return cu * (v.x * iz) + cv * (v.y * iz) + cw * v.z; };

    // THE MODEL'S AXES ARE NOT THE POSE'S, and this is the swap that has to
    // happen exactly once. scene/vox.h's toWorld() gives a y-up grid --
    // local x is the model's width, y its HEIGHT, z its depth -- while the
    // pose was authored against the .vox file's own z-up axes, where the
    // second is depth and the third is height. So the instance's second
    // column is the pose's THIRD axis and vice versa. Get it the other way
    // round and the axe lies on its side, which is the failure scene/vox.h
    // warns about in its own header.
    const Vec3 colX = toWorldDir(ax) * voxel;  // width
    const Vec3 colY = toWorldDir(az) * voxel;  // height
    const Vec3 colZ = toWorldDir(ay) * voxel;  // depth

    out.m[0] = colX.x; out.m[1] = colY.x; out.m[2] = colZ.x;
    out.m[3] = colX.y; out.m[4] = colY.y; out.m[5] = colZ.y;
    out.m[6] = colX.z; out.m[7] = colY.z; out.m[8] = colZ.z;

    // The mesh runs from its own (0,0,0) corner, and the pose names the
    // CENTRE of the box, so the translation is the centre less half the
    // model carried down its own three axes.
    out.cam = anchor;
    const Vec3 eye(cam.pos.x, cam.pos.y, cam.pos.z);
    const Vec3 centre = eye + toWorldDir(anchor);
    // (the ANCHOR, not always the box's middle -- see Tool::anchor)
    const float ax0 = tool.anchor[0] >= 0.0f ? tool.anchor[0] : 0.5f * float(tool.sx);
    const float ay0 = tool.anchor[1] >= 0.0f ? tool.anchor[1] : 0.5f * float(tool.sy);
    const float az0 = tool.anchor[2] >= 0.0f ? tool.anchor[2] : 0.5f * float(tool.sz);
    const Vec3 corner = centre - (colX * ax0 + colY * ay0 + colZ * az0);
    out.tx = corner.x;
    out.ty = corner.y;
    out.tz = corner.z;
    return out;
}

auto HeldItem::offHandXform(const V6Camera &cam, float bobPhase, float bobAmp, const HeldPose &pose, int sx, int sy,
                            int sz) const -> HeldXform {
    HeldXform out;
    out.show = true;
    // the right hand's bob and breath (see xform), the stride mirrored so the two hands swing against each other
    const float ms = float(nowMs_);
    const float hx = pose.x + (-sinf(bobPhase) * 0.300f * bobAmp +
                               (sinf(ms * 0.0011f + 0.4f) * 0.0138f + sinf(ms * 0.00067f + 2.3f) * 0.0078f) * live_) *
                                  sway;
    const float hy = pose.y + (-fabsf(cosf(bobPhase)) * 0.112f * bobAmp +
                               (sinf(ms * 0.0015f + 2.1f) * 0.0138f + sinf(ms * 0.00083f) * 0.0072f) * live_) *
                                  sway;
    const float hz = pose.z;
    const float cy = cosf(pose.yaw), sy0 = sinf(pose.yaw);
    const float cp = cosf(pose.pitch), sp = sinf(pose.pitch);
    const float cr = cosf(pose.roll), sr = sinf(pose.roll);
    const Vec3 ax(cr * cy, sr * cp + cr * sy0 * sp, sr * sp - cr * sy0 * cp);
    const Vec3 ay(-sr * cy, cr * cp - sr * sy0 * sp, cr * sp + sr * sy0 * cp);
    const Vec3 az(sy0, -cy * sp, cy * cp);
    const Vec3 anchor(hx * VOXEL_M, hy * VOXEL_M, hz * VOXEL_M);
    const float voxel = pose.scale * VOXEL_M;
    const Vec3 cu(cam.u.x, cam.u.y, cam.u.z);
    const Vec3 cv(cam.v.x, cam.v.y, cam.v.z);
    const Vec3 cw(cam.w.x, cam.w.y, cam.w.z);
    const float iz = 1.0f / maxf(1.0f, viewZoom);
    auto toWorldDir = [&](const Vec3 &v) { return cu * (v.x * iz) + cv * (v.y * iz) + cw * v.z; };
    // the model's y is the pose's third axis -- see xform
    const Vec3 colX = toWorldDir(ax) * voxel;
    const Vec3 colY = toWorldDir(az) * voxel;
    const Vec3 colZ = toWorldDir(ay) * voxel;
    out.m[0] = colX.x; out.m[1] = colY.x; out.m[2] = colZ.x;
    out.m[3] = colX.y; out.m[4] = colY.y; out.m[5] = colZ.y;
    out.m[6] = colX.z; out.m[7] = colY.z; out.m[8] = colZ.z;
    out.cam = anchor;
    const Vec3 eye(cam.pos.x, cam.pos.y, cam.pos.z);
    const Vec3 corner = eye + toWorldDir(anchor) -
                        (colX * (0.5f * float(sx)) + colY * (0.5f * float(sy)) + colZ * (0.5f * float(sz)));
    out.tx = corner.x;
    out.ty = corner.y;
    out.tz = corner.z;
    return out;
}

}  // namespace v2
