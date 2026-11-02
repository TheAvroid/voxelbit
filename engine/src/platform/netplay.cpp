// platform/netplay.cpp -- see netplay.h. Built WITHOUT the precompiled header (CMakeLists): winsock2.h has to come before
// windows.h, which the PCH has already pulled in.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#include "platform/netplay.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>

#pragma comment(lib, "ws2_32.lib")

namespace v2 {

namespace {
constexpr int kProtocol = 1;               // netrelay.py VERSION
constexpr int kConnectTimeoutMs = 4000;
constexpr int kRetryMs[] = {1000, 2000, 4000, 8000, 15000};   // after a drop: wait this, then this... (then the last)

// the map's and the name's words: no space, nothing the relay would strip anyway
std::string word(const std::string &s, size_t most) {
    std::string w;
    for (char c : s) {
        const char l = char(tolower((unsigned char)c));
        if ((l >= 'a' && l <= 'z') || (l >= '0' && l <= '9') || l == '-' || l == '.') w += l;
        if (w.size() >= most) break;
    }
    return w;
}
}  // namespace

void NetPlay::start(const std::string &host, int port, const std::string &map, const std::string &name) {
    stop();
    {
        std::lock_guard<std::mutex> lk(m_);
        host_ = host, port_ = port, map_ = word(map, 40), name_ = word(name, 12);
        if (map_.empty()) map_ = "world";
        if (name_.empty()) name_ = "player";
        out_.clear(), state_.clear(), in_.clear();
    }
    quit_ = false;
    myId_ = 0;
    status_ = Status::Connecting;
    worker_ = std::thread([this] { run(); });
}

void NetPlay::stop() {
    if (worker_.joinable()) {
        {
            std::lock_guard<std::mutex> lk(m_);
            out_.push_back("BYE");
        }
        quit_ = true;
        cv_.notify_all();
        worker_.join();
    }
    status_ = Status::Off;
    myId_ = 0;
}

std::string NetPlay::where() const {
    std::lock_guard<std::mutex> lk(m_);
    return host_ + ":" + std::to_string(port_);
}

void NetPlay::sendState(const std::string &words) {
    if (!online()) return;
    std::lock_guard<std::mutex> lk(m_);
    state_ = "S " + words;
}

void NetPlay::sendChat(const std::string &text) {
    if (!online()) return;
    std::string t;
    for (char c : text)
        if ((unsigned char)c >= ' ') t += c;
    if (t.size() > 120) t.resize(120);
    if (t.empty()) return;
    std::lock_guard<std::mutex> lk(m_);
    out_.push_back("C " + t);
}

std::vector<NetPlay::Event> NetPlay::poll() {
    std::lock_guard<std::mutex> lk(m_);
    std::vector<Event> e;
    e.swap(in_);
    return e;
}

void NetPlay::push(Event e) {
    std::lock_guard<std::mutex> lk(m_);
    if (in_.size() > 4096) in_.erase(in_.begin(), in_.begin() + 1024);   // (a frame that has stopped polling)
    in_.push_back(std::move(e));
}

bool NetPlay::handleLine(const std::string &line) {
    const size_t sp = line.find(' ');
    const std::string verb = line.substr(0, sp);
    const std::string rest = sp == std::string::npos ? std::string() : line.substr(sp + 1);
    const auto idOf = [&](std::string *tail) {
        const size_t s2 = rest.find(' ');
        if (tail) *tail = s2 == std::string::npos ? std::string() : rest.substr(s2 + 1);
        return std::atoi(rest.substr(0, s2).c_str());
    };
    Event e{};
    if (verb == "S") e.kind = Event::State, e.id = idOf(&e.text);
    else if (verb == "C") e.kind = Event::Chat, e.id = idOf(&e.text);
    else if (verb == "JOIN") e.kind = Event::Join, e.id = idOf(&e.text);
    else if (verb == "LEAVE") e.kind = Event::Leave, e.id = idOf(nullptr);
    else if (verb == "WELCOME") {
        e.kind = Event::Welcome, e.id = idOf(nullptr);
        myId_ = e.id;
        status_ = Status::Online;
    } else if (verb == "FULL") {
        e.kind = Event::Full;
        push(e);
        return false;
    } else
        return true;   // (a newer relay's word: ignored)
    push(std::move(e));
    return true;
}

void NetPlay::run() {
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        status_ = Status::Failed;
        push({Event::Lost, 0, "the network would not start (WSAStartup)"});
        return;
    }
    std::string host, map, name;
    int port = 7777;
    {
        std::lock_guard<std::mutex> lk(m_);
        host = host_, port = port_, map = map_, name = name_;
    }
    int tries = 0;
    while (!quit_) {
        status_ = Status::Connecting;
        // -- CONNECT, with a timeout (non-blocking connect + select) --
        SOCKET s = INVALID_SOCKET;
        std::string why;
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        hints.ai_protocol = IPPROTO_TCP;
        if (getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &res) != 0 || !res) {
            why = "no such address: " + host;
        } else {
            for (addrinfo *a = res; a && s == INVALID_SOCKET && !quit_; a = a->ai_next) {
                SOCKET t = socket(a->ai_family, a->ai_socktype, a->ai_protocol);
                if (t == INVALID_SOCKET) continue;
                u_long nb = 1;
                ioctlsocket(t, FIONBIO, &nb);
                connect(t, a->ai_addr, int(a->ai_addrlen));
                fd_set w, x;
                FD_ZERO(&w);
                FD_ZERO(&x);
                FD_SET(t, &w);
                FD_SET(t, &x);
                timeval tv{kConnectTimeoutMs / 1000, (kConnectTimeoutMs % 1000) * 1000};
                if (select(0, nullptr, &w, &x, &tv) == 1 && FD_ISSET(t, &w)) {
                    s = t;
                } else {
                    closesocket(t);
                    why = "no answer from " + host + ":" + std::to_string(port);
                }
            }
            freeaddrinfo(res);
        }
        if (s != INVALID_SOCKET) {
            BOOL one = TRUE;
            setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&one), sizeof one);
            const std::string hello = "HELLO " + std::to_string(kProtocol) + " " + map + " " + name + "\n";
            send(s, hello.data(), int(hello.size()), 0);
            // -- ONLINE: read lines in, write the queue out, until the relay goes or we are told to stop --
            std::string inbuf, outbuf;
            bool alive = true, full = false;
            auto lastSent = std::chrono::steady_clock::now();
            while (alive && !quit_) {
                {
                    std::lock_guard<std::mutex> lk(m_);
                    for (const std::string &l : out_) outbuf += l + "\n";
                    out_.clear();
                    if (!state_.empty()) outbuf += state_ + "\n", state_.clear();
                }
                // a keep-alive every 5 s when the frame has said nothing (a paused game still answers)
                if (outbuf.empty() && std::chrono::steady_clock::now() - lastSent > std::chrono::seconds(5) && online())
                    outbuf = "S -\n";
                while (!outbuf.empty()) {
                    const int n = send(s, outbuf.data(), int(outbuf.size()), 0);
                    if (n > 0) {
                        outbuf.erase(0, size_t(n));
                        lastSent = std::chrono::steady_clock::now();
                    } else if (WSAGetLastError() == WSAEWOULDBLOCK) {
                        break;   // the rest next round
                    } else {
                        alive = false, why = "the connection dropped";
                        break;
                    }
                }
                fd_set r;
                FD_ZERO(&r);
                FD_SET(s, &r);
                timeval tv{0, 20 * 1000};   // 20 ms: the frame's lines go out within one of these
                if (select(0, &r, nullptr, nullptr, &tv) == 1) {
                    char buf[8192];
                    const int n = recv(s, buf, sizeof buf, 0);
                    if (n <= 0) {
                        alive = false, why = "the relay closed the connection";
                    } else {
                        inbuf.append(buf, size_t(n));
                        size_t nl;
                        while ((nl = inbuf.find('\n')) != std::string::npos) {
                            std::string line = inbuf.substr(0, nl);
                            inbuf.erase(0, nl + 1);
                            if (!line.empty() && line.back() == '\r') line.pop_back();
                            if (!handleLine(line)) alive = false, full = true, why = "that map is full";
                        }
                        if (inbuf.size() > 65536) inbuf.clear();
                    }
                }
            }
            if (quit_) {   // goodbye, said
                std::string bye;
                {
                    std::lock_guard<std::mutex> lk(m_);
                    for (const std::string &l : out_) bye += l + "\n";
                    out_.clear();
                }
                if (!bye.empty()) send(s, bye.data(), int(bye.size()), 0);
            }
            closesocket(s);
            if (online()) tries = 0;   // it was up: the backoff starts over
            myId_ = 0;
            if (full) {
                status_ = Status::Failed;
                push({Event::Lost, 0, why});
                break;
            }
        }
        if (quit_) break;
        status_ = Status::Failed;
        push({Event::Lost, 0, why});
        // wait before the next try, waking at once on stop()
        const int wait = kRetryMs[std::min(tries, int(sizeof kRetryMs / sizeof kRetryMs[0]) - 1)];
        ++tries;
        std::unique_lock<std::mutex> lk(m_);
        cv_.wait_for(lk, std::chrono::milliseconds(wait), [this] { return quit_.load(); });
    }
    WSACleanup();
}

}  // namespace v2
