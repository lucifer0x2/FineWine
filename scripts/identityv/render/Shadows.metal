// Shadows of characters on the finished picture, by rays against the structure of their triangles (Tracer.metal).
//   shadow_trace    rays to the sun and into the near surroundings
//   shadow_filter   smooths over 4x4 pixels, along the surface
//   shadow_apply    darkens the picture
struct ShadowFrame { float strength, contact, self; uint rays, split; };

inline uint shadowTiles(float2 size) { return (uint(size.x) + 7)/8; } // Of 8x8 pixels, in a row.

[[kernel]] void shadow_trace(uint2 at [[thread_position_in_grid]], constant TraceFrame &f [[buffer(0)]], constant ShadowFrame &s [[buffer(1)]],
                             const device float *share [[buffer(2)]], device atomic_uint *tiles [[buffer(3)]],
                             raytracing::primitive_acceleration_structure bodies [[buffer(4)]],
                             raytracing::instance_acceleration_structure top [[buffer(5)]],
                             const device float *ours [[buffer(6)]],
                             depth2d<float, access::read> depth [[texture(0)]], texture2d<uint, access::read> who [[texture(1)]],
                             texture2d<float, access::write> out [[texture(2)]]) {
  constexpr uint order[16] = {0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
  constexpr float reach = .45f, tall = 7.f, end = 24.f;
  const float2 size(depth.get_width(), depth.get_height());
  const float z = depth.read(at), distance = traceSeen(f, z) ? traceDistance(f, z) : 1e6f;
  if (!(distance < end)) return out.write(float4(0), at);
  const float3 p = traceRead(depth, f, int2(at), size), n = traceNormal(depth, f, int2(at), size, p), l(f.sun);
  if (all(n == 0)) return out.write(float4(0), at); // Without a surface there is no light on it.
  const uint shown = who.read(at).x;
  const bool body = shown != 0;
  const uint phase = order[(at.x & 3u) + 4*(at.y & 3u)];
  // A body is meant to be round, so its flat triangles must not show: how much sun a spot gets comes from four centimetres around.
  float lit = dot(n, l);
  if (body) {
    const float3 around = traceNormal(depth, f, int2(at), size, p, clamp(int(.02f*size.y/(length(float3(f.up))*distance)), 1, 16));
    // Not across a fold, where the surroundings are another surface: a brim keeps its shadow up to the crown of the hat.
    if (any(around != 0)) lit = mix(lit, min(lit + .3f, dot(around, l)), smoothstep(.7f, .9f, dot(n, around)));
  }
  const float fade = min(1.f, 1.5f*exp(-.1f*distance))*(1 - smoothstep(.5f*end, end, distance));
  raytracing::ray ray;
  ray.origin = p + n*(.002f + .0006f*distance);
  raytracing::intersector<raytracing::triangle_data> cast;
  cast.assume_geometry_type(raytracing::geometry_type::triangle);
  cast.force_opacity(raytracing::forced_opacity::opaque);
  // A surface that sees little of the sun has little to lose. On a body the flat triangles show at the edge between light
  // and shade, where the game's own shading is dark anyway. An outline is dark already.
  const float open = shown > 128 ? 0.f : body ? s.self*smoothstep(.1f, .5f, lit) : s.strength*min(1.f, 1.7f*saturate(lit)/(saturate(lit) + .5f));
  float sun = 0, near = 0;
  if (open > 0) {
    const float3 t = normalize(cross(l, abs(l.y) < .9f ? float3(0, 1, 0) : float3(1, 0, 0))), b = cross(l, t);
    cast.accept_any_intersection(true);
    for (uint i = 0; i < s.rays; ++i) {
      const uint k = phase*s.rays + i;
      const float2 d = traceDisk(k, 16*s.rays)*f.softness;
      ray.direction = normalize(l + d.x*t + d.y*b);
      // What lies on a body within three centimetres is a part of its own surface, from ten on it is another: an arm, a hat.
      ray.min_distance = body ? .03f + .07f*fract(k*.618034f) : 0;
      ray.max_distance = tall;
      auto hit = cast.intersect(ray, bodies);
      // Of somebody whose shadow the game draws itself there is none, but perhaps of somebody behind.
      cast.accept_any_intersection(false);
      for (uint k = 0; k < 4 && hit.type != raytracing::intersection_type::none && ours[hit.primitive_id] <= 0; ++k) {
        if (k) ray.min_distance = hit.distance + .001f;
        hit = cast.intersect(ray, bodies);
      }
      cast.accept_any_intersection(true);
      if (hit.type == raytracing::intersection_type::none || ours[hit.primitive_id] <= 0) continue;
      if (f.scenery) { // Where a wall keeps the sun away already, the picture is dark without us.
        raytracing::intersector<raytracing::instancing> wall;
        wall.assume_geometry_type(raytracing::geometry_type::triangle);
        wall.accept_any_intersection(true);
        ray.min_distance = .05f;
        ray.max_distance = 100;
        if (wall.intersect(ray, top, 2).type != raytracing::intersection_type::none) continue;
      }
      sun += ours[hit.primitive_id];
    }
    sun *= open/s.rays;
  }
  if (!body && s.contact > 0) {
    const uint nears = max(1u, s.rays/2);
    const float3 t = normalize(cross(n, abs(n.y) < .9f ? float3(0, 1, 0) : float3(1, 0, 0))), b = cross(n, t);
    cast.accept_any_intersection(false);
    ray.min_distance = 0;
    ray.max_distance = reach;
    for (uint i = 0; i < nears; ++i) {
      const float2 d = traceDisk(phase*nears + i, 16*nears);
      ray.direction = d.x*t + d.y*b + sqrt(max(0.f, 1 - dot(d, d)))*n;
      const auto hit = cast.intersect(ray, bodies);
      if (hit.type != raytracing::intersection_type::none) near += share[hit.primitive_id]*(1 - hit.distance/reach);
    }
    near *= s.contact/nears;
  }
  // The picture already has its fog, which no shadow darkens, so a far one is fainter.
  const float dark = (1 - (1 - sun)*(1 - near))*fade;
  if (dark > 0) atomic_store_explicit(tiles + at.y/8*shadowTiles(size) + at.x/8, 1, memory_order_relaxed);
  out.write(float4(n.xy, copysign(distance, n.z), body ? -dark : dark), at); // The sign, also of 0, says what it lies on.
}

// Every 4x4 pixels hold all directions once, and the weights 1 2 2 2 1 count each of them equally.
[[kernel]] void shadow_filter(uint2 at [[thread_position_in_grid]], constant TraceFrame &f [[buffer(0)]],
                              const device uint *tiles [[buffer(3)]],
                              texture2d<float, access::read> in [[texture(0)]], texture2d<float, access::write> out [[texture(1)]]) {
  const float2 size(in.get_width(), in.get_height());
  const int2 last = int2(size) - 1;
  const uint2 a = uint2(max(int2(at) - 2, 0))/8, b = uint2(min(int2(at) + 2, last))/8;
  const uint row = shadowTiles(size);
  if (!(tiles[a.y*row+a.x] | tiles[a.y*row+b.x] | tiles[b.y*row+a.x] | tiles[b.y*row+b.x])) return out.write(float4(0), at);
  const float4 c = in.read(at);
  if (c.z == 0) return out.write(float4(0), at);
  const float3 n(c.xy, copysign(sqrt(saturate(1 - dot(c.xy, c.xy))), c.z));
  const float2 step = float2(2, -2)/size, ndc = (float2(at) + .5f)*step + float2(-1, 1);
  const float plane = dot(n, tracePlace(f, ndc, abs(c.z))), tolerance = 1/(.01f + .004f*abs(c.z));
  float sum = 0, total = 0;
  for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x) {
    const int2 o(x, y);
    const float4 m = in.read(uint2(clamp(int2(at) + o, int2(0), last)));
    const float gap = abs(dot(n, tracePlace(f, ndc + float2(o)*step, abs(m.z))) - plane);
    const float3 k(m.xy, copysign(sqrt(saturate(1 - dot(m.xy, m.xy))), m.z));
    const float w = m.z == 0 ? 0.f : saturate(1 - gap*tolerance)*saturate(3*dot(n, k) - 1.5f)*(abs(x) == 2 ? 1 : 2)*(abs(y) == 2 ? 1 : 2);
    sum += abs(m.w)*w;
    total += w;
  }
  const float dark = total > 0 ? sum/total : abs(c.w);
  out.write(signbit(c.w) ? float4(0, dark, 0, 0) : float4(dark, 0, 0, 0), at); // On the scenery, on characters.
}

