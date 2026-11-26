// platform/discord.cpp -- see discord.h. Discord's local RPC pipe, spoken by hand: each message is an 8-byte header
// (opcode, length, both little-endian uint32) and that many bytes of JSON. Opcodes: 0 hello, 1 frame, 2 close,
// 3 ping, 4 pong. Built WITHOUT the precompiled header (CMakeLists), like netplay.cpp: it includes what it needs.
#include "platform/discord.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <thread>

namespace v2 {
namespace {

// the Discord application "voxelbit" (discord.com/developers, made by the user 2026-11-24) and its art asset's key
constexpr const char *kAppId = "1574959913426227380";
constexpr const char *kCover = "cover";

struct Shared {
    std::mutex m;
    std::condition_variable cv;
    std::string details, state;
    uint64_t gen = 0;          // bumped by every discordPresence call; the worker sends when it differs from its own
    bool started = false;
    long long startUnix = 0;   // "elapsed" on Discord counts from the first call
};
// (never destroyed: the worker is detached and may still be waiting on it while the process exits)
Shared &shared() {
    static Shared *s = new Shared;
    return *s;
}

std::string jsonEsc(const std::string &s) {
    std::string o;
    o.reserve(s.size() + 8);
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += char(c); }
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); o += b; }
        else o += char(c);
    }
    return o;
}

bool writeAll(HANDLE h, const void *p, DWORD n) {
    const char *b = static_cast<const char *>(p);
    while (n > 0) {
        DWORD w = 0;
        if (!WriteFile(h, b, n, &w, nullptr) || w == 0) return false;
        b += w, n -= w;
    }
    return true;
}

bool readAll(HANDLE h, void *p, DWORD n) {
    char *b = static_cast<char *>(p);
    while (n > 0) {
        DWORD r = 0;
        if (!ReadFile(h, b, n, &r, nullptr) || r == 0) return false;
        b += r, n -= r;
    }
    return true;
}

bool writeFrame(HANDLE h, uint32_t op, const std::string &json) {
    const uint32_t hdr[2] = {op, uint32_t(json.size())};
    return writeAll(h, hdr, sizeof hdr) && writeAll(h, json.data(), DWORD(json.size()));
}

// One message, waiting at most `ms` for its header to arrive -- never a blocking read on an empty pipe.
bool readFrame(HANDLE h, uint32_t *op, std::string *json, int ms) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    for (;;) {
        DWORD avail = 0;
        if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr)) return false;
        if (avail >= 8) break;
        if (std::chrono::steady_clock::now() >= until) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    uint32_t hdr[2] = {};
    if (!readAll(h, hdr, sizeof hdr)) return false;
    if (hdr[1] > (1u << 20)) return false;
    json->assign(hdr[1], '\0');
    if (hdr[1] && !readAll(h, json->data(), hdr[1])) return false;
    *op = hdr[0];
    return true;
}

HANDLE openPipe() {
    for (int i = 0; i < 10; ++i) {
        char name[64];
        std::snprintf(name, sizeof name, "\\\\.\\pipe\\discord-ipc-%d", i);
        HANDLE h = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h != INVALID_HANDLE_VALUE) return h;
    }
    return nullptr;
}

std::string activityJson(const std::string &details, const std::string &state, long long start, uint64_t nonce) {
    std::string a = "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(GetCurrentProcessId()) +
                    ",\"activity\":{";
    if (details.size() >= 2) a += "\"details\":\"" + jsonEsc(details) + "\",";
    if (state.size() >= 2) a += "\"state\":\"" + jsonEsc(state) + "\",";
    a += "\"timestamps\":{\"start\":" + std::to_string(start) + "},";
    a += "\"assets\":{\"large_image\":\"" + std::string(kCover) + "\",\"large_text\":\"voxelbit\"}";
    a += "}},\"nonce\":\"" + std::to_string(nonce) + "\"}";
    return a;
}

void worker() {
    Shared &s = shared();
    bool saidNoDiscord = false;
    uint64_t nonce = 0;
    for (;;) {
        HANDLE h = openPipe();
        if (!h) {
            if (!saidNoDiscord) std::printf("v2: discord -- not running; looking again every 20 s\n"), std::fflush(stdout);
            saidNoDiscord = true;
            std::this_thread::sleep_for(std::chrono::seconds(20));
            continue;
        }
        uint32_t op = 0;
        std::string reply;
        const bool hello = writeFrame(h, 0, std::string("{\"v\":1,\"client_id\":\"") + kAppId + "\"}") &&
                           readFrame(h, &op, &reply, 5000) && op == 1;
        if (!hello) {
            std::printf("v2: discord -- the hello was refused (op %u): %.200s\n", op, reply.c_str());
            std::fflush(stdout);
            CloseHandle(h);
            std::this_thread::sleep_for(std::chrono::seconds(60));
            continue;
        }
        saidNoDiscord = false;
        uint64_t sent = 0;
        bool alive = true;
        while (alive) {
            std::string details, state;
            long long start = 0;
            uint64_t gen = 0;
            {
                std::unique_lock<std::mutex> lk(s.m);
                s.cv.wait_for(lk, std::chrono::seconds(5), [&] { return s.gen != sent; });
                gen = s.gen, details = s.details, state = s.state, start = s.startUnix;
            }
            if (gen != sent) {
                if (!writeFrame(h, 1, activityJson(details, state, start, ++nonce))) break;
                if (readFrame(h, &op, &reply, 5000) && reply.find("\"evt\":\"ERROR\"") != std::string::npos)
                    std::printf("v2: discord -- the activity was refused: %.300s\n", reply.c_str());
                else
                    std::printf("v2: discord -- showing \"%s\" / \"%s\"\n", details.c_str(), state.c_str());
                std::fflush(stdout);
                sent = gen;
            }
            // what Discord says in between: a ping is answered, a close or a broken pipe ends this connection
            for (;;) {
                DWORD avail = 0;
                if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr)) { alive = false; break; }
                if (avail < 8) break;
                if (!readFrame(h, &op, &reply, 1000)) { alive = false; break; }
                if (op == 3 && !writeFrame(h, 4, reply)) { alive = false; break; }
                if (op == 2) { alive = false; break; }
            }
        }
        CloseHandle(h);
        std::printf("v2: discord -- the connection closed; looking again in 20 s\n");
        std::fflush(stdout);
        std::this_thread::sleep_for(std::chrono::seconds(20));
    }
}

}  // namespace

void discordPresence(const std::string &details, const std::string &state) {
    if (const char *e = std::getenv("V2_DISCORD"); e && e[0] == '0') return;
    Shared &s = shared();
    bool first = false;
    {
        std::lock_guard<std::mutex> lk(s.m);
        s.details = details, s.state = state;
        ++s.gen;
        if (!s.started) {
            s.started = first = true;
            s.startUnix = (long long)std::time(nullptr);
        }
    }
    s.cv.notify_all();
    // (detached: it holds no game state, and the process exit closing its pipe is what clears the presence)
    if (first) std::thread(worker).detach();
}

}  // namespace v2
