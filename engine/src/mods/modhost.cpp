// ---------------------------------------------------------------------------
// modhost.cpp -- the Lua sandbox and the `vb` API. Read modhost.h first.
// ---------------------------------------------------------------------------
#include "mods/modhost.h"

#include "mods/lua/lauxlib.h"
#include "mods/lua/lua.h"
#include "mods/lua/lualib.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>

namespace v2 {

namespace {
using Clock = std::chrono::steady_clock;
double msSince(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }
}   // namespace

struct ModHost::Mod {
    ModHost *host = nullptr;
    int id = 0;
    std::string name;
    lua_State *L = nullptr;
    size_t used = 0;              // bytes the allocator has handed out
    Clock::time_point deadline;   // the count hook's limit for the call in flight
    bool armed = false;
    bool dead = false;
    double clock = 0.0;           // seconds since start, vb.clock()
};

namespace {

// THE MEMORY CAP. Lua's allocator contract: a shrink or a free must never
// fail; a grow may return null, which Lua turns into a "not enough memory"
// error inside the mod -- caught like any other.
void *modAlloc(void *ud, void *ptr, size_t osize, size_t nsize) {
    auto *m = static_cast<ModHost::Mod *>(ud);
    const size_t old = ptr ? osize : 0;
    if (nsize == 0) {
        m->used -= std::min(m->used, old);
        std::free(ptr);
        return nullptr;
    }
    if (nsize > old && m->used - std::min(m->used, old) + nsize > ModHost::kMemCap) return nullptr;
    void *p = std::realloc(ptr, nsize);
    if (p) m->used = m->used - std::min(m->used, old) + nsize;
    return p;
}

ModHost::Mod *modOf(lua_State *L) {
    void *ud = nullptr;
    lua_getallocf(L, &ud);
    return static_cast<ModHost::Mod *>(ud);
}

// THE CLOCK CHECK -- every kHookEvery instructions. luaL_error throws (Lua is
// compiled as C++), unwinding to the lua_pcall that started the call.
//
// ONCE PAST THE DEADLINE IT FIRES ON EVERY INSTRUCTION, until the host's own
// call returns. Not every kHookEvery: `while true do pcall(function() while
// true do end end) end` spends all but a handful of each thousand instructions
// inside the inner pcall, so a hook every thousand always lands there, is
// always caught, and the loop never ends (it hung the harness, 2026-10-19).
// Firing on every instruction, the first one the mod runs after any pcall
// returns raises again, one level further out each time, until the error
// leaves the mod. guardedCall puts the count back for the next call.
void countHook(lua_State *L, lua_Debug *) {
    ModHost::Mod *m = modOf(L);
    if (m->armed && Clock::now() > m->deadline) {
        lua_sethook(L, countHook, LUA_MASKCOUNT, 1);
        luaL_error(L, "took too long (a loop that never ends?) -- stopped");
    }
}

float numArg(lua_State *L, int i) { return float(luaL_checknumber(L, i)); }

// ------------------------------------------------------------------ vb.*
int vbSay(lua_State *L) {
    ModHost::Mod *m = modOf(L);
    if (m->host->hooks.say) m->host->hooks.say(luaL_tolstring(L, 1, nullptr));
    return 0;
}

// print / vb.log: every argument, tab-separated, to game.log with the mod's name
int vbLog(lua_State *L) {
    ModHost::Mod *m = modOf(L);
    std::string line = "[mod " + m->name + "] ";
    const int n = lua_gettop(L);
    for (int i = 1; i <= n; ++i) {
        if (i > 1) line += '\t';
        line += luaL_tolstring(L, i, nullptr);
        lua_pop(L, 1);
    }
    if (m->host->hooks.log) m->host->hooks.log(line);
    return 0;
}

int vbPos(lua_State *L) {
    ModHost::Mod *m = modOf(L);
    float x = 0, y = 0, z = 0;
    if (m->host->hooks.playerPos) m->host->hooks.playerPos(&x, &y, &z);
    lua_pushnumber(L, x);
    lua_pushnumber(L, y);
    lua_pushnumber(L, z);
    return 3;
}

int vbLook(lua_State *L) {
    ModHost::Mod *m = modOf(L);
    float x = 0, y = 0, z = 1;
    if (m->host->hooks.lookDir) m->host->hooks.lookDir(&x, &y, &z);
    lua_pushnumber(L, x);
    lua_pushnumber(L, y);
    lua_pushnumber(L, z);
    return 3;
}

int vbTp(lua_State *L) {
    ModHost::Mod *m = modOf(L);
    const float x = numArg(L, 1), z = numArg(L, 2);
    if (m->host->hooks.teleport) m->host->hooks.teleport(x, z);
    return 0;
}

int vbDig(lua_State *L) {
    ModHost::Mod *m = modOf(L);
    const float x = numArg(L, 1), y = numArg(L, 2), z = numArg(L, 3);
    const int r = std::clamp(int(luaL_optinteger(L, 4, 3)), 1, 8);
    lua_pushinteger(L, m->host->hooks.dig ? m->host->hooks.dig(x, y, z, r) : 0);
    return 1;
}

int vbGround(lua_State *L) {
    ModHost::Mod *m = modOf(L);
    const float x = numArg(L, 1), z = numArg(L, 2);
    lua_pushnumber(L, m->host->hooks.groundY ? m->host->hooks.groundY(x, z) : 0.0f);
    return 1;
}

int vbHour(lua_State *L) {
    ModHost::Mod *m = modOf(L);
    if (lua_gettop(L) >= 1 && m->host->hooks.setHour) m->host->hooks.setHour(numArg(L, 1));
    lua_pushnumber(L, m->host->hooks.getHour ? m->host->hooks.getHour() : 12.0f);
    return 1;
}

int vbClock(lua_State *L) {
    lua_pushnumber(L, modOf(L)->clock);
    return 1;
}

int vbCmd(lua_State *L) {
    ModHost::Mod *m = modOf(L);
    const char *line = luaL_checkstring(L, 1);
    const std::string reply = m->host->hooks.command ? m->host->hooks.command(line) : std::string();
    lua_pushlstring(L, reply.data(), reply.size());
    return 1;
}

// The parts of `vb` written in Lua: timers, the per-frame entry the host calls,
// and the command table. Runs inside the sandbox like the mod itself.
const char *kPrelude = R"LUA(
local vb = vb
local ticks, timers, cmds = {}, {}, {}
function vb.on_tick(fn) ticks[#ticks + 1] = fn end
function vb.after(seconds, fn) timers[#timers + 1] = {t = vb.clock() + seconds, fn = fn} end
function vb.every(seconds, fn)
  local function again() fn(); vb.after(seconds, again) end
  vb.after(seconds, again)
end
function vb.on_command(name, fn) cmds[string.lower(name)] = fn end
function __vb_tick(dt)
  local now = vb.clock()
  local due = {}
  for i = #timers, 1, -1 do
    if timers[i].t <= now then due[#due + 1] = timers[i].fn; table.remove(timers, i) end
  end
  for i = #due, 1, -1 do due[i]() end
  for _, fn in ipairs(ticks) do fn(dt) end
end
function __vb_has_cmd(name) return cmds[name] ~= nil end
function __vb_cmd(name, arg)
  local r = cmds[name](arg)
  if r == nil then return "" end
  return tostring(r)
end
)LUA";

// Build one sandboxed state. Only the safe libraries exist in the exe at all
// (lua_unity.cpp); of those, the functions that load code from outside or
// reach the collector are taken out of _G here.
lua_State *makeState(ModHost::Mod *m) {
    lua_State *L = lua_newstate(modAlloc, m);
    if (!L) return nullptr;
    const luaL_Reg libs[] = {{LUA_GNAME, luaopen_base},       {LUA_TABLIBNAME, luaopen_table},
                             {LUA_STRLIBNAME, luaopen_string}, {LUA_MATHLIBNAME, luaopen_math},
                             {LUA_UTF8LIBNAME, luaopen_utf8},  {LUA_COLIBNAME, luaopen_coroutine}};
    for (const luaL_Reg &lib : libs) {
        luaL_requiref(L, lib.name, lib.func, 1);
        lua_pop(L, 1);
    }
    for (const char *gone : {"dofile", "loadfile", "load", "collectgarbage"}) {
        lua_pushnil(L);
        lua_setglobal(L, gone);
    }
    lua_getglobal(L, "string");
    lua_pushnil(L);
    lua_setfield(L, -2, "dump");
    lua_pop(L, 1);
    lua_pushcfunction(L, vbLog);
    lua_setglobal(L, "print");

    lua_newtable(L);   // vb
    const luaL_Reg vb[] = {{"say", vbSay},   {"log", vbLog},   {"dig", vbDig}, {"ground", vbGround}, {"hour", vbHour},
                           {"clock", vbClock}, {"cmd", vbCmd}, {nullptr, nullptr}};
    luaL_setfuncs(L, vb, 0);
    lua_newtable(L);   // vb.player
    const luaL_Reg player[] = {{"pos", vbPos}, {"look", vbLook}, {"tp", vbTp}, {nullptr, nullptr}};
    luaL_setfuncs(L, player, 0);
    lua_setfield(L, -2, "player");
    lua_setglobal(L, "vb");
    lua_sethook(L, countHook, LUA_MASKCOUNT, ModHost::kHookEvery);
    return L;
}

// Run what is on top of the stack (a function and `nargs` args under it) with
// a deadline. False with *err set on any error -- the mod's or the clock's.
bool guardedCall(ModHost::Mod &m, int nargs, int nres, double budgetMs, std::string *err) {
    m.deadline = Clock::now() + std::chrono::microseconds(int64_t(budgetMs * 1000.0));
    m.armed = true;
    lua_sethook(m.L, countHook, LUA_MASKCOUNT, ModHost::kHookEvery);   // (a timeout left it at 1)
    const int rc = lua_pcall(m.L, nargs, nres, 0);
    m.armed = false;
    if (rc == LUA_OK) return true;
    const char *msg = lua_tostring(m.L, -1);
    *err = msg ? msg : "error (no message)";
    lua_pop(m.L, 1);
    return false;
}

}   // namespace

ModHost::ModHost() = default;
ModHost::~ModHost() { stopAll(); }

int ModHost::start(const std::string &name, const std::string &source, std::string *err) {
    auto m = std::make_unique<Mod>();
    m->host = this;
    m->id = nextId_;
    m->name = name;
    m->L = makeState(m.get());
    if (!m->L) {
        *err = "could not make a Lua state";
        return 0;
    }
    std::string why;
    // the prelude, then the mod -- text only ("t"): no precompiled bytecode,
    // which is the classic way out of a Lua sandbox
    bool ok = luaL_loadbufferx(m->L, kPrelude, std::strlen(kPrelude), "=vb", "t") == LUA_OK &&
              guardedCall(*m, 0, 0, kStartBudgetMs, &why);
    if (ok) {
        const std::string chunk = "=" + name;
        if (luaL_loadbufferx(m->L, source.data(), source.size(), chunk.c_str(), "t") != LUA_OK) {
            const char *msg = lua_tostring(m->L, -1);
            why = msg ? msg : "syntax error";
            ok = false;
        } else {
            ok = guardedCall(*m, 0, 0, kStartBudgetMs, &why);
        }
    } else if (why.empty()) {
        why = "the vb prelude did not load";
    }
    if (!ok) {
        lua_close(m->L);
        m->L = nullptr;
        *err = why;
        lastError = why;
        lastErrorMod = name;
        return 0;
    }
    ++nextId_;
    mods_.push_back(std::move(m));
    return mods_.back()->id;
}

void ModHost::fail(Mod &m, const std::string &what) {
    lastError = what;
    lastErrorMod = m.name;
    if (hooks.log) hooks.log("[mod " + m.name + "] stopped: " + what);
    if (hooks.say) hooks.say("mod " + m.name + " stopped: " + what);
    m.dead = true;
}

void ModHost::reap() {
    if (depth_ > 0) return;   // inside a mod's call -- the outer caller reaps
    for (auto &m : mods_)
        if (m->dead && m->L) {
            lua_close(m->L);
            m->L = nullptr;
        }
    mods_.erase(std::remove_if(mods_.begin(), mods_.end(), [](const std::unique_ptr<Mod> &m) { return !m->L; }), mods_.end());
}

bool ModHost::stop(int id) {
    for (auto &m : mods_)
        if (m->id == id && !m->dead) {
            m->dead = true;
            reap();
            return true;
        }
    return false;
}

void ModHost::stopAll() {
    for (auto &m : mods_) m->dead = true;
    reap();
}

void ModHost::tick(float dt) {
    if (mods_.empty()) return;
    // by index: a mod's call can start or stop mods only through the console,
    // and vb.cmd's allow-list keeps /mod off it -- but stay safe if that changes
    ++depth_;
    for (size_t i = 0; i < mods_.size(); ++i) {
        Mod &m = *mods_[i];
        if (m.dead) continue;
        m.clock += double(dt);
        lua_getglobal(m.L, "__vb_tick");
        lua_pushnumber(m.L, dt);
        std::string why;
        if (!guardedCall(m, 1, 0, kTickBudgetMs, &why)) fail(m, why);
    }
    --depth_;
    reap();
}

bool ModHost::command(const std::string &verb, const std::string &arg, std::string *reply) {
    if (depth_ > 0) return false;   // a mod's own vb.cmd -- mods' verbs are not open to mods
    struct Depth {
        int &d;
        explicit Depth(int &d) : d(d) { ++d; }
        ~Depth() { --d; }
    };
    bool owned = false;
    {
    Depth guard(depth_);
    for (size_t i = 0; i < mods_.size(); ++i) {
        Mod &m = *mods_[i];
        if (m.dead) continue;
        lua_getglobal(m.L, "__vb_has_cmd");
        lua_pushlstring(m.L, verb.data(), verb.size());
        std::string why;
        if (!guardedCall(m, 1, 1, kTickBudgetMs, &why)) {
            fail(m, why);
            continue;
        }
        const bool has = lua_toboolean(m.L, -1);
        lua_pop(m.L, 1);
        if (!has) continue;
        lua_getglobal(m.L, "__vb_cmd");
        lua_pushlstring(m.L, verb.data(), verb.size());
        lua_pushlstring(m.L, arg.data(), arg.size());
        if (!guardedCall(m, 2, 1, kTickBudgetMs, &why)) {
            fail(m, why);
            *reply = "mod " + m.name + " stopped: " + why;
        } else {
            size_t n = 0;
            const char *s = lua_tolstring(m.L, -1, &n);
            *reply = s ? std::string(s, n) : std::string();
            lua_pop(m.L, 1);
        }
        owned = true;
        break;
    }
    }
    reap();
    return owned;
}

std::string ModHost::list() const {
    std::string out;
    for (const auto &m : mods_)
        if (!m->dead) out += std::to_string(m->id) + "  " + m->name + "\n";
    return out;
}

size_t ModHost::running() const {
    size_t n = 0;
    for (const auto &m : mods_) n += m->dead ? 0 : 1;
    return n;
}

}   // namespace v2
