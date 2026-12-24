// Whether a program needs what is in the alpha of its back buffer. The late camera keeps the share of the scene there, and
// must not before this is known: a draw that blends with an alpha that is not the program's own has a wrong color, and
// nothing brings it back. So it only watches at first. A program that has not used it in 60 frames with a scene, one
// after the other, will not. If it does so later, that one frame is wrong. Then it takes 600 frames, and the next time it
// is over until the switch is thrown. No Direct3D here.
#pragma once
#include <utility>

namespace dxmt::late {

class Proof {
  unsigned clean = 0, needed = 60;
  bool barred = false;
  const char *found = nullptr, *last = nullptr;

public:
  bool given() const { return clean >= needed && !found && !barred; }
  bool over() const { return barred; }
  // Somebody reads or writes it, or may do so where nobody follows.
  void broke(const char *why) { if (!found) found = why; }
  // It can be read at any time without a sign, so it will never be known.
  void bar(const char *why) { if (!std::exchange(barred, true)) last = why; }
  // The end of a frame. Only one with a scene was watched. Returns whether this one has broken it.
  bool frame(bool scene) {
    if (const char *why = std::exchange(found, nullptr)) {
      if (!barred) last = why;
      if (std::exchange(clean, 0) >= needed && std::exchange(needed, 600) == 600) barred = true;
      return true;
    }
    if (scene && clean < needed) ++clean;
    return false;
  }
  const char *why() const { return last; } // The last reason, null: there was none.
  void reset() { *this = {}; }
};

} // namespace dxmt::late
