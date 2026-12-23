/* A thread is suspended in a loop made with LOOP, LOOPE or LOOPNE.
 *
 * These instructions count ECX or RCX down and jump. An emulator looks for a suspend request at each
 * jump back. FEX did that after it had counted, and gave the address of LOOP itself as the place
 * where the thread stands. After ResumeThread it ran LOOP again and counted twice (patches/fex/0047).
 *
 * The second thread counts the rounds of loops of known length while the main thread suspends it,
 * reads its registers and resumes it. The sum of rounds done and rounds left must be the same at each
 * stop, and all rounds must have run at the end.
 *
 *   x86_64-w64-mingw32-clang -O1 -o loop-suspend.exe loop-suspend.c
 *   i686-w64-mingw32-clang -O1 -o loop-suspend-32.exe loop-suspend.c
 *
 * Prints "loop-suspend: ok" and the number of times the thread was suspended inside of a loop. */
#include <windows.h>
#include <stdio.h>

enum { LENGTH = 60000000, LOOPS = 9 };

/* eax counts up, ecx down. The comparison sets ZF for LOOPE and clears it for LOOPNE. */
#define COUNT(name, compare, loop) static unsigned name(void) { unsigned done = 0, left = LENGTH; \
    __asm__ volatile(".globl " #name "_begin\n" #name "_begin:\n1: addl $1, %0\n " compare "\n " loop " 1b\n.globl " #name "_end\n" #name "_end:" : "+a"(done), "+c"(left) :: "cc"); return done; } \
    extern char name##_begin[] __asm__(#name "_begin"), name##_end[] __asm__(#name "_end");
COUNT(plain, "cmpl %%eax, %%eax", "loop")
COUNT(equal, "cmpl %%eax, %%eax", "loope")
COUNT(unequal, "testl %%esp, %%esp", "loopne")

static volatile LONG finished;
static int wrong;

static DWORD WINAPI count(void *arg)
{
    static unsigned (*const loops[])(void) = { plain, equal, unequal };
    int i;
    (void)arg;
    for (i = 0; i < LOOPS; i++)
    {
        const unsigned done = loops[i % 3]();
        if (done != LENGTH) { printf("loop %d: %u rounds, not %u\n", i % 3, done, LENGTH); wrong++; }
    }
    InterlockedExchange(&finished, 1);
    return 0;
}

int main(void)
{
    HANDLE thread;
    int inside = 0, bad = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    thread = CreateThread(NULL, 0, count, NULL, 0, NULL);
    while (!finished)
    {
        CONTEXT c = { 0 };
        unsigned done, left;
        char *at;
        c.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
        Sleep(1);
        if (SuspendThread(thread) == (DWORD)-1) break;
        if (GetThreadContext(thread, &c))
        {
#ifdef _WIN64
            at = (char *)c.Rip; done = (unsigned)c.Rax; left = (unsigned)c.Rcx;
#else
            at = (char *)c.Eip; done = c.Eax; left = c.Ecx;
#endif
            /* before the addition done + left is the length, behind it one more */
            if ((at >= plain_begin && at < plain_end) || (at >= equal_begin && at < equal_end) || (at >= unequal_begin && at < unequal_end))
            {
                const int before = at == plain_begin || at == equal_begin || at == unequal_begin;
                inside++;
                if (done + left != LENGTH + !before) bad++;
            }
        }
        ResumeThread(thread);
    }
    WaitForSingleObject(thread, INFINITE);
    if (wrong || bad || !inside) { printf("loop-suspend: FAILED, %d of %d loops too short, %d of %d stops with wrong registers\n", wrong, LOOPS, bad, inside); return 1; }
    printf("loop-suspend: ok %d\n", inside);
    return 0;
}
