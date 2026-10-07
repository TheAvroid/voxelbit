// ---------------------------------------------------------------------------
// assetpak.cpp -- reading tools/package.py's assets.vbpak. See assetpak.h.
//
// THE FORMAT (little-endian), written by tools/pack_assets.py:
//   header  "VBPK"  u32 version (1)  u32 count  u64 indexOffset  u32 indexSize
//   data    each file's bytes, scrambled with nonce = its own offset
//   index   at indexOffset, scrambled with nonce kIndexNonce:
//           count x { u16 keyLen, key bytes, u64 offset, u32 size }
// A key is the path below the data root, lower case, '/' separated:
//   game/assets/life/bear/walk/00.vox
//
// THE SCRAMBLE is a keystream XOR: byte i of a blob with nonce n is byte (i%8)
// of mix(K ^ n*gold + i/8), mix being splitmix64's finaliser. pack_assets.py
// computes exactly the same stream -- change one, change both.
// ---------------------------------------------------------------------------
#include "core/assetpak.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>

namespace v2 {

namespace {

constexpr uint64_t kGold = 0x9E3779B97F4A7C15ull;
constexpr uint64_t kIndexNonce = 0x494E4445584B4559ull;

inline uint64_t mix(uint64_t z) {
    z += kGold;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

// Assembled when asked for, never stored whole -- a string search of the
// executable does not find it. (A debugger does; see assetpak.h.)
inline uint64_t packKey() { return mix(0x76B1E5A3C0D2F481ull) ^ 0x3A5F0C9E7B1D2846ull; }

void unscramble(uint8_t *p, size_t n, uint64_t nonce) {
    const uint64_t k = packKey() ^ (nonce * kGold);
    size_t i = 0;
    for (uint64_t block = 0; i < n; ++block) {
        const uint64_t w = mix(k + block);
        for (int b = 0; b < 8 && i < n; ++b, ++i) p[i] ^= uint8_t(w >> (8 * b));
    }
}

struct Entry {
    uint64_t offset;
    uint32_t size;
};

struct Pak {
    std::FILE *f = nullptr;
    std::mutex mu;   // one handle, shared by the loaders' worker threads
    std::unordered_map<std::string, Entry> files;
    ~Pak() {
        if (f) std::fclose(f);
    }
};

std::mutex gMu;
std::unordered_map<std::string, std::unique_ptr<Pak>> gPaks;   // data root -> archive, or null: none

// "C:\X\data\game\assets\life\bear.vox" -> root "c:/x/data/", key "game/assets/life/bear.vox".
// False for a path that is not under a packed tree.
bool split(const std::string &path, std::string *root, std::string *key) {
    std::string s = path;
    for (char &c : s) {
        if (c == '\\') c = '/';
        c = char(std::tolower(int(uint8_t(c))));
    }
    for (size_t at; (at = s.find("/./")) != std::string::npos;) s.erase(at, 2);
    for (size_t at; (at = s.find("//", 1)) != std::string::npos;) s.erase(at, 1);   // not a UNC prefix
    static const char *const kTops[] = {"game/assets/", "source/wip/"};
    size_t best = std::string::npos;
    for (const char *top : kTops) {
        for (size_t at = s.find(top); at != std::string::npos; at = s.find(top, at + 1))
            if (at == 0 || s[at - 1] == '/') {
                best = std::min(best, at);
                break;
            }
    }
    if (best == std::string::npos) return false;
    *root = s.substr(0, best);
    *key = s.substr(best);
    return true;
}

template <class T>
bool readPod(std::FILE *f, T *v) {
    return std::fread(v, sizeof(T), 1, f) == 1;
}

Pak *pakFor(const std::string &root) {
    std::lock_guard<std::mutex> lk(gMu);
    auto it = gPaks.find(root);
    if (it != gPaks.end()) return it->second.get();
    std::unique_ptr<Pak> pak;
    if (std::FILE *f = std::fopen((root + "assets.vbpak").c_str(), "rb")) {
        char magic[4] = {};
        uint32_t version = 0, count = 0, indexSize = 0;
        uint64_t indexOffset = 0;
        bool ok = std::fread(magic, 1, 4, f) == 4 && std::memcmp(magic, "VBPK", 4) == 0 &&
                  readPod(f, &version) && version == 1 && readPod(f, &count) &&
                  readPod(f, &indexOffset) && readPod(f, &indexSize);
        std::vector<uint8_t> idx(indexSize);
        ok = ok && _fseeki64(f, int64_t(indexOffset), SEEK_SET) == 0 &&
             std::fread(idx.data(), 1, idx.size(), f) == idx.size();
        if (ok) {
            unscramble(idx.data(), idx.size(), kIndexNonce);
            pak = std::make_unique<Pak>();
            size_t p = 0;
            for (uint32_t i = 0; i < count && ok; ++i) {
                uint16_t len = 0;
                if (p + 2 > idx.size()) { ok = false; break; }
                std::memcpy(&len, &idx[p], 2);
                p += 2;
                if (p + len + 12 > idx.size()) { ok = false; break; }
                std::string key(reinterpret_cast<const char *>(&idx[p]), len);
                p += len;
                Entry e{};
                std::memcpy(&e.offset, &idx[p], 8);
                std::memcpy(&e.size, &idx[p + 8], 4);
                p += 12;
                pak->files.emplace(std::move(key), e);
            }
        }
        if (ok) {
            pak->f = f;
            std::printf("  assets   %zu files from %sassets.vbpak%c", pak->files.size(), root.c_str(), 10);
        } else {
            std::fprintf(stderr, "v2: %sassets.vbpak is damaged -- the models will not load%c",
                         root.c_str(), 10);
            pak.reset();
            std::fclose(f);
        }
    }
    Pak *raw = pak.get();
    gPaks.emplace(root, std::move(pak));
    return raw;
}

}  // namespace

bool assetPakRead(const std::string &path, std::vector<uint8_t> *out) {
    std::string root, key;
    if (!split(path, &root, &key)) return false;
    Pak *pak = pakFor(root);
    if (!pak) return false;
    const auto it = pak->files.find(key);
    if (it == pak->files.end()) return false;
    out->resize(it->second.size);
    {
        std::lock_guard<std::mutex> lk(pak->mu);
        if (_fseeki64(pak->f, int64_t(it->second.offset), SEEK_SET) != 0 ||
            std::fread(out->data(), 1, out->size(), pak->f) != out->size()) {
            out->clear();
            return false;
        }
    }
    unscramble(out->data(), out->size(), it->second.offset);
    return true;
}

bool assetPakHas(const std::string &path) {
    std::string root, key;
    if (!split(path, &root, &key)) return false;
    Pak *pak = pakFor(root);
    return pak && pak->files.count(key) != 0;
}

std::vector<std::string> assetPakList(const std::string &dir) {
    std::vector<std::string> out;
    std::string root, key;
    if (!split(dir + "/", &root, &key)) return out;
    Pak *pak = pakFor(root);
    if (!pak) return out;
    for (const auto &kv : pak->files) {
        const std::string &k = kv.first;
        if (k.size() > key.size() && k.compare(0, key.size(), key) == 0 &&
            k.find('/', key.size()) == std::string::npos)
            out.push_back(k.substr(key.size()));
    }
    return out;
}

}  // namespace v2
