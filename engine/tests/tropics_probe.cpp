// tropics_probe.cpp -- the tropics' grown life (ai/mammalgen.h): the spider
// monkey, the gorilla and silverback, the orangutan, the jaguar and the black
// panther. Every clip as a contact sheet, side view and front view, and each
// frame checked for pieces that came apart. GPU-free.
//
//   g++ -std=c++20 -O2 -I src tests/tropics_probe.cpp -o build/tropics_probe.exe
//   build/tropics_probe.exe gorilla OUT.ppm
#include "ai/mammalgen.h"

#include <cstdio>
#include <string>
#include <vector>

using namespace v2;
using namespace v2::mammalgen;

// how many 26-connected pieces; the smallest one's first voxel and colour, if more than one
static int components(const VoxModel &m, std::string *where = nullptr) {
    std::vector<int> lab(m.m.size(), 0);
    int n = 0, small = 1 << 30;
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
        if (cnt < small && where) {
            small = cnt;
            const auto &p = m.pal[size_t(m.m[i] - 1)];
            char buf[96];
            std::snprintf(buf, sizeof buf, "%d voxels at %zu,%zu,%zu rgb %d %d %d", cnt, i % size_t(m.sx), (i / size_t(m.sx)) % size_t(m.sy),
                          i / size_t(m.sx * m.sy), p[0], p[1], p[2]);
            *where = buf;
        }
    }
    return n;
}

int main(int argc, char **argv) {
    const std::string who = argc > 1 ? argv[1] : "monkey";
    const std::string out = argc > 2 ? argv[2] : who + ".ppm";
    const Species sp = who == "gorilla" ? kGorilla : who == "silverback" ? kSilverback : who == "orangutan" ? kOrangutan
                       : who == "jaguar" ? kJaguar : who == "panther" ? kPanther : who == "baby" ? kGorillaBaby : who == "crab" ? kCrab : who == "iguana" ? kIguana : who == "boar" ? kWildBoar : kSpiderMonkey;
    const char *names[kClipCount] = {"walk", "run", "idle", "eat", "drink", "alert", "climb", "swing"};
    std::vector<std::vector<VoxModel>> clips;
    int bad = 0;
    for (int c = 0; c < kClipCount; ++c) {
        const ClipSpec cs = clipSpec(sp, c);
        std::vector<VoxModel> fr;
        if (cs.frames == 0) {   // a clip this species does not have: an empty row
            clips.push_back({frame(sp, kClipWalk, 0)});
            clips.back()[0].m.assign(clips.back()[0].m.size(), 0);
            continue;
        }
        int worst = 0;
        size_t vox = 0;
        for (int f = 0; f < cs.frames; ++f) {
            fr.push_back(frame(sp, c, f));
            std::string where;
            const int pc = components(fr.back(), &where);
            if (pc > 1) std::printf("   %s frame %d: %d pieces, smallest %s\n", names[c], f, pc, where.c_str());
            worst = std::max(worst, pc);
            for (uint8_t v : fr.back().m) vox += v != 0;
        }
        std::printf("%-6s %2d frames %4.1f fps  %dx%dx%d  %5zu vox/frame  pieces max %d%s\n", names[c], cs.frames, double(cs.fps),
                    fr[0].sx, fr[0].sy, fr[0].sz, vox / std::max<size_t>(1, fr.size()), worst, worst > 1 ? "  SPLIT" : "");
        bad += worst > 1;
        clips.push_back(std::move(fr));
    }
    // the sheet: one row per clip, every other frame; side (looking along +x) over front (along +y)
    const int sx = clips[0][0].sx, sy = clips[0][0].sy, sz = clips[0][0].sz, sc = 6;
    const int cellW = (sy + sx + 6) * sc, cellH = (sz + 4) * sc, cols = 8;
    const int W = cellW * cols, H = cellH * kClipCount;
    std::vector<uint8_t> img(size_t(W) * H * 3, 236);
    for (int c = 0; c < kClipCount; ++c)
        for (int k = 0; k < cols; ++k) {
            const int f = k * int(clips[size_t(c)].size()) / cols;
            const VoxModel &m = clips[size_t(c)][size_t(f)];
            for (int view = 0; view < 2; ++view) {
                const int across = view == 0 ? m.sy : m.sx, depth = view == 0 ? m.sx : m.sy;
                const int ox = k * cellW + (view == 0 ? 0 : (sy + 3) * sc), oy = c * cellH + 2 * sc;
                for (int z = 0; z < m.sz; ++z)
                    for (int a = 0; a < across; ++a)
                        for (int d = 0; d < depth; ++d) {
                            const int x = view == 0 ? d : a, y = view == 0 ? a : d;
                            const uint8_t v = m.m[size_t(x) + size_t(y) * m.sx + size_t(z) * m.sx * m.sy];
                            if (!v) continue;
                            const auto &p = m.pal[size_t(v - 1)];
                            const float sh = 1.0f - 0.4f * float(d) / float(depth);
                            for (int py = 0; py < sc; ++py)
                                for (int px = 0; px < sc; ++px) {
                                    uint8_t *o = &img[(size_t(oy + (m.sz - 1 - z) * sc + py) * W + size_t(ox + a * sc + px)) * 3];
                                    for (int q = 0; q < 3; ++q) o[q] = uint8_t(float(p[size_t(q)]) * sh);
                                }
                            break;
                        }
            }
        }
    if (FILE *fp = std::fopen(out.c_str(), "wb")) {
        std::fprintf(fp, "P6\n%d %d\n255\n", W, H);
        std::fwrite(img.data(), 1, img.size(), fp);
        std::fclose(fp);
    }
    std::printf("%s: %dx%d; %d clips split\n", out.c_str(), W, H, bad);
    (void)sz;
    return bad ? 1 : 0;
}
