// ---------------------------------------------------------------------------
// audio_tap_probe.cpp -- does the recorder's tap attach on THIS machine, and
// would a take get a sound track?
//
// (user 2026-09-30: "the recordings are not capturing the sound now", then
//  "the sound still is not playing when pressing tab + record".) No audio
// device opens under --background, so the tap -- an XAPO on the mastering
// voice, see platform/audiotap.h -- is invisible to every headless run. This
// opens the engine's own AudioDevice exactly as the game does (it plays
// nothing), and prints what Recorder::start would decide: the endpoint's
// channels and rate, whether the tap is in the chain, and, armed for a moment
// with nothing playing, whether the ring moves at all.
//
//     g++ -std=c++17 -O1 -I src tests/audio_tap_probe.cpp -o build/audio_tap_probe.exe \
//         -lxaudio2_9 -lmfplat -lmfreadwrite -lmfuuid -lole32
//     build/audio_tap_probe.exe
// ---------------------------------------------------------------------------
#include "platform/audio.h"

#include <chrono>
#include <cstdio>
#include <thread>

int main() {
    ::CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::printf("opening the device...\n");
    std::fflush(stdout);
    vb::AudioDevice dev;
    const bool opened = dev.open();
    std::printf("open returned %d\n", int(opened));
    std::fflush(stdout);
    if (!opened) {
        std::printf("FAIL the device did not open -- the game would be silent too\n");
        return 1;
    }
    vb::AudioRing *ring = dev.ring();
    if (!ring) {
        std::printf("FAIL the tap did not attach -- every take is silent (see the stderr line above)\n");
        return 1;
    }
    const int ch = ring->channels(), hz = ring->rate();
    const bool ok = (ch == 1 || ch == 2) && (hz == 44100 || hz == 48000);
    std::printf("tap attached; endpoint %d ch at %d Hz -> %s\n", ch, hz,
                ok ? "a take WOULD get a sound track" : "Recorder::start REFUSES it: every take silent");
    std::fflush(stdout);
    dev.armTap(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    dev.armTap(false);
    static float buf[2 * 48000];
    const int got = ring->read(buf, 48000);
    std::printf("ring after 300 ms armed: %d frame(s) arrived%s\n", got, got > 0 ? "" : " -- NOTHING");
    std::printf("closing\n");
    std::fflush(stdout);
    dev.close();
    return ok ? 0 : 1;
}
