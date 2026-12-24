/* apc-target-ends.c: a call into another process returns when its target ends in the middle of it.
 *
 * VirtualQueryEx, VirtualProtectEx, VirtualAllocEx and others are executed by a thread of the target process, and the caller waits for
 * its answer. If the target ended after it had taken the call and before it answered, the caller waited for ever.
 * Runtime patch 0174 makes the server tell the caller. A thread that is killed while it executes a call goes on until its next
 * request to the server, so the call may have been done although the answer is lost. The caller may repeat a query, but has to report
 * an error for a call that changes something.
 *
 *   apc-target-ends.exe [ROUNDS]   default 100. "process": the target process is ended during a query over 64 GB, which takes some ms.
 *                                  "exit": it ends itself at that moment. "thread": only the threads that execute the query are ended,
 *                                  one after the other; the next one has to answer. "count": the same with CreateRemoteThread; each
 *                                  thread counts itself, and none may run twice, or not at all if the call succeeded. "memory": the
 *                                  same with VirtualAllocEx and VirtualFreeEx; no block may be there that no failed call explains
 * Prints "apc-target-ends: ok" and returns 0. A call that takes more than 10 s counts as hung, and the program ends with 1.
 * A 32-bit build has room for 1 GB only and rarely meets the moment.
 * Build: x86_64-w64-mingw32-clang -O2 -o apc-target-ends.exe apc-target-ends.c */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIZE ((SIZE_T)(sizeof(void *) == 8 ? 64 : 1) << 30)
#define BLOCK (SIZE / (sizeof(void *) == 8 ? 4 : 64) + 0x10000)    /* a lost call leaves one behind; there has to be room for 30 */
#define THREADS 30
#define COUNTERS 100000

struct shared
{
    volatile LONG ready, end;
    char *memory;                       /* 64 GB in the target */
    LPTHREAD_START_ROUTINE wait, count; /* wait_for_ever(), count_one() and counters in the target */
    volatile LONG *target_counters;
    volatile LONG counters[COUNTERS];
};

static struct shared *shared;
static HANDLE target;
static volatile LONG calls, ended, stop, refused;
static DWORD last_error;
static BYTE succeeded[COUNTERS];
static int all_refused, lost_but_run;

static DWORD WINAPI count_one(void *counter) { return InterlockedIncrement(counter); }

/* An alertable wait is one in the server, and the server gives a call to the first thread that is in one. Sleep() is none. */
static DWORD WINAPI wait_for_ever(void *arg) { (void)arg; for (;;) SleepEx(INFINITE, TRUE); }

/* Ask until the target is gone. */
static DWORD WINAPI caller(void *arg)
{
    (void)arg;
    while (!stop)
    {
        MEMORY_BASIC_INFORMATION info;
        if (!VirtualQueryEx(target, shared->memory, &info, sizeof(info))) { last_error = GetLastError(); break; }
        InterlockedIncrement(&calls);
    }
    ended = 1;
    return 0;
}

/* Start threads in the target until told to stop. */
static DWORD WINAPI starter(void *arg)
{
    (void)arg;
    while (!stop && calls < COUNTERS)
    {
        HANDLE thread = CreateRemoteThread(target, NULL, 0, shared->count, (void *)(shared->target_counters + calls), 0, NULL);
        if (thread) succeeded[calls] = 1, CloseHandle(thread);
        else if ((last_error = GetLastError()) == ERROR_ACCESS_DENIED) ++refused;
        else break;
        InterlockedIncrement(&calls);
    }
    ended = 1;
    return 0;
}

static int child(const char *mode)
{
    HANDLE map = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, mode + 1);
    if (!map || !(shared = MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(*shared)))) return 3;
    shared->memory = VirtualAlloc(NULL, SIZE, MEM_RESERVE, PAGE_READWRITE);
    shared->wait = wait_for_ever;
    shared->count = count_one;
    shared->target_counters = shared->counters;
    InterlockedExchange(&shared->ready, 1);
    /* "t" and "c": never wait, so that the server gives the calls to the threads that do */
    if (strchr("tcm", *mode)) for (;;) YieldProcessor();
    while (!shared->end) Sleep(1);
    ExitProcess(7);
}

/* Reserve blocks in the target and free them until told to stop. */
static DWORD WINAPI allocator(void *arg)
{
    (void)arg;
    while (!stop)
    {
        void *block = VirtualAllocEx(target, NULL, BLOCK, MEM_RESERVE, PAGE_READWRITE);
        if (!block && (last_error = GetLastError()) != ERROR_ACCESS_DENIED) break;
        if (!block) ++refused;
        else if (!VirtualFreeEx(target, block, 0, MEM_RELEASE))
        {
            if ((last_error = GetLastError()) != ERROR_ACCESS_DENIED) { printf("a block could not be freed, error %lu: freed TWICE?\n", last_error); break; }
            ++refused;
        }
        InterlockedIncrement(&calls);
    }
    ended = 1;
    return 0;
}

static int check_blocks(int round)
{
    MEMORY_BASIC_INFORMATION info;
    char *address = NULL;
    int blocks = 0;
    while (VirtualQueryEx(target, address, &info, sizeof(info)))
    {
        blocks += info.State == MEM_RESERVE && info.RegionSize == BLOCK && info.BaseAddress == info.AllocationBase;
        if ((char *)info.BaseAddress + info.RegionSize <= address) break;
        address = (char *)info.BaseAddress + info.RegionSize;
    }
    if (!address) { printf("mode m, round %d: the target cannot be queried, error %lu\n", round, GetLastError()); return 1; }
    if (blocks > refused) printf("mode m, round %d: after %ld calls %d blocks are left, but only %ld calls failed: allocated TWICE\n", round, calls, blocks, refused);
    return blocks > refused;
}

