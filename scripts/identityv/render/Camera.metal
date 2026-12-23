// Checks a camera on real depth, see CameraCheck.hpp. `idv_camera_keep` keeps the depth of a sparse grid of points,
// `idv_camera_check` moves them to a later frame, and compares their distance with the depth found where they land.
struct IdvCameraFrame {
    float4x4 move[7]; // Clip space of the last frame to that of this one.
    float4 lens[7];   // a and b of depth = a + b/distance, and 1 if this case counts.
    uint2 size, grid;
};

inline uint2 idvCameraPixel(uint2 g, constant IdvCameraFrame &f) {
    return min(uint2((float2(g) + .5f)*float2(f.size)/float2(f.grid)), f.size-1);
}

kernel void idv_camera_keep(depth2d<float, access::read> now [[texture(0)]], constant IdvCameraFrame &f [[buffer(0)]],
                            device float *kept [[buffer(1)]], uint2 g [[thread_position_in_grid]]) {
    kept[g.y*f.grid.x + g.x] = now.read(idvCameraPixel(g, f));
}

kernel void idv_camera_check(depth2d<float, access::read> now [[texture(0)]], constant IdvCameraFrame &f [[buffer(0)]],
                             device const float *kept [[buffer(1)]], device float2 *out [[buffer(2)]], uint3 g [[thread_position_in_grid]]) {
    const uint i = g.y*f.grid.x + g.x;
    device float2 &result = out[g.z*f.grid.x*f.grid.y + i];
    const float before = kept[i];
    const float4 lens = f.lens[g.z];
    result = float2(-1, 0);
    if (lens.z == 0 || before >= 1 || before <= 0) return;
    const float2 size = float2(f.size), from = float2(idvCameraPixel(g.xy, f)) + .5f;
    const float4 clip = f.move[g.z]*float4(from/size*float2(2, -2) + float2(-1, 1), before, 1);
    result.x = -2;
    if (clip.w <= 0) return;
    const float3 place = clip.xyz/clip.w;
    const float2 to = (place.xy*float2(.5f, -.5f) + .5f)*size;
    if (any(to < 1) || any(to > size-1) || place.z <= 0 || place.z >= 1) return;
    result.y = distance(from, to);
    // Depth is linear on a flat surface, distance is not. Across an edge the nearest pixel counts.
    const float2 corner = floor(to-.5f), t = to-.5f-corner;
    const uint2 c = uint2(corner);
    const float4 four(now.read(c), now.read(c+uint2(1, 0)), now.read(c+uint2(0, 1)), now.read(c+uint2(1, 1)));
    const float4 far = lens.y/(four-lens.x);
    const float most = max(max(far.x, far.y), max(far.z, far.w)), least = min(min(far.x, far.y), min(far.z, far.w));
    float there = most-least < .05f*least && all(four < 1) ? mix(mix(four.x, four.y, t.x), mix(four.z, four.w, t.x), t.y)
                                                         : now.read(uint2(to));
    if (there >= 1 || there <= 0) { // Sky where a surface should be.
        result.x = 1;
        return;
    }
    const float expected = lens.y/(place.z-lens.x), found = lens.y/(there-lens.x);
    result.x = found < .9f*expected ? -3 : abs(expected-found)/found; // Something nearer hides the point.
}
