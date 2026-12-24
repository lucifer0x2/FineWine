// Of which characters the game draws the shadow itself. No Windows, no Metal, so tests/check-identityv-sun.py can run it.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace dxmt::sun {

// A shadow map is a depth without a color into which three parts of characters go, and which the shaders of the scene read in
// a frame in which it was drawn. Only those that are drawn into it have a shadow already, so everybody else keeps ours.
//
// To look at a draw costs time, so a frame looks at no more than `looks` of them. The next one goes on behind these, and what
// was found counts until all had their turn. Then it begins anew.
class OwnShadows {
  struct Map {
    uint64_t depth = 0;
    unsigned parts = 0;
    bool written = false, read = false; // In this frame.
    std::vector<uint64_t> shapes;
  };
  std::array<Map, 8> maps;
  std::unordered_map<uint64_t, unsigned> known; // Shapes with a shadow of the game, and for how many more frames.
  unsigned used = 0, at = 0, from = 0;

  Map *find(uint64_t depth) {
    for (unsigned i = 0; i < used; ++i) if (maps[i].depth == depth) return &maps[i];
    return nullptr;
  }

public:
  static constexpr unsigned parts = 3, looks = 1500; // The least parts in a map, and the most draws in a frame.
  static constexpr unsigned lasting = 10;            // Frames, for each that it takes to look at all. Some games draw every second one only.
  static constexpr size_t most = 1024;               // Shapes in a map.

  // A draw into a depth without a color that may be a part of a character. True if it is its turn to be looked at.
  bool look(uint64_t depth) {
    auto map = find(depth);
    if (!map && used < maps.size()) {
      map = &maps[used++];
      *map = {}, map->depth = depth;
    }
    if (map) map->written = true;
    const unsigned place = at++;
    return map && place >= from && place < from+looks;
  }
  // It was one, with this shape.
  void part(uint64_t depth, uint64_t shape) {
    auto map = find(depth);
    if (!map) return;
    ++map->parts;
    if (map->shapes.size() < most && std::find(map->shapes.begin(), map->shapes.end(), shape) == map->shapes.end()) map->shapes.push_back(shape);
  }
  template<class Ids> void read(const Ids &ids) { // What a draw into the scene reads, 0 at the end.
    if (!used) return;
    for (auto id : ids) {
      if (!id) return;
      if (auto map = find(id); map && map->written) map->read = true;
    }
  }
  // The scene of this frame is complete. All shapes with a shadow of the game, in order.
  std::vector<uint64_t> finish() {
    const unsigned turns = std::max(at, from)/looks + 1;
    for (unsigned i = 0; i < used; ++i)
      if (maps[i].read && maps[i].parts >= parts) for (auto shape : maps[i].shapes) known[shape] = lasting*turns;
    std::vector<uint64_t> out;
    for (auto &[shape, left] : known) out.push_back(shape);
    std::sort(out.begin(), out.end());
    return out;
  }
  void next() { // The end of a frame, with a scene or without.
    std::erase_if(known, [](auto &k) { return !--k.second; });
    for (unsigned i = 0; i < used; ++i) maps[i].written = maps[i].read = false;
    if (at > from+looks) from += looks;
    else if (at) used = from = 0; // All had their turn.
    at = 0;
  }
  void restart() { *this = {}; } // Another scene, or switched off.
};

} // namespace dxmt::sun
