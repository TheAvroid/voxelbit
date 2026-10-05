// gensplit.h -- the model generators compile in their OWN translation unit.
//
// (user 2026-10-04: "go ahead and do this" -- the compile-time pass.) The
// engine is one translation unit, and the model generators were the biggest
// part of its code generation: mammalgen::render alone took 6.5 s of the
// back end, the generators together about 13 s of it. Every edit anywhere --
// a UI string, a frame-loop tweak -- paid for all of them again, and so did
// every live reload (live.bat).
//
// So the engine build (CMake: V2_GEN_SPLIT) compiles each generator's
// BOUNDARY -- the handful of functions the rest of the engine calls -- in one
// place, platform/gen.cpp (V2_GEN_IMPL). Everywhere else sees a declaration.
// The heavy builders behind the boundary (render, apeFrame, pgTreeFrom's
// insides, ...) are inline helpers no other code calls, so main.cpp never
// generates code for them at all.
//
// HEADER-ONLY STILL WORKS, and must: the probes and tests include these
// headers on their own with neither macro defined, and then every boundary
// function is `inline` with its body, exactly as before.
//
// AT A BOUNDARY FUNCTION:
//
//     #if V2_GEN_DECL_ONLY
//     VoxModel frame(Species sp, int clip, int f);   // defined in platform/gen.cpp
//     #else
//     V2_GEN_INLINE VoxModel frame(Species sp, int clip, int f) { ... }
//     #endif
//
// Adding a generator call from outside its header? If it is not already one
// of these, make it one -- or the main build quietly compiles the generator
// into main.cpp again (it still WORKS, it is just slow again).
#pragma once

#if defined(V2_GEN_SPLIT) && !defined(V2_GEN_IMPL)
#define V2_GEN_DECL_ONLY 1
#else
#define V2_GEN_DECL_ONLY 0
#endif

#if defined(V2_GEN_SPLIT)
#define V2_GEN_INLINE          // the one out-of-line definition, in platform/gen.cpp
#else
#define V2_GEN_INLINE inline   // header-only: probes, tests, tools
#endif
