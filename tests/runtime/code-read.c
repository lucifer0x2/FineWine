/* Code that a file read puts into memory must run in its new form, on any thread.
 *
 * An emulator is told when a read has finished and drops what it translated from that memory. FEX
 * did so under its two global locks for every read. It now asks first whether the memory can hold
 * code (patches/fex/0027). The answer must not miss memory that becomes code while the read still
 * runs, and without DEP all readable memory is code.
 *
 * Each case reads small functions ("mov eax, value; ret") from a file and calls them:
 *   - over code in writable and executable memory
 *   - into plain memory that is then made executable, and plain again
 *   - with one long read of which only the last page is code
 *   - with that page made executable, and called, by another thread while the read runs
 *   - 32-bit only: over code in plain memory, with DEP turned off
 * On 16K hosts FEX also checks code in writable memory each time it runs, which hides a missed
 * read. Run it with FEX_SMCCHECKS=none too: then only the notice of the read is left.
 * Prints "code-read: ok <calls>", or what ran old code. Builds for x64 and 32-bit. */
#include <windows.h>
#include <stdio.h>

#define PAGE 0x1000
#define PAGES 64            /* in a long read */
#define RECORDS 8
#define ROUNDS 4000

typedef unsigned (*function)(void);
static HANDLE file;
static unsigned char *block;
static volatile LONG calls, bad, start, finished, round_value, delay;

/* no two records share a byte of their value, and none is what fresh memory holds */
static unsigned value_of(unsigned record) { return (record % RECORDS + 1) * 0x01010101u; }

static void expect(const char *what, unsigned char *at, unsigned record)
{
    unsigned got = ((function volatile)(function)at)();
    InterlockedIncrement(&calls);
    if (got != value_of(record) && InterlockedIncrement(&bad) <= 8)
        printf("%s: got %#x, expected %#x\n", what, got, value_of(record));
}

/* The first pages of a record. Every page of it holds the same function at its start. */
static void read_record(unsigned char *to, unsigned record, unsigned pages)
{
    DWORD got = 0;
    SetFilePointer(file, (record % RECORDS) * PAGES * PAGE, NULL, FILE_BEGIN);
    if ((!ReadFile(file, to, pages * PAGE, &got, NULL) || got != pages * PAGE) && InterlockedIncrement(&bad) <= 8)
        printf("a read of %u pages gave %lu bytes, error %lu\n", pages, got, GetLastError());
}

static int make_file(void)
{
    static unsigned char page[PAGE];
    char dir[MAX_PATH], path[MAX_PATH];
    DWORD done;
    unsigned record, i;
    GetTempPathA(sizeof(dir), dir);
    GetTempFileNameA(dir, "crd", 0, path);
    file = CreateFileA(path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    memset(page, 0xcc, sizeof(page));
    for (record = 0; record < RECORDS; ++record)
    {
        page[0] = 0xb8;                                 /* mov eax, value */
        *(unsigned *)(page + 1) = value_of(record);
        page[5] = 0xc3;                                 /* ret */
        for (i = 0; i < PAGES; ++i) if (!WriteFile(file, page, PAGE, &done, NULL) || done != PAGE) return 0;
    }
    return 1;
}

static void protect(unsigned char *at, DWORD protection)
{
    DWORD old;
    if (!VirtualProtect(at, PAGE, protection, &old) && InterlockedIncrement(&bad) <= 8)
        printf("VirtualProtect %#lx: error %lu\n", protection, GetLastError());
}

/* Makes the last page of the block executable and runs it, at a different moment of each read. What it gets may be old
 * or new. Afterwards only the new form is right. */
static DWORD WINAPI runner(void *arg)
{
    unsigned char *code = block + (PAGES - 1) * PAGE;
    LONG round, i;
    for (round = 1; round <= ROUNDS; ++round)
    {
        while (start != round) YieldProcessor();
        for (i = delay; i > 0; --i) YieldProcessor();
        protect(code, PAGE_EXECUTE_READWRITE);
        ((function volatile)(function)code)();
        InterlockedIncrement(&finished);
        while (finished != 2) YieldProcessor();
        expect("made executable during the read, that thread", code, round_value);
        InterlockedIncrement(&finished);
    }
    return 0;
}

static void during_the_read(void)
{
    unsigned char *code = block + (PAGES - 1) * PAGE;
    HANDLE thread;
    LONG round;
    protect(code, PAGE_READWRITE);
    read_record(block, 0, PAGES);
    thread = CreateThread(NULL, 0, runner, NULL, 0, NULL);
    for (round = 1; round <= ROUNDS; ++round)
    {
        round_value = round;
        delay = round * 7 % 1500;
        finished = 0;
        start = round;
        read_record(block, round, PAGES);
        InterlockedIncrement(&finished);
        while (finished != 3) YieldProcessor();
        expect("made executable during the read, the reader", code, round);
        protect(code, PAGE_READWRITE);
    }
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
}

int main(void)
{
    unsigned char *page = VirtualAlloc(NULL, PAGE, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    unsigned char *plain = VirtualAlloc(NULL, PAGE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    unsigned i;

    setvbuf(stdout, NULL, _IONBF, 0);
    block = VirtualAlloc(NULL, PAGES * PAGE, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!page || !plain || !block || !make_file()) { printf("code-read: no memory or no file\n"); return 1; }

    for (i = 1; i < 200; ++i)
    {
        read_record(page, i, 1);
        expect("writable and executable", page, i);
        expect("writable and executable, again", page, i);
    }
    for (i = 1; i < 200; ++i)
    {
        read_record(plain, i, 1);
        protect(plain, PAGE_EXECUTE_READ);
        expect("made executable after the read", plain, i);
        protect(plain, PAGE_READWRITE);
    }
    protect(block + (PAGES - 1) * PAGE, PAGE_EXECUTE_READWRITE);
    for (i = 1; i < 200; ++i)
    {
        read_record(block, i, PAGES);
        expect("last page of a long read", block + (PAGES - 1) * PAGE, i);
    }
    during_the_read();
#ifndef _WIN64
    {
        /* as Wine's loader does for a program that was not linked for DEP; there is no documented call for it */
        ULONG flags = 2; /* MEM_EXECUTE_OPTION_ENABLE */
        LONG (WINAPI *set)(HANDLE, ULONG, void *, ULONG) =
            (void *)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtSetInformationProcess");
        LONG status = set(GetCurrentProcess(), 34 /* ProcessExecuteFlags */, &flags, sizeof(flags));
        if (status) { printf("DEP cannot be turned off, status %#lx\n", status); InterlockedIncrement(&bad); }
        else for (i = 1; i < 200; ++i)
        {
            read_record(plain, i, 1);
            expect("plain memory without DEP", plain, i);
        }
    }
#endif
    CloseHandle(file);
    if (bad) { printf("code-read: FAILED, %ld of %ld\n", bad, calls); return 1; }
    printf("code-read: ok %ld\n", calls);
    return 0;
}
