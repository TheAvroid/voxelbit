// ---------------------------------------------------------------------------
// streamer.cpp -- the BODIES of Streamer's methods. Read platform/streamer.h first; the capture half is Recorder's
// (recorder.h / recorder.cpp), and the comments there are the reasons here too.
// ---------------------------------------------------------------------------
#include "platform/streamer.h"

#include "platform/screengrab.h"


#ifdef _WIN32
#include <windows.h>
#include <timeapi.h>
#else
// LINUX (the native port, 2026-11-04): the same streamer -- one implementation, the operating system's parts behind
// #ifdef: plain pipes on ffmpeg's stdin (picture) and fd 3 (sound) for the named pipes, fork + exec through sh for
// CreateProcess (the command line is already quoted for a shell), PR_SET_PDEATHSIG for the kill-on-close job, and
// waitpid for WaitForSingleObject. Only the ENGINE capture exists here -- the window (Windows Graphics Capture) and
// the screen (DXGI duplication) are Windows' -- so a "window"/"screen" ask streams the engine's frame.
#include <csignal>
#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>

#ifdef _WIN32
#pragma comment(lib, "winmm.lib")
#endif

namespace vb {

namespace {
constexpr double kRetryS[] = {3.0, 6.0, 12.0, 30.0, 60.0};   // after ffmpeg goes: wait this, then this... (then the last)
constexpr double kLiveAfterS = 1.5;                          // frames flowing this long, and it calls itself live

bool fileExists(const std::string &p) {
    const DWORD a = GetFileAttributesA(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    return s.substr(i);
}

// the last thing ffmpeg said (its log's last non-empty line) -- the reason a stream dropped, for /stream
std::string lastLine(const std::string &path) {
    std::ifstream f(path);
    std::string line, last;
    while (std::getline(f, line))
        if (!trim(line).empty()) last = trim(line);
    if (last.size() > 140) last = last.substr(0, 137) + "...";
    return last;
}

// ffmpeg's log names this (e.g. "gfxcapture": the window capture is what failed)
bool logHas(const std::string &path, const char *what) {
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line))
        if (line.find(what) != std::string::npos) return true;
    return false;
}

// every byte, or false (the pipe is gone: ffmpeg ended)
#ifndef _WIN32
bool writeAll(int fd, const void *data, size_t n) {
    const uint8_t *p = static_cast<const uint8_t *>(data);
    while (n > 0) {
        const ssize_t put = ::write(fd, p, n);
        if (put < 0 && errno == EINTR) continue;
        if (put <= 0) return false;
        p += put, n -= size_t(put);
    }
    return true;
}
#else
bool writeAll(HANDLE h, const void *data, size_t n) {
    const uint8_t *p = static_cast<const uint8_t *>(data);
    while (n > 0) {
        DWORD put = 0;
        const DWORD want = DWORD(std::min<size_t>(n, 1u << 20));
        if (!WriteFile(h, p, want, &put, nullptr) || put == 0) return false;
        p += put;
        n -= put;
    }
    return true;
}
#endif
}  // namespace

std::string Streamer::homeFile(const char *name) {
    if (const char *home = std::getenv("VOXELBIT_HOME"))
        if (*home) return std::string(home) + "/" + name;
    return name;
}

bool Streamer::loadConfig(Config &out, std::string &why) {
    if (const char *e = std::getenv("V2_STREAM"))
        if (std::string(e) == "0") return why = "off (V2_STREAM=0)", false;
    std::ifstream f(homeFile("stream.txt"));
    std::string token, url;
    if (f) std::getline(f, token), std::getline(f, url);
    token = trim(token), url = trim(url);
    // (setup.sh prints "Bearer Token  obs:<key>": the whole line pasted is fine too)
    if (token.rfind("Bearer Token", 0) == 0) token = trim(token.substr(12));
    if (token.empty()) return why = "no stream key -- /stream key obs:<key>", false;
    if (token.find(':') == std::string::npos) token = "obs:" + token;
    if (const char *e = std::getenv("V2_STREAM_URL"))
        if (*e) url = e;
    if (url.empty()) url = kStreamUrl;

    std::string ff;
    if (const char *e = std::getenv("V2_FFMPEG"))
        if (*e) ff = e;
#ifndef _WIN32
    if (ff.empty())   // (Linux: the first ffmpeg on PATH)
        if (const char *path = std::getenv("PATH"))
            for (std::string dirs = path; !dirs.empty();) {
                const size_t c = dirs.find(':');
                const std::string d = dirs.substr(0, c), cand = d + "/ffmpeg";
                if (!d.empty() && access(cand.c_str(), X_OK) == 0) {
                    ff = cand;
                    break;
                }
                dirs = c == std::string::npos ? std::string() : dirs.substr(c + 1);
            }
    if (ff.empty()) return why = "ffmpeg not found -- install it (apt install ffmpeg) or set V2_FFMPEG", false;
#else
    if (ff.empty()) {
        char buf[MAX_PATH] = {};
        if (SearchPathA(nullptr, "ffmpeg.exe", nullptr, MAX_PATH, buf, nullptr) > 0) ff = buf;
    }
    if (ff.empty())
        if (const char *la = std::getenv("LOCALAPPDATA")) {   // (winget's links folder, when PATH has not caught up)
            const std::string p = std::string(la) + "\\Microsoft\\WinGet\\Links\\ffmpeg.exe";
            if (fileExists(p)) ff = p;
        }
    if (ff.empty()) return why = "ffmpeg not found -- install it (winget install Gyan.FFmpeg) or set V2_FFMPEG", false;
#endif

    out.ffmpeg = ff;
    out.url = url;
    out.token = token;
    out.logPath = homeFile("stream.log");
    return true;
}

