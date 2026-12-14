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
// SIGNED ANSWERS (user 2026-12-14: "pursue the rest of the fixes" -- fix 2): every ask carries &n=, 16 random bytes, and
// only an answer the server SIGNED over that n (ECDSA P-256, kLicensePub; the private half is the server's alone --
// website/vb-pay.php vb_sign) counts. A faked server (a hosts-file line, a proxy) or a replayed old answer is "no
// answer". The saved key keeps the server's last signed "valid" beside it, and the offline days run from the SERVER's
// time inside it -- so a hand-written licence file unlocks nothing, online or off. (A file from before 12-14 has no
// proof: one online start writes it.)
//
// ONE KEY, ONE PC (user 2026-10-19: "have 1 key to 1 PC"): every check carries &pc=, this computer's id (licensePcId),
// and the first PC to check a key in owns it -- see license.php. Another PC with the same key is told "taken".
// ---------------------------------------------------------------------------
#pragma once

#include <windows.h>
#include <shellapi.h>
#include <winhttp.h>
#include <bcrypt.h>

#include <algorithm>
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

// THE PLAYERS' COPY, MARKED IN THE FILE (user 2026-12-14: "how locked up is our exe file?" -> fix 1, "go ahead"): until
// now the shipped game was known by its NAME (voxelbit.exe), so renaming it skipped the trial and the buy panel, and the
// test knobs (V2_TRIAL_SECONDS, V2_LICENSE_FORCE=new's fresh trial, V2_BUY_KEY's [B]) worked in the players' exe too.
// The build is ONE exe for the developer's launchers and the players, so the difference is a byte: these 16 bytes end
// in 0 in every build, and tools/package.py's stage turns the last one to 1 in the staged copy (finding the 15 random
// bytes before it -- no text, so nothing in the file names it). shippedBuild() then holds whatever the file is called:
// the licence always asked, the knobs ignored. Read through volatile, so the compiler cannot fold the 0 it was built
// with. Honest ceiling as before: a patched exe can still skip it -- this ends the no-skill ways.
inline volatile unsigned char gBuildMark[16] = {0x0e, 0xc8, 0x3b, 0xdc, 0x48, 0xf9, 0xfd, 0x41,
                                                0xb6, 0x45, 0x8d, 0xe5, 0x4a, 0xcb, 0xd8, 0x00};
inline bool shippedBuild() { return gBuildMark[15] == 1; }

enum class LicenseAnswer { Valid, Invalid, Taken, NoAnswer };

// A NEW CUSTOMER, FOR TESTING ON A PC THAT HAS BOUGHT (V2_LICENSE_FORCE=new, tools/launcher-buy-test.lnk; user 2026-10-24: "can
// we test this system for myself"): the saved key is not read and not written, and this run's PC id is a fresh one
// (licensePcId), so the server knows nothing of it -- the whole first-launch path, buy included, as a stranger sees it.
inline bool gLicenseNewCustomer = false;

// THIS PC'S ID, as license.php keeps it: 32 hex of SHA-256("voxelbit-pc-1:" + Windows' MachineGuid) -- the same on
// every launch and every install of the game, new only when Windows itself is reinstalled. Hashed so the raw id never
// leaves the machine. (The system drive's volume serial when the registry will not say; "" if neither, which the
// server treats as an old game -- see license.php.)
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

// THE SERVER'S PUBLIC KEY (X then Y, P-256) -- website/vb-private/license-sign.pem's other half (backed up in
// %USERPROFILE%\.voxelbit\license-sign.pem). A new key means a new game release before the server may switch to it.
inline constexpr unsigned char kLicensePub[64] = {
    0x10, 0xe0, 0x1a, 0x9f, 0x6d, 0x0f, 0x93, 0x54, 0xed, 0xc2, 0xc6, 0x2e, 0xb3, 0x58, 0x9f, 0x62,
    0x56, 0x98, 0xaa, 0xd9, 0x89, 0x84, 0x1c, 0xdd, 0xa3, 0x71, 0x44, 0xde, 0x42, 0x78, 0x66, 0x89,
    0x1c, 0xd7, 0x96, 0x89, 0x13, 0x69, 0x49, 0x9f, 0x84, 0x93, 0x37, 0x0a, 0x19, 0x85, 0x28, 0x7e,
    0x99, 0x26, 0xf7, 0xea, 0x57, 0x41, 0x0a, 0xfd, 0x0c, 0x7a, 0xaf, 0x21, 0x05, 0x13, 0xfa, 0x3c};

