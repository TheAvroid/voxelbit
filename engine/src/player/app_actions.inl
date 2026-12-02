// app_actions.inl
//
// Lifted out of app.h. This file is #included INSIDE the body of ForestApp, at
// exactly the point the code used to sit, so the preprocessor sees the same
// text in the same order -- member declaration order, layout and init order are
// unchanged. It is not a standalone header and has no include guard.
//
// Contents: planting, firing, killing, tilling, picking, breaking
// -----------------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // WHAT THE TWO BARS DID THIS FRAME.
    //
    // (user 2026-09-19: "import the damage/hunger mechanics from v1 into v2".)
    //
    // Vitals cannot reach the particle system or the world, so it COUNTS the
    // points it spent and this spends them -- see the note at the top of
    // player/vitals.h. Called once a frame, straight after Vitals::tick.
    // -----------------------------------------------------------------------
    void drainVitals();

    // THE WOOD'S STARTING KIT -- the stone axe and the hunting rifle; what a
    // death keeps and a respawn hands back.
    bool kitTool(int i) const {
        if (i < 0 || i >= held_.count() || world_.levelOn()) return false;   // the arcade has its own
        // (--kit NAMES -- physics.bat, user 2026-11-26: "spawn the player with an axe and hunting rifle": those tools alone)
        if (!opt_.kitNames.empty()) {
            const std::string nm = held_.tool(i).name ? held_.tool(i).name : "";
            if (nm.empty()) return false;
            size_t a = 0;
            while (a <= opt_.kitNames.size()) {
                size_t b = opt_.kitNames.find(',', a);
                if (b == std::string::npos) b = opt_.kitNames.size();
                size_t s = a, e = b;
                while (s < e && opt_.kitNames[s] == ' ') ++s;
                while (e > s && opt_.kitNames[e - 1] == ' ') --e;
                std::string want = opt_.kitNames.substr(s, e - s);
                for (char &c : want) if (c == '_') c = ' ';   // (stone_axe = "stone axe": no quotes through a launcher)
                if (want == nm) return true;
                a = b + 1;
            }
            return false;
        }
        // (...AND THE FISHING ROD -- user 2026-11-18: "give the player a fishing rod on spawn... keep it in inventory even
        //  on death like the other items": --start-kit's third, handed back on every respawn as the axe and rifle are)
        // (...THE STONE PICK, NOT THE AXE -- user 2026-11-24: "dont have the player spawn with an axe... the axe is on the
        //  table in the cabin... only the fishing rod and hunting rifle should be the inventory... also add the stone
        //  pickaxe": the bare hand in front, the rod, the rifle and the pick in the wheel)
        // (...AND THE OAR -- user 2026-11-28: "find my ore.vox file and add it to the player model and inventory": the
        //  canoe's paddle, source/wip/technology/ore.vox, kept as the rest are)
        // (...THE STONE AXE INSTEAD OF THE PICK -- user 2026-11-28: "instead of the pick in my inventory give me a stone axe";
        //  supersedes 11-24's "only the fishing rod and hunting rifle ... also add the stone pickaxe")
        return i == huntTool_ || i == rodTool_ || std::string(held_.tool(i).name) == "stone axe" ||
               std::string(held_.tool(i).name) == "oar";
    }

    void publishLife();

    // `each`, if given, runs after every 1/60 s tick (tests: the arrows in life).
    void warmLife(const Vec3 &at, int seconds, const std::function<void()> &each = nullptr);

    // -----------------------------------------------------------------------
    // PUT A SEED IN THE GROUND UNDER THE CROSSHAIR.
    //
    // (user 2026-09-14: "have it where the player can right click tilled land
    // with seeds to place down seeds. however if there is no water present, the
    // tilled land goes back to dirt/grass like it does currently.")
    //
    // WHAT PLANTING ACTUALLY IS HERE: the till's revert is CANCELLED. Turned
    // earth grows back over after kTillSec "since nothing was ever planted in
    // it" -- v1's own words for its own rule -- so the whole of "something has
    // been planted in it" is that the clock stops. Nothing new is drawn, no
    // second kind of voxel exists, and there is no crop system behind this.
    //
    // AND ONLY IF THERE IS WATER. That is the second half of the ask and it is
    // what makes a seed bed a PLACE rather than a thing you do anywhere: a bed
    // out of reach of water is turned earth with a seed in it, and turned earth
    // grows back. So a dry planting costs you the seed and the bed reverts on
    // its own clock, exactly as it does now.
    //
    // THE SEED IS SPENT EITHER WAY, which is deliberate. Refusing to plant
    // without water would need the rule explained in the moment -- there is no
    // UI here to explain it in -- and "I planted it and it did not take" is a
    // thing a player can see happen and learn from.
    // -----------------------------------------------------------------------
    bool plantSeed();

    // IS THERE WATER WITHIN REACH OF THIS BED. A ring search rather than a
    // square, and it stops at the first wet column -- the answer is a bool and
    // the nearest one is not more true than any other.
    bool waterWithin(const Vec3 &at, float reachM);

    // -----------------------------------------------------------------------
    // A SHAFT FINDS SOMETHING ALIVE -- v1's one-shot bow.
    //
    // The same consequences a killing blow has, in the same order, and reached
    // through the same two calls -- so an arrow cannot drift away from what an
    // axe does. What it does NOT share is the reach test: a melee swing asks
    // what is under the crosshair within 5.3 m, and an arrow is simply WHERE IT
    // HAS FLOWN TO.
    //
    // ...WHICH IS A SEGMENT AND NOT A POINT (user 2026-09-19: "Im shooting an
    // arrow and its hitting the life but its not registering"). `from` is where
    // the shaft was at the last integration step and `p` is where this one puts
    // it; what it passed through in between is what it hit. See LifeHits::along
    // and the note over Arrows::LifeF.
    // -----------------------------------------------------------------------
    // -1 missed; -2 hit and killed (the shaft drops); else the slot it now stands in.
    // `certain`: a round, not a shaft -- it kills whatever it hits, however
    // many arrows or blows that animal would take (user 2026-09-29: "make the
    // rifle kill all of life in 1 hit").
    int arrowKill(const Vec3 &from, const Vec3 &p, bool certain = false, int shots = 1);   // shots: the arrow's draw (bowShots)
    // RIDING A HORSE (user 2026-10-20) -- see rideClick in player/app_actions.cpp
    bool rideClick();        // the right button's press: off the horse you are on, or onto the one you aim at
    bool rideMount(int i);   // ...onto marcher i (a horse) -- rideClick's, and /ride's
    void dismountHorse();    // ...set down beside it
    void tickRide(float dt); // each frame: the horse under you, where you are going
    Vec3 rideSeatShift() const;   // the saddle as the horse stands less over your feet (its pitch on a slope)
    Vec3 rideViewShift(float dt); // ...plus the eased mount / dismount: added to the eye and the body each frame
    Vec3 rideShift_{0.0f, 0.0f, 0.0f};   // this frame's rideViewShift (app_capture), the body's too (app_frame)
    Vec3 rideMove(bool w, bool s, bool a, bool d, float dt);   // the keys on a horse: the reins, not the look

    // -----------------------------------------------------------------------
    // A SHAFT TAKES A CHIP OUT OF WHAT IT HIT -- v1's arrowChop.
    //
    // (user 2026-09-15: "have arrow take out tiny peices of material. v1 did
    // this. the peice should be as big as the knife chunk as seen in v1".)
    //
    // HOW BIG IS "THE KNIFE CHUNK". v1 measures a bite as a COUNT of voxels
    // lifted out of a sphere, and the knife's is
    //
    //     max(4, round(chopBite * KNIFE_BITE * KNIFE_SCALE))
    //         = max(4, round(30 * 0.5 * 0.5)) = 8 voxels
    //
    // (v1's own arrow takes ARROW_CHOP_BITE = 10, so the user's "as big as the
    // knife chunk" is asking for slightly less than v1's arrow, not for a
    // different order of thing.)
    //
    // THIS ENGINE HAS NO BITE COUNT -- a carve here is the whole sphere -- so
    // the size is set by the RADIUS, and the radius had to be MEASURED rather
    // than worked out. The arithmetic says a radius-1 sphere is the 7 cells
    // within one of the centre, which looked like the answer; the engine says
    //
    //     radius 1   3 voxels     radius 2   5 voxels     kDigRadiusVox 3   113
    //
    // because the sphere is centred on the voxel the shaft went INTO, which is
    // at the surface -- so a good half of it is the air the arrow flew through,
    // and how much of the rest is stone depends on how square-on it struck.
    // Radius 2 is what actually lands nearest v1's eight.
    //
    // AGAINST THE SWING'S 113, which is the ratio that matters: an axe takes
    // twenty times this out of the same boulder. A shaft chips; it does not
    // dig, and there is no radius here that could be mistaken for one.
    //
    // NOTHING ALIVE IS CARVED, which is v1's rule stated the same way ("a
    // creature in the way cancels the chop outright") and here it is free --
    // Arrows only records an impact for a shaft that struck the WORLD, because
    // one that struck an animal took the kill branch and never reached this.
    // -----------------------------------------------------------------------
    static constexpr int kArrowChipVox = 2;
    // -- ...AND A BULLET'S HOLE IS ONE VOXEL SMALLER --------------------
    //
    // (user 2026-09-17: "I want you decrease the sphere of the bullet impact
    //  by 1 voxel.")
    //
    // ITS OWN CONSTANT, DERIVED FROM THE ARROW'S rather than written as a 1.
    // The two impacts are the same mechanism through the same function -- see
    // arrowChip's chipVox -- and the only thing that differs is how big the
    // bite is, so saying that in the constant keeps the relationship visible:
    // move the arrow and the round follows it down.
    //
    // A RADIUS, SO THE SPHERE LOSES A VOXEL IN EVERY DIRECTION. carveLevel
    // keeps `dx*dx + dy*dy + dz*dz <= r*r`, so 2 -> 1 takes the hole from 33
    // voxels to 7 and its width from five voxels across to three.
    // ...THE ARROW'S OWN SIZE AGAIN (user 2026-11-19: "the rifle bullets dont seem to be taking chunks out of the
    // environment.. fix this"): 7 voxels -- three across -- was a scrape on the streamed ground, not a chunk; 2 is the
    // arrow's 33 (five across), and the hunting rifle's twice that
    static constexpr int kBulletChipVox = kArrowChipVox;

    // -----------------------------------------------------------------------
    // ONE ROUND, FROM THE MUZZLE, STRAIGHT DOWN THE AIM.
    //
    // (user 2026-09-17: "create a 1 voxel bullet when it shoots ... the bullet
    // should appear at the tip of the gun and travel straight.")
    //
    // WHERE IT COMES FROM AND WHERE IT GOES ARE TWO DIFFERENT ANSWERS, and
    // that is deliberate rather than sloppy. The round is BORN at the barrel,
    // because a tracer that starts in the middle of your face is the thing the
    // ask is about -- but it travels along the AIM, not along the barrel's own
    // axis, because the barrel is 70 cm to the right of the eye and sways with
    // the walk. Firing down the barrel's axis would put the shots wherever the
    // bob had left the gun that frame, which is not a weapon anybody can use.
    // Every FPS ever made does exactly this and for exactly this reason.
    //
    // THE MUZZLE IS ASKED OF THE HAND, not reconstructed here -- see
    // HeldItem::muzzle, which finds the far end of the model through the pose
    // that is actually on screen this frame, recoil included. If the hand
    // cannot answer (no camera yet, tool hidden) the round leaves from the eye,
    // which is invisible rather than wrong.
    // -----------------------------------------------------------------------
    // IS THE GUN THE THING IN THE HAND RIGHT NOW.
    //
    // Four conditions and every one of them is load-bearing: the art loaded,
    // the kit is built, the wheel is pointed at it, and it has not been stowed
    // at the level's door. Written once here because three callers want it --
    // the trigger, the swing it suppresses, and [R] -- and three copies of a
    // four-term condition is how one of them ends up a term short.
    // -----------------------------------------------------------------------
    bool rifleInHand() const {
        return rifleTool_ >= 0 && held_.ready() && held_.selected() == rifleTool_ &&
               held_.carrying();
    }

    // -----------------------------------------------------------------------
    // IS THERE A GUN IN THE HAND AT ALL -- either of them.
    //
    // (user 2026-09-18: "import the pistol asset into the fps mode. put it in
    // the inventory".)
    //
    // NOT THE SAME QUESTION AS rifleInHand, AND CONFLATING THEM WOULD FIRE THE
    // WRONG WEAPON. What the rifle's slot decides is what the TRIGGER does --
    // it spends the rifle's magazine, kicks the rifle's recoil and draws the
    // rifle's ammo count. What THIS decides is only what the left button must
    // NOT do, which is swing.
    //
    // A GUN DOES NOT SWING, and that is the whole of why this exists. Every
    // other tool in the kit spends the left button on the swing curve and the
    // bite HeldItem::update times off it, so a pistol that was not named here
    // would be swung at the map like an axe and would carve nuketown with its
    // grip. The rifle has had that exclusion since it learned to fire; the
    // pistol needs it from the moment it is holdable, which is now.
    // -----------------------------------------------------------------------
    bool pistolInHand() const {
        return pistolTool_ >= 0 && held_.ready() && held_.selected() == pistolTool_ &&
               held_.carrying();
    }
    // -----------------------------------------------------------------------
    // WHICH GUN IS IN THE HAND, as a kit slot, or -1 for none.
    //
    // (user 2026-09-18: "left clicking the pistol is not fireing bullets. fix
    // that.")
    //
    // THE TRIGGER USED TO ASK rifleInHand() AND THAT IS WHY. Everything below
    // this line -- the magazine, the cyclic rate, the reload, the badge -- was
    // written against one gun and named after it, so the pistol arrived holding
    // a model and nothing else. It is one question now and the four small
    // lookups under it are the only places either gun is named.
    //
    // NOT AN ENUM AND NOT A TABLE. There are two guns; a `Guns[]` indexed by a
    // second id would have to be kept in step with the kit slots that already
    // identify them, and a slot IS the identity here -- it is what the wheel,
    // the badge, standInLevel and snapshotKit all key on.
    // -----------------------------------------------------------------------
    int heldGun() const {
        if (rifleInHand()) return rifleTool_;
        if (pistolInHand()) return pistolTool_;
        if (huntTool_ >= 0 && held_.ready() && held_.selected() == huntTool_ && held_.carrying())
            return huntTool_;
        return -1;
    }
    bool holdingGun() const { return heldGun() >= 0; }
    bool isGun(int tool) const {
        return tool >= 0 && (tool == rifleTool_ || tool == pistolTool_ || tool == huntTool_);
    }
    int gunMagOf(int tool) const {
        return tool == pistolTool_ ? kPistolMag : tool == huntTool_ ? kHuntMag : kRifleMag;
    }
    int gunAmmoOf(int tool) const {
        return tool == pistolTool_ ? pistolAmmo_ : tool == huntTool_ ? huntAmmo_ : rifleAmmo_;
    }
    void setGunAmmo(int tool, int n) {
        if (tool == pistolTool_) pistolAmmo_ = n;
        else if (tool == huntTool_) huntAmmo_ = n;
        else if (tool == rifleTool_) rifleAmmo_ = n;
    }
    // HOW OFTEN IT MAY GO OFF. See kPistolIntervalMs for why they differ.
    double gunIntervalOf(int tool) const {
        return tool == pistolTool_ ? kPistolIntervalMs : tool == huntTool_ ? kHuntIntervalMs : kBulletIntervalMs;
    }

    // -----------------------------------------------------------------------
    // PUT A FRESH MAGAZINE IN. Returns true if a cycle actually started.
    //
    // (user 2026-09-18: "so also implement a reload function while you are at
    // it. reload with r.")
    //
    // THE ROUNDS ARRIVE AT THE END, NOT HERE -- see the reloadDone() poll in
    // onFrameRender. A magazine that filled the moment the key was pressed
    // would let a player tap [R] between two shots and never run dry, which is
    // the animation being decorative rather than being the cost.
    //
    // A FULL GUN DOES NOTHING. Not a no-op for tidiness: without it, [R] on a
    // full magazine is 1800 ms of standing there with the gun unable to fire,
    // and the player's own keypress is the last thing they would suspect.
    // -----------------------------------------------------------------------
    bool reloadGun();

    // Returns true if a round actually left the barrel -- false on an empty or
    // busy gun, which is what the trigger and the scripted burst both need to
    // know before they report a shot that never happened.
    bool fireGun();

    // AIMING IN ZOOMS THE VIEW 25% (user 2026-10-11: "when the user aims in, zoom in the camera
    // by 25%"): the lens the frame and the muzzle both use -- fov_ magnified by up to kAdsZoom
    // with the gun's own sight blend (HeldItem::adsAmount), on a held gun only
    static constexpr float kAdsZoom = 1.25f;
    float adsZoom() const { return heldGun() >= 0 ? 1.0f + (kAdsZoom - 1.0f) * held_.adsAmount() : 1.0f; }
    float viewFov() const {
        const float z = adsZoom() * ((cinema_ && !cineRig_) ? gCineLens : 1.0f);   // (the cinema's lens -- gCineLens)
        if (z == 1.0f) return fov_;
        return minf(150.0f, 2.0f * std::atan(std::tan(fov_ * 0.5f * PI / 180.0f) / z) * 180.0f / PI);
    }

    // `chipVox` is the bite's radius in voxels. It is a PARAMETER and not
    // kArrowChipVox because a bullet's hole is smaller than an arrow's -- see
    // kBulletChipVox -- and everything else about the two impacts is the same,
    // which is the whole reason a rifle round comes through the arrow's door.
    // -----------------------------------------------------------------------
    // EVERY BURNING FLECK IN THE WORLD, AS A LIGHT.
    //
    // (user 2026-09-17: "can you make the spark voxel emit volumetric light
    //  like the lightbulbs? this would effect the gun bullet and the spark
    //  animation. but they use the same voxel anyway.")
    //
    // AND THEY DO USE THE SAME VOXEL, which is why this is one function rather
    // than two: a rifle tracer IS a spark (Bullets::useModel takes the spark
    // model, so a round costs no model, no material and no palette entry), and
    // the sparks a blow throws are the same material again. One list covers
    // both because there was only ever one thing.
    //
    // WHAT A SPARK WAS BEFORE THIS: an emissive material and nothing else. A
    // voxel wearing it draws at its own radiance -- and only on a camera ray
    // (`depth == 0` in Trace.cs.slang) -- so it was a bright fleck on the
    // screen that lit neither the room it was in nor the air it was flying
    // through. Both halves of that are what the ask names.
    //
    // THE SAME LIST THE LAMPS ARE IN, and that is the whole design. V6Params::
    // bulbs is the engine's point-light array; sampleBulbSplit already picks
    // the nearest entry per shading point and spends ONE shadow ray on it, so
    // an ember costs nothing per pixel that a pendant did not already cost.
    // The fog march reads the same array for the volumetric half.
    //
    // A GAIN PER LIGHT, because an ember is not a 60 W bulb. bulbs[].w was
    // already being written as a constant 1.0f, so it was free to become this
    // and a lamp's behaviour is unchanged by construction.
    //
    // THE COLOUR IS SHARED AND IN THE LEVEL IT IS THE LAMP'S. There is one
    // bulbRadiance for the whole array, so where a map has pendants the sparks
    // borrow their warm white instead of the ember's amber. That is a real
    // approximation and it is the right one to make: a muzzle flash reading as
    // warm white in a lit room is not something anybody can see, and the
    // alternative is a second light array with a second shadow ray for four
    // voxels that live 0.4 s. In the WOOD there are no pendants, so the array
    // is all sparks and it gets the ember's own colour.
    //
    // NEAREST FIRST, AND THE LAMPS KEEP THEIR PLACES. kBulbSlots is twelve and
    // a map can want more pendants than that already, so the embers take a few
    // slots off the END and only when there are embers to put there -- a room
    // does not lose a lamp because nobody is shooting.
    // -----------------------------------------------------------------------
    static constexpr int kSparkLightSlots = 3;
    // An ember against a lamp, as a fraction of bulbRadiance. A spark is a
    // 10 cm fleck and a pendant lights a room; a fifth is enough to throw a
    // visible pool on the wall beside a burst without the flash reading as a
    // second ceiling light.
    static constexpr float kSparkLightGain = 0.20f;

    void publishSparkLights();

    // A SHOT FRUIT COMES OFF THE BRANCH.
    //
    // (user 2026-09-17: "import the apple/oranges pick up mechanic".)
    //
    // THE PICK ALONE IS HALF A MECHANIC. kFruitReachM is an arm and a stretch,
    // and collectPerches puts anchors above a third of a crown's height -- so
    // the fruit on a young oak is reachable and the fruit on a giant one is
    // eight metres up. Without this, most of the crop is scenery.
    //
    // ASKED AT THE IMPACT, NOT ALONG THE FLIGHT. A fruit is walkThrough, so a
    // round passes through it and only reports where it finally hit -- which in
    // a crown is the wood a hand's width behind the apple, because an anchor is
    // a cell with wood directly above it. So a short probe backwards down the
    // shaft from the impact finds the fruit that was in the way.
    //
    // IT DROPS WHERE IT HUNG, with a bearing off the fruit -- the same payout
    // the hand pick makes, because it is the same event with a longer arm.
    bool shootFruit(const Vec3 &at, const Vec3 &dir);

    // How far back down the shaft a round looks for the fruit it just went
    // through. A fruit is 0.4 m and the anchor puts wood right behind it, so
    // most of a metre covers the gap at any angle of entry.
    static constexpr float kFruitShotBackM = 0.8f;

    // -----------------------------------------------------------------------
    // [G] -- THE WORLD AGAIN, AND YOU SOMEWHERE NEW IN IT.
    //
    // A NAMED FUNCTION RATHER THAN A KEY HANDLER'S BODY, so --refresh-frame
    // can drive it. A fix for a reported bug that nothing can run is a fix
    // nobody has seen work.
    // -----------------------------------------------------------------------
    // -- ...AND NOT EVERY REBUILD IS A RESPAWN -------------------------
    //
    // (user 2026-09-20: "turning on snow teleports the player. prevent
    //  this.")
    //
    // TWO THINGS WERE FUSED IN HERE and only one of them belongs to a
    // setting. [G] means "give me a new world AND put me somewhere in it" --
    // that is the whole of the 2026-09-17 ask the block below records. The
    // snow toggle needs the first half and nothing else: it changes what the
    // ground is MADE of, so every resident chunk has to be re-meshed, but the
    // player asked to see snow where they are standing, not to be moved to a
    // glade somewhere else.
    //
    // `respawn` is the split. With it false the world is rebuilt around the
    // position you already hold and placeOnGround re-seats you on the new
    // surface -- which is not a no-op and must not be skipped: snow RAISES
    // the column (see VoxelTerrain::snowDepthAt), so a player left at their
    // old y would be standing inside it.
    void refreshWorld(bool respawn = true);

    void arrowChip(const Vec3 &at, const Vec3 &dir, int chipVox = kArrowChipVox);

    // -----------------------------------------------------------------------
    // A CARCASS LEAVES ONE STEAK -- v1's dropMeat.
    //
    // (user 2026-09-14: "then lastly, have life drop a raw steak".)
    //
    // AN ORDINARY DROP, which is v1's own choice and its own words: "lands as
    // an ordinary drop, so it hovers, spins and can be picked up like anything
    // else". Nothing about meat needs a second kind of object -- the wheat and
    // the seeds already come off the world this way.
    //
    // AT THE ANIMAL, which for a fish means ON THE WATER. v1 special-cases that
    // and says why: every other kill drops at the ground height of the column,
    // and for a fish that is the SEABED, so the meat would sink out of sight
    // under however many voxels it was swimming in -- "the one drop the player
    // cannot walk to is the one they have to swim down for". Drops::spill takes
    // a world point and the body it came off was AT the surface it died at, so
    // handing it the animal's own position is that rule for free.
    // -----------------------------------------------------------------------
    void dropMeatAt(const Vec3 &at, int count = 1);

    // -----------------------------------------------------------------------
    // WHAT IS IN THIS BAND SLOT, WITH THE ONE THING THE TABLE CANNOT KNOW.
    //
    // render/lifehit.h answers from the band's LAYOUT, which is exact for every
    // population but one: the six marchers share a run and which one a slot
    // holds is a property of the marcher, not of the slot. A worm and a skunk
    // are neighbours in it, and one of them leaves a carcass.
    // -----------------------------------------------------------------------
    LifeKind lifeKindAt(int slot) const;

    // -----------------------------------------------------------------------
    // ...AND WHICH POPULATION OWNS IT.
    //
    // The same switch shape as nearestLife, and it exists for the same reason:
    // the one thing a band slot cannot tell you is which container the animal
    // standing in it came out of. Six classes, one line each.
    // -----------------------------------------------------------------------
    bool killLifeAt(int slot);

    // -----------------------------------------------------------------------
    // A BLOW ON A LIVING THING -- v1's hitCreature, with v2's consequences.
    //
    // Returns whether the swing landed on an animal at all, which is what
    // spends it. Everything below the split is what v1 does in the same order:
    // the sparks and the flash on EVERY blow, wounding or fatal, and the
    // carcass, the poof and the meat only on the one that kills.
    //
    // THE AXE KILLS OUTRIGHT, which is v1's rule for its own axe: "the axe is
    // the killing tool and ignores this entirely". Everything else -- a pick, a
    // shovel, a hoe, an empty hand -- wears the animal down over three, and the
    // frail species die to anything in one.
    // -----------------------------------------------------------------------
    bool strikeLife();
    // -- THE SPIDER WEBS (user 2026-10-13, TreeStream::enableWebs) -----------
    // tickWebs once a frame after the trees' update: the webs round you gathered every 15 frames (kSpiderSeeM), and
    // their spiders walked (tickSpiders: the user's spider.vox, still, along the threads, kSpiderMax at most). strikeWeb
    // on a swing's impact: a web under the crosshair, nearer than what the swing hit, within the swing's reach, BREAKS
    // (breakWebAt -- one blow, into a felled tree's pieces that come to you as string) and spends the blow.
    void tickWebs();
    void tickSpiders(float dt);
    bool strikeWeb();
    // ...and a fist's or a tool's blow on the foliage or a flower in front of what it struck (TreeStream::cutPlant, 2026-11-23)
    bool strikePlant();
    // a flower-layer plant along the ray, nearer than what `sw` met (within `within` when it met nothing): `sw` becomes the
    // bite on it, as a bush's (TreeStream::plantAlong) -- true when it did
    bool plantSwing(const Vec3 &from, const Vec3 &dir, float within, Swing *sw);
    // A ROUND OR AN ARROW THROUGH A WEB breaks it as a blow does (user 2026-11-21: "when shooting the spider web with a
    // rifle... it does nothing.. a chunk should break off") -- the flight's segment a..b; the round flies on
    void breakWebsAlong(const Vec3 &a, const Vec3 &b);
    void breakWebAt(size_t q);

    // -----------------------------------------------------------------------
    // TURN THE EARTH UNDER THE CROSSHAIR -- v1'S hoeTill, AS A SWING.
    //
    // True when a column actually turned, which is the caller's signal that the
    // blow is spent. False is ordinary: a hoe swung at rock, at a beach, at the
    // sky, or at ground it has already been over does nothing at all and says
    // so, and the swing then falls through to the wheat and to the ordinary
    // bite chain exactly as if this had not been asked.
    //
    // THE GROUND, NOT A MODEL. v1 marches its own ray here rather than reusing
    // the chop; this reuses `lastSwing_`, which has already resolved the trunks
    // and the boulders against the terrain on distance -- so a hoe swung at a
    // rock standing in a field turns nothing, which is right, instead of
    // tilling the dirt behind it.
    // -----------------------------------------------------------------------
    bool tillGround();

    // -----------------------------------------------------------------------
    // CUT THE WHEAT UNDER THE CROSSHAIR, AND DROP WHAT IT WAS MADE OF.
    //
    // True when a plant actually broke -- which is the caller's signal that the
    // swing is spent and the ground behind it must be left alone.
    //
    // THE BLADE RAY, NOT lastSwing_.material. A blade is not solid (see
    // bladeRay), so the ordinary swing goes straight through a field and lands
    // on the dirt -- its material is the SOIL, every time, and asking it about
    // wheat would never be true. The second march is what finds the plant, and
    // it is bounded by however far the first one got, so wheat on the far side
    // of a boulder is not cut through the boulder.
    //
    // WHEAT ONLY, not every blade. isBlade covers the green ramps too and
    // mowing the lawn is not what was asked for; isWheat is the straw, in
    // either wood.
    //
    // ONE OF EACH, AND THEY LAND APART. The two drops leave on opposite
    // bearings from the stalk -- "one a piece", and two items spilling onto the
    // same square read as one.
    // -----------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // TAKE THE APPLE YOU ARE LOOKING AT.
    //
    // (user 2026-09-17: "import the apple/oranges pick up mechanic. so they
    //  need to be a handheld now.")
    //
    // THE BROWSER ENGINE'S MECHANIC, ON v2's BUTTON. There it is the right
    // button, because that is its generic "pick up the small thing you are
    // looking at" -- the same one that lifts a cone, a stick or a field stone.
    // v2 has no such verb: the right button is already the bow's draw, the
    // rifle's sights and now a bite, and all three are exclusive claims on it.
    // The LEFT button is v2's "do the thing in front of you", the wheat is
    // already picked with it, and a plant does not care what you brought -- so
    // an apple is taken the same way.
    //
    // IT PAYS OUT AS A DROP, not straight into the hand. That is the wheat's
    // arrangement and it is the right one: the flight, the sound, the walk-over
    // pickup and the stacking are all addressed by a kit index and already
    // exist, and an apple that appeared in your fist would be the only thing in
    // the game that does.
    //
    // REACH, NOT RANGE. kFruitReachM is what an arm plus a stretch covers. Most
    // of a crown's crop hangs well above that -- collectPerches puts anchors
    // above a third of the model's height -- so the low fruit is what you can
    // take by hand, which is also true of an actual orchard.
    // -----------------------------------------------------------------------
    // 4.5 -> 8.0 (user 2026-09-17: "have the apples and oranges be able to be
    // picked up"). The mechanic worked and almost nothing was in range of it:
    // collectPerches puts anchors above a third of a crown's height, so on a
    // young oak the crop hangs at 3.7 m and on a giant at eight. Measured, the
    // first --food-test aimed at a fruit 6.13 m up and correctly reported
    // NOTHING IN REACH -- a true answer about a fruit nobody could ever have
    // taken by hand.
    //
    // IT IS A PICK, NOT AN ARM. The browser engine's is a look-at pick at
    // interaction range and never claimed to be a reach; calling this one a
    // reach is what made 4.5 m sound defensible. Eight metres covers the crop
    // on everything but the giants, and those are what shootFruit is for.
    static constexpr float kFruitReachM = 8.0f;

    bool pickFruit();

    // -- [B] BUILD MODE: WHERE THE HOLOGRAM STANDS THIS FRAME ------------------
    //
    // Where the crosshair meets the GROUND, out to 80 m (the terrain's own
    // height, so trees and grass do not catch it), and never so near that the
    // player would be standing inside it -- its middle stays half a footprint
    // and two metres out along the view. Looking at the sky it sits 15 m ahead.
    // buildCorner_ is then exactly what Enter puts down (placeHouse), and the
    // tracer draws the model there, see-through.
    void updateBuildHolo();
    // The cottage, loaded on --build-mode only (run.bat): one flyer model with its voxels kept
    void loadBuildHouse();
    // Where its corner stands with its middle over (x, z): on the LOWEST ground under the footprint, its foot
    // kStructureFootVox into it (nothing floats), raised by the wheel
    Vec3 houseCornerAt(float x, float z);
    void placeHouse();
    bool undoHouse();   // Ctrl+Z: the newest one away; false when there is none
    bool redoHouse();   // Ctrl+Shift+Z: the last one undone back up (user 2026-11-02); false when there is none
    void tickHouses();  // their slots, re-published when one comes or goes
    // The placed ones within reachM of the player, as building colliders (Solid::interior) -- see walkWorld
    void houseSolids(std::vector<Solid> *out, float reachM, const Vec3 *at = nullptr);   // (round `at`, else the player)
    // the feet on a placed [B] cabin's own voxels -- its floors, stairs, deck (the footfalls' wood, and no grass under it)
    bool houseUnderfoot(const Vec3 &at) const;

    bool breakWheat();

    // Is a body standing here inside a trunk? The arrival check -- gathered at
    // the SPOT rather than at the player, for the reason teleportTo carries.
    bool trunkAt(float x, float z);

