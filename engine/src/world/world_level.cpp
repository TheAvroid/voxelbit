// ---------------------------------------------------------------------------
// world_level.cpp -- World's the asset editor's stage and the level: voxels, palette, pendant, chips.
//
// The BODIES only. World is declared in world/world.h, which keeps every
// member, every comment and every default argument -- read that first.
// tools/outline.py moved the long bodies here on 2026-10-04, so an edit to one
// of them recompiles this file instead of the whole engine.
// ---------------------------------------------------------------------------
#include "world/world.h"

namespace v2 {

void World::loadRoomButtons() {
    if (btnModel_[0] >= 0) return;
    std::vector<uint8_t> raw;
    VoxScene sc;
    std::string err;
    if (!voxLoadScene(kButtonVox(), &raw, &sc, &err) || sc.pieces.size() < 6) {
        std::fprintf(stderr, "v2: pause tools %s: %s -- no pause buttons%s", kButtonVox(),
                     err.empty() ? "fewer than six pieces" : err.c_str(), "\n");
        return;
    }
    auto addPiece = [&](int b, const VoxScene &s, const VoxScene::Piece &p) {
        VoxModel mo;
        mo.sx = p.sx;
        mo.sy = p.sy;
        mo.sz = p.sz;
        mo.pal = s.pal;
        mo.m.assign(size_t(p.sx) * size_t(p.sy) * size_t(p.sz), 0);
        for (size_t q = 0; q + 4 <= p.voxelBytes; q += 4) {
            const int x = p.voxels[q], y = p.voxels[q + 1], z = p.voxels[q + 2];
            if (x >= p.sx || y >= p.sy || z >= p.sz) continue;
            mo.m[size_t(x) + size_t(y) * size_t(p.sx) + size_t(z) * size_t(p.sx) * size_t(p.sy)] =
                p.voxels[q + 3];
        }
        btnModel_[b] = addFlyerModel(mo, std::string("pause ") + buttonLabel(b), &btnSx_[b],
                                     &btnSy_[b], &btnSz_[b], false, /*matchTol=*/0);
    };
    for (int b = 0; b < kToolButtons; ++b) addPiece(b, sc, sc.pieces[size_t(kToolPiece[b])]);
    std::printf("  room     workbench.vox tools %dx%dx%d %dx%dx%d %dx%dx%d %dx%dx%d\n",
                btnSx_[0], btnSy_[0], btnSz_[0], btnSx_[1], btnSy_[1], btnSz_[1],
                btnSx_[2], btnSy_[2], btnSz_[2], btnSx_[3], btnSy_[3], btnSz_[3]);
    // -- THE GLOBE AND THE BOOK (user 2026-11-01: "find book_quil in the files... get the file named ui" / "find the
    //    globe labeled ui") -- BY NAME, not by index: each file's object named "ui" (the globe's one 5x5x5 of its ten,
    //    the book without its quill), exact colours as the tools
    const char *kExtra[2] = {kGlobeVox(), kBookVox()};
    for (int k = 0; k < 2; ++k) {
        const int b = kToolButtons + k;
        std::vector<uint8_t> xraw;
        VoxScene xs;
        std::string xerr;
        int found = -1;
        if (voxLoadScene(kExtra[k], &xraw, &xs, &xerr))
            for (size_t i = 0; i < xs.pieces.size() && found < 0; ++i)
                if (xs.pieces[i].name == "ui") found = int(i);
        if (found < 0) {
            std::printf("  room     %s: %s -- no %s button\n", kExtra[k], xerr.empty() ? "no object named ui" : xerr.c_str(),
                        buttonLabel(b));
            continue;
        }
        // CROPPED TO ITS VOXELS, so it turns about its own middle (the book's "ui" sits in a corner of a 5x8x7 box) --
        // AND THE BOOK STOOD UP (user 2026-11-01: "turn the book to be vertical, not horizontal, and keep the white dot on
        // the book towards the top"): authored lying flat, cover up (+z) with the dot near x = 0 -- so the file's x runs
        // down the standing book (x = 0 at the top), the cover faces you (z hi nearest), y runs across. A turn, no mirror.
        const VoxScene::Piece &p = xs.pieces[size_t(found)];
        int lo[3] = {255, 255, 255}, hi[3] = {-1, -1, -1};
        for (size_t q = 0; q + 4 <= p.voxelBytes; q += 4)
            for (int a = 0; a < 3; ++a) lo[a] = mini(lo[a], int(p.voxels[q + a])), hi[a] = maxi(hi[a], int(p.voxels[q + a]));
        if (hi[0] < 0) continue;
        const bool stand = (b == kToolButtons + 1);
        VoxModel mo;
        mo.sx = stand ? hi[1] - lo[1] + 1 : hi[0] - lo[0] + 1;
        mo.sy = stand ? hi[2] - lo[2] + 1 : hi[1] - lo[1] + 1;
        mo.sz = stand ? hi[0] - lo[0] + 1 : hi[2] - lo[2] + 1;
        mo.pal = xs.pal;
        mo.m.assign(size_t(mo.sx) * size_t(mo.sy) * size_t(mo.sz), 0);
        for (size_t q = 0; q + 4 <= p.voxelBytes; q += 4) {
            const int x = p.voxels[q], y = p.voxels[q + 1], z = p.voxels[q + 2];
            const int nx = stand ? y - lo[1] : x - lo[0];
            const int ny = stand ? hi[2] - z : y - lo[1];
            const int nz = stand ? hi[0] - x : z - lo[2];
            mo.m[size_t(nx) + size_t(ny) * size_t(mo.sx) + size_t(nz) * size_t(mo.sx) * size_t(mo.sy)] = p.voxels[q + 3];
        }
        btnModel_[b] = addFlyerModel(mo, std::string("pause ") + buttonLabel(b), &btnSx_[b], &btnSy_[b], &btnSz_[b],
                                     false, /*matchTol=*/0);
        std::printf("  room     %s ui %dx%dx%d\n", buttonLabel(b), btnSx_[b], btnSy_[b], btnSz_[b]);
    }
}

// THE 3D SOUND SLIDER'S MODELS (2026-10-07, user: "give me a white voxel to slider up
// and down. make the bar also out of voxels and make it gold"): a column of
// kVolBarVox gold voxels and one white voxel, real 10 cm voxels like everything
// else, registered once as flyer models (exact colours, as the buttons are).
// -- THE BAR, A GOLD GRADIENT A VOXEL AT A TIME (user 2026-10-07: "create a gold
//    gradient on the gold 3d slider. going from left to right. the gradient has to
//    follow the 10cm voxel rule") --------------------------------------------------
// Ten voxels, ten golds: each 10 cm voxel ONE solid colour, stepping from a deep
// gold at the bar's left end (its z = 0 -- placed across the view, the model's
// upright runs along the row) through the menus' warm gold to their bright one at
// the right. No voxel is shaded inside itself; the gradient is the steps.
// -- ...AND ONLY AS FAR AS THE KNOB (user 2026-10-07: the right side is glass) --
// so the gold is built at every length: the first `len` of the ten, each voxel
// keeping its own step of the full bar's gradient, so the gold does not restretch
// as the knob moves.
static VoxModel volumeBarModel(int len) {
    // UPRIGHT IS z IN A VoxModel (the .vox convention -- y is depth); built along y
    // it lay on its side across the view
    VoxModel bar;
    bar.sx = 1;
    bar.sy = 1;
    bar.sz = len;
    bar.m.resize(size_t(len));
    static const float kStop[3][3] = {{176, 124, 24}, {224, 167, 46}, {255, 215, 106}};   // deep, warm, bright
    for (int k = 0; k < len; ++k) {
        const float u = 2.0f * float(k) / float(maxi(1, kVolBarVox - 1));   // 0..2 over the three stops
        const int s = mini(1, int(u));
        const float f = u - float(s);
        auto ch = [&](int c) { return uint8_t(kStop[s][c] + (kStop[s + 1][c] - kStop[s][c]) * f + 0.5f); };
        bar.pal[size_t(k)] = {ch(0), ch(1), ch(2), 255};
        bar.m[size_t(k)] = uint8_t(k + 1);   // voxel z = k wears entry k + 1
    }
    return bar;
}

void World::loadVolumeSlider() {
    if (volKnobModel_ >= 0) return;
    for (int len = 1; len <= kVolBarVox; ++len)
        volBarModel_[len] = addFlyerModel(volumeBarModel(len), "volume bar", &volBarSx_[len], &volBarSy_[len],
                                          &volBarSz_[len], false, /*matchTol=*/0);
    VoxModel knob;
    knob.sx = knob.sy = knob.sz = 1;
    knob.m.assign(1, 1);
    knob.pal[0] = {255, 255, 255, 255};   // white
    volKnobModel_ = addFlyerModel(knob, "volume knob", &volKnobSx_, &volKnobSy_, &volKnobSz_, false, 0);
    // THE GLASS PAST THE KNOB, every length (2026-10-28): the menus' dark glass, upright along z as the gold is
    for (int len = 1; len <= kVolBarVox; ++len) {
        VoxModel gl;
        gl.sx = 1, gl.sy = 1, gl.sz = len;
        gl.m.assign(size_t(len), 1);
        gl.pal[0] = {kMenuGlassRgb[0], kMenuGlassRgb[1], kMenuGlassRgb[2], 255};
        volGlassModel_[len] = addFlyerModel(gl, "volume glass", &volGlassSx_[len], &volGlassSy_[len], &volGlassSz_[len],
                                            false, 0);
    }
    // THE SWITCHES' TWO VOXELS -- plain palette colours like the gold, so the sun
    // lights them as it lights the bars (user 2026-10-07: "make those voxels the
    // same material as the gold")
    static const uint8_t kSwitchRgb[2][3] = {{220, 52, 52}, {64, 200, 84}};   // off, on
    for (int k = 0; k < 2; ++k) {
        VoxModel sw;
        sw.sx = sw.sy = sw.sz = 1;
        sw.m.assign(1, 1);
        sw.pal[0] = {kSwitchRgb[k][0], kSwitchRgb[k][1], kSwitchRgb[k][2], 255};
        switchModel_[k] = addFlyerModel(sw, k ? "switch on" : "switch off", &switchSx_[k], &switchSy_[k],
                                        &switchSz_[k], false, 0);
    }
    // ...AND THE VOXEL MEMORY'S ONE VOXEL A KIND (the crafting grid's placed cells, the voxel bar)
    for (int k = 0; k < kVoxKinds; ++k) {
        VoxModel vk;
        vk.sx = vk.sy = vk.sz = 1;
        vk.m.assign(1, 1);
        vk.pal[0] = {kVoxKindRgb[k][0], kVoxKindRgb[k][1], kVoxKindRgb[k][2], 255};
        int sx = 0, sy = 0, sz = 0;
        // (meat's keeps its one voxel: a corpse's pieces are recoloured to it -- World::meatMaterial)
        voxKindModel_[k] = addFlyerModel(vk, std::string("voxel ") + voxKindName(k), &sx, &sy, &sz, k == kVkMeat, 0);
        // ...AND THE CRAFTING GRID'S PLACED CELL: the whole 3 x 3 square, one deep (user 2026-10-12: "have the voxel
        // fill up the entire square") -- .vox axes: x across, z up, y the depth (world z)
        VoxModel sq;
        sq.sx = 3, sq.sy = 1, sq.sz = 3;
        sq.m.assign(9, 1);
        sq.pal[0] = vk.pal[0];
        voxKindSquare_[k] = addFlyerModel(sq, std::string("voxel square ") + voxKindName(k), &sx, &sy, &sz, false, 0);
    }
    // ...AND THE MEAT'S SHADES (meatShades): a row of five voxels, one shade each, its voxels kept -- the deep and
    // dark reds of the lean, the bright red, and the pale streak of fat
    {
        static const uint8_t kMeatRgb[kMeatShades][3] = {
            {150, 22, 24}, {118, 16, 20}, {176, 38, 36}, {92, 12, 16}, {214, 168, 156}};
        VoxModel mt;
        mt.sx = kMeatShades, mt.sy = 1, mt.sz = 1;
        mt.m.resize(size_t(kMeatShades));
        for (int i = 0; i < kMeatShades; ++i) {
            mt.m[size_t(i)] = uint8_t(i + 1);
            mt.pal[size_t(i)] = {kMeatRgb[i][0], kMeatRgb[i][1], kMeatRgb[i][2], 255};
        }
        int sx = 0, sy = 0, sz = 0;
        meatTexModel_ = addFlyerModel(mt, "meat shades", &sx, &sy, &sz, /*keepVoxels=*/true, 0);
    }

}

// THE PLAYER'S OWN ROOM (test.bat, user 2026-12-14: "when I hit esc, spawn the player in a empty white room, this is
// seperate from the game world. this is the players own world. this is the beggining of the 3d UI design"): the stage's
// place in the sky, the wood out of the structure as it is for the deck, and in place of the deck a sealed white box --
// floor, four walls, a ceiling with one square lamp panel in its middle. Flags out here rather than World / ForestApp
// members, so the room's own code can go into a running game (see ForestApp::setHomeRoom, ui/app_room.cpp).
bool gHomeRoom = false;            // in it now (the stage is up as the room, not the asset editor's deck)
uint8_t gHomeLampMtl = mat::AIR;   // the lamp panel's material -- the tracer's bulb glass (app_frame.cpp)
static bool sStageBuiltHome = false;   // which of the two stageBlas_ holds now

void World::buildStage() {
    if (stageBlas_.valid() && sStageBuiltHome == gHomeRoom) return;
    sStageBuiltHome = gHomeRoom;
    if (gHomeRoom) {
        // ONE WHITE, AND THE LAMP ITS OWN ENTRY (exact: a colour of its own, so the bulb's glass is the panel and nothing else)
        // -- THE WHITE IS THE TABLE'S OWN 255 and the room's instance dims it (World::homeTint, world_tlas.cpp): a sealed box
        //    of albedo 1 is an integrating sphere, every face the same and no edge to see (the first shots, 2026-12-14) -- and
        //    a NEW grey cannot be had: the material table is full on test.bat's map, so forModelColor snaps one to the
        //    nearest it holds (a lilac grey: the room came out magenta)
        const uint8_t white = palette.forModelColor({255, 255, 255, 255}, false);
        bool lampRefused = false;
        uint8_t lamp = palette.forModelColor({255, 251, 244, 255}, false, /*exact=*/true, 0, false, &lampRefused);
        // (the table full, the lamp is the nearest colour it holds -- only the room and your own kit stand in here, so it
        //  glowing is safe; the same entry as the walls would light them all, so then the panel is plain white)
        gHomeLampMtl = lamp == white ? mat::AIR : lamp;
        std::printf("  home     white %d, lamp %d%s\n", int(white), int(lamp), lampRefused ? " (table full: the nearest it holds)" : "");
        uploadMaterials();
        VoxAsset a;
        a.sx = a.sz = kStageVox;
        a.sy = kHomeRoomVoxH;
        a.a.assign(size_t(a.sx) * size_t(a.sy) * size_t(a.sz), 0);
        const int lamp0 = kStageVox / 2 - kHomeLampVox / 2, lamp1 = lamp0 + kHomeLampVox;
        for (int y = 0; y < a.sy; ++y)
            for (int z = 0; z < a.sz; ++z)
                for (int x = 0; x < a.sx; ++x) {
                    const bool shell = y == 0 || y == a.sy - 1 || x == 0 || z == 0 || x == a.sx - 1 || z == a.sz - 1;
                    if (!shell) continue;
                    const bool lit = y == a.sy - 1 && x >= lamp0 && x < lamp1 && z >= lamp0 && z < lamp1;
                    a.a[size_t(x) + size_t(z) * size_t(a.sx) + size_t(y) * size_t(a.sx) * size_t(a.sz)] = lit ? 2 : 1;
                }
        std::vector<uint8_t> idOfEntry(256, mat::AIR);
        idOfEntry[1] = white;
        idOfEntry[2] = lamp;
        const VoxMesh mesh = meshAsset(a, idOfEntry, VOXEL_M);
        if (mesh.triCount() == 0) return;
        stageTri_ = pool_.upload(ctx_, mesh.tri);
        stageBlas_ = buildBlas(mesh);
        std::printf("  home     the player's room: %d x %d x %d voxels (%.1f m square, %.1f m to the ceiling), %zu tris\n",
                    a.sx, a.sy, a.sz, float(a.sx) * VOXEL_M, float(a.sy - 2) * VOXEL_M, mesh.triCount());
        return;
    }

    // Its own two colours, allocated the way every model's are. White for
    // the deck and a mid grey for the rules -- dark enough to read against
    // white under a bright sky, light enough not to look like a hole.
    // (the showcase, stageDark: one near-black for both -- the deck as the page's dark studio floor, no rules)
    const uint8_t white = stageDark ? palette.forModelColor({19, 20, 23, 255}, false) : palette.forModelColor({255, 255, 255, 255}, false);
    // (redstone.bat, V2_REDSTONE: the rules LIGHT grey -- user 2026-12-12: "give me light grey 1 meter x 1 meter grid lines")
    static const bool kLightRules = [] { const char *e = std::getenv("V2_REDSTONE"); return e && *e && *e != '0'; }();
    const uint8_t grey = stageDark ? white
                       : palette.forModelColor(kLightRules ? std::array<uint8_t, 4>{196, 196, 196, 255}
                                                           : std::array<uint8_t, 4>{120, 120, 120, 255}, false);
    uploadMaterials();

    VoxAsset a;
    a.sx = kStageVox;
    a.sz = kStageVox;
    a.sy = 1;  // a deck, not a block: one voxel thick
    a.a.assign(size_t(kStageVox) * size_t(kStageVox), 1);
    for (int z = 0; z < kStageVox; ++z)
        for (int x = 0; x < kStageVox; ++x)
            if (x % 10 == 0 || z % 10 == 0)
                a.a[size_t(x) + size_t(z) * size_t(kStageVox)] = 2;

    std::vector<uint8_t> idOfEntry(256, mat::AIR);
    idOfEntry[1] = white;
    idOfEntry[2] = grey;
    const VoxMesh mesh = meshAsset(a, idOfEntry, VOXEL_M);
    if (mesh.triCount() == 0) return;
    stageTri_ = pool_.upload(ctx_, mesh.tri);
    stageBlas_ = buildBlas(mesh);
    std::printf("  stage    %d x %d voxels (%.1f m square), %zu tris\n", kStageVox, kStageVox,
                float(kStageVox) * VOXEL_M, mesh.triCount());
}

void World::loadLevelMaps() {
    levelMaps_.clear();
    std::string path(kLevelVox());
    const size_t dot = path.find_last_of('.');
    if (dot != std::string::npos) path.resize(dot);
    path += ".maps";
    std::ifstream in(path);
    if (!in) {
        std::printf("  level    no %s -- /locate has no map names\n", path.c_str());
        return;
    }
    std::string line;
    while (std::getline(in, line)) {
        const size_t hash = line.find('#');
        if (hash != std::string::npos) line.resize(hash);
        std::istringstream ls(line);
        LevelMap m;
        if (!(ls >> m.name >> m.x0 >> m.z0 >> m.x1 >> m.z1)) continue;
        {   // (an arrival of its own, optional -- see LevelMap::spawnX)
            int sx = -1, sz = -1;
            if (ls >> sx >> sz) m.spawnX = sx, m.spawnZ = sz;
        }
        // A RECTANGLE THAT IS NOT INSIDE THE GRID IS A STALE SIDECAR, which
        // is the one way these two files can disagree: the .maps was
        // written for a bigger asset than the .vox beside it. Clamped and
        // reported rather than trusted -- an out-of-range column index is
        // a read past the end of levelColTop_.
        m.x0 = maxi(0, mini(m.x0, levelAsset_.sx));
        m.x1 = maxi(m.x0, mini(m.x1, levelAsset_.sx));
        m.z0 = maxi(0, mini(m.z0, levelAsset_.sz));
        m.z1 = maxi(m.z0, mini(m.z1, levelAsset_.sz));
        for (char &c : m.name) c = char(tolower((unsigned char)c));
        if (m.x1 > m.x0 && m.z1 > m.z0) levelMaps_.push_back(m);
    }
    std::printf("  level    %d map(s):", int(levelMaps_.size()));
    for (const LevelMap &m : levelMaps_)
        std::printf(" %s (%.0f x %.0f m)", m.name.c_str(), float(m.x1 - m.x0) * VOXEL_M,
                    float(m.z1 - m.z0) * VOXEL_M);
    std::printf("\n");
}

bool World::loadLevel() {
    if (levelLoaded_) return true;
    VoxModel mo;
    std::string err;
    // (SPARSE SINCE 2026-11-10, user: "expand the map by 4x" -- loadLevelSparse puts the file straight into bricks of
    //  palette entries, levelSrc_; levelAsset_ keeps the dimensions only, its .a stays empty)
    levelAsset_ = VoxAsset{};
    if (levelPrefetch_.valid()) {
        // read beside the models -- see World::build
        LevelPrefetch r = levelPrefetch_.get();
        if (!r.ok) {
            std::fprintf(stderr, "v2: level %s: %s -- [O] will have nowhere to go\n", kLevelVox(),
                         r.err.c_str());
            return false;
        }
        mo.pal = r.mo.pal;
        levelSrc_ = std::move(r.src);
        levelAsset_.sx = r.sx, levelAsset_.sy = r.sy, levelAsset_.sz = r.sz;
    } else {
        if (!loadLevelSparse(kLevelVox(), &levelSrc_, &levelAsset_.sx, &levelAsset_.sy, &levelAsset_.sz, &mo.pal, &err)) {
            std::fprintf(stderr, "v2: level %s: %s -- [O] will have nowhere to go\n", kLevelVox(),
                         err.c_str());
            return false;
        }
    }
    std::printf("  level    held sparse: %zu of %zu bricks hold anything (%.0f MB)\n", levelSrc_.bricksLive(),
                size_t(levelSrc_.bx()) * size_t(levelSrc_.by()) * size_t(levelSrc_.bz()), double(levelSrc_.bytes()) / 1e6);
    if (levelAsset_.sx <= 0 || levelAsset_.sy <= 0 || levelAsset_.sz <= 0) {
        std::fprintf(stderr, "v2: level %s composed to nothing\n", kLevelVox());
        return false;
    }
    loadLevelMaps();

    // -- THE COLOURS ARE NOT ALLOCATED HERE ANY MORE ---------------------
    //
    // They are allocated in buildLevelPalette, which runs after the held
    // kit has loaded, and the ORDER is the whole reason it was split out:
    // the level has a palette table of its own now, and the one thing that
    // table may not touch is an entry the KIT wears -- because the kit
    // walks through the door with you. The kit's ids are not known until it
    // has loaded. See Palette::beginLevelTable.
    //
    // WHAT IT COSTS is levelAsset_.a staying alive a few hundred
    // milliseconds longer than it used to: the file's own palette entries,
    // one byte a voxel, freed at the end of buildLevelPalette exactly as
    // they were freed at the end of this function before.
    levelPal_ = mo.pal;
    levelLoaded_ = true;
    // -- AND ITS COLOURS ARE TAKEN AFTER THE KIT, NOT HERE ---------------
    //
    // THIS HAS BEEN BOTH WAYS AND THE TABLE IS WHAT DECIDES IT. While the
    // level allocated out of the WOOD's 255 entries it had to mint here,
    // early, because colours are served first-come and deferring made the
    // level the last thing in the program to ask: the moment the rifle went
    // byte-exact and took three more, the level overran the table, 204,021
    // voxels came back AIR, and the bulb's glass went with them -- which
    // silently skipped every lamp in the map, because
    // `levelGlassMtl_ != mat::AIR` guards that whole pass.
    //
    // The arcade has a table OF ITS OWN now (see buildLevelPalette), so
    // being last costs nothing -- it is not competing with anybody. And it
    // has to be last, because the one thing that table may not reuse is an
    // entry the HELD KIT wears, and the kit's ids do not exist until it has
    // loaded. App start-up calls prepareLevelPalette straight after the
    // kit; that is the only caller and the order is the whole point.
    std::printf("  level    %d x %d x %d voxels (%.1f x %.1f x %.1f m), colours deferred\n",
                levelAsset_.sx, levelAsset_.sy, levelAsset_.sz,
                float(levelAsset_.sx) * VOXEL_M, float(levelAsset_.sy) * VOXEL_M,
                float(levelAsset_.sz) * VOXEL_M);
    return true;
}

bool World::buildLevelPalette() {
    if (!levelLoaded_ || levelPaletteReady_) return levelPaletteReady_;
    // Only the entries some voxel actually wears -- the trap every .vox
    // walks into otherwise is that the file ships all 255 palette slots
    // whether the artist used them or not, and allocating per SLOT would
    // hand this one asset the whole table.
    std::vector<uint8_t> idOfEntry(256, mat::AIR);
    // WHICH ENTRIES THE MAP WEARS, on every thread: one pass over 470 M
    // voxels was ~0.9 s of the boot on one (the boot-time pass, 2026-09-29).
    std::vector<bool> used(256, false);
    // (the bricks that hold anything, only -- the sparse store, 2026-11-10)
    levelSrc_.forEachBrick([&](int, int, int, const uint8_t *d) {
        for (int c = 0; c < SparseGrid::kB3; ++c) used[size_t(d[c])] = true;
    });
    int asked = 0;
    int greens = 0;

    // -- THE ARCADE GETS ITS OWN 255 ENTRIES, AND THIS IS WHERE IT STARTS -
    //
    // (user 2026-09-18: "cant you give me seperate tables? one palete table
    // for the sandbox world and one for the arcade with the fps maps".)
    //
    // WHAT MAY NOT MOVE is anything drawn in BOTH places, because one id
    // has to mean one thing in each. Three things qualify and they are the
    // whole of `reserved`:
    //
    //   * the fixed mat:: band, 0 .. TREE_BASE. The map borrows BGRASS_0
    //     for its lawns and ROCK for the bulb's flex, and every ramp
    //     groundShade() spreads lives down there.
    //   * every entry the HELD KIT wears. You carry the axe, the rifle and
    //     the pistol through the door -- see the note beside heldMtl_,
    //     which is recorded at load time for exactly this.
    //   * every entry the WOOD'S FLOWER MODELS wear, because dressLevel
    //     stamps those voxels into the map: wood art standing in a level.
    //
    // EVERYTHING ELSE THE WOOD OWNS IS FREE HERE -- every tree, rock,
    // animal, butterfly, bird and fish is invisible from inside a map, so
    // the ~130 entries they hold are ~130 entries the arcade may reuse for
    // its own. That is the difference between a table that is full and one
    // that is not, and it is why this runs AFTER the kit: the kit's ids are
    // not known until it has loaded. See World::prepareLevelPalette.
    std::vector<uint8_t> reserved(256, 0);
    for (int i = 0; i <= int(mat::TREE_BASE); ++i) reserved[size_t(i)] = 1;
    int kitIds = 0, flowerIds = 0;
    for (int i = 0; i < 256; ++i)
        if (heldMtl_[size_t(i)]) {
            reserved[size_t(i)] = 1;
            ++kitIds;
        }
    for (size_t fi = size_t(0); fi < flowers_.size(); ++fi)
        for (uint8_t v : flowers_[fi].volume)
            if (v && !reserved[size_t(v)]) {
                reserved[size_t(v)] = 1;
                ++flowerIds;
            }
    palette.beginLevelTable(reserved);

    const int before = palette.used();
    for (int e = 1; e <= 255; ++e)
        if (used[size_t(e)]) {
            // -- THE MAP'S GREENS ARE THE OAK WOOD'S GRASS --------------
            //
            // (user 2026-09-17: "on the grass terrain in nuketown, I want
            // you to make the ground have the same colors as the oak forest
            // grass, multiple random colors".)
            //
            // ONE ID, SIX SHADES, AND THE DEVICE PICKS. mat::BGRASS_0 is
            // the broadleaf ramp the oak floor already wears -- six greens
            // sampled off the oaks' own foliage -- and groundShade() spreads
            // it per voxel out of a hash of the voxel's position. So this
            // single substitution IS the "multiple random colors": nothing
            // has to be scattered, and two neighbouring lawn voxels come out
            // different shades for free. See the ramp note over GRASS_0.
            //
            // AND IT PAYS FOR THE RIFLE. The level's two greens were two
            // entries of a table that had three left in it; borrowing a ramp
            // that already exists hands them back, which is where the gun's
            // eleven exact colours came from. See HeldItem::mergeTolFor.
            //
            // BY SATURATION, NOT BY INDEX, so a re-voxelised map still
            // lands the same way -- the same test the pause-room bulb used
            // to tell its glass from its cap. The lawns are (21,121,39) and
            // the hedges (6,107,0); the tree canopies are CYAN in this model
            // (79,213,231) and correctly fail it, because blue beats green
            // there.
            const std::array<uint8_t, 4> &c = levelPal_[size_t(e) - 1];
            // -- A POOL IS WATER, THE LAKE'S OWN ------------------------
            //
            // (user 2026-09-26: "design a waterpark ... very colorful".)
            // tools/gen_waterpark.py paints every pool with ONE sentinel
            // colour, WATER_RGB there, and it becomes mat::WATER here -- so
            // the tracer's water branch (keyed on the material id, whatever
            // mesh it is in) gives it the lake's refraction and swell. The
            // tool leaves a 0.6 m gap under each sheet so the pool floor
            // has a face to be seen through it.
            if (c[0] == 2 && c[1] == 104 && c[2] == 200) {
                idOfEntry[size_t(e)] = mat::WATER;
                continue;
            }
            // -- A SCREEN, ANIMATED ----------------------------------------
            // (earth.bat's Times Square, 2026-11-10: "can you animate the bill boards".) tools/city_gen.py paints every
            // billboard's face (1, 1, 254) -- no toned colour reaches 254 -- and it becomes ONE material of its own,
            // dark glass to look at, which the app hands the tracer as an animated emitter (levelScreenMtl_; the shader's
            // screenGlow draws each panel from where it is and the clock)
            if (c[0] == 1 && c[1] == 1 && c[2] == 254) {
                const uint8_t sid = palette.forLevelColor(c);
                if (sid != mat::AIR) palette.setLevelLook(sid, Vec3(0.012f, 0.012f, 0.016f), 0.18f, 0.045f);
                idOfEntry[size_t(e)] = sid;
                levelScreenMtl_ = sid;
                continue;
            }
            // (THE ARCADE'S OWN LAWNS ONLY, 2026-11-10: in any other level -- fps.bat's maps -- the grass ramp drew
            //  WHITE, and a lime car (lambo.vox) would have gone with it; their greens keep their own colour)
            static const bool grassRule = [] {
                const std::string lp(kLevelVox());
                return lp.size() >= 10 && lp.compare(lp.size() - 10, 10, "arcade.vox") == 0;
            }();
            if (grassRule && int(c[1]) > int(c[0]) + 24 && int(c[1]) > int(c[2]) + 24) {
                idOfEntry[size_t(e)] = mat::BGRASS_0;
                ++greens;
                continue;
            }
            // OUT OF THE ARCADE'S TABLE, NOT THE WOOD'S -- see the
            // reservation above. forLevelColor falls back to the wood's
            // allocator on its own if no level table was begun, so the
            // single-table behaviour is still one early-return away.
            idOfEntry[size_t(e)] = palette.forLevelColor(c);
            ++asked;
        }

    // ON EVERY THREAD: the level is ~470 M voxels, and this one pass over
    // it cost over a second of the boot on one (user 2026-09-27: "speed up
    // ... the initial loading screen").
    // (SPARSE, 2026-11-10: brick by brick, only the bricks that hold anything -- sparsegrid.h)
    levelVol_.init(levelAsset_.sx, levelAsset_.sy, levelAsset_.sz);
    int lost = 0;
    levelSrc_.forEachBrick([&](int bx, int by, int bz, const uint8_t *d) {
        for (int c = 0; c < SparseGrid::kB3; ++c) {
            const uint8_t e = d[c];
            if (!e) continue;
            const uint8_t id = idOfEntry[size_t(e)];
            if (id == mat::AIR) {
                ++lost;
                continue;
            }
            levelVol_.set(bx * SparseGrid::kB + (c & 15), by * SparseGrid::kB + (c >> 8), bz * SparseGrid::kB + ((c >> 4) & 15), id);
        }
    });
    loadMark("    level: remapped");
    seatLevelOnItsFoundation();
    loadMark("    level: seated");
    markLevelGrounded();
    loadMark("    level: grounded");
    {   // (THE COLUMN TOPS, off the sparse grid: every brick that holds anything, its voxels' tops -- 2026-11-10)
        const int SX = levelAsset_.sx, SZ = levelAsset_.sz;
        levelColTop_.assign(size_t(SX) * size_t(SZ), 0);
        levelVol_.forEachBrick([&](int bx, int by, int bz, const uint8_t *d) {
            for (int c = 0; c < SparseGrid::kB3; ++c) {
                if (!d[c]) continue;
                const int x = bx * SparseGrid::kB + (c & 15), z = bz * SparseGrid::kB + ((c >> 4) & 15);
                const int y = by * SparseGrid::kB + (c >> 8);
                if (x >= SX || z >= SZ) continue;
                int16_t &t = levelColTop_[size_t(x) + size_t(z) * size_t(SX)];
                if (y + 1 > t) t = int16_t(y + 1);
            }
        });
    }
    loadMark("    level: column tops");
    // -- ...AND A COPY OF IT, WHICH IS THE ONLY WAY BACK ----------------
    //
    // (user 2026-09-21: "when pressing g on the nuketown/fps mode. have it
    //  reset the map/level".)
    //
    // AFTER seatLevelOnItsFoundation, NOT BEFORE -- that seats the map on
    // its slab and WRITES levelVol_, so a copy taken any earlier is of a
    // map hanging above its own foundation.
    //
    // WHY A COPY AND NOT A RE-READ. The obvious reset is "load the .vox
    // again", and it cannot be done cheaply: levelAsset_.a is freed a few
    // lines below and the mapping from the file's own entries to global
    // ids goes with it, so re-reading means re-running buildLevelPalette
    // -- which re-mints the level's half of the table underneath a held
    // kit that is already wearing ids out of it. 27 MB is the cheaper half
    // of that trade by a long way, and it buys a reset that cannot drift
    // from what booted.
    //
    // EVERYTHING ELSE IS DERIVED AND IS NOT COPIED: levelGrounded_ comes
    // back from markLevelGrounded, levelDisplay_ and the lamps come back
    // from dressLevel, and the triangles come back from the mesher. The
    // column tops are the one exception -- the loader builds those out of
    // levelAsset_.a, and that is the thing being freed.
    levelPristine_ = levelVol_;
    levelColTopPristine_ = levelColTop_;
    loadMark("    level: pristine copy");
    loadLevelBulb();
    loadMark("    level: bulb");
    // ...AND THE PALETTE-INDEX COPY IS DONE WITH. levelVol_ now holds the
    // same grid as GLOBAL material ids, which is what the mesher, the
    // collider and the renderer all want; keeping the file's own entries
    // as well is 27 MB spent saying the same 27 million voxels twice. What
    // survives of levelAsset_ is its DIMENSIONS -- see the member.
    levelAsset_.a.clear();
    levelAsset_.a.shrink_to_fit();
    levelSrc_.clear();   // (the file's own entries, sparse -- done with)
    levelPaletteReady_ = true;
    // -- AND THE DEVICE HAS TO BE TOLD, WHICH IT USED NOT TO NEED --------
    //
    // While the level's colours were minted inside World::build this was
    // free: a dozen later loaders each call uploadMaterials, and the last
    // of them carried the level's entries along with their own. This
    // function runs AFTER all of that -- it has to, so that the held kit's
    // ids are known -- which makes it the last thing in the program to
    // mint, and nothing was ever going to push it.
    //
    // WHAT IT LOOKED LIKE, because the symptom does not point here: every
    // surface in the map rendered the same cool grey, measured at sRGB
    // (170,177,184). That is MaterialLook's DEFAULT albedo of 0.4 with the
    // sky on it -- the entries existed, the geometry pointed at them, and
    // the device's copy of the table had simply never been told what they
    // were. Nothing in the log was wrong, which is what cost the time.
    uploadMaterials();
    // MINTED, NOT ASKED, and the difference is the point: the level
    // registers with exact=false, so a colour within kQuantStep of one it
    // already owns costs NOTHING. "asked" made the level look like it was
    // spending fifteen entries out of the scarcest thing in this engine,
    // and it is not.
    //
    // AND THE WOOD'S OWN COUNT IS PRINTED BESIDE IT, unchanged, so the one
    // number that matters is visible in one line: what the arcade spends
    // no longer comes out of what the sandbox has.
    std::printf("  level    %d colours asked, %d minted into the ARCADE's own table "
                "(%d free), %d greens on the grass ramp\n",
                asked, palette.levelMinted(), palette.levelFree(), greens);
    std::printf("  level    reserved %d held-kit and %d flower entries, plus the fixed "
                "band; the wood is untouched at %d of %d\n",
                kitIds, flowerIds, palette.used(), int(mat::COUNT));
    if (palette.levelOverflowed())
        std::fprintf(stderr,
                     "v2: the ARCADE's palette is full -- %d colour(s) refused. It has "
                     "%d entries of its own; raise what it reserves or fold the map's "
                     "shades in the voxelizer.\n",
                     palette.levelOverflowed(), int(mat::COUNT));
    (void)before;
    if (lost)
        std::fprintf(stderr,
                     "v2: PALETTE FULL -- %d level voxels came back AIR and will not draw\n",
                     lost);
    return true;
}

void World::loadLevelBulb() {
    // A WARM WHITE, and its exact value is the room's. The tracer returns
    // bulbRadiance off any voxel wearing this, so what is registered here
    // mostly decides what the glass looks like when the lamp is OFF.
    // OUT OF THE LEVEL'S OWN TABLE, which is where it belongs -- there is
    // no lamp in the wood and this entry would be dead weight in the wood's
    // 255. loadLevelBulb is called from buildLevelPalette, after
    // beginLevelTable, so forLevelColor is live by the time this runs.
    levelGlassMtl_ = palette.forLevelColor({255, 246, 214, 255});
    // -- THE CAP AND THE FLEX COST NOTHING, AND THAT IS THE POINT --------
    //
    // mat::ROCK rather than a colour of their own. The table was FULL when
    // this went in -- three colours refused -- and a screw cap and a metre
    // of flex are the cheapest thing in the room to stop minting for: the
    // cap is a dozen voxels behind the glass and the flex is one voxel
    // wide. The stone ramp is six dark greys the device already spreads by
    // hash (see groundShade), which is a better cord than one flat grey
    // would have been anyway.
    //
    // NOT THE GLASS, obviously -- that has to be its own id because it IS
    // the emitter test.
    levelCordMtl_ = mat::ROCK;
    VoxModel mo;
    std::string err;
    if (!voxLoad(kLevelBulbVox(), &mo, &err)) {
        std::fprintf(stderr, "v2: level bulb %s: %s -- using a plain sphere\n", kLevelBulbVox(),
                     err.c_str());
        return;
    }
    const VoxAsset raw = toWorldWhole(mo);
    levelBulbAsset_.sx = raw.sx;
    levelBulbAsset_.sy = raw.sy;
    levelBulbAsset_.sz = raw.sz;
    levelBulbAsset_.a.assign(raw.a.size(), mat::AIR);
    for (int y = 0; y < raw.sy; ++y)
        for (int z = 0; z < raw.sz; ++z)
            for (int x = 0; x < raw.sx; ++x) {
                const uint8_t e = raw.at(x, y, z);
                if (!e) continue;
                const std::array<uint8_t, 4> &c = mo.pal[size_t(e) - 1];
                const int mx = maxi(c[0], maxi(c[1], c[2]));
                const int mn = mini(c[0], mini(c[1], c[2]));
                levelBulbAsset_.a[size_t(x) + size_t(z) * size_t(raw.sx) +
                                  size_t(y) * size_t(raw.sx) * size_t(raw.sz)] =
                    (mx - mn > 24) ? levelGlassMtl_ : levelCordMtl_;
            }
}

void World::dressLevel(SparseAsset *a) {
    const int SX = a->sx, SY = a->sy, SZ = a->sz;
    if (SX <= 0 || SY <= 0 || SZ <= 0 || levelColTop_.empty()) return;
    // (the sparse grid's get and set -- 2026-11-10; a dense grid's element was written through a reference here)
    auto at = [&](int x, int y, int z) -> uint8_t { return a->a.get(x, y, z); };
    auto put = [&](int x, int y, int z, uint8_t v) { a->a.set(x, y, z, v); };
    auto solidAt = [&](int x, int y, int z) {
        return at(x, y, z) != mat::AIR;
    };

    // -- 1. GRASS, AND FLOWERS STANDING IN IT ---------------------------
    //
    // The oak wood's density, and for the oak wood's reason: a lawn is
    // sward from edge to edge, not a pine floor with glades in it. What is
    // NOT borrowed is the wood's patch field -- there is no noise here at
    // all, because a mown yard has no thickets and inventing some would be
    // the one thing that stops it reading as a lawn.
    //
    // HEIGHT IS THE VARIATION INSTEAD. Two to six voxels, 20 to 60 cm,
    // hashed per column. See v2-tall-grass: height never density.
    //
    // The blades take mat::BGRASS_0 like the ground under them, so
    // groundShade() hands every one of them its own shade out of the six --
    // which is also why no strand code is set here. A blade in the wood is
    // shaded by its ROW off the strand field the chunk mesher packs;
    // meshAsset packs none, so these fall through to the position hash and
    // come out as a mix rather than as a gradient. On a 3-voxel blade that
    // is the same picture.
    int blades = 0, flowers = 0;
    const int fl0 = 0;   // (no flower models since the terrain went: flN is 0)
    const int flN = int(flowers_.size()) - fl0;
    for (int z = 0; z < SZ; ++z)
        for (int x = 0; x < SX; ++x) {
            const int top = int(levelColTop_[size_t(x) + size_t(z) * size_t(SX)]) - 1;
            if (top < 0 || top >= SY - 4) continue;
            if (!isBGrass(at(x, top, z))) continue;
            const uint32_t h = hashU32(uint32_t(x) * 2654435761u, uint32_t(z) * 40503u);
            // A FLOWER FIRST, and it takes the column out of the running
            // for a blade: v1's own note is that a flower grows OUT of the
            // grass, but two things cannot stand in one voxel column and a
            // stem is greener than a blade is anyway.
            // -- AND THE SPECIES COMES FROM A PATCH, NOT FROM THE COLUMN --
            //
            // (user 2026-09-17: "make sure the flowers group together like
            // in the sandbox world. and not random.")
            //
            // THE PLACEMENT STAYS UNIFORM AND THAT IS THE POINT. This is
            // v1's flowerAt and the wood's own scatter, and the obvious
            // reading of "grouped" is the one both of them rejected: there
            // is no colony field gating PRESENCE. Every lawn column may
            // carry a flower at one flat rate, and what reads as a group is
            // A DRIFT OF ONE COLOUR INTO ANOTHER -- the species is constant
            // over a patch, so a dozen scattered plants of one kind read as
            // a bed without any of them being clumped. v1's own words:
            // "nothing draws the boundary, ~11 scattered plants do". The
            // wood tried the other structure three times and never got
            // there; see the note over Chunks::flowerDensity.
            //
            // kFlowerPatchVox is v1's FLWPATCH. It is a LENGTH, so it does
            // NOT scale with the map -- a 9.6 m bed is a 9.6 m bed whether
            // the houses round it are authored small or tripled.
            //
            // HALVED TWICE (user, both on 2026-09-17). 6/1024 was one
            // flower per ~170 lawn columns, 3/1024 one per ~340, and
            // 3/2048 is one per ~680. The mask is widened rather than the
            // numerator cut, because 3 -> 1.5 is not a thing a mask can say.
            if (flN > 0 && (h & 2047u) < 3u) {
                const uint32_t cell = hashU32(uint32_t(x / kFlowerPatchVox) * 0x9E3779B9u,
                                              uint32_t(z / kFlowerPatchVox) * 0x85EBCA6Bu);
                const ModelTemplate &f = flowers_[size_t(fl0 + int(cell % uint32_t(flN)))];
                if (f.sx > 0 && f.sy > 0 && f.sz > 0 && !f.volume.empty()) {
                    const int ox = x - f.sx / 2, oz = z - f.sz / 2;
                    for (int fy = 0; fy < f.sy; ++fy)
                        for (int fz = 0; fz < f.sz; ++fz)
                            for (int fx = 0; fx < f.sx; ++fx) {
                                const uint8_t v =
                                    f.volume[size_t(fx) + size_t(fz) * size_t(f.sx) +
                                             size_t(fy) * size_t(f.sx) * size_t(f.sz)];
                                if (!v) continue;
                                const int wx2 = ox + fx, wy = top + 1 + fy, wz = oz + fz;
                                if (wx2 < 0 || wz < 0 || wx2 >= SX || wz >= SZ || wy >= SY)
                                    continue;
                                if (solidAt(wx2, wy, wz)) continue;
                                put(wx2, wy, wz, v);
                            }
                    ++flowers;
                    continue;
                }
            }
            // HALVED (user 2026-09-17: "reduce the grass frequency in
            // half"). 107/256 was the oak wood's 0.42; 53/256 is 0.21.
            if ((h >> 12 & 255u) >= 53u) continue;
            // ...AND TWO TO SIX VOXELS TALL, 20 to 60 cm. It shipped at
            // 1..3, went to 1..8 on the first ask and settled here on the
            // second: the single-voxel blades read as litter rather than
            // grass and the eight-voxel ones hid the map. Height is the
            // only thing that varies -- see the note above on why a mown
            // yard gets no patch field.
            const int hgt = 2 + int((h >> 20) % 5u);
            for (int k = 1; k <= hgt; ++k) {
                if (top + k >= SY || solidAt(x, top + k, z)) break;
                put(x, top + k, z, mat::BGRASS_0);
            }
            ++blades;
        }

    // -- 2. THE LAMPS, AND EVERY ONE OF THEM IS PLACED BY HAND ----------
    //
    // (user 2026-09-17: "I want you to also remove every lightbulb from the
    // world, I will place them manually".)
    //
    // THERE WAS A SURVEY HERE AND IT IS GONE. It walked every column for
    // air gaps with standing room, flooded them into rooms by adjacency and
    // a shared ceiling, and hung a lattice of lamps in each -- and it was
    // deleted rather than tuned, because no amount of tuning answers the
    // real objection. "Too many lightbulbs on the field" is not a threshold
    // being wrong; it is a machine guessing at something the person can
    // simply say. A carport, an awning, the underside of a balcony and the
    // gap beside a parked bus are all a ceiling over a floor, and none of
    // them wants a pendant.
    //
    // WHAT REPLACES IT IS A LIST, filled two ways and drawn one way:
    //
    //   * kLevelBulbSeed below -- the baked positions, pasted in from the
    //     game. Empty until somebody places some.
    //   * placeLevelBulb / removeLevelBulbNear -- right click and left
    //     click, with the lamp in hand. See the level's kit block.
    //
    // The loop under this comment draws whatever is in the list, whichever
    // way it got there.
    //
    // THE SEED IS TAKEN ONCE. After that the list is the player's -- every
    // later dress runs because they placed or removed one, and re-seeding
    // would put the baked set back and throw the edit away.
    if (levelGlassMtl_ != mat::AIR && !levelBulbsSeeded_) {
        levelBulbsSeeded_ = true;
        const int ground = levelGroundRow();
        int placed = 0, orphan = 0;
        for (const BulbSeed &b : levelBulbSeed()) {
            // NAMED AT ITS OWN MAP -- see levelBulbSeed for what absolute
            // coordinates did the moment a second map moved the first one.
            const LevelMap *m = findLevelMap(b.map);
            if (!m) {
                ++orphan;
                continue;
            }
            levelBulbs_.push_back(Vec3(kLevelAtX + float(m->x0) * VOXEL_M + b.x,
                                       kLevelAtY + float(ground) * VOXEL_M + b.y,
                                       kLevelAtZ + float(m->z0) * VOXEL_M + b.z));
            ++placed;
        }
        if (orphan)
            std::printf("  level    %d baked bulb(s) name a map this arcade does not "
                        "have -- skipped\n", orphan);
        (void)placed;
        // ...AND THE LEVEL'S OWN LIST, BESIDE IT (fps.bat's fps2, 2026-11-09: "build a new cod inspired map ... high
        // quality" -- its rooms were black inside): <level>.bulbs, written by the map's generator (tools/fps_map2.py) --
        // a line a lamp, "map x y z" in the seed's own terms (metres from that map's corner, y above its ground).
        // Taken once, with the seed, and drawn by the same loop below.
        std::string bpath(kLevelVox());
        const size_t bdot = bpath.find_last_of('.');
        if (bdot != std::string::npos) bpath.resize(bdot);
        bpath += ".bulbs";
        if (FILE *bf = std::fopen(bpath.c_str(), "r")) {
            char line[256], name[64];
            int fromFile = 0;
            while (std::fgets(line, sizeof line, bf)) {
                float bx = 0.0f, by = 0.0f, bz = 0.0f;
                if (line[0] == '#' || std::sscanf(line, "%63s %f %f %f", name, &bx, &by, &bz) != 4) continue;
                const LevelMap *m = findLevelMap(name);
                if (!m || int(levelBulbs_.size()) >= kLevelBulbMax) continue;
                levelBulbs_.push_back(Vec3(kLevelAtX + float(m->x0) * VOXEL_M + bx,
                                           kLevelAtY + float(ground) * VOXEL_M + by,
                                           kLevelAtZ + float(m->z0) * VOXEL_M + bz));
                ++fromFile;
            }
            std::fclose(bf);
            std::printf("  level    %d lamp(s) from %s\n", fromFile, bpath.c_str());
        }
    }
    for (const Vec3 &bulb : levelBulbs_) stampBulbWorld(a, bulb);
    std::printf("  level    dressed: %d grass blades, %d flowers, %zu bulbs\n", blades,
                flowers, levelBulbs_.size());
    std::fflush(stdout);
}

void World::stampBulb(SparseAsset *a, int bx, int by, int bz, int roof) {
    const int SX = a->sx, SY = a->sy, SZ = a->sz;
    auto put = [&](int x, int y, int z, uint8_t m) {
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return;
        if (a->a.get(x, y, z) != mat::AIR) return;
        a->a.set(x, y, z, m);
    };
    int hiY = by;
    if (levelBulbAsset_.sx > 0) {
        const VoxAsset &b = levelBulbAsset_;
        const int x0 = bx - b.sx / 2, z0 = bz - b.sz / 2, y0 = by - b.sy / 2;
        hiY = y0 + b.sy - 1;
        for (int y = 0; y < b.sy; ++y)
            for (int z = 0; z < b.sz; ++z)
                for (int x = 0; x < b.sx; ++x) {
                    const uint8_t m = b.at(x, b.sy - 1 - y, z);
                    if (!m) continue;
                    put(x0 + x, y0 + y, z0 + z, m);
                }
    } else {
        // No art: a plain sphere, exactly as the room fell back to.
        for (int dy = -2; dy <= 2; ++dy)
            for (int dz = -2; dz <= 2; ++dz)
                for (int dx = -2; dx <= 2; ++dx) {
                    if (dx * dx + dy * dy + dz * dz > 6) continue;
                    put(bx + dx, by + dy, bz + dz, levelGlassMtl_);
                }
        hiY = by + 2;
    }
    // ...AND WHATEVER IS LEFT BETWEEN IT AND THE SLAB, which is now at
    // most a voxel or two of fitting rather than a flex -- see noteBulb.
    // Still drawn, because a bulb whose top lands one short of the ceiling
    // reads as floating.
    for (int y = hiY + 1; y <= roof; ++y) put(bx, y, bz, levelCordMtl_);
}

void World::buildLevelBlas() {
    if (!levelBlocks_.empty() || !levelLoaded_) return;
    // levelVol_ already holds GLOBAL material ids, so the mesher's table is
    // the identity -- the translation happened once, at load.
    levelDisplay_.sx = levelAsset_.sx;
    levelDisplay_.sy = levelAsset_.sy;
    levelDisplay_.sz = levelAsset_.sz;
    // A COPY, AND dressLevel IS WHY -- the grass, the flowers and the bulbs
    // go into this and never into levelVol_, which is what the body walks
    // into. See the long note over dressLevel.
    levelDisplay_.a = levelVol_;
    dressLevel(&levelDisplay_);

    levelBX_ = (levelAsset_.sx + kLevelBlockVox - 1) / kLevelBlockVox;
    levelBZ_ = (levelAsset_.sz + kLevelBlockVox - 1) / kLevelBlockVox;
    levelBlocks_.assign(size_t(levelBX_) * size_t(levelBZ_), Blas{});
    levelBlockTri_.assign(levelBlocks_.size(), TriPool::kInvalid);
    levelBlockTris_.assign(levelBlocks_.size(), 0);
    levelBlockGen_.assign(levelBlocks_.size(), 0u);

    const auto tMesh = std::chrono::steady_clock::now();
    size_t total = 0;
    for (int bi = 0; bi < int(levelBlocks_.size()); ++bi) total += meshLevelBlock(bi);
    const double meshMs =
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - tMesh)
            .count();
    levelTris_ = total;
    if (total == 0) {
        std::fprintf(stderr, "v2: the level meshed to nothing\n");
        return;
    }
    std::printf("v2: level built, %zu triangles in %d x %d blocks (meshed in %.0f ms)\n", total,
                levelBX_, levelBZ_, meshMs);
    std::fflush(stdout);
}

