// The camera of one frame as an external package gets it, at offset 64 of its frame. For a pixel with depth z and x, y
// from -1 to 1, y up:  distance = b/(z - a) along forward,  place = eye + distance*(forward + x*right + y*up).
#pragma once
#include <atomic>

namespace dxmt {

struct SceneView {
  float eye[3]{}, metre = 0; // The game's units, and how many of them are one metre.
  float forward[3]{}, a = 0; // Shifted by the jitter of the picture, if there is any.
  float right[3]{}, b = 0;   // Divided by the focal factors, like up.
  float up[3]{}, valid = 0;  // 1 for a camera that is proven and belongs to this very frame, else 0.

  static inline std::atomic_bool unwanted{false}; // Set once the package that asked for the camera is refused.
};
static_assert(sizeof(SceneView) == 64);

} // namespace dxmt
