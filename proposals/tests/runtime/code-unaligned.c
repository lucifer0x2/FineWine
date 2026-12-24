/* code-unaligned.c: loads and stores that cross 16 bytes, for the first time, on several threads at once.
 *
 * An x64 emulator on ARM translates a load or store into an instruction that keeps its order. That one faults when it crosses 16
 * bytes, and the emulator then changes the translated code in place, while other threads may be running it. Every thread runs every
 * function and checks what was loaded and stored. Prints the time of the first pass, with the repairs, and of a later one.
 * Fails if a value is wrong. Build for x64 or 32-bit. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

enum { FUNCTIONS = 6000, THREADS = 4, SPACE = 32, PASSES = 4 };
#ifdef __x86_64__
typedef unsigned long long (*function)(const void *, void *);
#else
typedef unsigned (__fastcall *function)(const void *, void *);
#endif
static unsigned char *code;
static volatile LONG wrong;
static HANDLE begin[PASSES], end[PASSES];
static volatile LONG left[PASSES];

/* adds i to what the first argument points to, stores it where the second points to, and returns it: 32, 16 or 64 bits */
static void make(unsigned i)
{
    unsigned char *p = code + i * SPACE;
    switch (i % 3)
    {
    case 1: memcpy(p, "\x66\x8b\x01\x66\x05\0\0\x66\x89\x02\x0f\xb7\xc0\xc3", 14); memcpy(p + 5, &i, 2); break;
#ifdef __x86_64__
    case 2: memcpy(p, "\x48\x8b\x01\x48\x05\0\0\0\0\x48\x89\x02\xc3", 13); memcpy(p + 5, &i, 4); break;
#endif
    default: memcpy(p, "\x8b\x01\x05\0\0\0\0\x89\x02\xc3", 10); memcpy(p + 3, &i, 4); break;
    }
}

static DWORD WINAPI run(void *arg)
{
    __attribute__((aligned(64))) unsigned char from[64], to[64];
    unsigned seed = (unsigned)(ULONG_PTR)arg * 0x01010101u + 0x1234567u;
    int bad = 0;
    for (int pass = 0; pass < PASSES; ++pass)
    {
        WaitForSingleObject(begin[pass], INFINITE);
        for (unsigned i = 0; i < FUNCTIONS; ++i)
        {
            unsigned size = i % 3 == 1 ? 2 : 4, at;
            unsigned long long value = seed + i * 77ull, stored = 0, want;
#ifdef __x86_64__
            if (i % 3 == 2) { size = 8; value *= 0x100000001ull; }
#endif
            at = 17 - size;                       /* one byte lies behind the border of 16 */
            memset(from, 0xee, sizeof(from)); memset(to, 0xdd, sizeof(to));
            memcpy(from + at, &value, size);
            want = value + i;
            if (size < 8) want &= (1ull << size * 8) - 1;
            bad += ((function)(code + i * SPACE))(from + at, to + at) != want;
            memcpy(&stored, to + at, size);
            bad += stored != want || to[at - 1] != 0xdd || to[at + size] != 0xdd;
        }
        if (!InterlockedDecrement(&left[pass])) SetEvent(end[pass]);
    }
    InterlockedExchangeAdd(&wrong, bad);
    return 0;
}

int main(void)
{
    HANDLE threads[THREADS];
    LARGE_INTEGER frequency, a, b;
    double ns[PASSES];
    DWORD old;
    code = VirtualAlloc(NULL, FUNCTIONS * SPACE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    memset(code, 0xcc, FUNCTIONS * SPACE);
    for (unsigned i = 0; i < FUNCTIONS; ++i) make(i);
    VirtualProtect(code, FUNCTIONS * SPACE, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), code, FUNCTIONS * SPACE);
    for (int i = 0; i < PASSES; ++i) { left[i] = THREADS; begin[i] = CreateEventA(NULL, TRUE, FALSE, NULL); end[i] = CreateEventA(NULL, TRUE, FALSE, NULL); }
    for (int i = 0; i < THREADS; ++i) threads[i] = CreateThread(NULL, 0, run, (void *)(ULONG_PTR)(i + 1), 0, NULL);
    QueryPerformanceFrequency(&frequency);
    for (int i = 0; i < PASSES; ++i)
    {
        QueryPerformanceCounter(&a);
        SetEvent(begin[i]);
        WaitForSingleObject(end[i], INFINITE);
        QueryPerformanceCounter(&b);
        ns[i] = 1e9 * (double)(b.QuadPart - a.QuadPart) / (double)frequency.QuadPart / FUNCTIONS;
    }
    WaitForMultipleObjects(THREADS, threads, TRUE, INFINITE);
    printf("code-unaligned: %s, %ld wrong; a function took %.0f ns in the first pass, %.0f in the last\n", wrong ? "FAIL" : "ok", (long)wrong, ns[0], ns[PASSES - 1]);
    return wrong != 0;
}
