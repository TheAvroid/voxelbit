// mapstream.cpp -- see mapstream.h
#include "world/mapstream.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#else
#include <curl/curl.h>   // (Linux port, 2026-11-04: the map's files and ranges over libcurl -- see httpGet)
#endif

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_map>

#pragma comment(lib, "winhttp.lib")

namespace v2 {
namespace mapstream {

namespace {
std::atomic<uint64_t> gBytes{0}, gRequests{0};
// (the prepared map's: its base URL, its cache folder, and every manifest line's bytes and hash -- onDemand's)
std::string gBase, gDir;
std::unordered_map<std::string, std::pair<uint64_t, std::string>> gManifest;
std::mutex gManMu;
constexpr const char *kStubMagic = "VBREMOT1";

#ifdef _WIN32
std::wstring widen(const std::string &s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

// ONE SESSION for the process (WinHTTP's own connection pool under it)
HINTERNET session() {
    static HINTERNET s = WinHttpOpen(L"voxelbit-map/1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
    return s;
}
#endif

std::string cacheRoot() {
    const char *la = std::getenv("LOCALAPPDATA");
    return std::string(la ? la : ".") + "/voxelbit/mapcache";
}

bool readFile(const std::string &p, std::string *out) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    std::ostringstream ss;
    ss << f.rdbuf();
    *out = ss.str();
    return true;
}

bool writeFile(const std::string &p, const void *d, size_t n) {
    const std::string tmp = p + ".part";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write(static_cast<const char *>(d), std::streamsize(n));
        if (!f) return false;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, p, ec);
    return !ec;
}
}  // namespace

uint64_t bytesFetched() { return gBytes.load(); }
uint64_t requests() { return gRequests.load(); }

#ifndef _WIN32
// LINUX: the same contract as the WinHTTP version below -- http or https, a Range when len > 0, 206 (or 200 for a
// whole file) required, a short range is an error, and gBytes / gRequests counted on success. One easy handle a
// thread, kept: curl reuses its connection to the server, as WinHTTP's session pool does.
bool httpGet(const std::string &url, uint64_t off, uint64_t len, std::vector<uint8_t> *out, std::string *err) {
    out->clear();
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
    thread_local struct Handle {
        CURL *c = curl_easy_init();
        ~Handle() { if (c) curl_easy_cleanup(c); }
    } h;
    if (!h.c) {
        if (err) *err = "libcurl did not start";
        return false;
    }
    CURL *c = h.c;
    curl_easy_reset(c);
    auto write = +[](char *p, size_t sz, size_t n, void *u) -> size_t {
        auto *v = static_cast<std::vector<uint8_t> *>(u);
        v->insert(v->end(), reinterpret_cast<uint8_t *>(p), reinterpret_cast<uint8_t *>(p) + sz * n);
        return sz * n;
    };
    char range[64] = {};
    if (len > 0) std::snprintf(range, sizeof range, "%llu-%llu", (unsigned long long)off, (unsigned long long)(off + len - 1));
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_USERAGENT, "voxelbit-map/1");
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT_MS, 10000L);
    if (len > 0) curl_easy_setopt(c, CURLOPT_RANGE, range);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, write);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, out);
    const CURLcode r = curl_easy_perform(c);
    long status = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    bool ok = r == CURLE_OK;
    if (!ok) {
        if (err) *err = r == CURLE_URL_MALFORMAT ? "a bad URL: " + url : "cannot reach " + url + " (" + curl_easy_strerror(r) + ")";
    } else if (status != (len > 0 ? 206 : 200) && !(len == 0 && status == 206)) {
        if (err) *err = "HTTP " + std::to_string(status) + " for " + url;
        ok = false;
    }
    if (ok && len > 0 && out->size() != len) {
        if (err) *err = "a short range from " + url;
        ok = false;
    }
    if (ok) gBytes += out->size(), ++gRequests;
    else if (err && err->empty()) *err = "the download of " + url + " failed";
    return ok;
}
#else
bool httpGet(const std::string &url, uint64_t off, uint64_t len, std::vector<uint8_t> *out, std::string *err) {
    out->clear();
    const std::wstring wurl = widen(url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof uc;
    wchar_t host[256] = {}, path[2048] = {};
    uc.lpszHostName = host, uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path, uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) {
        if (err) *err = "a bad URL: " + url;
        return false;
    }
    HINTERNET s = session();
    if (!s) {
        if (err) *err = "WinHTTP did not start";
        return false;
    }
    HINTERNET c = WinHttpConnect(s, host, uc.nPort, 0);
    if (!c) {
        if (err) *err = "cannot reach " + url;
        return false;
    }
    const bool https = uc.nScheme == INTERNET_SCHEME_HTTPS;
    HINTERNET r = WinHttpOpenRequest(c, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                     https ? WINHTTP_FLAG_SECURE : 0);
    bool ok = r != nullptr;
    if (ok && len > 0) {
        wchar_t rh[96];
        swprintf(rh, 96, L"Range: bytes=%llu-%llu", (unsigned long long)off, (unsigned long long)(off + len - 1));
        ok = WinHttpAddRequestHeaders(r, rh, DWORD(-1), WINHTTP_ADDREQ_FLAG_ADD) != FALSE;
    }
    ok = ok && WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
         WinHttpReceiveResponse(r, nullptr);
    DWORD status = 0, sz = sizeof status;
    if (ok) WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz,
                                WINHTTP_NO_HEADER_INDEX);
    if (ok && status != (len > 0 ? 206u : 200u) && !(len == 0 && status == 206u)) {
        if (err) *err = "HTTP " + std::to_string(status) + " for " + url;
        ok = false;
    }
    while (ok) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(r, &avail)) { ok = false; break; }
        if (avail == 0) break;
        const size_t at = out->size();
        out->resize(at + avail);
        DWORD got = 0;
        if (!WinHttpReadData(r, out->data() + at, avail, &got)) { ok = false; break; }
        out->resize(at + got);
    }
    if (r) WinHttpCloseHandle(r);
    WinHttpCloseHandle(c);
    if (ok && len > 0 && out->size() != len) {
        if (err) *err = "a short range from " + url;
        ok = false;
    }
    if (ok) gBytes += out->size(), ++gRequests;
    else if (err && err->empty()) *err = "the download of " + url + " failed";
    return ok;
}
#endif

