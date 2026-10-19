#pragma once
// ---------------------------------------------------------------------------
// vibeclient.h -- /vibe: the player's words -> Claude -> a Lua mod (2026-10-19).
//
// THE PLAYER'S OWN API KEY (user's choice): the request goes straight from this
// machine to api.anthropic.com and nowhere else. The key is kept on disk
// encrypted to the Windows user (DPAPI, vibeKeySave) and is never logged,
// printed, or sent to voxelbit.net.
//
// One request at a time, on a background thread; the frame only polls().
// The reply streams in (SSE), so the HUD can show it is still writing.
// What comes back is source text for ModHost::start -- nothing here runs it.
// ---------------------------------------------------------------------------
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace v2 {

class VibeClient {
public:
    enum class State { Idle, Busy, Done, Failed };

    struct Ask {
        std::string apiKey;
        std::string model = "claude-opus-5-5";
        std::string prompt;        // what the player typed
        std::string currentCode;   // the mod being changed ("" = a new one)
        std::string lastError;     // why it stopped, for /vibe fix
    };

    ~VibeClient();

    // False if one is already in flight.
    bool start(const Ask &ask);
    void cancel();   // stops reading; the thread ends on its own
    State state() const { return state_.load(); }
    size_t charsSoFar() const { return chars_.load(); }   // reply text received, for "writing..."
    double secondsSoFar() const;

    // After Done: the script, its title and Claude's sentence about it.
    // After Failed: error. take() hands them over and returns to Idle.
    struct Result {
        std::string code, title, note, error;
        long long cacheRead = 0, inputTokens = 0, outputTokens = 0;
    };
    Result take();

private:
    void run(Ask ask);
    std::thread th_;
    std::atomic<State> state_{State::Idle};
    std::atomic<size_t> chars_{0};
    std::atomic<bool> cancel_{false};
    std::atomic<long long> startedMs_{0};
    std::mutex mu_;
    Result res_;
};

// ONE NETWORK ERRAND OFF THE FRAME'S THREAD -- /vibe publish, /mods, /mods play.
// fn runs on its own thread and returns {ok, text}; the frame polls ready().
class NetJob {
public:
    struct Out {
        bool ok = false;
        std::string text;   // the payload, or the error to show
        std::string tag;    // what the caller was doing (set at start)
    };
    ~NetJob();
    bool busy() const { return busy_.load(); }
    bool start(const std::string &tag, std::function<Out()> fn);
    bool ready() const { return done_.load(); }
    Out take();

private:
    std::thread th_;
    std::atomic<bool> busy_{false}, done_{false};
    std::mutex mu_;
    Out out_;
};

// THE MOD LIST (Phase 4). The mods live on the `mods` branch of the PRIVATE game repo
// (user 2026-10-19: "everything in the same repo"), so the game never talks to
// GitHub: voxelbit.net reads it for us (website/mods-list.php, mods-get.php).
struct ModListing {
    std::string id, title, author, sha, prompt;
};
// GET voxelbit.net/mods-list.php -> entries, newest first
bool modsFetchIndex(std::vector<ModListing> *out, std::string *err);
// GET one mod's source at its published commit (voxelbit.net/mods-get.php)
bool modsFetchSource(const ModListing &m, std::string *code, std::string *err);
// POST it to voxelbit.net/vibe-publish.php -> the id, or an error
bool modsPublish(const std::string &license, const std::string &handle, const std::string &title, const std::string &prompt,
                 const std::string &code, std::string *id, std::string *err);

// %LOCALAPPDATA%\voxelbit -- the folder vibe and mods keep their files in
std::string vibeDataDir();
bool vibeKeySave(const std::string &key);   // DPAPI-encrypted, this Windows user only
std::string vibeKeyLoad();                  // "" if none
void vibeKeyClear();
std::string vibeModelLoad();                // the model id, or the default
void vibeModelSave(const std::string &model);
std::string vibeHandleLoad();               // the player's published name, or ""
void vibeHandleSave(const std::string &handle);

}   // namespace v2
