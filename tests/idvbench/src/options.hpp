#pragma once

struct Options {
    enum Mode { View, Bench, Capture } mode = View;
    int width = 1512, height = 949, runs = 3, monitor = 0;
    double frame = 0;
    bool full = false, free = false, hud = true, passes = false;
    const char *trace = nullptr;
};
Options parseOptions(int argc, char **argv);
