// What every file that traces the scene shares (scene_tracer.h), and the steps that turn characters into triangles
// (scene_bodies.c). Places are in metres, in the directions of the game's world, seen from the camera, so a far place loses
// no precision.
//   trace_seen     draws the characters once more: which pixels have their depth, and how many of each caster
//   trace_unseen   and how many pixels of each the picture does not show, because of scenery or because they were left out
//   trace_edges    how far each stands out in the color. Fog and smoke are in the color only, so the depth cannot tell
//   trace_middle   where each of them is, for those that belong to one figure
//   trace_share    how much of each caster can be seen
//   trace_place    the triangles. A caster of which nothing can be seen has none
#include <metal_raytracing>

struct TraceFrame { // fw_tracer_constants in scene_tracer.h
  packed_float3 right; float a;
  packed_float3 up; float b;
  packed_float3 forward; float unit; // Metres in a unit of the game.
  packed_float3 sun; float softness;
  uint casters, triangles, scenery, linear; // `scenery`: how many structures. `linear`: the picture is an sRGB view.
};
// The positions belong to the indices `base` to `base + vertices - 1`, `first` is its first corner among all.
struct TraceCaster { const device packed_float4 *clip; const device ushort *index; uint first, bytes, base, vertices; };

inline float3 tracePlace(constant TraceFrame &f, float2 ndc, float distance) {
  return distance*(float3(f.forward) + ndc.x*float3(f.right) + ndc.y*float3(f.up));
}
inline float traceDistance(constant TraceFrame &f, float z) { return f.b/(z - f.a); }
// Whether something stands there: the sky has no place, and a camera without a far end would put it at infinity.
inline bool traceSeen(constant TraceFrame &f, float z) { return z > 0 && z < 1 && abs(z - f.a) > 1e-9f && traceDistance(f, z) > 0 && traceDistance(f, z) < 1e4f; }

// Only where traceSeen() is true.
inline float3 traceRead(depth2d<float, access::read> depth, constant TraceFrame &f, int2 p, float2 size) {
  const float2 ndc = (float2(p) + .5f)/size*float2(2, -2) + float2(-1, 1);
  return tracePlace(f, ndc, traceDistance(f, depth.read(uint2(p))));
}
// The way from `at` to a neighbour, w is 0 without one.
inline float4 traceStep(depth2d<float, access::read> depth, constant TraceFrame &f, int2 p, float2 size, float3 at) {
  if (any(p < 0) || any(p >= int2(size)) || !traceSeen(f, depth.read(uint2(p)))) return float4(0);
  return float4(traceRead(depth, f, p, size) - at, 1);
}
// The normal of the triangle that the pixel shows. Across an edge the side with the smaller step counts. With a larger `reach`
// in pixels it is that of the surroundings. 0 where none can be made: a line one pixel wide in front of the sky.
inline float3 traceNormal(depth2d<float, access::read> depth, constant TraceFrame &f, int2 p, float2 size, float3 at, int reach = 1) {
  const float4 l = traceStep(depth, f, p - int2(reach, 0), size, at), r = traceStep(depth, f, p + int2(reach, 0), size, at);
  const float4 u = traceStep(depth, f, p - int2(0, reach), size, at), d = traceStep(depth, f, p + int2(0, reach), size, at);
  const float3 x = l.w > 0 && (r.w == 0 || dot(l.xyz, l.xyz) < dot(r.xyz, r.xyz)) ? -l.xyz : r.xyz;
  const float3 y = u.w > 0 && (d.w == 0 || dot(u.xyz, u.xyz) < dot(d.xyz, d.xyz)) ? -u.xyz : d.xyz;
  const float3 n = cross(y, x);
  const float size2 = dot(n, n);
  if (!(size2 > 1e-24f && size2 < 1e12f)) return float3(0);
  return (dot(n, at) > 0 ? -n : n)*rsqrt(size2);
}
inline float2 traceDisk(uint i, uint count) { // Even over the disk for all of them, and for every sixteenth.
  const float r = sqrt((i + .5f)/count), t = i*2.3999632f;
  return r*float2(cos(t), sin(t));
}

// Numbers only, also where the compiler takes for granted that all are.
inline bool traceNumbers(float4 v) { return all((as_type<uint4>(v) & 0x7f800000u) != 0x7f800000u); }

// The positions of a triangle. False if one of its indices is none of those that were captured: the game may have written
// into its index buffer since its draw, and what lies elsewhere in memory is nobody's corner.
template<class Caster>
inline bool traceTriangle(Caster c, uint triangle, thread float4 (&clip)[3]) {
  for (uint k = 0; k < 3; ++k) {
    const uint i = 3*triangle + k, index = c.bytes == 0 ? i : c.bytes == 2 ? c.index[i] : uint(c.index[2*i]) | uint(c.index[2*i+1]) << 16;
    if (index - c.base >= c.vertices) return false;
    clip[k] = float4(c.clip[index - c.base]);
    if (!traceNumbers(clip[k])) return false;
  }
  return true;
}

