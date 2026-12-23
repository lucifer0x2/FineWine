// Judges a found camera on real frames. Points of the last picture are moved by the camera to where they should be now,
// and their distance is compared with what is there. Three controls get the same treatment: no motion, the motion of one
// frame earlier, and the found one with every point a pixel off. Without them a small error would prove nothing. Keeps counts only. No Windows, no Metal.
#pragma once
#include "CameraFinder.hpp"
#include <bit>

namespace dxmt::camera {

constexpr unsigned gridW = 96, gridH = 54, gridPoints = gridW*gridH, cases = Finder::choices + 3;

// What the GPU writes for every point and case: the relative error of the distance, or a code below 0, and how far the
// point moved in pixels.
struct Point { float error, shift; };
constexpr float NoSurface = -1, OffScreen = -2, Hidden = -3;

// Errors in classes by their exponent and the first three bits after it, so a median needs neither a list nor a logarithm.
struct Tally {
  std::array<uint32_t, 256> classes{};
  uint64_t points = 0, close = 0, hidden = 0, off = 0;

  void add(float error) {
    if (error < 0) {
      hidden += error == Hidden;
      off += error == OffScreen;
      return;
    }
    ++points;
    close += error < .01f;
    ++classes[index(error)];
  }
  static constexpr uint32_t base = (127-24) << 3; // Class 0 is everything below 2^-24.
  static unsigned index(float v) { return v < 0x1p-24f ? 0 : std::min(std::bit_cast<uint32_t>(v) >> 20, base+255) - base; }
  static double value(unsigned i) { return i ? std::bit_cast<float>((i+base) << 20 | 1u << 19) : 0; }
  void add(const Tally &t) {
    for (size_t i = 0; i < classes.size(); ++i) classes[i] += t.classes[i];
    points += t.points, close += t.close, hidden += t.hidden, off += t.off;
  }
  double median() const {
    uint64_t sum = 0;
    for (size_t i = 0; i < classes.size(); ++i)
      if ((sum += classes[i])*2 > points) return value(unsigned(i));
    return 1;
  }
  double share(uint64_t n) const { return points+hidden ? 100.*double(n)/double(points+hidden) : 0; }
  double within() const { return points ? 100.*double(close)/double(points) : 0; }
};

class Check {
public:
  static constexpr double window = 10;

  void restart() { judged = {}; moving = wrong = 0; }

  // One frame of those that are checked: `cases` results for each point. The choices of the finder come first, then the controls.
  void add(const Point *results, unsigned chosen, unsigned known) {
    std::array<Tally, cases> frame;
    std::array<float, gridPoints> shifts;
    unsigned moved = 0;
    for (unsigned c = 0; c < cases; ++c)
      for (unsigned i = 0; i < gridPoints; ++i) {
        const Point &p = results[c*gridPoints+i];
        frame[c].add(p.error);
        if (c == chosen && p.error >= 0) shifts[moved++] = p.shift;
      }
    if (moved < gridPoints/20) return; // Hardly anything to see.
    std::nth_element(shifts.begin(), shifts.begin()+moved/2, shifts.begin()+moved);
    const double shift = shifts[moved/2], error = frame[chosen].median();
    wrong = error > .005 && error > .8*frame[Finder::choices].median() ? wrong+1 : 0;
    auto &w = windows[shift >= .5];
    ++w.frames;
    w.shift += shift;
    w.most = std::max(w.most, shift);
    w.found.add(frame[chosen]);
    w.none.add(frame[Finder::choices]);
    w.late.add(frame[Finder::choices+1]);
    w.beside.add(frame[Finder::choices+2]);
    if (shift < .5) return;
    ++moving;
    for (unsigned k = 0; k < known; ++k) judged[k].add(frame[k]);
  }

  // The choice with a clearly smaller error once the picture has moved enough, else the present one.
  unsigned best(unsigned chosen, unsigned known) const {
    unsigned out = chosen;
    if (moving < 10) return out;
    for (unsigned k = 0; k < known; ++k)
      if (judged[k].points*4 > judged[chosen].points && judged[k].median() < .5*judged[out].median()) out = k;
    return out;
  }
  // Not better than no motion for a while. A buffer that nobody fills any more looks like this.
  bool failed() const { return wrong >= 60; }
  bool settled() const { return moving >= 120; }
  double error(unsigned k) const { return judged[k].median(); }

  // Lines for the log, every ten seconds, frames with and without motion apart. Empty in between.
  std::vector<std::string> lines(double now) {
    if (begin < 0) begin = now;
    if (now-begin < window) return {};
    std::vector<std::string> out;
    for (int m = 1; m >= 0; --m) {
      auto &w = windows[m];
      if (!w.frames) continue;
      char text[400];
      std::snprintf(text, sizeof(text), "%s, %u frames, points move %.2f px, at most %.1f. Median error and share within 1%%: found %.4f%% %.1f%%, no motion %.4f%% %.1f%%, "
          "one frame late %.4f%% %.1f%%, a pixel off %.4f%% %.1f%%. Hidden %.1f%% %.1f%% %.1f%%, off screen %.1f%%", m ? "moving" : "standing", w.frames, w.shift/w.frames, w.most,
          100*w.found.median(), w.found.within(), 100*w.none.median(), w.none.within(), 100*w.late.median(), w.late.within(), 100*w.beside.median(), w.beside.within(),
          w.found.share(w.found.hidden), w.none.share(w.none.hidden), w.late.share(w.late.hidden), 100.*double(w.found.off)/double(w.frames)/gridPoints);
      out.push_back(text);
      w = {};
    }
    begin = now;
    return out;
  }

private:
  struct Window { unsigned frames = 0; double shift = 0, most = 0; Tally found, none, late, beside; };
  std::array<Window, 2> windows;
  std::array<Tally, Finder::choices> judged;
  unsigned moving = 0, wrong = 0;
  double begin = -1;
};

} // namespace dxmt::camera
