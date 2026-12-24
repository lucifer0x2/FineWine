// Metal evaluation of bloc97's MIT Anime4K 3D US models.
// Column-major 3x3 offsets and matrix columns match the original GLSL.
inline float4 idvConvolution(texture2d<float, access::read> src, constant float4 *weights, uint layer, uint2 p) {
    int2 end = int2(src.get_width(), src.get_height()) - 1;
    uint start = layer == 0 ? 0 : layer == 1 ? 36 : 108;
    float4 sum = weights[144 + layer];
    for (int k = 0; k < 9; ++k) {
        int2 q = clamp(int2(p) + int2(k / 3 - 1, k % 3 - 1), int2(0), end);
        float4 x = src.read(uint2(q));
        constant float4 *m = weights + start + 4*k;
        sum += float4x4(m[0], m[1], m[2], m[3]) * (layer == 0 ? x : max(x, 0.f));
        if (layer == 1)
            sum += float4x4(m[36], m[37], m[38], m[39]) * max(-x, 0.f);
    }
    return sum;
}

inline float4 idvUpscale(texture2d<float> src, texture2d<float, access::read> features, uint apply, uint2 p) {
    constexpr sampler linear(coord::pixel, address::clamp_to_edge, filter::linear);
    float4 base = src.sample(linear, (float2(p) + .5f)*.5f);
    if (apply) {
        uint index = (p.y & 1u)*2 + (p.x & 1u);
        float residual = features.read(p / 2)[index];
        base.rgb = clamp(base.rgb + residual * base.a, 0.f, base.a);
    }
    return base;
}

#ifndef IDV_LIVE
kernel void convolution(texture2d<float, access::read> src [[texture(0)]],
                        texture2d<float, access::write> dst [[texture(1)]],
                        constant float4 *weights [[buffer(0)]],
                        constant uint &layer [[buffer(1)]],
                        uint2 p [[thread_position_in_grid]]) {
    dst.write(idvConvolution(src, weights, layer, p), p);
}

kernel void upscale(texture2d<float> src [[texture(0)]],
                    texture2d<float, access::read> features [[texture(1)]],
                    texture2d<float, access::write> dst [[texture(2)]],
                    constant uint &apply [[buffer(1)]],
                    uint2 p [[thread_position_in_grid]]) {
    dst.write(idvUpscale(src, features, apply, p), p);
}
#endif
