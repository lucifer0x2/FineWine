// Reads the code of a vertex shader (DXBC) for CharacterShader.hpp. For every component of every register it follows from which
// inputs of the vertex the value may come, and whether it is still a sum of them with factors that are the same for all
// vertices. What it does not know counts as the worst. No Windows, no Metal. The walk over the code follows the recorder's
// (research/scene-recorder, SceneShader.hpp).
#pragma once
#include "CharacterShader.hpp"
#include <cstring>
#include <vector>

namespace dxmt::character {

class ShaderReader {
  struct Value { // `from` has a bit for each input register. `bent`: more than a sum.
    uint32_t from = 0;
    bool bent = false;
    bool vertex() const { return from || bent; }
    bool operator|=(const Value &o) { // True if that is something new.
      const Value old = *this;
      from |= o.from, bent |= o.bent;
      return old.from != from || old.bent != bent;
    }
  };
  using Values = std::array<Value, 4>;
  static constexpr Value worst{~0u, true};
  static constexpr unsigned temps = 4096;

  const uint32_t *at, *end;
  ShaderFacts &facts;
  std::vector<Values> temp;
  std::array<uint8_t, 32> instance{}; // Components of inputs that are the number of the instance.
  unsigned nested = 0;                // In how many branches and loops the instruction is.
  bool keep = false, grown = false;   // Nothing is forgotten any more, and something was added in this pass.

  struct Operand { uint32_t type = ~0u, index = ~0u; uint8_t mask = 0; bool relative = false; Values value{}; };

  bool next(uint32_t &v) { return at < end && (v = *at++, true); }

  Value read(uint32_t type, uint32_t index, unsigned c) const {
    if (type == 0) return index < temp.size() ? temp[index][c] : Value{};
    if (type == 1) return index >= 32 ? worst : instance[index] >> c & 1 ? Value{} : Value{1u << index, false};
    return type == 3 ? worst : Value{}; // Nobody follows what is in an array of registers.
  }

  // One operand with everything that belongs to it. False if the code ends inside.
  bool operand(Operand &out, int depth = 0) {
    uint32_t token, more, index[3]{};
    if (depth > 4 || !next(token)) return false;
    bool whole = false; // Without its sign.
    for (more = token; more >> 31;) {
      if (!next(more)) return false;
      whole |= (more & 63) == 1 && (more >> 6 & 2);
    }
    const unsigned dimensions = token >> 20 & 3, components = token & 3, mode = token >> 2 & 3;
    out.type = token >> 12 & 255;
    bool picked = false;
    for (unsigned d = 0; d < dimensions; ++d) {
      const unsigned form = token >> (22+3*d) & 7; // 0: a number, 1: a long one, 2: a register, 3 and 4: both.
      if (form > 4) return false;
      if (form != 2 && !next(index[d])) return false;
      if ((form == 1 || form == 4) && !next(more)) return false;
      if (form < 2) continue;
      Operand by;
      if (!operand(by, depth+1)) return false;
      out.relative = true;
      picked |= by.value[0].vertex();
    }
    if (out.type == 4 || out.type == 5) { // Numbers in the code itself.
      const int count = (components == 2 ? 4 : 1)*(out.type == 5 ? 2 : 1);
      if (end-at < count) return false;
      at += count;
    }
    if (dimensions) out.index = index[0];
    std::array<uint8_t, 4> swizzle{0, 1, 2, 3};
    if (components == 2) {
      if (mode == 0) out.mask = token >> 4 & 15;
      for (unsigned c = 0; c < 4; ++c) swizzle[c] = mode == 1 ? token >> (4+2*c) & 3 : mode == 2 ? token >> 4 & 3 : c;
    } else if (components == 1) out.mask = 1, swizzle = {0, 0, 0, 0};
    for (unsigned c = 0; c < 4; ++c) {
      auto &v = out.value[c] = picked || (out.relative && out.type == 1) ? worst : read(out.type, out.index, swizzle[c]);
      v.bent |= whole && v.vertex();
    }
    facts.picks |= picked;
    if (out.type == 8 && dimensions >= 2 && picked && index[dimensions-2] < facts.size.size()) {
      ++facts.indexed;
      facts.boneSlots |= 1u << index[dimensions-2];
    }
    return true;
  }

  void write(const Operand &to, const Values &result) {
    if (to.type == 2) {
      for (unsigned i = 0; i < 32; ++i) if (i == to.index || to.relative)
        for (unsigned c = 0; c < 4; ++c) if (to.mask >> c & 1) facts.from[i] |= to.relative ? ~0u : result[c].from, facts.bent |= uint32_t(to.relative || result[c].bent) << i;
    }
    if (to.type != 0 || to.index >= temps) return;
    if (temp.size() <= to.index) temp.resize(to.index+1);
    for (unsigned c = 0; c < 4; ++c) if (to.mask >> c & 1) {
      auto &old = temp[to.index][c];
      if (nested || keep) grown |= old |= result[c]; // The old value may still come through.
      else old = result[c];
    }
  }

