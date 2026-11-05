#pragma once
// ---------------------------------------------------------------------------
// streamer.h -- THE GAME, LIVE ON THE WEBSITE. Every launch, no OBS.
//
// (user 2026-11-02: "will I have to use obs? can I build obs into my game everytime I open it? I dont want to use
//  obs, just screen capture my game when I open it" ... "the game should go live everytime I open it")
//
// The recorder's eyes and ears with a different mouth. The capture is Recorder's to the letter -- the clean tone-mapped
// frame (vitals and the web window on it, as a take has them) converted to NV12 by its own compute pass, read back
// through a fenced ring that the render thread never waits on, ONE picture a 1/60 s slot with the last one held over a
// hitch (recorder.h's four rules; the slot clock, never the wall clock, decides what a frame is) -- and the sound is
// the mastering voice's tap, on a ring of its own (AudioTap::arm2), so pressing R while live takes nothing from either.
//
// What differs is where it goes. Instead of a Media Foundation sink writer, the frames and the PCM go down two named
// pipes into ffmpeg, started hidden: h264_nvenc (the card's encoder, no B-frames -- WebRTC will not carry them),
// libopus, and out by RTSP over TCP (was WHIP) to MediaMTX on the relay VPS (C:/voxelbit/cloud/live), which hands it to every viewer on
// voxelbit.net/social (the voice channel). ffmpeg is in a job object that dies with the game, so a crash never leaves
// a stream running; if ffmpeg goes (the server down, the network gone) the streamer starts it again, backing off.
//
// THE KEY: VOXELBIT_HOME/stream.txt, its first line the Bearer token setup.sh printed ("obs:<hex>"); a second line, if
// any, the address (default kStreamUrl). No file, no stream -- so the players' copies, which have none, never go
// live. /stream key <token> writes it; /stream off|on for this run.
// ---------------------------------------------------------------------------

#include "platform/audiotap.h"
#include "platform/recorder.h"   // Nv12Convert, nv12Bytes, alignCaptureDims

#include <Falcor.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace vb {

class Streamer {
  public:
    // RTSP over TCP since "the video player is very laggy and blurry" (2026-11-02: UDP from the home line lost hundreds
    // of packets a second); a line 2 of stream.txt / V2_STREAM_URL may still name an https:// WHIP endpoint
    static constexpr const char *kStreamUrl = "rtsp://update.voxelbit.net:30000/live/voxelbit";
    static constexpr int kRing = 4;          // frames between the GPU and the pipe (~12 MB at 1080p)
    // SIZED TO THE HOME LINE (user 2026-11-02: "now the image is going at like 2 fps" -- the VPS received ~27 fps at
    // 3.7 Mbps, slower than real time: the upload carries ~6 Mbps in all, measured with a 24 MB copy to the VPS)
    // ...AND BACK TO 60 FPS (user 2026-11-02: "can you improve the fps still?"): 60 at 4.5 Mbps -- a little over the
    // 3.5 that streamed clean -- on a smaller picture, so each frame keeps the bits it had at 30
    // (4.5 Mbps did NOT fit -- "buffering and lagging alot worse": the VPS got 2 s of video in 5 s of real time. One
    // TCP stream from the home line to the VPS carries ~4 Mbps whatever a speed test says; 3.5 streamed clean)
    // 30 AGAIN, FOR GOOD REASON (user 2026-11-02, window capture "even worse now. basically frozen": a real browser showed
    // ~4 fps with stalls). The game renders 41-58 REAL frames a second; at 30 every frame sent is a new one, evenly --
    // at 60 the engine path repeated frames unevenly (the judder). Same bits on a 1600-wide picture.
    static constexpr int kMaxWidth = 1600;   // the stream's picture, at most (the window's aspect kept; 1920 -> 1600 -> 1440 -> 1280 -> 1600)
    static constexpr int kFps = 30;          // (60 -> 30 -> 60 -> 30: one fresh game frame per stream frame)
    static constexpr int kVideoKbps = 3300;  // ~1.5 GB an hour a viewer; inside the ~4 Mbps one TCP stream gets (8000 -> 3500 -> 4500 -> 3300)
    static constexpr double kMaxHoldSeconds = 1.0;

    enum class State { Off, Starting, Live, Waiting };

