// app_zombie.inl
//
// Lifted out of app.h's way: #included INSIDE the body of ForestApp (world/app_ground.inl, after app_bot.inl). Not a
// standalone header and has no include guard. The bodies are in player/app_zombie.cpp.
//
// Contents: THE ZOMBIES (user 2026-11-13: "can you create another npc that uses the same build as the character but can
// you texture it too look like a zombie. then give it the same behaviors as a zombie. have it walk towards the player
// and attack the player. let me spawn in a zombie with /zombie. put the zombie on the fps.bat map" + "also give the
// zombie zombie sounds")
// -----------------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // EACH IS THE PLAYER'S OWN PARTS, AS THE BOT IS: his walk a `Player` (the step, the slope, the walls), his body a copy
    // of zombieBody_ (PlayerBody::asZombie -- the player's man turned rotten, zombify) posed by the walk clip with the
    // zombie's shamble over it (poseZombie: leaning in, head lolled, arms out in front). He shambles straight at you,
    // side-stepping what blocks him, and within reach CLAWS you -- a swipe that lands kZombieClawHitFrac through it if you
    // are still in reach. Your rounds hurt him (the shooter's damage by range, a headshot double); dead, he breaks into
    // meat as you do. He groans as he comes, snarls as he swipes, cries out when shot and when he dies (sound/zombie/).
    //
    // /zombie         one more, in front of you (kZombieMax at once -- the oldest goes for a new one past that)
    // /zombie clear   every one gone
    // --zombie        (fps.bat) one walks in from the far end of the map a moment after you arrive, and another comes
    //                 back kZombieRespawnMs after each time you kill him
    //                 ...AND MORE AS TIME GOES ON (user 2026-11-13: "can you also progressively spawn more zombies as
    //                 time goes on"): one more of the map's own every kZombieWaveMs, up to kZombieMax
    // EVERY ONE CRAWLS OUT OF THE GROUND (user 2026-11-13: "can you have the zombies spawn by crawling out of the
    // ground"): he starts kZombieRiseDepthM under his feet and climbs up through it over kZombieRiseMs, his arms
    // clawing up (PlayerBody::poseZombie's rise), dust coming off the hole (Particles::groundDust), a groan as he
    // breaks through -- the ground hides what is still under it. Rising, he neither walks nor claws; only what is out
    // of the ground can be shot.
    // -----------------------------------------------------------------------
    struct Zombie {
        bool on = false;
        bool resident = false;            // --zombie's: back at the far end after he dies (a /zombie one is gone)
        bool round = false;               // one of /zombie's rounds (counted when he dies; never back)
        Player walker;                    // his feet
        Vec3 facing{0.0f, 0.0f, 1.0f};
        std::vector<Solid> solids;        // his walk's walls, refilled every step (zombieWalkWorld)
        float hp = 100.0f;
        float pace = 0.25f;               // of the player's walk (~1.2 m/s) -- each his own
        double clawT0 = -1.0;             // his swipe started then (-1: none)...
        bool clawLanded = false;          // ...and its blow has been judged
        double nextClawMs = 0.0;
        double deadUntilMs = -1.0;        // dead (meat) until then -- a resident comes back; else he is gone then
        double groanAtMs = 0.0;           // his next groan
        double bornMs = 0.0;              // (the oldest goes first when they are all up)
        Vec3 checkAt{0.0f, 0.0f, 0.0f};   // headway (the side step round what blocks him)
        double checkMs = 0.0;
        int stuck = 0;
        double sideUntilMs = 0.0;
        float sideSign = 1.0f;
        Vec3 lastSpawn{0.0f, -1e9f, 0.0f};
        double riseT0 = -1.0;             // climbing out of the ground since then (-1: out)...
        double dustAtMs = 0.0;            // ...the next puff of dust off the hole
        PlayerBody body;                  // a copy of zombieBody_ in his own kPlayerBodySlots (asPeer)
    };
    // THE WAY TO YOU, ROUND THE WALLS (user 2026-11-14: "improve the ai pathfinding of the zombies. they just walk into
    // walls towards the player"): in a level, a grid over the map you are in -- kNavCellVox voxels a cell, each the
    // HIGHEST column top in it (a wall anywhere in the cell makes it the wall) -- two cells joined when their heights are
    // a step apart or less. From your cell, every cell's walking distance to you (a flow field, Dijkstra); each zombie
    // walks down it, aiming at the farthest cell along it he can walk to straight (round the corners, not into them).
    // Cells beside a wall cost more, so they keep off the faces. The heights are read again every kNavHeightsMs (a wall
    // shot through opens a way), the distances whenever you change cell or kNavDistMs passes. The same grid picks where
    // they climb out: open floor, room round it, that can reach you (zombieSpawnSpot).
    struct ZombieNav {
        bool ok = false;
        int x0 = 0, z0 = 0, nx = 0, nz = 0;   // the map's corner (voxels) and its size (cells)
        int floorH = 0;                       // the commonest cell height (voxels): the ground
        std::vector<int16_t> h;               // each cell's height, voxels over the level's base
        std::vector<uint8_t> wall;            // a cell beside a wall (a neighbour more than a step off)
        std::vector<float> dist;              // walking distance to your cell, cells (inf: no way)
        int seed = -1;                        // the cell the distances are from
        double heightsMs = -1e9, distMs = -1e9;
    };
    ZombieNav znav_;
    void zombieNavUpdate(bool force);                                  // the grid and the distances, when due
    int zombieNavCell(float wx, float wz) const;                       // the cell at a world point (-1: off the map)
    Vec3 zombieNavCentre(int c) const;                                 // a cell's middle, on its floor
    bool zombieNavDir(const Vec3 &pos, Vec3 *dir, float *pathM);       // which way to walk to reach you (false: no way)
    bool zombieSpawnSpot(const Vec3 &want, bool farFromYou, const Vec3 &last, Vec3 *out);   // where one climbs out
    Zombie zombies_[kZombieMax];
    PlayerBody zombieBody_;               // loaded once (app_load, after the bot's) -- each zombie wears a copy
    bool zombieAutoDone_ = false;         // --zombie's first one, once...
    double zombieGoMs_ = -1.0;            // ...the loading screen went then
    uint32_t zombieRng_ = 0x2E0B1Eu;
    double zombieWaveAtMs_ = -1.0;        // --zombie's next one more (kZombieWaveMs apart)...
    int zombieWave_ = 0;                  // ...how many of the map's own there are now
    // /zombie's ROUNDS (user 2026-11-19): the round (0: off), its zombies still to come, the next one's time, the break
    // before the next round, and when its banner went up
    int zombieRound_ = 0;
    int zombieRoundLeft_ = 0;
    int zombieRoundKills_ = 0;
    double zombieRoundNextMs_ = 0.0;
    double zombieRoundBreakUntilMs_ = -1.0;
    double zombieRoundBannerMs_ = -1e9;
    void zombieRoundsStart(int round);
    void tickZombieRounds(bool youUp);
    void drawZombieRoundHud();   // (ui/app_gui.cpp's guiBody -- the round in the corner, its banner as it starts)

    std::string zombieCommand(const std::string &arg);   // /zombie ... (ui/app_console.cpp)
    int zombieSpawn(bool resident);                       // one more: in front of you, or (resident) at the map's far end
    void zombiePlace(Zombie &z, bool farEnd);                // stood on the ground there, facing you
    void zombieClear();
    void tickZombies(float dt);                           // once a frame, after tickBot (app_frame) -- before the band's flush
    WalkWorld zombieWalkWorld(Zombie &z);
    int zombieAt(const Vec3 &p) const;                    // the zombie whose body p is inside (-1: none)
    bool zombieTowerDir(const Vec3 &feet, Vec3 *dir);     // up a [B] building's steps to you (app_zombie.cpp) -- false: straight at you
    bool zombieHead(int i, const Vec3 &p) const;          // ...is p in his head
    void zombieTakeHit(int i, const Vec3 &at, float dmg);
    float zombieRand();                                   // 0..1
    float zombieSunk(const Zombie &z) const;              // how far under the ground he still is (0: out), metres
    void zombieRiseStart(Zombie &z);                      // he starts climbing out where he stands
