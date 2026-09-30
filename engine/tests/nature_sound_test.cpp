// ---------------------------------------------------------------------------
// nature_sound_test.cpp -- do the soundscape's beds and the Sonniss calls
// decode, loop without a click, and start where they should?
//
// The same reason gun_sound_test.cpp exists: no audio device opens under
// --background, so a bed that failed to load is silent AND invisible in every
// run a check is allowed to make. This decodes each file through the engine's
// own decodeToPcm48Stereo (Media Foundation, the codec-padding trim and all) and
// asserts:
//
//   BEDS   decode, run at least 25 s, and their LOOP SEAM -- last frame to first
//          frame, which XAudio2 plays back to back forever -- is no bigger a
//          step than the recording's own 99th-percentile sample step. A seam
//          past that is a click every loop.
//   CALLS  decode, run 0.5..6 s, and are loud within their first 400 ms (a call
//          that starts late is a call that answers late).
//
// It also compiles platform/soundscape.h, which has no terrain in it.
//
//     g++ -std=c++17 -O1 -I src tests/nature_sound_test.cpp -o build/nature_sound_test.exe \
//         -lmfplat -lmfreadwrite -lmfuuid -lole32
//     build/nature_sound_test.exe [path/to/game/sound]   (from engine/)
// ---------------------------------------------------------------------------
#include "platform/soundscape.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

int fails = 0;

void bed(const std::string &dir, const char *name) {
    std::vector<int16_t> pcm;
    const std::string p = dir + "/nature/" + name + ".mp3";
    if (!vb::decodeToPcm48Stereo(p, &pcm) || pcm.size() < 4) {
        std::printf("FAIL %-18s does not decode\n", name);
        ++fails;
        return;
    }
    const size_t frames = pcm.size() / 2;
    std::vector<int> steps;
    steps.reserve(frames);
    for (size_t f = 1; f < frames; ++f)
        steps.push_back((std::abs(pcm[f * 2] - pcm[f * 2 - 2]) + std::abs(pcm[f * 2 + 1] - pcm[f * 2 - 1])) / 2);
    std::nth_element(steps.begin(), steps.begin() + ptrdiff_t(steps.size() * 99 / 100), steps.end());
    const int p99 = steps[steps.size() * 99 / 100];
    const int seam = (std::abs(pcm[0] - pcm[frames * 2 - 2]) + std::abs(pcm[1] - pcm[frames * 2 - 1])) / 2;
    const double sec = double(frames) / 48000.0;
    const bool ok = sec >= 25.0 && seam <= p99;
    std::printf("%s %-18s %6.1f s  seam step %5d  (p99 %5d)\n", ok ? "ok  " : "FAIL", name, sec, seam, p99);
    fails += !ok;
}

void call(const std::string &dir, const char *name) {
    std::vector<int16_t> pcm;
    const std::string p = dir + "/nature/" + name + ".mp3";
    if (!vb::decodeToPcm48Stereo(p, &pcm) || pcm.empty()) {
        std::printf("FAIL %-18s does not decode\n", name);
        ++fails;
        return;
    }
    const size_t frames = pcm.size() / 2;
    int peak = 0;
    for (int16_t s : pcm) peak = std::max(peak, std::abs(int(s)));
    size_t onset = frames;
    for (size_t f = 0; f < frames; ++f)
        if (std::abs(int(pcm[f * 2])) > peak / 8 || std::abs(int(pcm[f * 2 + 1])) > peak / 8) {
            onset = f;
            break;
        }
    const double sec = double(frames) / 48000.0, onMs = double(onset) / 48.0;
    const bool ok = sec >= 0.5 && sec <= 6.0 && onMs <= 400.0 && peak > 3000;
    std::printf("%s %-18s %6.2f s  onset %5.0f ms  peak %5.1f dBFS\n", ok ? "ok  " : "FAIL", name, sec, onMs,
                20.0 * std::log10(std::max(1, peak) / 32768.0));
    fails += !ok;
}

}  // namespace

int main(int argc, char **argv) {
    const std::string dir = argc > 1 ? argv[1] : "../game/sound";
    for (const char *b : {"wind_trees", "wind_open", "wind_high", "night", "lake", "stream", "river", "swamp_day",
                          "swamp_night", "winter"})
        bed(dir, b);
    for (const char *c : {"coyote_1", "coyote_2", "coyote_3", "goshawk_1", "goshawk_2", "creak_1", "creak_2",
                          "creak_3", "geese_1", "geese_2", "nighthawk_1", "nighthawk_2", "nighthawk_3", "barn_owl_1",
                          "barn_owl_2", "fox_scream_1", "fox_scream_2", "squirrel_douglas_1"})
        call(dir, c);
    std::printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
