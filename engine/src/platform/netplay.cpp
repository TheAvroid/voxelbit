// platform/netplay.cpp -- see netplay.h. Built WITHOUT the precompiled header (CMakeLists): winsock2.h has to come before
// windows.h, which the PCH has already pulled in.
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#else
// LINUX (the native port, 2026-11-04): BSD sockets and core/sha256.h for the login's HMAC / PBKDF2. Three real
// differences from Winsock, handled where they bite: select() wants the highest fd + 1 (Windows ignores it), a
// refused non-blocking connect reports WRITABLE with SO_ERROR set (Windows puts it in the except set), and a write
// to a dropped peer raises SIGPIPE unless MSG_NOSIGNAL says not to.
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#include "core/sha256.h"
#include "platform/wincompat.h"   // (ULONGLONG -- this file is built without the precompiled header)
using SOCKET = int;
static constexpr SOCKET INVALID_SOCKET = -1;
static inline int closesocket(SOCKET s) { return ::close(s); }
#endif
#ifdef _WIN32
static constexpr int kSendFlags = 0;
#else
static constexpr int kSendFlags = MSG_NOSIGNAL;   // a dropped relay must not kill the game with SIGPIPE
#endif

#include "platform/netplay.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "bcrypt.lib")

namespace v2 {

namespace {
constexpr int kProtocol = 2;               // netrelay.py VERSION (2: accounts)
constexpr ULONGLONG kKeyRounds = 200000;   // PBKDF2's -- changing it changes every account's key (all logins then fail)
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

std::string hex(const unsigned char *b, size_t n) {
    static const char *d = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; ++i) s += d[b[i] >> 4], s += d[b[i] & 15];
    return s;
}

// HMAC-SHA256(key, msg) as hex: the AUTH challenge, signed (netrelay.py proof_of)
std::string hmacHex(const std::string &keyHex, const std::string &msg) {
    unsigned char key[32], mac[32];
    if (keyHex.size() != 64) return std::string();
    for (int i = 0; i < 32; ++i) key[i] = (unsigned char)std::strtoul(keyHex.substr(size_t(i) * 2, 2).c_str(), nullptr, 16);
#ifndef _WIN32
    v2::sha256::hmac(key, sizeof key, msg.data(), msg.size(), mac);
    std::memset(key, 0, sizeof key);
    return hex(mac, sizeof mac);
#else
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE h = nullptr;
    bool ok = BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG)) &&
              BCRYPT_SUCCESS(BCryptCreateHash(alg, &h, nullptr, 0, key, sizeof key, 0)) &&
              BCRYPT_SUCCESS(BCryptHashData(h, (PUCHAR)msg.data(), ULONG(msg.size()), 0)) &&
              BCRYPT_SUCCESS(BCryptFinishHash(h, mac, sizeof mac, 0));
    if (h) BCryptDestroyHash(h);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    SecureZeroMemory(key, sizeof key);
    return ok ? hex(mac, sizeof mac) : std::string();
#endif
}
}  // namespace

std::string NetPlay::cleanName(const std::string &name) { return word(name, 12); }

std::string NetPlay::deriveKey(const std::string &name, const std::string &password) {
    const std::string salt = "voxelbit-login:" + cleanName(name);
    unsigned char key[32];
#ifndef _WIN32
    v2::sha256::pbkdf2(password.data(), password.size(), salt.data(), salt.size(), uint32_t(kKeyRounds), key, sizeof key);
    const std::string k = hex(key, sizeof key);
    std::memset(key, 0, sizeof key);
    return k;
#else
    BCRYPT_ALG_HANDLE alg = nullptr;
    bool ok = BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG)) &&
              BCRYPT_SUCCESS(BCryptDeriveKeyPBKDF2(alg, (PUCHAR)password.data(), ULONG(password.size()), (PUCHAR)salt.data(),
                                                   ULONG(salt.size()), kKeyRounds, key, sizeof key, 0));
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    const std::string k = ok ? hex(key, sizeof key) : std::string();
    SecureZeroMemory(key, sizeof key);
    return k;
#endif
}

