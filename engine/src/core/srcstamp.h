#pragma once
// ---------------------------------------------------------------------------
// srcstamp.h -- a cache key that outlives a rebuild which did not touch the
// code the cache depends on.
//
// (user 2026-09-29: "go ahead and implement everything" -- the boot-time
//  pass. The last recorded boot was 48.4 s against a 30-40 s warm one, and
//  the difference was the caches going cold after every build.)
//
// WHY THE BUILD STAMP WAS THERE. The processed cover (%TEMP%/voxelbit-cache/
// *.processed) and the generated models (genmodels-*.bin) are pure functions
// of their inputs AND of the code that computes them. __DATE__ __TIME__ was the
// cheap way to put "the code" in the key: it is right, and it throws both
// caches away on every build of anything -- 2.5 s of cover and ~7 s of
// generation on the first launch after each one, which during development is
// most launches.
//
// WHAT REPLACES IT, WHEN IT CAN. A hash of the SOURCE FILES that code lives in,
// read from the tree beside the data root (engine/src/...). The generators are
// self-contained headers -- each includes only voxel/vox.h or another
// generator -- so the list is small and complete.
//
// AND WHEN IT CANNOT VOUCH FOR THE BINARY, IT SAYS SO. A source file NEWER THAN
// THE RUNNING EXE may not be in it: an edit saved and not yet built. Keying on
// that edit would file the OLD code's output under the NEW code's name, and the
// next build would read it back as current -- the stale-models bug of
// 2026-09-28 ("I see old tree assets") by another road. So any missing file, or
// any file newer than the exe, returns "" and the caller keeps the build
// stamp. A packaged install has no engine/src at all and always takes that
// branch, which is exactly the behaviour it had before.
//
// `regions` narrows a big file to the part that matters: {file, first line
// that starts it, first line after it}. Missing markers are a refusal, not a
// guess.
// ---------------------------------------------------------------------------
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "core/assetroot.h"

namespace v2 {

struct SrcRegion {
    const char *file;    // repository-relative, e.g. "engine/src/world/world.h"
    const char *begin;   // "" = the whole file
    const char *end;     // "" = to the end of the file
};

inline std::string sourceStamp(const std::vector<SrcRegion> &parts) {
    std::error_code ec;
    const std::filesystem::path exe = Falcor::getExecutablePath();
    const auto exeTime = std::filesystem::last_write_time(exe, ec);
    if (ec) return {};
    uint64_t h = 1469598103934665603ull;   // FNV-1a
    auto mix = [&h](const char *p, size_t n) {
        for (size_t i = 0; i < n; ++i) h = (h ^ uint8_t(p[i])) * 1099511628211ull;
    };
    for (const SrcRegion &r : parts) {
        const std::filesystem::path path = asset(r.file);
        const auto t = std::filesystem::last_write_time(path, ec);
        if (ec || t > exeTime) return {};
        std::string text;
        {
            FILE *f = std::fopen(path.string().c_str(), "rb");
            if (!f) return {};
            char buf[1 << 16];
            for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
            std::fclose(f);
        }
        size_t b = 0, e = text.size();
        if (r.begin && *r.begin) {
            b = text.find(r.begin);
            if (b == std::string::npos) return {};
        }
        if (r.end && *r.end) {
            e = text.find(r.end, b);
            if (e == std::string::npos) return {};
        }
        mix(r.file, std::char_traits<char>::length(r.file));
        mix(text.data() + b, e - b);
    }
    char out[24];
    std::snprintf(out, sizeof out, "src%016llx", static_cast<unsigned long long>(h));
    return out;
}

}   // namespace v2
