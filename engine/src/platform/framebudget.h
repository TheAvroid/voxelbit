#pragma once
// ---------------------------------------------------------------------------
// framebudget.h -- THE FRAME'S STREAMING BUDGET (user 2026-11-13: "would it be better to rebuild the engine in layers with
// optimization in mind" -> "yes", to the frame-budget scheduler first).
//
// The stutter measured on 11-13 was not the picture: it was streaming work that did ALL of a job in ONE frame -- a cave's
// colour tables (25-104 ms), a far-tree refresh (19-75 ms), a burst of tree regions (30-80 ms), a re-base (78-107 ms).
// Each had grown its own cap (regions an update, records an update, a batch a frame), and none knew what the others had
// already spent in the same frame.
//
// So there is one slice of each frame for all of them -- kStreamMs of main-thread time, V2_STREAM_BUDGET_MS to measure
// with -- and every job that can wait asks it before starting more: `left()` before taking another region, another batch.
// A job always makes SOME progress each frame (the nearest region, the first batch), so nothing starves; past that it
// stops when the slice is spent and carries on next frame. During the loading screen nobody sees the frames: no limit.
//
// AND IT KEEPS THE BOOKS: every job's main-thread milliseconds this frame, by name (charge / Scope), recorded with the
// frame for --hitch -- so a bad frame says WHICH job it was, not "pre" or "publish + refit".
// ---------------------------------------------------------------------------
#include <array>
#include <chrono>
#include <cstdlib>

namespace v2 {

enum StreamJob {
    kJobTreeFill,      // TreeStream: tree and shrub regions filled
    kJobPlantFill,     // ...the flowers', mushrooms' and rocks'
    kJobTreePublish,   // the band's changed slots handed to World (setTreeBand)
    kJobFarTrees,      // the far trees' structure built (World::buildFarTlas, the ghosts written)
    kJobCaves,         // a cave growing, going live or taken out (caveStream)
    kJobClip,          // the streamed ground's slices uploaded (ClipGround::update)
    kJobGroundMesh,    // the ground mesh's tiles (GroundMesh::update)
    kJobWorld,         // World::update -- chunks, structures, compaction
    kJobCount
};
inline constexpr const char *kStreamJobName[kJobCount] = {"tree fill", "plant fill", "tree publish", "far trees",
                                                          "caves", "ground slices", "ground mesh", "world"};

struct FrameBudget {
    using Clock = std::chrono::steady_clock;
    double budgetMs = 1e9;
    double spentMs = 0.0;     // what the jobs that ASK have spent (charge with counts=true)
    std::array<double, kJobCount> jobMs{};

    // the slice: V2_STREAM_BUDGET_MS, else 4 ms -- ~a quarter of a 60 Hz frame on the main thread
    static double streamMs() {
        static const double ms = std::getenv("V2_STREAM_BUDGET_MS") ? std::atof(std::getenv("V2_STREAM_BUDGET_MS")) : 4.0;
        return ms;
    }
    void begin(bool limited) {
        budgetMs = limited ? streamMs() : 1e9;
        spentMs = 0.0;
        jobMs.fill(0.0);
    }
    double left() const { return budgetMs - spentMs; }
    bool spent() const { return spentMs >= budgetMs; }
    // `counts`: the job draws on the slice (a job that cannot wait -- the ground under you -- is booked, not counted)
    void charge(StreamJob j, double ms, bool counts = true) {
        jobMs[size_t(j)] += ms;
        if (counts) spentMs += ms;
    }
    // a block of a job, booked as it closes
    struct Scope {
        FrameBudget &b;
        StreamJob j;
        bool counts;
        Clock::time_point t0;
        Scope(FrameBudget &b_, StreamJob j_, bool counts_ = true) : b(b_), j(j_), counts(counts_), t0(Clock::now()) {}
        ~Scope() { b.charge(j, std::chrono::duration<double, std::milli>(Clock::now() - t0).count(), counts); }
    };
};

inline FrameBudget gFrameBudget;

}   // namespace v2
