// -- THE MAP'S BRIDGES (world/app_bridge.cpp) -- #included inside ForestApp ---------------------------------------------
// (user 2026-11-13, earth.bat, WA 20 ending on two sandy spits across Thunder Arm: "can you create a bridge here: and connect
//  the road"). tools/osm_bridges.py writes <map>.vbbridges -- each OSM road bridge's centreline and deck height; here each
// one is VOXELS on the world's own 10 cm lattice (deck, asphalt and the road's lines, curbs, concrete barriers, a girder,
// piers into the ground), drawn as tiles of flyer props and stood on as a building's floor is (a Solid with its own voxels,
// World::levelSolid's recipe). The car rides its deck's own line, as it rides a road (carGroundY).
struct Bridge {
    std::vector<std::array<float, 3>> pts;   // its centreline: WORLD x, z (the map's frame) and the deck's DEM height
    float half = 3.0f;                       // the road's half width
    int flags = 0;                           // 1 the yellow middle line, 2 white edge lines (osm_roads.py's)
    int64_t i0 = 0, j0 = 0;                  // its box's corner, WORLD voxels (x, z)
    int y0 = 0;                              // ...and its bottom, in DEM voxels (local y = datumY + y0 x 10 cm)
    int nx = 0, ny = 0, nz = 0;              // its box, voxels (x, UP, z)
    SparseGrid vox;                          // its voxels: palette entries of kBridgePal (0 empty)
    std::vector<int16_t> col;                // per column (x + z nx): its top voxel + 1, 0 none
    std::vector<int16_t> colLo;              // ...and its lowest voxel (a tile is cut from vox between the two)
    struct Tile {
        int model = -1, sx = 0, sy = 0, sz = 0;   // a drawn piece (addFlyerModel's dims: x, UP, z); -1 not built now
        int x0 = 0, y0 = 0, z0 = 0;               // its corner in the bridge's box, voxels
        int w = 0, h = 0, d = 0;                  // its box, voxels (x, UP, z) -- known before it is built
        int slot = -1;                            // the flyer slot it is drawn in while it is wanted (-1 none) -- ITS OWN
        bool want = false;                        // in the near list now (tickBridges)
        // ITS MODEL MADE ON A WORKER (2026-11-20, "the game is hitching in general": a tile's model was 100-470 ms of the
        // main thread -- "bridges: a tile 385 x 385 x 187 ... model 284.5 ms"): its voxels cut and meshed there (job), then
        // put in as a clone of the bridges' template (World::cloneFlyerMesh) -- the caves' way
        struct Job {
            std::atomic<bool> done{false};
            VoxMesh mesh;
            int sx = 0, sy = 0, sz = 0;
            size_t got = 0;
        };
        std::shared_ptr<Job> job;
    };
    std::vector<Tile> tiles;
    // A HOUSE (tools/osm_buildings.py's .vbhouses -- app_bridge.cpp buildHouse): its footprint and look, kept so its voxels
    // are made the first time one of its tiles is wanted (hKind -1: a bridge). Until then col is empty
    std::vector<float> hxz;
    int hKind = -1, hRoof = 0, hLevels = 1;
    float hH = 0.0f, hLo = 0.0f, hHi = 0.0f, hDatum = 0.0f;
    uint32_t hSeed = 0;
    // ...ITS VOXELS MADE ON A WORKER TOO (user 2026-11-24, live-watched: "alot of hitching when in the jet" -- 25-419 ms
    // frames, every one in tickBridges -> buildBridgeTile -> buildHouse, a house's voxels made on the main thread the first
    // time it was wanted, several a second at a jet's speed). The worker builds into a box of its own (HouseOut -- the
    // fields buildHouse writes); tickBridges' next ask takes it into the house once done
    struct HouseOut {
        int64_t i0 = 0, j0 = 0;
        int y0 = 0, nx = 0, ny = 0, nz = 0;
        float half = 0.0f;
        int flags = 0;
        SparseGrid vox;
        std::vector<int16_t> col, colLo;
        bool ok = false;
        std::atomic<bool> done{false};
    };
    std::shared_ptr<HouseOut> houseJob;
};
std::vector<Bridge> bridges_;
// A HOUSE'S FOOTPRINT AS A WALL TO LIFE (user 2026-11-18: "I saw a deer go right through a house.. prevent that from
// happening"): is the local point (x, z) inside a house's outline, or within `pad` metres of it? A 64 m grid of the
// houses' boxes (houseGrid_, built when the houses are in) keeps it to the few near. Bunnies::building asks it
bool houseBlocksAt(float x, float z, float pad);
std::map<int64_t, std::vector<int>> houseGrid_;
size_t houseGridOf_ = size_t(-1);
bool bridgesShown_ = false;
// THE TILES STREAM (2026-11-14, the Smokies 50 km at 5 fps: its 420 bridges were 1359 tiles, 105 M triangles, ALL built
// at load -- 23 s of it -- for 512 slots handed out in file order, so the ones drawn were not even the near ones): only
// the nearest kBridgeSlots within kBridgeDrawM are built (a few a frame, under a time budget) and drawn; one left past
// kBridgeKeepM gives its model back. A slot with nothing to draw wears bridgeHoldModel_ (one voxel, always live -- a
// hidden instance must still point at a living structure)
std::vector<std::pair<int, int>> bridgeWant_;   // (bridge, tile), nearest first
std::vector<uint8_t> bridgeSlotUsed_;
std::vector<std::pair<int, int>> bridgeSlotOwner_;   // each slot's (bridge, tile), (-1, -1) free
int bridgeHoldModel_ = -1;
long bridgeTickN_ = 0;
bool buildBridgeTile(Bridge &br, Bridge::Tile &t);      // (started on a worker -- tickBridges takes it when done)
bool buildBridgeTileNow(Bridge &br, Bridge::Tile &t);   // (...made on this thread: a bite into a house)
static size_t cutBridgeTile(const Bridge &br, const Bridge::Tile &t, VoxModel *out);   // (its voxels -- read only, a worker's)
void loadBridges();                                                              // the map's, at load
// A HOUSE STRUCK (user 2026-11-17: "make the buildings able to be hit with tools, just like the environment"): houseRay --
// the first house voxel a ray meets within reachM (its point and distance); houseChip -- a round bite out of the house's
// own voxels there, its tile meshed again in the same slot, what came out a loose body. Voxels out, or 0
bool houseRay(const Vec3 &from, const Vec3 &dir, float reachM, Vec3 *at, float *dist) const;
int houseChip(const Vec3 &at, const Vec3 &dir, int radiusVox);
uint8_t houseMat_[64] = {};   // a tile-palette entry's world material (0: not asked yet)
void tickBridges();                                                              // their tiles published (every frame)
void bridgeSolids(std::vector<Solid> *out, float reachM, const Vec3 &at) const;  // the ones within reachM of at (local)
// THE DECK UNDER (x, z) (LOCAL m): its top's height (smooth, as carGroundY's road), if one is there within the deck's
// width and no more than `below` m under nearY (a car under it is not on it)
bool bridgeDeckY(float x, float z, float nearY, float below, float *y) const;
