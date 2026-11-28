#pragma once

#include <3ds/types.h>

// Slice-1 hardware diagnostics: memory, cores, clock. Results are shown on the
// bottom screen and written to sdmc:/3ds/hm3ds/slice1.log.
namespace diag {

struct CoreProbe {
    int requested;      // core id passed to threadCreate
    bool created;       // threadCreate returned a handle
    int ranOn;          // svcGetProcessorID() inside the thread, -1 if it never ran
};

struct Results {
    bool homebrew;              // launched as .3dsx (true) or installed .cia (false)
    u32 appRegionSize;          // MEMREGION_APPLICATION size
    u32 appRegionUsed;          // used at probe time (can exceed size under Azahar)
    u32 heapSize;               // __ctru_heap_size
    u32 linearHeapSize;         // __ctru_linear_heap_size
    u32 linearFree;             // linearSpaceFree()
    u32 vramFree;               // vramSpaceFree(), filled in by main after C3D_Init
    u32 largestMalloc;          // largest single malloc that succeeded
    Result cpuLimitResult;      // APT_SetAppCpuTimeLimit(30)
    CoreProbe cores[4];         // -2 (default), 1, 2, 3
    u64 benchTicksSlow;         // fixed workload, speedup off
    u64 benchTicksFast;         // same workload, speedup on
    Result irrstResult;         // irrstInit() for the C-stick
};

// Runs all probes. Leaves speedup ENABLED on return.
void run(Results& out);

// Writes a human-readable report; returns false if the SD write failed.
bool writeLog(const Results& r, const char* path);

// Formats the report into buf (for on-screen display).
void format(const Results& r, char* buf, unsigned size);

} // namespace diag
