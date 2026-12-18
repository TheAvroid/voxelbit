// ---------------------------------------------------------------------------
// updater.cpp -- voxelbit.exe, THE LAUNCHER (user 2026-10-26: "rename the launcher exe file to just voxelbit.exe"):
// what the website's download button gives a player. It installs the game,
// keeps it up to date, and starts it.
//
// (user 2026-10-23: "the website will say download on the button, it downloads the launcher (which auto updates)";
//  2026-10-26: "start" -- "dont ask the user to update the launcher, just automatically update their launcher the next
//  time they open it"; unsigned for now: "I cant do the code signing cert because im not making any money yet".)
//
// ---------------------------------------------------------------------------
// WHAT IT DOES, EVERY TIME IT OPENS
// ---------------------------------------------------------------------------
//
//  1. NOT INSTALLED YET (run from Downloads): copies itself to %LOCALAPPDATA%\voxelbit\launcher\, makes the Start
//     menu and desktop shortcuts point at it, and starts that copy.
//  2. AN UPDATE CUT OFF LAST TIME (a journal left behind): put back exactly as it was.
//  3. THE MANIFEST: voxelbit.net/update/manifest.json and its signature, checked against kVbUpdatePubXY (pubkey.h) --
//     a manifest that does not verify is refused (whoever gets into the web host cannot hand players another game).
//  4. A NEWER LAUNCHER: downloaded, checked, and swapped in without a word (--swap), then started again.
//  5. THE GAME: every file the manifest names, against what is installed -- by the size, time and hash recorded at
//     the last update, or (a file it has never seen: the old installer's) by hashing it once. What differs comes down
//     in pieces, six at a time, each checked against its SHA-256; each file is put together and checked whole; only
//     then are they moved into place, under a journal -- so a crash or a power cut leaves the old game, never half of
//     a new one. Files the last version had and this one does not are removed; nothing else in the folder is touched
//     (the saves are not there anyway, and screenshots and the shader cache stay).
//  6. PLAY: the game, with the installer's own arguments (the manifest's run line), at once -- no button. Offline, the
//     installed game.
//
// NO WINDOW OF ITS OWN: all of it happens under the game's loading screen (see THE LOADING SCREEN at the end).
//
// The server side is tools/publish_update.py; the manifest format, the piece size, the compression and the key are
// shared with it. Change one, change both.
//
// TEST HOOKS (never needed by a player): VB_UPDATE_URL=<base url> (a local server), VB_INSTALL_DIR=<folder> (not the
// real install), --headless (no screen: update, log, exit 0 or 1; --shot <png> draws the screen to a picture), --no-install (run where it is), --no-self-update.
// Everything is logged to <install>\launcher.log.
// ---------------------------------------------------------------------------
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <compressapi.h>
#include <shlobj.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <objbase.h>
#include <tlhelp32.h>
#include <algorithm>

#include <io.h>
#include <share.h>   // (_SH_DENYNO: the log readable while it runs)
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <regex>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "pubkey.h"
// THE LOADING SCREEN -- the game's own (see the end of this file); updater/build.bat puts engine/src on the path
#include "platform/splash.h"
#include "core/defaults.h"

// THE MAIN MENU'S WEB PANEL, NOT HERE (2026-12-18: splash.h now draws fps.bat's main menu in Chromium -- platform/webpanel.h):
// the launcher has no Chromium and never hands the splash a panel (menuWeb_ stays null), so these are never called -- they are
// here only so it links without webpanel.cpp and CEF. available() false: as the game built without CEF.
namespace v2 {
bool WebPanel::available() { return false; }
bool WebPanel::hasBrowser() const { return false; }
void WebPanel::setAway(bool) {}
std::string WebPanel::title() const { return {}; }
bool WebPanel::loading() const { return false; }
void WebPanel::openChild(void *, const std::string &, int, int, int, int) {}
void WebPanel::close() {}
void WebPanel::exec(const std::string &) {}
}  // namespace v2

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "Cabinet.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")   // (the voxelbit:// link -- see PLAY FROM THE WEBSITE)

// THIS LAUNCHER'S OWN NUMBER: one more than the last published, on every launcher change. A launcher only ever moves
// UP to a newer number (never back to an older one a stale manifest names). tools/publish_update.py reads it.
// (v5, 2026-11-21: the loading screen is the engine's apple take -- splash.h kAppleFootPx 89, the bar under its foot)
#define VB_LAUNCHER_VERSION 12  // (12: the game's own white voxel row, the word under it; 11: the updating word in dark grey Jost, the apple falls once -- the loop point packed; 10: the website's Play -- the voxelbit:// link, and the download's code told to the site)
                                // (9: ReShade.ini seed-only) (6: 2026-11-24 -- the loading video as earth.bat has it, no white flash at the end;
                                // 7: "updating..." in the modern face, Jost with the LED run; 8: in capitals, and the
                                // install's share of the bar by its time, with "installing... x / y gb")

namespace fs = std::filesystem;

// ===========================================================================================================
// THE LOG -- <install>\launcher.log, a fresh one each run (and stdout under --headless)
// ===========================================================================================================
static std::mutex gLogMu;
static FILE *gLog = nullptr;
static bool gEcho = false;
static void logf(const char *fmt, ...) {
    std::lock_guard<std::mutex> lk(gLogMu);
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    SYSTEMTIME st;
    GetLocalTime(&st);
    if (gLog) fprintf(gLog, "%02d:%02d:%02d.%03d %s\n", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, buf), fflush(gLog);
    if (gEcho) printf("%s\n", buf), fflush(stdout);
}

static std::string narrow(const std::wstring &w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
static std::wstring widen(const std::string &s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), w.data(), n);
    return w;
}

// ===========================================================================================================
// JSON -- the manifest and the install record, both ours; a small reader and nothing more
// ===========================================================================================================
struct Json {
    enum T { Null, Bool, Num, Str, Arr, Obj } t = Null;
    double n = 0.0;
    bool b = false;
    std::string s;
    std::vector<Json> a;
    std::map<std::string, Json> o;
    const Json &operator[](const char *k) const {
        static const Json none;
        if (t != Obj) return none;
        auto it = o.find(k);
        return it == o.end() ? none : it->second;
    }
    const Json &operator[](size_t i) const {
        static const Json none;
        return t == Arr && i < a.size() ? a[i] : none;
    }
    int64_t i64() const { return int64_t(n); }
};
struct JsonReader {
    const char *p, *e;
    bool ok = true;
    void ws() { while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) ++p; }
    Json value() {
        Json v;
        ws();
        if (p >= e) { ok = false; return v; }
        if (*p == '{') {
            v.t = Json::Obj, ++p, ws();
            if (p < e && *p == '}') { ++p; return v; }
            for (;;) {
                ws();
                Json k = value();
                if (!ok || k.t != Json::Str) { ok = false; return v; }
                ws();
                if (p >= e || *p != ':') { ok = false; return v; }
                ++p;
                v.o[k.s] = value();
                ws();
                if (p < e && *p == ',') { ++p; continue; }
                if (p < e && *p == '}') { ++p; return v; }
                ok = false;
                return v;
            }
        }
        if (*p == '[') {
            v.t = Json::Arr, ++p, ws();
            if (p < e && *p == ']') { ++p; return v; }
            for (;;) {
                v.a.push_back(value());
                ws();
                if (p < e && *p == ',') { ++p; continue; }
                if (p < e && *p == ']') { ++p; return v; }
                ok = false;
                return v;
            }
        }
        if (*p == '"') {
            v.t = Json::Str, ++p;
            while (p < e && *p != '"') {
                if (*p == '\\' && p + 1 < e) {
                    ++p;
                    const char c = *p++;
                    if (c == 'n') v.s += '\n';
                    else if (c == 't') v.s += '\t';
                    else if (c == 'u' && p + 4 <= e) {   // (the manifest is ASCII; a \u is kept as one byte when it fits)
                        const unsigned cp = unsigned(strtoul(std::string(p, 4).c_str(), nullptr, 16));
                        v.s += char(cp < 0x80 ? cp : '?');
                        p += 4;
                    } else v.s += c;
                } else {
                    v.s += *p++;
                }
            }
            if (p >= e) { ok = false; return v; }
            ++p;
            return v;
        }
        if (!strncmp(p, "true", 4)) { v.t = Json::Bool, v.b = true, p += 4; return v; }
        if (!strncmp(p, "false", 5)) { v.t = Json::Bool, p += 5; return v; }
        if (!strncmp(p, "null", 4)) { p += 4; return v; }
        char *end = nullptr;
        v.n = strtod(p, &end);
        if (end == p) { ok = false; return v; }
        v.t = Json::Num, p = end;
        return v;
    }
};
static bool parseJson(const std::string &text, Json *out) {
    JsonReader r{text.data(), text.data() + text.size()};
    *out = r.value();
    return r.ok && out->t == Json::Obj;
}
static std::string jsonStr(const std::string &s) {
    std::string o = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        o += c;
    }
    return o + "\"";
}