    struct Config {
        std::string ffmpeg;   // ffmpeg.exe's path
        std::string url;      // WHIP endpoint
        std::string token;    // Bearer token, "obs:<key>"
        std::string logPath;  // ffmpeg's own words, each start
        // THE WINDOW ITSELF (user 2026-11-02: "you cant capture my frame generation frames?" -> "yes do ffmpeg on your
        // PC"): the game's HWND -- ffmpeg captures it with Windows Graphics Capture (gfxcapture), so the stream has
        // what the screen has, DLSS frame generation's frames included. 0 (or V2_STREAM_CAPTURE=engine): the
        // engine's own frame, Recorder's way, as before
        uint64_t hwnd = 0;
        // what the picture is: "screen" (the default) -- the window as the monitor shows it (platform/screengrab.h) at
        // kScreenFps, frame generation's frames included, the engine's frame whenever the game lacks the focus; "engine"
        // -- the engine's frame alone at kFps; "window" -- gfxcapture (above). Empty: V2_STREAM_CAPTURE, else "engine" (2026-11-03).
        // /stream 60 asks for "screen", /stream 30 for "engine"
        std::string capture;
        // THE HEADLESS FEED (--headless-stream, the native port, 2026-11-04: "implement a headless output path wired to
        // the video encoder" -- a rented GPU on vast.ai has no display, and DLSS frame generation's frames never reach a
        // screen there): EVERY frame push()ed goes out, in order -- no slot clock, nothing dropped, nothing held -- at
        // `fps` (each frame one 1/fps of video), at most `maxW` wide, `kbps`. `url` is any ffmpeg output: rtsp:// (with
        // `token` as user:pass when there is one), rtmp://, srt://, udp://, https:// (WHIP), or a FILE path (.mkv/.mp4/.ts).
        // The sound only when `sound` (a server may have no audio device, and a starved audio input stalls ffmpeg).
        bool feed = false;
        int fps = 0, maxW = 0, kbps = 0;
        bool sound = false;
        // REMOTE PLAY (--remote-input): NVENC's ultra-low-latency tuning, no frame delay, packets flushed as made -- a
        // player is waiting on each frame; a website's viewers were not
        bool lowLatency = false;
    };
    // THE SCREEN AT 60 (user 2026-11-02: "can you work towards getting to 60 fps again" -> "pursue bullet point 3"):
    // what the monitor shows of the game's window, frame generation's frames and all, sampled 60 times a second on the
    // display's own clock. 720p60 on the same bits as 1600-wide at 30 (measured on the PC: 240 frames in 4 s, even).
    // ONLY WHILE THE GAME HAS THE FOCUS: the desktop under the window is the user's own -- each frame, on the picture
    // thread's own clock (a hitch in the game cannot delay it), the screen only if the game is in front and not
    // minimised and has been for kFocusSettleS; else the engine's newest frame. One ffmpeg throughout, so a minimised
    // game stays live (the engine's frame, which renders on)
    static constexpr int kScreenFps = 60;
    static constexpr int kScreenMaxWidth = 1280;
    static constexpr double kFocusSettleS = 0.4;   // (past the alt-tab's own animation)

    ~Streamer() { stop(); }

    // the recorder's conversion pass is borrowed (one compiled shader, not two)
    void init(Falcor::ref<Falcor::Device> device, Nv12Convert *conv) {
        device_ = device;
        conv_ = conv;
    }
    void useAudio(AudioRing *ring, std::function<void(bool)> arm) {
        audio_ = ring;
        armTap_ = std::move(arm);
    }

    // Go live (and stay live: tick() restarts ffmpeg when it drops). srcW/srcH: what the tracer presents.
    bool start(const Config &cfg, int srcW, int srcH, double now);
    // Off, for good (this run). Joins everything; ffmpeg is ended.
    void stop();
    // THE FEED'S END, CLEANLY: every frame still on the GPU or queued goes down the pipe, then ffmpeg gets end-of-file and
    // finishes its output (a file's index, a stream's last packets) -- waited for up to `timeoutS`, then stop()'s kill
    void finish(double timeoutS = 10.0);
    // REMOTE PLAY: the player went (their input connection closed) -- this ffmpeg is sending to nobody, and SRT would take
    // ~5 s to notice; a new listener now, so the next player's picture comes at once (measured: 10.2 s before this)
    void restartNow(double now);