bool readStub(const std::string &path, std::string *url, uint64_t *bytes, std::string *hash) {
    std::ifstream f(path, std::ios::binary);
    std::string magic;
    if (f && std::getline(f, magic) && !magic.empty() && magic.back() == '\r') magic.pop_back();   // (a \r\n stub)
    if (!f || magic != kStubMagic) return false;
    std::string u, line;
    std::getline(f, u);
    uint64_t b = 0;
    std::string h;
    f >> b >> h;
    if (url) *url = u;
    if (bytes) *bytes = b;
    if (hash) *hash = h;
    return !u.empty();
}

static std::string rangePath(const std::string &cacheDir, uint64_t off, uint64_t len) {
    return cacheDir + "/" + std::to_string(off) + "_" + std::to_string(len) + ".bin";
}

bool rangeCached(const std::string &cacheDir, uint64_t off, uint64_t len) {
    std::error_code ec;
    return std::filesystem::file_size(rangePath(cacheDir, off, len), ec) == len && !ec;
}

bool range(const std::string &url, const std::string &cacheDir, uint64_t off, uint64_t len, std::vector<uint8_t> *out,
           std::string *err) {
    // THE DISK CACHE: one file a range, named by its offset (a tile's blob is always asked for whole)
    const std::string p = rangePath(cacheDir, off, len);
    {
        std::ifstream f(p, std::ios::binary);
        if (f) {
            out->resize(size_t(len));
            f.read(reinterpret_cast<char *>(out->data()), std::streamsize(len));
            if (uint64_t(f.gcount()) == len) return true;
        }
    }
    for (int attempt = 0; attempt < 3; ++attempt)
        if (httpGet(url, off, len, out, err)) {
            writeFile(p, out->data(), out->size());
            return true;
        }
    return false;
}

