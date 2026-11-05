// remoteinput.cpp -- see remoteinput.h (POSIX sockets: the headless game runs on Linux boxes)
#include "platform/remoteinput.h"

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <cerrno>
#include <cstdio>
#include <cstring>

namespace v2 {

#ifndef _WIN32
namespace {
bool readAll(int fd, void *d, size_t n) {
    auto *p = static_cast<char *>(d);
    while (n) {
        const ssize_t r = ::recv(fd, p, n, 0);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return false;
        p += r, n -= size_t(r);
    }
    return true;
}
}  // namespace

bool RemoteInput::start(int port, const std::string &key) {
    if (th_.joinable()) return true;
    port_ = port, key_ = key.substr(0, 32);
    listen_ = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (listen_ < 0) return false;
    const int one = 1;
    setsockopt(listen_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(uint16_t(port));
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (::bind(listen_, reinterpret_cast<sockaddr *>(&a), sizeof a) < 0 || ::listen(listen_, 2) < 0) {
        std::printf("v2: remote input could not listen on %d (%s)\n", port, std::strerror(errno));
        ::close(listen_), listen_ = -1;
        return false;
    }
    quit_ = false;
    th_ = std::thread([this] { loop(); });
    std::printf("v2: remote input on port %d%s\n", port, key_.empty() ? " (no key: anyone who can reach it plays)" : " (keyed)");
    std::fflush(stdout);
    return true;
}

void RemoteInput::stop() {
    quit_ = true;
    if (listen_ >= 0) ::shutdown(listen_, SHUT_RDWR), ::close(listen_), listen_ = -1;
    const int c = client_.exchange(-1);
    if (c >= 0) ::shutdown(c, SHUT_RDWR), ::close(c);
    if (th_.joinable()) th_.join();
}

std::vector<RemoteMsg> RemoteInput::drain() {
    std::lock_guard<std::mutex> l(mu_);
    std::vector<RemoteMsg> out;
    out.swap(q_);
    return out;
}

void RemoteInput::sendRaw(uint8_t type, int32_t a, int32_t b, int32_t c) {
    const int fd = client_.load();
    if (fd < 0) return;
    uint8_t m[16] = {type, 0, 0, 0};
    std::memcpy(m + 4, &a, 4), std::memcpy(m + 8, &b, 4), std::memcpy(m + 12, &c, 4);
    std::lock_guard<std::mutex> l(sendMu_);
    (void)::send(fd, m, sizeof m, MSG_NOSIGNAL);
}

void RemoteInput::sendLooking(bool on) {
    if (int(on) == lookingSent_ || client_.load() < 0) return;
    lookingSent_ = int(on);
    sendRaw(2, on ? 1 : 0);
}

// ONE PLAYER AT A TIME: accept, check the key, read messages until it goes, then let go of everything it held
void RemoteInput::loop() {
    while (!quit_) {
        pollfd pf{listen_, POLLIN, 0};
        if (::poll(&pf, 1, 250) <= 0) continue;
        sockaddr_in from{};
        socklen_t fl = sizeof from;
        const int c = ::accept4(listen_, reinterpret_cast<sockaddr *>(&from), &fl, SOCK_CLOEXEC);
        if (c < 0) continue;
        const int one = 1;
        setsockopt(c, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);   // (a key press must not wait for company)
        char who[64];
        inet_ntop(AF_INET, &from.sin_addr, who, sizeof who);
        // THE HELLO, AND THE KEY AFTER IT
        RemoteMsg h{};
        char got[32] = {};
        if (!readAll(c, &h, sizeof h) || h.type != kRmHello || !readAll(c, got, sizeof got) ||
            std::strncmp(got, key_.c_str(), 32) != 0) {
            std::printf("v2: remote input: %s refused (%s)\n", who, h.type != kRmHello ? "no hello" : "wrong key");
            std::fflush(stdout);
            ::close(c);
            continue;
        }
        client_ = c;
        lookingSent_ = -1;
        sendRaw(1, welcome_[0], welcome_[1], welcome_[2]);
        std::printf("v2: remote input: %s is playing\n", who);
        std::fflush(stdout);
        RemoteMsg m{};
        while (!quit_ && readAll(c, &m, sizeof m)) {
            std::lock_guard<std::mutex> l(mu_);
            q_.push_back(m);
        }
        {
            std::lock_guard<std::mutex> l(mu_);
            RemoteMsg go{};
            go.type = kRmLetGo;
            q_.push_back(go);
        }
        int expect = c;
        if (client_.compare_exchange_strong(expect, -1)) ::close(c);
        std::printf("v2: remote input: %s left\n", who);
        std::fflush(stdout);
    }
}
#else
bool RemoteInput::start(int, const std::string &) { return false; }   // (Windows: not yet -- the headless feed is Linux's)
void RemoteInput::stop() {}
std::vector<RemoteMsg> RemoteInput::drain() { return {}; }
void RemoteInput::sendRaw(uint8_t, int32_t, int32_t, int32_t) {}
void RemoteInput::sendLooking(bool) {}
void RemoteInput::loop() {}
#endif

}  // namespace v2
