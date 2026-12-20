// -----------------------------------------------------------------------------
// THE VOXELBIT LOADING SCREEN -- in place of Falcor's "Initializing Falcor".
//
// (user 2026-09-28: "make the loading screen using the loading.png ... the
//  voxelbit title ... needs to be seperate from the image so we can showcase
//  the difference biomes underneath the voxelbit title. also make the voxelbit
//  title directly in the middle of the screen. add the golden loading bar.")
//
// THREE LAYERS, NEVER BAKED TOGETHER:
//
//   * the BACKGROUNDS are engine/assets/loading/bg_*.jpg|png, in name order --
//     one shot per biome. With more than one they cross-fade, kHoldS each, so
//     a new biome is a new file in that folder and nothing else;
//   * the TITLE is engine/assets/loading/title.png, the website's wordmark
//     rendered once on a transparent background (the site's own CSS, through
//     headless Chrome), drawn dead centre at kTitleW of the screen's width;
//   * the BAR is drawn here: a gold pill under the title.
//
// ...AND A VIDEO INSTEAD OF THE STILLS (user 2026-10-14: "just use the video on the desktop as the loading screen ...
// give it a subtle cinematic camera shake like in davinci resolve ... add a 3d loading voxel bar ontop of the image"):
// engine/assets/loading/bg_video.mp4, when it is there, plays in a loop under the title -- the loop's seam, the
// camera shake (slow sines, a 4% zoom, all whole cycles of the loop) and the dark well behind the title are baked
// into the file (ffmpeg, from the user's v2_edit_002.mp4). The bar is the game's own 3D voxel bar now (drawVoxelBar):
// ten voxels, gold up to a white knob, dark glass past it, "loading..." over it in the game's face.
//
// ITS OWN THREAD, ITS OWN WINDOW, FROM THE FIRST LINE OF main(). The load it
// covers is the Falcor device, Streamline, the models and the world -- the
// main thread is busy for all of it, so nothing on it could animate a bar.
// The window is borderless over the primary monitor, TOPMOST (Falcor's own
// black window comes up underneath it) and NOACTIVATE, so the game window is
// the one with the focus when this goes.
//
// THE BAR IS A GUESS, AND AN HONEST ONE: nothing here knows how much of the
// load is left. It runs on the clock against the last load's measured length
// (kept in %TEMP%/voxelbit-cache/loadtime.txt), and on the count of loadMark
// milestones against the last load's count, whichever is further; it holds
// short of full until the first frame is up, then fills and the screen goes.
//
// NEVER UNDER --background OR A TEST: main.cpp only starts it for a real,
// visible launch (see NEVER put the game on screen).
// -----------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <windows.h>
#include <objidl.h>
#include <mmsystem.h>   // PlaySoundW -- the bar's voxel tick
// gdiplus.h uses min and max unqualified, and NOMINMAX (Falcor's) takes the
// macros away.
namespace Gdiplus {
using std::max;
using std::min;
}   // namespace Gdiplus
#include <gdiplus.h>

#include <array>
#include <atomic>
#include <cctype>
#include <memory>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <condition_variable>
#include <functional>
#include <iterator>
#include <mutex>
#include <vector>

#include "core/loadtrace.h"
#include "platform/mapchoice.h"   // THE MAIN MENU's buttons and the level they let go -- see menu_
#include "platform/mfvideo.h"   // the background VIDEO (bg_video.mp4) -- VideoReader
#include "platform/webpanel.h"  // THE MAIN MENU = the site in Chromium -- see menuWeb_
#include "platform/hush.h"      // SILENT UNTIL THE CLICK -- the bar's tick, in the window's hidden Arcade game
#include "ui/holofont.h"        // the game's own 5 x 6 face, for the bar's words

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "msimg32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "advapi32.lib")   // (the top bar's accent colour -- drawCaption)

namespace v2 {

// THE VIDEO, SMOOTH (user 2026-10-14: "the video is very choppy", "the video should run atleast at 60 fps"): the
// splash.log of a launch had the loop drawing ~28-31 times a second, unevenly -- Sleep(16) sleeps 16..31 ms on the
// default timer, each frame decoded in the drawing loop (a slow one stalled the picture), and the load holds every core
// so normal-priority threads waited. Now: a decoder thread runs ahead into a ring (SplashVideoFeed), the upscale runs
// on a pool of standing workers (SplashRowPool), all of it above normal priority, and the loop draws on a high-resolution
// timer at the video's own rate (60).
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

class SplashRowPool {
  public:
    explicit SplashRowPool(int n) : n_(std::max(1, n)) {
        for (int k = 1; k < n_; ++k) ts_.emplace_back([this, k] { work(k); });
    }
    ~SplashRowPool() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            quit_ = true;
        }
        cv_.notify_all();
        for (auto &t : ts_) t.join();
    }
    // rows [0, H) split n ways; this thread takes the first share
    void run(const std::function<void(int, int)> &job, int H) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            job_ = &job, H_ = H, left_ = n_ - 1, ++gen_;
        }
        cv_.notify_all();
        job(0, H / n_);
        std::unique_lock<std::mutex> lk(mu_);
        done_.wait(lk, [&] { return left_ == 0; });
        job_ = nullptr;
    }

  private:
    void work(int k) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        uint64_t seen = 0;
        for (;;) {
            const std::function<void(int, int)> *job = nullptr;
            int H = 0;
            {
                std::unique_lock<std::mutex> lk(mu_);
                cv_.wait(lk, [&] { return quit_ || gen_ != seen; });
                if (quit_) return;
                seen = gen_, job = job_, H = H_;
            }
            (*job)(H * k / n_, H * (k + 1) / n_);
            std::lock_guard<std::mutex> lk(mu_);
            if (--left_ == 0) done_.notify_one();
        }
    }
    int n_;
    std::vector<std::thread> ts_;
    std::mutex mu_;
    std::condition_variable cv_, done_;
    const std::function<void(int, int)> *job_ = nullptr;
    int H_ = 0, left_ = 0;
    uint64_t gen_ = 0;
    bool quit_ = false;
};

// THE VIDEO'S PICTURE FOR A RUNNING COUNT: straight through, then round and round from `from` (bg_video_loop.txt -- user
// 2026-12-09: "when the apple falls down initialy, just have one bite get taken out of the apple, and thats it. then it
// just rotates endlessly after that": the fall and the bite once, then one whole turn for ever; 0 = the whole file loops)
inline int64_t splashVideoPic(int64_t seq, int64_t n, int64_t from) {
    if (n <= 0) return 0;
    if (from <= 0 || from >= n) return seq % n;
    return seq < n ? seq : from + (seq - from) % (n - from);
}

// THE DECODER, AHEAD OF THE PICTURE: frames by a running count `seq` (the picture is splashVideoPic of it, so the loop's
// wrap is just the next frame), up to kRing - 1 ahead of the one last asked for; one asked for that it has not reached
// makes it skip there.
class SplashVideoFeed {
  public:
    static constexpr int kRing = 8;
    explicit SplashVideoFeed(std::unique_ptr<vb::VideoReader> rd, int64_t loopFrom = 0) : rd_(std::move(rd)), from_(loopFrom) {
        n_ = std::max<int64_t>(1, rd_->frames()), fps_ = rd_->fps(), w_ = rd_->width(), h_ = rd_->height();
        for (int i = 0; i < kRing; ++i) seq_[i] = -1;
        th_ = std::thread([this] { loop(); });
    }
    ~SplashVideoFeed() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            quit_ = true;
        }
        cv_.notify_all();
        th_.join();
    }
    int width() const { return w_; }
    int height() const { return h_; }
    double fps() const { return fps_; }
    // the picture for `seq`, copied into `out` -- or, when that one is not decoded yet, the NEWEST one that is (false
    // only before the first). IT WAS EXACT-OR-NOTHING (user 2026-10-21: "the loading screen was black at the
    // begginning up to 30% loaded"): with the boot on every core the decoder ran under 60 a second, every frame it
    // finished was one the clock had already passed, and the screen stayed black until the load let go of the cores
    // -- a probe with the cores busy twice over drew 0 pictures in 10 s. A late picture beats a black one.
    bool take(int64_t seq, std::vector<uint8_t> &out) {
        std::lock_guard<std::mutex> lk(mu_);
        if (seq > want_) {
            want_ = seq;
            cv_.notify_all();
        }
        int best = -1, ahead = -1;   // the newest decoded at or before `seq`; the oldest after it
        for (int i = 0; i < kRing; ++i) {
            const int64_t s = seq_[i];
            if (s < 0) continue;
            if (s <= seq) {
                if (best < 0 || s > seq_[best]) best = i;
            } else if (ahead < 0 || s < seq_[ahead]) {
                ahead = i;
            }
        }
        if (best < 0 && shown_ < 0) best = ahead;   // (before the first picture, anything decoded)
        if (best < 0 || seq_[best] == shown_) return false;   // (the last one stays up)
        shown_ = seq_[best];
        out = buf_[best];
        return true;
    }
    // `seq` decoded and waiting in the ring (the run loop advances the picture only onto one that is -- see run)
    bool ready(int64_t seq) {
        std::lock_guard<std::mutex> lk(mu_);
        if (seq > want_) {   // (asked for: the decoder works toward it)
            want_ = seq;
            cv_.notify_all();
        }
        for (int i = 0; i < kRing; ++i)
            if (seq_[i] == seq) return true;
        return false;
    }

  private:
    void loop() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        int64_t next = 0;
        std::vector<uint8_t> tmp;
        int fails = 0;
        for (;;) {
            {
                std::unique_lock<std::mutex> lk(mu_);
                cv_.wait(lk, [&] { return quit_ || next - want_ < kRing - 1; });
                if (quit_) return;
                // behind the picture: go to what it wants now -- but NOT BY A SEEK. The file's keyframes are 250
                // frames apart, so a seek re-decodes up to 249 pictures, by which time the clock is further on and the
                // next one seeks again; past kSeekAhead the reader would seek, so it reads on from where it is and
                // take() shows the newest it has
                if (next < want_ && (next == 0 || want_ - next <= kNoSeek)) next = want_;
            }
            if (!rd_->readFrame(splashVideoPic(next, n_, from_), tmp)) {
                if (++fails > 50) return;   // (a broken file: the last picture stays up)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }
            fails = 0;
            {
                std::lock_guard<std::mutex> lk(mu_);
                const int sl = int(next % kRing);
                buf_[sl].swap(tmp);
                seq_[sl] = next;
            }
            ++next;
        }
    }
    std::unique_ptr<vb::VideoReader> rd_;
    int64_t from_ = 0;   // (the loop's first frame -- splashVideoPic)
    int64_t n_ = 1;
    double fps_ = 60.0;
    int w_ = 0, h_ = 0;
    std::thread th_;
    std::mutex mu_;
    std::condition_variable cv_;
    std::vector<uint8_t> buf_[kRing];
    int64_t seq_[kRing];
    int64_t want_ = 0;
    int64_t shown_ = -1;   // the last one take() handed out
    static constexpr int64_t kNoSeek = 60;   // under VideoReader's kSeekAhead (90): a skip this far reads forward
    bool quit_ = false;
};

class Splash {
  public:
    static Splash &get() {
        static Splash s;
        return s;
    }

    // `dir` holds bg_* and title.png. Returns at once; the window is up a few
    // milliseconds later.
    // `windowed` (--loading-window): W x H, centred, and then wherever the
    // game's own window is -- see followGame. Otherwise the whole monitor.
    void start(const std::string &dir, bool windowed = false, int W = 1920, int H = 1080) {
        if (th_.joinable()) return;
        // THE VIDEO PICKS UP WHERE THE PRE-LAUNCH SCREEN LEFT IT (see startPre): its start time, if it is fresh
        if (!pre_) {
            std::ifstream f(preFile());
            long long ms = 0;
            if (f >> ms) {
                const long long now = nowEpochMs();
                if (ms > 0 && now - ms >= 0 && now - ms < 600000) videoOffsetS_ = double(now - ms) / 1000.0;
            }
            f.close();
            std::error_code ec;
            std::filesystem::remove(preFile(), ec);
        }
        dir_ = dir;
        windowed_ = windowed;
        winW_ = W;
        winH_ = H;
        // THE MAIN MENU, when the launcher lists its maps (never the pre-launch screen's: it is not the game) -- the level
        // waits from here, before the game is built, so nothing can read it first
        if (!pre_) {
            menuItems_ = mapchoice::items();
            menu_ = !menuItems_.empty();
            if (menu_) mapchoice::begin();
        }
        t0_ = std::chrono::steady_clock::now();
        up_ = true;
        th_ = std::thread([this] {
            run();
            up_ = false;
        });
    }

    // THE PRE-LAUNCH SCREEN (user 2026-10-14: "as soon as I close the game and try to open up a new instance nothing
    // happens for like 20 seconds"): run.bat rebuilds a stale game before starting it -- ~20 s of nothing on screen. It
    // now starts tools' voxelbit-splash.exe first (platform/splash_host.cpp), which shows this screen at once: the bar at
    // its start, the video running. It goes the moment the game's own screen is up (another process's window of this
    // class), and that one carries the video on from the same frame (preFile: when it began).
    void startPre(const std::string &dir, int W, int H) {
        pre_ = true;
        std::error_code ec;
        std::filesystem::create_directories(preFile().parent_path(), ec);
        std::ofstream f(preFile(), std::ios::trunc);
        if (f) f << nowEpochMs() << "\n";
        f.close();
        start(dir, /*windowed=*/true, W, H);
    }
    // ...and the pre-launch screen's own process waits on it (it ends itself -- see runWindow)
    void wait() {
        if (th_.joinable()) th_.join();
    }

    // THE LAUNCHER'S SCREEN (updater/updater.cpp, user 2026-10-26: "I really don't want the player to interact with the
    // launcher at all ... if they receive an update, then the loading screen just takes a bit longer. have the text
    // display updating... in green text"): the pre-launch screen's bar follows the download instead of its own creep
    // (0..1; below 0 = its own), and a word in green under the share ("" = none -- "only when they receive an update
    // should the text updating... display")
    void setProgress(float f) { extProgress_ = f; }
    void setWord(const std::string &w) {
        std::lock_guard<std::mutex> lk(wordMu_);
        word_ = w;
    }

    // ...still on screen (the pre-launch screen ends itself when the game's is up -- the launcher waits on that)
    bool up() const { return up_; }
    // ...and gone NOW, the bar left as it is (the launcher: an error to show, or a newer launcher taking over)
    void close() { closeNow_ = true; }

    // The first frame is on screen: fill the bar and go. Does not wait.
    void finish() { done_ = true; }
    // ...OR STAY UP, THE BAR FILLING OVER AND OVER (loading.bat, V2_LOADING_LOOP=1): the load is done, the screen never
    // goes -- active() stays true, so the game keeps its window hidden. Closed by its [X]. (static: not in the object's
    // layout, which the running game's blink reload must not change)
    void loopBar() { loopBar_ = true; }
    static inline std::atomic<bool> loopBar_{false};

    // THE MAIN MENU (user 2026-12-18, fps.bat: "add a main menu screen to fps.bat that looks like the home screen on
    // voxelbit.net with the apple spinning ... when the user clicks on the button, then it loads the map" --
    // platform/mapchoice.h): V2_MENU_MAPS's buttons over the apple, as the site's home page lays it out -- the wordmark, the
    // tagline, a row under the apple's foot -- until one is clicked; the load carries on behind it all along, only the level
    // waits (World::kLevelVox). Then the bar, as ever. All of it on the splash's own thread (its window, its messages).
    // (static, as loopBar_: not in the object's layout)
    static inline bool menu_ = false;
    static inline std::vector<mapchoice::Item> menuItems_;
    static inline int menuHot_ = -1, menuDown_ = -1, menuAct_ = -1;
    // THE MENU IS voxelbit.net ITSELF (user 2026-12-18: "can you literally just port the website to the main menu on
    // fps.bat"): the live site in the game's Chromium (platform/webpanel.h), started on the main thread (main.cpp) and handed
    // over here; the page drawn as the picture, the mouse and keys sent to it, and the menu's buttons put into its home row
    // under the apple (menuScript -- the site's own pill, .btn.led, with its LED) -- a click read back off the page's title.
    // No Chromium, or no page in time: the drawn menu (drawMenu) as before. V2_MENU_URL another address; V2_MENU_NOWEB=1
    // the drawn menu only.
    bool wantsMenuWeb() const {
        const char *e = std::getenv("V2_MENU_NOWEB");
        return menu_ && WebPanel::available() && !(e && *e == '1');
    }
    void setMenuWeb(WebPanel *w) {
        menuWeb_ = w;
        menuWebState_ = w ? 1 : -1;
    }
    static inline std::atomic<WebPanel *> menuWeb_{nullptr};
    static inline std::atomic<int> menuWebState_{0};   // 0 not handed over yet, 1 a panel, -1 none
    static inline std::atomic<bool> webShown_{false};  // the page has painted with the buttons in: it is the picture
    static inline bool webGaveUp_ = false;             // (no page in time: the drawn menu)
    static inline int webTop_ = 0;                     // (the site's window under the windowed top bar)
    // Up and not yet told to go -- the game holds its window back while it is.
    bool active() const { return th_.joinable() && !done_; }

    // WHERE THE PLAYER PUT THE LOADING SCREEN (its top bar): moved, maximised or minimised -- the game's window comes up the
    // same way when the load is done (app_frame's first-frame show), instead of on its saved frame
    struct UserPlace {
        bool moved = false, maxed = false, minimized = false;
        RECT frame = {};   // the box (the game's visible frame) when moved
    };
    UserPlace userPlace() const {
        std::lock_guard<std::mutex> lk(placeMu_);
        UserPlace u;
        u.moved = userMoved_, u.maxed = userMaxed_, u.minimized = userMin_, u.frame = userFrame_;
        return u;
    }

    ~Splash() {
        done_ = true;
        if (th_.joinable()) th_.join();
    }

  private:
    static constexpr float kTitleW = 0.345f;     // of the screen's width (0.46, then 25% smaller -- user 2026-09-28)
    static constexpr float kBarW = 0.30f;        // ditto
    static constexpr float kBarH = 0.028f;       // of the screen's height (2x, user 2026-09-28)
    static constexpr float kBarGap = 0.045f;     // under the title, of the height
    static constexpr double kHoldS = 6.0;        // one background, then the next
    static constexpr double kFadeS = 1.2;        // ...crossing over this long
    static constexpr DWORD kUserSwitchMs = 500;  // input this recent: the user switched away

