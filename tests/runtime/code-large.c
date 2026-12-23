/* code-large.c: how long the first run of large generated code takes under FineWine's runtime.
 * A regular-expression compiler writes functions of thousands of instructions into memory that is writable and
 * executable, runs each a few times and throws it away. An emulator has to translate what runs each time, so the time
 * for one instruction must not grow with the size of the function. Most texts do not match, and then the function is
 * left after a few instructions: that must not cost the translation of the rest.
 * x64 only. Prints the times and "code-large: ok" if the results are right, a function eight times as long takes at
 * most twenty times as long, and leaving the long one early takes at most a fifth of running it. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static unsigned char *put(unsigned char *p, const void *code, size_t size) { memcpy(p, code, size); return p + size; }

/* int f(const unsigned char *s): goes through s and counts the bytes that match, with a compare and a branch for each,
 * the way compiled patterns do. Bytes are compared with a value that differs from build to build. */
static size_t build(unsigned char *code, int steps, unsigned char value, int leave)
{
    unsigned char *p = code;
    int i;
    p = put(p, "\x31\xc0", 2);                 /* xor eax, eax */
    if (leave)
    {
        p = put(p, "\x80\x39", 2);             /* cmp byte [rcx], value */
        *p++ = value;
        p = put(p, "\x74\x01\xc3", 3);         /* je +1, ret */
    }
    for (i = 0; i < steps; ++i)
    {
        p = put(p, "\x44\x0f\xb6\x01", 4);     /* movzx r8d, byte [rcx] */
        p = put(p, "\x41\x80\xf8", 3);         /* cmp r8b, value */
        *p++ = value;
        p = put(p, "\x75\x02", 2);             /* jne +2 */
        p = put(p, "\xff\xc0", 2);             /* inc eax */
        p = put(p, "\x48\xff\xc1", 3);         /* inc rcx */
    }
    *p++ = 0xc3;                               /* ret */
    return (size_t)(p - code);
}

int main(void)
{
    enum { most = 1600, rounds = 6 };
    static unsigned char text[most];
    unsigned char *code = VirtualAlloc(NULL, 0x20000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    LARGE_INTEGER f, a, b;
    double first[3] = {0};
    int size, round, bad = 0;
    if (!code) { printf("code-large: VirtualAlloc failed %lu\n", GetLastError()); return 1; }
    QueryPerformanceFrequency(&f);
    memset(text, 'a', sizeof(text));
    for (size = 0; size < 3; ++size)
    {
        int steps = size ? most : most/8;
        double least = 1e9;
        for (round = 0; round < rounds; ++round)
        {
            /* Every other round matches nothing, so old code would show. */
            size_t length = build(code, steps, round % 2 || size == 2 ? 'b' + round : 'a', size == 2);
            int got;
            double ms;
            FlushInstructionCache(GetCurrentProcess(), code, length);
            QueryPerformanceCounter(&a);
            got = ((int (*)(const unsigned char *))code)(text);
            QueryPerformanceCounter(&b);
            ms = 1e3*(double)(b.QuadPart - a.QuadPart)/(double)f.QuadPart;
            if (ms < least) least = ms;
            if (got != (round % 2 || size == 2 ? 0 : steps)) ++bad;
        }
        first[size] = least;
        printf("%d instructions%s: first run %.2f ms\n", steps*5 + 2, size == 2 ? ", left at once" : "", least);
    }
    printf("eight times the code takes %.1f times as long, %d wrong results\n", first[1]/first[0], bad);
    bad |= first[1] > 20*first[0] || first[2] > first[1]/5;
    printf(bad ? "code-large: FAILED\n" : "code-large: ok\n");
    return bad;
}
