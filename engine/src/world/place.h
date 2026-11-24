// world/place.h -- THE PLACE a streamed block is of (user 2026-10-24: "change our map plan to cover colorado, not
// california" -> the Elk Mountains, elk20): the numbers that were Lake Tahoe's constants -- its peaks' snow line, its
// Great Basin desert, its home spawn, the lake in its middle -- read from <map>.vbplace beside the map's .vbdem.
//
//     # a line a key, '#' a comment
//     name      elk
//     snowline  3800          the peaks' late-season snow, m ASL (peakSnowM; V2_SNOWLINE still wins)
//     desert    0             1: LANDFIRE's Sonoran types (the east's Organ Pipe desert) are the desert (isDesertEvt)
//     lake      0             1: a lake in the middle (pickForestSpawn measures "in from the lake" toward world 0)
//     home      -3000 -9471 -121    the first session's spawn: world x, z (metres from the block's middle), yaw
//     sea       1380                an island's sea, m ASL: past the map's edge the ground stays at it -- the sea runs on
//                                   to the horizon (DemTiles::plainM), not down to a plain under the water
//     rock      redbeds       the cliff faces' rock (TraceGround.slang, gClip6.z): granite (the Sierra's, the default),
//                             redbeds (the Elks' Maroon Formation -- red mudstone and sandstone laid in beds) or rhyolite
//                             (Yellowstone's canyon walls -- lava the hot springs rotted yellow, cream and orange) or
//                             strata (the Grand Canyon's beds: every wall and bare slope under the rim takes the colour
//                             of the formation it is in, by height -- Kaibab, Coconino, Supai, Redwall ... Vishnu)
//     life      songbirds     the pine forest's life left out: only the songbirds (the flying flock, the perched
//                             cardinal / robin / blue bird / hummingbird) and the chipmunk -- no deer, bears, wolves,
//                             camels, fish, frogs, bees, butterflies or owls; the eagles stay, ravens and flies join them
//                             (the Grand Canyon, user 2026-10-30)
//     plain     877.035       past the map's edge the ground eases to this height, m ASL, not to its lowest ground (the
//                             merged canyon's river is 500 m under Tahoe's old lowest -- the horizon stays where it was)
//     canyon    20000 -10000 40000 10000 -362    THE GRAND CANYON INSIDE THIS MAP (user 2026-10-31: "merge the canyons
//                             map to the pine forest map", tools/tahoe_paste_canyon.py): its square, world x0 z0 x1 z1,
//                             how far it was moved (m: - lowered, + raised -- tahoe80S's +958 sits it on top), and the
//                             seam's feather (m, optional, 1500) -- inside it the ground, steps, sound and life are the
//                             canyon's (inCanyon), as a whole canyon place has them everywhere
//
// NO FILE = LAKE TAHOE (its blocks ship without one): 2706 m, the desert, the lake, home 2 (kHome2WorldX).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace v2 {

