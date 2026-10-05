// ---------------------------------------------------------------------------
// sampleprof.h -- a sampling CPU profiler with no admin rights and no tools.
//
// (2026-10-02, "optimize the terrain generation".) xperf needs the kernel
// logger and the dev account is not an administrator, so this does what a
// sampling profiler does from inside the process: a thread wakes every
// millisecond, suspends each registered thread, reads its context and walks
// its stack, resumes it -- and at the end the addresses are named from the
// PDB, down to the INNERMOST INLINED function and its source line, which is
// the only useful answer in a Release build where the whole terrain is
// inlined into ColumnStack::gather.
//
// V2_SAMPLE_PROF=1 turns it on; the mesh workers register themselves and
// --stats prints the report: self time by innermost function and by line,
// INCLUSIVE time by every function (inlined ones too) on the stack.
//
// NOTHING IS ALLOCATED, AND NO LOCK TAKEN, WHILE A THREAD IS SUSPENDED: a
// suspended thread may be holding the heap lock or the loader's, and the
// sampler waiting on it would wait forever. So the walk is done by hand --
// the exe's own .pdata searched directly, RtlVirtualUnwind (lock-free) to
// step -- into a fixed array, and only exe frames are walked. A frame outside
// the exe (memmove, ntdll) is stepped as a leaf: the return address at RSP.
// ---------------------------------------------------------------------------
#pragma once

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dbghelp.h>
#include <timeapi.h>
#pragma comment(lib, "dbghelp.lib")
#pragma comment(lib, "winmm.lib")

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

extern "C" IMAGE_DOS_HEADER __ImageBase;

namespace v2 {
namespace sampleprof {

constexpr int kDepth = 24;
using Stack = std::array<uint64_t, kDepth>;   // innermost first, 0-terminated

struct State {
    std::mutex mx;
    std::vector<HANDLE> threads;
    std::vector<Stack> samples;
    std::atomic<bool> stop{false};
    std::thread th;
    bool running = false;
};
inline State &st() {
    static State s;
    return s;
}
inline bool enabled() {
    static const bool on = std::getenv("V2_SAMPLE_PROF") != nullptr;
    return on;
}

struct Image {
    uint64_t base = 0, end = 0;
    const RUNTIME_FUNCTION *fn = nullptr;
    size_t count = 0;
    Image() {
        base = uint64_t(&__ImageBase);
        const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(
            reinterpret_cast<const char *>(&__ImageBase) + __ImageBase.e_lfanew);
        end = base + nt->OptionalHeader.SizeOfImage;
        const IMAGE_DATA_DIRECTORY &d = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
        fn = reinterpret_cast<const RUNTIME_FUNCTION *>(base + d.VirtualAddress);
        count = d.Size / sizeof(RUNTIME_FUNCTION);
    }
    bool has(uint64_t a) const { return a >= base && a < end; }
    // .pdata is sorted by BeginAddress -- a binary search, no lock.
    const RUNTIME_FUNCTION *lookup(uint64_t a) const {
        const DWORD rva = DWORD(a - base);
        size_t lo = 0, hi = count;
        while (lo < hi) {
            const size_t mid = (lo + hi) / 2;
            if (rva < fn[mid].BeginAddress) hi = mid;
            else if (rva >= fn[mid].EndAddress) lo = mid + 1;
            else return &fn[mid];
        }
        return nullptr;
    }
};

// Walk a suspended thread's stack into `out`. Exe frames only, past the first.
inline void walk(const Image &img, CONTEXT c, Stack *out) {
    out->fill(0);
    for (int n = 0; n < kDepth; ++n) {
        const uint64_t pc = c.Rip;
        if (!pc) break;
        (*out)[size_t(n)] = pc;
        const RUNTIME_FUNCTION *rf = img.has(pc) ? img.lookup(pc) : nullptr;
        if (!rf) {
            // a leaf (or a frame outside the exe): the return address is at RSP
            if (!c.Rsp) break;
            c.Rip = *reinterpret_cast<const uint64_t *>(c.Rsp);
            c.Rsp += 8;
            if (!img.has(c.Rip)) break;   // only one hop outside, back into the exe
            continue;
        }
        void *hd = nullptr;
        DWORD64 est = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, img.base, pc, const_cast<PRUNTIME_FUNCTION>(rf), &c, &hd, &est,
                         nullptr);
        if (!img.has(c.Rip)) break;
    }
}

inline void samplerLoop() {
    State &s = st();
    const Image img;
    std::vector<HANDLE> hs;
    std::vector<Stack> got;
    timeBeginPeriod(1);
    while (!s.stop.load(std::memory_order_relaxed)) {
        {
            std::lock_guard<std::mutex> lk(s.mx);
            hs = s.threads;
        }
        got.resize(hs.size());
        size_t k = 0;
        for (HANDLE h : hs) {
            if (SuspendThread(h) == DWORD(-1)) continue;
            CONTEXT c{};
            c.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
            const bool ok = GetThreadContext(h, &c) != 0;
            if (ok) walk(img, c, &got[k]);
            ResumeThread(h);
            if (ok) ++k;
        }
        {
            std::lock_guard<std::mutex> lk(s.mx);
            s.samples.insert(s.samples.end(), got.begin(), got.begin() + long(k));
        }
        Sleep(1);
    }
    timeEndPeriod(1);
}

// Call from the thread to be sampled, once.
inline void registerThisThread() {
    if (!enabled()) return;
    HANDLE h = nullptr;
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &h,
                         THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0))
        return;
    State &s = st();
    std::lock_guard<std::mutex> lk(s.mx);
    s.threads.push_back(h);
    if (!s.running) {
        s.running = true;
        s.th = std::thread(samplerLoop);
    }
}

