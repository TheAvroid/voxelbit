// mammal_probe.cpp -- every deer/buck/bear clip as a contact sheet (side views),
// and the measured heights, lengths, ground contact and connectivity of each
// frame. See ai/mammalgen.h.
//
//   g++ -std=c++20 -O2 -I src tests/mammal_probe.cpp -o build/mammal_probe.exe
//   build/mammal_probe.exe OUT.rgb [species 0..2]    (prints "W H" -- raw RGB)
#include "ai/mammalgen.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

using namespace v2;
using namespace v2::mammalgen;

static int components(const VoxModel &m, int *biggest) {
    std::vector<int> lab(m.m.size(), 0);
    int n = 0, big = 0;
    std::vector<int> st;
    for (size_t i = 0; i < m.m.size(); ++i) {
        if (!m.m[i] || lab[i]) continue;
        ++n;
        int cnt = 0;
        st.push_back(int(i));
        lab[i] = n;
        while (!st.empty()) {
            const int c = st.back();
            st.pop_back();
            ++cnt;
            const int x = c % m.sx, y = (c / m.sx) % m.sy, z = c / (m.sx * m.sy);
            for (int dz = -1; dz <= 1; ++dz)
                for (int dy = -1; dy <= 1; ++dy)
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int X = x + dx, Y = y + dy, Z = z + dz;
                        if (X < 0 || Y < 0 || Z < 0 || X >= m.sx || Y >= m.sy || Z >= m.sz) continue;
                        const size_t j = size_t(X) + size_t(Y) * m.sx + size_t(Z) * m.sx * m.sy;
                        if (m.m[j] && !lab[j]) lab[j] = n, st.push_back(int(j));
                    }
        }
        big = std::max(big, cnt);
    }
    *biggest = big;
    return n;
}

int main(int argc, char **argv) {
    const int only = argc > 2 ? std::atoi(argv[2]) : -1;
    const char *names[] = {"doe", "buck", "bear", "cub", "cari", "ox", "fox", "pbear", "wal", "peng", "chk", "skunk", "squir", "rfox", "moose", "porc", "arma", "rab", "mouse", "wtdoe", "wtbuck", "wolf", "beav", "hare", "chip", "grouse"};
    const bool top = argc > 3 && argv[3][0] == 't';   // "top": looked at from above
    const char *clips[] = {"walk", "run", "idle", "graze", "drink", "alert"};
    std::vector<std::vector<VoxModel>> rows;   // one row per (species, clip)
    int maxF = 0, cw = 0, ch = 0;
    for (int s = 0; s < kSpeciesCount; ++s) {
        if (only >= 0 && s != only) continue;
        for (int c = 0; c < kClipCount; ++c) {
            const ClipSpec cs = clipSpec(Species(s), c);
            std::vector<VoxModel> row;
            float hMin = 1e9f, hMax = 0.0f;
            int badConn = 0, airborne = 0;
            for (int f = 0; f < cs.frames; ++f) {
                row.push_back(frame(Species(s), c, f));
                const VoxModel &m = row.back();
                int top = -1, bot = 1 << 20, y0 = 1 << 20, y1 = -1;
                for (int z = 0; z < m.sz; ++z)
                    for (int y = 0; y < m.sy; ++y)
                        for (int x = 0; x < m.sx; ++x)
                            if (m.at(x, y, z)) top = std::max(top, z), bot = std::min(bot, z), y0 = std::min(y0, y), y1 = std::max(y1, y);
                hMin = std::min(hMin, float(top + 1) * 0.1f), hMax = std::max(hMax, float(top + 1) * 0.1f);
                int big = 0;
                const int nc = components(m, &big);
                if (nc > 1) ++badConn;
                if (bot > 0) ++airborne;
                if (f == 0) {
                    // the withers: the top voxel over the front legs
                    int wt = -1;
                    const int wy = s == 2 ? 6 : 7;
                    for (int z = 0; z < m.sz; ++z)
                        for (int y = wy - 1; y <= wy + 1; ++y)
                            for (int x = 0; x < m.sx; ++x)
                                if (m.at(x, y, z)) wt = std::max(wt, z);
                    size_t n = 0;
                    for (auto v : m.m) n += v != 0;
                    std::printf("%-4s %-5s f0: %4zu vox, len %.1f m, top %.1f m, withers ~%.1f m, low z %d, %d parts\n",
                                names[s], clips[c], n, double(y1 - y0 + 1) * 0.1, double(top + 1) * 0.1,
                                double(wt + 1) * 0.1, bot, nc);
                }
            }
            std::printf("     %-5s %2d frames @%4.1f fps: top %.1f..%.1f m, %d frames split, %d off the ground\n",
                        clips[c], cs.frames, double(cs.fps), double(hMin), double(hMax), badConn, airborne);
            maxF = std::max(maxF, cs.frames);
            cw = std::max(cw, row[0].sy + 2), ch = std::max(ch, (top ? row[0].sx : row[0].sz) + 2);
            rows.push_back(std::move(row));
        }
    }
    if (argc < 2) return 0;
    const int S = 8;
    const int W = maxF * cw * S, H = int(rows.size()) * ch * S;
    std::vector<unsigned char> img(size_t(W) * H * 3, 235);
    auto px = [&](int X, int Y, const std::array<uint8_t, 4> &c, float sh) {
        for (int a = 0; a < S; ++a)
            for (int b = 0; b < S; ++b) {
                const int xx = X * S + a, yy = Y * S + b;
                if (xx < 0 || yy < 0 || xx >= W || yy >= H) continue;
                unsigned char *q = &img[(size_t(yy) * W + xx) * 3];
                q[0] = (unsigned char)(c[0] * sh), q[1] = (unsigned char)(c[1] * sh), q[2] = (unsigned char)(c[2] * sh);
            }
    };
    for (size_t r = 0; r < rows.size(); ++r)
        for (size_t f = 0; f < rows[r].size(); ++f) {
            const VoxModel &m = rows[r][f];
            const int ox = int(f) * cw, oy = int(r) * ch;
            if (top) {
                for (int y = 0; y < m.sy; ++y)
                    for (int x = 0; x < m.sx; ++x)
                        for (int z = m.sz - 1; z >= 0; --z)
                            if (uint8_t c = m.at(x, y, z)) {
                                px(ox + y, oy + x, m.pal[c - 1], 0.55f + 0.45f * float(z) / m.sz);
                                break;
                            }
                continue;
            }
            for (int y = 0; y < m.sy; ++y)
                for (int z = 0; z < m.sz; ++z)
                    for (int x = 0; x < m.sx; ++x)
                        if (uint8_t c = m.at(x, y, z)) {
                            px(ox + y, oy + m.sz - 1 - z, m.pal[c - 1], 1.0f - 0.45f * float(x) / m.sx);
                            break;
                        }
            for (int y = 0; y < m.sy; ++y) px(ox + y, oy + m.sz, {120, 150, 90, 255}, 1.0f);   // the ground
        }
    FILE *f = std::fopen(argv[1], "wb");
    std::fwrite(img.data(), 1, img.size(), f);
    std::fclose(f);
    std::printf("%d %d\n", W, H);
}
