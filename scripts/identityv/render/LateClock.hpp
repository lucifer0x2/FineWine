// Relates the frames of the program to the refreshes of the display. A frame is shown at a fixed time after its start, so
// the motion on the display is even although frames and refreshes do not come together: `ahead` says how many frames
// further than the newest one the picture for a refresh has to be. Times in seconds of one clock. No Metal, no Wine.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace dxmt::late {

class Clock {
  static constexpr unsigned size = 31;
  std::array<double, size> lags{};
  unsigned used = 0, next = 0;
  double start = 0, interval = 1./60, lag = 0;
  bool running = false;

public:
  // A frame begins. The program's own clock is even, the time we see is not: it is led by a loop, not taken as it is.
  double frame(double measured) {
    const double gap = measured - start;
    if (!running || gap > 3*interval || gap <= 0) {
      if (running && gap > 0 && gap < .1) interval = gap;
      running = true;
      return start = measured;
    }
    const double error = gap - interval;
    if (std::fabs(error) > .5*interval) { // Another rate, or a frame that took too long.
      interval += .3*error;
      return start = measured;
    }
    interval += .04*error;
    return start += interval + .15*error;
  }
  // The first time a frame is on a refresh.
  void shown(double began, double show) {
    lags[next] = show - began;
    next = (next+1) % size;
    used = std::min(used+1, size);
    auto sorted = lags;
    std::nth_element(sorted.begin(), sorted.begin()+used/2, sorted.begin()+used);
    const double middle = sorted[used/2];
    lag = used < 4 || std::fabs(middle-lag) > interval ? middle : lag + .1*(middle-lag);
  }
  double ahead(double began, double show) const {
    if (!used) return 0;
    const double k = std::clamp((show - began - lag)/interval, -.5, 1.25);
    return std::fabs(k) < .08 ? 0 : k; // A real frame stays as it is.
  }
  // How much of a motion still goes on. A program that has stopped has no next frame: when two frames' time has gone by
  // without one, the picture goes back to the last frame, within two more, and rests there.
  double goes(double began, double show) const {
    return used ? std::clamp(2 - (show - began - lag)/interval/2, 0., 1.) : 1;
  }
  double period() const { return interval; }
  void again() { used = next = 0; } // The display has another rate.
  void reset() { *this = {}; }
};

// How long a refresh takes, as the last ones say. The window may go to another display, or the display may change its rate.
class Rate {
  std::array<double, 9> last{};
  unsigned count = 0;
  double now = 0;

public:
  // Returns true if the display has another rate than before.
  bool tick(double refresh) {
    last[count++ % last.size()] = refresh;
    auto sorted = last;
    const unsigned n = std::min<unsigned>(count, last.size());
    std::nth_element(sorted.begin(), sorted.begin()+n/2, sorted.begin()+n);
    const double middle = sorted[n/2], was = now;
    if (std::fabs(middle - now) <= .1*now) return false;
    now = middle;
    return was > 0;
  }
  double refresh() const { return now; }
};

// How many refreshes later than it was meant for a picture is seen. It is a staircase: when the system misses a refresh, all
// pictures after it wait one more, for good, until one refresh passes without a new picture. So when even the quickest
// of the last ones came late, a refresh is left out, best one whose picture would hardly differ. One refresh later than
// meant is what a window costs at least. If the queue is as long again within a second, the next try comes later each time.
class Stairs {
  std::array<long, 8> last{};
  unsigned count = 0;
  double tried = -100;
  long was = 0;    // Before the last try.
  int failed = 0;

public:
  static constexpr long least = 1;
  void seen(double late) { last[count++ % last.size()] = std::lround(late); }
  long now() const { return count < last.size() ? least : *std::min_element(last.begin(), last.end()); }
  // `calm`: the picture of this refresh hardly differs from the one before.
  bool leaveOut(double time, bool calm) {
    if (count < last.size()) return false;
    if (time - tried > 1 && now() < was) failed = 0; // It has helped.
    if (now() <= least) return false;
    const double rest = std::min(std::ldexp(1, failed), 20.);
    if (time - tried < (calm ? rest : 2*rest)) return false;
    ++failed, tried = time, was = now(), count = 0;
    return true;
  }
};

// When the work for a refresh begins. A picture has its turn if the GPU is done with it about 3 ms after the refresh before
// has begun, and beside a game it may need longer than that. To miss the turn costs a whole refresh, for this picture and
// all after it. So after each such slip the work begins a little earlier, which costs the camera only that little, and
// slowly later again while all is well. Seconds.
class Lead {
  double now = 0, since = 0;

public:
  void slipped(double time) { now = std::min(now + .0008, .005), since = time; }
  double at(double time) {
    if (time - since > 10) since = time, now = std::max(now - .0002, 0.);
    return now;
  }
};

// How a picture is handed to the system. In a window the system puts the pictures together and shows them evenly, 15 ms
// after they are ready. Over the whole display it can show them straight, within 1 ms, but then as unevenly as they come:
// there it is told a time and is even again, one refresh later. Which of the two it is, the wait tells, but only while no time is told. So the
// choice stays until the picture has another size on the display, or the display another rate.
class Way {
  static constexpr unsigned size = 31;
  std::array<double, size> waits{};
  unsigned count = 0;
  double width = 0, height = 0;
  bool straight = false;

public:
  bool timed() const { return straight; }
  void covers(double w, double h) {
    if (w == width && h == height) return;
    *this = {};
    width = w, height = h;
  }
  void anew() { *this = {}; }
  void appeared(double after, double refresh) { // Seconds from ready to seen, of a picture without a time.
    if (straight) return;
    waits[count++ % size] = after;
    if (count < size) return;
    auto sorted = waits; // The middle one: shown straight, some wait long just because others came unevenly.
    std::nth_element(sorted.begin(), sorted.begin()+size/2, sorted.end());
    straight = sorted[size/2] < .5*refresh;
  }
};

} // namespace dxmt::late
