/* draws.c: tests/runtime/bench-d3d11.c with and without write-combined memory for dynamic buffers. Run by tests/perf/run.sh.
 *
 * DXMT leaves write-combining out when a library named dxgitrace.dll is loaded before the device is made. An empty library
 * of that name shows what the memory costs without a new build of DXMT. PERF_CACHED=1 loads it. */
#include <windows.h>
#include <stdlib.h>
#define main bench_main
#include "../runtime/bench-d3d11.c"
#undef main

int main(void)
{
    if (getenv("PERF_CACHED") && !LoadLibraryA("dxgitrace.dll")) { printf("draws: no dxgitrace.dll\n"); return 1; }
    return bench_main();
}
