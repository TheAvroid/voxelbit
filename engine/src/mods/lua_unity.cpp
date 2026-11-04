// ---------------------------------------------------------------------------
// lua_unity.cpp -- the Lua 5.4.7 interpreter, compiled INTO v1.exe.
//
// (user 2026-10-19: "can we take lua and embed it into the c++ engine as code?")
// Lua is ~30 small C files; they sit unmodified in mods/lua/ (MIT licence, see
// the end of mods/lua/lua.h) and this one translation unit includes them, the
// way Lua's own onelua.c does. No DLL, nothing to install: the exe still ships
// as one file.
//
// COMPILED AS C++, on purpose. Lua then raises its errors as C++ exceptions
// instead of longjmp (ldo.c, LUAI_THROW), so an error thrown through one of the
// engine's binding functions (mods/modhost.cpp) runs its destructors. Everything
// that includes lua.h must therefore NOT wrap it in extern "C" -- include lua.h,
// never lua.hpp.
//
// THE SANDBOX STARTS HERE: io, os, package (require/loadlib) and debug are NOT
// compiled in at all -- liolib.c, loslib.c, loadlib.c, ldblib.c and linit.c
// (which references them) are left out of the list below, so no mod can reach a
// file, a process or a DLL even if the sandbox in modhost.cpp had a hole.
// No PCH (CMakeLists: SKIP_PRECOMPILE_HEADERS) -- Lua's internal macros must not
// meet windows.h.
// ---------------------------------------------------------------------------

// onelua.c's setup: internal symbols stay inside this file
#define LUA_CORE
#define LUA_LIB
#define ltable_c
#define lvm_c
// THE C AND C++ HEADERS FIRST (Linux port, 2026-11-04): llex.c #defines next(ls), and lcode.c then includes
// <math.h> -- which under GCC pulls in <cmath> and with it std::next(it, n), and the macro eats it ("macro next
// passed 2 arguments"). MSVC's <math.h> does not reach the iterators, so this never showed on Windows. Included
// here, every later include of them is a no-op behind its guard, before any Lua macro exists.
#include <cctype>
#include <cerrno>
#include <cfloat>
#include <climits>
#include <clocale>
#include <cmath>
#include <csetjmp>
#include <csignal>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <math.h>
#include "mods/lua/lprefix.h"
#include "mods/lua/luaconf.h"
#undef LUAI_FUNC
#undef LUAI_DDEC
#undef LUAI_DDEF
#define LUAI_FUNC static
#define LUAI_DDEC(def) /* empty */
#define LUAI_DDEF static

// the core
#include "mods/lua/lzio.c"
#include "mods/lua/lctype.c"
#include "mods/lua/lopcodes.c"
#include "mods/lua/lmem.c"
#include "mods/lua/lundump.c"
#include "mods/lua/ldump.c"
#include "mods/lua/lstate.c"
#include "mods/lua/lgc.c"
#include "mods/lua/llex.c"
#include "mods/lua/lcode.c"
#include "mods/lua/lparser.c"
#include "mods/lua/ldebug.c"
#include "mods/lua/lfunc.c"
#include "mods/lua/lobject.c"
#include "mods/lua/ltm.c"
#include "mods/lua/lstring.c"
#include "mods/lua/ltable.c"
#include "mods/lua/ldo.c"
#include "mods/lua/lvm.c"
#include "mods/lua/lapi.c"

// the libraries a mod may have -- see the note above for the ones it may not
#include "mods/lua/lauxlib.c"
#include "mods/lua/lbaselib.c"
#include "mods/lua/lcorolib.c"
#include "mods/lua/lmathlib.c"
#include "mods/lua/lstrlib.c"
#include "mods/lua/ltablib.c"
#include "mods/lua/lutf8lib.c"
