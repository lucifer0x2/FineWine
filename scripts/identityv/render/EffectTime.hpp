// What time does to the external packages: how much history a frame keeps, and how one that changes the picture comes in.
// Takes the time in seconds, so it can be tested without a clock.
#pragma once
#include <algorithm>
#include <cmath>

namespace dxmt {

struct EffectTime {
  static constexpr double gap = .5, rise = .3;
  struct Step {
    float blend; // Share of a new foreground distance taken now.
    float hold;  // Share of its last value that a cell keeps.
    float share; // Strength of a picture or material package.
  };
  double last = -1e9, start = 0;

  // Left out on purpose. However short that was, the next step starts anew.
  void rest() { last = -1e9; }

  // The first frame and one after a gap start anew: no history, and the picture package rises from nothing. After
  // a shorter gap it goes on as before, so that one missed frame does not turn into a longer pulse.
  Step step(double now, float halvings) {
    const double seconds = now - last;
    const bool fresh = !(seconds <= gap);
    if (fresh) start = now;
    last = now;
    return {fresh ? 1.f : float(1 - std::exp(-2*seconds)), fresh ? 0.f : float(std::exp2(-halvings*seconds)),
            float(std::clamp((now-start)/rise, 0., 1.))};
  }
};

} // namespace dxmt
