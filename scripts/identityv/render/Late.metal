// The late camera: where every pixel of the display comes from in the newest frame. All of it is compute, so that it runs
// beside the game's own passes and is done on time.
struct LateWarp {
  float4 there[3], back[3]; // Map of LateMath.hpp: pixel of the frame -> pixel of the display, and the way back.
  float2 size, scale;       // Of the field; pixels of the display per pixel of the field.
  float k, band;            // How many frames things move on by themselves; how wide the border stretches.
  uint2 tiles, blocks;
  uint moves, light;        // `motion` is there; the interface was blended in linear light.
  uint ease;                // 0: everything. 1: half the field in each direction. 2: also a plain filter and no soft edges.
};
constant uint lateTile = 8, lateBlock = 4;
constant float lateRim = 1.05f;

// Once per frame. The glow of a lamp is painted on what lies behind it, but it belongs to the lamp. So what lies close
// around a thing that is as bright as a picture can be goes with that thing. First the inverse distance of the nearest such
// thing in each tile, then in the tiles around.
constant float lateGlow = 4.3f; // Tiles.
kernel void idv_late_lamps(uint2 g [[thread_position_in_grid]], constant float3 &law [[buffer(0)]], depth2d<float> z [[texture(0)]],
                           texture2d<float, access::write> o [[texture(1)]], texture2d<float> color [[texture(3)]]) {
  constexpr sampler point(filter::nearest, address::clamp_to_edge);
  const uint2 size = uint2(z.get_width(), z.get_height());
  float lamp = 0;
  for (int i = 0; i < 16; ++i) {
    const uint2 q = min((g*lateTile + uint2(i % 4, i/4)*2 + 1)*uint(law.z), size - 1);
    const float3 l = color.sample(point, (float2(q) + .5f)/float2(size)).rgb;
    if (min(l.r, l.g) > .97f) lamp = max(lamp, (z.read(q) - law.x)/law.y);
  }
  o.write(float4(lamp), g);
}
kernel void idv_late_glow(uint2 g [[thread_position_in_grid]], texture2d<float> lamps [[texture(0)]], texture2d<float, access::write> o [[texture(1)]]) {
  const int2 last = int2(lamps.get_width(), lamps.get_height()) - 1;
  float lamp = 0;
  for (int y = -4; y <= 4; ++y) for (int x = -4; x <= 4; ++x)
    if (length(float2(x, y)) < lateGlow) lamp = max(lamp, lamps.read(uint2(clamp(int2(g) + int2(x, y), int2(0), last))).x);
  o.write(float4(lamp), g);
}

// Inverse distance of the nearest thing at or beside each pixel, so that the blended rim of a thing goes
// with the thing. Below 0 where something still nearer lies a pixel farther: a filtered read there would mix in its color.
kernel void idv_late_depth(uint2 g [[thread_position_in_grid]], constant float3 &law [[buffer(0)]],
                           depth2d<float> z [[texture(0)]], texture2d<float, access::write> o [[texture(1)]], texture2d<float> glow [[texture(2)]]) {
  int step = int(law.z);
  int2 last = int2(z.get_width(), z.get_height()) - 1, c = min(int2(g)*step + step/2, last);
  float own = 0, best = 0;
  for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x) {
    float v = (z.read(uint2(clamp(c + int2(x, y)*step, int2(0), last))) - law.x)/law.y;
    best = max(best, v);
    if (abs(x) < 2 && abs(y) < 2) own = max(own, v);
  }
  if (const float lamp = glow.read(g/lateTile).x; lamp > own*1.2f + 1e-6f) best = own = lamp;
  o.write(float4(best > own*lateRim + 1e-6f ? -max(own, 1e-7f) : own), g);
}
// What moves by itself, in pixels of the field: the motion of the same nearest thing.
kernel void idv_late_moves(uint2 g [[thread_position_in_grid]], constant float3 &law [[buffer(0)]],
                           depth2d<float> z [[texture(0)]], texture2d<float> motion [[texture(1)]], texture2d<float, access::write> o [[texture(2)]]) {
  int step = int(law.z);
  int2 last = int2(z.get_width(), z.get_height()) - 1, c = min(int2(g)*step + step/2, last), at = c;
  float best = -1;
  for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
    int2 q = clamp(c + int2(x, y)*step, int2(0), last);
    float v = (z.read(uint2(q)) - law.x)/law.y + (x || y ? 0.f : 1e-7f);
    if (v > best) best = v, at = q;
  }
  o.write(float4(motion.read(uint2(at)).xy/law.z, 0, 0), g);
}
// Where the nearest and the farthest pixel of each block are.
kernel void idv_late_blocks(uint2 g [[thread_position_in_grid]], texture2d<float> z [[texture(0)]],
                            texture2d<ushort, access::write> o [[texture(1)]]) {
  float hi = -1, lo = 1e9; uint2 a = 0, b = 0, last = uint2(z.get_width(), z.get_height()) - 1;
  for (uint y = 0; y < lateBlock; ++y) for (uint x = 0; x < lateBlock; ++x) {
    uint2 q = min(g*lateBlock + uint2(x, y), last);
    float v = abs(z.read(q).x);
    if (v > hi) { hi = v; a = q; }
    if (v < lo) { lo = v; b = q; }
  }
  o.write(ushort4(ushort2(a), ushort2(b)), g);
}

