// ---------------------------------------------------------------------------
// pch.h -- the precompiled header: Falcor, Windows/D3D12 and the standard
// library. NOTHING OF OURS, ON PURPOSE.
//
// (2026-10-04, with the compile-unit split.) Every translation unit used to
// spend ~6 s parsing the same third-party headers; this parses them once.
//
// WHY NONE OF THE ENGINE'S OWN HEADERS ARE IN HERE. MSVC does not check a
// precompiled header against the files it was made from. The live build's
// reloads (run.bat + blink) recompile one object with its own command, without
// ninja -- so an engine header in here would be read STALE after an edit, and
// the reload would link code built against the old header. Headers that never
// change between a build and a reload are the only safe ones.
//
// CMake force-includes this (target_precompile_headers), so no source names it.
// ---------------------------------------------------------------------------
#pragma once

#include "Core/SampleApp.h"
#include "Core/API/Buffer.h"
#include "Core/API/Device.h"
#include "Core/API/Fence.h"
#include "Core/API/RenderContext.h"
#include "Core/API/RtAccelerationStructure.h"
#include "Core/API/Texture.h"
#include "Utils/Timing/Profiler.h"
// ...AND THE REST OF FALCOR AND PHYSX (2026-10-05, user: "speed up the initial
// start time for when blink has to compile"): measured with /d1reportTime, every
// unit still parsed the whole of Falcor.h (0.58 s) and PhysX (0.20 s) itself --
// both third-party, both fixed between a build and a reload.
#include "Falcor.h"
#if V2_HAS_PHYSX
#include <PxPhysicsAPI.h>
#endif

#ifdef _WIN32   // (the Linux port, 2026-11-04: Vulkan only there -- the D3D12 paths are Windows code)
#include <d3d12.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "platform/wincompat.h"   // Linux: the Windows C-runtime utilities the engine uses (empty on Windows)
