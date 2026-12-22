// Camera coordinates are right-handed with +Y up. Geometry stores a
// signed unit normal and positive linear view distance in the same units.
inline float4 activation(float4 x, constant float4 *slopes) {
    return min(x, 0.f)*slopes[0] + max(x, 0.f)*slopes[1];
}

inline float4 layer4(float4 x, constant float4 *m) {
    return float4x4(m[0], m[1], m[2], m[3]) * x;
}

inline float idvOcclusion(texture2d<float, access::read> geometry, constant float4 *w, float2 camera, uint2 p) {
    float4 center = geometry.read(p);
    float focal = camera.x, radius = camera.y;
    float2 size(geometry.get_width(), geometry.get_height());
    float2 uv = float2(p) + .5f;
    float2 screen = float2(1, -1);
    float2 ray = (uv - size*.5f) * screen / focal;
    float projected = radius*focal / max(center.w, .001f);
    if (center.w <= 0 || projected < 1.f) return 0;
    // Ordered phases cover a full turn in each 4x4 tile without per-frame noise.
    constexpr uint order[16] = {0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
    uint phase = order[(p.x & 3u) + 4*(p.y & 3u)];
    constant float4 *taps = w + 81*phase;
    float4 h = taps[80];
    for (int i = 0; i < 16; i++) {
        constant float4 *tap = taps + 5*i;
        float2 offset = tap[0].xy;
        float2 q = uv + offset * projected * screen;
        if (any(q < 0.f) || any(q >= size)) continue;
        float4 n = geometry.read(uint2(q));
        if (n.w <= 0) continue;
        float z = (center.w - n.w) / radius;
        float2 xy = offset*(n.w/center.w) - ray*z;
        float fade = saturate(1.f - length(float3(xy, z)));
        float4 feature = float4(.5f*(n.xyz-center.xyz), z) * fade;
        h += float4(dot(tap[1], feature), dot(tap[2], feature),
                    dot(tap[3], feature), dot(tap[4], feature));
    }
    constant float4 *dense = w + 16*81;
    h = activation(h, dense+11);
    h = activation(layer4(h, dense) + dense[9], dense+13);
    h = activation(layer4(h, dense+4) + dense[10], dense+15);
    float y = dot(h, dense[8]) + dense[17].x;
    float ao = y * (y < 0 ? dense[17].y : dense[17].z) * dense[17].w;
    // Suppress the learned flat-surface floor and subpixel distant noise.
    return clamp(ao-.013f, 0.f, .45f)*smoothstep(1.f, 6.f, projected);
}

inline float idvFilterAO(texture2d<float, access::read> geometry, texture2d<float, access::read> map,
                         float2 camera, uint2 p) {
    float4 center = geometry.read(p);
    int2 end = int2(geometry.get_width(), geometry.get_height())-1;
    float sum = 0, total = 0;
    for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x) {
        uint2 q = uint2(clamp(int2(p)+int2(x,y), int2(0), end));
        float4 n = geometry.read(q);
        float weight = saturate(1.f - abs(center.w-n.w)*5.f/camera.y)
                     * saturate(5.f*dot(center.xyz, n.xyz)-4.f)
                     * float((abs(x)==2 ? 1 : 2)*(abs(y)==2 ? 1 : 2));
        sum += map.read(q).x * weight;
        total += weight;
    }
    return total > 0 && center.w > 0 ? sum/total : 0.f;
}

#ifndef IDV_LIVE
kernel void occlusion(texture2d<float, access::read> geometry [[texture(0)]],
                      texture2d<float, access::write> map [[texture(1)]],
                      constant float4 *w [[buffer(0)]],
                      constant float2 &camera [[buffer(1)]],
                      uint2 p [[thread_position_in_grid]]) {
    map.write(float4(idvOcclusion(geometry, w, camera, p)), p);
}

kernel void shade(texture2d<float, access::read> src [[texture(0)]],
                  texture2d<float, access::read> geometry [[texture(1)]],
                  texture2d<float, access::read> map [[texture(2)]],
                  texture2d<float, access::write> dst [[texture(3)]],
                  constant float2 &camera [[buffer(1)]],
                  uint2 p [[thread_position_in_grid]]) {
    float4 color = src.read(p);
    float ao = idvFilterAO(geometry, map, camera, p);
    dst.write(float4(color.rgb * (1.f-ao), color.a), p);
}
#endif
