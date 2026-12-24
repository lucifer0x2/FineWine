// Light in the haze: from the sun and from the lamps, interrupted by whatever stands in its way. Marched at a quarter of the
// size with a different start in each of 4x4 pixels, smoothed over just these. The game's fog already holds the mean light of
// the haze. So of the sun's light only the difference to the surroundings is laid on: beams get brighter, the shade between them
// a little darker, and the picture as a whole keeps its contrast. Then the last pass of all three effects.
// How far the haze goes before a figure that stands out only in part: between what is behind it and its own place.
inline float lightReach(constant TraceFrame &f, float behind, uint2 p, const device float *shown, depth2d<float, access::read> depth, texture2d<uint, access::read> who) {
  if (!f.casters) return behind;
  const uint w = who.read(p).x;
  return lightFaint(w, shown) ? mix(behind, min(traceDistance(f, depth.read(p)), 45.f), shown[w]) : behind;
}
[[kernel]] void shaft_march(uint2 at [[thread_position_in_grid]], constant TraceFrame &f [[buffer(0)]], constant LightFrame &l [[buffer(1)]],
                            raytracing::instance_acceleration_structure scene [[buffer(2)]], constant LampLit *lamps [[buffer(3)]], const device float *share [[buffer(5)]],
                            const device float *shown [[buffer(6)]], texture2d<float, access::read> place [[texture(0)]], texture2d<float, access::write> out [[texture(1)]], texture2d<float, access::write> far [[texture(2)]],
                            depth2d<float, access::read> depth [[texture(3)]], texture2d<uint, access::read> who [[texture(4)]]) {
  constexpr uint order[16] = {0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
  const float2 size(out.get_width(), out.get_height());
  const uint2 half_at = min(at*2 + 1, uint2(place.get_width(), place.get_height()) - 1);
  const float seen = place.read(half_at).x;
  const float end = lightReach(f, seen > 0 ? min(seen, 45.f) : 45.f, min(half_at*2, uint2(l.size) - 1), shown, depth, who);
  const float3 along = tracePlace(f, lightNdc((float2(at) + .5f)/size), 1);
  const float slope = length(along), offset = (order[(at.x & 3u) + 4*(at.y & 3u)] + .5f)/16;
  const float3 v = along/slope, up(l.up), sun(l.sun);
  raytracing::intersector<raytracing::triangle_data, raytracing::instancing> cast;
  cast.assume_geometry_type(raytracing::geometry_type::triangle);
  cast.force_opacity(raytracing::forced_opacity::opaque);
  cast.accept_any_intersection(true);
  // How much light passes. A character keeps away as much as the picture shows of it, and what stands behind it counts too.
  const auto passes = [&](raytracing::ray ray) {
    const auto hit = cast.intersect(ray, scene, 3);
    if (hit.type == raytracing::intersection_type::none) return 1.f;
    if (hit.instance_id || !f.triangles) return 0.f;
    const float open = 1 - share[hit.primitive_id];
    return open > 0 && cast.intersect(ray, scene, 2).type == raytracing::intersection_type::none ? open : 0.f;
  };
  float3 sum = 0; float2 sunny = 0;
  // Only towards the light: elsewhere the game's own fog says all there is to say.
  const float c = saturate(dot(v, sun)), phase = .75f*pow(c, 6.f) + .25f*pow(c, 24.f);
  if (l.beam > 0 && phase > .004f) {
    constexpr uint most[4] = {11, 8, 6, 4};
    const uint steps = most[l.ease];
    float lit = 0, all = 0, before = 0;
    for (uint i = 0; i < steps; ++i) { // Short steps near the camera, long ones far away.
      const float a = (i + offset)/steps, t = .4f + (end - .4f)*a*a, next = .4f + (end - .4f)*pow((i + 1.f)/steps, 2.f);
      const float3 p = along*t;
      const float high = dot(p + float3(l.eye), up), density = exp(-max(high, 0.f)*.12f)*exp(-t*.035f);
      all += density*(next - before);
      lit += density*(next - before)*passes(raytracing::ray(p, sun, .05f, 80));
      before = next;
    }
    sunny = float2(lit, all)*phase*slope*.07f;
  }
  // One place along the view for each lamp, chosen where its light is densest, stands for all the light it leaves in the haze.
  for (uint i = 0; i < l.lamps; ++i) {
    const LampLit lamp = lamps[i];
    const float3 q(lamp.place);
    const float middle = dot(q, v), off = length(q - v*middle), stop = end*slope;
    if (off > 1.6f || middle < -1.6f) continue;
    const float h = max(off, .06f), lo = atan(-middle/h), hi = atan((stop - middle)/h);
    if (hi <= lo) continue;
    const float t = middle + h*tan(mix(lo, hi, offset));
    const float3 p = v*t, to = q - p;
    const float whole = length(to), window = saturate(1 - whole/1.6f);
    if (window <= 0) continue;
    const float reach = whole - lamp.size*2.2f - .12f;
    const float open = reach > 0 ? passes(raytracing::ray(p, to/whole, 0, reach)) : 1;
    // Less of it the nearer it is, or a lamp close to the camera would lay a veil over half of the picture.
    sum += float3(lamp.color)*(l.haze*lampAllowed(lamp, l.haze)*open*(hi - lo)/h*window*window*min(h*2, 1.f)*.0585f*smoothstep(.5f, 9.f, length(q)));
  }
  out.write(float4(sum, sunny.x), at);
  far.write(float4(end, sunny.y, 0, 0), at);
}
[[kernel]] void shaft_smooth(uint2 at [[thread_position_in_grid]], constant LightFrame &l [[buffer(1)]], texture2d<float> in [[texture(0)]], texture2d<float> far [[texture(1)]], texture2d<float, access::write> out [[texture(2)]]) {
  constexpr sampler smooth(filter::linear, address::clamp_to_edge, mip_filter::linear);
  const float2 size(in.get_width(), in.get_height());
  const int2 last = int2(size) - 1;
  const float here = far.read(at).x;
  float4 sum = 0; float2 total = 0, wide = 0;
  for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x) {
    const uint2 p = uint2(clamp(int2(at) + int2(x, y), int2(0), last));
    const float2 there = far.read(p).xy;
    const float w = (abs(x) == 2 ? 1 : 2)*(abs(y) == 2 ? 1 : 2)*max(.02f, 1 - abs(there.x - here)/(.5f + .25f*here));
    sum += in.read(p)*w;
    total += float2(1, there.y)*w;
  }
  for (int i = 0; i < 8; ++i) { // The share of light far around.
    const float2 uv = (float2(at) + .5f)/size + traceDisk(i, 8)*float2(size.y/size.x, 1)*.20f;
    wide += float2(in.sample(smooth, uv, level(4.5f)).a, far.sample(smooth, uv, level(4.5f)).y);
  }
  const float beam = (sum.a - total.y*wide.x/max(wide.y, 1e-5f))/total.x;
  out.write(float4(sum.rgb/total.x + float3(l.sunlight)*l.beam*beam*(beam > 0 ? 1.f : .6f), 1), at);
}

