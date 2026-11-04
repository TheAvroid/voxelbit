// xpress_huff.c -- a portable decoder for the Windows Compression API's XPRESS_HUFF buffers, the format of
// world/tilepack.cpp's map tiles (VBTILE2 records).
//
// WHY THIS EXISTS (2026-11-04): tilepack.cpp unpacks with cabinet.dll's Decompress, and cabinet.dll hands the work
// to ntdll's RtlDecompressBufferEx. Wine's ntdll only knows LZNT1, so under Proton every tile came back "failed",
// DemTiles kept the tile's zeroed heights, and the whole 80 km of tahoe80CC was flat at its datum (1221.98 m;
// Windows reports 1243..3375 m for the same map). It is also the decoder the native Linux build needs, so it is
// plain C with no Windows types.
//
// THE BUFFER (measured on tahoe80CC.vbtile, a level-5 record):
//   24-byte Compression API header: bytes 0A 51 E5 C0 (magic), u16 header size (24), u16 ?, u64 chunk size,
//   u64 uncompressed size; then per chunk: u32 compressed size, and an MS-XCA "LZ77+Huffman" stream
//   (MS-XCA 2.2.4) that decodes to min(chunk size, what is left).
// The stream itself: a new 256-byte table of 4-bit code lengths (512 symbols) every 65536 output bytes.
#include "xpress_huff.h"

#include <stdint.h>
#include <string.h>

#define XH_MAGIC 0xC0E5510Au   // the bytes 0A 51 E5 C0, read little-endian
#define XH_MAX_LEN 15

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static uint64_t rd64(const uint8_t *p) { return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32); }

// One MS-XCA LZ77+Huffman stream (2.2.4): src[0..n) -> dst[0..outN). 1 on success.
static int xh_stream(const uint8_t *src, size_t n, uint8_t *dst, size_t outN) {
    static __thread uint16_t table[1 << XH_MAX_LEN];   // symbol for every 15-bit prefix
    uint8_t len[512];
    size_t in = 0, out = 0;
    while (out < outN) {
        if (in + 256 + 4 > n) return 0;
        for (int i = 0; i < 256; ++i) {
            len[2 * i] = src[in + i] & 15;
            len[2 * i + 1] = src[in + i] >> 4;
        }
        in += 256;
        // canonical codes: shortest first, then by symbol
        uint32_t entry = 0;
        for (int bl = 1; bl <= XH_MAX_LEN; ++bl)
            for (int s = 0; s < 512; ++s)
                if (len[s] == bl) {
                    const uint32_t span = 1u << (XH_MAX_LEN - bl);
                    if (entry + span > (1u << XH_MAX_LEN)) return 0;
                    for (uint32_t k = 0; k < span; ++k) table[entry + k] = (uint16_t)s;
                    entry += span;
                }
        if (entry == 0) return 0;
        for (; entry < (1u << XH_MAX_LEN); ++entry) table[entry] = 0xFFFF;   // unused prefixes: invalid input

        uint32_t bits = ((uint32_t)rd16(src + in) << 16) | rd16(src + in + 2);
        int extra = 16;
        in += 4;
        const size_t blockEnd = out + 65536 < outN ? out + 65536 : outN;
        while (out < blockEnd) {
            const uint16_t sym = table[bits >> (32 - XH_MAX_LEN)];
            if (sym == 0xFFFF) return 0;
            const int sl = len[sym];
            bits <<= sl;
            extra -= sl;
            if (extra < 0) {
                if (in + 2 > n) return 0;
                bits |= (uint32_t)rd16(src + in) << (-extra);
                extra += 16;
                in += 2;
            }
            if (sym < 256) {
                dst[out++] = (uint8_t)sym;
                continue;
            }
            const uint32_t s = sym - 256u;
            uint32_t mlen = s & 15;
            const uint32_t obits = s >> 4;
            if (mlen == 15) {
                if (in + 1 > n) return 0;
                mlen = src[in++];
                if (mlen == 255) {
                    if (in + 2 > n) return 0;
                    mlen = rd16(src + in);
                    in += 2;
                    if (mlen == 0) {   // Windows 8 and later: a 32-bit length follows
                        if (in + 4 > n) return 0;
                        mlen = rd32(src + in);
                        in += 4;
                    }
                    if (mlen < 15) return 0;
                    mlen -= 15;
                }
                mlen += 15;
            }
            mlen += 3;
            // (obits == 0: a shift by 32 is undefined in C, and the offset part is 0)
            const uint32_t off = (obits ? (bits >> (32 - obits)) : 0) + (1u << obits);
            bits = obits ? bits << obits : bits;
            extra -= (int)obits;
            if (extra < 0) {
                if (in + 2 > n) return 0;
                bits |= (uint32_t)rd16(src + in) << (-extra);
                extra += 16;
                in += 2;
            }
            if (off > out || mlen > outN - out) return 0;
            for (uint32_t i = 0; i < mlen; ++i, ++out) dst[out] = dst[out - off];   // overlap is the point
        }
    }
    return 1;
}

int xh_decompress(const uint8_t *src, size_t n, uint8_t *dst, size_t dstN, size_t *written) {
    if (written) *written = 0;
    if (!src || n < 24 || rd32(src) != XH_MAGIC) return 0;
    const uint16_t hdr = rd16(src + 4);
    const uint64_t chunk = rd64(src + 8), total = rd64(src + 16);
    if (hdr < 24 || hdr > n || chunk == 0 || total > dstN) return 0;
    size_t in = hdr, out = 0;
    while (out < total) {
        if (in + 4 > n) return 0;
        const uint32_t csize = rd32(src + in);
        in += 4;
        if (csize > n - in) return 0;
        const size_t want = (size_t)(total - out < chunk ? total - out : chunk);
        if (!xh_stream(src + in, csize, dst + out, want)) return 0;
        in += csize;
        out += want;
    }
    if (written) *written = out;
    return 1;
}

uint64_t xh_uncompressed_size(const uint8_t *src, size_t n) {
    if (!src || n < 24 || rd32(src) != XH_MAGIC) return 0;
    return rd64(src + 16);
}