// -- A LEVEL'S TREE CUT THROUGH COMES DOWN WHOLE, AND GOES OVER (user 2026-11-14: "make sure the trees tilt over when they
//    get seperated just like in run.bat.. fps.bat should carry over mechanics") ----------------------------------------
// The sweep below floods a piece until it grounds or runs out of budget -- 8,000 voxels or 4.8 m, and "ran out" counts as
// held up. A 15 m pine is tens of thousands of voxels: shot through at the trunk it was never let go, and stood on in the
// air. So the map names its trees (<level>.trees, tools/fps_map7.py: map x z base height radius, voxels) and a carve near
// one floods THAT TREE alone -- inside its crown's cylinder, from its top -- and if the flood cannot reach its own foot,
// what it holds is cut free: out of the grid, and handed to spawnSeveredBody as run.bat's trees are (felled, over about
// its foot AWAY from the cut, then into pieces on the trees' clock).
bool World::levelTreeFoot(const Vec3 &from, Vec3 *foot) {   // (not `near`: a windows.h macro)
    loadLevelTrees();
    float best = 1e30f;
    for (const LevelTree &t : levelTrees_) {
        if (t.down) continue;
        const Vec3 p{kLevelAtX + (float(t.x) + 0.5f) * VOXEL_M, kLevelAtY + float(t.base) * VOXEL_M, kLevelAtZ + (float(t.z) + 0.5f) * VOXEL_M};
        const float d = (p.x - from.x) * (p.x - from.x) + (p.z - from.z) * (p.z - from.z);
        if (d < best) best = d, *foot = p;
    }
    return best < 1e29f;
}