struct Place {
    std::string name = "tahoe";
    float snowLineAsl = 2706.0f;
    bool desert = true;
    bool lake = true;
    bool home = false;   // its own home (else app_spawn's Tahoe home 2)
    double homeX = 0.0, homeZ = 0.0;
    float homeYaw = 0.0f;
    float seaAsl = 0.0f;   // an island's sea, m ASL (hasSea says whether there is one)
    bool hasSea = false;   // ...a `sea` line at all (New York's rivers stand at -1.24 m: 0 cannot mean none, 2026-11-04)
    float plainAsl = 0.0f; // the horizon's plain (0: the map's lowest ground)
    bool canyon = false;   // the Grand Canyon laid into the map (its square, world metres, and its shift)
    double canyonX0 = 0.0, canyonZ0 = 0.0, canyonX1 = 0.0, canyonZ1 = 0.0;
    float canyonShift = 0.0f;
    float canyonFeather = 1500.0f;   // the seam's band, m (the canyon eases in over it -- the shader's canyonHere)
    int canyonWarp = 0;              // the seam WANDERS (canyonWarpM, tools/tahoe_paste_canyon.py --warp); 2: and in LOBES
                                     // (canyonLobe -- no square left to see)
    double canyonRound = 0.0;        // its corners between two seams rounded, m (canyonWeight; the canyon line's 9th number)
    // ...WARP 3: THE CANYON'S OWN SHAPE (user 2026-11-02: "more irregular like this picture"; "the land is very flat";
    // "tree patches"): <map>.vbcanyon, tools/canyon_mask.py's weights on a lattice over the square -- canyonWeight reads it
    // bilinear, as tahoe_paste_canyon.py --mask, rockmerge and TraceGround's canyonHere (gCanyonMask) do
    std::vector<float> canyonMask;
    int canyonMaskN = 0;
    double canyonMaskCell = 50.0;
    int canyonSeams = 1 | 2 | 8;     // the sides that meet the land (1 west, 2 north, 4 east, 8 south): a side on the map's
                                     // edge has no seam
    // ANTARCTICA INSIDE THE MAP (user 2026-10-31, the island prototype: "for the winter landscape, just reuse the pine
    // forest, remove the trees, add penguins and polar bears, ice spikes, etc, make it look like antartica"): its square
    // (world m), the seam's feather and sides as the canyon's -- snow over all of it (peakSnowM), the penguins and the
    // polar bears its only life (app_frame), ice spikes (TreeStream genMushrooms)
    bool arctic = false;
    double arcticX0 = 0.0, arcticZ0 = 0.0, arcticX1 = 0.0, arcticZ1 = 0.0;
    float arcticFeather = 1500.0f;
    int arcticSeams = 1 | 2 | 4 | 8;
    int rock = 0;         // the cliff faces' rock: 0 granite, 1 red beds, 2 rhyolite, 3 the Grand Canyon's strata, 4 Bryce's hoodoos
    bool songbirdsOnly = false;   // 'life songbirds': the songbirds and the chipmunk, nothing else (app_frame, app_load)
    bool sonoranLife = false;     // 'life sonoran' (the Superstitions, user 2026-11-23): the scorpion, the cobra, the desert gecko,
                                  // the camel and her calf, and the flies -- nothing else (app_load, app_frame)
    bool city = false;    // 'city 1': a CITY (New York, 2026-11-04) -- its built ground stays the photograph's, not the woods'
                          // floor (ClipGround::devAt 0), its trees the city's own kinds (TreeStream::city_)
    bool town = false;    // 'town 1': a TOWN in the woods (Mammoth Lakes, earth.bat 2026-11-09) -- its built ground its own
                          // (devAt 0) as a city's, but the trees stay the place's own species (no city_ kinds)
    // THE FLOOR'S SATELLITE TINT (user 2026-11-15: "do the satellite tint"): <dem>.vbtint, tools/floor_tint.py -- Sentinel-2's
    // summer surface reflectance, 20 m, RGBA8 (RGB the colour sRGB-encoded, A how open the ground is), row 0 north; the
    // grid's NW corner in WORLD m. TraceGround's floorTint leans the floor toward it. Empty: none (every other map)
    std::vector<uint8_t> floorTint;
    int floorTintN = 0;
    float floorTintCell = 20.0f, floorTintX0 = 0.0f, floorTintZ0 = 0.0f;
};

inline Place &placeMut() {
    static Place p;
    return p;
}
inline const Place &place() { return placeMut(); }

