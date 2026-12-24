/* Code that rewrites itself while threads start, exit, and are suspended or terminated.
 *
 * When generated code finds that the guest's code has changed, FEX drops the old translation from
 * every thread, and so goes through its list of threads. It did that without a lock on the list: a
 * thread that started or exited at that moment changed the list, or freed its state, under it. The
 * program crashed, hung, or a thread was passed over and went on running old code.
 *
 * Whoever suspends a thread must not stop the emulator with it. A thread that was suspended while it
 * held one of FEX's locks kept every other one waiting that needed the lock: the one that suspended it,
 * as soon as it changed the protection of memory, or a third one that had to drop code first, whose
 * context the first one then waited for (patches/fex/0029, 0030). Garbage collectors do all of this.
 *
 *   churn       4 threads rewrite a function each and call it while 100 x 32 short threads run
 *   suspend     one of them and a thread that calls VirtualProtect are suspended together 3000 times
 *   begin       1000 threads are suspended while they start
 *   terminate   300 threads that rewrite code are ended with TerminateThread while two others go on
 * Without an argument all of them run. The caller has to give up after a time limit.
 * Prints "code-rewrite-churn: ok <rewrites>". Builds for x64 and 32-bit. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

enum { WRITERS = 4, BRIEF = 32, CHURN = 100, SUSPENDS = 3000, BEGINS = 1000, TERMINATES = 300 };
typedef unsigned (*function)(void);
static unsigned char *code;                 /* one host page for each writer */
static volatile LONG stop, bad, rewrites[WRITERS], ran;

static DWORD WINAPI writer(void *arg)
{
    unsigned char *at = code + (size_t)arg * 0x4000;
    unsigned value = 0;
    at[0] = 0xb8; at[5] = 0xc3;                                              /* mov eax, value; ret */
    while (!stop)
    {
        *(volatile unsigned *)(at + 1) = ++value;
        if (((function volatile)(function)at)() != value) InterlockedIncrement(&bad);
        InterlockedIncrement(&rewrites[(size_t)arg]);
    }
    return 0;
}

static DWORD WINAPI short_thread(void *arg) { InterlockedIncrement(&ran); return 0; }

static void protect_twice(void *memory)
{
    DWORD old;
    if (!VirtualProtect(memory, 0x4000, PAGE_READONLY, &old) || !VirtualProtect(memory, 0x4000, PAGE_READWRITE, &old))
        InterlockedIncrement(&bad);
}

static void *plain_memory(void) { return VirtualAlloc(NULL, 0x4000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE); }

static DWORD WINAPI protector(void *arg)
{
    void *memory = plain_memory();
    while (!stop) protect_twice(memory);
    return 0;
}

static HANDLE start(LPTHREAD_START_ROUTINE entry, size_t arg) { return CreateThread(NULL, 0, entry, (void *)arg, 0, NULL); }

static void finish(HANDLE *threads, int count)
{
    stop = 1;
    WaitForMultipleObjects(count, threads, TRUE, INFINITE);
    while (count) CloseHandle(threads[--count]);
    stop = 0;
}

static void churn(void)
{
    HANDLE writers[WRITERS], threads[BRIEF];
    int i, round;
    for (i = 0; i < WRITERS; ++i) writers[i] = start(writer, i);
    for (round = 0; round < CHURN; ++round)
    {
        for (i = 0; i < BRIEF; ++i) threads[i] = start(short_thread, 0);
        WaitForMultipleObjects(BRIEF, threads, TRUE, INFINITE);
        for (i = 0; i < BRIEF; ++i) CloseHandle(threads[i]);
    }
    finish(writers, WRITERS);
    if (ran != BRIEF * CHURN) { printf("%ld of %d short threads ran\n", ran, BRIEF * CHURN); ++bad; }
}

/* As a garbage collector does: stop all, look at each, change the protection of memory, let them go on. */
static void suspend_all(HANDLE *threads, int count, void *memory)
{
    CONTEXT context;
    int i;
    for (i = 0; i < count; ++i) SuspendThread(threads[i]);
    for (i = 0; i < count; ++i)
    {
        context.ContextFlags = CONTEXT_CONTROL;
        GetThreadContext(threads[i], &context);
    }
    protect_twice(memory);
    for (i = 0; i < count; ++i) ResumeThread(threads[i]);
}

static void suspend(void)
{
    HANDLE threads[2] = { start(protector, 0), start(writer, 0) };
    void *memory = plain_memory();
    int i, round;
    for (round = 0; round < SUSPENDS; ++round)
    {
        suspend_all(threads, 2, memory);
        for (i = round * 13 % 400; i; --i) YieldProcessor();
    }
    finish(threads, 2);
}

static void begin(void)
{
    void *memory = plain_memory();
    LONG before = ran;
    int i, round;
    for (round = 0; round < BEGINS; ++round)
    {
        HANDLE thread = start(short_thread, 0);
        for (i = round * 53 % 4000; i; --i) YieldProcessor();
        suspend_all(&thread, 1, memory);
        WaitForSingleObject(thread, INFINITE);
        CloseHandle(thread);
    }
    if (ran - before != BEGINS) { printf("%ld of %d threads ran\n", ran - before, BEGINS); ++bad; }
}

/* Only once the thread runs. One that is ended while it starts can hold the loader's lock, on Windows too. */
static void terminate(void)
{
    HANDLE writers[2] = { start(writer, 0), start(writer, 1) };
    int i, round;
    for (round = 0; round < TERMINATES; ++round)
    {
        LONG before = rewrites[2];
        HANDLE victim = start(writer, 2);
        while (rewrites[2] - before < 1 + round % 50) YieldProcessor();
        for (i = round * 13 % 400; i; --i) YieldProcessor();
        TerminateThread(victim, 0);
        WaitForSingleObject(victim, INFINITE);
        CloseHandle(victim);
    }
    finish(writers, 2);
}

int main(int argc, char **argv)
{
    static const struct { const char *name; void (*run)(void); } cases[] =
        { { "churn", churn }, { "suspend", suspend }, { "begin", begin }, { "terminate", terminate } };
    int i;
    setvbuf(stdout, NULL, _IONBF, 0);
    code = VirtualAlloc(NULL, WRITERS * 0x4000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    for (i = 0; i < 4; ++i) if (argc < 2 || !strcmp(argv[1], cases[i].name)) cases[i].run();
    if (bad) { printf("code-rewrite-churn: FAILED, %ld errors or calls of old code\n", bad); return 1; }
    printf("code-rewrite-churn: ok %ld\n", rewrites[0] + rewrites[1] + rewrites[2] + rewrites[3]);
    return 0;
}
