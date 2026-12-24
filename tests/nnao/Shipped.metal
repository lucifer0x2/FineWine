// The NNAO that shipped before task 002, the baseline of the comparison. These were idv_geometry,
// idv_occlusion and idv_nnao in scripts/identityv/render/Live.metal. They need idvOcclusion and
// idvFilterAO (Occlusion.metal) and the float4 weights idv_ao_params.

[[fragment]] float4 shipped_geometry(present_data input [[stage_in]],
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

[[fragment]] float4 shipped_occlusion(present_data input [[stage_in]],
                                      texture2d<float, access::read> geometry [[texture(0)]]) {
    uint2 p = uint2(input.position.xy);
    float z = geometry.read(p).w;
    if (z <= 0 || z >= 5.f) return float4(0);
    return float4(idvOcclusion(geometry, idv_ao_params, idvCamera(geometry.get_height()), p));
}

[[fragment]] float4 shipped_nnao(present_data input [[stage_in]],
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
