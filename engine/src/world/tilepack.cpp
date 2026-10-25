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
// ONE OF EACH A THREAD: a (de)compressor handle is not to be shared between threads at once, and the ground's
// tiles are read by the clipmap's workers in parallel
struct Unpacker {
    DECOMPRESSOR_HANDLE h = nullptr;
    Unpacker() { ::CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr, &h); }
    ~Unpacker() {
        if (h) ::CloseDecompressor(h);
    }
};
struct Packer {
    COMPRESSOR_HANDLE h = nullptr;
    Packer() { ::CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr, &h); }
    ~Packer() {
        if (h) ::CloseCompressor(h);
    }
};
}  // namespace

bool tpUnpack(const uint8_t *src, size_t n, uint8_t *dst, size_t dstN) {
    thread_local Unpacker u;
    if (!u.h || !src || !dst) return false;
    SIZE_T got = 0;
    if (!::Decompress(u.h, src, n, dst, dstN, &got)) return false;
    return got == dstN;
}

bool tpPack(const uint8_t *src, size_t n, std::vector<uint8_t> *out) {
    thread_local Packer p;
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
