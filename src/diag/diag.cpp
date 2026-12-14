#include "diag/diag.h"

#include <3ds.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>

extern "C" {
extern u32 __ctru_heap_size;
extern u32 __ctru_linear_heap_size;
}

namespace diag {
namespace {

struct ThreadArg {
    volatile int ranOn = -1;
};

void probeThread(void* p) {
    static_cast<ThreadArg*>(p)->ranOn = svcGetProcessorID();
}

CoreProbe probeCore(int core) {
    CoreProbe c{core, false, -1};
    ThreadArg arg;
    Thread t = threadCreate(probeThread, &arg, 8 * 1024, 0x30, core, false);
    if (!t) return c;
    c.created = true;
    threadJoin(t, 1000000000ULL);  // 1 s
    threadFree(t);
    c.ranOn = arg.ranOn;
    return c;
}

u32 largestMalloc() {
    // Binary search for the largest single block the heap will hand out.
    u32 lo = 0, hi = __ctru_heap_size;
    while (hi - lo > 64 * 1024) {
        u32 mid = lo + (hi - lo) / 2;
        void* p = malloc(mid);
        if (p) { free(p); lo = mid; } else { hi = mid; }
    }
    return lo;
}

// Fixed integer + float workload; returns elapsed system ticks.
u64 bench() {
    volatile u32 acc = 1;
    volatile float f = 1.0f;
    u64 t0 = svcGetSystemTick();
    for (u32 i = 0; i < 4000000; ++i) {
        acc = acc * 1664525u + 1013904223u;
        f = f * 1.0000001f + 0.5f;
    }
    return svcGetSystemTick() - t0;
}

double mib(u32 b) { return b / (1024.0 * 1024.0); }
double ms(u64 ticks) { return ticks * 1000.0 / SYSCLOCK_ARM11; }

} // namespace

void run(Results& r) {
    memset(&r, 0, sizeof r);
    r.homebrew = envIsHomebrew();
    r.appRegionSize = osGetMemRegionSize(MEMREGION_APPLICATION);
    r.appRegionUsed = osGetMemRegionUsed(MEMREGION_APPLICATION);
    r.heapSize = __ctru_heap_size;
    r.linearHeapSize = __ctru_linear_heap_size;
    r.linearFree = linearSpaceFree();
    r.largestMalloc = largestMalloc();

    r.cpuLimitResult = APT_SetAppCpuTimeLimit(30);
    // Old 3DS has two cores and no speedup: probe only what exists.
    bool isNew = false;
    APT_CheckNew3DS(&isNew);
    const int cores[4] = {-2, 1, 2, 3};
    for (int i = 0; i < (isNew ? 4 : 2); ++i) r.cores[i] = probeCore(cores[i]);

    if (isNew) {
        osSetSpeedupEnable(false);
        svcSleepThread(10 * 1000 * 1000);
        r.benchTicksSlow = bench();
        osSetSpeedupEnable(true);
        svcSleepThread(10 * 1000 * 1000);
    }
    r.benchTicksFast = bench();

    r.irrstResult = irrstInit();
}

void format(const Results& r, char* buf, unsigned size) {
    int n = 0;
    auto add = [&](const char* fmt, auto... args) {
        if (n < (int)size) n += snprintf(buf + n, size - n, fmt, args...);
    };
    add("envIsHomebrew: %d\n", r.homebrew ? 1 : 0);
    add("APP region: size %.1f MiB, used %.1f MiB\n", mib(r.appRegionSize), mib(r.appRegionUsed));
    add("heap+linear total: %.1f MiB\n", mib(r.heapSize + r.linearHeapSize));
    add("heap %.1f MiB (largest malloc %.1f MiB)\n", mib(r.heapSize), mib(r.largestMalloc));
    add("linear heap %.1f MiB, free %.1f MiB\n", mib(r.linearHeapSize), mib(r.linearFree));
    add("VRAM free %.2f MiB\n", mib(r.vramFree));
    add("APT_SetAppCpuTimeLimit(30): 0x%08lX\n", (unsigned long)r.cpuLimitResult);
    for (const CoreProbe& c : r.cores) {
        if (!c.created)
            add("core %2d: create FAILED\n", c.requested);
        else if (c.ranOn >= 0 && c.ranOn <= 3)
            add("core %2d: created, ran on core %d\n", c.requested, c.ranOn);
        else
            add("core %2d: created, core id invalid (0x%08X)\n", c.requested, (unsigned)c.ranOn);
    }
    add("bench: %.1f ms slow, %.1f ms fast (x%.2f)\n", ms(r.benchTicksSlow), ms(r.benchTicksFast),
        r.benchTicksFast ? (double)r.benchTicksSlow / r.benchTicksFast : 0.0);
    add("irrstInit (C-stick): 0x%08lX\n", (unsigned long)r.irrstResult);
}

bool writeLog(const Results& r, const char* path) {
    mkdir("sdmc:/3ds", 0777);
    mkdir("sdmc:/3ds/hm3ds", 0777);
    FILE* f = fopen(path, "w");
    if (!f) return false;
    char buf[2048];
    format(r, buf, sizeof buf);
    fputs("HM3DS slice 1 diagnostics\n", f);
    fputs(buf, f);
    fclose(f);
    return true;
}

} // namespace diag