// ===========================================================================================================
// HASHING AND THE SIGNATURE -- BCrypt: SHA-256, ECDSA P-256
// ===========================================================================================================
struct Sha256 {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    Sha256() {
        BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
        BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0);
    }
    ~Sha256() {
        if (h) BCryptDestroyHash(h);
        if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    }
    void add(const void *d, size_t n) { BCryptHashData(h, PUCHAR(d), ULONG(n), 0); }
    void raw(uint8_t out[32]) { BCryptFinishHash(h, out, 32, 0); }
    std::string hex() {
        uint8_t d[32];
        raw(d);
        static const char *k = "0123456789abcdef";
        std::string s(64, '0');
        for (int i = 0; i < 32; ++i) s[size_t(2 * i)] = k[d[i] >> 4], s[size_t(2 * i + 1)] = k[d[i] & 15];
        return s;
    }
};
static std::string sha256Hex(const void *d, size_t n) {
    Sha256 s;
    s.add(d, n);
    return s.hex();
}
static bool sha256File(const fs::path &p, std::string *hex, const std::atomic<bool> *stop = nullptr) {
    HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    Sha256 s;
    std::vector<uint8_t> buf(4 << 20);
    DWORD got = 0;
    bool ok = true;
    while (ReadFile(f, buf.data(), DWORD(buf.size()), &got, nullptr) && got > 0) {
        s.add(buf.data(), got);
        if (stop && *stop) { ok = false; break; }
    }
    CloseHandle(f);
    if (ok) *hex = s.hex();
    return ok;
}
static bool verifySignature(const std::string &body, const std::vector<uint8_t> &sig) {
    if (sig.size() != 64) return false;
    BCRYPT_ALG_HANDLE alg = nullptr;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) != 0) return false;
    std::vector<uint8_t> blob(sizeof(BCRYPT_ECCKEY_BLOB) + 64);
    auto *hd = reinterpret_cast<BCRYPT_ECCKEY_BLOB *>(blob.data());
    hd->dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
    hd->cbKey = 32;
    memcpy(blob.data() + sizeof(BCRYPT_ECCKEY_BLOB), kVbUpdatePubXY, 64);
    BCRYPT_KEY_HANDLE key = nullptr;
    bool ok = false;
    if (BCryptImportKeyPair(alg, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, blob.data(), ULONG(blob.size()), 0) == 0) {
        Sha256 s;
        s.add(body.data(), body.size());
        uint8_t d[32];
        s.raw(d);
        ok = BCryptVerifySignature(key, nullptr, d, 32, PUCHAR(sig.data()), 64, 0) == 0;
        BCryptDestroyKey(key);
    }
    BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

// ===========================================================================================================
// HTTP -- WinHTTP, one session, a connection per caller
// ===========================================================================================================
struct Http {
    HINTERNET session = nullptr;
    std::wstring host, basePath;
    INTERNET_PORT port = 0;
    bool secure = true;
    bool init(const std::wstring &base) {
        URL_COMPONENTS uc = {};
        uc.dwStructSize = sizeof(uc);
        wchar_t hostBuf[256] = {}, pathBuf[1024] = {};
        uc.lpszHostName = hostBuf, uc.dwHostNameLength = 256;
        uc.lpszUrlPath = pathBuf, uc.dwUrlPathLength = 1024;
        if (!WinHttpCrackUrl(base.c_str(), 0, 0, &uc)) return false;
        host = hostBuf, basePath = pathBuf, port = uc.nPort, secure = uc.nScheme == INTERNET_SCHEME_HTTPS;
        if (basePath.empty() || basePath.back() != L'/') basePath += L'/';
        const std::wstring ua = L"voxelbit-launcher/" + std::to_wstring(VB_LAUNCHER_VERSION);
        session = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session) session = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (session) WinHttpSetTimeouts(session, 10000, 10000, 20000, 60000);
        return session != nullptr;
    }
    ~Http() {
        if (session) WinHttpCloseHandle(session);
    }
    // GET base + rel into `out` (onBytes: the bytes as they arrive, for the progress bar); one retry on a failure
    bool get(const std::string &rel, std::vector<uint8_t> &out, const std::function<void(size_t)> &onBytes = {},
             const std::atomic<bool> *stop = nullptr, int *status = nullptr) {
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (stop && *stop) return false;
            out.clear();
            if (getOnce(rel, out, onBytes, stop, status)) return true;
            if (status && *status == 404) return false;
            Sleep(400 * (attempt + 1));
        }
        return false;
    }

  private:
    bool getOnce(const std::string &rel, std::vector<uint8_t> &out, const std::function<void(size_t)> &onBytes,
                 const std::atomic<bool> *stop, int *status) {
        HINTERNET c = WinHttpConnect(session, host.c_str(), port, 0);
        if (!c) return false;
        const std::wstring path = basePath + widen(rel);
        HINTERNET r = WinHttpOpenRequest(c, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         secure ? WINHTTP_FLAG_SECURE : 0);
        bool ok = false;
        if (r && WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(r, nullptr)) {
            DWORD code = 0, sz = sizeof(code);
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz,
                                WINHTTP_NO_HEADER_INDEX);
            if (status) *status = int(code);
            if (code == 200) {
                ok = true;
                for (;;) {
                    if (stop && *stop) { ok = false; break; }
                    DWORD avail = 0;
                    if (!WinHttpQueryDataAvailable(r, &avail)) { ok = false; break; }
                    if (avail == 0) break;
                    const size_t at = out.size();
                    out.resize(at + avail);
                    DWORD got = 0;
                    if (!WinHttpReadData(r, out.data() + at, avail, &got)) { ok = false; break; }
                    out.resize(at + got);
                    if (onBytes) onBytes(got);
                }
            }
        }
        if (r) WinHttpCloseHandle(r);
        WinHttpCloseHandle(c);
        return ok;
    }
};

// ===========================================================================================================
// DECOMPRESSION -- Cabinet.dll's XPRESS_HUFF (tools/package.py Compressor wrote it)
// ===========================================================================================================
static bool inflatePiece(const std::vector<uint8_t> &in, size_t rawSize, std::vector<uint8_t> &out) {
    DECOMPRESSOR_HANDLE d = nullptr;
    if (!CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr, &d)) return false;
    out.resize(rawSize);
    SIZE_T got = 0;
    const bool ok = Decompress(d, in.data(), in.size(), out.data(), out.size(), &got) && got == rawSize;
    CloseDecompressor(d);
    return ok;
}