    // THE FEED (Config::feed): this frame, next in the video. `srgbBytes`: the texture holds sRGB-encoded bytes in a
    // linear format (frame generation's interpolated frame -- see render/dlssg_linux.h ensureFeature); the real frame
    // is an sRGB-format texture, sampled linear. WAITS for a free slot rather than drop a frame (nobody is watching
    // this process's own screen). False: not live yet / ffmpeg gone (tick() restarts it).
    bool push(Falcor::RenderContext *ctx, const Falcor::Texture *src, bool srgbBytes);
    int64_t framesOut() const { return framesOut_.load(std::memory_order_relaxed); }
    bool feeding() const { return feed_; }

    // Every frame: capture when due; watch ffmpeg; restart it after a drop. Never waits on the GPU or the pipe.
    void tick(Falcor::RenderContext *ctx, const Falcor::ref<Falcor::Texture> &src, int srcW, int srcH, double now);

    State state() const { return state_; }
    bool wanted() const { return state_ != State::Off; }   // capturing or about to
    bool live() const { return state_ == State::Live && (window() || framesOut_.load(std::memory_order_relaxed) > 0); }
    double liveSeconds(double now) const { return live() ? now - liveSince_ : 0.0; }
    std::string why() const;   // the last reason it is not live ("" when it is)
    int width() const { return outW_; }
    int height() const { return outH_; }

    // the Config from VOXELBIT_HOME/stream.txt + ffmpeg on the PATH (V2_FFMPEG, V2_STREAM_URL override); false: why
    static bool loadConfig(Config &out, std::string &why);
    static std::string homeFile(const char *name);

  private:
    struct Slot {
        Falcor::ref<Falcor::Buffer> buf;
        const uint8_t *mapped = nullptr;
        uint64_t fenceValue = 0;
        int64_t hold = 0;
        bool inFlight = false;
        std::atomic<bool> withPipe{false};
    };
    struct Job {
        int ring = -1;
        int64_t hold = 0;
    };

    bool launch(double now);      // pipes + ffmpeg + the two writer threads
    enum class Mode { Engine, Window, Screen };
    bool window() const { return mode_ == Mode::Window; }   // ffmpeg takes the picture itself (gfxcapture)
    bool screen() const { return mode_ == Mode::Screen; }   // the engine pipe, fed the screen while the game has the focus
    void teardown();              // the reverse; the GPU ring stays
    void harvest();
    void videoLoop();
    void screenLoop();   // the picture thread, the screen's way: its own 60 Hz clock
    void audioLoop();
    void releaseGpu();

    Falcor::ref<Falcor::Device> device_;
    Nv12Convert *conv_ = nullptr;
    AudioRing *audio_ = nullptr;
    std::function<void(bool)> armTap_;

    Config cfg_;
    State state_ = State::Off;
    std::string why_;
    int outW_ = 0, outH_ = 0;
    int srcW_ = 0, srcH_ = 0;
    int winW_ = 0, winH_ = 0;   // the window's client size, window capture
    Mode mode_ = Mode::Engine;
    int fps_ = kFps;
    int kbps_ = kVideoKbps;
    bool feed_ = false;

    // the GPU half (Recorder's)
    Falcor::ref<Falcor::Buffer> nv12_;
    Falcor::ref<Falcor::Fence> fence_;
    Slot ring_[kRing];
    uint64_t head_ = 0, tail_ = 0;
    double t0_ = 0.0;
    int64_t nextSlot_ = 0;
    bool firstFrame_ = true;

    // the child and its pipes
    void *proc_ = nullptr, *job_ = nullptr;
    void *pipeV_ = nullptr, *pipeA_ = nullptr;
    int pid_ = -1, fdV_ = -1, fdA_ = -1;   // (Linux: ffmpeg's pid and our ends of its two pipes -- see streamer.cpp)
    std::thread videoT_, audioT_;
    std::atomic<bool> quit_{false}, videoDone_{false}, audioDone_{false};
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<Job> queue_;
    std::vector<uint8_t> last_;   // the last picture written, for a hold (videoLoop's)
    std::atomic<int64_t> framesOut_{0};
    double liveSince_ = 0.0;
    double retryAt_ = 0.0;
    int tries_ = 0;
    int launches_ = 0;
};

}  // namespace vb