// What is counted for each caster, all from 0 on. `jump` is in sixteenths of a level of color.
struct TraceCount { atomic_uint seen, unseen, jump, edges, nearer, noise[2], quiet[2], high[2], low[2]; };
struct TraceKept { float share, clear, sun; }; // Of the last frame and of this one. `sun`: the part of its shadow that is ours.
struct TraceSome { uint figure, last, drawn, name; }; // `last`: its place in the last frame. `name`: its value in `who`.
inline uint traceCaster(uint who) { return (who - 1) & 127; } // Bodies are 1 to 127, outlines 129 to 255.

// The first rays of a process, see warm_up() in scene_tracer.c. Nobody reads what they find.
[[kernel]] void trace_warm(uint i [[thread_position_in_grid]], raytracing::primitive_acceleration_structure one [[buffer(0)]],
                           raytracing::instance_acceleration_structure all [[buffer(1)]], device float *out [[buffer(2)]]) {
  const raytracing::ray ray(float3(.01f*i, .01f*i, 0), float3(0, 0, 1));
  raytracing::intersector<raytracing::triangle_data> a;
  raytracing::intersector<raytracing::triangle_data, raytracing::instancing> b;
  out[i] = a.intersect(ray, one).distance + b.intersect(ray, all).distance;
}

struct TraceMark { float4 clip [[position]]; };
[[vertex]] TraceMark trace_mark(uint corner [[vertex_id]], constant TraceCaster &c [[buffer(0)]]) {
  float4 clip[3];
  return {traceTriangle(c, corner/3, clip) ? clip[corner%3] : float4(0, 0, 0, 1)}; // Three equal corners are no triangle.
}
// Whether the picture shows exactly this spot: the same depth, but for one step of a
// depth buffer with 24 bits, which is the rounding of the same triangle drawn twice. A step is 0.1 mm at 14 metres with a near
// plane at 10 cm, and 1.2 mm with one at 1 cm.
constant float traceExact = 1/16777216.f;
inline bool traceShown(float z, float depth) { return abs(z - depth) <= traceExact; }
[[fragment]] uint trace_seen(TraceMark in [[stage_in]], depth2d<float, access::read> depth [[texture(0)]],
                             constant uint &name [[buffer(0)]], device TraceCount *count [[buffer(1)]]) {
  if (!traceShown(in.clip.z, depth.read(uint2(in.clip.xy)))) discard_fragment();
  else atomic_fetch_add_explicit(&count[traceCaster(name)].seen, 1, memory_order_relaxed);
  return name;
}
// Behind scenery, or in front of what the picture shows: then it was left out, as a figure that dissolves. What lies behind
// a character, its own back too, says nothing.
[[fragment]] void trace_unseen(TraceMark in [[stage_in]], depth2d<float, access::read> depth [[texture(0)]], texture2d<uint, access::read> who [[texture(1)]],
                               constant uint &name [[buffer(0)]], device TraceCount *count [[buffer(1)]]) {
  const uint2 p = uint2(in.clip.xy);
  const float there = depth.read(p);
  if (!traceShown(in.clip.z, there) && (in.clip.z < there || who.read(p).x == 0)) atomic_fetch_add_explicit(&count[traceCaster(name)].unseen, 1, memory_order_relaxed);
}

