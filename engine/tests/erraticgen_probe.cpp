// erraticgen_probe.cpp -- GPU-free check of world/erraticgen.h (the Kettle
// Moraine's glacial erratics) against stonegen's contract, and a before/after
// proof that the granite stones did not move.
//
//   g++ -std=c++20 -O2 -Wall -Wextra -Wshadow -I src tests/erraticgen_probe.cpp -o erraticgen_probe.exe
//   erraticgen_probe [seed] [outdir]
//
// Generates the 26 erratics, self-checks each (stoneGenSelfCheck), prints dims
// against the slot targets, kind, main lithology, colours, the footing and the
// time; counts the distinct colours the set uses and how many of them are NEW
// to the shared table (farther than Palette::kModelMatch = 16 from every one of
// stonegen's eighteen). With an outdir, writes 3/4-view contact sheets with the
// BURIED part cut off (what the player sees): erratic_big.ppm, erratic_mid.ppm,
// erratic_small.ppm. The renderer is stonegen_probe's.
#include "world/erraticgen.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace v2;

namespace {

struct V3 { float x, y, z; };
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 norm(V3 a) { const float l = std::sqrt(dot(a, a)); return a * (1.0f / l); }

bool solidAt(const VoxModel &m, int x, int y, int z) { return m.at(x, y, z) != 0; }

// DDA through the model's box. Returns the hit voxel and the entry axis.
bool trace(const VoxModel &m, V3 o, V3 d, float &tHit, int &axis, int *vox) {
    const float o3[3] = {o.x, o.y, o.z}, d3[3] = {d.x, d.y, d.z};
    const int sz3[3] = {m.sx, m.sy, m.sz};
    float t0 = 0, t1 = 1e30f;
    int ent = 2;
    for (int i = 0; i < 3; ++i) {
        if (std::fabs(d3[i]) < 1e-9f) {
            if (o3[i] < 0 || o3[i] > float(sz3[i])) return false;
            continue;
        }
        float ta = (0 - o3[i]) / d3[i], tb = (float(sz3[i]) - o3[i]) / d3[i];
        if (ta > tb) std::swap(ta, tb);
        if (ta > t0) { t0 = ta; ent = i; }
        t1 = std::min(t1, tb);
    }
    if (t0 > t1) return false;
    int ix[3], st[3];
    float tMax[3], tDel[3];
    for (int i = 0; i < 3; ++i) {
        const float p = o3[i] + d3[i] * (t0 + 1e-4f);
        ix[i] = std::clamp(int(std::floor(p)), 0, sz3[i] - 1);
        st[i] = d3[i] > 0 ? 1 : -1;
        if (std::fabs(d3[i]) < 1e-9f) { tMax[i] = 1e30f; tDel[i] = 1e30f; continue; }
        const float nb = float(ix[i] + (st[i] > 0 ? 1 : 0));
        tMax[i] = (nb - o3[i]) / d3[i];
        tDel[i] = std::fabs(1.0f / d3[i]);
    }
    float t = t0;
    axis = ent;
    for (;;) {
        if (solidAt(m, ix[0], ix[1], ix[2])) {
            tHit = t; vox[0] = ix[0]; vox[1] = ix[1]; vox[2] = ix[2];
            return true;
        }
        int a = 0;
        if (tMax[1] < tMax[a]) a = 1;
        if (tMax[2] < tMax[a]) a = 2;
        t = tMax[a];
        ix[a] += st[a];
        if (ix[a] < 0 || ix[a] >= sz3[a]) return false;
        tMax[a] += tDel[a];
        axis = a;
    }
}

float s2l(uint8_t c) { const float v = c / 255.0f; return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); }
uint8_t l2s(float v) {
    v = std::clamp(v, 0.0f, 1.0f);
    const float s = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
    return uint8_t(std::clamp(s * 255.0f + 0.5f, 0.0f, 255.0f));
}

