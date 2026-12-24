// Judges a found camera on real frames. Points of a picture up to eight frames ago are moved by the camera to where they
// should be now, and their distance is compared with what is there. Three controls get the same treatment: no motion, the
// motion of one frame earlier, and the found one with every point a pixel off. Without them a small error would prove
// nothing. Keeps counts only. No Windows, no Metal.
#pragma once
#include "CameraFinder.hpp"
#include "CameraTally.hpp"
#include "CameraTrust.hpp"

namespace dxmt::camera {

constexpr unsigned gridW = 96, gridH = 54, gridPoints = gridW*gridH, cases = Finder::choices + 3;

class Check {
public:
  static constexpr double window = 10;
  struct Medians { double shift, own, none, late, beside; };

  // For another set of choices, or another one from the same set. It has to earn its trust itself.
  void restart() { votes = {}; trust.restart(); }

  // One checked frame: `cases` results for each point. The choices of the finder come first, then the controls.
  // `chosen` was the choice when the frame was sent, and `now` is false if there has been another one since. `end` is
  // the end of a round, see CameraTrust.hpp.
  void add(const Point *results, unsigned chosen, unsigned known, bool end, bool now = true) {
    std::array<Tally, cases> frame;
    std::array<float, gridPoints> moves; // Not "far", which windows.h defines away.
    unsigned seen = 0;
    for (unsigned c = 0; c < cases; ++c)
      for (unsigned i = 0; i < gridPoints; ++i) {
        const Point &p = results[c*gridPoints+i];
        frame[c].add(p.error);
        if (c == chosen && p.error >= 0) moves[seen++] = p.shift;
      }
    auto &own = frame[chosen], &none = frame[Finder::choices], &late = frame[Finder::choices+1], &beside = frame[Finder::choices+2];
    if (none.points < gridPoints/20) return; // Hardly anything but sky.
    last = {1e4, 1, none.median(), late.median(), beside.median()};
    if (seen >= gridPoints/20) { // Else the present choice throws everything out of the picture.
      std::nth_element(moves.begin(), moves.begin()+seen/2, moves.begin()+seen);
      last.shift = moves[seen/2], last.own = own.median();
    }
    auto &w = windows[last.shift >= .5];
    ++w.frames;
    w.shift += last.shift;
    w.most = std::max(w.most, last.shift);
    w.found.add(own);
    w.none.add(none);
    w.late.add(late);
    w.beside.add(beside);
    if (!now) return;
    trust.add(last.shift, last.own, last.none, last.late, last.beside, end);
    // Where the present choice is off by a third of a pixel, another one may be right. That also finds the camera
    // behind a matrix that never changes.
    for (unsigned k = 0; k < known; ++k)
      votes[k] += frame[k].points >= gridPoints/20 && last.own > .3*last.beside && frame[k].median() < .2*last.own;
  }

  // The choice that was right on six frames where the present one was off, else the present one.
  unsigned best(unsigned chosen, unsigned known) const {
    for (unsigned k = 0; k < known; ++k) if (k != chosen && votes[k] >= 6 && votes[k] == *std::max_element(votes.begin(), votes.end())) return k;
    return chosen;
  }
  bool usable() const { return trust.usable(); }
  bool settled() const { return trust.settled(); }
  bool failed() const { return trust.failed(); }
  bool closely() const { return trust.closely(); }
  unsigned period() const { return trust.period(); }
  const Medians &medians() const { return last; } // Of the last checked frame.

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
  std::array<unsigned, Finder::choices> votes{};
  Medians last{};
  Trust trust;
  double begin = -1;
};

} // namespace dxmt::camera
