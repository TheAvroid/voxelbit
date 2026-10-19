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

#include <windows.h>
#include <winhttp.h>

#include <functional>
#include <string>
#include <utility>
#include <vector>

#pragma comment(lib, "winhttp.lib")

namespace v2::http {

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

inline std::wstring widen(const std::string &s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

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

}   // namespace v2::http