// The four neighbours in a coarse picture that lie at the same distance, with their weights. Beside a figure there may be none,
// then the best one of those around them.
struct LightNear { uint2 at[4]; float4 weight; };
inline LightNear lightNear(texture2d<float, access::read> far, float2 uv, float here) {
  const float2 size(far.get_width(), far.get_height()), p = uv*size - .5f, f = fract(p);
  const int2 o = int2(floor(p)), last = int2(size) - 1;
  const float slack = 1/(here*(.01f + .0015f*min(here, 100.f))); // The ground runs away faster from a pixel to the next, the farther it is.
  const auto fits = [&](uint2 q) { const float there = far.read(q).x, gap = ((there > 0 ? there : 1e3f) - here)*slack; return max(exp(-gap*gap), 1e-5f); };
  LightNear out;
  for (int i = 0; i < 4; ++i) {
    const int2 k(i & 1, i >> 1);
    out.at[i] = uint2(clamp(o + k, int2(0), last));
    out.weight[i] = (k.x ? f.x : 1 - f.x)*(k.y ? f.y : 1 - f.y)*fits(out.at[i]);
  }
  const float total = dot(out.weight, 1);
  if (total > .05f) { out.weight /= total; return out; }
  float best = 0;
  for (int i = 0; i < 16; ++i) {
    const uint2 q = uint2(clamp(o + int2(i & 3, i >> 2) - 1, int2(0), last));
    if (const float w = fits(q); w > best) best = w, out.at[0] = q;
  }
  out.weight = float4(1, 0, 0, 0);
  return out;
}
inline float4 lightTake(texture2d<float, access::read> in, thread const LightNear &n) {
  return in.read(n.at[0])*n.weight.x + in.read(n.at[1])*n.weight.y + in.read(n.at[2])*n.weight.z + in.read(n.at[3])*n.weight.w;
}

