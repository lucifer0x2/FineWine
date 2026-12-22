#define IDV_LIVE
#include "LiveWeights.metal"
#include "Anime.metal"
#include "Occlusion.metal"

[[fragment]] float4 idv_anime(present_data input [[stage_in]],
                              texture2d<float, access::read> src [[texture(0)]],
                              constant uint4 &params [[buffer(0)]]) {
    constant float4 *w = params.y ? idv_aa_params : idv_standard_params;
    return idvConvolution(src, w, params.x, uint2(input.position.xy));
}

[[fragment]] float4 idv_resolve(present_data input [[stage_in]],
                                texture2d<float> src [[texture(0)]],
                                texture2d<float, access::read> features [[texture(1)]],
                                constant uint4 &params [[buffer(0)]]) {
    uint2 p = uint2(input.position.xy);
    if (params.z && p.x < src.get_width()) discard_fragment();
    return idvUpscale(src, features, 1, p);
}

// Reconstruct relative distances for a forward perspective depth surface.
// One unit is the robust foreground reference. Assume a centered pinhole
// camera with square pixels. This is an estimate, not engine calibration.
inline float3 idvPosition(depth2d<float, access::read> depth, int2 p, int2 size, float ref) {
    float d = depth.read(uint2(p));
    if (!(d > 0 && d < 1)) return float3(0);
    float z = ref / max(1.f-d, 1e-6f);
    float2 xy = (float2(p)+.5f-float2(size)*.5f) * float2(1,-1) / (.96f*size.y);
    return float3(xy, -1.f) * min(z, 100.f);
}

inline float3 idvDerivative(float3 a, float3 b, float3 c) {
    float3 u = b-a, v = c-b;
    return a.z != 0 && (c.z == 0 || abs(u.z) < abs(v.z)) ? u : v;
}

[[fragment]] float4 idv_geometry(present_data input [[stage_in]],
                                 depth2d<float, access::read> depth [[texture(0)]]) {
    int2 size(depth.get_width(), depth.get_height());
    int2 p = clamp(int2(input.uv * float2(size)), int2(0), size-1);
    if (any(p < 1) || any(p >= size-1)) return float4(0);
    float ref = idvForeground(depth, size);
    if (ref < 1e-5f) return float4(0);
    float3 center = idvPosition(depth, p, size, ref);
    if (center.z >= -.01f || center.z < -7.f) return float4(0);
    float3 dx = idvDerivative(idvPosition(depth,p-int2(1,0),size,ref), center,
                              idvPosition(depth,p+int2(1,0),size,ref));
    float3 dy = idvDerivative(idvPosition(depth,p-int2(0,1),size,ref), center,
                              idvPosition(depth,p+int2(0,1),size,ref));
    if (max(abs(dx.z),abs(dy.z)) > -.10f*center.z) return float4(0);
    float3 n = cross(dy, dx);
    float norm = length(n);
    return norm > 1e-12f ? float4(n/norm, -center.z) : float4(0);
}

inline float2 idvCamera(uint height) { return float2(.96f*height, .08f); }

[[fragment]] float4 idv_occlusion(present_data input [[stage_in]],
                                  texture2d<float, access::read> geometry [[texture(0)]]) {
    uint2 p = uint2(input.position.xy);
    float z = geometry.read(p).w;
    if (z <= 0 || z >= 5.f) return float4(0);
    return float4(idvOcclusion(geometry, idv_ao_params, idvCamera(geometry.get_height()), p));
}

[[fragment]] float4 idv_nnao(present_data input [[stage_in]],
                             texture2d<float, access::read> geometry [[texture(0)]],
                             texture2d<float, access::read> map [[texture(1)]],
                             constant uint4 &settings [[buffer(0)]]) {
    uint2 p = uint2(input.position.xy);
    if (settings.y && p.x < settings.z/2) return float4(1);
    float z = geometry.read(p).w;
    if (z <= 0 || z >= 5.f) return float4(1);
    float ao = idvFilterAO(geometry, map, idvCamera(settings.w), p);
    float fade = smoothstep(.2f, .85f, 1.f/z);
    return float4(1.f - min(.22f, ao)*fade*(float(settings.x)*.01f));
}
