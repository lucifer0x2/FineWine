#pragma once
#include "hand.hpp"
#include "timeline.hpp"
#include <windows.h>

// Window plus the small amount of input the interactive mode needs.
class Viewer {
public:
    HWND window = nullptr;
    bool hud = true, paused = false;
    int refresh = 0;             // of the chosen display, in Hz
    Hand hand;
    void open(int width, int height, int monitor, bool activate, bool whole);
    bool pump();                 // false once the window closed
    void apply(Moment &moment);  // add the user's orbit and zoom

private:
    float yaw = 0, pitch = 0, zoom = 1;
    int lastX = 0, lastY = 0;
    static LRESULT CALLBACK procedure(HWND, UINT, WPARAM, LPARAM);
};
