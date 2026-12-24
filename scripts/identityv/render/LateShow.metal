// The late camera, second part: the frame as it is kept, and the picture for the display.
// The interface stands still: picture = finished frame + share * (scene seen from the late camera - scene of the frame).
// `share` is how much of the scene shines through the interface, kept in the back buffer's alpha while it is drawn.
struct LateKept { float4 back [[color(0)]]; float4 scene [[color(1)]]; };
fragment LateKept idv_late_keep(float4 at [[position]], float4 c [[color(0)]]) {
  return {float4(c.rgb, 1), float4(c.rgb, 1)}; // The first only writes alpha.
}

static float3 lateCode(float3 c) { c = saturate(c); return select(1.055f*pow(c, 1/2.4f) - .055f, c*12.92f, c < .0031308f); }
static float3 lateLight(float3 c) { return select(pow((c + .055f)/1.055f, 2.4f), c/12.92f, c <= .04045f); }

// After the interface: the scene with its share in one texture, and where no interface is near. The share does not show an
// interface that only adds light, so the colors have to be those of the scene too. Where such light has filled a color, or
// something has taken all of one, nobody can say what it would be over another scene: such a pixel stands still. (Not seen,
// and off for one refresh: a later draw has darkened a filled color again, or the scene was as bright as can be already.)
kernel void idv_late_share(uint2 g [[thread_position_in_grid]], constant uint &light [[buffer(0)]],
                           texture2d<float> scene [[texture(0)]], texture2d<float> back [[texture(1)]],
                           texture2d<float, access::write> mixed [[texture(2)]], texture2d<float, access::write> clean [[texture(3)]]) {
  int2 last = int2(back.get_width(), back.get_height()) - 1;
  const float4 whole = back.read(g);
  const float3 c = light & 1 ? lateCode(scene.read(g).rgb) : scene.read(g).rgb, seen = light & 2 ? lateCode(whole.rgb) : whole.rgb;
  const int3 code = int3(round(seen*255)), was = int3(round(c*255)); // As they lie in the back buffer.
  const bool full = any((code == 255 && was < 255) || (code == 0 && was > 0));
  bool same = true;
  for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x) {
    const uint2 q = uint2(clamp(int2(g) + int2(x, y), int2(0), last));
    const float4 b = back.read(q);
    same = same && b.a > .999f && all(abs((light == 1 ? lateLight(b.rgb) : light == 2 ? lateCode(b.rgb) : b.rgb) - scene.read(q).rgb) < .003f);
  }
  mixed.write(float4(c, full ? 0 : whole.a), g);
  clean.write(float4(same), g);
}

// Catmull-Rom in five reads: a plain bilinear read would make every late picture softer than the real ones.
static float3 lateSharp(texture2d<float> t, float2 p, float2 size) {
  constexpr sampler s(filter::linear, address::clamp_to_edge);
  float2 c = floor(p - .5f) + .5f, f = p - c, f2 = f*f, f3 = f2*f;
  float2 w0 = -.5f*f3 + f2 - .5f*f, w1 = 1.5f*f3 - 2.5f*f2 + 1, w3 = .5f*f3 - .5f*f2, w2 = 1 - w0 - w1 - w3, w12 = w1 + w2;
  float2 e = 1/size, a = (c - 1)*e, b = (c + w2/w12)*e, d = (c + 2)*e;
  float3 o = t.sample(s, b).rgb*(w12.x*w12.y) + t.sample(s, float2(a.x, b.y)).rgb*(w0.x*w12.y) + t.sample(s, float2(d.x, b.y)).rgb*(w3.x*w12.y) +
             t.sample(s, float2(b.x, a.y)).rgb*(w12.x*w0.y) + t.sample(s, float2(b.x, d.y)).rgb*(w12.x*w3.y);
  return saturate(o/(w12.x*w12.y + (w0.x + w3.x)*w12.y + w12.x*(w0.y + w3.y)));
}

