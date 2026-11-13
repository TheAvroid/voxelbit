// app_bot.inl
//
// Lifted out of app.h's way: #included INSIDE the body of ForestApp (world/app_ground.inl, after app_actions.inl). Not
// a standalone header and has no include guard. The bodies are in player/app_bot.cpp.
//
// Contents: THE BOT (user 2026-10-30: "create me an ai bot within the game. this bot can punch and knock over trees. it
// can navigate the terrain by walking, running, and etc. let me type in the command box: /bot pause, to stop and /bot
// wood, to start felling trees and collecting wood. make this bot the bot steve with the cyan shirt. have text above the
// bots head as bot" + "let me summon and unsummon the bot with /bot")
// -----------------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // HE IS THE PLAYER'S OWN PARTS, NOT A NEW ANIMAL. His walk is a second Player -- the same step, slope slide, jump,
    // swim and trunk walls you have, on his own WalkWorld (botWalkWorld: the ground and the trees round HIM) -- and his
    // body is a second PlayerBody (asBot: the baked man in the cyan tee, in kBotSlots), whose clip follows his ground
    // speed exactly as yours does: idle, walk, run, sprint, jump, swim. His blows are the arrow's chip (carveModel ->
    // fellTree -> spawnDebris), so a punched tree carves, falls and shatters as one you chop; and what it breaks into
    // flies to him (World::botCollect) and is counted in his own pocket (World::botVox), handed over with /bot give.
    //
    // /bot          summon him in front of you, or send him away
    // /bot wood     find the nearest tree, walk or run to it, punch it over, gather its wood; then the next
    // /bot pause    stand still where he is (/bot wood again goes on)
    // /bot give     his wood (and whatever else he gathered) into your voxel memory
    // /bot follow   keep by you, walking or running as you go
    // /bot come     walk over to you, then wait
    // /bot stone    find the nearest boulder, punch chunks off it, gather the stone; then the next (user 2026-10-30:
    //               "I type /bot gather stone, but it does nothing")
    // /bot <words>  anything else is said TO him: his language model (botBrain_, player/botbrain.h) picks one of the
    //               verbs above and answers in a line (user 2026-10-30: "can you put an open an llm inside the bot")
    // EVERY ANSWER IS HIS OWN LINE OVER HIS HEAD (botSay), never the console's corner (user 2026-10-30: "REMOVE THE BOT
    // TEXT FROM THE BOTTOM LEFT CORNER")
    // /bot fight    (fps.bat, 2026-11-09: "spawn a bot into the scene with an ar. let it shoot the player. the player can
    //               die. also let the player shoot the bot. once the bot dies it respawns") -- he carries the assault
    //               rifle, hunts you down, fires bursts when he can see you; your rounds hurt him; dead, he breaks into
    //               meat as you do and is back at his spawn kBotRespawnMs later. --bot-fight summons him so at the start.
    // -----------------------------------------------------------------------
    enum class BotJob { Idle, Wood, Follow, Come, Stone, Fight };
    enum class BotStep { Seek, Walk, Punch, Gather };
    struct Bot {
        bool on = false;              // summoned
        BotJob job = BotJob::Idle;
        BotStep step = BotStep::Seek;
        Player walker;                // his feet: the player's own walk (Player::update)
        Vec3 facing{0.0f, 0.0f, 1.0f};   // the way he faces (level, unit)
        std::vector<Solid> solids;    // his walk's walls, refilled every step (botWalkWorld)
        // -- THE TREE HE IS ON ----------------------------------------------------------------------------------------
        Vec3 treeAt{0.0f, 0.0f, 0.0f};   // its trunk's middle (local metres; y = the ground there)
        float treeR = 0.3f;               // the trunk's half width, m
        float treeH = 10.0f;              // how tall, m
        int punches = 0, punchesToFell = 8;
        double nextPunchMs = 0.0, hitAtMs = -1.0;   // the next swing, and when the one in the air lands
        // -- GATHERING: walking down the fallen trunk -----------------------------------------------------------------
        Vec3 fallDir{0.0f, 0.0f, 1.0f};
        double gatherT0 = 0.0;
        double idleSinceMs = -1.0;        // nothing left to go to since then (-1: there is)
        double onTreeMs = -1.0;           // standing on a tree's boughs since then (-1: on the ground)
        std::string say;                  // his last line, over his head (botLabel)...
        double sayUntil = 0.0;            // ...until then (nowSeconds)
        // -- GETTING THERE --------------------------------------------------------------------------------------------
        Vec3 checkAt{0.0f, 0.0f, 0.0f};   // where he was at the last progress check
        double checkMs = 0.0;
        int stuck = 0;                    // checks in a row with no headway
        double sideUntilMs = 0.0;         // stepping round something until then...
        float sideSign = 1.0f;            // ...to this side
        double seekAtMs = 0.0;            // when to look for a tree again (none found)
        double walkT0 = 0.0;              // when he set off for the tree he is on (kBotWalkGiveUpMs)...
        float walkM = 0.0f;               // ...and how far off it was
        std::vector<Vec3> done;           // trees felled or given up on (their middles) -- not looked at again
        int felled = 0;
        int rocks = 0;                    // boulders he has broken stone off
        int misses = 0;                   // blows in a row that took nothing (a boulder worn past his fist's reach)
        bool toldNone = false;            // said there is nothing to work here (once a job)
        // -- THE FIGHT (/bot fight) ------------------------------------------------------------------------------------
        float hp = 0.0f;                  // his health (kFightHpMax a life -- the shooter's 100)
        double hurtMs = -1e9;             // his last wound -- his own heal waits on it (kFightHealDelayMs)
        Vec3 lastSpawn{0.0f, -1e9f, 0.0f};   // where he came back last (never the same spot twice running)
        double deadUntilMs = -1.0;        // dead, broken into meat, until then (-1: alive)
        Vec3 spawnAt{0.0f, 0.0f, 0.0f};   // where he comes back (his first place: the far end of the map)
        double seenSinceMs = -1.0;        // he has had you in sight since then (-1: not now) -- his reaction time
        bool sees = false;                // ...the last look's answer (botLooksAtYou, kBotLookMs apart)
        double lookAtMs = 0.0;            // the next look
        double nextShotMs = 0.0;          // the next round of the burst...
        int burstLeft = 0;                // ...rounds left in it
        double strafeUntilMs = 0.0;       // stepping to one side until then...
        float strafeSign = 1.0f;          // ...this side
        int kills = 0, deaths = 0;        // you, him
        double holdFireUntilMs = 0.0;     // he does not shoot before then (just armed; you just back -- spawn protection)
        // -- HIS ROUTE (a level with a .nav -- fps.bat's fps6): the lane graph's nodes to you, walked one by one ---------
        std::vector<int> path;            // node indices into nav_.nodes, his end first
        size_t pathAt = 0;                // the one he is walking to
        double planAtMs = 0.0;            // when to plan again (you moved)
        double skipAtMs = 0.0;            // when to look whether the node after is already in a clear walk
        uint32_t routeSeed = 1u;          // his lane taste this life (each edge's cost jittered by it -- a new one a spawn)
    } bot_;
    // -- THE LEVEL'S ROUTES (fps.bat's fps6, 2026-11-10: "can you do some research into how cod maps are made step by
    // step" -> the map planned and greyboxed as CoD's are, tools/fps_map6.py): <level>.nav beside the .vox -- the spawn
    // points and a lane graph, every edge checked clear by the generator. Without one, the old ways (open floor on a grid,
    // a straight walk at you).
    struct LevelNav {
        bool tried = false, ok = false;
        std::vector<Vec3> spawns, nodes;                        // world metres, on the floor
        std::vector<std::vector<std::pair<int, float>>> adj;   // node -> (node, metres)
        Vec3 mid{0.0f, 0.0f, 0.0f};                             // the map's middle (spawns face it)
    } nav_;
    void loadLevelNav();
    bool levelWalkClear(const Vec3 &a, const Vec3 &b) const;    // a walk from a to b: nothing at the knee or chest
    bool levelSeesLine(const Vec3 &a, const Vec3 &b) const;     // an eye line from a to b: nothing solid on it
    int navNearest(const Vec3 &p) const;                        // the nearest node in a clear walk from p (-1: none)
    bool navPlan(const Vec3 &from, const Vec3 &to);             // bot_.path from his node to yours
    Vec3 botRouteGoal(float *nearM);                            // the next point down his route to you (or you)
    PlayerBody botBody_;
    BotBrain botBrain_;   // his words (setModel in app_load); loaded on the first thing you say to him
    // what he is doing, in a line, for his model's prompt
    std::string botSituation();

    std::string botCommand(const std::string &arg, const std::string &rawArg);   // /bot ... (ui/app_console.cpp); rawArg as typed
    void botSummon();
    void botDismiss();
    // once a frame, beside the player's body (app_frame): his mind, his step, his body -- before the band's flush
    void tickBot(float dt);
    // his name over his head, in the world (V2Holo kHoloBot), beside cinema's names
    void botLabel(const Vec3 &camPos, const Vec3 &camDir);
    WalkWorld botWalkWorld();
    // the nearest standing tree round him he has not done, near enough to you to be streamed in; false: none
    bool botFindTree();
    // ...the nearest boulder he has not done (/bot stone)
    bool botFindRock();
    // the tree or boulder he is on as trunksNear/rocksNear have it NOW (a Solid is not kept across frames: its pointers
    // borrow); false: gone
    bool botTreeNow(Solid *out);
    bool botRockNow(Solid *out);
    bool botTargetNow(Solid *out) { return bot_.job == BotJob::Stone ? botRockNow(out) : botTreeNow(out); }
    // one blow on it -- returns true when it came down (a tree) or he has taken his fill (a boulder)
    bool botPunch();
    bool botPunchRock();
    // a line over his head (and the log): a command's answer, his model's reply -- "bot: " taken off the front
    void botSay(const std::string &line);
    // walk/run toward `goal` until within `nearM` (true then): the move and the gait, and the stuck dance
    bool botSteer(const Vec3 &goal, float nearM, Vec3 *move, bool *sprint, bool *jump);
    void botNext(const char *why);   // the tree is over (felled, gone, given up): to the next
    // -- THE FIGHT (/bot fight) -----------------------------------------------------------------------------------------
    void botFightStart();                                   // the job, his health, his spawn, the rifle in his hands
    void botFight(float dt, Vec3 *move, bool *sprint, bool *jump, Vec3 *look);   // a frame of it (tickBot)
    bool botLooksAtYou();                                   // a clear line from his eyes to your chest
    void botShoot();                                        // one round at you
    bool botBodyAt(const Vec3 &p) const;                    // is p inside his body (alive, fighting)
    void botTakeHit(const Vec3 &at, float dmg);             // one of your rounds struck him
    // -- THE SHOOTER'S HEALTH (fps.bat, 2026-11-09: "make it mimic call of duties damage and heal timings") ----------
    // 100 a life for you and for him; a rifle round 30 / 25 / 20 by range (4, 4, 5 to a kill); no wound for
    // kFightHealDelayMs, then back to full at kFightHealPerS. Yours drives the vitals' 5-point bar (ceil(hp / 20)).
    float fightHp_ = 100.0f;
    double fightHurtMs_ = -1e9;
    Vec3 fightLastSpawn_{0.0f, -1e9f, 0.0f};   // where you came back last
    static float fightDamage(float distM);                  // a round's damage at that range
    void fightHitYou(float dmg, const char *why = "the bot shot you");   // one of his rounds struck you (or a zombie's claw)
    void fightHealYou(float dt);                             // your heal, a frame (drainVitals, in a level)
    // a spawn point in the level: open floor at `floorY`, far from `avoid`, not within 6 m of `last`, facing the middle
    bool fightSpawnPick(const Vec3 &avoid, float floorY, const Vec3 &last, Vec3 *out, float *yawDeg);
    // the level's ground under (x, z) near `nearY` (the hills of fps.bat's pine clearing, 2026-11-09): down from 4 m
    // over it, through any crown, to the first air-over-solid; NaN when none within 4 m under it
    float levelGroundY(float x, float z, float nearY) const;
    void botGun();                                          // the rifle in his hands (World's drop instance kBotGunDrop)
    bool botFightAutoDone_ = false;                         // --bot-fight's summon, once
    double botFightGoMs_ = -1.0;                            // ...the loading screen went then (the summon waits on it)