  // Follows the vertex through one instruction. `limits`: the result is cut to 0 to 1.
  bool step(uint32_t code, bool limits) {
    std::array<Operand, 12> o;
    unsigned n = 0;
    while (at < end && n < o.size()) if (!operand(o[n++])) return false;
    if (code == 3 || code == 8 || code == 13 || code == 31 || code == 63 || code == 76) { // breakc, continuec, discard, if, retc, switch
      if (n) for (auto &v : o[0].value) facts.picks |= v.vertex();
      return true;
    }
    const unsigned results = code == 38 || code == 77 || code == 78 || code == 81 || code == 132 || code == 133 || code == 142 ? 2 : 1; // imul, sincos, udiv, umul, uaddc, usubb, swapc
    if (n < results) return true;
    const auto times = [](Value a, const Value &b) { // Only one of the two may know the vertex.
      const bool both = a.vertex() && b.vertex();
      a |= b;
      a.bent |= both;
      return a;
    };
    Value all; // Of what nobody follows any closer.
    for (unsigned i = results; i < n; ++i) for (auto &v : o[i].value) all |= v;
    all.bent |= all.vertex();
    Values out;
    for (unsigned c = 0; c < 4; ++c) {
      const auto in = [&](unsigned i) -> const Value & { return o[i].value[c]; };
      Value v = all;
      if ((code == 54 || code == 43 || code == 86) && n == 2) v = in(1);           // mov, itof, utof
      else if (code == 0 && n == 3) v = in(1), v |= in(2);                         // add
      else if (code == 56 && n == 3) v = times(in(1), in(2));                      // mul
      else if (code == 50 && n == 4) v = times(in(1), in(2)), v |= in(3);          // mad
      else if (code == 14 && n == 3) v = in(1), v |= in(2), v.bent |= in(2).vertex(); // div
      else if (code >= 15 && code <= 17 && n == 3) {                               // dp2 to dp4
        v = {};
        for (unsigned k = 0; k < code-13; ++k) v |= times(o[1].value[k], o[2].value[k]);
      } else if (code == 55 && n == 4) {                                           // movc
        facts.picks |= (o[0].mask >> c & 1) && in(1).vertex();
        if (!in(1).vertex()) v = in(2), v |= in(3);
      }
      v.bent |= limits && v.vertex();
      out[c] = v;
    }
    facts.picks |= code == 142 && all.vertex();
    for (unsigned i = 0; i < results; ++i) write(o[i], out);
    return true;
  }

  // The declaration of a constant buffer: slot and size, or a number, the slot twice and the size behind.
  void buffer() {
    uint32_t token, v[4];
    if (!next(token)) return;
    const bool ranges = (token >> 20 & 3) == 3;
    for (unsigned i = 0; i < (ranges ? 4u : 2u); ++i) if (!next(v[i])) return;
    const uint32_t slot = v[ranges], size = v[ranges ? 3 : 1];
    if (slot < facts.size.size()) facts.size[slot] = uint16_t(size && size < 4096 ? size : 4096);
  }

  bool pass(bool &loops) {
    if (end-at < 2) return false;
    at += 2; // Version and length.
    while (at < end) {
      const uint32_t *begin = at, *whole = end;
      const uint32_t token = *at++, code = token & 2047;
      const uint32_t length = code == 53 ? (at < end ? *at : 0) : token >> 24 & 127; // 53 is a table of numbers.
      if (!length || length > size_t(end-begin)) return false;
      const bool declares = (code >= 88 && code <= 106) || (code >= 113 && code <= 116) || (code >= 143 && code <= 162) || code == 206;
      end = begin+length;
      uint32_t more = token;
      while (more >> 31 && next(more));
      if (code == 89) buffer();
      if (code == 96) { // An input with a number of the system. That of the instance (8) is the same for all its vertices.
        Operand input;
        uint32_t name;
        if (operand(input) && next(name) && name == 8 && input.index < instance.size()) instance[input.index] |= input.mask ? input.mask : 15;
      }
      if (code == 4 || code == 5 || code == 44 || code == 120) return false; // Functions of its own: nobody follows them.
      if (code == 31 || code == 48 || code == 76) ++nested, loops |= code == 48; // if, loop, switch, and their ends.
      if ((code == 21 || code == 22 || code == 23) && nested) --nested;
      if (code != 53 && !declares && !step(code, token >> 13 & 1)) return false;
      end = whole;
      at = begin+length;
    }
    return true;
  }

public:
  ShaderReader(const uint32_t *code, size_t count, ShaderFacts &facts) : at(code), end(code+count), facts(facts) {}

  // False if the code is not what it should be. The end of a loop is before its beginning too, so with one it is read again
  // until nothing new comes.
  bool run() {
    const uint32_t *begin = at;
    bool loops = false;
    if (!pass(loops)) return false;
    for (unsigned turn = 0; loops; ++turn) {
      if (turn == 64) return false;
      at = begin, nested = 0;
      facts.indexed = 0;
      keep = true, grown = false;
      if (!pass(loops)) return false;
      if (!grown) break;
    }
    return true;
  }
};

// What the code says. The names of inputs and outputs, UAVs and textures come from whoever has them already.
inline ShaderFacts facts(const void *code, size_t bytes) {
  ShaderFacts out;
  const auto data = static_cast<const char *>(code);
  const auto word = [&](size_t at) { uint32_t v = 0; if (at+4 <= bytes) std::memcpy(&v, data+at, 4); return v; };
  if (bytes < 32 || std::memcmp(data, "DXBC", 4)) return out;
  for (uint32_t i = 0; i < word(28) && i < 64; ++i) {
    const size_t at = word(32+4*i), size = word(at+4), body = at+8;
    if (at+8 > bytes || size > bytes-body || (std::memcmp(data+at, "SHDR", 4) && std::memcmp(data+at, "SHEX", 4))) continue;
    if (size < 8 || word(body) >> 16 != 1) return {}; // Not a vertex shader.
    std::vector<uint32_t> copy(size/4); // For the alignment.
    std::memcpy(copy.data(), data+body, copy.size()*4);
    out.vertex = ShaderReader(copy.data(), copy.size(), out).run();
  }
  return out;
}

} // namespace dxmt::character
