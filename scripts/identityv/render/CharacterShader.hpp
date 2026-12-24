// What a compiled vertex shader (DXBC) says about bones: whether a vertex brings some along by name, whether the shader reads
// constants through an index that may come from the vertex, and whether it can bend a mesh at all. An index from the number of
// the instance is no bone. The names of inputs and outputs come from DXMT's own parser. The code itself is read by
// CharacterReader.hpp, see facts() there. No Windows, no Metal.
#pragma once
#include <array>
#include <bit>
#include <cstdint>

namespace dxmt::character {

struct ShaderFacts {
  std::array<uint16_t, 14> size{}; // Of each constant buffer it declares, in registers of 16 bytes.
  uint16_t indexed = 0;            // Reads of constants through an index that may come from the vertex.
  uint16_t boneSlots = 0;          // The buffers of these reads, one bit each.
  bool named = false;              // Reads an input that is called BLENDINDICES or BLENDWEIGHT.
  bool vertex = false;             // It is a vertex shader, and its code was read to the end.
  bool position = false;           // Writes SV_Position.
  bool clips = false;              // Writes SV_ClipDistance or SV_CullDistance: pixels are missing that only it knows.
  bool writes = false;             // Has a UAV. Running it twice would write twice.
  bool fetches = false;            // Reads a texture or a buffer, where bones may be as well.
  bool picks = false;              // A branch, a loop, a select or an index depends on the vertex.

  // How each output is made: from which inputs, and whether by more than sums and products with numbers that are the same for
  // all vertices. One bit for each register.
  std::array<uint32_t, 32> from{};
  uint32_t bent = 0;
  uint32_t places = 0, others = 0; // The inputs that are called POSITION, and those with another name.
  uint32_t made = 32;              // The output that is SV_Position.

  bool candidate() const { return vertex && position && (named || indexed); }
  // It cannot bend a mesh: the place of each vertex is its POSITION, turned, scaled and moved like that of all the others.
  bool rigid() const {
    return vertex && position && !named && !indexed && !fetches && !writes && !picks && made < 32 && !(bent >> made & 1) && !(from[made] & ~(places & ~others));
  }
  // The one buffer that holds the bones, or -1. With two that are read by an index one may be a table that everybody shares.
  int bones() const { return std::has_single_bit(boneSlots) && !fetches ? std::countr_zero(boneSlots) : -1; }

  void input(const char *name, uint32_t number, uint32_t place, bool read) {
    named |= read && (called(name, "BLENDINDICES") || called(name, "BLENDWEIGHT"));
    if (place < 32) (called(name, "POSITION", true) && !number ? places : others) |= 1u << place;
  }
  void output(uint32_t system, uint32_t place) { // D3D_NAME_...
    if (system == 1) position = true, made = place;
    clips |= system == 2 || system == 3;
  }

  static bool called(const char *name, const char *want, bool whole = false) { // Without regard to case. More may follow.
    for (; *want; ++name, ++want) if ((*name & ~32) != *want) return false;
    return !whole || !*name;
  }
};

} // namespace dxmt::character