struct Image {
    int w, h;
    std::vector<uint8_t> px;
    Image(int w_, int h_) : w(w_), h(h_), px(size_t(w_) * h_ * 3, 30) {}
    void set(int x, int y, float r, float g, float b) {
        const size_t i = (size_t(y) * w + x) * 3;
        px[i] = l2s(r); px[i + 1] = l2s(g); px[i + 2] = l2s(b);
    }
    bool save(const std::string &path) const {
        FILE *f = std::fopen(path.c_str(), "wb");
        if (!f) return false;
        std::fprintf(f, "P6\n%d %d\n255\n", w, h);
        std::fwrite(px.data(), 1, px.size(), f);
        std::fclose(f);
        return true;
    }
};

// A 3/4 view of one stone standing on a ground plane, into a tile of `img`.
void renderTile(const VoxModel &m, Image &img, int ox, int oy, int T, float azDeg, float elDeg) {
    const float az = azDeg * 0.0174533f, el = elDeg * 0.0174533f;
    const V3 d = norm(V3{-std::cos(el) * std::cos(az), -std::cos(el) * std::sin(az), -std::sin(el)});
    const V3 right = norm(cross(d, V3{0, 0, 1}));
    const V3 up = cross(right, d);
    const V3 ctr{0.5f * m.sx, 0.5f * m.sy, 0.5f * m.sz};
    float u0 = 1e30f, u1 = -1e30f, v0 = 1e30f, v1 = -1e30f;
    for (int c = 0; c < 8; ++c) {
        const V3 p{(c & 1) ? float(m.sx) : 0.f, (c & 2) ? float(m.sy) : 0.f, (c & 4) ? float(m.sz) : 0.f};
        const float u = dot(p - ctr, right), v = dot(p - ctr, up);
        u0 = std::min(u0, u); u1 = std::max(u1, u); v0 = std::min(v0, v); v1 = std::max(v1, v);
    }
    const float span = std::max(u1 - u0, v1 - v0) * 1.12f;
    const float uc = 0.5f * (u0 + u1), vc = 0.5f * (v0 + v1);
    const float laz = az + 1.1f, lel = 48.0f * 0.0174533f;
    const V3 L = norm(V3{std::cos(lel) * std::cos(laz), std::cos(lel) * std::sin(laz), std::sin(lel)});
    const float pad = 0.6f * std::max(m.sx, m.sy);
    const V3 sun{1.05f, 0.98f, 0.88f}, sky{0.30f, 0.34f, 0.42f};
    for (int py = 0; py < T; ++py)
        for (int pxl = 0; pxl < T; ++pxl) {
            const float u = uc + ((pxl + 0.5f) / T - 0.5f) * span;
            const float v = vc - ((py + 0.5f) / T - 0.5f) * span;
            const V3 o = ctr + right * u + up * v - d * 2000.0f;
            float tHit;
            int axis, vox[3];
            const bool hit = trace(m, o, d, tHit, axis, vox);
            const float tg = d.z < 0 ? (0 - o.z) / d.z : 1e30f;
            V3 col;
            if (hit && tHit <= tg + 1e-3f) {
                const float dd[3] = {d.x, d.y, d.z};
                float n3[3] = {0, 0, 0};
                n3[axis] = dd[axis] > 0 ? -1.0f : 1.0f;
                const V3 n{n3[0], n3[1], n3[2]};
                const V3 p = o + d * tHit + n * 0.01f;
                const uint8_t c = m.at(vox[0], vox[1], vox[2]);
                const auto &pc = m.pal[size_t(c - 1)];
                const V3 alb{s2l(pc[0]), s2l(pc[1]), s2l(pc[2])};
                float ndl = std::max(0.0f, dot(n, L));
                if (ndl > 0) {
                    float t2; int a2, v2[3];
                    if (trace(m, p, L, t2, a2, v2)) ndl = 0;
                }
                // AO: solids around the empty cell in front of the face.
                const int fx = vox[0] + int(n.x), fy = vox[1] + int(n.y), fz = vox[2] + int(n.z);
                int occ = 0;
                for (int a = -1; a <= 1; ++a)
                    for (int b = -1; b <= 1; ++b) {
                        int q[3] = {fx, fy, fz};
                        const int t1 = (axis + 1) % 3, t2i = (axis + 2) % 3;
                        q[t1] += a; q[t2i] += b;
                        occ += solidAt(m, q[0], q[1], q[2]);
                        if (q[2] < 0) ++occ;
                    }
                const float ao = std::max(0.35f, 1.0f - 0.085f * occ);
                const float skyw = 0.6f + 0.4f * n.z;
                col = V3{alb.x * (sun.x * ndl + sky.x * ao * skyw), alb.y * (sun.y * ndl + sky.y * ao * skyw),
                         alb.z * (sun.z * ndl + sky.z * ao * skyw)};
            } else if (tg < 1e29f) {
                const V3 p = o + d * tg;
                if (p.x < -pad || p.y < -pad || p.x > m.sx + pad || p.y > m.sy + pad) {
                    col = V3{0.12f, 0.14f, 0.18f};
                } else {
                    const V3 alb{0.10f, 0.075f, 0.05f};
                    float ndl = L.z;
                    float t2; int a2, v2[3];
                    if (trace(m, p + V3{0, 0, 0.01f}, L, t2, a2, v2)) ndl = 0;
                    const bool chk = ((int(std::floor(p.x / 10)) + int(std::floor(p.y / 10))) & 1) != 0;
                    const float k = chk ? 1.0f : 0.85f;
                    col = V3{alb.x * k * (sun.x * ndl + sky.x), alb.y * k * (sun.y * ndl + sky.y),
                             alb.z * k * (sun.z * ndl + sky.z)};
                }
            } else {
                col = V3{0.12f, 0.14f, 0.18f};
            }
            img.set(ox + pxl, oy + py, col.x, col.y, col.z);
        }
}


