// When what is known of the last frames is worth nothing any more. Each time gets a number, and whoever keeps a history keeps the
// number with it. This is the only place that decides it, on the game's thread. No Windows, no Metal.
#pragma once
#include "SceneView.hpp"
#include <cmath>
#include <cstdint>
#include <utility>

namespace dxmt {

class SceneEpoch {
  uint64_t count = 0, frame = 0, depth = 0, failed = 0;
  double time = 0;
  bool torn = false;
  SceneView view; // The last one that was certain, and its frame.
  uint64_t seen = 0;

  void renew() { ++count, view = {}; }

  // No game goes three metres or turns by 45 degrees from one frame to the next.
  static bool cut(const SceneView &a, const SceneView &b) {
    double way = 0, dot = 0, sizeA = 0, sizeB = 0;
    for (int i = 0; i < 3; ++i) {
      way += std::pow(double(a.eye[i])-b.eye[i], 2);
      dot += double(a.forward[i])*b.forward[i], sizeA += double(a.forward[i])*a.forward[i], sizeB += double(b.forward[i])*b.forward[i];
    }
    return std::sqrt(way) > 3*a.metre || !(dot > .7071*std::sqrt(sizeA*sizeB));
  }

public:
  static constexpr uint64_t gap = 3;    // Frames without a scene or without a certain camera that change nothing.
  static constexpr double pause = .5;   // Seconds without a scene, however few frames that were.
  static constexpr uint64_t longGap = 30;  // After that many frames, or seconds, it may be a scene of another kind: a loading
  static constexpr double longPause = 5;   // screen or a menu was between them.

  uint64_t number() const { return count; }

  // The scene of a frame is complete: its depth texture, the time, and the last command buffer that ended with an error. True
  // if it is another scene: then not only the history ends, but what was learned about the things in it is worth nothing either.
  // After a mere pause that still holds. The camera has a rule of its own, see CameraTrace.hpp.
  bool begin(uint64_t now, uint64_t texture, double seconds, uint64_t fault) {
    const double rest = std::abs(seconds-time);
    const bool other = texture != depth || now-frame > longGap || !(rest <= longPause);
    if (other || torn || fault != failed || rest > pause) renew();
    torn = false;
    frame = now, depth = texture, time = seconds, failed = fault;
    return other;
  }
  // Its camera. After a cut the place of nothing in the picture says where it was before.
  void look(const SceneView &now) {
    if (!now.valid) return;
    if (view.valid && (frame-seen > gap+1 || cut(now, view))) renew();
    view = now, seen = frame;
  }
  // Nobody has watched for a while: the window was covered, or the switches were off.
  void tear() { torn = true; }
};

} // namespace dxmt