// <dem>.vbdem -> <dem>.vbplace, read once at load (app_load, before the ground is built); false if there is none
inline bool loadPlace(const std::string &dem) {
    std::string path = dem;
    if (path.size() > 6 && path.compare(path.size() - 6, 6, ".vbdem") == 0) path.replace(path.size() - 6, 6, ".vbplace");
    else path += ".vbplace";
    Place p;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) {
        placeMut() = p;
        return false;
    }
    char line[256];
    while (std::fgets(line, sizeof line, f)) {
        char key[64] = {}, a[96] = {};
        double x = 0.0, z = 0.0, y = 0.0;
        if (line[0] == '#' || std::sscanf(line, "%63s", key) != 1) continue;
        if (!std::strcmp(key, "name") && std::sscanf(line, "%*s %95s", a) == 1) p.name = a;
        else if (!std::strcmp(key, "snowline") && std::sscanf(line, "%*s %lf", &x) == 1) p.snowLineAsl = float(x);
        else if (!std::strcmp(key, "desert") && std::sscanf(line, "%*s %lf", &x) == 1) p.desert = x != 0.0;
        else if (!std::strcmp(key, "lake") && std::sscanf(line, "%*s %lf", &x) == 1) p.lake = x != 0.0;
        else if (!std::strcmp(key, "sea") && std::sscanf(line, "%*s %lf", &x) == 1) p.seaAsl = float(x), p.hasSea = true;
        else if (!std::strcmp(key, "plain") && std::sscanf(line, "%*s %lf", &x) == 1) p.plainAsl = float(x);
        else if (!std::strcmp(key, "canyon")) {
            // (the seam's feather, optional: 1500 m, tahoe80R's; then its sides, optional: 1 west 2 north 4 east 8 south --
            //  11, the east-side square's; the bottom right corner's is 3)
            // (...an 8th: the seam's wave, 1 -- canyonWarp; a 9th: the corners' radius, m -- canyonRound)
            double c[9] = {0, 0, 0, 0, 0, 1500.0, 11.0, 0.0, 0.0};
            if (std::sscanf(line, "%*s %lf %lf %lf %lf %lf %lf %lf %lf %lf", &c[0], &c[1], &c[2], &c[3], &c[4], &c[5], &c[6], &c[7],
                            &c[8]) >= 5)
                p.canyon = true, p.canyonX0 = c[0], p.canyonZ0 = c[1], p.canyonX1 = c[2], p.canyonZ1 = c[3],
                p.canyonShift = float(c[4]), p.canyonFeather = float(c[5]), p.canyonSeams = int(c[6]), p.canyonWarp = int(c[7] + 0.5),
                p.canyonRound = c[8];
        }
        else if (!std::strcmp(key, "arctic")) {   // arctic x0 z0 x1 z1 [feather] [sides]
            double c[6] = {0, 0, 0, 0, 1500.0, 15.0};
            if (std::sscanf(line, "%*s %lf %lf %lf %lf %lf %lf", &c[0], &c[1], &c[2], &c[3], &c[4], &c[5]) >= 4)
                p.arctic = true, p.arcticX0 = c[0], p.arcticZ0 = c[1], p.arcticX1 = c[2], p.arcticZ1 = c[3],
                p.arcticFeather = float(c[4]), p.arcticSeams = int(c[5]);
        }
        else if (!std::strcmp(key, "rock") && std::sscanf(line, "%*s %95s", a) == 1) p.rock = !std::strcmp(a, "redbeds") ? 1 : !std::strcmp(a, "rhyolite") ? 2 : !std::strcmp(a, "strata") ? 3 : !std::strcmp(a, "hoodoos") ? 4 : 0;
        else if (!std::strcmp(key, "life") && std::sscanf(line, "%*s %95s", a) == 1)
            p.songbirdsOnly = !std::strcmp(a, "songbirds"), p.sonoranLife = !std::strcmp(a, "sonoran");
        else if (!std::strcmp(key, "city") && std::sscanf(line, "%*s %lf", &x) == 1) p.city = x != 0.0;
        else if (!std::strcmp(key, "town") && std::sscanf(line, "%*s %lf", &x) == 1) p.town = x != 0.0;
        else if (!std::strcmp(key, "home") && std::sscanf(line, "%*s %lf %lf %lf", &x, &z, &y) == 3) {
            p.home = true, p.homeX = x, p.homeZ = z, p.homeYaw = float(y);
        }
    }
    std::fclose(f);
    if (p.canyon && p.canyonWarp >= 3) {   // (the mask beside the map: <dem>.vbcanyon -- VBCANYM1, int n, 4 floats, n x n)
        std::string mp = path.substr(0, path.size() - 8) + ".vbcanyon";
        if (FILE *m = std::fopen(mp.c_str(), "rb")) {
            char magic[8] = {};
            int32_t n = 0;
            float hd[4] = {};
            if (std::fread(magic, 8, 1, m) == 1 && !std::memcmp(magic, "VBCANYM1", 8) && std::fread(&n, 4, 1, m) == 1 &&
                std::fread(hd, 4, 4, m) == 4 && n > 1 && n <= 8192) {
                p.canyonMask.resize(size_t(n) * size_t(n));
                if (std::fread(p.canyonMask.data(), 4, p.canyonMask.size(), m) == p.canyonMask.size())
                    p.canyonMaskN = n, p.canyonMaskCell = hd[0];
                else
                    p.canyonMask.clear();
            }
            std::fclose(m);
        }
        std::printf("  place    the canyon's own shape: %s\n", p.canyonMaskN ? mp.c_str() : "MISSING -- the square instead");
    }
    {   // THE FLOOR'S SATELLITE TINT beside the map: <dem>.vbtint -- VBTINT01, int n, float cell, x0, z0, n x n RGBA8
        const std::string tp = path.substr(0, path.size() - 8) + ".vbtint";
        if (FILE *m = std::fopen(tp.c_str(), "rb")) {
            char magic[8] = {};
            int32_t n = 0;
            float hd[3] = {};
            if (std::fread(magic, 8, 1, m) == 1 && !std::memcmp(magic, "VBTINT01", 8) && std::fread(&n, 4, 1, m) == 1 &&
                std::fread(hd, 4, 3, m) == 3 && n > 1 && n <= 16384 && hd[0] > 0.0f) {
                p.floorTint.resize(size_t(n) * size_t(n) * 4u);
                if (std::fread(p.floorTint.data(), 1, p.floorTint.size(), m) == p.floorTint.size())
                    p.floorTintN = n, p.floorTintCell = hd[0], p.floorTintX0 = hd[1], p.floorTintZ0 = hd[2];
                else
                    p.floorTint.clear();
            }
            std::fclose(m);
            if (p.floorTintN)
                std::printf("  place    the floor's satellite tint: %s (%dx%d at %.0f m)\n", tp.c_str(), p.floorTintN, p.floorTintN,
                            double(p.floorTintCell));
        }
    }
    placeMut() = p;
    std::printf("  place    %s (%s): snow line %.0f m, %s, %s%s, %s cliffs\n", p.name.c_str(), path.c_str(),
                double(p.snowLineAsl), p.desert ? "desert" : "no desert", p.lake ? "a lake in the middle" : "no middle lake",
                p.home ? ", its own home" : "", p.rock == 1 ? "red-bed" : p.rock == 2 ? "rhyolite" : p.rock == 3 ? "the canyon's strata" : p.rock == 4 ? "Bryce's hoodoos" : "granite");
    if (p.songbirdsOnly) std::printf("  place    life: the songbirds and the chipmunk only\n");
    if (p.sonoranLife) std::printf("  place    life: the Sonoran set only -- scorpion, cobra, desert gecko, camel and calf, flies\n");
    if (p.canyon)
        std::printf("  place    the Grand Canyon inside: world x %.0f .. %.0f, z %.0f .. %.0f, moved %+.0f m, seam %.0f m\n", p.canyonX0,
                    p.canyonX1, p.canyonZ0, p.canyonZ1, double(p.canyonShift), double(p.canyonFeather));
    if (p.arctic)
        std::printf("  place    Antarctica inside: world x %.0f .. %.0f, z %.0f .. %.0f, seam %.0f m\n", p.arcticX0, p.arcticX1,
                    p.arcticZ0, p.arcticZ1, double(p.arcticFeather));
    return true;
}

