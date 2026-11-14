// ---------------------------------------------------------------------------
// app_unit.h -- what every ForestApp translation unit includes, in this order.
//
// Until 2026-10-04 main.cpp was the ONLY translation unit that saw ForestApp,
// so the order of its includes was the order the whole engine was compiled in
// -- and a header could lean on something main.cpp happened to include before
// it. The method bodies now live in platform/app_*.cpp, ui/app_*.cpp, ... (see
// tools/outline.py), and each of those has to see the engine exactly as
// main.cpp does. So the list lives here, once, and main.cpp includes it too.
// ---------------------------------------------------------------------------
#pragma once

#include "Core/SampleApp.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

#include <dxgi1_4.h>   // is the screen on the chosen GPU -- see main()

#include "core/assetroot.h"
#include "core/loadtrace.h"
#include "platform/crashlog.h"
#include "platform/dred.h"
#include "platform/app.h"
#include "platform/framebudget.h"
#include "platform/license.h"   // the buy panel holds input while the game is locked -- see LicenseUnlock
#include "render/streamline.h"
