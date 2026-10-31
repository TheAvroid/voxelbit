// ===========================================================================
// player/botbrain.h -- THE BOT'S LANGUAGE MODEL: his ears and his mouth, never his hands
// ===========================================================================
//
// (user 2026-10-30: "could we put a llm inside a bot?" -> "can you put an open an llm inside the bot")
//
// An open model (Qwen2.5-1.5B-Instruct, Apache 2.0, 4-bit GGUF -- engine/assets/llm) run by llama.cpp (MIT,
// engine/external/llama.cpp) on the CPU, on a thread of its own: the GPU is the path tracer's. It reads what the player
// typed and a line on what the bot is doing, and answers in ONE shape -- {"do": "<verb>", "say": "<a short line>"} --
// held to it by a GBNF grammar, so it can never ask for a thing the game cannot do. The verb goes to the same door
// /bot <verb> goes through (ForestApp::botCommand); the line is shown as his reply. The walking, punching and
// gathering stay the game's own AI (player/app_bot.cpp), which also works with the model off.
//
// Plan this follows: C:/voxelbit/docs/robot-helper.md ("Jack").
//
// BUILT WITHOUT IT TOO: V2_HAS_LLAMA comes from CMakeLists only when engine/external/llama.cpp/build-v1 has been built;
// without it available() is false and /bot <words> says so. With it the DLLs are DELAY-LOADED -- a game missing them
// (or the model file) still starts, and the bot just has no words.
// ---------------------------------------------------------------------------
#pragma once

#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

namespace v2 {

class BotBrain {
  public:
    struct Answer {
        bool ok = false;        // false: the model failed (load, decode) -- `say` holds why
        std::string act;        // one of the verbs in the grammar ("none": just talk)
        std::string say;        // his reply
        double ms = 0.0;        // how long he thought (load included on the first)
    };
    ~BotBrain();
    // The model file; nothing is loaded until the first ask (a gigabyte off the disk, on the worker).
    void setModel(const std::string &path) { model_ = path; }
    // Compiled with llama.cpp, its DLLs load, and the model file is there.
    bool available();
    // Why not, when available() is false.
    std::string whyNot();
    // Queue an order: what the player said, and a line about what the bot is doing now. False: still thinking on the last.
    bool ask(const std::string &order, const std::string &situation);
    // Thinking: an order waiting, being read, or its answer not yet taken.
    bool busy() {
        std::lock_guard<std::mutex> lk(m_);
        return have_ || working_ || ready_;
    }
    // The answer, once, when it is ready.
    bool poll(Answer *out);

  private:
    void run();   // the worker
    std::string model_;
    std::thread worker_;
    std::mutex m_;
    std::condition_variable cv_;
    bool quit_ = false, have_ = false, ready_ = false, working_ = false;
    std::string order_, situation_;
    Answer answer_;
    int avail_ = -1;   // -1 not checked, 0 no, 1 yes
    std::string why_;
};

}   // namespace v2
