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

inline float2 idvCamera(uint height) { return float2(.96f*height, .08f); }

// NNAO in four passes: the network and samples of idvOcclusion (Occlusion.metal) with fewer and
// cheaper reads. Each pass draws vs_present_quad and reads fragment textures only, since DXMT's Metal
// wrapper cannot give a texture to the vertex stage. Weights are the half4 idv_ao_half.

// 1. The foreground reference is one number per frame. Drawn once into a 1x1 R32F target.
[[fragment]] float4 idv_fast_reference(present_data input [[stage_in]], depth2d<float, access::read> depth [[texture(0)]]) {
    return float4(idvForeground(depth, int2(depth.get_width(), depth.get_height())));
}

// Unit normal and distance at uv, or zero at the border, far away or across an edge.
inline float4 fastSurface(depth2d<float, access::read> depth, float2 uv, float ref) {
    int2 size(depth.get_width(), depth.get_height()), p = clamp(int2(uv*float2(size)), int2(0), size-1);
    if (any(p < 1) || any(p >= size-1) || ref < 1e-5f) return float4(0);
    float3 center = idvPosition(depth, p, size, ref);
    if (center.z >= -.01f || center.z < -7.f) return float4(0);
    float3 dx = idvDerivative(idvPosition(depth,p-int2(1,0),size,ref), center, idvPosition(depth,p+int2(1,0),size,ref));
    float3 dy = idvDerivative(idvPosition(depth,p-int2(0,1),size,ref), center, idvPosition(depth,p+int2(0,1),size,ref));
    if (max(abs(dx.z),abs(dy.z)) > -.10f*center.z) return float4(0);
    float3 n = cross(dy, dx);
    float norm = length(n);
    return norm > 1e-12f ? float4(n/norm, -center.z) : float4(0);
}

// 2. Geometry for the sixteen neighbours, drawn at half the back buffer size (rounded up), RGBA16F.
[[fragment]] float4 idv_fast_geometry(present_data input [[stage_in]], depth2d<float, access::read> depth [[texture(0)]],
                                      texture2d<float, access::read> reference [[texture(1)]]) {
    return fastSurface(depth, input.uv, reference.read(uint2(0)).x);
}

inline half4 fastActivation(half4 x, constant half4 *s) { return min(x, 0.h)*s[0] + max(x, 0.h)*s[1]; }
inline half4 fastLayer(half4 x, constant half4 *m) { return half4x4(m[0],m[1],m[2],m[3])*x; }

inline half fastOcclusion(texture2d<float, access::read> geometry, float4 center, float2 size, uint2 p) {
    float2 camera = idvCamera(uint(size.y)), small(geometry.get_width(), geometry.get_height());
    float focal = camera.x, radius = camera.y;
    float2 uv = float2(p) + .5f, screen(1,-1), to = small/size;
    float2 ray = (uv - size*.5f)*screen/focal;
    float projected = radius*focal/max(center.w, .001f);
    if (projected < 1.f) return 0;
    constexpr uint order[16] = {0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
    constant half4 *taps = idv_ao_half + 81*order[(p.x & 3u) + 4*(p.y & 3u)];
    half4 h = taps[80];
    float near = 1.f/center.w, reach = 1.f/radius;
    half3 normal = half3(center.xyz);
    for (int i = 0; i < 16; i++) {
        constant half4 *tap = taps + 5*i;
        float2 q = (uv + float2(tap[0].xy)*projected*screen)*to;
        if (any(q < 0.f) || any(q >= small)) continue;
        uint2 t = uint2(q);
        float4 n = geometry.read(t);
        if (n.w <= 0) continue;
        // The texel's own position, not the requested one, so that snapping adds no false slope.
        float2 offset = ((float2(t) + .5f)/to - uv)*screen/projected;
        float z = (center.w - n.w)*reach;
        float2 xy = offset*(n.w*near) - ray*z;
        half fade = half(saturate(1.f - length(float3(xy, z))));
        half4 f = half4(.5h*(half3(n.xyz) - normal), half(z))*fade;
        h += half4(dot(tap[1],f), dot(tap[2],f), dot(tap[3],f), dot(tap[4],f));
    }
    constant half4 *dense = idv_ao_half + 16*81;
    h = fastActivation(h, dense+11);
    h = fastActivation(fastLayer(h, dense) + dense[9], dense+13);
    h = fastActivation(fastLayer(h, dense+4) + dense[10], dense+15);
    half y = dot(h, dense[8]) + dense[17].x;
    half ao = y*(y < 0 ? dense[17].y : dense[17].z)*dense[17].w;
    return clamp(ao - .013h, 0.h, .45h)*half(smoothstep(1.f, 6.f, projected));
}

// 3. The network at full size, RGBA16F. The surface comes from depth again, so there is no geometry
// pass at full size. Packs normal xy, distance and occlusion, so the filter reads one texture.
[[fragment]] float4 idv_fast_occlusion(present_data input [[stage_in]], depth2d<float, access::read> depth [[texture(0)]],
                                       texture2d<float, access::read> reference [[texture(1)]],
                                       texture2d<float, access::read> geometry [[texture(2)]],
                                       constant uint4 &settings [[buffer(0)]]) {
    float4 c = fastSurface(depth, input.uv, reference.read(uint2(0)).x);
    if (c.w <= 0 || c.w >= 5.f) return float4(0);
    return float4(c.xy, c.w, fastOcclusion(geometry, c, float2(settings.zw), uint2(input.position.xy)));
}

// 4. A 5x5 filter that follows the surface: the plane through this pixel predicts the distance at every
// neighbour. Settings are strength in percent, split, width and height, as for idv_nnao.
[[fragment]] float4 idv_nnao(present_data input [[stage_in]], texture2d<float, access::read> packed [[texture(0)]],
                             constant uint4 &settings [[buffer(0)]]) {
    uint2 p = uint2(input.position.xy);
    if (settings.y && p.x < settings.z/2) return float4(1);
    float4 c = packed.read(p);
    if (c.z <= 0) return float4(1);
    float2 size = float2(settings.zw), screen(1,-1);
    float k = 1.f/idvCamera(settings.w).x;
    float3 n(c.xy, sqrt(saturate(1.f - dot(c.xy, c.xy))));
    half3 normal = half3(n);
    float2 ray = (float2(p) + .5f - size*.5f)*screen*k;
    float plane = c.z*dot(n, float3(ray, -1.f));
    int2 end = int2(size) - 1;
    half sum = 0, total = 0;
    for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x) {
        int2 o(x, y);
        float4 m = packed.read(uint2(clamp(int2(p) + o, int2(0), end)));
        float gap = abs(m.z*dot(n, float3(ray + float2(o)*screen*k, -1.f)) - plane);
        half2 other = half2(m.xy);
        half facing = dot(normal.xy, other) + normal.z*sqrt(saturate(1.h - dot(other, other)));
        half w = half(saturate(1.f - gap*83.f))*saturate(5.h*facing - 4.h)*half((abs(x) == 2 ? 1 : 2)*(abs(y) == 2 ? 1 : 2));
        if (m.z <= 0) w = 0; // faster than skipping the texel
        sum += half(m.w)*w;
        total += w;
    }
    float ao = total > 0 ? sum/total : 0;
    return float4(1.f - min(.22f, ao)*smoothstep(.2f, .85f, 1.f/c.z)*(float(settings.x)*.01f));
}
