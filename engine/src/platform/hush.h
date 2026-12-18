#pragma once
// ---------------------------------------------------------------------------
// platform/hush.h -- SILENT UNTIL THE CLICK
//
// (user 2026-12-18: "when loading up the game, dont play any sounds until the player has clicked on arcade, then play any
// sounds"): the voxelbit window (.bat files\browser.bat, ARCADE READY BEFORE THE CLICK) loads fps.bat's Arcade game out of
// sight before anyone asks for it. Started with VOXELBIT_HUSH=1, the game makes no sound at all -- the loading screen's voxel
// tick is not played (splash.h) and the XAudio2 master voice sits at 0 (audio.h AudioDevice) -- until the window sets the
// event Local\voxelbit-unhush (its Arcade click); from then on, sound as always.
//
// THE GAME'S OWN SWITCH, NOT WINDOWS' VOLUME MIXER: Windows remembers an app's mute, so a hidden game ended while muted would
// have left v1.exe muted for good. This is gone with the process.
//
// Without VOXELBIT_HUSH (every other way the game starts): on() is false from the first call, and nothing here runs.
// ---------------------------------------------------------------------------
#include <windows.h>

#include <atomic>
#include <cstdlib>
#include <mutex>
#include <thread>

#include <xaudio2.h>

namespace v2 {
namespace hush {

struct State {
    std::atomic<bool> on{false};
    std::mutex mu;
    IXAudio2MasteringVoice *master = nullptr;   // (AudioDevice's, while it is open: given its volume back at the click)
};

inline State &state() {
    static State *s = [] {
        State *st = new State();   // (never freed: the waiting thread may outlive statics at exit)
        const char *e = std::getenv("VOXELBIT_HUSH");
        if (!e || *e != '1') return st;
        st->on = true;
        std::thread([st] {
            // (the window makes the event before it starts the game; one not there yet is looked for again)
            HANDLE ev = nullptr;
            while (!(ev = OpenEventW(SYNCHRONIZE, FALSE, L"Local\\voxelbit-unhush"))) Sleep(200);
            WaitForSingleObject(ev, INFINITE);
            CloseHandle(ev);
            std::lock_guard<std::mutex> lk(st->mu);
            st->on = false;
            if (st->master) st->master->SetVolume(1.0f);
        }).detach();
        return st;
    }();
    return *s;
}

// true while the game must make no sound
inline bool on() { return state().on.load(std::memory_order_relaxed); }

// AudioDevice's master voice, as it opens (silenced now if hushed) and closes (nullptr)
inline void setMaster(IXAudio2MasteringVoice *m) {
    State &s = state();
    std::lock_guard<std::mutex> lk(s.mu);
    s.master = m;
    if (m && s.on) m->SetVolume(0.0f);
}

}  // namespace hush
}  // namespace v2
