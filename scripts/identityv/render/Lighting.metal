// Reflections, lamp light and light shafts on the finished picture of the scene, by rays against its own triangles
// (Tracer.metal, scene_tracer.h). All of it is computed in linear light at half the size or less and laid onto the picture in
// one pass at the end. Nothing here is random from frame to frame, so a still camera gives a still picture. What outlives a
// frame: the places of the lamps, the scenery, and the mean color of the sky, which only the GPU knows. Reflections show the
// picture as the game has drawn it, without the light that lamps add here: a pass more for that would cost 0.3 ms.
// This file: what all three share, and the reflections.
//   light_behind, light_apart the scene without the figures that the picture hardly shows. Everything below sees that one
//   light_begin               what one frame wants, with the light of the sky
//   light_chain, light_sky    the picture at half size with smaller and smaller copies; the mean color of the sky
//   light_surface             for every second pixel: distance, direction of the surface, floor or not
//   light_reflect, light_spread    what the floor shows, and the blur that a rough floor gives it

struct LightFrame { // light_constants in light_tracer.c
  packed_float3 eye; float wet;     // Eye: metres of the world, only the part below 4096.
  packed_float3 up; float glow;     // Of the world.
  packed_float3 sunlight; float haze;
  packed_float3 sun; float trust;   // Towards the sun in the sky. How far the structures agree with the picture.
  float2 size; uint lamps, split;   // Size of the depth.
  uint ease; float beam;            // 0 to 3: how much less than the best there is time for.
  float open; uint fresh;           // 1 under the sky, 0 in a hall: there floors are polished instead of wet. Fresh: forget the sky.
};
struct LightSky { float4 color; };

inline bool lightSky(constant TraceFrame &f, float z) { return !traceSeen(f, z) || traceDistance(f, z) > 400; } // Nothing, or a dome that shows the sky.
inline float3 lightLinear(float3 c) { return pow(max(c, 0.f), 2.2f); }
inline float3 lightRead(constant TraceFrame &f, float3 c) { return f.linear ? c : pow(max(c, 0.f), 2.2f); } // Of the picture. An sRGB view is linear already.
inline float3 lightCurve(float3 c) { return pow(max(c, 0.f), 1/2.2f); }
inline float lightLuma(float3 c) { return dot(c, float3(.2126f, .7152f, .0722f)); }
inline float2 lightPack(float3 n) { const float2 p = n.xy/(abs(n.x) + abs(n.y) + abs(n.z)); return n.z >= 0 ? p : (1 - abs(p.yx))*select(float2(-1), float2(1), p >= 0); }
inline float3 lightUnpack(float2 p) { float3 n(p, 1 - abs(p.x) - abs(p.y)); if (n.z < 0) n.xy = (1 - abs(n.yx))*select(float2(-1), float2(1), n.xy >= 0); return normalize(n); }
inline float2 lightNdc(float2 uv) { return uv*float2(2, -2) + float2(-1, 1); }
// Where a place is in the picture: uv, and its distance along the view.
inline float3 lightProject(constant TraceFrame &f, float3 p) {
  const float3 r(f.right), u(f.up);
  const float w = dot(p, float3(f.forward));
  return float3((float2(dot(p, r)/dot(r, r), -dot(p, u)/dot(u, u))/max(w, 1e-4f))*.5f + .5f, w);
}
inline float lightNoise(float2 p) { // Smooth and fixed to the world.
  const float2 i = floor(p), f = fract(p), s = f*f*(3 - 2*f);
  const uint2 k = uint2(int2(i));
  uint4 h = uint4(k.x, k.x + 1, k.x, k.x + 1)*0x9e3779b1u ^ uint4(k.y, k.y, k.y + 1, k.y + 1)*0x85ebca77u;
  h = (h ^ h >> 15)*0x2c1b3c6du;
  const float4 v = float4((h ^ h >> 13) & 0xffff)/65535;
  return mix(mix(v.x, v.y, s.x), mix(v.z, v.w, s.x), s.y);
}
inline float2 lightFloor(constant LightFrame &l, float3 p) { // The two axes along the ground.
  const float3 w = p + float3(l.eye);
  return l.up.y > .5f ? w.xz : l.up.z > .5f ? w.xy : w.yz;
}
// How much water stands here, 0 to 1: puddles on a damp ground, more of them the wetter it is. Under a roof an even polish.
inline float lightPuddle(constant LightFrame &l, float3 p) {
  const float2 g = lightFloor(l, p);
  const float n = .60f*lightNoise(g*.37f) + .25f*lightNoise(g*1.13f + 17) + .10f*lightNoise(g*3.7f + 5) + .05f*lightNoise(g*11 + 3);
  return mix(.25f + .5f*l.wet, smoothstep(.72f - .32f*l.wet, .765f - .32f*l.wet, n), l.open);
}