// The color of a pixel of the depth, in levels from 0 to 255 as the screen gets them.
inline float3 traceLevels(texture2d<float, access::read> color, constant TraceFrame &f, int2 p, float2 size) {
  const float3 c = saturate(color.read(uint2((float2(p) + .5f)/size*float2(color.get_width(), color.get_height()))).rgb);
  return 255*(f.linear ? select(1.055f*pow(c, 1/2.4f) - .055f, 12.92f*c, c < .0031308f) : c);
}
// By how much the color jumps behind a pixel, in sixteenths of a level: the larger one of what the next two or three show, because
// the first may be the dark line around a figure. `deep` is two pixels before `in`, `far` two behind `out`. The gradient on
// both sides is taken off, or the glow of a lamp in the fog would count.
inline uint traceJump(float3 deep, float3 in, float3 line, float3 out, float3 far) {
  const float3 slope = (in - deep + far - out)/4, jump = max(abs(line - in - 2*slope), abs(out - in - 3*slope));
  return uint(16*min(24.f, max(jump.x, max(jump.y, jump.z))));
}
// Every pixel of a caster at its own edge: the jump there, and the same a few pixels further out and further in, where there is no
// edge. An edge belongs to what is nearer to the eye, so one with something nearer says nothing about this caster.
[[kernel]] void trace_edges(uint2 pixel [[thread_position_in_grid]], constant TraceFrame &f [[buffer(0)]], device TraceCount *count [[buffer(2)]],
                            depth2d<float, access::read> depth [[texture(0)]], texture2d<uint, access::read> who [[texture(1)]],
                            texture2d<float, access::read> color [[texture(2)]]) {
  const uint me = who.read(pixel).x;
  if (me == 0) return;
  const int2 at = int2(pixel), end = int2(depth.get_width(), depth.get_height());
  const float2 size = float2(end);
  const float distance = traceDistance(f, depth.read(pixel));
  device TraceCount &n = count[traceCaster(me)];
  const auto level = [&](int2 p) { return traceLevels(color, f, p, size); };
  const auto mine = [&](int2 p) { return all(p >= 0) && all(p < end) && who.read(uint2(p)).x == me; };
  const auto behind = [&](int2 p) { // Neither this caster nor something nearer.
    if (any(p < 0) || any(p >= end) || who.read(uint2(p)).x == me) return false;
    const float z = depth.read(uint2(p));
    return !traceSeen(f, z) || traceDistance(f, z) >= distance - .3f;
  };
  for (int k = 0; k < 4; ++k) {
    const int2 way = k == 0 ? int2(1, 0) : k == 1 ? int2(-1, 0) : k == 2 ? int2(0, 1) : int2(0, -1), out = at + 2*way;
    if (any(out < 0) || any(out >= end) || mine(at + way) || mine(out)) continue;
    if (!behind(out)) { atomic_fetch_add_explicit(&n.nearer, 1, memory_order_relaxed); continue; }
    const float3 in = level(mine(at - way) ? at - way : at), outside = level(out);
    const float3 deep = mine(at - way) && mine(at - 3*way) ? level(at - 3*way) : in, far = behind(at + 4*way) ? level(at + 4*way) : outside;
    const float3 line = behind(at + way) ? level(at + way) : outside;
    atomic_fetch_add_explicit(&n.jump, traceJump(deep, in, line, outside, far), memory_order_relaxed);
    atomic_fetch_add_explicit(&n.edges, 1, memory_order_relaxed);
    if (behind(at + 4*way) && behind(at + 6*way) && behind(at + 9*way) && behind(at + 11*way)) {
      atomic_fetch_add_explicit(&n.noise[0], traceJump(far, level(at + 6*way), level(at + 8*way), level(at + 9*way), level(at + 11*way)), memory_order_relaxed);
      atomic_fetch_add_explicit(&n.quiet[0], 1, memory_order_relaxed);
    }
    if (mine(at - way) && mine(at - 3*way) && mine(at - 6*way) && mine(at - 8*way)) {
      atomic_fetch_add_explicit(&n.noise[1], traceJump(in, deep, level(at - 5*way), level(at - 6*way), level(at - 8*way)), memory_order_relaxed);
      atomic_fetch_add_explicit(&n.quiet[1], 1, memory_order_relaxed);
    }
  }
}

inline uint traceOwner(constant TraceFrame &f, constant TraceCaster *casters, uint corner) { // The last that begins before it.
  uint low = 0, high = f.casters;
  while (high - low > 1) {
    const uint middle = (low + high)/2;
    if (casters[middle].first <= corner) low = middle; else high = middle;
  }
  return low;
}
inline float3 traceCorner(constant TraceFrame &f, float4 clip) { return f.unit*(clip.w*float3(f.forward) + clip.x*float3(f.right) + clip.y*float3(f.up)); }

