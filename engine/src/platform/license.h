// ---------------------------------------------------------------------------
// license.h -- THE KEY A PLAYER BOUGHT (user 2026-10-17: "can you build the last peice" -- the game side of the
// $10 sale: voxelbit.net's buy.php -> Stripe -> a VXB-XXXX-XXXX-XXXX-XXXX key; license.php answers whether a key
// is a paid, unrefunded copy).
//
// ONLY THE SHIPPED GAME ASKS: the installer's exe is named voxelbit.exe (the build tree's is v1.exe -- the same
// test main.cpp uses for fullscreen and the players' build), and never a headless run. V2_LICENSE_FORCE=1 asks
// anywhere, for testing.
//
// THE FIRST LAUNCH runs the game and then holds it behind the buy panel (see LicenseUnlock below), checks a key with
// https://voxelbit.net/license.php and keeps it in %LOCALAPPDATA%\voxelbit-license.txt with the time it was last
// found good. EVERY LAUNCH AFTER checks it again quietly while the world loads:
//   valid                 -> play (the time is renewed)
//   invalid (refunded)    -> the panel again, saying so
//   no answer (offline)   -> play, if it was found good within kLicenseOfflineDays -- a player on a plane still
//                            plays; past that, the panel, saying the server could not be reached
//   taken (another PC)    -> the panel, saying so
// Honest ceiling: a local check can be patched out of any exe. This stops casual sharing of the download link,
// which is what it is for.
//
// ONE KEY, ONE PC (user 2026-10-19: "have 1 key to 1 PC"): every check carries &pc=, this computer's id (licensePcId),
// and the first PC to check a key in owns it -- see license.php. Another PC with the same key is told "taken".
// ---------------------------------------------------------------------------
#pragma once

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <winhttp.h>
#include <bcrypt.h>
#else
// LINUX (the native port, 2026-11-04): libcurl through platform/http.h, /etc/machine-id for the PC, xdg-open for the
// browser, and a SHA-256 of its own below (one hash is not worth an OpenSSL dependency on every player's machine)
#include "core/sha256.h"
#include "platform/http.h"
#include "platform/wincompat.h"
#include <unistd.h>
#endif

#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "advapi32.lib")

namespace v2 {

inline constexpr int kLicenseOfflineDays = 30;
inline constexpr const wchar_t *kLicenseHost = L"voxelbit.net";
inline constexpr const char *kLicenseBuyUrl = "https://voxelbit.net/buy.php";

enum class LicenseAnswer { Valid, Invalid, Taken, NoAnswer };

// A NEW CUSTOMER, FOR TESTING ON A PC THAT HAS BOUGHT (V2_LICENSE_FORCE=new, tools/launcher-buy-test.lnk; user 2026-10-24: "can
// we test this system for myself"): the saved key is not read and not written, and this run's PC id is a fresh one
// (licensePcId), so the server knows nothing of it -- the whole first-launch path, buy included, as a stranger sees it.
inline bool gLicenseNewCustomer = false;

// THIS PC'S ID, as license.php keeps it: 32 hex of SHA-256("voxelbit-pc-1:" + Windows' MachineGuid) -- the same on
// every launch and every install of the game, new only when Windows itself is reinstalled. Hashed so the raw id never
// leaves the machine. (The system drive's volume serial when the registry will not say; "" if neither, which the
// server treats as an old game -- see license.php.)
#ifndef _WIN32
// ON LINUX: /etc/machine-id (systemd's, made once at install -- Linux's MachineGuid), tagged "linux:" so it can never
// collide with a Windows id. Dual-boot is therefore two PCs to license.php, which is what they are.
inline std::string licensePcId() {
    static const std::string once = [] {
        std::string id;
        if (FILE *f = std::fopen("/etc/machine-id", "rb")) {
            char buf[64] = {};
            if (std::fgets(buf, sizeof buf, f)) id = buf;
            std::fclose(f);
        }
        while (!id.empty() && (id.back() == '\n' || id.back() == '\r' || id.back() == ' ')) id.pop_back();
        if (id.empty()) return std::string();
        id = "linux:" + id;
        if (gLicenseNewCustomer) id += ":new:" + std::to_string(GetTickCount64());
        unsigned char h[32] = {};
        const std::string msg = "voxelbit-pc-1:" + id;
        sha256::hash(msg.data(), msg.size(), h);
        static const char *kHex = "0123456789abcdef";
        std::string out;
        for (int i = 0; i < 16; ++i) out += kHex[h[i] >> 4], out += kHex[h[i] & 15];
        return out;
    }();
    return once;
}
#else
inline std::string licensePcId() {
    static const std::string once = [] {
        std::string id;
        wchar_t guid[128] = {};
        DWORD bytes = sizeof guid;
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Cryptography", L"MachineGuid",
                         RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, guid, &bytes) == ERROR_SUCCESS)
            for (const wchar_t *p = guid; *p; ++p) id += char(*p < 128 ? *p : '?');
        if (id.empty()) {
            DWORD serial = 0;
            if (GetVolumeInformationW(L"C:\\", nullptr, 0, &serial, nullptr, nullptr, nullptr, 0)) id = "vol:" + std::to_string(serial);
        }
        if (id.empty()) return std::string();
        if (gLicenseNewCustomer) id += ":new:" + std::to_string(GetTickCount64());   // (a stranger, new every run)
        const std::string msg = "voxelbit-pc-1:" + id;
        unsigned char h[32] = {};
        if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, (PUCHAR)msg.data(), ULONG(msg.size()), h, sizeof h) != 0)
            return std::string();
        static const char *kHex = "0123456789abcdef";
        std::string out;
        for (int i = 0; i < 16; ++i) out += kHex[h[i] >> 4], out += kHex[h[i] & 15];
        return out;
    }();   // (once a run: the new customer's id has to be the same id at the buy and at every ask after it)
    return once;
}
#endif