struct ShadowQuad { float4 clip [[position]]; float2 uv; };
[[vertex]] ShadowQuad shadow_quad(uint id [[vertex_id]]) {
  const float2 uv(id << 1 & 2, id & 2);
  return {float4(uv*float2(2, -2) + float2(-1, 1), 0, 1), uv};
}
[[fragment]] float4 shadow_apply(ShadowQuad in [[stage_in]], float4 color [[color(0)]],
                                 constant TraceFrame &f [[buffer(0)]], constant ShadowFrame &s [[buffer(1)]],
                                 texture2d<float> dark [[texture(0)]]) {
  constexpr sampler smooth(filter::linear, address::clamp_to_edge);
  // The picture was scaled down from the scene. A pixel on the outline of a character that is partly dark ground takes
  // most of its shade, or a light seam would stay between a shoe and its shadow.
  const float4 four = dark.gather(smooth, in.uv);
  const float2 both = dark.sample(smooth, in.uv).xy;
  const float d = min(1.f, mix(both.x, max(max(four.x, four.y), max(four.z, four.w)), .7f) + both.y);
  if (d <= 0 || (s.split && in.uv.x < .5f)) discard_fragment();
  // The red light in front of a hunter tells the player something, so it keeps most of its brightness.
  const float red = smoothstep(.45f, .8f, (color.r - max(color.g, color.b))/max(color.r, .15f));
  const float noise = fract(52.9829189f*fract(dot(in.clip.xy, float2(.06711056f, .00583715f)))) - .5f;
  const float glow = smoothstep(.7f, .95f, max(color.r, max(color.g, color.b))); // A lamp or a screen shines by itself.
  const float keep = 1 - d*(1 - .6f*red)*(1 - glow);
  if (f.linear) return float4(color.rgb*pow(keep, 2.2f), color.a);
  return float4(saturate(color.rgb*keep + noise/255), color.a);
}