// Stop sampling and print. Safe to call when off.
inline void report(int topN = 45) {
    if (!enabled()) return;
    State &s = st();
    s.stop = true;
    if (s.th.joinable()) s.th.join();
    std::vector<Stack> samples;
    {
        std::lock_guard<std::mutex> lk(s.mx);
        samples.swap(s.samples);
    }
    if (samples.empty()) return;
    const uint64_t total = samples.size();
    const HANDLE proc = GetCurrentProcess();
    SymSetOptions(SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES | SYMOPT_UNDNAME);
    SymInitialize(proc, nullptr, TRUE);

    // Per address: the innermost name, its line, and every name on the inline
    // chain plus the outer function (for inclusive time). Cached -- a profile
    // has a few thousand distinct addresses and a hundred thousand samples.
    struct Names {
        std::string inner, line;
        std::vector<std::string> chain;
    };
    std::unordered_map<uint64_t, Names> cache;
    alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 512];
    SYMBOL_INFO *sym = reinterpret_cast<SYMBOL_INFO *>(buf);
    const auto fresh = [&] {
        std::memset(buf, 0, sizeof(buf));
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 511;
    };
    const auto lineStr = [](const IMAGEHLP_LINE64 &ln) {
        std::string f = ln.FileName ? ln.FileName : "?";
        const size_t cut = f.find_last_of("\\/");
        if (cut != std::string::npos) f = f.substr(cut + 1);
        return f + ":" + std::to_string(ln.LineNumber);
    };
    const auto names = [&](uint64_t a) -> const Names & {
        auto it = cache.find(a);
        if (it != cache.end()) return it->second;
        Names nm;
        nm.inner = "?";
        nm.line = "?";
        DWORD64 disp = 0;
        DWORD d32 = 0;
        fresh();
        std::string outer = "?";
        if (SymFromAddr(proc, a, &disp, sym)) outer = sym->Name;
        const DWORD inl = SymAddrIncludeInlineTrace(proc, a);
        bool first = true;
        if (inl) {
            DWORD ctx = 0, idx = 0;
            if (SymQueryInlineTrace(proc, a, 0, a, a, &ctx, &idx)) {
                for (DWORD q = 0; q < inl; ++q, ++ctx) {
                    fresh();
                    if (!SymFromInlineContext(proc, a, ctx, &disp, sym)) continue;
                    nm.chain.push_back(sym->Name);
                    if (first) {
                        nm.inner = sym->Name;
                        IMAGEHLP_LINE64 ln{};
                        ln.SizeOfStruct = sizeof(ln);
                        if (SymGetLineFromInlineContext(proc, a, ctx, 0, &d32, &ln)) nm.line = lineStr(ln);
                        first = false;
                    }
                }
            }
        }
        nm.chain.push_back(outer);
        if (first) {
            nm.inner = outer;
            IMAGEHLP_LINE64 ln{};
            ln.SizeOfStruct = sizeof(ln);
            if (SymGetLineFromAddr64(proc, a, &d32, &ln)) nm.line = lineStr(ln);
        }
        return cache.emplace(a, std::move(nm)).first->second;
    };

    std::unordered_map<std::string, uint64_t> self, byLine, incl, firstOurs;
    std::unordered_set<std::string> seen;
    for (const Stack &stk : samples) {
        const Names &top = names(stk[0]);
        ++self[top.inner];
        ++byLine[top.line];
        seen.clear();
        for (int f = 0; f < kDepth && stk[size_t(f)]; ++f) {
            const Names &nm = names(stk[size_t(f)]);
            for (const std::string &n : nm.chain)
                if (seen.insert(n).second) ++incl[n];
        }
        // a sample in a std:: or CRT helper, named by the first frame that is ours
        for (int f = 0; f < kDepth && stk[size_t(f)]; ++f) {
            const Names &nm = names(stk[size_t(f)]);
            if (nm.inner.rfind("std::", 0) == 0 || nm.inner == "?" || nm.inner.rfind("mem", 0) == 0) continue;
            ++firstOurs[nm.inner + "  @ " + nm.line];
            break;
        }
    }
    SymCleanup(proc);

    const auto print = [&](const char *title, const std::unordered_map<std::string, uint64_t> &m) {
        std::vector<std::pair<uint64_t, std::string>> v;
        for (const auto &kv : m) v.push_back({kv.second, kv.first});
        std::sort(v.begin(), v.end(), [](const auto &x, const auto &y) { return x.first > y.first; });
        std::printf("  -- %s (%llu samples) --\n", title, (unsigned long long)total);
        for (int i = 0; i < topN && i < int(v.size()); ++i)
            std::printf("  %5.1f%%  %s\n", 100.0 * double(v[size_t(i)].first) / double(total),
                        v[size_t(i)].second.substr(0, 160).c_str());
    };
    std::printf("\n=== SAMPLE PROFILE (V2_SAMPLE_PROF) ===\n");
    print("SELF, innermost function", self);
    print("SELF, source line", byLine);
    print("SELF, by first non-std frame (who called the helper)", firstOurs);
    print("INCLUSIVE, every function on the stack", incl);
    std::fflush(stdout);
}

}  // namespace sampleprof
}  // namespace v2
#else
namespace v2 {
namespace sampleprof {
inline void registerThisThread() {}
inline void report(int = 45) {}
}  // namespace sampleprof
}  // namespace v2
#endif
