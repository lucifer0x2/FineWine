// How busy the GPU is, and whether the features have to be content with less. No Windows, no Metal.
// The GPU's time alone does not say it: with little to do the GPU runs slower, and the same frame takes most of the interval at
// any load. So only frames that came late while the GPU was busy count, and going back to full quality is tried now and then.
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

namespace dxmt {

class SceneLoad {
  struct Frame { double busy, interval; };
  static constexpr unsigned kept = 60;
  std::array<Frame, kept> frames{};
  uint64_t count = 0, changed = 0; // Frames since the start, and when the step last changed.
  uint64_t patience = 600;         // Frames without a late one before more is tried.
  unsigned step = 0;
  bool tried = false;              // The last change was towards more.

  template<class Get> double part(unsigned of, unsigned percent, Get get) const {
    std::array<double, kept> v{};
    of = unsigned(std::min<uint64_t>(of, count));
    if (!of) return 0;
    for (unsigned i = 0; i < of; ++i) v[i] = get(frames[(count-1-i) % kept]);
    const unsigned at = (of-1)*percent/100;
    std::nth_element(v.begin(), v.begin()+at, v.begin()+of);
    return v[at];
  }
  bool late(const Frame &f, double usual) const {
    if (f.busy < .85*f.interval) return false; // The game itself was slow.
    return f.interval > 1.3*usual || (usual > 16.9 && f.busy > .95*f.interval); // One frame, or all of them: below 60 a second.
  }

public:
  static constexpr unsigned most = 3;

  // One frame that the GPU has finished: how long it worked on it, and how long after the last one it was done, in milliseconds.
  void frame(double busy, double interval) {
    if (interval > 250) return; // Loading, or a hidden window.
    frames[count++ % kept] = {busy, interval};
    if (count < kept) return;
    const double usual = this->interval();
    unsigned slow = 0;
    for (unsigned i = 0; i < 30; ++i) slow += late(frames[(count-1-i) % kept], usual);
    const uint64_t since = count-changed;
    if (slow >= 3 && since >= 30 && step < most) {
      patience = tried && since < 300 ? std::min<uint64_t>(patience*2, 9600) : 600; // It was tried too early.
      ++step, changed = count, tried = false;
    } else if (!slow && step && since >= patience) --step, changed = count, tried = true;
  }
  double busy() const { return part(15, 50, [](auto &f) { return f.busy; }); }
  double interval() const { return part(kept, 50, [](auto &f) { return f.interval; }); }
  unsigned ease() const { return step; }
};

} // namespace dxmt
