/* code-far-links.c: jumps and calls between functions whose translations are more than 128 MB apart.
 *
 * A direct ARM branch reaches 128 MB. An emulator that keeps translations in a larger buffer has to link two of them in
 * another way when they are further apart, and to undo that when the code changes. This test
 *   1. runs callers without their call, so that only the callers are translated,
 *   2. lets the emulator translate DISTANCE MB of other code (REP MOVSB with a count of zero becomes much code),
 *   3. makes the callers call, so that the links go forward, and new callers call old functions, so that they go back,
 *   4. looks into the emulator's code for the links and says how many are longer than 128 MB (x64 only),
 *   5. changes the functions again and again, on several threads, and checks that no caller reaches an old one,
 *   6. lets four threads take the same exits for the first time at the same moment,
 *   7. times calls to near and to far functions.
 * With a buffer of 128 MB or less the emulator starts over in step 2, no link is far, and everything else must hold too.
 * code-far-links [DISTANCE [need-far]]   With need-far the test fails unless it has seen far links in both directions. */
#include <windows.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef unsigned(__fastcall *fn)(unsigned, unsigned);
enum { N = 512, THREADS = 4, FILLER = 40, STEP = 64 };
static unsigned char *mem; static size_t used; static volatile LONG failures;
static double now(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return 1e3 * c.QuadPart / f.QuadPart; }
static void bad(const char *what, int i, unsigned got, unsigned want) { if (InterlockedIncrement(&failures) <= 20) printf("%s %d: %u, not %u\n", what, i, got, want); }
static unsigned char *room(size_t size) { unsigned char *p = mem + used; used += (size + 0xffff) & ~0xffffull; return p; }
static void writable(void *p, size_t n) { DWORD old; if (!VirtualProtect(p, n, PAGE_READWRITE, &old)) printf("protect %lu\n", GetLastError()); }
static void executable(void *p, size_t n) { DWORD old; VirtualProtect(p, n, PAGE_EXECUTE_READ, &old); FlushInstructionCache(GetCurrentProcess(), p, n); }
static void rel(unsigned char *at, const void *to) { int32_t d = (int32_t)((const unsigned char *)to - (at + 4)); memcpy(at, &d, 4); }
/* target: returns its argument + add */
static void target(unsigned char *p, unsigned add) { p[0] = 0x8d; p[1] = 0x81; memcpy(p + 2, &add, 4); p[6] = 0xc3; }
/* caller: with a second argument of zero returns 7, otherwise calls (and adds 1) or jumps */
static void caller(unsigned char *p, const void *to, int jump)
{
    static const unsigned char call[] = { 0x85, 0xd2, 0x74, 9, 0xe8, 0, 0, 0, 0, 0x83, 0xc0, 1, 0xc3, 0xb8, 7, 0, 0, 0, 0xc3 }, jmp[] = { 0x85, 0xd2, 0x74, 5, 0xe9, 0, 0, 0, 0, 0xb8, 7, 0, 0, 0, 0xc3 };
    memcpy(p, jump ? jmp : call, jump ? sizeof jmp : sizeof call); rel(p + 5, to);
}
#define F(base, i) ((fn)((base) + (size_t)(i) * STEP))
static void fill(int megabytes)
{
    /* one REP MOVSB is roughly 300 bytes of ARM code, measured by when a buffer is full */
    int count = (int)(megabytes * 1048576.0 / (FILLER * 300.0)); size_t each = FILLER * 2 + 16; unsigned char *p = room(count * each), *q = p; writable(p, count * each);
    for (int i = 0; i < count; i++, q += each) { unsigned char *o = q; *o++ = 0x31; *o++ = 0xc9; for (int k = 0; k < FILLER; k++) { *o++ = 0xf3; *o++ = 0xa4; } *o++ = 0xb8; memcpy(o, &i, 4); o[4] = 0xc3; }
    executable(p, count * each); for (int i = 0; i < count; i++) { unsigned r = ((fn)(p + i * each))(0, 0); if (r != (unsigned)i) bad("filler", i, r, i); }
}
static unsigned char *fwd_c, *fwd_j, *fwd_t, *fwd_u, *old_t, *back_c, *race_c, *shared_t; static volatile LONG gate, arrived;
static void barrier(LONG n) { if (InterlockedIncrement(&arrived) == THREADS) { arrived = 0; InterlockedIncrement(&gate); } else while (gate == n) YieldProcessor(); }
static DWORD WINAPI change(void *arg)
{
    /* each thread changes its own quarter and calls it, and calls functions of the others that nobody changes */
    int me = (int)(intptr_t)arg, a = me * N / THREADS, b = a + N / THREADS; size_t span = (size_t)(b - a) * STEP;
    for (int round = 1; round <= 24; round++) {
        writable(fwd_t + a * STEP, span); writable(old_t + a * STEP, span); for (int i = a; i < b; i++) { target(fwd_t + i * STEP, round * 1000 + i); target(old_t + i * STEP, round * 2000 + i); }
        executable(fwd_t + a * STEP, span); executable(old_t + a * STEP, span);
        for (int k = 0; k < 3; k++) for (int i = a; i < b; i++) { unsigned r = F(fwd_c, i)(k, 1); if (r != (unsigned)(k + round * 1000 + i + 1)) bad("changed, forward", i, r, k + round * 1000 + i + 1);
            r = F(back_c, i)(k, 1); if (r != (unsigned)(k + round * 2000 + i + 1)) bad("changed, back", i, r, k + round * 2000 + i + 1);
            int o = (i + round * 37) % N; r = F(fwd_j, o)(k, 1); if (r != (unsigned)(k + 300 + o)) bad("unchanged, other thread", o, r, k + 300 + o); }
    }
    return 0;
}
static DWORD WINAPI race(void *arg)
{
    for (int i = 0; i < N; i++) { barrier(i); for (int k = 0; k < 4; k++) { unsigned want = k + (i & 1 ? 300 : 500) + i + 1, r = F(race_c, i)(k, 1); if (r != want) bad("first call on four threads", i, r, want); } } return 0;
}
static void threads(LPTHREAD_START_ROUTINE f) { HANDLE t[THREADS]; for (int i = 0; i < THREADS; i++) t[i] = CreateThread(NULL, 0, f, (void *)(intptr_t)i, 0, NULL); if (WaitForMultipleObjects(THREADS, t, TRUE, 120000)) { printf("FAIL: threads hang\n"); fflush(stdout); TerminateProcess(GetCurrentProcess(), 3); } for (int i = 0; i < THREADS; i++) CloseHandle(t[i]); }
#ifdef _WIN64
/* The record of an exit is { host code, guest address, offset of the call site } 16 bytes behind the start of its thunk. */
static void look(const char *what, unsigned char *first, int *far_links, int *all)
{
    MEMORY_BASIC_INFORMATION m; *far_links = *all = 0; double most = 0;
    for (unsigned char *a = 0; VirtualQuery(a, &m, sizeof m); a = (unsigned char *)m.BaseAddress + m.RegionSize) {
        if (m.State != MEM_COMMIT || m.Protect != PAGE_EXECUTE_READWRITE || m.RegionSize < 64 << 20) continue;
        const uint64_t *q = m.BaseAddress, *e = (const uint64_t *)((unsigned char *)m.BaseAddress + m.RegionSize) - 2; int zero = 0;
        for (q += 2; q < e && zero < 1 << 17; q++) { zero = *q ? 0 : zero + 1; uint64_t d = *q - (uint64_t)first; if (d >= (uint64_t)N * STEP || d % STEP) continue;
            const uint32_t *thunk = (const uint32_t *)(q - 3); if (thunk[0] != 0x5800008a || thunk[1] != 0xd61f0140) continue; /* ldr x10, record; br x10 */ ++*all;
            const uint32_t *site = (const uint32_t *)((const unsigned char *)thunk + (int64_t)q[1]); /* B or BL: to the function, to the linker 8 bytes into the thunk, or to its start */
            if (site + ((int32_t)(*site << 6) >> 6) == thunk) { double far_ = ((double)(int64_t)(q[-1] - (uint64_t)q)) / 1048576; if (far_ > 128 || far_ < -128) { ++*far_links; if (far_ * far_ > most * most) most = far_; } } } }
    printf("%-9s %d exits found, %d linked over more than 128 MB, furthest %.0f MB\n", what, *all, *far_links, most);
}
#endif
static double time_calls(unsigned char *targets)
{
    enum { CALLS = 256 }; size_t size = CALLS * 7 + 16; unsigned char *d = room(size), *o = d; writable(d, size);
    for (int i = 0; i < CALLS; i++) { *o++ = 0xe8; rel(o, targets + i * STEP); o += 4; *o++ = 0x89; *o++ = 0xc1; /* mov ecx, eax */ } *o++ = 0xc3; executable(d, size);
    double best = 1e30; unsigned want = ((fn)d)(1, 1); for (int k = 0; k < 15; k++) { double t = now(); for (int r = 0; r < 4000; r++) if (((fn)d)(1, 1) != want) { bad("timed calls", r, 0, want); break; } t = now() - t; if (t < best) best = t; } return best * 1e6 / 4000 / CALLS;
}
int main(int argc, char **argv)
{
    int distance = argc > 1 ? atoi(argv[1]) : 160, need = argc > 2; setvbuf(stdout, NULL, _IONBF, 0);
    mem = VirtualAlloc(NULL, 64 << 20, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); size_t s = N * STEP; if (!mem) return 2;
    fwd_c = room(s); fwd_j = room(s); fwd_t = room(s); fwd_u = room(s); old_t = room(s); back_c = room(s); race_c = room(s); shared_t = room(s); unsigned char *near_t = room(s);
    for (int i = 0; i < N; i++) { target(fwd_t + i * STEP, 100 + i); target(fwd_u + i * STEP, 300 + i); target(old_t + i * STEP, 200 + i); target(shared_t + i * STEP, 500 + i); target(near_t + i * STEP, 600 + i);
        caller(fwd_c + i * STEP, fwd_t + i * STEP, 0); caller(fwd_j + i * STEP, fwd_u + i * STEP, 1); caller(back_c + i * STEP, old_t + i * STEP, 0); caller(race_c + i * STEP, (i & 1 ? fwd_u : shared_t) + i * STEP, 0); }
    executable(mem, used);
    for (int i = 0; i < N; i++) { unsigned r = F(fwd_c, i)(i, 0) + F(fwd_j, i)(i, 0) + F(old_t, i)(5, 0) + F(shared_t, i)(5, 0); if (r != (unsigned)(14 + 205 + i + 505 + i)) bad("before", i, r, 14 + 710 + 2 * i); }
    double t = now(); fill(distance); t = now() - t;
    for (int k = 0; k < 50; k++) for (int i = 0; i < N; i++) { unsigned r = F(fwd_c, i)(k, 1); if (r != (unsigned)(k + 101 + i)) bad("forward call", i, r, k + 101 + i); r = F(fwd_j, i)(k, 1); if (r != (unsigned)(k + 300 + i)) bad("forward jump", i, r, k + 300 + i);
        r = F(back_c, i)(k, 1); if (r != (unsigned)(k + 201 + i)) bad("back", i, r, k + 201 + i); }
    int f[3] = { 0 }, a[3] = { 0 };
#ifdef _WIN64
    look("forward", fwd_t, &f[0], &a[0]); look("jumps", fwd_u, &f[1], &a[1]); look("back", old_t, &f[2], &a[2]);
    if (need && (!f[0] || !f[2])) { printf("no far links\n"); failures++; }
#endif
    threads(change); threads(race);
#ifdef _WIN64
    look("changed", fwd_t, &f[0], &a[0]);
#endif
    double n1 = time_calls(near_t), f1 = time_calls(shared_t), n2 = time_calls(near_t), f2 = time_calls(shared_t);
    printf("%s: %d MB of other code in %.1f s; a call and return to code translated just now %.2f and %.2f ns, to old code %.2f and %.2f ns; %ld failures\n", failures ? "FAIL" : "PASS", distance, t / 1e3, n1, n2, f1, f2, failures);
    return failures != 0;
}
