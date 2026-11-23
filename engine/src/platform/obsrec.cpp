// obsrec.cpp -- see obsrec.h. A small obs-websocket v5 client: one TCP connection a request batch, the RFC 6455
// handshake, masked text frames out, plain frames in; OBS's Hello -> Identify (its SHA-256 challenge when the server
// asks for a password, read from OBS's own config on this PC), then requests one at a time, each answered by requestId.
// winsock2.h before windows.h -- this file skips the precompiled header (CMakeLists.txt), as netplay.cpp does.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <shlobj.h>
#include <tlhelp32.h>

#include "platform/obsrec.h"

#include <atomic>
#include <filesystem>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "ws2_32.lib")

namespace v2 {
namespace obsrec {
namespace {

std::atomic<bool> gActive{false}, gBusy{false};
// THE OBS THIS GAME STARTED (launchObs), so the game can close it as it closes (shutdown) -- user 2026-11-22: "obs is
// open? it doesnt say it is": started minimized to the tray for the first take, it was left running after the game,
// out of sight and holding video memory. One the player opened themselves is never touched
std::atomic<HANDLE> gLaunched{nullptr};
std::atomic<DWORD> gLaunchedPid{0};
std::mutex gMsgLock;
std::string gMsg;
std::string gSaved;   // a finished take, for the game's editor (takeSaved)
std::string gPrevScene;   // (the scene OBS showed before ours -- put back after)

void say(const std::string &m) {
    std::printf("v2: obs -- %s\n", m.c_str());
    std::fflush(stdout);
    std::lock_guard<std::mutex> lk(gMsgLock);
    gMsg = m;
}

std::string base64(const unsigned char *p, size_t n) {
    static const char *k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string o;
    for (size_t i = 0; i < n; i += 3) {
        const unsigned v = (unsigned(p[i]) << 16) | (i + 1 < n ? unsigned(p[i + 1]) << 8 : 0u) | (i + 2 < n ? unsigned(p[i + 2]) : 0u);
        o += k[(v >> 18) & 63];
        o += k[(v >> 12) & 63];
        o += i + 1 < n ? k[(v >> 6) & 63] : '=';
        o += i + 2 < n ? k[v & 63] : '=';
    }
    return o;
}

bool sha256(const std::string &s, unsigned char out[32]) {
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    bool ok = BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)) &&
              BCRYPT_SUCCESS(BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0)) &&
              BCRYPT_SUCCESS(BCryptHashData(h, (PUCHAR)s.data(), ULONG(s.size()), 0)) &&
              BCRYPT_SUCCESS(BCryptFinishHash(h, out, 32, 0));
    if (h) BCryptDestroyHash(h);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    return ok;
}

// a JSON string's value by key -- enough for OBS's flat answers ("key":"value"), \" and \\ unescaped
std::string jstr(const std::string &j, const char *key) {
    const std::string k = std::string("\"") + key + "\"";
    size_t p = j.find(k);
    if (p == std::string::npos) return {};
    p = j.find(':', p + k.size());
    if (p == std::string::npos) return {};
    p = j.find('"', p);
    if (p == std::string::npos) return {};
    std::string o;
    for (size_t i = p + 1; i < j.size() && j[i] != '"'; ++i) {
        if (j[i] == '\\' && i + 1 < j.size()) {
            ++i;
            o += j[i] == 'n' ? '\n' : j[i];
        } else
            o += j[i];
    }
    return o;
}
long jnum(const std::string &j, const char *key, long dflt) {
    const std::string k = std::string("\"") + key + "\"";
    size_t p = j.find(k);
    if (p == std::string::npos) return dflt;
    p = j.find(':', p + k.size());
    if (p == std::string::npos) return dflt;
    return std::strtol(j.c_str() + p + 1, nullptr, 10);
}
bool jbool(const std::string &j, const char *key, bool dflt) {
    const std::string k = std::string("\"") + key + "\"";
    size_t p = j.find(k);
    if (p == std::string::npos) return dflt;
    p = j.find(':', p + k.size());
    if (p == std::string::npos) return dflt;
    while (p + 1 < j.size() && (j[p + 1] == ' ' || j[p + 1] == '\t')) ++p;
    return j.compare(p + 1, 4, "true") == 0;
}
std::string jesc(const std::string &s) {
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        if (unsigned(c) < 0x20) continue;
        o += c;
    }
    return o;
}
std::string utf8(const wchar_t *w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n > 0 ? n - 1 : 0), '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