struct LateFrame { texture2d<float> shown, mixed, clean, z; float2 out, low, size; bool plain; };
// The scene without the interface at a pixel of the display. Where no interface is near, that is the finished frame itself,
// as sharp as MetalFX made it. Beside and behind the interface it comes from the small picture.
static float3 lateScene(float2 q, LateFrame f, bool filtered) {
  constexpr sampler point(filter::nearest, address::clamp_to_edge);
  float2 uv = q/f.out;
  if (f.clean.sample(point, uv).r < .5f) return lateSharp(f.mixed, uv*f.low, f.low);
  if (filtered && f.z.read(uint2(clamp(uv*f.size, float2(0), f.size - 1))).x < 0) filtered = false;
  if (filtered && f.plain) {
    constexpr sampler bi(filter::linear, address::clamp_to_edge);
    return f.shown.sample(bi, uv).rgb;
  }
  return filtered ? lateSharp(f.shown, q, f.out) : f.shown.read(uint2(clamp(q, float2(0), f.out - 1))).rgb;
}
// What a turn uncovers: the background beside the thing that stood there. Its rim lies in steps of a pixel of the field, so
// the samples are spread along it too, or each step would show as one of the strip.
constant float lateDeep = 12, lateWide = 16; // Pixels of the field.
static float3 lateFill(float2 q, float2 gone, float2 scale, LateFrame f, int step = 1) {
  constexpr sampler bi(filter::linear, address::clamp_to_edge), point(filter::nearest, address::clamp_to_edge);
  const float2 from = q/scale, dir = normalize(gone), side = float2(-dir.y, dir.x);
  const float limit = abs(f.z.read(uint2(clamp(from, float2(0), f.size - 1))).x)*1.2f + 1e-6f;
  float4 sum = 0;
  for (int i = 0; i < 4; i += step) {
    const float2 at = from - dir*lateDeep*(.08f + .26f*i) + side*lateWide*(fract(i*.618f + .31f) - .5f);
    if (!lateFar(at, limit, f.z, f.size)) continue;
    const float2 u = at/f.size;
    const float3 v = f.clean.sample(point, u).r < .5f ? f.mixed.sample(bi, u).rgb : f.shown.sample(bi, u).rgb;
    sum += float4(v, 1)*(1 - .17f*i);
  }
  return sum.w > 0 ? sum.rgb/sum.w : lateScene(q, f, false);
}

static float3 lateLook(float2 p, float4 way, float2 scale, LateFrame f) {
  const float2 q = p - way.xy*scale;
  return any(way.zw != 0) ? lateFill(q, way.zw, scale, f) : lateScene(q, f, true);
}

// While a window changes its size, a finished frame and the display's picture differ for a moment.
kernel void idv_late_fit(uint2 g [[thread_position_in_grid]], texture2d<float> shown [[texture(0)]], texture2d<float, access::write> out [[texture(1)]]) {
  constexpr sampler bi(filter::linear, address::clamp_to_edge);
  out.write(float4(shown.sample(bi, (float2(g) + .5f)/float2(out.get_width(), out.get_height())).rgb, 1), g);
}

kernel void idv_late_show(uint2 g [[thread_position_in_grid]], constant LateWarp &w [[buffer(0)]],
                          texture2d<float> shown [[texture(0)]], texture2d<float> mixed [[texture(1)]], texture2d<float> clean [[texture(2)]],
                          texture2d<float> z [[texture(3)]], texture2d<float> field [[texture(4)]], texture2d<float, access::write> out [[texture(5)]]) {
  constexpr sampler bi(filter::linear, address::clamp_to_edge), point(filter::nearest, address::clamp_to_edge);
  const LateFrame f{shown, mixed, clean, z, float2(shown.get_width(), shown.get_height()), float2(mixed.get_width(), mixed.get_height()), w.size, w.ease > 1};
  const float2 p = float2(g) + .5f, uv = p/f.out, at = uv*w.size;
  const float3 now = shown.read(g).rgb;
  const float share = mixed.sample(bi, uv).a;
  const float4 n = field.read(uint2(at)), l = field.sample(bi, uv);
  const bool even = all(n.zw == 0) && all(l.zw == 0) && all(abs(l.xy - n.xy) < .6f);
  if (share < .002f || (even && all(abs(l.xy*w.scale) < .02f))) { out.write(float4(now, 1), g); return; }
  float3 c = even ? lateScene(p - l.xy*w.scale, f, true) : lateLook(p, n, w.scale, f);
  if (!even && w.ease < 2) { // The edge of a thing: a part of what lies beside it, or the steps of the depth would show.
    float4 other = n;
    float part = 0;
    for (int i = 0; i < 4; ++i) {
      const float2 o = float2(i & 1 ? .4f : -.4f, i & 2 ? .4f : -.4f);
      const float4 m = field.read(uint2(clamp(at + o.xy + o.yx*float2(.3f, -.3f), float2(0), w.size - 1)));
      if (any(abs(m.xy - n.xy) > 1.5f) || any(m.zw != 0) != any(n.zw != 0)) other = m, part += .25f;
    }
    if (part > 0) c = mix(c, any(other.zw != 0) ? lateFill(p - other.xy*w.scale, other.zw, w.scale, f, 2) : lateScene(p - other.xy*w.scale, f, false), part);
  }
  if (share < .998f || clean.sample(point, uv).r < .5f) {
    const float3 was = lateScene(p, f, false);
    c = w.light ? lateCode(lateLight(now) + share*(lateLight(c) - lateLight(was))) : saturate(now + share*(c - was));
  }
  out.write(float4(c, 1), g);
}