// THE KEY AS TYPED, MADE CANONICAL: upper case, spaces gone, the dashes put back if they were left out.
// "" when it cannot be a key at all (the alphabet is buy.php's 31 unambiguous symbols: no 0 O 1 I L).
inline std::string licenseNormalize(const std::string &in) {
    std::string s;
    for (char c : in)
        if (std::isalnum(static_cast<unsigned char>(c))) s += char(std::toupper(static_cast<unsigned char>(c)));
    if (s.size() != 19 || s.compare(0, 3, "VXB") != 0) return "";
    static const char *kOk = "23456789ABCDEFGHJKMNPQRSTUVWXYZ";
    for (size_t i = 3; i < s.size(); ++i)
        if (!std::strchr(kOk, s[i])) return "";
    return "VXB-" + s.substr(3, 4) + "-" + s.substr(7, 4) + "-" + s.substr(11, 4) + "-" + s.substr(15, 4);
}

// ONE GET OF voxelbit.net/<script>?<query>, with short timeouts so a dead network is a few seconds and not a hang
// (`timeoutMs` shorter still, for the quit's goodbye). The status and up to 4 KB of the body; false when nothing came
// back at all.
#ifndef _WIN32
inline bool voxelbitGet(const char *script, const std::string &query, DWORD *status, std::string *body, int timeoutMs = 0) {
    *status = 0;
    body->clear();
    const std::string q = std::string("/") + script + "?" + query + "&t=" + std::to_string(unsigned(GetTickCount()));
    http::Request rq;
    rq.host = kLicenseHost;
    rq.path = http::widen(q);
    rq.connectMs = rq.sendMs = timeoutMs > 0 ? timeoutMs : 5000;
    rq.recvMs = timeoutMs > 0 ? timeoutMs : 6000;
    const http::Response r = http::send(rq);
    if (r.status == 0) return false;
    *status = DWORD(r.status);
    *body = r.body.substr(0, 4096);
    return true;
}
// the system's browser, detached (xdg-open returns at once; the child is not waited for)
inline void licenseOpenUrl(const std::string &url) {
    if (fork() == 0) {
        setsid();
        execlp("xdg-open", "xdg-open", url.c_str(), static_cast<char *>(nullptr));
        _exit(127);
    }
}
#else
inline bool voxelbitGet(const char *script, const std::string &query, DWORD *status, std::string *body, int timeoutMs = 0) {
    *status = 0;
    body->clear();
    HINTERNET ses = WinHttpOpen(L"voxelbit", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return false;
    if (timeoutMs > 0) WinHttpSetTimeouts(ses, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    else WinHttpSetTimeouts(ses, 5000, 5000, 6000, 6000);
    HINTERNET con = WinHttpConnect(ses, kLicenseHost, INTERNET_DEFAULT_HTTPS_PORT, 0);
    // (a changing query, so no cache between here and the server can answer for it)
    const std::string q = std::string("/") + script + "?" + query + "&t=" + std::to_string(unsigned(GetTickCount()));
    const std::wstring path(q.begin(), q.end());
    HINTERNET req = con ? WinHttpOpenRequest(con, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             WINHTTP_FLAG_SECURE)
                        : nullptr;
    bool got = false;
    if (req && WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr)) {
        got = true;
        DWORD len = sizeof *status;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, status, &len,
                            WINHTTP_NO_HEADER_INDEX);
        for (DWORD avail = 0; WinHttpQueryDataAvailable(req, &avail) && avail > 0 && body->size() < 4096;) {
            std::string chunk(avail, '\0');
            DWORD n = 0;
            if (!WinHttpReadData(req, chunk.data(), avail, &n) || n == 0) break;
            body->append(chunk.data(), n);
        }
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return got;
}
inline void licenseOpenUrl(const std::string &url) {
    ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
#endif
inline bool licenseGet(const std::string &query, DWORD *status, std::string *body) {
    return voxelbitGet("license.php", query, status, body);
}

// -- PLAYERS ONLINE (user 2026-10-29: "do # players online" under the website's download button) ----------------------
// The installed game says it is running: online.php?pc=<licensePcId> once the world is up and every kOnlinePingS after,
// on a detached worker (a frame never waits on the network). The site counts a PC online while its last word is under
// 75 s old -- see online.php. Only where the licence is asked (main.cpp: the shipped game, never a headless run);
// V2_ONLINE_FORCE=1 pings from any build, for testing.
// ...AND GONE THE MOMENT IT QUITS (user 2026-10-29: "how long does it take for the player online to go back to 0? ...
// could we speed it up?"): onlineBye, from onShutdown, says so (&off=1) -- one ask of at most kOnlineByeMs, so a
// dead network never holds the quit. A crash or a pulled cable still drops off when the 75 s run out; the asks
// went from 60 s to 30 s apart so that window could shrink from 150 s.
inline constexpr double kOnlinePingS = 30.0;
inline constexpr int kOnlineByeMs = 1500;
inline std::atomic<bool> gOnlineOn{false};
inline std::atomic<bool> gOnlineSaid{false};   // a ping has gone out (no goodbye for a PC the site never heard from)
inline void onlineTick() {
    static ULONGLONG next = 0;
    static std::atomic<bool> busy{false};
    const ULONGLONG now = GetTickCount64();
    if (!gOnlineOn || now < next || busy.exchange(true)) return;
    next = now + ULONGLONG(kOnlinePingS * 1000.0);
    gOnlineSaid = true;
    std::thread([] {
        DWORD status = 0;
        std::string body;
        voxelbitGet("online.php", "pc=" + licensePcId(), &status, &body);
        busy = false;
    }).detach();
}
inline void onlineBye() {
    if (!gOnlineOn || !gOnlineSaid) return;
    gOnlineOn = false;   // (no ping after it)
    DWORD status = 0;
    std::string body;
    voxelbitGet("online.php", "pc=" + licensePcId() + "&off=1", &status, &body, kOnlineByeMs);
}

// IS THIS KEY A PAID COPY, ON THIS PC?
inline LicenseAnswer licenseAsk(const std::string &key) {
    static const std::string pc = licensePcId();
    DWORD status = 0;
    std::string body;
    if (!licenseGet("key=" + key + "&pc=" + pc, &status, &body)) return LicenseAnswer::NoAnswer;
    // ONLY A REAL ANSWER COUNTS: a 200 that says one or the other. A proxy page, a 5xx or a captive
    // portal is "no answer", never "invalid" -- a hotel's wifi must not cost a player their key
    if (status == 200 && body.find("\"valid\":true") != std::string::npos) return LicenseAnswer::Valid;
    if (status == 200 && body.find("\"taken\":true") != std::string::npos) return LicenseAnswer::Taken;
    if (status == 200 && body.find("\"valid\":false") != std::string::npos) return LicenseAnswer::Invalid;
    return LicenseAnswer::NoAnswer;
}

// THE KEY THIS PC BOUGHT FROM THE GAME (the panel's buy button opens buy.php?pc=<this id>, and the key the payment
// makes is bound to it -- see license.php): "" until the payment has gone through
inline std::string licenseClaim() {
    static const std::string pc = licensePcId();
    if (pc.empty()) return "";
    DWORD status = 0;
    std::string body;
    if (!licenseGet("pc=" + pc, &status, &body) || status != 200) return "";
    const size_t at = body.find("\"key\":\"");
    if (body.find("\"valid\":true") == std::string::npos || at == std::string::npos) return "";
    const size_t from = at + 7, to = body.find('"', from);
    return to == std::string::npos ? "" : licenseNormalize(body.substr(from, to - from));
}
inline std::string licenseBuyUrl() { return std::string(kLicenseBuyUrl) + "?pc=" + licensePcId(); }

inline std::string licenseFile() {
    const char *base = std::getenv("LOCALAPPDATA");
    return base && *base ? std::string(base) + "/voxelbit-license.txt" : std::string();
}
inline bool licenseLoad(std::string *key, long long *goodAt) {
    FILE *f = std::fopen(licenseFile().c_str(), "rb");
    if (!f) return false;
    char k[64] = {};
    long long t = 0;
    const int n = std::fscanf(f, "%63s %lld", k, &t);
    std::fclose(f);
    if (n < 1) return false;
    *key = licenseNormalize(k);
    *goodAt = n >= 2 ? t : 0;
    return !key->empty();
}
inline void licenseSave(const std::string &key, long long goodAt) {
    if (FILE *f = std::fopen(licenseFile().c_str(), "wb")) {
        std::fprintf(f, "%s %lld\n", key.c_str(), goodAt);
        std::fclose(f);
    }
}

// ...WHAT A KEY ALREADY ON ANOTHER PC IS TOLD (the support address is the site's support_email)
inline constexpr const char *kLicenseTakenMsg =
    "that key is already used on another pc -- a key plays on one pc. new pc? email voxelbitmail@gmail.com to move it.";

// -- THE UNLOCK, IN THE GAME ------------------------------------------------------------------------------------
//
// (user 2026-10-24: "they can download the game, the game make sure it works on the players machine. then it has a
// stripe prompt within the game.") The download is free. The game loads and runs as it always does -- the player sees
// it working on their own PC, at their own frame rate -- and only then is the world held behind the buy panel
// (drawBuyPanel, ui/app_gui.cpp). Its buy button opens Stripe in the browser with this PC's id (licenseBuyUrl); while it
// waits the game asks license.php?pc= every kLicensePollS and unlocks itself the moment the payment lands. A key bought
// on the website is typed in instead. (Until 10-23 a Win32 window asked for the key BEFORE the loading screen, so a
// player paid before they knew the game would run.)
//
// THE ASKING IS ON A WORKER, a few seconds at worst (licenseGet's timeouts), so a frame never waits on the network.
// The worker holds the state by shared_ptr and is detached: a quit mid-question does not wait for it.
inline constexpr double kLicensePollS = 4.0;

class LicenseUnlock {
  public:
    enum class State { Unlocked, Checking, Locked };

    // THE SAVED KEY, ASKED QUIETLY while the world loads: valid (or offline within kLicenseOfflineDays) -> Unlocked,
    // and a returning player never sees the panel. No key -> the PC's own (bought from the game on an earlier
    // install), then Locked.
    void start() {
        s_->state = State::Checking;
        run([](Shared &s) {
            std::string key;
            long long goodAt = 0;
            const long long now = static_cast<long long>(std::time(nullptr));
            if (!gLicenseNewCustomer && licenseLoad(&key, &goodAt)) {
                const LicenseAnswer a = licenseAsk(key);
                if (a == LicenseAnswer::Valid) return s.unlock(key, "v2: license ok\n");
                if (a == LicenseAnswer::NoAnswer && goodAt > 0 && now - goodAt < 86400LL * kLicenseOfflineDays) {
                    std::printf("v2: license server unreachable -- playing offline on a key checked %lld day(s) ago\n",
                                (now - goodAt) / 86400);
                    s.state = State::Unlocked;
                    return;
                }
                s.say(a == LicenseAnswer::Invalid ? "your saved key is no longer valid (was it refunded?)"
                      : a == LicenseAnswer::Taken ? kLicenseTakenMsg
                                                  : "voxelbit.net can't be reached -- connect to the internet to check your key");
            }
            const std::string mine = licenseClaim();
            if (!mine.empty()) return s.unlock(mine, "v2: license found for this pc\n");
            std::printf("v2: no license -- the buy panel shows once the world is up\n");
            s.state = State::Locked;
        });
    }
    void holdForTest() { s_->state = State::Locked; }   // (V2_LICENSE_FORCE=panel -- see main.cpp)
    State state() const { return s_->state; }
    bool blocking() const { return s_->state != State::Unlocked; }
    bool busy() const { return s_->busy; }
    bool waiting() const { return s_->waiting; }   // the browser was sent to Stripe; asking for the key
    std::string message() const {
        std::lock_guard<std::mutex> l(s_->m);
        return s_->msg;
    }

    // THE BUY BUTTON: Stripe in the browser, and from now on the key is asked for every kLicensePollS (tick)
    void buy() {
        licenseOpenUrl(licenseBuyUrl());
        s_->waiting = true;
        s_->say("finish paying in your browser -- the game unlocks by itself");
        nextPoll_ = GetTickCount64() + ULONGLONG(kLicensePollS * 1000.0);
    }
    // A KEY TYPED IN THE PANEL (bought on the website, or on this PC before Windows was reinstalled)
    void submit(const std::string &typed) {
        const std::string key = licenseNormalize(typed);
        if (key.empty()) return s_->say("that isn't a key -- it looks like VXB-XXXX-XXXX-XXXX-XXXX");
        s_->say("checking...");
        run([key](Shared &s) {
            const LicenseAnswer a = licenseAsk(key);
            if (a == LicenseAnswer::Valid) return s.unlock(key, "v2: license accepted and saved\n");
            s.say(a == LicenseAnswer::Invalid ? "that key isn't valid -- check it against your email"
                  : a == LicenseAnswer::Taken ? kLicenseTakenMsg
                                              : "voxelbit.net can't be reached -- check your internet and try again");
        });
    }
    // EACH FRAME, ON THE GAME'S THREAD: the next payment check when one is due
    void tick() {
        if (!s_->waiting || s_->state != State::Locked || s_->busy || GetTickCount64() < nextPoll_) return;
        nextPoll_ = GetTickCount64() + ULONGLONG(kLicensePollS * 1000.0);
        run([](Shared &s) {
            const std::string key = licenseClaim();
            if (!key.empty()) s.unlock(key, "v2: paid -- license found for this pc\n");
        });
    }

  private:
    struct Shared {
        std::atomic<State> state{State::Unlocked};   // (never started = not the shipped game: nothing to unlock)
        std::atomic<bool> busy{false}, waiting{false};
        std::mutex m;
        std::string msg;
        void say(const std::string &t) {
            std::lock_guard<std::mutex> l(m);
            msg = t;
        }
        void unlock(const std::string &key, const char *log) {
            if (!gLicenseNewCustomer) licenseSave(key, static_cast<long long>(std::time(nullptr)));
            std::printf("%s", log);
            say("");
            state = State::Unlocked;
        }
    };
    template <class F> void run(F fn) {
        if (s_->busy.exchange(true)) return;
        std::thread([s = s_, fn] {
            fn(*s);
            std::fflush(stdout);
            s->busy = false;
        }).detach();
    }
    std::shared_ptr<Shared> s_ = std::make_shared<Shared>();
    ULONGLONG nextPoll_ = 0;
};

// THE ONE UNLOCK: started in main.cpp for the shipped game only, read by the panel and by the input it holds back
inline LicenseUnlock &licenseUnlock() {
    static LicenseUnlock u;
    return u;
}

}  // namespace v2
