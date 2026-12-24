/* Threads that TerminateThread ends while they do different things.
 *
 * On macOS a killed thread skips the destructors of its thread data (see exit-while-drawing.c), so the rest of its end
 * has to work without them: the server sees it, a wait for the thread returns, its exit code is right, a mutex it held is
 * abandoned, and the program goes on and ends in time.
 *
 * 1500 threads, 6 at a time, ended after 0 to 2 ms: two calculate, one waits for an event, one holds a mutex and sleeps, one
 * asks the server all the time, one asks for the time. Then the program ends with exit code 42 while six more are still busy;
 * the first process starts a second one to see that code. Prints "killed-threads: ok <threads>" with the memory that 1000 of
 * them cost. Builds for x64, 32-bit and ARM64.
 *
 * "killed-threads files": the last one opens, reads and closes its own program file instead. On ARM64 that hangs, with and
 * without the change above: a thread that dies in a server call while it holds Wine's fd_cache_mutex keeps it.
 *
 * Build: x86_64-w64-mingw32-clang -O1 -o killed-threads.exe killed-threads.c -lpsapi */
#include <windows.h>
#include <psapi.h>
#include <stdio.h>
#include <string.h>

enum { KINDS = 6, ROUNDS = 250, LIMIT = 10000 };
static HANDLE never, mutex;
static volatile LONG busy, sum;

static DWORD WINAPI victim(void *arg)
{
    char path[MAX_PATH], data[4096];
    DWORD got;
    switch ((INT_PTR)arg)
    {
    case 2: InterlockedIncrement(&busy); WaitForSingleObject(never, INFINITE); break;
    case 3: WaitForSingleObject(mutex, INFINITE); InterlockedIncrement(&busy); Sleep(INFINITE); break;
    case 4: InterlockedIncrement(&busy); for (;;) { DWORD_PTR own, all; GetProcessAffinityMask(GetCurrentProcess(), &own, &all); }
    case 5:
        InterlockedIncrement(&busy);
        for (;;) { FILETIME time; GetSystemTimeAsFileTime(&time); GetThreadTimes(GetCurrentThread(), &time, &time, &time, &time); }
    case 6:
        GetModuleFileNameA(NULL, path, sizeof(path));
        InterlockedIncrement(&busy);
        for (;;)
        {
            HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
            ReadFile(file, data, sizeof(data), &got, NULL);
            CloseHandle(file);
        }
    default: InterlockedIncrement(&busy); for (;;) ++sum;
    }
    return 0;
}

static SIZE_T used(void)
{
    PROCESS_MEMORY_COUNTERS_EX info = { sizeof(info) };
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&info, sizeof(info));
    return info.WorkingSetSize;
}

static BOOL files;
static void start(HANDLE *thread)
{
    INT_PTR i;
    busy = 0;
    for (i = 0; i < KINDS; ++i) thread[i] = CreateThread(NULL, 0x10000, victim, (void *)(i == 5 && files ? 6 : i), STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    while (busy < KINDS) Sleep(0);
}

int main(int argc, char **argv)
{
    HANDLE thread[KINDS];
    DWORD code, result;
    SIZE_T before = 0, after;
    int round, i, failed = 0;

    never = CreateEventA(NULL, TRUE, FALSE, NULL);
    mutex = CreateMutexA(NULL, FALSE, NULL);
    files = !strcmp(argv[argc - 1], "files");
    if (argc == 1 + files)
    {
        STARTUPINFOA info = { sizeof(info) };
        PROCESS_INFORMATION process;
        char line[MAX_PATH + 16], path[MAX_PATH];
        GetModuleFileNameA(NULL, path, sizeof(path));
        snprintf(line, sizeof(line), "\"%s\" work%s", path, files ? " files" : "");
        if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &info, &process)) return 1;
        WaitForSingleObject(process.hProcess, INFINITE);
        GetExitCodeProcess(process.hProcess, &code);
        printf(code == 42 ? "killed-threads: ok %d\n" : "killed-threads: FAILED, %d threads\n", KINDS * ROUNDS);
        return code != 42;
    }
    for (round = 0; round < ROUNDS; ++round)
    {
        if (round == ROUNDS / 5) before = used();
        start(thread);
        for (i = round * 7919 % 2000; i > 0; --i) YieldProcessor();
        for (i = 0; i < KINDS; ++i) if (!TerminateThread(thread[i], 1000 + i)) { printf("round %d: TerminateThread %d: %lu\n", round, i, GetLastError()); ++failed; }
        for (i = 0; i < KINDS; ++i)
        {
            if (WaitForSingleObject(thread[i], LIMIT)) { printf("round %d: thread %d did not end\n", round, i); ++failed; }
            else if (!GetExitCodeThread(thread[i], &code) || code != 1000 + i) { printf("round %d: thread %d ended with %lu\n", round, i, code); ++failed; }
            CloseHandle(thread[i]);
        }
        if ((result = WaitForSingleObject(mutex, LIMIT)) != WAIT_ABANDONED) { printf("round %d: the mutex gave %lu\n", round, result); ++failed; }
        ReleaseMutex(mutex);
    }
    after = used();
    printf("1000 killed threads cost %.1f MB\n", (after - before) / 1048576. * 1000 / (KINDS * (ROUNDS - ROUNDS / 5)));
    fflush(stdout);
    start(thread);
    ExitProcess(failed ? 1 : 42);
}
