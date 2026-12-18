# ---------------------------------------------------------------------------
# v2 -- an endless voxel pine forest, path traced on NVIDIA Falcor.
#
# This is NOT a standalone CMake project. It is added by Falcor's own
# CMakeLists.txt, which is configured with
#
#     -DFALCOR_EXTERNAL_APP_DIR=C:/voxelbit/engine
#
# by build.bat next to this file. Falcor stays the top-level project because
# several of its rules copy data/ and scripts/ relative to CMAKE_SOURCE_DIR;
# what moves is the BINARY directory, which build.bat points here -- so
# v2.exe, Falcor.dll and every shader land under v2/build/bin and this tree
# is self-contained even though the framework lives elsewhere.
# ---------------------------------------------------------------------------

add_falcor_executable(v1)
# A WINDOWS PROGRAM, NOT A CONSOLE ONE (user 2026-10-25: "theres a terminal box that pops up ... make sure these terminal
# boxes DO NOT pop up across all .bats and exe's"): as a console program every launch without a console of its own --
# the installed game's double-click, a `start` from a .bat -- got a new console window, hidden by main() only once the
# process was up. A windows program never gets one. Its main() stays main() (the entry below); its output still goes
# wherever a launcher redirects it (run.log, player.log), and from a terminal main.cpp attaches to that terminal.
set_target_properties(v1 PROPERTIES WIN32_EXECUTABLE TRUE)
target_link_options(v1 PRIVATE /ENTRY:mainCRTStartup)

target_sources(v1 PRIVATE
    # THE EXE'S OWN ICON -- see src/platform/voxelbit.rc for why this is a
    # resource and not a runtime call. MSVC compiles .rc through CMake with no
    # extra wiring; on a non-Windows host it would simply not be built, and
    # this engine is Windows-only.
    src/platform/voxelbit.rc
    src/platform/main.cpp
    # every command-line flag, as one table -- see platform/args.h
    src/platform/args.h
    src/platform/args.cpp
    # THE MODEL GENERATORS, COMPILED ON THEIR OWN (2026-10-04) -- see
    # src/core/gensplit.h. Their boundary functions are defined here and only
    # declared in main.cpp, which took ~13 s of code generation out of every
    # edit that does not touch a generator.
    src/platform/gen.cpp

    # FORESTAPP'S METHOD BODIES, ONE TRANSLATION UNIT PER TOPIC (2026-10-04).
    # The class is still declared in app.h with the .inl files below included
    # inside it; tools/outline.py moved every body of ten lines or more out of
    # the .inl into the .cpp of the same name. An edit to a body recompiles that
    # one file instead of the whole engine. See platform/app_unit.h.
    src/platform/app_unit.h
    # the shipped archive of the .vox models -- see core/assetpak.h
    src/core/assetpak.h
    src/core/assetpak.cpp
    src/platform/app_capture.cpp
    src/platform/app_frame.cpp
    src/platform/app_input.cpp
    src/platform/app_load.cpp
    src/platform/app_offline.cpp
    src/platform/app_tests_interaction.cpp
    src/platform/app_tests_terrain.cpp
    src/platform/app_window.cpp
    src/player/app_actions.cpp
    src/player/app_bot.cpp
    src/player/app_zombie.cpp
    src/player/app_team.cpp
    src/player/app_car.cpp
    src/player/app_mapedit.cpp
    src/player/app_net.cpp
    src/platform/netplay.cpp
    src/platform/discord.cpp
    src/platform/crashsend.cpp
    src/player/botbrain.cpp
    src/ui/app_cinema.cpp
    src/ui/app_console.cpp
    src/ui/app_gui.cpp
    src/ui/app_hud.cpp
    src/ui/app_web.cpp
    src/platform/webpanel.cpp
    src/ui/app_locate.cpp
    src/ui/app_room.cpp
    src/ui/app_redstone.cpp   # (redstone.bat's lever, wire and bulb -- 2026-12-12)
    src/world/app_ground.cpp
    src/world/app_physwatch.cpp   # (V2_PHYS_WATCH -- physics.bat's watch, 2026-11-26)
    src/world/app_cave.cpp
    src/world/app_tunnel.cpp
    src/world/app_bridge.cpp
    src/world/app_spawn.cpp
    src/world/app_sun.cpp

    # WORLD'S METHOD BODIES, BY TOPIC (2026-10-04) -- world/world.h keeps the
    # class, its members and every comment; these hold the long bodies. Each
    # includes world/world.h alone, so it parses a fraction of the engine.
    src/world/world_held.cpp
    src/world/world_bands.cpp
    src/world/world_loose.cpp
    src/world/world_fall.cpp
    src/world/world_shatter.cpp
    src/world/world_debris.cpp
    src/world/world_edits.cpp
    src/world/world_arcade.cpp
    src/world/world_stream.cpp
    src/world/world_accel.cpp
    src/world/world_level.cpp
    src/world/demtiles.h
    src/world/demtiles.cpp     # the ground's data from disk, in tiles
    src/world/mapstream.cpp    # the map from a server: its files and its ground's tiles (--map-url)
    src/world/rocktiles.h
    src/world/rocktiles.cpp    # the lidar rocks from disk, in tiles
    src/world/tilepack.h
    src/world/tilepack.cpp     # ...both packed a tile at a time (VBTILE2 / VBROCKS2, Windows' Compression API)
    src/world/bedtiles.h
    src/world/bedtiles.cpp     # a lake's bed from disk, in tiles (Lake Tahoe)
    src/world/treestream.h
    src/world/treestream.cpp   # the lidar trees, by region
    src/world/clipground.h
    src/world/clipground.cpp   # the streamed ground (the streaming test)
    src/world/groundmesh.cpp   # ...and its triangles, for the bounce and sun rays (Kebler step 2)
    src/world/world_tlas.cpp   # the top-level structure (was world_far.cpp, 2026-10-09)
    # THE WIND (2026-10-05) -- NVIDIA Flow on its own thread; see world_wind.h
    src/world/world_wind.h
    src/world/world_wind.cpp
    # THE CAMPFIRES' FLAME (2026-12-03) -- NVIDIA Flow on a thread and a device of its own; see world_campflame.h
    src/world/world_campflame.h
    src/world/world_campflame.cpp

    # THE OTHER BIG CLASSES' METHOD BODIES (2026-10-04) -- one .cpp per header,
    # beside it, so a class's own helpers still inline into each other. Each
    # includes only its own header (videoedit and particles: app_unit.h).
    src/ai/lake.cpp
    src/ai/bunnies.cpp
    src/ai/critters.cpp
    src/ai/birds.cpp
    src/player/helditem.cpp
    src/render/tracer.cpp
    src/player/physics.cpp
    src/player/pxcar.cpp      # (the car on PhysX's Vehicle SDK -- 2026-11-20)
    src/ai/butterflies.cpp
    src/ui/assetedit.cpp
    src/render/clusters.cpp
    src/player/arrows.cpp
    src/ai/bees.cpp
    src/platform/recorder.cpp
    src/platform/streamer.cpp
    src/platform/screengrab.cpp
    src/player/drops.cpp
    src/ai/birdflock.cpp
    src/ai/lifehit.cpp
    src/render/nrcsdk.cpp
    src/render/fsr.cpp
    src/render/framewarp.cpp  # (Reflex 2 Frame Warp, dev test only -- 2026-12-16)
    src/platform/videoedit.cpp
    src/render/particles.cpp
    src/render/waveworks.cpp

    src/platform/app.h

    # app.h's body, split by topic. These are #included INSIDE ForestApp,
    # not compiled on their own -- listed so they show up in IDEs.
    src/platform/app_capture.inl
    src/platform/app_frame.inl
    src/platform/app_input.inl
    src/platform/app_load.inl
    src/platform/app_offline.inl
    src/platform/app_tests_interaction.inl
    src/platform/app_tests_terrain.inl
    src/platform/app_window.inl
    src/player/app_actions.inl
    src/player/app_bot.inl
    src/player/app_zombie.inl
    src/player/app_team.inl
    src/player/app_car.inl
    src/player/app_mapedit.inl
    src/player/botbrain.h
    src/ui/app_console.inl
    src/ui/app_gui.inl
    src/ui/app_hud.inl
    src/ui/compass.h
    src/ui/app_locate.inl
    src/ui/app_room.inl
    src/world/app_ground.inl
    src/world/app_cave.inl
    src/world/app_bridge.inl
    src/world/cavegen.h
    src/world/app_spawn.inl
    src/world/app_sun.inl

    src/core/defaults.h
    src/core/noise.h
    src/core/vecmath.h

    src/player/collide.h
    src/world/daynight.h
    src/world/sky.h
    src/voxel/vox.h
    src/world/voxelworld.h

    src/render/camera.h
    src/player/arrows.h
    src/player/bow.h
    src/player/helditem.h
    src/ui/holotext.h
    src/player/player.h
    src/platform/recorder.h
    src/platform/mfvideo.h
    src/platform/videoedit.h

    src/render/tracer.h
    src/world/world.h
    src/render/ddgi.h
    src/render/sharc.h
    src/render/streamline.h
    src/render/neural.h
    src/render/nrc.h
    src/render/restir.h
    src/render/atmosphere.h
    src/render/volfog.h
    src/render/cuda.h
    src/render/clusters.h
    src/player/physics.h
    src/render/cuda/kernels.cu

    shaders/Shared.slang
    shaders/Vecmath.slang
    shaders/BlueNoise.slang
    shaders/Material.slang
    shaders/Sky.slang
    shaders/Stars.slang
    shaders/Atmosphere.slang
    shaders/AtmoTransmittance.cs.slang
    shaders/AtmoMultiScatter.cs.slang
    shaders/AtmoSkyView.cs.slang
    shaders/Trace.cs.slang
    # Trace.cs.slang's pieces -- plain #includes of it, split 2026-10-04
    shaders/TraceSurface.slang
    shaders/TraceWater.slang
    shaders/TraceGround.slang
    shaders/TraceRadiance.slang
    shaders/TraceLights.slang
    shaders/TraceFog.slang
    shaders/TraceOverlay.slang
    shaders/ProbeTrace.cs.slang
    shaders/Ddgi.slang
    shaders/Sharc.slang
    shaders/SharcResolve.cs.slang
    shaders/Demodulate.cs.slang
    shaders/Remodulate.cs.slang
    shaders/FsrPrefilter.cs.slang   # the grain out before AMD FSR (render/fsr.h)
    shaders/NeuralProbe.cs.slang
    shaders/Nrc.slang
    shaders/NrcSdk.slang
    shaders/NrcSdkResolve.cs.slang
    shaders/VoxelKey.slang
    shaders/Restir.slang
    shaders/RestirWorld.slang
    shaders/Clouds.slang
    shaders/CloudFill.cs.slang
    shaders/Cumulus.slang
    shaders/CumulusGen.slang
    shaders/CumulusFill.cs.slang
    shaders/CumulusComposite.cs.slang
    shaders/BlockyClouds.slang
    shaders/WaterWaves.cs.slang
    shaders/WaterSim.cs.slang
    shaders/OceanFFT.cs.slang
    shaders/RippleSim.cs.slang   # the pond's own ripples, Crest's dynamic waves (render/ripplesim.h -- water.bat)
    shaders/WaveWorksAdapt.cs.slang
    shaders/WaterGrid.cs.slang
    shaders/SurfSim.cs.slang
    shaders/VolFog.slang
    shaders/VolFogInject.cs.slang
    shaders/RestirTemporal.cs.slang
    shaders/RestirSpatial.cs.slang
    shaders/NrcTrain.cs.slang
    shaders/NrcUpdate.cs.slang
    shaders/Tonemap.cs.slang
    shaders/Bloom.cs.slang
    shaders/Exposure.cs.slang
    shaders/Crosshair.ps.slang
    shaders/Hitmarker.ps.slang   # the hitmarker round the crosshair (ui/app_hud.cpp drawCrosshair)
    shaders/Compass.ps.slang   # the compass above the coords, inverting what is under it (ui/app_hud.cpp drawCompassPass)
    shaders/Vitals.ps.slang
    shaders/GameOver.ps.slang
    shaders/WebRec.ps.slang   # the web window into a recording (ui/app_web.cpp drawWebRec)

    shaders/CaptureNv12.cs.slang
    shaders/PreviewNv12.cs.slang
    shaders/EditComposite.cs.slang

    shaders/ClipUpload.cs.slang   # the ground clipmap's rectangles on Vulkan (world/clipground.cpp)
)

