/* A program that ends while its threads wake and wait on addresses.
 *
 * WakeByAddressSingle, WaitOnAddress, and with them critical sections, SRW locks and condition variables,
 * protect their list of waiters with a small spin lock in ntdll. ExitProcess ends the other threads
 * wherever they are, also one that holds this lock. The last thread still runs the exit code of the
 * program and its libraries, and spun for good at its next wake-up: the process stayed, with one
 * processor busy. Seen as 1 to 6 of the 480 32-bit victims of exit-while-starting.c.
 *
 * Without an argument the program starts 192 victims, 8 at a time. In every other one threads wake and wait
 * without a pause until the process ends. In the rest a thread waits for the first time just when the process
 * ends: the emulator then has to translate what follows the lock, so the thread has it much longer.
 * One of eight calls LdrShutdownProcess itself, while a worker goes on. That is no end of the other threads:
 * the two still have to wake each other, 20000 times without a time limit, before the victim ends itself.
 * The victim's FLS callback, which Wine calls first of all at the end of the process, then wakes and waits on
 * addresses of all lists, enters and leaves a critical section and an SRW lock, and counts itself in shared
 * memory.
 * Prints "exit-while-waking: ok <victims>", or how many did not end. Builds for x64, 32-bit and ARM64.
 * Libraries: -lsynchronization */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

enum { VICTIMS = 192, TOGETHER = 8, LIMIT = 10000, THREADS = 6, LISTS = 256 };

static struct { LONG value, unused[3]; } words[LISTS];                      /* each address uses a list of its own */

static void WINAPI at_exit(void *count)
{
    static CRITICAL_SECTION section;
    static SRWLOCK lock = SRWLOCK_INIT;
    LONG other = 1;
    int i;
    for (i = 0; i < LISTS; ++i)
    {
        WakeByAddressSingle(&words[i]);
        WakeByAddressAll(&words[i]);
        WaitOnAddress(&words[i], &other, sizeof(other), 0);                 /* the value is another one */
        WaitOnAddress(&words[i], &words[i].unused, sizeof(LONG), 1);        /* waits until the time is over */
        if (i % 16) continue;
        InitializeCriticalSection(&section);
        EnterCriticalSection(&section);
        LeaveCriticalSection(&section);
        AcquireSRWLockExclusive(&lock);
        ReleaseSRWLockExclusive(&lock);
    }
    InterlockedIncrement(count);
}

/* a counter that the caller and its victims share */
static LONG *counter(const char *name)
{
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(LONG), name);
    return map ? MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, 0) : NULL;
}

static DWORD WINAPI busy(void *arg)
{
    ULONG_PTR number = (ULONG_PTR)arg, i;
    LONG zero = 0;
    for (i = number; ; i += 7)
    {
        if (number % 2) WaitOnAddress(&words[i % LISTS], &zero, sizeof(zero), 1);
        else WakeByAddressSingle(&words[i % LISTS]);
    }
    return 0;
}

static volatile LONG started, go;

static DWORD WINAPI first(void *arg)
{
    LONG zero = 0;
    started = 1;
    while (!go) YieldProcessor();
    WaitOnAddress(&words[1], &zero, sizeof(zero), INFINITE);
    return 0;
}

static volatile LONG turn;

static void take_turns(LONG mine)
{
    LONG i, seen;
    for (i = 0; i < 20000; ++i)
    {
        while ((seen = turn) != mine) WaitOnAddress(&turn, &seen, sizeof(seen), INFINITE);
        turn = !mine;
        WakeByAddressSingle((void *)&turn);
    }
}

static DWORD WINAPI worker(void *arg)
{
    started = 1;
    take_turns(1);
    return 0;
}

/* the exit code of the libraries runs, but the worker lives: a wake-up that gets lost now is one too many */
static void shut_down(void)
{
    void (WINAPI *shutdown)(void) = (void *)GetProcAddress(GetModuleHandleA("ntdll"), "LdrShutdownProcess");
    HANDLE thread = CreateThread(NULL, 0, worker, NULL, 0, NULL);
    while (!started) Sleep(1);
    shutdown();
    take_turns(0);
    WaitForSingleObject(thread, INFINITE);
    TerminateProcess(GetCurrentProcess(), 0);
}

static int victim(int number, const char *name)
{
    ULONG_PTR i;
    LONG *count = counter(name);
    if (!count || !FlsSetValue(FlsAlloc(at_exit), count)) return 2;
    if (number % 8 == 7) shut_down();
    if (number % 2)
    {
        LARGE_INTEGER frequency, now, end;
        QueryPerformanceFrequency(&frequency);
        CreateThread(NULL, 0, first, NULL, 0, NULL);
        while (!started) Sleep(1);
        QueryPerformanceCounter(&end);
        end.QuadPart += frequency.QuadPart * (number * 7 % 96) / 32000;                              /* 0 to 3 ms */
        go = 1;
        do QueryPerformanceCounter(&now); while (now.QuadPart < end.QuadPart);
    }
    else
    {
        for (i = 0; i < THREADS; ++i) CreateThread(NULL, 0, busy, (void *)i, 0, NULL);
        Sleep(20 + number % 32);
    }
    ExitProcess(0);
}

int main(int argc, char **argv)
{
    int i, j, failed = 0, kind[3] = { 0, 0, 0 };
    char name[40];
    LONG *count;
    if (argc == 3) return victim(atoi(argv[1]), argv[2]);
    snprintf(name, sizeof(name), "exit-while-waking-%lu", GetCurrentProcessId());
    if (!(count = counter(name))) return 1;
    for (i = 0; i < VICTIMS; i += TOGETHER)
    {
        PROCESS_INFORMATION process[TOGETHER];
        for (j = 0; j < TOGETHER; ++j)
        {
            STARTUPINFOA info = { sizeof(info) };
            char line[2 * MAX_PATH], path[MAX_PATH];
            GetModuleFileNameA(NULL, path, sizeof(path));
            snprintf(line, sizeof(line), "\"%s\" %d %s", path, i + j, name);
            if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &info, &process[j])) return 1;
            CloseHandle(process[j].hThread);
        }
        for (j = 0; j < TOGETHER; ++j)
        {
            DWORD result = 0;
            if (WaitForSingleObject(process[j].hProcess, LIMIT)) { TerminateProcess(process[j].hProcess, 1); ++failed; ++kind[j == 7 ? 2 : j % 2]; }
            else if (GetExitCodeProcess(process[j].hProcess, &result) && result) { printf("victim ended with %#lx\n", result); ++failed; }
            CloseHandle(process[j].hProcess);
        }
    }
    if (failed) { printf("exit-while-waking: FAILED, %d of %d did not end (%d busy, %d first, %d shutdown)\n", failed, VICTIMS, kind[0], kind[1], kind[2]); return 1; }
    if (*count != VICTIMS) { printf("exit-while-waking: FAILED, the callback ran in %ld of %d\n", *count, VICTIMS); return 1; }
    printf("exit-while-waking: ok %d\n", VICTIMS);
    return 0;
}