// OBS's own websocket settings on this PC: %APPDATA%\obs-studio\plugin_config\obs-websocket\config.json
struct Config {
    bool found = false, enabled = false, auth = false;
    int port = 4455;
    std::string password, path;
};
Config readConfig() {
    Config c;
    wchar_t app[MAX_PATH] = {};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, app))) return c;
    c.path = utf8(app) + "\\obs-studio\\plugin_config\\obs-websocket\\config.json";
    std::ifstream f(c.path, std::ios::binary);
    if (!f) return c;
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string j = ss.str();
    c.found = true;
    c.enabled = jbool(j, "server_enabled", false);
    c.auth = jbool(j, "auth_required", false);
    c.port = int(jnum(j, "server_port", 4455));
    c.password = jstr(j, "server_password");
    return c;
}
// (OBS closed: its server switched on in its config before it starts -- it reads the file at launch)
void enableInConfig(const Config &c) {
    std::ifstream f(c.path, std::ios::binary);
    if (!f) return;
    std::stringstream ss;
    ss << f.rdbuf();
    f.close();
    std::string j = ss.str();
    const size_t p = j.find("\"server_enabled\"");
    if (p == std::string::npos) return;
    const size_t q = j.find("false", p);
    if (q == std::string::npos || q > p + 24) return;
    j.replace(q, 5, "true");
    std::ofstream o(c.path, std::ios::binary | std::ios::trunc);
    o << j;
}

bool obsRunning() {   // (an obs64.exe in the process list)
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof pe;
    bool found = false;
    for (BOOL more = Process32FirstW(snap, &pe); more && !found; more = Process32NextW(snap, &pe))
        found = _wcsicmp(pe.szExeFile, L"obs64.exe") == 0;
    CloseHandle(snap);
    return found;
}
bool launchObs() {
    wchar_t pf[MAX_PATH] = {};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PROGRAM_FILES, nullptr, 0, pf))) return false;
    std::wstring dir = std::wstring(pf) + L"\\obs-studio\\bin\\64bit";
    std::wstring exe = dir + L"\\obs64.exe";
    std::wstring cmd = L"\"" + exe + L"\" --minimize-to-tray --disable-shutdown-check";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_SHOWMINNOACTIVE;   // (never in front of the game)
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) return false;
    CloseHandle(pi.hThread);
    // (kept: the game closes this one as it closes -- see shutdown)
    if (HANDLE old = gLaunched.exchange(pi.hProcess)) CloseHandle(old);
    gLaunchedPid = pi.dwProcessId;
    return true;
}

// a byte onto a frame (through unsigned: a constant like 0x81 does not fit a signed char -- C4310 under /WX)
void byte(std::string &f, unsigned v) { f.push_back(static_cast<char>(static_cast<unsigned char>(v & 255u))); }

