// Sums of what the check of a camera finds. No Windows, no Metal.
#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>

namespace dxmt::camera {

// What the GPU writes for every point and case: the relative error of the distance, or a code below 0, and how far the
// point moved in pixels.
struct Point { float error, shift; };
constexpr float NoSurface = -1, OffScreen = -2, Hidden = -3;

// Errors in classes by their exponent and the first three bits after it, so a median needs neither a list nor a logarithm.
struct Tally {
  std::array<uint32_t, 256> classes{};
  uint64_t points = 0, close = 0, hidden = 0, off = 0;

  void add(float error) {
    if (error < 0) {
      hidden += error == Hidden;
      off += error == OffScreen;
      return;
    }
    ++points;
    close += error < .01f;
    ++classes[index(error)];
  }
  static constexpr uint32_t base = (127-24) << 3; // Class 0 is everything below 2^-24.
  static unsigned index(float v) { return v < 0x1p-24f ? 0 : std::min(std::bit_cast<uint32_t>(v) >> 20, base+255) - base; }
  static double value(unsigned i) { return i ? std::bit_cast<float>((i+base) << 20 | 1u << 19) : 0; }
  void add(const Tally &t) {
    for (size_t i = 0; i < classes.size(); ++i) classes[i] += t.classes[i];
    points += t.points, close += t.close, hidden += t.hidden, off += t.off;
  }
  double median() const {
    uint64_t sum = 0;
    for (size_t i = 0; i < classes.size(); ++i)
      if ((sum += classes[i])*2 > points) return value(unsigned(i));
    return 1;
  }
  double share(uint64_t n) const { return points+hidden ? 100.*double(n)/double(points+hidden) : 0; }
  double within() const { return points ? 100.*double(close)/double(points) : 0; }
};

} // namespace dxmt::camera
