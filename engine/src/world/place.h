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
//
// NO FILE = LAKE TAHOE (its blocks ship without one): 2706 m, the desert, the lake, home 2 (kHome2WorldX).
#pragma once

#include <cstdio>
#include <cstring>
#include <string>

namespace v2 {

struct Place {
    std::string name = "tahoe";
    float snowLineAsl = 2706.0f;
    bool desert = true;
    bool lake = true;
    bool home = false;   // its own home (else app_spawn's Tahoe home 2)
    double homeX = 0.0, homeZ = 0.0;
    float homeYaw = 0.0f;
    float seaAsl = 0.0f;   // an island's sea (0: none)
    int rock = 0;          // the cliff faces' rock: 0 granite, 1 red beds, 2 rhyolite, 3 the Grand Canyon's strata
    bool songbirdsOnly = false;   // 'life songbirds': the songbirds and the chipmunk, nothing else (app_frame, app_load)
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
        else if (!std::strcmp(key, "sea") && std::sscanf(line, "%*s %lf", &x) == 1) p.seaAsl = float(x);
        else if (!std::strcmp(key, "rock") && std::sscanf(line, "%*s %95s", a) == 1) p.rock = !std::strcmp(a, "redbeds") ? 1 : !std::strcmp(a, "rhyolite") ? 2 : !std::strcmp(a, "strata") ? 3 : 0;
        else if (!std::strcmp(key, "life") && std::sscanf(line, "%*s %95s", a) == 1) p.songbirdsOnly = !std::strcmp(a, "songbirds");
        else if (!std::strcmp(key, "home") && std::sscanf(line, "%*s %lf %lf %lf", &x, &z, &y) == 3) {
            p.home = true, p.homeX = x, p.homeZ = z, p.homeYaw = float(y);
        }
    }
    std::fclose(f);
    placeMut() = p;
    std::printf("  place    %s (%s): snow line %.0f m, %s, %s%s, %s cliffs\n", p.name.c_str(), path.c_str(),
                double(p.snowLineAsl), p.desert ? "desert" : "no desert", p.lake ? "a lake in the middle" : "no middle lake",
                p.home ? ", its own home" : "", p.rock == 1 ? "red-bed" : p.rock == 2 ? "rhyolite" : p.rock == 3 ? "the canyon's strata" : "granite");
    if (p.songbirdsOnly) std::printf("  place    life: the songbirds and the chipmunk only\n");
    return true;
}

}  // namespace v2