struct LightQuad { float4 clip [[position]]; float2 uv; };
[[vertex]] LightQuad light_quad(uint id [[vertex_id]]) {
  const float2 uv(id << 1 & 2, id & 2);
  return {float4(uv*float2(2, -2) + float2(-1, 1), 0, 1), uv};
}

// Fog and smoke are in the color of the picture, not in its depth. Light on a figure that they hide would draw its outline, and
// no light there would be a hole of the same shape. So where a caster does not stand out from its surroundings (`shown`, see
// scene_tracer.h) the depth becomes that of what is behind it: by a ray to the known scenery, else as the pixels at both sides go
// on, which is right for one plane. As long as it stands out in part, it is left out here as well, and its own light comes in with
// `shown`: lamp_faint, lightAdd, shaft_march.
inline bool lightFaint(uint who, const device float *shown) { return who && shown[who] < 1; }
// What is behind such a figure. Nothing is written anywhere else. No fragment shader may do it: Metal reserves 500 MB when the
// first one of a process traces a ray, on top of what it takes for kernels.
[[kernel]] void light_behind(uint2 p [[thread_position_in_grid]], constant TraceFrame &f [[buffer(0)]], raytracing::instance_acceleration_structure scene [[buffer(2)]], const device float *shown [[buffer(6)]],
                             depth2d<float, access::read> depth [[texture(0)]], texture2d<uint, access::read> who [[texture(1)]], texture2d<float, access::write> behind [[texture(2)]]) {
  if (!lightFaint(who.read(p).x, shown)) return;
  const float z = depth.read(p);
  if (!traceSeen(f, z)) return behind.write(float4(z), p);
  raytracing::intersector<raytracing::triangle_data, raytracing::instancing> cast;
  cast.assume_geometry_type(raytracing::geometry_type::triangle);
  cast.force_opacity(raytracing::forced_opacity::opaque);
  const float2 size(depth.get_width(), depth.get_height());
  const auto known = [&](uint2 at, float from) { // The depth of the known scenery there, 1 without any. The length counts along the view.
    const auto hit = cast.intersect(raytracing::ray(float3(0), tracePlace(f, lightNdc((float2(at) + .5f)/size), 1), from, 400), scene, 2);
    return hit.type == raytracing::intersection_type::none ? 1.f : f.a + f.b/hit.distance;
  };
  float2 far = 0, there = 1; // How far to the left and to the right the picture shows something else, and its depth.
  for (int side = 0; side < 2; ++side) for (int step = 1; step < 1024 && far[side] == 0; step = max(step + 1, step*5/4)) {
    const int x = int(p.x) + (side ? step : -step);
    if (x < 0 || x >= int(size.x)) break;
    if (!who.read(uint2(x, p.y)).x) far[side] = step, there[side] = depth.read(uint2(x, p.y));
  }
  if (far.x == 0 && far.y == 0) return behind.write(float4(known(p, traceDistance(f, z)*.999f)), p); // Nothing to compare with.
  // The scenery is asked first, but only believed if it is right beside the figure as well. Else the ray may have gone through a
  // wall that nobody knows yet.
  const bool right = far.y > 0 && (far.x == 0 || far.y < far.x);
  const uint2 beside(p.x + (right ? int(far.y) : -int(far.x)), p.y);
  const float shows = right ? there.y : there.x, says = known(beside, .05f);
  const bool sky = !traceSeen(f, shows), nothing = !traceSeen(f, says);
  if (sky ? nothing : !nothing && abs(traceDistance(f, says) - traceDistance(f, shows)) < .005f + .001f*traceDistance(f, shows)) return behind.write(float4(known(p, traceDistance(f, z)*.999f)), p);
  if (far.x > 0 && far.y > 0 && all(there < 1)) return behind.write(float4(dot(there, far.yx)/(far.x + far.y)), p); // Depth is linear in the picture on a plane.
  behind.write(float4(shows), p);
}

struct LightApart { float z [[depth(any)]]; uint who [[color(0)]]; };
[[fragment]] LightApart light_apart(LightQuad in [[stage_in]], const device float *shown [[buffer(6)]], depth2d<float, access::read> depth [[texture(0)]], texture2d<uint, access::read> who [[texture(1)]],
                                    texture2d<float, access::read> behind [[texture(2)]]) {
  const uint2 p = uint2(in.clip.xy);
  const uint w = who.read(p).x;
  if (lightFaint(w, shown)) return {behind.read(p).x, 0};
  return {depth.read(p), w};
}

