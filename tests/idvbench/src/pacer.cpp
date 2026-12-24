#include "pacer.hpp"
#include "gpu.hpp"

static constexpr double period = 1000./60;

double milliseconds() {
    LARGE_INTEGER t, f;
    QueryPerformanceCounter(&t);
    QueryPerformanceFrequency(&f);
    return 1000.*double(t.QuadPart)/double(f.QuadPart);
}

Pacer::Pacer(Pace pace, int refresh) : free(pace == Pace::Free), interval(free ? 0 : pace == Pace::Display ? UINT(refresh/60. + .5) : refresh >= 59 && refresh <= 61) {
    if (free || interval) return;
    timer = CreateWaitableTimerA(nullptr, TRUE, nullptr);
    if (!timer) fail("Cannot create the pacing timer");
}

Pacer::~Pacer() { if (timer) CloseHandle(timer); }

void Pacer::wait() {
    if (!timer) return;
    double t = milliseconds();
    if (due == 0 || t > due + period) due = t; // first frame, or a stall: do not catch up in a burst
    if (due - t > 1.5) {
        LARGE_INTEGER relative;
        relative.QuadPart = -LONGLONG((due - t - 1)*10000);
        if (SetWaitableTimer(timer, &relative, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer, 100);
    }
    while (milliseconds() < due) YieldProcessor();
    due += period;
}
