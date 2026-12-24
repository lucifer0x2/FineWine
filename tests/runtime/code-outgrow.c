/* Functions whose translation is larger than the emulator expects.
 *
 * FEX writes a translation into a temporary buffer first. Its size is a guess from the number of
 * operations. A guard behind it catches a translation that outgrows it, and FEX starts over with a
 * larger buffer. Two things were wrong with that:
 *   - The guard was 4 KB, but the Mac's pages are 16 KB, and one that is used in part is writable as
 *     a whole. The translation ran over the guard and faulted behind the buffer (patches/fex/0045).
 *   - Starting over from the last part of a translation, where the exits are written, read a stack
 *     slot that the compiler had given to something else (patches/fex/0044).
 * Either ended the program with an access violation.
 *
 * REP MOVSB takes few operations and much code. Functions with 20 to 2000 of them, in steps of 9, so
 * that the end of the buffer falls on every 4 KB piece of a page. Each copies a few bytes, and the
 * bytes and the end address are compared. First on one thread, then on four with functions of their own.
 *
 *   x86_64-w64-mingw32-clang -O1 -o code-outgrow.exe code-outgrow.c
 *   i686-w64-mingw32-clang -O1 -o code-outgrow-32.exe code-outgrow.c
 *
 * Prints "code-outgrow: ok" and the number of functions. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

enum { FIRST = 20, LAST = 2000, STEP = 9, THREADS = 4, COPIES = LAST / 8 + 1 };

struct job { unsigned char src[COPIES], dst[COPIES + 8]; int calls, bad; };

static unsigned char *put(unsigned char *p, const void *bytes, size_t n) { memcpy(p, bytes, n); return p + n; }

/* push si, di; si = src; di = dst; n times { mov ecx, 1 or 0; rep movsb }; mov eax, edi; pop di, si; ret */
static unsigned char *build(unsigned char *p, struct job *j, int n)
{
    const void *src = j->src, *dst = j->dst;
    p = put(p, "\x56\x57", 2);
#ifdef _WIN64
    *p++ = 0x48;
#endif
    *p++ = 0xbe; p = put(p, &src, sizeof src);
#ifdef _WIN64
    *p++ = 0x48;
#endif
    *p++ = 0xbf; p = put(p, &dst, sizeof dst);
    for (int i = 0; i < n; i++) { int count = i % 8 == 0; *p++ = 0xb9; p = put(p, &count, 4); p = put(p, "\xf3\xa4", 2); }
    return put(p, "\x8b\xc7\x5f\x5e\xc3", 5);
}

static DWORD WINAPI run(void *arg)
{
    struct job *j = arg; size_t size = 0; DWORD old;
    for (int n = FIRST; n <= LAST; n += STEP) size += 64 + 7 * n;
    unsigned char *code = VirtualAlloc(NULL, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE), *p = code;
    if (!code) { j->bad = 1; return 1; }
    for (int n = FIRST; n <= LAST; n += STEP) { build(p, j, n); p += 64 + 7 * n; }
    VirtualProtect(code, size, PAGE_EXECUTE_READ, &old);
    p = code;
    for (int n = FIRST; n <= LAST; n += STEP) {
        const int copied = (n + 7) / 8;
        for (int i = 0; i < COPIES; i++) j->src[i] = (unsigned char)(i * 7 + n);
        memset(j->dst, 0, sizeof j->dst);
        const unsigned end = ((unsigned (*)(void))p)();
        if (end != (unsigned)(ULONG_PTR)(j->dst + copied) || memcmp(j->src, j->dst, copied) || j->dst[copied]) {
            printf("wrong result with %d copies\n", n); j->bad++;
        }
        j->calls++; p += 64 + 7 * n;
    }
    VirtualFree(code, 0, MEM_RELEASE);
    return 0;
}

int main(void)
{
    static struct job jobs[THREADS + 1]; HANDLE threads[THREADS]; int calls = 0, bad = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    run(&jobs[THREADS]);
    printf("one thread: %d functions\n", jobs[THREADS].calls);
    for (int i = 0; i < THREADS; i++) threads[i] = CreateThread(NULL, 0, run, &jobs[i], 0, NULL);
    WaitForMultipleObjects(THREADS, threads, TRUE, INFINITE);
    for (int i = 0; i <= THREADS; i++) { calls += jobs[i].calls; bad += jobs[i].bad; }
    if (bad) { printf("code-outgrow: FAILED, %d of %d functions\n", bad, calls); return 1; }
    printf("code-outgrow: ok, %d functions\n", calls);
    return 0;
}
