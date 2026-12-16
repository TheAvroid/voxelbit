// app_room.inl
//
// Lifted out of app.h. This file is #included INSIDE the body of ForestApp, at
// exactly the point the code used to sit, so the preprocessor sees the same
// text in the same order -- member declaration order, layout and init order are
// unchanged. It is not a standalone header and has no include guard.
//
// Contents: pause room, stage, level, panel and buttons
// -----------------------------------------------------------------------------
    static const std::vector<StackBake> &stackBakes();

    // Applied once, after the kit is built -- the only moment every tool has a
    // name AND a slot. A name in the table that is not in the kit is ignored
    // rather than an error: the table outlives any one build of the kit.
    void applyStackBakes() {
        stackCfg_.assign(size_t(held_.count()), StackCfg{});
        for (const StackBake &b : stackBakes())
            for (int i = 0; i < held_.count(); ++i)
                if (std::string(held_.tool(i).name) == b.name) stackCfg_[size_t(i)] = b.cfg;
    }

    // The row for a tool, minted on first use. Never called from the render
    // loop with an id the kit does not have -- see stackOf below, which is.
    StackCfg &stackFor(int tool) {
        if (stackCfg_.size() < size_t(held_.count())) stackCfg_.resize(size_t(held_.count()));
        return stackCfg_[size_t(tool)];
    }
    // ...and the read-only side, which IS called from the render loop.
    const StackCfg &stackOf(int tool) const {
        static const StackCfg kBase;
        return (tool >= 0 && size_t(tool) < stackCfg_.size()) ? stackCfg_[size_t(tool)] : kBase;
    }
    // NOT a slider: how bright a label is was settled for the room's own
    // words and there is no reason for this one to differ. See kLabelNits.
    static constexpr float kStackNits = 3.0f;
    // How long the badge's pop runs and how far it swells at the top of it.
    // A quarter of a second is about as long as a flourish can be before it
    // starts reading as the number being wrong; 45% is enough to catch the eye
    // at the edge of vision, which is where the hand is.
    static constexpr float kStackPopSec = 0.25f;
    static constexpr float kStackPopSwell = 0.45f;

    void setStackBadge();
    // THE 3D SOUND SLIDER (2026-10-07) -- placed, dragged and labelled each frame
    // while the settings menu is open in its 3D layout; see app_room.cpp.
    void tickVolume3d();
    void tickTeleport3d();   // the compass's biome list as gold 3D text -- see app_room.cpp
    // THE CREDITS (user 2026-11-01: "when left clicking on the book, this shows the credits") -- the book's press closes
    // the menu and opens this, gold 3D text the teleport list's way; a click or ESC puts it away -- see app_room.cpp
    bool creditsOpen_ = false;
    void tickCredits3d();
    void tickLoadBar3d();    // a hop loading: the voxel loading bar -- see app_room.cpp

    // -- THE x-NUMBER OVER A STACK ON THE GROUND -----------------------------
    //
    // (user 2026-09-28: "have the in game x2 stack number hovering with the
    // levitating steak".) The hand's own badge -- the same glyphs, the same
    // white at kStackNits -- hung over the nearest kHoloDrops drops that are
    // more than one, turned to face you and riding their hover.
    void setDropBadges();

    void setRoomLabels() {
        // (button 3 is the compass now, and its word is "teleport" -- see World::publishButtons)
        for (int b = 0; b < kButtonSlots; ++b) setRoomLabel(b, b == 3 ? "teleport" : World::buttonLabel(b));
    }
    // WHICH HOLO SLOT A BUTTON'S WORD IS IN: 0..3 their own, the globe's and the book's past the bot's (slot 4 is the
    // hand's badge) -- Shared.slang kHoloBtnX0
    static int buttonHolo(int b) { return b < 4 ? b : kHoloBtnX0 + (b - 4); }

    // ONE WORD OVER ONE BUTTON, in that button's own colour. Split out of
    // setRoomLabels so the green one can say something other than "back" while
    // it waits -- see leaveRoom.
    void setRoomLabel(int b, const char *word);

    // Back to the wood from the asset deck: the position, heading and flight
    // saved on the way in. Extracted because the pause room has to be able to
    // do it too -- see the note at the editor's key.
    // -----------------------------------------------------------------------
    // WHAT STANDS ON THE DECK.
    //
    // THE PORCUPINE HAS THE MIDDLE (user 2026-09-14: "put the porcupine on the
    // asset editor in the middle and remove the bunny from it"), and it is not
    // standing there to be looked at -- the editor's tools operate on it.
    // WHICH animal that is lives in one table, kEditSubjects in
    // render/assetedit.h; this function only clears the deck and lets the
    // editor publish onto it.
    //
    // THE BUNNY IS GONE FROM IT, and the despawn below is most of how: the
    // wild rabbits were already cleared here, and with the editor no longer
    // publishing one either, there is no rabbit left on the deck at all. Its
    // STRIPS are still compiled and still played -- the rabbits in the wood hop
    // out of them -- they are simply not a subject this deck offers now.
    //
    // THE CARDINAL STEPPED ASIDE RATHER THAN OUT when the deck first grew a
    // subject; it has since been removed outright (2026-09-13). See the body.
    //
    // AND EVERY ANIMAL LETS GO OF ITS SLOTS. The editor draws through
    // kBunnySlot0, so the ten rabbits that were following you round the pines
    // have to be cleared or nine keep standing wherever they were -- four
    // kilometres away and, on this deck's coordinates, under the floor.
    //
    // THE MARCHERS NOW MATTER TWICE OVER. Their band was already cleared for
    // that reason; it also has to be, because the porcupine the editor stands
    // in the middle is drawn from the SAME STRIP the wild ones walk on. Leave
    // them live and the deck holds two porcupines out of one animation, only
    // one of which is posed by the bake you are editing.
    // update() stops ticking them while the stage is up, so nothing refills.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // WHERE YOU ARRIVE ON THE DECK, AND WHY IT IS NOT STRAIGHT ON.
    //
    // It used to be three metres down +Z with yaw 0 -- square to the subject,
    // for the sound reason that yaw 0 looks down -Z here (Camera::direction) so
    // standing on the other side put it behind the camera. That reason is
    // untouched; what changed is that there are HANDLES on the deck now, and a
    // square-on camera is the one angle from which a three-axis gizmo does not
    // work.
    //
    // A TRANSLATE ARROW IS DRAGGED ALONG ITS SCREEN DIRECTION, so an axis
    // pointing straight at the eye has no screen direction and cannot be
    // pulled at all. At yaw 0 that is the Z arrow -- and Z is the axis a bound
    // travels along, so the handle you reach for first was the dead one. The
    // pitch ring was edge-on for the same reason, a violet bar rather than a
    // ring. Both were photographed before this changed.
    //
    // A THREE-QUARTER VIEW IS THE STANDARD ANSWER and every 3D tool opens on
    // one. Off the corner, all three axes have a screen direction and both
    // rings read as rings.
    //
    // THE AIM IS COMPUTED, NOT TYPED. The eye is two metres over the body it is
    // carried by and the subject is a rabbit on the floor, so a hand-picked
    // pitch is a guess that has to be re-guessed the moment anything moves. Ask
    // for the angles that point at the subject and they are right by
    // construction -- which is also what makes the eye height below the only
    // number here worth choosing by eye.
    // -----------------------------------------------------------------------
    void standOnDeck();

    void stageSubject();

    // -- THE TREES ON THE DECK (user 2026-10-23: "setup trees on the asset editor instead of the toucan. I want to be
    //    able to switch between the trees using the keybinds , to go backwards and . to go forwards"): one tree kind at
    //    a time, standing in the deck's middle (TreeStream::deckTrees, read when the deck opens).
    std::vector<TreeStream::DeckTree> deckTrees_;
    int deckTree_ = 0;   // which of them -- kept across visits, so [I] brings you back to the tree you left
    int deckGrown_ = -1;  // the deck tree grown for the deck alone (V2_DECK_ALL: a species the map has no model of), -1 none
    float deckLeanX_ = 0.0f, deckLeanZ_ = 0.0f;   // the deck tree's lean in the wind, metres a metre (TreeStream::deckLean)
    std::vector<float> deckPieceX_, deckPieceZ_;  // ...its crown pieces' flutter, metres (DeckTree::kit, kDeckKitSlot0..)
    void releaseDeckGrown();                      // the deck-grown tree (deckGrown_) let go, its kit with it
    // -- THE 1 CM TREES (1cm.bat, --deck-1cm <dir>; user 2026-11-03: "the voxels in this program are 1cm, not 10cm ...
    //    get the public data and revoxelize it from there ... get me a handful of different trees"): real trees from
    //    laser scans (tools/tree1cm.py), each in blocks of up to 256 cells a side (<dir>/<tree>/tree.txt), meshed as
    //    every flyer is and drawn a tenth that size, as the 1 cm body is -- one tree loaded at a time, its blocks in the
    //    cave slots (the 1 cm deck's world has no ground, so no caves). , and . step through them as through the trees.
    struct Deck1cmTree {
        struct Block {
            std::string file;
            int ox = 0, oy = 0, oz = 0;   // its corner, cells from the trunk's foot (.vox axes: z up)
            int model = -1;
        };
        std::string dir, name, label;   // its folder, its scan's name (PSYLA1), what it is (Scots pine)
        float hM = 0.0f;
        long cells = 0;
        float cell = 0.01f;   // a cell, metres: 1 cm the scans; 0.1 building.bat's buildings (tree.txt's `cell`, 2026-11-09)
        float span = 0.0f;    // its widest footprint, metres (tree.txt's `span`; building.bat frames the camera by it)
        std::vector<Block> blocks;
    };
    std::vector<Deck1cmTree> deck1cm_;
    int deck1cmAt_ = 0;       // which one is on the deck
    int deck1cmLoaded_ = -1;  // whose blocks are in, -1 none
    int deck1cmShown_ = 0;    // cave slots it holds
    // ...not before the load is done (onLoad's end): a tree added during it took the shared palette's last entries from
    // the held items (the apple, the orange and the pencil each lost a colour); added after, its colours go into its own
    // models' tables (assignModelTables) and the palette is left alone
    bool deck1cmBooted_ = false;
    bool deck1cm() const { return !opt_.deck1cm.empty(); }
    void loadDeck1cmList();   // <dir>'s trees (once), pines first
    void publishDeck1cm();    // the current tree's blocks in (loading them if it changed), every staged frame
    void frameDeck1cm();      // building.bat: the eye stood back to see the whole building, front-left, three quarters
    // -- THE VR HEADSET (vr.bat, --deck-vr; user 2026-11-05: "design a headset and put it inside the voxelbit lighting
    //    engine? this isnt made of voxels though ... opens up the asset editor but in cinema mode and centered on the
    //    headset. make it levitate off the ground"): ui/vrheadset.h's smooth mesh, cloned off a six-voxel colour model
    //    (vrBase_) for its material table, in the deck's slot (kBunnySlot0) vr::kFloatM over the deck with a slow bob,
    //    and cinema mode following it once it has been drawn a moment. Built after onLoad, as the 1 cm trees are.
    bool deckVr() const { return opt_.deckVr; }
    bool vrTrees() const { return opt_.deckVrTrees; }
    // (asseteditor.bat: the animals -- publishDeckCow; ...or the trees, [L]'s two buttons since 2026-11-28: deckLifeNow_ -1 =
    //  as launched (--deck-cow), else what the button picked -- setDeckLife)
    // (...THREE SHELVES since 2026-12-02 -- user: "do life assets, tree assets, and decor assets ... just, life, tree, decor. put
    //  the ferns in the decor": deckLifeNow_ 0 tree, 1 life, 2 decor -- the decor shelf is the tree path with its own list,
    //  deckShelfTrees)
    bool deckCow() const { return deckLifeNow_ >= 0 ? deckLifeNow_ == 1 : opt_.deckCow; }
    bool deckDecor() const { return deckLifeNow_ == 2; }
    int deckLifeNow_ = -1;
    void setDeckLife(bool life);
    void setDeckShelf(int shelf);   // 0 tree, 1 life, 2 decor
    std::vector<TreeStream::DeckTree> deckShelfTrees() const;   // the shown shelf's part of TreeStream::deckTrees, A-Z
    void orderDeckAnimals();        // the life shelf A-Z, one entry a name (user 2026-12-02)
    // [L]'s scanned Douglas-firs switch (asset.bat -- TreeStream::deckScans): the list taken again, the shown tree regrown
    void setDeckScans(bool on);
    // APPLE.BAT'S END CARD (--deck-apple): the logo's letters and the apple, built once after the load (buildDeckApple),
    // animated on their own clock from the moment the camera is set (publishDeckApple)
    bool deckApple() const { return opt_.deckApple; }
    struct AppleLetter { int model = -1, sx = 0, sy = 0, sz = 0, col0 = 0; };
    std::vector<AppleLetter> appleLetters_;
    int appleModel_ = -1, appleSx_ = 0, appleSy_ = 0, appleSz_ = 0, appleDotCol2_ = 0, appleStemRow_ = -1, appleRows_ = 0, appleCols_ = 0;
    bool appleTried_ = false;
    bool appleCamOn_ = false;           // (its camera: straight on to the word -- app_frame takes it after tickCinema)
    Vec3 appleCamPos_{0, 0, 0}, appleCamDir_{0, 0, -1};
    double appleT0Ms_ = -1.0, appleLastT_ = -1.0;
    void buildDeckApple();
    void publishDeckApple();
    // THE SHOWCASE'S ORBIT CAMERA AND ITS TAKEN KEYS: vr.bat and the trees' asseteditor -- NOT the cow's room, where you
    // walk in first person as in the game (user 2026-11-18: "on the asset editor let me walk around in first person like
    // on the earth.bat"): every key, the mouse look, Esc's ladder and the cursor are the game's own there
    // (EVERY SHELF FILMED since 2026-11-28 -- user: "remove the player from the asset.bat... only have it in cinema mode, or the
    //  current mode where it centered on the object. I dont want the player in this": the animals' room was walked in first
    //  person (--deck-cow); now it is filmed round the animal as the trees are -- no player, no walk, the pointer free)
    bool vrOrbit() const { return opt_.deckVr; }   // (asseteditor.bat: the deck's trees in the showcase's room)
    int vrBase_ = -1, vrModel_ = -1, vrSx_ = 0, vrSy_ = 0, vrSz_ = 0, vrFrames_ = 0;
    bool vrTried_ = false, vrCineDone_ = false;
    void buildDeckVr();
    void publishDeckVr();
    // -- THE SHOWCASE ROUND IT (vr.bat, user 2026-11-06: "make me a vr showcase in the engine itself ... set it up exactly
    //    like the current webgpu scene. put it in cinema mode with the vr headset being the focus. the player should not
    //    be able to control a player here"): the page's scene -- a smooth white plinth under the headset, a lamp straight
    //    above, the game's Sierra trees, shrubs and boulders round it, its three songbirds perching, flying and landing --
    //    in the deck's kit slots; the title over the cinema; no key or button is the player's (see keyBody, mouseBody)
    struct VrPiece {
        int model = -1;
        float m[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        float tx = 0, ty = 0, tz = 0;
        bool backdrop = false, shadowOnly = false;
        float bobAmp = 0.0f, bobPhase = 0.0f;   // a floating piece's rise and fall (m) and where in it it starts -- the Corne
        float sway = 0.0f;                       // its lean in the wind a metre up (the foliage -- publishDeckVr)
        float swayY0 = 0.0f;                     // ...about this height (m, local): a lawn tile leans from its hill, not the floor
    };
    std::vector<VrPiece> vrPieces_;   // the plinth, the lamp, the trees, shrubs and boulders -- placed once
    struct VrPerch { Vec3 p; int tree = -1; };
    std::vector<VrPerch> vrPerches_;  // where a songbird can land: open-topped voxels in a tree's upper crown
    struct VrBird {
        int perchModel = -1, airModel[9] = {-1, -1, -1, -1, -1, -1, -1, -1, -1};
        int px = 0, py = 0, pz = 0, ax = 0, ay = 0, az = 0;   // the perched and the airborne boxes (voxels)
        int at = -1, to = -1;                                   // the perch it is on / flying to
        bool flying = false;
        float t = 0.0f, stay = 3.0f, yaw = 0.0f, yawTo = 0.0f, nextTurn = 1.0f, T = 1.0f;
        Vec3 P[4], pos;
    };
    std::vector<VrBird> vrBirds_;
    uint32_t vrRng_ = 20261106u;
    double vrLastMs_ = -1.0;
    // THE PAGE'S MOUSE (user 2026-11-06: "let me have access to the same controls like scroll and drag with the mouse"):
    // a left drag orbits the cinema camera round the headset, the wheel is in and out -- mouseBody; the cursor stays free
    Vec3 vrHeadT_{0.0f, 0.0f, 0.0f};        // the headset's instance translation this frame (publishDeckVr)
    Vec3 vrCamAnchor_{0.0f, 0.0f, 0.0f};    // ...and its RESTING middle, which the cinema camera frames (no bob in it)
    unsigned vrLiveSeen_ = 0;                // vr.bat under blink: the showcase reloads seen (gLiveVrReloads)
    Vec3 vrRingC_[2], vrRingEx_[2], vrRingEy_[2];   // the ear rings, in the headset's authored frame (the chase)
    uint8_t vrRingMtl_[2] = {0, 0};
    struct VrDeerFrame { int model = -1, sx = 0, sy = 0, sz = 0; float up = 0.0f; };   // (up: the frame's own rise, m -- a hop's)
    VrDeerFrame vrDeer_[16];                 // the buck's walk (buildDeckVr / publishDeckVr)
    VrDeerFrame vrBear_[24], vrCub_[24];
    // ...EVERY CLIP IT HAS, ONE AFTER ANOTHER, IN PLACE (user 2026-11-18: "let the life go through all of their animations
    // .... but let them do it stationary" / "when it comes to fish... make them float and go through their animations")
    struct DeckClip { std::string name; float fps = 10.0f; std::vector<VrDeerFrame> fr; bool owned = true; float scale = 1.0f;
                      bool once = false; };   // (once: an in-between, played one pass)   // (owned false: the wood's models -- never released here)
    std::vector<DeckClip> deckClips_;        // the shown animal's clips (publishDeckCow)
    int deckClip_ = 0;
    double deckClipT0_ = 0.0;                // (sim seconds the clip began)
    bool deckFloat_ = false;                 // a swimmer: held a metre off the floor
    bool deckCowTried_ = false;              // (the list made)
    // THE ANIMALS ON THE DECK (user 2026-11-18: "put the bear on the asseteditor.bat too. let me cycle through different
    // animals with the keys , and ."): every baked life folder with an idle clip -- the cow first, the bear next, the rest
    // by name; the one shown loaded as it comes up, the one before let go
    std::vector<std::string> deckAnimals_;
    std::vector<int> deckKinds_;             // ...its marcher kind (the wood's own frames), -1: a life folder's strips, <= -2: a family
    // A FAMILY ON ONE ENTRY (user 2026-11-18: "put the adult bear with the cubs on one thing... put the chicken family on one
    // thing"): the first member is deckClips_, the rest stand round it, each playing the clip of the same name
    struct DeckMember { std::vector<DeckClip> clips; float right = 0.0f, toward = 0.0f, up = 0.0f; };
    std::vector<DeckMember> deckExtra_;
    int deckAnimal_ = 0, deckAnimalShown_ = -1;
    // EACH ONE ROAMS THE FLOOR (user 2026-11-18: "can you let the life move through the platform.... just like how the life
    // moves in earth.bat on the terrain... let it move freely"): the shown animal [0] and its family [1..], each walking to
    // a spot of its own, turned the way it goes, then stopping a while to play its other clips -- publishDeckCow
    struct DeckActor { float x = 0.0f, z = 0.0f, th = 0.0f, tx = 0.0f, tz = 0.0f, lift = 0.0f; bool moving = false;
                       double waitUntil = 0.0, clipT0 = 0.0; int clip = 0; };
    std::vector<DeckActor> deckActors_;      // (cleared on a switch)
    double deckRoamT_ = 0.0;
    float deckCowFps_ = 1.7f, deckCowH_ = 0.0f, deckCowL_ = 0.0f;   // its clip's rate, its height and length (m)     // ...and the sow's and her cubs' (life/bear, life/bear_cub walk)
    VrDeerFrame vrDoe_[16];                  // ...and the doe's, with the buck (life/deer_doe walk)
    std::vector<Vec3> vrRingPts_[2];         // the ear rings' lights, in its box (vr::Built::ringPts)
    Vec3 vrHeadOrigin_{0.0f, 0.0f, 0.0f};   // where the headset's authored origin sits in its box (the panel's frame)
    uint8_t vrGlassMtl_ = 0;                 // the glass's material byte (the panel lights it)
    void publishVrSpot();                    // the spotlight over it, a bulb (app_frame, after the bulbs' list)
    bool vrDrag_ = false;
    float vrDragX_ = 0.0f, vrDragY_ = 0.0f;
    // the wheel's reach, against the 16 m home: in to 8 m, out to 26 m -- inside the cove (30 m to its wall)
    // (...OUT TO 32 m since 2026-11-06 -- user: "let me zoom out with a slider in the l menu"; it opens at kVrZoomOut, 26)
    static constexpr float kVrZoomMin = 8.0f / 16.0f, kVrZoomMax = 32.0f / 16.0f, kVrZoomOut = 2.0f;   // (vr.bat opens at 2.000 -- user 2026-11-07; was 1.667)
    static constexpr float kVrElevMin = 0.02f, kVrElevMax = 1.2f;   // W/S's reach: eye level to ~69 deg over (was the drag's 0.75)
    // [L]: THE SHOWCASE'S SETTINGS (user 2026-11-06: "let me press l for these settings") -- drawVrLPanel
    bool vrLPanel_ = false, vrSpinOn_ = true;
    // THE SEAMLESS LOOP TAKE (user 2026-11-07: "record a video of vr.bat ... go a full rotation then ... loop repeatedly
    // smoothly"): V2_VR_LOOP=SECONDS -- publishDeckVr runs on a FIXED step (vrLoopN_ frames of 1/recFps, not the wall
    // clock), every motion in it snapped to a whole number of cycles a loop and the camera one turn a loop, so frame n and
    // frame n + loop are the same picture; the recorder takes every rendered frame exactly once (vrLoopRecT0_/N_ --
    // app_frame, toggleRecording). Only the songbirds wander freely: tools/vr_loop.py crossfades the seam for them.
    int64_t vrLoopN_ = 0, vrLoopRecN_ = 0;
    double vrLoopRecT0_ = 0.0;
    static double vrLoopSec() {
        static const double s = [] { const char *e = std::getenv("V2_VR_LOOP"); return e ? std::max(0.0, std::atof(e)) : 0.0; }();
        return s;
    }
    // ESC IN THE SHOWCASE (user 2026-11-06: "remove the esc ui on vr.bat. one esc to get the cursor, and another esc to
    // exit it"): the cursor is hidden while you watch; Esc frees it (vrCursorFree_), Esc again quits; a click in the
    // scene hides it again. vrCursorShown_ is what ShowCursor was last told -- vrCursorApply, app_capture.cpp
    bool vrCursorFree_ = false, vrCursorShown_ = true;
    // [L]'s BRIGHTNESS (user 2026-11-06: "give me a slider on the l key for brightness"): the showcase's exposure in the
    // sun -- publishDeckVr sets opt_.r.exposure from it every frame; starts at kVrSunExposure's 0.4
    float vrExposure_ = 0.131f;   // (the default 0.131 -- user 2026-11-06: "make 0.131 the default brightness"; was 0.4)
    void vrCursorApply();
    float vrSpinA_ = 0.0f;      // the headset's turn so far (rad)
    double vrSpinMs_ = -1.0;    // ...as of this sim time
    void drawVrLPanel(Gui *pGui, float fbW, float fbH);   // (app_gui.cpp)
    float vrRand() { vrRng_ = vrRng_ * 1664525u + 1013904223u; return float(vrRng_ >> 8) / 16777216.0f; }
    int vrPickPerch(const VrBird &b);
    void tickVrBirds(float dt);
    void drawVrTitle(Gui *pGui, float fbW, float fbH);
    void drawYPanel(Gui *pGui, float fbW, float fbH);                                 // [Y] (app_gui.cpp)
    float drawFpsReadout(float inset, float fbH, bool showFps, bool extraInfo);       // the corner's frame rate (app_gui.cpp)
    float stageHoldY_ = std::numeric_limits<float>::quiet_NaN();   // the deck's walker's floor when flight ended under it (clampToStage)
    void publishDeckTree();
    // REDSTONE.BAT (V2_REDSTONE, ui/app_redstone.cpp -- ui/redstone.h): the lever, the wire and the bulb on the deck
    static bool redstoneOn();
    static std::vector<std::array<uint8_t, 4>> redstoneGlowRgb();
    void buildRedstone();
    void publishRedstone();
    bool redstoneClick(const Vec3 &eye, const Vec3 &dir);   // a click on the lever flips it (true: taken)
    RedstoneRig redstone_;
    void publishDeckCow();
    bool deckTreeKey(const Falcor::KeyboardEvent &e);
    void deckFell();         // asset.bat [F]: the shown tree fells itself on the deck (physics.bat's raw rules); again stands it up
    bool deckFellStand();    // ...the felled one cleared and the deck's tree shown again (true if there was one)
    void stepDeckTree(int d);   // d trees on, round the list ([,] [.])
    // THE DECK SHOWS THE BARE HAND (user 2026-10-29: "in the asset editor, just show the players hand, nothing in
    // inventory"): the tool held when the deck opened, handed back by leaveStage; -1 while off the deck
    int deckHandWas_ = -1;

    void leaveStage();
    void setHomeRoom(bool on);   // test.bat's ESC: the player's own white room, and back (ui/app_room.cpp)

    // -----------------------------------------------------------------------
    // ARRIVING AT NUKETOWN -- in a front yard, on foot, looking down the map.
    //
    // standOnDeck's sibling, and the differences are the interesting part. The
    // deck has to be given its floor height as a constant because it IS a
    // constant; this level's ground is its own voxels, so the spawn asks the
    // asset's heightfield where the top of that column is (World::levelSpawn)
    // and a re-voxelised map moves the player with it rather than leaving them
    // buried in a foundation that got thicker.
    //
    // ON FOOT rather than flying, which the deck cannot manage -- see the note
    // on the [O] handler, and Solid::interior for what makes the walk work in
    // a place the terrain function has never heard of.
    //
    // ...AND WITH THE RIFLE IN HAND (user 2026-09-17). The gun is loaded at
    // start-up and stowed -- see the kit block -- so this is the only place it
    // enters the wheel, and leaveLevel is the only place it goes back out.
    // -----------------------------------------------------------------------
    void standInLevel();
    void levelBareHand();   // (--level-no-guns: the empty hand instead of the guns -- earth.bat)

    // -----------------------------------------------------------------------
    // THE DOOR, OPENED AT A NAMED MAP -- /locate <map name>.
    //
    // (user 2026-09-18: "I want to be able to type /locate (map name) for
    // example.")
    //
    // EVERYTHING [O] DOES, AND THEN THE ARRIVAL. It is written here rather than
    // in the console because [O]'s handler and this one have to agree about
    // FOUR things or the trip is broken in a way that surfaces much later:
    // where you were in the wood (or leaving by [O] drops you at the origin,
    // underground -- app_input.inl's note), that no fall carries across the
    // doorway, that the film is reset, and that the fog is invalidated.
    //
    // ALREADY IN THE ARCADE IS NOT A SPECIAL CASE, it is the common one:
    // /locate canyon from inside nuketown must NOT re-save woodPos_, or the
    // way home becomes the middle of the map you just left.
    bool enterLevelAt(const World::LevelMap &m);
    void stepLevelMap(int d);   // [,] / [.] in a level of several maps: the one before / after the map you stand in

    void leaveLevel();

    // -----------------------------------------------------------------------
    // [G] IN THE LEVEL -- THE MAP AGAIN, AND YOU BACK AT ITS SPAWN.
    //
    // (user 2026-09-21: "when pressing g on the nuketown/fps mode. have it
    //  reset the map/level".)
    //
    // THE KEY ALREADY MEANT THIS IN THE WOOD. refreshWorld drops the edits,
    // re-scatters the life and respawns you, so [G] has one meaning in both
    // places -- "put it back the way you found it" -- and the level was the
    // half with no implementation. It cannot borrow the wood's: refreshWorld
    // rebuilds terrain chunks out of an edit layer and then calls chooseSpawn,
    // and a map is neither a chunk nor anywhere chooseSpawn can send you.
    //
    // IT DOES NOT CALL standInLevel(), AND THAT IS THE TRAP IN HERE. Arriving
    // snapshots the wood's wheel into woodKit_ so leaveLevel can hand it back.
    // Run that a second time from INSIDE the level and it snapshots the
    // LEVEL's wheel instead -- so the rifle becomes what you own, and every
    // stack you were carrying in the wood is gone the moment you walk home.
    // enterLevelAt guards the same call for the same reason. So the arrival is
    // written out here: a position, a facing and two full magazines, and
    // nothing at all that touches the kit.
    //
    // BACK TO THE MAP YOU ARE STANDING ON, not to the arcade's front door.
    // levelMapAt is the question clampToLevel already asks every frame, and
    // resetting nuketown should not walk you out to the canyon.
    //
    // THE DROPS ARE LEFT WHERE THEY ARE. Drops::clearAll is all-or-nothing and
    // the list is shared with the wood, so calling it here would delete
    // pickups lying in a forest that was not reset. Nothing SPILLS in the
    // level anyway -- there is no fruit here, and leaveLevel stows the guns
    // rather than dropping them precisely so a rifle never becomes one -- so
    // the only drops in a map are ones the player put there on purpose, and
    // deleting those is not resetting a map, it is taking their things.
    // -----------------------------------------------------------------------
    void resetLevel();

    // -----------------------------------------------------------------------
    // THE FENCE ROUND THE LEVEL -- clampToStage's sibling, and it is here for
    // exactly the reason that one is.
    //
    // The walk asks the TERRAIN what is under the body, and what the terrain
    // says is under this slab is six hundred and forty metres of nothing. On
    // the platform the level's own voxels answer first and the terrain never
    // wins; step OFF the platform and they stop answering, and the body falls
    // the whole way into a wood it was supposed to have left -- streaming the
    // forest in behind it, which is the one thing a separate world is for
    // avoiding.
    //
    // So the slab's footprint is the edge of the world while you are here, and
    // clamping to the concrete rather than to a second description of where it
    // is has always been the rule.
    //
    // -- ...AND THE CONCRETE IS PER-MAP NOW ---------------------------------
    //
    // (user 2026-09-18: "the grey platform that shares both maps is still
    //  there. remove it.")
    //
    // The slab used to run the whole length of the grid, so the grid's bounds
    // and the concrete's were the same rectangle and this could use either.
    // tools/voxelize_arcade.py cuts the foundation to each map's own footprint
    // now -- the maps are ISLANDS with open air between them -- and the two
    // stopped being the same thing. Clamping to the GRID would fence you a
    // hundred metres out into that air, standing on the invisible floor below,
    // which is a worse version of the platform the change was asked for.
    //
    // SO THE FENCE IS THE MAP YOU ARE IN. The same rule as before, read off
    // the same sidecar /locate uses, and it still needs no second description
    // of where anything is.
    //
    // FALLING BACK TO THE GRID IS DELIBERATE AND IS NOT A GUESS. There is no
    // map underfoot in exactly two cases: a level with no .maps sidecar beside
    // it (loadLevelMaps says a missing file is not an error, and that is the
    // OLD layout, which wants the old fence), and a player who has turned FLY
    // on and left the island. The second wants it too -- a fence that dragged
    // a flying player sideways would be the bug, not the fix. The WALK can
    // reach neither: you cannot step off an island that ends where the fence
    // does.
    // -----------------------------------------------------------------------
    void clampToLevel();

    // -----------------------------------------------------------------------
    // THE PAUSE PANEL: THREE BUTTONS, IN THE WOOD, IN FRONT OF YOU.
    //
    // "Remove the esc room from the sky. Instead, put the 3 balls in front of
    // the player IN GAME, along with the floating text above the balls just
    // like how it was in the esc room. When the user hits escape, the 3 balls
    // appear in a line horizontally. Pressing esc again removes them."
    // (user 2026-09-14.)
    //
    // WHAT WENT. A sealed white box at (-4096, 2048, -4096) that REPLACED the
    // world in the structure, a teleport in and out of it, the saved wood
    // position that trip needed, a point light invented because a closed box
    // has no sun in it, and a six-plane collider because the walk cannot see a
    // room the terrain does not contain. All of it was in service of one idea
    // -- that a pause menu you can see the wood through is a HUD rather than a
    // place -- and the answer to that is simply that this one IS in the wood.
    //
    // THE PANEL IS PINNED WHERE YOU WERE LOOKING, ONCE. Not carried on the
    // camera: a panel that follows your head is a HUD again, and the whole
    // point of these being models in the world is that you can step round them,
    // that the sun lights them, and that a tree can stand between you and the
    // discord button. Walk away and they stay where you left them until you
    // press the key again.
    //
    // THE MOUSE IS TAKEN, exactly as the room took it, and for the same reason:
    // the buttons are picked by the CROSSHAIR -- see buttonUnderCrosshair -- and
    // the outer two sit well off centre, so a player who cannot turn their head
    // can only ever press the middle one.
    // -----------------------------------------------------------------------
    void setRoomOpen(bool on);

    // WHERE BUTTON b STANDS, and the one place that says so. The picker, the
    // publisher and the words above them all read this: three descriptions of
    // one object is the drift World::buttonAt was written to prevent, and the
    // panel moving into the world does not make that less true.
    Vec3 panelButtonAt(int b) const;
    // ...and where its word hangs: a hand's width above the button it names.
    Vec3 panelLabelMid(int b) const {
        return panelButtonAt(b) + panelUp_ * World::kBtnLabelRiseM;
    }


    // -----------------------------------------------------------------------
    // WHICH BUTTON THE PLAYER IS LOOKING AT, or -1.
    //
    // A ray against the buttons on a known plane, in host code -- there is no
    // reason to ask the acceleration structure about a handful of circles whose
    // centres this file already knows, and doing it here means the highlight
    // and the click cannot disagree about which one is under the cursor.
    // -----------------------------------------------------------------------
    int buttonUnderCrosshair() const;

    // -----------------------------------------------------------------------
    // THE ROOM'S PHYSICS, WHICH IS SIX PLANES AND THREE CYLINDERS.
    //
    // The walk collider reads the TERRAIN -- see walkWorld -- and the pause
    // room is not terrain: it is its own bottom-level structure at -4096, 2048,
    // where there is no chunk and never will be. So the collider finds nothing
    // under the player and they fall, for ever, out of the bottom of a sealed
    // box. Flight hid it; walking is what was asked for.
    //
    // A BOX IS TWO CORNERS, and that is nearly the whole of it. Applied AFTER
    // the player has moved, so the ordinary walk -- momentum, the head bob, the
    // crouch, the jump -- all still happen, and this only says where they stop.
    //
    // THE BUTTONS ARE SOLID TOO. They are balls standing two thirds proud of
    // the wall at chest height, so without this you can walk into the middle of
    // one and press it from inside, looking at the back of its far side.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // IS THE COLUMN AT (x, z) UNDER WATER?
    //
    // The three calls WaterField::rebuild makes, in the same order and with the
    // same meaning -- this is the engine's single definition of "wet", and every
    // creature that needs to know asks it the same way. A second definition is
    // how a bunny and a lily pad end up disagreeing about where a lake is.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // ...AND HOW HIGH THAT WATER STANDS, for anything that has to fly OVER it.
    //
    // wetColumnAt answers "is this a lake", which is all a walker or a spawn
    // site needs. A flyer needs the number: `ground` is the top of the SOLID
    // column, which in a lake is the BED, and a creature holding a metre over
    // that is a metre above the bottom of the lake. See Critters::flyFloor and
    // the ladybug that was reported swimming.
    //
    // Deliberately NOT -infinity on a dry column: the caller takes a max
    // against the ground and a real sentinel keeps that honest without needing
    // a second flag.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // IS THE GROUND HERE A BEACH?
    //
    // The surface material, asked the way the mesher asks it -- topMaterial of
    // the column's own height -- so this cannot disagree with what is drawn.
    // Both the single sand id and the four grains the device spreads it over,
    // because either can be the surface of a shore. See Bunnies::blocked.
    // -----------------------------------------------------------------------
    bool sandAt(float x, float z);

    float waterTopAt(float x, float z);

    bool wetColumnAt(float x, float z) {
        const int ci = int(std::floor(x / VOXEL_M)), cj = int(std::floor(z / VOXEL_M));
        TerrainMemo memo;
        const int line =
            world_.terrain.lakeLineAt(world_.terrain.wx(ci), world_.terrain.wx(cj), memo);
        if (line == VoxelTerrain::kNoWaterVox) return false;
        const int h = world_.terrain.heightVox(ci, cj, memo);
        return world_.terrain.wetColumn(ci, cj, h, line, memo);
    }

    // -----------------------------------------------------------------------
    // A LOOSE BODY, AS A SWING.
    //
    // The one place a DebrisHit becomes something the tools, the audio and the
    // log can all read -- so a felled tree answers every question they ask in
    // exactly the words a standing one does. What it is MADE of comes out of
    // the body (World::DebrisTakes) rather than out of its material id: a
    // boulder's grey is a palette entry and not mat::ROCK, so the material
    // could never have told anybody which tool to use.
    // -----------------------------------------------------------------------
    static Swing looseSwing(const DebrisHit &h, const Vec3 &eye, const Vec3 &dir);

    // -----------------------------------------------------------------------
    // THE DECK IS A FLOOR AND A FENCE.
    //
    // clampToRoom, asked of the other place that is not the world. The room is
    // a box and this is a plate, so it is the same function with the walls and
    // the ceiling taken out -- and one thing put in that the room gets for
    // free.
    //
    // THE FENCE, WHICH THE ROOM GETS FROM ITS WALLS. The deck has none, and it
    // has nothing underneath it either: one step in any direction is six
    // hundred metres of clear air and no ground at the bottom of it. So the rim
    // stops you. An eight metre deck is as far as walking round a model ever
    // goes, and flight is still there and still unclamped upwards for the view
    // from above.
    //
    // IT RUNS WHILE FLYING TOO. A body that can be flown through its own floor
    // is a body that can be left under the deck when flight goes off, which is
    // the one way back into the fall this exists to prevent.
    // -----------------------------------------------------------------------
    void clampToStage();

    // -- AND NOTHING CLAMPS THE PLAYER ANY MORE ---------------------------
    //
    // clampToRoom was here: six planes and three cylinders, the pause room's
    // whole physics, written because the walk collider reads the TERRAIN and
    // the room was a separate structure four kilometres from the nearest chunk
    // -- so without it the player fell out of the bottom of a sealed box.
    //
    // The panel stands in the wood now, on ground the walk already understands,
    // so there is nothing left to clamp to. YOU CAN WALK THROUGH THE BUTTONS,
    // deliberately: they are 50 cm of light at eye height in the middle of a
    // path, and a pause menu that can shove you off a ledge or wedge you
    // against a trunk would be a worse thing than one you can step through.

    // -----------------------------------------------------------------------
    // THE BUTTONS' OWN CLOCK.
    //
    // A LINEAR RAMP, NOT AN EXPONENTIAL EASE. Everything else that moves in
    // this engine is eased, because everything else is an animal or a camera
    // and those do not start instantly. A button is a piece of plastic under a
    // finger: it goes down at the speed the finger pushes it, and -- more to
    // the point -- an exponential never actually ARRIVES, so there would be no
    // frame that is the bottom of the travel to hang the action on.
    //
    // DOWN FAST AND BACK SLOWER. 80 ms down is about as long as a real switch
    // takes and short enough that the click still feels like the cause; the
    // spring back is twice that because nobody is pushing it any more.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // THE CRT POWER-OFF, AND THEN THE DOOR.
    //
    // ON THE WALL CLOCK, NOT THE SHOT CLOCK. Everything else in this frame is
    // fed the scaled dt so a scripted camera move and a live one agree; this
    // wants the real one, because it is a thing happening to the SCREEN rather
    // than to the world, and a paused or slowed game should still take exactly
    // as long to switch off.
    //
    // THE EXIT IS ONE FRAME LATE ON PURPOSE. shutdown is called when the ramp
    // has already been at 1 for a frame, so the fully black frame is presented
    // before the window goes -- otherwise the last thing on screen is the
    // second-to-last frame of the collapse, which is a bright dot.
    // -----------------------------------------------------------------------
    // -- RETURNS TRUE ONCE THE WINDOW IS GOING, AND THE CALLER MUST STOP ----
    //
    // (user 2026-09-20: "when hitting esc three times to exit the application,
    //  the game crashes.")
    //
    // SampleApp::shutdown does not unwind anything -- it sets mShouldTerminate
    // and calls mpWindow->shutdown() there and then. The rest of the frame
    // carried on afterwards: onFrameRender calls this at app_frame.inl:94 and
    // then runs World::update a sixty lines later, which drains the BLAS
    // compaction queue and reads back a post-build query on a device whose
    // window has just been torn down. That is the reported stack, exactly:
    //
    //   DXGI_ERROR_DEVICE_REMOVED
    //     RtAccelerationStructurePostBuildInfoPool::getElement
    //     World::finishCompact / drainCompactions / update
    //     ForestApp::onFrameRender   app_frame.inl:154
    //
    // Nothing between here and the end of that frame is safe once the window is
    // gone, so the frame has to END, not continue. Returning a bool is the
    // whole fix; the caller does the rest.
    bool tickQuit(float wallDt) {
        if (!quitting_) return false;
        // (quitT_ is SECONDS since the press now: the interface slides away first (kQuitHideS), then the collapse runs its
        //  kQuitFadeSec, then the black holds until the exit's tune has played to its end -- user 2026-11-19: "the closing
        //  tune didnt get to play all the way.. let it play the full tune" -- death.wav is 2.48 s)
        constexpr float kQuitHideS = 0.4f, kQuitEndS = 1.9f;   // (1.9, was 2.65 -- user 2026-11-19: "it stays open slightly too long.. it should close right when the tune ends": death.wav is 2.48 s but silent from 1.86 s)
        const bool wasDone = quitT_ >= kQuitEndS;
        quitT_ = minf(kQuitEndS, quitT_ + wallDt);
        tracer_.crt = clampf((quitT_ - kQuitHideS) / kQuitFadeSec, 0.0f, 1.0f);
        if (!wasDone) return false;
        askShutdown(quitExitCode());   // (0; 75 for the ESC panel's restart on a developer build -- quitExitCode)
        return true;
    }

    void tickButtons(float dt);

    // The three of them, where the panel put them. One call, so the press ramp
    // and the panel's pose cannot be handed over from two different places.
    // -----------------------------------------------------------------------
    // IT WALKS WITH YOU, AND IT DOES NOT TURN WITH YOU.
    //
    // (user 2026-09-17: "have the ui menu move with the players wasd movement,
    //  not the mouse movement. dont have the ui frozen in place like it
    //  currently is.")
    //
    // THE PANEL WAS PLACED ONCE, AT THE MOMENT IT OPENED, and then left in the
    // world -- a panel's width in front of wherever you happened to be standing
    // and facing. Walk away and you leave it behind; that is the "frozen in
    // place".
    //
    // TWO THINGS THAT SOUND LIKE ONE. Following the CAMERA would nail it to
    // the middle of the screen and it would swing every time the mouse moved,
    // which is the thing being asked against. Following the PLAYER moves it
    // with the body and leaves its facing alone: it keeps the heading it was
    // opened with (panelFlat_), so it stays put as you look around, and it
    // stays the same distance in front as you walk.
    //
    // THE HEADING IS NOT RE-TAKEN, ever, which is the whole point. Re-deriving
    // it from forward() here is exactly the mouse-follow that is not wanted --
    // and it would also spin the row of buttons through their own labels.
    // (2026-10-12 it followed the camera for a while, SHIFT pinning it -- then the user: "remove the hold shift mechanic
    //  when the esc menu is open. have it like it was before": the heading of the open, kept; the body followed)
    // ...WITH THE CAMERA, SHIFT TO LOOK ROUND (user 2026-10-12: "just make it where the player has to press shift to look
    // around again when in the esc menu"): the view's forward, right and up every frame, as the wings beside it -- SHIFT
    // held pins it (menusHeld), and then it keeps that facing and walks with the body
    void repositionPanel() {
        if (!menusHeld()) {
            panelFlat_ = panelInto_ = forward();
            panelUp_ = camUp();
            panelRight_ = normalize(cross(panelFlat_, panelUp_));   // forward x up: the player's right (setRoomOpen)
        }
        panelAt_ = player_.eyePosition() + panelFlat_ * kPanelReachM;
    }

    void publishPanel(bool show);

    // -- THE CRAFTING GRID (user 2026-10-12: "implement a new crafting mechanic. the crafting grid pops up
    //    when pressing e ... have 9 independent voxels appear aligned like a 3x3 grid. when the user hovers
    //    over one of the crafting grid voxels, have it hover like the esc menu hover. press e again to
    //    remove it") ----------------------------------------------------------------------------------
    // Pinned on open as the ESC panel is -- kCraftReachM ahead on the FLAT heading of that moment, a
    // little under the eye -- and it follows the body, never the mouse. Each cell is a block of 10 cm voxels,
    // kCraftPitchM apart (tone-map glass, Shared.slang kGlassCraft0); the crosshair picks a cell (a sphere on
    // its REST centre, as the panel's buttons are picked), and the one under it lifts and bobs as a
    // hovered ESC button does, with the same hover tick. Nothing crafts yet.
    // TWICE THE SIZE, MORE ROOM (user 2026-10-12: "make the grid 2x larger with more space between the voxels.
    // they are too compacted"): cells 45 cm apart centre to centre, the grid ~1 m across at 1.5 m -- twice the
    // angle it took. ...EACH CELL ONE GLASS VOXEL (same day, user: "only make the voxel 1x1 and not 2x2"; it
    // was a 2 x 2 x 2 block for a moment) -- kCraftCellVox
    // ...A 3 x 3 SQUARE (same day, user: "make the single gold voxels instead a 3x3 square" -- "I still want the
    // voxels a 3x3 square box like it was"): three across and three up, one deep, facing you; CLEAR glass
    static constexpr int kCraftCellVox = 3;
    // ...25% CLOSER (same day, user: "bring them closer by 25%"): 1.5 -> 1.125 m. ...THEN OUT TO THE ESC MENU'S
    // OWN DISTANCE (same day, user: "push the voxels further out from the player. match the distance of the esc
    // menu icons that are on the middle panel"): kPanelReachM, the spacing and the drop scaled with it so the
    // grid covers the view it did at 1.125 m (its 10 cm voxels smaller, as anything further away is)
    static constexpr float kCraftReachM = 3.35f;   // == kPanelReachM (app_window.inl)
    static constexpr float kCraftScale = kCraftReachM / 1.125f;
    // ...AND 50% CLOSER TOGETHER (same day, user: "bring the crafting empty voxels 50% closer together")
    static constexpr float kCraftPitchM = 0.5f * 0.45f * kCraftScale, kCraftPickM = 0.21f;
    // THE VOXEL BAR (see tickCraft): how far out, how far under the eye, how far apart, and its words' cell
    // (at the BOTTOM of the view, ~34 degrees under its middle -- at 21 the grid's bottom row, pinned in the
    //  world, came down onto it whenever you looked a little down)
    // ...AND 25% SMALLER ON SCREEN (user 2026-10-12: "decrease this voxel size by 25%" -- the bar's voxel): a voxel is
    // 10 cm whatever, so the bar stands a third further out, its spacing, drop and words scaled with it -- the same
    // place and the same words on screen, the voxels three quarters the size
    // ...AND 25% SMALLER AGAIN, AND LOWER (user 2026-10-25: "make the voxel at the bottom that represent the materials in
    // inventory... make it 25 smaller. then move it down a bit to the bottom of the screen. to allow for room for the
    // bottom row"): a third further out once more (4/3 -> 16/9; its words the same on screen), and ~38 degrees under the
    // view's middle instead of ~34 (drop 0.6 -> 0.7 of the reach) -- clear of a row under the tools (~23 degrees)
    static constexpr float kVoxBarFar = 16.0f / 9.0f;
    static constexpr float kVoxBarReachM = 0.9f * kVoxBarFar, kVoxBarDropM = 0.7f * kVoxBarFar,
                           kVoxBarPitchM = 0.24f * kVoxBarFar, kVoxBarCellM = 0.0045f * kVoxBarFar;
    static constexpr float kCraftHoverM = 0.10f;   // the lift: the panel's 8 cm
    bool craftOpen_ = false;
    bool craftShown_ = false;   // its voxel bar's words were written last frame (cleared once on close)
    Vec3 craftFlat_{0.0f, 0.0f, -1.0f}, craftRight_{1.0f, 0.0f, 0.0f};
    // -- THE SHOWCASE (user 2026-10-12: "instead of the 3x3 crafting grid. display the items instead. for example. show
    //    a pickaxe in front of the player, levitating, and rotating slowly. if they player has the right amount of
    //    bits. the player can press enter to select it, when it then goes in the inventory. do the same for all the
    //    tools and weapons. do the same for the meat too") -----------------------------------------------------------
    // One craftable at a time where the grid was, dead ahead, turning slowly in the air; the wheel steps through
    // them (craftItem_, sliding over by craftItemSlide_), the voxel bar under it shows what it costs, ENTER makes it
    // (craftMake) -- and without the bits it flashes red (craftDenyMs_). The recipes are kCraftables (app_room.cpp);
    // craftShow_ holds each one's flyer model, loaded at boot (loadCraftItems). The hammer is in the hand while it
    // is open; craftPrevTool_ is what goes back in it.
    struct CraftShow {
        int tool = -1, model = -1, sx = 0, sy = 0, sz = 0;
    };
    std::vector<CraftShow> craftShow_;
    int craftItem_ = 0;
    float craftItemSlide_ = 0.0f;
    double craftDenyMs_ = -1e9;   // when ENTER was refused (the red flash)
    int craftPrevTool_ = -1;
    int voxSaveTick_ = 0;
    // -- THE TORCH IN THE LEFT HAND (user 2026-10-12: "import the torch.vox to the player left hand. give the orange
    //    voxels the same properties as the spark voxel. only do this when its night and the player opens up the esc
    //    menu or the crafting menu") ---------------------------------------------------------------------------------
    // source/wip/technology/torch.vox's flame frames, each composed with its stick in one shared box, as world held
    // models (loaded in the kit block); tickTorch puts one in the left hand's slot (World::setOffHandInstance).
    std::vector<int> torchModels_;
    int torchSx_ = 0, torchSy_ = 0, torchSz_ = 0;
    int torchTool_ = -1;   // ...and the one carried in the right hand (loadTorch: a looping held tool, run.bat's kit)
    double torchClockMs_ = 0.0;
    bool torchWasOn_ = false;
    static constexpr double kTorchFrameMs = 1000.0 / 24.0;   // the flame's five frames at 24 a second (user 2026-10-13; was 8)
    // PLACED TORCHES (user 2026-10-30: "let me place the torch down by pressing right click on the terrain/environment. let
    // the player put it anywhere"): right click with the torch in hand sets one where the crosshair meets anything in reach
    // -- the ground, a rock, a log, the cabin, a cave -- standing up on a floor, leaned out from a wall with its foot in it.
    // The hand keeps its torch (the inventory has no other); the oldest goes out past kTorchSlots. WORLD metres, this
    // session only. `up`: the stick's axis, unit.
    // ...NOTHING FLOATS (user 2026-10-31: "if the player breaks away the terrain from the bottom of the torchs, then the
    // torches pop off the terrain and become a levitating floating object"): `held` the surface that held it when it was
    // set down (a floor's own height; under a wall torch's foot, the walk's ground then); dug out from under it, it FALLS
    // (upright, kGravity, `vy`) to whatever is below and stands there -- settlePlacedTorches
    struct PlacedTorch {
        double wx = 0.0, wz = 0.0;
        float y = 0.0f;
        Vec3 up{0.0f, 1.0f, 0.0f};
        float held = -1e30f, vy = 0.0f;
        bool falling = false;
        bool onGround = false;   // held by the TERRAIN (asked at its own point, walkGroundM -- the body's groundHeight takes
                                 // the highest of a 0.6 m footprint: a pit's rim held a thin torch up over its hole)
    };
    std::vector<PlacedTorch> torches_;
    std::vector<int> torchPropModels_;   // the torch's frames again as flyer models (props, not the hand's held models)
    int torchPropSx_ = 0, torchPropSy_ = 0, torchPropSz_ = 0, torchShown_ = 0, torchPropFrame_ = -1;
    static constexpr float kTorchLightGain = 0.5f;   // (the carried campfire's: a torch, not a fire)
    bool placeTorch();
    void settlePlacedTorches();             // a placed torch dug out from under falls (see PlacedTorch)
    int torchUnderCrosshair(float reachM) const;   // which placed torch the crosshair is on, or -1
    bool pickUpTorch();                     // LMB on a placed torch: it is taken back up (user 2026-10-31)
    void tickPlacedTorches();
    void publishPlacedTorchLights();
    // PLACED BARRELS (user 2026-11-02: "load both barrels into the game on run.bat. Put the 1 barrel on keybind 1 and the
    // 2 barrel on keybind 2 ... I can place the barrel down in the world. I can right click it to pick it back up"):
    // game/assets/decoration/barrel_1.vox (the Desktop barrel.vox's "1", 7x7x9) and barrel_2.vox (its "2", the small keg),
    // flyer models. [1] / [2] set
    // one down where the crosshair meets a floor, turned to face you; RMB on one takes it away. Not in the players'
    // build; [1] [2] deliberately left off the keybind list. WORLD metres, kept across launches since 2026-11-02 (saveBarrels). `foot`: its bottom, set on
    // the LOWEST ground under its footprint so no side of it floats (the uphill side sinks into a slope); dug out from
    // under, it falls as a placed torch does (settleBarrels).
    struct PlacedBarrel {
        double wx = 0.0, wz = 0.0;
        float y = 0.0f, yaw = 0.0f, vy = 0.0f;
        int kind = 0;
        bool falling = false;
        bool onGround = true;   // stood on the TERRAIN (else on a rock, a log, a cabin floor: it stays where it was put)
        double shakeMs = -1e9;   // when a left click shook it (clickBarrel -- tickBarrels wobbles it kBarrelShakeMs)
        // WHAT IT HOLDS (user 2026-11-02: "when left clicking on the barrel, what ever is hand goes into the barrel smoothly
        // ... then it should appear in the storage inventory. where the player can take it out by selecting"): kCraftables
        // index and how many -- saved with it (saveBarrels, by the item's name)
        std::vector<std::pair<int, int>> items;
    };
    // ...THE ONE ON ITS WAY IN (clickBarrel): from the hand to the barrel's top over kBarrelFlyMs, then gone into it -- drawn
    // in the barrels' last prop slot (kBarrelSlots - 1 barrels at most), counted in as it lands
    int barrelFlyItem_ = -1, barrelFlyTo_ = -1, barrelFlyCount_ = 0;
    double barrelFlyT0_ = -1e9;
    Vec3 barrelFlyFrom_{0.0f, 0.0f, 0.0f};
    static constexpr double kBarrelFlyMs = 630.0;   // (420 -> 630, user 2026-11-02: "50% slower")
    int barrelHolds(int barrel, int item) const;
    bool barrelTake();   // the storage's left click: the item in the middle back into the hand
    // A LEFT CLICK ON A BARREL OPENS IT (user 2026-11-02: "when left clicking the barrel, it should shake the barel once and
    // then a ui should pop out. make the ui look like the the crafting and inventory UIs ... left clicking the barrel again,
    // closes it" -- and the punch went through it into the cabin): it shakes, and kBarrelShakeMs later the inventory's own
    // showcase comes up over ITS contents (refreshInv); any left click while it is up puts it away
    int barrelOpen_ = -1;               // the barrel whose screen is up (or coming up), -1 none
    double barrelOpenAtMs_ = -1e9;      // when its screen comes up (after the shake)
    static constexpr double kBarrelShakeMs = 130.0;   // (260 -> 130, user 2026-11-02: "open up in half the time")
    bool clickBarrel();   // LEFT: the hand's item stored (only that -- user 2026-11-02)
    bool openBarrel();    // RIGHT: it shakes and its storage comes up
    void closeBarrel();
    std::vector<PlacedBarrel> barrels_;
    int barrelModel_[2] = {-1, -1};
    int barrelSx_[2] = {0, 0}, barrelSy_[2] = {0, 0}, barrelSz_[2] = {0, 0};
    int barrelShown_ = 0, barrelSettle_ = 0;   // (published again the frame after a change: World::place's motion)
    bool barrelDirty_ = false;
    double barrelOx_ = 0.0, barrelOz_ = 0.0;   // the origin they were last published under (a re-base republishes)
    void loadBarrels();
    bool placeBarrel(int kind);
    bool barrelSpot(int kind, PlacedBarrel *b, const char **why);   // where [1]/[2]/[B] would set one down (placeBarrel's)
    // [B] IS THE BARRELS' (user 2026-11-02: "remove the tall cabin from the keybind. only have the barrel on it. when
    // pressing b, there should be a hologram for the barrel, before placing it"): the wheel steps barrel 1 / 2, the
    // hologram stands exactly where Enter will set it (barrelSpot), on the grid
    int buildBarrel_ = 0;
    int buildBarrelSent_ = -1;   // (the barrel whose voxels the hologram holds)
    void updateBarrelHolo();
    // KEPT ACROSS LAUNCHES (user 2026-11-02: "when I log out and the barrel is still there, can you remeber its position ...
    // make sure it appears where it was placed when logged on"): %LOCALAPPDATA%\voxelbit-barrels-dev.txt, a line a barrel,
    // per map (place().name), on the datum it was saved on -- saveHouses' way; written on every set-down, pick-up, landing
    void saveBarrels() const;
    void loadPlacedBarrels();
    float barrelFootY(const WalkWorld &w, int kind, float x, float z) const;   // the lowest walk ground under its footprint
    int barrelUnderCrosshair(float reachM) const;
    bool pickUpBarrel();
    void tickBarrels();
    void loadTorch();
    void tickTorch(const V6Camera &cam, float dt);
    // -- THE FISHING ROD AND ITS LINE (user 2026-10-24: "retrieve fishing_rod.vox ... put it in the players hand. I want
    //    you to make the light yellow string bendy like the grass and foilage when swaying in the wind") ------------
    // The kit slot's model is the WHOLE rod (a drop, the F5 fist's shadow, the crafting showcase); the hand draws
    // rodPole_ -- the rod with the rows under its pole taken out -- and each of those rows (the string, the bobber, the
    // hook) is its own model in the same box, hung off the tip on a little rope (gravity, the Flow wind, the hand's bob
    // and swing) and translated smoothly where the rope has swung it, a row a slot (World::setLinePieceInstance).
    // A smooth sway, as the grass and the trees' ([[wind-sway-on-grid-rule]] superseded 10-05: SMOOTH only).
    int rodTool_ = -1, spearTool_ = -1;
    int rodPole_ = -1;
    // ...THE REEL'S CRANK TURNING (user 2026-10-25: "now theres a handle on the left side that animates. play that
    // animation when the player reels in"): fishing_rod.vox's keyframes, each split as rodPole_ is (frame 0 IS rodPole_);
    // rodCrank_ counts frames while the right button reels (kRodCrankFps); not reeling, it finishes its turn home to
    // frame 0 at the same pace (user 2026-10-25: "make sure when its reeled in, the reel handle resumes back to its
    // starting position") -- rodCrankAtMs_ is when the reeling last turned it
    std::vector<int> rodPoleFrames_;
    // THE HELD COMPASS WORKS (user 2026-10-25: "make the compass in game work. the red part should face toward north"):
    // compass.vox's needle positions, each a held model (compassModels_), and where each one's RED end points across
    // the dial in the file's x/y (compassRed_) -- heldDrawModel shows the one whose red end lies nearest north (world
    // -z) as the hand holds it this frame; compassAt_ the one shown (kept until another is clearly nearer)
    int compassTool_ = -1;
    std::vector<int> compassModels_;
    std::vector<std::pair<float, float>> compassRed_;
    mutable int compassAt_ = 0;
    // THE FLINT AND STEEL (user 2026-10-26: "load in flint and steel into the game along with the animations" -- "when the
    // user holds right click, the flint and steel should play through its animations"): flint_steel.vox's frames, each a
    // held model (flintFrames_, flintSteelFrames); while the right button is held with it in hand (flintStriking_, read
    // with the rod's buttons) heldDrawModel steps through them from flintStrikeAtMs_, kFlintFrameMs a frame, round and
    // round; let go, the first. Its orange spark wears the sparks' own material (campfireFlameIsSpark)
    int flintTool_ = -1;
    std::vector<int> flintFrames_;
    bool flintStriking_ = false;
    double flintStrikeAtMs_ = 0.0;
    static constexpr double kFlintFrameMs = 1000.0 / 24.0;   // 24 fps (user 2026-10-26: "play the flint and steel at 24 fps")
    // ...ITS MOVING PIECES, frame by frame (flintSteelFrames' `parts`), the frame on show (heldDrawModel) and the one
    // before -- a change between them hands the tracer each piece's box and step (Tracer::setHeldPart, user 2026-10-26:
    // "apply motion vectors to prevent ghosting when the flint and steel is animating")
    std::vector<std::array<float, 14>> flintParts_;
    mutable int flintShown_ = -1;
    int flintPrevShown_ = -1;
    // ...and its SPARK per frame: the orange voxel's middle in object space (voxels: x, height, depth), w 1 when it is out
    std::vector<std::array<float, 4>> flintSparkAt_;
    int flintEmberFrame_ = -1;   // the strike CYCLE the last falling embers were thrown on (publishHeldFlintLight; -1 none yet)
    float rodCrank_ = 0.0f;
    double rodCrankAtMs_ = -1e9;
    // ...AND THE OTHER WAY ON THE CAST (user 2026-10-25: "when the player ... lets go to launch the string, have the reel
    // lever animation go the opposite way, vs when it reels in the fish"): the line paying out turns it back a frame a
    // metre; -1 then, and the crank goes home backward too
    int rodCrankDir_ = 1;
    static constexpr float kRodCrankFps = 16.0f;   // 8 frames a turn: two turns a second
    std::vector<int> rodRows_;        // model per line row, top (under the tip) first
    std::vector<float> rodRowY_;      // ...the row's height in the box (file z), for its rest place
    float rodLineX_ = 0.5f, rodLineZ_ = 0.5f;   // the line's column across and deep, the voxel's middle
    // ...HOW MANY OF THE ROWS ARE STRING (user 2026-10-24: "the white voxels and the red voxel on the fishing rod need
    // to be sturdy, it was just the string voxels"): the creams from the tip down bend; the bobber and the hook below
    // them are one rigid weight on the string's end
    int rodStringN_ = 0;
    // p, q, tipWas: round the anchor o (see tickRodLine), not in the world's own numbers
    struct RodRope { Vec3 p[kLinePieceInstances + 1], q[kLinePieceInstances + 1], tipWas{0, 0, 0}, o{0, 0, 0}; int n = 0; bool on = false; float acc = 0.0f; };
    static constexpr float kRodAnchorM = 16.0f;   // the tip this far from the rope's anchor: re-anchored
    static constexpr float kRodStepS = 1.0f / 120.0f;   // the rope's one step length (see tickRodLine's fixed step)
    // -- THE CAST (user 2026-10-24: "let the player hold right click on the fishing rod to cast it back. the longer the
    //    player holds the further the string goes ... then the player reels in by holding left click") --------------
    // 0 the line hangs; 1 drawn back (the cast button held: rodChargeS_ the hold); 2 the line is out -- the bobber flew
    // off the tip, line paying out behind it to rodCastMaxM_ (by the hold), landed on the ground or floating; the reel
    // button reels it in at kRodReelMps until it hangs again. The buttons are read in processInput (rodCastBtn_ /
    // rodReelBtn_): the LEFT casts, the RIGHT reels (user 2026-10-24: "actually make it to hold down left click to
    // flint the fishing rod. make reeling in holding right click" -- it was right to cast, left to reel).
    int rodCast_ = 0;
    float rodChargeS_ = 0.0f, rodCharge_ = 0.0f, rodFlickS_ = 0.0f, rodLineM_ = 0.0f, rodCastMaxM_ = 0.0f;
    bool rodLanded_ = false, rodWet_ = false, rodCastBtn_ = false, rodReelBtn_ = false;
    int rodPiecesWas_ = 0;   // line slots drawn last frame (the rest hidden once)
    // -- CATCHING (user 2026-10-24: "build catching" + "add an indication that fish has been caught") ---------------
    // The bobber floating on a lake, a while later the nearest fish (LakeLife::lureFish) swims up under it and noses
    // it (the float twitching), then BITES -- the float pulled under, a splash, the line taut and the tip pulled down
    // (rodPull_) -- and holding the reel inside kRodBiteS sets the hook; hooked it fights, running line off the reel;
    // reeled all the way in, it is LANDED: the pick-up sound, and it drops off the hook at the tip WHOLE, in its own
    // colours (World::shatterFlyer's whole), picked up as the meat is. Too slow, or reeling before the bite: it bolts.
    // rodFish_: 0 waiting (rodFishS_ to the next look), 1 a fish coming, 2 nibbling (rodFishS_ to the bite), 3 the
    // bite (rodFishS_ left to hook it), 4 hooked, 5 landed -- hanging on the line (rodFishS_ to its absorb)
    int rodFish_ = 0, rodFishIdx_ = -1;
    float rodFishS_ = 0.0f, rodDip_ = 0.0f;
    bool rodReeledIn_ = false;   // (set where the line comes all the way in: a hooked fish is landed, not lost)
    uint32_t rodRng_ = 0x9e3779b9u;
    // the bite's window to set the hook (user 2026-10-24: "keep the window to reel in at 5 seconds"; was 1.2)
    static constexpr float kRodLureM = 30.0f, kRodBiteS = 5.0f;
    // NO WORDS ON THE SCREEN (user 2026-10-24: "instead of the text ... have the string line pull. remove the ... text"):
    // a bite and a hooked fish PULL -- rodPull_ 0..1, the line taut from the tip, the tip dipped toward it, the end run
    // off with (tickRodLine)
    float rodPull_ = 0.0f, rodPullSm_ = 0.0f, rodDipSm_ = 0.0f, rodReelSm_ = 0.0f;
    float rodReelInS_ = 0.0f;                        // the line held at its shortest, reeling (see kRodReelDoneS)
    static constexpr float kRodReelDoneS = 0.4f;    // ...this long and it is in, wherever the float has got to   // (...the pull and the float's dip, eased)
    static constexpr float kRodFishRunMps = 1.2f;   // how fast a fish on the line swims off with the float
    static constexpr float kRodTautMps = 20.0f;     // ...and how fast its bite takes up the slack
    static constexpr float kRodLandedS = 3.0f;      // a landed fish hangs on the line this long, then is absorbed
    void rodLandFish();
    void tickRodFish(float dt, const Vec3 &bobber);
    void rodFishLost(const char *why);
    static constexpr float kRodChargeS = 1.2f;    // a full draw: the longest cast
    // the line out: a tap .. a full draw -- THREE TIMES what it was (user 2026-10-24: "I need the fishing rod string go
    // 3x the current distance when the string gets launched"; was 3 .. 28)
    // ...AND THREE TIMES AGAIN (user 2026-10-24: "yea make it go 3x the distance more"; was 9 .. 84)
    // ...AND THEN HALF OF THAT (user 2026-10-24: "make the fishing rod line in half when flung out": a full draw had
    // landed 57 m out; was 27 .. 252)
    // ...AND HALF AGAIN (user 2026-10-24: "also reduce the length of the flug string in half again"; was 13.5 .. 126)
    static constexpr float kRodCastMinM = 6.75f, kRodCastMaxM = 63.0f;
    // ...and the throw: with the paid-out line weightless in the air (kFlyW), 1.732 landed a full draw 57 m out (3.0
    // flew it ~240 m); each half of the range is sqrt(1/2) the speed -- a range goes as the speed squared: 1.2247, then
    // 0.866 (~14 m)
    static constexpr float kRodThrowGain = 0.866f;
    static constexpr int kRodMaxNodes = 400;       // the rope's points at most (the drawing fills 10 cm voxels between)
    static constexpr float kRodReelMps = 16.0f;    // (user 2026-10-24: "make reeling in 4x faster"; was 4)
    float surfaceAt(float x, float z, bool *wet) const;   // the ground's top or a lake's, whichever is higher
    // -- THE SPEAR THROWN (user 2026-10-24: "hold down the right mouse button to bring the spear back to throw, then
    //    when the players releases, the spear flies") -- the v1 web game's: cocked over the shoulder in kSpearWindS, a
    //    release past kSpearMinS throws it at SPEAR_V = 0.62 of the arrow's speed x (0.55 + 0.45 of the wind-up), lift by
    //    the wind-up; it leaves the hand and is picked up where it lands (Arrows::launchSpear)
    float spearCockS_ = 0.0f;
    double spearThrowAtMs_ = -1e9;   // when the last spear left the hand (the third person's throw -- PlayerBody::poseSpear)
    static constexpr float kSpearWindS = 0.32f, kSpearMinS = 0.09f;
    bool throwSpear(float windup);
    // THE KIT'S .vox FILES, READ AGAIN WHEN THEY CHANGE (user 2026-10-24: "reload the vox files. located here:
    // C:\voxelbit\game\assets\stone_tools"): each stone_tools model's file time, checked once a second -- an edit in
    // MagicaVoxel shows in the hand without a relaunch (reloadStoneTools)
    std::vector<long long> stoneVoxStamp_;
    double stoneVoxCheckMs_ = -1e18;
    void reloadStoneTools();
    RodRope rodRope_;
    bool rodLineWas_ = false;
    // THE OPENING KIT IS THE ROD (in hand) AND THE SPEAR on run.bat and developer.bat -- any launch that is not
    // player.bat and not headless -- unless --rod-kit / --no-rod-kit says otherwise (see Options::rodKit)
    // ...NOTHING BY DEFAULT NOW (user 2026-10-31: "spawn me with nothing"): run.bat / developer.bat open with the bare arm
    // alone, as a player's build does; --rod-kit still hands the kit over (a test's)
    bool rodKit() const { return opt_.rodKit >= 0 ? opt_.rodKit == 1 : false; }
    void loadRod();
    void giveRodKit();
    // the right hand's model this frame: the pole alone while the line is drawn beside it
    int heldDrawModel(const float *xf = nullptr) const;   // xf: the transform it is drawn with (the compass's needle)
    void tickRodLine(const V6Camera &cam, const HeldXform &hx, const HeldXform &fist, bool firstPerson, bool inFist,
                     float dt);
    // PLACED CAMPFIRES (user 2026-10-13: "make it placeable with the flame animating"): right click with the campfire in
    // hand sets it on the ground under the crosshair (and uses it up); each burns through the user's ten flame frames.
    // In WORLD metres, so a moved origin keeps them where they were. This session only.
    // steak: a raw steak laid on it (user 2026-10-15) -- drawn by campfireCookModels_ instead
    // steakAtMs: when it went on (simMs_) -- kSteakCookMs later it comes off cooked
    struct Campfire { double wx = 0.0, wz = 0.0; float y = 0.0f; int turn = 0; bool steak = false; double steakAtMs = 0.0; };
    static constexpr double kSteakCookMs = 10000.0;   // (user 2026-10-15: "after the raw steak has been on the fire for 10 seconds")
    std::vector<Campfire> campfires_;
    std::vector<int> campfireModels_;   // base + flame frame f, one flyer model each
    // ...AND THE SAME FRAMES WITH A RAW STEAK ON (user 2026-10-15: "right click the campfire while holding my raw
    // steak ... the flames stay underneath, but show up on the edges of the raw steak"): the steak baked in flat a
    // little way up the flame, the flame over it taken out and its tips flickering up round the steak's rim
    std::vector<int> campfireCookModels_;
    int campfireUnderCrosshair(float reachM) const;   // which placed campfire the crosshair is on, or -1
    bool placeSteakOnFire();    // RMB with a steak in hand, on a campfire
    bool pickUpCampfire();      // LMB on a campfire: it (and a steak on it) back into the kit
    bool rmbUsed_ = false;      // this RMB press went on a campfire -- it does not bite the next steak too
    int campSx_ = 0, campSy_ = 0, campSz_ = 0, campShown_ = 0, campFrame_ = -1;
    static constexpr double kCampFrameMs = 1000.0 / 24.0;   // the ten frames at 24 a second (user 2026-10-15)
    // ...a steak on it, slower: its rim of flame flickers frame to frame (user 2026-10-15: "slow down the campfire
    // animation when the raw steak is ontop of the campfire, its too fast")
    static constexpr double kCampCookFrameMs = 1000.0 / 10.0;
    void loadCampfires();
    // ...AND EACH ONE A LIGHT (user 2026-10-15: "the campfire is still not emmissive"): the spark material only draws
    // bright -- what lights the ground is the bulb list, as the torch and the embers do it (publishSparkLights)
    static constexpr float kCampLightGain = 1.0f;   // against the ember's 0.20: a fire, not a fleck
    static constexpr float kCampLightReachM = 60.0f;
    void publishCampfireLights();
    // ...and the one in your hand lights the way the torch does (user 2026-10-15: "glowing in the hand")
    static constexpr float kCampHeldLightGain = 0.5f;
    void publishHeldCampfireLight(const HeldXform &hx, bool drawn);
    void publishHeldFlintLight(const HeldXform &hx, bool drawn);   // the flint and steel's spark, a bulb (ui/app_room.cpp)
    // THE LIFE'S EYES AT NIGHT (see kNightEyeSlots): a glowing cube each, green (behaviourMtl(4), an emitter) or the
    // wolves' red (the ember's); hidden by day
    int nightEyeModel_[2] = {-1, -1};   // green, red
    bool nightEyesShown_ = false;
    void loadNightEyes();
    void tickNightEyes();
    bool placeCampfire();
    void tickCampfires();
    // THE WHEAT THE SEEDS GROW INTO (user 2026-10-17: "have the seeds grow into wheat after 60 seconds"): a seed in a bed
    // ClipGround::kGrowSec becomes a plant standing on its column -- the held wheat's own generator, kCropModels of
    // them so a bed is not three copies -- drawn in kCropSlots. LMB harvests one: one wheat and one seed, as a wild patch
    // pays. In WORLD metres; kept with the world (saveWorld "h").
    // wild: one of the WILD PATCHES (tickWild) -- not saved, its key in wildTaken_ once harvested this session
    struct Crop { double wx = 0.0, wz = 0.0; float y = 0.0f; int model = 0, turn = 0; bool wild = false; uint64_t key = 0; };
    // -- WILD WHEAT (user 2026-10-17: "can you have wheat grow randomly around the environment. have them bundled together
    //    created small patches of carying amounts of wheat") -------------------------------------------------------------
    // On a kWildCellM lattice of WORLD metres, a cell holds a patch with chance kWildChance: 3..14 plants clustered within
    // a metre or three of a hashed middle -- the same patch every time the place is walked back into. Within kWildR of
    // you they stand (as crops, crops_' wild ones, up to kWildCap), on dry, level ground clear of trunks and boulders, and
    // leave past kWildR + 15 m. A harvested one stays gone for the session (wildTaken_). The vegetation-from-lidar rule
    // does not cover this: wheat is not in the survey, and the ask is a scatter.
    static constexpr double kWildCellM = 40.0;
    // ...OUT TO kWildR 150 m, NEAREST FIRST (user 2026-10-21: "I saw the wheat appear right in front of me. expand its
    // render distance to match the reeds"): it was 70 m, and the cells were taken corner to corner until kWildCap -- a
    // patch beside you could wait for its turn while far ones held the cap. (~110 plants stand within 150 m: the cap
    // and kCropSlots have room.)
    static constexpr float kWildChance = 0.30f, kWildR = 150.0f;
    static constexpr int kWildCap = 260;
    std::unordered_set<uint64_t> wildTaken_;
    double wildAtMs_ = -1e18, wildCx_ = 1e18, wildCz_ = 1e18;
    void tickWild();
    static constexpr int kCropModels = 4;
    std::vector<Crop> crops_;
    // ...TWICE AS TALL (user 2026-10-17: "double the height of the wheat"): plWheat's 9 rows each drawn twice, 1.8 m --
    // cropVox_ keeps the voxels (harvestCrop builds the crumbling body from them); cropModel_ the whole plant (its
    // colours for that body, its box for the crosshair), cropBand_ the kCropBands bands it is drawn in (the sway)
    VoxModel cropVox_[kCropModels];
    int cropModel_[kCropModels] = {-1, -1, -1, -1};
    int cropSx_[kCropModels] = {}, cropSy_[kCropModels] = {}, cropSz_[kCropModels] = {};
    int cropBand_[kCropModels][kCropBands] = {}, cropBandZ0_[kCropModels][kCropBands] = {}, cropBandH_[kCropModels][kCropBands] = {};
    int cropBandSx_[kCropModels][kCropBands] = {}, cropBandSy_[kCropModels][kCropBands] = {}, cropBandSz_[kCropModels][kCropBands] = {};
    double cropClock_ = 0.0;   // the sway's own clock (s)
    bool cropSwayed_ = false;  // last frame drew them bent (tickCrops)
    int cropShown_ = 0;
    bool cropDirty_ = true;
    double cropOx_ = 0.0, cropOz_ = 0.0;   // the origin they were last drawn against
    std::vector<Vec3> cropsGrown_;
    void loadCrops();
    void tickCrops(bool growAll = false);
    int cropUnderCrosshair(float reachM) const;
    bool harvestCrop();   // LMB on a grown plant
    bool cutReed();       // ...and on a reed or cattail bed in the shallows: it crumbles into wheat (TreeStream::cutReed)
    bool breakLilyPad();  // ...and on a lily pad: it crumbles into foliage (LakeLife::breakPad)
    bool cropNear(const Vec3 &at, float rM) const;   // a plant standing within rM of a LOCAL point (a bed being sown)
    // THE HENS' EGGS (user 2026-10-17: "program the chickens to lay eggs, then after 60 seconds the eggs hatch into
    // chicks"): Bunnies::laidEggs hands one over where a hen laid it (layEgg); kEggHatchMs later it hatches -- a chick
    // out of it (Bunnies::hatchChick), the egg gone. A small cream egg, drawn in kEggSlots. In WORLD metres; this session.
    // A COUPLE'S HEARTS (user 2026-10-17: "when they are close together, create a procediral generated hearts out of
    // voxels"): Bunnies::coupleHearts hands one over a buck and his doe; it rises kHeartRiseMps for kHeartLifeMs,
    // swaying, turned to face you, and is gone. A 5 x 5 voxel heart, red with a pink highlight, in kHeartSlots.
    struct Heart { Vec3 at; double bornMs = 0.0; float phase = 0.0f; };
    static constexpr double kHeartLifeMs = 2400.0;
    static constexpr float kHeartRiseMps = 0.55f;
    std::vector<Heart> hearts_;
    int heartModel_ = -1, heartSx_ = 0, heartSy_ = 0, heartSz_ = 0, heartShown_ = 0;
    // THE CARROTS (user 2026-10-20) -- TreeStream's patches (enableCarrots); a RIGHT click pulls one up (and picks up a forest-floor apple, 2026-11-21) -- pickCarrot
    bool pickCarrot();
    void loadHearts();
    void addHeart(const Vec3 &at);   // LOCAL, from Bunnies::coupleHearts after its update
    void tickHearts();
    // THE HOSTILE BEES (user 2026-10-17: "import the hostile bee mechanc from v1.6"): an angry bee flies at your FACE
    // (it held station at your feet, player_.pos), and its sting is taken off your health as a bite is
    Vec3 beeTarget() const { return player_.eyePosition() - Vec3(0.0f, 0.15f, 0.0f); }
    void beeStings() {
        const int n = bees_.stingsThisTick();
        if (n <= 0) return;
        vitals_.hurt(n * kBeeStingDmg, "the bees stung you");
        toolSfx_.lifeHit();
        std::printf("v2: stung by %d bee(s) (-%d of 20)\n", n, n * kBeeStingDmg);
        std::fflush(stdout);
    }
    struct Egg { double wx = 0.0, wz = 0.0; float y = 0.0f; double laidMs = 0.0; int turn = 0; };
    static constexpr double kEggHatchMs = 60000.0;
    std::vector<Egg> eggs_;
    int eggModel_ = -1, eggSx_ = 0, eggSy_ = 0, eggSz_ = 0, eggShown_ = 0;
    bool eggDirty_ = true;
    double eggOx_ = 0.0, eggOz_ = 0.0;
    void loadEggs();
    void layEgg(const Vec3 &at);   // LOCAL
    void tickEggs(bool hatchAll = false);
    void loadCraftItems();
    bool craftMake();   // true when the item was made
    void cycleCraftItem(int dir);
    void cycleCraftRow(int dir, bool wrap);   // shift + wheel (up/down, stops at the ends), right click (round)
    std::string craftWhere() const;           // "row R, <item>" -- the console's /craftmake reply (tests)
    void craftMoveKey();                      // [caps] over the menus: lift the selected item / put it down (2026-10-28)
    void loadVoxMem();
    void saveVoxMem() const;
    float craftClock_ = 0.0f;
    void setCraftOpen(bool on);
    // THE INVENTORY (user 2026-10-25: "put the crafting key on x and the inventory menu on e. the inventory menu matches
    // the crafting menu. it starts out empty, but as the player gathers items it should start feeling the 3x3 grid menu.
    // all of the controls of the inventory menu should match the crafting menu"): the crafting showcase in a second mode
    // -- the same grid, wheel, shift + wheel and right click -- holding only what the hand carries (refreshInv), three
    // to a row in the order they are listed; a left click takes the one in the middle into the hand
    bool invMode_ = false;
    bool xWheeled_ = false;   // the wheel turned while X was down (X + the wheel: the day's speed -- not a tap)
    void openShowcase(bool inventory);   // X / E: open it in that mode, switch to it, or put it away
    void refreshInv();
    bool carriedItem(int c) const;   // the inventory holds kCraftables[c] (its tool carried, a stack with something on it)
    void cycleHandInRow(int d);   // the wheel in the hand: round the inventory row the held item is on
    void invTake();
    void showcaseHand();   // the hammer over the crafting, the feather over the inventory
    void tickCraft(float dt);

    // 0 pliers = quit, 1 hammer = back to the wood, 2 pencil = the Discord
    // server, 3 wrench = settings.
    // -----------------------------------------------------------------------
    // SWITCH THE TUBE OFF, AND LET tickQuit CLOSE THE DOOR.
    //
    // Not shutdown(0). The window would be gone on the same frame the press
    // landed, and the last thing anybody saw would be a button halfway down --
    // which is the same complaint the press animation was added to fix, one
    // level further in.
    //
    // ONE FUNCTION BECAUSE THERE ARE TWO WAYS OUT AND THEY MUST NOT DIFFER:
    // the red button on the wall, and the third ESC. A quit that collapsed the
    // picture when pressed with the mouse and blinked out when pressed with the
    // keyboard would read as a bug in whichever one you found second.
    //
    // IDEMPOTENT. ESC held down, or pressed again while the picture is going,
    // must not restart the collapse from full brightness.
    // -----------------------------------------------------------------------
    void beginQuit() {
        if (quitting_) return;
        quitT_ = 0.0f;
        quitting_ = true;
        // THE WAY OUT HAS ITS SOUND (user 2026-11-19: "on exit play this sound: UI Retro 8 Bit Reverb Game Try Again"):
        // death.wav is that very file, at its level -- tickQuit holds the black until it has rung out
        toolSfx_.died();
        // ...AND THE PANEL GOES FIRST (the same day: "have the ui dissapear first, and the the closing animation plays"):
        // it slides away (no close sound -- the exit's is playing), and tickQuit starts the collapse after it
        closeCapPanelQuiet();
    }
    void closeCapPanelQuiet();   // (app_capture.cpp: setCapPanelOpen(false) without its sound)
    // ...AND THE WAY BACK IN (the ESC panel's RESTART -- user 2026-12-07: "it restarts the game and loads the person right
    // back where he left off"): beginQuit's whole way out, then the game again where you are (ui/app_gui.cpp)
    void beginRestart();
    int quitExitCode();   // what tickQuit exits with: 0, or 75 -- a developer build's restart (its launcher comes back)

    void pressButton(int b);

    // -----------------------------------------------------------------------
    // THE GREEN BUTTON PUTS THE PANEL AWAY, and that is the whole of it.
    //
    // IT USED TO BE A JOURNEY. The room stood four kilometres off the wood, so
    // "back" was a teleport, and a teleport is only safe once the chunks it
    // lands in exist. The press therefore armed a WAIT -- the button held at
    // the bottom of its travel, the word over it changed to "loading",
    // tickRoomExit letting the player out on the first frame chunkAt(woodPos_)
    // was true with nothing missing and nothing in flight, and a 15 s giveup so
    // a stalled streamer could not be a room with no door. That was written
    // for a real fault: ESC in the first seconds of a launch, or out of the
    // asset deck, used to drop the player into an empty grey hole.
    //
    // THERE IS NOWHERE TO COME BACK FROM NOW. The panel hangs in the wood the
    // player never left, on chunks they were standing in a moment ago, so the
    // wait would wait on nothing -- and worse than nothing: woodPos_ is now
    // only ever the ASSET DECK's saved spot, so a panel opened by somebody who
    // has not visited the deck would test the ORIGIN, find no chunk there, and
    // sit on "loading" for the full fifteen seconds before letting go.
    //
    // THE DECK'S DOOR IS UNCHANGED and still teleports on the frame it is
    // pressed -- leaveStage never had this wait, it borrowed the room's by
    // being reachable through it. If an empty ring is ever seen stepping off
    // the deck, the wait belongs THERE, keyed on the position leaveStage is
    // about to restore, and the shape of it is in this note.
    // -----------------------------------------------------------------------
    // -- ...AND IT PUTS THE CURSOR BACK IN THE GAME ---------------------
    //
    // (user 2026-09-22: "if the user clicks the green sphere to go back,
    //  make the cursor back in the game vs 1 esc".)
    //
    // setRoomOpen(false) RESTORES the capture to whatever it was before the
    // panel opened, and coming down the ESC ladder that is the LOOSE cursor:
    // press 1 frees the mouse, press 2 opens the panel, so captureBeforeRoom_
    // is false and "back" handed the pointer straight back. The player was
    // returned to the wood and then had to CLICK it before they could look
    // around -- which is press 1's state, not the game's. A button whose word
    // is "back" means back in the game, not back one rung.
    //
    // ESC IS DELIBERATELY NOT CHANGED. Closing the panel with the key is the
    // key undoing what the key did, and it should land where the keyboard left
    // off; this is the one path with a word on it promising otherwise. That is
    // also why this lives in leaveRoom rather than in setRoomOpen -- the green
    // button is leaveRoom's only caller, so the seam is already exactly the
    // one press being described.
    //
    // AFTER setRoomOpen, NOT BEFORE. The close is what runs the
    // setCapture(false) being overridden here, so taking the cursor first
    // would simply be handed back again a line later. setCapture(true) also
    // resets escRung_ to 0 -- see setCapture -- so the next ESC frees the
    // mouse instead of landing on a rung the player never climbed.
    //
    // AND THE CLICK THAT RETURNS IS NOT A SWING. tickButtons fires the action
    // 80 ms into the travel, so the mouse button is usually still DOWN when
    // this runs, and the swing is polled on `lmb && swingArmed_ && looking_`
    // with NO pause-panel gate (see app_capture.inl) -- so handing looking_
    // back with the button held lands an axe blow on the wood the panel was
    // standing in. Disarmed exactly as the two click-to-capture sites in
    // app_input.inl do it; app_capture.inl re-arms on the first frame the
    // button is seen up, so the next real click still swings.
    void leaveRoom() {
        setRoomOpen(false);
        setCapture(true);
        swingArmed_ = false;
    }

    // THE ONE PLACE THE LINK LIVES. docs/discord-integration.md is where it
    // came from; the browser is the shell's business, not ours.
    void openDiscord() const {
#if defined(_WIN32)
        ShellExecuteA(nullptr, "open", "https://discord.gg/AtW5fWZtSG", nullptr, nullptr,
                      SW_SHOWNORMAL);
#endif
        std::printf("  room     opening https://discord.gg/AtW5fWZtSG\n");
        std::fflush(stdout);
    }

