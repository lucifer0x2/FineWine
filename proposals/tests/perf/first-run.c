/* first-run.c: how long new x64 code takes when it runs for the first time, and in the passes after that. x64 only.
 *
 *   first-run.exe [FUNCTIONS] [THREADS] [PASSES]
 *
 * Makes FUNCTIONS small functions (about 36 instructions, as the average in Identity V), each calls two others, and runs them in
 * order: pass 1 translates and links, the next ones link what is left and then only run. THREADS threads run the finished ones
 * meanwhile. Prints the time of passes 1 and 2 and the median of the others, and fails if a result is wrong. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum { SPACE = 192 };
typedef unsigned (*function)(unsigned);
static unsigned char *code;
static volatile LONG done, stop;
static LONG wrong;
static unsigned functions = 40000;

/* of the whole process, in steps of 10 ms */
static double cpu(void)
{
    FILETIME c, e, k, u; ULARGE_INTEGER a, b;
    GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
    a.LowPart = k.dwLowDateTime; a.HighPart = k.dwHighDateTime; b.LowPart = u.dwLowDateTime; b.HighPart = u.dwHighDateTime;
    return (double)(a.QuadPart + b.QuadPart) / 1e4;
}
static int compare(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return x < y ? -1 : x > y; }
static double now(void) { LARGE_INTEGER c, f; QueryPerformanceCounter(&c); QueryPerformanceFrequency(&f); return 1e3 * (double)c.QuadPart / (double)f.QuadPart; }

/* f(x) for x > 0: x * 3 + 7 * i, and calls two others with 0 on the way, which return at once. Below 100 none is called. */
static void make(unsigned i)
{
    unsigned char *start = code + (size_t)i * SPACE, *p = start;
    unsigned to[2] = { i > 100 ? (i * 7919u) % i : i, i > 100 ? i - 1 - (i * 31u) % 64 : i }, n;
#define PUT(...) do { static const unsigned char b[] = { __VA_ARGS__ }; memcpy(p, b, sizeof(b)); p += sizeof(b); } while (0)
    PUT(0x85, 0xc9, 0x75, 0x03, 0x31, 0xc0, 0xc3);             /* test ecx,ecx; jnz +3; xor eax,eax; ret */
    PUT(0x53, 0x48, 0x83, 0xec, 0x20, 0x89, 0xcb);             /* push rbx; sub rsp,32; mov ebx,ecx */
    for (n = 0; n < 2; ++n)
    {
        PUT(0x31, 0xc9);                                       /* xor ecx,ecx */
        if (to[n] != i) { int d = (int)(code + (size_t)to[n] * SPACE - (p + 5)); *p++ = 0xe8; memcpy(p, &d, 4); p += 4; }
        for (int k = 0; k < 9; ++k) { *p++ = 0x05; *(int *)p = k * 5 + (int)i; p += 4; } /* add eax, imm */
    }
    PUT(0x8d, 0x04, 0x5b);                                     /* lea eax,[rbx+rbx*2] */
    *p++ = 0x05; *(int *)p = (int)(7 * i); p += 4;             /* add eax, 7*i */
    PUT(0x48, 0x83, 0xc4, 0x20, 0x5b, 0xc3);                   /* add rsp,32; pop rbx; ret */
}
static int bad(unsigned i, unsigned x) { return ((function)(code + (size_t)i * SPACE))(x) != x * 3 + 7 * i; }

static DWORD WINAPI other(void *arg)
{
    unsigned r = (unsigned)(ULONG_PTR)arg * 2654435761u + 1; LONG b = 0;
    while (!stop)
    {
        unsigned n = (unsigned)done;
        if (!n) continue;
        r ^= r << 13; r ^= r >> 17; r ^= r << 5;
        b += bad(n > 2000 && (r & 7) ? n - 1 - r % 2000 : r % n, r | 1);
    }
    InterlockedExchangeAdd(&wrong, b);
    return 0;
}

int main(int argc, char **argv)
{
    HANDLE t[16];
    unsigned threads = 0, passes = 40; DWORD old;
    static double wall[1000];
    double first;
    if (argc > 1) functions = atoi(argv[1]);
    if (argc > 2) threads = atoi(argv[2]);
    if (argc > 3) passes = atoi(argv[3]);
    if (passes < 3 || passes > 1000 || threads > 16 || functions < 1000) return 2;
    code = VirtualAlloc(NULL, (size_t)functions * SPACE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    memset(code, 0xcc, (size_t)functions * SPACE);
    for (unsigned i = 0; i < functions; ++i) make(i);
    VirtualProtect(code, (size_t)functions * SPACE, PAGE_EXECUTE_READ, &old);
    for (unsigned i = 0; i < threads; ++i) t[i] = CreateThread(NULL, 0, other, (void *)(ULONG_PTR)(i + 1), 0, NULL);
    first = cpu();
    for (unsigned pass = 0; pass < passes; ++pass)
    {
        double begin = now(); LONG b = 0;
        for (unsigned i = 0; i < functions; ++i) { b += bad(i, i + 1); if (!pass) done = (LONG)i + 1; }
        wall[pass] = now() - begin;
        if (!pass) first = cpu() - first;
        InterlockedExchangeAdd(&wrong, b);
    }
    qsort(wall + 2, passes - 2, sizeof(*wall), compare);
    printf("%u functions, %u other threads: pass 1 %.1f ms (CPU of all threads %.0f), pass 2 %.1f, then %.2f (%.2f to %.2f)", functions, threads,
           wall[0], first, wall[1], wall[2 + (passes - 2) / 2], wall[2], wall[passes - 1]);
    stop = 1;
    if (threads) WaitForMultipleObjects(threads, t, TRUE, INFINITE);
    printf("%s\n", wrong ? "  WRONG RESULTS" : "");
    return wrong != 0;
}
