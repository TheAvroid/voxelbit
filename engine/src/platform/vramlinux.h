// ---------------------------------------------------------------------------
// vramlinux.h -- this process's video memory and its budget on Linux, through NVML (the native port, 2026-11-04).
//
// WHY IT MATTERS: the VRAM shed and the headroom guard (vramNow's callers) are what keep the tree slots under the
// card -- run.bat's 11-01 note is the NVIDIA driver faulting at 0.2-0.5 GB under budget. On Windows DXGI answers;
// Linux has no DXGI, and a Vulkan memory-budget query would mean reaching under slang-gfx for the VkPhysicalDevice.
// NVML ships with the NVIDIA driver (libnvidia-ml.so.1) and answers per process, which is what DXGI's numbers are:
//   use    = this process's own graphics memory  (nvmlDeviceGetGraphicsRunningProcesses, matched by pid)
//   budget = what is free + what this process already holds = the card less every OTHER process's share
// DXGI's Budget is the OS's figure for the same thing ("what this process may use"), so the two agree on a quiet
// machine and both shrink when something else on the desktop takes memory.
//
// Loaded at run time (dlopen): no NVML -- another vendor's GPU, a container without it -- and every answer is
// "unknown", which every caller already handles (the Proton build ran that way).
// ---------------------------------------------------------------------------
#pragma once

#ifndef _WIN32

#include <dlfcn.h>
#include <unistd.h>

#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace v2::vramlinux {

struct Nvml {
    struct Memory {
        unsigned long long total, free, used;
    };
    struct Process {   // nvmlProcessInfo_t (v2/v3)
        unsigned int pid;
        unsigned long long usedGpuMemory;
        unsigned int gpuInstanceId, computeInstanceId;
    };
    using InitFn = int (*)();
    using CountFn = int (*)(unsigned int *);
    using HandleFn = int (*)(unsigned int, void **);
    using NameFn = int (*)(void *, char *, unsigned int);
    using MemFn = int (*)(void *, Memory *);
    using ProcFn = int (*)(void *, unsigned int *, Process *);

    void *lib = nullptr, *dev = nullptr;
    MemFn mem = nullptr;
    ProcFn procs = nullptr;
    bool ok = false;

    // the device named `adapter` (Falcor's adapter name), or the first one
    explicit Nvml(const std::string &adapter) {
        lib = dlopen("libnvidia-ml.so.1", RTLD_NOW | RTLD_LOCAL);
        if (!lib) return;
        auto init = reinterpret_cast<InitFn>(dlsym(lib, "nvmlInit_v2"));
        auto count = reinterpret_cast<CountFn>(dlsym(lib, "nvmlDeviceGetCount_v2"));
        auto handle = reinterpret_cast<HandleFn>(dlsym(lib, "nvmlDeviceGetHandleByIndex_v2"));
        auto name = reinterpret_cast<NameFn>(dlsym(lib, "nvmlDeviceGetName"));
        mem = reinterpret_cast<MemFn>(dlsym(lib, "nvmlDeviceGetMemoryInfo"));
        procs = reinterpret_cast<ProcFn>(dlsym(lib, "nvmlDeviceGetGraphicsRunningProcesses_v3"));
        if (!procs) procs = reinterpret_cast<ProcFn>(dlsym(lib, "nvmlDeviceGetGraphicsRunningProcesses_v2"));
        if (!init || !count || !handle || !mem || init() != 0) return;
        unsigned int n = 0;
        if (count(&n) != 0 || n == 0) return;
        for (unsigned int i = 0; i < n; ++i) {
            void *d = nullptr;
            if (handle(i, &d) != 0) continue;
            if (!dev) dev = d;   // the first, unless a name matches below
            char nm[96] = {};
            if (name && name(d, nm, sizeof nm) == 0 && !adapter.empty() && adapter.find(nm) != std::string::npos) {
                dev = d;
                break;
            }
        }
        ok = dev != nullptr;
    }

    // bytes: this process's graphics memory (0 when NVML does not list it yet), and the device's own figures
    bool query(unsigned long long *ours, Memory *m) const {
        if (!ok || mem(dev, m) != 0) return false;
        *ours = 0;
        if (procs) {
            std::vector<Process> list(64);
            unsigned int n = unsigned(list.size());
            if (procs(dev, &n, list.data()) == 0) {
                const unsigned int me = unsigned(getpid());
                for (unsigned int i = 0; i < n && i < list.size(); ++i)
                    if (list[i].pid == me) *ours = list[i].usedGpuMemory;
            }
        }
        return true;
    }
};

inline Nvml &nvml(const std::string &adapter) {
    static Nvml n(adapter);
    return n;
}

// GB, as vramNow / vramGB give them: this process's use and its budget
inline bool query(const std::string &adapter, double *useGB, double *budgetGB, double *totalGB = nullptr) {
    static std::mutex mu;   // (NVML is thread-safe; the static's first use is the only thing to guard)
    std::lock_guard<std::mutex> l(mu);
    Nvml &n = nvml(adapter);
    unsigned long long ours = 0;
    Nvml::Memory m{};
    if (!n.query(&ours, &m)) return false;
    const double g = 1024.0 * 1024.0 * 1024.0;
    *useGB = double(ours) / g;
    *budgetGB = double(m.free + ours) / g;
    if (totalGB) *totalGB = double(m.total) / g;
    return true;
}

}  // namespace v2::vramlinux

#endif  // !_WIN32
