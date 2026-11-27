// platform/crashsend.cpp -- see crashsend.h. Built WITHOUT the precompiled header (CMakeLists): its own small includes.
#include "platform/crashsend.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "platform/http.h"   // (windows.h + winhttp.h)

#include <algorithm>
#include <atomic>
#include <iterator>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <thread>

namespace v2 {
namespace {

constexpr size_t kMaxReport = 192u << 10;   // the newest 192 KB of what is new -- a stack is ~5 KB

std::string exeDir() {
    char buf[MAX_PATH] = {0};
    GetModuleFileNameA(nullptr, buf, MAX_PATH);
    std::string p(buf);
    const size_t cut = p.find_last_of("\\/");
    return cut == std::string::npos ? std::string(".") : p.substr(0, cut);
}

bool readFile(const std::string &path, std::string *out) {
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    out->clear();
    char buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out->append(buf, n);
    std::fclose(f);
    return true;
}

// every spelling of `what` (any case) -> `with`; nothing shorter than 3 characters is replaced
void replaceAllNoCase(std::string &s, const std::string &what, const std::string &with) {
    if (what.size() < 3) return;
    auto low = [](std::string t) {
        std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return char(std::tolower(c)); });
        return t;
    };
    const std::string w = low(what);
    std::string l = low(s);
    size_t at = 0;
    while ((at = l.find(w, at)) != std::string::npos) {
        s.replace(at, what.size(), with);
        l.replace(at, what.size(), with);
        at += with.size();
    }
}

// THE PLAYER'S NAME ONLY WHERE IT IS A NAME: their profile folder, and Users\<name> in any path. Not every bare
// occurrence -- a PC or account called "voxelbit" (this one) turned "voxelbit.exe" and the report's own first line into
// "<pc>", and the server refused that first test (2026-11-25).
void scrub(std::string &s) {
    char v[MAX_PATH];
    if (GetEnvironmentVariableA("USERPROFILE", v, MAX_PATH)) replaceAllNoCase(s, v, "%USERPROFILE%");
    if (GetEnvironmentVariableA("USERNAME", v, MAX_PATH)) {
        replaceAllNoCase(s, std::string("\\Users\\") + v, "\\Users\\<user>");
        replaceAllNoCase(s, std::string("/Users/") + v, "/Users/<user>");
    }
}

std::string windowsVersion() {
    using RtlGetVersionFn = LONG(WINAPI *)(OSVERSIONINFOW *);
    OSVERSIONINFOW vi{};
    vi.dwOSVersionInfoSize = sizeof vi;
    if (HMODULE nt = GetModuleHandleA("ntdll.dll"))
        if (auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(nt, "RtlGetVersion")); fn && fn(&vi) == 0) {
            char b[64];
            std::snprintf(b, sizeof b, "%lu.%lu.%lu", vi.dwMajorVersion, vi.dwMinorVersion, vi.dwBuildNumber);
            return b;
        }
    return "?";
}

// the exe's own date and size: which build crashed (every published v1.exe differs in both)
// (the GAME's exe -- voxelbit.exe installed, v1.exe in the dev tree -- even when voxelbit-crash.exe is the one asking)
std::string exeStamp() {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    bool got = false;
    for (const char *name : {"voxelbit.exe", "v1.exe"})
        if (!got) got = GetFileAttributesExA((exeDir() + "\\" + name).c_str(), GetFileExInfoStandard, &a) != 0;
    if (!got) {
        char path[MAX_PATH] = {0};
        GetModuleFileNameA(nullptr, path, MAX_PATH);
        if (!GetFileAttributesExA(path, GetFileExInfoStandard, &a)) return "?";
    }
    SYSTEMTIME st{};
    FileTimeToSystemTime(&a.ftLastWriteTime, &st);
    char b[96];
    std::snprintf(b, sizeof b, "%04u-%02u-%02u %02u:%02u UTC, %llu bytes", st.wYear, st.wMonth, st.wDay, st.wHour,
                  st.wMinute, ((unsigned long long)a.nFileSizeHigh << 32) | a.nFileSizeLow);
    return b;
}

// ONE SENDER AT A TIME: the crash's own sender (voxelbit-crash.exe) and a relaunched game's both read crash.sent -- the
// second waits for the first and then finds nothing new, so a report never arrives twice
struct SendLock {
    HANDLE m = CreateMutexA(nullptr, FALSE, "Local\\voxelbit-crashsend");
    SendLock() { if (m) WaitForSingleObject(m, 60000); }
    ~SendLock() { if (m) { ReleaseMutex(m); CloseHandle(m); } }
};

// THE GAME'S OWN LOG TOO (user 2026-11-26: "I thought we took care of him having to send us files?" -- the AMD friend's
// reports said where it died but not what the run was doing, and getting game.log meant asking him for it): the last
// 48 KB of the crashed run's game.log rides along. At the crash (voxelbit-crash.exe) that run's log is game.log; at a
// relaunch main() has already moved it to game.prev.log. Scrubbed with the rest.
constexpr size_t kMaxGameLog = 48u << 10;
std::string gameLogTail(bool atCrash) {
    const std::string name = atCrash ? "game.log" : "game.prev.log";
    std::string t;
    if (!readFile(exeDir() + "\\" + name, &t) || t.empty()) return std::string();
    if (t.size() > kMaxGameLog) {
        t = t.substr(t.size() - kMaxGameLog);
        const size_t nl = t.find('\n');
        if (nl != std::string::npos) t = t.substr(nl + 1);   // (from a whole line)
        t = "(... earlier lines cut ...)\n" + t;
    }
    return "\n=== " + name + " (its last lines) ===\n" + t;
}

