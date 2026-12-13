// app_load.inl
//
// Lifted out of app.h. This file is #included INSIDE the body of ForestApp, at
// exactly the point the code used to sit, so the preprocessor sees the same
// text in the same order -- member declaration order, layout and init order are
// unchanged. It is not a standalone header and has no include guard.
//
// Contents: onLoad: the whole world/device/asset bring-up
// -----------------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // EVERY MODEL THE PALETTE MUST RESERVE FOR BEFORE THE WOOD IS SCATTERED.
    //
    // A function rather than the braced list it used to be, and the pistol is
    // why: its colours are not all in one file. See the note at the call site
    // for which paths are here and on what argument, and HeldItem::prewarmColors
    // for what the reservation is worth.
    //
    // THE PISTOL'S RELOAD FRAMES ARE IN IT, which no other entry needs. Frames
    // 04 to 07 are the magazine out of the grip and they carry two shades --
    // the follower and the base plate -- that the gun at rest does not have
    // anywhere on it, and a colour first asked for at kit-build time is asked
    // for after the whole world has had its turn at a 255-entry table. The
    // rifle has no such problem: its nine reload frames are strict subsets of
    // the rest pose, measured at "worst colour shift 0/255" on all ten models.
    // See [[v2-palette-is-full]].
    std::vector<std::string> kitPrewarm() const {
        std::vector<std::string> out = {opt_.axe,   opt_.pick,  opt_.shovel, opt_.arrow,
                                        opt_.steak, opt_.seeds, opt_.rifle,  opt_.pistol,
                                        opt_.rod,   opt_.spear};
        // (the iron and diamond pick and axe -- user 2026-12-12, earth.bat's kit: loaded after the table is full, the
        //  diamond's seven teals came back AIR, the head not drawn) -- THE DEVELOPER'S ONLY (user 2026-12-13, the publish:
        //  "make sure to leave out the diamond tools that were added to the inventory"): on the players' saves the metal
        //  tools are not loaded at all (addMetalTools' callers), so their shades are not reserved out of the table either
        if (!opt_.playerSaves)
            for (const char *f : {"iron_pick", "diamond_pick", "iron_axe", "diamond_axe", "iron_shovel", "diamond_shovel", "iron_hoe",
                                  "diamond_hoe"})
                out.push_back(asset(std::string("game/assets/stone_tools/") + f + ".vox"));
        for (const std::string &p : HeldItem::stripFiles(opt_.pistolReload)) out.push_back(p);
        return out;
    }

    // -----------------------------------------------------------------------
    void onLoad(Falcor::RenderContext *ctx) override;

    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // --hitch: WHAT THE MAIN THREAD SPENT, FRAME BY FRAME.
    //
    // (user 2026-09-15: "can you investigate hitching in the game ... just as im
    // walking around the environment its hitching".)
    //
    // A TOTAL CANNOT FIND A HITCH. --stats already reports where streaming
    // time goes and it has been reporting it happily all along, because a
    // hitch is not an amount of work -- it is an amount of work landing on ONE
    // frame. 400 ms of TLAS spread over a thousand frames is invisible; the
    // same 400 ms in eight frames is eight stutters, and the two print the
    // same number.
    //
    // So this records every frame separately and reports the DISTRIBUTION,
    // with the streaming profile differenced per frame so the worst ones can
    // say what they were doing. Kept to a POD in a flat vector: the recorder
    // must not be the thing it is measuring.
    struct HitchFrame {
        float total = 0.0f;    // the whole of onFrameRender's main-thread work
        float stream = 0.0f;   // World::update -- rering, take, adopt, tlas
        float blas = 0.0f, tlas = 0.0f, pool = 0.0f, rering = 0.0f;
        float drain = 0.0f, take = 0.0f;   // the compaction drain, and the queue pop
        float cread = 0.0f;    // ...of which the compacted-size READS (see finishCompact)
        float bAcq = 0.0f, bUpd = 0.0f, bPre = 0.0f, bRes = 0.0f, bCre = 0.0f;   // blas, split
        float phys = 0.0f;     // the ground patch and the solver
        float life = 0.0f;     // every population's update
        float pub = 0.0f;      // ...and every population's publish
        int adopted = 0;
        // THIS FRAME'S CPU SEGMENTS (see CpuSeg), so a bad frame that none of
        // the columns above explain -- "unaccounted" -- says which block of
        // onFrameRender it was spent in. (user 2026-09-27: "Im still getting
        // frame spikes ... investigate further".)
        float seg[16] = {};
        // ...AND EACH STREAMING JOB'S MAIN-THREAD MS (platform/framebudget.h): the "pre" and "publish" above, by name
        float job[16] = {};
        // ...AND THE GPU'S PASSES, under --profile: (event, ms) for every
        // profiled pass over 0.5 ms. A spike that lands in "pre" is Reflex
        // waiting for the device, so its cause is in here, one frame back.
        std::vector<std::pair<int, float>> gpu;
        // ...AND VIDEO MEMORY, in use against the OS's budget, GB (2026-10-04
        // pass: a 75-80 ms GPU build at the same spot of every flight)
        float vramUse = 0.0f, vramBudget = 0.0f;
        int bigTris = 0, bigCx = 0, bigCz = 0, bigFar = 0;   // the frame's biggest chunk build
    };
    // The adapter, kept, so a per-frame memory read is one call -- vramGB makes
    // a factory each time, which is fine for a report and not for every frame.
    IDXGIAdapter3 *vramAd_ = nullptr;
    bool vramNow(float *use, float *budget);
    bool adapterLuid(LUID *out);   // the GPU's LUID on D3D12 or Vulkan -- see app_load.cpp
    std::string vramCensus(bool print);   // every live GPU resource by name -- ui/app_hud.cpp
    std::vector<std::string> hitchEvName_;   // HitchFrame::gpu's name id -> name
    std::unordered_map<std::string, int> hitchNameId_;   // ...and back
    std::vector<HitchFrame> hitch_;
    World::Profile hitchWas_{};
    // -- AND THE SAME, FOR THE LOUD-FRAME WARNING -------------------------
    //
    // Separate from hitchWas_ on purpose: that one is only stepped when
    // --hitch is on, and this warning runs always. Sharing it would have made
    // the warning's deltas the whole session's totals on any ordinary run.
    // See the frame block in app_frame.inl.
    World::Profile shatterLoudWas_{};
    static constexpr double kShatterLoudMs = 30.0;   // twice a 60 fps frame
    int shatterLoudLeft_ = 6;
    // Three running totals for the frame in progress. Plain doubles and a
    // stack clock: the recorder has to cost less than the thing it is looking
    // for, and the thing it is looking for is a millisecond.
    double hPhys_ = 0.0, hLife_ = 0.0, hPub_ = 0.0, hDebris_ = 0.0;
    std::chrono::steady_clock::time_point hMark_;
    void hStart() { hMark_ = std::chrono::steady_clock::now(); }
    double hStop() {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - hMark_)
            .count();
    }

    // -- THE WHOLE FRAME, SPLIT AT ITS OWN BLOCK BOUNDARIES -----------------
    //
    // (2026-09-23: "do an engine profile first to see where the trace is
    //  going".) --hitch times five named buckets and called the other 91% of
    // the main thread "unaccounted" -- with the GPU busy 18 ms of a 30 ms
    // frame, that 91% is the question. So onFrameRender is cut at every
    // top-level block and each cut is booked here: two clock reads a segment,
    // always on, and printed by --profile. A segment that is large and does
    // nothing large is a WAIT, which is what this exists to find.
    enum CpuSeg {
        kSegPre, kSegStream, kSegInput, kSegHooks, kSegDrops, kSegPhysics, kSegLife,
        kSegAmbience, kSegSetup, kSegPublish, kSegRecord, kSegPresent, kSegTail, kSegCount
    };
    static constexpr const char *kSegName[kSegCount] = {
        "pre (sim start, sun)", "stream (World::update)", "input", "test hooks",
        "drops + held", "loose, arrows, bullets, physics", "life", "ambience, crumbs",
        "render setup", "publish + refit", "record gpu work", "fg tag + blit + hud",
        "recorder, stats, tail"};
    double segSum_[kSegCount] = {}, segWorst_[kSegCount] = {};
    double segFrame_[kSegCount] = {};   // this frame's, for --hitch; reset when it is recorded
    static_assert(int(kSegCount) <= 16, "HitchFrame::seg holds 16");
    long segFrames_ = 0;
    bool rebaseSaid_ = false;   // a re-base this frame: its segments are printed at the frame's end (tickClip)
    std::chrono::steady_clock::time_point segMark_;
    // Video memory in use now, GB (DXGI's CurrentUsage); -1 if unreported.
    // The same query as the load's "gpu" line, for reports mid-game.
    double vramUsedGB() { return vramGB(false); }
    // What the OS will let this process have -- the Budget DXGI reports, which
    // is below the card's size by whatever else the desktop is holding.
    double vramBudgetGB() { return vramGB(true); }
    double vramGB(bool budget);
    void segBegin() {
        segMark_ = std::chrono::steady_clock::now();
        for (double &v : segFrame_) v = 0.0;   // once a frame: see onFrameRender's first line
    }
    void segEnd(CpuSeg s) {
        const auto t = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t - segMark_).count();
        segSum_[s] += ms;
        segFrame_[s] += ms;
        if (ms > segWorst_[s]) segWorst_[s] = ms;
        segMark_ = t;
    }

    // -- ...AND THE LIFE SEGMENT, BY POPULATION ------------------------------
    //
    // "life" is one number over seven populations and four wide gathers, and
    // its worst frame was 11.8 ms. Lapped per population, always on, printed by
    // --profile: a spike with a name is a spike somebody can fix.
    // ...and the PHYSICS bucket the same way, which lumped the ground patch in
    // with the solver.
    enum LifeLap { kLapButterflies, kLapPerchGather, kLapBirds, kLapLake, kLapFlock,
                   kLapMammals, kLapDecorGather, kLapBees, kLapCritters, kLapParticles,
                   kLapGround, kLapSolver, kLapDebris,
                   // (THE STREAMING CORE, 2026-11-15: "pre" and "publish + refit" were 16 and 8 ms of every frame with no names in them)
                   kLapPreHead, kLapPreGround, kLapPreTrees, kLapPreTail, kLapPubHand, kLapPubMovers, kLapPubGrass,
                   kLapPubSway, kLapPubTlas, kLapCount };
    static constexpr const char *kLapName[kLapCount] = {
        "life: butterflies", "life: perch gather (115 m)", "life: perched birds",
        "life: lake life", "life: songbird flock", "life: bunnies + marchers",
        "life: hive/bloom/bank gathers", "life: bees", "life: critters", "life: particles",
        "phys: ground patch", "phys: solver step", "phys: debris update",
        "pre: frame start, sun", "pre: ground slices + mesh", "pre: trees update", "pre: webs, filled map",
        "pub: hand, badges, labels", "pub: movers' publish", "pub: grass + weed", "pub: tree sway",
        "pub: top level refit/rebuild"};
    double lapSum_[kLapCount] = {}, lapWorst_[kLapCount] = {};
    std::chrono::steady_clock::time_point lapMark_;
    void lapBegin() { lapMark_ = std::chrono::steady_clock::now(); }
    void lap(LifeLap k) {
        const auto t = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t - lapMark_).count();
        lapSum_[k] += ms;
        if (ms > lapWorst_[k]) lapWorst_[k] = ms;
        lapMark_ = t;
    }

    // -- THE DEBUG LAYER'S OWN MESSAGES, ON STDOUT -------------------------
    //
    // (2026-09-23.) --debug turns the D3D12 validation layer on, and it then
    // reports every bad barrier and every wrong state -- to OutputDebugString,
    // which no run of this engine is ever attached to. So a --debug run that
    // printed nothing proved nothing. This drains the info queue once a frame,
    // errors and warnings only, capped so a bad frame cannot flood the log.
    int infoPrinted_ = 0;
    void drainInfoQueue();

    // -- V2_ABLATE: WHAT EACH FEATURE COSTS THE CAMERA TRACE ----------------
    //
    // (2026-09-23, the optimisation pass.) The trace is one dispatch and one
    // GPU number, 8.3 ms, and a number that size says nothing about which of
    // the dozen things the shader does per pixel is expensive. So under
    // --profile with V2_ABLATE=1 a STANDING run switches one feature off per
    // phase and books the camera scope's GPU time against it. Same view, same
    // frames, one build: the only honest way to rank them. Every switch it
    // touches is put back when its phase ends.
    static constexpr int kAblFirst = 300, kAblLen = 180, kAblSkip = 30;
    enum Abl { kAblBase, kAblNoFog, kAblNoClouds, kAblNoSky, kAblDepth1, kAblDepth3,
               kAblNoAtmo, kAblBase2, kAblCount };
    static constexpr const char *kAblName[kAblCount] = {
        "baseline", "no fog march", "no clouds", "no sky rays", "1 bounce (direct only)",
        "3 bounces", "no atmosphere", "baseline again"};
    double ablSum_[kAblCount] = {}, ablFog_[kAblCount] = {}, ablAll_[kAblCount] = {};
    int ablN_[kAblCount] = {};
    int ablPrevPhase_ = -1;
    int ablFrame_ = 0;
    Falcor::Profiler::Event *ablCam_ = nullptr, *ablFogEv_ = nullptr, *ablRoot_ = nullptr;
    static bool ablateOn() {
        static const bool on = std::getenv("V2_ABLATE") != nullptr;
        return on;
    }

