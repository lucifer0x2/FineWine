/* A program that ends while it starts threads.
 *
 * The emulator suspends the other threads before Wine ends them, so that none is ended while it holds
 * one of the emulator's locks. It knew only the threads that had started. One that was just starting
 * could take the lock after that, and was ended with it. The last thread still runs the program's
 * exit code, and waited for the lock for good (patches/fex/0035).
 *
 * Without an argument the program starts 480 victims, 8 at a time. Each of them creates 1 to 16 threads
 * and ends the process at once, so that some of them arrive while the emulator suspends the others.
 * Its FLS callback, which Wine calls first of all at the end of the process, then allocates, protects,
 * runs and frees memory, as the exit code of a library can, and counts itself in shared memory.
 * The caller has to give up after a time limit, too.
 * A stress test, no proof: the gap is a few instructions wide and was found by reading.
 * It also found that the last thread of a 32-bit victim could spin on a list of waiters in ntdll that an
 * ended thread had locked (up to 6 of 480 victims, runtime patch 0176; exit-while-waking.c tests that directly).
 * Prints "exit-while-starting: ok <victims>", or how many did not end. Builds for x64 and 32-bit. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

enum { VICTIMS = 480, TOGETHER = 8, LIMIT = 10000 };

static void WINAPI at_exit(void *count)
{
    int i;
    for (i = 0; i < 20; ++i)
    {
        DWORD old;
        unsigned char *memory = VirtualAlloc(NULL, 0x4000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!memory) return;
        memory[0] = 0xc3;                                                                       /* ret */
        VirtualProtect(memory, 0x4000, PAGE_EXECUTE_READ, &old);
        ((void (*)(void))memory)();
        VirtualFree(memory, 0, MEM_RELEASE);
    }
    InterlockedIncrement(count);
}

/* a counter that the caller and its victims share */
static LONG *counter(const char *name)
{
    HANDLE map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(LONG), name);
    return map ? MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, 0) : NULL;
}

static DWORD WINAPI brief(void *arg) { return 0; }

static int victim(int number, const char *name)
{
    int i;
    LONG *count = counter(name);
    if (!count || !FlsSetValue(FlsAlloc(at_exit), count)) return 2;
    for (i = number % 16; i >= 0; --i) CreateThread(NULL, 0, brief, NULL, 0, NULL);
    for (i = number / 16 * 37 % 500; i; --i) YieldProcessor();
    ExitProcess(0);
}

int main(int argc, char **argv)
{
    int i, j, failed = 0;
    char name[40];
    LONG *count;
    if (argc == 3) return victim(atoi(argv[1]), argv[2]);
    snprintf(name, sizeof(name), "exit-while-starting-%lu", GetCurrentProcessId());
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
            if (WaitForSingleObject(process[j].hProcess, LIMIT)) { TerminateProcess(process[j].hProcess, 1); ++failed; }
            else if (GetExitCodeProcess(process[j].hProcess, &result) && result) { printf("victim ended with %#lx\n", result); ++failed; }
            CloseHandle(process[j].hProcess);
        }
    }
    if (failed) { printf("exit-while-starting: FAILED, %d of %d did not end\n", failed, VICTIMS); return 1; }
    if (*count != VICTIMS) { printf("exit-while-starting: FAILED, the callback ran in %ld of %d\n", *count, VICTIMS); return 1; }
    printf("exit-while-starting: ok %d\n", VICTIMS);
    return 0;
}