struct LateSource { texture2d<float> z, motion; };
// Where a source pixel lands on the display: x, y and its inverse distance there.
static float3 lateLand(float2 q, LateSource s, constant LateWarp &w, thread float &near) {
  uint2 i = uint2(clamp(q, float2(0), w.size - 1));
  near = abs(s.z.read(i).x);
  float4 v = float4(q, 1, near);
  float d = dot(w.there[2], v);
  float2 p = float2(dot(w.there[0], v), dot(w.there[1], v))/d;
  if (w.moves) p += w.k*s.motion.read(i).xy;
  return float3(p, near/d);
}

kernel void idv_late_clear(uint g [[thread_position_in_grid]], device uint *near [[buffer(1)]], device uint *far [[buffer(2)]]) {
  near[g] = 0; far[g] = ~0u;
}
// Forward: every block tells the tile it lands on how its nearest and its farthest pixel moved.
kernel void idv_late_splat(uint2 g [[thread_position_in_grid]], constant LateWarp &w [[buffer(0)]],
                           device atomic_uint *near [[buffer(1)]], device atomic_uint *far [[buffer(2)]],
                           texture2d<float> z [[texture(0)]], texture2d<float> motion [[texture(1)]], texture2d<ushort> b [[texture(2)]]) {
  uint4 at = uint4(b.read(g));
  uint id = g.y*w.blocks.x + g.x;
  LateSource s{z, motion};
  for (int i = 0; i < 2; ++i) {
    float2 q = float2(i ? at.zw : at.xy) + .5f;
    float d; float3 p = lateLand(q, s, w, d);
    int2 t = int2(floor(p.xy/float(lateTile)));
    if (any(t < 0) || any(t >= int2(w.tiles))) continue;
    uint key = p.z <= 0 ? 1 : 1 + uint(saturate((log2(p.z) + 18)/22)*4093), v = key << 20 | id, k = uint(t.y)*w.tiles.x + uint(t.x);
    if (i) atomic_fetch_min_explicit(&far[k], v, memory_order_relaxed); else atomic_fetch_max_explicit(&near[k], v, memory_order_relaxed);
  }
}
static float2 lateShift(uint found, bool farthest, LateSource s, constant LateWarp &w, texture2d<ushort> b) {
  uint i = found & 0xfffff;
  uint4 at = uint4(b.read(uint2(i % w.blocks.x, i/w.blocks.x)));
  float2 q = float2(farthest ? at.zw : at.xy) + .5f;
  float d; return lateLand(q, s, w, d).xy - q;
}
// The two motions a tile of the display may show: of the nearest and of the farthest thing around it.
kernel void idv_late_seeds(uint2 g [[thread_position_in_grid]], constant LateWarp &w [[buffer(0)]],
                           const device uint *near [[buffer(1)]], const device uint *far [[buffer(2)]],
                           texture2d<float> z [[texture(0)]], texture2d<float> motion [[texture(1)]], texture2d<ushort> b [[texture(2)]],
                           texture2d<float, access::write> o [[texture(3)]]) {
  uint hi = 0, lo = ~0u;
  for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
    int2 q = int2(g) + int2(x, y);
    if (any(q < 0) || any(q >= int2(w.tiles))) continue;
    uint i = uint(q.y)*w.tiles.x + uint(q.x);
    hi = max(hi, near[i]); lo = min(lo, far[i]);
  }
  float2 c = (float2(g) + .5f)*lateTile;
  float3 v = float3(c, 1);
  float2 d0 = c - float2(dot(w.back[0].xyz, v), dot(w.back[1].xyz, v))/dot(w.back[2].xyz, v), a = d0, f = d0;
  LateSource s{z, motion};
  if (hi) a = lateShift(hi, false, s, w, b);
  f = lo != ~0u ? lateShift(lo, true, s, w, b) : a;
  o.write(float4(a, f), g);
}

