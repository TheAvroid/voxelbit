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
    };
    std::vector<Tile> tiles;
};
std::vector<Bridge> bridges_;
bool bridgesShown_ = false;
// THE TILES STREAM (2026-11-14, the Smokies 50 km at 5 fps: its 420 bridges were 1359 tiles, 105 M triangles, ALL built
// at load -- 23 s of it -- for 512 slots handed out in file order, so the ones drawn were not even the near ones): only
// the nearest kBridgeSlots within kBridgeDrawM are built (a few a frame, under a time budget) and drawn; one left past
// kBridgeKeepM gives its model back. A slot with nothing to draw wears bridgeHoldModel_ (one voxel, always live -- a
// hidden instance must still point at a living structure)
std::vector<std::pair<int, int>> bridgeWant_;   // (bridge, tile), nearest first
std::vector<uint8_t> bridgeSlotUsed_;
int bridgeHoldModel_ = -1;
long bridgeTickN_ = 0;
bool buildBridgeTile(Bridge &br, Bridge::Tile &t);
void loadBridges();                                                              // the map's, at load
void tickBridges();                                                              // their tiles published (every frame)
void bridgeSolids(std::vector<Solid> *out, float reachM, const Vec3 &at) const;  // the ones within reachM of at (local)
// THE DECK UNDER (x, z) (LOCAL m): its top's height (smooth, as carGroundY's road), if one is there within the deck's
// width and no more than `below` m under nearY (a car under it is not on it)
bool bridgeDeckY(float x, float z, float nearY, float below, float *y) const;
