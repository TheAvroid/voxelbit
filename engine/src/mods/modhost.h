#pragma once
// ---------------------------------------------------------------------------
// modhost.h -- PLAYER MODS: Lua scripts run inside the engine, in a sandbox.
//
// (user 2026-10-19: "create a system where the player in game can 'vibe code'
// from within the game ... then can open up my game, see what they pushed, and
// play it instantly." Plan: ~/.claude/plans/polymorphic-toasting-pancake.md.)
//
// This is phase 1: the VM, the sandbox and the `vb` API. Claude writing the
// script (/vibe) and the GitHub mod list come on top of it and only ever hand
// this class a string of Lua source.
//
// WHAT A MOD CAN DO is exactly the `vb` table (see vb_api in modhost.cpp) and
// plain Lua (string/table/math/utf8/coroutine). It cannot open a file, start a
// process, load a DLL or bytecode, or touch the network: io/os/package/debug
// are not even compiled into the exe (mods/lua_unity.cpp), and load/dofile/
// loadfile/string.dump/collectgarbage are removed from each state.
//
// WHAT A MOD CANNOT DO TO THE GAME: hang it or eat its memory. Each state has
// its own allocator capped at kMemCap, and a count hook checks a wall-clock
// deadline every kHookEvery instructions -- `while true do end` becomes an
// error. Any error stops THAT mod (message kept in lastError) and the frame
// goes on.
//
// THIS CLASS KNOWS NOTHING OF ForestApp: every way into the game is a
// std::function in ModHooks, set once by ForestApp::modsInit (app_console.cpp),
// so this file is cheap to include and a future native port of a mod is a
// direct translation of the hook it calls.
// ---------------------------------------------------------------------------
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct lua_State;

namespace v2 {

struct ModHooks {
    std::function<void(const std::string &)> say;    // a line under the crosshair
    std::function<void(const std::string &)> log;    // game.log (stdout)
    std::function<void(float *, float *, float *)> playerPos;   // feet, metres
    std::function<void(float *, float *, float *)> lookDir;     // unit vector
    std::function<void(float, float)> teleport;                 // x z, metres
    std::function<int(float, float, float, int)> dig;           // centre, radius in voxels -> voxels taken
    std::function<float(float, float)> groundY;                 // the ground's top at x z, metres
    std::function<float()> getHour;                             // 0..24
    std::function<void(float)> setHour;
    std::function<std::string(const std::string &)> command;    // a console line, already allow-listed
};

class ModHost {
public:
    static constexpr size_t kMemCap = 32u << 20;      // per mod
    static constexpr double kTickBudgetMs = 4.0;      // one on_tick / timer / command call
    static constexpr double kStartBudgetMs = 200.0;   // running the file the first time
    static constexpr int kHookEvery = 1000;           // instructions between clock checks

    ModHooks hooks;

    ModHost();
    ~ModHost();
    ModHost(const ModHost &) = delete;
    ModHost &operator=(const ModHost &) = delete;

    // Start `source` as a new mod called `name`. Returns its id (> 0), or 0
    // with *err set (a syntax error, or an error while it first ran).
    int start(const std::string &name, const std::string &source, std::string *err);
    bool stop(int id);
    void stopAll();
    // Called once a frame: timers, then every mod's on_tick(dt).
    void tick(float dt);
    // A console verb some mod registered with vb.on_command. False when no
    // mod owns it (the console then says "unknown command").
    bool command(const std::string &verb, const std::string &arg, std::string *reply);
    // One line per running mod: "id name".
    std::string list() const;
    size_t running() const;
    // The newest error, for the console and for /vibe fix later.
    std::string lastError;
    std::string lastErrorMod;

    struct Mod;   // (public so the C bindings in modhost.cpp can name it)

private:
    std::vector<std::unique_ptr<Mod>> mods_;
    int nextId_ = 1;
    // A MOD'S CALL CAN COME BACK IN: vb.cmd runs a console line, and the console
    // offers unknown verbs to command(). While inside a mod's call nothing is
    // erased from mods_ (stop only marks), and command() answers "not mine".
    int depth_ = 0;
    void fail(Mod &m, const std::string &what);
    void reap();
};

}   // namespace v2
