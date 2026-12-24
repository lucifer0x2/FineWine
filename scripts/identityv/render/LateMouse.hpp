// Learns from the last seconds how the program's camera answers the mouse, and says how far it will turn for movement that
// the newest frame does not know yet. Which movement a frame knows is not certain either: up to the last message its
// program had read, or all of it up to the frame's begin, perhaps a frame or two late. All of these are followed at once
// and the one that explains the real cameras best is used. No Metal, no Wine.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <deque>

namespace dxmt::late {

// Milliseconds of Wine's clock: when it came in, and what its message says, which may be earlier by the same amount for a
// whole session. Counts.
struct Movement { double time = 0, x = 0, y = 0, message = 0; };

class Movements {
  struct Step : Movement { double lasted = 0; };
  std::deque<Step> list; // By time. They nearly come so, but a driver's event and a program's own may cross.
  double usual = 4; // Milliseconds from one movement to the next while the hand moves.

  // All that may lie after `from` or `to`, whichever is earlier. The two times of a movement lie close together.
  template<class F> void since(double from, double to, F &&f) const {
    const double first = std::min(from, to) - 40;
    for (auto i = list.rbegin(); i != list.rend() && i->time > first; ++i) f(*i);
  }

public:
  void add(const Movement &m) {
    auto at = list.end();
    while (at != list.begin() && std::prev(at)->time > m.time) --at;
    const bool last = at == list.end();
    const double gap = at == list.begin() ? 1e9 : m.time - std::prev(at)->time;
    if (last && gap < 20) usual += .1*(gap - usual);
    auto lasts = [&](double g) { return std::clamp(g < 40 ? g : usual, .5, 12.); };
    at = list.insert(at, {m, lasts(gap)});
    if (!last) { auto after = std::next(at); after->lasted = lasts(after->time - m.time); }
    while (list.size() > 2048 || list.front().time < list.back().time - 1000) list.pop_front();
  }
  // A mouse reports in steps, a display that asks in between would show them. So a movement counts as made evenly since
  // the one before it, and the hand is looked at one step ago.
  double delay() const { return std::clamp(usual, 0., 10.); }
  // How much earlier messages say they were than they came in: the same for a whole session.
  double early() const { return list.empty() ? 0 : std::max(list.back().time - list.back().message, 0.); }
  // From all that is known at `from` to where the hand was at `to`. `byMessage`: `from` is the time of a message.
  Movement smooth(double from, double to, bool byMessage = false) const {
    Movement s{to};
    since(from, to, [&](const Step &i) {
      const double part = std::clamp((to - i.time)/i.lasted + 1, 0., 1.) - ((byMessage ? i.message : i.time) <= from);
      s.x += part*i.x, s.y += part*i.y;
    });
    return s;
  }
  // After `from`, up to and with `to`.
  Movement sum(double from, double to, bool byMessage = false) const {
    Movement s{to};
    since(from, to, [&](const Step &i) {
      const double at = byMessage ? i.message : i.time;
      if (at > from && at <= to) s.x += i.x, s.y += i.y;
    });
    return s;
  }
};

class Mouse {
public:
  static constexpr int cuts = 4, lags = 3, ways = cuts*lags; // The last message, the last look at the pointer, the frame's begin, the end of its scene.
  struct Turn { double yaw = 0, pitch = 0; bool yawKnown = false, pitchKnown = false; };

private:
  using Cut = std::array<double, cuts>;
  struct Axis {
    double tt = 0, tm = 0, mm = 0, yt = 0, ym = 0; // Least squares of  turn = keep*last + gain*counts.
    double keep = 0, gain = 0;
    double missed = 0, stood = 0, moved = 0;       // Squared errors of this and of a camera that stands, and the mouse's part.
    double nowMissed = 0, nowStood = 0;            // The same over two or three frames.
    double seen = 0, rested = 0;

