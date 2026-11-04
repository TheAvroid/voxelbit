// ---------------------------------------------------------------------------
// wincompat.h -- the handful of Windows C-runtime and kernel32 calls the engine uses as plain utilities, given
// their POSIX meaning on Linux (the native port, 2026-11-04). On Windows this header is empty.
//
// ONLY THE ONES WITH AN EXACT ANSWER BELONG HERE: a file offset, the exe's own path, an environment variable,
// a case-blind compare. Anything that touches windows, consoles, the registry or COM is NOT faked -- a stub that
// "succeeds" there would hide a missing feature behind a working build. Those sites carry `#ifdef _WIN32`.
//
// It sits in the precompiled header (pch.h), which is otherwise Falcor, the platform and std only -- this is the
// platform, for Linux. Files built without the PCH (netplay.cpp, lua_unity.cpp) include it themselves.
// ---------------------------------------------------------------------------
#pragma once

#ifndef _WIN32

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

#ifndef MAX_PATH
#define MAX_PATH 4096
#endif

// The integer names Windows code uses as plain widths (no handles -- a HANDLE stays a compile error on Linux)
typedef uint32_t DWORD;
typedef uint8_t BYTE;
typedef unsigned int UINT;
typedef unsigned long long ULONGLONG;

// Plain geometry the window code passes around (no behaviour: the calls that fill them are #ifdef'd)
struct RECT {
    long left, top, right, bottom;
};
struct POINT {
    long x, y;
};

// Milliseconds since an arbitrary start, monotonic, as GetTickCount / GetTickCount64 (Sleep: as long as asked)
inline ULONGLONG GetTickCount64() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return ULONGLONG(t.tv_sec) * 1000ull + ULONGLONG(t.tv_nsec) / 1000000ull;
}
inline DWORD GetTickCount() { return DWORD(GetTickCount64()); }
inline void Sleep(DWORD ms) { usleep(useconds_t(ms) * 1000u); }

// 64-bit file offsets: _FILE_OFFSET_BITS is 64 on x86-64 glibc, so off_t is already 64 bits wide
inline int _fseeki64(FILE *f, int64_t off, int whence) { return fseeko(f, off_t(off), whence); }
inline int64_t _ftelli64(FILE *f) { return int64_t(ftello(f)); }

inline int _stricmp(const char *a, const char *b) { return strcasecmp(a, b); }
inline int _strnicmp(const char *a, const char *b, size_t n) { return strncasecmp(a, b, n); }

inline int _putenv_s(const char *name, const char *value) { return setenv(name, value, 1) == 0 ? 0 : errno; }

inline int freopen_s(FILE **out, const char *path, const char *mode, FILE *stream) {
    FILE *f = std::freopen(path, mode, stream);
    if (out) *out = f;
    return f ? 0 : errno;
}

inline int fopen_s(FILE **out, const char *path, const char *mode) {
    FILE *f = std::fopen(path, mode);
    if (out) *out = f;
    return f ? 0 : errno;
}

// Does a path exist, and is it a folder -- GetFileAttributesA's two answers the engine asks for (footsteps,
// soundscape: "is this sound folder there"). Every other attribute bit reads as a plain file.
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#define FILE_ATTRIBUTE_DIRECTORY 0x10u
#define FILE_ATTRIBUTE_NORMAL 0x80u
inline DWORD GetFileAttributesA(const char *path) {
    struct stat st {};
    if (!path || stat(path, &st) != 0) return INVALID_FILE_ATTRIBUTES;
    return S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
}

// The exe's own path, as GetModuleFileNameA(nullptr, ...) gives it on Windows. Only the null module is answered.
inline unsigned long GetModuleFileNameA(void *module, char *buf, unsigned long n) {
    if (module || !buf || n == 0) return 0;
    const ssize_t got = readlink("/proc/self/exe", buf, n - 1);
    if (got <= 0) {
        buf[0] = 0;
        return 0;
    }
    buf[got] = 0;
    return (unsigned long)got;
}

#endif   // !_WIN32

// THE EXE'S BASE NAME, on either system: the part after the last '\' or '/'. main.cpp tells the players' build
// from the developer's by it ("voxelbit.exe" on Windows; "voxelbit" on Linux).
inline const char *v2ExeBaseName(const char *path) {
    const char *b = path;
    for (const char *p = path; *p; ++p)
        if (*p == '\\' || *p == '/') b = p + 1;
    return b;
}
inline bool v2IsShippedExeName(const char *base) {
#ifdef _WIN32
    return _stricmp(base, "voxelbit.exe") == 0;
#else
    return std::strcmp(base, "voxelbit") == 0;
#endif
}
