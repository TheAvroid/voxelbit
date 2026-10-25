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
// THE CODEC IS WINDOWS' OWN (Compression API, XPRESS + Huffman, cabinet.dll): nothing to ship beside the exe.
// Lossless -- every height and every rock cell comes back byte for byte.
//
// VBTILE2 (DemTiles) and VBROCKS2 (RockTiles) are these; VBTILE1 / VBROCKS1 still open, so a raw file keeps working.
// tools/vbpack converts one into the other.
// ---------------------------------------------------------------------------
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace v2 {

// `src` (n bytes, made by tpPack) into `dst`, which must be exactly `dstN` bytes once unpacked -- false otherwise.
// Thread-safe: each thread keeps its own decompressor.
bool tpUnpack(const uint8_t *src, size_t n, uint8_t *dst, size_t dstN);

// `src` packed into `out` (replaced) -- false if the codec refused. Thread-safe.
bool tpPack(const uint8_t *src, size_t n, std::vector<uint8_t> *out);

}  // namespace v2