// -- one websocket connection -------------------------------------------------------------------------------------------
struct Ws {
    SOCKET s = INVALID_SOCKET;
    std::string in;   // (bytes read past the last frame)
    ~Ws() { reset(); }
    void reset() {
        if (s != INVALID_SOCKET) closesocket(s);
        s = INVALID_SOCKET;
        in.clear();
    }
    bool open(int port) {
        WSADATA wd;
        WSAStartup(MAKEWORD(2, 2), &wd);
        s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return false;
        DWORD tmo = 4000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tmo, sizeof tmo);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons(u_short(port));
        inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
        if (connect(s, (sockaddr *)&a, sizeof a) != 0) return false;
        unsigned char key[16];
        for (auto &b : key) b = (unsigned char)(std::rand() & 255);
        const std::string req = "GET / HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) +
                                "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + base64(key, 16) +
                                "\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: obswebsocket.json\r\n\r\n";
        if (send(s, req.data(), int(req.size()), 0) != int(req.size())) return false;
        std::string h;
        char buf[1024];
        while (h.find("\r\n\r\n") == std::string::npos) {
            const int n = recv(s, buf, sizeof buf, 0);
            if (n <= 0) return false;
            h.append(buf, size_t(n));
        }
        if (h.compare(0, 12, "HTTP/1.1 101") != 0) return false;
        in = h.substr(h.find("\r\n\r\n") + 4);
        return true;
    }
    bool sendText(const std::string &t) {
        std::string f;
        byte(f, 0x81u);   // (FIN + text)
        const size_t n = t.size();
        if (n < 126) byte(f, 0x80u | unsigned(n));
        else if (n < 65536) byte(f, 0x80u | 126u), byte(f, unsigned(n >> 8)), byte(f, unsigned(n));
        else return false;
        unsigned char m[4];
        for (auto &b : m) b = (unsigned char)(std::rand() & 255);
        f.append((const char *)m, 4);
        for (size_t i = 0; i < n; ++i) f += char(t[i] ^ m[i & 3]);
        return send(s, f.data(), int(f.size()), 0) == int(f.size());
    }
    bool need(size_t n) {
        char buf[4096];
        while (in.size() < n) {
            const int r = recv(s, buf, sizeof buf, 0);
            if (r <= 0) return false;
            in.append(buf, size_t(r));
        }
        return true;
    }
    bool readText(std::string *out) {   // one message (fragments joined; pings answered)
        out->clear();
        for (;;) {
            if (!need(2)) return false;
            const unsigned b0 = (unsigned char)in[0], b1 = (unsigned char)in[1];
            size_t len = b1 & 127, hdr = 2;
            if (len == 126) {
                if (!need(4)) return false;
                len = (size_t((unsigned char)in[2]) << 8) | (unsigned char)in[3], hdr = 4;
            } else if (len == 127) {
                if (!need(10)) return false;
                len = 0;
                for (int i = 2; i < 10; ++i) len = (len << 8) | (unsigned char)in[size_t(i)];
                hdr = 10;
            }
            if (!need(hdr + len)) return false;
            const std::string payload = in.substr(hdr, len);
            in.erase(0, hdr + len);
            const unsigned op = b0 & 15;
            if (op == 9) {   // ping -> pong
                std::string f;
                byte(f, 0x8Au);   // (FIN + pong)
                byte(f, 0x80u | unsigned(payload.size() & 127));
                f.append(4, '\0');
                f += payload;
                send(s, f.data(), int(f.size()), 0);
                continue;
            }
            if (op == 8) return false;
            *out += payload;
            if (b0 & 0x80) return true;
        }
    }
};

struct Session {
    Ws ws;
    int next = 1;
    bool hello(const Config &c, std::string *why) {
        std::string m;
        if (!ws.readText(&m) || jnum(m, "op", -1) != 0) return *why = "no Hello from OBS", false;
        std::string ident = "{\"op\":1,\"d\":{\"rpcVersion\":1";
        const std::string challenge = jstr(m, "challenge"), salt = jstr(m, "salt");
        if (!challenge.empty()) {
            if (c.password.empty()) return *why = "OBS asks for a password and none is set in its config", false;
            unsigned char d1[32], d2[32];
            if (!sha256(c.password + salt, d1)) return *why = "hash failed", false;
            if (!sha256(base64(d1, 32) + challenge, d2)) return *why = "hash failed", false;
            ident += ",\"authentication\":\"" + base64(d2, 32) + "\"";
        }
        ident += ",\"eventSubscriptions\":0}}";
        if (!ws.sendText(ident)) return *why = "could not identify", false;
        if (!ws.readText(&m) || jnum(m, "op", -1) != 2) return *why = "OBS refused the sign-in (password?)", false;
        return true;
    }
    // one request -- its answer, *ok its result, *code OBS's status code
    std::string call(const std::string &type, const std::string &data, bool *ok, long *code) {
        const std::string id = std::to_string(next++);
        std::string r = "{\"op\":6,\"d\":{\"requestType\":\"" + type + "\",\"requestId\":\"" + id + "\"";
        if (!data.empty()) r += ",\"requestData\":" + data;
        r += "}}";
        *ok = false, *code = -1;
        if (!ws.sendText(r)) return {};
        std::string m;
        for (int guard = 0; guard < 64; ++guard) {
            if (!ws.readText(&m)) return {};
            if (jnum(m, "op", -1) == 7 && jstr(m, "requestId") == id) {
                *ok = jbool(m, "result", false);
                *code = jnum(m, "code", -1);
                return m;
            }
        }
        return {};
    }
};

