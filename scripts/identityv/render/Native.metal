#include <metal_integer>
// Adapted from FineWine 414fbec, tests/terrain/Terrain.metal, final lens pass.
// The input is already display-referred. Preserve the game's black and white
// points and mix only a fraction of the terrain curve back into the image.
inline float3 idvFit(float3 x) {
  return saturate(x * (2.51f*x + .03f) / (x * (2.43f*x + .59f) + .14f));
}

inline float3 idvNative(texture2d<float, access::sample> image, uint2 p,
                        float3 color, uint mode, bool linear) {
  if (mode != 1 && mode != 2) return color;
  bool detail = mode == 2;
  if (detail) {
    // Four adjacent samples, clamped at the border. Limit halos around text.
    uint2 end = uint2(image.get_width(), image.get_height()) - 1;
    uint2 left = uint2(max(p.x, 1u) - 1, p.y);
    uint2 up = uint2(p.x, max(p.y, 1u) - 1);
    float3 a = image.read(left).rgb;
    float3 b = image.read(min(p + uint2(1, 0), end)).rgb;
    float3 c = image.read(up).rgb;
    float3 d = image.read(min(p + uint2(0, 1), end)).rgb;
    float3 lo = min(min(a,b), min(c,d));
    float3 hi = max(max(a,b), max(c,d));
    float3 mask = 1.f - smoothstep(.08f, .35f, max(color,hi) - min(color,lo));
    float3 delta = color - .25f*(a+b+c+d);
    color = clamp(color + mask*.42f*delta, min(lo,color), max(hi,color));
  }

  float3 rgb = linear ? color : pow(color, 2.2f);
  float toe = detail ? .008f : .014f;
  float gain = 1.47f * (detail ? .72f : .73f);
  float3 black = idvFit(float3(toe));
  float3 white = idvFit(float3(gain + toe));
  float3 film = (idvFit(rgb*gain + toe) - black) / (white - black);
  float3 result = saturate(mix(rgb, film, detail ? .30f : .18f));
  return linear ? result : pow(result, 1.f/2.2f);
}
