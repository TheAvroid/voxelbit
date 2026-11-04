// ---------------------------------------------------------------------------
// vibeclient.cpp -- read vibeclient.h first.
//
// THE REQUEST (Messages API, raw HTTPS -- there is no official C++ SDK):
//   POST https://api.anthropic.com/v1/messages, stream: true
//   system = kVibeSystem with cache_control (the same bytes every time, so
//            repeat prompts read it from the cache)
//   model claude-opus-5-5 at effort medium by default (/vibe model <id>)
//   fallbacks "default" (beta server-side-fallback-2026-07-01) on the models
//            that take it: a declined request is re-run on Anthropic's choice
//            of model inside the same call instead of coming back empty.
// THE REPLY is SSE: we keep text_delta text, the usage numbers, the stop
// reason and any error event; thinking blocks are ignored.
// ---------------------------------------------------------------------------
#include "mods/vibeclient.h"

#include "mods/vibe_system.h"
#include "platform/http.h"

#ifdef _WIN32
#include <windows.h>
#include <wincrypt.h>   // (DPAPI -- see vibeKeySave)
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdio>

#pragma comment(lib, "crypt32.lib")

namespace v2 {

namespace {
long long nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// models that accept fallbacks:"default" (others 400 on it)
bool takesFallbacks(const std::string &m) {
    return m == "claude-opus-5-5" || m == "claude-opus-5" || m == "claude-sonnet-5-5" || m == "claude-fable-5-1";
}

// the first ```lua block, its "-- title:" line, and the text after the block
void extract(const std::string &text, VibeClient::Result *r) {
    size_t a = text.find("```lua");
    size_t skip = 6;
    if (a == std::string::npos) a = text.find("```"), skip = 3;
    if (a == std::string::npos) {
        r->error = "Claude did not send any code";
        r->note = text.substr(0, 300);
        return;
    }
    const size_t bodyAt = text.find('\n', a + skip);
    const size_t b = bodyAt == std::string::npos ? std::string::npos : text.find("```", bodyAt);
    if (b == std::string::npos) {
        r->error = "the code was cut off";
        return;
    }
    r->code = text.substr(bodyAt + 1, b - bodyAt - 1);
    r->note = text.substr(b + 3);
    while (!r->note.empty() && (r->note.front() == '\n' || r->note.front() == ' ')) r->note.erase(r->note.begin());
    const size_t t = r->code.find("-- title:");
    if (t != std::string::npos) {
        const size_t e = r->code.find('\n', t);
        r->title = r->code.substr(t + 9, e == std::string::npos ? std::string::npos : e - t - 9);
        while (!r->title.empty() && r->title.front() == ' ') r->title.erase(r->title.begin());
        while (!r->title.empty() && (r->title.back() == ' ' || r->title.back() == '\r')) r->title.pop_back();
    }
    if (r->title.empty()) r->title = "untitled mod";
}
}   // namespace

VibeClient::~VibeClient() {
    cancel_ = true;
    if (th_.joinable()) th_.join();
}

double VibeClient::secondsSoFar() const { return state_ == State::Busy ? double(nowMs() - startedMs_.load()) / 1000.0 : 0.0; }

bool VibeClient::start(const Ask &ask) {
    if (state_ == State::Busy) return false;
    if (th_.joinable()) th_.join();
    {
        std::lock_guard<std::mutex> lk(mu_);
        res_ = Result{};
    }
    chars_ = 0;
    cancel_ = false;
    startedMs_ = nowMs();
    state_ = State::Busy;
    th_ = std::thread([this, ask] { run(ask); });
    return true;
}

void VibeClient::cancel() { cancel_ = true; }

VibeClient::Result VibeClient::take() {
    std::lock_guard<std::mutex> lk(mu_);
    Result r = std::move(res_);
    res_ = Result{};
    if (state_ != State::Busy) state_ = State::Idle;
    return r;
}

void VibeClient::run(Ask ask) {
    using nlohmann::json;
    Result r;
    std::string user;
    if (!ask.currentCode.empty()) user += "The current mod (change it as asked; keep what still fits):\n```lua\n" + ask.currentCode + "\n```\n\n";
    if (!ask.lastError.empty()) user += "It stopped with this error:\n" + ask.lastError + "\n\n";
    user += "The player asks: " + ask.prompt;

    json body = {
        {"model", ask.model},
        {"max_tokens", 32000},
        {"stream", true},
        {"output_config", {{"effort", "medium"}}},
        {"system", json::array({{{"type", "text"}, {"text", kVibeSystem}, {"cache_control", {{"type", "ephemeral"}}}}})},
        {"messages", json::array({{{"role", "user"}, {"content", user}}})},
    };
    http::Request rq;
    rq.host = L"api.anthropic.com";
    rq.method = L"POST";
    rq.path = L"/v1/messages";
    rq.headers = {{L"x-api-key", http::widen(ask.apiKey)}, {L"anthropic-version", L"2023-06-01"}, {L"content-type", L"application/json"}};
    if (takesFallbacks(ask.model)) {
        body["fallbacks"] = "default";
        rq.headers.push_back({L"anthropic-beta", L"server-side-fallback-2026-07-01"});
    }
    rq.body = body.dump(-1, ' ', false, json::error_handler_t::replace);   // (bad UTF-8 in typed text must not throw)

    std::string text, pending, stopReason, streamError;
    auto onChunk = [&](const char *d, size_t n) {
        if (cancel_) return false;
        pending.append(d, n);
        // SSE: events end in a blank line; each has a "data: {json}" line
        for (size_t end; (end = pending.find("\n\n")) != std::string::npos;) {
            std::string ev = pending.substr(0, end);
            pending.erase(0, end + 2);
            const size_t dl = ev.find("data: ");
            if (dl == std::string::npos) continue;
            std::string data = ev.substr(dl + 6);
            if (const size_t nl = data.find('\n'); nl != std::string::npos) data.resize(nl);
            json j = json::parse(data, nullptr, false);
            if (j.is_discarded() || !j.is_object()) continue;
            // value() throws on a field that is not an object -- one odd event must not end the thread
            try {
            const std::string type = j.value("type", "");
            if (type == "content_block_delta") {
                const json &dlt = j["delta"];
                if (dlt.value("type", "") == "text_delta") {
                    text += dlt.value("text", "");
                    chars_ = text.size();
                }
            } else if (type == "message_start") {
                const json &u = j["message"]["usage"];
                r.cacheRead = u.value("cache_read_input_tokens", 0LL);
                r.inputTokens = u.value("input_tokens", 0LL);
            } else if (type == "message_delta") {
                stopReason = j["delta"].value("stop_reason", "");
                r.outputTokens = j["usage"].value("output_tokens", 0LL);
            } else if (type == "error") {
                streamError = j["error"].value("message", "error");
            }
            } catch (const std::exception &) {
            }
        }
        return true;
    };
    const http::Response resp = http::send(rq, onChunk);

    if (cancel_) {
        r.error = "cancelled";
    } else if (resp.status == 0) {
        r.error = "could not reach Claude: " + resp.error;
    } else if (resp.status != 200) {
        json j = json::parse(resp.body, nullptr, false);
        std::string msg;
        try {
            if (j.is_object() && j.contains("error") && j["error"].is_object()) msg = j["error"].value("message", "");
        } catch (const std::exception &) {
        }
        r.error = resp.status == 401   ? "your API key was rejected -- set it again with /vibe key <key>"
                  : resp.status == 403 ? "your API key is not allowed to do this: " + msg
                  : resp.status == 429 ? "rate limited by Anthropic -- wait a minute"
                  : resp.status == 529 ? "Claude is overloaded -- try again shortly"
                  : resp.status == 400 && msg.find("credit") != std::string::npos ? "your Anthropic account is out of credit"
                                                                                  : "Claude said " + std::to_string(resp.status) + ": " + msg;
    } else if (!streamError.empty()) {
        r.error = "Claude stopped: " + streamError;
    } else if (stopReason == "refusal") {
        r.error = "Claude declined that request";
    } else {
        extract(text, &r);
        if (r.error.empty() && stopReason == "max_tokens") r.error = "the mod was too long and got cut off";
    }
    std::printf("[vibe] %s: %s (in %lld, cached %lld, out %lld tokens, %.1f s)\n", ask.model.c_str(),
                r.error.empty() ? ("'" + r.title + "'").c_str() : r.error.c_str(), r.inputTokens, r.cacheRead, r.outputTokens,
                double(nowMs() - startedMs_.load()) / 1000.0);
    std::fflush(stdout);
    {
        std::lock_guard<std::mutex> lk(mu_);
        res_ = std::move(r);
        state_ = res_.error.empty() ? State::Done : State::Failed;
    }
}

// ------------------------------------------------------------------ files
#ifndef _WIN32
std::string vibeDataDir() {
    const char *la = std::getenv("LOCALAPPDATA");   // (Linux: main() points it at the XDG data folder)
    if (!la || !*la) return std::string();
    std::string dir = std::string(la) + "/voxelbit";
    mkdir(dir.c_str(), 0700);
    return dir;
}
#else
std::string vibeDataDir() {
    char buf[MAX_PATH] = {0};
    const DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return std::string();
    std::string dir = std::string(buf) + "/voxelbit";
    CreateDirectoryA(dir.c_str(), nullptr);
    return dir;
}
#endif

namespace {
std::string keyPath() { return vibeDataDir() + "/vibe.key"; }
std::string modelPath() { return vibeDataDir() + "/vibe-model.txt"; }
}   // namespace

#ifndef _WIN32
// LINUX (the native port, 2026-11-04): there is no DPAPI. The key is kept the way Linux tools keep tokens -- a file
// only this user can read (0600, in a 0700 folder) -- which is weaker than DPAPI's encryption to the Windows login:
// anyone who can read this account's files can read it. The desktop keyring (libsecret) is the stronger home for it.
bool vibeKeySave(const std::string &key) {
    const int fd = ::open(keyPath().c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0) return false;
    fchmod(fd, 0600);   // (an older file keeps its mode through O_CREAT -- make sure)
    const bool ok = ::write(fd, key.data(), key.size()) == ssize_t(key.size());
    ::close(fd);
    return ok;
}
std::string vibeKeyLoad() {
    FILE *f = std::fopen(keyPath().c_str(), "rb");
    if (!f) return std::string();
    std::string key;
    char buf[1024];
    for (size_t got; (got = std::fread(buf, 1, sizeof buf, f)) > 0 && key.size() < 65536;) key.append(buf, got);
    std::fclose(f);
    return key;
}
void vibeKeyClear() { std::remove(keyPath().c_str()); }
#else
bool vibeKeySave(const std::string &key) {
    DATA_BLOB in{DWORD(key.size()), (BYTE *)key.data()}, out{};
    if (!CryptProtectData(&in, L"voxelbit vibe key", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return false;
    FILE *f = std::fopen(keyPath().c_str(), "wb");
    bool ok = false;
    if (f) {
        ok = std::fwrite(out.pbData, 1, out.cbData, f) == out.cbData;
        std::fclose(f);
    }
    LocalFree(out.pbData);
    return ok;
}

std::string vibeKeyLoad() {
    FILE *f = std::fopen(keyPath().c_str(), "rb");
    if (!f) return std::string();
    std::string blob;
    char buf[1024];
    for (size_t got; (got = std::fread(buf, 1, sizeof buf, f)) > 0 && blob.size() < 65536;) blob.append(buf, got);
    std::fclose(f);
    DATA_BLOB in{DWORD(blob.size()), (BYTE *)blob.data()}, out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return std::string();
    std::string key((const char *)out.pbData, out.cbData);
    SecureZeroMemory(out.pbData, out.cbData);
    LocalFree(out.pbData);
    return key;
}

void vibeKeyClear() { DeleteFileA(keyPath().c_str()); }
#endif

std::string vibeModelLoad() {
    FILE *f = std::fopen(modelPath().c_str(), "rb");
    if (!f) return "claude-opus-5-5";
    char buf[96] = {0};
    const size_t n = std::fread(buf, 1, sizeof buf - 1, f);
    std::fclose(f);
    std::string m(buf, n);
    while (!m.empty() && (m.back() == '\n' || m.back() == '\r' || m.back() == ' ')) m.pop_back();
    return m.empty() ? "claude-opus-5-5" : m;
}

void vibeModelSave(const std::string &model) {
    if (FILE *f = std::fopen(modelPath().c_str(), "wb")) {
        std::fwrite(model.data(), 1, model.size(), f);
        std::fclose(f);
    }
}

}   // namespace v2

// ------------------------------------------------------------------ handle, jobs, the mod list
namespace v2 {

std::string vibeHandleLoad() {
    FILE *f = std::fopen((vibeDataDir() + "\vibe-handle.txt").c_str(), "rb");
    if (!f) return std::string();
    char buf[64] = {0};
    const size_t n = std::fread(buf, 1, sizeof buf - 1, f);
    std::fclose(f);
    std::string h(buf, n);
    while (!h.empty() && (h.back() == '\n' || h.back() == '\r' || h.back() == ' ')) h.pop_back();
    return h;
}

void vibeHandleSave(const std::string &handle) {
    if (FILE *f = std::fopen((vibeDataDir() + "\vibe-handle.txt").c_str(), "wb")) {
        std::fwrite(handle.data(), 1, handle.size(), f);
        std::fclose(f);
    }
}

NetJob::~NetJob() {
    if (th_.joinable()) th_.join();
}

bool NetJob::start(const std::string &tag, std::function<Out()> fn) {
    if (busy_) return false;
    if (th_.joinable()) th_.join();
    done_ = false;
    busy_ = true;
    th_ = std::thread([this, tag, fn] {
        Out o;
        try {
            o = fn();
        } catch (const std::exception &e) {
            o.ok = false;
            o.text = e.what();
        }
        o.tag = tag;
        {
            std::lock_guard<std::mutex> lk(mu_);
            out_ = std::move(o);
        }
        busy_ = false;
        done_ = true;
    });
    return true;
}

NetJob::Out NetJob::take() {
    std::lock_guard<std::mutex> lk(mu_);
    done_ = false;
    return std::move(out_);
}

namespace {
// what may go into a URL path: "<handle>/<slug>" and a 40-hex commit -- the index is
// written by vibe-publish.php, but the game trusts nothing it downloads
bool safeId(const std::string &id) {
    const size_t s = id.find('/');
    if (s == std::string::npos || s < 3 || s > 20 || id.size() - s - 1 < 1 || id.size() - s - 1 > 40) return false;
    for (size_t i = 0; i < id.size(); ++i) {
        const char c = id[i];
        if (i == s) continue;
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || (i < s && c == '_'))) return false;
    }
    return true;
}
bool safeSha(const std::string &sha) {
    if (sha.size() != 40) return false;
    for (char c : sha)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}
}   // namespace

// (each URL carries &t=<tick>: Cloudflare caches what it has seen, a 404 included -- see license.h)
bool modsFetchIndex(std::vector<ModListing> *out, std::string *err) {
    using nlohmann::json;
    http::Request rq;
    rq.host = L"voxelbit.net";
    rq.path = L"/mods-list.php?t=" + std::to_wstring(GetTickCount64());
    rq.recvMs = 20000;
    const http::Response r = http::send(rq);
    if (r.status == 0) return *err = "could not reach voxelbit.net: " + r.error, false;
    if (r.status == 404) return *err = "the mod list is not open on voxelbit.net yet", false;
    if (r.status == 503) return *err = "mods are not set up on voxelbit.net yet", false;
    if (r.status != 200) return *err = "voxelbit.net said " + std::to_string(r.status), false;
    json j = json::parse(r.body, nullptr, false);
    if (!j.is_object() || !j.contains("mods") || !j["mods"].is_array()) return *err = "the mod list is unreadable", false;
    out->clear();
    for (const json &m : j["mods"]) {
        if (!m.is_object()) continue;
        ModListing l;
        try {
            l.id = m.value("id", "");
            l.title = m.value("title", "");
            l.author = m.value("author", "");
            l.sha = m.value("sha", "");
            l.prompt = m.value("prompt", "");
        } catch (const std::exception &) {
            continue;
        }
        if (safeId(l.id) && safeSha(l.sha)) out->push_back(std::move(l));
    }
    if (out->empty()) return *err = "no mods published yet", false;
    return true;
}

// the server hands out a mod only if this id + commit is in its CURRENT list (mods-get.php)
bool modsFetchSource(const ModListing &m, std::string *code, std::string *err) {
    if (!safeId(m.id) || !safeSha(m.sha)) return *err = "bad mod id", false;
    http::Request rq;
    rq.host = L"voxelbit.net";
    rq.path = http::widen("/mods-get.php?id=" + m.id + "&v=" + m.sha) + L"&t=" + std::to_wstring(GetTickCount64());
    rq.recvMs = 20000;
    const http::Response r = http::send(rq);
    if (r.status == 0) return *err = "could not reach voxelbit.net: " + r.error, false;
    if (r.status == 404) return *err = "that mod was taken down or replaced -- /mods", false;
    if (r.status != 200) return *err = "voxelbit.net said " + std::to_string(r.status), false;
    if (r.body.size() > 65536) return *err = "the mod is too big", false;
    *code = r.body;
    return true;
}

bool modsPublish(const std::string &license, const std::string &handle, const std::string &title, const std::string &prompt,
                 const std::string &code, std::string *id, std::string *err) {
    using nlohmann::json;
    const json body = {{"license", license}, {"handle", handle}, {"title", title}, {"prompt", prompt}, {"code", code}};
    http::Request rq;
    rq.host = L"voxelbit.net";
    rq.method = L"POST";
    rq.path = L"/vibe-publish.php";
    rq.headers = {{L"content-type", L"application/json"}};
    rq.body = body.dump(-1, ' ', false, json::error_handler_t::replace);
    rq.recvMs = 60000;
    const http::Response r = http::send(rq);
    if (r.status == 0) return *err = "could not reach voxelbit.net: " + r.error, false;
    if (r.status == 404) return *err = "publishing is not open on voxelbit.net yet", false;
    json j = json::parse(r.body, nullptr, false);
    if (!j.is_object()) return *err = r.status == 406 ? "voxelbit.net's firewall refused the upload" : "voxelbit.net said " + std::to_string(r.status), false;
    try {
        if (j.value("ok", false)) {
            *id = j.value("id", "");
            return true;
        }
        *err = j.value("error", "publishing failed");
    } catch (const std::exception &) {
        *err = "publishing failed";
    }
    return false;
}

}   // namespace v2
