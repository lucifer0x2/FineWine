#pragma once
#include "gpu.hpp"
#include <map>
#include <string>
#include <vector>

// Timestamp queries read a few frames late, so timing never stalls the queue.
// Pass marks split Metal encoders and disturb the total. Keep them opt-in.
class GpuTimer {
public:
    GpuTimer(Gpu &gpu, bool passes);
    void begin(int tag);              // tag -1 discards the sample
    void mark(const char *name);
    void end();
    void drain();                     // wait for the remaining samples
    std::map<int, double> frames;     // tag to ms
    std::map<std::string, std::vector<double>> passes;

private:
    static constexpr int ring = 6, slots = 9;
    struct Sample {
        ID3D11Query *clock, *stamp[slots];
        const char *names[slots];
        int used, tag;
        bool pending;
    } samples[ring]{};
    Gpu &gpu;
    bool detailed;
    int current = 0;
    bool collect(Sample &sample, bool wait);
    void stamp(const char *name);
};