// ===========================================================================================================
// THE MANIFEST
// ===========================================================================================================
struct Piece {
    std::string h;
    int64_t z = 0;     // its size on the server
    bool stored = false;
};
struct FileEnt {
    std::string p, h;
    int64_t s = 0;
    std::vector<Piece> pieces;
};
struct Manifest {
    std::string version, build, runExe, runArgs;
    int64_t piece = 16 << 20;
    std::vector<FileEnt> files;
    FileEnt launcher;
    int launcherVersion = 0;
};
static FileEnt readEnt(const Json &j) {
    FileEnt f;
    f.p = j["p"].s, f.h = j["h"].s, f.s = j["s"].i64();
    for (const Json &c : j["c"].a) f.pieces.push_back({c[size_t(0)].s, c[1].i64(), c[2].n != 0.0});
    return f;
}
static bool readManifest(const std::string &text, Manifest *m) {
    Json j;
    if (!parseJson(text, &j) || j["format"].i64() != 1) return false;
    m->version = j["version"].s, m->build = j["build"].s;
    m->piece = j["piece"].i64() > 0 ? j["piece"].i64() : m->piece;
    m->runExe = j["run"]["exe"].s, m->runArgs = j["run"]["args"].s;
    for (const Json &f : j["files"].a) m->files.push_back(readEnt(f));
    m->launcher = readEnt(j["launcher"]);
    m->launcherVersion = int(j["launcher"]["version"].i64());
    return !m->files.empty() && !m->runExe.empty();
}

// ===========================================================================================================
// THE INSTALL -- where, and what it holds (<install>\.vbinstall.json: the version, and each file's size, time, hash)
// ===========================================================================================================
struct Rec {
    int64_t s = 0;
    uint64_t t = 0;
    std::string h;
};
struct Installed {
    std::string version, runExe, runArgs;
    std::map<std::string, Rec> files;
};
static uint64_t fileTime(const fs::path &p, int64_t *size) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &a)) return 0;
    if (size) *size = (int64_t(a.nFileSizeHigh) << 32) | a.nFileSizeLow;
    return (uint64_t(a.ftLastWriteTime.dwHighDateTime) << 32) | a.ftLastWriteTime.dwLowDateTime;
}
static std::string readText(const fs::path &p) {
    FILE *f = _wfopen(p.c_str(), L"rb");
    if (!f) return {};
    std::string s;
    char buf[65536];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    fclose(f);
    return s;
}
static bool writeFileAtomic(const fs::path &p, const void *d, size_t n) {
    const fs::path tmp = p.wstring() + L".part";
    FILE *f = _wfopen(tmp.c_str(), L"wb");
    if (!f) return false;
    const bool ok = fwrite(d, 1, n, f) == n;
    fflush(f);
    _commit(_fileno(f));
    fclose(f);
    return ok && MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}
static Installed readInstalled(const fs::path &dir) {
    Installed in;
    Json j;
    if (!parseJson(readText(dir / L".vbinstall.json"), &j)) return in;
    in.version = j["version"].s, in.runExe = j["run"]["exe"].s, in.runArgs = j["run"]["args"].s;
    // (the time is a STRING: a FILETIME, ~1.3e17, does not survive a double -- as a number every recorded time came back
    //  a little off, and every file was hashed again on every start)
    for (const auto &kv : j["files"].o)
        in.files[kv.first] = {kv.second[size_t(0)].i64(), kv.second[1].t == Json::Str ? strtoull(kv.second[1].s.c_str(), nullptr, 10) : 0,
                              kv.second[2].s};
    return in;
}
static bool writeInstalled(const fs::path &dir, const Installed &in) {
    std::string s = "{\"version\":" + jsonStr(in.version) + ",\"run\":{\"exe\":" + jsonStr(in.runExe) + ",\"args\":" +
                    jsonStr(in.runArgs) + "},\"files\":{";
    bool first = true;
    for (const auto &kv : in.files) {
        if (!first) s += ',';
        first = false;
        char t[64];
        snprintf(t, sizeof t, "%llu", (unsigned long long)kv.second.t);
        s += jsonStr(kv.first) + ":[" + std::to_string(kv.second.s) + "," + jsonStr(t) + "," + jsonStr(kv.second.h) + "]";
    }
    s += "}}";
    return writeFileAtomic(dir / L".vbinstall.json", s.data(), s.size());
}
static fs::path localFile(const fs::path &dir, const std::string &rel) {
    fs::path p = dir;
    p /= widen(rel);
    return p.make_preferred();
}

// ===========================================================================================================
// THE STATE THE WINDOW SHOWS -- written by the worker, read by the paint
// ===========================================================================================================
enum class Phase { Starting, Checking, Verifying, Downloading, Applying, Ready, Offline, GameRunning, Failed, SelfUpdate };
struct State {
    std::mutex mu;
    Phase phase = Phase::Starting;
    std::string line, version;
    std::atomic<int64_t> done{0}, total{0};
    std::atomic<bool> stop{false};
    bool canPlay = false;
};
static State gS;
// THE BAR'S SPLIT (2026-11-24, user: "seem to be stuck in the updating phase" -- 21 GB already downloaded on an earlier
// try, so the download went by in 8 s and the INSTALL, 21 GB at ~150 MB/s, crawled over the bar's last tenth): the
// download's share of the bar is its share of the time, guessed from what is still to fetch (~20 MB/s) against what is
// to put together (~150 MB/s). Set before the download; read by the screen's loop
static std::atomic<float> gDlShare{0.9f};
static void setPhase(Phase p, const std::string &line, bool canPlay = false) {
    {
        std::lock_guard<std::mutex> lk(gS.mu);
        gS.phase = p, gS.line = line, gS.canPlay = canPlay;
    }
    logf("[%d] %s", int(p), line.c_str());
}

struct Opts {
    std::wstring base = L"https://voxelbit.net/update/";
    fs::path dir;          // the install
    bool headless = false, noInstall = false, noSelfUpdate = false;
};
static Opts gO;
static Manifest gM;      // the verified manifest (or empty: offline)
static Installed gI;     // the install record, kept current

static bool gameRunning(const fs::path &exe) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe = {sizeof(pe)};
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe)) {
        if (_wcsicmp(pe.szExeFile, exe.filename().c_str()) != 0) continue;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        if (!h) continue;
        wchar_t path[MAX_PATH * 2] = {};
        DWORD n = DWORD(std::size(path));
        if (QueryFullProcessImageNameW(h, 0, path, &n) && _wcsicmp(path, exe.c_str()) == 0) found = true;
        CloseHandle(h);
    }
    CloseHandle(snap);
    return found;
}

