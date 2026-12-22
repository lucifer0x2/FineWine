// What the accuracy is measured against: the average of all sixteen sampling phases, unfiltered.
// The shipped shader takes one phase per pixel and filters over a 4x4 tile. Slow, for tests only.
inline float referenceOcclusion(texture2d<float, access::read> geometry, constant float4 *w, float2 camera, uint2 p, uint phase) {
    float4 center = geometry.read(p);
    float focal = camera.x, radius = camera.y;
    float2 size(geometry.get_width(), geometry.get_height()), uv = float2(p) + .5f, screen(1,-1);
    float2 ray = (uv - size*.5f)*screen/focal;
    float projected = radius*focal/max(center.w, .001f);
    if (center.w <= 0 || projected < 1.f) return 0;
    constant float4 *taps = w + 81*phase;
    float4 h = taps[80];
    for (int i = 0; i < 16; i++) {
        constant float4 *tap = taps + 5*i;
        float2 offset = tap[0].xy, q = uv + offset*projected*screen;
        if (any(q < 0.f) || any(q >= size)) continue;
        float4 n = geometry.read(uint2(q));
        if (n.w <= 0) continue;
        float z = (center.w - n.w)/radius;
        float2 xy = offset*(n.w/center.w) - ray*z;
        float4 f = float4(.5f*(n.xyz - center.xyz), z)*saturate(1.f - length(float3(xy, z)));
        h += float4(dot(tap[1],f), dot(tap[2],f), dot(tap[3],f), dot(tap[4],f));
    }
    constant float4 *dense = w + 16*81;
    h = activation(h, dense+11);
    h = activation(layer4(h, dense) + dense[9], dense+13);
    h = activation(layer4(h, dense+4) + dense[10], dense+15);
    float y = dot(h, dense[8]) + dense[17].x;
    float ao = y*(y < 0 ? dense[17].y : dense[17].z)*dense[17].w;
    return clamp(ao - .013f, 0.f, .45f)*smoothstep(1.f, 6.f, projected);
}

[[fragment]] float4 reference_nnao(present_data in [[stage_in]], texture2d<float, access::read> geometry [[texture(0)]],
                                   constant uint4 &settings [[buffer(0)]]) {
    uint2 p = uint2(in.position.xy);
    float z = geometry.read(p).w;
    if (z <= 0 || z >= 5.f) return float4(1);
    float ao = 0;
    for (uint k = 0; k < 16; k++) ao += referenceOcclusion(geometry, idv_ao_params, idvCamera(geometry.get_height()), p, k);
    return float4(1.f - min(.22f, ao/16)*smoothstep(.2f, .85f, 1.f/z)*(float(settings.x)*.01f));
}
