// stonegen_probe.cpp -- GPU-free check of world/stonegen.h.
//
//   g++ -std=c++20 -O2 -Wall -I src tests/stonegen_probe.cpp -o stonegen_probe.exe
//   stonegen_probe [seed] [outdir]
//
// Generates the 26 stones, self-checks each, prints dims against the slot
// targets, voxel and colour counts, the footing, and the time; then, if an
// outdir is given, writes shaded 3/4-view contact sheets (PPM) there:
//   big.ppm    the five big stones, two sides each
//   mid.ppm    the six mid stones, two sides each
//   small.ppm  the fifteen tiny and small stones
//   close.ppm  slot 0 and slot 1 large
// Exit code is the number of stones that failed the self check.
#include "world/stonegen.h"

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

}  // namespace

int main(int argc, char **argv) {
    const uint32_t seed = argc > 1 ? uint32_t(std::strtoul(argv[1], nullptr, 0)) : 0x5173AAu;
    const std::string outDir = argc > 2 ? argv[2] : "";

    const auto t0 = std::chrono::steady_clock::now();
    std::vector<VoxModel> st = generateStones(seed);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

    // Per-slot timing (a second run, one at a time) -- also checks determinism.
    std::vector<double> slotMs(st.size(), 0);
    int nondet = 0;
    for (int k = 0; k < int(st.size()); ++k) {
        const auto a = std::chrono::steady_clock::now();
        VoxModel again = stonegen::sgGenerateOne(k, seed);
        slotMs[size_t(k)] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
        if (again.m != st[size_t(k)].m || again.sx != st[size_t(k)].sx) ++nondet;
    }

    int bad = 0;
    std::printf("stonegen seed 0x%X: %zu stones in %.0f ms (%s)\n", seed, st.size(), ms,
                nondet ? "NOT DETERMINISTIC" : "deterministic");
    std::printf("slot   dims           target         dev%%    voxels  cols  foot  baseOff  ms    hash      check\n");
    long long totalVox = 0;
    for (int k = 0; k < int(st.size()); ++k) {
        const VoxModel &m = st[size_t(k)];
        std::string why;
        const bool ok = stoneGenSelfCheck(m, &why);
        if (!ok) ++bad;
        long long vox = 0, base = 0, maxL = 0;
        double bx = 0, by = 0;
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
                    if (z == 0) { bx += x + 0.5; by += y + 0.5; }
                }
            if (z == 0) base = c;
            maxL = std::max(maxL, c);
            vox += c;
        }
        totalVox += vox;
        const int *t = stonegen::kSgTarget[k];
        const double dev = std::max({std::fabs(m.sx - t[0]) / double(t[0]), std::fabs(m.sy - t[1]) / double(t[1]),
                                     std::fabs(m.sz - t[2]) / double(t[2])}) * 100.0;
        const double offx = base ? bx / base - 0.5 * m.sx : 0, offy = base ? by / base - 0.5 * m.sy : 0;
        uint32_t hash = 2166136261u;
        for (uint8_t v : m.m) hash = (hash ^ v) * 16777619u;
        std::printf("%4d  %3dx%3dx%3d    %3dx%3dx%3d   %5.1f  %8lld  %4d  %.2f  %4.1f,%4.1f %6.0f  %08X  %s%s\n", k, m.sx, m.sy,
                    m.sz, t[0], t[1], t[2], dev, vox, cols, maxL ? double(base) / maxL : 0.0, offx, offy,
                    slotMs[size_t(k)], hash, ok ? "ok" : "FAIL: ", ok ? "" : why.c_str());
    }
    std::printf("total voxels %lld\n", totalVox);
    {
        // The loader helpers: a bare copy still passes, the band is six-plus.
        size_t moss = 0;
        for (const VoxModel &m : st) {
            VoxModel bare = m;
            moss += stoneGenStripMoss(&bare);
            std::string why;
            if (!stoneGenSelfCheck(bare, &why)) { ++bad; std::printf("bare copy FAIL: %s\n", why.c_str()); }
        }
        std::printf("stripMoss repainted %zu voxels over 26 stones; stone band has %zu colours\n", moss,
                    stoneGenBandColours().size());
    }

    if (!outDir.empty()) {
        {
            Image img(5 * 400, 2 * 400);
            for (int k = 0; k < 5; ++k) {
                renderTile(st[size_t(k)], img, k * 400, 0, 400, 35.0f, 28.0f);
                renderTile(st[size_t(k)], img, k * 400, 400, 400, 215.0f, 28.0f);
            }
            img.save(outDir + "/big.ppm");
        }
        {
            Image img(6 * 320, 2 * 320);
            for (int k = 0; k < 6; ++k) {
                renderTile(st[size_t(5 + k)], img, k * 320, 0, 320, 35.0f, 28.0f);
                renderTile(st[size_t(5 + k)], img, k * 320, 320, 320, 215.0f, 28.0f);
            }
            img.save(outDir + "/mid.ppm");
        }
        {
            Image img(5 * 240, 3 * 240);
            for (int k = 0; k < 15; ++k)
                renderTile(st[size_t(11 + k)], img, (k % 5) * 240, (k / 5) * 240, 240, 35.0f, 25.0f);
            img.save(outDir + "/small.ppm");
        }
        {
            Image img(2 * 900, 900);
            renderTile(st[0], img, 0, 0, 900, 35.0f, 22.0f);
            renderTile(st[1], img, 900, 0, 900, 100.0f, 35.0f);
            img.save(outDir + "/close.ppm");
        }
        std::printf("previews written to %s\n", outDir.c_str());
    }
    return bad;
}