std::string Streamer::why() const { return state_ == State::Live ? std::string() : why_; }

bool Streamer::start(const Config &cfg, int srcW, int srcH, double now) {
    if (state_ != State::Off) return true;
    if (!device_ || !conv_ || !conv_->ready() || srcW <= 0 || srcH <= 0) return why_ = "the capture is not ready", false;
    cfg_ = cfg;
    // THE SCREEN AT 60 BY DEFAULT (user 2026-11-02: "I think the 60 version works. make that the default"): the engine
    // pipe at 60, each frame the screen's while the game has the focus, the engine's otherwise (screenLoop) -- ONE ffmpeg
    // whatever happens to the window ("when minimzing the screen, the stream stops. prevent this": it had been ended and
    // started again at every change of focus). "engine" (/stream 30): the engine's frame alone at 30. "window":
    // gfxcapture (uneven -- the viewers stalled), only on asking.
    std::string want = cfg_.capture;
    if (want.empty()) {
        const char *e = std::getenv("V2_STREAM_CAPTURE");
        // 30 THE DEFAULT AGAIN, FOR NOW (user 2026-11-03: "make 30 fps for streaming the default for now"): the
        // engine's frame at kFps; /stream 60 (or V2_STREAM_CAPTURE=screen) still asks for the screen
        want = e && *e ? e : "engine";
    }
    srcW_ = srcW, srcH_ = srcH;
    int w = srcW, h = srcH;
    mode_ = Mode::Engine;
    fps_ = kFps;
    kbps_ = kVideoKbps;
    feed_ = cfg_.feed;
    if (feed_) {   // (the headless feed: its own rate, size and bits -- see Config::feed)
        want = "engine";
        fps_ = cfg_.fps > 0 ? cfg_.fps : 60;
        kbps_ = cfg_.kbps > 0 ? cfg_.kbps : 12000;
    }
#ifdef _WIN32
    if (cfg_.hwnd && want == "window") mode_ = Mode::Window;
    if (cfg_.hwnd && want == "screen") mode_ = Mode::Screen, fps_ = kScreenFps;
    if (mode_ == Mode::Window) {   // (the window's client area is what Windows Graphics Capture hands over)
        RECT rc{};
        if (GetClientRect(reinterpret_cast<HWND>(cfg_.hwnd), &rc) && rc.right > 16 && rc.bottom > 16) w = rc.right, h = rc.bottom;
        winW_ = w, winH_ = h;
    }
#else
    if (want == "window" || want == "screen")   // (Linux: the engine's frame -- see the top of this file)
        std::printf("v2: stream capture \"%s\" is Windows-only -- streaming the engine's frame\n", want.c_str());
#endif
    // A PIXEL BUDGET, NOT ONLY A WIDTH (user 2026-11-02, the window snapped near-square, 1892x1990: capped by width alone
    // the stream became 1280x1346 -- twice the pixels on the same bits, so blurrier). Whatever the window's shape (its
    // aspect is kept: "whatever the game is, make that the same aspect ratio for the stream"), at most kMaxWidth wide
    // and at most kMaxWidth x (9/16 kMaxWidth) pixels in all.
    const int maxW = feed_ ? (cfg_.maxW > 0 ? cfg_.maxW : 1920) : screen() ? kScreenMaxWidth : kMaxWidth;   // (twice the frames: half the picture)
    if (w > maxW) h = int(std::lround(double(h) * double(maxW) / double(w))), w = maxW;
    const double budget = double(maxW) * double(maxW) * 9.0 / 16.0;
    if (double(w) * double(h) > budget) {
        const double k = std::sqrt(budget / (double(w) * double(h)));
        w = int(std::lround(w * k)), h = int(std::lround(h * k));
    }
    alignCaptureDims(w, h);
    outW_ = w, outH_ = h;
    if (window()) {   // (no read-back ring: ffmpeg takes the picture itself)
        tries_ = 0;
        if (!launch(now)) state_ = State::Waiting, retryAt_ = now + 1.0;
        return true;
    }

    const size_t bytes = nv12Bytes(outW_, outH_);
    nv12_ = device_->createBuffer(bytes, Falcor::ResourceBindFlags::UnorderedAccess | Falcor::ResourceBindFlags::ShaderResource,
                                  Falcor::MemoryType::DeviceLocal);
    nv12_->setName("v2::streamer::nv12");
    for (int i = 0; i < kRing; ++i) {
        Slot &s = ring_[i];
        s.buf = device_->createBuffer(bytes, Falcor::ResourceBindFlags::None, Falcor::MemoryType::ReadBack);
        s.buf->setName("v2::streamer::readback");
        s.mapped = reinterpret_cast<const uint8_t *>(s.buf->map());   // (mapped once, as the recorder's)
        s.inFlight = false;
        s.withPipe = false;
        if (!s.mapped) {
            releaseGpu();
            return why_ = "could not map the read-back ring", false;
        }
    }
    fence_ = device_->createFence();
    head_ = tail_ = 0;
    tries_ = 0;
    if (!launch(now)) {
        state_ = State::Waiting;
        retryAt_ = now + kRetryS[0];
    }
    return true;
}

