// ---------------------------------------------------------------------------
// tilepack.h -- THE WORLD'S TILES, COMPRESSED ON DISK (user 2026-10-23: "increase the map size to 100kmx100km" --
// "go ahead and build out the entire thing").
//
// The streamed ground's files were stored RAW: tahoe40's .vbtile 6.5 GB and .vboutcrops 10.9 GB, ~11.4 MB a km2
// installed -- the 2.1 GB installer was small only because Inno packs it. A 100 km block raw is ~115 GB on a
// player's disk. Packed a TILE AT A TIME (each record its own compressed blob, a table of where each starts), a read
// is still one seek and one read, then a decompress of ~200 KB -- and the block is ~7x smaller (sampled: the
// heights ~4x, the outcrops ~30-50x, mostly empty cells).
//
// THE CODEC IS WINDOWS' OWN (Compression API, cabinet.dll): nothing to ship beside the exe. Lossless -- every height
// and every rock cell comes back byte for byte.
//
// VBTILE2 / VBROCKS2: XPRESS + Huffman (fast to pack; what the map tools write and read).
// VBTILE3 / VBROCKS3: LZMS (user 2026-11-05: "the first download smaller and faster") -- the SHIPPED twins, made by
// tools/vbpack at packaging: tahoe80OA's ground 7.7 GB -> ~4.5 GB, its outcrops ~0.84 -> ~0.66 GB; a tile still
// unpacks in ~0.3 ms. VBTILE1 / VBROCKS1 (raw) still open too. tools/vbpack converts any of them into a 3.
// ---------------------------------------------------------------------------
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace v2 {

enum TpCodec : int { kTpXpress = 0, kTpLzms = 1 };

// `src` (n bytes, made by tpPack with the same codec) into `dst`, which must be exactly `dstN` bytes once unpacked --
// false otherwise. Thread-safe: each thread keeps its own decompressor per codec.
bool tpUnpack(const uint8_t *src, size_t n, uint8_t *dst, size_t dstN, int codec = kTpXpress);

// `src` packed into `out` (replaced) -- false if the codec refused. Thread-safe.
bool tpPack(const uint8_t *src, size_t n, std::vector<uint8_t> *out, int codec = kTpXpress);

}  // namespace v2
