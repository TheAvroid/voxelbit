// livereload.h -- what the LIVE build does after blink patches new code in.
//
// (user 2026-10-04: "so how can we make it where make the edit live?", after
// a hot-reloaded change to the wheat never showed: the ground on screen had
// been meshed before the reload, and nothing ever meshes it again.)
//
// blink (live.bat, see V2_LIVE in CMakeLists.txt) calls __blink_release after
// every link, on ITS OWN THREAD, with the source files that changed, one per
// line. This only counts the reloads that touched TERRAIN code -- world\ and
// voxel\, where the generator, the meshers and the far ring live -- and the
// frame loop answers the count with World::retargetTerrain: every resident
// chunk, near and far, re-meshed in place by the new code, the old mesh drawn
// until its replacement lands. The snow's rebuild, so known safe mid-game.
//
// A reload of anything else (life, UI, the frame loop) costs no rebuild; for
// one that changes the terrain from outside those folders, /remesh.
//
// NOT IN THE SHIPPED BUILD: V2_LIVE is only ever defined in build-live\.
#pragma once

#if V2_LIVE
#include <atomic>
#include <cmath>
#include <map>
#include <mutex>
#include <set>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>
#include "Core/Program/ProgramManager.h"   // reloadAllPrograms, for the shader watcher

// Falcor's, from our patch 9 (ProgramManager.cpp): why the last reload kept a
// shader's old version, "" when all went in. Declared here, not in a Falcor
// header, so that header change does not rebuild every file.
extern "C" __declspec(dllimport) const char *falcorShaderReloadError();

