// Triangles of static scenery out of what the game's own vertex shaders have computed, whether the picture shows them, and
// the test whether the kept ones still fit it. scenery.c and scenery_store.c explain what is kept.
struct SceneryFrame { packed_float3 eye; float unit; packed_float3 forward; float a; packed_float3 right; float b; packed_float3 up; float pad; }; // Eye: metres from the anchor.
struct SceneryBox { atomic_int low[3], high[3]; atomic_uint bad, pixels; };

// One corner of a triangle, and the box around all of them in millimetres. A corner that traceTriangle does not take spoils
// the whole draw.
[[kernel]] void scenery_place(uint i [[thread_position_in_grid]], constant SceneryFrame &f [[buffer(0)]], constant TraceCaster &d [[buffer(1)]],
                              device packed_float3 *out [[buffer(2)]], device SceneryBox &box [[buffer(3)]]) {
  float4 clip[3];
  const bool there = traceTriangle(d, i/3, clip);
  const float4 c = there ? clip[i%3] : float4(0);
  const float3 p = float3(f.eye) + f.unit*(c.w*float3(f.forward) + c.x*float3(f.right) + c.y*float3(f.up));
  const bool good = there && all(abs(p) < 2e6f);
  out[d.first+i] = good ? p : float3(0);
  const int3 m = int3((good ? p : float3(0))*1000), a = simd_min(m), b = simd_max(m);
  if (!simd_all(good)) atomic_store_explicit(&box.bad, 1, memory_order_relaxed);
  if (simd_is_first()) for (int j = 0; j < 3; ++j) {
    atomic_fetch_min_explicit(&box.low[j], a[j], memory_order_relaxed);
    atomic_fetch_max_explicit(&box.high[j], b[j], memory_order_relaxed);
  }
}

// How many pixels of the picture show the draw, by the same test as for characters: trace_mark draws it with the game's own
// positions, so where it is seen its depth is there again. What lies behind another surface by a tenth of a millimetre has none.
[[fragment]] void scenery_seen(TraceMark in [[stage_in]], device SceneryBox &box [[buffer(0)]], depth2d<float, access::read> depth [[texture(0)]]) {
  if (traceShown(in.clip.z, depth.read(uint2(in.clip.xy)))) atomic_fetch_add_explicit(&box.pixels, 1, memory_order_relaxed);
}

struct SceneryRay { uint chunk, triangle; float hit, there; }; // fw_scenery_ray
[[kernel]] void scenery_check(uint2 at [[thread_position_in_grid]], uint2 grid [[threads_per_grid]], constant TraceFrame &f [[buffer(0)]], constant uint &turn [[buffer(1)]],
                              raytracing::instance_acceleration_structure scene [[buffer(2)]], device SceneryRay *out [[buffer(3)]], depth2d<float, access::read> depth [[texture(0)]],
                              texture2d<uint, access::read> who [[texture(1)]]) {
  const float2 size(depth.get_width(), depth.get_height()), shift = fract(float2(turn*.7548777f, turn*.5698403f));
  const uint2 p = min(uint2((float2(at) + shift)/float2(grid)*size), uint2(size) - 1);
  const float z = depth.read(p);
  const bool body = who.read(p).x != 0; // Behind its skin only scenery is looked for.
  const float3 along = tracePlace(f, (float2(p) + .5f)/size*float2(2, -2) + float2(-1, 1), 1);
  raytracing::intersector<raytracing::triangle_data, raytracing::instancing> cast;
  cast.assume_geometry_type(raytracing::geometry_type::triangle);
  cast.force_opacity(raytracing::forced_opacity::opaque);
  const auto hit = cast.intersect(raytracing::ray(float3(0), along, .05f, 200), scene, body ? 2 : 3); // The length counts along the view.
  SceneryRay r{~0u, 0, 0, traceSeen(f, z) ? traceDistance(f, z)*(body ? -1 : 1) : 0};
  if (hit.type != raytracing::intersection_type::none) {
    r.chunk = hit.instance_id == 0 && f.triangles ? ~1u : hit.user_instance_id;
    r.triangle = hit.primitive_id;
    r.hit = hit.distance;
  }
  out[at.y*grid.x+at.x] = r;
}