// ===========================================================================================================
// THE JOURNAL -- an update applying files writes what it is about to do first; one found at start is undone
// ===========================================================================================================
static fs::path workDir() { return gO.dir / L".vbupdate"; }
static void rollback() {
    const fs::path jp = workDir() / L"journal.txt";
    const std::string j = readText(jp);
    if (j.empty()) return;
    logf("journal found: an update was cut off -- putting the old files back");
    size_t at = 0;
    int back = 0;
    while (at < j.size()) {
        size_t nl = j.find('\n', at);
        if (nl == std::string::npos) nl = j.size();
        const std::string line = j.substr(at, nl - at);
        at = nl + 1;
        if (line.size() < 3) continue;
        const bool hadOld = line[0] == '1';
        const std::string rel = line.substr(2);
        const fs::path dst = localFile(gO.dir, rel), old = localFile(workDir() / L"old", rel);
        std::error_code ec;
        if (hadOld && fs::exists(old, ec)) {
            MoveFileExW(old.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
            ++back;
        } else if (!hadOld) {
            DeleteFileW(dst.c_str());
        }
    }
    DeleteFileW(jp.c_str());
    logf("rolled back (%d files restored)", back);
}

// ===========================================================================================================
// THE PIECES -- each downloaded once into <work>\pieces\<hash>, checked against its hash, kept until the update is in
// ===========================================================================================================
static int64_t pieceRaw(const FileEnt &f, size_t i, int64_t pieceSize) {
    return std::min<int64_t>(pieceSize, f.s - int64_t(i) * pieceSize);
}
struct Need {
    std::string h;
    int64_t z = 0, raw = 0;
    bool stored = false;
};
static bool fetchPieces(Http &http, const std::vector<Need> &need) {
    const fs::path pdir = workDir() / L"pieces";
    std::error_code ec;
    fs::create_directories(pdir, ec);
    std::atomic<size_t> next{0};
    std::atomic<bool> failed{false};
    auto work = [&] {
        std::vector<uint8_t> body, raw;
        for (size_t i; !failed && !gS.stop && (i = next.fetch_add(1)) < need.size();) {
            const Need &n = need[i];
            const fs::path pp = pdir / widen(n.h);
            std::string have;
            int64_t sz = 0;
            fileTime(pp, &sz);
            if (sz == n.raw && sha256File(pp, &have) && have == n.h) {   // (from an earlier, cut-off try)
                gS.done += n.z;
                continue;
            }
            int status = 0;
            const std::string rel = "chunks/" + n.h.substr(0, 2) + "/" + n.h;
            int64_t counted = 0;
            bool ok = http.get(rel, body, [&](size_t b) { counted += int64_t(b); gS.done += int64_t(b); }, &gS.stop, &status);
            gS.done -= counted;   // (counted again below as the piece's whole size, once it is good)
            if (ok) {
                if (n.stored) raw.swap(body);
                else ok = inflatePiece(body, size_t(n.raw), raw);
            }
            if (ok && (int64_t(raw.size()) != n.raw || sha256Hex(raw.data(), raw.size()) != n.h)) ok = false;
            if (ok) ok = writeFileAtomic(pp, raw.data(), raw.size());
            if (!ok) {
                logf("piece %s: failed (http %d)", n.h.c_str(), status);
                failed = true;
                return;
            }
            gS.done += n.z;
        }
    };
    // TWELVE AT ONCE (was 6; 2026-11-05, user: "it was stalling on 1 percent"): update.voxelbit.net reaches a home line
    // at ~3 MB/s however many ask -- 6 streams 2.9 MB/s, 16 streams 3.9 -- so more streams buy back a little of it
    std::vector<std::thread> ts;
    for (int t = 0; t < 12; ++t) ts.emplace_back(work);
    for (auto &t : ts) t.join();
    return !failed && !gS.stop;
}
// a file put together from its pieces into `out`, checked whole
static bool assemble(const FileEnt &f, const fs::path &out) {
    std::error_code ec;
    fs::create_directories(out.parent_path(), ec);
    const fs::path tmp = out.wstring() + L".part";
    FILE *o = _wfopen(tmp.c_str(), L"wb");
    if (!o) return false;
    Sha256 s;
    bool ok = true;
    for (const Piece &p : f.pieces) {
        const std::string d = readText(workDir() / L"pieces" / widen(p.h));
        if (d.empty() && f.s > 0) { ok = false; break; }
        s.add(d.data(), d.size());
        if (fwrite(d.data(), 1, d.size(), o) != d.size()) { ok = false; break; }
        gS.done += int64_t(d.size());   // (the install's bar goes by bytes -- one map tile file is 9 GB)
    }
    fclose(o);
    if (ok && s.hex() != f.h) ok = false;
    if (ok) ok = MoveFileExW(tmp.c_str(), out.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) DeleteFileW(tmp.c_str());
    return ok;
}

// ===========================================================================================================
// THE LAUNCHER UPDATING ITSELF -- no question asked (user 2026-10-26: "dont ask the user to update the launcher")
// ===========================================================================================================
static fs::path selfPath() {
    wchar_t p[MAX_PATH * 2];
    GetModuleFileNameW(nullptr, p, DWORD(std::size(p)));
    return p;
}
// (voxelbit.exe, as the GAME is -- in its own folder, so the two never meet: the game is <install>\voxelbit.exe,
//  and gameRunning matches the whole path)
static fs::path launcherHome() { return gO.dir / L"launcher" / L"voxelbit.exe"; }
static bool selfUpdate(Http &http) {
    if (gO.noSelfUpdate || gM.launcherVersion <= VB_LAUNCHER_VERSION || gM.launcher.pieces.empty()) return false;
    // NEVER ONTO ITSELF: a manifest that names a newer number over THIS file's own bytes (a launcher published without
    // being rebuilt) would swap it for itself on every start, for ever -- the hash decides, not only the number
    {
        std::string mine;
        if (sha256File(selfPath(), &mine) && mine == gM.launcher.h) {
            logf("the manifest's launcher v%d is this very file -- nothing to swap", gM.launcherVersion);
            return false;
        }
    }
    setPhase(Phase::SelfUpdate, "updating the launcher");
    std::vector<Need> need;
    for (size_t i = 0; i < gM.launcher.pieces.size(); ++i)
        need.push_back({gM.launcher.pieces[i].h, gM.launcher.pieces[i].z, pieceRaw(gM.launcher, i, gM.piece), gM.launcher.pieces[i].stored});
    gS.done = 0, gS.total = 0;
    if (!fetchPieces(http, need)) return false;
    const fs::path fresh = selfPath().parent_path() / L"voxelbit.new.exe";
    if (!assemble(gM.launcher, fresh)) {
        logf("the new launcher did not check out -- keeping this one");
        return false;
    }
    std::wstring cmd = L"\"" + fresh.wstring() + L"\" --swap \"" + selfPath().wstring() + L"\" " + std::to_wstring(GetCurrentProcessId());
    if (gO.headless) cmd += L" --headless";
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
    logf("launcher v%d -> v%d: handing over to the new one", VB_LAUNCHER_VERSION, gM.launcherVersion);
    return true;
}
// --swap <target> <pid>: this (the new launcher) waits for the old to close, takes its place and starts it
static int doSwap(const std::wstring &target, DWORD pid, bool headless) {
    if (HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid)) {
        WaitForSingleObject(h, 15000);
        CloseHandle(h);
    }
    const fs::path me = selfPath();
    bool ok = false;
    for (int i = 0; i < 40 && !ok; ++i) {
        ok = CopyFileW(me.c_str(), target.c_str(), FALSE) != 0;
        if (!ok) Sleep(250);
    }
    std::wstring cmd = L"\"" + target + L"\"" + (headless ? L" --headless" : L"");
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi = {};
    if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
        CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
    return ok ? 0 : 1;
}

// ===========================================================================================================
// FIRST RUN -- the launcher into %LOCALAPPDATA%\voxelbit\launcher, its shortcuts, then that copy started
// ===========================================================================================================
static void shortcut(const fs::path &lnk, const fs::path &target) {
    IShellLinkW *sl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void **>(&sl)))) return;
    sl->SetPath(target.c_str());
    sl->SetWorkingDirectory(target.parent_path().c_str());
    sl->SetIconLocation(target.c_str(), 0);
    sl->SetDescription(L"voxelbit");
    IPersistFile *pf = nullptr;
    if (SUCCEEDED(sl->QueryInterface(IID_IPersistFile, reinterpret_cast<void **>(&pf)))) {
        std::error_code ec;
        fs::create_directories(lnk.parent_path(), ec);
        pf->Save(lnk.c_str(), TRUE);
        pf->Release();
    }
    sl->Release();
}
static fs::path knownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    fs::path r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) r = p;
    CoTaskMemFree(p);
    return r;
}
static bool installSelf() {
    const fs::path home = launcherHome(), me = selfPath();
    std::error_code ec;
    if (fs::equivalent(me, home, ec)) return false;   // (already the installed one)
    fs::create_directories(home.parent_path(), ec);
    if (!CopyFileW(me.c_str(), home.c_str(), FALSE)) {
        logf("could not put the launcher in %s -- running from here", narrow(home.wstring()).c_str());
        return false;
    }
    // THE SHORTCUTS POINT AT THE LAUNCHER -- the old installer's pointed at the game itself, which skipped updates
    shortcut(knownFolder(FOLDERID_Programs) / L"voxelbit" / L"voxelbit.lnk", home);
    shortcut(knownFolder(FOLDERID_Desktop) / L"voxelbit.lnk", home);
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi = {};
    std::wstring cmd = L"\"" + home.wstring() + L"\"";
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread), CloseHandle(pi.hProcess);
    logf("installed the launcher at %s and started it", narrow(home.wstring()).c_str());
    return true;
}