std::array<uint8_t, 3> m_pal_colour(const std::vector<VoxModel> &st, int e) {
    const auto &p = st.front().pal[size_t(e - 1)];
    return {p[0], p[1], p[2]};
}

// The model with its buried layers cut off, so the preview shows what stands
// above the soil (the footprint below reads as a plinth otherwise).
VoxModel aboveGround(const VoxModel &m, int sink) {
    VoxModel a = m;
    const int cut = std::min(sink, m.sz - 1);
    a.sz = m.sz - cut;
    a.m.assign(m.m.begin() + ptrdiff_t(size_t(cut) * size_t(m.sx) * size_t(m.sy)), m.m.end());
    return a;
}

}  // namespace

int main(int argc, char **argv) {
    const uint32_t seed = argc > 1 ? uint32_t(std::strtoul(argv[1], nullptr, 0)) : 0xE77A5EEDu;
    const std::string outDir = argc > 2 ? argv[2] : "";
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<VoxModel> st = generateErratics(seed);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    int nondet = 0;
    for (int k = 0; k < int(st.size()); ++k) {
        VoxModel again = erraticgen::egGenerateOne(k, seed);
        if (again.m != st[size_t(k)].m || again.sx != st[size_t(k)].sx) ++nondet;
    }
    int bad = nondet;
    std::printf("erraticgen seed 0x%X: %zu erratics in %.0f ms (%s)\n", seed, st.size(), ms,
                nondet ? "NOT DETERMINISTIC" : "deterministic");
    std::printf("slot kind             lith            dims           target        voxels  cols  foot  check\n");
    bool usedAll[256] = {};
    for (int k = 0; k < int(st.size()); ++k) {
        const VoxModel &m = st[size_t(k)];
        std::string why;
        const bool ok = stoneGenSelfCheck(m, &why);
        if (!ok) ++bad;
        long long vox = 0, base = 0, maxL = 0;
        bool used[256] = {};
        int cols = 0;
        for (int z = 0; z < m.sz; ++z) {
            long long c = 0;
            for (int y = 0; y < m.sy; ++y)
                for (int x = 0; x < m.sx; ++x) {
                    const uint8_t v = m.at(x, y, z);
                    if (!v) continue;
                    ++c;
                    if (!used[v]) { used[v] = true; ++cols; }
                    usedAll[v] = true;
                }
            if (z == 0) base = c;
            maxL = std::max(maxL, c);
            vox += c;
        }
        const int *t = stonegen::kSgTarget[k];
        std::printf("%4d %-16s %-14s  %3dx%3dx%3d    %3dx%3dx%3d  %8lld  %4d  %.2f  %s%s\n", k, erraticgen::egKindName(k),
                    erraticgen::egLithName(erraticgen::egLithologyOf(k, seed)), m.sx, m.sy, m.sz, t[0], t[1], t[2], vox, cols,
                    maxL ? double(base) / double(maxL) : 0.0, ok ? "ok" : "FAIL: ", ok ? "" : why.c_str());
    }
    // THE COLOUR COST in the shared table: every colour the set uses, and which
    // are more than kModelMatch (16, Euclidean sRGB) from all of stonegen's 18
    int distinct = 0, fresh = 0, greenDominant = 0;
    for (int e = 1; e < 256; ++e) {
        if (!usedAll[e]) continue;
        ++distinct;
        const auto c = m_pal_colour(st, e);
        if (c[1] > c[0] && c[1] > c[2]) ++greenDominant;
        float best = 1e9f;
        for (int s = 0; s < stonegen::SG_COUNT; ++s) {
            const float dr = float(c[0]) - float(stonegen::kSgPal[s][0]), dg = float(c[1]) - float(stonegen::kSgPal[s][1]),
                        db = float(c[2]) - float(stonegen::kSgPal[s][2]);
            best = std::min(best, std::sqrt(dr * dr + dg * dg + db * db));
        }
        if (best > 16.0f) {
            ++fresh;
            std::printf("  new colour %2d (%3d,%3d,%3d): %.1f from the nearest granite colour\n", e, c[0], c[1], c[2], best);
        }
    }
    std::printf("colours: %d distinct over the set, %d NEW to the shared table, %d green-dominant (all stonegen's moss/lichen)\n",
                distinct, fresh, greenDominant);

    // THE GRANITE STONES DID NOT MOVE: hash stonegen's 26 at the engine's seed
    {
        const std::vector<VoxModel> gr = generateStones(0x57035EEDu);
        uint32_t all = 2166136261u;
        for (const VoxModel &m : gr) {
            uint32_t hash = 2166136261u;
            for (uint8_t v : m.m) hash = (hash ^ v) * 16777619u;
            std::printf("%08X ", hash);
            all = (all ^ hash) * 16777619u;
        }
        std::printf("\ngranite stones at 0x57035EED: combined hash %08X\n", all);
    }

    if (!outDir.empty()) {
        std::vector<VoxModel> vis(st.size());
        for (int k = 0; k < int(st.size()); ++k) vis[size_t(k)] = aboveGround(st[size_t(k)], stonegen::sgSink(k));
        {
            Image img(5 * 400, 2 * 400);
            for (int k = 0; k < 5; ++k) {
                renderTile(vis[size_t(k)], img, k * 400, 0, 400, 35.0f, 28.0f);
                renderTile(vis[size_t(k)], img, k * 400, 400, 400, 215.0f, 28.0f);
            }
            img.save(outDir + "/erratic_big.ppm");
        }
        {
            Image img(6 * 320, 2 * 320);
            for (int k = 0; k < 6; ++k) {
                renderTile(vis[size_t(5 + k)], img, k * 320, 0, 320, 35.0f, 28.0f);
                renderTile(vis[size_t(5 + k)], img, k * 320, 320, 320, 215.0f, 28.0f);
            }
            img.save(outDir + "/erratic_mid.ppm");
        }
        {
            Image img(5 * 240, 3 * 240);
            for (int k = 0; k < 15; ++k)
                renderTile(vis[size_t(11 + k)], img, (k % 5) * 240, (k / 5) * 240, 240, 35.0f, 25.0f);
            img.save(outDir + "/erratic_small.ppm");
        }
        std::printf("previews written to %s\n", outDir.c_str());
    }
    return bad;
}
