/* Code pages that another thread makes inaccessible while the emulator translates them.
 *
 * The emulator reads the guest's code with one of its locks held. If the page has just been taken
 * away, that read faults. The 32-bit front end took a second lock for every fault. The thread that
 * changed the protection held that one and waited for the first: both waited for good, and with them
 * every thread that ran new code (patches/fex/0032). x64 had the same (0018).
 *
 * 4 threads call a function of 400 instructions while a fifth one takes its page away and gives it
 * back 20000 times. A call either ends with the right result or raises an access violation in the
 * function, which a handler turns into a return. The caller has to give up after a time limit.
 * Prints "code-take-away: ok <calls> <of them stopped by a fault>". Builds for x64 and 32-bit. */
#include <windows.h>
#include <stdio.h>

enum { RUNNERS = 4, ROUNDS = 20000, STEPS = 400, TAKEN = -1 };
typedef int (*function)(void);
static unsigned char *code;
static volatile LONG stop, bad, calls, taken;

/* Only the return address is on the stack anywhere in the function. */
static LONG CALLBACK leave_function(EXCEPTION_POINTERS *info)
{
    CONTEXT *context = info->ContextRecord;
#ifdef _WIN64
    DWORD64 *ip = &context->Rip, *sp = &context->Rsp, *result = &context->Rax;
#else
    DWORD *ip = &context->Eip, *sp = &context->Esp, *result = &context->Eax;
#endif
    if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION ||
        *ip < (ULONG_PTR)code || *ip >= (ULONG_PTR)code + 0x4000) return EXCEPTION_CONTINUE_SEARCH;
    *ip = *(ULONG_PTR *)(ULONG_PTR)*sp;
    *sp += sizeof(ULONG_PTR);
    *result = (unsigned)TAKEN;
    return EXCEPTION_CONTINUE_EXECUTION;
}

static DWORD WINAPI runner(void *arg)
{
    while (!stop)
    {
        int result = ((function)code)();
        if (result == TAKEN) InterlockedIncrement(&taken);
        else if (result != STEPS) InterlockedIncrement(&bad);
        InterlockedIncrement(&calls);
    }
    return 0;
}

int main(void)
{
    HANDLE threads[RUNNERS];
    DWORD old;
    int i, round;

    code = VirtualAlloc(NULL, 0x4000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    code[0] = 0x31; code[1] = 0xc0;                                                 /* xor eax, eax */
    for (i = 1; i <= STEPS; ++i) { code[2 * i] = 0xff; code[2 * i + 1] = 0xc0; }    /* inc eax */
    code[2 * i] = 0xc3;                                                             /* ret */
    VirtualProtect(code, 0x4000, PAGE_EXECUTE_READ, &old);
    AddVectoredExceptionHandler(1, leave_function);
    for (i = 0; i < RUNNERS; ++i) threads[i] = CreateThread(NULL, 0, runner, NULL, 0, NULL);
    for (round = 0; round < ROUNDS; ++round)
    {
        VirtualProtect(code, 0x4000, PAGE_NOACCESS, &old);
        VirtualProtect(code, 0x4000, PAGE_EXECUTE_READ, &old);
        for (i = round * 13 % 2000; i; --i) YieldProcessor();
    }
    stop = 1;
    WaitForMultipleObjects(RUNNERS, threads, TRUE, INFINITE);
    if (bad) { printf("code-take-away: FAILED, %ld of %ld calls\n", bad, calls); return 1; }
    printf("code-take-away: ok %ld %ld\n", calls, taken);
    return 0;
}
