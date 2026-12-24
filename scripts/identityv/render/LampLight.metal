// Lamps, fires and lit screens: finding them in the picture (judged in lamp_finder.c, a few frames later) and the light they
// throw on what stands near them, as far as nothing stands between.
struct LampTile { packed_float3 place; float weight; packed_float3 color; float around; float nearest, farthest, tint, dark; }; // fw_lamp_tile
struct LampCheck { uint open, bright; };
struct LampLit { packed_float3 place; float size; packed_float3 color; float red; }; // Seen from the camera. Color with its power, red: how much it looks like a warning.
constexpr constant float lampReach = 6.5f;
inline float lampAllowed(LampLit lamp, float strength) { return 1 - lamp.red*saturate((.9f - strength)*5); } // Warnings count only near full strength.

inline float lampShine(float3 c) { return smoothstep(.86f, .97f, max(c.r, max(c.g, c.b))); }

[[kernel]] void lamp_find(uint2 at [[thread_position_in_grid]], uint2 tiles [[threads_per_grid]], constant TraceFrame &f [[buffer(0)]], constant LightFrame &l [[buffer(1)]],
                          device LampTile *out [[buffer(2)]], depth2d<float, access::read> depth [[texture(0)]], texture2d<uint, access::read> who [[texture(1)]], texture2d<float> picture [[texture(2)]]) {
  constexpr sampler smooth(filter::linear, address::clamp_to_edge);
  float3 place = 0, color = 0;
  float weight = 0, around = 0, near = 1e9f, far = 0, tint = 0, dark = 0;
  float3 shine[64]; // Direction to the bright ones and their distance.
  uint n = 0;
  for (uint i = 0; i < 64; ++i) {
    const uint2 p = at*16 + uint2(i%8, i/8)*2;
    if (any(p >= uint2(l.size)) || who.read(p).x) continue;
    const float z = depth.read(p);
    const float3 seen = picture.sample(smooth, (float2(p) + .5f)/l.size).rgb, light = lightRead(f, seen), c = f.linear ? lightCurve(seen) : seen;
    const float most = max(c.r, max(c.g, c.b)), least = min(c.r, min(c.g, c.b)), w = lampShine(c);
    if (!lightSky(f, z) && w > 0) {
      const float d = traceDistance(f, z);
      shine[n++] = float3(float2(p), d);
      near = min(near, d);
    }
    const float t = smoothstep(.45f, .8f, most)*(1 - smoothstep(.55f, .9f, least));
    color += light*t; tint += t;
    if (w == 0) around += lightLuma(light), dark += 1;
  }
  // The lamp itself is the nearest. Behind it the wall shines as well, where the game has drawn a glow round it.
  for (uint i = 0; i < n; ++i) if (shine[i].z < near*1.05f + .3f) {
    const float3 q = traceRead(depth, f, int2(shine[i].xy), l.size);
    place += q; weight += 1; far = max(far, shine[i].z);
  }
  out[at.y*tiles.x+at.x] = {place, weight, color, around, near, far, tint, dark};
}
[[kernel]] void lamp_check(uint i [[thread_position_in_grid]], constant TraceFrame &f [[buffer(0)]], constant LightFrame &l [[buffer(1)]], const device LampLit *lamp [[buffer(2)]],
                           device LampCheck *out [[buffer(3)]], depth2d<float, access::read> depth [[texture(0)]], texture2d<float> picture [[texture(2)]]) {
  constexpr sampler smooth(filter::linear, address::clamp_to_edge);
  const float3 c = lightProject(f, float3(lamp[i].place));
  LampCheck r{0, 0};
  if (lamp[i].size > 0 && c.z > .3f) for (uint k = 0; k < 25; ++k) {
    const float2 uv = c.xy + traceDisk(k, 25)*.8f*lamp[i].size/c.z*float2(1/length(float3(f.right)), 1/length(float3(f.up)))*.5f;
    if (any(uv < 0) || any(uv >= 1)) continue;
    const float z = depth.read(uint2(uv*l.size));
    if (traceSeen(f, z) && traceDistance(f, z) < c.z - 1.5f*lamp[i].size - .1f) continue;
    r.open += 1;
    const float3 c = picture.sample(smooth, uv).rgb;
    if (lampShine(f.linear ? lightCurve(c) : c) > 0) r.bright += 1;
  }
  out[i] = r;
}

