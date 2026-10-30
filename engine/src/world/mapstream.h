// ---------------------------------------------------------------------------
// mapstream.h -- THE MAP FROM A SERVER (user 2026-10-28: "make a 20kmx20km version of the map ... make sure this is
// being streamed"; the plan of 2026-10-25: baked sections in the cloud, the game downloads what is round the player).
//
// --map-url <base>/ names a PUBLISHED map (tools/mapserve.py serves one; voxelbit.net later): <base>/manifest.txt lists
// its files, a line each -- name, bytes, content hash. prepare() fetches the manifest, then every small file WHOLE into
// the disk cache (%LOCALAPPDATA%/voxelbit/mapcache/<map>/) -- once, and again only when the manifest's hash for it
// changes -- and leaves the GROUND (<map>.vbtile, the map's bulk) on the server: in the cache it is a STUB naming its
// URL, and DemTiles reads it a tile at a time, every tile one HTTP range request, kept in the cache as it comes
// (range()). The engine is then pointed at the cache's <map>.vbdem path, as at an installed map.
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace v2 {

namespace mapstream {
// <base>/manifest.txt, the small files, the ground's stub; *localDem the path to give the engine for --clip-dem
bool prepare(const std::string &base, std::string *localDem, std::string *err);
// a REMOTE STUB (prepare's, in place of a big file): its magic, then the URL, the bytes, the content hash -- a line each
bool readStub(const std::string &path, std::string *url, uint64_t *bytes, std::string *hash);
// bytes [off, off + len) of the file at url, through the disk cache (cacheDir: the stub's own tile folder)
bool range(const std::string &url, const std::string &cacheDir, uint64_t off, uint64_t len, std::vector<uint8_t> *out,
           std::string *err);
// ...already in that disk cache (a file test, no request)
bool rangeCached(const std::string &cacheDir, uint64_t off, uint64_t len);
// A FILE FETCHED ON DEMAND (the trees' and shrubs' 5 km squares, <map>.vbtrees.sec/<i>_<j>.vbtrees): its local path in
// the cache -> there, fresh against the manifest's hash (downloaded if not); false if it is not the map's or cannot be had
bool onDemand(const std::string &localPath, std::string *err);
// the whole file (len 0) or a range, straight from the server
bool httpGet(const std::string &url, uint64_t off, uint64_t len, std::vector<uint8_t> *out, std::string *err);
// what came over the wire this session (the log's)
uint64_t bytesFetched();
uint64_t requests();
}  // namespace mapstream

}  // namespace v2