# ---------------------------------------------------------------------------
# The screen recorder (R) and the editing panel behind it.
#
# Media Foundation, not NVENC -- the reasoning is at the top of
# src/platform/mfvideo.h. The practical consequence is these four import
# libraries and no vendored SDK at all: mfplat and mfuuid are the platform and
# its GUIDs, mfreadwrite is the sink writer and the source reader, and mf is
# where MFTranscodeContainerType_MPEG4 lives. shell32 is the "show the take"
# button, which asks Explorer to select the file.
#
# All four ship with Windows, so unlike DLSS, RTXGI and PhysX below there is
# nothing to find and nothing to guard on -- the recorder is not an optional
# feature of this build.
# ---------------------------------------------------------------------------
target_link_libraries(v1 PRIVATE mfplat.lib mfreadwrite.lib mfuuid.lib mf.lib shell32.lib)
# the world's packed tiles (src/world/tilepack.cpp): Windows' Compression API, cabinet.dll -- nothing to ship
target_link_libraries(v1 PRIVATE Cabinet.lib)
# THE OTHER PLAYERS' LINE (platform/netplay.cpp, 2026-11-01): winsock2.h has to come before windows.h, which the
# precompiled header already holds
# NVIDIA BLAST'S STRESS SOLVER (user 2026-11-28, physics.bat: "implement the blasts stress solver") -- its core,
# source/shared/stress_solver (BSD-3, notices/physx-flow-blast.md), compiled in whole; player/hingestress.cpp drives it on a
# felled tree's hinge. Blast's own code: no PCH, its own include roots, warnings off (theirs, not ours)
set(V2_BLAST_DIR ${CMAKE_CURRENT_SOURCE_DIR}/external/physx/blast)
target_sources(v1 PRIVATE src/player/hingestress.cpp ${V2_BLAST_DIR}/source/shared/stress_solver/stress.cpp)
set_source_files_properties(src/player/hingestress.cpp ${V2_BLAST_DIR}/source/shared/stress_solver/stress.cpp PROPERTIES
    SKIP_PRECOMPILE_HEADERS ON
    INCLUDE_DIRECTORIES "${V2_BLAST_DIR}/source/shared/stress_solver;${V2_BLAST_DIR}/include/shared/NvFoundation;${V2_BLAST_DIR}/include/globals;${V2_BLAST_DIR}/include/lowlevel")