// With little time every second row, then every second pixel of these. light_tracer.c knows it as well.
inline uint2 lampStride(constant LightFrame &l) { return uint2(l.ease > 2 ? 2 : 1, l.ease > 1 ? 2 : 1); }
// What arrives at p, and in w how much of it a character keeps away. Four by four pixels see 16 places of each lamp together.
// Far away it ends for everything alike: in the fog out there nobody could tell a figure that was not recognised from a crate,
// and light on it would show where it stands.
inline float4 lampArrive(float3 p, float3 n, bool body, uint phase, constant TraceFrame &f, constant LightFrame &l, raytracing::instance_acceleration_structure scene,
                         constant LampLit *lamps, const device float *share) {
  const float ends = 1 - smoothstep(15.f, 20.f, dot(p, float3(f.forward)));
  if (ends <= 0) return float4(0);
  raytracing::intersector<raytracing::triangle_data, raytracing::instancing> cast;
  cast.assume_geometry_type(raytracing::geometry_type::triangle);
  cast.force_opacity(raytracing::forced_opacity::opaque);
  cast.accept_any_intersection(true);
  float3 sum = 0; float kept = 0;
  for (uint i = 0; i < l.lamps; ++i) {
    const LampLit lamp = lamps[i];
    const float3 to = float3(lamp.place) - p;
    const float far2 = dot(to, to), reach2 = lampReach*lampReach;
    if (far2 >= reach2 || far2 < 1e-4f) continue;
    const float3 color = float3(lamp.color)*(9*l.glow*lampAllowed(lamp, l.glow));
    const float far = sqrt(far2);
    const float3 d = to/far;
    // Softer than a lamp in a book: haze and the ground send light round every edge, and flat triangles show less.
    const float turned = saturate((dot(n, d) + .35f)/1.35f), window = 1 - far2/reach2;
    const float light = turned*sqrt(turned)*window*window/(1 + far2*.3f);
    if (light < .002f || far < lamp.size*2.2f) continue;
    const float3 t = normalize(cross(d, abs(d.y) < .9f ? float3(0, 1, 0) : float3(1, 0, 0))), b = cross(d, t);
    const float2 o = traceDisk((phase*5 + i*7) & 15, 16)*(lamp.size*.8f + .03f);
    const float3 aim = float3(lamp.place) + o.x*t + o.y*b, start = p + n*(.006f + .001f*length(p));
    const float whole = distance(aim, start), end = whole - lamp.size*2.2f - .12f; // Its own housing does not count.
    if (end <= 0) { sum += color*light; continue; }
    raytracing::ray ray(start, (aim - start)/whole, body ? .05f : 0, end);
    if (f.scenery && cast.intersect(ray, scene, 2).type != raytracing::intersection_type::none) continue;
    ray.min_distance = body ? .25f : 0; // What lies close on a body has no shadow from here.
    float dark = 0; // As much of the shade as the picture shows of the character.
    if (f.triangles) if (const auto hit = cast.intersect(ray, scene, 1); hit.type != raytracing::intersection_type::none) dark = share[hit.primitive_id];
    kept += dark*light*lightLuma(color);
    sum += color*(light*(1 - dark));
  }
  return float4(sum, kept)*ends;
}
constexpr constant uint lampOrder[16] = {0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
[[kernel]] void lamp_light(uint2 cell [[thread_position_in_grid]], constant TraceFrame &f [[buffer(0)]], constant LightFrame &l [[buffer(1)]],
                           raytracing::instance_acceleration_structure scene [[buffer(2)]], constant LampLit *lamps [[buffer(3)]], device atomic_uint *used [[buffer(4)]], const device float *share [[buffer(5)]],
                           depth2d<float, access::read> depth [[texture(0)]], texture2d<float, access::read> surface [[texture(1)]], texture2d<float, access::read> place [[texture(2)]],
                           texture2d<float, access::write> out [[texture(3)]]) {
  const uint2 at = cell*lampStride(l);
  if (!(place.read(at).x > 0)) return out.write(float4(0), at);
  const float4 s = surface.read(at);
  const float3 p = traceRead(depth, f, lightPick(depth, at), l.size);
  const bool body = s.w > 0;
  float3 n = lightUnpack(s.xy);
  if (body) { // The depth only knows flat triangles. The mean over a hand's breadth is as round as the figure is meant to be.
    const float here = place.read(at).x, radius = min(.08f*l.size.y*.25f/(here*length(float3(f.up))), 16.f);
    for (uint i = l.ease ? 6 : 0; i < 12; ++i) {
      const uint2 k = uint2(clamp(int2(at) + int2(round(traceDisk(i, 12)*radius)), int2(0), int2(out.get_width(), out.get_height()) - 1));
      const float4 there = surface.read(k);
      if (there.w > 0 && abs(place.read(k).x - here) < .12f) n += lightUnpack(there.xy);
    }
    n = normalize(n);
  }
  const float4 light = lampArrive(p, n, body, lampOrder[(cell.x & 3u) + 4*(cell.y & 3u)], f, l, scene, lamps, share);
  if (any(light > 0)) atomic_store_explicit(used + at.y/8*((uint(l.size.x)/2 + 8)/8) + at.x/8, 1, memory_order_relaxed);
  out.write(light, at);
}
// The light on a figure that stands out only in part, and in w how far. Few pixels, seldom any, so a coarse one will do.
[[kernel]] void lamp_faint(uint2 at [[thread_position_in_grid]], constant TraceFrame &f [[buffer(0)]], constant LightFrame &l [[buffer(1)]],
                           raytracing::instance_acceleration_structure scene [[buffer(2)]], constant LampLit *lamps [[buffer(3)]], const device float *share [[buffer(5)]], const device float *shown [[buffer(6)]],
                           depth2d<float, access::read> depth [[texture(0)]], texture2d<uint, access::read> who [[texture(1)]], texture2d<float, access::write> out [[texture(3)]]) {
  const uint2 p = min(at*2, uint2(l.size) - 1);
  const uint w = who.read(p).x;
  if (!lightFaint(w, shown) || shown[w] <= 0 || !traceSeen(f, depth.read(p))) return out.write(float4(0), at);
  const float3 q = traceRead(depth, f, int2(p), l.size), n = traceNormal(depth, f, int2(p), l.size, q);
  out.write(float4(any(n != 0) ? lampArrive(q, n, true, 0, f, l, scene, lamps, share).rgb : float3(0), shown[w]), at);
}
// Every 4x4 pixels hold all directions once, and the weights 1 2 2 2 1 count each of them equally.
[[kernel]] void lamp_smooth(uint2 at [[thread_position_in_grid]], constant TraceFrame &f [[buffer(0)]], constant LightFrame &l [[buffer(1)]], const device uint *used [[buffer(4)]],
                            texture2d<float, access::read> in [[texture(0)]], texture2d<float, access::read> surface [[texture(1)]], texture2d<float, access::read> place [[texture(2)]],
                            texture2d<float, access::write> out [[texture(3)]]) {
  const float2 size(in.get_width(), in.get_height());
  const int2 last = int2(size) - 1;
  const int2 stride = int2(lampStride(l)), base = int2(at)/stride*stride;
  const uint2 a = uint2(max(base - 2*stride, 0))/8, b = uint2(min(base + 2*stride, last))/8;
  const uint row = (uint(l.size.x)/2 + 8)/8;
  const float here = place.read(at).x;
  if (here == 0 || !(used[a.y*row+a.x] | used[a.y*row+b.x] | used[b.y*row+a.x] | used[b.y*row+b.x])) return out.write(float4(0), at);
  const float4 s = surface.read(at);
  const float3 n = lightUnpack(s.xy);
  const float2 step = float2(2, -2)/size, ndc = (float2(at) + .5f)*step + float2(-1, 1);
  const float plane = dot(n, tracePlace(f, ndc, here)), tolerance = 1/(.02f + .006f*here);
  float4 sum = 0; float total = 0;
  for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x) {
    const uint2 p = uint2(clamp(base + int2(x, y)*stride, int2(0), last/stride*stride));
    const float there = place.read(p).x;
    if (there == 0) continue;
    const float4 k = surface.read(p);
    const float gap = abs(dot(n, tracePlace(f, ndc + float2(int2(p) - int2(at))*step, there)) - plane);
    // On a body the facets run into each other.
    const float w = saturate(1 - gap*tolerance*(s.w > 0 ? .3f : 1.f))*saturate(s.w > 0 ? .4f + dot(n, lightUnpack(k.xy)) : 3*dot(n, lightUnpack(k.xy)) - 1.5f)*(k.w == s.w ? 1 : 0)*(abs(x) == 2 ? 1 : 2)*(abs(y) == 2 ? 1 : 2);
    sum += in.read(p)*w;
    total += w;
  }
  out.write(total > 0 ? sum/total : float4(0), at);
}
