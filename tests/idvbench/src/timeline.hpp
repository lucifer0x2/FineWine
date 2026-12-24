#pragma once
#include "math.hpp"

struct Pose {
    V3 position;
    float yaw = 0, gait = 0, stride = 0, work = 0; // gait phase, swing amount, typing amount
};

// Complete scene state for one instant. It depends on the frame number alone,
// so any frame, including N.5 for interpolation truth, can be rendered directly.
struct Moment {
    float time = 0;
    V3 eye, target;
    float focus = 5;
    Pose dolls[5]; // four survivors, then the hunter
    float decode = 0;
    bool cut = false;
};

struct Timeline {
    static constexpr int count = 600, rate = 60;
    static constexpr int run = 120, closeUp = 360, spin = 480;
    static const char *shot(int frame);
    static Moment at(double frame, V3 decoder, float decoderYaw);
};
