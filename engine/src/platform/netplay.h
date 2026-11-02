// ===========================================================================
// platform/netplay.h -- THE GAME'S LINE TO THE OTHER PLAYERS (networking stage 1)
// ===========================================================================
//
// (user 2026-11-01: "go ahead and start on stage 1. I also want players to be able to chat within the game as well and
//  they can see eachothers messages")
//
// One TCP connection to the relay (engine/tools/netrelay.py), on a thread of its own: the frame never waits on the
// network. The frame hands it lines to send (sendState, sendChat) and takes what came in (poll); connecting, reading,
// writing and reconnecting after a drop are all the worker's. The protocol is netrelay.py's -- one text line a message.
//
// Not encrypted and not authenticated: stage 1 carries where you stand and what you say, nothing else.
// ---------------------------------------------------------------------------
#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace v2 {

class NetPlay {
  public:
    enum class Status { Off, Connecting, Online, Failed };
    struct Event {
        enum Kind { Welcome, Join, Leave, State, Chat, Lost, Full } kind;
        int id = 0;
        std::string text;   // Join: the name; State: the state's words; Chat: the line; Lost: why
    };
    ~NetPlay() { stop(); }

    // Connect (and keep connecting after a drop) to host:port as `name` on map `map`. Any earlier connection is closed.
    void start(const std::string &host, int port, const std::string &map, const std::string &name);
    // Say goodbye and close; the worker is joined.
    void stop();
    Status status() const { return status_.load(); }
    bool online() const { return status_.load() == Status::Online; }
    std::string where() const;   // "host:port"
    int myId() const { return myId_.load(); }

    // what the frame says -- dropped (not queued) while not online
    void sendState(const std::string &words);
    void sendChat(const std::string &text);
    // what came in since the last poll
    std::vector<Event> poll();

  private:
    void run();
    bool handleLine(const std::string &line);
    void push(Event e);

    std::thread worker_;
    std::atomic<bool> quit_{false};
    std::atomic<Status> status_{Status::Off};
    std::atomic<int> myId_{0};
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::string host_, map_, name_;
    int port_ = 7777;
    std::deque<std::string> out_;      // lines to send (under m_)
    std::string state_;                // the newest state line, sent once (under m_) -- an old one is never worth sending
    std::vector<Event> in_;            // lines come in (under m_)
};

}  // namespace v2
