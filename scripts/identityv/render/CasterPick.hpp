// Which parts of the characters are traced when there are more than the tracer takes, and what they are called from frame to
// frame. No Windows, no Metal, so tests/check-identityv-sun.py can run it.
#pragma once
#include <cstdint>
#include <span>
#include <vector>

namespace dxmt {

// `corners` that are drawn to find out what is visible, outlines too, and the most of them that one part may have.
struct CasterLimits { uint32_t casters, triangles, corners, each; };

// Places in `parts`. Those that were in the last picture come first, bodies and then outlines, so that nobody who is hidden
// takes the place of somebody who is not. One that does not fit is left out, and smaller ones behind it are not. One that is
// drawn with a depth bias is left out too: its depth is not that of its triangles, so nobody could say whether it is seen.
template<class Part>
std::vector<uint16_t> pickCasters(std::span<const Part> parts, CasterLimits left) {
  std::vector<uint16_t> out;
  for (int turn = 0; turn < 4; ++turn)
    for (size_t i = 0; i < parts.size() && i < 65536; ++i) {
      auto &p = parts[i];
      if (p.indices < 3 || p.indices > left.each || p.biased || p.visible != (turn < 2) || p.outline != (turn % 2 == 1)) continue;
      const uint32_t corners = p.indices/3*3;
      if (!left.casters || corners > left.corners || (!p.outline && corners/3 > left.triangles)) continue;
      --left.casters, left.corners -= corners;
      if (!p.outline) left.triangles -= corners/3;
      out.push_back(uint16_t(i));
    }
  return out;
}

// What a part is called, so that the next frame knows it again. `id` is its number if it was followed from the last frame.
// Nobody can follow the instances of a draw, so each is called by the mesh and its place among them.
inline uint32_t casterId(uint32_t id, uint64_t mesh, uint32_t instances, uint32_t instance) {
  if (instances == 1) return id & 0x7fffffffu;
  uint64_t key = mesh + (instance + 1)*0x9e3779b97f4a7c15ull;
  key = (key ^ key >> 30)*0xbf58476d1ce4e5b9ull, key = (key ^ key >> 27)*0x94d049bb133111ebull;
  return uint32_t(key >> 32) | 0x80000000u;
}

} // namespace dxmt