bool Streamer::launch(double now) {
    // NOT BEFORE THE WINDOW SHOWS (user 2026-11-02: "its still very laggy" -- the stream started during the load, while
    // the game's window was still hidden behind the loading screen; Windows Graphics Capture refused it and the old
    // fallback then kept the uneven engine frames for the whole session): a hidden or minimised window is waited for
#ifdef _WIN32
    if (window()) {
        const HWND hw = reinterpret_cast<HWND>(cfg_.hwnd);
        if (!IsWindowVisible(hw) || IsIconic(hw)) {
            why_ = "waiting for the game window to show";
            return false;
        }
    }
#endif
    ++launches_;
    const bool sound = (!feed_ || cfg_.sound) && audio_ && audio_->channels() >= 1 && audio_->channels() <= 8;
#ifndef _WIN32
    // LINUX: ffmpeg reads the picture from its stdin and the sound from fd 3 -- the inputs are named so below
    const char *nameV = "pipe:0", *nameA = "pipe:3";
    int pv[2] = {-1, -1}, pa[2] = {-1, -1};
    if (pipe2(pv, O_CLOEXEC) || (sound && pipe2(pa, O_CLOEXEC))) {
        why_ = "could not make the pipes to ffmpeg";
        teardown();
        return false;
    }
    fcntl(pv[1], F_SETPIPE_SZ, 4 << 20);
    if (sound) fcntl(pa[1], F_SETPIPE_SZ, 1 << 20);
#else
    const DWORD pid = GetCurrentProcessId();
    char nameV[96], nameA[96];
    std::snprintf(nameV, sizeof nameV, "\\\\.\\pipe\\vbstream-v-%lu-%d", (unsigned long)pid, launches_);
    std::snprintf(nameA, sizeof nameA, "\\\\.\\pipe\\vbstream-a-%lu-%d", (unsigned long)pid, launches_);
    if (!window()) {
        pipeV_ = CreateNamedPipeA(nameV, PIPE_ACCESS_OUTBOUND, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 4u << 20, 0, 0, nullptr);
        if (pipeV_ == INVALID_HANDLE_VALUE) pipeV_ = nullptr;
    }
    if (sound) {
        pipeA_ = CreateNamedPipeA(nameA, PIPE_ACCESS_OUTBOUND, PIPE_TYPE_BYTE | PIPE_WAIT, 1, 1u << 20, 0, 0, nullptr);
        if (pipeA_ == INVALID_HANDLE_VALUE) pipeA_ = nullptr;
    }
    if ((!window() && !pipeV_) || (sound && !pipeA_)) {
        why_ = "could not make the pipes to ffmpeg";
        teardown();
        return false;
    }
#endif

    // -- WHERE IT GOES. rtsp:// -- THE DEFAULT (user 2026-11-02: "the video player is very laggy and blurry. like the
    //    pixels are lagging"; the VPS logged hundreds of RTP packets lost a SECOND from the home line, each a torn
    //    slice smeared until the next keyframe): RTSP over TCP, the token's user:pass in the URL (MediaMTX checks it by
    //    digest, so the key never crosses in clear) -- TCP resends what the line drops and paces to it. The server
    //    still hands it to viewers by WebRTC. https:// is WHIP (UDP) as at first, with its 8 MB send buffer ("UDP
    //    send blocked, please increase the buffer via -ts_buffer_size": a keyframe's burst at 6 Mbps). --
    std::string out;
    const auto scheme = [this](const char *p) { return cfg_.url.rfind(p, 0) == 0; };
    // THE FEED'S OTHER MOUTHS (--headless-stream): rtmp:// (FLV), srt:// and udp:// (MPEG-TS), an rtsp:// with no key,
    // or a FILE -- its container from the extension; an .mp4 fragmented, so a run ended by a kill is still a playable file
    const bool fileOut = feed_ && cfg_.url.find("://") == std::string::npos;
    if (fileOut) {
        const bool mp4 = cfg_.url.size() > 4 && cfg_.url.compare(cfg_.url.size() - 4, 4, ".mp4") == 0;
        out = std::string("-y ") + (mp4 ? "-movflags +frag_keyframe+empty_moov " : "") + "\"" + cfg_.url + "\"";
    } else if (feed_ && scheme("rtmp")) {
        out = "-f flv \"" + cfg_.url + "\"";
    } else if (feed_ && (scheme("srt") || scheme("udp"))) {
        out = "-f mpegts \"" + cfg_.url + "\"";
    } else if (scheme("rtsp") && cfg_.token.empty()) {
        out = "-f rtsp -rtsp_transport tcp \"" + cfg_.url + "\"";
    } else if (cfg_.url.rfind("rtsp", 0) == 0) {
        const size_t colon = cfg_.token.find(':');
        const std::string user = cfg_.token.substr(0, colon);
        const std::string pass = colon == std::string::npos ? std::string() : cfg_.token.substr(colon + 1);
        const size_t at = cfg_.url.find("://") + 3;
        out = "-f rtsp -rtsp_transport tcp \"" + cfg_.url.substr(0, at) + user + ":" + pass + "@" + cfg_.url.substr(at) + "\"";
    } else {
        out = "-ts_buffer_size 8388608 -f whip -authorization \"" + cfg_.token + "\" \"" + cfg_.url + "\"";
    }

    // -- ffmpeg: raw NV12 at exactly kFps (the slot clock already made it constant), the PCM at the mix's own rate;
    //    NVENC H.264 -- HIGH profile (viewers play HLS since 2026-11-02, which every browser decodes; CABAC + 8x8: ~15 %
//    more picture a bit than the WebRTC-safe baseline it was), no B-frames, a keyframe a second, the
    //    quality preset with spatial AQ (detail where the eye looks: "blurry") -- AAC 48 kHz (was Opus) --
    // THE VIDEO IN: the window by Windows Graphics Capture (no cursor, at most kFps), copied down and scaled on the CPU
    // (ffmpeg 8.1's scale_d3d11 refuses gfxcapture's frames -- measured: a 1903x2049 window kept 60 fps, speed 0.998)
    // -- or the engine's own frames down the pipe
    char vin[512], vf[160] = "";
    if (window()) {
        std::snprintf(vin, sizeof vin, "-f lavfi -thread_queue_size 64 -i \"gfxcapture=hwnd=%llu:capture_cursor=0:max_framerate=%d\" ",
                      (unsigned long long)cfg_.hwnd, kFps);
        std::snprintf(vf, sizeof vf, "-vf hwdownload,format=bgra,scale=%d:%d:flags=bilinear,format=nv12 ", outW_, outH_);
    } else {
        std::snprintf(vin, sizeof vin, "-thread_queue_size 64 -f rawvideo -pix_fmt nv12 -video_size %dx%d -framerate %d -i \"%s\" ",
                      outW_, outH_, fps_, nameV);
    }
    char args[4096];
    const int rate = sound ? audio_->rate() : 48000;
    std::snprintf(args, sizeof args,
                  "\"%s\" -hide_banner -loglevel warning -nostats -nostdin "
                  "%s"
                  "%s%s%s"
                  "-map 0:v %s%s"
                  "-c:v h264_nvenc %s -profile:v high -rc cbr -b:v %dk -maxrate %dk "
                  "-bufsize %dk -g %d -bf 0 %s%s%s",
                  cfg_.ffmpeg.c_str(), vin,
                  sound ? "-thread_queue_size 256 -f s16le -ac 2 -ar " : "", sound ? std::to_string(rate).c_str() : "",
                  sound ? (std::string(" -i \"") + nameA + "\" ").c_str() : "",
                  sound ? "-map 1:a " : "", vf,
                  // (remote play: ultra-low latency, a fifth of a second of VBV, two seconds a keyframe, the muxer flushing
                  //  every packet; a website's stream: quality first)
                  feed_ && cfg_.lowLatency ? "-preset p1 -tune ull -zerolatency 1 -delay 0" : "-preset p5 -tune hq -spatial-aq 1",
                  kbps_, kbps_, feed_ && cfg_.lowLatency ? kbps_ / 5 : kbps_ / 2, feed_ && cfg_.lowLatency ? fps_ * 2 : fps_,   // (half a second's VBV: smaller keyframe bursts)
                  // AAC, NOT OPUS (user 2026-11-02: "the iphone doesnt work" -- the phone fetched the stream every few
                  // seconds and never played: iOS's own HLS player wants AAC sound; Opus was for WebRTC viewers, who are
                  // now only the fallback -- every HLS player, iPhone included, plays H.264 + AAC)
                  sound ? "-c:a aac -b:a 128k -ar 48000 -ac 2 " : "",
                  feed_ && cfg_.lowLatency ? "-flush_packets 1 -muxdelay 0 -muxpreload 0 " : "", out.c_str());

    // its words to stream.log (truncated each start); nothing else of ours inherited (the handle list)
#ifndef _WIN32
    // ffmpeg through sh (the line above is quoted for a shell), its words to the log, dying with the game
    const pid_t child = fork();
    if (child == 0) {
        prctl(PR_SET_PDEATHSIG, SIGKILL);   // (the job object's kill-on-close)
        dup2(pv[0], 0);
        if (sound) dup2(pa[0], 3);
        const int logFd = ::open(cfg_.logPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (logFd >= 0) dup2(logFd, 1), dup2(logFd, 2);
        const std::string line = std::string("exec ") + args;
        execl("/bin/sh", "sh", "-c", line.c_str(), static_cast<char *>(nullptr));
        _exit(127);
    }
    ::close(pv[0]);
    if (sound) ::close(pa[0]);
    if (child < 0) {
        ::close(pv[1]);
        if (sound) ::close(pa[1]);
        why_ = "could not start ffmpeg (" + cfg_.ffmpeg + ")";
        teardown();
        return false;
    }
    std::signal(SIGPIPE, SIG_IGN);   // (a writer whose ffmpeg died gets EPIPE)
    pid_ = child, fdV_ = pv[1], fdA_ = sound ? pa[1] : -1;
    const unsigned long childPid = (unsigned long)child;
#else
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE logH = CreateFileA(cfg_.logPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE nulH = CreateFileA("NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    if (logH == INVALID_HANDLE_VALUE) logH = nullptr;
    if (nulH == INVALID_HANDLE_VALUE) nulH = nullptr;
    HANDLE inherit[2];
    int nInherit = 0;
    if (logH) inherit[nInherit++] = logH;
    if (nulH) inherit[nInherit++] = nulH;

    SIZE_T attrBytes = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrBytes);
    std::vector<uint8_t> attrMem(attrBytes);
    auto *attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrMem.data());
    bool attrsOk = InitializeProcThreadAttributeList(attrs, 1, 0, &attrBytes) &&
                   (nInherit == 0 || UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit,
                                                               sizeof(HANDLE) * size_t(nInherit), nullptr, nullptr));
    STARTUPINFOEXA si{};
    si.StartupInfo.cb = sizeof si;
    if (logH && nulH) {
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = nulH;
        si.StartupInfo.hStdOutput = logH;
        si.StartupInfo.hStdError = logH;
    }
    if (attrsOk) si.lpAttributeList = attrs;
    PROCESS_INFORMATION pi{};
    std::string cmd = args;
    const BOOL made = CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, attrsOk && nInherit > 0 ? TRUE : FALSE,
                                     CREATE_NO_WINDOW | CREATE_SUSPENDED | (attrsOk ? EXTENDED_STARTUPINFO_PRESENT : 0),
                                     nullptr, nullptr, &si.StartupInfo, &pi);
    if (attrsOk) DeleteProcThreadAttributeList(attrs);
    if (logH) CloseHandle(logH);
    if (nulH) CloseHandle(nulH);
    if (!made) {
        why_ = "could not start ffmpeg (" + cfg_.ffmpeg + ")";
        teardown();
        return false;
    }
    // DIES WITH THE GAME: in a job that kills what is in it when its last handle (ours) closes -- a crash included
    job_ = CreateJobObjectA(nullptr, nullptr);
    if (job_) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &li, sizeof li);
        AssignProcessToJobObject(job_, pi.hProcess);
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    proc_ = pi.hProcess;
    const unsigned long childPid = (unsigned long)pi.dwProcessId;
