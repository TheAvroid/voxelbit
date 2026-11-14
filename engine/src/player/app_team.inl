// app_team.inl
//
// Lifted out of app.h's way: #included INSIDE the body of ForestApp (world/app_ground.inl, after app_zombie.inl). Not a
// standalone header and has no include guard. The bodies are in player/app_team.cpp.
//
// Contents: TEAM DEATHMATCH, 4 v 4 (user 2026-11-14: "on fps.bat remove the zombies (keep them in code) instead I want a 4v4
// team mode. just team death match. make my teamates jack (red) and the opposing teameates the green version")
// -----------------------------------------------------------------------------
    // YOU AND THREE JACKS (red -- your own body, playerBody_ copies) against FOUR GREENS (botBody_ copies: your drawing with
    // its reds lime). Each fighter is the fight bot's ways (player/app_bot.cpp's botFight) on his own: the player's walk,
    // his body in a zombie's kPlayerBodySlots (the zombies are off with --tdm), the assault rifle in his fists (World drop
    // instance kTeamGunDrop0 + i). He looks for the nearest enemy he can SEE (you count as red), reacts, fires bursts with
    // the bot's scatter, strafes; out of sight he hunts the nearest enemy down his team's flow field (the zombies' nav grid,
    // seeded from every live enemy -- round the walls, not into them). 100 hp, the shooter's damage by range, headshots
    // x1.5, the shooter's heal. No friendly fire. Down: a ragdoll, back at his team's end kTeamRespawnMs later.
    // A kill scores for the killer's team; the first to kTeamWinScore wins, and the match starts over.
    //   --tdm (fps.bat)   the match starts a moment after you are in
    //   /tdm [on|off]     start it here / end it
    static constexpr int kTeamBots = 5;               // 2 red + 3 green: 3 v 3 with you (user 2026-11-14: "make the fps map a 3v3, not 4v4")
    static constexpr int kTeamRed = 2;                // fighters 0..kTeamRed-1 are red (jacks), the rest green
    static constexpr int kTeamShooter0 = 10;          // a fighter's rounds: Bullets' `from` = kTeamShooter0 + his index
    struct Fighter {
        bool on = false;
        int team = 0;                     // 0 red (yours), 1 green
        std::string name;
        Player walker;
        Vec3 facing{0.0f, 0.0f, 1.0f};
        std::vector<Solid> solids;
        PlayerBody body;
        float hp = 100.0f;
        double hurtMs = -1e9;
        double deadUntilMs = -1.0;
        int target = -2;                  // -1 you, >= 0 a fighter, -2 none
        bool sees = false;
        double seenSinceMs = -1.0, lookAtMs = 0.0, nextShotMs = 0.0;
        int burstLeft = 0;
        double strafeUntilMs = 0.0;
        float strafeSign = 1.0f;
        Vec3 checkAt{0.0f, 0.0f, 0.0f};
        double checkMs = 0.0;
        int stuck = 0;
        double sideUntilMs = 0.0;
        float sideSign = 1.0f;
        double holdFireUntilMs = 0.0;
        int kills = 0, deaths = 0;
        // HIS OWN WAY (user 2026-11-14: "the bots seem to gather up in bunches.... the bots have multiple valid paths to
        // choose from"): his walking distance to the nearest enemy, the cells near his teammates' routes costing
        // kTeamLaneCost times more -- so each takes another lane where the map has one. route = his path down it.
        std::vector<float> field;
        int fieldX0 = 0, fieldZ0 = 0;
        std::vector<int> route;
    };
    Fighter fighters_[kTeamBots];
    bool teamOn_ = false;
    bool teamAutoDone_ = false;
    double teamGoMs_ = -1.0;
    int teamScore_[2] = {0, 0};
    int teamWinner_ = -1;
    double teamWinUntilMs_ = -1.0;
    Vec3 teamBase_[2];
    double teamFieldMs_ = -1e9;           // the last fighter's field (one fighter's every kTeamFieldMs / kTeamBots)
    int teamFieldNext_ = 0;               // whose field is next
    std::string teamFeed_;                // the last kill, under the score
    double teamFeedUntilMs_ = -1.0;
    uint32_t teamRng_ = 0x7EA4u;
    int youKills_ = 0, youDeaths_ = 0;

    std::string teamCommand(const std::string &arg);     // /tdm (ui/app_console.cpp)
    void teamStart();
    void teamStop();
    void tickTeam(float dt);                             // once a frame, after tickZombies (app_frame)
    float teamRand();
    bool teamSpawnSpot(int team, Vec3 *out);             // open floor near the team's end
    void teamPlace(int i);                               // fighter i stands up at his end, a new life
    void teamField(int i);                               // fighter i's own flow field and route (his teammates' lanes dear)
    bool teamNavDir(const Fighter &f, Vec3 *dir);
    WalkWorld teamWalkWorld(Fighter &f);
    Vec3 teamTargetPos(int target) const;                // a target's feet (-1: you)
    bool teamTargetAlive(int target) const;
    void teamShoot(int i, const Vec3 &at);               // one of his rounds at a point
    int teamBodyAt(const Vec3 &p, int notTeam) const;    // the fighter (of the other team than notTeam) p is inside
    bool teamHead(int i, const Vec3 &p) const;
    bool teamRoundHits(int shooterIdx, const Vec3 &p);   // a fighter's round at p: whom it struck (true: it stopped)
    void teamTakeHit(int i, const Vec3 &at, float dmg, int killer);   // killer -1: you
    void teamKilled(int victim, int killer);             // the score and the feed (victim/killer -1: you)
    void teamGuns();
    void teamHud(Gui *pGui, float cw, float ch);         // the score at the top, the last kill under it