inline std::string licenseHex(const unsigned char *p, size_t n) {
    static const char *kHex = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < n; ++i) out += kHex[p[i] >> 4], out += kHex[p[i] & 15];
    return out;
}
// 16 random bytes as 32 hex: the n of one ask
inline std::string licenseNonce() {
    unsigned char b[16] = {};
    BCryptGenRandom(nullptr, b, sizeof b, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return licenseHex(b, sizeof b);
}
// DID THE SERVER SIGN `msg`? `sigHex` is 128 hex, r then s
inline bool licenseVerify(const std::string &msg, const std::string &sigHex) {
    if (sigHex.size() != 128) return false;
    unsigned char sig[64];
    for (int i = 0; i < 64; ++i) {
        auto nib = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
        const int hi = nib(sigHex[2 * i]), lo = nib(sigHex[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        sig[i] = (unsigned char)(hi << 4 | lo);
    }
    unsigned char h[32] = {};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, (PUCHAR)msg.data(), ULONG(msg.size()), h, sizeof h) != 0) return false;
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) != 0) return false;
    unsigned char blob[sizeof(BCRYPT_ECCKEY_BLOB) + 64];
    auto *hdr = reinterpret_cast<BCRYPT_ECCKEY_BLOB *>(blob);
    hdr->dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
    hdr->cbKey = 32;
    std::memcpy(blob + sizeof(BCRYPT_ECCKEY_BLOB), kLicensePub, 64);
    BCRYPT_KEY_HANDLE key = nullptr;
    bool ok = BCryptImportKeyPair(alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, blob, sizeof blob, 0) == 0 &&
              BCryptVerifySignature(key, nullptr, h, sizeof h, sig, sizeof sig, 0) == 0;
    if (key) BCryptDestroyKey(key);
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}
// "name":"text" and "name":123 out of the server's one-line JSON ("" / -1 when absent)
inline std::string licenseJsonStr(const std::string &body, const char *name) {
    const std::string tag = std::string("\"") + name + "\":\"";
    const size_t at = body.find(tag);
    if (at == std::string::npos) return "";
    const size_t from = at + tag.size(), to = body.find('"', from);
    return to == std::string::npos ? "" : body.substr(from, to - from);
}
inline long long licenseJsonNum(const std::string &body, const char *name) {
    const std::string tag = std::string("\"") + name + "\":";
    const size_t at = body.find(tag);
    if (at == std::string::npos) return -1;
    const char *p = body.c_str() + at + tag.size();
    if (*p < '0' || *p > '9') return -1;
    return std::atoll(p);
}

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
inline bool voxelbitGet(const char *script, const std::string &query, DWORD *status, std::string *body, int timeoutMs = 0) {
    *status = 0;
    body->clear();
    HINTERNET ses = WinHttpOpen(L"voxelbit", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return false;
    if (timeoutMs > 0) WinHttpSetTimeouts(ses, timeoutMs, timeoutMs, timeoutMs, timeoutMs);
    else WinHttpSetTimeouts(ses, 5000, 5000, 6000, 6000);
    // (V2_LICENSE_HOST=<name>, the developer's build only: another host for the asks -- a dead one tests the offline days,
    //  any other tests that an unsigned answer counts for nothing. Never in the players' copy, as with every knob)
    static const std::wstring host = [] {
        const char *e = shippedBuild() ? nullptr : std::getenv("V2_LICENSE_HOST");
        return e && *e ? std::wstring(e, e + std::strlen(e)) : std::wstring(kLicenseHost);
    }();
    HINTERNET con = WinHttpConnect(ses, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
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

// THE PROOF A KEY WAS GOOD: the server's signed "valid" -- the n it answered, its time, its signature -- kept in the
// licence file, so the offline days count from a time the server signed and not from a number anyone can type
struct LicenseProof {
    std::string n, sig;
    long long ts = 0;
    bool holds(const std::string &key) const {
        return ts > 0 && licenseVerify("vb-license-1\n" + n + "\n" + licensePcId() + "\n" + key + "\nvalid\n" + std::to_string(ts), sig);
    }
};

// ONE SIGNED ASK OF license.php: the verdict (valid / invalid / taken) when the server signed it over our n, our pc
// and `key` (the key we asked about, or -- a claim -- the one it named); NoAnswer otherwise. ONLY A REAL ANSWER COUNTS:
// a proxy page, a 5xx, a captive portal or a forgery is "no answer", never "invalid" -- a hotel's wifi must not cost a
// player their key
inline LicenseAnswer licenseSignedAsk(const std::string &query, const std::string &askedKey, std::string *namedKey,
                                      LicenseProof *proof) {
    const std::string pc = licensePcId(), n = licenseNonce();
    DWORD status = 0;
    std::string body;
    if (!licenseGet(query + "&n=" + n, &status, &body) || status != 200) return LicenseAnswer::NoAnswer;
    const bool valid = body.find("\"valid\":true") != std::string::npos;
    const bool taken = body.find("\"taken\":true") != std::string::npos;
    if (!valid && body.find("\"valid\":false") == std::string::npos) return LicenseAnswer::NoAnswer;
    const char *verdict = valid ? "valid" : taken ? "taken" : "invalid";
    std::string key = askedKey;
    if (askedKey.empty() && valid) key = licenseJsonStr(body, "key");
    const long long ts = licenseJsonNum(body, "ts");
    const std::string sig = licenseJsonStr(body, "sig");
    if (ts <= 0 || !licenseVerify("vb-license-1\n" + n + "\n" + pc + "\n" + key + "\n" + verdict + "\n" + std::to_string(ts), sig))
        return LicenseAnswer::NoAnswer;
    if (namedKey) *namedKey = key;
    if (proof && valid) proof->n = n, proof->ts = ts, proof->sig = sig;
    return valid ? LicenseAnswer::Valid : taken ? LicenseAnswer::Taken : LicenseAnswer::Invalid;
}

// IS THIS KEY A PAID COPY, ON THIS PC?
inline LicenseAnswer licenseAsk(const std::string &key, LicenseProof *proof) {
    return licenseSignedAsk("key=" + key + "&pc=" + licensePcId(), key, nullptr, proof);
}

// THE KEY THIS PC BOUGHT FROM THE GAME (the panel's buy button opens buy.php?pc=<this id>, and the key the payment
// makes is bound to it -- see license.php): "" until the payment has gone through
inline std::string licenseClaim(LicenseProof *proof) {
    if (licensePcId().empty()) return "";
    std::string key;
    if (licenseSignedAsk("pc=" + licensePcId(), "", &key, proof) != LicenseAnswer::Valid) return "";
    return licenseNormalize(key) == key ? key : "";
}
inline std::string licenseBuyUrl() { return std::string(kLicenseBuyUrl) + "?pc=" + licensePcId(); }

inline std::string licenseFile() {
    const char *base = std::getenv("LOCALAPPDATA");
    return base && *base ? std::string(base) + "\\voxelbit-license.txt" : std::string();
}
// THE FILE: "<key> <time found good> <n> <server time> <signature>" -- the last three the proof (LicenseProof); a file
// from before 12-14 has only the first two, and so no offline days until one online start re-writes it
inline bool licenseLoad(std::string *key, LicenseProof *proof) {
    FILE *f = std::fopen(licenseFile().c_str(), "rb");
    if (!f) return false;
    char k[64] = {}, n[40] = {}, sig[140] = {};
    long long t = 0, ts = 0;
    const int got = std::fscanf(f, "%63s %lld %39s %lld %139s", k, &t, n, &ts, sig);
    std::fclose(f);
    if (got < 1) return false;
    *key = licenseNormalize(k);
    if (got == 5) proof->n = n, proof->ts = ts, proof->sig = sig;
    return !key->empty();
}
inline void licenseSave(const std::string &key, const LicenseProof &proof) {
    if (FILE *f = std::fopen(licenseFile().c_str(), "wb")) {
        std::fprintf(f, "%s %lld %s %lld %s\n", key.c_str(), static_cast<long long>(std::time(nullptr)),
                     proof.n.empty() ? "-" : proof.n.c_str(), proof.ts, proof.sig.empty() ? "-" : proof.sig.c_str());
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

// -- TEN MINUTES FREE, THEN BUY (user 2026-11-05: "they can play for 10 minutes for free. then after 10 minutes, it
// requires them to buy it/enter a key. similar to how it was before, but just let them play for 10 minutes first").
// A PC with no key plays kTrialSeconds of real play -- the world up, the window in front, not paused -- and then the
// buy panel holds the world exactly as it did on 10-24. The time used is kept on the PC in TWO places (a file beside
// the key and a value under HKCU\Software\voxelbit) and the larger one counts, so a reinstall or a deleted file does
// not hand out another trial. Honest ceiling: someone who finds both can reset it -- as with the key, this stops
// casual use, not a determined cracker. A new customer (V2_LICENSE_FORCE=new) neither reads nor writes either, so every
// test run starts a fresh trial. V2_TRIAL_SECONDS=<n> shortens it for testing (trial.bat: 60).
// ...AND ON THE SERVER (user 2026-12-14: "pursue the rest of the fixes"): deleting both no longer resets it. trial.php
// keeps the largest time it has heard for this PC's id AND for a second id read from the PC's firmware (trialHwId -- a
// changed MachineGuid does not start a new hour), and signs its answer like license.php. The game asks it at the
// start and every kTrialSyncS of play, plays max(its own, the server's), and keeps the server's last signed answer under
// HKCU\Software\voxelbit "p". A start that cannot reach the server plays on only with such a signed answer kept; a
// PC that never reached it is asked to connect first (the panel says so and keeps asking).
inline constexpr double kTrialSeconds = 3600.0;   // 1 hour (user 2026-12-13: "make the free trial 1 hour instead of 30 minutes ... so they can play for an hour before the buy panel pops up"; was 1800 since 11-17, 600 before)
inline double trialLimit() {
    static const double s = [] {
        if (shippedBuild()) return kTrialSeconds;   // (the players' copy: no knob -- see gBuildMark)
        const char *e = std::getenv("V2_TRIAL_SECONDS");
        const double v = e && *e ? std::atof(e) : 0.0;
        return v > 0.0 ? v : kTrialSeconds;
    }();
    return s;
}
inline std::string trialFile() {
    const char *base = std::getenv("LOCALAPPDATA");
    return base && *base ? std::string(base) + "\\voxelbit-trial.txt" : std::string();
}
// (A new customer's test starts from nothing on the developer's build only. In the players' copy V2_LICENSE_FORCE=new
// still plays as a stranger -- tools/launcher-buy-test.lnk -- but on THIS PC's trial, or it would be an endless one:
// reset it for a test by deleting %LOCALAPPDATA%\voxelbit-trial.txt and HKCU\Software\voxelbit's "t".)
inline bool trialKeptForThisRun() { return !gLicenseNewCustomer || shippedBuild(); }
inline constexpr double kTrialSyncS = 60.0;

// THE PC'S SECOND ID, FROM ITS FIRMWARE (SMBIOS): the system UUID and the motherboard's serial, hashed -- "" when either
// is a factory placeholder (all 0 / all F / the common 03000200-0400-... default, "Default string", "To be filled by
// O.E.M." and the like), since two strangers' PCs with the same placeholder must never share an hour.
inline std::string trialHwId() {
    static const std::string once = [] {
        const UINT size = GetSystemFirmwareTable('RSMB', 0, nullptr, 0);
        if (size < 8) return std::string();
        std::string raw(size, '\0');
        if (GetSystemFirmwareTable('RSMB', 0, raw.data(), size) != size) return std::string();
        const unsigned char *d = reinterpret_cast<const unsigned char *>(raw.data()) + 8;   // (RawSMBIOSData's header)
        const unsigned char *end = d + std::min<size_t>(*reinterpret_cast<const DWORD *>(raw.data() + 4), size - 8);
        std::string uuid, serial;
        auto str = [](const unsigned char *st, const unsigned char *e, int idx) {   // the idx'th string after a structure
            const unsigned char *p = st;
            for (int i = 1; idx > 0 && p < e && *p; ++i) {
                const unsigned char *q = p;
                while (q < e && *q) ++q;
                if (i == idx) return std::string(reinterpret_cast<const char *>(p), q - p);
                p = q + 1;
            }
            return std::string();
        };
        while (d + 4 <= end) {
            const unsigned char type = d[0], len = d[1];
            if (len < 4 || d + len > end) break;
            const unsigned char *st = d + len, *q = st;   // the strings run to a double 0
            while (q + 1 < end && (q[0] || q[1])) ++q;
            if (type == 1 && len >= 0x18) {
                bool zero = true, ff = true;
                for (int i = 0; i < 16; ++i) zero &= d[8 + i] == 0, ff &= d[8 + i] == 0xff;
                static const unsigned char kDefault[16] = {0, 2, 0, 3, 0, 4, 0, 5, 0, 6, 0, 7, 0, 8, 0, 9};
                if (!zero && !ff && std::memcmp(d + 8, kDefault, 16) != 0) uuid = licenseHex(d + 8, 16);
            }
            if (type == 2 && len >= 8) serial = str(st, end, d[7]);
            if (type == 127) break;
            d = q + 2;
        }
        std::string low;
        for (char c : serial) if (!std::isspace(static_cast<unsigned char>(c))) low += char(std::tolower(static_cast<unsigned char>(c)));
        const bool fake = low.size() < 4 || low.find("default") != std::string::npos || low.find("o.e.m") != std::string::npos ||
                          low.find("filled") != std::string::npos || low.find("none") != std::string::npos ||
                          low.find("serial") != std::string::npos || low.find_first_not_of("0") == std::string::npos;
        if (uuid.empty() || fake) return std::string();
        const std::string msg = "voxelbit-hw-1:" + uuid + "|" + serial;
        unsigned char h[32] = {};
        if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, (PUCHAR)msg.data(), ULONG(msg.size()), h, sizeof h) != 0)
            return std::string();
        return licenseHex(h, 16);
    }();
    return once;
}

// THE SERVER'S SIGNED WORD ON THIS PC'S HOUR, as kept under HKCU "p": "<used> <n> <ts> <sig> <tid or ->"
inline double trialProofUsed(const std::string &rec) {
    char n[40] = {}, sig[140] = {}, tid[40] = {};
    long long used = 0, ts = 0;
    if (std::sscanf(rec.c_str(), "%lld %39s %lld %139s %39s", &used, n, &ts, sig, tid) != 5) return -1.0;
    const std::string t = std::strcmp(tid, "-") == 0 ? "" : tid;
    const std::string msg = "vb-trial-1\n" + std::string(n) + "\n" + licensePcId() + "\n" + t + "\n" + std::to_string(used) +
                            "\n" + std::to_string(ts);
    return licenseVerify(msg, sig) ? double(used) : -1.0;
}
// ASK trial.php (a worker's call: a few seconds at worst): this PC has played `used`; the server's largest, signed, or
// false. A good answer is kept as the proof.
inline bool trialAsk(double used, double *serverUsed) {
    const std::string pc = licensePcId(), tid = trialHwId(), n = licenseNonce();
    if (pc.empty()) return false;
    DWORD status = 0;
    std::string body;
    const long long u = static_cast<long long>(used + 0.5);
    if (!voxelbitGet("trial.php", "pc=" + pc + "&tid=" + tid + "&used=" + std::to_string(u) + "&n=" + n, &status, &body) ||
        status != 200)
        return false;
    const long long su = licenseJsonNum(body, "used"), ts = licenseJsonNum(body, "ts");
    const std::string sig = licenseJsonStr(body, "sig");
    if (su < 0 || ts <= 0 ||
        !licenseVerify("vb-trial-1\n" + n + "\n" + pc + "\n" + tid + "\n" + std::to_string(su) + "\n" + std::to_string(ts), sig))
        return false;
    *serverUsed = double(su);
    const std::string rec = std::to_string(su) + " " + n + " " + std::to_string(ts) + " " + sig + " " + (tid.empty() ? "-" : tid);
    const std::wstring w(rec.begin(), rec.end());
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\voxelbit", L"p", REG_SZ, w.c_str(), DWORD((w.size() + 1) * sizeof(wchar_t)));
    return true;
}

inline double trialLoadUsed(bool *proved = nullptr) {
    if (proved) *proved = false;
    if (!trialKeptForThisRun()) return 0.0;
    double used = 0.0;
    wchar_t rec[512] = {};
    DWORD recBytes = sizeof rec;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\voxelbit", L"p", RRF_RT_REG_SZ, nullptr, rec, &recBytes) == ERROR_SUCCESS) {
        std::string r;
        for (const wchar_t *c = rec; *c; ++c) r += char(*c < 128 ? *c : '?');
        const double pu = trialProofUsed(r);
        if (pu >= 0.0) {
            used = pu;
            if (proved) *proved = true;
        }
    }
    if (FILE *f = std::fopen(trialFile().c_str(), "rb")) {
        double t = 0.0;
        if (std::fscanf(f, "%lf", &t) == 1 && t > used) used = t;
        std::fclose(f);
    }
    DWORD v = 0, bytes = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\voxelbit", L"t", RRF_RT_REG_DWORD, nullptr, &v, &bytes) == ERROR_SUCCESS &&
        double(v) > used)
        used = double(v);
    return used;
}
inline void trialSaveUsed(double used) {
    if (!trialKeptForThisRun()) return;
    if (FILE *f = std::fopen(trialFile().c_str(), "wb")) {
        std::fprintf(f, "%.0f\n", used);
        std::fclose(f);
    }
    const DWORD v = DWORD(used + 0.5);
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\voxelbit", L"t", REG_DWORD, &v, sizeof v);
}

class LicenseUnlock {
    struct Shared;   // (below; trialBegin takes it)

  public:
    // Trial: no key yet, playing the free minutes (not blocking); Locked: the buy panel holds the world
    enum class State { Unlocked, Checking, Trial, Locked };

    // THE SAVED KEY, ASKED QUIETLY while the world loads: valid (or offline within kLicenseOfflineDays) -> Unlocked,
    // and a returning player never sees the panel. No key -> the PC's own (bought from the game on an earlier
    // install), then Locked.
    void start() {
        s_->state = State::Checking;
        run([](Shared &s) {
            std::string key;
            LicenseProof saved;
            const long long now = static_cast<long long>(std::time(nullptr));
            if (!gLicenseNewCustomer && licenseLoad(&key, &saved)) {
                LicenseProof fresh;
                const LicenseAnswer a = licenseAsk(key, &fresh);
                if (a == LicenseAnswer::Valid) return s.unlock(key, fresh, "v2: license ok\n");
                // OFFLINE: on the server's own signed "valid" for this key on this PC, within kLicenseOfflineDays of the
                // server's time inside it (not a time written in the file)
                const long long age = now - saved.ts;
                if (a == LicenseAnswer::NoAnswer && saved.holds(key) && age > -2 * 86400LL && age < 86400LL * kLicenseOfflineDays) {
                    std::printf("v2: license server unreachable -- playing offline on a key checked %lld day(s) ago\n",
                                std::max(0LL, age / 86400));
                    s.state = State::Unlocked;
                    return;
                }
                s.say(a == LicenseAnswer::Invalid ? "your saved key is no longer valid (was it refunded?)"
                      : a == LicenseAnswer::Taken ? kLicenseTakenMsg
                                                  : "voxelbit.net can't be reached -- connect to the internet to check your key");
            }
            LicenseProof claimed;
            const std::string mine = licenseClaim(&claimed);
            if (!mine.empty()) return s.unlock(mine, claimed, "v2: license found for this pc\n");
            trialBegin(s);
        });
    }
    // NO KEY: THE FREE MINUTES FIRST, while any are left (see kTrialSeconds) -- max(this PC's own count, the server's)
    static void trialBegin(Shared &s) {
        bool proved = false;
        s.trialUsed = trialLoadUsed(&proved);
        if (trialKeptForThisRun()) {
            double server = 0.0;
            if (trialAsk(s.trialUsed, &server)) {
                s.trialUsed = std::max(s.trialUsed, server);
                proved = true;
            }
            if (!proved) {   // (never heard from the server on this PC: no hour without it -- tick() keeps asking)
                s.trialNeedsNet = true;
                s.say("connect to the internet to start your free hour");
                std::printf("v2: no license, and the trial server can't be reached -- the buy panel asks to connect\n");
                s.state = State::Locked;
                return;
            }
        }
        s.trialNeedsNet = false;
        if (s.trialUsed < trialLimit()) {
            s.say("");
            std::printf("v2: no license -- free trial, %.0f s of %.0f s left\n", trialLimit() - s.trialUsed, trialLimit());
            s.state = State::Trial;
            return;
        }
        s.trialOver = true;
        s.say("");
        std::printf("v2: no license and the free trial is used up -- the buy panel shows once the world is up\n");
        s.state = State::Locked;
    }
    void holdForTest() { s_->state = State::Locked; }   // (V2_LICENSE_FORCE=panel -- see main.cpp)
    void releaseForTest() { s_->state = State::Unlocked; }   // (ui.bat's [B] -- V2_BUY_KEY, app_input.cpp)
    State state() const { return s_->state; }
    bool blocking() const { return s_->state != State::Unlocked && s_->state != State::Trial; }
    bool inTrial() const { return s_->state == State::Trial; }
    bool trialOver() const { return s_->trialOver; }   // (the panel says why it is there)
    bool needsNet() const { return s_->trialNeedsNet; }   // (no hour yet: the trial server was never reached)
    double trialLeft() const { return trialLimit() - s_->trialUsed; }

    // EACH FRAME OF THE TRIAL, ON THE GAME'S THREAD: `dt` seconds of play when `playing` (the world up, the window in
    // front, not paused). Written down every kTrialSaveS so a quit or a crash loses a few seconds at most; at the limit
    // the world is held behind the buy panel.
    void trialTick(double dt, bool playing) {
        if (s_->state != State::Trial || !playing) return;
        s_->trialUsed += dt;
        if (s_->trialUsed >= trialLimit()) {
            s_->trialUsed = trialLimit();
            trialSaveUsed(s_->trialUsed);
            trialSync(s_->trialUsed);
            s_->trialOver = true;
            std::printf("v2: the free trial is over (%.0f s) -- the buy panel holds the world\n", trialLimit());
            std::fflush(stdout);
            s_->state = State::Locked;
        } else if (s_->trialUsed - trialSaved_ >= kTrialSaveS) {
            trialSaveUsed(s_->trialUsed);
            trialSaved_ = s_->trialUsed;
        }
        if (s_->trialUsed - trialSynced_ >= kTrialSyncS) {
            trialSync(s_->trialUsed);
            trialSynced_ = s_->trialUsed;
        }
    }
    // THE SERVER TOLD, ON A DETACHED WORKER (never more than one at a time; a frame never waits on it)
    void trialSync(double used) {
        if (!trialKeptForThisRun() || s_->syncing.exchange(true)) return;
        std::thread([s = s_, used] {
            double server = 0.0;
            trialAsk(used, &server);
            s->syncing = false;
        }).detach();
    }
    bool busy() const { return s_->busy; }
    bool waiting() const { return s_->waiting; }   // the browser was sent to Stripe; asking for the key
    std::string message() const {
        std::lock_guard<std::mutex> l(s_->m);
        return s_->msg;
    }

    // THE BUY BUTTON: Stripe in the browser, and from now on the key is asked for every kLicensePollS (tick)
    void buy() {
        ShellExecuteA(nullptr, "open", licenseBuyUrl().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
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
            LicenseProof proof;
            const LicenseAnswer a = licenseAsk(key, &proof);
            if (a == LicenseAnswer::Valid) return s.unlock(key, proof, "v2: license accepted and saved\n");
            s.say(a == LicenseAnswer::Invalid ? "that key isn't valid -- check it against your email"
                  : a == LicenseAnswer::Taken ? kLicenseTakenMsg
                                              : "voxelbit.net can't be reached -- check your internet and try again");
        });
    }
    // EACH FRAME, ON THE GAME'S THREAD: the next payment check when one is due
    void tick() {
        // (NOT IN ui.bat's PREVIEW -- user 2026-11-20: "once its on the open checkout again screen.... it keeps dissapearing":
        //  the developer's PC already owns a key, so the first poll found it -- "paid -- license found for this pc" -- and
        //  let the game go. With V2_BUY_KEY (ui.bat's [B]) the panel is a look, never asked; [B] puts it away)
        static const bool kPreview = [] { const char *v = std::getenv("V2_BUY_KEY"); return v && *v == '1' && !shippedBuild(); }();
        if (kPreview) return;
        // (a PC the trial server never answered: ask again until it does, then the hour starts)
        if (s_->trialNeedsNet && s_->state == State::Locked && !s_->waiting && !s_->busy && GetTickCount64() >= nextPoll_) {
            nextPoll_ = GetTickCount64() + ULONGLONG(kLicensePollS * 1000.0);
            run([](Shared &s) { trialBegin(s); });
            return;
        }
        if (!s_->waiting || s_->state != State::Locked || s_->busy || GetTickCount64() < nextPoll_) return;
        nextPoll_ = GetTickCount64() + ULONGLONG(kLicensePollS * 1000.0);
        run([](Shared &s) {
            LicenseProof proof;
            const std::string key = licenseClaim(&proof);
            if (!key.empty()) s.unlock(key, proof, "v2: paid -- license found for this pc\n");
        });
    }

  private:
    struct Shared {
        std::atomic<State> state{State::Unlocked};   // (never started = not the shipped game: nothing to unlock)
        std::atomic<bool> busy{false}, waiting{false}, trialOver{false}, trialNeedsNet{false}, syncing{false};
        double trialUsed = 0.0;   // (written by start's worker BEFORE state turns Trial; the game's thread only after)
        std::mutex m;
        std::string msg;
        void say(const std::string &t) {
            std::lock_guard<std::mutex> l(m);
            msg = t;
        }
        void unlock(const std::string &key, const LicenseProof &proof, const char *log) {
            if (!gLicenseNewCustomer) licenseSave(key, proof);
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
    static constexpr double kTrialSaveS = 5.0;
    std::shared_ptr<Shared> s_ = std::make_shared<Shared>();
    ULONGLONG nextPoll_ = 0;
    double trialSaved_ = 0.0, trialSynced_ = 0.0;
};

// THE ONE UNLOCK: started in main.cpp for the shipped game only, read by the panel and by the input it holds back
inline LicenseUnlock &licenseUnlock() {
    static LicenseUnlock u;
    return u;
}

}  // namespace v2
