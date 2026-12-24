/* Another process changes this one's code, and this one learns of it late.
 *
 * The emulator hears of such a change by a work item in a list. Any thread takes all items out and
 * then goes through them, each at its own pace. Three things went wrong with that:
 *
 *   protect   An item says which protection was set. This process can have set another one since, and
 *             the item then replaced the newer one. If the emulator takes writable code for read-only
 *             it no longer looks for changes, and old code runs after a write (patches/fex/0033).
 *             The other process makes a page read-only again and again. This one writes a function
 *             there, makes the page writable whenever the write faults, and calls the function.
 *   suspend   A thread that was suspended between two items kept the rest of them. Nobody else knew
 *             of those changes until it went on (patches/fex/0034, 32-bit only). The other process
 *             changes a function behind 100 other items. This one suspends a thread that takes them
 *             in, waits until it has stopped and calls the function.
 *   decommit  The other process decommits a whole allocation, for which it passes no size. The item then
 *             has none either, and was taken for a change of nothing (patches/fex/0033). A call of code
 *             that is gone has to fault, but the old code ran. Afterwards the other process commits the
 *             memory again and writes a new function. That has a notice with a size, so it always worked.
 *
 * Without an argument all run, each in a process of its own.
 * Prints "code-late-notice: ok", or the number of calls of old code. Builds for x64 and 32-bit. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { WRITES = 300000, ROUNDS = 400, OTHERS = 100, REWRITES = 40, LIMIT = 40000, BYTES = 0x10000, GONE = 0x7fffffff };
typedef unsigned (*function)(void);
static unsigned char *code;         /* one host page for each function. A 4K page of it alone would stay writable. */
static HANDLE go, done;
static volatile LONG bad, faults, stop;

static void put(unsigned char *at, unsigned value)              /* mov eax, value; ret */
{
    at[0] = 0xb8; at[5] = 0xc3;
    *(volatile unsigned *)(at + 1) = value;
}
static unsigned call(unsigned char *at) { return ((function volatile)(function)at)(); }

static BOOL run(const char *arguments, PROCESS_INFORMATION *process)
{
    STARTUPINFOA info = { sizeof(info) };
    char line[2 * MAX_PATH], path[MAX_PATH];
    GetModuleFileNameA(NULL, path, sizeof(path));
    snprintf(line, sizeof(line), "\"%s\" %s", path, arguments);
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &info, process)) return FALSE;
    CloseHandle(process->hThread);
    return TRUE;
}

static void open_events(DWORD process)
{
    char name[64];
    snprintf(name, sizeof(name), "code-late-notice-go-%lu", process);
    go = CreateEventA(NULL, FALSE, FALSE, name);
    snprintf(name, sizeof(name), "code-late-notice-done-%lu", process);
    done = CreateEventA(NULL, TRUE, FALSE, name);
}

/* the second process */
static int other(const char *name, DWORD id, unsigned char *at)
{
    HANDLE wait[2] = { NULL, OpenProcess(PROCESS_ALL_ACCESS, FALSE, id) };
    unsigned value = 0;
    DWORD old;
    int i;
    open_events(id);
    wait[0] = go;
    if (!strcmp(name, "protect"))
    {
        while (WaitForSingleObject(wait[1], 0) == WAIT_TIMEOUT)
        {
            VirtualProtectEx(wait[1], at, 0x4000, PAGE_EXECUTE_READ, &old);
            for (i = ++value * 13 % 2000; i; --i) YieldProcessor();
        }
        return 0;
    }
    while (!strcmp(name, "decommit") && WaitForMultipleObjects(2, wait, FALSE, INFINITE) == WAIT_OBJECT_0)
    {
        unsigned char function[6];
        if (++value % 2) VirtualFreeEx(wait[1], at, 0, MEM_DECOMMIT);
        else
        {
            put(function, value / 2);
            VirtualAllocEx(wait[1], at, BYTES, MEM_COMMIT, PAGE_EXECUTE_READ);
            WriteProcessMemory(wait[1], at, function, sizeof(function), NULL);
        }
        SetEvent(done);
    }
    while (WaitForMultipleObjects(2, wait, FALSE, INFINITE) == WAIT_OBJECT_0)
    {
        ++value;
        for (i = 0; i < OTHERS; ++i) FlushInstructionCache(wait[1], at + 0x8000, 0x1000);
        WriteProcessMemory(wait[1], at + 1, &value, sizeof(value), NULL);
        FlushInstructionCache(wait[1], at, 6);
        SetEvent(done);
    }
    return 0;
}

static LONG CALLBACK make_writable(EXCEPTION_POINTERS *info)
{
    ULONG_PTR *what = info->ExceptionRecord->ExceptionInformation;
    DWORD old;
    if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || what[0] != 1 ||
        what[1] < (ULONG_PTR)code || what[1] >= (ULONG_PTR)code + 0x4000) return EXCEPTION_CONTINUE_SEARCH;
    ++faults;
    VirtualProtect(code, 0x4000, PAGE_EXECUTE_READWRITE, &old);
    return EXCEPTION_CONTINUE_EXECUTION;
}

