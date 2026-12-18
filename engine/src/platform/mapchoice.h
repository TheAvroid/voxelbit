#pragma once
// THE MAIN MENU'S MAP CHOICE (user 2026-12-18, fps.bat: "add a main menu screen to fps.bat that looks like the home screen on
// voxelbit.net with the apple spinning. add a nuketown button along side a prototype button which points to the current map
// on fps.bat. then when the user clicks on the button, then it loads the map").
//
// V2_MENU_MAPS lists the buttons, left to right: "Label|level.vox[|arrive map];Label|level.vox[|arrive map]" -- the vox
// relative to the data root as V2_LEVEL_VOX is, the arrive map one of its .maps names (V2_LEVEL_ARRIVE, World::levelSpawn).
// The loading screen (platform/splash.h) draws them over the apple while the game loads behind it; World::kLevelVox waits
// HERE for the click, so the device, the shaders and the sound come up while the player chooses and only the level waits.
// No menu up (headless, a test, no V2_MENU_MAPS): nothing waits.
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <string>
#include <vector>

namespace v2::mapchoice {

struct Item {
    std::string label, vox, arrive;
};

// the buttons V2_MENU_MAPS asks for (none: no menu)
inline std::vector<Item> items() {
    std::vector<Item> out;
    const char *e = std::getenv("V2_MENU_MAPS");
    if (!e || !*e) return out;
    const std::string s(e);
    size_t at = 0;
    while (at <= s.size()) {
        size_t end = s.find(';', at);
        if (end == std::string::npos) end = s.size();
        const std::string one = s.substr(at, end - at);
        at = end + 1;
        const size_t a = one.find('|');
        if (a == std::string::npos) continue;
        Item it;
        it.label = one.substr(0, a);
        const size_t b = one.find('|', a + 1);
        it.vox = one.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
        if (b != std::string::npos) it.arrive = one.substr(b + 1);
        if (!it.label.empty() && !it.vox.empty()) out.push_back(it);
        if (end == s.size()) break;
    }
    return out;
}

namespace detail {
inline std::mutex mu;
inline std::condition_variable cv;
inline bool pending = false;
inline std::string vox;
}  // namespace detail

// the menu is up: the level waits for it (the splash's start, before the game is built)
inline void begin() {
    std::lock_guard<std::mutex> lk(detail::mu);
    detail::pending = true;
}

// a button clicked: its level and arrival into the environment (the .nav, .car and .props sidecars read V2_LEVEL_VOX too),
// and the wait let go
inline void choose(const Item &it) {
    {
        std::lock_guard<std::mutex> lk(detail::mu);
        _putenv_s("V2_LEVEL_VOX", it.vox.c_str());
        _putenv_s("V2_LEVEL_ARRIVE", it.arrive.c_str());
        detail::vox = it.vox;
        detail::pending = false;
    }
    detail::cv.notify_all();
}

// the menu went without a click (its window never came up): the launcher's own V2_LEVEL_VOX stands
inline void cancel() {
    {
        std::lock_guard<std::mutex> lk(detail::mu);
        detail::pending = false;
    }
    detail::cv.notify_all();
}

inline bool waiting() {
    std::lock_guard<std::mutex> lk(detail::mu);
    return detail::pending;
}

// the chosen level, once there is one ("" with no menu, or a menu that went without a choice)
inline std::string wait() {
    std::unique_lock<std::mutex> lk(detail::mu);
    detail::cv.wait(lk, [] { return !detail::pending; });
    return detail::vox;
}

}  // namespace v2::mapchoice