// ===========================================================================================================
// PLAY FROM THE WEBSITE (user 2026-12-17: "if the game isnt downloaded, the pill button should say download, but if it is
// downloaded, have it say play, then when they click the play button, it should automatically start the exe file"; chosen:
// the launcher tells the site). Two halves:
//  - THE LINK: every start, voxelbit:// is registered for this Windows user (HKCU\Software\Classes -- no admin), opening
//    the launcher that is running; the website's Play goes to voxelbit://play and the browser hands it here (the argument
//    is ignored: opening is the whole of it).
//  - THE CODE: a signed-in player's download is named voxelbit-<code>.exe (and its address carries ?k=<code>, which Windows
//    keeps beside the file as its Zone.Identifier); run, it sends the code to voxelbit.net/api/account.php?do=installed, and
//    that account's pill says Play from then on. A launcher without a code (an older download, the installed copy) sends
//    nothing.
// TEST HOOKS: VB_SITE_URL=<base url> (a local site), VB_PROTOCOL_NAME=<scheme> (register another name, not the real one).
// ===========================================================================================================
static std::wstring envOr(const wchar_t *name, const std::wstring &dflt) {
    wchar_t buf[2048] = {};
    return GetEnvironmentVariableW(name, buf, DWORD(std::size(buf))) ? std::wstring(buf) : dflt;
}
static bool regSet(HKEY root, const std::wstring &key, const wchar_t *name, const std::wstring &val) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(root, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    const bool ok = RegSetValueExW(k, name, 0, REG_SZ, reinterpret_cast<const BYTE *>(val.c_str()), DWORD((val.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    RegCloseKey(k);
    return ok;
}
static void registerLink(const fs::path &exe) {
    const std::wstring scheme = envOr(L"VB_PROTOCOL_NAME", L"voxelbit"), key = L"Software\\Classes\\" + scheme;
    const bool ok = regSet(HKEY_CURRENT_USER, key, nullptr, L"URL:voxelbit") && regSet(HKEY_CURRENT_USER, key, L"URL Protocol", L"") &&
                    regSet(HKEY_CURRENT_USER, key + L"\\DefaultIcon", nullptr, L"\"" + exe.wstring() + L"\",0") &&
                    regSet(HKEY_CURRENT_USER, key + L"\\shell\\open\\command", nullptr, L"\"" + exe.wstring() + L"\" \"%1\"");
    logf(ok ? "%s:// opens %s" : "could not register %s:// for %s", narrow(scheme).c_str(), narrow(exe.wstring()).c_str());
}
// this download's code: from its name (voxelbit-<code>.exe, or "voxelbit-<code> (1).exe" -- a browser's second copy), else
// from the address Windows kept with it (Zone.Identifier's HostUrl=...?k=<code>)
static std::string downloadCode() {
    std::smatch m;
    const std::string name = narrow(selfPath().filename().wstring());
    static const std::regex byName("^voxelbit-([a-f0-9]{20})(?: \\(\\d+\\))?\\.exe$", std::regex::icase);
    if (std::regex_match(name, m, byName)) return m[1].str();
    std::string zone;
    if (FILE *f = _wfopen((selfPath().wstring() + L":Zone.Identifier").c_str(), L"rb")) {
        char buf[4096];
        zone.assign(buf, fread(buf, 1, sizeof buf, f));
        fclose(f);
    }
    static const std::regex byUrl("HostUrl=[^\\r\\n]*[?&]k=([a-f0-9]{20})(?![a-f0-9])", std::regex::icase);
    if (std::regex_search(zone, m, byUrl)) return m[1].str();
    return {};
}
// ...told to the website (a few seconds at most: the game does not wait on it)
static void reportInstall(const std::string &code) {
    const std::wstring site = envOr(L"VB_SITE_URL", L"https://voxelbit.net/");
    URL_COMPONENTS uc = {};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256] = {}, pathBuf[1024] = {};
    uc.lpszHostName = hostBuf, uc.dwHostNameLength = 256;
    uc.lpszUrlPath = pathBuf, uc.dwUrlPathLength = 1024;
    if (!WinHttpCrackUrl(site.c_str(), 0, 0, &uc)) return;
    std::wstring path = pathBuf;
    if (path.empty() || path.back() != L'/') path += L'/';
    path += L"api/account.php?do=installed";
    const std::wstring ua = L"voxelbit-launcher/" + std::to_wstring(VB_LAUNCHER_VERSION);
    HINTERNET ses = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) ses = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) return;
    WinHttpSetTimeouts(ses, 4000, 4000, 4000, 4000);
    int status = 0;
    if (HINTERNET c = WinHttpConnect(ses, hostBuf, uc.nPort, 0)) {
        if (HINTERNET r = WinHttpOpenRequest(c, L"POST", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)) {
            std::string body = "{\"k\":\"" + code + "\"}";
            const wchar_t *hdr = L"Content-Type: application/json\r\nX-VB: 1\r\n";
            if (WinHttpSendRequest(r, hdr, DWORD(-1L), body.data(), DWORD(body.size()), DWORD(body.size()), 0) && WinHttpReceiveResponse(r, nullptr)) {
                DWORD st = 0, len = sizeof(st);
                WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &st, &len, WINHTTP_NO_HEADER_INDEX);
                status = int(st);
            }
            WinHttpCloseHandle(r);
        }
        WinHttpCloseHandle(c);
    }
    WinHttpCloseHandle(ses);
    logf("told the website this download is installed: %s", status == 200 ? "yes" : status ? ("no, " + std::to_string(status)).c_str() : "no answer");
}

// ===========================================================================================================
// THE WORK -- everything but the loading screen, on its own thread
// ===========================================================================================================
static std::string mb(int64_t b) {
    char t[64];
    if (b >= int64_t(1) << 30) snprintf(t, sizeof t, "%.2f GB", double(b) / double(int64_t(1) << 30));
    else snprintf(t, sizeof t, "%.0f MB", double(b) / double(1 << 20));
    return t;
}
// WHAT THE GAME REWRITES ITSELF: the shader cache (.shadercache\) and Python's compiled modules (__pycache__\) are
// shipped so the first start is warm, then grow and change with every run -- checked like the rest, every launch found
// 35 of them "out of date", put them back and showed "updating..." (user 2026-10-26: "everytime I use launcher test, it
// auto updates very quickly. even when I just booted up the game"). Put down when missing; never checked, replaced or
// removed after that.
static bool seedOnly(const std::string &p) {
    // (ReShade.ini: ReShade writes it back on every exit -- 2026-11-24, the frame-gen unlock shipped again)
    if (p == "ReShade.ini") return true;
    return p.rfind(".shadercache/", 0) == 0 || p.rfind("__pycache__/", 0) == 0 || p.find("/__pycache__/") != std::string::npos;
}