static void protect(void)
{
    unsigned value;
    AddVectoredExceptionHandler(1, make_writable);
    for (value = 1; value <= WRITES; ++value)
    {
        *(volatile unsigned *)(code + 1) = value;
        if (call(code) != value) ++bad;
    }
    printf("protect: %ld of %d calls ran old code, %ld write faults\n", bad, WRITES, faults);
}

/* New code sends a thread to the emulator, which takes in the work items then. */
static void take_items(unsigned char *at, int count)
{
    static volatile LONG value;
    while (count--) { put(at, InterlockedIncrement(&value)); call(at); }
}

static DWORD WINAPI taker(void *arg)
{
    MEMORY_BASIC_INFORMATION info;
    while (!stop)
    {
        WaitForSingleObject(done, INFINITE);
        VirtualQuery(code, &info, sizeof(info));    /* a 32-bit program takes them in with every system call too */
        take_items(code + 0x4000, REWRITES);
    }
    return 0;
}

static void suspend(void)
{
    HANDLE thread = CreateThread(NULL, 0, taker, NULL, 0, NULL);
    CONTEXT context;
    unsigned value;
    int i;
    for (value = 1; value <= ROUNDS; ++value)
    {
        ResetEvent(done);
        SetEvent(go);
        WaitForSingleObject(done, INFINITE);
        for (i = value * 131 % 20000; i; --i) YieldProcessor();
        SuspendThread(thread);
        context.ContextFlags = CONTEXT_CONTROL;
        GetThreadContext(thread, &context);
        take_items(code + 0xc000, 1);
        if (call(code) != value) ++bad;
        ResumeThread(thread);
    }
    stop = 1;
    SetEvent(done);
    WaitForSingleObject(thread, INFINITE);
    printf("suspend: %ld of %d calls ran old code\n", bad, ROUNDS);
}

/* a call of code that is not there returns GONE */
static LONG CALLBACK return_gone(EXCEPTION_POINTERS *info)
{
    CONTEXT *context = info->ContextRecord;
    if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || info->ExceptionRecord->ExceptionAddress != code)
        return EXCEPTION_CONTINUE_SEARCH;
#ifdef _WIN64
    context->Rip = *(DWORD64 *)context->Rsp;
    context->Rsp += 8;
    context->Rax = GONE;
#else
    context->Eip = *(DWORD *)context->Esp;
    context->Esp += 4;
    context->Eax = GONE;
#endif
    return EXCEPTION_CONTINUE_EXECUTION;
}

/* let the other process do its next step, and take in the items */
static unsigned next_step(unsigned char *own, DWORD *state)
{
    MEMORY_BASIC_INFORMATION info;
    ResetEvent(done);
    SetEvent(go);
    WaitForSingleObject(done, INFINITE);
    take_items(own, 1);
    VirtualQuery(code, &info, sizeof(info));
    *state = info.State;
    return call(code);
}

static void decommit(void)
{
    unsigned char *own = VirtualAlloc(NULL, BYTES, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    LONG ran = 0, old = 0, failed = 0;
    DWORD state;
    unsigned value;
    AddVectoredExceptionHandler(1, return_gone);
    for (value = 1; value <= ROUNDS; ++value)
    {
        if (next_step(own, &state) != GONE) ++ran;
        if (state != MEM_RESERVE) ++failed;
        if (next_step(own, &state) != value) ++old;
        if (state != MEM_COMMIT) ++failed;
    }
    bad = ran + old + failed;
    printf("decommit: %ld of %d calls ran code that was gone, %ld ran old code after new was written\n", ran, ROUNDS, old);
    if (failed) printf("decommit: the other process failed %ld times\n", failed);
}

static int victim(const char *name)
{
    PROCESS_INFORMATION process;
    char arguments[96];
    DWORD old;
    code = VirtualAlloc(NULL, BYTES, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    put(code, 0);
    if (strcmp(name, "protect")) VirtualProtect(code, 0x4000, PAGE_EXECUTE_READ, &old);
    if (call(code)) return 2;
    open_events(GetCurrentProcessId());
    snprintf(arguments, sizeof(arguments), "other %s %lu %llu", name, GetCurrentProcessId(), (unsigned long long)(ULONG_PTR)code);
    if (!run(arguments, &process)) return 3;
    if (!strcmp(name, "protect")) protect(); else if (!strcmp(name, "decommit")) decommit(); else suspend();
    return bad ? 4 : 0;
}

int main(int argc, char **argv)
{
    static const char *cases[] = { "protect", "suspend", "decommit" };
    int i, failed = 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc == 5) return other(argv[2], strtoul(argv[3], NULL, 10), (void *)(ULONG_PTR)strtoull(argv[4], NULL, 10));
    if (argc == 3) return victim(argv[2]);
    for (i = 0; i < 3; ++i)
    {
        PROCESS_INFORMATION process;
        char arguments[32];
        DWORD result = 1;
        if (argc == 2 && strcmp(argv[1], cases[i])) continue;
        snprintf(arguments, sizeof(arguments), "victim %s", cases[i]);
        if (!run(arguments, &process)) return 1;
        if (WaitForSingleObject(process.hProcess, LIMIT)) { printf("%s did not end\n", cases[i]); TerminateProcess(process.hProcess, 1); }
        else GetExitCodeProcess(process.hProcess, &result);
        if (result) ++failed;
    }
    printf("code-late-notice: %s\n", failed ? "FAILED" : "ok");
    return failed;
}
