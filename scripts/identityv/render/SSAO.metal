// Forward perspective Z. Use a common foreground disparity for the whole
// frame without assuming a near plane. Ignore a lone close particle. Probe
// the lower view where the player and nearby ground usually appear.
inline float idvForeground(depth2d<float, access::read> depth, int2 size) {
  float first = 0, second = 0;
  for (int y = 0; y < 3; ++y) {
    for (int x = 0; x < 3; ++x) {
      float2 uv(.3f + .2f * x, .55f + .15f * y);
      float z = depth.read(uint2(uv * float2(size)));
      float disparity = z > 0 && z < 1 ? 1.f - z : 0.f;
      second = max(second, min(first, disparity));
      first = max(first, disparity);
    }
  }
  return second;
}

[[fragment]] float4 idv_ssao(present_data input [[stage_in]],
                              depth2d<float, access::read> depth [[texture(0)]],
                              constant uint4 &settings [[buffer(0)]]) {
  if (settings.y && uint(input.position.x) < settings.z / 2) return float4(1);
  int2 size(depth.get_width(), depth.get_height());
  int2 p = clamp(int2(input.uv * float2(size)), int2(0), size - 1);
  float center = depth.read(uint2(p));
  if (!(center > 0 && center < 1)) return float4(1);
  float reference = idvForeground(depth, size);
  if (reference < 1e-5f) return float4(1);
  float proximity = (1.f - center) / reference;
  if (proximity <= .18f) return float4(1);
  float fade = smoothstep(.18f, .85f, proximity);
  // Fade the wide ring first. Continuous weights avoid stepping between
  // integer radii as the camera moves.
  float wide = smoothstep(.50f, .85f, proximity);
  float scale = 1.f / max(1.f - center, 1e-5f);
  const int2 directions[] = {{1,0}, {0,1}, {1,1}, {1,-1}};
  float total = 0;
  for (int2 dir : directions) {
    for (int radius = 1; radius <= 4; radius += 3) {
      if (radius == 4 && wide == 0) continue;
      int2 d = dir * radius;
      if (any(p-d < 0) || any(p+d < 0) || any(p-d >= size) || any(p+d >= size)) continue;
      float2 dz = (center - float2(depth.read(uint2(p-d)), depth.read(uint2(p+d)))) * scale;
      float2 horizon = clamp(dz * (radius == 1 ? 60.f : 20.f), -1.f, 1.f);
      float2 falloff = 1.f - smoothstep(.1f, .35f, abs(dz));
      float occlusion = saturate(horizon.x * falloff.x + horizon.y * falloff.y - .05f);
      total += occlusion * (radius == 1 ? 1.f : wide);
    }
  }
  return float4(1.f - min(.22f, total * .045f) * fade * (float(settings.x) * .01f));
}