static bool updateGame(Http &http) {
    // 1. WHAT IS OUT OF DATE
    setPhase(Phase::Verifying, "checking the installed files");
    std::vector<const FileEnt *> stale;
    int hashed = 0;
    gS.done = 0, gS.total = int64_t(gM.files.size());
    for (const FileEnt &f : gM.files) {
        if (gS.stop) return false;
        const fs::path p = localFile(gO.dir, f.p);
        int64_t sz = -1;
        const uint64_t t = fileTime(p, &sz);
        auto it = gI.files.find(f.p);
        bool good = false;
        if (seedOnly(f.p)) {   // (there at all is enough)
            if (t == 0) stale.push_back(&f);
            ++gS.done;
            continue;
        }
        if (t != 0 && sz == f.s) {
            if (it != gI.files.end() && it->second.s == sz && it->second.t == t) good = it->second.h == f.h;
            else {   // (never recorded -- the old installer's, or touched since): hashed once
                ++hashed;
                std::string h;
                good = sha256File(p, &h, &gS.stop) && h == f.h;
                if (good) gI.files[f.p] = {sz, t, h};
            }
        }
        if (!good) stale.push_back(&f);
        ++gS.done;
    }
    // files the last version installed that this one does not have
    std::set<std::string> keep;
    for (const FileEnt &f : gM.files) keep.insert(f.p);
    std::vector<std::string> gone;
    for (const auto &kv : gI.files)
        if (!keep.count(kv.first) && !seedOnly(kv.first)) gone.push_back(kv.first);
    if (stale.empty() && gone.empty()) {
        if (gI.version != gM.version || gI.runExe != gM.runExe || gI.runArgs != gM.runArgs) {
            gI.version = gM.version, gI.runExe = gM.runExe, gI.runArgs = gM.runArgs;
        }
        writeInstalled(gO.dir, gI);
        logf("up to date: %s (%zu files, %d of them hashed)", gM.version.c_str(), gM.files.size(), hashed);
        return true;
    }
    // 2. THE PIECES THEY NEED
    std::map<std::string, Need> needMap;
    for (const FileEnt *f : stale)
        for (size_t i = 0; i < f->pieces.size(); ++i)
            needMap.emplace(f->pieces[i].h, Need{f->pieces[i].h, f->pieces[i].z, pieceRaw(*f, i, gM.piece), f->pieces[i].stored});
    std::vector<Need> need;
    int64_t bytes = 0;
    for (auto &kv : needMap) need.push_back(kv.second), bytes += kv.second.z;
    // (biggest first: the long downloads start early)
    std::sort(need.begin(), need.end(), [](const Need &a, const Need &b) { return a.z > b.z; });
    logf("update to %s: %zu files out of date, %zu pieces, %s to download", gM.version.c_str(), stale.size(), need.size(), mb(bytes).c_str());
    {   // room for the pieces and the files put together from them
        ULARGE_INTEGER freeB = {};
        int64_t want = bytes;
        for (const FileEnt *f : stale) want += f->s * 2;
        if (GetDiskFreeSpaceExW(gO.dir.c_str(), &freeB, nullptr, nullptr) && int64_t(freeB.QuadPart) < want) {
            setPhase(Phase::Failed, "not enough disk space: the update needs " + mb(want) + " free");
            return false;
        }
    }
    {   // (see gDlShare: what is already here from an earlier try costs nothing to fetch)
        int64_t fetch = 0, put = 0;
        const fs::path pdir = workDir() / L"pieces";
        for (const Need &n : need) {
            int64_t sz = 0;
            fileTime(pdir / widen(n.h), &sz);
            if (sz != n.raw) fetch += n.z;
        }
        for (const FileEnt *f : stale) put += f->s;
        const double tFetch = double(fetch) / 20e6, tPut = double(put) / 150e6;
        gDlShare = tFetch + tPut > 0.0 ? float(std::clamp(tFetch / (tFetch + tPut), 0.05, 0.95)) : 0.9f;
        logf("the bar: %.0f%% download (%s still to fetch), the rest the install (%s)", 100.0 * gDlShare.load(),
             mb(fetch).c_str(), mb(put).c_str());
    }
    setPhase(Phase::Downloading, "downloading the update (" + mb(bytes) + ")");
    gS.done = 0, gS.total = bytes;
    if (!fetchPieces(http, need)) {
        setPhase(Phase::Failed, gS.stop ? "stopped" : "the download failed -- check the connection and open the launcher again");
        return false;
    }
    // 3. PUT TOGETHER, CHECKED -- into <work>\stage
    setPhase(Phase::Applying, "installing");
    {
        int64_t put = 0;
        for (const FileEnt *f : stale) put += f->s;
        gS.done = 0, gS.total = std::max<int64_t>(1, put);   // (in bytes -- assemble counts them)
    }
    for (const FileEnt *f : stale) {
        if (!assemble(*f, localFile(workDir() / L"stage", f->p))) {
            setPhase(Phase::Failed, "a downloaded file did not check out: " + f->p);
            return false;
        }
    }
    gS.done = gS.total.load();
    // 4. THE GAME MUST BE CLOSED to have its files replaced
    const fs::path exe = localFile(gO.dir, gM.runExe);
    while (gameRunning(exe) && !gS.stop) {
        setPhase(Phase::GameRunning, "close voxelbit to finish the update");
        Sleep(1000);
    }
    if (gS.stop) return false;
    setPhase(Phase::Applying, "installing");
    // 5. INTO PLACE, UNDER THE JOURNAL
    std::string journal;
    for (const FileEnt *f : stale) {
        std::error_code ec;
        journal += (fs::exists(localFile(gO.dir, f->p), ec) ? "1 " : "0 ") + f->p + "\n";
    }
    for (const std::string &g : gone) journal += "1 " + g + "\n";
    std::error_code ec;
    fs::create_directories(workDir() / L"old", ec);
    if (!writeFileAtomic(workDir() / L"journal.txt", journal.data(), journal.size())) {
        setPhase(Phase::Failed, "could not write to the install folder");
        return false;
    }
    bool ok = true;
    auto moveAside = [&](const std::string &rel) {
        const fs::path dst = localFile(gO.dir, rel), old = localFile(workDir() / L"old", rel);
        std::error_code e2;
        if (!fs::exists(dst, e2)) return true;
        fs::create_directories(old.parent_path(), e2);
        return MoveFileExW(dst.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    };
    for (const FileEnt *f : stale) {
        const fs::path dst = localFile(gO.dir, f->p), src = localFile(workDir() / L"stage", f->p);
        std::error_code e2;
        fs::create_directories(dst.parent_path(), e2);
        if (!moveAside(f->p) || !MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            logf("could not put %s in place (error %lu)", f->p.c_str(), GetLastError());
            ok = false;
            break;
        }
        int64_t sz = 0;
        const uint64_t t = fileTime(dst, &sz);
        gI.files[f->p] = {sz, t, f->h};
    }
    for (const std::string &g : gone) {
        if (!ok) break;
        if (!moveAside(g)) { ok = false; break; }
        gI.files.erase(g);
    }
    if (!ok) {
        rollback();
        gI = readInstalled(gO.dir);
        setPhase(Phase::Failed, "the update could not be installed -- the game was left as it was");
        return false;
    }
    gI.version = gM.version, gI.runExe = gM.runExe, gI.runArgs = gM.runArgs;
    writeInstalled(gO.dir, gI);
    DeleteFileW((workDir() / L"journal.txt").c_str());
    fs::remove_all(workDir(), ec);   // (the old files, the stage, the pieces)
    logf("updated to %s", gM.version.c_str());
    return true;
}

static void worker() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    std::error_code ec;
    fs::create_directories(gO.dir, ec);
    rollback();
    gI = readInstalled(gO.dir);
    const bool installed = !gI.version.empty() || fs::exists(gO.dir / L"voxelbit.exe", ec);
    setPhase(Phase::Checking, "checking for updates");
    Http http;
    std::vector<uint8_t> body, sig;
    bool online = http.init(gO.base);
    const std::string q = "?t=" + std::to_string(GetTickCount64());   // (past Cloudflare's cache: always the newest)
    if (online) online = http.get("manifest.json" + q, body, {}, &gS.stop) && http.get("manifest.sig" + q, sig, {}, &gS.stop);
    const std::string text(body.begin(), body.end());
    if (online && !verifySignature(text, sig)) {
        logf("the manifest's signature does NOT verify -- refusing it");
        online = false;
    }
    if (online && !readManifest(text, &gM)) {
        logf("the manifest would not read");
        online = false;
    }
    if (!online) {
        if (installed && !gI.runExe.empty()) setPhase(Phase::Offline, "offline -- playing the installed version", true);
        else if (installed) {
            gI.runExe = "voxelbit.exe";
            gI.runArgs = "--player --loading-window --clip-dem \"{app}\\data\\engine\\assets\\dem\\tahoe40.vbdem\" --no-dome --granite --forest-spawn";
            setPhase(Phase::Offline, "offline -- playing the installed version", true);
        } else setPhase(Phase::Failed, "can't reach voxelbit.net -- check the connection and open the launcher again");
        return;
    }
    {
        std::lock_guard<std::mutex> lk(gS.mu);
        gS.version = gM.version;
    }
    logf("manifest %s (build %s), %zu files, launcher v%d (this is v%d)", gM.version.c_str(), gM.build.c_str(), gM.files.size(),
         gM.launcherVersion, VB_LAUNCHER_VERSION);
    if (selfUpdate(http)) {
        std::lock_guard<std::mutex> lk(gS.mu);
        gS.phase = Phase::SelfUpdate;
        return;
    }
    if (updateGame(http)) setPhase(Phase::Ready, "ready", true);
    else if (gS.phase != Phase::Failed && installed) setPhase(Phase::Offline, "the update did not finish -- playing the installed version", true);
}

