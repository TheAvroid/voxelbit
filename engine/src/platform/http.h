// ---------------------------------------------------------------------------
// http.h -- ONE HTTPS REQUEST over WinHTTP, blocking, for a background thread.
//
// (2026-10-19, player mods: /vibe asks api.anthropic.com for a mod, /publish
// and /mods talk to voxelbit.net and GitHub.) license.h keeps its own copy of
// the same calls -- it predates this and the sale path is not worth touching.
//
// NEVER CALL THIS ON THE FRAME'S THREAD: a reply can take a minute.
// onChunk sees the body as it arrives (Claude's streamed reply) and can stop
// the read by returning false; without one the body is collected (capped at
// kMaxBody).
// ---------------------------------------------------------------------------
#pragma once

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#pragma comment(lib, "winhttp.lib")
#else
// LINUX (the native port, 2026-11-04): the same request over libcurl -- same Request/Response, same rules (always
// TLS, an error reply always collected, onChunk only on a 200, the body capped at kMaxBody), same error wording.
#include <curl/curl.h>
#include <mutex>
#endif

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace v2::http {

#ifndef _WIN32
using INTERNET_PORT = unsigned short;
inline constexpr INTERNET_PORT INTERNET_DEFAULT_HTTPS_PORT = 443;
#endif

struct Request {
    std::wstring host;
    INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
    std::wstring method = L"GET";
    std::wstring path = L"/";
    std::vector<std::pair<std::wstring, std::wstring>> headers;
    std::string body;
    int connectMs = 10000, sendMs = 30000, recvMs = 120000;   // recv = the longest gap between two chunks
};

struct Response {
    int status = 0;          // 0 = no answer at all (offline, DNS, TLS, timeout); see error
    std::string body;        // (empty when onChunk took it)
    std::string error;
};

inline constexpr size_t kMaxBody = 8u << 20;

#ifdef _WIN32
inline std::wstring widen(const std::string &s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}
#else
// UTF-8 <-> wchar_t (UTF-32 on Linux): the fields stay wide so callers are the same on both systems
inline std::wstring widen(const std::string &s) {
    std::wstring w;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = (unsigned char)s[i];
        uint32_t cp = c, extra = 0;
        if (c >= 0xF0) cp = c & 0x07, extra = 3;
        else if (c >= 0xE0) cp = c & 0x0F, extra = 2;
        else if (c >= 0xC0) cp = c & 0x1F, extra = 1;
        ++i;
        for (; extra && i < s.size(); --extra, ++i) cp = (cp << 6) | ((unsigned char)s[i] & 0x3F);
        w.push_back(wchar_t(cp));
    }
    return w;
}
inline std::string narrow(const std::wstring &w) {
    std::string s;
    for (wchar_t wc : w) {
        const uint32_t cp = uint32_t(wc);
        if (cp < 0x80) s.push_back(char(cp));
        else if (cp < 0x800) s.push_back(char(0xC0 | (cp >> 6))), s.push_back(char(0x80 | (cp & 0x3F)));
        else if (cp < 0x10000)
            s.push_back(char(0xE0 | (cp >> 12))), s.push_back(char(0x80 | ((cp >> 6) & 0x3F))), s.push_back(char(0x80 | (cp & 0x3F)));
        else
            s.push_back(char(0xF0 | (cp >> 18))), s.push_back(char(0x80 | ((cp >> 12) & 0x3F))),
                s.push_back(char(0x80 | ((cp >> 6) & 0x3F))), s.push_back(char(0x80 | (cp & 0x3F)));
    }
    return s;
}
#endif

