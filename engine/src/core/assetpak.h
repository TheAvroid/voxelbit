// ---------------------------------------------------------------------------
// assetpak.h -- the SHIPPED game's models live in one archive, not loose.
//
// (user 2026-10-05: "go ahead and ... pack the assets" -- after "I want to
//  prevent anyone from being able to rip us off".) The installed game used to
// carry 4,800 .vox files any voxel editor opens. tools/package.py now packs
// them into <data root>/assets.vbpak -- each one scrambled with a key that only
// this executable holds -- and deletes the loose copies from the install.
//
// EVERY .vox READ GOES THROUGH HERE FIRST (voxel/vox.h, Bunnies' alt-look
// probe, HeldItem's strip listing). A path whose data root has no archive --
// the development tree, always -- falls straight through to the disk, so
// nothing changes for anyone working in the repository.
//
// WHAT IT IS AND IS NOT. It stops browsing, copying and opening the art with
// off-the-shelf tools. It does not stop someone determined: the key is in the
// executable, and a debugger finds it. That is the honest ceiling for any game
// a player can run; the legal protection is the copyright.
//
// The g++ probes include vox.h without the engine's .cpp files; without
// V2_ASSET_PAK (set by CMake for the engine) these are inline no-ops.
// ---------------------------------------------------------------------------
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace v2 {

#if defined(V2_ASSET_PAK)
// The file's bytes, if `path` is in an archive. False: read the disk.
bool assetPakRead(const std::string &path, std::vector<uint8_t> *out);
// Is `path` in an archive?
bool assetPakHas(const std::string &path);
// The names of the files an archive holds directly inside directory `dir`.
std::vector<std::string> assetPakList(const std::string &dir);
#else
inline bool assetPakRead(const std::string &, std::vector<uint8_t> *) { return false; }
inline bool assetPakHas(const std::string &) { return false; }
inline std::vector<std::string> assetPakList(const std::string &) { return {}; }
#endif

}  // namespace v2
