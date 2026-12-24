// How much of the scene shines through what an interface draws. A draw changes a pixel to  source*S +- scene*D. Where D is
// one number for the three colors, the shares of all draws multiply, and the back buffer's alpha can hold the product:
// the same draw gets another alpha blend, (0, D). The color stays exactly what the program asked for. No Direct3D here,
// only its numbers (D3D11_BLEND, D3D11_BLEND_OP, D3D11_COLOR_WRITE_ENABLE).
#pragma once
#include <cstdint>

namespace dxmt::late {

struct Blend {
  bool on = false, logic = false, coverage = false;
  int source = 2, scene = 1, operation = 1; // Of the color: ONE, ZERO, ADD.
  uint8_t mask = 15;
};

struct Share {
  enum Kind : uint8_t {
    Known,     // `scene` is the factor for the alpha.
    Even,      // The same, if the three colors and the alpha of the blend factor are equal.
    Untouched, // The draw writes nothing, or only a stencil.
    OnlyAlpha, // It writes the alpha and no color: the program wants something with it.
    Colored,   // Another share for each color, or none that one number can say.
    ReadsAlpha // The color depends on the back buffer's alpha: it is the program's own and must stay.
  } kind = Known;
  int scene = 1;   // D3D11_BLEND: 0 of the scene stays.
  const char *why = "";

  static Share of(const Blend &b) {
    enum { Zero = 1, One, SrcColor, InvSrcColor, SrcAlpha, InvSrcAlpha, DestAlpha, InvDestAlpha, DestColor, InvDestColor, SrcAlphaSat,
           Factor = 14, InvFactor, Src1Color, InvSrc1Color, Src1Alpha, InvSrc1Alpha };
    enum { Add = 1, Subtract, Reverse };
    if (!(b.mask & 7)) return {b.mask & 8 ? OnlyAlpha : Untouched, One, b.mask & 8 ? "writes the back buffer's alpha alone" : ""};
    if (b.on && b.operation <= Reverse) {
      auto alpha = [](int f) { return f == DestAlpha || f == InvDestAlpha || f == SrcAlphaSat; };
      if (alpha(b.source) || alpha(b.scene)) return {ReadsAlpha, Zero, "blends with the back buffer's alpha"};
    }
    if ((b.mask & 7) != 7) return {Colored, Zero, "writes only some of the colors"};
    if (b.logic) return {Colored, Zero, "logic operation"};
    if (b.coverage) return {Colored, Zero, "alpha to coverage"};
    if (!b.on) return {Known, Zero, ""};
    if (b.operation > Reverse) return {Colored, Zero, "minimum or maximum"};
    if (b.source == DestColor || b.source == InvDestColor) return {Colored, Zero, "multiplies with the scene"};
    if (b.operation == Subtract && b.scene != Zero) return {Colored, Zero, "subtracts the scene"};
    switch (b.scene) {
    case Zero: case One: case SrcAlpha: case InvSrcAlpha: case Src1Alpha: case InvSrc1Alpha: return {Known, b.scene, ""};
    case Factor: case InvFactor: return {Even, b.scene, "colored blend factor"};
    default: return {Colored, Zero, "a share for each color"};
    }
  }
  static bool even(const float *factor) { return factor[0] == factor[1] && factor[1] == factor[2] && factor[2] == factor[3]; }
};

} // namespace dxmt::late
