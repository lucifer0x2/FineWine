/* timed-waits.c: timed waits never end early, lose no wake and report the right status.
 * Console program without arguments, prints "timed-waits: ok" at the end. How late waits end is measured by tests/perf/waits.c.
 *
 * Wine cuts a timed wait into parts on macOS (dlls/ntdll/unix/deadline.c). A wake or an APC may arrive between two parts, and a
 * part may end without the wait being over. So wakes are sent at every moment of a wait here, mostly near its end.
 * Build: x86_64-w64-mingw32-clang -O2 -o timed-waits.exe timed-waits.c -lsynchronization */
#include <windows.h>
#include <winternl.h>
#include <stdio.h>
#include <stdlib.h>

#define SOON 1000    /* ms; a wake that takes longer was lost */
#define LONG_WAIT 20000

typedef LONGLONG ticks;    /* 100 ns, the unit of NT timeouts and of Wine's performance counter */

static NTSTATUS (WINAPI *pNtDelayExecution)(BOOLEAN, const LARGE_INTEGER *);
static NTSTATUS (WINAPI *pNtWaitForSingleObject)(HANDLE, BOOLEAN, const LARGE_INTEGER *);
static NTSTATUS (WINAPI *pNtWaitForMultipleObjects)(ULONG, const HANDLE *, ULONG, BOOLEAN, const LARGE_INTEGER *);
static NTSTATUS (WINAPI *pNtWaitForAlertByThreadId)(const void *, const LARGE_INTEGER *);
static NTSTATUS (WINAPI *pNtAlertThreadByThreadId)(HANDLE);
static NTSTATUS (WINAPI *pNtQuerySystemTime)(LARGE_INTEGER *);
static int failures, apcs;

static void check(int ok, const char *what, LONGLONG got, LONGLONG expected)
{
    if (ok || ++failures > 20) return;
    printf("timed-waits: %s: got %lld (%#llx), expected %lld\n", what, got, got, expected);
}
static void equal(const char *what, LONGLONG got, LONGLONG expected) { check(got == expected, what, got, expected); }

static ticks counter(void)
{
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    return frequency.QuadPart == 10000000 ? now.QuadPart : (ticks)((double)now.QuadPart * 1e7 / (double)frequency.QuadPart);
}
static ticks system_time(void) { LARGE_INTEGER now; pNtQuerySystemTime(&now); return now.QuadPart; }
static void spin(ticks length) { const ticks end = counter() + length; while (counter() < end) YieldProcessor(); }
static HANDLE event(BOOL manual) { return CreateEventW(NULL, manual, FALSE, NULL); }

/* Every kind of wait that nobody ends. handles: two events, a semaphore, and a mutex of another thread. */
enum { DELAY, DELAY_ALERTABLE, SINGLE, SINGLE_ALERTABLE, ANY, ALL, MUTEX, ALERT, KINDS };
static const char *const names[] = {"delay", "alertable delay", "one event", "one event, alertable", "any of three", "all of three",
                                    "mutex", "thread alert"};

static NTSTATUS wait(int kind, const HANDLE *handles, const LARGE_INTEGER *timeout)
{
    switch (kind)
    {
    case DELAY: return pNtDelayExecution(FALSE, timeout);
    case DELAY_ALERTABLE: return pNtDelayExecution(TRUE, timeout);
    case SINGLE: return pNtWaitForSingleObject(handles[0], FALSE, timeout);
    case SINGLE_ALERTABLE: return pNtWaitForSingleObject(handles[0], TRUE, timeout);
    case ANY: return pNtWaitForMultipleObjects(3, handles, 1, FALSE, timeout);
    case ALL: return pNtWaitForMultipleObjects(3, handles, 0, FALSE, timeout);
    case MUTEX: return pNtWaitForSingleObject(handles[3], FALSE, timeout);
    default: return pNtWaitForAlertByThreadId(NULL, timeout);
    }
}

static void test_never_early(const HANDLE *handles)
{
    static const ticks lengths[] = {1, 7, 99, 333, 801, 1003, 5000, 9999, 12345, 33333, 70000, 166667, 700001};
    int kind, i, round;
    for (kind = 0; kind < KINDS; ++kind) for (i = 0; i < ARRAYSIZE(lengths); ++i) for (round = 0; round < (i < 10 ? 40 : 5); ++round)
    {
        const NTSTATUS over = kind <= DELAY_ALERTABLE ? 0 : STATUS_TIMEOUT;
        LARGE_INTEGER timeout;
        ticks begin = counter(), took;
        timeout.QuadPart = -lengths[i];
        equal(names[kind], wait(kind, handles, &timeout), over);
        took = counter() - begin;
        check(took >= lengths[i], "a relative wait ended early", took, lengths[i]);
        check(took < lengths[i] + SOON * 10000, "a relative wait did not end", took, lengths[i]);

        timeout.QuadPart = system_time() + lengths[i];
        equal(names[kind], wait(kind, handles, &timeout), over);
        took = system_time();
        check(took >= timeout.QuadPart, "an absolute wait ended early", took, timeout.QuadPart);
    }
}