[[kernel]] void light_begin(constant LightFrame &in [[buffer(2)]], device LightFrame &out [[buffer(1)]], device LightSky &sky [[buffer(3)]]) {
  if (in.fresh) sky.color = 0;
  const float4 s = sky.color;
  const float most = max(s.r, max(s.g, s.b));
  out = in;
  out.open = min(1.f, 4*s.a);
  if (s.a > 0 && most > 0) out.sunlight = float3(in.sunlight)*.4f + s.rgb/most*.6f;
}
[[kernel]] void light_chain(uint2 at [[thread_position_in_grid]], constant TraceFrame &f [[buffer(0)]], texture2d<float> in [[texture(1)]], texture2d<float, access::write> out [[texture(2)]]) {
  constexpr sampler smooth(filter::linear, address::clamp_to_edge);
  const float2 uv = (float2(at) + .5f)/float2(out.get_width(), out.get_height());
  out.write(float4(lightRead(f, in.sample(smooth, uv).rgb), 1), at);
}
[[kernel]] void light_sky(uint2 at [[thread_position_in_grid]], uint2 size [[threads_per_grid]], uint i [[thread_index_in_threadgroup]], constant TraceFrame &f [[buffer(0)]],
                          depth2d<float> depth [[texture(0)]], texture2d<float> picture [[texture(1)]], device LightSky *sky [[buffer(3)]], threadgroup float4 *part [[threadgroup(0)]]) {
  constexpr sampler smooth(filter::linear, address::clamp_to_edge), point(filter::nearest);
  const float2 uv = (float2(at) + .5f)/float2(size);
  part[i] = lightSky(f, depth.sample(point, uv)) ? float4(lightRead(f, picture.sample(smooth, uv).rgb), 1) : float4(0);
  threadgroup_barrier(mem_flags::mem_threadgroup);
  if (i) return;
  float4 sum = 0;
  for (uint k = 0; k < size.x*size.y; ++k) sum += part[k];
  // Slowly, so that a tree that passes by does not change the ground. The last number says how much sky there was lately.
  const float4 old = sky->color;
  const float3 color = sum.w > 6 ? mix(sum.rgb/sum.w, old.rgb, old.w > 0 ? .95f : 0.f) : old.rgb;
  sky->color = float4(color, clamp(old.w + (sum.w > 6 ? .02f : -.0015f), 0.f, 1.f));
}

// Of each 2x2 pixels the nearest and the farthest in turns: every edge keeps both of its sides.
inline int2 lightPick(depth2d<float, access::read> depth, uint2 at) {
  const int2 end = int2(depth.get_width(), depth.get_height()) - 1, o = int2(at)*2;
  const bool near = (at.x + at.y) & 1;
  int2 best = o;
  float z = depth.read(uint2(o));
  for (int i = 1; i < 4; ++i) {
    const int2 p = min(o + int2(i & 1, i >> 1), end);
    const float k = depth.read(uint2(p));
    if (near ? k < z : k > z) z = k, best = p;
  }
  return best;
}
[[kernel]] void light_surface(uint2 at [[thread_position_in_grid]], constant TraceFrame &f [[buffer(0)]], constant LightFrame &l [[buffer(1)]],
                              depth2d<float, access::read> depth [[texture(0)]], texture2d<uint, access::read> who [[texture(1)]],
                              texture2d<float, access::write> place [[texture(2)]], texture2d<float, access::write> surface [[texture(3)]]) {
  const int2 p = lightPick(depth, at), end = int2(l.size) - 1;
  const float z = depth.read(uint2(p));
  if (lightSky(f, z)) { place.write(float4(0), at); return surface.write(float4(0), at); }
  const float3 q = traceRead(depth, f, p, l.size);
  const float distance = dot(q, float3(f.forward));
  const uint body = who.read(uint2(p)).x;
  const float3 n = traceNormal(depth, f, p, l.size, q);
  if (!any(n != 0)) { place.write(float4(0), at); return surface.write(float4(0), at); } // Nobody can say which way it looks.
  float ground = 0;
  if (l.wet > 0 && !body && dot(n, float3(l.up)) > .9f) { // Rough where the neighbours stand a little out of the plane. What stands on it does not count.
    float rough = 0, all = 0;
    const int looks = l.ease ? 6 : 12;
    for (int i = 0; i < looks; ++i) {
      const float2 o = traceDisk(i, looks)*(4 + 60/(1 + distance));
      const int2 k = clamp(p + int2(o), 0, end);
      if (who.read(uint2(k)).x) continue;
      const float step = abs(dot(traceRead(depth, f, k, l.size) - q, float3(l.up)))/(1 + .15f*distance);
      rough += smoothstep(.012f, .03f, step)*(1 - smoothstep(.12f, .2f, step));
      all += 1;
    }
    // A floor goes on. Half a metre beside the top of a crate or a chair the picture shows something that lies lower.
    float drop = 0;
    for (int i = l.ease ? 1 : 0; i < 8; i += l.ease ? 2 : 1) {
      const float2 o = traceDisk(i + 8, 16)*.55f;
      const float3 t = normalize(cross(float3(l.up), abs(l.up.y) > .5f ? float3(0, 0, 1) : float3(0, 1, 0))), at = lightProject(f, q + o.x*t + o.y*cross(float3(l.up), t));
      if (at.z < .3f || any(at.xy < 0) || any(at.xy >= 1)) continue;
      const float k = depth.read(uint2(at.xy*l.size));
      drop += lightSky(f, k) || traceDistance(f, k) > at.z*1.02f + .15f ? 1 : 0;
    }
    ground = smoothstep(.93f, .985f, dot(n, float3(l.up)))*(1 - smoothstep(.2f, .6f, rough/max(all, 1.f)))*(1 - smoothstep(.2f, 1.2f, drop));
  }
  place.write(float4(distance), at);
  surface.write(float4(lightPack(n), ground, body ? 1 : 0), at);
}