#endif

    // the clocks start together: picture slot 0 and the first sample are this moment
    if (sound) {
        audio_->reset(audio_->channels(), audio_->rate());
        if (armTap_) armTap_(true);
    }
    t0_ = now;
    nextSlot_ = 0;
    firstFrame_ = true;
    {
        std::lock_guard<std::mutex> lk(m_);
        queue_.clear();
    }
    framesOut_ = 0;
    quit_ = false;
    videoDone_ = window();
    audioDone_ = !sound;
    if (screen()) videoT_ = std::thread([this] { screenLoop(); });
    else if (!window()) videoT_ = std::thread([this] { videoLoop(); });
    if (sound) audioT_ = std::thread([this] { audioLoop(); });
    state_ = State::Starting;
    liveSince_ = now;
    why_ = "connecting to " + cfg_.url;
    std::printf("v2: streaming %dx%d@%d (%s) to %s (ffmpeg pid %lu)\n", outW_, outH_, fps_,
                feed_ ? "the headless feed, every frame" : screen() ? "the screen" : window() ? "the window" : "the engine",
                cfg_.url.c_str(), childPid);
    std::fflush(stdout);
    return true;
}

void Streamer::teardown() {
    quit_ = true;
    cv_.notify_all();
#ifndef _WIN32
    if (pid_ > 0) {   // (killed first: a writer blocked on its pipe then fails with EPIPE and ends)
        ::kill(pid_, SIGKILL);
        waitpid(pid_, nullptr, 0);
        pid_ = -1;
    }
    if (videoT_.joinable()) videoT_.join();
    if (audioT_.joinable()) audioT_.join();
    if (fdV_ >= 0) ::close(fdV_), fdV_ = -1;
    if (fdA_ >= 0) ::close(fdA_), fdA_ = -1;
#else
    if (proc_) {
        TerminateProcess(proc_, 0);
        WaitForSingleObject(proc_, 2000);
        CloseHandle(proc_);
        proc_ = nullptr;
    }
    // a writer blocked in ConnectNamedPipe / WriteFile is cancelled out of it
    const auto end = [](std::thread &t, std::atomic<bool> &done) {
        if (!t.joinable()) return;
        for (int i = 0; i < 300 && !done.load(); ++i) {
            CancelSynchronousIo(reinterpret_cast<HANDLE>(t.native_handle()));
            Sleep(5);
        }
        t.join();
    };
    end(videoT_, videoDone_);
    end(audioT_, audioDone_);
    if (pipeV_) CloseHandle(pipeV_), pipeV_ = nullptr;
    if (pipeA_) CloseHandle(pipeA_), pipeA_ = nullptr;
    if (job_) CloseHandle(job_), job_ = nullptr;
#endif
    if (armTap_) armTap_(false);
    // every read-back still in flight finishes before its slot is free again
    if (fence_)
        for (Slot &s : ring_) {
            if (s.inFlight) fence_->wait(s.fenceValue);
            s.inFlight = false;
            s.withPipe.store(false, std::memory_order_release);
        }
    head_ = tail_ = 0;
    {
        std::lock_guard<std::mutex> lk(m_);
        queue_.clear();
    }
}

