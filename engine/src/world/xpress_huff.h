// xpress_huff.h -- decode the Windows Compression API's XPRESS_HUFF buffers without Windows (see xpress_huff.c).
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// src[0..n) is one Compress() output (header included). Writes the original bytes to dst and their count to
// *written. Returns 1 on success, 0 on anything malformed or a dst too small.
int xh_decompress(const uint8_t *src, size_t n, uint8_t *dst, size_t dstN, size_t *written);

// The uncompressed size the buffer's header declares, or 0 if it is not one.
uint64_t xh_uncompressed_size(const uint8_t *src, size_t n);

#ifdef __cplusplus
}
#endif