#ifdef _WIN32
inline Response send(const Request &rq, const std::function<bool(const char *, size_t)> &onChunk = {}) {
    Response out;
    HINTERNET ses = WinHttpOpen(L"voxelbit", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) {
        out.error = "could not start WinHTTP";
        return out;
    }
    WinHttpSetTimeouts(ses, rq.connectMs, rq.connectMs, rq.sendMs, rq.recvMs);
    HINTERNET con = WinHttpConnect(ses, rq.host.c_str(), rq.port, 0);
    HINTERNET req = con ? WinHttpOpenRequest(con, rq.method.c_str(), rq.path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                             WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                        : nullptr;
    std::wstring hdr;
    for (const auto &h : rq.headers) hdr += h.first + L": " + h.second + L"\r\n";
    const bool sent = req &&
                      WinHttpSendRequest(req, hdr.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : hdr.c_str(), hdr.empty() ? 0 : DWORD(-1L),
                                         rq.body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)rq.body.data(), DWORD(rq.body.size()),
                                         DWORD(rq.body.size()), 0) &&
                      WinHttpReceiveResponse(req, nullptr);
    if (sent) {
        DWORD status = 0, len = sizeof status;
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len,
                            WINHTTP_NO_HEADER_INDEX);
        out.status = int(status);
        std::string chunk;
        for (DWORD avail = 0;;) {
            if (!WinHttpQueryDataAvailable(req, &avail)) {
                out.error = "the connection dropped (error " + std::to_string(GetLastError()) + ")";
                break;
            }
            if (avail == 0) break;
            chunk.resize(avail);
            DWORD got = 0;
            if (!WinHttpReadData(req, chunk.data(), avail, &got) || got == 0) break;
            // an error reply is always collected, so the caller can read its message
            if (onChunk && status == 200) {
                if (!onChunk(chunk.data(), got)) break;
            } else if (out.body.size() < kMaxBody) {
                out.body.append(chunk.data(), got);
            }
        }
    } else {
        const DWORD e = GetLastError();
        out.error = e == ERROR_WINHTTP_TIMEOUT          ? "timed out"
                    : e == ERROR_WINHTTP_NAME_NOT_RESOLVED ? "no internet (could not find the server)"
                    : e == ERROR_WINHTTP_CANNOT_CONNECT    ? "could not connect"
                                                           : "network error " + std::to_string(e);
    }
    if (req) WinHttpCloseHandle(req);
    if (con) WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return out;
}
#else
inline Response send(const Request &rq, const std::function<bool(const char *, size_t)> &onChunk = {}) {
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    Response out;
    CURL *c = curl_easy_init();
    if (!c) {
        out.error = "could not start libcurl";
        return out;
    }
    struct Sink {
        Response *out;
        const std::function<bool(const char *, size_t)> *onChunk;
        CURL *c;
    } sink{&out, &onChunk, c};
    auto write = +[](char *p, size_t sz, size_t n, void *u) -> size_t {
        Sink &k = *static_cast<Sink *>(u);
        const size_t got = sz * n;
        long status = 0;
        curl_easy_getinfo(k.c, CURLINFO_RESPONSE_CODE, &status);
        if (*k.onChunk && status == 200) return (*k.onChunk)(p, got) ? got : 0;   // 0 = stop, as WinHTTP's break
        if (k.out->body.size() < kMaxBody) k.out->body.append(p, got);
        return got;
    };
    const std::string url = "https://" + narrow(rq.host) +
                            (rq.port != INTERNET_DEFAULT_HTTPS_PORT ? ":" + std::to_string(rq.port) : std::string()) +
                            narrow(rq.path);
    curl_slist *hdr = nullptr;
    for (const auto &h : rq.headers) hdr = curl_slist_append(hdr, (narrow(h.first) + ": " + narrow(h.second)).c_str());
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_USERAGENT, "voxelbit");
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hdr);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);   // a background thread: no SIGALRM for DNS timeouts
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, long(rq.connectMs));
    // recvMs is "the longest gap between two chunks" -- curl's low-speed cut-off is that, at 1 byte/s
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, long((rq.recvMs + 999) / 1000));
    const std::string method = narrow(rq.method);
    if (method == "POST") {
        curl_easy_setopt(c, CURLOPT_POST, 1L);
    } else if (method != "GET") {
        curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method.c_str());
    }
    if (!rq.body.empty() || method == "POST") {
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, rq.body.data());
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE_LARGE, curl_off_t(rq.body.size()));
    }
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, write);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
    const CURLcode r = curl_easy_perform(c);
    long status = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    out.status = int(status);
    if (r != CURLE_OK && r != CURLE_WRITE_ERROR) {   // (WRITE_ERROR: onChunk asked to stop -- not a failure)
        if (status != 0) out.error = std::string("the connection dropped (") + curl_easy_strerror(r) + ")";
        else
            out.error = r == CURLE_OPERATION_TIMEDOUT        ? "timed out"
                        : r == CURLE_COULDNT_RESOLVE_HOST ? "no internet (could not find the server)"
                        : r == CURLE_COULDNT_CONNECT      ? "could not connect"
                                                           : std::string("network error: ") + curl_easy_strerror(r);
    }
    curl_slist_free_all(hdr);
    curl_easy_cleanup(c);
    return out;
}
#endif

}   // namespace v2::http
