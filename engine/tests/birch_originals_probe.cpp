// ---------------------------------------------------------------------------
// birch_originals_probe.cpp -- measure the sixteen hand-made birches so a
// generator can be styled on them (user 2026-09-27: "build a birch generator
// styled on my 16 originals"). GPU-free.
//
//   g++ -std=c++20 -O2 -I src tests/birch_originals_probe.cpp -o build/probe/birch_originals_probe.exe
//   ./build/probe/birch_originals_probe.exe <birch_trees dir> <out dir>
//
// Per model: box, colour census (top colours with counts and whether they are
// bark or leaf by where they sit), stems at the root, trunk width, where the
// crown starts, the crown's radius by height, leaf fill of its hull, and how
// leaves clump (mean leaf neighbours). Writes side views (two axes) as PPM.
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "voxel/vox.h"

using namespace v2;

struct Img {
    int w, h;
    std::vector<uint8_t> p;
    Img(int W, int H) : w(W), h(H), p(size_t(W) * H * 3, 0) {
        for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) set(x, y, 150 + 60 * y / H, 185 + 45 * y / H, 235);
    }
    void set(int x, int y, int r, int g, int b) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        const size_t o = (size_t(y) * w + x) * 3;
        p[o] = uint8_t(r), p[o + 1] = uint8_t(g), p[o + 2] = uint8_t(b);
    }
    void save(const std::string &path) const {
        FILE *f = std::fopen(path.c_str(), "wb");
        if (!f) return;
        std::fprintf(f, "P6 %d %d 255\n", w, h);
        std::fwrite(p.data(), 1, p.size(), f);
        std::fclose(f);
    }
};

// .vox is z-up: at(x, y, z) with z the height.
void render(Img &im, const VoxModel &m, int axis, int ox, int ground) {
    const int W = axis == 0 ? m.sx : m.sy, D = axis == 0 ? m.sy : m.sx;
    for (int z = 0; z < m.sz; ++z)
        for (int u = 0; u < W; ++u)
            for (int d = 0; d < D; ++d) {
                const uint8_t c = axis == 0 ? m.at(u, d, z) : m.at(d, u, z);
                if (!c) continue;
                const auto &pc = m.pal[c - 1];
                const float k = 1.0f - 0.35f * float(d) / float(std::max(1, D));
                im.set(ox + u, ground - z, int(pc[0] * k), int(pc[1] * k), int(pc[2] * k));
                break;
            }
}

