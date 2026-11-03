// app_net.inl
//
// Lifted out of app.h's way: #included INSIDE the body of ForestApp (world/app_ground.inl, after app_bot.inl). Not a
// standalone header and has no include guard. The bodies are in player/app_net.cpp.
//
// Contents: THE OTHER PLAYERS, networking stage 1 (user 2026-11-01: "go ahead and start on stage 1. I also want players
// to be able to chat within the game as well and they can see eachothers messages")
// -----------------------------------------------------------------------------
    // -----------------------------------------------------------------------
    // PRESENCE AND CHAT, NOT A SHARED WORLD. Every game keeps its own world (what you chop stays chopped only in yours);
    // what crosses the network is where each player stands, the way they face, what they are doing (walking, flying,
    // swimming, crouched, swinging, drawing a bow) and what they type. The relay (engine/tools/netrelay.py) passes it on
    // to everyone on the same map; mp_ (platform/netplay.h) is this game's line to it.
    //
    // A remote player is a copy of YOUR body (playerBody_, asPeer) in kNetSlots, posed from their state 120 ms in the past
    // -- between the two states either side of that moment, so they move smoothly however the packets arrive -- with
    // their name over their head (kHoloPeer0..) and their last line under it for a few seconds. The chat itself is the
    // corner's log (kHoloChat0..), over the T box: everyone's lines, yours too.
    //
    // /host            start a relay on this PC (netrelay.py, hidden) and join it
    // /join [address]  join a relay (address[:port], 40000 by default; no address: the last one, else the public relay --
    //                  kNetServer, the ForestRacks VPS)
    // /leave           leave it
    // /name <name>     your name (a-z 0-9 - ., 12 at most) -- kept in netname.txt beside the saves
    // /login <name> <password>   (user 2026-11-02: "can we create a player login, so that a player has their own custom
    //                  name along with their own password. and the server remembers it for when they want to log in
    //                  again?") the name as YOUR account: the first time makes it on the relay, after that only the same
    //                  password gets it. Remembered here (netlogin.txt: the name and its key -- never the password), so
    //                  every later /join logs in by itself. Typed, the password shows as stars (netMasked).
    // /logout          forget it here (the account stays on the relay) and play as a guest
    // /players         who is here
    // /say <words>     a chat line -- and while you are joined, ANYTHING typed in the T box that is not a command is one
    // -----------------------------------------------------------------------
    struct NetPeer {
        int id = 0;
        std::string name;
        struct Snap {
            double t = 0.0;              // the sender's clock, s
            double x = 0.0, y = 0.0, z = 0.0;   // where they stand (the WORLD's metres: clip_.origin added)
            float fx = 0.0f, fz = 1.0f;  // the way they face
            uint32_t flags = 0;
            float crouch = 0.0f, swing = -1.0f, draw = 0.0f;
        };
        std::deque<Snap> snaps;          // newest last
        double clock = -1.0;             // the moment drawn, on the sender's clock (< 0: not started)
        double heardAt = 0.0;            // nowSeconds of the last state
        int slot = -1;                   // its body (peerBody_[slot]); -1 none
        Vec3 drawnAt{0.0f, 0.0f, 0.0f};  // where it was drawn this frame (local metres) -- the label's
        bool drawn = false;
        std::string say;                 // its last chat line over its head...
        double sayUntil = 0.0;           // ...until then (nowSeconds)
    };
    NetPlay mp_;
    std::vector<NetPeer> peers_;
    PlayerBody peerBody_[kNetPeers];
    bool peerSlotUsed_[kNetPeers] = {};
    struct ChatLine {
        std::string who, text;
        double at = 0.0;   // nowSeconds
        bool mine = false, system = false;
    };
    std::deque<ChatLine> chat_;
    std::string netName_, netHost_;
    std::string netKey_;   // the account's key (NetPlay::deriveKey), logged in; empty: a guest
    std::string netHere_;  // the name the relay gave us (WELCOME): netName_, or guest<id> when an account owns netName_
    double netSentAt_ = -1.0;
    NetPlay::Status netWas_ = NetPlay::Status::Off;
    bool netToldDown_ = false;

    std::string netCommand(const std::string &verb, const std::string &arg, const std::string &rawArg);   // /host /join ...
    bool netChatting() const { return mp_.status() != NetPlay::Status::Off; }
    void netJoin(const std::string &address);
    std::string netLogin(const std::string &rawArg);
    // a T-box line as it is drawn: a /login's password as stars (same length, so the caret stays put)
    static std::string netMasked(const std::string &typed);
    static bool netIsLogin(const std::string &typed);   // the line is a /login (slash or not) -- never chat
    void netLeave();
    void netSay(const std::string &text);
    void chatAdd(const std::string &who, const std::string &text, bool mine, bool system);
    std::string netMapName() const;
    // once a frame, beside the bot (app_frame): what came in, our state out, the others posed -- before the band's flush
    void tickNet(float dt);
    // their names and lines over their heads (V2Holo kHoloPeer0..), beside the bot's
    void netLabels(const Vec3 &camPos, const Vec3 &camDir);
    // the chat log in the corner (V2Holo kHoloChat0..), over the T box -- see tickConsole3d
    void tickChat3d();