// THE DATUM tahoe80N..Q STOOD ON (m ASL), for a saved height written before saves carried theirs (the houses, /sethome):
// the merged canyon (tahoe80R) took the datum down to its river, and world y is metres over the datum
constexpr double kLegacyTahoeDatumAsl = 857.035;

// THE CANYON'S SEAM WAVE (user 2026-10-31: "blend in the canyon more naturally with the pine forest and surrounding
// biomes"): metres the seam's distance moves, +-1320, by the world position -- tools/tahoe_paste_canyon.py's warp(),
// tools/rockmerge.cpp's warpAt and TraceGround's canyonHere, the same numbers; the distance is shifted in by 1320 with it,
// so the canyon never reaches past its own square
inline double canyonWarpM(double wx, double wz) {
    return 900.0 * std::sin(wx / 2300.0 + 1.3) * std::cos(wz / 1900.0 + 0.7) + 420.0 * std::sin((wx + wz) / 830.0 + 2.1);
}
// ...AND IN LOBES (warp 2 -- user 2026-10-31: "it just looks like a square on the map. blend it in much better then a
// square"): 0..1 over 4..12 km -- the seam's distance taken in by kCanyonLobeM times it, so the forest reaches into the
// canyon in bays and the canyon out between them in tongues. tools/tahoe_paste_canyon.py lobe(), rockmerge's lobeAt and
// TraceGround's canyonHere: the same numbers
constexpr double kCanyonLobeM = 3000.0;
inline double canyonLobe(double wx, double wz) {
    return 0.5 + 0.28 * std::sin(wx / 4100.0 + 0.4) * std::cos(wz / 3700.0 + 1.9) + 0.22 * std::sin((wx - 0.6 * wz) / 2900.0 + 0.8);
}

