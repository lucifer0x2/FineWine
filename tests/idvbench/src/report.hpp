#pragma once
#include "timer.hpp"
#include <vector>

struct FrameSample {
    int run, frame;
    double interval, cpu, gpu; // ms, gpu < 0 when no valid timestamp exists
    unsigned draws;
    uint64_t triangles;
};

double percentile(std::vector<double> values, double p);
void writeReport(const Gpu &gpu, UINT sceneWidth, UINT sceneHeight, const char *pace, int refresh, const char *lod,
                 const std::vector<FrameSample> &samples, GpuTimer &timer);
void saveBitmap(Gpu &gpu, const Image &image, const char *path);
void saveFloats(Gpu &gpu, const Image &image, const char *path);