// The picture was scaled from the size of the depth, so on an edge a pixel belongs to two places. `share`: of this one.
// `reach`: as lightReach. `faint`: the light on a figure that stands out only in part, and how far.
inline float3 lightAdd(float3 before, float2 uv, float here, float reach, float4 faint, bool body, float flat, float share, constant TraceFrame &f, constant LightFrame &l,
                       texture2d<float, access::read> place, texture2d<float, access::read> surface, texture2d<float, access::read> mirror, texture2d<float, access::read> lamp,
                       texture2d<float, access::read> shaft, texture2d<float, access::read> far, texture2d<float> chain) {
  constexpr sampler smooth(filter::linear, address::clamp_to_edge, mip_filter::linear);
  float3 c = before;
  const bool solid = here < 900;
  LightNear near;
  if (solid && (l.glow > 0 || (l.wet > 0 && !body && flat > 0))) near = lightNear(place, uv, here);
  if (l.glow > 0 && solid) {
    const float4 e = lightTake(lamp, near);
    const float fade = exp(-.03f*here), room = pow(saturate(1.05f - max(c.r, max(c.g, c.b))), 1.5f); // Bright skin keeps its color.
    // The scenery has the light of its lamps painted in, a character has none of it. Black stays black.
    const float3 there = mix(c, float3(lightLuma(c)), body ? .4f : .35f)*e.rgb*fade*room*(body ? 1.4f : .4f);
    const float3 own = mix(c, float3(lightLuma(c)), .4f)*faint.rgb*exp(-.03f*reach)*room*1.4f;
    c += mix(there, own, faint.w);
    if (!body) c *= 1 - min(.45f*e.w/(.25f + e.w + lightLuma(e.rgb)), .4f)*fade*(1 - faint.w);
  }
  if (l.wet > 0 && solid && !body && flat > 0) {
    const float4 s = lightTake(surface, near);
    if (s.z > .01f) {
      const float4 r = lightTake(mirror, near);
      const float3 p = tracePlace(f, lightNdc(uv), here), v = normalize(p);
      const float water = lightPuddle(l, p), steep = 1 - saturate(-dot(v, float3(l.up)));
      const float fresnel = mix(.03f, .09f, water) + .9f*pow(steep, 4.5f);
      // The grain of the ground: dark places lie low and hold the water, light stones stand out of it.
      const float grain = lightLuma(before)/max(lightLuma(chain.sample(smooth, uv, level(3)).rgb), .003f);
      const float film = mix(.12f*smoothstep(1.f, .5f, grain), 1.f, water)*min(2*l.wet, 1.f);
      const float k = min(1.3f*fresnel*film, .8f)*s.z*flat*exp(-.04f*here)*r.a*(1 - faint.w);
      c = c*(1 - .7f*k) + r.rgb/max(r.a, 1e-3f)*k;
    }
  }
  if (l.haze > 0) {
    const float3 s = lightTake(shaft, lightNear(far, uv, min(reach, 45.f))).rgb;
    c = max(c + s*(s.g > 0 ? saturate(1.1f - c) : saturate(c*6)), c*.6f); // As one layer over the other, so nothing bright is washed out.
  }
  return (c - before)*share*l.trust;
}
[[fragment]] float4 light_apply(LightQuad in [[stage_in]], float4 color [[color(0)]], constant TraceFrame &f [[buffer(0)]], constant LightFrame &l [[buffer(1)]],
                                depth2d<float> depth [[texture(0)]], texture2d<uint> who [[texture(1)]], texture2d<float, access::read> place [[texture(2)]], texture2d<float, access::read> surface [[texture(3)]],
                                texture2d<float, access::read> mirror [[texture(4)]], texture2d<float, access::read> lamp [[texture(5)]], texture2d<float, access::read> shaft [[texture(6)]], texture2d<float, access::read> far [[texture(7)]],
                                texture2d<float> chain [[texture(8)]], const device float *shown [[buffer(6)]], depth2d<float, access::read> real [[texture(9)]], texture2d<uint, access::read> real_who [[texture(10)]],
                                texture2d<float, access::read> faint [[texture(11)]]) {
  constexpr sampler point(filter::nearest, address::clamp_to_edge);
  if (l.split && in.uv.x < .5f) discard_fragment();
  const float2 at = in.uv*l.size - .5f, part = fract(at);
  const float4 z = depth.gather(point, in.uv), weight = float4((1 - part.x)*part.y, part.x*part.y, part.x*(1 - part.y), (1 - part.x)*(1 - part.y));
  const float4 far_z = f.b/(z - f.a), distance = select(float4(1e3f), far_z, z < 1 && far_z < 400);
  const bool4 body = who.gather(point, in.uv) != 0;
  constexpr int2 corner[4] = {int2(0, 1), int2(1, 1), int2(1, 0), int2(0, 0)};
  int main = 0, other = 0;
  for (int i = 1; i < 4; ++i) if (weight[i] > weight[main]) main = i;
  float share = 0;
  for (int i = 0; i < 4; ++i) if (body[i] != body[main] || abs(distance[i] - distance[main]) > .05f*min(distance[i], distance[main]) + .05f) {
    if (share == 0 || abs(distance[i] - distance[main]) > abs(distance[other] - distance[main])) other = i;
    share += weight[i];
  }
  // Whether this very pixel lies flat, from its four depths: the coarse surface also reaches over the edge of a crate.
  float3 q[4];
  for (int i = 0; i < 4; ++i) q[i] = tracePlace(f, lightNdc((floor(at) + float2(corner[i]) + .5f)/l.size), distance[i]);
  const auto flat = [&](int i) { // Beside another thing they say nothing, then the coarse surface has to do.
    if (body[i ^ 1] != body[i] || body[3 - i] != body[i] || max(abs(distance[i ^ 1] - distance[i]), abs(distance[3 - i] - distance[i])) > .04f*distance[i]) return 1.f;
    return smoothstep(.90f, .97f, abs(dot(normalize(cross(q[i ^ 1] - q[i], q[3 - i] - q[i])), float3(l.up))));
  };
  const float3 before = f.linear ? color.rgb : lightLinear(color.rgb);
  float4 own = 0;
  float2 reach(distance[main], distance[other]);
  if (f.casters) {
    const uint2 p[2] = {uint2(clamp(floor(at) + float2(corner[main]), float2(0), l.size - 1)), uint2(clamp(floor(at) + float2(corner[other]), float2(0), l.size - 1))};
    for (int i = 0; i < 2; ++i) reach[i] = lightReach(f, min(reach[i], 45.f), p[i], shown, real, real_who);
    if (const uint w = real_who.read(p[0]).x; l.glow > 0 && lightFaint(w, shown) && shown[w] > 0) { // The coarse pixels around that show it.
      const int2 last = int2(faint.get_width(), faint.get_height()) - 1;
      float total = 0;
      for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) if (const float4 k = faint.read(uint2(clamp(int2(p[0]/2) + int2(x, y), int2(0), last))); k.w > 0) own += float4(k.rgb, 0), total += 1;
      if (total > 0) own = float4(own.rgb/total, shown[w]);
    }
  }
  float3 more = lightAdd(before, in.uv, distance[main], reach.x, own, body[main], flat(main), 1 - share, f, l, place, surface, mirror, lamp, shaft, far, chain);
  if (share > (l.ease > 1 ? .25f : .02f)) more += lightAdd(before, in.uv, distance[other], reach.y, own, body[other], flat(other), share, f, l, place, surface, mirror, lamp, shaft, far, chain);
  if (all(abs(more) < 2e-5f)) discard_fragment();
  if (f.linear) return float4(before + more, color.a);
  // Only what was added goes through the curve and back, the rest keeps its exact value.
  const float noise = fract(52.9829189f*fract(dot(in.clip.xy, float2(.06711056f, .00583715f)))) - .5f;
  return float4(saturate(color.rgb + lightCurve(before + more) - lightCurve(before) + noise/255), color.a);
}