// How far each caster reaches along the two level axes, in millimetres from a billion on, so that 0 is nothing.
[[kernel]] void trace_middle(uint t [[thread_position_in_grid]], constant TraceFrame &f [[buffer(0)]], constant TraceCaster *casters [[buffer(1)]],
                             device TraceCount *count [[buffer(2)]], constant TraceSome *some [[buffer(3)]], constant uint &up [[buffer(7)]]) {
  const uint d = traceOwner(f, casters, 3*t);
  float4 clip[3];
  if (some[d].figure == 0 || !traceTriangle(casters[d], t - casters[d].first/3, clip)) return;
  for (uint k = 0; k < 2; ++k) {
    const uint axis = k < up ? k : k + 1;
    const float3 at = float3(traceCorner(f, clip[0])[axis], traceCorner(f, clip[1])[axis], traceCorner(f, clip[2])[axis]);
    const float high = max(at.x, max(at.y, at.z)), low = min(at.x, min(at.y, at.z));
    atomic_fetch_max_explicit(&count[d].high[k], uint(1000000000 + int(1000*clamp(high, -9e5f, 9e5f))), memory_order_relaxed);
    atomic_fetch_max_explicit(&count[d].low[k], uint(1000000000 - int(1000*clamp(low, -9e5f, 9e5f))), memory_order_relaxed);
  }
}
// Whether both are parts of one figure: they have one name, and their middles are within a metre of each other, seen from above.
inline bool traceSame(device TraceCount *count, constant TraceSome *some, uint a, uint b) {
  if (a == b) return true;
  if (some[a].figure == 0 || some[a].figure != some[b].figure) return false;
  float2 way;
  for (uint k = 0; k < 2; ++k) {
    uint4 v(atomic_load_explicit(&count[a].high[k], memory_order_relaxed), atomic_load_explicit(&count[a].low[k], memory_order_relaxed),
            atomic_load_explicit(&count[b].high[k], memory_order_relaxed), atomic_load_explicit(&count[b].low[k], memory_order_relaxed));
    if (any(v == 0)) return false;
    way[k] = .0005f*float(int(v.x - v.y) - int(v.z - v.w));
  }
  return length(way) <= 1;
}

// The grain of a film lies over the whole picture, so it is no more than the least that the color jumps by anywhere on or beside
// a caster where there is no edge, and it is taken off.
//
// How much of a caster can be seen: its pixels in the picture, and whether they stand out in the color at all. Nothing is lent
// by place alone: two figures on both sides of a wall are closer than an arm is long. A closed body has two faces for every
// pixel that is not shown. A few pixels at the edge of the picture give less. Below two levels of color nobody sees anything, from
// six on it counts whole, as does what has no edge in the picture. It falls at once, and rises by `rise` in a frame at most.
[[kernel]] void trace_share(uint d [[thread_position_in_grid]], constant TraceFrame &f [[buffer(0)]], device TraceCount *count [[buffer(2)]],
                            constant TraceSome *some [[buffer(3)]], device TraceKept *kept [[buffer(4)]], const device TraceKept *before [[buffer(5)]],
                            device float *shown [[buffer(6)]], constant float &rise [[buffer(7)]]) {
  float seen = 0, unseen = 0, jump = 0, edges = 0, nearer = 0, grain = 24;
  for (uint i = 0; i < f.casters; ++i) {
    for (uint k = 0; k < 2; ++k) {
      const float quiet = atomic_load_explicit(&count[i].quiet[k], memory_order_relaxed);
      if (quiet >= 64) grain = min(grain, atomic_load_explicit(&count[i].noise[k], memory_order_relaxed)/(16*quiet));
    }
    if (!traceSame(count, some, d, i)) continue;
    seen += atomic_load_explicit(&count[i].seen, memory_order_relaxed), unseen += atomic_load_explicit(&count[i].unseen, memory_order_relaxed);
    jump += atomic_load_explicit(&count[i].jump, memory_order_relaxed), edges += atomic_load_explicit(&count[i].edges, memory_order_relaxed);
    nearer += atomic_load_explicit(&count[i].nearer, memory_order_relaxed);
  }
  if (grain == 24) grain = 0; // Nobody knows.
  const float clear = edges > 0 ? saturate((jump/(16*edges) - grain - 2)/4) : nearer > 0 ? 0.f : 1.f;
  const float share = seen > 0 ? seen/(seen + .5f*unseen)*min(1.f, seen/40)*clear : 0.f, ours = some[d].drawn ? 0 : 1;
  const bool known = some[d].last < 128;
  const TraceKept old = known ? before[some[d].last] : TraceKept{0, 0, ours};
  kept[d] = {min(share, old.share + rise), min(seen > 0 ? clear : 0.f, old.clear + rise), clamp(ours, old.sun - rise, old.sun + rise)};
  shown[some[d].name] = kept[d].clear;
}
[[kernel]] void trace_place(uint t [[thread_position_in_grid]], constant TraceFrame &f [[buffer(0)]],
                            constant TraceCaster *casters [[buffer(1)]], const device TraceKept *kept [[buffer(4)]],
                            device packed_float3 *out [[buffer(5)]], device float *share [[buffer(6)]], device float *sun [[buffer(7)]]) {
  const uint d = traceOwner(f, casters, 3*t);
  float4 clip[3];
  const bool there = kept[d].share > 0 && traceTriangle(casters[d], t - casters[d].first/3, clip);
  for (uint k = 0; k < 3; ++k) out[3*t+k] = there ? traceCorner(f, clip[k]) : float3(0, -1e4f, 0); // Three equal corners are never hit.
  share[t] = kept[d].share, sun[t] = kept[d].share*kept[d].sun;
}