// What a ray meets: 0 nothing, 1 a character, 2 scenery. A character counts only where the picture shows that very place,
// so nobody is betrayed by a mirror: behind a hidden one the ray goes on to the scenery.
struct LightHit { float3 place; uint kind; float seen; float2 uv; };
inline float lightSeen(depth2d<float, access::read> depth, constant TraceFrame &f, constant LightFrame &l, float3 at, bool body) { // 1 if the picture shows it. A character has to be there exactly.
  if (!(at.z > .05f) || any(at.xy < 0) || any(at.xy >= 1)) return 0;
  const float z = depth.read(uint2(at.xy*l.size)), there = traceSeen(f, z) ? traceDistance(f, z) : 1e6f;
  const float slack = body ? .02f + .004f*at.z : .10f + .012f*at.z;
  return 1 - smoothstep(slack, 2*slack, abs(there - at.z));
}
inline LightHit lightCast(raytracing::ray ray, raytracing::instance_acceleration_structure scene, depth2d<float, access::read> depth, constant TraceFrame &f, constant LightFrame &l) {
  raytracing::intersector<raytracing::triangle_data, raytracing::instancing> cast;
  cast.assume_geometry_type(raytracing::geometry_type::triangle);
  cast.force_opacity(raytracing::forced_opacity::opaque);
  LightHit out{float3(0), 0, 0, float2(0)};
  for (uint mask = 3; mask; mask = mask == 3 ? 2 : 0) {
    const auto hit = cast.intersect(ray, scene, mask);
    if (hit.type == raytracing::intersection_type::none) return out;
    const uint kind = hit.instance_id == 0 && f.triangles ? 1 : 2;
    const float3 p = ray.origin + ray.direction*hit.distance, at = lightProject(f, p);
    const float seen = lightSeen(depth, f, l, at, kind == 1);
    if (kind == 1 && seen <= 0) continue;
    return {p, kind, seen, at.xy};
  }
  return out;
}