int main(int argc, char **argv) {
    const std::string dir = argc > 1 ? argv[1] : "C:/voxelbit/game/assets/foilage/birch_trees";
    const std::string out = argc > 2 ? argv[2] : ".";
    std::vector<VoxModel> ms;
    for (int i = 1; i <= 16; ++i) {
        std::vector<VoxModel> v;
        std::string err;
        if (!voxLoadAll(dir + "/" + std::to_string(i) + ".vox", &v, &err) || v.empty()) {
            std::printf("%d.vox: %s\n", i, err.c_str());
            return 1;
        }
        ms.push_back(v[0]);
    }
    // Colour census across all sixteen, with a bark/leaf vote by neighbourhood:
    // a colour whose voxels sit in the lowest 40% of the model and in a thin
    // vertical run is bark; otherwise leaf.
    std::map<uint32_t, long> all;
    for (int i = 0; i < 16; ++i) {
        const VoxModel &m = ms[size_t(i)];
        std::map<uint32_t, long> col;
        long n = 0;
        for (int z = 0; z < m.sz; ++z)
            for (int y = 0; y < m.sy; ++y)
                for (int x = 0; x < m.sx; ++x) {
                    const uint8_t c = m.at(x, y, z);
                    if (!c) continue;
                    const auto &pc = m.pal[c - 1];
                    const uint32_t key = (uint32_t(pc[0]) << 16) | (uint32_t(pc[1]) << 8) | pc[2];
                    ++col[key];
                    ++all[key];
                    ++n;
                }
        // Leaf = green-dominant colour.
        auto isLeaf = [](uint32_t k) {
            const int r = int(k >> 16) & 255, g = int(k >> 8) & 255, b = int(k) & 255;
            return g > r + 8 && g > b + 8;
        };
        long leaf = 0;
        for (auto &kv : col) if (isLeaf(kv.first)) leaf += kv.second;
        // Crown start: first z (from the bottom) where leaf voxels appear in quantity.
        int crown0 = -1;
        std::vector<int> leafAt(size_t(m.sz), 0), barkAt(size_t(m.sz), 0);
        std::vector<float> rad(size_t(m.sz), 0.0f);
        double cx = 0, cy = 0; long cn = 0;
        for (int z = 0; z < std::min(m.sz, 20); ++z)
            for (int y = 0; y < m.sy; ++y)
                for (int x = 0; x < m.sx; ++x)
                    if (m.at(x, y, z)) { cx += x; cy += y; ++cn; }
        if (cn) { cx /= cn; cy /= cn; }
        long neigh = 0, leafN = 0;
        for (int z = 0; z < m.sz; ++z)
            for (int y = 0; y < m.sy; ++y)
                for (int x = 0; x < m.sx; ++x) {
                    const uint8_t c = m.at(x, y, z);
                    if (!c) continue;
                    const auto &pc = m.pal[c - 1];
                    const uint32_t key = (uint32_t(pc[0]) << 16) | (uint32_t(pc[1]) << 8) | pc[2];
                    if (isLeaf(key)) {
                        ++leafAt[size_t(z)];
                        const float r = std::sqrt(float((x - cx) * (x - cx) + (y - cy) * (y - cy)));
                        rad[size_t(z)] = std::max(rad[size_t(z)], r);
                        int nb = 0;
                        for (int d = 0; d < 6; ++d) {
                            static const int D[6][3] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
                            if (m.at(x + D[d][0], y + D[d][1], z + D[d][2])) ++nb;
                        }
                        neigh += nb; ++leafN;
                    } else ++barkAt[size_t(z)];
                }
        for (int z = 0; z < m.sz; ++z) if (leafAt[size_t(z)] > 20) { crown0 = z; break; }
        // Stems at the root: 4-connected components of solid in layer z = 2.
        int stems = 0; int trunkW = 0;
        {
            const int z = std::min(2, m.sz - 1);
            std::vector<uint8_t> seen(size_t(m.sx) * m.sy, 0);
            for (int y = 0; y < m.sy; ++y)
                for (int x = 0; x < m.sx; ++x) {
                    if (!m.at(x, y, z) || seen[size_t(y) * m.sx + x]) continue;
                    ++stems;
                    std::vector<std::pair<int,int>> st{{x, y}}; seen[size_t(y) * m.sx + x] = 1; int area = 0;
                    while (!st.empty()) {
                        auto [a, b] = st.back(); st.pop_back(); ++area;
                        const int nx[4] = {a+1,a-1,a,a}, ny[4] = {b,b,b+1,b-1};
                        for (int k = 0; k < 4; ++k) {
                            if (nx[k] < 0 || ny[k] < 0 || nx[k] >= m.sx || ny[k] >= m.sy) continue;
                            if (!m.at(nx[k], ny[k], z) || seen[size_t(ny[k]) * m.sx + nx[k]]) continue;
                            seen[size_t(ny[k]) * m.sx + nx[k]] = 1; st.push_back({nx[k], ny[k]});
                        }
                    }
                    trunkW = std::max(trunkW, int(std::lround(std::sqrt(double(area)))));
                }
        }
        std::printf("%2d.vox  %3d x %3d x %3d  (%.1f m)  voxels %6ld  leaf %4.1f%%  stems@root %d  trunk ~%d vox  crown from %3d (%.0f%%)  leaf nbrs %.2f\n",
                    i + 1, m.sx, m.sy, m.sz, m.sz * 0.1, n, 100.0 * leaf / std::max(1L, n), stems, trunkW, crown0,
                    100.0 * crown0 / std::max(1, m.sz), leafN ? double(neigh) / leafN : 0.0);
        std::printf("        crown radius by height (every 10%%):");
        for (int q = 0; q <= 10; ++q) {
            const int z = std::min(m.sz - 1, q * m.sz / 10);
            float r = 0; for (int dz = -3; dz <= 3; ++dz) { const int zz = z + dz; if (zz >= 0 && zz < m.sz) r = std::max(r, rad[size_t(zz)]); }
            std::printf(" %3.0f", r);
        }
        std::printf("\n");
    }
    std::printf("\ncolour census (all 16), top 24:\n");
    std::vector<std::pair<long, uint32_t>> v;
    for (auto &kv : all) v.push_back({kv.second, kv.first});
    std::sort(v.rbegin(), v.rend());
    for (size_t k = 0; k < v.size() && k < 24; ++k)
        std::printf("  #%06X  %8ld\n", v[k].second, v[k].first);
    std::printf("  (%zu distinct colours)\n", v.size());
    // Side views: 8 per image, both axes.
    for (int half = 0; half < 2; ++half)
        for (int axis = 0; axis < 2; ++axis) {
            int W = 20, H = 0;
            for (int i = half * 8; i < half * 8 + 8; ++i) { W += (axis == 0 ? ms[size_t(i)].sx : ms[size_t(i)].sy) + 20; H = std::max(H, ms[size_t(i)].sz); }
            Img im(W, H + 20);
            int ox = 20;
            for (int i = half * 8; i < half * 8 + 8; ++i) {
                render(im, ms[size_t(i)], axis, ox, H + 10);
                ox += (axis == 0 ? ms[size_t(i)].sx : ms[size_t(i)].sy) + 20;
            }
            im.save(out + "/birch_orig_" + std::to_string(half) + (axis ? "_front" : "_side") + ".ppm");
        }
    return 0;
}