void NetPlay::start(const std::string &host, int port, const std::string &map, const std::string &name, const std::string &key) {
    stop();
    {
        std::lock_guard<std::mutex> lk(m_);
        host_ = host, port_ = port, map_ = word(map, 40), name_ = word(name, 12), key_ = key;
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
        e.kind = Event::Welcome, e.id = idOf(&e.text);   // (a version-1 relay sends no name: text empty)
        myId_ = e.id;
        status_ = Status::Online;
    } else if (verb == "AUTH") {
        // the relay's challenge: sign it with the key (OLD: the account is there) or hand the key over (NEW: make it)
        std::string nonce, kind, name, key;
        {
            std::lock_guard<std::mutex> lk(m_);
            name = name_, key = key_;
        }
        const size_t s2 = rest.find(' ');
        nonce = rest.substr(0, s2);
        kind = s2 == std::string::npos ? std::string() : rest.substr(s2 + 1);
        const std::string reply = kind == "NEW" ? "MAKE " + key : "PROOF " + hmacHex(key, nonce + ":" + name);
        {
            std::lock_guard<std::mutex> lk(m_);
            out_.push_front(reply);
        }
        if (kind == "NEW") push({Event::Made, 0, name});
        return true;
    } else if (verb == "FULL" || verb == "DENIED") {
        e.kind = verb == "FULL" ? Event::Full : Event::Denied;
        e.text = rest;
        push(e);
        return false;   // (not tried again: the same answer would come back)
    } else
        return true;   // (a newer relay's word: ignored)
    push(std::move(e));
    return true;
}

void NetPlay::run() {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        status_ = Status::Failed;
        push({Event::Lost, 0, "the network would not start (WSAStartup)"});
        return;
    }
#endif
    std::string host, map, name;
    bool login = false;
    int port = 7777;
    {
        std::lock_guard<std::mutex> lk(m_);
        host = host_, port = port_, map = map_, name = name_, login = !key_.empty();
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
#ifdef _WIN32
                u_long nb = 1;
                ioctlsocket(t, FIONBIO, &nb);
#else
                fcntl(t, F_SETFL, fcntl(t, F_GETFL, 0) | O_NONBLOCK);
#endif
                connect(t, a->ai_addr, socklen_t(a->ai_addrlen));
                fd_set w, x;
                FD_ZERO(&w);
                FD_ZERO(&x);
                FD_SET(t, &w);
                FD_SET(t, &x);
                timeval tv{kConnectTimeoutMs / 1000, (kConnectTimeoutMs % 1000) * 1000};
#ifdef _WIN32
                const bool connected = select(0, nullptr, &w, &x, &tv) == 1 && FD_ISSET(t, &w);
#else
                // a refused connect is WRITABLE here too -- only SO_ERROR == 0 means it is up
                int soErr = 0;
                socklen_t soLen = sizeof soErr;
                const bool connected = select(t + 1, nullptr, &w, &x, &tv) >= 1 && FD_ISSET(t, &w) &&
                                       getsockopt(t, SOL_SOCKET, SO_ERROR, &soErr, &soLen) == 0 && soErr == 0;
#endif
                if (connected) {
                    s = t;
                } else {
                    closesocket(t);
                    why = "no answer from " + host + ":" + std::to_string(port);
                }
            }
            freeaddrinfo(res);
        }
        if (s != INVALID_SOCKET) {
#ifdef _WIN32
            BOOL one = TRUE;
#else
            int one = 1;
#endif
            setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char *>(&one), sizeof one);
            const std::string hello = "HELLO " + std::to_string(kProtocol) + " " + map + " " + name + (login ? " LOGIN" : "") + "\n";
            send(s, hello.data(), int(hello.size()), kSendFlags);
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
#ifdef _WIN32
                    const int n = send(s, outbuf.data(), int(outbuf.size()), 0);
                    const bool wouldBlock = n <= 0 && WSAGetLastError() == WSAEWOULDBLOCK;
#else
                    const int n = int(::send(s, outbuf.data(), outbuf.size(), MSG_NOSIGNAL));
                    const bool wouldBlock = n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
#endif
                    if (n > 0) {
                        outbuf.erase(0, size_t(n));
                        lastSent = std::chrono::steady_clock::now();
                    } else if (wouldBlock) {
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
                if (select(int(s) + 1, &r, nullptr, nullptr, &tv) == 1) {   // (nfds: ignored by Winsock, needed by POSIX)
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
                            if (!handleLine(line)) alive = false, full = true;   // (FULL or DENIED: said by its event)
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
                if (!bye.empty()) send(s, bye.data(), int(bye.size()), kSendFlags);
            }
            closesocket(s);
            if (online()) tries = 0;   // it was up: the backoff starts over
            myId_ = 0;
            if (full) {
                status_ = Status::Failed;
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
#ifdef _WIN32
    WSACleanup();
#endif
}

}  // namespace v2