void sendNow(const std::string &about, bool atCrash) {
    SendLock lock;
    const std::string dir = exeDir();
    const std::string logPath = dir + "\\crash.log", markPath = dir + "\\crash.sent";
    std::string log;
    if (!readFile(logPath, &log) || log.empty()) return;
    size_t sent = 0;
    {
        std::string mark;
        if (readFile(markPath, &mark)) sent = size_t(std::strtoull(mark.c_str(), nullptr, 10));
    }
    if (sent > log.size()) sent = 0;   // crash.log was deleted and begun again
    if (sent == log.size()) return;
    std::string fresh = log.substr(sent);
    if (fresh.find("=== v2 ") == std::string::npos) {   // (CRASH, first-chance fault and FREEZE blocks all start so)
        // (nothing that is a report -- just remember it was seen)
    } else {
        if (fresh.size() > kMaxReport) fresh = "(... older part cut ...)\n" + fresh.substr(fresh.size() - kMaxReport);
        std::string body = "voxelbit crash report\n";
        body += "exe       " + exeStamp() + "\n";
        body += "windows   " + windowsVersion() + "\n";
        body += about;
        if (!body.empty() && body.back() != '\n') body += '\n';
        body += "\n" + fresh;
        body += gameLogTail(atCrash);
        scrub(body);

        http::Request rq;
        rq.host = L"update.voxelbit.net";   // the VPS (cloud/crash/crashd.py)
        rq.method = L"POST";
        rq.path = L"/crash";
        rq.headers = {{L"Content-Type", L"text/plain; charset=utf-8"}, {L"X-VB-Crash", L"1"}};
        rq.body = body;
        rq.connectMs = 8000, rq.sendMs = 15000, rq.recvMs = 15000;
        const http::Response r = http::send(rq);
        if (r.status != 200 || r.body.compare(0, 2, "ok") != 0) {
            std::printf("v2: crash report -- not sent (status %d%s%s); trying again next launch\n", r.status,
                        r.error.empty() ? "" : ", ", r.error.c_str());
            std::fflush(stdout);
            return;
        }
        std::printf("v2: crash report -- sent (%zu bytes)\n", body.size());
        std::fflush(stdout);
    }
    if (FILE *f = std::fopen(markPath.c_str(), "wb")) {
        std::fprintf(f, "%zu\n", log.size());
        std::fclose(f);
    }
}

// THE CRASH'S OWN SENDER, made ready while nothing is wrong: the command line is written now, so the crash only has to
// start a process (no allocation, no network, in a process that is dying)
wchar_t gSenderCmd[4096] = {};
std::atomic<bool> gSenderStarted{false};

void startSender() {
    if (!gSenderCmd[0] || gSenderStarted.exchange(true)) return;   // once a run: it sends everything new in crash.log
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    // (out of the launcher's job if it has one, so the sender outlives the game; without, if the job forbids it)
    BOOL ok = CreateProcessW(nullptr, gSenderCmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_BREAKAWAY_FROM_JOB,
                             nullptr, nullptr, &si, &pi);
    if (!ok) ok = CreateProcessW(nullptr, gSenderCmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    if (ok) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

}  // namespace

void (*&crashlogAfterReport())() {
    static void (*f)() = nullptr;
    return f;
}

bool crashReportPost(const std::string &body0) {
    std::string body = body0;
    scrub(body);
    http::Request rq;
    rq.host = L"update.voxelbit.net";
    rq.method = L"POST";
    rq.path = L"/crash";
    rq.headers = {{L"Content-Type", L"text/plain; charset=utf-8"}, {L"X-VB-Crash", L"1"}};
    rq.body = body;
    rq.connectMs = 8000, rq.sendMs = 15000, rq.recvMs = 15000;
    const http::Response r = http::send(rq);
    return r.status == 200 && r.body.compare(0, 2, "ok") == 0;
}

void crashReportsSend(const std::string &about) {
    std::thread([about] { sendNow(about, false); }).detach();
}

void crashReportsArm(const std::string &about) {
    const std::string sender = exeDir() + "\\voxelbit-crash.exe";
    if (GetFileAttributesA(sender.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::printf("v2: crash report -- no voxelbit-crash.exe beside the game; reports wait for the next launch\n");
        std::fflush(stdout);
        return;
    }
    // the context on one line: newlines as '|', no quotes (crashSenderMain turns '|' back)
    std::string a = about;
    for (char &c : a) c = c == '\n' ? '|' : c == '"' ? '\'' : c;
    const std::string cmd = "\"" + sender + "\" \"" + a + "\"";
    const int n = MultiByteToWideChar(CP_ACP, 0, cmd.c_str(), -1, gSenderCmd, int(std::size(gSenderCmd)));
    if (n <= 0) {
        gSenderCmd[0] = 0;
        return;
    }
    crashlogAfterReport() = &startSender;
}

int crashSenderMain(const std::string &aboutLine) {
    std::string about = aboutLine;
    for (char &c : about) c = c == '|' ? '\n' : c;
    // (the game is still dying when this starts: a moment for the last-chance report to land in crash.log after the
    //  first-chance one that started this)
    Sleep(1500);
    sendNow(about, true);
    return 0;
}

}  // namespace v2
