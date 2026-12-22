#include "post.hpp"

Post::Post(Gpu &g, UINT width, UINT height) : gpu(g), w(width), h(height) {
    ao = gpu.color(w/2, h/2, DXGI_FORMAT_R8_UNORM);
    aoSoft = gpu.color(w/2, h/2, DXGI_FORMAT_R8_UNORM);
    for (int i = 0; i < levels; ++i) bloom[i] = gpu.color(w >> (i+1), h >> (i+1), DXGI_FORMAT_R11G11B10_FLOAT);
    blur = gpu.color(w/2, h/2, DXGI_FORMAT_R16G16B16A16_FLOAT);
    edges = gpu.color(w, h, DXGI_FORMAT_R8G8_UNORM);
    weights = gpu.color(w, h, DXGI_FORMAT_R8G8B8A8_UNORM);
    auto make = [&](const char *ps) { return gpu.program("post.hlsl", "screenVS", ps, Layout::None); };
    ssao = make("ssaoPS");
    ssaoBlur = make("ssaoBlurPS");
    ssaoApply = make("ssaoApplyPS");
    bright = make("brightPS");
    down = make("downPS");
    up = make("upPS");
    bokeh = make("bokehPS");
    edge = make("edgePS");
    weight = make("weightPS");
    composite = make("compositePS");
    depthView = make("depthPS");
}

void Post::occlusion(const Image &scene, const Image &depth) {
    gpu.fullscreen(ssao, ao, {&depth});
    gpu.fullscreen(ssaoBlur, aoSoft, {&ao, &depth});
    gpu.fullscreen(ssaoApply, scene, {&aoSoft}, Blend::Multiply);
}

void Post::finish(const Image &scene, const Image &depth) {
    gpu.fullscreen(bright, bloom[0], {&scene});
    for (int i = 1; i < levels; ++i) gpu.fullscreen(down, bloom[i], {&bloom[i-1]});
    for (int i = levels-1; i > 0; --i) gpu.fullscreen(up, bloom[i-1], {&bloom[i]}, Blend::Add);
    gpu.fullscreen(bokeh, blur, {&scene, &depth});
    gpu.fullscreen(edge, edges, {&scene});
    gpu.fullscreen(weight, weights, {&edges});
    // First draw to the back buffer. The HUD follows, so injected effects stay below it.
    gpu.fullscreen(composite, gpu.back, {&scene, &depth, &bloom[0], &weights, &blur});
}

void Post::linearDepth(const Image &depth) {
    if (!depthCopy.tex) depthCopy = gpu.color(w, h, DXGI_FORMAT_R32_FLOAT);
    gpu.fullscreen(depthView, depthCopy, {&depth});
}
