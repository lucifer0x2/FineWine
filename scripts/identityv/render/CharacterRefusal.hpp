// Which draws nobody may repeat or take for something that is seen. When in doubt a draw is left out: a figure that the game
// makes transparent, writes into the depth alone or cuts must not cast a shadow. No Windows, no Metal.
#pragma once
#include "CharacterShader.hpp"
#include <array>
#include <cstdint>
#include <format>
#include <string>

namespace dxmt::character {

enum class Refusal : uint8_t { None, Target, Color, Blend, Mask, Stencil, Clip, Uav, Budget, Bends, Count };

class Refusals { // How many draws were refused, by reason. All but the last are of possible characters, that one is of scenery.
public:
  std::array<uint32_t, unsigned(Refusal::Count)> counts{};
  void add(Refusal why) { ++counts[unsigned(why)]; }
  void add(const Refusals &other) { for (size_t i = 0; i < counts.size(); ++i) counts[i] += other.counts[i]; }
  bool any() const { for (auto n : counts) if (n) return true; return false; }
  std::string describe() const {
    static constexpr const char *names[] = {"", "target", "color", "blend", "mask", "stencil", "clip", "uav", "budget", "bends"};
    std::string out = "refused";
    for (size_t i = 1; i < counts.size(); ++i) out += std::format(" {}={}", names[i], counts[i]);
    return out;
  }
};

inline Refusal refuse(const ShaderFacts &shader) { return shader.clips ? Refusal::Clip : shader.writes ? Refusal::Uav : Refusal::None; }

// Whether there is a first target with a color, and a pixel shader that writes it.
inline Refusal refuse(bool target, bool writes) { return !target ? Refusal::Target : !writes ? Refusal::Color : Refusal::None; }

// D3D11_BLEND_DESC1 and the mask of samples.
template<class Desc>
Refusal refuse(const Desc &blend, uint32_t samples) {
  auto &t = blend.RenderTarget[0];
  if ((t.RenderTargetWriteMask & 7) != 7 || !(samples & 1)) return Refusal::Mask;
  // ONE, ZERO, ADD is what an opaque draw does as well.
  const bool plain = !t.BlendEnable || (t.SrcBlend == 2 && t.DestBlend == 1 && t.BlendOp == 1);
  return plain && !blend.AlphaToCoverageEnable && !t.LogicOpEnable ? Refusal::None : Refusal::Blend;
}
// D3D11_DEPTH_STENCIL_DESC. 8 is ALWAYS.
template<class Desc>
Refusal refuse(const Desc &depth) {
  return depth.StencilEnable && (depth.FrontFace.StencilFunc != 8 || depth.BackFace.StencilFunc != 8) ? Refusal::Stencil : Refusal::None;
}

} // namespace dxmt::character
