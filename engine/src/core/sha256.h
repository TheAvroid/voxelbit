// ---------------------------------------------------------------------------
// sha256.h -- SHA-256, HMAC-SHA256 and PBKDF2-HMAC-SHA256, header-only (the native Linux port, 2026-11-04).
//
// Windows builds use bcrypt.dll for these (platform/netplay.cpp's login, platform/license.h's PC id). Linux has no
// system crypto API in libc, and three small functions are not worth an OpenSSL dependency on every player's
// machine. Checked against FIPS 180-4's "abc" and multi-block vectors, RFC 4231 (HMAC) and RFC 7914 section 11
// (PBKDF2-HMAC-SHA256) -- see tools/ or the port's notes for the test.
// ---------------------------------------------------------------------------
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>

namespace v2::sha256 {

struct Ctx {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    unsigned char buf[64] = {};
    size_t used = 0;
    uint64_t total = 0;

    static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
    void block(const unsigned char *p) {
        static const uint32_t K[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
        for (int i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
            const uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
        }
        h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e, h[5] += f, h[6] += g, h[7] += hh;
    }
    void update(const void *data, size_t n) {
        const unsigned char *p = static_cast<const unsigned char *>(data);
        total += n;
        while (n) {
            const size_t take = std::min(n, size_t(64) - used);
            std::memcpy(buf + used, p, take);
            used += take, p += take, n -= take;
            if (used == 64) block(buf), used = 0;
        }
    }
    void finish(unsigned char out[32]) {
        const uint64_t bits = total * 8;
        const unsigned char pad = 0x80, zero = 0;
        update(&pad, 1);
        while (used != 56) update(&zero, 1);
        unsigned char len[8];
        for (int i = 0; i < 8; ++i) len[i] = (unsigned char)(bits >> (56 - 8 * i));
        update(len, 8);
        for (int i = 0; i < 8; ++i)
            for (int j = 0; j < 4; ++j) out[4 * i + j] = (unsigned char)(h[i] >> (24 - 8 * j));
    }
};

inline void hash(const void *data, size_t n, unsigned char out[32]) {
    Ctx c;
    c.update(data, n);
    c.finish(out);
}

inline void hmac(const void *key, size_t keyN, const void *msg, size_t msgN, unsigned char out[32]) {
    unsigned char k[64] = {};
    if (keyN > 64) hash(key, keyN, k);
    else std::memcpy(k, key, keyN);
    unsigned char ipad[64], opad[64];
    for (int i = 0; i < 64; ++i) ipad[i] = k[i] ^ 0x36, opad[i] = k[i] ^ 0x5c;
    unsigned char inner[32];
    Ctx a;
    a.update(ipad, 64), a.update(msg, msgN), a.finish(inner);
    Ctx b;
    b.update(opad, 64), b.update(inner, 32), b.finish(out);
    std::memset(k, 0, sizeof k);
}

// PBKDF2-HMAC-SHA256 (RFC 8018), out[outN]
inline void pbkdf2(const void *pass, size_t passN, const void *salt, size_t saltN, uint32_t rounds, unsigned char *out,
                   size_t outN) {
    std::string s(static_cast<const char *>(salt), saltN);
    for (uint32_t blockIx = 1; outN; ++blockIx) {
        std::string sb = s;
        for (int i = 3; i >= 0; --i) sb.push_back(char((blockIx >> (8 * i)) & 0xff));
        unsigned char u[32], t[32];
        hmac(pass, passN, sb.data(), sb.size(), u);
        std::memcpy(t, u, 32);
        for (uint32_t r = 1; r < rounds; ++r) {
            hmac(pass, passN, u, 32, u);
            for (int i = 0; i < 32; ++i) t[i] ^= u[i];
        }
        const size_t take = std::min(outN, size_t(32));
        std::memcpy(out, t, take);
        out += take, outN -= take;
    }
}

}  // namespace v2::sha256
