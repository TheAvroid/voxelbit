// ---------------------------------------------------------------------------
// app_net.cpp -- the BODIES of the ForestApp methods declared in player/app_net.inl: THE OTHER PLAYERS.
//
// (user 2026-11-01: "go ahead and start on stage 1. I also want players to be able to chat within the game as well and
//  they can see eachothers messages")
//
// Read the .inl first: presence and chat only, each world its own. The relay is engine/tools/netrelay.py; the line to it
// platform/netplay.h.
// ---------------------------------------------------------------------------
#include "platform/app_unit.h"
#include <filesystem>

#include <fstream>
#include <random>

namespace v2 {

namespace {
constexpr int kNetPort = 40000;   // (7777 was the first; the ForestRacks filter drops it -- user 2026-11-01: "use port 40000")
// THE PUBLIC RELAY (user 2026-11-01: the ForestRacks VPS, Ubuntu 24.04, systemd voxelbit-relay): /join with no address.
// V2_NET_SERVER overrides it (host[:port])
constexpr const char *kNetServer = "23.148.201.93";
constexpr double kNetSendS = 1.0 / 15.0;    // our state, this often
constexpr double kNetDelayS = 0.12;         // the others drawn this far in the past: between two states, never guessed
constexpr double kNetGoneS = 30.0;          // a player not heard of this long is taken off (the relay says LEAVE first)
constexpr float kNetDrawM = 1500.0f;        // a body further than this is not drawn
constexpr float kNetNameM = 2.25f;          // the name this far over the feet (a player is 2.0 m)
constexpr float kNetNameFarM = 300.0f;      // ...and not past this
constexpr double kNetSayS = 8.0;            // a line over its speaker's head this long
constexpr double kChatShowS = 15.0;         // the log's lines this long with the T box shut...
constexpr double kChatFadeS = 2.0;          // ...the last of it fading
constexpr size_t kChatKeep = 50;            // lines remembered
constexpr int kChatRows = 5, kChatRow = 36; // the log: rows shown, glyphs a row (the T box's own width)
// the state's flags (the body's State)
constexpr uint32_t kFAir = 1, kFFly = 2, kFSwim = 4, kFDead = 8, kFGun = 16, kFAim = 32, kFBow = 64;

std::string netHomeFile(const char *name) {
    // IN config\ (user 2026-11-11: the main folder's loose .txt files -> "Move them into config\"): VOXELBIT_HOME/config/
    // <name>, and one left in VOXELBIT_HOME itself from before is moved there the first time it is asked for
    if (const char *home = std::getenv("VOXELBIT_HOME"))
        if (*home) {
            const std::filesystem::path dir = std::filesystem::path(home) / "config", now = dir / name, was = std::filesystem::path(home) / name;
            std::error_code ec;
            std::filesystem::create_directories(dir, ec);
            if (!std::filesystem::exists(now, ec) && std::filesystem::exists(was, ec)) std::filesystem::rename(was, now, ec);
            return now.string();
        }
    return name;
}

// a name as the relay keeps it: a-z 0-9 - ., 12 at most
std::string netCleanName(const std::string &s) {
    std::string w;
    for (char c : s) {
        const char l = char(tolower((unsigned char)c));
        if ((l >= 'a' && l <= 'z') || (l >= '0' && l <= '9') || l == '-' || l == '.') w += l;
        if (w.size() >= 12) break;
    }
    return w;
}
}  // namespace

std::string ForestApp::netMapName() const {
    // the map's own name: the relay puts players on the same one together (a different map is a different world)
    std::string p = !opt_.mapUrl.empty() ? opt_.mapUrl : opt_.clipDem;
    while (!p.empty() && (p.back() == '/' || p.back() == '\\')) p.pop_back();
    const size_t s = p.find_last_of("/\\");
    if (s != std::string::npos) p = p.substr(s + 1);
    const size_t dot = p.find('.');
    if (dot != std::string::npos) p = p.substr(0, dot);
    return p.empty() ? std::string("world") : p;
}

void ForestApp::chatAdd(const std::string &who, const std::string &text, bool mine, bool system) {
    // A NOTICE IS A REPLY, NOT CHAT (user 2026-11-19, "joining ... / joined ..." in a box of their own over the T box: "you
    // still have the text when someone types /join a seperate design from the rest... keep it in the center like everything
    // else"): the relay's notes go to the T box's reply -- the pill in the middle every command answers in; only what
    // people say is the chat log's
    if (system) {
        consoleMsg_ = text;
        consoleMsgUntil_ = nowSeconds() + kConsoleMsgHold;
        std::printf("chat: %s\n", text.c_str());
        std::fflush(stdout);
        return;
    }
    chat_.push_back(ChatLine{who, text, nowSeconds(), mine, system});
    while (chat_.size() > kChatKeep) chat_.pop_front();
    std::printf("chat: %s%s%s\n", who.c_str(), who.empty() ? "" : ": ", text.c_str());
    std::fflush(stdout);
}

// where a /login line's password starts (npos: not a /login, or no password typed yet)
static size_t netLoginSecretAt(const std::string &typed) {
    size_t i = typed.find_first_not_of(' ');
    if (i == std::string::npos) return std::string::npos;
    if (typed[i] == '/') ++i;
    if (typed.size() < i + 6) return std::string::npos;
    std::string v = typed.substr(i, 5);
    for (char &c : v) c = char(tolower((unsigned char)c));
    if (v != "login" || typed[i + 5] != ' ') return std::string::npos;
    i = typed.find_first_not_of(' ', i + 5);   // the name...
    if (i == std::string::npos) return std::string::npos;
    i = typed.find(' ', i);                     // ...and the space after it
    return i == std::string::npos ? std::string::npos : i + 1;
}

bool ForestApp::netIsLogin(const std::string &typed) {
    size_t i = typed.find_first_not_of(' ');
    if (i == std::string::npos) return false;
    if (typed[i] == '/') ++i;
    std::string v = typed.substr(i, 6);
    for (char &c : v) c = char(tolower((unsigned char)c));
    return v == "login" || v == "login ";
}

std::string ForestApp::netMasked(const std::string &typed) {
    // ...and /stream key's token (the live stream's key, platform/streamer.h)
    {
        size_t i = typed.find_first_not_of(' ');
        if (i != std::string::npos && typed[i] == '/') ++i;
        std::string v = i == std::string::npos ? std::string() : typed.substr(i, 11);
        for (char &c : v) c = char(tolower((unsigned char)c));
        if (v == "stream key ") return typed.substr(0, i + 11) + std::string(typed.size() - i - 11, '*');
    }
    const size_t at = netLoginSecretAt(typed);
    if (at == std::string::npos) return typed;
    return typed.substr(0, at) + std::string(typed.size() - at, '*');
}

void ForestApp::netJoin(const std::string &address) {
    // a login remembered here (/login): its name, and the key that proves it -- never the password
    if (netKey_.empty()) {
        std::ifstream f(netHomeFile("netlogin.txt"));
        std::string n, k;
        if (f && std::getline(f, n) && std::getline(f, k) && k.size() == 64 && !netCleanName(n).empty())
            netName_ = netCleanName(n), netKey_ = k;
    }
    if (netName_.empty()) {
        std::ifstream f(netHomeFile("netname.txt"));
        std::string n;
        if (f && std::getline(f, n)) netName_ = netCleanName(n);
        if (netName_.empty()) {
            netName_ = "player" + std::to_string(100 + int(std::random_device{}() % 900u));
            std::ofstream(netHomeFile("netname.txt")) << netName_ << "\n";
        }
    }
    std::string host = address;
    int port = kNetPort;
    const size_t colon = host.rfind(':');
    if (colon != std::string::npos && host.find(':') == colon) {   // (one colon: host:port -- an IPv6 address has more)
        port = std::atoi(host.substr(colon + 1).c_str());
        host = host.substr(0, colon);
        if (port <= 0 || port > 65535) port = kNetPort;
    }
    if (host.empty()) host = "127.0.0.1";
    netHost_ = host + (port != kNetPort ? ":" + std::to_string(port) : std::string());
    netLeave();
    mp_.start(host, port, netMapName(), netName_, netKey_);
    netWas_ = NetPlay::Status::Connecting;
    netToldDown_ = false;
    chatAdd("", "joining " + netHost_ + " as " + netName_ + (netKey_.empty() ? " (guest)..." : " (logging in)..."), false, true);
}

std::string ForestApp::netLogin(const std::string &rawArg) {
    // /login <name> <password> -- the name as typed is checked, not cleaned quietly: a login has to be typed the same way
    std::string a = rawArg;
    while (!a.empty() && a.front() == ' ') a.erase(a.begin());
    const size_t sp = a.find(' ');
    std::string typedName = a.substr(0, sp), password = sp == std::string::npos ? std::string() : a.substr(sp + 1);
    while (!password.empty() && password.front() == ' ') password.erase(password.begin());
    while (!password.empty() && password.back() == ' ') password.pop_back();
    for (char &c : typedName) c = char(tolower((unsigned char)c));
    const std::string name = netCleanName(typedName);
    if (typedName.empty() || password.empty()) return "login: /login <name> <password> -- the first time makes the account";
    if (name != typedName) return "login: a name is a-z 0-9 - . and 12 at most";
    if (password.size() < 4) return "login: the password needs 4 characters at least";
    const std::string key = NetPlay::deriveKey(name, password);
    std::fill(password.begin(), password.end(), '\0');
    if (key.empty()) return "login: Windows' crypto failed (BCryptDeriveKeyPBKDF2)";
    netName_ = name, netKey_ = key;
    std::ofstream(netHomeFile("netlogin.txt")) << netName_ << "\n" << netKey_ << "\n";
    std::ofstream(netHomeFile("netname.txt")) << netName_ << "\n";
    const char *srv = std::getenv("V2_NET_SERVER");
    netJoin(!netHost_.empty() ? netHost_ : srv && *srv ? std::string(srv) : std::string(kNetServer));
    return std::string();
}

void ForestApp::netLeave() {
    if (mp_.status() == NetPlay::Status::Off) return;
    mp_.stop();
    for (NetPeer &p : peers_)
        if (p.slot >= 0) peerBody_[p.slot].hide(world_), peerSlotUsed_[p.slot] = false;
    peers_.clear();
    for (int i = 0; i < kHoloPeers; ++i) tracer_.holo[kHoloPeer0 + i] = V2Holo{};
    netWas_ = NetPlay::Status::Off;
}

void ForestApp::netSay(const std::string &text) {
    std::string t = text;
    while (!t.empty() && t.front() == ' ') t.erase(t.begin());
    while (!t.empty() && t.back() == ' ') t.pop_back();
    if (t.size() > 120) t.resize(120);
    if (t.empty()) return;
    if (!mp_.online()) {
        chatAdd("", "not connected -- /join first", false, true);
        return;
    }
    mp_.sendChat(t);
    chatAdd(netHere_.empty() ? netName_ : netHere_, t, true, false);
}

std::string ForestApp::netCommand(const std::string &verb, const std::string &arg, const std::string &rawArg) {
    if (verb == "host") {
        if (opt_.playerBuild) return "host: not in this build -- /join an address";
        // the relay on THIS PC, hidden (engine/tools/netrelay.py) -- a second one finds the port taken and exits
        const std::string script = asset("engine/tools/netrelay.py");
        const char *py = std::getenv("V2_PYTHONW");
        const std::string args = "\"" + script + "\" --port " + std::to_string(kNetPort);
        const auto r = reinterpret_cast<intptr_t>(ShellExecuteA(nullptr, "open", py && *py ? py : "pythonw.exe", args.c_str(), nullptr, SW_HIDE));
        if (r <= 32) return "host: could not start python (set V2_PYTHONW to pythonw.exe's path)";
        netJoin("127.0.0.1");
        return "hosting on port " + std::to_string(kNetPort) + " -- others join with /join <this pc's address>";
    }
    if (verb == "join") {
        const char *srv = std::getenv("V2_NET_SERVER");
        netJoin(!rawArg.empty() ? rawArg : !netHost_.empty() ? netHost_ : srv && *srv ? std::string(srv) : std::string(kNetServer));
        return std::string();
    }
    if (verb == "leave") {
        if (mp_.status() == NetPlay::Status::Off) return "not joined";
        netLeave();
        chatAdd("", "left", false, true);
        return std::string();
    }
    if (verb == "login") return netLogin(rawArg);
    if (verb == "logout") {
        if (netKey_.empty()) return "not logged in";
        std::remove(netHomeFile("netlogin.txt").c_str());
        netKey_.clear();
        if (mp_.status() != NetPlay::Status::Off) netJoin(netHost_);   // (back as a guest)
        return "logged out -- " + netName_ + " stays your account on the relay; /login to use it again";
    }
    if (verb == "name") {
        if (!netKey_.empty() && !arg.empty()) return "you're logged in as " + netName_ + " -- /logout to play under another name";
        const std::string n = netCleanName(arg);
        if (n.empty()) return "name: " + (netName_.empty() ? std::string("(none yet)") : netName_) + " -- /name <a-z 0-9 - .>";
        netName_ = n;
        std::ofstream(netHomeFile("netname.txt")) << netName_ << "\n";
        if (mp_.status() != NetPlay::Status::Off) netJoin(netHost_);   // (the relay knows you by the name you came with)
        return "name: " + netName_;
    }
    if (verb == "players") {
        if (!mp_.online()) return "not joined -- /join <address> or /host";
        std::string s = std::to_string(peers_.size() + 1) + " here: " + (netHere_.empty() ? netName_ : netHere_) + " (you)";
        for (const NetPeer &p : peers_) s += ", " + p.name;
        return s;
    }
    if (verb == "say") {
        netSay(rawArg);
        return std::string();
    }
    return std::string();
}

void ForestApp::tickNet(float dt) {
    const double now = nowSeconds();
    // -- WHAT CAME IN --
    const auto peerOf = [&](int id) -> NetPeer * {
        for (NetPeer &p : peers_)
            if (p.id == id) return &p;
        return nullptr;
    };
    const auto drop = [&](int id) {
        for (size_t i = 0; i < peers_.size(); ++i)
            if (peers_[i].id == id) {
                if (peers_[i].slot >= 0) peerBody_[peers_[i].slot].hide(world_), peerSlotUsed_[peers_[i].slot] = false;
                peers_.erase(peers_.begin() + long(i));
                return;
            }
    };
    for (NetPlay::Event &e : mp_.poll()) {
        switch (e.kind) {
        case NetPlay::Event::Welcome:
            netHere_ = e.text.empty() ? netName_ : e.text;
            if (netHere_ != netName_)   // (a guest under a name an account owns: the relay's guest<id>)
                chatAdd("", netName_ + " is someone's account -- you're " + netHere_ + " here (/login " + netName_ +
                                " <password> if it's yours)", false, true);
            chatAdd("", "joined " + netHost_ + " (" + netMapName() + ") as " + netHere_ + (netKey_.empty() ? "" : " (logged in)") +
                            " -- T to chat", false, true);
            netToldDown_ = false;
            break;
        case NetPlay::Event::Made:
            chatAdd("", "account made: " + e.text + " -- the relay remembers it; /login " + e.text + " <password> on any PC", false, true);
            break;
        case NetPlay::Event::Denied:
            chatAdd("", "login refused: " + e.text + " -- /login <name> <password> to try again", false, true);
            break;
        case NetPlay::Event::Join:
            if (!peerOf(e.id)) {
                NetPeer p;
                p.id = e.id, p.name = e.text, p.heardAt = now;
                peers_.push_back(std::move(p));
            }
            if (mp_.online() && netWas_ == NetPlay::Status::Online) chatAdd("", e.text + " joined", false, true);
            break;
        case NetPlay::Event::Leave:
            if (NetPeer *p = peerOf(e.id)) chatAdd("", p->name + " left", false, true);
            drop(e.id);
            break;
        case NetPlay::Event::Chat:
            if (NetPeer *p = peerOf(e.id)) {
                chatAdd(p->name, e.text, false, false);
                p->say = e.text, p->sayUntil = now + kNetSayS;
            }
            break;
        case NetPlay::Event::State: {
            NetPeer *p = peerOf(e.id);
            if (!p) break;
            p->heardAt = now;
            NetPeer::Snap s;
            unsigned flags = 0;
            if (std::sscanf(e.text.c_str(), "%lf %lf %lf %lf %f %f %u %f %f %f", &s.t, &s.x, &s.y, &s.z, &s.fx, &s.fz, &flags,
                            &s.crouch, &s.swing, &s.draw) != 10)
                break;   // ("-": only alive)
            s.flags = flags;
            if (!p->snaps.empty() && s.t <= p->snaps.back().t) {
                if (s.t < p->snaps.back().t - 5.0) p->snaps.clear(), p->clock = -1.0;   // (they restarted: a new clock)
                else break;
            }
            p->snaps.push_back(s);
            while (p->snaps.size() > 40) p->snaps.pop_front();
            break;
        }
        case NetPlay::Event::Lost:
            if (!netToldDown_) chatAdd("", "lost " + netHost_ + ": " + e.text + " -- trying again (/leave to stop)", false, true);
            netToldDown_ = true;
            for (NetPeer &p : peers_)
                if (p.slot >= 0) peerBody_[p.slot].hide(world_), peerSlotUsed_[p.slot] = false;
            peers_.clear();
            break;
        case NetPlay::Event::Full:
            chatAdd("", "that map is full on " + netHost_, false, true);
            break;
        }
    }
    netWas_ = mp_.status();
    for (size_t i = peers_.size(); i-- > 0;)
        if (now - peers_[i].heardAt > kNetGoneS) drop(peers_[i].id);
    if (!mp_.online()) return;

    const double ox = clip_.ok ? clip_.originX : 0.0, oz = clip_.ok ? clip_.originZ : 0.0;
    // -- OURS OUT, kNetSendS apart: where we stand (the WORLD's metres), the way we face, what we are doing --
    if (netSentAt_ < 0.0 || now - netSentAt_ >= kNetSendS) {
        netSentAt_ = now;
        uint32_t f = 0;
        if (!player_.onGround && !player_.fly && !player_.swimming()) f |= kFAir;
        if (player_.fly) f |= kFFly;
        if (player_.swimming()) f |= kFSwim;
        if (player_.dead) f |= kFDead;
        float swing = -1.0f, draw = 0.0f;
        if (held_.ready()) {
            const auto &dt0 = held_.tool(held_.drawnTool());
            if (held_.carrying() && held_.tool(held_.selected()).ads) {
                f |= kFGun;
                if (held_.adsAmount() > 0.5f) f |= kFAim;
            }
            if (dt0.bow && dt0.carried) f |= kFBow, draw = held_.bowDraw();
            if (held_.shown && !dt0.models.empty() && dt0.takes != Takes::Nothing) swing = held_.swingT();
        }
        const float crouch = player_.proneAmount() > 0.0f ? 1.0f : player_.crouchAmount();
        Vec3 fw = forward();
        fw.y = 0.0f;
        fw = lengthSq(fw) > 1e-6f ? normalize(fw) : Vec3(0.0f, 0.0f, 1.0f);
        char line[200];
        std::snprintf(line, sizeof line, "%.3f %.2f %.2f %.2f %.3f %.3f %u %.2f %.3f %.2f", now, double(player_.pos.x) + ox,
                      double(player_.pos.y), double(player_.pos.z) + oz, double(fw.x), double(fw.z), unsigned(f),
                      double(crouch), double(swing), double(draw));
        mp_.sendState(line);
    }

    // -- THE OTHERS, POSED: kNetDelayS behind their newest state, between the two either side of that moment --
    for (NetPeer &p : peers_) {
        p.drawn = false;
        if (p.snaps.empty()) continue;
        const double want = p.snaps.back().t - kNetDelayS;
        if (p.clock < 0.0 || std::fabs(p.clock - want) > 0.5) p.clock = want;   // (a start, or far off: jump)
        else p.clock += double(dt) + 0.1 * (want - p.clock);                     // (else run, eased toward it)
        while (p.snaps.size() > 2 && p.snaps[1].t <= p.clock) p.snaps.pop_front();
        const NetPeer::Snap &a = p.snaps.front();
        const NetPeer::Snap &b = p.snaps.size() > 1 ? p.snaps[1] : a;
        const double span = b.t - a.t;
        const float u = span > 1e-6 ? float(std::clamp((p.clock - a.t) / span, 0.0, 1.0)) : 1.0f;
        const NetPeer::Snap &n = u < 0.5f ? a : b;
        const Vec3 feet(float(a.x + (b.x - a.x) * u - ox), float(a.y + (b.y - a.y) * u), float(a.z + (b.z - a.z) * u - oz));
        Vec3 fw(a.fx + (b.fx - a.fx) * u, 0.0f, a.fz + (b.fz - a.fz) * u);
        fw = lengthSq(fw) > 1e-6f ? normalize(fw) : Vec3(n.fx, 0.0f, n.fz);
        const bool close = length(feet - player_.pos) < kNetDrawM;
        // a body for it: the first free one, a copy of yours (asPeer)
        if (p.slot < 0 && close && playerBody_.ready()) {
            for (int s = 0; s < kNetPeers; ++s)
                if (!peerSlotUsed_[s]) {
                    peerSlotUsed_[s] = true;
                    peerBody_[s] = playerBody_;
                    peerBody_[s].asPeer(kNetSlot0 + s * kPlayerBodySlots);
                    p.slot = s;
                    break;
                }
        }
        if (p.slot < 0) continue;
        PlayerBody::State st;
        st.airborne = (n.flags & kFAir) != 0;
        st.flying = (n.flags & kFFly) != 0;
        st.swimming = (n.flags & kFSwim) != 0;
        st.dead = (n.flags & kFDead) != 0;
        st.gun = (n.flags & kFGun) != 0;
        st.aiming = (n.flags & kFAim) != 0;
        st.bow = (n.flags & kFBow) != 0;
        st.draw = a.draw + (b.draw - a.draw) * u;
        st.crouch = a.crouch + (b.crouch - a.crouch) * u;
        st.swing = a.swing >= 0.0f && b.swing >= a.swing ? a.swing + (b.swing - a.swing) * u : n.swing;
        peerBody_[p.slot].publish(world_, dt, feet, fw, st, close);
        p.drawnAt = feet;
        p.drawn = close;
    }
}

void ForestApp::netLabels(const Vec3 &camPos, const Vec3 &camDir) {
    for (int i = 0; i < kHoloPeers; ++i) tracer_.holo[kHoloPeer0 + i] = V2Holo{};
    if (peers_.empty() || pauseOpen_ || menuOpen_) return;
    const Vec3 side = cross(camDir, Vec3(0.0f, 1.0f, 0.0f));
    if (lengthSq(side) < 1e-6f) return;
    const Vec3 rt = normalize(side);
    const Vec3 up = cross(rt, camDir);
    const float3 r3(rt.x, rt.y, rt.z), u3(up.x, up.y, up.z);
    const double now = nowSeconds();
    // the nearest kNetPeers drawn, by distance
    std::vector<std::pair<float, const NetPeer *>> close;
    for (const NetPeer &p : peers_)
        if (p.drawn) {
            const float d = length(p.drawnAt + Vec3(0.0f, kNetNameM, 0.0f) - camPos);
            if (d < kNetNameFarM) close.push_back({d, &p});
        }
    std::sort(close.begin(), close.end(), [](const auto &x, const auto &y) { return x.first < y.first; });
    for (size_t i = 0; i < close.size() && int(i) < kNetPeers; ++i) {
        const NetPeer &p = *close[i].second;
        const float d = close[i].first;
        V2Holo *slot = &tracer_.holo[kHoloPeer0 + int(i) * kHoloPeerSlots];
        // the bot's size (botLabel): never smaller on screen than ~0.75x cinema's names far off
        const float cellM = 0.5f * maxf(0.03f, 1.5f * kCineNameCellPerM * d);
        const Vec3 at = p.drawnAt + Vec3(0.0f, kNetNameM, 0.0f);
        const std::string name = p.name.substr(0, size_t(kHoloMaxGlyphs));
        const float k = kLabelNits;
        holoSetWord(slot[0], name, float3(at.x, at.y, at.z), r3, u3, cellM, float3(k, k * 0.85f, k * 0.45f));   // gold-ish
        // ...and their last line over the name, for a few seconds (24 glyphs: the rest is in the log)
        if (!p.say.empty() && now < p.sayUntil) {
            std::string l = p.say.size() > size_t(2 * kHoloMaxGlyphs) ? p.say.substr(0, size_t(2 * kHoloMaxGlyphs - 2)) + ".." : p.say;
            const Vec3 mid = at + up * (float(kHoloRows + 3) * cellM);
            const std::string a = l.substr(0, size_t(kHoloMaxGlyphs));
            const std::string b = l.size() > size_t(kHoloMaxGlyphs) ? l.substr(size_t(kHoloMaxGlyphs)) : std::string();
            const float wide = float(holoWidthCells(a)) + (b.empty() ? 0.0f : float(kHoloAdvance + holoWidthCells(b)));
            const Vec3 left = mid - rt * (0.5f * wide * cellM);
            const Vec3 ma = left + rt * (0.5f * float(holoWidthCells(a)) * cellM);
            holoSetWord(slot[1], a, float3(ma.x, ma.y, ma.z), r3, u3, cellM, float3(k, k, k));
            if (!b.empty()) {
                const Vec3 mb = left + rt * ((float(kHoloMaxGlyphs * kHoloAdvance) + 0.5f * float(holoWidthCells(b))) * cellM);
                holoSetWord(slot[2], b, float3(mb.x, mb.y, mb.z), r3, u3, cellM, float3(k, k, k));
            }
        }
    }
}

// THE CHAT LOG, the T box's own corner and face (tickConsole3d, ui/app_hud.cpp): kChatRows rows of kChatRow glyphs over
// where the box stands at its tallest, newest at the bottom, in a grey pill. The box open: the last rows whatever their
// age; shut: only rows younger than kChatShowS, fading out.
extern Vec3 gViewPos, gViewDir;   // the camera as last drawn (platform/app_frame.cpp)
// THE CHAT LOG IN THE NEW UI (user 2026-11-19, the "joined ... as blake" lines in the old pixel words: "when typing /join
// text appeared in the bottom left from the old ui. fix this" + "all text that appears after hitting enter on a command
// should be in the new ui"): the rows are made here as before and drawn in the UI pass (ui/app_hud.cpp drawConsoleBox's
// head, v2ChatRows) -- the panel's face on its glass, bottom left -- no words in the world. kChatUi false: as before
static constexpr bool kChatUi = true;
static std::vector<std::string> gChatS;
static std::vector<float> gChatA;
static std::vector<uint32_t> gChatC;   // (0xAABBGGRR, its alpha full -- multiplied by gChatA)
int v2ChatRows(const std::string **s, const float **a, const uint32_t **c) {
    *s = gChatS.data(), *a = gChatA.data(), *c = gChatC.data();
    return int(gChatS.size());
}
void ForestApp::tickChat3d() {
    V2Holo *slot = &tracer_.holo[kHoloChat0];
    for (int i = 0; i < kHoloChats; ++i) slot[i] = V2Holo{};
    gChatS.clear(), gChatA.clear(), gChatC.clear();
    if (chat_.empty() || pauseOpen_ || menuOpen_ || mapView_) return;
    const double now = nowSeconds();
    // the rows: each line "name: text" (a notice as it is), word-wrapped, newest last
    struct Row {
        std::string s;
        float a;
        float3 tint;
    };
    std::vector<Row> rows;
    const float k = 0.8f * 4.0f;   // the menus' ink
    for (const ChatLine &c : chat_) {
        const double age = now - c.at;
        // (ONLY THE NEW ONES, BOX OPEN OR NOT -- user 2026-11-19, the old "joined ..." lines standing over the T box each time it
        //  opened: "now this shows default. the top part shouldnt be there": a line shows kChatShowS and fades, whatever the box)
        if (age > kChatShowS) continue;
        const float a = float(std::min(1.0, (kChatShowS - age) / kChatFadeS));
        const float3 tint = c.system ? float3(k, k * 0.72f, k * 0.25f) : c.mine ? float3(k * 0.75f, k * 0.9f, k) : float3(k, k, k);
        std::string para = c.who.empty() ? c.text : c.who + ": " + c.text;
        while (!para.empty()) {
            size_t cut = para.size();
            if (cut > size_t(kChatRow)) {
                cut = para.find_last_of(' ', size_t(kChatRow));
                if (cut == std::string::npos || cut == 0) cut = size_t(kChatRow);
            }
            rows.push_back(Row{para.substr(0, cut), a, tint});
            para = para.substr(cut);
            while (!para.empty() && para[0] == ' ') para.erase(0, 1);
        }
    }
    if (rows.empty()) return;
    if (int(rows.size()) > kChatRows) rows.erase(rows.begin(), rows.end() - kChatRows);
    if (kChatUi) {
        for (const Row &r : rows) {
            gChatS.push_back(r.s);
            gChatA.push_back(r.a);
            // (the tints as colours: a notice gold, your own pale blue, the rest white)
            const float m = maxf(1e-3f, maxf(r.tint.x, maxf(r.tint.y, r.tint.z)));
            const auto ch = [&](float v) { return uint32_t(std::lround(clampf(v / m, 0.0f, 1.0f) * 255.0f)); };
            gChatC.push_back(IM_COL32(ch(r.tint.x), ch(r.tint.y), ch(r.tint.z), 255));
        }
        return;
    }
    // -- the corner, as tickConsole3d finds it --
    constexpr float kReach = 3.0f, kCell = 0.012f, kPillPad = 2.5f, kConMarginPx = 24.0f;
    const float pitch = float(kHoloAdvance) * kCell, lineH = float(kHoloRows + 3) * kCell;
    const bool outside = view_ != 0 && lengthSq(gViewDir) > 1e-6f;
    const Vec3 F = outside ? normalize(gViewDir) : forward();
    Vec3 R = cross(F, Vec3(0.0f, 1.0f, 0.0f));
    R = lengthSq(R) > 1e-6f ? normalize(R) : camRight();
    const Vec3 U = cross(R, F);
    const Vec3 viewEye = outside ? gViewPos : player_.eyePosition();
    const Falcor::ref<Fbo> &fbo = getTargetFbo();
    const float fbW = fbo ? float(fbo->getWidth()) : 1280.0f, fbH = fbo ? maxf(1.0f, float(fbo->getHeight())) : 720.0f;
    const float halfH = std::tan(0.5f * viewFov() * PI / 180.0f) * kReach, halfW = halfH * fbW / fbH;
    const float marginM = kConMarginPx / fbH * 2.0f * halfH;
    // over the T box at its tallest (three lines and its pill), a line's gap between
    const float boxH = 2.0f * lineH + float(kHoloRows) * kCell + 2.0f * kPillPad * kCell;
    const Vec3 corner = viewEye + F * kReach - R * (halfW - marginM) - U * (halfH - marginM) + U * (boxH + lineH);
    int widest = 0;
    float alpha = 0.0f;
    for (const Row &r : rows) widest = std::max(widest, int(r.s.size())), alpha = std::max(alpha, r.a);
    const float wide = float(widest * kHoloAdvance - (kHoloAdvance - kHoloCols)) * kCell;
    const float inkH = float(int(rows.size()) - 1) * lineH + float(kHoloRows) * kCell;
    const float rad = 0.5f * inkH + kPillPad * kCell;
    const Vec3 top = corner + R * (0.5f * wide + rad) + U * (inkH + kPillPad * kCell);
    const Vec3 left = top - R * (0.5f * wide);
    const float3 r3(R.x, R.y, R.z), u3(U.x, U.y, U.z);
    int used = 0;
    for (size_t row = 0; row < rows.size(); ++row) {
        const std::string &s = rows[row].s;
        for (size_t at = 0; at < s.size() && used < kHoloChats - 1; at += size_t(kHoloMaxGlyphs)) {
            const std::string part = s.substr(at, size_t(kHoloMaxGlyphs));
            if (part.find_first_not_of(' ') == std::string::npos) continue;
            const float w = float(holoWidthCells(part)) * kCell;
            const Vec3 m = left + R * (float(int(at)) * pitch + 0.5f * w) - U * (float(row) * lineH + 0.5f * float(kHoloRows) * kCell);
            holoSetWord(slot[used++], part, float3(m.x, m.y, m.z), r3, u3, kCell, rows[row].tint * rows[row].a);
        }
    }
    // the pill under them (Tonemap pillCover), the console's
    V2Holo &h = slot[kHoloChats - 1];
    const Vec3 c = top - U * (0.5f * inkH);
    h.org = float3(c.x, c.y, c.z);
    h.right = r3;
    h.up = u3;
    h.cell = rad;
    h.pad1 = 0.5f * wide + rad;
    h.pad0 = 6.0f;
    h.count = 1u;
    const float pa = 0.45f * alpha;
    std::memcpy(&h.bits[0].x, &pa, sizeof pa);
}

}   // namespace v2