namespace v2 {

// Constant-initialized, so it needs no constructor -- which is also what makes
// this header safe to add to a game that is already running under blink.
inline std::atomic<unsigned> gLiveTerrainReloads{0};
// ...and those that touched the vr showcase (ui/app_room.cpp, ui/vrheadset.h) -- see __blink_release
inline std::atomic<unsigned> gLiveVrReloads{0};
// -- WHAT THE PLAYER SEES OF A RELOAD -------------------------------------------
// (user 2026-10-04: "hide the terminals that open") With run.bat's console and
// the game's own hidden, the reload log lives in engine\build-live\run.log --
// so every reload, good or failed, also says so on screen for a moment (see
// the HUD). blink calls __blink_release with success=false for a failed BUILD
// too, not only a failed link.
inline std::atomic<unsigned> gLiveReloadSeq{0};   // bumped by every reload, on blink's thread
inline std::atomic<bool> gLiveReloadOk{true};     // ...and how the newest one went
inline unsigned gLiveReloadShown = 0;              // the HUD's copy (main thread)
inline double gLiveReloadShownAt = -1.0e9;         // when the HUD began showing it
// ...OR WHAT ELSE RELOADED (shaders, life frames): the frame loop writes the
// words here and bumps the same sequence; blink's own reloads clear it.
inline char gLiveNoticeText[200] = {};
// ...AND A RESTART THAT IS PENDING (2026-10-12, "a refused reload offers a one-key fix"): blink refused a reload
// that changes what the running game keeps in memory, and every later reload that includes the same header is
// refused for the same reason -- so the HUD keeps saying so (top of the screen) until Ctrl+F8, or until blink says
// the change was put back ("no restart needed any more"). Written on blink's thread, like gLiveNoticeText.
inline char gLiveRestartWhy[200] = {};
// ...AND ITS CHIME (user 2026-10-04: "can you play a sound when the code is
// reloaded"): game/sound/reload.wav, a ToolSounds cue loaded the first time a
// reload lands. -2 not tried yet, -1 failed to load. Constant-initialised.
inline int gLiveReloadCue = -2;
// -- THE SLOW-FRAME LOG (user 2026-10-04: "when killing life and the red emmisive
//    voxels show up and break apart, there is really bad hitching") -----------
// Measured IN the player's game rather than beside it: any frame over 25 ms
// writes its CPU blocks, the streamer's work and the GPU's passes to the game
// log (build-live\game.log). The cumulative world counters it diffs, as plain
// doubles so this costs nothing to add to a running game.
inline double gSlowBlas = 0.0, gSlowTlas = 0.0, gSlowDrain = 0.0;
inline int gSlowPrinted = 0;
inline void liveNotice(const char *text, bool ok) {
    std::snprintf(gLiveNoticeText, sizeof gLiveNoticeText, "%s", text);
    gLiveReloadOk.store(ok, std::memory_order_relaxed);
    gLiveReloadSeq.fetch_add(1, std::memory_order_release);
}

// The count the frame loop last answered. A global rather than a ForestApp
// member on purpose: adding a member changes the class layout, which is the
// one kind of edit blink cannot apply to a running game.
inline unsigned gLiveTerrainSeen = 0;

// -- THE HEIGHT FILE, WATCHED -------------------------------------------------
// (user 2026-10-04: "why cant it update on its own" / "you havent built it
// yet?") The .vbdem is read once at load, so a terrain tool that rewrites it
// (tools/tropics/*.py) changed nothing in a running game until /reloadterrain.
// Now the frame loop asks liveDemChanged once a second; it says yes when the
// file is newer than what this game loaded AND has sat still for a full check
// (an 816 MB write is not instant, and a half-written file must not be read).
//
// THE FIRST CHECK ALWAYS DIFFS: it compares the file with what the game holds,
// so a file written before this code arrived (by a live reload, say) still
// shows. After that, only a newer modification time does.
// (It once asked GetProcessTimes for the process's start instead -- a function
// the exe had never imported, so blink could not link it and EVERY reload
// after it failed. A live-reloaded edit cannot add an import; see blink.)
// All constant-initialised: safe to add to a running game.
inline std::filesystem::file_time_type gLiveDemSeen{};
inline std::filesystem::file_time_type gLiveDemPending{};
inline double gLiveDemNextCheck = 0.0;

inline bool liveDemChanged(const std::string &path, double now) {
    if (now < gLiveDemNextCheck) return false;
    gLiveDemNextCheck = now + 1.0;
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(path, ec);
    if (ec) return false;
    if (gLiveDemSeen == std::filesystem::file_time_type{}) {
        gLiveDemSeen = t;   // the first look: diff once, whatever the time says
        return true;
    }
    if (t <= gLiveDemSeen) return false;
    if (t != gLiveDemPending) {   // newer, but maybe still being written: look again next second
        gLiveDemPending = t;
        return false;
    }
    gLiveDemSeen = t;
    return true;
}


// -- THE SHADERS, WATCHED (user 2026-10-04: "make it live") -------------------
// Falcor compiles every shader from build-live\bin\Release\shaders\v1\shaders
// at load -- a COPY of engine\shaders that only a full build refreshes, and
// blink cannot patch GPU code at all. So twice a second this compares
// engine\shaders\*.slang with the deployed copies; a newer source that has sat
// still for one check is copied over (its time kept, so it is copied once),
// and the frame loop then asks Falcor to recompile what changed. Falcor's
// reload is OUR patch 9 (engine/PATCHES.md): a shader that does not compile,
// or that moved a binding, leaves the running one in place and says why.
// Returns how many files were copied.
inline double gLiveShaderNextCheck = 0.0;
inline int liveShadersSync(double now) {
    if (now < gLiveShaderNextCheck) return 0;
    gLiveShaderNextCheck = now + 0.5;
    namespace fs = std::filesystem;
    static const fs::path dst = Falcor::getRuntimeDirectory() / "shaders" / "v1" / "shaders";
    static const fs::path src = Falcor::getRuntimeDirectory() / ".." / ".." / ".." / "shaders";
    static const bool ok = fs::is_directory(dst) && fs::is_directory(src);
    static std::map<std::string, fs::file_time_type> pending;   // newer than deployed, waiting one check
    if (!ok) return 0;
    int copied = 0;
    std::error_code ec;
    for (const auto &e : fs::directory_iterator(src, ec)) {
        if (e.path().extension() != ".slang") continue;
        const fs::file_time_type t = e.last_write_time(ec);
        if (ec) continue;
        const fs::path to = dst / e.path().filename();
        std::error_code ec2;
        const fs::file_time_type d = fs::last_write_time(to, ec2);
        const std::string key = e.path().filename().string();
        if (!ec2 && t <= d) {
            pending.erase(key);
            continue;
        }
        auto it = pending.find(key);
        if (it == pending.end() || it->second != t) {   // still being written, maybe: next check
            pending[key] = t;
            continue;
        }
        pending.erase(it);
        if (fs::copy_file(e.path(), to, fs::copy_options::overwrite_existing, ec2)) {
            fs::last_write_time(to, t, ec2);
            std::printf("live: shader %s changed -- recompiling%c", key.c_str(), 10);
            ++copied;
        }
    }
    return copied;
}

// -- THE LIFE FRAMES, WATCHED (same day) ----------------------------------------
// game\assets\life is 4,400 .vox in folders, too many to stat every second, so
// a thread waits on Windows' change notifications instead and records the
// FOLDER each change was in ("bear" for bear\walk\07.vox). The frame loop takes
// the set once nothing has changed for a moment (a re-bake writes hundreds of
// frames) and has Bunnies::reloadLifeDir load those species again.
inline std::mutex gLiveLifeMu;
inline std::set<std::string> gLiveLifeDirs;           // under gLiveLifeMu
inline std::atomic<unsigned long long> gLiveLifeAt{0};   // GetTickCount64 of the newest change
inline std::atomic<bool> gLiveLifeWatching{false};

inline void liveLifeWatchStart(const std::string &lifeDir) {
    if (gLiveLifeWatching.exchange(true)) return;
    std::thread([lifeDir] {
        HANDLE h = CreateFileA(lifeDir.c_str(), FILE_LIST_DIRECTORY,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                               FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        std::vector<DWORD> buf(16384);   // DWORD-aligned, as the call demands
        for (;;) {
            DWORD got = 0;
            if (!ReadDirectoryChangesW(h, buf.data(), DWORD(buf.size() * sizeof(DWORD)), TRUE,
                                       FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME |
                                           FILE_NOTIFY_CHANGE_SIZE,
                                       &got, nullptr, nullptr))
                break;
            if (got == 0) continue;   // the buffer overflowed: those changes are lost
            const char *p = reinterpret_cast<const char *>(buf.data());
            std::lock_guard<std::mutex> lk(gLiveLifeMu);
            for (;;) {
                const auto *fi = reinterpret_cast<const FILE_NOTIFY_INFORMATION *>(p);
                std::string dir;
                bool sub = false;
                for (DWORD i = 0; i < fi->FileNameLength / sizeof(WCHAR); ++i) {
                    const WCHAR c = fi->FileName[i];
                    if (c == L'\\' || c == L'/') { sub = true; break; }
                    dir.push_back(c < 128 ? char(c) : '?');
                }
                if (sub && !dir.empty()) gLiveLifeDirs.insert(dir);
                if (!fi->NextEntryOffset) break;
                p += fi->NextEntryOffset;
            }
            gLiveLifeAt.store(GetTickCount64(), std::memory_order_release);
        }
        CloseHandle(h);
    }).detach();
}

// -- THE SOUNDS, WATCHED (user 2026-11-20: "if I want to add or edit a sound make sure it compiles under blink") ----
// game\sound, the same way: one thread on its change notifications; the frame loop asks liveSoundTake once it has been
// quiet a moment (an editor writes a file in pieces) and reloads what changed -- LifeSound::reloadChanged, the steps
inline std::atomic<unsigned long long> gLiveSoundAt{0};
inline std::atomic<bool> gLiveSoundWatching{false};
inline void liveSoundWatchStart(const std::string &soundDir) {
    if (gLiveSoundWatching.exchange(true)) return;
    std::thread([soundDir] {
        HANDLE h = CreateFileA(soundDir.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (h == INVALID_HANDLE_VALUE) return;
        std::vector<DWORD> buf(4096);
        for (;;) {
            DWORD got = 0;
            if (!ReadDirectoryChangesW(h, buf.data(), DWORD(buf.size() * sizeof(DWORD)), TRUE,
                                       FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE,
                                       &got, nullptr, nullptr))
                break;
            gLiveSoundAt.store(GetTickCount64(), std::memory_order_release);   // (an overflow, got 0, is a change too)
        }
        CloseHandle(h);
    }).detach();
}
inline bool liveSoundTake(unsigned long long quietMs) {
    const unsigned long long at = gLiveSoundAt.load(std::memory_order_acquire);
    if (!at || GetTickCount64() - at < quietMs) return false;
    gLiveSoundAt.store(0, std::memory_order_relaxed);
    return true;
}

// The folders changed, once nothing has changed for `quietMs`; empty otherwise.
inline std::vector<std::string> liveLifeTake(unsigned long long quietMs) {
    std::vector<std::string> out;
    const unsigned long long at = gLiveLifeAt.load(std::memory_order_acquire);
    if (!at || GetTickCount64() - at < quietMs) return out;
    std::lock_guard<std::mutex> lk(gLiveLifeMu);
    out.assign(gLiveLifeDirs.begin(), gLiveLifeDirs.end());
    gLiveLifeDirs.clear();
    gLiveLifeAt.store(0, std::memory_order_relaxed);
    return out;
}

// -- ONLY THE FILES THE MESHER READS (user 2026-10-05: "now my game is very
//    laggy after making those edits") ----------------------------------------
// Every world\ reload used to re-mesh ALL the ground, and each re-mesh holds the
// old and the new geometry at once -- four in one session took the card to 11.7
// of 12 GB. Most of world\ is not terrain at all: World's own runtime
// (world_*.cpp, world.h -- debris, life bands, the accel structures) and the
// app_*.cpp that live there. Those reload WITHOUT a re-mesh now; voxel\ and the
// generators, cover, heights and meshers in world\ still re-mesh.
inline bool liveReloadTouchesTerrain(const char *changed) {
    if (!changed) return false;
    for (const char *p = changed; *p; ++p) {
        if (*p != '\\' && *p != '/') continue;
        // "\world\" or "\voxel\", either slash, either case
        for (const char *dir : {"world", "voxel"}) {
            const size_t n = std::strlen(dir);
            bool same = true;
            for (size_t k = 0; k < n && same; ++k) {
                const char c = p[1 + k];
                same = c != 0 && (c | 0x20) == dir[k];
            }
            if (!same || (p[1 + n] != '\\' && p[1 + n] != '/')) continue;
            if (dir[0] == 'v') return true;   // all of voxel\ is meshing
            // world\: not World's runtime, not the app's files
            const char *f = p + 2 + n;
            // letters folded to lower case, nothing else: '_' | 0x20 is not '_'
            auto starts = [&](const char *s) {
                for (size_t k = 0; s[k]; ++k) {
                    const char c = (f[k] >= 'A' && f[k] <= 'Z') ? char(f[k] | 0x20) : f[k];
                    if (c != s[k]) return false;
                }
                return true;
            };
            return !(starts("world_") || starts("world.") || starts("app_"));
        }
    }
    return false;
}

}  // namespace v2

// -- A CRASH IN RELOADED CODE UNDOES THE RELOAD, NOT THE GAME -------------------
// (2026-10-08, "how can you improve the blink architecture so that it can stay
// live as much as possible?") blink points this at its undo once it attaches
// (blink's application::rollback): given the faulting thread's registers, it
// finds the newest reload with code on that stack, puts every function it
// replaced back the way it was -- and that reload's later ones -- and says
// which function crashed. Null until blink attaches; always null in a game
// started without blink.
extern "C" int (*__blink_rollback)(const void *context, char *message, size_t size);

namespace v2 {

inline char gLiveFaultText[256] = {};

// Only faults that end a process, and only when blink has a reload to blame:
// anything else -- a C++ throw, a fault no reloaded code is part of -- goes on
// exactly as it did (the crash log, then Windows).
inline int liveFaultFilter(EXCEPTION_POINTERS *e) {
    switch (e->ExceptionRecord->ExceptionCode) {
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_PRIV_INSTRUCTION:
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_INT_OVERFLOW:
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
    case EXCEPTION_DATATYPE_MISALIGNMENT:
    case EXCEPTION_IN_PAGE_ERROR:
        break;
    default:
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (!__blink_rollback || !__blink_rollback(e->ContextRecord, gLiveFaultText, sizeof gLiveFaultText))
        return EXCEPTION_CONTINUE_SEARCH;
    return EXCEPTION_EXECUTE_HANDLER;
}

// Runs fn(arg) under the filter above. False if it crashed in reloaded code and
// that reload was undone: the rest of that call (the frame, the key) is lost and
// the game goes on with the code it had before. A plain function with nothing to
// destroy -- SEH and C++ objects may not share a function.
inline bool liveGuardedCall(void (*fn)(void *), void *arg) {
    __try {
        fn(arg);
        return true;
    } __except (liveFaultFilter(GetExceptionInformation())) {
        return false;
    }
}

// ...and what the player is told when it did
inline void liveFaultCaught(const char *where) {
    char line[200];
    std::snprintf(line, sizeof line, "crash undone - %s", gLiveFaultText);
    std::printf("live: a crash in reloaded code (%s) was caught: %s -- the game goes on with the code from before it%c",
                where, gLiveFaultText, 10);
    std::fflush(stdout);
    liveNotice(line, false);
    // The crash log's tap (crashlog.h) wrote this fault up as it happened, before anything could catch it. Say
    // under it that it was caught, so the log is not read later as a crash that ended a session.
    if (FILE *f = std::fopen((Falcor::getRuntimeDirectory() / "crash.log").string().c_str(), "ab")) {
        std::fprintf(f, "  ^ CAUGHT: that fault was in live-reloaded code (%s); the reload was undone and the game went on.%c%c",
                     gLiveFaultText, 13, 10);
        std::fclose(f);
    }
}

// -- A RESTART KEEPS YOUR PLACE (same day) --------------------------------------
// Some edits cannot go into a running game at all -- a class that stores more,
// Falcor, the CUDA kernels -- and blink refuses those ("needs a restart"). So
// the restart is cheap: every 2 s while playing, where you are is written to
// build-live\resume.txt AS GAME ARGUMENTS, and run.bat appends them when it
// starts the game again. Ctrl+F8 (or /restart) writes it once more and exits
// with 75, which run.bat answers with a rebuild and that start; a crash while
// playing gets the same start (see run.bat). Height is not kept: you land on
// the ground below -- or start flying there, if you were.
inline int gLiveExitCode = 0;   // what onShutdown exits with: 75 = restart here
inline double gLiveResumeNext = 0.0;
inline void liveResumeWrite(double now, float x, float z, float yaw, float pitch, float tday, bool fly, bool force) {
    if (!force && now < gLiveResumeNext) return;
    gLiveResumeNext = now + 2.0;
    if (!std::isfinite(x) || !std::isfinite(z)) return;
    const std::filesystem::path dir = Falcor::getRuntimeDirectory() / ".." / "..";   // engine\build-live
    const std::filesystem::path tmp = dir / "resume.txt.tmp", out = dir / "resume.txt";
    if (FILE *f = std::fopen(tmp.string().c_str(), "wb")) {
        std::fprintf(f, "--cam-x %.2f --cam-z %.2f --yaw %.2f --pitch %.2f --time %.4f%s", x, z, yaw, pitch,
                     24.0f * tday, fly ? " --fly" : "");
        std::fclose(f);
        ::MoveFileExW(tmp.c_str(), out.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
}

}  // namespace v2

// Found by NAME in the PDB and called by blink -- so extern "C", never inline,
// and kept by the live build's /OPT:NOREF even though nothing here calls it.
// DEFINED IN main.cpp ONLY (V2_MAIN_UNIT): this header is in every
// ForestApp translation unit now, and a second definition is a link error.
#if defined(V2_MAIN_UNIT)
// blink writes its undo's address here when it attaches (see above)
extern "C" int (*__blink_rollback)(const void *context, char *message, size_t size) = nullptr;

// blink's own words for the HUD: a reload it REFUSED, and why ("needs a
// restart: v2::Bunnies changed size (4120 -> 4128 bytes)") -- see blink's
// layout check. Called on blink's thread, like __blink_release.
extern "C" __declspec(noinline) void __blink_notice(const char *text, int ok) {
    char line[200];
    std::snprintf(line, sizeof line, "%s%s", text ? text : "", ok ? "" : " - Ctrl+F8 restarts here");
    std::printf("live: %s%c", line, 10);
    std::fflush(stdout);
    v2::liveNotice(line, ok != 0);
    // the pending restart (see gLiveRestartWhy): the first reason stays up; blink clears it when the change is undone
    if (text && !ok && std::strncmp(text, "needs a restart: ", 17) == 0 && !v2::gLiveRestartWhy[0])
        std::snprintf(v2::gLiveRestartWhy, sizeof v2::gLiveRestartWhy, "%s", text + 17);
    if (text && ok && std::strcmp(text, "no restart needed any more") == 0) v2::gLiveRestartWhy[0] = 0;
}

extern "C" __declspec(noinline) void __blink_release(const char *changed, bool success) {
    if (success && v2::liveReloadTouchesTerrain(changed))
        v2::gLiveTerrainReloads.fetch_add(1, std::memory_order_release);
    // THE VR SHOWCASE REBUILT LIVE (vr.bat under blink, user 2026-11-06: "can you setup vr.bat with blink so I dont have
    // to keep shutting down the window"): a reload that touched the showcase's own code -- its scene is built once, at
    // load, so ForestApp::publishDeckVr builds it again with the new code when this count moves
    if (success && changed && (std::strstr(changed, "app_room") || std::strstr(changed, "vrheadset")))
        v2::gLiveVrReloads.fetch_add(1, std::memory_order_release);
    v2::gLiveNoticeText[0] = 0;
    v2::gLiveReloadOk.store(success, std::memory_order_relaxed);
    v2::gLiveReloadSeq.fetch_add(1, std::memory_order_release);
}
#endif
#endif