// ...HOW MUCH OF IT, 0..1: 1 inside, eased in over the seam's feather on its west, north and south sides (its east side is
// the map's edge) -- as tools/tahoe_paste_canyon.py blended the ground and TraceGround's canyonHere the colours. 0 with
// no canyon square (a whole canyon place moved nothing)
inline float canyonWeight(double wx, double wz) {
    const Place &p = place();
    if (!p.canyon || wx < p.canyonX0 - 600.0 || wz < p.canyonZ0 - 600.0 || wx > p.canyonX1 + 600.0 || wz > p.canyonZ1 + 600.0)
        return 0.0f;
    // (from the nearest SEAM side; past the square only where its side is the map's edge) -- ...AND ROUND AT A CORNER
    // between two seams (user 2026-10-31: "infuse it naturally with the current map ... blend it in organically"):
    // canyonRound m, the square's corners a quarter circle (tools/tahoe_paste_canyon.py --round, rockmerge, canyonHere)
    if (p.canyonMaskN > 1) {   // (warp 3: the mask, bilinear -- its nodes p.canyonMaskCell apart from the square's NW corner)
        const double u = std::clamp((wx - p.canyonX0) / p.canyonMaskCell, 0.0, p.canyonMaskN - 1.000001),
                     v = std::clamp((wz - p.canyonZ0) / p.canyonMaskCell, 0.0, p.canyonMaskN - 1.000001);
        const int i0 = int(u), j0 = int(v);
        const double fu = u - i0, fv = v - j0;
        const float *r0 = &p.canyonMask[size_t(j0) * p.canyonMaskN], *r1 = r0 + p.canyonMaskN;
        return float((r0[i0] * (1.0 - fu) + r0[i0 + 1] * fu) * (1.0 - fv) + (r1[i0] * (1.0 - fu) + r1[i0 + 1] * fu) * fv);
    }
    double a = 1e9, b = 1e9;
    if (p.canyonSeams & 1) a = std::min(a, wx - p.canyonX0);
    if (p.canyonSeams & 4) a = std::min(a, p.canyonX1 - wx);
    if (p.canyonSeams & 2) b = std::min(b, wz - p.canyonZ0);
    if (p.canyonSeams & 8) b = std::min(b, p.canyonZ1 - wz);
    const double rr = p.canyonRound;
    double d = a < rr && b < rr ? rr - std::hypot(rr - a, rr - b) : std::min(a, b);
    if (p.canyonWarp) d = d - 1320.0 + canyonWarpM(wx, wz);
    if (p.canyonWarp >= 2) d -= kCanyonLobeM * canyonLobe(wx, wz);
    const double t = std::clamp(d / std::max(1.0, double(p.canyonFeather)), 0.0, 1.0);
    return float(t * t * (3.0 - 2.0 * t));
}

// ...AND ANTARCTICA'S, the same way (its square, its seam sides, its feather)
inline float arcticWeight(double wx, double wz) {
    const Place &p = place();
    if (!p.arctic || wx < p.arcticX0 - 600.0 || wz < p.arcticZ0 - 600.0 || wx > p.arcticX1 + 600.0 || wz > p.arcticZ1 + 600.0)
        return 0.0f;
    double d = 1e9;
    if (p.arcticSeams & 1) d = std::min(d, wx - p.arcticX0);
    if (p.arcticSeams & 2) d = std::min(d, wz - p.arcticZ0);
    if (p.arcticSeams & 4) d = std::min(d, p.arcticX1 - wx);
    if (p.arcticSeams & 8) d = std::min(d, p.arcticZ1 - wz);
    const double t = std::clamp(d / std::max(1.0, double(p.arcticFeather)), 0.0, 1.0);
    return float(t * t * (3.0 - 2.0 * t));
}
inline bool inArctic(double wx, double wz, double marginM = 0.0) {
    const Place &p = place();
    return p.arctic && wx >= p.arcticX0 - marginM && wx <= p.arcticX1 + marginM && wz >= p.arcticZ0 - marginM &&
           wz <= p.arcticZ1 + marginM;
}

// INSIDE THE MERGED CANYON (world metres): a whole canyon place (rock strata) is the canyon everywhere; a map with a
// canyon square, inside that square (`marginM` out past it too: the life's ring round you)
inline bool inCanyon(double wx, double wz, double marginM = 0.0) {
    const Place &p = place();
    if (p.rock == 3) return true;
    const bool sq = p.canyon && wx >= p.canyonX0 - marginM && wx <= p.canyonX1 + marginM && wz >= p.canyonZ0 - marginM &&
                    wz <= p.canyonZ1 + marginM;
    // (a canyon with ROUND corners, blended in -- its shape, not its square: the forest in a corner is the forest;
    //  the margin's ring a little further out the seam)
    if (sq && (p.canyonRound > 0.0 || p.canyonMaskN > 1)) return canyonWeight(wx, wz) > (marginM > 0.0 ? 0.15f : 0.5f);
    return sq;
}

}  // namespace v2
