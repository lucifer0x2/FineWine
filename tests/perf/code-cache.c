/* code-cache.c: what the translation of x64 code costs a game while it runs. x64 only, run by tests/perf/run.sh.
 *
 *   code-cache.exe reads             first calls of small functions, while other threads translate and read a file
 *   code-cache.exe fill HOT FRAMES   HOT functions run in every frame while new code keeps arriving
 *
 * A function that runs for the first time has to be translated. "reads" shows whether that has to wait for other threads.
 * "fill" shows the frames in which the emulator threw its translations away: the hot functions then take many times as
 * long, because all of them are translated again. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef unsigned (*function)(unsigned, unsigned);

static double now(void)
{
    LARGE_INTEGER count, frequency;
    QueryPerformanceCounter(&count);
    QueryPerformanceFrequency(&frequency);
    return 1e3*(double)count.QuadPart/(double)frequency.QuadPart;
}

static void wait_until(double time) { while (now() < time) YieldProcessor(); }

static int compare(const void *a, const void *b)
{
    double d = *(const double *)a - *(const double *)b;
    return d < 0 ? -1 : d > 0;
}

/* Writes functions of so many instructions each, all different, and makes them read and execute only. */
static void make(int count, int instructions, function *out)
{
    static unsigned random = 1;
    const size_t each = instructions*6 + 16;
    unsigned char *memory = VirtualAlloc(NULL, count*each, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    DWORD old;
    int i, k;
    if (!memory) { printf("code-cache: no memory\n"); exit(1); }
    for (k = 0; k < count; ++k)
    {
        unsigned char *p = memory + k*each;
        out[k] = (function)p;
        *p++ = 0x89; *p++ = 0xc8;                                                             /* mov eax, ecx */
        for (i = 0; i < instructions; ++i)
        {
            random = random*1664525 + 1013904223;
            switch (i & 3)
            {
            case 0: *p++ = 0x05; memcpy(p, &random, 4); p += 4; break;                        /* add eax, number */
            case 1: *p++ = 0x31; *p++ = 0xd0; break;                                          /* xor eax, edx */
            case 2: *p++ = 0x69; *p++ = 0xc0; memcpy(p, &random, 4); p += 4; break;           /* imul eax, eax, number */
            case 3: *p++ = 0xc1; *p++ = 0xc0; *p++ = (unsigned char)(random % 31 + 1); break; /* rol eax, number */
            }
        }
        *p++ = 0xc3;                                                                          /* ret */
    }
    VirtualProtect(memory, count*each, PAGE_EXECUTE_READ, &old);
    FlushInstructionCache(GetCurrentProcess(), memory, count*each);
}

enum { SMALL = 3000, LARGE = 4000 };
static function small_ones[SMALL], large_ones[LARGE];
static volatile LONG stop, reads, translated;

/* 64 KB, a thousand times a second, as when a game loads while it plays. */
static DWORD WINAPI read_file(void *arg)
{
    static char data[65536], path[MAX_PATH];
    HANDLE file;
    DWORD got;
    double next = now();
    GetModuleFileNameA(NULL, path, sizeof(path));
    file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    while (!stop)
    {
        SetFilePointer(file, 0, NULL, FILE_BEGIN);
        ReadFile(file, data, sizeof(data), &got, NULL);
        InterlockedIncrement(&reads);
        wait_until(next += 1);
    }
    CloseHandle(file);
    return 0;
}

static DWORD WINAPI translate(void *arg)
{
    int i;
    for (i = 0; i < LARGE && !stop; ++i) { large_ones[i](1, 2); InterlockedIncrement(&translated); }
    return 0;
}

static void first_calls(const char *name, int with_translation, int with_reads)
{
    static double times[SMALL];
    double begin, sum = 0;
    HANDLE threads[2];
    int i, count = 0;
    make(SMALL, 40, small_ones);
    if (with_translation) make(LARGE, 4000, large_ones);
    stop = reads = translated = 0;
    if (with_translation) threads[count++] = CreateThread(NULL, 0, translate, NULL, 0, NULL);
    if (with_reads) threads[count++] = CreateThread(NULL, 0, read_file, NULL, 0, NULL);
    Sleep(50);
    for (i = 0; i < SMALL; ++i)
    {
        begin = now();
        small_ones[i](3, 4);
        times[i] = now() - begin;
        sum += times[i];
        wait_until(now() + .2);
    }
    stop = 1;
    if (count) WaitForMultipleObjects(count, threads, TRUE, INFINITE);
    while (count) CloseHandle(threads[--count]);
    qsort(times, SMALL, sizeof(*times), compare);
    printf("%-34s first calls %4.0f ms in all, median %.3f, p99 %.3f, longest %.2f (%ld reads, %ld large functions)\n",
           name, sum, times[SMALL/2], times[SMALL*99/100], times[SMALL - 1], reads, translated);
}

static void fill(int hot_count, int frames)
{
    enum { FRESH = 200, SIZE = 200 };
    static function fresh[FRESH];
    function *hot = calloc(hot_count, sizeof(*hot));
    double *times = calloc(frames, sizeof(*times)), begin, usual;
    unsigned value = 0;
    int frame, i, long_frames = 0;
    make(hot_count, SIZE, hot);
    for (i = 0; i < 2*hot_count; ++i) value += hot[i % hot_count](1, value);
    for (frame = 0; frame < frames; ++frame)
    {
        begin = now();
        for (i = 0; i < hot_count; ++i) value += hot[i](1, value);
        times[frame] = now() - begin;
        if (times[frame] > 8.33)
            printf("frame %4d, after %4.1f million new instructions: hot code took %.1f ms\n",
                   frame, frame*(double)(FRESH*SIZE)/1e6, times[frame]);
        make(FRESH, SIZE, fresh);
        for (i = 0; i < FRESH; ++i) value += fresh[i](1, value);
    }
    for (frame = 0; frame < frames; ++frame) long_frames += times[frame] > 8.33;
    qsort(times, frames, sizeof(*times), compare);
    usual = times[frames/2];
    printf("%d hot functions of %d instructions, %d frames: usual %.2f ms, longest %.1f, %d over 8.33 (%u)\n",
           hot_count, SIZE, frames, usual, times[frames - 1], long_frames, value & 1);
}

int main(int argc, char **argv)
{
    int round;
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc == 2 && !strcmp(argv[1], "reads"))
    {
        for (round = 0; round < 2; ++round)
        {
            first_calls("nothing else", 0, 0);
            first_calls("a file is read", 0, 1);
            first_calls("a thread translates", 1, 0);
            first_calls("both", 1, 1);
        }
        return 0;
    }
    if (argc == 4 && !strcmp(argv[1], "fill") && atoi(argv[2]) > 0 && atoi(argv[3]) > 0)
    {
        fill(atoi(argv[2]), atoi(argv[3]));
        return 0;
    }
    printf("usage: code-cache reads | code-cache fill HOT FRAMES\n");
    return 2;
}
