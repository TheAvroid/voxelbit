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
    // -----------------------------------------------------------------------
    enum class BotJob { Idle, Wood, Follow, Come, Stone };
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
    } bot_;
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