    double predict(double last, double counts) const { return keep*last + gain*counts; }
    void learn(double turn, double last, double counts, double time) {
      if (turn == 0 && last == 0 && counts == 0) { // Nothing happens, and what was learned stays. But after half a second
        if ((rested += time) > 500) nowMissed = nowStood = 0; // another camera may be there: the first movement decides.
        return;
      }
      rested = 0;
      const double e = turn - predict(last, counts);
      nowMissed = .5*nowMissed + e*e, nowStood = .5*nowStood + turn*turn + gain*gain*counts*counts*.5;
      // A menu, or the end of the way up or down: the camera does not listen. It will be the same one afterwards.
      if (turn == 0 && last == 0) return;
      missed = .95*missed + e*e, stood = .95*stood + turn*turn, moved = .95*moved + gain*gain*counts*counts;
      seen = .95*seen + (counts != 0);
      tt = .96*tt + last*last, tm = .96*tm + last*counts, mm = .96*mm + counts*counts, yt = .96*yt + turn*last, ym = .96*ym + turn*counts;
      const double d = tt*mm - tm*tm;
      if (d > 1e-3*tt*mm && d > 0) keep = (yt*mm - ym*tm)/d, gain = (ym*tt - yt*tm)/d;
      if (d <= 1e-3*tt*mm || keep < 0 || keep > .95) keep = 0, gain = mm > 0 ? ym/mm : 0; // A steady hand cannot tell the two apart.
    }
    // Clearly better than no prediction, lately and right now, and because of the mouse: an even motion explains itself.
    bool trusted() const { return seen > 10 && moved > .2*stood && missed < .04*stood && nowMissed <= .1*nowStood; }
  };
  struct Way { Axis yaw, pitch; double error() const { return (yaw.missed + pitch.missed)/(yaw.stood + pitch.stood + 1e-12); } };

  std::array<Way, ways> all;
  std::array<Cut, lags+1> past{}; // Newest first.
  double yaw = 0, pitch = 0;      // The newest frame's turn.
  double due = 0;                 // What its pitch should have been.
  int unread = 0;                 // Frames since the program has last got the mouse, while there was something to get.
  double period = 1000./60;
  int best = 0, frames = 0;
  bool yawGood = false, pitchGood = false;

public:
  // A new frame has turned by so much, in radians. After a cut, `known` is false and only the times are kept.
  void frame(double yawTurn, double pitchTurn, bool known, const Cut &cut, double interval, const Movements &moved) {
    std::rotate(past.begin(), past.end()-1, past.end());
    past[0] = cut;
    period = interval;
    frames = std::min(frames+1, 100);
    if (!known) yawTurn = pitchTurn = 0;
    due = 0;
    if (known && frames > lags) {
      for (int w = 0; w < ways; ++w) {
        const int c = w % cuts, l = w/cuts;
        const auto m = moved.sum(past[l+1 <= lags ? l+1 : lags][c], past[l][c], c == 0);
        all[w].yaw.learn(yawTurn, yaw, m.x, interval);
        if (w == best) due = all[w].pitch.predict(pitch, m.y);
        all[w].pitch.learn(pitchTurn, pitch, m.y, interval);
      }
      for (int w = 0; w < ways; ++w) if (all[w].error() < .7*all[best].error()) best = w;
    }
    yaw = yawTurn, pitch = pitchTurn;
    // In a menu a program may leave the mouse alone altogether. Then nothing is missed, and nothing will come of it either.
    const int c = best % cuts;
    const auto left = moved.sum(past[0][c], *std::max_element(cut.begin(), cut.end()), c == 0);
    unread = past[0][c] > past[1][c] || (left.x == 0 && left.y == 0) ? 0 : unread+1;
    yawGood = known && unread < 2 && all[best].yaw.trusted();
    pitchGood = known && unread < 2 && all[best].pitch.trusted();
  }
  // How far the camera will have turned once the program knows where the hand is `now`.
  Turn ahead(double now, const Movements &moved) const {
    const double from = past[best/cuts][best % cuts];
    if (!frames) return {};
    const auto m = moved.smooth(from, now - moved.delay(), best % cuts == 0);
    const double since = now - from - (best % cuts == 0 ? moved.early() : 0); // By the clock, not by a message.
    const int steps = std::max(1, std::min(8, int(std::ceil(since/period - .05))));
    auto go = [&](const Axis &a, double turn, double counts) {
      double sum = 0;
      for (int i = 0; i < steps; ++i) sum += turn = a.predict(turn, counts/steps);
      return sum;
    };
    return {yawGood ? go(all[best].yaw, yaw, m.x) : 0, pitchGood ? go(all[best].pitch, pitch, m.y) : 0, yawGood, pitchGood};
  }
  double pitchDue() const { return due; }
  int way() const { return best; }
  double gain() const { return all[best].yaw.gain; }
  double keeps() const { return all[best].yaw.keep; }
  void reset() { *this = {}; }
};

} // namespace dxmt::late