void World::loadLevelTrees() {
    if (!levelTreesTried_) {
        levelTreesTried_ = true;
        std::string p(kLevelVox());
        const size_t dot = p.find_last_of('.');
        if (dot != std::string::npos) p.resize(dot);
        p += ".trees";
        if (FILE *f = std::fopen(p.c_str(), "r")) {
            char line[256], name[64];
            int x = 0, z = 0, base = 0, h = 0, r = 0;
            while (std::fgets(line, sizeof line, f)) {
                if (line[0] == '#' || std::sscanf(line, "%63s %d %d %d %d %d", name, &x, &z, &base, &h, &r) != 6) continue;
                const LevelMap *m = findLevelMap(name);
                if (!m) continue;
                LevelTree t;
                t.x = m->x0 + x, t.z = m->z0 + z, t.base = base, t.top = base + h, t.r = r;
                levelTrees_.push_back(t);
            }
            std::fclose(f);
            std::printf("  level    %zu tree(s) from %s\n", levelTrees_.size(), p.c_str());
            std::fflush(stdout);
        }
    }
}

int World::fellLevelTrees(Physics &ph, const Vec3 &at, double nowMs) {
    if (levelVol_.empty() || levelDisplay_.a.empty()) return 0;
    loadLevelTrees();
    if (levelTrees_.empty()) return 0;
    const int SX = levelAsset_.sx, SY = levelAsset_.sy, SZ = levelAsset_.sz;
    const int hx = int((at.x - kLevelAtX) / VOXEL_M), hy = int((at.y - kLevelAtY) / VOXEL_M), hz = int((at.z - kLevelAtZ) / VOXEL_M);
    auto idx = [&](int x, int y, int z) { return size_t(x) + size_t(z) * size_t(SX) + size_t(y) * size_t(SX) * size_t(SZ); };
    auto solid = [&](int x, int y, int z) {
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return false;
        const size_t k = idx(x, y, z);
        return levelVol_[k] != mat::AIR || levelDisplay_.a[k] != mat::AIR;
    };
    int felled = 0;
    for (LevelTree &t : levelTrees_) {
        if (t.down) continue;
        const int dx = hx - t.x, dz = hz - t.z;
        // (the cut at its trunk: within 1.2 m of its axis, between its foot and its top)
        if (dx * dx + dz * dz > 12 * 12 || hy < t.base - 2 || hy > t.top + 2) continue;
        const int R = t.r + 3;
        const int x0 = maxi(0, t.x - R), x1 = mini(SX - 1, t.x + R), z0 = maxi(0, t.z - R), z1 = mini(SZ - 1, t.z + R);
        const int y0 = maxi(0, t.base), y1 = mini(SY - 1, t.top + 3);
        const int bx = x1 - x0 + 1, by = y1 - y0 + 1, bz = z1 - z0 + 1;
        std::vector<uint8_t> seen(size_t(bx) * size_t(by) * size_t(bz), 0);
        auto L = [&](int x, int y, int z) { return size_t(x - x0) + size_t(z - z0) * size_t(bx) + size_t(y - y0) * size_t(bx) * size_t(bz); };
        auto inCyl = [&](int x, int z) { return (x - t.x) * (x - t.x) + (z - t.z) * (z - t.z) <= R * R; };
        // the seed: the highest solid voxel near its axis, in its upper half (its crown's leader)
        int sx = -1, sy = -1, sz = -1;
        for (int y = y1; y >= t.base + (t.top - t.base) / 2 && sy < 0; --y)
            for (int z = t.z - 2; z <= t.z + 2 && sy < 0; ++z)
                for (int x = t.x - 2; x <= t.x + 2; ++x)
                    if (solid(x, y, z)) { sx = x, sy = y, sz = z; break; }
        if (sy < 0) continue;
        std::vector<int> stack;
        std::vector<size_t> comp;
        stack.push_back(sx), stack.push_back(sy), stack.push_back(sz);
        seen[L(sx, sy, sz)] = 1;
        bool held = false;
        int lo[3] = {sx, sy, sz}, hi[3] = {sx, sy, sz};
        while (!stack.empty()) {
            const int z = stack.back(); stack.pop_back();
            const int y = stack.back(); stack.pop_back();
            const int x = stack.back(); stack.pop_back();
            if (y <= t.base + 2) { held = true; break; }   // its own foot: still standing on it
            comp.push_back(idx(x, y, z));
            if (comp.size() > 600000) { held = true; break; }   // (not a tree: leave it to the sweep)
            lo[0] = mini(lo[0], x), lo[1] = mini(lo[1], y), lo[2] = mini(lo[2], z);
            hi[0] = maxi(hi[0], x), hi[1] = maxi(hi[1], y), hi[2] = maxi(hi[2], z);
            static const int kN[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
            for (const auto &nb : kN) {
                const int nx = x + nb[0], ny = y + nb[1], nz = z + nb[2];
                if (nx < x0 || nx > x1 || ny < y0 || ny > y1 || nz < z0 || nz > z1 || !inCyl(nx, nz)) continue;
                // BELOW THE CUT ONLY DOWN ITS OWN TRUNK: its low boughs rest on the hump it stands on, and a flood let
                // into that soil walked down it to the foot -- "held" by a hillside (the 11-14 /treecut test)
                if (ny < hy - 3 && (nx - t.x) * (nx - t.x) + (nz - t.z) * (nz - t.z) > 9) continue;
                if (seen[L(nx, ny, nz)] || !solid(nx, ny, nz)) continue;
                seen[L(nx, ny, nz)] = 1;
                stack.push_back(nx), stack.push_back(ny), stack.push_back(nz);
            }
        }
        if (held || comp.size() < 8) continue;
        // ---- CUT THROUGH: out of the grid, into one body ----
        const int cx = hi[0] - lo[0] + 1, cy = hi[1] - lo[1] + 1, cz = hi[2] - lo[2] + 1;
        std::vector<uint8_t> vox(size_t(cx) * size_t(cy) * size_t(cz), mat::AIR);
        int b0x = levelBX_, b1x = -1, b0z = levelBZ_, b1z = -1;
        for (size_t k : comp) {
            const int y = int(k / (size_t(SX) * size_t(SZ)));
            const int rem = int(k % (size_t(SX) * size_t(SZ)));
            const int z = rem / SX, x = rem % SX;
            uint8_t m = levelDisplay_.a[k];
            if (m == mat::AIR) m = levelVol_[k];
            vox[size_t(x - lo[0]) + size_t(z - lo[2]) * size_t(cx) + size_t(y - lo[1]) * size_t(cx) * size_t(cz)] = m;
            levelDisplay_.a[k] = mat::AIR;
            levelVol_[k] = mat::AIR;
            if (!levelGrounded_.empty()) levelGrounded_[k] = false;
            b0x = mini(b0x, x / kLevelBlockVox), b1x = maxi(b1x, x / kLevelBlockVox);
            b0z = mini(b0z, z / kLevelBlockVox), b1z = maxi(b1z, z / kLevelBlockVox);
        }
        const Vec3 mid{kLevelAtX + (float(lo[0]) + 0.5f * float(cx)) * VOXEL_M, kLevelAtY + (float(lo[1]) + 0.5f * float(cy)) * VOXEL_M,
                       kLevelAtZ + (float(lo[2]) + 0.5f * float(cz)) * VOXEL_M};
        // OVER AWAY FROM THE CUT: the side the blow came in on is the side nearer the hit than the axis
        Vec3 away{float(t.x - hx), 0.0f, float(t.z - hz)};
        if (away.x * away.x + away.z * away.z < 0.5f) away = Vec3{std::cos(float(nowMs) * 0.001f), 0.0f, std::sin(float(nowMs) * 0.001f)};
        if (debrisFree() < 1) makeRoomForBodies(ph, 1, int(comp.size()));
        const int slot = spawnSeveredBody(ph, std::move(vox), cx, cy, cz, mid, 0u, uint8_t(kDebrisWood), nowMs, away);
        for (int bz2 = maxi(0, b0z); bz2 <= mini(levelBZ_ - 1, b1z); ++bz2)
            for (int bx2 = maxi(0, b0x); bx2 <= mini(levelBX_ - 1, b1x); ++bx2)
                meshLevelBlock(bz2 * levelBX_ + bx2, /*live=*/true);
        for (int z = lo[2]; z <= hi[2]; ++z)
            for (int x = lo[0]; x <= hi[0]; ++x) {
                int top = 0;
                for (int y = SY - 1; y >= 0; --y)
                    if (levelVol_[idx(x, y, z)] != mat::AIR) { top = y + 1; break; }
                levelColTop_[size_t(x) + size_t(z) * size_t(SX)] = int16_t(top);
            }
        t.down = true;
        ++felled;
        std::printf("v2: level tree at (%d, %d) cut through -- %zu voxels, %.1f m, over away from the cut (body slot %d)\n",
                    t.x, t.z, comp.size(), double(cy) * VOXEL_M, slot);
        std::fflush(stdout);
    }
    if (felled) rebuildTlas();
    return felled;
}

int World::dropLevelHangers(Physics &ph, const Vec3 &at, int radiusVox, double nowMs) {
    if (levelVol_.empty() || levelDisplay_.a.empty()) return 0;
    // (a listed tree cut through goes over whole first -- see fellLevelTrees -- and is out of the grid before the sweep)
    const int trees = fellLevelTrees(ph, at, nowMs);
    const int SX = levelAsset_.sx, SY = levelAsset_.sy, SZ = levelAsset_.sz;
    const int cx = int((at.x - kLevelAtX) / VOXEL_M);
    const int cy = int((at.y - kLevelAtY) / VOXEL_M);
    const int cz = int((at.z - kLevelAtZ) / VOXEL_M);
    const int r = maxi(1, radiusVox) + 2;
    auto idx = [&](int x, int y, int z) {
        return size_t(x) + size_t(z) * size_t(SX) + size_t(y) * size_t(SX) * size_t(SZ);
    };
    auto solid = [&](int x, int y, int z) {
        if (x < 0 || y < 0 || z < 0 || x >= SX || y >= SY || z >= SZ) return false;
        return levelVol_[idx(x, y, z)] != mat::AIR ||
               levelDisplay_.a[idx(x, y, z)] != mat::AIR;
    };

    // -- THE VISITED SET IS PER FLOOD, AND SHARING IT WAS THE RIP -------
    //
    // (user 2026-09-17, THREE times: "the bullet impact chunks are still
    //  causing a vertical rip".)
    //
    // IT USED TO BE ONE SET ACROSS EVERY FLOOD THIS SWEEP RUNS, on the
    // reasonable-sounding grounds that "a component reached from two
    // different seeds is walked once". That is true only for floods that
    // RUN TO COMPLETION, and most of these do not: a seed in a wall hits
    // kLevelHangSpan within a metre and breaks out CAPPED, having already
    // marked several hundred voxels as visited on the way.
    //
    // The next seed is the next solid voxel the scan reaches that is not
    // in that set -- which is to say, a voxel right beside the poisoned
    // blob. Its flood cannot enter the blob, so it runs along whatever
    // corridor is left around it; it cannot reach y == 0 through the
    // blockage; and being thin it never trips the span cap either. So it
    // is declared floating and dropped.
    //
    // A CORRIDOR AROUND A BLOB IN A WALL IS A LONG THIN SLIVER. That is
    // the vertical rip, exactly: not a piece the shot freed, a piece the
    // PREVIOUS FLOOD'S BOOKKEEPING invented. Neither kLevelHangSpan nor
    // kEmbeddedFrac could ever have fixed it, which is why tightening both
    // did not -- they are tests on a component, and the component being
    // handed to them was not real.
    //
    // So `seen` is cleared per seed, and what carries between floods is a
    // separate record of what has been DECIDED.
    std::unordered_set<size_t> seen;
    // -- ...AND WHAT IS ALREADY KNOWN TO BE HELD UP --------------------
    //
    // Every voxel of a component this sweep has already resolved as
    // attached, whether it was proved (it reached y == 0) or assumed (it
    // hit the cap). Two jobs, and it is important they are both done by
    // one set:
    //
    //   * a seed inside it is skipped, which is the cost saving the shared
    //     `seen` was reaching for and is all it was ever entitled to;
    //   * a flood that REACHES it is grounded on the spot, which is the
    //     part that was missing. The mass is attached, so anything joined
    //     to it is attached, and there is no need to walk it again to say
    //     so.
    //
    // Assumed-attached propagating as if it were proved is deliberate and
    // is the same bargain the cap already makes: leaving a big piece
    // standing is the status quo, cutting a house loose because a flood ran
    // out of budget is a building falling out of the world.
    std::unordered_set<size_t> attached;
    std::vector<size_t> stack, comp;   // (64-bit cells -- a 200 m city is 9 G, 2026-11-10)
    int pieces = 0;

    for (int sy = maxi(0, cy - r); sy <= mini(SY - 1, cy + r) && pieces < kLevelHangMax; ++sy)
    for (int sz = maxi(0, cz - r); sz <= mini(SZ - 1, cz + r) && pieces < kLevelHangMax; ++sz)
    for (int sx = maxi(0, cx - r); sx <= mini(SX - 1, cx + r) && pieces < kLevelHangMax; ++sx) {
        if (!solid(sx, sy, sz)) continue;
        const size_t s0 = idx(sx, sy, sz);
        if (attached.count(s0)) continue;   // already decided -- see above

        // ---- one component, flooded until it grounds or runs out -------
        comp.clear();
        stack.clear();
        seen.clear();
        stack.push_back(s0);
        seen.insert(s0);
        bool grounded = false, capped = false;
        int lo[3] = {sx, sy, sz}, hi[3] = {sx, sy, sz};
        while (!stack.empty()) {
            const size_t k = stack.back();
            stack.pop_back();
            const int y = int(size_t(k) / (size_t(SX) * size_t(SZ)));
            const int rem = int(size_t(k) % (size_t(SX) * size_t(SZ)));
            const int z = rem / SX, x = rem % SX;
            comp.push_back(k);
            // (ITS FOUNDATION: its column's lowest solid at load -- row 0 on a slab, the shell's underside in Diablo)
            const int16_t cb = levelColBot_.empty() ? int16_t(0) : levelColBot_[size_t(x) + size_t(z) * size_t(SX)];
            if (y <= maxi(0, int(cb))) { grounded = true; break; }
            if (x < lo[0]) lo[0] = x;
            if (x > hi[0]) hi[0] = x;
            if (y < lo[1]) lo[1] = y;
            if (y > hi[1]) hi[1] = y;
            if (z < lo[2]) lo[2] = z;
            if (z > hi[2]) hi[2] = z;
            // THE BUDGET, NOT THE VERDICT -- see kLevelIslandSpan. This
            // used to be kLevelHangSpan, which is 1.2 m, so a 3.4 m light
            // pole could not survive the flood that was meant to judge it.
            if (int(comp.size()) >= kLevelHangCap || hi[0] - lo[0] >= kLevelIslandSpan ||
                hi[1] - lo[1] >= kLevelIslandSpan || hi[2] - lo[2] >= kLevelIslandSpan) {
                capped = true;
                break;
            }
            // SIX-CONNECTED, not twenty-six. A piece joined to the map
            // only through a diagonal is joined by nothing anybody would
            // call a join, and treating that as attached is how a pole
            // ends up hanging by one corner.
            static const int kN[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                         {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
            bool met = false;
            for (const auto &nb : kN) {
                const int nx = x + nb[0], ny = y + nb[1], nz = z + nb[2];
                if (!solid(nx, ny, nz)) continue;
                const size_t nk = idx(nx, ny, nz);
                // TOUCHING SOMETHING ALREADY KNOWN TO BE HELD UP IS BEING
                // HELD UP. See `attached` -- this is the memo that makes
                // a per-flood visited set affordable.
                if (attached.count(nk)) {
                    met = true;
                    break;
                }
                if (seen.count(nk)) continue;
                seen.insert(nk);
                stack.push_back(nk);
            }
            if (met) {
                grounded = true;
                break;
            }
        }
        if (grounded || capped) {
            // DECIDED, so neither this sweep's later seeds nor their floods
            // need to walk it again -- and, crucially, a later flood that
            // touches it is grounded rather than blocked. See `attached`.
            for (size_t k : comp) attached.insert(k);
            continue;
        }
        if (comp.empty()) continue;
        // -- ...AND IT HAS TO BE SOMETHING THIS SHOT BROKE ------------
        //
        // See markLevelGrounded. A component that could not reach the
        // ground BEFORE the carve either is one the map shipped floating;
        // freeing it is not enforcing nothing-floats, it is demolishing
        // the author's geometry because a round went past.
        bool wasHeld = false;
        if (!levelGrounded_.empty())
            for (size_t k : comp)
                if (levelGrounded_[size_t(k)]) {
                    wasHeld = true;
                    break;
                }
        if (!wasHeld) continue;
        // -- ...AND IT HAS TO BE A THING, NOT PART OF A WALL -----------
        //
        // (user 2026-09-17, twice: "its breaking things vertically, it
        //  should only leave the initial shot mark.")
        //
        // MEASURED, with the penetration audit: the piece a shot was
        // freeing is 2 x 2 x 25 -- a two-and-a-half metre rod, 75 voxels,
        // coming to rest with a third of itself inside the map. That is
        // the long vertical scar in the report: a trim strip or a pipe run
        // that sits in a shallow recess, touching the wall down its whole
        // length, cut free at the bottom by a round and dropped.
        //
        // AND IT IS NOT WRONG BY THE RULE, which is what makes it awkward:
        // that rod really was held up from below and really is disconnected
        // now. The light pole this sweep was written for is the SAME
        // event. The difference is not connectivity, it is what the thing
        // IS -- and there is a physical test for that.
        //
        // A FREE-STANDING THING TOUCHES THE WORLD AT ITS FEET. A pole in
        // the open has air on every side and one contact under it; a strip
        // let into a wall touches that wall along its entire length. So
        // count how many of the piece's voxels still have solid map beside
        // them, as a fraction of the piece. Few contacts is an object that
        // was standing there; many is masonry, and masonry stays.
        //
        // This is also the honest reading of "only leave the initial shot
        // mark": a hole in a wall should be a hole in a wall.
        {
            static const int kNb[6][3] = {{1, 0, 0},  {-1, 0, 0}, {0, 1, 0},
                                          {0, -1, 0}, {0, 0, 1},  {0, 0, -1}};
            int touching = 0;
            for (size_t k : comp) {
                const int y = int(size_t(k) / (size_t(SX) * size_t(SZ)));
                const int rem = int(size_t(k) % (size_t(SX) * size_t(SZ)));
                const int z = rem / SX, x = rem % SX;
                bool met = false;
                for (const auto &nb : kNb) {
                    const int ax = x + nb[0], ay = y + nb[1], az = z + nb[2];
                    if (!solid(ax, ay, az)) continue;
                    // Its OWN voxels are not contacts -- seen holds the
                    // whole component by the time this runs.
                    if (seen.count((idx(ax, ay, az)))) continue;
                    met = true;
                    break;
                }
                if (met) ++touching;
            }
            // -- AN ISLAND FALLS, WHATEVER SIZE IT IS -----------------
            //
            // (user 2026-09-18: "the light pole is not being subject to
            //  gravity when cut from the static terrain".)
            //
            // ZERO contacts is not a small number of contacts, it is a
            // different fact: nothing anywhere in the map is beside this
            // piece, so it is not "probably detached", it is hanging in
            // air. That is the NOTHING FLOATS rule with no judgement left
            // in it, and it needs no size test -- a 34-voxel pole and a
            // 5-voxel finial are the same case.
            //
            // MEASURED: all six light poles in the map sever with exactly
            // 0 contacts. See kLevelHangSpan's note for the walls.
            if (touching > 0) {
                // Still resting against the map somewhere, so "is this a
                // severed thing or part of the building" is a real
                // question rather than a settled one -- and the answer
                // stays the conservative one it has been since the
                // vertical scar: only a shot mark comes away.
                const int spanX = hi[0] - lo[0] + 1, spanY = hi[1] - lo[1] + 1,
                          spanZ = hi[2] - lo[2] + 1;
                if (maxi(spanX, maxi(spanY, spanZ)) > kLevelHangSpan) {
                    // DECIDED, and recorded as such. A component refused
                    // here is refused for this whole sweep, so a later
                    // seed inside it does not walk it again and a flood
                    // that REACHES it is grounded by it -- the same
                    // bargain `attached` already makes for a capped one.
                    for (size_t k : comp) attached.insert(k);
                    continue;
                }
                const float held = float(touching) / maxf(1.0f, float(comp.size()));
                if (held > kEmbeddedFrac) {   // it is part of the building
                    for (size_t k : comp) attached.insert(k);
                    continue;
                }
            }
        }

        // ---- it is standing on nothing, so it becomes a body -----------
        //
        // WHAT SHAPE IT IS, AND THEREFORE HOW MANY BODIES IT NEEDS -- and
        // all of it asked BEFORE a single voxel is removed. That ordering
        // is the fix for "the pole just deleted itself" and it is the only
        // ordering that can be right: the two statements below used to be
        // "take the piece out of the grid" and then "ask physics for a
        // slot", and the second one is allowed to say no.
        //
        // -- AND WHAT THE HULL WOULD LIE ABOUT HAS TO BE SPLIT ----------
        //
        // (user 2026-09-17: "things are glitching when they become rigid
        //  bodies.")
        //
        // EVERY BODY IN THIS ENGINE IS A CONVEX HULL. Physics::
        // addChunkBody builds a PxConvexMesh from the piece's voxel
        // corners, which is right for a CHIP -- a bite is a digital sphere
        // and a hull of one is the same sphere. It is wrong for whatever a
        // sever happens to cut loose: an L, a rail with a notch, a bracket.
        // The hull FILLS THE CONCAVITY, and the volume it fills is map
        // that was never removed -- so the body is born penetrating, and a
        // solver answers that with an impulse proportional to the depth.
        //
        // MEASURED by --fire-frame's penetration audit, which is what this
        // was written from: a 75-voxel piece with 25 of its voxels inside
        // the map. A third of it buried, and it is thrown.
        //
        // SO A PIECE THE HULL WOULD LIE ABOUT IS SPLIT. Fill ratio is the
        // test -- voxels over the bounding box that holds them -- and
        // octants are the split, the same 2x2x2 of the piece's own box
        // that shatterFlyer uses on a corpse and takeLevelBulbNear uses on
        // glass. Each octant is a contiguous corner, so each is far nearer
        // convex than the whole, and the sum of them is still the piece.
        //
        // A TIDY PIECE STAYS ONE BODY. Splitting everything would spend
        // eight of sixty-four debris slots on every post in the map for no
        // gain: a solid fragment's hull IS the fragment.
        const int bw = hi[0] - lo[0] + 1, bh2 = hi[1] - lo[1] + 1, bd = hi[2] - lo[2] + 1;
        const float fill =
            float(comp.size()) / maxf(1.0f, float(bw) * float(bh2) * float(bd));
        // -- ...BUT THE FILL RATIO ONLY ESTIMATES WHAT CAN BE ASKED -----
        //
        // (user 2026-09-18, the light pole.)
        //
        // The concern above is precise: the hull fills the piece's
        // concavities, and if map lives in one of them the body is born
        // penetrating. The fill ratio is a PROXY for that, and it is a bad
        // one for anything long -- a 3.4 m pole with a lamp on top scores
        // 0.32 to 0.39 against its own box purely because the lamp makes
        // the box wide, and would be shattered into octants on the way
        // down. A pole that bursts into eight pieces is subject to gravity
        // and still reads as wrong.
        //
        // THE EXACT QUESTION IS CHEAP HERE, so ask it instead: is there any
        // solid map left inside the piece's own bounding box that is not
        // the piece? The box is a superset of the hull, so a clear box
        // means the hull cannot be enclosing anything.
        //
        // ASKED AGAINST `seen` RATHER THAN AGAINST THE HOLE. This used to
        // run after the loop that empties the piece out of the grid, on the
        // grounds that anything still standing there was by definition not
        // part of it -- true, and it welded the shape question to the
        // removal. `seen` holds exactly the component by the time the flood
        // is done (see the contact test above, which already relies on it),
        // so the same answer comes out with nothing yet removed.
        //
        // MEASURED: all six light poles have a completely clear box, so all
        // six fall as poles. Nothing that fails this test changes.
        bool boxClear = true;
        for (int y = lo[1]; y <= hi[1] && boxClear; ++y)
            for (int z = lo[2]; z <= hi[2] && boxClear; ++z)
                for (int x = lo[0]; x <= hi[0]; ++x)
                    if (solid(x, y, z) && !seen.count((idx(x, y, z)))) {
                        boxClear = false;
                        break;
                    }
        const bool whole = (fill >= kHullFillOk || boxClear);
        // -- HOW MANY SLOTS THIS PIECE WILL WANT ------------------------
        //
        // One for a piece that stays whole, or one per non-empty octant --
        // counted here with the same test the spawn loop below uses, off
        // the component's own coordinates rather than off the cube, so the
        // two cannot disagree about how many bodies there are going to be.
        const int hx = (bw + 1) / 2, hy2 = (bh2 + 1) / 2, hz = (bd + 1) / 2;
        int need = 1;
        if (!whole) {
            bool hasOct[8] = {false, false, false, false, false, false, false, false};
            need = 0;
            for (size_t k : comp) {
                const int y = int(size_t(k) / (size_t(SX) * size_t(SZ)));
                const int rem = int(size_t(k) % (size_t(SX) * size_t(SZ)));
                const int z = rem / SX, x = rem % SX;
                const int o = ((x - lo[0] >= hx) ? 1 : 0) | ((y - lo[1] >= hy2) ? 2 : 0) |
                              ((z - lo[2] >= hz) ? 4 : 0);
                if (!hasOct[o]) {
                    hasOct[o] = true;
                    ++need;
                }
            }
            if (need < 1) need = 1;
        }
        // -- ALL OF A PIECE OR NONE OF IT -------------------------------
        //
        // (user 2026-09-18: "on nuketown, the pole just deleted itself,
        //  instead of being subject to physics.")
        //
        // THE POOL IS SIXTY-FOUR BODIES AND A FIREFIGHT FILLS IT. Every
        // round leaves a chip that nobody collects and that lives
        // kLevelChipLifeMs -- a hundred seconds -- so sixty-four rounds,
        // which is thirteen seconds of trigger at kBulletIntervalMs, is a
        // full pool. Cut a light pole in that state and every guard above
        // passed it honestly, the voxels left the grid, spawnDebris was
        // asked for a slot, and there was not one. The pole was carved out
        // of the world and nothing was created. That is the vanishing bug
        // in [[v2-severed-terrain-becomes-a-body]] arriving through the one
        // door the RULE block over kMinBodyVoxels does not cover: the rule
        // makes the carve and the spawn ONE CALL, and a single call can
        // still half fail.
        //
        // IT COULD NOT BE SEEN FROM ANY TEST because every test drains the
        // pool between shots -- runRipTest and runPoleTest both say so in
        // as many words, for the good reason that otherwise they measure
        // kDebrisInstances. A firefight does not drain it.
        //
        // SO THE SLOTS ARE COUNTED FIRST, exactly as the float watch counts
        // them in stageFloatPiece -- "half a piece leaving the world is the
        // vanishing bug this whole rule exists to answer". Litter is
        // retired to make the room (see makeRoomForBodies); if even that
        // cannot find enough, the piece is left standing, which is the same
        // bargain every other refusal in this function makes.
        // THE PIECE ITSELF IS WHAT IT MAY EVICT -- see makeRoomForBodies.
        // A post takes the slot of a chip or a wall fragment and never the
        // slot of something bigger than it.
        if (debrisFree() < need) makeRoomForBodies(ph, need, int(comp.size()));
        if (debrisFree() < need) {
            if (carveLog) {
                // WHY THERE WAS NO ROOM, not just that there was none. The
                // eviction has four ways to pass over a body and they look
                // identical from outside: this says which one it was.
                int live = 0, litter = 0, big = 0, kept = 0, fell = 0, going = 0;
                int minVox = 1 << 30, maxVox = 0;
                for (int i = 0; i < kDebrisInstances; ++i) {
                    const Debris &d = debris_[i];
                    if (!d.live) continue;
                    ++live;
                    minVox = mini(minVox, d.voxels);
                    maxVox = maxi(maxVox, d.voxels);
                    if (d.felled || d.longBody) ++fell;
                    else if (d.absorbing) ++going;
                    else if (d.absorbR != kAbsorbNever || d.lifeMs <= 0.0) ++kept;
                    else if (d.voxels > int(comp.size())) ++big;
                    else ++litter;
                }
                std::fprintf(stderr,
                             "v2: level hanger of %d voxels left standing -- %d wanted, %d "
                             "free; of %d live: %d litter, %d too big, %d collectable, %d "
                             "felled, %d absorbing; voxels %d..%d\n",
                             int(comp.size()), need, debrisFree(), live, litter, big, kept,
                             fell, going, minVox, maxVox);
            }
            for (size_t k : comp) attached.insert(k);
            continue;
        }

        // THE SAME CUBE CONTRACT dig() AND carveLevel USE -- an n-cube
        // indexed x + z*n + y*n*n holding the material of every voxel in
        // it. spawnDebris trims it to the piece's own bounds and puts the
        // body at its centre of mass, so a four-metre pole in a
        // four-metre cube is still a four-metre pole.
        const int n = maxi(hi[0] - lo[0], maxi(hi[1] - lo[1], hi[2] - lo[2])) + 1;
        std::vector<uint8_t> vol(size_t(n) * size_t(n) * size_t(n), mat::AIR);
        int b0x = levelBX_, b1x = -1, b0z = levelBZ_, b1z = -1;
        for (size_t k : comp) {
            const int y = int(size_t(k) / (size_t(SX) * size_t(SZ)));
            const int rem = int(size_t(k) % (size_t(SX) * size_t(SZ)));
            const int z = rem / SX, x = rem % SX;
            // THE DISPLAY GRID IS WHAT THE PIECE IS MADE OF -- the collider
            // grid carries no dressing. Same choice carveLevel makes for
            // its spoil, and the same reason.
            uint8_t m = levelDisplay_.a[size_t(k)];
            if (m == mat::AIR) m = levelVol_[size_t(k)];
            vol[size_t(x - lo[0]) + size_t(z - lo[2]) * size_t(n) +
                size_t(y - lo[1]) * size_t(n) * size_t(n)] = m;
            levelDisplay_.a[size_t(k)] = mat::AIR;
            levelVol_[size_t(k)] = mat::AIR;
            if (!levelGrounded_.empty()) levelGrounded_[size_t(k)] = false;
            const int bx = x / kLevelBlockVox, bz = z / kLevelBlockVox;
            b0x = mini(b0x, bx);
            b1x = maxi(b1x, bx);
            b0z = mini(b0z, bz);
            b1z = maxi(b1z, bz);
        }
        const Vec3 centre{kLevelAtX + (float(lo[0]) + 0.5f * float(n)) * VOXEL_M,
                          kLevelAtY + (float(lo[1]) + 0.5f * float(n)) * VOXEL_M,
                          kLevelAtZ + (float(lo[2]) + 0.5f * float(n)) * VOXEL_M};
        const Vec3 still{0.0f, 0.0f, 0.0f};
        int slot = -1;
        if (whole) {
            slot = spawnDebris(ph, vol, n, centre, still, still, nowMs, 0.0f, nullptr,
                               uint8_t(kDebrisStone), kArrowAbsorbM);
            markLeftLying(slot, kLevelChipLifeMs);   // see carveLevelToBody
        } else {
            // hx / hy2 / hz are the ones the slot count above was taken
            // with -- one definition, so the number of bodies reserved and
            // the number spawned cannot drift apart.
            for (int oct = 0; oct < 8; ++oct) {
                std::vector<uint8_t> part(vol.size(), mat::AIR);
                int pn = 0;
                for (int y = 0; y < n; ++y)
                    for (int z = 0; z < n; ++z)
                        for (int x = 0; x < n; ++x) {
                            const size_t kk = size_t(x) + size_t(z) * size_t(n) +
                                              size_t(y) * size_t(n) * size_t(n);
                            if (vol[kk] == mat::AIR) continue;
                            const int o = ((x >= hx) ? 1 : 0) | ((y >= hy2) ? 2 : 0) |
                                          ((z >= hz) ? 4 : 0);
                            if (o != oct) continue;
                            part[kk] = vol[kk];
                            ++pn;
                        }
                if (!pn) continue;
                const int sl = spawnDebris(ph, part, n, centre, still, still, nowMs, 0.0f,
                                           nullptr, uint8_t(kDebrisStone), kArrowAbsorbM);
                markLeftLying(sl, kLevelChipLifeMs);   // see carveLevelToBody
                if (sl >= 0) slot = sl;
            }
        }
        // THE MAP IS RE-MESHED WHETHER OR NOT A BODY TOOK, because the
        // voxels have left the grid either way -- and geometry that is
        // still drawn where nothing is any more is worse than a piece that
        // failed to fall.
        for (int bz = maxi(0, b0z); bz <= mini(levelBZ_ - 1, b1z); ++bz)
            for (int bx = maxi(0, b0x); bx <= mini(levelBX_ - 1, b1x); ++bx)
                meshLevelBlock(bz * levelBX_ + bx, /*live=*/true);
        // ...AND THE COLUMN TOPS IT STOOD IN. The walk stands on these; a
        // pole that has fallen must stop being something to step onto.
        for (int z = lo[2]; z <= hi[2]; ++z)
            for (int x = lo[0]; x <= hi[0]; ++x) {
                int top = 0;
                for (int y = SY - 1; y >= 0; --y)
                    if (levelVol_[idx(x, y, z)] != mat::AIR) {
                        top = y + 1;
                        break;
                    }
                levelColTop_[size_t(x) + size_t(z) * size_t(SX)] = int16_t(top);
            }
        ++pieces;
        // CUMULATIVE, AND THAT MATTERS. This was per-piece with the last
        // one winning, so a 75-voxel rod freed by one shot was hidden
        // behind a 1-voxel speck freed by the next -- and the report read
        // "1 voxels cut loose" while something 2.5 m long was falling out
        // of the map. A total and a worst say what actually happened.
        lastHangVox_ += int(comp.size());
        if (int(comp.size()) > lastHangWorst_) {
            lastHangWorst_ = int(comp.size());
            lastHangDim_[0] = hi[0] - lo[0] + 1;
            lastHangDim_[1] = hi[1] - lo[1] + 1;
            lastHangDim_[2] = hi[2] - lo[2] + 1;
        }
        ++lastHangPieces_;
        lastHangSlot_ = slot;
        if (carveLog) {
            std::printf("v2: level hanger -- %d voxels cut loose, body slot %d\n",
                        int(comp.size()), slot);
            std::fflush(stdout);
        }
    }
    if (pieces) rebuildTlas();
    return pieces + trees;
}

// THE LIVE ROAD (meshLevelBlock live): the held model's -- recorded into this frame's work, the UNCOMPACTED structure
// drawn at once, its compaction handed back by finishCompact when it lands (PendingCompact::levelBlock), no wait
Blas World::recordLevelBuild(const VoxMesh &m, int bi) {
    CompactGroup &grp = openGroup();
    Staged g = recordBuild(m, &grp);
    Blas raw;
    raw.buffer = g.uncompacted;
    raw.as = g.as;
    raw.range = g.range;
    PendingCompact p;
    p.staged = std::move(g);
    p.levelBlock = bi;
    p.levelGen = levelBlockGen_[size_t(bi)];
    grp.epoch = epoch_;
    grp.items.push_back(std::move(p));
    return raw;
}

size_t World::meshLevelBlock(int bi, bool live) {
    if (bi < 0 || bi >= int(levelBlocks_.size())) return 0;
    // A NEW GENERATION FIRST: a compaction still in flight for this block is stale now (see recordLevelBuild)
    // (one counter for every block and every load: a compaction from a map since reloaded can never match)
    if (levelBlockGen_.size() != levelBlocks_.size()) levelBlockGen_.assign(levelBlocks_.size(), 0u);
    levelBlockGen_[size_t(bi)] = ++levelGenSeq_;
    if (levelBlockTri_[size_t(bi)] != TriPool::kInvalid) {
        pool_.release(levelBlockTri_[size_t(bi)], levelBlockTris_[size_t(bi)]);
        levelBlockTri_[size_t(bi)] = TriPool::kInvalid;
    }
    levelBlocks_[size_t(bi)] = Blas{};
    levelBlockTris_[size_t(bi)] = 0;
    // -- THE IDENTITY MAP COVERS EVERY MATERIAL, NOT THE FIRST 256 ------
    //
    // THIS CRASHED [O] (user 2026-09-17: "typing o crashed the game"). It
    // was `ident(256)` filled 1..255 -- a literal, not a bound. A 16-bit
    // material id was briefly in the tree at the time, and meshAssetBlock's
    // `idOfEntry[v]` indexed that 256-element vector with a five-figure id
    // and read off the end. The widening was reverted the same day, so a
    // byte id fits again and 256 would work TODAY -- which is exactly why
    // this is written against mat::COUNT instead. The literal was only ever
    // right by coincidence, and the coincidence has already broken once.
    //
    // NOT A "WIDEN EVERY 256" BUG. Every OTHER idOfEntry(256) in this file
    // is still 256 and still CORRECT, because those are indexed by a .vox
    // palette ENTRY, which is 1..255 by the file format. This one is
    // indexed by an ENGINE id, and the two look identical at the call site.
    //
    // BUILT ONCE -- mat::COUNT entries is 128 KB, nothing to hold and
    // something to rebuild 128 times at [O] and again on every bullet.
    if (levelIdent_.empty()) {
        levelIdent_.assign(size_t(mat::COUNT) + 1, mat::AIR);
        for (size_t i = 1; i < levelIdent_.size(); ++i)
            levelIdent_[i] = decltype(levelIdent_)::value_type(i);
    }
    const int bx = bi % levelBX_, bz = bi / levelBX_;
    const VoxMesh mesh =
        meshSparseBlock(levelDisplay_, levelIdent_, VOXEL_M, bx * kLevelBlockVox, 0,
                        bz * kLevelBlockVox, kLevelBlockVox, levelAsset_.sy, kLevelBlockVox);
    if (mesh.triCount() == 0) return 0;   // an empty block is a legal block
    levelBlockTri_[size_t(bi)] = pool_.upload(ctx_, mesh.tri);
    levelBlocks_[size_t(bi)] = live ? recordLevelBuild(mesh, bi) : buildBlas(mesh);
    levelBlockTris_[size_t(bi)] = mesh.triCount();
    return mesh.triCount();
}

bool World::carveLevel(const Vec3 &at, int radiusVox, std::vector<uint8_t> *spoil,
                    int *spoilN, Vec3 *spoilAt) {
    if (levelBlocks_.empty() || levelDisplay_.a.empty()) return false;
    thawAt(at, float(radiusVox) * VOXEL_M, /*world=*/true);   // see kFreezeAfterMs -- nothing floats
    const int cx = int((at.x - kLevelAtX) / VOXEL_M);
    const int cy = int((at.y - kLevelAtY) / VOXEL_M);
    const int cz = int((at.z - kLevelAtZ) / VOXEL_M);
    const int r = maxi(1, radiusVox);
    const int SX = levelAsset_.sx, SY = levelAsset_.sy, SZ = levelAsset_.sz;
    // -- WHAT CAME OUT, AS VOXELS -- dig()'s own contract, word for word --
    //
    // A (2r+1) CUBE indexed x + z*n + y*n*n, holding the material of every
    // voxel actually removed and AIR everywhere else. That is the layout
    // meshVolume reads and spawnDebris expects, so the piece that falls out
    // of a wall here is built by the same code that builds the one an arrow
    // knocks off a boulder -- which is the ask.
    //
    // SAMPLED AS IT CARVES. dig() samples first and then carves; this
    // cannot, because the level has no generator to ask afterwards -- the
    // grid IS the record.
    if (spoil && spoilN) {
        const int sn = r * 2 + 1;
        *spoilN = sn;
        spoil->assign(size_t(sn) * size_t(sn) * size_t(sn), mat::AIR);
    }
    if (spoilAt)
        *spoilAt = Vec3{kLevelAtX + (float(cx) + 0.5f) * VOXEL_M,
                        kLevelAtY + (float(cy) + 0.5f) * VOXEL_M,
                        kLevelAtZ + (float(cz) + 0.5f) * VOXEL_M};
    bool any = false;
    int b0x = levelBX_, b1x = -1, b0z = levelBZ_, b1z = -1;
    for (int y = cy - r; y <= cy + r; ++y) {
        if (y < 0 || y >= SY) continue;
        for (int z = cz - r; z <= cz + r; ++z) {
            if (z < 0 || z >= SZ) continue;
            for (int x = cx - r; x <= cx + r; ++x) {
                if (x < 0 || x >= SX) continue;
                const int dx = x - cx, dy = y - cy, dz = z - cz;
                if (dx * dx + dy * dy + dz * dz > r * r) continue;
                const size_t k = size_t(x) + size_t(z) * size_t(SX) +
                                 size_t(y) * size_t(SX) * size_t(SZ);
                if (levelDisplay_.a[k] == mat::AIR && levelVol_[k] == mat::AIR) continue;
                // THE DISPLAY GRID IS WHAT THE PIECE IS MADE OF, not the
                // collider: a chip off a wall should carry the wall's own
                // colour, and only that grid has the dressing in it.
                if (spoil && spoilN && levelDisplay_.a[k] != mat::AIR) {
                    const size_t sn = size_t(*spoilN);
                    (*spoil)[size_t(dx + r) + size_t(dz + r) * sn + size_t(dy + r) * sn * sn] =
                        levelDisplay_.a[k];
                }
                levelDisplay_.a[k] = mat::AIR;
                levelVol_[k] = mat::AIR;
                any = true;
                const int bx = x / kLevelBlockVox, bz = z / kLevelBlockVox;
                b0x = mini(b0x, bx);
                b1x = maxi(b1x, bx);
                b0z = mini(b0z, bz);
                b1z = maxi(b1z, bz);
            }
        }
    }
    if (!any) return false;
    // THE NEIGHBOUR OF A HOLE ON A SEAM ALSO CHANGES, because a voxel
    // removed at a block's edge uncovers a face that belongs to the block
    // NEXT to it. So the range is grown by ONE VOXEL and then mapped to
    // blocks -- which reaches into the neighbour only when the hole is
    // actually against the boundary.
    //
    // IT WAS GROWN BY A WHOLE BLOCK and that was nine blocks every time:
    // 90 ms a round, measured, for a hole that touches one. A bullet in the
    // middle of a wall now costs one block and about 10.
    b0x = maxi(0, mini(b0x, (maxi(0, cx - r - 1)) / kLevelBlockVox));
    b0z = maxi(0, mini(b0z, (maxi(0, cz - r - 1)) / kLevelBlockVox));
    b1x = mini(levelBX_ - 1, maxi(b1x, mini(SX - 1, cx + r + 1) / kLevelBlockVox));
    b1z = mini(levelBZ_ - 1, maxi(b1z, mini(SZ - 1, cz + r + 1) / kLevelBlockVox));
    size_t total = 0;
    const auto tRe = std::chrono::steady_clock::now();
    int rebuilt = 0;
    for (int bz = b0z; bz <= b1z; ++bz)
        for (int bx = b0x; bx <= b1x; ++bx) {
            meshLevelBlock(bz * levelBX_ + bx, /*live=*/true);
            ++rebuilt;
        }
    for (size_t t : levelBlockTris_) total += t;
    levelTris_ = total;
    // WHAT A CHIP ACTUALLY COST, because the whole reason the level is cut
    // into blocks is that this number used to be 383 ms for one hole.
    if (carveLog) {
        std::printf("v2: carve -- %d blocks re-meshed in %.1f ms, %zu triangles now\n",
                    rebuilt,
                    std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - tRe)
                        .count(),
                    total);
        std::fflush(stdout);
    }
    // THE COLUMN TOPS MOVED, so the walk has to be told: a hole shot in a
    // floor is a hole you can fall through, and levelColTop_ is what the
    // collider stands on. Only the columns that changed.
    for (int z = maxi(0, cz - r); z <= mini(SZ - 1, cz + r); ++z)
        for (int x = maxi(0, cx - r); x <= mini(SX - 1, cx + r); ++x) {
            int top = 0;
            for (int y = SY - 1; y >= 0; --y)
                if (levelVol_[size_t(x) + size_t(z) * size_t(SX) +
                              size_t(y) * size_t(SX) * size_t(SZ)] != mat::AIR) {
                    top = y + 1;
                    break;
                }
            levelColTop_[size_t(x) + size_t(z) * size_t(SX)] = int16_t(top);
        }
    rebuildTlas();
    return true;
}

}  // namespace v2