set_source_files_properties(${V2_BLAST_DIR}/source/shared/stress_solver/stress.cpp PROPERTIES COMPILE_OPTIONS "/W0;/WX-")
set_source_files_properties(src/platform/netplay.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
# "Playing voxelbit" on Discord (platform/discord.cpp, 2026-11-24): its own small includes, no Falcor
set_source_files_properties(src/platform/discord.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
# players' crash reports to the VPS (platform/crashsend.cpp, 2026-11-25): the same -- http.h + windows.h of its own
set_source_files_properties(src/platform/crashsend.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
target_link_libraries(v1 PRIVATE ws2_32.lib)

# ---------------------------------------------------------------------------
# The forest ambience (src/platform/audio.h).
#
# One more in-box import library and still no vendored SDK: xaudio2.lib in the
# Windows SDK is the stub for XAudio2.9, which has shipped in Windows since 10
# and needs no redistributable. The DECODER is the Media Foundation above --
# the source reader that already exists for the recorder turns the mp3 into
# PCM, so audio costs this single line rather than a third-party mp3 library.
# ---------------------------------------------------------------------------
target_link_libraries(v1 PRIVATE xaudio2.lib)

target_include_directories(v1 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

# ---------------------------------------------------------------------------
# The CUDA half.
#
# Falcor already turned the CUDA language on for the whole project (it uses it
# for its own interop), so nvcc is configured and there is nothing to find. What
# is left is telling it which GPU to generate for and letting the .cu see
# Falcor's headers.
#
# 89 IS ADA, which is this machine's 4070. Real code rather than PTX, so there
# is no JIT pause the first time a kernel runs -- and 75 alongside it as a
# floor, because PTX for Turing will JIT forward onto anything newer. Compiling
# for every architecture NVIDIA ships would quadruple the build for hardware
# nobody here has.
# ---------------------------------------------------------------------------
# ---------------------------------------------------------------------------
# NVAPI, for RTX Mega Geometry.
#
# Falcor is configured with FALCOR_HAS_NVAPI=0 and that is left alone -- its
# NVAPI use is for shader intrinsics and ray tracing validation, neither of
# which v2 wants, and turning it on would change how Falcor compiles every
# shader. v2 links NVAPI for ITSELF instead and calls it with the ID3D12Device
# Falcor already made. See src/render/clusters.h for why this is the cheap door.
#
# Absent, v2 builds and runs exactly as before and says clusters are off.
# ---------------------------------------------------------------------------
set(V2_NVAPI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/external/nvapi CACHE PATH "NVAPI checkout")
if(EXISTS ${V2_NVAPI_DIR}/nvapi.h AND EXISTS ${V2_NVAPI_DIR}/amd64/nvapi64.lib)
    message(STATUS "v1: NVAPI from ${V2_NVAPI_DIR}")
    target_include_directories(v1 PRIVATE ${V2_NVAPI_DIR})
    target_link_libraries(v1 PRIVATE ${V2_NVAPI_DIR}/amd64/nvapi64.lib)
    target_compile_definitions(v1 PRIVATE V2_HAS_NVAPI=1)
else()
    message(STATUS "v1: no NVAPI at ${V2_NVAPI_DIR} -- building without cluster operations")
endif()

# ---------------------------------------------------------------------------
# NVIDIA WaveWorks 2.0 (user 2026-11-14: "implement nvidia wave works 2 and replace our current water"): the 2020 static
# D3D12 library and its NVRHI, in external/waveworks (include/ + lib/). render/waveworks.cpp drives it; absent, the game
# builds and the water toggle skips it.
# ---------------------------------------------------------------------------
set(V2_WAVEWORKS_DIR ${CMAKE_CURRENT_SOURCE_DIR}/external/waveworks CACHE PATH "NVIDIA WaveWorks 2")
if(EXISTS ${V2_WAVEWORKS_DIR}/include/GFSDK_WaveWorks.h AND EXISTS ${V2_WAVEWORKS_DIR}/lib/NVWaveWorks_static.d3d12.lib)
    message(STATUS "v1: WaveWorks 2 from ${V2_WAVEWORKS_DIR}")
    target_include_directories(v1 PRIVATE ${V2_WAVEWORKS_DIR}/include)
    target_link_libraries(v1 PRIVATE ${V2_WAVEWORKS_DIR}/lib/NVWaveWorks_static.d3d12.lib ${V2_WAVEWORKS_DIR}/lib/nvrhi_d3d12.lib
                          d3d12 dxgi dxguid)
    target_compile_definitions(v1 PRIVATE V2_HAS_WAVEWORKS=1)
else()
    message(STATUS "v1: no WaveWorks at ${V2_WAVEWORKS_DIR} -- the water toggle skips it")
endif()

# ---------------------------------------------------------------------------
# NVIDIA PhysX 5.
#
# Built once by build_physx.bat, which explains why it needs its own script:
# PhysX's presets stop at Visual Studio 2022 and this machine has 2026, so v2
# adds a Ninja preset instead -- Ninja does not care which Visual Studio it is.
#
# THE LIBRARY DIRECTORY IS SEARCHED FOR, NOT SPELLED OUT. PhysX names its output
# after the toolchain and CRT it was built with -- win.x86_64.vc17.md and so on
# -- and that name changes with the preset. Globbing for the checked/release
# directory that actually exists is more honest than hardcoding a string that
# will be wrong the first time anything about the build changes.
#
# Absent, v2 builds and runs exactly as before, on collide.h, and says physics
# is unavailable at startup.
# ---------------------------------------------------------------------------
set(V2_PHYSX_DIR ${CMAKE_CURRENT_SOURCE_DIR}/external/physx/physx CACHE PATH "PhysX 5 SDK")
file(GLOB V2_PHYSX_LIBDIRS "${V2_PHYSX_DIR}/bin/*/release")
list(LENGTH V2_PHYSX_LIBDIRS V2_PHYSX_NDIRS)

if(EXISTS ${V2_PHYSX_DIR}/include/PxPhysicsAPI.h AND V2_PHYSX_NDIRS GREATER 0)
    list(GET V2_PHYSX_LIBDIRS 0 V2_PHYSX_LIB)
    message(STATUS "v1: PhysX from ${V2_PHYSX_LIB}")
    target_include_directories(v1 PRIVATE ${V2_PHYSX_DIR}/include)
    # The static halves (extensions, the character controller) and the shared
    # core. PhysXCommon and PhysXFoundation are pulled in by PhysX itself but
    # named here anyway, because link order on Windows is not transitive.
    foreach(pxlib PhysX_64 PhysXCommon_64 PhysXFoundation_64 PhysXCooking_64
                  PhysXExtensions_static_64 PhysXCharacterKinematic_static_64
                  PhysXPvdSDK_static_64 PhysXVehicle_static_64)   # (Vehicle2 -- the car, src/player/pxcar.cpp)
        if(EXISTS ${V2_PHYSX_LIB}/${pxlib}.lib)
            target_link_libraries(v1 PRIVATE ${V2_PHYSX_LIB}/${pxlib}.lib)
        endif()
    endforeach()
    target_compile_definitions(v1 PRIVATE V2_HAS_PHYSX=1)

    # The shared ones are loaded by name from beside the exe, like every other
    # runtime in this tree.
    file(GLOB V2_PHYSX_DLLS "${V2_PHYSX_LIB}/*.dll")
    foreach(pxdll ${V2_PHYSX_DLLS})
        add_custom_command(TARGET v1 POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${pxdll} $<TARGET_FILE_DIR:v1>
            VERBATIM)
    endforeach()
else()
    message(STATUS "v1: no PhysX build under ${V2_PHYSX_DIR}/bin -- run build_physx.bat; "
                   "building without rigid body physics")
endif()

# ---------------------------------------------------------------------------
# Jolt Physics -- the physics.bat SANDBOX's engine (user 2026-11-26: "I want to have better physics... what if we
# switched to jolt?" -> "go ahead with everything and put it exclusively on physics.bat"). V2_JOLT=1 (set by
# physics.bat only) puts the whole Physics scene on Jolt (player/joltworld.cpp); unset, PhysX as ever. Fetched into
# external/jolt (git clone --branch v5.7.0 https://github.com/jrouwe/JoltPhysics.git jolt), built by cmake/jolt.
# Absent: player/joltworld_stub.cpp, and V2_JOLT says so and stays on PhysX.
# ---------------------------------------------------------------------------
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/external/jolt/Jolt/Jolt.cmake)
    add_subdirectory(cmake/jolt)
    target_link_libraries(v1 PRIVATE Jolt)
    target_sources(v1 PRIVATE src/player/joltworld.cpp)
    set_source_files_properties(src/player/joltworld.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
    target_compile_definitions(v1 PRIVATE V2_HAS_JOLT=1)
    message(STATUS "v1: Jolt Physics from external/jolt (V2_JOLT=1 -- physics.bat)")
else()
    target_sources(v1 PRIVATE src/player/joltworld_stub.cpp)
    message(STATUS "v1: no external/jolt -- V2_JOLT unavailable, PhysX only")
endif()

# ---------------------------------------------------------------------------
# NVIDIA Flow 2.2 -- the WIND (2026-10-05: "incorporate nvidia flow").
#
# Built once by build_flow.bat (its own build.bat asks for the VS 2022 toolset).
# Loaded at RUN time by name (NvFlowLoader.h does LoadLibrary), so nothing is
# linked: the headers, a define, and the two DLLs beside the exe. Flow runs on
# its own VULKAN device (its CPU backend is a stub in this release; there is no
# D3D12 one) and the game only reads the wind back -- see world/world_wind.h.
# Absent, the engine builds and runs with a still day.
# ---------------------------------------------------------------------------
set(V2_FLOW_DIR ${CMAKE_CURRENT_SOURCE_DIR}/external/physx/flow CACHE PATH "NVIDIA Flow")
set(V2_FLOW_BIN ${V2_FLOW_DIR}/_build/windows-x86_64/release)
if(EXISTS ${V2_FLOW_BIN}/nvflow.dll AND EXISTS ${V2_FLOW_BIN}/nvflowext.dll)
    message(STATUS "v1: NVIDIA Flow from ${V2_FLOW_BIN}")
    target_include_directories(v1 PRIVATE ${V2_FLOW_DIR}/include ${V2_FLOW_DIR}/include/nvflow
                                          ${V2_FLOW_DIR}/include/nvflowext)
    target_compile_definitions(v1 PRIVATE V2_HAS_FLOW=1)
    foreach(fdll nvflow.dll nvflowext.dll)
        add_custom_command(TARGET v1 POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${V2_FLOW_BIN}/${fdll} $<TARGET_FILE_DIR:v1>
            VERBATIM)
    endforeach()
else()
    message(STATUS "v1: no NVIDIA Flow build under ${V2_FLOW_BIN} -- run build_flow.bat; no wind")
endif()

set_target_properties(v1 PROPERTIES CUDA_ARCHITECTURES "75;89")
target_include_directories(v1 PRIVATE ${CUDAToolkit_INCLUDE_DIRS})

# THE WORLD GENERATOR IS FLOATING POINT ALL THE WAY DOWN, and these two flags
# are part of the world's definition rather than an optimisation.
#
# The terrain is roughly twenty-three octaves of value noise per column and
# every decision taken from it -- is this steep enough to be rock, is this dense
# enough to plant a tree, does this cell clash with the one before it -- is a
# THRESHOLD on that float. So a last-bit difference does not blur anything; it
# flips a comparison, and a tree that stood in front of the camera is not there
# any more.
#
# v2 built its generator with exactly these flags. Configured without them, the
# same seed produced a wood five trees different -- including one in the
# immediate foreground of the reference shot. Matching them is what makes a seed
# mean the same thing in both engines.
# GUARDED TO C++, because nvcc is now compiling in this target too and it does
# not speak MSVC's flags. "/fp:fast" reaching nvcc is not a warning -- it is
# parsed as an input FILE, and the error says "a single input file is required
# for a non-link phase", which mentions neither the flag nor the language.
#
# The world generator still gets exactly the flags it did: the .cu files hold no
# terrain code, and if they ever do, their float behaviour has to be matched
# deliberately rather than inherited.
# /bigobj BECAUSE THIS IS ONE TRANSLATION UNIT AND IT IS AT THE LIMIT.
# main.cpp pulls the whole engine in through headers, and MSVC's default COFF
# object format caps the number of sections: "fatal error C1128: number of
# sections exceeded object file format limit". It is not a warning that grows
# -- the build simply stops the first time a new function tips it over, and it
# did, on a four-line lambda. See also the note over main.cpp's arg chain,
# which is at the compiler's NESTING limit for the same reason.
target_compile_options(v1 PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/fp:fast /arch:AVX2 /bigobj>)

# THE PRECOMPILED HEADER -- Falcor, Windows/D3D12 and std only; see src/pch.h
# for why nothing of the engine's is in it (blink's reloads would read it stale).
# C++ only: the .cu goes through nvcc and the .rc through rc.
target_precompile_headers(v1 PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/src/pch.h>")

# Where "Bake as default" writes defaults.h back to. An absolute path, because
# the launcher runs the exe from C:\voxelbit and anything relative would land in
# the wrong tree and report success having written nothing anyone compiles.
target_compile_definitions(v1 PRIVATE V2_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/src")

# The generators in their own translation unit -- src/platform/gen.cpp and
# src/core/gensplit.h. Without this the headers are header-only, as the
# probes and tests that include them on their own still need them to be.
target_compile_definitions(v1 PRIVATE V2_GEN_SPLIT=1)

# Every .vox read asks the shipped archive first (core/assetpak.h). Probes and
# tests that include voxel/vox.h on their own get inline no-ops instead.
target_compile_definitions(v1 PRIVATE V2_ASSET_PAK=1)

# Shared.slang is included by BOTH the shaders and the C++, which is what keeps
# the two sides of every struct in one place. MSVC will not preprocess a .slang
# file as a header on its own, so nothing here needs a flag -- but the include
# path has to reach the shaders folder from src/.
target_include_directories(v1 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# Copies every .slang above into <runtime>/shaders/v1/, preserving the shaders/
# subfolder -- which is why the tracer loads "v2/shaders/Trace.cs.slang".
target_copy_shaders(v1 v1)

# ---------------------------------------------------------------------------
# NRC -- NVIDIA's Neural Radiance Cache, also RTXGI 2.x, and NOT header-only.
#
# THE OPPOSITE SHAPE TO SHaRC BELOW. SHaRC is three HLSL headers and no library;
# this is a binary distribution -- a .lib to link, a DLL that does the training,
# and CUDA beside it. That is also the reason to want it: the training runs on
# TENSOR CORES through that DLL rather than through cooperative vectors in a
# shader, so unlike v2's own neural cache it has no Shader Model 6.10 floor and
# runs on the D3D12 device that has DLSS and the clusters on it.
#
# FIVE DLLs, and all of them are needed. NRC_D3D12.dll is the library; the other
# four are the CUDA runtime and NVRTC it loads at init. Copied beside the exe
# rather than referenced in place, matching the rule the shaders, the DLSS model
# and the preview DXC already follow -- the build output stays self-contained.
#
# It is a SUBMODULE of the RTXGI checkout and is not fetched by default:
#   git -C <rtxgi> submodule update --init Libraries/Nrc
# Without it this block finds nothing and the engine builds without the cache,
# which is the same way every other optional SDK here behaves.
# ---------------------------------------------------------------------------
set(V2_NRCSDK_DIR "C:/Users/mrwbh/RTXGI/Libraries/Nrc" CACHE PATH "NRC (RTXGI 2.x) checkout")
if(EXISTS "${V2_NRCSDK_DIR}/Include/NrcD3d12.h" AND EXISTS "${V2_NRCSDK_DIR}/Lib/NRC_D3D12.lib")
    message(STATUS "v1: NRC from ${V2_NRCSDK_DIR}")
    target_compile_definitions(v1 PRIVATE V2_HAS_NRCSDK=1)
    target_include_directories(v1 PRIVATE "${V2_NRCSDK_DIR}/Include")
    target_link_libraries(v1 PRIVATE "${V2_NRCSDK_DIR}/Lib/NRC_D3D12.lib")
    # The SHADER headers, staged beside v2's own for the same reason SHaRC's
    # are: NrcSdk.slang includes them relative to itself, so they have to land
    # in the doubled shaders/v1/shaders/ directory rather than one level up.
    add_custom_command(TARGET v1 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${V2_NRCSDK_DIR}/Include" "$<TARGET_FILE_DIR:v1>/shaders/v1/shaders/nrcsdk"
        COMMENT "v1: staging the NRC shader headers"
        VERBATIM)
    foreach(nrcdll NRC_D3D12.dll cudart64_12.dll nvrtc64_120_0.dll nvrtc-builtins64_128.dll)
        add_custom_command(TARGET v1 POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${V2_NRCSDK_DIR}/Bin/${nrcdll}" $<TARGET_FILE_DIR:v1>
            COMMENT "v1: staging ${nrcdll}"
            VERBATIM)
    endforeach()
else()
    message(STATUS "v1: no NRC at ${V2_NRCSDK_DIR} -- building without the neural cache SDK")
endif()

# ---------------------------------------------------------------------------
# SHaRC -- the spatial hash radiance cache, from RTXGI 2.x.
#
# SHADER HEADERS ONLY. Unlike DDGI there is no library to build and nothing to
# link: SHaRC is three HLSL headers and the algorithm lives entirely in v2's own
# shaders. That is also why it works on BOTH backends, where DDGI is D3D12 only.
#
# They are STAGED next to v2's shaders rather than vendored into this tree, so
# the checkout stays the single copy and `#include "sharc/SharcCommon.h"`
# resolves through the shader search path that target_copy_shaders already set
# up. Copied on every build for the same reason the probe shaders are: a stale
# header that disagrees with the host's struct sizes is a silent wrong answer.
# ---------------------------------------------------------------------------
set(V2_SHARC_DIR "C:/Users/mrwbh/RTXGI/Libraries/Sharc" CACHE PATH "SHaRC (RTXGI 2.x) checkout")
if(EXISTS "${V2_SHARC_DIR}/include/SharcCommon.h")
    message(STATUS "v1: SHaRC headers from ${V2_SHARC_DIR}")
    target_compile_definitions(v1 PRIVATE V2_HAS_SHARC=1)
    add_custom_command(TARGET v1 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                # NOTE THE DOUBLED "shaders": target_copy_shaders preserves the
                # shaders/ prefix each file is listed with, so v2's own shaders
                # deploy to shaders/v1/shaders/. The SDK headers are included
                # relative to Sharc.slang, so they have to land beside it rather
                # than one level up -- which is where the obvious path puts them.
                "${V2_SHARC_DIR}/include" "$<TARGET_FILE_DIR:v1>/shaders/v1/shaders/sharc"
        COMMENT "v1: staging the SHaRC shader headers"
        VERBATIM)
else()
    message(STATUS "v1: no SHaRC at ${V2_SHARC_DIR} -- building without the hash cache")
endif()

# ---------------------------------------------------------------------------
# dx/linalg.h, next to the exe.
#
# The DXIL path for cooperative vectors does not include this header from
# anything in this repository -- Slang EMITS an HLSL file that includes it, and
# the preview DXC then has to resolve it. So it is not a compile-time include
# path, it is a RUNTIME one: gpu/neural.h passes it to the downstream compiler
# through -Xdxc, and it has to exist beside the shipped exe for that to mean
# anything.
#
# Copied rather than referenced back into the DXC package so the build output
# stays self-contained, which is the same rule the shaders and the DLSS model
# already follow.
# ---------------------------------------------------------------------------
# ---------------------------------------------------------------------------
# THE PREVIEW D3D12 STACK, COPIED OVER FALCOR'S AFTER IT HAS DEPLOYED ITS OWN.
#
# WHY IT IS DONE THIS WAY ROUND, which looks crude and is not.
#
# The obvious approach is to repoint external/packman/agility-sdk and
# .../dxcompiler at the preview packages, the way v2 does for Slang. It does not
# survive: those junctions are OWNED BY PACKMAN, which recreates them from
# dependencies.xml on every configure. Repointing them by hand works exactly
# until the next cmake run silently puts 1.4.10 and DXC 1.7.2207 back, and the
# only symptom is that cooperative vectors stop compiling for no visible reason.
#
# Editing dependencies.xml instead would make packman try to DOWNLOAD packages
# that exist only as local files.
#
# So Falcor deploys whatever packman gave it, and then v2 -- which links
# afterwards, so this ordering is guaranteed -- copies the preview runtime over
# the top. The override lives in v2's own build rules, where nothing else can
# undo it, and the shared C:\packman-repo is never written to at all, so v6 goes
# on getting 1.4.10 and DXC 1.7 exactly as before.
#
# WHAT EACH PIECE IS FOR:
#   D3D12Core.dll     the preview runtime, SDK version 620. The stock one will
#                     not load a Shader Model 6.10 shader at all. Refuses to
#                     load without Windows Developer Mode.
#   dxcompiler/dxil   DXC 1.10, the only compiler that knows dx/linalg.h.
#   dxc-inc           that header, resolved at RUNTIME -- see gpu/neural.h.
# ---------------------------------------------------------------------------
# OFF by default. See Falcor's Core/Macros.h for the full reasoning -- briefly:
# the preview runtime will not load without Windows Developer Mode, that state
# is latched at BOOT, and when it refuses the only symptom is that no D3D12
# device can be created at all. That is a much worse day than no neural shading,
# so it is opted into rather than out of.
#
#   build.bat            stock runtime, SM 6.8, DLSS -- everything but coop-vec
#   build.bat preview    preview runtime, SM 6.10, cooperative vectors
option(V2_D3D12_PREVIEW "Ask for the preview Agility SDK (needs Developer Mode + a reboot)" OFF)
target_compile_definitions(v1 PRIVATE V2_D3D12_PREVIEW=$<BOOL:${V2_D3D12_PREVIEW}>)

# ---------------------------------------------------------------------------
# LIVE CODE RELOAD -- a DEV build that blink can patch while the game runs.
#
# Never the shipped build: "build.bat live" configures this ON in its own tree,
# build-live\, and live.bat at the repository root runs that exe under blink
# (C:\Users\mrwbh\blink-hotreload, patched for this engine). Save a .h/.inl and
# ninja recompiles main.cpp.obj (~25 s, the game keeps running); blink then
# links the new object INTO the running process and points every old function
# at its new version. State survives because globals keep their old addresses.
#
# Each flag is load-bearing:
#   /Gy                 one COMDAT per function. Without it the non-inline
#                       functions share one section and get no padding below.
#   /FUNCTIONPADMIN:16  blink writes a 12-byte jump over the START of each old
#                       function. A 3-byte getter would have its neighbour's
#                       first bytes overwritten too; the padding is what the
#                       jump spills into instead.
#   /OPT:NOICF          identical-code folding merges functions, and patching
#                       one would silently redirect every other folded copy.
#   /OPT:NOREF          new code may call a function the old code never did;
#                       it has to still be in the exe to be found.
# /DEBUG already defaults NOREF/NOICF; they are stated so a later /OPT:REF in
# Falcor's flags cannot quietly undo them. Cost: a slightly bigger exe, nothing
# measurable at run time -- but it is still not what ships.
option(V2_LIVE "Build for live code reload under blink (dev only, never shipped)" OFF)
if(V2_LIVE)
    target_compile_options(v1 PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/Gy>)
    # (/Z7 instead of Falcor's /Zi was tried 2026-10-05 for the start-up rebuild:
    # 32 -> 30 s, not worth a debug format blink was never tested with.)
    target_link_options(v1 PRIVATE /FUNCTIONPADMIN:16 /OPT:NOREF /OPT:NOICF)
    # ...and the game's half of it: platform/livereload.h, which rebuilds the
    # terrain after a reload that changed terrain code.
    target_compile_definitions(v1 PRIVATE V2_LIVE=1)
    message(STATUS "v1: LIVE build -- /Gy + /FUNCTIONPADMIN for blink; not for shipping")
endif()

set(V2_AGILITY_DIR ${CMAKE_CURRENT_SOURCE_DIR}/external/agility-sdk)
set(V2_DXC_DIR ${CMAKE_CURRENT_SOURCE_DIR}/external/dxcompiler)

if(V2_D3D12_PREVIEW AND EXISTS ${V2_AGILITY_DIR}/build/native/bin/x64/D3D12Core.dll)
    message(STATUS "v1: preview Agility SDK from ${V2_AGILITY_DIR}")
    add_custom_command(TARGET v1 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${V2_AGILITY_DIR}/build/native/bin/x64/D3D12Core.dll
                $<TARGET_FILE_DIR:v1>/D3D12/D3D12Core.dll
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${V2_AGILITY_DIR}/build/native/bin/x64/d3d12SDKLayers.dll
                $<TARGET_FILE_DIR:v1>/D3D12/d3d12SDKLayers.dll
        COMMENT "v1: overriding the Agility runtime with 1.721.2-preview"
        VERBATIM)
else()
    message(STATUS "v1: stock Agility runtime (SM 6.8) -- D3D12 cooperative vectors off; configure with -DV2_D3D12_PREVIEW=ON for them, or run --vulkan")
endif()

if(V2_D3D12_PREVIEW AND EXISTS ${V2_DXC_DIR}/bin/x64/dxcompiler.dll)
    message(STATUS "v1: preview DXC from ${V2_DXC_DIR}")
    add_custom_command(TARGET v1 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${V2_DXC_DIR}/bin/x64/dxcompiler.dll $<TARGET_FILE_DIR:v1>/dxcompiler.dll
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${V2_DXC_DIR}/bin/x64/dxil.dll $<TARGET_FILE_DIR:v1>/dxil.dll
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${V2_DXC_DIR}/inc $<TARGET_FILE_DIR:v1>/dxc-inc
        COMMENT "v1: overriding DXC with the 1.10 preview, and staging dx/linalg.h"
        VERBATIM)
endif()

target_source_group(v1 "v1")

# TWO THINGS SAMPLEAPP INSISTS ON that v2 has no use for, and both are cheaper
# to satisfy than to fight:
#
#   * run() starts an embedded Python interpreter before it does anything else,
#     and that interpreter imports the falcor module -- falcor_ext.pyd, from the
#     FalcorPython target. Without it the engine dies on ModuleNotFoundError
#     before a frame is drawn.
#
#   * the constructor calls PluginManager::loadAllPlugins(), which reads
#     plugins/plugins.json and throws if a name in it has no DLL beside it.
#     Falcor generates that list from every plugin in its tree.
#
# FalcorPython already depends on all of them, so this one line covers both. v2
# imports no scenes and uses no render graph, so those thirty-odd DLLs are dead
# weight -- but they cost about nine milliseconds at startup and emptying the
# list does not stop them being built, so it is not worth the moving part.
add_dependencies(v1 FalcorPython)

# ---------------------------------------------------------------------------
# THE BOT'S LANGUAGE MODEL (user 2026-10-30: "can you put an open an llm inside the bot") -- llama.cpp (MIT), built
# on its own into external/llama.cpp/build-v1 as DLLs (CPU, AVX2, no OpenMP). Absent, the game builds and the bot has
# no words (src/player/botbrain.h). Present, its DLLs are DELAY-LOADED: a game without them beside it still starts.
# The model itself (Qwen2.5-1.5B-Instruct, Apache 2.0) is engine/assets/llm/*.gguf, not part of any build.
set(V2_LLAMA_DIR ${CMAKE_CURRENT_SOURCE_DIR}/external/llama.cpp)
set(V2_LLAMA_OUT ${V2_LLAMA_DIR}/build-v1)
if(EXISTS ${V2_LLAMA_OUT}/bin/llama.dll AND EXISTS ${V2_LLAMA_OUT}/src/llama.lib)
    message(STATUS "v1: llama.cpp found -- the bot can talk")
    target_compile_definitions(v1 PRIVATE V2_HAS_LLAMA=1)
    target_include_directories(v1 PRIVATE ${V2_LLAMA_DIR}/include ${V2_LLAMA_DIR}/ggml/include)
    target_link_libraries(v1 PRIVATE ${V2_LLAMA_OUT}/src/llama.lib delayimp.lib)
    target_link_options(v1 PRIVATE /DELAYLOAD:llama.dll)
    file(GLOB V2_LLAMA_DLLS "${V2_LLAMA_OUT}/bin/*.dll")
    foreach(dll ${V2_LLAMA_DLLS})
        add_custom_command(TARGET v1 POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${dll} $<TARGET_FILE_DIR:v1>
            VERBATIM)
    endforeach()
else()
    message(STATUS "v1: no llama.cpp build at ${V2_LLAMA_OUT} -- the bot has no words")
endif()

# THE WEB PANEL (user 2026-10-31: "I want to import chromium into the game engine"): CEF 150 (BSD, the minimal Windows
# package) in external/cef, its C++ wrapper built there into build-v1 (/MD, Ninja). Absent, the game builds and /web says
# so. libcef.dll is DELAY-LOADED (nothing of Chromium is touched until /web or F6), and its helper processes are
# voxelbit-web.exe (src/platform/websub.cpp). Its ~400 MB of files are copied beside v1.exe -- NEVER shipped
# (tools/package.py leaves them out; player.bat never opens the panel).
set(V2_CEF_DIR ${CMAKE_CURRENT_SOURCE_DIR}/external/cef)
set(V2_CEF_WRAP ${V2_CEF_DIR}/build-v1/libcef_dll_wrapper/libcef_dll_wrapper.lib)
if(EXISTS ${V2_CEF_DIR}/Release/libcef.lib AND EXISTS ${V2_CEF_WRAP})
    message(STATUS "v1: CEF found -- the game has a web panel")
    target_compile_definitions(v1 PRIVATE V2_HAS_CEF=1)
    target_include_directories(v1 SYSTEM PRIVATE ${V2_CEF_DIR})   # (external: its own warnings are not ours)
    target_link_libraries(v1 PRIVATE ${V2_CEF_DIR}/Release/libcef.lib ${V2_CEF_WRAP} delayimp.lib)
    target_link_options(v1 PRIVATE /DELAYLOAD:libcef.dll)
    # (CEF 150's headers are C++20 -- the engine is not: only its own two files are)
    set_source_files_properties(src/platform/webpanel.cpp PROPERTIES COMPILE_OPTIONS "/std:c++20" SKIP_PRECOMPILE_HEADERS ON)
    add_executable(voxelbit-web WIN32 src/platform/websub.cpp src/platform/websub.manifest)   # (the manifest: Windows 10 declared -- Chromium's GPU process needs it)
    set_property(TARGET voxelbit-web PROPERTY CXX_STANDARD 20)
    target_include_directories(voxelbit-web PRIVATE ${V2_CEF_DIR})
    target_link_libraries(voxelbit-web PRIVATE ${V2_CEF_DIR}/Release/libcef.lib ${V2_CEF_WRAP})
    set_property(TARGET voxelbit-web PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
    add_dependencies(v1 voxelbit-web)
    add_custom_command(TARGET v1 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:voxelbit-web> $<TARGET_FILE_DIR:v1>
        # (ONLY Chromium's own -- its Release also holds a dxcompiler.dll, dxil.dll and vulkan-1.dll that would replace
        #  the engine's shader compiler and Vulkan loader beside v1.exe)
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${V2_CEF_DIR}/Release/libcef.dll ${V2_CEF_DIR}/Release/chrome_elf.dll
                ${V2_CEF_DIR}/Release/libEGL.dll ${V2_CEF_DIR}/Release/libGLESv2.dll ${V2_CEF_DIR}/Release/v8_context_snapshot.bin
                ${V2_CEF_DIR}/Release/vk_swiftshader.dll ${V2_CEF_DIR}/Release/vk_swiftshader_icd.json $<TARGET_FILE_DIR:v1>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${V2_CEF_DIR}/Resources/icudtl.dat ${V2_CEF_DIR}/Resources/resources.pak
                ${V2_CEF_DIR}/Resources/chrome_100_percent.pak ${V2_CEF_DIR}/Resources/chrome_200_percent.pak $<TARGET_FILE_DIR:v1>
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${V2_CEF_DIR}/Resources/locales $<TARGET_FILE_DIR:v1>/locales
        VERBATIM)
else()
    message(STATUS "v1: no CEF at ${V2_CEF_DIR} -- no web panel")
endif()

# ---------------------------------------------------------------------------
# DLSS Ray Reconstruction
#
# NOT the DLSS Falcor bundles. The packman package Falcor builds against ships
# Super Resolution only -- it has no nvsdk_ngx_defs_dlssd.h at all -- and Super
# Resolution is an upscaler that assumes a clean input. Fed a one-sample path
# trace it upscales the noise. Ray Reconstruction is the one trained to
# reconstruct lighting from a noisy trace plus its G-buffer, and it lives in the
# full SDK.
#
# Set V2_DLSS_DIR to a DLSS SDK checkout. Absent, v2 still builds and runs --
# it falls back to accumulating and says so at startup -- because a denoiser
# that turns a missing folder into a wall of compiler errors is worse than one
# that is simply not there.
# ---------------------------------------------------------------------------
set(V2_DLSS_DIR "C:/Users/mrwbh/DLSS" CACHE PATH "DLSS SDK with Ray Reconstruction headers")

set(V2_DLSS_LIB "")
foreach(archdir x86_64 x64)
    if(EXISTS ${V2_DLSS_DIR}/lib/Windows_x86_64/${archdir}/nvsdk_ngx_d.lib)
        set(V2_DLSS_LIB ${V2_DLSS_DIR}/lib/Windows_x86_64/${archdir}/nvsdk_ngx_d.lib)
    endif()
endforeach()

if(EXISTS ${V2_DLSS_DIR}/include/nvsdk_ngx_helpers_dlssd.h AND V2_DLSS_LIB)
    message(STATUS "v1: DLSS Ray Reconstruction from ${V2_DLSS_DIR}")
    target_include_directories(v1 PRIVATE ${V2_DLSS_DIR}/include)
    target_link_libraries(v1 PRIVATE ${V2_DLSS_LIB} d3d12.lib)
    target_compile_definitions(v1 PRIVATE V2_HAS_DLSS=1 NV_WINDOWS)

    # nvngx_dlssd.dll is the model itself, 40 MB of it, and NGX loads it by name
    # from the search path the engine hands over -- which is the exe's own
    # folder. It is not a link-time dependency; it just has to be there.
    #
    # ...AND nvngx_dlssg.dll, FRAME GENERATION'S MODEL, FROM HERE TOO (user 2026-10-30, "when i choose 4x or 6x frame
    # gen the screen flickers black"): Streamline 2.12 carries 310.7.0, which the MFG Unlock addon (ReShade, this PC
    # only -- tools/package.py never ships it) cannot open past 2x on an RTX 40: its "architecture gate refused" and
    # every generated frame past the first came out black. This SDK's 310.9.1 is one the addon validates, and it is
    # the same release as the Ray Reconstruction model beside it.
    foreach(ngx nvngx_dlssd nvngx_dlssg)
        foreach(reldir rel dev)
            if(EXISTS ${V2_DLSS_DIR}/lib/Windows_x86_64/${reldir}/${ngx}.dll)
                add_custom_command(TARGET v1 POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                            ${V2_DLSS_DIR}/lib/Windows_x86_64/${reldir}/${ngx}.dll
                            $<TARGET_FILE_DIR:v1>/${ngx}.dll
                    VERBATIM)
                set(V2_DLSS_HAS_${ngx} ON)
                break()
            endif()
        endforeach()
    endforeach()
else()
    message(STATUS "v1: no DLSS SDK at ${V2_DLSS_DIR} -- building without Ray Reconstruction")
endif()

# ---------------------------------------------------------------------------
# AMD FSR (render/fsr.h) -- the upscaler for a card that is not an RTX (user 2026-11-07: "create a version of the game
# for the rx 7600" -> "one version lets both amd and nvidia play"). FidelityFX SDK 2.3.0, headers + AMD-signed DLLs
# from GPUOpen's GitHub (tag v2.3.0, Kits/FidelityFX) in external/fidelityfx. Nothing is linked: fsr.cpp LoadLibrary's
# the loader, which finds the upscaler beside it. Absent, the game builds and runs as before.
# ---------------------------------------------------------------------------
set(V2_FFX_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/fidelityfx")
if(EXISTS "${V2_FFX_DIR}/upscalers/include/ffx_upscale.h" AND EXISTS "${V2_FFX_DIR}/signedbin/amd_fidelityfx_loader_dx12.dll")
    message(STATUS "v1: AMD FSR from ${V2_FFX_DIR}")
    target_include_directories(v1 PRIVATE "${V2_FFX_DIR}/api/include" "${V2_FFX_DIR}/upscalers/include"
                                          "${V2_FFX_DIR}/framegeneration/include")
    target_compile_definitions(v1 PRIVATE V2_HAS_FSR=1)
    foreach(ffxdll amd_fidelityfx_loader_dx12.dll amd_fidelityfx_upscaler_dx12.dll amd_fidelityfx_framegeneration_dx12.dll)
        add_custom_command(TARGET v1 POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${V2_FFX_DIR}/signedbin/${ffxdll}" $<TARGET_FILE_DIR:v1>
            VERBATIM)
    endforeach()
    # THE AMD ROUTE LOADS THE SYSTEM dxgi.dll BEFORE RESHADE'S (main.cpp, amdFrameGenRoute): so nothing may import
    # dxgi.dll at process start -- the exe, d3d11 and MFPlat (which import it), NRC_D3D12 (likewise) are delay-loaded.
    # On the NVIDIA route the first call loads each by name exactly as before, ReShade's dxgi.dll included.
    target_link_libraries(v1 PRIVATE delayimp.lib)
    target_link_options(v1 PRIVATE /DELAYLOAD:dxgi.dll /DELAYLOAD:d3d11.dll /DELAYLOAD:MFPlat.DLL
                                   /DELAYLOAD:MFReadWrite.dll /DELAYLOAD:NRC_D3D12.dll)
    # AMD's licence asks for its notice and disclaimers to travel with the binaries (LICENSE section 6 points here);
    # tools/package.py ships everything beside the exe, so this lands in the installed game's app/ folder
    add_custom_command(TARGET v1 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${V2_FFX_DIR}/license.md"
                $<TARGET_FILE_DIR:v1>/amd_fidelityfx_license.txt
        VERBATIM)
else()
    message(STATUS "v1: no FidelityFX SDK at ${V2_FFX_DIR} -- building without FSR")
endif()


# ---------------------------------------------------------------------------
# PHASE A -- NVIDIA RTXGI 1.3, the DDGI irradiance probes
#
# NOT the RTXGI on this machine at C:/Users/mrwbh/RTXGI. That one is 2.7, and
# 2.x does not contain DDGI at all -- NVIDIA retired the probe volumes after 1.3
# and 2.x ships NRC and SHaRC in their place. 1.3.7 is the last release with the
# irradiance probes, and it is a separate checkout.
#
# TWO THINGS HAVE TO BE BUILT BEFORE THIS FINDS ANYTHING, and both are one
# double-click each:
#
#   build_rtxgi.bat            the static library, once
#   compile_ddgi_shaders.bat   the eight probe shaders, whenever they change
#
# Absent either, v2 still builds and still runs -- it says at startup that the
# probes are off and falls back to v4's path-traced indirect. A missing SDK that
# turns into a wall of compiler errors is worse than one that is simply absent.
# ---------------------------------------------------------------------------
set(V2_RTXGI_DIR "C:/Users/mrwbh/RTXGI-DDGI" CACHE PATH "RTXGI 1.3 (DDGI) checkout")
set(V2_RTXGI_LIB "${CMAKE_CURRENT_SOURCE_DIR}/build-rtxgi/lib/Release/rtxgi-d3d12.lib"
    CACHE FILEPATH "The RTXGI DDGI static library built by build_rtxgi.bat")

if(EXISTS "${V2_RTXGI_DIR}/rtxgi-sdk/include/rtxgi/ddgi/DDGIVolume.h" AND EXISTS "${V2_RTXGI_LIB}")
    message(STATUS "v1: RTXGI DDGI from ${V2_RTXGI_DIR}")
    target_include_directories(v1 PRIVATE ${V2_RTXGI_DIR}/rtxgi-sdk/include)
    target_link_libraries(v1 PRIVATE ${V2_RTXGI_LIB} d3d12.lib dxgi.lib)
    # RTXGI_COORDINATE_SYSTEM is #error if undefined -- deliberately, because
    # getting it wrong transposes the probe grid silently. 2 is Right Hand,
    # Y-Up, and it MUST match both the value build_rtxgi.bat compiled the
    # library with and the -D the probe shaders were compiled with.
    # RTXGI_DDGI_RESOURCE_MANAGEMENT is #error if undefined, exactly as the
    # coordinate system is, and for the same reason: it changes the SHAPE of
    # DDGIVolume -- managed mode adds the texture pointers the SDK would own --
    # so a consumer compiled without it would disagree with the library about
    # the layout of the object it is passing around.
    #
    # 0 is UNMANAGED and it MUST match the -DRTXGI_DDGI_RESOURCE_MANAGEMENT=OFF
    # that build_rtxgi.bat compiled the library with. This was missing until the
    # first build that actually had the library to link against, because until
    # then no translation unit ever reached the SDK header.
    target_compile_definitions(v1 PRIVATE V2_HAS_DDGI=1 RTXGI_COORDINATE_SYSTEM=2
                                          RTXGI_DDGI_RESOURCE_MANAGEMENT=0)

    # The probe shaders, rebuilt into the runtime folder on every build. Cheap
    # (eight small compute shaders) and it means a change to the volume's shape
    # cannot leave a stale .cso behind that disagrees with ddgi.h.
    add_custom_command(TARGET v1 POST_BUILD
        COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/compile_ddgi_shaders.bat
                $<TARGET_FILE_DIR:v1>/shaders/v1/ddgi
        COMMENT "v1: compiling the RTXGI probe shaders"
        VERBATIM)
else()
    message(STATUS "v1: no RTXGI DDGI at ${V2_RTXGI_DIR} (or no lib -- run build_rtxgi.bat) "
                   "-- building without irradiance probes")
endif()

# ---------------------------------------------------------------------------
# PHASES C and D -- NVIDIA Streamline: Super Resolution, Ray Reconstruction,
#                   Frame Generation and Reflex
#
# WHY STREAMLINE AND NOT NGX DIRECTLY, now that both are here. v4 talked to NGX
# directly and that was the right call at the time: it reaches Ray
# Reconstruction and Super Resolution, and Streamline was not installed. It does
# NOT reach FRAME GENERATION. Generating a frame means owning the swapchain --
# something has to sit between the engine and Present to pace the real and
# generated frames and to keep Reflex in step with them -- and that machinery is
# the Streamline interposer. There is no NGX-only path to it.
#
# So v2 keeps both: streamline.h drives SR/RR/FG through Streamline when it is
# present, and dlss.h remains as the direct-NGX fallback for RR when it is not.
# slIsFeatureSupported decides per feature at RUNTIME, which is what makes one
# binary correct on a 20-series card (SR and RR, no FG) and on a 40-series card
# (all three).
# ---------------------------------------------------------------------------
# (2.14.16 since 2026-12-06 -- user: "ship nvidias newer frame gen release in place of our old one": the version the
# driver was downloading over the air and the MFG unlock works with; 2.12.0 stays at C:/Users/mrwbh/Streamline)
set(V2_STREAMLINE_DIR "C:/Users/mrwbh/Streamline-2.14.16" CACHE PATH "Streamline SDK")

if(EXISTS "${V2_STREAMLINE_DIR}/include/sl.h" AND
   EXISTS "${V2_STREAMLINE_DIR}/lib/x64/sl.interposer.lib")
    message(STATUS "v1: Streamline from ${V2_STREAMLINE_DIR}")
    target_include_directories(v1 PRIVATE ${V2_STREAMLINE_DIR}/include)
    # NOT linked against sl.interposer.lib, and this is the whole reason frame
    # generation did nothing for so long.
    #
    # Linking it makes v2.exe IMPORT sl.interposer.dll -- a second module
    # instance with its own state, separate from the one slang-gfx loads to
    # create the device with. Windows keys loaded modules by path, so slInit on
    # one says nothing to the other: v2 was initialising Streamline in a copy of
    # itself that owned no swapchain, and every feature query answered happily
    # about a pipeline that was never going to run.
    #
    # gpu/streamline.h opens the interposer BY NAME instead and resolves every
    # entry point from that one handle. Only the headers are needed here.
    target_compile_definitions(v1 PRIVATE V2_HAS_STREAMLINE=1)

    # The interposer and its plugins are loaded BY NAME at runtime from beside
    # the exe -- they are not link-time dependencies, they just have to be
    # there. sl.common is the plugin host; sl.dlss / sl.dlss_d / sl.dlss_g are
    # Super Resolution, Ray Reconstruction and Frame Generation; sl.reflex and
    # sl.pcl are not optional for Frame Generation -- DLSS-G refuses to run
    # without Reflex active, and says so through eFailReflexNotDetectedAtRuntime.
    # The nvngx_* files are the models themselves.
    #
    # EXCEPT nvngx_dlssd when the DLSS SDK above already supplied it. Ray
    # Reconstruction runs through NGX directly (dlss.h), so the SDK's model is
    # the one the engine was built against -- and this copy runs SECOND, so
    # Streamline's older one used to overwrite it silently. 2026-10-08: SDK
    # 310.9.1 (RR preset F) under Streamline 2.12's 310.7. nvngx_dlssg the same,
    # since 2026-10-30 (see the DLSS SDK block above).
    #
    # NvLowLatencyVk IS REFLEX ON VULKAN (2026-10-17, frame generation under Proton): sl.common loads it
    # from the plugin folder -- this one, never System32 -- and without it every Reflex call on --vulkan
    # fails quietly. It reaches the driver through nvapi, which Proton's dxvk-nvapi provides.
    foreach(sldll sl.interposer sl.common sl.dlss sl.dlss_d sl.dlss_g sl.reflex sl.pcl NvLowLatencyVk
                  nvngx_dlss nvngx_dlssd nvngx_dlssg)
        if(sldll STREQUAL "nvngx_dlssd" AND V2_DLSS_LIB)
            continue()
        endif()
        if(sldll STREQUAL "nvngx_dlssg" AND V2_DLSS_HAS_nvngx_dlssg)
            continue()
        endif()
        if(EXISTS "${V2_STREAMLINE_DIR}/bin/x64/${sldll}.dll")
            add_custom_command(TARGET v1 POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        ${V2_STREAMLINE_DIR}/bin/x64/${sldll}.dll
                        $<TARGET_FILE_DIR:v1>/${sldll}.dll
                VERBATIM)
        endif()
    endforeach()
else()
    message(STATUS "v1: no Streamline at ${V2_STREAMLINE_DIR} "
                   "-- no Frame Generation; Ray Reconstruction still runs through NGX directly")
endif()

# THE PRE-LAUNCH LOADING SCREEN (user 2026-10-14: "as soon as I close the game and try to open up a new instance nothing
# happens for like 20 seconds") -- src/platform/splash_host.cpp: platform/splash.h on its own, no Falcor, beside v1.exe.
# run.bat starts a copy of it while it rebuilds a stale game.
# (webpanel.cpp: splash.h's main menu calls it -- built here without V2_HAS_CEF, so its no-Chromium stubs: the launcher's
#  splash never shows the menu)
add_executable(voxelbit-splash WIN32 src/platform/splash_host.cpp src/platform/webpanel.cpp)
target_include_directories(voxelbit-splash PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(voxelbit-splash PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
target_compile_features(voxelbit-splash PRIVATE cxx_std_20)
set_target_properties(voxelbit-splash PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${FALCOR_RUNTIME_OUTPUT_DIRECTORY})

# THE CRASH REPORT SENDER (user 2026-11-25: "when the game crashes the first time it gets sent") --
# src/platform/crash_host.cpp: the dying game starts it, it posts crash.log's new text to the VPS. Beside v1.exe;
# package.py ships every exe of the build (SKIP_EXES aside), so the players get it with the game.
add_executable(voxelbit-crash WIN32 src/platform/crash_host.cpp src/platform/crashsend.cpp)
target_include_directories(voxelbit-crash PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(voxelbit-crash PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
target_compile_features(voxelbit-crash PRIVATE cxx_std_20)
target_link_libraries(voxelbit-crash PRIVATE winhttp)
set_target_properties(voxelbit-crash PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${FALCOR_RUNTIME_OUTPUT_DIRECTORY})
add_dependencies(v1 voxelbit-crash)
