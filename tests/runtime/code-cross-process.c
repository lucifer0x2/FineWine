/* Another process changes this one's memory, while this one suspends its threads and then exits.
 *
 * The emulator learns of such a change by two work items, one from before it and one from after it,
 * and any thread can pick up either. FEX kept its lock from the first to the second, held by a
 * thread that went on with the program: whoever suspended that one and then needed the lock waited
 * for good. With the marks of the first version of patches/fex/0030 a thread could also keep a mark
 * of the other item, and then could no longer be suspended at all.
 *
 * At its exit the program's threads are suspended by the emulator. One that another process has
 * ended cannot be, and that must not stop the exit.
 *
 * Without an argument the program starts 8 victims, one after the other. Each of them starts a
 * second process that ends one of the victim's threads, and then calls VirtualProtectEx,
 * VirtualAllocEx and VirtualFreeEx on it until it is gone. The victim suspends its threads 400
 * times, looks at each and changes the protection of its memory meanwhile, and exits while they run.
 * Prints "code-cross-process: ok <victims>", or which victim did not end. Builds for x64 and 32-bit. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { VICTIMS = 8, ROUNDS = 400, WRITERS = 2, THREADS = WRITERS + 1, LIMIT = 8000 };
typedef unsigned (*function)(void);
static unsigned char *code;                                         /* one host page for each writer */
static volatile LONG bad;

static HANDLE start(LPTHREAD_START_ROUTINE entry, size_t arg, DWORD *id) { return CreateThread(NULL, 0, entry, (void *)arg, 0, id); }

/* runs new code all the time, so it often goes to the emulator, which looks for work items then */
static DWORD WINAPI writer(void *arg)
{
    unsigned char *at = code + (size_t)arg * 0x4000;
    unsigned value = 0;
    at[0] = 0xb8; at[5] = 0xc3;                                              /* mov eax, value; ret */
    for (;;)
    {
        *(volatile unsigned *)(at + 1) = ++value;
        if (((function volatile)(function)at)() != value) InterlockedIncrement(&bad);
    }
}

/* a 32-bit program looks for them in every system call too */
static DWORD WINAPI caller(void *arg)
{
    MEMORY_BASIC_INFORMATION info;
    for (;;) VirtualQuery(code, &info, sizeof(info));
}

static DWORD WINAPI sleeper(void *arg) { Sleep(INFINITE); return 0; }

static BOOL run(const char *arguments, PROCESS_INFORMATION *process)
{
    STARTUPINFOA info = { sizeof(info) };
    char line[2*MAX_PATH], path[MAX_PATH];
    GetModuleFileNameA(NULL, path, sizeof(path));
    snprintf(line, sizeof(line), "\"%s\" %s", path, arguments);
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &info, process)) return FALSE;
    CloseHandle(process->hThread);
    return TRUE;
}

static HANDLE ready_event(DWORD process)
{
    char name[64];
    snprintf(name, sizeof(name), "code-cross-process-%lu", process);
    return CreateEventA(NULL, TRUE, FALSE, name);
}

/* the second process */
static int other(DWORD victim, DWORD asleep, void *plain)
{
    HANDLE process = OpenProcess(PROCESS_ALL_ACCESS, FALSE, victim), thread = OpenThread(THREAD_ALL_ACCESS, FALSE, asleep);
    DWORD old;
    if (!process || !thread || !TerminateThread(thread, 0)) return 1;
    SetEvent(ready_event(victim));
    while (WaitForSingleObject(process, 0) == WAIT_TIMEOUT)
    {
        void *memory = VirtualAllocEx(process, NULL, 0x4000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        VirtualProtectEx(process, plain, 0x1000, PAGE_READONLY, &old);
        VirtualProtectEx(process, plain, 0x1000, PAGE_READWRITE, &old);
        if (memory) VirtualFreeEx(process, memory, 0, MEM_RELEASE);
    }
    return 0;
}

static int victim(void)
{
    unsigned char *plain = VirtualAlloc(NULL, 0x8000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    HANDLE threads[THREADS], start_or_end[2] = { ready_event(GetCurrentProcessId()) };
    PROCESS_INFORMATION process;
    char arguments[64];
    CONTEXT context;
    DWORD asleep, old;
    int i, round;
    code = VirtualAlloc(NULL, WRITERS * 0x4000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    start(sleeper, 0, &asleep);
    for (i = 0; i < WRITERS; ++i) threads[i] = start(writer, i, NULL);
    threads[WRITERS] = start(caller, 0, NULL);
    snprintf(arguments, sizeof(arguments), "other %lu %lu %llu", GetCurrentProcessId(), asleep, (unsigned long long)(ULONG_PTR)plain);
    if (!run(arguments, &process)) return 2;
    start_or_end[1] = process.hProcess;
    if (WaitForMultipleObjects(2, start_or_end, FALSE, INFINITE) != WAIT_OBJECT_0)
    {
        GetExitCodeProcess(process.hProcess, &old);
        printf("the second process could not end the thread, and ended with %#lx\n", old);
        return 3;
    }
    for (round = 0; round < ROUNDS; ++round)
    {
        for (i = 0; i < THREADS; ++i) SuspendThread(threads[i]);
        for (i = 0; i < THREADS; ++i)
        {
            context.ContextFlags = CONTEXT_CONTROL;
            if (!GetThreadContext(threads[i], &context)) InterlockedIncrement(&bad);
        }
        VirtualProtect(plain + 0x4000, 0x4000, PAGE_READONLY, &old);
        VirtualProtect(plain + 0x4000, 0x4000, PAGE_READWRITE, &old);
        for (i = 0; i < THREADS; ++i) ResumeThread(threads[i]);
        for (i = round * 13 % 4000; i; --i) YieldProcessor();
    }
    return bad ? 4 : 0;
}

int main(int argc, char **argv)
{
    int i, failed = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc == 5 && !strcmp(argv[1], "other"))
        return other(strtoul(argv[2], NULL, 10), strtoul(argv[3], NULL, 10), (void *)(ULONG_PTR)strtoull(argv[4], NULL, 10));
    if (argc == 2 && !strcmp(argv[1], "victim")) return victim();
    for (i = 0; i < VICTIMS; ++i)
    {
        PROCESS_INFORMATION process;
        DWORD result = 1;
        if (!run("victim", &process)) { printf("no process, error %lu\n", GetLastError()); return 1; }
        if (WaitForSingleObject(process.hProcess, LIMIT))
        {
            printf("victim %d did not end\n", i);
            TerminateProcess(process.hProcess, 1);
            ++failed;
        }
        else if (GetExitCodeProcess(process.hProcess, &result) && result)
        {
            printf("victim %d ended with %lu\n", i, result);
            ++failed;
        }
        CloseHandle(process.hProcess);
    }
    if (failed) { printf("code-cross-process: FAILED, %d of %d victims\n", failed, VICTIMS); return 1; }
    printf("code-cross-process: ok %d\n", VICTIMS);
    return 0;
}
