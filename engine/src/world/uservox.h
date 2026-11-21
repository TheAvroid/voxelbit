// =====================================================================================================================
// THE USER'S OWN SMALL MODELS, READ ONCE (user 2026-11-20: "use my pinecone.vox and put them in the pine trees as well as
// the forest floor under trees" + "add sticks under the trees"): game/assets/decoration/pinecone.vox (3 x 3 x 5, the tip
// at z 0, the stalk at z 4, seven browns), stick_1.vox and stick_2.vox (flat twigs with a few needles). The floor's cones
// and sticks (understorygen) and the cones hung in the pines (pinegen's pgHangCones) are all stamped from these, so an
// edit to the .vox shows on the next start. Missing, the cone falls back to its own layout as drawn (the file's 13 voxels)
// and a stick to a plain 6-voxel twig. Thread-safe (pinegen grows its trees on every core).
// =====================================================================================================================
#pragma once

#include <array>
#include <string>

#include "core/assetroot.h"
#include "voxel/vox.h"

namespace v2 {
namespace uservox {

// (+ the apple, 2026-11-20 -- user: "scatter the apple.vox around the pine forest... make it somewhat rare though" + "put
//  them on the ground... not in trees": game/assets/decoration/apple.vox, copied from source/wip/culinary -- its scene's
//  frame 0, the whole apple (3 x 3 x 5, red, a brown stalk) with its green leaf beside the stalk; frames 1-2 are bitten)
enum Which : int { kPinecone = 0, kStick1 = 1, kStick2 = 2, kApple = 3, kCount = 4 };

namespace detail {
inline VoxModel fallback(int which) {
    VoxModel m;
    if (which == kPinecone) {
        m.sx = m.sy = 3, m.sz = 5;
        m.m.assign(45, 0);
        const uint8_t browns[7][3] = {{140, 104, 68}, {134, 99, 64}, {127, 94, 61}, {121, 89, 57}, {109, 78, 50}, {102, 73, 47}, {96, 68, 43}};
        for (int i = 0; i < 7; ++i) m.pal[size_t(i)] = {browns[i][0], browns[i][1], browns[i][2], 255};
        auto set = [&](int x, int y, int z, uint8_t c) { m.m[size_t(x) + size_t(y) * 3 + size_t(z) * 9] = c; };
        set(1, 1, 0, 4), set(1, 1, 2, 3), set(1, 1, 4, 6);   // (tip, waist, stalk)
        for (int z : {1, 3}) {
            set(1, 1, z, 5);
            set(0, 1, z, 2), set(2, 1, z, 1), set(1, 0, z, 3), set(1, 2, z, 2);
        }
        return m;
    }
    if (which == kApple) {   // (a plain red ball, 3 x 3 x 3, a brown stalk on top)
        m.sx = m.sy = 3, m.sz = 4;
        m.m.assign(36, 0);
        m.pal[0] = {208, 66, 66, 255}, m.pal[1] = {143, 95, 74, 255};
        for (int z = 0; z < 3; ++z)
            for (int y = 0; y < 3; ++y)
                for (int x = 0; x < 3; ++x)
                    if ((x == 1) + (y == 1) + (z == 1) >= 2) m.m[size_t(x) + size_t(y) * 3 + size_t(z) * 9] = 1;
        m.m[size_t(1) + size_t(1) * 3 + size_t(3) * 9] = 2;
        return m;
    }
    m.sx = 6, m.sy = 1, m.sz = 1;
    m.m.assign(6, 1);
    m.pal[0] = {109, 78, 50, 255};
    return m;
}
inline VoxModel load(int which) {
    static const char *kFile[kCount] = {"pinecone.vox", "stick_1.vox", "stick_2.vox", "apple.vox"};
    VoxModel m;
    std::string err;
    // (the apple's scene is keyframed -- frame 0 whole, 1-2 bitten: composed at frame 0 alone)
    const bool byFrameWas = voxShapeByFrame();
    const int wantWas = voxWantFrame();
    if (which == kApple) voxShapeByFrame() = true, voxWantFrame() = 0;
    const bool ok = voxLoad(asset(std::string("game/assets/decoration/") + kFile[which]), &m, &err);
    voxShapeByFrame() = byFrameWas, voxWantFrame() = wantWas;
    if (ok && m.sx > 0 && m.sy > 0 && m.sz > 0 && m.m.size() == size_t(m.sx) * size_t(m.sy) * size_t(m.sz))
        return m;
    return fallback(which);
}
}  // namespace detail

inline const VoxModel &get(int which) {
    static const std::array<VoxModel, kCount> all = [] {
        std::array<VoxModel, kCount> a;
        for (int i = 0; i < kCount; ++i) a[size_t(i)] = detail::load(i);
        return a;
    }();
    return all[size_t(which < 0 || which >= kCount ? 0 : which)];
}

}  // namespace uservox
}  // namespace v2