/* Every thread that starter() started has run once. */
static int check_counters(int round)
{
    int i, wait, missing = 0, twice = 0;
    for (wait = 0; wait < 5000; ++wait)     /* the last ones may still be starting */
    {
        for (i = missing = 0; i < calls; ++i) missing += succeeded[i] && !shared->counters[i];
        if (!missing) break;
        Sleep(1);
    }
    Sleep(50);
    for (i = 0; i < calls; ++i) twice += shared->counters[i] > 1, lost_but_run += !succeeded[i] && shared->counters[i];
    if (missing || twice) printf("mode c, round %d: of %ld threads %d ran TWICE, %d did not run\n", round, calls, twice, missing);
    return missing || twice;
}

/* 0 if the calls went on or ended as they should */
static int one_round(const char *self, char mode, int round)
{
    char name[64], line[MAX_PATH + 80];
    const int single = mode == 't' || mode == 'c' || mode == 'm';
    PROCESS_INFORMATION info;
    STARTUPINFOA startup = {.cb = sizeof(startup)};
    HANDLE map, thread, threads[THREADS];
    int i, wait, failed = 0;

    sprintf(name, "apc-target-ends-%lu-%c-%d", GetCurrentProcessId(), mode, round);
    map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(*shared), name);
    if (!map || !(shared = MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(*shared)))) { printf("no shared memory\n"); return 1; }
    sprintf(line, "\"%s\" child %c%s", self, mode, name);
    if (!CreateProcessA(NULL, line, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &info)) { printf("CreateProcess: %lu\n", GetLastError()); return 1; }
    for (i = 0; !shared->ready && i < 20000; ++i) Sleep(1);
    target = info.hProcess;
    calls = ended = stop = refused = last_error = 0;
    memset(succeeded, 0, sizeof(succeeded));
    if (!shared->ready || !shared->memory) { printf("the target did not start\n"); TerminateProcess(target, 1); return 1; }
    if (single)
        for (i = 0; i < THREADS; ++i)
            threads[i] = CreateRemoteThread(target, NULL, 0, shared->wait, NULL, 0, NULL);
    if (single) Sleep(50);
    thread = CreateThread(NULL, 0, mode == 'c' ? starter : mode == 'm' ? allocator : caller, NULL, 0, NULL);
    for (i = 0; calls < 3 && i < 10000 && !ended; ++i) Sleep(1);
    if (calls < 3 || ended) printf("mode %c, round %d: %s before anything was ended, error %lu\n", mode, round, ended ? "the calls failed" : "HUNG", last_error), failed = 1;
    Sleep(rand() % 8);
    if (mode == 'p') TerminateProcess(target, 7);
    else if (mode == 'e') InterlockedExchange(&shared->end, 1);
    else
    {
        for (i = 0; i < THREADS && !failed; ++i)
        {
            const LONG before = calls;
            TerminateThread(threads[i], 0);
            for (wait = 0; calls < before + 2 && !ended && wait < 10000; ++wait) Sleep(1);
            if (calls < before + 2) printf("mode %c, round %d: %s after thread %d was ended, error %lu\n", mode, round, ended ? "the calls failed" : "HUNG", i, last_error), failed = 1;
            Sleep(rand() % 4);
        }
        if (mode != 't')
        {
            stop = 1;
            if (!failed && WaitForSingleObject(thread, 10000)) printf("mode %c, round %d: HUNG when told to stop, after %ld calls\n", mode, round, calls), failed = 1;
            if (!failed) failed = mode == 'c' ? check_counters(round) : check_blocks(round), all_refused += refused;
            last_error = ERROR_ACCESS_DENIED;
        }
        TerminateProcess(target, 7);
    }
    if (!failed && WaitForSingleObject(thread, 10000)) printf("mode %c, round %d: HUNG after %ld calls\n", mode, round, calls), failed = 1;
    if (!failed && last_error != ERROR_ACCESS_DENIED) printf("mode %c, round %d: ended with error %lu\n", mode, round, last_error), failed = 1;
    if (WaitForSingleObject(target, 5000) && !failed) printf("mode %c, round %d: the target did not end\n", mode, round), failed = 1;
    if (!failed) CloseHandle(thread), CloseHandle(info.hProcess);
    CloseHandle(info.hThread);
    if (single) for (i = 0; i < THREADS; ++i) CloseHandle(threads[i]);
    UnmapViewOfFile(shared);
    CloseHandle(map);
    return failed;
}

int main(int argc, char **argv)
{
    static const char modes[] = "petcm", *const names[] = {"process", "exit", "thread", "count", "memory"};
    const int rounds = argc > 1 ? atoi(argv[1]) : 100;
    int m, i, failures = 0;
    char self[MAX_PATH];
    if (argc > 2 && !strcmp(argv[1], "child")) return child(argv[2]);
    GetModuleFileNameA(NULL, self, sizeof(self));
    srand(GetTickCount());
    for (m = 0; m < 5; ++m)
    {
        int failed = 0, count = m >= 2 ? (rounds + 9) / 10 : rounds;
        for (i = 0; i < count && failed < 5; ++i) failed += one_round(self, modes[m], i);
        printf("apc-target-ends: %s: %d of %d rounds failed\n", names[m], failed, i);
        if (m >= 3) printf("apc-target-ends: %d calls lost their answer and were reported as failed\n", all_refused);
        if (m == 3) printf("apc-target-ends: %d of them had started the thread\n", lost_but_run);
        all_refused = 0;
        fflush(stdout);
        failures += failed;
    }
    printf(failures ? "apc-target-ends: FAILED\n" : "apc-target-ends: ok\n");
    fflush(stdout);
    TerminateProcess(GetCurrentProcess(), failures != 0);  /* a hung thread must not keep the program */
    return 1;
}