// connect (starting OBS when it is closed), sign in
bool connectObs(Session *s, std::string *why) {
    Config c = readConfig();
    if (!c.found) return *why = "OBS is not set up on this PC (no obs-websocket config)", false;
    const bool running = obsRunning();
    if (!c.enabled) {
        if (running)
            return *why = "turn on OBS's remote control: OBS > Tools > WebSocket Server Settings > Enable WebSocket server", false;
        enableInConfig(c);
        c = readConfig();
    }
    if (s->ws.open(c.port)) return s->hello(c, why);
    if (!running) {
        say("starting OBS");
        if (!launchObs()) return *why = "could not start OBS", false;
        for (int t = 0; t < 40; ++t) {   // (up to ~20 s for it to come up)
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            s->ws.reset();
            if (s->ws.open(c.port)) return s->hello(c, why);
        }
    }
    return *why = "could not reach OBS on port " + std::to_string(c.port), false;
}

// THE TAKES GO TO <voxelbit>/recordings (user 2026-11-22: "when im done recording... put the file in the recordings
// folder in the voxelbit folder"): VOXELBIT_HOME's, else the first folder up from the exe that holds both "engine" and
// "recordings" (C:/voxelbit on this PC), else "recordings" beside the exe -- made if it is not there
std::string recordingsFolder() {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (const char *home = std::getenv("VOXELBIT_HOME"); home && *home) {
        fs::path d = (fs::path(home) / "recordings").lexically_normal();   // (VOXELBIT_HOME is "C:/voxelbit/." here)
        if (fs::exists(d, ec) || fs::create_directories(d, ec)) return d.make_preferred().string();
    }
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    fs::path up = fs::path(exe).parent_path();
    const fs::path beside = up / "recordings";
    for (int k = 0; k < 8 && !up.empty() && up != up.parent_path(); ++k, up = up.parent_path())
        if (fs::is_directory(up / "recordings", ec) && fs::is_directory(up / "engine", ec)) return (up / "recordings").string();
    if (fs::exists(beside, ec) || fs::create_directories(beside, ec)) return beside.string();
    return {};
}
// OBS's canvas as it was before a take set it to the game's window (put back by stopWork)
long gPrevBaseW = 0, gPrevBaseH = 0, gPrevOutW = 0, gPrevOutH = 0;

// THE GAME KEEPS THE FRONT WHILE OBS STARTS (user 2026-11-22, a blurry first second of the first take: "when I first record
// the screen is blurry"): launching OBS took the foreground for a moment (earth.log: "window NOT in front | fg ok,
// presenting 1 of a possible 6"), and the window coming back re-declares frame generation WITH THE HISTORY RESET
// (app_frame.cpp slReset_ -- it is the shared DLSS constants' reset, so ray reconstruction starts over too): at a third of
// 4K that is a smeared, blocky picture for the first second the take catches. Only the FIRST take launches OBS, so only
// it was blurry. Now: while a take starts, other programs may not take the front (LockSetForegroundWindow -- the player's
// own clicks and Alt still can), and if OBS has it anyway when the start is done, the game takes it back
bool obsHasFront() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    bool obs = false;
    if (HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        wchar_t exe[MAX_PATH] = {};
        DWORD n = MAX_PATH;
        if (QueryFullProcessImageNameW(ph, 0, exe, &n)) {
            const std::wstring full(exe);
            const size_t sl = full.find_last_of(L"\\/");
            obs = _wcsicmp((sl == std::wstring::npos ? full : full.substr(sl + 1)).c_str(), L"obs64.exe") == 0;
        }
        CloseHandle(ph);
    }
    return obs;
}
struct KeepFront {
    HWND game;
    bool locked;
    explicit KeepFront(HWND h) : game(h), locked(h && GetForegroundWindow() == h && LockSetForegroundWindow(LSFW_LOCK)) {}
    void takeBack() const {
        if (game && GetForegroundWindow() != game && obsHasFront()) {
            SetForegroundWindow(game);
            say("OBS took the front -- the game took it back");
        }
    }
    ~KeepFront() {
        if (locked) LockSetForegroundWindow(LSFW_UNLOCK);
        takeBack();
    }
    KeepFront(const KeepFront &) = delete;
    KeepFront &operator=(const KeepFront &) = delete;
};

