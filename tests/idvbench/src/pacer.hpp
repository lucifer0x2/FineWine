#pragma once
#include <windows.h>

// Hold the client's 60 Hz cadence on displays with any refresh rate.
// Or let the display hold it, by the interval that Present is asked for.
enum class Pace { Sixty, Free, Display };
class Pacer {
public:
    Pacer(Pace pace, int refresh);
    ~Pacer();
    UINT sync() const { return interval; }
    const char *name() const { return free ? "free" : interval ? "60-vsync" : "60-timer"; }
    void wait();                      // before the frame starts

private:
    bool free;
    UINT interval;
    HANDLE timer = nullptr;
    double due = 0;
};
double milliseconds();