static void test_no_wait(const HANDLE *handles)
{
    static const ticks timeouts[] = {0, 1, 1000000};    /* poll, and system times long gone */
    int kind, i;
    for (kind = 0; kind < KINDS; ++kind) for (i = 0; i < ARRAYSIZE(timeouts); ++i)
    {
        const ticks begin = counter();
        LARGE_INTEGER timeout;
        NTSTATUS status;
        timeout.QuadPart = timeouts[i];
        status = wait(kind, handles, &timeout);
        if (kind == DELAY && status == 0x40000024 /* STATUS_NO_YIELD_PERFORMED */) status = 0;
        equal(names[kind], status, kind <= DELAY_ALERTABLE ? 0 : STATUS_TIMEOUT);
        check(counter() - begin < SOON * 10000, "a poll waited", counter() - begin, 0);
    }
}

/* One thread waits, the other wakes it at some moment. */
struct duel { int kind; HANDLE handles[4], go; DWORD tid; ticks delay; volatile LONG sent; };

static DWORD WINAPI waker(void *arg)
{
    struct duel *d = arg;
    while (!WaitForSingleObject(d->go, INFINITE) && d->delay >= 0)
    {
        spin(d->delay);
        InterlockedExchange(&d->sent, 1);
        if (d->kind == ALERT) pNtAlertThreadByThreadId(ULongToHandle(d->tid));
        else if (d->kind == ALL) { ReleaseSemaphore(d->handles[2], 1, NULL); SetEvent(d->handles[1]); SetEvent(d->handles[0]); }
        else SetEvent(d->handles[0]);
    }
    return 0;
}

static void test_wakes(void)
{
    static const int kinds[] = {SINGLE, SINGLE_ALERTABLE, ANY, ALL, ALERT};
    static const ticks lengths[] = {10000, 23000, -1, LONG_WAIT * 10000};    /* -1: no timeout */
    struct duel d = {0};
    HANDLE thread;
    int k, i, round, timeouts = 0, wakes = 0, strays = 0;

    d.handles[0] = event(FALSE), d.handles[1] = event(FALSE), d.handles[2] = CreateSemaphoreW(NULL, 0, 9, NULL);
    d.go = event(FALSE);
    d.tid = GetCurrentThreadId();
    thread = CreateThread(NULL, 0, waker, &d, 0, NULL);
    for (k = 0; k < ARRAYSIZE(kinds); ++k) for (i = 0; i < ARRAYSIZE(lengths); ++i) for (round = 0; round < 300; ++round)
    {
        const NTSTATUS woken = (d.kind = kinds[k]) == ALERT ? 0x101 /* STATUS_ALERTED */ : 0;
        const ticks length = lengths[i], span = i < 2 ? length : 20000;
        LARGE_INTEGER timeout, finite;
        NTSTATUS status;
        ticks begin;
        /* half of them within 0.15 ms of the end, where the last parts are */
        d.delay = round & 1 ? rand() % (int)(span + 500) : span - 1500 + rand() % 2000;
        d.sent = 0;
        timeout.QuadPart = -length;
        finite.QuadPart = -SOON * 10000;
        SetEvent(d.go);
        begin = counter();
        status = wait(d.kind, d.handles, length < 0 ? NULL : &timeout);
        begin = counter() - begin;
        if (d.kind == ALERT && status == woken && !d.sent)
        {
            /* FineWine's RtlWaitOnAddress sets the alert again after the emulator of a 32-bit program waited for a lock */
            ++strays;
            status = wait(d.kind, d.handles, &finite);
        }
        if (status == woken)
        {
            ++wakes;
            check(d.sent, names[d.kind], status, STATUS_TIMEOUT);    /* woken, but nobody did it */
            check(begin < SOON * 10000, "a wake was lost for a while", begin, d.delay);
            continue;
        }
        ++timeouts;
        equal("status of a wait with a wake", status, STATUS_TIMEOUT);
        check(length > 0 && begin >= length, "timed out early", begin, length);
        equal("the wake after a timeout is kept", wait(d.kind, d.handles, &finite), woken);
    }
    d.delay = -1;
    SetEvent(d.go);
    WaitForSingleObject(thread, INFINITE);
    printf("timed-waits: %d wakes, %d timeouts just before one, %d alerts of others\n", wakes, timeouts, strays);
    check(strays < 20, "alerts that nobody sent", strays, 0);
}

static void CALLBACK count_apc(ULONG_PTR value) { apcs += (int)value; }

struct sleeper { HANDLE ready; int kind; HANDLE handles[4]; NTSTATUS status; ticks length, took; int apcs; };
static DWORD WINAPI sleeper(void *arg)
{
    struct sleeper *s = arg;
    LARGE_INTEGER timeout;
    const ticks begin = counter();
    timeout.QuadPart = -s->length;
    SetEvent(s->ready);
    s->status = wait(s->kind, s->handles, &timeout);
    s->took = counter() - begin;
    s->apcs = apcs;
    SleepEx(0, TRUE);
    return 0;
}