    std::thread th_;
    std::atomic<bool> done_{false};
    std::atomic<bool> up_{false}, closeNow_{false};   // up, close
    std::atomic<float> extProgress_{-1.0f};   // setProgress
    std::mutex wordMu_;
    std::string word_;                        // setWord
    bool pre_ = false;           // the pre-launch screen (startPre)
    double videoOffsetS_ = 0.0;  // ...whose video this one carries on (seconds already played)
    static long long nowEpochMs() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    }
    static std::filesystem::path preFile() {
        std::error_code ec;
        return std::filesystem::temp_directory_path(ec) / "voxelbit-cache" / "presplash.txt";
    }
    // ANOTHER PROCESS'S SCREEN IS UP: the game's own, over the pre-launch one
    static bool otherSplashUp() {
        HWND w = nullptr;
        while ((w = FindWindowExW(nullptr, w, L"voxelbitSplash", nullptr)) != nullptr) {
            DWORD pid = 0;
            GetWindowThreadProcessId(w, &pid);
            if (pid != GetCurrentProcessId() && IsWindowVisible(w)) return true;
        }
        return false;
    }
    std::string dir_;
    bool windowed_ = false;
    // THE TOP BAR (user 2026-11-04: "can you implement the loading screen to also have a top bar section like the game
    // does that contains the minimize, the x, and the maximize buttons in the top right corner"): the game's caption
    // drawn over the box's top -- its icon and title at the left, minimise / maximise / close at the right, working
    // through the load (the game's own window is hidden and its thread pumps nothing until the first frame).
    int capH_ = 0;                // px; 0 = none (full screen)
    bool capMeasured_ = false;    // ...re-measured off the game's window
    float capS_ = 1.0f;           // the monitor's scale (175% = 1.75)
    int capHot_ = -1;             // the button under the pointer: 0 minimise, 1 maximise, 2 close
    int capDown_ = -1;            // ...pressed
    int capAct_ = -1;             // ...clicked: done by the loop
    bool capMoved_ = false;       // dragged by its bar (WM_EXITSIZEMOVE)
    bool capMaxed_ = false;
    RECT capRestore_ = {};
    std::wstring capText_ = L"voxelbit";
    HICON capIcon_ = nullptr;
    mutable std::mutex placeMu_;
    bool userMoved_ = false, userMaxed_ = false, userMin_ = false;
    RECT userFrame_ = {};
    int winW_ = 1920, winH_ = 1080;
    std::chrono::steady_clock::time_point t0_;
    int64_t handoverSeq_ = -1;   // the video frame this screen came up on, taking over from the pre-launch one (runWindow)

    static std::filesystem::path cachePath() {
        std::error_code ec;
        return std::filesystem::temp_directory_path(ec) / "voxelbit-cache" / "loadtime.txt";
    }
    // Seconds and milestones the last WARM load took, and what a cold one (the shaders compiling -- see shadersCold)
    // added on top; a first launch guesses.
    static void lastLoad(double *secs, int *marks, double *coldExtra) {
        *secs = 25.0;
        *marks = 40;
        *coldExtra = 25.0;
        std::ifstream f(cachePath());
        double s = 0.0, c = 0.0;
        int m = 0;
        if (f >> s >> m) {
            if (s > 2.0 && s < 600.0) *secs = s;
            if (m > 4 && m < 1000) *marks = m;
            if (f >> c && c > 1.0 && c < 600.0) *coldExtra = c;
        }
    }
    static void saveLoad(double secs, int marks, double coldExtra) {
        std::error_code ec;
        std::filesystem::create_directories(cachePath().parent_path(), ec);
        std::ofstream f(cachePath(), std::ios::trunc);
        if (f) f << secs << " " << marks << " " << coldExtra << "\n";
    }
    // THE SHADERS WILL COMPILE THIS LAUNCH (user 2026-10-14: "the loading screen is still stalling on 96%" -- a shader
    // edit's launch spent 28 s on its first frame, compiling, with the bar long since at its end): a shader beside the exe
    // newer than the shader cache. The deploy keeps a file's time, so only a changed shader counts.
    static bool shadersCold() {
        wchar_t exe[MAX_PATH] = {};
        if (!GetModuleFileNameW(nullptr, exe, MAX_PATH)) return false;
        const std::filesystem::path dir = std::filesystem::path(exe).parent_path();
        std::error_code ec;
        const auto cache = dir / ".shadercache";
        if (!std::filesystem::exists(cache, ec)) return true;
        // ...ITS NEWEST FILE, NOT THE FOLDER'S OWN DATE (user 2026-10-26: "when the games loading screen is only on 33% it
        // automatically loads me in the game"): a folder's date moves only when a file is added or taken away, so a cache
        // compiled over again in place stayed "older" than the shaders and every launch after a build was paced as a
        // cold one -- 29 s of load plus 98 s of compiling it never did
        auto ct = std::filesystem::last_write_time(cache, ec);
        if (ec) return false;
        for (auto it = std::filesystem::recursive_directory_iterator(cache, ec);
             !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
            std::error_code fe;
            if (it->is_regular_file(fe)) {
                const auto t = it->last_write_time(fe);
                if (!fe && t > ct) ct = t;
            }
        }
        for (auto it = std::filesystem::recursive_directory_iterator(dir / "shaders", ec);
             !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
            std::error_code fe;
            if (it->is_regular_file(fe) && it->last_write_time(fe) > ct) return true;
        }
        return false;
    }

    // One background with the title laid over it, at screen size, as a DIB --
    // so a frame is a BitBlt, not a rescale.
    struct Layer {
        HBITMAP bmp = nullptr;
        HDC dc = nullptr;
        HGDIOBJ old = nullptr;
        void *bits = nullptr;   // the DIB's own pixels (top-down BGRA) -- the video is written straight in
    };
    static Layer makeLayer(HDC screen, int W, int H) {
        Layer l;
        BITMAPINFO bi = {};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = W;
        bi.bmiHeader.biHeight = -H;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void *bits = nullptr;
        l.bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        l.bits = bits;
        l.dc = CreateCompatibleDC(screen);
        if (l.bmp && l.dc) l.old = SelectObject(l.dc, l.bmp);
        return l;
    }
    static void freeLayer(Layer &l) {
        if (l.dc && l.old) SelectObject(l.dc, l.old);
        if (l.dc) DeleteDC(l.dc);
        if (l.bmp) DeleteObject(l.bmp);
        l = Layer{};
    }

    // WHERE THE LETTERS ARE in the wordmark, in its own pixels: the columns
    // whose alpha passes half. title.png carries a drop shadow and a soft
    // edge past the glyphs (they span 15..2119 of 2178), so sizing the IMAGE
    // to the bar left the word visibly longer than it. False if unreadable.
    static bool glyphSpan(Gdiplus::Bitmap &b, int *x0, int *x1) {
        using namespace Gdiplus;
        const UINT w = b.GetWidth(), h = b.GetHeight();
        Rect r(0, 0, INT(w), INT(h));
        BitmapData d{};
        if (b.LockBits(&r, ImageLockModeRead, PixelFormat32bppARGB, &d) != Ok) return false;
        int lo = int(w), hi = -1;
        for (UINT y = 0; y < h; ++y) {
            const uint8_t *row = static_cast<const uint8_t *>(d.Scan0) + size_t(y) * size_t(d.Stride);
            for (UINT x = 0; x < w; ++x)
                if (row[x * 4 + 3] > 128) {
                    lo = std::min(lo, int(x));
                    hi = std::max(hi, int(x));
                }
        }
        b.UnlockBits(&d);
        if (hi < lo) return false;
        *x0 = lo, *x1 = hi;
        return true;
    }

    // A pill: two half circles joined by a straight run.
    static void pill(Gdiplus::GraphicsPath &p, float x, float y, float w, float h) {
        if (w < h) w = h;
        p.AddArc(x, y, h, h, 90.0f, 180.0f);
        p.AddArc(x + w - h, y, h, h, 270.0f, 180.0f);
        p.CloseFigure();
    }

    // -- THE MAIN MENU = voxelbit.net's HOME SCREEN (user 2026-12-18: "remove the voxelbit text at the top. you should
    // literally match the home screen on the main menu on voxelbit.net"), measured off the live page signed in:
    //   no wordmark, no tagline -- the apple alone under the room's scrims;
    //   the NAV at the top: HOME (lit, underlined) / DEVELOPER / SOCIAL -- Jost Medium 13 px caps tracked 0.26 em,
    //     rgb(42,45,44) lit and 55% not, clamp(18px, 2.6vw, 34px) from the top, clamp(22px, 3vw, 44px) apart (shown, not
    //     clicked: the game has no such pages);
    //   the PILLS in the row under the apple (.under: its top 217.2 TAKE px below the middle -- the take is 2048 x 1152,
    //     covering the window, so a take px is max(W / 2048, H / 1152) -- 30 take px apart, centred): .btn.led, 50 px tall,
    //     its words plus 30 px each side, Jost Medium 13 px caps tracked 0.26 em at 63% white on the dark glass gradient,
    //     the LED round it; hovered it goes white with black words and lifts 0.24 of 21.7 px; held, back down.
    // CSS px are the monitor's px x its scale (menuU_), as a browser's are.
    static constexpr float kMenuRowTop = 217.2f, kMenuGap = 30.0f;
    static constexpr float kMenuPillH = 50.0f, kMenuPillPad = 30.0f, kMenuEm = 13.0f, kMenuTrack = 0.26f, kMenuLift = 0.24f * 21.7f;
    static inline float menuU_ = 1.0f;                // (CSS px -> screen px: the window's dpi / 96)
    static inline std::vector<float> menuWordW_;      // (each pill's words, CSS px with their tracking -- measured in buildScene)
    static float menuK(int W, int H) { return std::max(float(W) / 2048.0f, float(H) / 1152.0f); }
    static Gdiplus::RectF menuButton(int W, int H, int i, int n) {
        const float k = menuK(W, H), u = menuU_;
        const auto pw = [&](int j) {
            const float ww = j < int(menuWordW_.size()) ? menuWordW_[size_t(j)] : 120.0f;
            return (ww + 2.0f * kMenuPillPad) * u;
        };
        float row = float(std::max(0, n - 1)) * kMenuGap * k, x = 0.0f;
        for (int j = 0; j < n; ++j) row += pw(j);
        for (int j = 0; j < i; ++j) x += pw(j) + kMenuGap * k;
        return Gdiplus::RectF(0.5f * (float(W) - row) + x, 0.5f * float(H) + kMenuRowTop * k, pw(i), kMenuPillH * u);
    }
    // the button under a client point (-1: none) -- the window's own messages ask it
    static int menuHit(HWND h, int x, int y) {
        if (!menu_) return -1;
        RECT rc;
        GetClientRect(h, &rc);
        const int n = int(menuItems_.size());
        for (int i = 0; i < n; ++i) {
            const Gdiplus::RectF r = menuButton(rc.right - rc.left, rc.bottom - rc.top, i, n);
            if (float(x) >= r.X && float(x) < r.X + r.Width && float(y) >= r.Y && float(y) < r.Y + r.Height) return i;
        }
        return -1;
    }

    // EVERYTHING ONE FRAME IS MADE FROM: a layer per background (covered,
    // scrimmed, titled -- at screen size, so a frame is a BitBlt), the frame
    // being built, and where the bar goes.
    struct Scene {
        int W = 0, H = 0;
        std::vector<Layer> layers;
        Layer frame;
        float bx = 0, by = 0, bw = 0, bh = 0;
        // THE VIDEO (bg_video.mp4): its decoder, the frame on hand, and the title as a layer of its own (premultiplied
        // alpha, its own rectangle) laid over each frame
        std::unique_ptr<vb::VideoReader> video;   // (a preview's: read in the drawing call)
        std::unique_ptr<SplashVideoFeed> feed;     // ...the live screen's: decoded ahead on its own thread
        int64_t videoLoopFrom = 0;                 // (bg_video_loop.txt: the frame the loop goes back to -- splashVideoPic)
        std::unique_ptr<SplashRowPool> pool;       // ...and upscaled on standing workers
        std::vector<uint8_t> vbuf;
        int64_t vIdx = -1;
        // ...AND ITS FIRST FRAME AS A STILL, under the title, until the decoder hands one over (poster.jpg -- see draw)
        Layer poster;
        Layer title;
        int tX = 0, tY = 0, tW = 0, tH = 0;
        // THE PANEL'S FACE for the share under the LED pill: Jost Medium (game/assets/fonts -- three folders up from
        // engine/assets/loading, in the repo and in the installed data/ alike); Segoe UI when it is not there
        std::unique_ptr<Gdiplus::PrivateFontCollection> fonts;
        std::unique_ptr<Gdiplus::FontFamily> face;
        // THE TEN VOXELS IN THE ROOM (bar/ beside bg_video.mp4 -- engine/tools/loadbar_composite.py; user 2026-12-09: "the
        // voxels should be in the actual scene itself, similar to the snow voxels that came down" -> grey fall, then light
        // up): a frame its tiles, laid over the video's picture (barComposite). Without it, the drawn bar as before
        struct BarSeq {
            bool ok = false;
            std::filesystem::path dir;
            int sw = 0, sh = 0, fps = 30, n = 0, away = 0;
            int lit[11] = {};                    // (the frame k lit and at rest, k = 0..10)
            int T = 32, cells = 16;              // (tile size in the take's px; cells a row in a frame's atlas)
            float idxScale = 20.0f, white = 200.0f;   // (the lit index's scale in the ratio half's alpha; the lit ones' albedo)
            int loopA = 0, loopB = 0;            // (the wave's loop: frames [loopA, loopB) round and round after the fall)
            int rx0 = 0, rx1 = 0, ry1 = 0;       // (the row at rest, all lit -- frame lit[10]: its tiles' left, right, bottom, take px)
            std::vector<int> first;              // (frame j's tiles: tile[first[j] .. first[j+1]) -- tx ty, atlas order)
            std::vector<std::array<int16_t, 2>> tile;
            int loaded = -1, aw = 0, ah = 0;      // (the frame decoded: its atlas, BGRA)
            std::vector<uint32_t> px;
            std::vector<int> xs;                 // (scratch: a tile's screen columns' source x and weight, 8.8)
        } bar;
        float barCursor = -1.0f;   // (the frame shown: moves on at the take's own rate toward where the load is)
        float barHold = 0.0f;      // (loopBar: how long the full row has been held)
        float barShown = 0.0f;     // (the load as the bar shows it, 0..1 -- each voxel takes its colour as it passes -- barComposite)
    };
    // bar/bar.txt (loadbar_composite.py): W H / fps / n / lit 0..10 / away / tiles T cells / then n lines: count, tx ty..
    static bool barLoad(const std::filesystem::path &dir, Scene::BarSeq *b) {
        std::ifstream f(dir / "bar.txt");
        if (!f) return false;
        std::string line;
        std::vector<std::string> rows;
        while (std::getline(f, line))
            if (!line.empty() && line[0] != '#') rows.push_back(line);
        if (rows.size() < 5) return false;
        std::istringstream(rows[0]) >> b->sw >> b->sh;
        b->fps = std::atoi(rows[1].c_str());
        b->n = std::atoi(rows[2].c_str());
        std::istringstream ls(rows[3]);
        for (int k = 0; k < 11; ++k) ls >> b->lit[k];
        b->away = std::atoi(rows[4].c_str());
        if (b->sw <= 0 || b->sh <= 0 || b->n <= 0 || b->fps <= 0 || int(rows.size()) < 6 + b->n) return false;
        {
            std::istringstream ts(rows[5]);
            std::string tag;
            ts >> tag >> b->T >> b->cells >> b->idxScale >> b->white >> b->loopA >> b->loopB;
            if (tag != "wtiles" || b->T < 4 || b->T > 256 || b->cells < 1 || b->idxScale <= 0.0f || b->white <= 0.0f ||
                b->loopA < 0 || b->loopB <= b->loopA || b->loopB > b->n)
                return false;   // (an older bar.txt: the drawn bar)
        }
        b->first.assign(size_t(b->n) + 1, 0);
        b->tile.clear();
        for (int j = 0; j < b->n; ++j) {
            std::istringstream rs(rows[size_t(6 + j)]);
            int cnt = 0;
            rs >> cnt;
            for (int c = 0; c < cnt; ++c) {
                int tx = -1, ty = -1;
                rs >> tx >> ty;
                if (!rs || tx < 0 || ty < 0) return false;
                b->tile.push_back({int16_t(tx), int16_t(ty)});
            }
            b->first[size_t(j) + 1] = int(b->tile.size());
        }
        {   // (where the row rests, for the word under it -- drawFrame)
            const int j = std::clamp(b->lit[10], 0, b->n - 1);
            b->rx0 = 1 << 30, b->rx1 = 0, b->ry1 = 0;
            for (int c = b->first[size_t(j)]; c < b->first[size_t(j) + 1]; ++c) {
                b->rx0 = std::min(b->rx0, int(b->tile[size_t(c)][0]) * b->T);
                b->rx1 = std::max(b->rx1, (int(b->tile[size_t(c)][0]) + 1) * b->T);
                b->ry1 = std::max(b->ry1, (int(b->tile[size_t(c)][1]) + 1) * b->T);
            }
            if (b->rx1 <= b->rx0) b->rx0 = b->rx1 = 0;
        }
        b->dir = dir;
        b->ok = true;
        return true;
    }
    // ...its frame j decoded (once: the last one is kept)
    static bool barFrame(Scene::BarSeq &b, int j) {
        if (j == b.loaded) return b.aw > 0;
        b.loaded = j, b.aw = b.ah = 0;
        const int cnt = b.first[size_t(j) + 1] - b.first[size_t(j)];
        if (cnt <= 0) return false;
        const int CW = 2 * (b.T + 2), CH = b.T + 2;
        const int wantW = std::min(cnt, b.cells) * CW, wantH = ((cnt + b.cells - 1) / b.cells) * CH;
        char name[16];
        std::snprintf(name, sizeof(name), "f%03d.png", j);
        Gdiplus::Bitmap bmp((b.dir / name).wstring().c_str());
        if (bmp.GetLastStatus() != Gdiplus::Ok || int(bmp.GetWidth()) != wantW || int(bmp.GetHeight()) != wantH) return false;
        Gdiplus::Rect all(0, 0, int(bmp.GetWidth()), int(bmp.GetHeight()));
        Gdiplus::BitmapData d{};
        if (bmp.LockBits(&all, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &d) != Gdiplus::Ok) return false;
        b.px.resize(size_t(all.Width) * size_t(all.Height));
        for (int y = 0; y < all.Height; ++y)
            std::memcpy(&b.px[size_t(y) * size_t(all.Width)], static_cast<const uint8_t *>(d.Scan0) + size_t(y) * size_t(d.Stride),
                        size_t(all.Width) * 4);
        bmp.UnlockBits(&d);
        b.aw = wantW, b.ah = wantH;
        return true;
    }
    // ...WHERE IN THE TAKE THE SCREEN IS -- NOT THE LOAD'S ANY MORE (user 2026-12-09: "removwe the loading bar from the actual
    // loading time, have the loading boxes, keep doing the aniation over and over again forming a wave. have it go from
    // left to right, then right to left"): the take at its own rate, the fall once, then the wave's two passes
    // [loopA, loopB) round and round for as long as the screen is up. (Was: the frame k lit for k tenths loaded.)
    // (...THE LOAD SHOWN IN THEIR COLOURS AGAIN -- user 2026-12-09: "now have the boxes follow the actuall loading again. dont
    //  have the boxes alternate colors, just have each box its own color. start with the color orange": the wave plays on as
    //  it is, all white, and voxel i takes its own colour as the load passes (i + 1) / 10 -- barComposite, kBoxColour)
    static void barAdvance(Scene &sc, float dt, float shown, bool /*done*/, bool /*loop*/) {
        Scene::BarSeq &b = sc.bar;
        if (!b.ok) return;
        sc.barShown = std::clamp(shown, 0.0f, 1.0f);
        if (sc.barCursor < 0.0f) sc.barCursor = 0.0f;
        sc.barCursor += dt * float(b.fps);
        if (sc.barCursor >= float(b.loopB)) sc.barCursor = float(b.loopA) + std::fmod(sc.barCursor - float(b.loopA), float(b.loopB - b.loopA));
    }
    // ...how many are lit there (each turns at the top of its hop, 0.15 s in)
    static int barLitAt(const Scene::BarSeq &b, float cursor) {
        int n = 0;
        for (int i = 0; i < 10; ++i)
            if (cursor >= float(b.lit[i]) + 0.15f * float(b.fps)) ++n;
        return n;
    }
    // ...LAID OVER THE PICTURE, where the video covers the screen (coverBilinear's own mapping): the voxels' colour over
    // whatever is there by their coverage (they pass in front of the apple), and the room under them darkened or lit as the
    // take's room was by them -- out = A * ratio * (1 - a) + K (K the voxels premultiplied), bilinear from the frame's tiles. ONLY THE TILES WITH
    // SOMETHING IN THEM (user 2026-12-09: "the loading screen is very laggy when the voxels come down" -- one patch round
    // all ten was most of the screen while they fell): each screen pixel belongs to the one tile its centre maps into,
    // and the tile's 1 px apron carries the neighbours for the bilinear, so there are no seams; untouched pixels skipped.
    // THE LIT ONES' COLOURS, HERE (user 2026-12-09: "can you also have the voxels change colors along that rainbow
    // gradient" + "improve how the voxels look next to eachother"): the take has them white (kAppleBarWhite); the ratio
    // half's alpha says which lit voxel a pixel is ((i + 1) x idxScale, between two across a seam) and K is tinted by
    // that voxel's LED rainbow -- the 2D bar's run, (i + 0.5) / 10 x 0.75 - t x 0.25, flowing on while the load waits --
    // over the white's albedo. Sharp seams the video's halved colour could not give
    static void barComposite(Scene &sc, double t) {
        Scene::BarSeq &b = sc.bar;
        if (!b.ok || sc.barCursor < 0.0f || !sc.frame.bits) return;
        const int j = std::clamp(int(sc.barCursor), 0, b.n - 1);
        if (!barFrame(b, j)) return;
        const int W = sc.W, H = sc.H, T = b.T, CW = 2 * (T + 2), RO = T + 2;   // (RO: the ratio half's offset in a cell)
        const float s = std::max(float(W) / float(b.sw), float(H) / float(b.sh));
        const float ox = 0.5f * (float(W) - float(b.sw) * s), oy = 0.5f * (float(H) - float(b.sh) * s);
        GdiFlush();   // (GDI's queue is done with the DIB before it is written by hand)
        uint32_t *dst = static_cast<uint32_t *>(sc.frame.bits);
        const uint32_t *px = b.px.data();
        const size_t aw = size_t(b.aw);
        constexpr uint32_t kRatioOne = 0x00808080u;   // (128 128 128: the room untouched -- the alpha is the lit index)
        float tint[12][3];   // (B G R, index 0 none: 1; 1..10 the lit voxels; 11 = 10 again, for the blend's top)
        for (int c = 0; c < 3; ++c) tint[0][c] = 1.0f;
        // EACH VOXEL ITS OWN COLOUR, AS THE LOAD REACHES IT (user 2026-12-09: "have each box its own color. start with the
        // color orange"): orange on the left, round the wheel to magenta on the right; white (the take's own, x1) until the
        // load passes (i + 1) / 10, its colour eased in over the last quarter of its tenth -- whole as its tick plays.
        // (Was the LED rainbow, flowing with t.)
        (void)t;
        static constexpr float kBoxColour[10][3] = {{255, 140, 40},  {255, 190, 40}, {240, 225, 60}, {160, 220, 60},
                                                    {70, 200, 90},   {40, 200, 170}, {50, 180, 240}, {70, 120, 255},
                                                    {150, 90, 255},  {230, 80, 200}};
        for (int i = 0; i < 10; ++i) {
            const float u = std::clamp((sc.barShown * 10.0f - float(i) - 0.75f) * 4.0f, 0.0f, 1.0f);
            for (int c = 0; c < 3; ++c)   // (B G R)
                tint[i + 1][c] = 1.0f + (kBoxColour[i][2 - c] / b.white - 1.0f) * u;
        }
        for (int c = 0; c < 3; ++c) tint[11][c] = tint[10][c];
        const float invIdx = 1.0f / b.idxScale;
        const int c0 = b.first[size_t(j)], c1 = b.first[size_t(j) + 1];
        for (int c = c0; c < c1; ++c) {
            const int tx = b.tile[size_t(c)][0], ty = b.tile[size_t(c)][1], ci = c - c0;
            const int cellX = (ci % b.cells) * CW, cellY = (ci / b.cells) * (T + 2);
            const int X0 = std::max(0, int(std::ceil(ox + float(tx * T) * s - 0.5f)));
            const int X1 = std::min(W, int(std::ceil(ox + float(tx * T + T) * s - 0.5f)));
            const int Y0 = std::max(0, int(std::ceil(oy + float(ty * T) * s - 0.5f)));
            const int Y1 = std::min(H, int(std::ceil(oy + float(ty * T + T) * s - 0.5f)));
            if (X0 >= X1 || Y0 >= Y1) continue;
            // (each column's cell x and weight, once a tile: lx in [0, T + 1), weight 0..256)
            b.xs.resize(size_t(X1 - X0) * 2);
            for (int X = X0; X < X1; ++X) {
                const float lx = std::clamp((float(X) + 0.5f - ox) / s - 0.5f - float(tx * T) + 1.0f, 0.0f, float(T) + 0.999f);
                const int x0 = int(lx);
                b.xs[size_t(X - X0) * 2] = x0;
                b.xs[size_t(X - X0) * 2 + 1] = int((lx - float(x0)) * 256.0f + 0.5f);
            }
            for (int Y = Y0; Y < Y1; ++Y) {
                const float ly = std::clamp((float(Y) + 0.5f - oy) / s - 0.5f - float(ty * T) + 1.0f, 0.0f, float(T) + 0.999f);
                const int y0 = int(ly);
                const int wy = int((ly - float(y0)) * 256.0f + 0.5f), iy = 256 - wy;
                const uint32_t *r0 = px + size_t(cellY + y0) * aw + size_t(cellX);
                const uint32_t *r1 = r0 + aw;
                uint32_t *row = dst + size_t(Y) * size_t(W);
                for (int X = X0; X < X1; ++X) {
                    const int x0 = b.xs[size_t(X - X0) * 2], wx = b.xs[size_t(X - X0) * 2 + 1], ix = 256 - wx;
                    const uint32_t l00 = r0[x0], l10 = r0[x0 + 1], l01 = r1[x0], l11 = r1[x0 + 1];
                    const uint32_t q00 = r0[x0 + RO], q10 = r0[x0 + 1 + RO], q01 = r1[x0 + RO], q11 = r1[x0 + 1 + RO];
                    if (((l00 | l10 | l01 | l11) >> 24) == 0 && (q00 & 0xFFFFFFu) == kRatioOne && (q10 & 0xFFFFFFu) == kRatioOne &&
                        (q01 & 0xFFFFFFu) == kRatioOne && (q11 & 0xFFFFFFu) == kRatioOne)
                        continue;   // (nothing here: no voxel, no shadow)
                    // (which lit voxel: the NEAREST texel's -- an index never blends with "none")
                    const uint32_t qn = wy < 128 ? (wx < 128 ? q00 : q10) : (wx < 128 ? q01 : q11);
                    const float li = float(qn >> 24) * invIdx;
                    const int i0 = std::clamp(int(li), 0, 10);
                    const float lf = i0 > 0 ? std::clamp(li - float(i0), 0.0f, 1.0f) : 0.0f;
                    const float *t0 = tint[i0], *t1 = tint[i0 > 0 ? i0 + 1 : 0];
                    const int w00 = ix * iy, w10 = wx * iy, w01 = ix * wy, w11 = wx * wy;   // (sum 65536)
                    const auto bil = [&](uint32_t p00, uint32_t p10, uint32_t p01, uint32_t p11, int k) {
                        const int sh = 8 * k;
                        return int((p00 >> sh) & 0xFF) * w00 + int((p10 >> sh) & 0xFF) * w10 + int((p01 >> sh) & 0xFF) * w01 +
                               int((p11 >> sh) & 0xFF) * w11;   // (x 65536)
                    };
                    const float a = float(bil(l00, l10, l01, l11, 3)) * (1.0f / (255.0f * 65536.0f));
                    const uint32_t o = row[X];
                    uint32_t outp = 0xFF000000u;
                    for (int k = 0; k < 3; ++k) {
                        const float A = float((o >> (8 * k)) & 0xFF);
                        const float ratio = float(bil(q00, q10, q01, q11, k)) * (1.0f / (128.0f * 65536.0f));
                        const float K = float(bil(l00, l10, l01, l11, k)) * (1.0f / 65536.0f) * (t0[k] + (t1[k] - t0[k]) * lf);
                        const float v = A * ratio * (1.0f - a) + K;
                        outp |= uint32_t(std::clamp(v + 0.5f, 0.0f, 255.0f)) << (8 * k);
                    }
                    row[X] = outp;
                }
            }
        }
    }

    // A TRACKED LINE OF CAPITALS AS CSS SETS IT (GDI+ has no letter spacing): one glyph at a time, the tracking after EVERY
    // glyph, the last too (CSS's letter-spacing). trackedWidth is that advance; drawTracked lays the line with that box's
    // middle on midX (so the ink sits half a track left of it, as the site's does) and the caps' ink centred on midY.
    static float trackedAdvance(Gdiplus::Graphics &g, const Gdiplus::FontFamily *fam, const std::wstring &text, float em,
                                float track, std::vector<float> *adv) {
        using namespace Gdiplus;
        Font font(fam, em, FontStyleRegular, UnitPixel);
        StringFormat fmt(StringFormat::GenericTypographic());
        adv->assign(text.size(), 0.0f);
        float tw = 0.0f;
        for (size_t i = 0; i < text.size(); ++i) {
            RectF bb;
            g.MeasureString(&text[i], 1, &font, PointF(0.0f, 0.0f), &fmt, &bb);
            (*adv)[i] = text[i] == L' ' ? std::max(bb.Width, em * 0.27f) : bb.Width;
            tw += (*adv)[i] + track;
        }
        return tw;
    }
    static float trackedWidth(Gdiplus::Graphics &g, const Scene &sc, const std::wstring &text, float em, float trackEm) {
        Gdiplus::FontFamily segoe(L"Segoe UI");
        std::vector<float> adv;
        return trackedAdvance(g, sc.face ? sc.face.get() : &segoe, text, em, em * trackEm, &adv);
    }
    static void drawTracked(Gdiplus::Graphics &g, const Scene &sc, const std::wstring &text, float midX, float midY, float em,
                            float trackEm, const Gdiplus::Color &ink) {
        using namespace Gdiplus;
        FontFamily segoe(L"Segoe UI");
        const FontFamily *fam = sc.face ? sc.face.get() : &segoe;
        StringFormat fmt(StringFormat::GenericTypographic());
        const float track = em * trackEm;
        std::vector<float> adv;
        const float tw = trackedAdvance(g, fam, text, em, track, &adv);
        GraphicsPath path;
        float x = midX - 0.5f * tw;
        for (size_t i = 0; i < text.size(); ++i) {
            path.AddString(&text[i], 1, fam, FontStyleRegular, em, PointF(x, 0.0f), &fmt);
            x += adv[i] + track;
        }
        RectF b;
        path.GetBounds(&b);
        if (b.Width <= 0.0f) return;
        Matrix at;
        at.Translate(0.0f, std::floor(midY - (b.Y + 0.5f * b.Height) + 0.5f));
        path.Transform(&at);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
        SolidBrush ib(ink);
        g.FillPath(&ib, &path);
    }
    static std::wstring menuWords(size_t i) {
        std::wstring w;
        if (i < menuItems_.size())
            for (char ch : menuItems_[i].label) w += wchar_t(std::toupper(static_cast<unsigned char>(ch)));
        return w;
    }
    // each pill's words measured once the face is loaded (buildScene) -- menuButton sizes the pills by them
    static void measureMenu(const Scene &sc) {
        HDC dc = GetDC(nullptr);
        {
            Gdiplus::Graphics g(dc);
            menuWordW_.clear();
            for (size_t i = 0; i < menuItems_.size(); ++i) menuWordW_.push_back(trackedWidth(g, sc, menuWords(i), kMenuEm, kMenuTrack));
        }
        ReleaseDC(nullptr, dc);
    }

    // THE SITE'S SCRIMS (.slide::after): black 0.45 -> 0 down the top 45%, clear to 75%, 0 -> 0.40 to the foot
    static void drawMenuScrims(Gdiplus::Graphics &g, const Scene &sc) {
        using namespace Gdiplus;
        const float W = float(sc.W), H = float(sc.H);
        {
            LinearGradientBrush top(PointF(0.0f, -1.0f), PointF(0.0f, 0.45f * H + 1.0f), Color(115, 0, 0, 0), Color(0, 0, 0, 0));
            g.FillRectangle(&top, 0.0f, 0.0f, W, 0.45f * H);
        }
        {
            LinearGradientBrush bot(PointF(0.0f, 0.75f * H - 1.0f), PointF(0.0f, H + 1.0f), Color(0, 0, 0, 0), Color(102, 0, 0, 0));
            g.FillRectangle(&bot, 0.0f, 0.75f * H, W, 0.25f * H + 1.0f);
        }
    }

    // A PILL'S PIXELS, STRAIGHT INTO THE FRAME (as drawLedPill's): the stadium's distance field, per pixel
    template <class F> static void menuPixels(Scene &sc, const Gdiplus::RectF &r, float margin, F &&shade) {
        const float x0 = r.X, x1 = r.X + r.Width, cy = r.Y + 0.5f * r.Height, R = 0.5f * r.Height;
        const int X0 = std::max(0, int(std::floor(x0 - margin))), X1 = std::min(sc.W, int(std::ceil(x1 + margin)));
        const int Y0 = std::max(0, int(std::floor(r.Y - margin))), Y1 = std::min(sc.H, int(std::ceil(r.Y + r.Height + margin)));
        uint32_t *px = static_cast<uint32_t *>(sc.frame.bits);
        for (int Y = Y0; Y < Y1; ++Y) {
            uint32_t *row = px + size_t(Y) * size_t(sc.W);
            const float py = float(Y) + 0.5f;
            for (int X = X0; X < X1; ++X) {
                const float pxf = float(X) + 0.5f;
                const float qx = std::clamp(pxf, x0 + R, x1 - R);
                const float d = std::hypot(pxf - qx, py - cy) - R;   // (outside +, inside -)
                const uint32_t o = row[X];
                float c[3] = {float((o >> 16) & 0xFF) / 255.0f, float((o >> 8) & 0xFF) / 255.0f, float(o & 0xFF) / 255.0f};
                if (!shade(pxf, py, d, c)) continue;
                row[X] = 0xFF000000u | (uint32_t(std::lround(std::clamp(c[0], 0.0f, 1.0f) * 255.0f)) << 16) |
                         (uint32_t(std::lround(std::clamp(c[1], 0.0f, 1.0f) * 255.0f)) << 8) |
                         uint32_t(std::lround(std::clamp(c[2], 0.0f, 1.0f) * 255.0f));
            }
        }
    }
    static void overPx(float *c, float r, float g, float b, float a) {
        a = std::clamp(a, 0.0f, 1.0f);
        c[0] += (r - c[0]) * a, c[1] += (g - c[1]) * a, c[2] += (b - c[2]) * a;
    }

    // THE PILL'S GLASS: .btn.led's box-shadow (0 0 9.1 px 0.43 px, black 30%) outside it, then its fill -- the dark glass
    // gradient down it (rgb(1,1,2) at .36 .42 .55 .68 .77 .80, a stop each 12% to 60%, .80 on), going to white (`white`,
    // the hover's 0.15 s). `a` the row's fade-in.
    static void menuPillGlass(Scene &sc, const Gdiplus::RectF &r, float white, float a) {
        const float u = menuU_, sigma = 0.5f * 9.114f * u, spread = 0.434f * u;
        static constexpr float kStop[7] = {0.36f, 0.42f, 0.55f, 0.68f, 0.77f, 0.80f, 0.80f};
        menuPixels(sc, r, spread + 3.0f * sigma + 1.0f, [&](float, float py, float d, float *c) {
            const float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
            if (cov < 1.0f) {
                const float sh = 0.30f * 0.5f * std::erfc((d - spread) / (sigma * 1.41421356f));
                overPx(c, 0.0f, 0.0f, 0.0f, a * sh * (1.0f - cov));
            }
            if (cov > 0.0f) {
                const float yf = std::clamp((py - r.Y) / r.Height, 0.0f, 1.0f) / 0.12f;
                const int k = std::min(5, int(yf));
                const float dark = kStop[k] + (kStop[k + 1] - kStop[k]) * std::min(1.0f, yf - float(k));
                overPx(c, 1.0f / 255.0f, 1.0f / 255.0f, 2.0f / 255.0f, a * cov * dark * (1.0f - white));
                overPx(c, 1.0f, 1.0f, 1.0f, a * cov * white);
            }
            return true;
        });
    }

    // THE LED ROUND IT -- the site's (ledStart, = bitclient's VoxelbitGlass.led): a band 1.1 / 15 of a 50 px pill wide
    // just inside the rim, both edges feathered over a px, a halo out past it (0.30 -> 0 over 2.5 bands + 2 px) and a
    // little in (0.14 -> 0); a comet round it every 3 s (each pill a third of a turn on from the last), a smoothstepped
    // 40% tail and a short lead-in, its head pushed 55% to white; the colour by place round the rim through blue, violet,
    // pink and amber, lifted 25% to white, flowing a quarter turn a second.
    static void menuPillLed(Scene &sc, const Gdiplus::RectF &r, double t, float phase, float a) {
        const float u = menuU_, W = 50.0f * 1.1f / 15.0f * u, hw = 0.5f * W, fe = 1.0f, halo = W * 2.5f + 2.0f * fe;
        const float x0 = r.X, x1 = r.X + r.Width, cy = r.Y + 0.5f * r.Height, R = 0.5f * r.Height;
        const float sw = std::max(0.0f, r.Width - r.Height), L = 2.0f * sw + 2.0f * 3.14159265f * R;
        const float now = float(t), flow = now * 0.25f;
        float head = now / 3.0f + phase;
        head -= std::floor(head);
        const float lead = std::min(0.05f, 6.0f * (W / 1.1f) / std::max(1.0f, L));
        menuPixels(sc, r, hw + fe + halo + 2.0f, [&](float pxf, float py, float d, float *c) {
            const float e = d + hw;   // (from the band's middle, outward)
            float share = 0.0f;
            if (e >= -hw && e <= hw) share = 1.0f;
            else if (e > hw && e <= hw + fe) share = 1.0f - 0.70f * (e - hw) / fe;
            else if (e > hw + fe && e < hw + fe + halo) share = 0.30f * (1.0f - (e - hw - fe) / halo);
            else if (e < -hw && e >= -hw - fe) share = 0.14f + 0.86f * (1.0f - (-hw - e) / fe);
            else if (e < -hw - fe && e > -hw - fe - 0.4f * halo) share = 0.14f * (1.0f - (-hw - fe - e) / (0.4f * halo));
            if (share <= 0.0f) return false;
            float s;   // (where round the rim: clockwise from the top's left end)
            if (pxf >= x0 + R && pxf <= x1 - R) {
                s = py < cy ? pxf - (x0 + R) : sw + 3.14159265f * R + (x1 - R - pxf);
            } else if (pxf > x1 - R) {
                s = sw + (std::atan2(py - cy, pxf - (x1 - R)) + 1.5707963f) * R;
            } else {
                float an = std::atan2(py - cy, pxf - (x0 + R));
                if (an < 0.0f) an += 6.2831853f;
                s = 2.0f * sw + 3.14159265f * R + (an - 1.5707963f) * R;
            }
            const float f = s / L;
            float behind = head - f;
            behind -= std::floor(behind);
            float lit = 0.0f;
            if (behind > 1.0f - lead) {
                const float q = (behind - (1.0f - lead)) / lead;
                lit = q * q * (3.0f - 2.0f * q);
            } else if (behind < 0.4f) {
                const float q = 1.0f - behind / 0.4f;
                lit = q * q * (3.0f - 2.0f * q);
            }
            if (lit <= 0.0f) return false;
            float p = f + flow;
            p = (p - std::floor(p)) * 4.0f;
            const int k0 = std::min(3, int(p));
            float mm = p - float(k0);
            mm = mm * mm * (3.0f - 2.0f * mm);
            float col[3];   // (ledMix: never grey between peach and blue -- 2026-12-19)
            ledMix(k0, mm, &col[0], &col[1], &col[2]);
            for (int i = 0; i < 3; ++i) col[i] /= 255.0f;
            const float hot = behind < 0.06f ? 0.55f * (1.0f - behind / 0.06f) : behind > 0.97f ? 0.55f * (behind - 0.97f) / 0.03f : 0.0f;
            const float lift = 1.0f - (1.0f - 0.25f) * (1.0f - hot);
            for (int i = 0; i < 3; ++i) col[i] += (1.0f - col[i]) * lift;
            overPx(c, col[0], col[1], col[2], a * lit * share);
            return true;
        });
    }

    // THE HOME SCREEN OVER THE APPLE: the nav at the top, the pills under the apple rising in as the site's (.under's
    // heroin: 16 px up and in over 1.4 s, 1.1 s after the page, cubic-bezier(0.2, 0.7, 0.2, 1))
    static void drawMenu(Scene &sc, double t) {
        using namespace Gdiplus;
        const float u = menuU_, k = menuK(sc.W, sc.H), Wcss = float(sc.W) / u;
        // -- the NAV
        {
            Graphics g(sc.frame.dc);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            const float navA = float(std::clamp(t / 0.6, 0.0, 1.0));
            const wchar_t *kNav[3] = {L"HOME", L"DEVELOPER", L"SOCIAL"};
            const float em = kMenuEm * u, gap = std::clamp(0.03f * Wcss, 22.0f, 44.0f) * u;
            const float top = std::clamp(0.026f * Wcss, 18.0f, 34.0f) * u;
            float adv[3], total = 2.0f * gap;
            for (int i = 0; i < 3; ++i) {
                adv[i] = trackedWidth(g, sc, kNav[i], em, kMenuTrack);
                total += adv[i] - em * kMenuTrack;   // (margin-right: -0.26em -- the last track not counted)
            }
            float x = 0.5f * (float(sc.W) - total);
            for (int i = 0; i < 3; ++i) {
                const float iw = adv[i] - em * kMenuTrack;
                const BYTE ia = BYTE(std::lround(255.0f * navA * (i == 0 ? 1.0f : 0.55f)));
                drawTracked(g, sc, kNav[i], x + 0.5f * adv[i], top + 18.35f * u, em, kMenuTrack, Color(ia, 42, 45, 44));
                if (i == 0) {   // (HOME lit: its 2 px rule under the words)
                    GraphicsPath p;
                    pill(p, x, top + 37.0f * u, iw, 2.0f * u);
                    SolidBrush rb(Color(ia, 42, 45, 44));
                    g.FillPath(&rb, &p);
                }
                x += iw + gap;
            }
        }
        // -- the PILLS
        const int n = int(menuItems_.size());
        if (n <= 0 || !sc.frame.bits) return;
        const float p = float(std::clamp((t - 1.1) / 1.4, 0.0, 1.0));
        const float e = 1.0f - (1.0f - p) * (1.0f - p) * (1.0f - p);   // (near enough the site's curve)
        const float a = e, rise = (1.0f - e) * 16.0f * u;
        // the hover's 0.15 s (white, words black) and lift, eased per pill from the frame before
        static std::vector<float> white, lift;
        static double lastT = t;
        const float step = float(std::clamp((t - lastT) / 0.15, 0.0, 1.0));
        lastT = t;
        white.resize(size_t(n), 0.0f), lift.resize(size_t(n), 0.0f);
        std::vector<RectF> rs(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) {
            const bool hot = i == menuHot_, held = hot && i == menuDown_;
            const auto toward = [&](float &v, float goal) { v += std::clamp(goal - v, -step, step); };
            toward(white[size_t(i)], hot ? 1.0f : 0.0f);
            toward(lift[size_t(i)], hot && !held ? 1.0f : 0.0f);
            RectF r = menuButton(sc.W, sc.H, i, n);
            r.Y += rise - lift[size_t(i)] * kMenuLift * u;
            rs[size_t(i)] = r;
        }
        GdiFlush();   // (the nav's GDI+ is done with the DIB before it is written by hand)
        for (int i = 0; i < n; ++i) menuPillGlass(sc, rs[size_t(i)], white[size_t(i)], a);
        {
            Graphics g(sc.frame.dc);
            g.SetTextRenderingHint(TextRenderingHintAntiAlias);
            for (int i = 0; i < n; ++i) {
                const RectF &r = rs[size_t(i)];
                const float w = white[size_t(i)];
                const BYTE ca = BYTE(std::lround(255.0f * a * (0.63f + 0.37f * w)));
                const BYTE cv = BYTE(std::lround(255.0f * (1.0f - w)));
                drawTracked(g, sc, menuWords(size_t(i)), r.X + 0.5f * r.Width, r.Y + 0.5f * r.Height, kMenuEm * u, kMenuTrack,
                            Color(ca, cv, cv, cv));
            }
            g.Flush(FlushIntentionSync);
        }
        GdiFlush();
        for (int i = 0; i < n; ++i) menuPillLed(sc, rs[size_t(i)], t, 0.33f * float(i), a);
    }

    static bool buildScene(const std::string &dir, int W, int H, Scene *sc) {
        using namespace Gdiplus;
        sc->W = W;
        sc->H = H;
        std::vector<std::filesystem::path> bgFiles;
        std::error_code ec;
        for (const auto &e : std::filesystem::directory_iterator(dir, ec)) {
            const std::string n = e.path().filename().string();
            std::string ext = e.path().extension().string();
            for (char &ch : ext) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            if (n.rfind("bg_", 0) == 0 && (ext == ".jpg" || ext == ".jpeg" || ext == ".png"))
                bgFiles.push_back(e.path());
        }
        std::sort(bgFiles.begin(), bgFiles.end());
        std::unique_ptr<Bitmap> title(Bitmap::FromFile((std::filesystem::path(dir) / "title.png").wstring().c_str()));
        if (title && title->GetLastStatus() != Ok) title.reset();
        // THE SPINNING APPLE (bg_video.mp4 -- user 2026-10-26: "make the spinning apple thats on the website also the
        // loading screen for the game. make it repeat", the website's landing frames played backward: "make it spin the
        // other way"): NO WORDMARK over it ("on the loading screen remove the voxelbit text"), and the bar's voxels half
        // their size, under the apple's foot ("make the loading cubes 50% smaller, and move it below the apple") -- a still
        // keeps the title dead centre and the bar under it
        std::error_code tvec;
        const bool overVideo = std::filesystem::exists(std::filesystem::path(dir) / "bg_video.mp4", tvec);
        if (overVideo) title.reset();
        // THE TEN VOXELS IN THE ROOM (bar/, over the video only): read when there; V2_SPLASH_FLATBAR=1 the drawn bar instead
        sc->bar = Scene::BarSeq{};
        sc->barCursor = -1.0f;
        if (overVideo && !std::getenv("V2_SPLASH_FLATBAR")) barLoad(std::filesystem::path(dir) / "bar", &sc->bar);

        // THE TITLE, DEAD CENTRE -- AND THE WORD AS LONG AS THE BAR (user
        // 2026-09-28: "shrink the voxelbit text on the loading screen to be the
        // same length as the loading bar"). Scaled so the LETTERS span kBarW
        // (see glyphSpan), and shifted so the letters, not the image with its
        // shadow, sit on the centre line above the bar. kTitleW is the
        // fallback when the image cannot be measured.
        float tw = float(W) * kTitleW, tx = 0.5f * (float(W) - tw);
        if (title) {
            int gx0 = 0, gx1 = 0;
            if (glyphSpan(*title, &gx0, &gx1)) {
                const float s = float(W) * kBarW / float(gx1 - gx0 + 1);
                tw = float(title->GetWidth()) * s;
                tx = 0.5f * float(W) - 0.5f * float(gx0 + gx1 + 1) * s;
            }
        }
        const float th = title ? tw * float(title->GetHeight()) / float(std::max(1u, title->GetWidth())) : 0.0f;
        const float ty = 0.5f * (float(H) - th);
        sc->bw = float(W) * kBarW * (overVideo ? 0.5f : 1.0f);
        sc->bh = std::max(6.0f, float(H) * kBarH);
        sc->bx = 0.5f * (float(W) - sc->bw);
        sc->by = ty + th + float(H) * kBarGap;
        if (overVideo) {
            // the apple's lowest voxel is kAppleFootPx under the middle of its 2048 x 1152 picture (the website's note), and
            // the picture COVERS the screen -- so its foot is at the middle plus that many pixels at the cover's scale
            // (THE ENGINE'S APPLE NOW -- user 2026-11-21: "can you import the apple ending into the loading screen. incorporate it into
            //  it" + "make sure not to display the voxelbit.net though": bg_video.mp4 is apple.bat's take recorded from the engine
            //  (--deck-apple --rec, 2048 x 1152, one 12 s loop white to white: the drop, the spin, the bites, the leaf -- no
            //  text, the recorder never takes the GUI), its apple's foot 89 px under the middle; the website's apple was 36.
            //  The old video + poster: source/loading-backup/)
            constexpr float kAppleW = 2048.0f, kAppleH = 1152.0f, kAppleFootPx = 89.0f, kUnderFoot = 0.035f;
            const float s = std::max(float(W) / kAppleW, float(H) / kAppleH);
            sc->by = 0.5f * float(H) + kAppleFootPx * s + kUnderFoot * float(H);
        }

        HDC screen = GetDC(nullptr);
        {   // THE VIDEO, when there is one: no still is needed
            const std::filesystem::path vp = std::filesystem::path(dir) / "bg_video.mp4";
            std::error_code vec;
            if (std::filesystem::exists(vp, vec)) {
                auto vr = std::make_unique<vb::VideoReader>();
                if (vr->open(vp.string()) && vr->frames() > 0) {
                    {   // (the loop's first frame: the intro before it plays once)
                        std::ifstream lf(std::filesystem::path(dir) / "bg_video_loop.txt");
                        long long from = 0;
                        if (lf && (lf >> from) && from > 0 && from < vr->frames()) sc->videoLoopFrom = int64_t(from);
                    }
                    sc->video = std::move(vr);
                    bgFiles.clear();
                    // THE POSTER (user 2026-10-21: "the loading screen was black at the begginning"): the video's frame 0
                    // (ffmpeg -i bg_video.mp4 -frames:v 1 -q:v 2 poster.jpg), COVER as the video is. Not bg_*, so it is
                    // never a still of its own; a JPEG through GDI+ is up long before the decoder's first picture
                    // under the boot's load (2-4 s measured with every core busy)
                    std::unique_ptr<Bitmap> pb(Bitmap::FromFile((std::filesystem::path(dir) / "poster.jpg").wstring().c_str()));
                    if (pb && pb->GetLastStatus() == Ok && (sc->poster = makeLayer(screen, W, H)).dc) {
                        Graphics g(sc->poster.dc);
                        g.SetInterpolationMode(InterpolationModeHighQualityBilinear);
                        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
                        const float s = std::max(float(W) / float(pb->GetWidth()), float(H) / float(pb->GetHeight()));
                        const float dw = float(pb->GetWidth()) * s, dh = float(pb->GetHeight()) * s;
                        g.DrawImage(pb.get(), RectF(0.5f * (float(W) - dw), 0.5f * (float(H) - dh), dw, dh));
                    }
                    if (title) {   // the title on its own, premultiplied, over its rectangle
                        sc->tX = int(std::floor(tx)), sc->tY = int(std::floor(ty));
                        sc->tW = std::max(1, int(std::ceil(tw)) + 1), sc->tH = std::max(1, int(std::ceil(th)) + 1);
                        Bitmap tb(sc->tW, sc->tH, PixelFormat32bppPARGB);
                        {
                            Graphics g(&tb);
                            g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
                            g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
                            g.Clear(Color(0, 0, 0, 0));
                            g.DrawImage(title.get(), RectF(tx - float(sc->tX), ty - float(sc->tY), tw, th));
                        }
                        sc->title = makeLayer(screen, sc->tW, sc->tH);
                        BitmapData d{};
                        Rect r(0, 0, sc->tW, sc->tH);
                        if (sc->title.dc && tb.LockBits(&r, ImageLockModeRead, PixelFormat32bppPARGB, &d) == Ok) {
                            BITMAPINFO bi = {};
                            bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
                            bi.bmiHeader.biWidth = sc->tW;
                            bi.bmiHeader.biHeight = -sc->tH;
                            bi.bmiHeader.biPlanes = 1;
                            bi.bmiHeader.biBitCount = 32;
                            bi.bmiHeader.biCompression = BI_RGB;
                            std::vector<uint8_t> px(size_t(sc->tW) * size_t(sc->tH) * 4u);
                            for (int y = 0; y < sc->tH; ++y)
                                std::memcpy(&px[size_t(y) * size_t(sc->tW) * 4u],
                                            static_cast<const uint8_t *>(d.Scan0) + size_t(y) * size_t(d.Stride), size_t(sc->tW) * 4u);
                            tb.UnlockBits(&d);
                            SetDIBits(sc->title.dc, sc->title.bmp, 0, UINT(sc->tH), px.data(), &bi, DIB_RGB_COLORS);
                        }
                    }
                }
            }
        }
        for (const auto &f : bgFiles) {
            std::unique_ptr<Bitmap> bg(Bitmap::FromFile(f.wstring().c_str()));
            if (!bg || bg->GetLastStatus() != Ok) continue;
            Layer l = makeLayer(screen, W, H);
            if (!l.dc) continue;
            Graphics g(l.dc);
            g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
            g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
            // COVER: fill the screen, crop the overflow evenly.
            const float s = std::max(float(W) / float(bg->GetWidth()), float(H) / float(bg->GetHeight()));
            const float dw = float(bg->GetWidth()) * s, dh = float(bg->GetHeight()) * s;
            g.DrawImage(bg.get(), RectF(0.5f * (float(W) - dw), 0.5f * (float(H) - dh), dw, dh));
            // THE WEBSITE'S SCRIM: a soft dark well behind the words, the
            // corners left alone, so the title reads over any biome.
            {
                GraphicsPath well;
                const float ew = float(W) * 0.78f, eh = float(H) * 0.62f;
                well.AddEllipse(0.5f * (float(W) - ew), 0.5f * (float(H) - eh), ew, eh);
                PathGradientBrush br(&well);
                br.SetCenterColor(Color(120, 5, 7, 10));
                Color edge(0, 5, 7, 10);
                int n = 1;
                br.SetSurroundColors(&edge, &n);
                g.FillPath(&br, &well);
            }
            if (title) g.DrawImage(title.get(), RectF(tx, ty, tw, th));
            sc->layers.push_back(l);
        }
        if (sc->layers.empty() && !sc->video) {   // no pictures: the title on the site's near-black
            Layer l = makeLayer(screen, W, H);
            if (l.dc) {
                Graphics g(l.dc);
                SolidBrush bk(Color(255, 5, 7, 10));
                g.FillRectangle(&bk, 0, 0, W, H);
                if (title) {
                    g.SetInterpolationMode(InterpolationModeHighQualityBicubic);
                    g.DrawImage(title.get(), RectF(tx, ty, tw, th));
                }
                sc->layers.push_back(l);
            }
        }
        sc->frame = makeLayer(screen, W, H);
        ReleaseDC(nullptr, screen);
        {   // the share's face (see Scene::face)
            std::filesystem::path fp = std::filesystem::path(dir) / ".." / ".." / ".." / "game" / "assets" / "fonts" / "Jost-Medium.ttf";
            std::error_code fec;
            // (...OR BESIDE THE VIDEO -- the launcher's own copy, put down in %TEMP% with it: updater.cpp loadingDir)
            if (!std::filesystem::exists(fp, fec)) fp = std::filesystem::path(dir) / "Jost-Medium.ttf";
            if (std::filesystem::exists(fp, fec)) {
                auto pfc = std::make_unique<PrivateFontCollection>();
                if (pfc->AddFontFile(fp.wstring().c_str()) == Ok && pfc->GetFamilyCount() > 0) {
                    FontFamily fam;
                    INT found = 0;
                    if (pfc->GetFamilies(1, &fam, &found) == Ok && found == 1) {
                        sc->face.reset(fam.Clone());
                        sc->fonts = std::move(pfc);
                    }
                }
            }
        if (menu_) measureMenu(*sc);   // (the menu's pills, sized by their words in that face)
        }
        return (!sc->layers.empty() || sc->video) && sc->frame.dc;
    }

    static void freeScene(Scene *sc) {
        for (Layer &l : sc->layers) freeLayer(l);
        sc->layers.clear();
        freeLayer(sc->frame);
        freeLayer(sc->title);
        freeLayer(sc->poster);
        sc->face.reset();   // (before GDI+ shuts down -- every caller frees the scene first)
        sc->fonts.reset();
        sc->pool.reset();
        sc->feed.reset();
        sc->video.reset();
        sc->vbuf.clear();
        sc->vIdx = -1;
    }

    // THE VIDEO'S FRAME, COVERING THE SCREEN -- bilinear, on 8 threads, straight into the frame's pixels. GDI's own
    // HALFTONE stretch from the 1080p video to a 4K window was 27 of a frame's 36 ms (the video played at ~19 a second);
    // decoding a 4K file instead was no better (34 ms). Two channels a multiply (0x00FF00FF lanes).
    static inline uint32_t lerpPx(uint32_t a, uint32_t b, uint32_t w) {   // w 0..256
        const uint32_t iw = 256u - w;
        const uint32_t rb = ((((a & 0xFF00FFu) * iw) + ((b & 0xFF00FFu) * w)) >> 8) & 0xFF00FFu;
        const uint32_t ag = ((((a >> 8) & 0xFF00FFu) * iw) + (((b >> 8) & 0xFF00FFu) * w)) & 0xFF00FF00u;
        return rb | ag;
    }
    static void coverBilinear(const uint8_t *src, int sw, int sh, uint32_t *dst, int W, int H, SplashRowPool *pool = nullptr) {
        const float sc = std::max(float(W) / float(sw), float(H) / float(sh));
        const float ox = 0.5f * (float(W) - float(sw) * sc), oy = 0.5f * (float(H) - float(sh) * sc);
        std::vector<int> xi(static_cast<size_t>(W));
        std::vector<uint32_t> xw(static_cast<size_t>(W));
        for (int X = 0; X < W; ++X) {
            const float fx = std::clamp((float(X) + 0.5f - ox) / sc - 0.5f, 0.0f, float(sw) - 1.001f);
            xi[size_t(X)] = int(fx);
            xw[size_t(X)] = uint32_t((fx - float(int(fx))) * 256.0f);
        }
        const uint32_t *S = reinterpret_cast<const uint32_t *>(src);
        const std::function<void(int, int)> rows = [&](int y0, int y1) {
            std::vector<uint32_t> line(static_cast<size_t>(sw));
            for (int Y = y0; Y < y1; ++Y) {
                const float fy = std::clamp((float(Y) + 0.5f - oy) / sc - 0.5f, 0.0f, float(sh) - 1.001f);
                const int j = int(fy);
                const uint32_t wy = uint32_t((fy - float(j)) * 256.0f);
                const uint32_t *r0 = S + size_t(j) * size_t(sw), *r1 = S + size_t(std::min(j + 1, sh - 1)) * size_t(sw);
                for (int x = 0; x < sw; ++x) line[size_t(x)] = lerpPx(r0[x], r1[x], wy);
                uint32_t *o = dst + size_t(Y) * size_t(W);
                for (int X = 0; X < W; ++X) {
                    const int i = xi[size_t(X)];
                    o[X] = lerpPx(line[size_t(i)], line[size_t(std::min(i + 1, sw - 1))], xw[size_t(X)]) | 0xFF000000u;
                }
            }
        };
        if (pool) {
            pool->run(rows, H);
            return;
        }
        const int nt = int(std::max(1u, std::min(8u, std::thread::hardware_concurrency())));
        std::vector<std::thread> ts;
        for (int k = 1; k < nt; ++k) ts.emplace_back(rows, H * k / nt, H * (k + 1) / nt);
        rows(0, H / nt);
        for (auto &th : ts) th.join();
    }

    // THE GAME'S 3D VOXEL BAR, DRAWN (ui/app_room.cpp tickLoadBar3d's, flat on the screen): ten voxels, each a cube
    // seen from a little above and to the right -- its face, its lit top, its shaded side -- gold behind a white knob
    // that stands proud, dark glass past it, "loading..." over it and the share right of it in the game's 5 x 6 face,
    // all on the rows' idle float.
    static void voxelCube(Gdiplus::Graphics &g, float x, float y, float f, float d, const Gdiplus::Color &top,
                          const Gdiplus::Color &face, const Gdiplus::Color &faceLo, const Gdiplus::Color &side,
                          const Gdiplus::Color &edge) {
        using namespace Gdiplus;
        const PointF tp[4] = {PointF(x, y), PointF(x + d, y - d), PointF(x + f + d, y - d), PointF(x + f, y)};
        const PointF sp[4] = {PointF(x + f, y), PointF(x + f + d, y - d), PointF(x + f + d, y + f - d), PointF(x + f, y + f)};
        SolidBrush tb(top), sb(side);
        g.FillPolygon(&tb, tp, 4);
        g.FillPolygon(&sb, sp, 4);
        LinearGradientBrush fb(PointF(x, y), PointF(x, y + f), face, faceLo);
        g.FillRectangle(&fb, x, y, f, f);
        Pen pe(edge, std::max(1.0f, f * 0.03f));
        g.DrawPolygon(&pe, tp, 4);
        g.DrawPolygon(&pe, sp, 4);
        g.DrawRectangle(&pe, x, y, f, f);
    }
    static void pixelWord(Gdiplus::Graphics &g, const std::string &w, float x, float y, float cell, const Gdiplus::Color &ink) {
        using namespace Gdiplus;
        SolidBrush shadow(Color(110, 0, 0, 0)), br(ink);
        for (int pass = 0; pass < 2; ++pass) {
            const float o = pass == 0 ? cell * 0.45f : 0.0f;
            float cx = x;
            for (char ch : w) {
                const HoloGlyph *gl = nullptr;
                for (const HoloGlyph &k : kHoloFont)
                    if (k.ch == ch) { gl = &k; break; }
                if (gl)
                    for (int r = 0; r < kHoloFontRows; ++r)
                        for (int c = 0; c < kHoloFontCols && gl->row[r][c]; ++c)
                            if (gl->row[r][c] == '#')
                                g.FillRectangle(pass == 0 ? static_cast<Brush *>(&shadow) : static_cast<Brush *>(&br),
                                                cx + float(c) * cell + o, y + float(r) * cell + o, cell * 1.02f, cell * 1.02f);
                cx += float(kHoloFontAdvance) * cell;
            }
        }
    }
    static constexpr int kBarVox = 10;   // (kVolBarVox)
    // how many voxels are lit, 0..10 (2026-12-09: no white knob any more -- lit or dark, the full bar all ten lit)
    static int barStop(float shown) {
        return std::clamp(int(std::lround(double(std::clamp(shown, 0.0f, 1.0f)) * double(kBarVox))), 0, kBarVox);
    }
    // THE LED'S RAINBOW (the settings panel's LED colours -- blue, violet, pink, peach, back to blue): the LED pill's fill
    // and the voxel row's lit voxels. f wraps 0..1 round the four.
    static constexpr float kLedStops[5][3] = {{70, 150, 255}, {170, 110, 255}, {255, 80, 150}, {255, 170, 70}, {70, 150, 255}};
    // NEVER GREY ON THE WAY ROUND (user 2026-12-19: "the loading voxels seem to get desaturated a certain spot in its color
    // cycle"): stop k to k + 1, m 0..1. Mixed straight in RGB, the last step -- peach (255 170 70) back to blue (70 150 255),
    // all but opposite on the wheel -- went through grey (162 160 162) halfway: a beige voxel. Each step now turns its HUE
    // onward round the wheel (the way the others already go: blue, violet, pink, peach -- so peach to blue passes yellow,
    // green and cyan) with saturation and brightness mixed, so every colour on the way is as vivid as the stops
    static void ledMix(int k, float m, float *r, float *g, float *b) {
        const float *A = kLedStops[k], *B = kLedStops[k + 1];
        const auto hsv = [](const float *c, float &h, float &sat, float &v) {
            const float mx = std::max(c[0], std::max(c[1], c[2])), mn = std::min(c[0], std::min(c[1], c[2])), dd = mx - mn;
            v = mx, sat = mx > 0.0f ? dd / mx : 0.0f, h = 0.0f;
            if (dd <= 0.0f) return;
            if (mx == c[0]) h = 60.0f * (c[1] - c[2]) / dd;
            else if (mx == c[1]) h = 60.0f * (2.0f + (c[2] - c[0]) / dd);
            else h = 60.0f * (4.0f + (c[0] - c[1]) / dd);
            if (h < 0.0f) h += 360.0f;
        };
        float h0, s0, v0, h1, s1, v1;
        hsv(A, h0, s0, v0), hsv(B, h1, s1, v1);
        while (h1 < h0) h1 += 360.0f;   // (onward round the wheel, never back)
        float h = h0 + (h1 - h0) * m;
        const float sat = s0 + (s1 - s0) * m, v = v0 + (v1 - v0) * m;
        h = std::fmod(h, 360.0f) / 60.0f;
        const int i = int(h) % 6;
        const float f = h - std::floor(h), p = v * (1.0f - sat), q = v * (1.0f - sat * f), u = v * (1.0f - sat * (1.0f - f));
        const float rgb[6][3] = {{v, u, p}, {q, v, p}, {p, v, u}, {p, q, v}, {u, p, v}, {v, p, q}};
        *r = rgb[i][0], *g = rgb[i][1], *b = rgb[i][2];
    }
    static void ledRainbow(float f, float *r, float *g, float *b) {
        f = (f - std::floor(f)) * 4.0f;
        const int k = std::min(3, int(f));
        ledMix(k, f - float(k), r, g, b);
    }
    static void drawVoxelBar(Gdiplus::Graphics &g, const Scene &sc, double t, float shown, const std::string &word = {}) {
        using namespace Gdiplus;
        constexpr int kN = kBarVox;
        const float cell = sc.bw / float(kN), f = cell * 0.9f, d = f * 0.32f;
        const float gc = cell * 0.17f;   // a glyph's cell (the game: 0.016 m against a 0.1 m voxel)
        // UNDER THE TITLE, TOP DOWN: the words in the gap (sc.by), then the row of voxels, on the idle float
        const float bob = float(sc.H) * 0.004f * float(std::sin(1.3 * t));
        const float textY = sc.by + bob;
        const float x0 = sc.bx, y0 = textY + d;   // (straight under the title: the words over it went)
        const int stop = barStop(shown);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
        const Color edge(70, 0, 0, 0);
        // (user 2026-12-09: "make the unloading voxels a dark grey" + "and the loading voxels the rainbow gradient that
        //  already exists"): the lit ones the LED pill's rainbow by their place along the row, flowing along it at the
        //  pill's pace (its loopCol: 0.75 of the loop across the row, a quarter loop a second); the rest dark grey, solid.
        //  The gold voxels and the white knob that marked the front went with it -- lit or dark, nothing between.
        const auto shade = [](float r, float g2, float b, float k, float lift) {
            const auto ch = [&](float c) {
                c = c * k;
                c += (255.0f - c) * lift;
                return BYTE(std::clamp(c, 0.0f, 255.0f));
            };
            return Color(255, ch(r), ch(g2), ch(b));
        };
        for (int i = 0; i < kN; ++i) {   // left to right: each voxel's face covers the side of the one before
            const float x = x0 + float(i) * cell;
            if (i < stop) {
                float r = 0.0f, gg = 0.0f, b = 0.0f;
                ledRainbow((float(i) + 0.5f) / float(kN) * 0.75f - float(t) * 0.25f, &r, &gg, &b);
                voxelCube(g, x, y0, f, d, shade(r, gg, b, 1.0f, 0.35f), shade(r, gg, b, 1.0f, 0.08f),
                          shade(r, gg, b, 0.80f, 0.0f), shade(r, gg, b, 0.62f, 0.0f), edge);
            } else {
                voxelCube(g, x, y0, f, d, Color(255, 74, 76, 80), Color(255, 54, 56, 60), Color(255, 44, 46, 50),
                          Color(255, 34, 35, 38), edge);
            }
        }
        const Color ink(255, 255, 196, 82);
        // (no "loading..." over it -- user 2026-10-14: "remmove the loading text from the screen"; the share stays)
        (void)textY;
        // THE SHARE, "62%", CENTRED UNDER THE ROW (user 2026-10-14: "put a % sign next to the loading bar number. then put
        // the number underneath the bar in the center")
        // ...NOT DRAWN since 2026-11-21 (user: "can you remove the percentage on the loading screen") -- the row alone
        const float pc = gc * 0.75f;
        const float rowMid = x0 + 0.5f * (float(kN - 1) * cell + f + d);
        (void)ink, (void)shown;
        // THE WORD, centred under the row where the share was (setWord: the launcher's "updating...") -- IN JOST, DARK GREY
        // (user 2026-12-17: "change the updating text to the jost font and make it dark grey underneath"): the panel's face
        // in capitals, tracked, the website's dark grey (42, 45, 44); was the green pixel face. Without the face (no
        // Jost-Medium.ttf beside the loading files) the pixel word, in the same grey
        if (!word.empty()) {
            const Color grey(255, 42, 45, 44);
            if (sc.face) {
                std::wstring w(word.begin(), word.end());   // (ASCII: "updating... 1.2 / 9.8 gb - 42 min")
                for (wchar_t &ch : w) if (ch >= L'a' && ch <= L'z') ch = wchar_t(ch - L'a' + L'A');
                drawLedWord(g, sc, w, rowMid, y0 + f + gc * 3.0f, gc * 5.0f, float(t), &grey);
            } else {
                const float ww = float(int(word.size()) * kHoloFontAdvance - 1) * pc;
                pixelWord(g, word, rowMid - 0.5f * ww, y0 + f + gc * 3.0f, pc, grey);
            }
        }
    }

    // THE LED PILL (user 2026-11-21, in ui.bat: "instead of the voxels under the apple... can you have a pill shaped bar...
    // 2d... with the led design"): flat, where the voxel row was -- a dark glass stadium, filled from the left with the
    // settings panel's LED colours (blue, violet, pink, peach, cycling along it at the LED's pace, as the sliders' fill), a
    // lit middle down the fill like an LED strip's, and the panel's LED comet running round its rim (yLed, app_gui.cpp:
    // the same four vivid hues, a head every 3 s, a 40% tail, the dark line under it to read over bright sky). Drawn per
    // pixel from the stadium's own distance field straight into the frame's DIB -- no seams, smooth at any size. False if
    // the frame has no pixels to write (the voxel bar is drawn instead).
    static bool drawLedPill(Gdiplus::Graphics &g, Scene &sc, double t, float shown, const std::string &word = {}) {
        using namespace Gdiplus;
        if (!sc.frame.bits) return false;
        const float cell = sc.bw / float(kBarVox), gc = cell * 0.17f;
        // (50% THICKER -- user 2026-11-21: "increase the thickness of the loading bar by 50%": 0.62 -> 0.93 of a cell; the
        //  LED round it keeps its own thickness)
        const float h = std::max(12.0f, cell * 0.93f), r = 0.5f * h;
        const float x0 = sc.bx, x1 = sc.bx + sc.bw;
        const float cy = sc.by + 0.32f * 0.9f * cell + 0.45f * cell;   // (the voxel row's middle)
        const float pad = std::max(2.0f, h * 0.18f), r2 = r - pad;
        const float sh01 = std::clamp(shown, 0.0f, 1.0f);
        const float fx0 = x0 + pad, fx1 = fx0 + std::max(2.0f * r2, (sc.bw - 2.0f * pad) * sh01);
        const float cw = std::max(2.0f, cell * 0.087f);   // (the LED's core -- yLed's 0.105 u, a touch more to read at 1080p)
        const float shadowW = h * 0.55f;
        const float sw = std::max(0.0f, sc.bw - h), L = 2.0f * sw + 2.0f * 3.14159265f * r;
        const float now = float(t), flow = now * 0.25f, cyc = now * 0.25f;
        const float head = now / 3.0f - std::floor(now / 3.0f);
        const auto &kStops = kLedStops;
        struct C3 { float r, g, b; };
        const auto loopCol = [&](float f, float lift) {
            f = (f - std::floor(f)) * 4.0f;
            const int k = std::min(3, int(f));
            const float m = f - float(k);
            C3 c{(kStops[k][0] + (kStops[k + 1][0] - kStops[k][0]) * m) / 255.0f,
                 (kStops[k][1] + (kStops[k + 1][1] - kStops[k][1]) * m) / 255.0f,
                 (kStops[k][2] + (kStops[k + 1][2] - kStops[k][2]) * m) / 255.0f};
            c.r += (1.0f - c.r) * lift, c.g += (1.0f - c.g) * lift, c.b += (1.0f - c.b) * lift;
            return c;
        };
        const auto comet = [&](float f) {   // (yLed's: the tail behind the head, a short ease in ahead of it)
            float behind = head - f;
            behind -= std::floor(behind);
            float ahead = f - head;
            ahead -= std::floor(ahead);
            constexpr float kTail = 0.40f, kFront = 0.02f;
            const float tail = behind < kTail ? std::pow(1.0f - behind / kTail, 1.6f) : 0.0f;
            const float front = ahead < kFront ? 1.0f - ahead / kFront : 0.0f;
            return std::max(tail, front);
        };
        const auto smooth = [](float e0, float e1, float x) {
            const float u = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
            return u * u * (3.0f - 2.0f * u);
        };
        g.Flush(FlushIntentionSync);
        GdiFlush();   // (GDI's queue is done with the DIB before it is written by hand)
        const float m = shadowW + 3.0f * cw + 2.0f;
        const int X0 = std::max(0, int(std::floor(x0 - m))), X1 = std::min(sc.W, int(std::ceil(x1 + m)));
        const int Y0 = std::max(0, int(std::floor(cy - r - m))), Y1 = std::min(sc.H, int(std::ceil(cy + r + m)));
        uint32_t *px = static_cast<uint32_t *>(sc.frame.bits);
        for (int Y = Y0; Y < Y1; ++Y) {
            uint32_t *row = px + size_t(Y) * size_t(sc.W);
            const float py = float(Y) + 0.5f;
            for (int X = X0; X < X1; ++X) {
                const float pxf = float(X) + 0.5f;
                const uint32_t o = row[X];
                float R = float((o >> 16) & 0xFF) / 255.0f, G = float((o >> 8) & 0xFF) / 255.0f, B = float(o & 0xFF) / 255.0f;
                const auto over = [&](const C3 &c, float a) {
                    a = std::clamp(a, 0.0f, 1.0f);
                    R += (c.r - R) * a, G += (c.g - G) * a, B += (c.b - B) * a;
                };
                // the track's distance: to its centre segment, less the radius
                const float qx = std::clamp(pxf, x0 + r, x1 - r);
                const float d = std::hypot(pxf - qx, py - cy) - r;
                const float cov = std::clamp(0.5f - d, 0.0f, 1.0f);
                // (1) a soft shadow round it, outside only -- the panel's pills' rings
                if (d > -1.0f) over(C3{0, 0, 0}, 0.42f * std::pow(std::clamp(1.0f - d / shadowW, 0.0f, 1.0f), 2.0f) * (1.0f - cov));
                // (2) the dark glass (the panel's 0.004 / 0.005 / 0.008)
                over(C3{0.016f, 0.02f, 0.03f}, 0.86f * cov);
                // (3) THE FILL: the LED's colours by place along the track, cycling; its middle lit toward white
                if (sh01 > 0.001f) {
                    const float qf = std::clamp(pxf, fx0 + r2, fx1 - r2);
                    const float d2 = std::hypot(pxf - qf, py - cy) - r2;
                    const float c2 = std::clamp(0.5f - d2, 0.0f, 1.0f);
                    if (c2 > 0.0f) {
                        const float dy = std::fabs(py - cy) / std::max(1.0f, r2);
                        const float hot = 1.0f - smooth(0.0f, 0.75f, dy);
                        over(loopCol((pxf - x0) / sc.bw * 0.75f - cyc, 0.10f + 0.50f * hot), c2);
                    }
                }
                // (4) THE LED round the rim: where on the outline this pixel is (clockwise from the top's left end)
                // ...AS BITCLIENT'S since 2026-12-04 (user: "adjust the style of the LEDs in the UI's to match bitclient";
                //  app_gui.cpp yLedBitclient, bitclient VoxelbitGlass.led): a band W wide just INSIDE the rim, both edges
                //  feathered over 1 px, a soft halo out past the rim (0.30 -> 0 over 2.5 W) and a little in (0.14), the
                //  comet's smoothstep tail + soft lead-in, a hot head, the hues lifted 25%; no dark line under it
                constexpr bool kOldLed = false;
                const float ad = std::fabs(d);
                if (!kOldLed) {
                    const float W = std::max(1.5f, h * 0.11f), hw = 0.5f * W, fe = 1.0f, halo = W * 2.5f + 2.0f * fe;
                    const float e = d + hw;   // (from the band's middle, outward)
                    float share = 0.0f;
                    if (e >= -hw && e <= hw) share = 1.0f;
                    else if (e > hw && e <= hw + fe) share = 1.0f - 0.70f * (e - hw) / fe;
                    else if (e > hw + fe && e < hw + fe + halo) share = 0.30f * (1.0f - (e - hw - fe) / halo);
                    else if (e < -hw && e >= -hw - fe) share = 0.14f + 0.86f * (1.0f - (-hw - e) / fe);
                    else if (e < -hw - fe && e > -hw - fe - 0.4f * halo) share = 0.14f * (1.0f - (-hw - fe - e) / (0.4f * halo));
                    if (share > 0.0f) {
                        float s;
                        if (pxf >= x0 + r && pxf <= x1 - r) {
                            s = py < cy ? pxf - (x0 + r) : sw + 3.14159265f * r + (x1 - r - pxf);
                        } else if (pxf > x1 - r) {
                            s = sw + (std::atan2(py - cy, pxf - (x1 - r)) + 1.5707963f) * r;
                        } else {
                            float a = std::atan2(py - cy, pxf - (x0 + r));
                            if (a < 0.0f) a += 6.2831853f;
                            s = 2.0f * sw + 3.14159265f * r + (a - 1.5707963f) * r;
                        }
                        const float f = s / L;
                        float behind = head - f;
                        behind -= std::floor(behind);
                        const float lead = std::min(0.05f, 6.0f * (W / 1.1f) / std::max(1.0f, L));
                        float lit = 0.0f;
                        if (behind > 1.0f - lead) {
                            const float q = (behind - (1.0f - lead)) / lead;
                            lit = q * q * (3.0f - 2.0f * q);
                        } else if (behind < 0.4f) {
                            const float q = 1.0f - behind / 0.4f;
                            lit = q * q * (3.0f - 2.0f * q);
                        }
                        if (lit > 0.0f) {
                            float p = f + flow;
                            p = (p - std::floor(p)) * 4.0f;
                            const int k0 = std::min(3, int(p)), k1 = (k0 + 1) & 3;
                            float mm = p - float(k0);
                            mm = mm * mm * (3.0f - 2.0f * mm);
                            C3 col{(kStops[k0][0] + (kStops[k1][0] - kStops[k0][0]) * mm) / 255.0f,
                                   (kStops[k0][1] + (kStops[k1][1] - kStops[k0][1]) * mm) / 255.0f,
                                   (kStops[k0][2] + (kStops[k1][2] - kStops[k0][2]) * mm) / 255.0f};
                            const float hot = behind < 0.06f ? 0.55f * (1.0f - behind / 0.06f)
                                              : behind > 0.97f ? 0.55f * (behind - 0.97f) / 0.03f : 0.0f;
                            const float lift = 1.0f - (1.0f - 0.25f) * (1.0f - hot);   // (25% toward white, then the hot head)
                            col.r += (1.0f - col.r) * lift, col.g += (1.0f - col.g) * lift, col.b += (1.0f - col.b) * lift;
                            over(col, lit * share);
                        }
                    }
                } else if (ad < 2.4f * cw + 1.0f) {
                    float s;
                    if (pxf >= x0 + r && pxf <= x1 - r) {
                        s = py < cy ? pxf - (x0 + r) : sw + 3.14159265f * r + (x1 - r - pxf);
                    } else if (pxf > x1 - r) {
                        s = sw + (std::atan2(py - cy, pxf - (x1 - r)) + 1.5707963f) * r;
                    } else {
                        float a = std::atan2(py - cy, pxf - (x0 + r));
                        if (a < 0.0f) a += 6.2831853f;
                        s = 2.0f * sw + 3.14159265f * r + (a - 1.5707963f) * r;
                    }
                    const float f = s / L, cm = comet(f);
                    if (cm > 0.0f) {
                        over(C3{0, 0, 0}, 0.60f * cm * std::max(0.0f, 1.0f - ad / (2.4f * cw)));   // (the dark line under it)
                        const C3 col = loopCol(f + flow, 0.12f);
                        const float a1 = cm * std::max(0.0f, 1.0f - ad / (1.15f * cw));
                        over(col, a1);
                        over(col, a1);   // (laid twice, as yLed: solid out to most of its width)
                        over(loopCol(f + flow, 0.65f), 0.95f * cm * std::max(0.0f, 1.0f - ad / std::max(0.75f, 0.45f * cw)));
                    }
                }
                row[X] = 0xFF000000u | (uint32_t(std::lround(std::clamp(R, 0.0f, 1.0f) * 255.0f)) << 16) |
                         (uint32_t(std::lround(std::clamp(G, 0.0f, 1.0f) * 255.0f)) << 8) |
                         uint32_t(std::lround(std::clamp(B, 0.0f, 1.0f) * 255.0f));
            }
        }
        // THE SHARE, "62%", centred under the pill (user 2026-11-21: "change the percentage text to match our modern text
        // and make the text match the same colors as the buy button with the led gradient going over it"): the panel's
        // face (Jost Medium, tracked 0.26 em as yFont_ is), filled with the buy button's LED run (yLedFill: the four hues,
        // 0.6 of the loop across it, flowing at 0.25 rev/s), a soft dark edge under it to read over the bright apple
        // ...NOT DRAWN since 2026-11-21 (user: "can you remove the percentage on the loading screen") -- the pill alone; the
        //  word, when there is one, takes the share's place
        const float mid = 0.5f * (x0 + x1), ty = cy + r + gc * 2.2f;
        const float textH = 0.0f;
        (void)now, (void)sh01, (void)sc;
        // THE WORD centred under the pill (setWord: the launcher's "updating...") -- IN THE MODERN FACE since 2026-11-24
        // (user: "change the updating text to be the modern text"): Jost Medium with the buy button's LED run over it, as
        // the share was (drawLedWord); it was the green pixel face. V2_SPLASH_PIXEL_WORD=1: the green pixel word
        if (!word.empty()) {
            static const bool kPixelWord = std::getenv("V2_SPLASH_PIXEL_WORD") != nullptr;
            if (kPixelWord) {
                const float pc = gc * 0.75f;
                const float ww = float(int(word.size()) * kHoloFontAdvance - 1) * pc;
                pixelWord(g, word, mid - 0.5f * ww, ty + textH + pc * 2.0f, pc, Color(255, 96, 224, 96));
            } else {
                std::wstring w(word.begin(), word.end());   // (ASCII: "updating... 1.2 / 9.8 gb - 42 min")
                // ...IN CAPITALS (user 2026-11-24: "also make the text uppcase" -- "for the updating text")
                for (wchar_t &ch : w) if (ch >= L'a' && ch <= L'z') ch = wchar_t(ch - L'a' + L'A');
                drawLedWord(g, sc, w, mid, ty + textH + gc * 1.5f, gc * 5.5f, now);
            }
        }
        return true;
    }
    // A LINE IN THE PANEL'S FACE, CENTRED ON midX, ITS TOP AT top, FILLED WITH THE BUY BUTTON'S LED RUN -- the drawn height
    // (solid: one colour instead -- no LED run and no dark edge; the voxel row's dark grey word)
    static float drawLedWord(Gdiplus::Graphics &g, const Scene &sc, const std::wstring &text, float midX, float top, float em,
                             float now, const Gdiplus::Color *solid = nullptr) {
        using namespace Gdiplus;
        FontFamily segoe(L"Segoe UI");
        const FontFamily *fam = sc.face ? sc.face.get() : &segoe;
        Font font(fam, em, FontStyleRegular, UnitPixel);
        StringFormat fmt(StringFormat::GenericTypographic());
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);
        const float track = sc.face ? em * 0.26f * 0.5f : 0.0f;   // (yFont_'s tracking, halved: digits sit wider than capitals)
        std::vector<float> adv(text.size());
        float tw = 0.0f;
        for (size_t i = 0; i < text.size(); ++i) {
            RectF bb;
            g.MeasureString(&text[i], 1, &font, PointF(0.0f, 0.0f), &fmt, &bb);
            adv[i] = bb.Width;
            // (A SPACE IS MEASURED AS NOTHING by the typographic format -- "updating...1.2/9.8gb" ran together, 2026-11-24
            //  -- so it gets the face's own width of one, about 0.27 em)
            if (text[i] == L' ') adv[i] = std::max(adv[i], em * 0.27f);
            tw += bb.Width + (i + 1 < text.size() ? track : 0.0f);
        }
        GraphicsPath path;
        float x = midX - 0.5f * tw;
        for (size_t i = 0; i < text.size(); ++i) {
            path.AddString(&text[i], 1, fam, FontStyleRegular, em, PointF(x, top), &fmt);
            x += adv[i] + track;
        }
        RectF b;
        path.GetBounds(&b);
        if (b.Width <= 0.0f) return 0.0f;
        // (snap the ink's top to the line asked for -- the face's ascent leaves air above the digits)
        Matrix up;
        up.Translate(0.0f, std::floor(top - b.Y + 0.5f));
        path.Transform(&up);
        path.GetBounds(&b);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
        if (solid) {
            SolidBrush ink(*solid);
            g.FillPath(&ink, &path);
            return b.Height;
        }
        {   // the dark edge, soft: three widening strokes, faint
            for (int k = 3; k >= 1; --k) {
                Pen pen(Color(BYTE(26), 0, 0, 0), std::max(1.0f, em * 0.04f * float(k)));
                pen.SetLineJoin(LineJoinRound);
                g.DrawPath(&pen, &path);
            }
        }
        // the LED run left to right over the ink (yLedFill's colour of a place: f * 0.6 - cyc, the four stops, no lift)
        static const int kTab[5][3] = {{70, 150, 255}, {170, 110, 255}, {255, 80, 150}, {255, 170, 70}, {70, 150, 255}};
        const float cyc = now * 0.25f;
        constexpr int kN = 9;
        Color cols[kN];
        REAL pos[kN];
        for (int i = 0; i < kN; ++i) {
            const float f0 = float(i) / float(kN - 1);
            float f = f0 * 0.6f - cyc;
            f = (f - std::floor(f)) * 4.0f;
            const int k = std::min(3, int(f));
            const float m = f - float(k);
            cols[i] = Color(255, BYTE(kTab[k][0] + (kTab[k + 1][0] - kTab[k][0]) * m), BYTE(kTab[k][1] + (kTab[k + 1][1] - kTab[k][1]) * m),
                            BYTE(kTab[k][2] + (kTab[k + 1][2] - kTab[k][2]) * m));
            pos[i] = f0;
        }
        LinearGradientBrush led(PointF(b.X - 1.0f, 0.0f), PointF(b.X + b.Width + 1.0f, 0.0f), cols[0], cols[kN - 1]);
        led.SetInterpolationColors(cols, pos, kN);
        g.FillPath(&led, &path);
        return b.Height;
    }

    // THE CREDITS LINE (2026-11-18, user: "fix all the notice items now"): what the licences ask to be SHOWN, not only
    // shipped in a text file. The DLSS SDK licence (its supplement, 6.1(b)): the NVIDIA marks "on splash screens ... and
    // in credits for game applications". ODbL: the roads, houses, bridges, tunnels and rivers of every shipped place are
    // OpenStreetMap's. Copernicus: the Sentinel-2 floor tint. CC BY 4.0: the Meta/WRI canopy height that places the trees
    // where no lidar flew. Everything else is credited in license.txt beside the game (LICENSE section 6).
    static void drawCredits(Gdiplus::Graphics &g, const Scene &sc) {
        using namespace Gdiplus;
        static const wchar_t *kLine =
            L"Powered by NVIDIA® DLSS   ·   Map data © OpenStreetMap contributors (ODbL)   ·   "
            L"Contains modified Copernicus Sentinel data 2023–2024   ·   "
            L"Canopy height © Meta & World Resources Institute (CC BY 4.0)   ·   Full credits in license.txt";
        const float px = std::max(10.0f, float(sc.H) * 0.0125f);
        FontFamily fam(L"Segoe UI");
        Font font(&fam, px, FontStyleRegular, UnitPixel);
        StringFormat fmt;
        fmt.SetAlignment(StringAlignmentCenter);
        fmt.SetLineAlignment(StringAlignmentFar);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        const RectF box(px, 0.0f, float(sc.W) - 2.0f * px, float(sc.H) - px * 0.9f);
        RectF under = box;
        under.Offset(1.0f, 1.0f);
        SolidBrush shade(Color(150, 0, 0, 0)), ink(Color(190, 235, 235, 235));
        g.DrawString(kLine, -1, &font, under, &fmt, &shade);
        g.DrawString(kLine, -1, &font, box, &fmt, &ink);
    }

    // One frame into sc->frame: the background of the moment (and the next one
    // fading in), then the bar, `shown` of the way full.
    static void drawFrame(Scene &sc, double t, float shown, int64_t seq = -1, const std::string &word = {}) {
        using namespace Gdiplus;
        const int W = sc.W, H = sc.H;
        const size_t nl = sc.layers.size();
        const double cycle = kHoldS + kFadeS;
        const size_t cur = nl > 1 ? size_t(t / cycle) % nl : 0;
        const double into = nl > 1 ? std::fmod(t, cycle) : 0.0;
        // THE MAIN MENU AS THE SITE (webShown_): the page's own frame is the picture -- the apple is its video now, nothing
        // of the splash's drawn under or over it (the top bar, windowed, over it after)
        if (menu_ && webShown_) return;   // (the site's own window covers it: nothing to draw under it)
        if (sc.video || sc.feed) {
            // THE FRAME OF THE MOMENT: the live screen's from the feed by its running count (the last stays up if the
            // next is not decoded yet); a preview's read here on the clock. COVER as the stills are, the title over it.
            int vw = 0, vh = 0;
            if (sc.feed) {
                vw = sc.feed->width(), vh = sc.feed->height();
                const int64_t want = seq >= 0 ? seq : int64_t(t * sc.feed->fps());
                if (want != sc.vIdx && sc.feed->take(want, sc.vbuf)) sc.vIdx = want;
            } else {
                vw = sc.video->width(), vh = sc.video->height();
                const int64_t n = sc.video->frames();
                const int64_t idx = splashVideoPic(int64_t(t * sc.video->fps()), n, sc.videoLoopFrom);
                if (idx != sc.vIdx && sc.video->readFrame(idx, sc.vbuf)) sc.vIdx = idx;
            }
            if (sc.vIdx >= 0 && !sc.vbuf.empty()) {
                BITMAPINFO bi = {};
                bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
                bi.bmiHeader.biWidth = vw;
                bi.bmiHeader.biHeight = -vh;
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;
                if (vw == W && vh == H) {
                    SetDIBitsToDevice(sc.frame.dc, 0, 0, DWORD(vw), DWORD(vh), 0, 0, 0, UINT(vh), sc.vbuf.data(), &bi, DIB_RGB_COLORS);
                } else if (sc.frame.bits) {
                    GdiFlush();   // (GDI's queue is done with the DIB before it is written by hand)
                    coverBilinear(sc.vbuf.data(), vw, vh, static_cast<uint32_t *>(sc.frame.bits), W, H, sc.pool.get());
                } else {
                    const float s = std::max(float(W) / float(vw), float(H) / float(vh));
                    const int dw = int(std::ceil(float(vw) * s)), dh = int(std::ceil(float(vh) * s));
                    SetStretchBltMode(sc.frame.dc, HALFTONE);
                    SetBrushOrgEx(sc.frame.dc, 0, 0, nullptr);
                    StretchDIBits(sc.frame.dc, (W - dw) / 2, (H - dh) / 2, dw, dh, 0, 0, vw, vh, sc.vbuf.data(), &bi,
                                  DIB_RGB_COLORS, SRCCOPY);
                }
            } else if (sc.poster.dc) {
                BitBlt(sc.frame.dc, 0, 0, W, H, sc.poster.dc, 0, 0, SRCCOPY);   // (no picture decoded yet)
            } else {
                PatBlt(sc.frame.dc, 0, 0, W, H, BLACKNESS);
            }
            if (sc.title.dc) {
                BLENDFUNCTION tb = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
                AlphaBlend(sc.frame.dc, sc.tX, sc.tY, sc.tW, sc.tH, sc.title.dc, 0, 0, sc.tW, sc.tH, tb);
            }
        } else {
            BitBlt(sc.frame.dc, 0, 0, W, H, sc.layers[cur].dc, 0, 0, SRCCOPY);
        }
        if (!sc.video && nl > 1 && into > kHoldS) {
            const double a = (into - kHoldS) / kFadeS;
            BLENDFUNCTION bf = {AC_SRC_OVER, 0, BYTE(std::clamp(a, 0.0, 1.0) * 255.0), 0};
            AlphaBlend(sc.frame.dc, 0, 0, W, H, sc.layers[(cur + 1) % nl].dc, 0, 0, W, H, bf);
        }
        // THE MAIN MENU IN PLACE OF THE BAR while it is up (menu_): the site's scrims, its wordmark, its tagline and the
        // buttons over the apple -- the bar's voxels come into the room once a map is chosen
        // (WHILE THE SITE COMES UP: the apple alone, no drawn menu to swap out under the player's pointer)
        // (THE CREDITS LINE IS OFF THE SPLASH -- user 2026-12-18, of it under the menu: "remove this"; drawCredits kept)
        if (menu_) {
            if (menuWebState_.load() >= 0 && !webGaveUp_) return;
            {
                Gdiplus::Graphics sg(sc.frame.dc);
                drawMenuScrims(sg, sc);
            }
            drawMenu(sc, t);
            return;
        }
        // THE BAR, IN THE ROOM (user 2026-12-09, "the voxels should be in the actual scene itself"): the ten voxels' take
        // laid over the picture (barComposite) -- then nothing drawn over it
        barComposite(sc, t);
        // THE DRAWN BAR, where there is no take (stills, V2_SPLASH_FLATBAR): TEN 10 CM VOXELS AGAIN (user 2026-12-09:
        // "replace the loading bar with 10 10cm voxels") -- drawVoxelBar, the loaded ones in the LED pill's rainbow, the
        // rest dark grey. The LED pill (drawLedPill, 2026-11-21 .. 12-09) kept for V2_SPLASH_LED=1, the old gold pill
        // below for V2_SPLASH_PILL=1
        Graphics g(sc.frame.dc);
        if (sc.bar.ok) {
            // THE WORD UNDER THE ROW IN THE ROOM (user 2026-12-17: the launcher's "updating..." with the game's own white
            // voxels -- "no the voxels are supposed to be the same white rounded edge voxels on the loading screen on the main
            // exe"): Jost capitals in the website's dark grey, centred under where the row rests, its size by the row's
            if (!word.empty() && sc.bar.rx1 > sc.bar.rx0) {
                const Scene::BarSeq &b = sc.bar;
                const float s = std::max(float(sc.W) / float(b.sw), float(sc.H) / float(b.sh));
                const float ox = 0.5f * (float(sc.W) - float(b.sw) * s), oy = 0.5f * (float(sc.H) - float(b.sh) * s);
                const float mid = ox + 0.5f * float(b.rx0 + b.rx1) * s, top = oy + float(b.ry1) * s + 0.04f * float(sc.H);
                const float em = 0.055f * float(b.rx1 - b.rx0) * s;
                const Color grey(255, 42, 45, 44);
                if (sc.face) {
                    std::wstring w(word.begin(), word.end());
                    for (wchar_t &ch : w) if (ch >= L'a' && ch <= L'z') ch = wchar_t(ch - L'a' + L'A');
                    drawLedWord(g, sc, w, mid, top, em, float(t), &grey);
                } else {
                    const float pc = em / 7.0f, ww = float(int(word.size()) * kHoloFontAdvance - 1) * pc;
                    pixelWord(g, word, mid - 0.5f * ww, top, pc, grey);
                }
            }
            return;
        }
        static const bool kPill = std::getenv("V2_SPLASH_PILL") != nullptr;
        static const bool kLed = std::getenv("V2_SPLASH_LED") != nullptr;
        if (!kPill) {
            if (!kLed || !drawLedPill(g, sc, t, shown, word)) drawVoxelBar(g, sc, t, shown, word);
            return;
        }
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHighQuality);
        GraphicsPath track;
        pill(track, sc.bx, sc.by, sc.bw, sc.bh);
        SolidBrush trackBr(Color(150, 8, 10, 14));
        g.FillPath(&trackBr, &track);
        Pen rim(Color(110, 255, 215, 106), std::max(1.0f, sc.bh * 0.12f));
        g.DrawPath(&rim, &track);
        const float fw = std::max(sc.bh, sc.bw * std::clamp(shown, 0.0f, 1.0f));
        GraphicsPath fill;
        pill(fill, sc.bx, sc.by, fw, sc.bh);
        LinearGradientBrush gold(PointF(0.0f, sc.by), PointF(0.0f, sc.by + sc.bh), Color(255, 255, 230, 168),
                                 Color(255, 184, 134, 46));
        const Color stops[3] = {Color(255, 255, 238, 194), Color(255, 240, 192, 96), Color(255, 171, 125, 49)};
        const REAL pos[3] = {0.0f, 0.45f, 1.0f};
        gold.SetInterpolationColors(stops, pos, 3);
        g.FillPath(&gold, &fill);
    }

    // THE GAME'S CAPTION, AS WINDOWS 11 DRAWS IT for the game's plain (GLFW) window: light, or the accent colour when the
    // user has "show accent colour on title bars" on; the icon at 8 px, the title in Segoe UI 9 pt, three 46 px buttons
    // the caption's height at the right (Segoe Fluent Icons, Segoe MDL2 Assets before Windows 11), the close button red
    // under the pointer. All sizes at 96 dpi x s.
    static void drawCaption(HDC dc, int W, int capH, float s, int hot, int down, bool maxed, const std::wstring &text,
                            HICON icon) {
        using namespace Gdiplus;
        if (capH <= 0) return;
        // (the accent setting read once a run -- HKCU\...\DWM ColorPrevalence / AccentColor, ABGR)
        static const DWORD kAccent = [] {
            DWORD prevalence = 0, accent = 0, sz = sizeof(DWORD);
            HKEY k = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\DWM", 0, KEY_READ, &k) != ERROR_SUCCESS) return DWORD(0);
            RegQueryValueExW(k, L"ColorPrevalence", nullptr, nullptr, reinterpret_cast<BYTE *>(&prevalence), &sz);
            sz = sizeof(DWORD);
            const bool ok = prevalence == 1 && RegQueryValueExW(k, L"AccentColor", nullptr, nullptr, reinterpret_cast<BYTE *>(&accent), &sz) == ERROR_SUCCESS;
            RegCloseKey(k);
            return ok ? (accent | 0xFF000000u) : DWORD(0);
        }();
        const DWORD accent = kAccent;
        Color bg = accent ? Color(255, BYTE(accent & 0xFF), BYTE((accent >> 8) & 0xFF), BYTE((accent >> 16) & 0xFF))
                          : Color(255, 255, 255, 255);
        const float lum = 0.299f * bg.GetR() + 0.587f * bg.GetG() + 0.114f * bg.GetB();
        const bool darkBg = lum < 140.0f;
        const Color fg = darkBg ? Color(255, 255, 255, 255) : Color(255, 0, 0, 0);
        Graphics g(dc);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
        SolidBrush bgBr(bg);
        g.FillRectangle(&bgBr, 0, 0, W, capH);
        // the buttons
        const int bw = int(std::lround(46.0f * s));
        static const wchar_t kGlyph[4] = {0xE921, 0xE922, 0xE923, 0xE8BB};   // minimise, maximise, restore, close
        FontFamily fluent(L"Segoe Fluent Icons");
        FontFamily mdl2(L"Segoe MDL2 Assets");
        const FontFamily &ff = fluent.IsAvailable() ? fluent : mdl2;
        Font glyphF(&ff, 10.0f * s, FontStyleRegular, UnitPixel);
        StringFormat mid;
        mid.SetAlignment(StringAlignmentCenter);
        mid.SetLineAlignment(StringAlignmentCenter);
        for (int b = 0; b < 3; ++b) {
            const int x0 = W - (3 - b) * bw;
            Color gc = fg;
            if (b == hot || b == down) {
                Color hb = b == 2 ? (b == down ? Color(255, 200, 60, 46) : Color(255, 196, 43, 28))
                                  : darkBg ? Color(b == down ? 70 : 40, 255, 255, 255) : Color(b == down ? 40 : 24, 0, 0, 0);
                SolidBrush hbr(hb);
                g.FillRectangle(&hbr, x0, 0, bw, capH);
                if (b == 2) gc = Color(255, 255, 255, 255);
            }
            SolidBrush gbr(gc);
            const wchar_t ch[2] = {kGlyph[b == 0 ? 0 : b == 1 ? (maxed ? 2 : 1) : 3], 0};
            g.DrawString(ch, 1, &glyphF, RectF(float(x0), 0.0f, float(bw), float(capH)), &mid, &gbr);
        }
        // the icon and the title
        int tx = int(std::lround(10.0f * s));
        if (icon) {
            const int is = int(std::lround(16.0f * s));
            DrawIconEx(dc, tx, (capH - is) / 2, icon, is, is, 0, nullptr, DI_NORMAL);
            tx += is + int(std::lround(8.0f * s));
        }
        FontFamily ui(L"Segoe UI");
        Font textF(&ui, 12.0f * s, FontStyleRegular, UnitPixel);
        StringFormat left;
        left.SetLineAlignment(StringAlignmentCenter);
        left.SetTrimming(StringTrimmingEllipsisCharacter);
        left.SetFormatFlags(StringFormatFlagsNoWrap);
        SolidBrush tbr(fg);
        g.DrawString(text.c_str(), INT(text.size()), &textF, RectF(float(tx), 0.0f, float(std::max(0, W - 3 * bw - tx)), float(capH)),
                     &left, &tbr);
    }

  public:
    // ONE FRAME TO A PNG, WITH NO WINDOW -- how the screen is checked without
    // putting anything on anybody's desktop (tests/splash_probe.cpp).
    static bool renderPreview(const std::string &dir, const std::string &outPng, int W, int H, double t,
                              float shown, const std::string &word = {}) {
        using namespace Gdiplus;
        GdiplusStartupInput gsi;
        ULONG_PTR tok = 0;
        if (GdiplusStartup(&tok, &gsi, nullptr) != Ok) return false;
        bool ok = false;
        {
            Scene sc;
            if (buildScene(dir, W, H, &sc)) {
                // (the voxels in the room as the live screen has them t seconds in -- barAdvance from the start)
                if (sc.bar.ok) {
                    sc.barCursor = 0.0f;
                    barAdvance(sc, float(t), shown, false, false);
                }
                drawFrame(sc, t, shown, -1, word);
                if (const char *cs = std::getenv("V2_SPLASH_CAPTION")) {
                    const float s = std::max(1.0f, float(std::atof(cs)));
                    const int hot = std::getenv("V2_SPLASH_CAPTION_HOT") ? std::atoi(std::getenv("V2_SPLASH_CAPTION_HOT")) : -1;
                    HICON ic = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                             int(16 * s), int(16 * s), 0));
                    drawCaption(sc.frame.dc, W, int(std::lround(31.0f * s)), s, hot, -1, false, L"voxelbit v1.9", ic);
                    if (ic) DestroyIcon(ic);
                }
                Bitmap out(sc.frame.bmp, nullptr);
                UINT num = 0, size = 0;
                GetImageEncodersSize(&num, &size);
                std::vector<BYTE> buf(size);
                ImageCodecInfo *codecs = reinterpret_cast<ImageCodecInfo *>(buf.data());
                GetImageEncoders(num, size, codecs);
                for (UINT k = 0; k < num; ++k)
                    if (std::wstring(codecs[k].MimeType) == L"image/png") {
                        const std::wstring w = std::filesystem::path(outPng).wstring();
                        ok = out.Save(w.c_str(), &codecs[k].Clsid, nullptr) == Ok;
                        break;
                    }
            }
            freeScene(&sc);
        }
        GdiplusShutdown(tok);
        return ok;
    }

    // ...AND n FRAMES IN A ROW, timed (the probe's "bench"): what one frame of the live screen costs, ms
    static double benchFrames(const std::string &dir, int W, int H, int n) {
        Gdiplus::GdiplusStartupInput gsi;
        ULONG_PTR tok = 0;
        if (Gdiplus::GdiplusStartup(&tok, &gsi, nullptr) != Gdiplus::Ok) return -1.0;
        double ms = -1.0;
        {
            Scene sc;
            if (buildScene(dir, W, H, &sc)) {
                const auto t0 = std::chrono::steady_clock::now();
                // (the voxels in the room stepped a frame of their take a frame -- V2_BENCH_BAR0 = from which; the fall from 0)
                const int bar0 = std::getenv("V2_BENCH_BAR0") ? std::atoi(std::getenv("V2_BENCH_BAR0")) : 0;
                double worst = 0.0, dec = 0.0;
                for (int i = 0; i < n; ++i) {
                    const auto f0 = std::chrono::steady_clock::now();
                    if (sc.bar.ok) {   // (its tiles decoded first, timed apart -- drawFrame then finds them decoded)
                        sc.barCursor = float((bar0 + i) % sc.bar.n);
                        barFrame(sc.bar, int(sc.barCursor));
                        dec += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - f0).count();
                    }
                    drawFrame(sc, 3.0 + double(i) / 30.0, float(i) / float(std::max(n, 1)));
                    worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - f0).count());
                }
                std::printf("(slowest frame %.2f ms; the voxels' tiles decoded %.2f ms a frame)\n", worst, dec / double(std::max(n, 1)));
                ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / double(std::max(n, 1));
            }
            freeScene(&sc);
        }
        Gdiplus::GdiplusShutdown(tok);
        return ms;
    }

  private:
    // THE LIVE SCREEN'S WORKERS: the decoder ahead (the reader handed to it) and the upscale's standing pool
    static void startLive(Scene &sc) {
        if (sc.video) sc.feed = std::make_unique<SplashVideoFeed>(std::move(sc.video), sc.videoLoopFrom);
        if (!sc.pool) sc.pool = std::make_unique<SplashRowPool>(int(std::max(1u, std::min(8u, std::thread::hardware_concurrency()))));
    }

    void run() {
        // A MENU THAT GOES WITHOUT A CLICK (its window never came up, a dialog took over) LETS THE LEVEL GO -- the
        // launcher's own V2_LEVEL_VOX -- rather than leave the game waiting on a screen nobody can see
        struct MenuRelease {
            ~MenuRelease() {
                if (mapchoice::waiting()) mapchoice::cancel();
                menu_ = false;
            }
        } menuRelease;
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);   // (the load holds every core)
        // PHYSICAL PIXELS: an unaware thread would get a scaled-down screen and
        // a blurry upscaled window on a 150% display.
        SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        Gdiplus::GdiplusStartupInput gsi;
        ULONG_PTR tok = 0;
        if (Gdiplus::GdiplusStartup(&tok, &gsi, nullptr) != Gdiplus::Ok) return;
        {
            Scene sc;
            const int SW = GetSystemMetrics(SM_CXSCREEN), SH = GetSystemMetrics(SM_CYSCREEN);
            // WINDOWED: the game's size, centred, until the game's window is
            // there to follow. The picture is re-cropped from its middle at
            // whatever size that turns out to be -- see buildScene's COVER.
            int W = windowed_ ? std::min(winW_, SW) : SW;
            int H = windowed_ ? std::min(winH_, SH) : SH;
            // IN THE MIDDLE OF THE SCREEN, and it stays there (user 2026-09-29:
            // "it should fit the middle of my screen like it has been"). It
            // opened on the game's SAVED frame for one build and landed off to
            // one side wherever the window was last left; the jump it was
            // meant to fix is fixed by the loop instead -- it does not follow
            // a game window nobody can see.
            int X = windowed_ ? (SW - W) / 2 : 0, Y = windowed_ ? (SH - H) / 2 : 0;
            // ...BUT AT THE HEIGHT THE GAME WILL BE (user 2026-10-15: "when you open up the application, the loading
            // screen is positioned to far down on the screen"): the game opens on its SAVED frame
            // (%LOCALAPPDATA%\voxelbit-window.txt, "v2 left top w h" -- ForestApp::restoreWindowPlacement), which sits
            // near the top of the screen, its picture under the caption -- the middle of the screen was ~15 px under
            // it. Where that frame is over the middle (as it is unless the window was dragged aside -- the 09-29 rule
            // above), the screen takes its picture's place: the caption's height down from its top.
            if (windowed_)
                if (const char *base = std::getenv("LOCALAPPDATA")) {
                    std::FILE *f = nullptr;
                    if (fopen_s(&f, (std::string(base) + "\\voxelbit-window.txt").c_str(), "rb") == 0 && f) {
                        int ver = 0;
                        long l = 0, t = 0, w = 0, h = 0;
                        // THE GAME'S WHOLE FRAME, CAPTION AND ALL (user 2026-10-26: "can you adjust the loading screen box to
                        // fit in the same dimensions as the game. with the same rounded corners as the game?"): the saved
                        // frame is the window's visible one (DWM's extended frame bounds -- restoreWindowPlacement), and
                        // the loading screen now IS that box, not the picture under its caption
                        if (std::fscanf(f, "v%d %ld %ld %ld %ld", &ver, &l, &t, &w, &h) == 5 && ver == 2 && w >= 320 &&
                            h >= 200 && w <= SW && t >= 0 && t + h <= SH)
                            X = int(l), Y = int(t), W = int(w), H = int(h);
                        std::fclose(f);
                    }
                }
            if (W > 0 && H > 0 && buildScene(dir_, W, H, &sc)) {
                startLive(sc);
                runWindow(sc, X, Y);
            }
            freeScene(&sc);
        }
        Gdiplus::GdiplusShutdown(tok);
    }

    // DWM, LOOKED UP (dwmapi is not linked by the game nor by the launcher, which both compile this): a window's visible
    // frame, and Windows 11's own rounded corners asked for -- the corners the game's captioned window has (a popup like
    // this one gets square ones unless it asks)
    static bool frameBounds(HWND w, RECT *r) {
        using Fn = HRESULT(WINAPI *)(HWND, DWORD, PVOID, DWORD);
        static const Fn get = reinterpret_cast<Fn>(GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmGetWindowAttribute"));
        return get && SUCCEEDED(get(w, 9 /*DWMWA_EXTENDED_FRAME_BOUNDS*/, r, sizeof(RECT))) && r->right > r->left;
    }
    static void roundLikeAWindow(HWND w) {
        using Fn = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
        static const Fn set = reinterpret_cast<Fn>(GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmSetWindowAttribute"));
        const int round = 2;   // DWMWCP_ROUND
        if (set) set(w, 33 /*DWMWA_WINDOW_CORNER_PREFERENCE*/, &round, sizeof(round));
    }

    // THE GAME'S OWN WINDOW, once Falcor has made it: a visible top-level
    // window of this process that is not the splash and has a caption.
    static HWND findGame(HWND self) {
        struct Q {
            HWND self, found;
            DWORD pid;
        } q{self, nullptr, GetCurrentProcessId()};
        EnumWindows(
            [](HWND w, LPARAM lp) -> BOOL {
                Q &qq = *reinterpret_cast<Q *>(lp);
                DWORD pid = 0;
                GetWindowThreadProcessId(w, &pid);
                if (pid != qq.pid || w == qq.self) return TRUE;
                // FALCOR'S WINDOW IS GLFW'S, AND IT IS HIDDEN WHILE THE GAME
                // LOADS (FALCOR_WINDOW_START_HIDDEN -- see main.cpp): found by
                // its class, visible or not, so the splash already sits where
                // the game will be when it is shown. Anything else has to be a
                // visible window with a caption.
                // ...AND NOT GLFW'S HELPER, which is the same class: a hidden,
                // captionless window a few pixels across at 0,0. The splash
                // followed THAT for a frame at 1.65 s (splash.log, user
                // 2026-09-28: "the screen still dissapears very briefly at the
                // start") and shrank to 232 x 64 in the corner. The game's own
                // window has a caption and a real size, hidden or not.
                char cls[32] = {};
                GetClassNameA(w, cls, int(sizeof(cls)));
                if (std::string(cls) == "GLFW30") {
                    RECT cr = {};
                    GetClientRect(w, &cr);
                    const bool captioned = (GetWindowLongW(w, GWL_STYLE) & WS_CAPTION) == WS_CAPTION;
                    if (captioned && cr.right - cr.left >= 320 && cr.bottom - cr.top >= 200) {
                        qq.found = w;
                        return FALSE;
                    }
                    return TRUE;
                }
                if (!IsWindowVisible(w)) return TRUE;
                if ((GetWindowLongW(w, GWL_STYLE) & WS_CAPTION) != WS_CAPTION) return TRUE;
                qq.found = w;
                return FALSE;
            },
            reinterpret_cast<LPARAM>(&q));
        return q.found;
    }

  private:
    // THE TOP BAR'S MESSAGES (the splash's own thread pumps them -- the loop below): the bar drags the box (HTCAPTION),
    // the buttons are client area, a click acted on by the loop (capAct_); a double click on the bar maximises
    int capButton(int x, int y) const {
        if (capH_ <= 0 || y < 0 || y >= capH_) return -1;
        RECT rc;
        GetClientRect(hwnd_, &rc);
        const int bw = int(std::lround(46.0f * capS_));
        const int b = 2 - (rc.right - 1 - x) / std::max(1, bw);
        return x >= rc.right - 3 * bw && b >= 0 && b <= 2 ? b : -1;
    }
    static LRESULT CALLBACK wndProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
        Splash *self = reinterpret_cast<Splash *>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (!self) return DefWindowProcW(h, m, wp, lp);
        // THE MAIN MENU'S BUTTONS FIRST (menu_): hovered, held, clicked -- the click acted on by the loop (menuAct_), as
        // the top bar's are; a press that is not on a button goes on to the top bar
        // THE SITE'S WINDOW FOLLOWS OURS (maximised, restored): under the top bar, the rest of the client area -- Chromium
        // takes its own mouse and keys (menuWebStep)
        if (menu_ && m == WM_SIZE) {
            if (HWND c = GetWindow(h, GW_CHILD))
                SetWindowPos(c, nullptr, 0, webTop_, LOWORD(lp), std::max(1, int(HIWORD(lp)) - webTop_),
                             SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        }
        if (menu_) {
            switch (m) {
            case WM_SETCURSOR:
                if (LOWORD(lp) == HTCLIENT && menuHot_ >= 0) {
                    SetCursor(LoadCursor(nullptr, IDC_HAND));
                    return TRUE;
                }
                break;
            case WM_MOUSEMOVE: {
                const int b = menuHit(h, short(LOWORD(lp)), short(HIWORD(lp)));
                if (b != menuHot_) {
                    menuHot_ = b;
                    TRACKMOUSEEVENT te = {sizeof(te), TME_LEAVE, h, 0};
                    TrackMouseEvent(&te);
                }
                break;   // (and the top bar's own hover below)
            }
            case WM_MOUSELEAVE:
                menuHot_ = -1;
                break;
            case WM_LBUTTONDOWN: {
                const int b = menuHit(h, short(LOWORD(lp)), short(HIWORD(lp)));
                if (b >= 0) {
                    menuDown_ = b;
                    SetCapture(h);
                    return 0;
                }
                break;
            }
            case WM_LBUTTONUP:
                if (menuDown_ >= 0) {
                    const int b = menuHit(h, short(LOWORD(lp)), short(HIWORD(lp)));
                    ReleaseCapture();
                    if (b == menuDown_) menuAct_ = b;
                    menuDown_ = -1;
                    return 0;
                }
                break;
            }
        }
        if (self->capH_ <= 0) return DefWindowProcW(h, m, wp, lp);
        switch (m) {
        case WM_NCHITTEST: {
            POINT p = {short(LOWORD(lp)), short(HIWORD(lp))};
            ScreenToClient(h, &p);
            if (p.y >= 0 && p.y < self->capH_ && self->capButton(p.x, p.y) < 0 && !self->capMaxed_) return HTCAPTION;
            return HTCLIENT;
        }
        case WM_MOUSEMOVE: {
            const int b = self->capButton(short(LOWORD(lp)), short(HIWORD(lp)));
            if (b != self->capHot_) {
                self->capHot_ = b;
                TRACKMOUSEEVENT te = {sizeof(te), TME_LEAVE, h, 0};
                TrackMouseEvent(&te);
            }
            return 0;
        }
        case WM_MOUSELEAVE: case WM_NCMOUSEMOVE: case WM_NCMOUSELEAVE:
            self->capHot_ = -1;
            break;
        case WM_LBUTTONDOWN:
            self->capDown_ = self->capButton(short(LOWORD(lp)), short(HIWORD(lp)));
            if (self->capDown_ >= 0) SetCapture(h);
            return 0;
        case WM_LBUTTONUP: {
            const int b = self->capButton(short(LOWORD(lp)), short(HIWORD(lp)));
            if (self->capDown_ >= 0) ReleaseCapture();
            if (b >= 0 && b == self->capDown_) self->capAct_ = b;
            self->capDown_ = -1;
            return 0;
        }
        case WM_NCLBUTTONDBLCLK:
            if (wp == HTCAPTION) { self->capAct_ = 1; return 0; }
            break;
        case WM_EXITSIZEMOVE:
            self->capMoved_ = true;
            break;
        case WM_SYSCOMMAND:   // (the taskbar's own restore once it is minimised -- see the minimise below)
            break;
        }
        return DefWindowProcW(h, m, wp, lp);
    }
    HWND hwnd_ = nullptr;

    // the box to a new frame: the picture re-cropped at its size (buildScene's COVER), the window moved
    bool capPlace(Scene &sc, HWND hwnd, const RECT &r, int *curX, int *curY) {
        const int w = r.right - r.left, h = r.bottom - r.top;
        if (w < 320 || h < 200) return true;
        if (w != sc.W || h != sc.H) {
            freeScene(&sc);
            if (!buildScene(dir_, w, h, &sc)) return false;
            startLive(sc);
        }
        SetWindowPos(hwnd, nullptr, r.left, r.top, w, h, SWP_NOACTIVATE | SWP_NOZORDER);
        *curX = r.left, *curY = r.top;
        return true;
    }

    // THE SCRIPT PUT INTO THE SITE (each time a load of it ends, and every 2 s while the menu is up -- it is idempotent):
    // the menu's buttons into the home row under the apple, dressed as the site's own pill (.btn.led -- Jost caps, the dark
    // glass, white on hover) with the LED round each drawn by the site's colours and comet; the page's own pills in that row
    // hidden; the sign-up the site opens over its home for a signed-out visitor kept shut unless DEVELOPER / SOCIAL is
    // clicked (they open their rooms through it). A click sets the page's title "vbmenu:<label>", read by menuWebStep.
    static std::string menuScript() {
        std::string items = "[";
        for (size_t i = 0; i < menuItems_.size(); ++i) {
            std::string l;
            for (char ch : menuItems_[i].label)
                if (std::isalnum(static_cast<unsigned char>(ch)) || ch == ' ') l += ch;
            items += (i ? "," : "") + std::string("\"") + l + "\"";
        }
        items += "]";
        return "(function(){var ITEMS=" + items + ";" + R"JS(
var R=document.documentElement;
if(!document.getElementById('vbMenuCss')){var st=document.createElement('style');st.id='vbMenuCss';
 st.textContent='html .slide[data-fruit="apple"] .under{display:flex !important;opacity:1 !important;visibility:visible !important}'
 +'html .slide[data-fruit="apple"] .under>:not(.vb-menu){display:none !important}'
 +'.vb-menu.btn.led{align-self:center;transition:translate .15s,color .15s,background .15s}'
 +'.vb-menu.btn.led:hover{background:#fff;color:#000}'
 +'.vb-menu>canvas.vb-led{position:absolute;pointer-events:none}';
 (document.head||R).appendChild(st);}
var u=document.querySelector('.slide[data-fruit="apple"] .under');
if(u&&!u.querySelector('.vb-menu')){ITEMS.forEach(function(name,k){var a=document.createElement('a');
 a.className='btn led vb-menu';a.href='#';a.textContent=name;a.vbPhase=0.33*k;
 a.addEventListener('click',function(e){e.preventDefault();e.stopPropagation();document.title='vbmenu:'+name.toLowerCase();});
 var c=document.createElement('canvas');c.className='vb-led';a.appendChild(c);a.vbC=c;u.appendChild(a);});}
if(!window.vbMenuNav)R.classList.remove('vb-homeinside');
if(!window.vbMenuWatch){window.vbMenuWatch=new MutationObserver(function(){if(!window.vbMenuNav&&R.classList.contains('vb-homeinside'))R.classList.remove('vb-homeinside');});
 window.vbMenuWatch.observe(R,{attributes:true,attributeFilter:['class']});
 document.addEventListener('click',function(e){var n=e.target&&e.target.closest&&e.target.closest('.vb-devnav a');
  if(n){window.vbMenuNav=!/home/i.test(n.textContent);if(!window.vbMenuNav)setTimeout(function(){R.classList.remove('vb-homeinside');},0);}},true);}
if(!window.vbMenuLed){window.vbMenuLed=1;
 var S=[[70,150,255],[170,110,255],[255,80,150],[255,170,70]];
 function ss(t){t=t<0?0:t>1?1:t;return t*t*(3-2*t);}
 function col(f,hot){var p=(f-Math.floor(f))*4,i0=Math.floor(p)%4,i1=(i0+1)%4,t=ss(p-Math.floor(p)),o=[];
  for(var i=0;i<3;i++){var v=S[i0][i]+(S[i1][i]-S[i0][i])*t;v+=(255-v)*0.25;v+=(255-v)*hot;o.push(Math.round(v));}return o;}
 function draw(a,now){var r=a.getBoundingClientRect(),d=window.devicePixelRatio||1,w=r.width,h=r.height;if(w<2||h<2)return;
  var BW=50*1.1/15,PAD=Math.ceil(BW*4+4),c=a.vbC;
  if(c.vbW!==w||c.vbH!==h||c.vbD!==d){c.width=Math.ceil((w+2*PAD)*d);c.height=Math.ceil((h+2*PAD)*d);
   c.style.width=(w+2*PAD)+'px';c.style.height=(h+2*PAD)+'px';c.style.left=-PAD+'px';c.style.top=-PAD+'px';c.vbW=w;c.vbH=h;c.vbD=d;}
  var g=c.getContext('2d');g.setTransform(d,0,0,d,0,0);g.clearRect(0,0,w+2*PAD,h+2*PAD);
  var Rr=h/2,Rc=Rr-BW/2,sw=Math.max(0,w-h),L=2*sw+2*Math.PI*Rc,head=(now/3000+a.vbPhase)%1,flow=now/4000,N=Math.max(90,Math.round(L/2));
  function pt(f){var s=f*L;if(s<sw)return[Rr+s,Rr-Rc];s-=sw;if(s<Math.PI*Rc){var q=-Math.PI/2+s/Rc;return[Rr+sw+Rc*Math.cos(q),Rr+Rc*Math.sin(q)];}
   s-=Math.PI*Rc;if(s<sw)return[Rr+sw-s,Rr+Rc];s-=sw;var q2=Math.PI/2+s/Rc;return[Rr+Rc*Math.cos(q2),Rr+Rc*Math.sin(q2)];}
  g.lineCap='butt';
  for(var k=0;k<N;k++){var f0=k/N,b=head-f0;b-=Math.floor(b);
   var lit=b>0.97?ss((b-0.97)/0.03):b<0.4?ss(1-b/0.4):0;if(lit<=0)continue;
   var hot=b<0.06?0.55*(1-b/0.06):b>0.97?0.55*(b-0.97)/0.03:0,cc=col(f0+flow,hot),p0=pt(f0),p1=pt(Math.min(1,(k+1.15)/N)),rgb=cc[0]+','+cc[1]+','+cc[2];
   g.beginPath();g.moveTo(PAD+p0[0],PAD+p0[1]);g.lineTo(PAD+p1[0],PAD+p1[1]);
   g.lineWidth=BW*3.5;g.strokeStyle='rgba('+rgb+','+(0.16*lit)+')';g.stroke();
   g.lineWidth=BW;g.strokeStyle='rgba('+rgb+','+lit+')';g.stroke();}}
 (function tick(now){document.querySelectorAll('.vb-menu').forEach(function(a){draw(a,now);});requestAnimationFrame(tick);})(performance.now());}
})();)JS";
    }

    // THE SITE, A TICK OF IT (menuWeb_, the splash's thread): opened the first time as a CHILD WINDOW of the loading screen
    // under its top bar, hidden (user 2026-12-18: "when launching the main menu, its very laggy" -- it was drawn off screen,
    // each frame read back off the GPU and copied four times on its way to the window; now Chromium composites its own
    // window on the GPU and takes the mouse, the keys and its cursor itself); the script in after each load and every 2 s;
    // shown once the script is in; a button's click off its title into menuAct_ (as the drawn menu's). No panel from
    // main.cpp in 8 s, or no page 15 s after it opened: the drawn menu (webGaveUp_) -- the page still takes over if it comes.
    void menuWebStep(Scene &sc) {
        static bool opened = false, injected = false;
        static double openAt = 0.0, injectAt = -10.0, firstInject = 0.0;
        const double since = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0_).count();
        WebPanel *w = menuWeb_.load();
        if (!w) {
            if (menuWebState_.load() < 0 || since > 8.0) webGaveUp_ = true;
            return;
        }
        if (!opened) {
            const char *u = std::getenv("V2_MENU_URL");
            RECT rc;
            GetClientRect(hwnd_, &rc);
            w->openChild(hwnd_, u && *u ? u : "https://voxelbit.net/", 0, webTop_, rc.right - rc.left,
                         std::max(1, int(rc.bottom - rc.top) - webTop_));
            opened = true;
            openAt = since;
            std::printf("v2: main menu: the site in Chromium (%s)\n", u && *u ? u : "https://voxelbit.net/");
            std::fflush(stdout);
        }
        if (!w->hasBrowser()) {
            if (since - openAt > 15.0) webGaveUp_ = true;
            return;
        }
        if (!w->loading() && since - injectAt > 2.0) {
            w->exec(menuScript());
            if (!injected) firstInject = since;
            injected = true;
            injectAt = since;
        }
        if (!webShown_ && injected && since - firstInject > 0.4) {
            if (HWND c = GetWindow(hwnd_, GW_CHILD)) {
                ShowWindowAsync(c, SW_SHOW);
                webShown_ = true;
                std::printf("v2: main menu: the site is up (%.1f s in)\n", since);
                std::fflush(stdout);
            }
        }
        if (since - openAt > 15.0 && !webShown_) webGaveUp_ = true;
        (void)sc;
        const std::string ti = w->title();
        if (ti.rfind("vbmenu:", 0) == 0) {
            const std::string name = ti.substr(7);
            w->exec("document.title='voxelbit';");
            for (size_t i = 0; i < menuItems_.size(); ++i) {
                std::string l;
                for (char ch : menuItems_[i].label)
                    if (std::isalnum(static_cast<unsigned char>(ch)) || ch == ' ') l += char(std::tolower(static_cast<unsigned char>(ch)));
                if (l == name) menuAct_ = int(i);
            }
        }
    }

    void runWindow(Scene &sc, int X, int Y) {
        WNDCLASSW wc = {};
        wc.lpfnWndProc = wndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"voxelbitSplash";
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        RegisterClassW(&wc);
        // FULLSCREEN IS TOPMOST (Falcor's black window comes up under it);
        // WINDOWED IS NOT -- once the game's window is up it keeps itself directly
        // above that one in the z-order, and below everything else on the
        // desktop. (NOT by ownership -- see the note in the loop.)
        // A TASKBAR BUTTON FROM THE START (user 2026-11-06: "the loading screen for the .bat files dont have a window in
        // the taskbar when they should"): an APP window, not a tool window -- a tool window never has a button, and this
        // one only took one when minimised from its own top bar. Still NOACTIVATE: it does not take the focus.
        // (the main menu takes the keys -- the site's sign-in fields: it can be made the active window then)
        const DWORD ex = (windowed_ ? 0 : WS_EX_TOPMOST) | WS_EX_APPWINDOW | (menu_ ? 0 : WS_EX_NOACTIVATE);
        // (WS_CLIPCHILDREN with the menu: the site is a child window over it -- see menuWebStep -- never painted over)
        HWND hwnd = CreateWindowExW(ex, wc.lpszClassName, L"voxelbit", WS_POPUP | (menu_ ? WS_CLIPCHILDREN : 0), X, Y, sc.W, sc.H, nullptr,
                                    nullptr, wc.hInstance, nullptr);
        if (!hwnd) return;
        // DOCKED, NEVER SEEN (user 2026-12-18: "when the loading screen starts, theres errors"): started by the voxelbit window
        // (VOXELBIT_EMBED -- see app_window.cpp, DOCKED IN THE VOXELBIT WINDOW), the load is drawn by the window's own Home
        // panel, and this window was only ever veiled there -- but the veil comes from another process, after Windows tells
        // it the window is up, and the window was on screen for a few frames first (a white top bar and a ghost of the
        // panel above it). So docked it is made veiled: layered, clicks through, no taskbar button, nothing of it drawn
        {
            const char *em = std::getenv("VOXELBIT_EMBED");
            if (em && *em && *em != '0') {
                const LONG_PTR exs = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
                SetWindowLongPtrW(hwnd, GWL_EXSTYLE, (exs | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW) & ~LONG_PTR(WS_EX_APPWINDOW));
                SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA);
            }
        }
        if (windowed_) roundLikeAWindow(hwnd);   // (the game's window's corners -- full screen has none)
        // THE TOP BAR (windowed only): the game caption's height at this monitor's scale -- caption + sizing frame +
        // padding, what a captioned window's client area starts under (re-measured off the game's window once it is
        // there); the game's icon (the exe's resource 1, game/logo.ico) and title
        hwnd_ = hwnd;
        {   // (the main menu's CSS px, as a browser's on this monitor)
            const UINT mdpi = GetDpiForWindow(hwnd);
            menuU_ = float(mdpi ? mdpi : 96) / 96.0f;
        }
        if (windowed_) {
            const UINT dpi = GetDpiForWindow(hwnd);
            capS_ = float(dpi ? dpi : 96) / 96.0f;
            capH_ = GetSystemMetricsForDpi(SM_CYCAPTION, dpi) + GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) +
                    GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
            capIcon_ = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                     int(std::lround(16.0f * capS_)), int(std::lround(16.0f * capS_)), 0));
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        }
        if (menu_) SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));   // (the menu's clicks, full screen too)
        webTop_ = windowed_ ? std::max(0, capH_) : 0;   // (the site under the top bar, not behind it)
        // ...and the button wears the game's name and icon (the exe's resource 1, game/logo.ico)
        {
            SetWindowTextW(hwnd, capText_.c_str());
            const HICON big = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                            GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), 0));
            const HICON smallIco = capIcon_ ? capIcon_
                                            : static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                                            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
            if (big) SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(big));
            if (smallIco) SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(smallIco));
        }
        // THE HANDOVER ON THE FRAME (user 2026-10-26: "the spinning apple on the loading screen glitched out in the
        // beggining of the load"): the pre-launch screen goes the moment this window is VISIBLE (otherSplashUp), and this
        // one used to come up at once on its poster (frame 0) while its decoder sought the frame it carries on from -- the
        // apple snapped to the poster's turn and back. So it stays hidden until the frame the pre-launch screen will be on
        // kLeadS from now is decoded, then until that screen's clock reaches it, and comes up ON it (handoverSeq_); never
        // more than kMaxWaitS, so a slow decoder only shows the old way
        if (!pre_ && sc.feed && videoOffsetS_ > 0.0) {
            constexpr double kLeadS = 0.4, kMaxWaitS = 2.0;
            const double fpsH = std::clamp(sc.feed->fps(), 24.0, 240.0);
            const auto w0 = std::chrono::steady_clock::now();
            auto clockSeq = [&] {   // the pre-launch screen's frame now, by its clock
                return (videoOffsetS_ + std::chrono::duration<double>(std::chrono::steady_clock::now() - t0_).count()) * fpsH;
            };
            auto waited = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - w0).count(); };
            int64_t target = int64_t(clockSeq() + kLeadS * fpsH);
            while (!sc.feed->ready(target) && waited() < kMaxWaitS) {
                if (clockSeq() >= double(target)) target = int64_t(clockSeq() + kLeadS * fpsH);   // (it slipped past: further on)
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
            }
            while (clockSeq() < double(target) && waited() < kMaxWaitS) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            handoverSeq_ = target;
        }
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        int curX = X, curY = Y;
        bool hidden = false;
        bool topmost = !windowed_;
        HWND prevFg = GetForegroundWindow();   // see TOPMOST FOR THE WHOLE LOAD
        bool userAway = false;
        // WHAT IT SAW, twice a second -- %TEMP%/voxelbit-cache/splash.log,
        // rewritten every launch. A loading screen misbehaves on somebody's
        // desktop, where nothing else can watch it; this is the witness.
        std::FILE *log = nullptr;
        {
            std::error_code lec;
            std::filesystem::create_directories(cachePath().parent_path(), lec);
            if (_wfopen_s(&log, (cachePath().parent_path() / "splash.log").wstring().c_str(), L"w") != 0)
                log = nullptr;
        }
        double nextLog = 0.0;
        HWND lastFg = nullptr;   // ...and every change of foreground, the moment it happens
        int frames = 0;

        double lastS = 25.0, coldExtra = 25.0;
        int lastM = 40;
        lastLoad(&lastS, &lastM, &coldExtra);
        // ...LONGER WHEN THE SHADERS WILL COMPILE: the bar paces itself to the warm load plus what a cold one added
        const bool cold = !pre_ && shadersCold();
        const double expectS = lastS + (cold ? coldExtra : 0.0);
        const int marks0 = loadMarkCount().load();
        float shown = 0.0f;
        double doneAt = -1.0, marksDoneAt = -1.0;
        double loopAt = -1.0, loopPrev = 0.0;   // (loopBar: when the bar's cycles began, and where the last frame was in one)
        auto prev = std::chrono::steady_clock::now();
        // THE PACE: one picture a frame of the video (60 a second; 60 with the stills too), on a high-resolution
        // timer -- Sleep(16) on the default 15.6 ms timer slept 16..31 ms. Frame k at tick k; a late tick skips ahead.
        HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        if (!timer) timer = CreateWaitableTimerW(nullptr, TRUE, nullptr);
        const double fpsV = sc.feed ? std::clamp(sc.feed->fps(), 24.0, 240.0) : 60.0;
        const auto period = std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(1.0 / fpsV));
        const auto tick0 = std::chrono::steady_clock::now();
        // (the pre-launch screen's frames already shown -- or the frame the handover came up on, above)
        const int64_t seqBase = handoverSeq_ >= 0 ? handoverSeq_ : int64_t(videoOffsetS_ * fpsV);
        int64_t seq = seqBase - 1;
        int64_t tick = -1;   // the pace's own count (the picture's `seq` may hold on a tick -- see below)
        // the voxel tick (see the bar below): the whole .wav in memory, and the knob's voxel last heard
        std::vector<char> tickWav;
        {
            std::ifstream tf(std::filesystem::path(dir_) / "tick.wav", std::ios::binary);
            if (tf) tickWav.assign(std::istreambuf_iterator<char>(tf), std::istreambuf_iterator<char>());
        }
        int lastStop = barStop(0.0f);
        double menuS = 0.0;   // (how long the main menu was up -- see tl)
        for (;;) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (menu_) menuWebStep(sc);   // (the site, when the menu is it)
            // -- THE MAIN MENU'S CLICK: its map to the waiting level (mapchoice), the menu gone, the bar from here --------
            if (menu_ && menuAct_ >= 0) {
                if (WebPanel *w = menuWeb_.load()) {   // (the site stops -- its video, its sound -- and the splash is the picture again)
                    if (HWND c = GetWindow(hwnd, GW_CHILD)) ShowWindowAsync(c, SW_HIDE);
                    w->setAway(true);
                    w->close();
                }
                webShown_ = false;
                const int a = menuAct_;
                menuAct_ = -1;
                if (a < int(menuItems_.size())) {
                    std::printf("v2: main menu -- %s (%s%s%s)\n", menuItems_[size_t(a)].label.c_str(), menuItems_[size_t(a)].vox.c_str(),
                                menuItems_[size_t(a)].arrive.empty() ? "" : ", arriving at ", menuItems_[size_t(a)].arrive.c_str());
                    std::fflush(stdout);
                    // ANOTHER GAME, NOT A LEVEL ("@name" -- user 2026-12-18: the SANDBOX button = earth.bat's world, which no
                    // level swap can become): the name into the launcher's V2_MENU_NEXT file and this game gone at once, so
                    // the launcher starts that one (fps.bat: "@earth" -> earth.bat)
                    const std::string &to = menuItems_[size_t(a)].vox;
                    if (to.size() > 1 && to[0] == '@') {
                        const char *next = std::getenv("V2_MENU_NEXT");
                        if (next && *next) {
                            if (std::FILE *f = std::fopen(next, "wb")) {
                                std::fputs(to.c_str() + 1, f);
                                std::fclose(f);
                            }
                        }
                        std::fflush(nullptr);
                        TerminateProcess(GetCurrentProcess(), 0);
                    }
                    menu_ = false;
                    menuHot_ = menuDown_ = -1;
                    SetCursor(LoadCursor(nullptr, IDC_ARROW));
                    mapchoice::choose(menuItems_[size_t(a)]);
                }
            }
            // -- THE TOP BAR'S CLICKS AND DRAG ------------------------------------
            if (windowed_ && capH_ > 0) {
                const int act = capAct_;
                capAct_ = -1;
                if (act == 2) {   // CLOSE: the game, now -- nothing is saved during a load
                    ShowWindow(hwnd, SW_HIDE);
                    TerminateProcess(GetCurrentProcess(), 0);
                } else if (act == 0) {   // MINIMISE: to the taskbar (a tool window has no button: it takes one now)
                    LONG_PTR exs = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
                    exs = (exs & ~LONG_PTR(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) | WS_EX_APPWINDOW;
                    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exs);
                    SetWindowTextW(hwnd, capText_.c_str());
                    if (capIcon_) {
                        SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(capIcon_));
                        SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(capIcon_));
                    }
                    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE);
                    ShowWindow(hwnd, SW_MINIMIZE);
                    std::lock_guard<std::mutex> lk(placeMu_);
                    userMin_ = true;
                } else if (act == 1) {   // MAXIMISE / RESTORE: the monitor's work area, and back
                    RECT r;
                    if (!capMaxed_) {
                        GetWindowRect(hwnd, &capRestore_);
                        MONITORINFO mi = {sizeof(mi)};
                        GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
                        r = mi.rcWork;
                    } else {
                        r = capRestore_;
                    }
                    capMaxed_ = !capMaxed_;
                    using Fn = HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
                    static const Fn set = reinterpret_cast<Fn>(GetProcAddress(LoadLibraryW(L"dwmapi.dll"), "DwmSetWindowAttribute"));
                    const int corner = capMaxed_ ? 1 : 2;   // (DWMWCP_DONOTROUND maximised, as a maximised window's)
                    if (set) set(hwnd, 33, &corner, sizeof(corner));
                    if (!capPlace(sc, hwnd, r, &curX, &curY)) break;
                    std::lock_guard<std::mutex> lk(placeMu_);
                    userMaxed_ = capMaxed_;
                    if (!capMaxed_) userMoved_ = true, userFrame_ = r;
                }
                if (capMoved_) {   // DRAGGED BY ITS BAR: the game comes up there
                    capMoved_ = false;
                    RECT r;
                    GetWindowRect(hwnd, &r);
                    curX = r.left, curY = r.top;
                    std::lock_guard<std::mutex> lk(placeMu_);
                    userMoved_ = true, userFrame_ = r;
                }
                if (IsIconic(hwnd) == FALSE && userMin_) {   // (restored from the taskbar)
                    std::lock_guard<std::mutex> lk(placeMu_);
                    userMin_ = false;
                }
            }
            // A DIALOG OF OURS COMES FIRST: an error box raised during the load
            // would be under a topmost splash, and the load would look hung.
            {
                HWND fg = GetForegroundWindow();
                DWORD pid = 0;
                if (fg && fg != hwnd) GetWindowThreadProcessId(fg, &pid);
                char cls[16] = {};
                if (pid == GetCurrentProcessId() && GetClassNameA(fg, cls, int(sizeof(cls))) &&
                    std::string(cls) == "#32770")
                    break;
            }
            // -- WINDOWED: OVER THE GAME'S CLIENT AREA, WHEREVER IT IS ----------
            // Moved, resized (re-cropped at the new size), hidden while the
            // game is minimised.
            if (windowed_) {
                // -- TOPMOST WHILE THE GAME HAS THE FOCUS, AND ONLY THEN --------
                // The z-order slot below is the polite version; this is the one
                // that cannot lose. While any window of this process is in front
                // the splash is topmost, so nothing of the game's can come up
                // over it; the moment another program is in front it steps down
                // to an ordinary window, and does not cover that program.
                //
                // -- ...AND TOPMOST FOR THE WHOLE LOAD UNLESS THE USER LEAVES --
                // (user 2026-09-28: "the loading screen is still dissapearing
                // briefly".) splash.log: at 5.28 s the foreground went to Chrome
                // with nobody touching anything -- Windows handing the focus on
                // as the launcher's consoles came and went -- and Chrome came up
                // over the splash, which had stepped down because the foreground
                // was not ours. The splash never HAS the focus (it is
                // NOACTIVATE), so "ours" was the wrong test on its own. Now a
                // change of foreground is the USER'S only if a key or a click
                // came in the last kUserSwitchMs; only then does the splash step
                // down, and it goes back up when one of our windows is in front.
                {
                    HWND fg = GetForegroundWindow();
                    DWORD fpid = 0;
                    if (fg) GetWindowThreadProcessId(fg, &fpid);
                    const bool ours = fpid == GetCurrentProcessId();
                    if (fg != prevFg) {
                        prevFg = fg;
                        if (ours) {
                            userAway = false;
                        } else if (fg) {
                            LASTINPUTINFO li = {};
                            li.cbSize = sizeof(li);
                            const bool input = GetLastInputInfo(&li) &&
                                               GetTickCount() - li.dwTime < kUserSwitchMs;
                            userAway = input;
                        }
                    }
                    const bool want = !userAway;
                    // THE WINDOW'S OWN BIT, NOT A VARIABLE ABOUT IT -- the lie
                    // described below is exactly a variable that drifted.
                    topmost = (GetWindowLongW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
                    if (want != topmost) {
                        SetWindowPos(hwnd, want ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                        topmost = want;
                    }
                }
                // ONLY A GAME WINDOW YOU CAN SEE IS FOLLOWED -- it is hidden for
                // the whole load (FALCOR_WINDOW_START_HIDDEN) and gets moved
                // while hidden, and following it there was the jump. Nor once
                // the splash has been told to go.
                HWND game = done_ ? nullptr : findGame(hwnd);
                if (capH_ > 0 && game && !capMeasured_) {
                    RECT fr;
                    POINT o = {0, 0};
                    if (frameBounds(game, &fr) && ClientToScreen(game, &o) && o.y - fr.top >= 16 && o.y - fr.top <= 160) {
                        capH_ = o.y - fr.top;
                        wchar_t tt[256] = {};
                        if (InternalGetWindowText(game, tt, 255) > 0) capText_ = tt;
                        capMeasured_ = true;
                    }
                }
                // (once the player has moved, maximised or minimised the box by its bar, it stays where they put it)
                if (capH_ > 0 && (capMaxed_ || userMoved_ || IsIconic(hwnd))) game = nullptr;
                if (game && !IsWindowVisible(game) && !IsIconic(game)) game = nullptr;
                if (game) {
                    // NOT OWNED BY IT: making the game's window the owner ties
                    // this thread's input queue to the main thread's, which
                    // pumps nothing while it loads.
                    //
                    // AND NOT SLOTTED IN "JUST ABOVE IT" EITHER (user 2026-09-28:
                    // "nope the loading screen is still disspaering"). That was
                    // SetWindowPos(hwnd, <the window above the game>) -- and
                    // inserting a window after an ordinary window STRIPS ITS
                    // TOPMOST, silently: the splash went in under whatever was
                    // above the game (Chrome) while `topmost` still said true,
                    // and splash.log said "topmost" over a screen that was not.
                    // The game's window is hidden for the whole load now, so
                    // there is nothing to sit above; the topmost rule is all of it.
                    if (IsIconic(game)) {
                        if (!hidden) ShowWindow(hwnd, SW_HIDE);
                        hidden = true;
                    } else {
                        // ITS WHOLE VISIBLE FRAME, caption and all (the box -- see the saved frame above): DWM's extended
                        // frame bounds, which leave out Windows 11's invisible resize borders
                        RECT rc = {};
                        POINT o = {0, 0};
                        if (frameBounds(game, &rc)) {
                            o.x = rc.left, o.y = rc.top;
                        } else {
                            GetClientRect(game, &rc);
                            ClientToScreen(game, &o);
                        }
                        const int gw = rc.right - rc.left, gh = rc.bottom - rc.top;
                        if (gw >= 320 && gh >= 200) {   // never shrink to a stray
                            const bool resized = gw != sc.W || gh != sc.H;
                            if (resized) {
                                freeScene(&sc);
                                if (!buildScene(dir_, gw, gh, &sc)) break;
                                startLive(sc);
                            }
                            if (resized || hidden || o.x != curX || o.y != curY) {
                                SetWindowPos(hwnd, nullptr, o.x, o.y, gw, gh, SWP_NOACTIVATE | SWP_NOZORDER | SWP_SHOWWINDOW);
                                curX = o.x;
                                curY = o.y;
                                hidden = false;
                            }
                        }
                    }
                }
            }
            const auto now = std::chrono::steady_clock::now();
            const double t = std::chrono::duration<double>(now - t0_).count();
            const float dt = std::min(0.1f, std::chrono::duration<float>(now - prev).count());
            prev = now;
            // THE LOAD'S OWN CLOCK: the bar paces itself against the last load, and the time a player spent at the menu is
            // not load (nor is it remembered as load -- saveLoad below)
            if (menu_) menuS = t;
            const double tl = t - menuS;

            // WHERE THE BAR IS GOING -- see the note at the top.
            float target;
            if (done_) {
                if (doneAt < 0.0) {
                    doneAt = t;
                    // ONLY A REAL LOAD IS REMEMBERED (user 2026-10-14: "why does it hang on 96%"): the splash's own test
                    // (tests/splash_hang_probe.cpp, a fake 8 s load with no milestones) wrote 9 s here, so the next real
                    // launch ran to 96% in 9 s and sat there for the rest of its ~20. A game's load marks dozens.
                    const int marks = loadMarkCount().load() - marks0;
                    // (a cold launch keeps the warm time and learns what compiling added)
                    if (marks > 4) {
                        if (cold) saveLoad(lastS, lastM, std::clamp(tl - lastS, 5.0, 300.0));
                        else saveLoad(tl, marks, coldExtra);
                    }
                }
                target = 1.0f;
            } else if (loopBar_.load()) {
                // LOADING.BAT'S BAR, ROUND AND ROUND (user 2026-12-09: "just have the loading bar keep restarting when its
                // done loading"): the load is done (loopBar) -- from where the bar is, it fills, holds a moment full, and
                // starts again empty, a voxel every kLoopS / 10 s. V2_LOADING_LOOP_S = one fill, seconds (5).
                static const double kLoopS = [] {
                    const char *e = std::getenv("V2_LOADING_LOOP_S");
                    return e && std::atof(e) > 0.5 ? std::atof(e) : 5.0;
                }();
                constexpr double kHoldFullS = 0.6;
                if (loopAt < 0.0) loopAt = t - kLoopS * double(std::clamp(shown, 0.0f, 1.0f));
                const double ph = std::fmod(t - loopAt, kLoopS + kHoldFullS);
                if (ph < loopPrev) {   // a new cycle: empty again, the ticks from the start
                    shown = 0.0f;
                    if (!sc.bar.ok) lastStop = barStop(0.0f);   // (the voxels in the room tick by their own)
                }
                loopPrev = ph;
                target = float(std::min(1.0, ph / kLoopS));
            } else if (pre_ && extProgress_.load() >= 0.0f) {
                target = std::min(1.0f, extProgress_.load());   // (the launcher's download -- setProgress)
            } else if (pre_) {
                target = 0.02f * float(std::min(1.0, t / 20.0));   // (the build: the load's bar has not begun)
            } else {
                const float byMarks = std::min(1.0f, float(loadMarkCount().load() - marks0) / float(lastM));
                // THE MILESTONES CARRY IT TO 85%, WHATEVER THE CLOCK THINKS (the same report: a launch taken for a cold
                // one counted them at 29/127 of their worth -- every one of the load's steps done and the bar at a
                // quarter); past the last one it eases on over the world's settling (kBootSettleS, ~15 s) towards 97%
                const float est0 = std::max(float(tl / expectS), byMarks * 0.85f);
                if (byMarks >= 1.0f && marksDoneAt < 0.0) marksDoneAt = tl;
                const float est = marksDoneAt >= 0.0 ? std::max(est0, 0.85f + 0.12f * float(1.0 - std::exp(-(tl - marksDoneAt) / 6.0)))
                                                     : est0;
                // NEVER STANDING STILL: past nine tenths it eases on towards 99%, slower the longer it runs, rather than
                // stopping dead at 96% when this load is longer than the last
                target = est < 0.9f ? est : 0.9f + 0.09f * (1.0f - std::exp(-(est - 0.9f) * 4.0f));
            }
            if (menu_) target = 0.0f;   // (no bar under the menu: it starts with the load of the chosen map)
            shown += (target - shown) * std::min(1.0f, dt * (done_ ? 10.0f : 4.0f));
            if (!menu_) barAdvance(sc, dt, shown, done_.load(), loopBar_.load());   // (the voxels in the room -- barAdvance)

            {   // this tick's frame: the next one, or the clock's if the loop fell behind
                const int64_t byClock = int64_t(std::chrono::duration<double>(now - tick0).count() * fpsV);
                tick = std::max(tick + 1, byClock);
                // THE VIDEO NEVER RACES (user 2026-10-24: "the video seems to play extremely quickly"): it followed the
                // clock, and under a load holding every core its decoder fell seconds behind -- then, as the load eased,
                // decoded flat out and take() showed every frame it passed, the clip fast-forwarding to catch the
                // clock. Now the picture moves ONE frame a tick at most, and only onto a frame that is decoded: a
                // busy machine holds it a moment (slower), it is never sped up. The stills keep the clock.
                if (!sc.feed) seq = std::max(seq + 1, seqBase + byClock);
                else if (seq < seqBase || sc.feed->ready(seq + 1)) seq = std::max(seq + 1, seqBase);
            }
            {
                std::string word;
                {
                    std::lock_guard<std::mutex> lk(wordMu_);
                    word = word_;
                }
                drawFrame(sc, t, shown, seq, word);
                if (windowed_ && capH_ > 0) drawCaption(sc.frame.dc, sc.W, capH_, capS_, capHot_, capDown_, capMaxed_, capText_, capIcon_);
            }
            // A TICK FOR EVERY VOXEL THE BAR GAINS (user 2026-10-26: "play a sound effect everytime the progress bar
            // moves a voxel? play the same sound as when switching between items in the inventory and crafting menus"):
            // ToolSounds::uiHover's ui.mp4 at its level, as tick.wav beside the video -- through winmm, the game's own
            // audio is not up yet. Async: the next voxel's cuts the last off, as one voice does
            // (V2_SPLASH_MUTE=1: no tick -- loading.bat, user 2026-12-09: "turn off the volume of the loading screen for now.
            //  only on loading.bat")
            // ...OFF FOR EVERYONE (user 2026-12-18: "remove the 8 bit sounds when the loading screen fills up the voxels"): the
            // voxels fill in silence; V2_SPLASH_TICK=1 brings the tick back (the code and tick.wav kept)
            static const bool kSplashMute = [] { const char *t = std::getenv("V2_SPLASH_TICK"); return !(t && *t == '1'); }();
            {   // (the voxels in the room: a tick as each lights -- and from none again when the loop starts over)
                // (the voxels in the room: as each takes its colour with the load -- 2026-12-09; barLitAt was the take's own)
                const int stop = sc.bar.ok ? std::min(10, int(std::clamp(shown, 0.0f, 1.0f) * 10.0f + 1e-4f)) : barStop(shown);
                if (sc.bar.ok && stop < lastStop) lastStop = stop;
                // (VOXELBIT_HUSH=1: none until the voxelbit window's Arcade click -- platform/hush.h)
                if (stop > lastStop && !tickWav.empty() && !kSplashMute && !hush::on())
                    PlaySoundW(reinterpret_cast<LPCWSTR>(tickWav.data()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
                lastStop = std::max(lastStop, stop);
            }
            if (!IsIconic(hwnd)) {
                HDC wdc = GetDC(hwnd);
                BitBlt(wdc, 0, 0, sc.W, sc.H, sc.frame.dc, 0, 0, SRCCOPY);
                ReleaseDC(hwnd, wdc);
            }
            ++frames;

            if (log) {
                HWND nf = GetForegroundWindow();
                if (nf != lastFg) {
                    lastFg = nf;
                    DWORD np = 0;
                    if (nf) GetWindowThreadProcessId(nf, &np);
                    char ncls[64] = {};
                    if (nf) GetClassNameA(nf, ncls, int(sizeof(ncls)));
                    std::fprintf(log, "%6.2fs FOREGROUND -> %p %s (%s)\n", t, (void *)nf, ncls,
                                 np == GetCurrentProcessId() ? "ours" : "other");
                }
            }
            if (log && t >= nextLog) {
                nextLog = t + 0.5;
                HWND game = findGame(hwnd);
                RECT gr = {}, sr = {};
                if (game) GetWindowRect(game, &gr);
                GetWindowRect(hwnd, &sr);
                HWND fg = GetForegroundWindow();
                DWORD fpid = 0;
                if (fg) GetWindowThreadProcessId(fg, &fpid);
                char fcls[64] = {};
                if (fg) GetClassNameA(fg, fcls, int(sizeof(fcls)));
                std::fprintf(log,
                             "%6.2fs frames %5d bar %.2f  game %p %s%s rect %ld,%ld %ldx%ld  splash %ld,%ld "
                             "%ldx%ld%s%s  above-game %d  fg %p %s (%s)\n",
                             t, frames, double(shown), (void *)game, game && IsWindowVisible(game) ? "visible" : "-",
                             game && IsIconic(game) ? " iconic" : "", gr.left, gr.top, gr.right - gr.left,
                             gr.bottom - gr.top, sr.left, sr.top, sr.right - sr.left, sr.bottom - sr.top,
                             IsWindowVisible(hwnd) ? "" : " HIDDEN", topmost ? " topmost" : "",
                             game ? int(GetWindow(game, GW_HWNDPREV) == hwnd) : -1, (void *)fg, fcls,
                             fpid == GetCurrentProcessId() ? "ours" : "other");
                std::fflush(log);
            }

            // GONE once the bar has filled after the first frame.
            // (THE VOXELS IN THE ROOM: the moment the load is done -- their wave is not the load's)
            if (done_ && !sc.bar.ok && (shown > 0.995f || t - doneAt > 0.6)) break;
            if (done_ && sc.bar.ok) break;
            if (closeNow_) break;
            // ...THE PRE-LAUNCH SCREEN, the moment the game's own is up over it (or after 5 minutes)
            // (NOT on the clock while the launcher drives it: a first download runs far past five minutes)
            if (pre_ && ((frames % 6) == 0 && otherSplashUp() || (t > 300.0 && extProgress_.load() < 0.0f))) break;
            {   // until the next tick
                const auto due = tick0 + period * (tick + 1);
                const auto left = due - std::chrono::steady_clock::now();
                if (left > std::chrono::steady_clock::duration::zero()) {
                    if (timer) {
                        LARGE_INTEGER li;
                        li.QuadPart = -std::max<long long>(1, std::chrono::duration_cast<std::chrono::nanoseconds>(left).count() / 100);
                        if (SetWaitableTimer(timer, &li, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, 100);
                        else Sleep(1);
                    } else {
                        Sleep(DWORD(std::max<long long>(1, std::chrono::duration_cast<std::chrono::milliseconds>(left).count())));
                    }
                }
            }
        }
        if (timer) CloseHandle(timer);
        if (!tickWav.empty()) PlaySoundW(nullptr, nullptr, 0);   // (a tick still sounding reads tickWav: stopped first)
        if (log) std::fclose(log);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        DestroyWindow(hwnd);
        hwnd_ = nullptr;
        if (capIcon_) DestroyIcon(capIcon_), capIcon_ = nullptr;
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
    }
};

}   // namespace v2