struct LateFound { float2 nearD, farD; float near, far; };
// Finds the source pixel that lands on p, starting from a guess of its motion. False: nothing lands there.
static bool lateSolve(float2 p, thread float2 &d, LateSource s, constant LateWarp &w, thread LateFound &t) {
  float2 q = p - d;
  for (int i = 0; i < 4; ++i) {
    float z; d = lateLand(q, s, w, z).xy - q;
    if (z > t.near) { t.near = z; t.nearD = d; }
    if (z < t.far) { t.far = z; t.farD = d; }
    float2 r = p - d - q; q += r;
    if (dot(r, r) < .36f) { d = p - q; return true; }
  }
  return false;
}
static bool lateFar(float2 q, float limit, texture2d<float> z, float2 size) {
  return abs(z.read(uint2(clamp(q, float2(0), size - 1))).x) < limit;
}
// For each pixel of the field: how far it has come (xy). zw is not 0 where nothing lands: the place was behind something
// and has to be made up from the background beside it, in this direction and this far.
kernel void idv_late_field(uint2 g [[thread_position_in_grid]], constant LateWarp &w [[buffer(0)]],
                           texture2d<float> z [[texture(0)]], texture2d<float> motion [[texture(1)]], texture2d<float> seed [[texture(3)]],
                           texture2d<float, access::write> o [[texture(4)]]) {
  const float2 at = float2(g) + .5f;
  // At the border the shift fades to zero: the edge stretches, nothing is invented.
  float3 v = float3(at, 1);
  float2 D = at - float2(dot(w.back[0].xyz, v), dot(w.back[1].xyz, v))/dot(w.back[2].xyz, v);
  float2 band = clamp(abs(D)*w.band, 1.f, w.size*.3f), room = select(w.size - at, at, D > 0);
  float2 p = at + (1 - saturate(room/band))*D, q, gone = 0;
  LateSource s{z, motion};
  float4 e = seed.read(min(uint2(clamp(p, float2(0), w.size - 1))/lateTile, w.tiles - 1));
  LateFound t{0, 0, -1, 1e9};
  float2 a = e.xy, f = e.zw;
  bool okA = lateSolve(p, a, s, w, t), one = all(abs(e.xy - e.zw) < .3f);
  q = p - a;
  if (!okA || !one) {
    bool okF = one ? false : lateSolve(p, f, s, w, t);
    if (!okA) q = p - f;
    if (!okA && !okF) {
      float2 qf = p - t.farD, seg = t.nearD - t.farD;
      float limit = sqrt(max(t.near, 1e-6f)*max(t.far, 1e-6f));
      q = qf;
      if (t.near > t.far*1.04f + 1e-6f && dot(seg, seg) > .5f) {
        // Uncovered. qf is where the background should be, but something stood in front. Walk to the rim of that thing.
        float lo = 0, hi = 1, fine = .4f/length(seg);
        for (int i = 0; i < 10 && hi - lo > fine; ++i) { float h = (lo + hi)/2; if (lateFar(qf - seg*h, limit, z, w.size)) hi = h; else lo = h; }
        float2 dir = normalize(seg);
        q = qf - seg*hi - dir;
        gone = dir*max(hi*length(seg), .25f);
      }
    }
  }
  o.write(float4(at - q, gone), g);
}