void startWork(HWND hwnd) {
    const KeepFront front(hwnd);
    Session s;
    std::string why;
    if (!connectObs(&s, &why)) {
        say("not recording -- " + why);
        return;
    }
    front.takeBack();   // (OBS is up: before the capture is set up and the take begins)
    bool ok;
    long code;
    const std::string cur = s.call("GetCurrentProgramScene", "", &ok, &code);
    gPrevScene = ok ? jstr(cur, "currentProgramSceneName") : std::string();
    if (gPrevScene.empty() && ok) gPrevScene = jstr(cur, "sceneName");
    s.call("CreateScene", "{\"sceneName\":\"voxelbit\"}", &ok, &code);   // (601: it is there already)
    // THE GAME'S OWN WINDOW, as OBS names one: "title:class:exe" (a ':' in them written #3A); found by its exe first
    wchar_t title[512] = {}, cls[256] = {}, exe[MAX_PATH] = {};
    GetWindowTextW(hwnd, title, 512);
    GetClassNameW(hwnd, cls, 256);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    std::string exeName = "v1.exe";
    if (HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        DWORD n = MAX_PATH;
        if (QueryFullProcessImageNameW(ph, 0, exe, &n)) {
            const std::string full = utf8(exe);
            const size_t sl = full.find_last_of("\\/");
            exeName = sl == std::string::npos ? full : full.substr(sl + 1);
        }
        CloseHandle(ph);
    }
    auto colon = [](std::string v) {
        std::string o;
        for (char ch : v) o += ch == ':' ? std::string("#3A") : std::string(1, ch);
        return o;
    };
    const std::string win = colon(utf8(title)) + ":" + colon(utf8(cls)) + ":" + colon(exeName);
    const std::string settings = "{\"capture_mode\":\"window\",\"window\":\"" + jesc(win) +
                                 "\",\"priority\":2,\"capture_cursor\":false,\"allow_transparency\":false,\"capture_audio\":true}";
    s.call("CreateInput", "{\"sceneName\":\"voxelbit\",\"inputName\":\"voxelbit game\",\"inputKind\":\"game_capture\",\"inputSettings\":" +
                              settings + ",\"sceneItemEnabled\":true}",
           &ok, &code);
    if (!ok) s.call("SetInputSettings", "{\"inputName\":\"voxelbit game\",\"inputSettings\":" + settings + "}", &ok, &code);
    s.call("SetCurrentProgramScene", "{\"sceneName\":\"voxelbit\"}", &ok, &code);
    // THE TAKE IS THE WINDOW, AT ITS SIZE (user 2026-11-22: "when in recording... the screen ratio or resolution isnt right...
    // its zoomed in on the corner"): OBS put the capture at its own canvas size -- a 4K window on a 1080p canvas showed
    // its top-left quarter. Now the canvas (base and output) is the window's client area in real pixels -- this thread
    // DPI-aware first, or the 175% scaling would halve it -- and the capture fitted inside it; the old canvas comes back
    // when the take stops. (Refused while OBS is already recording or streaming: the fit alone still frames it)
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    long cw = 0, ch = 0;
    {
        RECT rc{};
        if (GetClientRect(hwnd, &rc)) cw = (rc.right - rc.left) & ~1L, ch = (rc.bottom - rc.top) & ~1L;
    }
    {
        const std::string vs = s.call("GetVideoSettings", "", &ok, &code);
        if (ok) {
            gPrevBaseW = jnum(vs, "baseWidth", 0), gPrevBaseH = jnum(vs, "baseHeight", 0);
            gPrevOutW = jnum(vs, "outputWidth", 0), gPrevOutH = jnum(vs, "outputHeight", 0);
        }
        if (cw >= 64 && ch >= 64 && (cw != gPrevBaseW || ch != gPrevBaseH || cw != gPrevOutW || ch != gPrevOutH)) {
            s.call("SetVideoSettings", "{\"baseWidth\":" + std::to_string(cw) + ",\"baseHeight\":" + std::to_string(ch) +
                                           ",\"outputWidth\":" + std::to_string(cw) + ",\"outputHeight\":" + std::to_string(ch) + "}",
                   &ok, &code);
            if (!ok) gPrevBaseW = 0;   // (not changed: nothing to put back)
        } else {
            gPrevBaseW = 0;
        }
        const std::string now = s.call("GetVideoSettings", "", &ok, &code);
        const long bw = ok ? jnum(now, "baseWidth", 0) : 0, bh = ok ? jnum(now, "baseHeight", 0) : 0;
        const std::string si = s.call("GetSceneItemId", "{\"sceneName\":\"voxelbit\",\"sourceName\":\"voxelbit game\"}", &ok, &code);
        const long id = ok ? jnum(si, "sceneItemId", -1) : -1;
        if (bw > 0 && bh > 0 && id >= 0)
            s.call("SetSceneItemTransform",
                   "{\"sceneName\":\"voxelbit\",\"sceneItemId\":" + std::to_string(id) +
                       ",\"sceneItemTransform\":{\"positionX\":0,\"positionY\":0,\"alignment\":5,\"rotation\":0,"
                       "\"boundsType\":\"OBS_BOUNDS_SCALE_INNER\",\"boundsAlignment\":0,\"boundsWidth\":" +
                       std::to_string(bw) + ",\"boundsHeight\":" + std::to_string(bh) + "}}",
                   &ok, &code);
    }
    // ...INTO <voxelbit>/recordings (see recordingsFolder; stopWork moves it there too if OBS kept its own folder)
    if (const std::string dir = recordingsFolder(); !dir.empty())
        s.call("SetRecordDirectory", "{\"recordDirectory\":\"" + jesc(dir) + "\"}", &ok, &code);
    s.call("StartRecord", "", &ok, &code);
    if (ok || code == 500) {   // (500: OBS says it is already recording)
        gActive = true;
        say("recording (OBS)");
    } else
        say("OBS would not start recording (code " + std::to_string(code) + ")");
}

