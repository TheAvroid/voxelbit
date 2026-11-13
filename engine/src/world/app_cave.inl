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
        std::vector<uint8_t> lightTint;               // ...each one's colour: 0 the ember's (caps, berries), 1 the amethyst's
        std::vector<std::vector<uint32_t>> lightGems; // ...a diamond's (tint 2): the gem voxels in sight of it when grown (model
                                                      //    voxel indices -- what you see as the diamond; empty for others)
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
        std::vector<std::array<int, 7>> deposits;     // its ore and amethyst (cave::Out): /tp cave coal | iron | amethyst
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
            int slot = -1;                                                   // its flyer slot past kCaveSlot0 (-1: none)
            std::vector<uint8_t> ids;                                        // its model's entry -> material table (re-meshing)
            std::future<VoxMesh> meshF;                                      // a re-mesh on a worker (caveDig), and
            bool again = false;                                              // ...another blow landed while it ran
            // THE KIT'S (cavekit.h, V2_CAVE_KIT=1): model is a kit piece's own tile, SHARED with every cave that has that
            // piece -- drawn turned rot quarters, never released or re-meshed in place (a blow gives the tile a model of
            // its own: pumpCaveMeshes)
            bool shared = false;
            int rot = 0;
        };
        int tilesX = 0, tilesZ = 0;
        std::vector<Tile> tiles;
        // WHAT LIES ROUND IT, per column (caveTileInput -- a face toward any of it is never seen): 0 a column off the cave
        // (the ground to gTop), 1 a roof column (the hill over colHi, the ground under colLo), 2 a dug one (the ground under
        // colLo, the sky over colHi) -- model voxels
        std::vector<uint8_t> colKind;
        std::vector<int16_t> colLo, colHi, gTop;
        std::vector<std::array<int, 3>> drips;        // ...and where water drips from its ceiling
        struct Shroom {                               // a mushroom's hitbox (cave::Out::Shroom): model voxels
            int x0 = 0, z0 = 0, w = 0, d = 0, y0 = 0, h = 0;
            std::vector<int16_t> top;
            std::vector<uint8_t> vol;                 // ...its voxels, x + z*w + y*w*d: the walk hugs the stem and the cap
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
            // ITS VOXELS, for the tools (user 2026-10-27: "let the player take chunks out of the vines or anything else in
            // the caves"): its box in the cave's model voxels (corner, width x depth x height), the voxels in MagicaVoxel's
            // order (x + z*bw + y*bw*bd, the cave's palette entries), its entry -> id table; gone once cut to nothing
            int bx0 = 0, by0 = 0, bz0 = 0, bw = 0, bd = 0, bh = 0;
            std::vector<uint8_t> m, ids;
            bool gone = false;
            // A SPIDER WEB IN PIECES (user 2026-10-27: "you have the spider web swaying as one chunk but it should be
            // seperated into multiple chunks like the pine forest web"): each patch of its sheet a plant of its own,
            // the web they make up (-1: not a web's), and which way its sheet faces -- the whole web's
            int web = -1;
            bool webThinX = false;
        };
        std::vector<Plant> plants;
        // ITS SPIDER WEBS' FRAMES (the trees' orb, hung out from a wall -- cavegen's webCell): the plant, the orb's u (out
        // from the rock) as a model axis (ux, uz: one of them +-1), and its cell (u 0, v 0) in model voxels -- what the
        // pines' spider walk needs to stand one on it (ForestApp::tickSpiders, a TreeStream::Web made of it)
        struct WebAt {
            int plant = -1, ux = 0, uz = 0, x = 0, y = 0, z = 0;
        };
        std::vector<WebAt> webAt;
        std::unordered_map<uint64_t, int> plantAt;   // a plant's voxel (model x | y << 20 | z << 40) -> its index in plants
        static uint64_t plantKey(int x, int y, int z) { return uint64_t(uint32_t(x)) | uint64_t(uint32_t(y)) << 20 | uint64_t(uint32_t(z)) << 40; }
        // MOVE-ONLY: the tiles' futures can't be copied, and plantAt's move isn't noexcept, so without this caves_ grows
        // by COPYING (move_if_noexcept) and the build fails
        CaveLive() = default;
        CaveLive(CaveLive &&) = default;
        CaveLive &operator=(CaveLive &&) = default;
        CaveLive(const CaveLive &) = delete;
        CaveLive &operator=(const CaveLive &) = delete;
    };
    std::vector<CaveLive> caves_;   // the one grown now (0 or 1 -- caveStream)
    // -- CAVES ALL OVER THE MAP, SOMEWHAT RARE (user 2026-10-27: "Can you put the caves all over the map?" + "keep them
    //    somewhat rare"): the map's sites (<map>.vbcavesites, tools/cave_spread.py -- 4 km apart at least), ONE grown at a
    //    time, the nearest, once you come near its mouth: its shape and the cave on workers, the ground copied for them and
    //    its models put in a few a frame (caveLoadStep), the hill opened last; taken out again when you are far (caveUnload)
    struct CaveSiteRec {
        double x = 0.0, z = 0.0;     // the mouth, world metres
        float ux = 1.0f, uz = 0.0f;  // the way in
        int seed = 13;               // its noise (cavegen.h's Net)
        std::string scan;            // V2_CAVE_SCAN: the scan laid there, and how (tools/cave_sites.py)
        float u0 = 0.0f, yfloor = 0.0f, scale = 1.0f, ex = 0.0f, ey = 0.0f;
        bool rot = false;
        bool field = false;          // CAVES 2: found in the map's cave field (caveFieldScan), its shape the field's (fieldShape)
    };
    std::vector<CaveSiteRec> caveSites_;
    int caveLiveSite_ = -1;   // the site caves_ holds (-1: none)
    struct CaveShared;        // what every cave shares (app_cave.cpp)
    struct CaveLoad;          // a cave on its way in
    struct CaveGrown;         // ...grown on its worker
    std::shared_ptr<CaveShared> caveShared_;
    std::shared_ptr<CaveLoad> caveLoad_;
    std::vector<std::pair<uint64_t, int64_t>> caveCarveUndo_;   // the live cave's mouth as the ground had it (uncarveColumns)
    void caveSharedInit();
    int caveNearestSite(double wx, double wz, double *dist) const;
    void caveStream();               // each frame (tickCaves)
    // CAVES 2 (user 2026-11-02): the field's own entrances round you, as sites -- a 1.6 km square scanned whenever you
    // cross into another kCaveScanCellM cell (and at the load), the best entrance a kCaveSiteCellM cell kept
    void caveFieldScan(double wx, double wz);
    bool caveFieldCaves_ = false;      // the field's caves (the default), not the old sites (V2_CAVE_SITES=1)
    static void caveFillFieldNet(cave::Shape &S, const cavefield::Field &F, double wx, double wz, float ux, float uz,
                                 double mouthY, const std::function<int(int64_t, int64_t)> &topVox);
    int64_t caveScanAt_ = INT64_MIN;   // the scan cell last scanned (x << 32 | z)
    std::set<int64_t> caveSiteCells_;  // the site cells that have their site (or were found to have none)
    bool caveLoadStep(bool wait);    // the load's next steps (wait: all of them now -- the launch's); true once it is done
    void caveGrowNow(int site);      // that site's cave grown whole NOW, the live one let go first (/tp cave <n>: there when you land)
    static std::shared_ptr<CaveGrown> caveGrow(const CaveSiteRec &site, const CaveLoad &L, const CaveShared &sh);
    void caveUnload();               // the live cave out: its models, the hill whole again, its life
    bool caveLifeModels_ = false;    // the bats', the mice's and the drips' models made (once)
    int caveTileBase_ = -1;          // the template every cave tile is cloned off (its colour table and ids -- caveLoadStep)
    // THE CAVE KIT (cavekit.h -- V2_CAVE_KIT=1; user 2026-10-28, "Placed like trees (instanced)"): its pieces grown once on a
    // worker, every piece's tiles meshed and put in as models every cave shares
    struct CaveKit;
    std::shared_ptr<CaveKit> caveKit_;
    void caveKitStart();
    bool caveKitStep(bool wait);     // true once the kit's models are all in
    void caveEnsureMaterials(const std::array<std::array<uint8_t, 4>, 255> &pal);   // the polish, the tile template (once)
    int cavePlantBase_ = -1;         // ...and every cave plant (all 255 entries, the glow and polish colours forced)
    double caveOriginX_ = 1e30, caveOriginZ_ = 1e30;   // the clip origin the slots were last published under
    float caveGlowWas_ = -1.0f;   // the lamps' air glow (RenderSettings::sparkGlow) put by while the eye is in a cave (-1: not)
    bool caveInside_ = false;     // the player is in a cave: under its ground's own top (caveInsideNow, each frame)
    uint8_t caveAmethystMtl_ = 0; // the amethyst tips' own glowing material (loadCaves; 0: none -- they stay plain)
    uint8_t caveDiamondMtl_ = 0;  // ...and the diamonds' cyan one (2026-10-28)
    uint8_t diamondGlowMtl();     // ...made if it is not yet, and given -- the menus' empty squares glow with it too
    bool caveInsideNow() const;
    // A LAUNCH THAT LEFT OFF IN A CAVE (user 2026-10-27: "when I spawn back in from being in the cave, Its not putting me
    // back into the cave"): the walker is placed before the caves load, on the ground's top -- the hillside over it. After
    // loadCaves this puts him back at the saved height when that is under a cave column's own top. True if it did.
    bool caveResume();
    bool houseResume();   // ...and a launch that left off in a placed cabin, on its floor (world/app_cave.cpp)
    // A LOOSE BODY'S FLOOR IN A CAVE (VoxelTerrain::bodyCaveTopVox): LOCAL column (i, j) asked from World voxel height
    // yVox -- the top of the walk's rock under it, or of the rock it is in; INT_MIN off the caves
    int caveBodyTopVox(int i, int j, int yVox) const;
    // NEVER IN THE ROCK (user 2026-10-27: "I also still can clip through the caves walls and cieling. really prevent this
    // from happening"): after every step, a body overlapping a cave's walk voxels is moved to the nearest place within
    // a metre where it overlaps none -- or, with none, back to where it last stood clear. Its fall is stopped.
    void caveKeepOut();
    // EVERY FLOOR THE WALK HAS THAT THE WORLD DOES NOT KNOW (VoxelTerrain::bodyFloorSolids): the woods' mushrooms
    // (TreeStream::mushroomsNear) and a cave's, near the LOCAL point -- a loose body's window lands on them as you do.
    // A new standable thing the app adds to the walk is added HERE too (user 2026-10-27: "... and also on any future
    // implementations")
    void bodyFloorSolids(const Vec3 &centre, float reachM, std::vector<Solid> *out) const;
    float caveDugTopM(float x, float z) const;   // a dug mouth column's floor to the woods' animals (NaN: not one)
    bool caveSolidAt(float x, float y, float z) const;   // a cave's rock at a LOCAL point (a dropped item's wall)
    bool caveBodyInRock(const Vec3 &feet);   // the walls' box at those feet overlaps a cave's walk voxels
    Vec3 caveClearPos_{0.0f, 0.0f, 0.0f};
    bool caveClearHave_ = false;
    void loadCaves();                                   // at load (app_load.cpp), after the world's saved digs
    void tickCaves();                                   // their slots, again whenever the local origin moves
    void caveSolids(std::vector<Solid> *out, float reachM);   // within reachM of the footprint: a building collider
    void publishCaveLights();                           // after the campfires' (app_frame.cpp)
    void tickCliffVines();                              // the cliffs' swaying vines near you (app_cave.cpp)
    void publishCliffMossLights();                      // ...and the cliffs' vines' golden berries (app_cave.cpp)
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
        bool dead = false;   // killed (ForestApp::killLifeAt): no longer drawn or moved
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
    // THE FROGS, DEEP IN (user 2026-10-27: "I want you to put frogs deeper in the caves" -- "include their sound files"):
    // the pine forest's frog -- the grown red-eyed tree frog (Critters::frogHopStrip; user: "not my .vox file frogs. I meant the pine forest frogs"), kFrogHopBake's rise and leap on the floor runs kCaveFrogDepthM or more under
    // the mouth -- sitting, then a hop forward (away from you when you come near), its ribbit the woods frog's
    // (lifesound.h's "cave frog", caveLifePoints). Their slots after the drips'
    struct CaveFrog {
        int cave = 0;
        double wx = 0.0, wz = 0.0;     // where it sits (a hop's start), world metres
        int yVox = 0;                  // the floor under it, model voxels
        float yaw = 0.0f;              // the way it faces: atan2 of its travel (x, z)
        double tx = 0.0, tz = 0.0;     // a hop's landing...
        int tyVox = 0;                 // ...and its floor
        float frame = -1.0f;           // the hop's frame (-1 sitting)
        float wait = 0.0f;             // seconds till it hops
    };
    std::vector<CaveFrog> caveFrogs_;
    void caveLifePoints(std::vector<LifeAt> *out) const;   // the cave's life to the ear (lifesound.h): the frogs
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
        int plant = -1;                       // ...a plant's (CaveLive::plants), not the rock's
        Vec3 point{0.0f, 0.0f, 0.0f};
    };
    CaveHit caveHit_;
    void caveSwing(Swing *s);
    bool caveStrikeWeb();   // a blow on a cave web breaks it, whatever the hand holds (beside strikeWeb)
    // ore: whether the bite may take coal and iron (false for the bare hand -- "make sure that the fist cant mine ores").
    // spoilBase: the chunk's colour table -- the hit tile's own, its voxels that tile's ids, so a chunk is the colours it
    // was cut from ("when mining the ores with the pick, the chunks are grey instead of the ore color")
    bool caveDig(int radiusVox, std::vector<uint8_t> *spoil, int *n, Vec3 *at, bool ore = true, uint32_t *spoilBase = nullptr);
    int caveDigOre_ = 0;   // coal, iron and amethyst voxels the last caveDig took (/cavedig's report)
    void caveTileBuild(CaveLive &c, int ti, bool trim = true);   // (re)make a tile's model from c.vox (the glow colours forced round it); trim: its own mesh at once
    // THE CAVE'S OWN MESHER (user 2026-10-27: "pursue futher optimizations within the cave. Im experiencing hitching"): a
    // tile meshed as a box on its own walled every side where its rock met the next tile's, and the 2 m shell's outside
    // faced the hill -- millions of triangles no ray from the cave can reach. A tile is meshed against the cave round it
    // and what lies past it (colKind): a face toward rock or the buried ground is left out. Its input is copied (a voxel
    // of apron round it) so a worker can mesh while the main thread digs
    struct CaveTileIn {
        int w = 0, d = 0, h = 0;
        std::vector<uint8_t> vox;   // the tile's voxels, x + z*w + y*w*d
        std::vector<uint8_t> occ;   // (w+2) x (d+2) x (h+2) round it: 1 where a face toward it is never seen
    };
    CaveTileIn caveTileInput(const CaveLive &c, int x0, int y0, int z0, int w, int h, int d) const;
    static VoxMesh meshCaveTile(const CaveTileIn &in, const std::vector<uint8_t> &ids);
    void caveTilePublish(const CaveLive &c, int ti);
    // CAVES 2 STEP 3 (V2_CAVE_SPANS=1): the ground draws the cave's rock -- see caveSpanRuns (app_cave.cpp)
    static constexpr int kCaveSpanRuns = 8;
    static bool caveSpans();
    std::vector<uint32_t> caveSpanRuns(const CaveLive &c, const std::vector<uint32_t> &oneRun) const;
    bool caveTileUnderRoof(const CaveLive &c, const CaveLive::Tile &t) const;
    void caveSpanAir(const CaveLive &c, const std::vector<uint32_t> &runs);   // the coarse air map (ClipGround::hollowAir8/64)
    void caveTileRemesh(CaveLive &c, int ti);           // a dug tile meshed again on a worker, its box kept (no hitch)
    void pumpCaveMeshes();                              // each frame (tickCaves): the finished ones swapped in
    void caveFloraLean(const CaveLive::Plant &pl, float t, float *ax, float *az);   // its sway now (drawn and struck alike)
    void tickCaveFlora();                               // each frame (tickCaves): the plants' sway near you
    double caveFloraOX_ = 1e30, caveFloraOZ_ = 1e30;    // the origin the far plants were last published under
    void tickCaveLife();                                // each frame (tickCaves)
    int caveFloorVox(const CaveLive &c, double wx, double wz, int nearVox) const;   // the walk's floor top under (wx, wz) near a height, INT_MIN none
