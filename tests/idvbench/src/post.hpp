#pragma once
#include "gpu.hpp"

class Post {
public:
    Post(Gpu &gpu, UINT w, UINT h);
    void occlusion(const Image &scene, const Image &depth);
    void finish(const Image &scene, const Image &depth);
    void linearDepth(const Image &depth); // capture only
    Image depthCopy;

private:
    static constexpr int levels = 5;
    Gpu &gpu;
    UINT w, h;
    Image ao, aoSoft, bloom[levels], blur, edges, weights;
    Program ssao, ssaoBlur, ssaoApply, bright, down, up, bokeh, edge, weight, composite, depthView;
};
