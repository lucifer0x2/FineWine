/* waits.c: how late timed waits end. Run by tests/perf/run.sh.
 *
 * A frame limiter or a paced thread sleeps for most of a frame. At 120 frames a second it has 8.33 ms, so a wait that ends
 * 1.5 ms late can miss the display's next refresh. Windows threads of different priorities get different timers from macOS.
 * A wait that ends early is an error. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 2
#endif

enum kind { SLEEP, EVENT, TIMER, FINE_TIMER };
static HANDLE event, timer, fine_timer;
static int early;

static double now(void)
{
    LARGE_INTEGER count, frequency;
    QueryPerformanceCounter(&count);
    QueryPerformanceFrequency(&frequency);
    return 1e3*(double)count.QuadPart/(double)frequency.QuadPart;
}

static int compare(const void *a, const void *b)
{
    double d = *(const double *)a - *(const double *)b;
    return d < 0 ? -1 : d > 0;
}

static void measure(const char *thread, const char *name, enum kind kind, int ms)
{
    enum { COUNT = 100 };
    double late[COUNT];
    int i;
    for (i = 0; i < COUNT; ++i)
    {
        const HANDLE which = kind == TIMER ? timer : fine_timer;
        const double begin = now();
        LARGE_INTEGER due;
        due.QuadPart = -10000LL*ms;
        switch (kind)
        {
        case SLEEP: Sleep(ms); break;
        case EVENT: WaitForSingleObject(event, ms); break;
        default:
            SetWaitableTimer(which, &due, 0, NULL, NULL, FALSE);
            WaitForSingleObject(which, INFINITE);
        }
        late[i] = now() - begin - ms;
        early += late[i] < -.002;
    }
    qsort(late, COUNT, sizeof(*late), compare);
    printf("%-20s %-22s %d ms: late by %5.2f median, %5.2f p99, %5.2f at most\n",
           thread, name, ms, late[COUNT/2], late[COUNT*99/100 - 1], late[COUNT - 1]);
}

static DWORD WINAPI measure_all(void *thread)
{
    measure(thread, "Sleep", SLEEP, 1);
    measure(thread, "Sleep", SLEEP, 7);
    measure(thread, "WaitForSingleObject", EVENT, 7);
    measure(thread, "waitable timer", TIMER, 7);
    if (fine_timer) measure(thread, "high resolution timer", FINE_TIMER, 7);
    return 0;
}

static void on_thread(const char *name, int priority)
{
    HANDLE thread = CreateThread(NULL, 0, measure_all, (void *)name, CREATE_SUSPENDED, NULL);
    SetThreadPriority(thread, priority);
    ResumeThread(thread);
    WaitForSingleObject(thread, INFINITE);
    CloseHandle(thread);
}

int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    event = CreateEventA(NULL, TRUE, FALSE, NULL);
    timer = CreateWaitableTimerA(NULL, TRUE, NULL);
    fine_timer = CreateWaitableTimerExA(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    measure_all("first thread");
    on_thread("normal thread", THREAD_PRIORITY_NORMAL);
    on_thread("below normal thread", THREAD_PRIORITY_BELOW_NORMAL);
    printf("waits that ended early: %d\n", early);
    return early != 0;
}
