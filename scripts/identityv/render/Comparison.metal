// Same source coordinates and neighborhood on both sides of the wipe.
// The mask tapers near high-contrast edges, including text in the composite.
inline float3 idvCross(texture2d<float, access::sample> image, uint2 p, uint radius,
                       thread float3 &lo, thread float3 &hi) {
  uint2 end = uint2(image.get_width(), image.get_height()) - 1;
  uint2 dx(radius, 0), dy(0, radius);
  float3 a = image.read(max(p, dx) - dx).rgb;
  float3 b = image.read(min(p + dx, end)).rgb;
  float3 c = image.read(max(p, dy) - dy).rgb;
  float3 d = image.read(min(p + dy, end)).rgb;
  lo = min(lo, min(min(a,b), min(c,d)));
  hi = max(hi, max(max(a,b), max(c,d)));
  return .25f * (a+b+c+d);
}

inline float3 idvDetail(texture2d<float, access::sample> image, uint2 p, float3 color,
                        float sharp, float contrast) {
  float3 lo = color, hi = color;
  float3 nearMean = idvCross(image, p, 1, lo, hi);
  float3 farMean = idvCross(image, p, 3, lo, hi);
  float3 range = hi - lo;
  float mask = 1.f - smoothstep(.12f, .38f, max(range.r, max(range.g, range.b)));
  float3 delta = sharp * (color - nearMean) + contrast * (color - farMean);
  return clamp(color + mask * clamp(delta, -.038f, .038f), lo, hi);
}

inline float3 idvGrade(float3 color, bool linear) {
  float3 rgb = linear ? color : pow(color, 2.2f);
  const float toe = .014f, gain = 1.08f;
  float3 black = idvFit(float3(toe));
  float3 film = (idvFit(rgb * gain + toe) - black) / (idvFit(float3(gain + toe)) - black);
  float3 result = saturate(mix(rgb, film, .48f));
  return linear ? result : pow(result, 1.f / 2.2f);
}

// Keep the old grade and enhance luminance at three scales. Work in a
// display-like range so that dark fabric gets a comparable contrast budget.
inline float3 idvTexture(texture2d<float> image, uint2 p, float3 color, bool linear, uint scale) {
  float3 lo = color, hi = color;
  float3 near = idvCross(image, p, 1, lo, hi);
  float3 mid = idvCross(image, p, 3 * scale, lo, hi);
  float3 midRange = hi - lo;
  float3 wide = idvCross(image, p, 8 * scale, lo, hi);
  float3 range = hi - lo;
  float3 base = idvGrade(color, linear);
  if (linear) {
    midRange = sqrt(midRange);
    range = sqrt(range);
    color = sqrt(color);
    near = sqrt(near);
    mid = sqrt(mid);
    wide = sqrt(wide);
    base = sqrt(base);
  }
  // Fade the broad band separately so distant high contrast edges do
  // not suppress fine texture. Leave hard lettering at the original grade.
  float mask = 1.f - smoothstep(.15f, .40f, max(midRange.r, max(midRange.g, midRange.b)));
  float broad = 1.f - smoothstep(.16f, .42f, max(range.r, max(range.g, range.b)));
  constexpr float3 luma(.2126f, .7152f, .0722f);
  float high = dot(color - near, luma);
  float contrast = dot(color - mid, luma) * .65f + dot(color - wide, luma) * (.46f * broad);
  float signal = .82f * high + contrast;
  float delta = .085f * signal / (.085f + abs(signal));
  delta *= smoothstep(.003f, .015f, abs(signal));
  float y = dot(base, luma);
  float floor = min(base.r, min(base.g, base.b));
  float ceiling = max(base.r, max(base.g, base.b));
  // Limit overshoot near black and white and temper already saturated colors.
  float room = min(floor, 1.f - ceiling);
  float vibrance = .24f * (1.f - smoothstep(.12f, .55f, ceiling - floor));
  float3 change = delta + (base - y) * vibrance;
  float3 result = base + mask * clamp(change, -.65f * room, .65f * room);
  return linear ? result * result : result;
}

inline float3 idvCompare(texture2d<float, access::sample> image, uint2 p, float3 color,
                         uint state, bool linear) {
  if (state <= 2) return idvNative(image, p, color, state, linear);
  // Bits 18 and 17 are private presenter flags for Detail and spatial scale.
  bool detail = (state & 0x40000u) != 0;
  uint scale = (state & 0x20000u) ? 2 : 1;
  if (detail && (state & 255) == 2) state &= ~0x60000u;
  uint mode = state & 255, strength = (state >> 8) & 255, split = (state >> 16) & 255;
  if ((state >> 24) != 2 || mode < 1 || mode > 2 || !strength || strength > 100 ||
      split > 1 || (split && p.x < image.get_width() / 2)) return color;
  float3 target = mode == 1 ? idvNative(image, p, color, 1, linear)
                            : detail ? idvTexture(image, p, color, linear, scale)
                            : idvGrade(idvDetail(image, p, color, .68f, .26f), linear);
  return mix(color, target, float(strength) * .01f);
}
