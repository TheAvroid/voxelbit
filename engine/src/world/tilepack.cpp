// ---------------------------------------------------------------------------
// tilepack.cpp -- see tilepack.h.
// ---------------------------------------------------------------------------
#include "world/tilepack.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <compressapi.h>

namespace v2 {

namespace {
DWORD algo(int codec) { return codec == kTpLzms ? COMPRESS_ALGORITHM_LZMS : COMPRESS_ALGORITHM_XPRESS_HUFF; }
// ONE OF EACH A THREAD (and a codec): a (de)compressor handle is not to be shared between threads at once, and the
// ground's tiles are read by the clipmap's workers in parallel
struct Unpacker {
    DECOMPRESSOR_HANDLE h = nullptr;
    explicit Unpacker(int codec) { ::CreateDecompressor(algo(codec), nullptr, &h); }
    ~Unpacker() {
        if (h) ::CloseDecompressor(h);
    }
};
struct Packer {
    COMPRESSOR_HANDLE h = nullptr;
    explicit Packer(int codec) { ::CreateCompressor(algo(codec), nullptr, &h); }
    ~Packer() {
        if (h) ::CloseCompressor(h);
    }
};
}  // namespace

bool tpUnpack(const uint8_t *src, size_t n, uint8_t *dst, size_t dstN, int codec) {
    thread_local Unpacker ux(kTpXpress), ul(kTpLzms);
    const Unpacker &u = codec == kTpLzms ? ul : ux;
    if (!u.h || !src || !dst) return false;
    SIZE_T got = 0;
    if (!::Decompress(u.h, src, n, dst, dstN, &got)) return false;
    return got == dstN;
}

bool tpPack(const uint8_t *src, size_t n, std::vector<uint8_t> *out, int codec) {
    thread_local Packer px(kTpXpress), pl(kTpLzms);
    const Packer &p = codec == kTpLzms ? pl : px;
    if (!p.h || !out) return false;
    SIZE_T need = 0;
    // ask the size first (fails with ERROR_INSUFFICIENT_BUFFER and the worst case), then pack into it
    ::Compress(p.h, src, n, nullptr, 0, &need);
    if (need == 0) return false;
    out->resize(need);
    SIZE_T used = 0;
    if (!::Compress(p.h, src, n, out->data(), out->size(), &used)) return false;
    out->resize(used);
    return true;
}

}  // namespace v2
