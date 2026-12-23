/* Several threads fill the emulator's code buffer.
 *
 * All threads put their translations into one buffer of 256 MB. When it is full, the thread that
 * finds that out replaces it. Another one that found it full at the same moment replaced the new
 * buffer again, and what the first had just put there was lost. A starting thread read which buffer
 * is the newest while another one changed it (patches/fex/0036).
 *
 * 8 threads write functions of 250 instructions and call each once, until each has called 60000,
 * while a ninth one starts short threads. The results are right even if a buffer is replaced twice, so
 * the program alone does not show that defect. code-buffer-full.sh runs it and reads the emulator's log.
 * Prints "code-buffer-full: ok <functions>". Builds for x64 and 32-bit. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

enum { WRITERS = 8, CALLS = 60000, STEPS = 250, PAGE = 0x4000, AT_ONCE = 64 };
typedef unsigned (*function)(void);
static volatile LONG bad, stop, ran;

static DWORD WINAPI writer(void *arg)
{
    unsigned char *code = VirtualAlloc(NULL, PAGE * AT_ONCE, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    unsigned call;
    int i;
    for (call = 1; call <= CALLS; ++call)
    {
        unsigned char *at = code + call % AT_ONCE * PAGE, *p = at;
        *p++ = 0x31; *p++ = 0xc0;                                                   /* xor eax, eax */
        for (i = 0; i < STEPS; ++i) { *p++ = 0x05; memcpy(p, &call, 4); p += 4; }   /* add eax, call */
        *p++ = 0xc3;                                                                /* ret */
        if (((function volatile)(function)at)() != call * STEPS) InterlockedIncrement(&bad);
    }
    return 0;
}

static DWORD WINAPI brief(void *arg) { InterlockedIncrement(&ran); return 0; }

static DWORD WINAPI starter(void *arg)
{
    while (!stop)
    {
        HANDLE thread = CreateThread(NULL, 0, brief, NULL, 0, NULL);
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
    return 0;
}

int main(void)
{
    HANDLE threads[WRITERS], other = CreateThread(NULL, 0, starter, NULL, 0, NULL);
    int i;
    for (i = 0; i < WRITERS; ++i) threads[i] = CreateThread(NULL, 0, writer, NULL, 0, NULL);
    WaitForMultipleObjects(WRITERS, threads, TRUE, INFINITE);
    stop = 1;
    WaitForSingleObject(other, INFINITE);
    if (bad) { printf("code-buffer-full: FAILED, %ld wrong results\n", bad); return 1; }
    printf("code-buffer-full: ok %d functions, %ld short threads\n", WRITERS * CALLS, ran);
    return 0;
}
