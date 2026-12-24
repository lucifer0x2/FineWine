#pragma once

struct Options {
    enum Mode { View, Bench, Capture, Hold, HandProcess } mode = View;
    int width = 1512, height = 949, runs = 3, monitor = 0;
    double frame = 0;
    int pace = 0; // Pace
    bool full = false, hud = true, passes = false;
    const char *trace = nullptr;
    // For the late camera of the renderer: play up to a frame and rest on it, with a last frame of its own.
    double last = -1, hudAt = -1;
    int from = 120;
    bool figures = true, trouble = false, whole = false;
    int mouse = 0; // Hand::Way
    int extra = 0; // Hud::Extra
    int extraFrom = 0;
    double start = 0, seconds = 0;
    int lead = 0;
    // For the character shadows of the renderer: figures without a shadow of their own, one left out, one moved.
    bool figureShadows = true;
    bool plain = false; // Things that stand still have a vertex shader without bones, as in most games.
    int without = -1;
    struct { bool moved = false; float x = 0, z = 0; } place[5];
};
Options parseOptions(int argc, char **argv);