// the game's process (to watch while its loading screen comes up), or nullptr
static HANDLE startGame() {
    const std::string exeRel = gI.runExe.empty() ? "voxelbit.exe" : gI.runExe;
    const fs::path exe = localFile(gO.dir, exeRel);
    std::string args = gI.runArgs;
    const std::string app = narrow(gO.dir.wstring());
    for (size_t at; (at = args.find("{app}")) != std::string::npos;) args.replace(at, 5, app);
    std::wstring cmd = L"\"" + exe.wstring() + L"\" " + widen(args);
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, gO.dir.c_str(), &si, &pi)) {
        logf("could not start %s (error %lu)", narrow(exe.wstring()).c_str(), GetLastError());
        return nullptr;
    }
    AllowSetForegroundWindow(pi.dwProcessId);   // (its window comes up in front, not behind)
    CloseHandle(pi.hThread);
    logf("started the game: %s", narrow(cmd).c_str());
    return pi.hProcess;
}

// ===========================================================================================================
// THE LOADING SCREEN -- the launcher has NO window of its own (user 2026-10-26: "I really don't want the player to
// interact with the launcher at all. they just click on the voxelbit.exe, downloads the game once and then should go
// to the loading screen as usual and then the game starts. if they receive an update, then the loading screen just
// takes a bit longer. have the text display updating... in green text" -- "only when they receive an update").
//
// It is the game's own loading screen (engine platform/splash.h in its pre-launch mode, as run.bat's
// voxelbit-splash.exe shows it): up the moment voxelbit.exe is opened, the video running, the voxel bar following the
// download (a tick on each voxel), "updating..." in green under it for an update only. The game is started the moment
// it can be; its own screen comes up over this one on the same frame of the video, and this one goes.
// ===========================================================================================================
// the screen's files -- the video, its first frame, the voxel tick -- are IN this exe (the game may not be installed
// yet), put down in %TEMP% where the screen reads them
static fs::path loadingDir() {
    std::error_code ec;
    const fs::path d = fs::temp_directory_path(ec) / L"voxelbit-cache" / L"launcher-loading";
    fs::create_directories(d, ec);
    const struct {
        const wchar_t *res, *file;
    } files[] = {{L"VIDEO", L"bg_video.mp4"}, {L"POSTER", L"poster.jpg"}, {L"TICK", L"tick.wav"},
                 {L"FONT", L"Jost-Medium.ttf"},   // (the word's modern face -- splash.h, 2026-11-24)
                 // (THE APPLE FALLS ONCE -- user 2026-12-17: "have the apple only fall in once at the beggining of the updating
                 //  screen, have it take the bite out of the apple, then just have it keep spinning endlessly": the frame the
                 //  video loops back to, as the game's own loading screen has it -- splash.h splashVideoPic; without it the
                 //  whole take looped, the fall again every 11 s)
                 {L"LOOP", L"bg_video_loop.txt"}};
    for (const auto &f : files) {
        HRSRC r = FindResourceW(nullptr, f.res, RT_RCDATA);
        if (!r) continue;
        const DWORD n = SizeofResource(nullptr, r);
        const void *p = LockResource(LoadResource(nullptr, r));
        if (!p || !n) continue;
        const fs::path out = d / f.file;
        std::vector<char> have;
        if (FILE *in = _wfopen(out.c_str(), L"rb")) {   // (there from last time, the same bytes: left alone)
            have.resize(n + 1);
            have.resize(fread(have.data(), 1, have.size(), in));
            fclose(in);
        }
        if (have.size() != n || memcmp(have.data(), p, n) != 0) writeFileAtomic(out, p, n);
    }
    // THE GAME'S OWN VOXEL ROW (user 2026-12-17: "no the voxels are supposed to be the same white rounded edge voxels on the
    // loading screen on the main exe"): engine/assets/loading/bar/ -- bar.txt and its pictures -- carried as BAR_<name>_<ext>
    // (build.bat) and put in bar\ beside the video; without it the screen drew its flat blocks instead
    std::vector<std::wstring> bars;
    EnumResourceNamesW(nullptr, RT_RCDATA, [](HMODULE, LPCWSTR, LPWSTR name, LONG_PTR all) -> BOOL {
        if (!IS_INTRESOURCE(name) && wcsncmp(name, L"BAR_", 4) == 0) reinterpret_cast<std::vector<std::wstring> *>(all)->push_back(name);
        return TRUE;
    }, LONG_PTR(&bars));
    if (!bars.empty()) fs::create_directories(d / L"bar", ec);
    for (const std::wstring &res : bars) {
        std::wstring file = res.substr(4);
        const size_t dot = file.rfind(L'_');
        if (dot == std::wstring::npos || dot == 0) continue;
        file[dot] = L'.';
        for (wchar_t &ch : file) ch = wchar_t(towlower(ch));
        HRSRC r = FindResourceW(nullptr, res.c_str(), RT_RCDATA);
        if (!r) continue;
        const DWORD n = SizeofResource(nullptr, r);
        const void *p = LockResource(LoadResource(nullptr, r));
        if (!p || !n) continue;
        const fs::path out = d / L"bar" / file;
        std::vector<char> have;
        if (FILE *in = _wfopen(out.c_str(), L"rb")) {
            have.resize(n + 1);
            have.resize(fread(have.data(), 1, have.size(), in));
            fclose(in);
        }
        if (have.size() != n || memcmp(have.data(), p, n) != 0) writeFileAtomic(out, p, n);
    }
    return d;
}

// ===========================================================================================================
// THE WINDOW FIRST, ON THE DEVELOPER'S PC (user 2026-12-18: "can you make the voxelbit.exe launch the launcher" + "not the game
// yet"; chosen: "just me for now"): where the repo's browser.bat is -- C:\voxelbit\.bat files\browser.bat, which no player has --
// opening voxelbit opens the voxelbit window (its Home's PLAY starts the game) instead of updating and starting the game. It
// comes before the update and the self-update, so this copy is never replaced by a published launcher. Players: untouched (the
// file is not there, and this returns false).
// TEST HOOKS: VB_WINDOW_BAT=<another browser.bat>; VB_NO_WINDOW=1 -- the launcher as players have it (update, then the game).
// ===========================================================================================================
static bool openDevWindow() {
    if (!envOr(L"VB_NO_WINDOW", L"").empty()) return false;
    const fs::path bat = envOr(L"VB_WINDOW_BAT", L"C:\\voxelbit\\.bat files\\browser.bat");
    std::error_code ec;
    if (!fs::is_regular_file(bat, ec)) return false;
    // (cmd runs the .bat, its PowerShell builds the window if it changed and starts it; no console shows -- CREATE_NO_WINDOW;
    //  a window already open just comes to the front -- browser.bat's ONE WINDOW)
    wchar_t sys[MAX_PATH] = {};
    GetSystemDirectoryW(sys, MAX_PATH);
    const std::wstring cmdExe = fs::path(sys) / L"cmd.exe";
    std::wstring cmd = L"\"" + cmdExe + L"\" /d /c \"\"" + bat.wstring() + L"\"\"";
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi = {};
    const std::wstring cwd = bat.parent_path().wstring();
    if (!CreateProcessW(cmdExe.c_str(), cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, cwd.c_str(), &si, &pi)) {
        logf("could not start %s (error %lu) -- the game instead", narrow(bat.wstring()).c_str(), GetLastError());
        return false;
    }
    AllowSetForegroundWindow(ASFW_ANY);   // (the window is cmd's grandchild: it may come to the front, as this click asked)
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    logf("the voxelbit window, not the game: started %s", narrow(bat.wstring()).c_str());
    return true;
}

