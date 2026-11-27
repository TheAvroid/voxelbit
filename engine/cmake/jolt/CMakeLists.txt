# ---------------------------------------------------------------------------
# Jolt Physics (engine/external/jolt, MIT, v5.7.0) as a static library for v1 -- the physics.bat sandbox's engine
# (V2_JOLT=1, player/joltworld.cpp; user 2026-11-26: "so we slowly move to jolt in steps?").
#
# ITS OWN DIRECTORY ON PURPOSE: Jolt.cmake sets CMAKE_CXX_STANDARD 17 and a few other variables as it goes; included
# here they stay here, and the engine keeps its own C++20. Only Jolt.cmake's source list and target are used -- not its
# Build/CMakeLists.txt, which would switch the MSVC runtime to the static one and clash with Falcor's /MD at link time.
# No instruction-set options are set, so no JPH_USE_* defines or /arch flags are pushed onto v1 (Jolt.cmake makes them
# PUBLIC): Jolt is built for the same baseline as the engine, and the two agree on every Jolt type's layout.
# ---------------------------------------------------------------------------
set(PHYSICS_REPO_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../external/jolt)
include(${PHYSICS_REPO_ROOT}/Jolt/Jolt.cmake)
# (Jolt's own warnings are Jolt's: not the engine's to fix)
if(MSVC)
    target_compile_options(Jolt PRIVATE /W0)
endif()
