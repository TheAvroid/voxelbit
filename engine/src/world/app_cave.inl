    // -- THE CAVES (user 2026-10-26: "we need caves to our terrain. We need natural caves. caves that are lush and green
    //    with light sources. caves full of life" -> "yes" to one prototype near spawn) -------------------------------
    // Each a voxel model that IS the ground over its columns (world/cavegen.h): built once at load off the ground's own
    // heights, the ground under it dug to its bottom (ClipGround::carveColumns), drawn in a kCaveSlot0 flyer slot, walked
    // on voxel by voxel as a building is (Solid::interior), and lit by a bulb over every glow-mushroom cluster. Not in the
    // players' build yet; V2_NO_CAVES=1 leaves them out. Bodies in world/app_cave.cpp.
    struct CaveLive {
        int model = -1;
        int sx = 0, sy = 0, sz = 0;                   // VoxAsset dims (sy the height)
        int64_t ci0 = 0, cj0 = 0;                     // its corner column, world
        int baseVox = 0;                              // its bottom, voxels above the datum
        std::vector<uint8_t> walk;                    // the walk's voxels (cave::Out::walk)
        std::vector<int16_t> colTop;
        std::vector<int> surf;                        // each column's own ground top before the cave (INT_MIN: not its)
        std::vector<std::array<double, 3>> lights;    // world x, voxels above the datum, world z
        double mouthX = 0.0, mouthZ = 0.0;            // world m, and the way in
        float inX = 0.0f, inZ = 0.0f;
        int mouthTopVox = 0;                          // the mouth's ground before the cave took it, voxels above the datum
        float roomU = 0.0f, roomV = 0.0f, roomFloorM = 0.0f;   // its heart (/tp cave in): metres in, to the left; its floor over the mouth's ground
        // ITS MOUTH AS THE SKY'S WINDOW (TraceLights' cavePortalShare): the rectangle over the cave's air beside the dug
        // way in -- its middle (world x, z; y over the datum), half width and half height (metres); portal false: none
        bool portal = false;
        double portalX = 0.0, portalZ = 0.0;
        float portalY = 0.0f;
        Vec3 portalA{0.0f, 0.0f, 0.0f}, portalB{0.0f, 0.0f, 0.0f};
        std::vector<std::array<int, 3>> roosts, runs; // its life's places, model voxels (cave::Out)
        // ITS VOXELS, KEPT -- THE TOOLS DIG THEM (user 2026-10-26: "I cant use any of the stone tools on the cave walls"):
        // the model (x + z*sx + y*sx*sz, palette entries of `pal`), drawn as kCaveTile x kCaveTile-column TILES, each its
        // own flyer model in its own slot so a blow re-meshes only what it touched; and what may be dug -- a dug column
        // anywhere, a hollow one only inside its hollow (past it the ground is drawn, and a hole there showed the sky)
        std::vector<uint8_t> vox;
        std::array<std::array<uint8_t, 4>, 255> pal{};
        std::vector<uint32_t> hollow;                 // (ClipGround's copy: lo | hi << 16 voxels over the datum, 0 none)
        std::vector<uint8_t> dugMask;                 // x + z*sx: 1 the column is dug open
        struct Tile {
            int model = -1, x0 = 0, z0 = 0, y0 = 0, w = 0, d = 0, h = 0;   // model voxels; h the rows it holds from y0
            int msx = 0, msy = 0, msz = 0;                                   // the flyer model's dims (msy its height)
            std::vector<uint8_t> ids;                                        // its model's entry -> material table (re-meshing)
            std::future<VoxMesh> meshF;                                      // a re-mesh on a worker (caveDig), and
            bool again = false;                                              // ...another blow landed while it ran
        };
        int tilesX = 0, tilesZ = 0;
        std::vector<Tile> tiles;
        std::vector<std::array<int, 3>> drips;        // ...and where water drips from its ceiling
        struct Shroom {                               // a mushroom's hitbox (cave::Out::Shroom): model voxels
            int x0 = 0, z0 = 0, w = 0, d = 0, y0 = 0, h = 0;
            std::vector<int16_t> top;
        };
        std::vector<Shroom> shrooms;
        // ITS PLANTS, each its own swaying piece (cave::Out::Flora): the model, its dims, where its middle rests and the
        // point it swings about (world x / z metres, y over the datum), how far it swings and its own phase
        struct Plant {
            int model = -1, sx = 0, sy = 0, sz = 0;
            uint8_t kind = 0;
            double cx = 0.0, cz = 0.0, px = 0.0, pz = 0.0;
            float cy = 0.0f, py = 0.0f;
            float swingRad = 0.0f, phase = 0.0f;
        };
        std::vector<Plant> plants;
    };
    std::vector<CaveLive> caves_;
    double caveOriginX_ = 1e30, caveOriginZ_ = 1e30;   // the clip origin the slots were last published under
    float caveGlowWas_ = -1.0f;   // the lamps' air glow (RenderSettings::sparkGlow) put by while the eye is in a cave (-1: not)
    bool caveInside_ = false;     // the player is in a cave: under its ground's own top (caveInsideNow, each frame)
    bool caveInsideNow() const;
    void loadCaves();                                   // at load (app_load.cpp), after the world's saved digs
    void tickCaves();                                   // their slots, again whenever the local origin moves
    void caveSolids(std::vector<Solid> *out, float reachM);   // within reachM of the footprint: a building collider
    void publishCaveLights();                           // after the campfires' (app_frame.cpp)
    // -- ITS LIFE (user 2026-10-26: "add high quality mice and bats to the insides of caves. let the bats stick to cielings
    //    and hang upside down" -- "I meant high quality mouse and bat sounds": the sounds are the bed's, tools/cave_bed.py)
    // The bats hang from the roosts (ai/batgen.h), a cluster to a roost, still but for a shiver of the wings now and then
    // -- and every so often, or when you come near, one drops and flies the cave's air (user 2026-10-26: "have the bats
    // fly around as well") for a while, round the walls and round you, then back to its own roost (caveBatFlight);
    // the mice (mammalgen's kMouse, its walk) scurry from run to run over the cave's own floor (the walk volume), pause,
    // and bolt from you inside kCaveMouseFleeM. kCaveLifeSlots slots after the caves'.
    struct CaveBat {
        int cave = 0;
        Vec3 at;                 // world x, the ceiling's underside, world z (x and z world metres, y local)
        double wx = 0.0, wz = 0.0;
        float yaw = 0.0f;
        double shiverUntil = 0.0, nextShiver = 0.0;   // simMs_
        int shown = -1;          // the frame published (-1: never)
        // ON THE WING
        int state = 0;           // 0 hanging, 1 flying, 2 flying home
        double fx = 0.0, fz = 0.0;   // where it is: world metres...
        float fy = 0.0f;             // ...and metres over the datum
        Vec3 dir{1.0f, 0.0f, 0.0f}, want{1.0f, 0.0f, 0.0f};   // the way it flies, the way it would
        float flap = 0.0f, roll = 0.0f, prevYaw = 0.0f;
        double nextFlight = 0.0, flightUntil = 0.0, homeSince = 0.0, wantUntil = 0.0;   // simMs_
    };
    struct CaveMouse {
        int cave = 0;
        double wx = 0.0, wz = 0.0;   // world metres
        int yVox = 0;                // the floor under it, model voxels
        float yaw = 0.0f, phase = 0.0f, pause = 0.0f;
        double tx = 0.0, tz = 0.0;   // where it is going (world metres)
        bool going = false, fleeing = false;
    };
    // THE DRIPS (user 2026-10-26: "add water that drips from the caves cieling"): kCaveDrips drops at once, each from one
    // of the cave's drip points near you (cave::Out::drips) straight down under the one gravity to the walk's floor under
    // it, a splat there for a moment, then a while before it falls again -- from wherever is near you then
    struct CaveDrip {
        int cave = -1;
        double wx = 0.0, wz = 0.0;     // world metres
        float topY = 0.0f, floorY = 0.0f;   // metres over the datum: the drop's start, the floor it lands on
        double startMs = 0.0;          // simMs_ it lets go (the wait before is the gap between drops)
        int shown = -1;                // 0 drop, 1 splat, -1 nothing published (hidden)
    };
    std::vector<CaveDrip> caveDrips_;
    int caveDropModel_ = -1, caveSplatModel_ = -1;
    int caveDropDims_[3] = {0, 0, 0}, caveSplatDims_[3] = {0, 0, 0};
    std::vector<CaveBat> caveBats_;
    std::vector<CaveMouse> caveMice_;
    int caveBatModel_[2] = {-1, -1};
    int caveBatDims_[3] = {0, 0, 0};
    int caveBatFly_[3] = {-1, -1, -1};   // batgen::batFly's frames
    int caveBatFlyDims_[3] = {0, 0, 0};
    std::vector<int> caveMouseFrames_;
    int caveMouseDims_[3] = {0, 0, 0};
    float caveMouseFps_ = 10.0f;
    double caveLifeMs_ = -1.0;   // the last tick's simMs_
    void loadCaveLife();                                // loadCaves' last step: the models and where each one is
    // one flying bat's tick: steer (round the walls, round `you`, home when its time is up), move, beat; lands it
    // (state 0) at its roost. hangY its middle hanging, over the datum; you over the datum too
    void caveBatFlight(CaveBat &b, float hangY, const Vec3 &you, float dt, double now);
    bool caveAirAt(const CaveLive &c, double wx, float y, double wz) const;   // the cave's hollow, not out in the open
    // -- THE TOOLS IN THE CAVE (user 2026-10-26: "let me use all the stone tools to manipulate the environments within the
    //    caves"): caveSwing, after the swing's own ray, takes the cave's rock under the crosshair when it is nearer (a hit
    //    every tool takes, of stone, moss or soil by its colour); the blow's dig then goes to caveDig, which takes the
    //    sphere out of the cave's voxels and its walk, throws the chunk as the ground's does, and re-meshes the tiles
    static constexpr int kCaveTile = 32;
    struct CaveHit {
        bool on = false;
        int cave = -1, x = 0, y = 0, z = 0;   // the struck voxel, model voxels
        Vec3 point{0.0f, 0.0f, 0.0f};
    };
    CaveHit caveHit_;
    void caveSwing(Swing *s);
    bool caveDig(int radiusVox, std::vector<uint8_t> *spoil, int *n, Vec3 *at);
    void caveTileBuild(CaveLive &c, int ti);            // (re)make a tile's model from c.vox (the glow colours forced round it)
    void caveTilePublish(const CaveLive &c, int ti);
    void caveTileRemesh(CaveLive &c, int ti);           // a dug tile meshed again on a worker, its box kept (no hitch)
    void pumpCaveMeshes();                              // each frame (tickCaves): the finished ones swapped in
    void tickCaveFlora();                               // each frame (tickCaves): the plants' sway near you
    double caveFloraOX_ = 1e30, caveFloraOZ_ = 1e30;    // the origin the far plants were last published under
    void tickCaveLife();                                // each frame (tickCaves)
    int caveFloorVox(const CaveLive &c, double wx, double wz, int nearVox) const;   // the walk's floor top under (wx, wz) near a height, INT_MIN none