static fs::path defaultInstallDir() {
    wchar_t buf[MAX_PATH * 2] = {};
    if (GetEnvironmentVariableW(L"VB_INSTALL_DIR", buf, DWORD(std::size(buf)))) return buf;
    return knownFolder(FOLDERID_LocalAppData) / L"voxelbit";
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--headless") gO.headless = true;
        else if (a == L"--no-install") gO.noInstall = true;
        else if (a == L"--no-self-update") gO.noSelfUpdate = true;
        else if (a == L"--swap" && i + 2 < argc) {
            const std::wstring target = argv[i + 1];
            const DWORD pid = DWORD(_wtoi(argv[i + 2]));
            bool hl = false;
            for (int k = i + 3; k < argc; ++k) hl = hl || std::wstring(argv[k]) == L"--headless";
            return doSwap(target, pid, hl);
        }
    }
    {
        wchar_t buf[2048] = {};
        if (GetEnvironmentVariableW(L"VB_UPDATE_URL", buf, DWORD(std::size(buf)))) gO.base = buf;
    }
    gO.dir = defaultInstallDir();
    std::error_code ec;
    fs::create_directories(gO.dir, ec);
    // (shared: readable while the launcher runs -- _wfopen_s opens it for this process alone)
    gLog = _wfsopen((gO.dir / L"launcher.log").c_str(), L"w", _SH_DENYNO);
    if (gO.headless && AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE *f = nullptr;
        freopen_s(&f, "CONOUT$", "w", stdout);
        gEcho = true;
    }
    logf("voxelbit launcher v%d at %s, install %s, server %s", VB_LAUNCHER_VERSION, narrow(selfPath().wstring()).c_str(),
         narrow(gO.dir.wstring()).c_str(), narrow(gO.base).c_str());
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    // the leftover of a self-update
    DeleteFileW((selfPath().parent_path() / L"voxelbit.new.exe").c_str());
    // (PLAY FROM THE WEBSITE: the download's code to the site first -- the copy installSelf starts has no code in its name)
    {
        const std::string code = downloadCode();
        if (!code.empty()) reportInstall(code);
    }
    if (!gO.noInstall && !gO.headless && installSelf()) return 0;
    // (the copy that runs -- the installed one, but for --no-install; --headless only with a test name, never the real link)
    if (!gO.headless || !envOr(L"VB_PROTOCOL_NAME", L"").empty()) registerLink(selfPath());
    // ON THE DEVELOPER'S PC: the voxelbit window, not the game (see THE WINDOW FIRST)
    if (!gO.headless && openDevWindow()) return 0;

    if (gO.headless) {
        worker();
        Phase ph;
        {
            std::lock_guard<std::mutex> lk(gS.mu);
            ph = gS.phase;
        }
        logf("headless: done, phase %d", int(ph));
        // --shot <png>: a TEST hook -- the loading screen as an update shows it (half way, "updating..."), drawn into
        // a picture, no window opened
        for (int i = 1; i + 1 < argc; ++i)
            if (std::wstring(argv[i]) == L"--shot")
                logf(v2::Splash::renderPreview(narrow(loadingDir().wstring()), narrow(argv[i + 1]), 1920, 1080, 3.0, 0.5f,
                                               "updating... 1.2 / 9.8 gb - 42 min")
                         ? "shot written"
                         : "the shot failed");
        return ph == Phase::Ready || ph == Phase::SelfUpdate ? 0 : 1;
    }

    // ALREADY PLAYING: nothing to show and nothing to start (an update waits for the next time voxelbit is opened)
    {
        const Installed in = readInstalled(gO.dir);
        if (gameRunning(localFile(gO.dir, in.runExe.empty() ? "voxelbit.exe" : in.runExe))) {
            logf("the game is already running -- nothing to do");
            return 0;
        }
    }
    // "updating..." is for an UPDATE: a game already here (the first download shows the bar alone)
    const bool hadGame = fs::exists(gO.dir / L"voxelbit.exe", ec);
    v2::Splash &screen = v2::Splash::get();
    screen.startPre(narrow(loadingDir().wstring()), v2::defaults::kWidth, v2::defaults::kHeight);
    std::atomic<bool> workDone{false};
    std::thread work([&] {
        worker();
        workDone = true;
    });
    Phase ph = Phase::Starting;
    bool canPlay = false;
    std::string line;
    ULONGLONG rateT = 0, rateT0 = 0;   // (the download's rate -- see the word below)
    double rateDone = 0.0, rate = 0.0;
    for (;;) {
        {
            std::lock_guard<std::mutex> lk(gS.mu);
            ph = gS.phase, canPlay = gS.canPlay, line = gS.line;
        }
        const double done = double(gS.done.load()), total = double(gS.total.load());
        // THE BAR: the download to nine tenths, the install the rest (checking and starting: the screen's own creep)
        // (...ITS SPLIT BY THE TIME EACH TAKES -- gDlShare, 2026-11-24; it was nine tenths the download, always)
        const float dl = gDlShare.load();
        if (ph == Phase::Downloading && total > 0) screen.setProgress(dl * float(done / total));
        else if (ph == Phase::Applying && total > 0) screen.setProgress(dl + (1.0f - dl) * float(std::min(1.0, done / total)));
        const bool updating = ph == Phase::Downloading || ph == Phase::Applying || ph == Phase::GameRunning;
        // HOW FAR, IN GIGABYTES, AND HOW LONG (2026-11-05, user: "it was stalling on 1 percent while it says
        // updating..."): a 10 GB download moves the bar 1% every ~35 s, which reads as stuck -- the bytes and the time
        // left say it is moving. The rate is the last ~20 s (an average that forgets), the time shown after 10 s of it.
        std::string word = updating && hadGame ? "updating..." : "";
        if (ph == Phase::Downloading && total > 0) {
            const ULONGLONG now = GetTickCount64();
            if (rateT == 0) rateT = now, rateDone = done, rateT0 = now;
            else if (now - rateT >= 1000) {
                const double bps = (done - rateDone) * 1000.0 / double(now - rateT);
                rate = rate <= 0.0 ? bps : rate * 0.95 + bps * 0.05;
                rateT = now, rateDone = done;
            }
            char b[96];
            snprintf(b, sizeof b, "%.1f / %.1f gb", done / 1e9, total / 1e9);
            std::string sizes = b;
            if (now - rateT0 >= 10000 && rate > 1.0) {
                const double left = (total - done) / rate;
                if (left >= 5400.0) snprintf(b, sizeof b, " - %.1f h", left / 3600.0);
                else snprintf(b, sizeof b, " - %d min", std::max(1, int(left / 60.0 + 0.5)));
                sizes += b;
            }
            word = word.empty() ? sizes : word + " " + sizes;
        } else if (ph == Phase::Applying && total > 1 && done < total) {
            // ...AND THE INSTALL SAYS HOW FAR TOO (2026-11-24: "seem to be stuck") -- "installing... 15.0 / 21.0 gb"
            char b[96];
            snprintf(b, sizeof b, "%.1f / %.1f gb", done / 1e9, total / 1e9);
            word = std::string(hadGame ? "installing... " : "") + b;
        }
        screen.setWord(word);
        // (the top bar's x ends this process outright -- splash.h; the pieces written so far are kept for next time)
        if (canPlay || workDone || !screen.up()) break;
        Sleep(30);
    }
    work.join();
    {
        std::lock_guard<std::mutex> lk(gS.mu);
        ph = gS.phase, canPlay = gS.canPlay, line = gS.line;
    }
    if (canPlay) {
        screen.setWord("");
        if (HANDLE game = startGame()) {
            // the screen goes by itself once the game's own is up over it; if the game ends first (or never shows its
            // screen in two minutes), it goes now
            const ULONGLONG t0 = GetTickCount64();
            while (screen.up() && GetTickCount64() - t0 < 120000 && WaitForSingleObject(game, 50) == WAIT_TIMEOUT) {
            }
            screen.close();
            screen.wait();
            CloseHandle(game);
            return 0;
        }
        line = "voxelbit could not be started";
    } else if (ph == Phase::SelfUpdate) {
        screen.close();   // (the new launcher brings the screen back up and carries on)
        screen.wait();
        return 0;
    }
    screen.close();
    screen.wait();
    // THE ONE THING A PLAYER MAY SEE OF THE LAUNCHER: why it could not get them into the game
    MessageBoxW(nullptr, widen(line.empty() ? std::string("voxelbit could not be updated") : line).c_str(), L"voxelbit",
                MB_OK | MB_ICONWARNING);
    return 1;
}
