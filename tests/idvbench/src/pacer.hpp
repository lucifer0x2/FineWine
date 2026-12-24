#pragma once
#include <windows.h>

// Hold the client's 60 Hz cadence on displays with any refresh rate.
class Pacer {
public:
    Pacer(bool free, int refresh);
    ~Pacer();
    UINT sync() const { return vsync ? 1 : 0; }
    const char *name() const { return free ? "free" : vsync ? "60-vsync" : "60-timer"; }
    void wait();                      // before the frame starts

private:
    bool free, vsync;
    HANDLE timer = nullptr;
    double due = 0;
};
double milliseconds();