void Streamer::releaseGpu() {
    for (Slot &s : ring_) {
        if (s.buf && s.mapped) s.buf->unmap();
        s.mapped = nullptr;
        s.buf = nullptr;
        s.inFlight = false;
        s.withPipe.store(false, std::memory_order_relaxed);
    }
    nv12_ = nullptr;
    fence_ = nullptr;
}

void Streamer::stop() {
    if (state_ == State::Off) return;
    teardown();
    releaseGpu();
    state_ = State::Off;
    why_ = "off";
    std::printf("v2: streaming stopped\n");
    std::fflush(stdout);
}

void Streamer::finish(double timeoutS) {
#ifndef _WIN32
    if (state_ == State::Off) return;
    if (feed_ && fdV_ >= 0 && pid_ > 0) {
        // the ring empties: the GPU's copies land, the writer takes each down the pipe
        for (int i = 0; i < 20000; ++i) {
            harvest();
            bool idle = tail_ == head_;
            {
                std::lock_guard<std::mutex> lk(m_);
                idle = idle && queue_.empty();
            }
            for (Slot &sl : ring_) idle = idle && !sl.withPipe.load(std::memory_order_acquire);
            if (idle || videoDone_.load()) break;
            Slot &t = ring_[tail_ % kRing];
            if (tail_ < head_ && t.inFlight) fence_->wait(t.fenceValue);
            else std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        // end-of-file: the writer stops, its pipe closes, and ffmpeg ends the output its own way
        quit_ = true;
        cv_.notify_all();
        if (videoT_.joinable()) videoT_.join();
        if (audioT_.joinable()) audioT_.join();
        if (fdV_ >= 0) ::close(fdV_), fdV_ = -1;
        if (fdA_ >= 0) ::close(fdA_), fdA_ = -1;
        int st = 0;
        for (int i = 0; i < int(timeoutS * 100.0) && pid_ > 0; ++i) {
            if (waitpid(pid_, &st, WNOHANG) == pid_) {
                std::printf("v2: the feed's ffmpeg finished (exit %d) after %lld frames\n", WIFEXITED(st) ? WEXITSTATUS(st) : -1,
                            (long long)framesOut_.load());
                std::fflush(stdout);
                pid_ = -1;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
#endif
    stop();
}

void Streamer::restartNow(double now) {
    if (state_ == State::Off || !feed_) return;
    teardown();
    state_ = State::Waiting;
    why_ = "listening for the next player";
    retryAt_ = now;
}

void Streamer::harvest() {
    if (!fence_) return;
    const uint64_t reached = fence_->getCurrentValue();
    while (tail_ < head_) {
        Slot &s = ring_[tail_ % kRing];
        if (!s.inFlight || s.fenceValue > reached) break;
        s.inFlight = false;
        s.withPipe.store(true, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(m_);
            queue_.push_back(Job{int(tail_ % kRing), s.hold});
        }
        cv_.notify_one();
        ++tail_;
    }
}

void Streamer::tick(Falcor::RenderContext *ctx, const Falcor::ref<Falcor::Texture> &src, int srcW, int srcH, double now) {
    if (state_ == State::Off) return;
    // the window changed size: the stream's picture follows (a new ffmpeg at the new size)
    if (!feed_ && srcW > 0 && srcH > 0 && (srcW != srcW_ || srcH != srcH_)) {   // (the feed's size is its own: push())
        const Config c = cfg_;
        stop();
        start(c, srcW, srcH, now);
        return;
    }
    // -- WATCH ffmpeg: gone means the server or the network went; try again, backing off --
#ifndef _WIN32
    int exitSt = 0;
    const bool exited = pid_ > 0 && waitpid(pid_, &exitSt, WNOHANG) == pid_;
    if (exited) pid_ = -1;   // (reaped: teardown must not wait for it again)
#else
    const bool exited = proc_ && WaitForSingleObject(proc_, 0) == WAIT_OBJECT_0;
#endif
    if (exited) {
        const std::string said = lastLine(cfg_.logPath);
        // THE WINDOW COULD NOT BE CAPTURED (Windows Graphics Capture refuses a hidden or minimised window, and an
        // older Windows has none): ffmpeg dies opening it, before it is ever live -- the stream goes on from the
        // engine's own frame instead of not at all
#ifdef _WIN32
        if (window() && logHas(cfg_.logPath, "Error opening input file gfxcapture")) {   // (it never opened the window)
            const HWND hw = reinterpret_cast<HWND>(cfg_.hwnd);
            if (!IsWindowVisible(hw) || IsIconic(hw)) {   // (hidden or minimised: the window again, once it shows)
                teardown();
                why_ = "waiting for the game window to show";
                state_ = State::Waiting;
                retryAt_ = now + 2.0;
                return;
            }
            const std::string logged = lastLine(cfg_.logPath);
            Config c = cfg_;
            c.hwnd = 0;
            stop();
            std::printf("v2: the window could not be captured (%s) -- streaming the engine's frame instead\n", logged.c_str());
            std::fflush(stdout);
            start(c, srcW, srcH, now);
            return;
        }
#endif
        teardown();
        why_ = "the stream dropped" + (said.empty() ? std::string() : ": " + said);
        state_ = State::Waiting;
        // REMOTE PLAY'S LISTENER ends when its player goes -- not a fault: listening again at once, every time
        if (feed_ && cfg_.lowLatency) {
            retryAt_ = now + 0.5;
        } else {
            retryAt_ = now + kRetryS[std::min(tries_, int(sizeof kRetryS / sizeof kRetryS[0]) - 1)];
            ++tries_;
        }
        std::printf("v2: %s -- trying again in %.0f s\n", why_.c_str(), retryAt_ - now);
        std::fflush(stdout);
        return;
    }
    if (state_ == State::Waiting) {
        if (now >= retryAt_ && !launch(now)) {
            state_ = State::Waiting;
            retryAt_ = why_.rfind("waiting for the game window", 0) == 0
                           ? now + 1.0   // (the window: look again in a second)
                           : now + kRetryS[std::min(tries_++, int(sizeof kRetryS / sizeof kRetryS[0]) - 1)];
        }
        return;
    }
#ifdef _WIN32
    if (window()) {
        // (the window: live once ffmpeg has run a moment; a new client size -> a new ffmpeg at it)
        RECT rc{};
        if (GetClientRect(reinterpret_cast<HWND>(cfg_.hwnd), &rc) && rc.right > 16 && rc.bottom > 16 &&
            (rc.right != winW_ || rc.bottom != winH_) && state_ != State::Waiting) {
            const Config c = cfg_;
            stop();
            start(c, srcW, srcH, now);
            return;
        }
        if (state_ == State::Starting && now - liveSince_ > 4.0) {   // (ffmpeg takes ~2 s to give up on a window it cannot capture)
            state_ = State::Live;
            liveSince_ = now;
            tries_ = 0;
            why_.clear();
            std::printf("v2: LIVE (the window)\n");
            std::fflush(stdout);
        }
        return;
    }
#endif
    if (state_ == State::Starting && framesOut_.load(std::memory_order_relaxed) > int64_t(kLiveAfterS * fps_)) {
        state_ = State::Live;
        liveSince_ = now;
        tries_ = 0;
        why_.clear();
        std::printf("v2: LIVE\n");
        std::fflush(stdout);
    }
    if (feed_) {   // (the feed's frames come through push(), every one -- not on this slot clock; finished ones go out)
        harvest();
        return;
    }
    if (!src || srcW <= 0 || srcH <= 0) return;

    // -- THE CAPTURE: Recorder::tick's, rule for rule --
    harvest();
    int64_t slot = int64_t((now - t0_) * double(fps_));
    if (slot < nextSlot_) return;
    int64_t hold = slot - nextSlot_;
    const int64_t maxHold = int64_t(kMaxHoldSeconds * fps_);
    if (hold > maxHold) {
        const int64_t cut = hold - maxHold;
        t0_ += double(cut) / double(fps_);
        slot -= cut;
        hold = maxHold;
    }
    Slot &s = ring_[head_ % kRing];
    if (s.inFlight || s.withPipe.load(std::memory_order_acquire)) return;   // (behind: the next capture holds over it)
    ++head_;
    conv_->run(ctx, src, srcW, srcH, nv12_, outW_, outH_, /*srcIsSrgb*/ false);
    ctx->copyResource(s.buf.get(), nv12_.get());
    ctx->submit(false);
    s.fenceValue = ctx->signal(fence_.get());
    s.hold = firstFrame_ ? 0 : hold;
    s.inFlight = true;
    firstFrame_ = false;
    nextSlot_ = slot + 1;
}

// THE FEED: this frame into the ring, after the one before it -- WAITING for its slot (the GPU's copy, then the writer's
// copy out of it) instead of skipping it, so a slow encoder or network slows the game down rather than the video
// losing frames; the frame count is the video's clock (fps_ a second), so a hitch is a slower-moving moment, never a jump
bool Streamer::push(Falcor::RenderContext *ctx, const Falcor::Texture *src, bool srgbBytes) {
    if (!feed_ || !src || !nv12_ || !fence_ || (state_ != State::Starting && state_ != State::Live)) return false;
    harvest();
    Slot &s = ring_[head_ % kRing];
    for (int spins = 0; s.inFlight || s.withPipe.load(std::memory_order_acquire); ++spins) {
        if (s.inFlight) {
            fence_->wait(s.fenceValue);
        } else {
            if (videoDone_.load() || spins > 20000) return false;   // (the writer is gone, or 4 s stuck on one slot)
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
        harvest();
    }
    ++head_;
    conv_->run(ctx, Falcor::ref<Falcor::Texture>(const_cast<Falcor::Texture *>(src)), int(src->getWidth()),
               int(src->getHeight()), nv12_, outW_, outH_, srgbBytes);
    ctx->copyResource(s.buf.get(), nv12_.get());
    ctx->submit(false);
    s.fenceValue = ctx->signal(fence_.get());
    s.hold = 0;
    s.inFlight = true;
    return true;
}

// THE PICTURE THREAD: each harvested frame down the pipe -- after the held copies of the one before it, so the stream
// stays exactly kFps (a hitch reads as a held frame, never as lost time)
void Streamer::videoLoop() {
#ifdef _WIN32
    if (!ConnectNamedPipe(pipeV_, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED) {
        videoDone_ = true;
        return;
    }
    void *const out = pipeV_;
#else
    const int out = fdV_;
#endif
    const size_t bytes = nv12Bytes(outW_, outH_);
    last_.assign(bytes, 0);
    bool ok = true;
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lk(m_);
            cv_.wait(lk, [this] { return !queue_.empty() || quit_.load(); });
            if (quit_) break;
            job = queue_.front();
            queue_.pop_front();
        }
        for (int64_t i = 0; ok && i < job.hold; ++i) ok = writeAll(out, last_.data(), bytes);
        if (ok) std::memcpy(last_.data(), ring_[job.ring].mapped, bytes);
        ring_[job.ring].withPipe.store(false, std::memory_order_release);
        if (ok) ok = writeAll(out, last_.data(), bytes);
        if (!ok) break;   // ffmpeg is gone; tick() sees it and starts again
        framesOut_.fetch_add(1 + job.hold, std::memory_order_relaxed);
    }
    videoDone_ = true;
}

// THE PICTURE THREAD, THE SCREEN'S WAY: a frame every 1/fps_ s on this thread's own clock, whatever the game is doing --
// the screen's picture of the window while the game is in front (and has been for kFocusSettleS), else the engine's
// newest frame (harvested as ever; held while none comes). Minimised, alt-tabbed or hitching, the stream runs on.
void Streamer::screenLoop() {
#ifndef _WIN32
    videoDone_ = true;   // (Linux: no screen mode -- start() never picks it)
#else
    using Clock = std::chrono::steady_clock;
    const Clock::time_point t0 = Clock::now();   // (launch's moment: the sound's clock started with it)
    const auto secs = [t0] { return std::chrono::duration<double>(Clock::now() - t0).count(); };
    if (!ConnectNamedPipe(pipeV_, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED) {
        videoDone_ = true;
        return;
    }
    // a 1 ms timer while it runs (Windows' own 15.6 ms tick is coarser than a 60th of a second: the frames came unevenly)
    timeBeginPeriod(1);
    const size_t bytes = nv12Bytes(outW_, outH_);
    std::vector<uint8_t> engine(bytes, 0), shot(bytes, 0);
    for (size_t i = size_t(outW_) * size_t(outH_); i < bytes; ++i) engine[i] = 128;   // (black is 16/128/128, not 0s)
    std::fill(engine.begin(), engine.begin() + ptrdiff_t(size_t(outW_) * size_t(outH_)), uint8_t(16));
    const HWND hw = reinterpret_cast<HWND>(cfg_.hwnd);
    ScreenGrab grab;
    double focusSince = -1.0;   // (< 0: not in front)
    bool shotOk = false;        // `shot` is the window, taken in front
    int64_t n = 0;
    std::vector<Job> jobs;
    for (;;) {
        // until the next frame is due: the engine's frames as they come (the newest wins)
        const double due = double(n) / double(fps_);
        for (;;) {
            {
                std::unique_lock<std::mutex> lk(m_);
                const auto until = t0 + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(due));
                cv_.wait_until(lk, until, [this] { return !queue_.empty() || quit_.load(); });
                jobs.assign(queue_.begin(), queue_.end());
                queue_.clear();
            }
            for (const Job &j : jobs) {
                std::memcpy(engine.data(), ring_[j.ring].mapped, bytes);
                ring_[j.ring].withPipe.store(false, std::memory_order_release);
            }
            jobs.clear();
            if (quit_ || secs() >= due) break;
        }
        if (quit_) break;
        // THE FOCUS, asked now: in front and not minimised, long enough to be past the switch
        const double t = secs();
        const bool front = GetForegroundWindow() == hw && !IsIconic(hw);
        if (!front) focusSince = -1.0;
        else if (focusSince < 0.0) focusSince = t;
        // BEHIND (more than a frame late): this frame repeats what the last one showed, no grab, until caught up --
        // NEVER A FRAME SKIPPED (user 2026-11-02: "now its pplaying too fast": the stream's time is its count of frames,
        // so frames skipped to catch up made a second of video out of more than a second of game)
        const bool late = t - due > 1.0 / double(fps_);
        if (front && t - focusSince >= kFocusSettleS) {
            if (!late) shotOk = grab.grab(hw, outW_, outH_, shot.data(), t) && GetForegroundWindow() == hw;   // (still in front once taken)
        } else {
            shotOk = false;
        }
        const uint8_t *pic = shotOk ? shot.data() : engine.data();
        if (!writeAll(pipeV_, pic, bytes)) break;   // ffmpeg is gone; tick() sees it and starts again
        framesOut_.fetch_add(1, std::memory_order_relaxed);
        ++n;
    }
    timeEndPeriod(1);
    videoDone_ = true;
}

// THE SOUND THREAD: the tap's floats as 16-bit stereo (a surround mix folded, Recorder::drainAudio's fold
#endif
}

void Streamer::audioLoop() {
#ifdef _WIN32
    if (!ConnectNamedPipe(pipeA_, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED) {
        audioDone_ = true;
        return;
    }
    void *const out = pipeA_;
#else
    const int out = fdA_;
#endif
    const int ch = audio_->channels();
    constexpr int kChunk = 1024;
    std::vector<float> f(size_t(kChunk) * size_t(ch));
    std::vector<int16_t> pcm(size_t(kChunk) * 2u);
    const auto to16 = [](float v) { return int16_t((v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v)) * 32767.0f); };
    while (!quit_) {
        const int got = audio_->read(f.data(), kChunk);
        if (got <= 0) {
            Sleep(4);
            continue;
        }
        constexpr float k = 0.7071f;
        for (int i = 0; i < got; ++i) {
            const float *sm = &f[size_t(i) * size_t(ch)];
            float l = sm[0], r = ch > 1 ? sm[1] : sm[0];
            if (ch > 2) l += k * sm[2], r += k * sm[2];
            if (ch > 5) l += k * sm[4], r += k * sm[5];
            if (ch > 7) l += k * sm[6], r += k * sm[7];
            pcm[size_t(i) * 2] = to16(l);
            pcm[size_t(i) * 2 + 1] = to16(r);
        }
        if (!writeAll(out, pcm.data(), size_t(got) * 4u)) break;
    }
    audioDone_ = true;
}

}  // namespace vb
