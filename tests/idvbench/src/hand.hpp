#pragma once
#include "timeline.hpp"
#include <cstdio>
#include <windows.h>

// A scripted hand on a mouse, for renderers that look at the input. The movements come from a thread of this process through
// SendInput, 250 a second, or from a second process, as from a program that turns a gamepad into a mouse. Where the hand is
// at a moment is a plain function of time (path), so what a picture should show is known. The benchmark reads them like a
// game, once a frame, and turns a camera behind the first figure. mouse.csv has a line for each frame.
class Hand {
public:
    enum Way { None, Raw, Poll, Other } way = None;      // raw input, the pointer's place, raw input from a second process
    static double path(double seconds, int axis);        // counts since the start
    static int drive(double start, double seconds);      // moves the mouse; `start` in milliseconds of the counter
    void begin(HWND window, Way by, double seconds);
    void input(LPARAM handle);                           // WM_INPUT
    void apply(Moment &moment, int frame);

private:
    static constexpr double gain = .0011;                // radians a count
    long x = 0, y = 0;
    POINT first{};
    double start = 0;
    FILE *log = nullptr;
};