// With little time only every (1 + ease)th row is traced, one behind the other, and light_spread fills the others.
[[kernel]] void light_reflect(uint2 row [[thread_position_in_grid]], constant TraceFrame &f [[buffer(0)]], constant LightFrame &l [[buffer(1)]],
                              raytracing::instance_acceleration_structure scene [[buffer(2)]], const device LightSky &sky [[buffer(3)]],
                              depth2d<float, access::read> depth [[texture(0)]], texture2d<float, access::read> surface [[texture(1)]],
                              texture2d<float> chain [[texture(2)]], texture2d<float, access::write> out [[texture(3)]], texture2d<float, access::write> blur [[texture(4)]]) {
  constexpr sampler smooth(filter::linear, address::clamp_to_edge, mip_filter::linear);
  const uint2 at(row.x, row.y*(l.ease + 1));
  const float4 s = surface.read(at);
  if (!(s.z > 0)) { out.write(float4(0), at); return blur.write(float4(0), at); }
  const float3 p = traceRead(depth, f, lightPick(depth, at), l.size), up(l.up), v = normalize(p);
  const float water = lightPuddle(l, p), distance = dot(p, float3(f.forward));
  const float2 g = lightFloor(l, p);
  // A film of water is never quite even: slow waves, fixed to the ground.
  const float2 wave = (float2(lightNoise(g*5.3f), lightNoise(g*5.3f + 31)) - .5f)*mix(.030f, .006f, water)/(1 + .05f*distance);
  const float3 t = l.up.y > .5f ? float3(1, 0, 0) : float3(0, 1, 0), b = cross(up, t), n = normalize(up + wave.x*t + wave.y*b);
  float3 d = reflect(v, n);
  d = normalize(d + up*max(0.f, .02f - dot(d, up)));
  raytracing::ray ray(p + up*(.004f + .001f*distance), d, 0, 60);
  const LightHit hit = lightCast(ray, scene, depth, f, l);
  const float rough = mix(.22f, .014f, water), pixels = l.size.y*.25f; // of the chain, for a unit of slope
  float3 color; float known = 1, reach = 40;
  if (hit.kind) {
    reach = length(hit.place - p);
    const float lod = log2(max(1.f, rough*reach/max(dot(hit.place, float3(f.forward)), .3f)*pixels));
    // The other side of something in the picture, or something behind it: the colors around it, less sure.
    const float2 edge = saturate((.5f - abs(clamp(hit.uv, 0.f, 1.f) - .5f))*12);
    const float inside = hit.seen*edge.x*edge.y;
    color = mix(chain.sample(smooth, clamp(hit.uv, .03f, .97f), level(max(lod, 5.f))).rgb, chain.sample(smooth, hit.uv, level(lod)).rgb, inside);
    known = mix(.75f, 1.f, inside);
  } else {
    const float3 far = lightProject(f, d*1000);
    color = sky.color.rgb;
    const float2 top(clamp(far.z > 0 ? far.x : .5f, .05f, .95f), .04f); // Above the picture the sky goes on as at its upper edge.
    if (lightSky(f, depth.read(uint2(top*l.size)))) color = mix(color, chain.sample(smooth, top, level(5)).rgb, .7f);
    color *= 1 - .55f*smoothstep(.15f, .9f, dot(d, up)); // and gets darker overhead.
    if (far.z > 0 && all(far.xy > 0) && all(far.xy < 1) && lightSky(f, depth.read(uint2(far.xy*l.size)))) {
      const float2 edge = saturate((.5f - abs(far.xy - .5f))*5);
      color = mix(color, chain.sample(smooth, far.xy, level(clamp(log2(rough*pixels*4), 0.f, 6.f))).rgb, edge.x*edge.y);
    }
    if (sky.color.w == 0) known = 0;
  }
  out.write(float4(color*known, known), at);
  blur.write(float4(max(rough*reach/(reach + distance)*l.size.y*.42f, l.ease ? 3.f : 1e-3f), distance, 0, 0), at); // Radius in pixels here, along the view.
}

// Longer along the view than across it, as on every real wet street. Two passes: down, then across.
[[kernel]] void light_spread(uint2 at [[thread_position_in_grid]], constant uint2 &way [[buffer(0)]], constant LightFrame &l [[buffer(1)]], texture2d<float, access::read> in [[texture(0)]],
                             texture2d<float, access::read> blur [[texture(1)]], texture2d<float, access::write> out [[texture(2)]]) {
  const uint gap = l.ease + 1, base = at.y/gap*gap;    // The row that was traced.
  const float2 here = blur.read(uint2(at.x, base)).xy; // Radius and distance.
  if (here.x == 0) return out.write(float4(0), at);
  const float radius = min(here.x*(way.y ? 1.f : .35f), 28.f), slack = 1/(.12f*here.y + .2f);
  const int2 end = int2(in.get_width(), in.get_height()) - 1;
  const int half_taps = min(l.ease ? 5 - int(min(l.ease, 2u)) : 6, max(1, int(ceil(radius))));
  const float step = way.y ? max(round(radius/half_taps/gap), 1.f)*gap : max(radius/half_taps, 1.f);
  float4 sum = 0; float total = 0;
  for (int i = -half_taps; i <= half_taps; ++i) {
    const uint2 p = way.y ? uint2(at.x, clamp(int(base) + int(step)*i, 0, end.y/int(gap)*int(gap))) : uint2(clamp(int(at.x) + int(round(step*i)), 0, end.x), at.y);
    const float2 there = blur.read(uint2(p.x, way.y ? p.y : base)).xy;
    if (there.x == 0) continue; // no floor
    const float x = way.y ? (float(p.y) - float(at.y))/radius : i*step/radius;
    const float w = exp(-2.5f*x*x)*saturate(1.6f - abs(there.y - here.y)*slack);
    sum += in.read(p)*w;
    total += w;
  }
  out.write(total > 0 ? sum/total : in.read(at), at);
}
