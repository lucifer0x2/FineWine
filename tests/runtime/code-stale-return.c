/* A function is changed while another thread is inside of one that it has called.
 *
 * An emulator that keeps a stack of its own for returns has the place in the translation of the
 * caller there. When the caller's code changes, that translation is dropped, and no thread may
 * return into it. FEX emptied the stack only of threads that had looked the caller up themselves. A
 * thread that got there through a direct jump that another thread had linked was left out, and ran
 * the old code after the return (patches/fex/0046).
 *
 * outer calls middle, middle calls inner and then returns a number. The main thread runs all three
 * once, so that the calls are linked. Then a second thread runs them and stops in inner. The main
 * thread gives middle another number, and the second one goes on: it has to return the new one. Each
 * round has functions of its own, each function a 64 KB allocation.
 * The first rounds are for control: there the second thread has called middle itself before.
 *
 *   x86_64-w64-mingw32-clang -O1 -o code-stale-return.exe code-stale-return.c
 *   i686-w64-mingw32-clang -O1 -o code-stale-return-32.exe code-stale-return.c
 *
 * Prints "code-stale-return: ok" and the number of rounds. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

enum { ROUNDS = 200, CONTROL = 50 };
typedef int (*function)(void);

static struct { function outer, middle; volatile LONG hold, inside; int own, result; } now;

static void __cdecl wait_here(void)
{
    if (!now.hold) return;
    InterlockedExchange(&now.inside, 1);
    while (now.hold) YieldProcessor();
}

static unsigned char *page(void) { return VirtualAlloc(NULL, 0x10000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); }

/* call to; mov eax, number; ret. The call goes through a register if the target is out of reach. */
static void build(unsigned char *p, const void *to, int number)
{
#ifdef _WIN64
    static const unsigned char call[] = { 0x48, 0x83, 0xec, 0x28, 0xe8, 0, 0, 0, 0, 0x48, 0x83, 0xc4, 0x28, 0xb8 };
#else
    static const unsigned char call[] = { 0x83, 0xec, 0x0c, 0x90, 0xe8, 0, 0, 0, 0, 0x83, 0xc4, 0x0c, 0x90, 0xb8 };
#endif
    const INT_PTR distance = (const unsigned char *)to - (p + 9);
    const int offset = (int)distance;
    if (offset != distance) { printf("the functions are too far apart\n"); ExitProcess(2); }
    memcpy(p, call, sizeof(call)); memcpy(p + 5, &offset, 4); memcpy(p + 14, &number, 4); p[18] = 0xc3;
}

/* jmp to wait_here, which may be far away */
static void build_jump(unsigned char *p)
{
    void *to = (void *)wait_here;
#ifdef _WIN64
    p[0] = 0x48; p[1] = 0xb8; memcpy(p + 2, &to, 8); p[10] = 0xff; p[11] = 0xe0;
#else
    p[0] = 0xb8; memcpy(p + 1, &to, 4); p[5] = 0xff; p[6] = 0xe0;
#endif
}

static void protect(void *p, DWORD protection)
{
    DWORD old;
    VirtualProtect(p, 0x10000, protection, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 0x10000);
}

static DWORD WINAPI second(void *arg)
{
    (void)arg;
    if (now.own) { InterlockedExchange(&now.hold, 0); now.middle(); InterlockedExchange(&now.hold, 1); }
    now.result = now.outer();
    return 0;
}

int main(void)
{
    int round, stale = 0, wrong = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    for (round = 0; round < ROUNDS; round++)
    {
        unsigned char *outer = page(), *middle = page(), *inner = page();
        HANDLE thread;
        if (!outer || !middle || !inner) return 2;
        build_jump(inner); build(middle, inner, 1000);
        /* outer returns what middle returned: add eax, 0 in place of mov */
        build(outer, middle, 0); outer[13] = 0x05;
        protect(inner, PAGE_EXECUTE_READ); protect(middle, PAGE_EXECUTE_READ); protect(outer, PAGE_EXECUTE_READ);
        now.outer = (function)outer; now.middle = (function)middle; now.own = round < CONTROL; now.result = 0;
        InterlockedExchange(&now.inside, 0); InterlockedExchange(&now.hold, 0);
        if (now.outer() != 1000 || now.outer() != 1000) wrong++;

        InterlockedExchange(&now.hold, 1);
        thread = CreateThread(NULL, 0, second, NULL, 0, NULL);
        while (!now.inside) Sleep(0);
        protect(middle, PAGE_READWRITE); build(middle, inner, 2000); protect(middle, PAGE_EXECUTE_READ);
        InterlockedExchange(&now.hold, 0);
        WaitForSingleObject(thread, INFINITE); CloseHandle(thread);
        if (now.result == 1000) { stale++; if (round < CONTROL) wrong++; }
        else if (now.result != 2000) wrong++;
        if (now.outer() != 2000) wrong++;
        VirtualFree(outer, 0, MEM_RELEASE); VirtualFree(middle, 0, MEM_RELEASE); VirtualFree(inner, 0, MEM_RELEASE);
    }
    if (stale || wrong) { printf("code-stale-return: FAILED, old code after the return in %d of %d rounds, %d other errors\n", stale, ROUNDS, wrong); return 1; }
    printf("code-stale-return: ok %d\n", ROUNDS);
    return 0;
}
