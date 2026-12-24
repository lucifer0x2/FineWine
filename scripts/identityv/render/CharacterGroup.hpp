// What the draws of a scene say about each other: which are outlines, and which belong to one figure. Only draws of this very
// scene count, and no majority decides, so that nobody who is hidden can change what holds for others. No Windows, no Metal.
#pragma once
#include <algorithm>
#include <cstdint>
#include <span>
#include <tuple>
#include <vector>

namespace dxmt::character {

struct Part {
  uint64_t shape = 0;   // Its index buffer, range and first vertex buffer.
  uint32_t figure = 0;  // The name of its upload of bones, 0 without one.
  uint8_t hides = 0;    // Faces that are left out: 0 none, 1 front, 2 back.
  bool outline = false; // The answer.
};

// An outline hides its front, and the same shape is there with its back hidden as well. Everything else is a body. A name under
// which the same thing is drawn twice is that of two people who share something, so it says nothing.
inline void group(std::span<Part> parts) {
  std::vector<uint64_t> bodies;
  std::vector<std::tuple<uint32_t, uint64_t, uint8_t>> names;
  for (auto &p : parts) {
    if (p.hides == 2) bodies.push_back(p.shape);
    if (p.figure) names.push_back({p.figure, p.shape, p.hides});
  }
  std::sort(bodies.begin(), bodies.end()), std::sort(names.begin(), names.end());
  std::vector<uint32_t> shared; // In order as well.
  for (size_t i = 1; i < names.size(); ++i) if (names[i] == names[i-1]) shared.push_back(std::get<0>(names[i]));
  for (auto &p : parts) {
    p.outline = p.hides == 1 && std::binary_search(bodies.begin(), bodies.end(), p.shape);
    if (std::binary_search(shared.begin(), shared.end(), p.figure)) p.figure = 0;
  }
}

} // namespace dxmt::character