void stopWork() {
    Session s;
    std::string why;
    if (!connectObs(&s, &why)) {
        say("could not reach OBS to stop -- " + why);
        return;
    }
    bool ok;
    long code;
    const std::string r = s.call("StopRecord", "", &ok, &code);
    gActive = false;
    std::string path = jstr(r, "outputPath");
    if (!gPrevScene.empty()) s.call("SetCurrentProgramScene", "{\"sceneName\":\"" + jesc(gPrevScene) + "\"}", &ok, &code);
    // the canvas as it was (see startWork)
    if (gPrevBaseW > 0 && gPrevBaseH > 0 && gPrevOutW > 0 && gPrevOutH > 0) {
        s.call("SetVideoSettings", "{\"baseWidth\":" + std::to_string(gPrevBaseW) + ",\"baseHeight\":" + std::to_string(gPrevBaseH) +
                                       ",\"outputWidth\":" + std::to_string(gPrevOutW) + ",\"outputHeight\":" + std::to_string(gPrevOutH) + "}",
               &ok, &code);
        gPrevBaseW = 0;
    }
    // ...AND THE FILE IN <voxelbit>/recordings, if OBS wrote it somewhere else (an older OBS without SetRecordDirectory):
    // moved once OBS lets go of it (a few tries -- it finishes the file as it stops)
    if (!path.empty()) {
        namespace fs = std::filesystem;
        std::error_code ec;
        const std::string dir = recordingsFolder();
        const fs::path from = fs::u8path(path);
        if (!dir.empty() && !fs::equivalent(from.parent_path(), fs::path(dir), ec)) {
            fs::path to = fs::path(dir) / from.filename();
            for (int k = 2; fs::exists(to, ec) && k < 1000; ++k)
                to = fs::path(dir) / (from.stem().string() + " (" + std::to_string(k) + ")" + from.extension().string());
            for (int t = 0; t < 40; ++t) {
                if (MoveFileExW(from.wstring().c_str(), to.wstring().c_str(), MOVEFILE_COPY_ALLOWED)) {
                    path = to.u8string();
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
            }
        }
    }
    say(path.empty() ? std::string("OBS stopped recording") : "saved -- " + path);
    // ...AND INTO OUR EDITOR (user 2026-11-22: "when I record footage... I want you to put the footage in our own editor
    // so we can edit it"): the game thread opens it (takeSaved -> openVideoEditor), as the in-game recorder's takes open
    // ...ONCE OBS HAS LET GO OF IT (the first take: "could not open ... for editing" -- StopRecord answers while OBS is
    // still writing the MP4's index, the last thing in the file, and the editor's probe read a file with none): the
    // file opened with NO sharing succeeds only when nobody else holds it, and its size has stopped changing -- up to 20 s
    if (!path.empty()) {
        const std::wstring wp = std::filesystem::u8path(path).wstring();
        long long lastSize = -1;
        for (int t = 0; t < 80; ++t) {
            HANDLE fh = CreateFileW(wp.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (fh != INVALID_HANDLE_VALUE) {
                LARGE_INTEGER sz{};
                GetFileSizeEx(fh, &sz);
                CloseHandle(fh);
                if (sz.QuadPart > 0 && sz.QuadPart == lastSize) break;
                lastSize = sz.QuadPart;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
        std::lock_guard<std::mutex> lk(gMsgLock);
        gSaved = path;
    }
}

}   // namespace

bool enabled() {
    static const bool on = [] {
        const char *e = std::getenv("V2_RECORDER");
        return !(e && std::strcmp(e, "builtin") == 0);
    }();
    return on;
}
bool active() { return gActive.load(); }
bool busy() { return gBusy.load(); }

void shutdown() {
    HANDLE h = gLaunched.exchange(nullptr);
    const DWORD pid = gLaunchedPid.exchange(0);
    if (!h) return;   // (OBS was the player's own, or never started by us)
    if (WaitForSingleObject(h, 0) == WAIT_OBJECT_0) {   // (already gone)
        CloseHandle(h);
        return;
    }
    // a take still running is stopped first, so its file is finished (stopWork waits on OBS)
    for (int i = 0; i < 100 && gBusy.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
    if (gActive.load()) stopWork();
    // ...then OBS asked to close: WM_CLOSE to ITS top-level windows (the exact process, never by name), a few seconds
    // to save and go; past that, that one process ended
    struct Find {
        DWORD pid;
        int sent = 0;
    } f{pid};
    EnumWindows(
        [](HWND w, LPARAM lp) -> BOOL {
            Find *f = reinterpret_cast<Find *>(lp);
            DWORD p = 0;
            GetWindowThreadProcessId(w, &p);
            if (p == f->pid) PostMessageW(w, WM_CLOSE, 0, 0), ++f->sent;
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&f));
    const DWORD waited = WaitForSingleObject(h, 4000);
    if (waited != WAIT_OBJECT_0) {
        TerminateProcess(h, 0);
        WaitForSingleObject(h, 2000);
        std::printf("v2: obs -- the OBS this game started (PID %lu) did not close in 4 s; ended\n", (unsigned long)pid);
    } else
        std::printf("v2: obs -- the OBS this game started (PID %lu) closed with the game\n", (unsigned long)pid);
    std::fflush(stdout);
    CloseHandle(h);
}
std::string takeSaved() {
    std::lock_guard<std::mutex> lk(gMsgLock);
    std::string p;
    p.swap(gSaved);
    return p;
}
std::string takeMessage() {
    std::lock_guard<std::mutex> lk(gMsgLock);
    std::string m;
    m.swap(gMsg);
    return m;
}
void toggle(void *gameHwnd) {
    if (gBusy.exchange(true)) return;   // (one at a time)
    const bool stop = gActive.load();
    HWND h = (HWND)gameHwnd;
    std::thread([stop, h] {
        if (stop) stopWork();
        else startWork(h);
        gBusy = false;
    }).detach();
}

}   // namespace obsrec
}   // namespace v2