bool prepare(const std::string &baseIn, std::string *localDem, std::string *err) {
    std::string base = baseIn;
    if (!base.empty() && base.back() != '/') base += '/';
    // the map's name: the base's last path part
    std::string name = base.substr(0, base.size() - 1);
    name = name.substr(name.find_last_of('/') + 1);
    const std::string dir = cacheRoot() + "/" + name;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::vector<uint8_t> man;
    std::string merr;
    const bool online = httpGet(base + "manifest.txt", 0, 0, &man, &merr);
    std::string manText;
    if (online) {
        manText.assign(man.begin(), man.end());
        writeFile(dir + "/manifest.txt", manText.data(), manText.size());
    } else if (!readFile(dir + "/manifest.txt", &manText)) {   // (OFFLINE: what the cache holds, if it holds the map)
        if (err) *err = "the map server is not reachable (" + merr + ") and the map is not cached";
        return false;
    }
    std::istringstream ls(manText);
    std::string line;
    int fetched = 0, kept = 0, stubs = 0;
    uint64_t got = 0;
    while (std::getline(ls, line)) {
        std::istringstream ws(line);
        std::string f, hash;
        uint64_t bytes = 0;
        if (!(ws >> f >> bytes >> hash) || f.empty() || f[0] == '#') continue;
        {
            std::lock_guard<std::mutex> l(gManMu);
            gManifest[f] = {bytes, hash};
        }
        if (f.find(".sec/") != std::string::npos) continue;   // (a 5 km square's: fetched when it is near -- onDemand)
        const std::string local = dir + "/" + f, hashFile = local + ".hash";
        std::string have;
        const bool fresh = readFile(hashFile, &have) && have == hash;
        // THE GROUND: left on the server, its stub here (its tiles' cache emptied when its hash changes)
        if (f.size() > 7 && f.compare(f.size() - 7, 7, ".vbtile") == 0) {
            const std::string tiles = local + ".tiles";
            if (!fresh) std::filesystem::remove_all(tiles, ec);
            std::filesystem::create_directories(tiles, ec);
            const std::string stub = std::string(kStubMagic) + "\n" + base + f + "\n" + std::to_string(bytes) + " " + hash + "\n";
            writeFile(local, stub.data(), stub.size());
            writeFile(hashFile, hash.data(), hash.size());
            ++stubs;
            continue;
        }
        std::error_code sec;
        if (fresh && std::filesystem::exists(local, sec) && std::filesystem::file_size(local, sec) == bytes) {
            ++kept;
            continue;
        }
        if (!online) {
            if (err) *err = "the map server is not reachable and " + f + " is not cached";
            return false;
        }
        std::vector<uint8_t> body;
        std::string ferr;
        if (!httpGet(base + f, 0, 0, &body, &ferr) || body.size() != bytes) {
            if (err) *err = ferr.empty() ? f + ": the wrong size came" : ferr;
            return false;
        }
        writeFile(local, body.data(), body.size());
        writeFile(hashFile, hash.data(), hash.size());
        ++fetched, got += body.size();
    }
    std::printf("  map      %s from %s%s: %d file(s) fetched (%.1f MB), %d kept from the cache, %d streamed a tile at a time\n",
                name.c_str(), base.c_str(), online ? "" : " (OFFLINE: the cache)", fetched, double(got) / 1048576.0, kept, stubs);
    {
        std::lock_guard<std::mutex> l(gManMu);
        gBase = base, gDir = dir;
        // (a file the map no longer ships -- the trees whole, before they went by square -- out of the cache: the engine
        //  would read it before the squares)
        for (const auto &de : std::filesystem::directory_iterator(dir, ec)) {
            if (!de.is_regular_file(ec)) continue;
            const std::string fn = de.path().filename().string();
            if (fn == "manifest.txt" || fn.size() > 5 && fn.compare(fn.size() - 5, 5, ".hash") == 0) continue;
            if (fn.size() > 7 && fn.compare(fn.size() - 7, 7, ".vbtile") == 0) continue;
            if (!gManifest.count(fn)) {
                std::filesystem::remove(de.path(), ec);
                std::filesystem::remove(de.path().string() + ".hash", ec);
            }
        }
    }
    *localDem = dir + "/" + name + ".vbdem";
    return true;
}

bool onDemand(const std::string &localPath, std::string *err) {
    std::string base, dir, name;
    std::pair<uint64_t, std::string> want;
    {
        std::lock_guard<std::mutex> l(gManMu);
        if (gDir.empty() || localPath.compare(0, gDir.size() + 1, gDir + "/") != 0) {
            if (err) *err = localPath + " is not a streamed map's";
            return false;
        }
        name = localPath.substr(gDir.size() + 1);
        const auto it = gManifest.find(name);
        if (it == gManifest.end()) {
            if (err) *err = name + " is not in the map's manifest";
            return false;
        }
        base = gBase, dir = gDir, want = it->second;
    }
    std::string have;
    std::error_code ec;
    if (readFile(localPath + ".hash", &have) && have == want.second && std::filesystem::exists(localPath, ec) &&
        std::filesystem::file_size(localPath, ec) == want.first)
        return true;
    std::filesystem::create_directories(std::filesystem::path(localPath).parent_path(), ec);
    std::vector<uint8_t> body;
    for (int attempt = 0; attempt < 3; ++attempt)
        if (httpGet(base + name, 0, 0, &body, err) && body.size() == want.first) {
            writeFile(localPath, body.data(), body.size());
            writeFile(localPath + ".hash", want.second.data(), want.second.size());
            return true;
        }
    if (err && err->empty()) *err = name + ": the wrong size came";
    return false;
}

}  // namespace mapstream
}  // namespace v2
