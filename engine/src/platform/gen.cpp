// gen.cpp -- the model generators' own translation unit.
//
// The ONE out-of-line definition of every generator boundary function -- see
// core/gensplit.h for why, and for how a function becomes one. main.cpp sees
// their declarations, so a change to gameplay, UI or terrain code no longer
// recompiles the generators (and a change to a generator no longer recompiles
// the engine around it).
//
// Compiled with exactly the engine's flags (CMake adds it to the v1 target),
// which matters: the generators are floating point all the way down, and the
// shapes they grow are part of the world's definition -- see the note over
// /fp:fast in CMakeLists.txt.
#define V2_GEN_IMPL 1

#include "ai/mammalgen.h"
#include "ai/fishgen.h"
#include "ai/songgen.h"
#include "world/pinegen.h"   // the streamed trees' models
#include "world/palmgen.h"     // the oasis palms (2026-10-25: v1.7 Kualoa's, back for the desert oasis)
