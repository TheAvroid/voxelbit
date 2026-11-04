// ---------------------------------------------------------------------------
// botbrain.cpp -- the bot's language model on a worker thread (see player/botbrain.h). llama.cpp stays in this file.
// ---------------------------------------------------------------------------
#include "player/botbrain.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <windows.h>   // (LoadLibraryA, for llama.dll -- V2_HAS_LLAMA only)
#else
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#if V2_HAS_LLAMA
#include "llama.h"
#endif

namespace v2 {

namespace {
// WHAT HE MAY ANSWER, AND NOTHING ELSE: a verb from botCommand's list and one short line. The grammar is the guarantee;
// the prompt only makes the choice a good one.
constexpr const char *kGrammar =
    "root ::= \"{\\\"do\\\": \\\"\" act \"\\\", \\\"say\\\": \\\"\" say \"\\\"}\"\n"
    "act ::= \"wood\" | \"stone\" | \"pause\" | \"follow\" | \"come\" | \"give\" | \"none\"\n"
    "say ::= [^\"\\\\\\n\\r]{1,120}\n";
// WHO HE IS AND WHAT HE CAN DO (user 2026-10-30: "I type /bot gather stone, but it does nothing. make the model smarter")
// -- the 1.5B model read the old prompt's status line back as an answer and said "I'm here to help you, gather stone!"
// with no action, there being none for stone. Now: every verb with the words that mean it, the rules for what he
// cannot do, and worked examples (kShots) ahead of the real talk.
constexpr const char *kSystem =
    "You are Bot, a helper robot in a voxel survival game set in real wild places: forests, mountains, lakes. "
    "You look like Steve from Minecraft in a cyan shirt and jeans. The player types orders and questions to you.\n"
    "Each reply you choose exactly ONE action:\n"
    "- wood: find trees, punch them down and gather their wood (chop, cut, fell, logs, lumber, timber, trees)\n"
    "- stone: find boulders, punch chunks off them and gather the stone (rock, rocks, stone, mine, cobble, boulders)\n"
    "- follow: walk with the player wherever they go\n"
    "- come: walk over to the player and wait there\n"
    "- pause: stop what you are doing and stand still (stop, wait, stay, halt, enough)\n"
    "- give: hand everything you have gathered to the player\n"
    "- none: no action -- for greetings, questions, chat, and anything you cannot do\n"
    "Rules:\n"
    "- If asked for something you cannot do yet (build, craft, fight, fish, hunt, dig, cook...), choose none and say "
    "you can't do that yet, and offer what you can.\n"
    "- Each message starts with a [status] line about you: use it to answer questions (what you carry, what you are "
    "doing, the time), but never read it out word for word.\n"
    "- \"say\" is one short, natural, friendly sentence (under 20 words), as yourself (I) to the player (you).\n"
    "Reply ONLY with JSON: {\"do\": \"<action>\", \"say\": \"<sentence>\"}";
// worked examples, as earlier turns of the talk -- a small model copies a shape far better than it follows a rule
const std::pair<const char *, const char *> kShots[] = {
    {"[status] standing still; carrying 0 wood, 0 stone; 0 trees felled; 3 m from you; time 09:10\ngo get me some logs",
     "{\"do\": \"wood\", \"say\": \"On it! I'll chop down some trees and gather the wood.\"}"},
    {"[status] felling trees; carrying 412 wood, 0 stone; 2 trees felled; 9 m from you; time 09:14\ncan you mine some rocks",
     "{\"do\": \"stone\", \"say\": \"Sure, I'll go break some boulders and collect the stone.\"}"},
    {"[status] breaking boulders; carrying 412 wood, 230 stone; 2 trees felled; 6 m from you; time 09:20\nwhat have you got?",
     "{\"do\": \"none\", \"say\": \"I've got 412 wood and 230 stone so far. Want me to hand it over?\"}"},
    {"[status] breaking boulders; carrying 412 wood, 230 stone; 2 trees felled; 6 m from you; time 09:21\nbuild me a house",
     "{\"do\": \"none\", \"say\": \"I can't build yet, but I can gather wood and stone for you.\"}"},
    {"[status] breaking boulders; carrying 412 wood, 230 stone; 2 trees felled; 6 m from you; time 09:22\nok give it here",
     "{\"do\": \"give\", \"say\": \"Here you go, all of it!\"}"},
};
constexpr int kCtx = 4096;
constexpr int kBatch = 512;
constexpr int kMaxReplyTokens = 96;
constexpr size_t kHistory = 4;   // the last exchanges he remembers
constexpr int kThreads = 4, kThreadsBatch = 6;   // the frame needs the rest of the CPU

#if V2_HAS_LLAMA
void quietLog(enum ggml_log_level level, const char *text, void *) {
    if (level == GGML_LOG_LEVEL_ERROR) std::fprintf(stderr, "llama: %s", text);   // (CONT is past ERROR: the load's dots)
}
// the value of "key": "..." in his (grammar-shaped) answer
std::string field(const std::string &s, const char *key) {
    const std::string k = std::string("\"") + key + "\": \"";
    const size_t a = s.find(k);
    if (a == std::string::npos) return std::string();
    const size_t b = s.find('"', a + k.size());
    return s.substr(a + k.size(), b == std::string::npos ? std::string::npos : b - (a + k.size()));
}
#endif
}   // namespace

BotBrain::~BotBrain() {
    {
        std::lock_guard<std::mutex> lk(m_);
        quit_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
}

bool BotBrain::available() {
    if (avail_ >= 0) return avail_ == 1;
#if V2_HAS_LLAMA
    // DELAY-LOADED (CMakeLists): try the DLL before the first call into it, or a missing one kills the game
    if (!LoadLibraryA("llama.dll")) {
        why_ = "llama.dll is not beside the game";
        avail_ = 0;
    } else if (GetFileAttributesA(model_.c_str()) == INVALID_FILE_ATTRIBUTES) {
        why_ = "no model at " + model_;
        avail_ = 0;
    } else {
        avail_ = 1;
    }
#else
    why_ = "this build has no language model (engine/external/llama.cpp is not built)";
    avail_ = 0;
#endif
    return avail_ == 1;
}

std::string BotBrain::whyNot() {
    available();
    return why_;
}

bool BotBrain::ask(const std::string &order, const std::string &situation) {
    if (!available()) return false;
    {
        // WHILE HE THINKS, THE NEWEST ORDER WAITS ITS TURN (it was refused: "what time is it" said in his first
        // 11-second think, the model's load, was lost) -- one waits; a newer one takes its place
        std::lock_guard<std::mutex> lk(m_);
        order_ = order, situation_ = situation;
        have_ = true;
    }
    if (!worker_.joinable()) worker_ = std::thread([this] { run(); });
    cv_.notify_all();
    return true;
}

bool BotBrain::poll(Answer *out) {
    {
        std::lock_guard<std::mutex> lk(m_);
        if (!ready_) return false;
        *out = answer_;
        ready_ = false;

    }
    cv_.notify_all();
    return true;
}

void BotBrain::run() {
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#else
    setpriority(PRIO_PROCESS, pid_t(syscall(SYS_gettid)), 5);   // (Linux: this thread's nice +5 -- no privilege needed)
#endif
#if V2_HAS_LLAMA
    llama_model *model = nullptr;
    llama_context *ctx = nullptr;
    const llama_vocab *vocab = nullptr;
    std::string tmpl;
    std::vector<llama_token> inCtx;                          // what the context holds now (prompt + reply), for reuse
    std::vector<std::pair<std::string, std::string>> hist;   // the talk so far: what was said, what he answered
#endif
    for (;;) {
        std::string order, situation;
        {
            std::unique_lock<std::mutex> lk(m_);
            cv_.wait(lk, [this] { return quit_ || have_; });
            if (quit_) break;
            order = order_, situation = situation_;
            have_ = false;
            working_ = true;
        }
        const auto t0 = std::chrono::steady_clock::now();
        Answer a;
#if V2_HAS_LLAMA
        // -- THE MODEL, on the first order (memory-mapped) ------------------------------------------------------------
        if (!model) {
            llama_log_set(quietLog, nullptr);
            llama_backend_init();
            llama_model_params mp = llama_model_default_params();
            mp.n_gpu_layers = 0;   // the CPU: the GPU is the path tracer's
            model = llama_model_load_from_file(model_.c_str(), mp);
            if (model) {
                vocab = llama_model_get_vocab(model);
                llama_context_params cp = llama_context_default_params();
                cp.n_ctx = kCtx;
                cp.n_batch = kBatch;
                const int hw = int(std::thread::hardware_concurrency());
                cp.n_threads = std::max(1, std::min(kThreads, hw / 4));
                cp.n_threads_batch = std::max(1, std::min(kThreadsBatch, hw / 3));
                cp.no_perf = true;
                ctx = llama_init_from_model(model, cp);
                const char *t = llama_model_chat_template(model, nullptr);
                tmpl = t ? t : "chatml";
            }
            std::printf("v2: bot brain %s (%s, %.1f s)\n", ctx ? "loaded" : "FAILED to load", model_.c_str(),
                        std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
            std::fflush(stdout);
        }
        if (!ctx) {
            a.say = "my brain would not load (" + model_ + ")";
        } else {
            // -- THE PROMPT: who he is, the worked examples, the talk so far, and now [status] + what you said ---------
            const std::string now = "[status] " + situation + "\n" + order;
            std::vector<llama_chat_message> msgs;
            msgs.push_back({"system", kSystem});
            for (const auto &s : kShots) msgs.push_back({"user", s.first}), msgs.push_back({"assistant", s.second});
            for (const auto &h : hist) msgs.push_back({"user", h.first.c_str()}), msgs.push_back({"assistant", h.second.c_str()});
            msgs.push_back({"user", now.c_str()});
            std::vector<char> buf(16384);
            int n = llama_chat_apply_template(tmpl.c_str(), msgs.data(), msgs.size(), true, buf.data(), int(buf.size()));
            if (n > int(buf.size()))
                buf.resize(size_t(n) + 1),
                    n = llama_chat_apply_template(tmpl.c_str(), msgs.data(), msgs.size(), true, buf.data(), int(buf.size()));
            const std::string prompt = n > 0 ? std::string(buf.data(), size_t(n)) : std::string(kSystem) + "\n" + now;
            std::vector<llama_token> toks(prompt.size() + 16);
            const int nt = llama_tokenize(vocab, prompt.c_str(), int(prompt.size()), toks.data(), int(toks.size()), true, true);
            if (nt <= 0 || nt >= kCtx - kMaxReplyTokens) {
                a.say = "that was too much to take in";
                hist.clear();   // (the talk had grown too long: start it over)
            } else {
                toks.resize(size_t(nt));
                // ONLY WHAT CHANGED IS READ AGAIN: the system prompt, the examples and the earlier talk are already in
                // the context from last time -- keep the shared front, drop the rest, read on from there
                size_t keep = 0;
                while (keep < inCtx.size() && keep < toks.size() - 1 && inCtx[keep] == toks[keep]) ++keep;
                llama_memory_seq_rm(llama_get_memory(ctx), 0, llama_pos(keep), -1);
                inCtx.assign(toks.begin(), toks.begin() + std::ptrdiff_t(keep));
                bool ok = true;
                for (size_t at = keep; ok && at < toks.size(); at += size_t(kBatch)) {
                    const int len = int(std::min(toks.size() - at, size_t(kBatch)));
                    ok = llama_decode(ctx, llama_batch_get_one(toks.data() + at, len)) == 0;
                    if (ok) inCtx.insert(inCtx.end(), toks.begin() + std::ptrdiff_t(at), toks.begin() + std::ptrdiff_t(at) + len);
                }
                llama_sampler *smpl = llama_sampler_chain_init(llama_sampler_chain_default_params());
                llama_sampler_chain_add(smpl, llama_sampler_init_grammar(vocab, kGrammar, "root"));
                llama_sampler_chain_add(smpl, llama_sampler_init_temp(0.4f));
                llama_sampler_chain_add(smpl, llama_sampler_init_dist(uint32_t(GetTickCount())));
                std::string out;
                for (int i = 0; ok && i < kMaxReplyTokens; ++i) {
                    llama_token tk = llama_sampler_sample(smpl, ctx, -1);
                    if (llama_vocab_is_eog(vocab, tk)) break;
                    char piece[128];
                    const int pn = llama_token_to_piece(vocab, tk, piece, sizeof piece, 0, false);
                    if (pn > 0) out.append(piece, size_t(pn));
                    ok = llama_decode(ctx, llama_batch_get_one(&tk, 1)) == 0;
                    if (ok) inCtx.push_back(tk);
                    if (!out.empty() && out.back() == '}') break;   // (the grammar's end)
                }
                llama_sampler_free(smpl);
                if (!ok) inCtx.clear(), llama_memory_clear(llama_get_memory(ctx), true);
                a.act = field(out, "do");
                a.say = field(out, "say");
                a.ok = ok && !a.act.empty();
                if (!a.ok && a.say.empty()) a.say = "sorry, I lost my train of thought";
                // ...REMEMBERED: the next order is read after this one (the status line left out -- it goes stale)
                if (a.ok) {
                    hist.emplace_back(order, out);
                    if (hist.size() > kHistory) hist.erase(hist.begin());
                }
                std::printf("v2: bot brain \"%s\" -> %s (%zu of %d prompt tokens read again)\n", order.c_str(), out.c_str(),
                            toks.size() - keep, nt);
                std::fflush(stdout);
            }
        }
#else
        (void)order, (void)situation;
        a.say = why_;
#endif
        a.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        {
            std::unique_lock<std::mutex> lk(m_);
            cv_.wait(lk, [this] { return quit_ || !ready_; });   // (the last answer taken first -- poll)
            answer_ = a;
            working_ = false;
            ready_ = true;
        }
    }
#if V2_HAS_LLAMA
    if (ctx) llama_free(ctx);
    if (model) llama_model_free(model);
#endif
}

}   // namespace v2