static void test_interruptions(const HANDLE *handles)
{
    static const int kinds[] = {DELAY_ALERTABLE, SINGLE_ALERTABLE, DELAY, SINGLE, ALERT};
    int k, round;
    for (k = 0; k < ARRAYSIZE(kinds); ++k) for (round = 0; round < 20; ++round)
    {
        const int alertable = k < 2;
        struct sleeper s = {event(FALSE), kinds[k], {handles[0]}, -1, alertable ? LONG_WAIT * 10000 : 600000 + rand() % 9999};
        HANDLE thread = CreateThread(NULL, 0, sleeper, &s, 0, NULL);
        apcs = 0;
        WaitForSingleObject(s.ready, INFINITE);
        spin(rand() % 30000);
        /* a stop is a signal that interrupts the wait */
        SuspendThread(thread); spin(1000); ResumeThread(thread);
        QueueUserAPC(count_apc, thread, 1);
        equal("the sleeper ends", WaitForSingleObject(thread, LONG_WAIT / 2), WAIT_OBJECT_0);
        equal("APC ran once", apcs, 1);
        if (alertable)
        {
            equal("an APC ends an alertable wait", s.status, STATUS_USER_APC);
            check(s.took < SOON * 10000, "an APC was late", s.took, 0);
        }
        else
        {
            equal("an APC does not end another wait", s.status, s.kind == DELAY ? 0 : STATUS_TIMEOUT);
            equal("nor run in it", s.apcs, 0);
            check(s.took >= s.length, "an interrupted wait ended early", s.took, s.length);
        }
        CloseHandle(thread);
        CloseHandle(s.ready);
    }
}

static void test_timers(void)
{
    enum { COUNT = 12 };
    HANDLE timers[COUNT];
    ticks begin[COUNT], length[COUNT];
    int i, round;
    for (i = 0; i < COUNT; ++i) timers[i] = CreateWaitableTimerW(NULL, FALSE, NULL);
    for (round = 0; round < 60; ++round)
    {
        const int canceled = round % COUNT;
        for (i = 0; i < COUNT; ++i)
        {
            LARGE_INTEGER due;
            /* up to 40 ms, the server's own tick has 16; the canceled one must not fire before that */
            length[i] = i == canceled ? SOON * 10000 : 1 + rand() % 400000;
            begin[i] = counter();
            due.QuadPart = i & 1 ? system_time() + length[i] : -length[i];
            SetWaitableTimer(timers[i], &due, 0, NULL, NULL, FALSE);
        }
        CancelWaitableTimer(timers[canceled]);
        for (i = 0; i < COUNT - 1; ++i)
        {
            const DWORD which = WaitForMultipleObjects(COUNT, timers, FALSE, SOON);
            const ticks now = counter();
            check(which < COUNT && (int)which != canceled, "a timer that is set fires", which, i);
            if (which >= COUNT) break;
            /* the system time has a resolution of 1 us */
            check(now - begin[which] >= length[which] - (which & 1 ? 20 : 0), "a timer fired early", now - begin[which], length[which]);
        }
        equal("a canceled timer is silent", WaitForMultipleObjects(COUNT, timers, FALSE, 0), WAIT_TIMEOUT);
    }
    for (i = 0; i < COUNT; ++i) CloseHandle(timers[i]);
}

static DWORD WINAPI own_mutex(void *arg)
{
    HANDLE *handles = arg;
    WaitForSingleObject(handles[3], INFINITE);
    SetEvent(handles[4]);
    Sleep(INFINITE);
    return 0;
}

int main(void)
{
    HMODULE ntdll = GetModuleHandleA("ntdll");
    HANDLE handles[] = {event(FALSE), event(TRUE), CreateSemaphoreW(NULL, 0, 1, NULL), CreateMutexW(NULL, FALSE, NULL), event(FALSE)};
#define LOAD(name) *(FARPROC *)&p##name = GetProcAddress(ntdll, #name)
    LOAD(NtDelayExecution); LOAD(NtWaitForSingleObject); LOAD(NtWaitForMultipleObjects); LOAD(NtWaitForAlertByThreadId);
    LOAD(NtAlertThreadByThreadId); LOAD(NtQuerySystemTime);
    setvbuf(stdout, NULL, _IONBF, 0);
    CreateThread(NULL, 0, own_mutex, handles, 0, NULL);
    WaitForSingleObject(handles[4], INFINITE);

    test_never_early(handles);
    test_no_wait(handles);
    test_wakes();
    test_interruptions(handles);
    test_timers();
    if (failures) printf("timed-waits: %d failure(s)\n", failures);
    else printf("timed-waits: ok\n");
    ExitProcess(failures != 0);
}
