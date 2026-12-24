"""The late camera and the display: which frame a refresh shows and how far ahead, how it is handed over, when the display
changes, and a queue that has grown. Host only, no Wine, no GPU."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

RENDERER = Path(__file__).resolve().parents[1] / "scripts/identityv/render"
PROBE = r"""
#include "LateClock.hpp"
#include "LateRing.hpp"
#include <cstdio>
#include <deque>
#include <random>
#include <set>
#include <string>
#include <vector>
using namespace dxmt::late;
static std::mt19937 dice(11);
static double roll(double a, double b) { return std::uniform_real_distribution<double>(a, b)(dice); }
static void clock(double period, double refresh, double noise, double late) { // Milliseconds.
  Clock c;
  double shown = 0, last = -1, worst = 0, sum = 0;
  int n = 0, moved = 0;
  std::vector<std::pair<double, double>> frames; // When it is done, what the clock made of its begin.
  std::vector<double> truth;
  size_t newest = 0;
  bool any = false;
  for (int f = 0, r = 0; f < 900; ++r) {
    const double at = r*refresh;
    for (; f < 900 && f*period < at; ++f) truth.push_back(f*period), frames.push_back({f*period + late + roll(0, noise*3), c.frame((f*period + 1000 + roll(-noise, noise))/1000)*1000});
    size_t k = newest;
    while (k < frames.size() && frames[k].first <= at) ++k;
    if (!k) continue;
    const bool first = !any || k-1 != newest;
    newest = k-1, any = true;
    if (first) c.shown(frames[newest].second/1000, (at+1000)/1000);
    const double ahead = c.ahead(frames[newest].second/1000, (at+1000)/1000);
    shown = truth[newest] + ahead*period; // The moment of the program that the picture shows.
    if (last >= 0 && at > 3000) { const double e = std::fabs(shown-last - refresh); worst = std::max(worst, e), sum += e, ++n, moved += ahead != 0; }
    last = shown;
  }
  printf("clock %.2f %.2f: steps off by %.2f ms, at most %.2f, ahead in %d%%, period %.2f\n", period, refresh, sum/n, worst, 100*moved/n, c.period()*1000);
}
static void way() {
  Way w;
  std::string timed;
  auto shown = [&](int n, double after, int hitch = 0) { for (int i = 0; i < n; ++i) w.appeared((hitch && i % hitch == 0 ? .0145 : after) + roll(0, .001), 1/120.); timed += w.timed() ? '1' : '0'; };
  // A window; the whole display, where every third picture waits long; told a time, all wait long; still the same size; a window; the same one.
  w.covers(1512, 949), shown(100, .0145), w.covers(1512, 982), shown(20, .001, 3), shown(40, .001, 3), shown(100, .023), w.covers(1512, 982), shown(5, .023), w.covers(1200, 753), shown(100, .0145), shown(100, .0060);
  printf("timed %s\n", timed.c_str());
}
static void rate() {
  Rate r;
  std::string changes;
  auto ticks = [&](int n, double refresh, int hitch = 0) { int c = 0; for (int i = 1; i <= n; ++i) c += r.tick(hitch && i % hitch == 0 ? 3*refresh : refresh); changes += std::to_string(c); };
  ticks(60, 1/60.), ticks(60, 1/120., 4), ticks(200, 1/120.), ticks(60, 1/60.);
  int small = 0;
  for (int i = 0; i < 200; ++i) small += r.tick(1/60. + roll(-.0004, .0004)); // A display is not exact.
  changes += std::to_string(small);
  printf("rate changes %s, %.2f ms\n", changes.c_str(), r.refresh()*1000);
}
// The system's queue: it takes one picture at each refresh and shows it one later. When it misses a refresh, the queue is
// one longer for good. `holds`: for how many refreshes it stays as short as it can be.
static void stairs(const char *name, double hitches, int holds, bool calm) {
  Stairs s;
  std::deque<int> queue;
  int out = 0, high = 0, most = 0, late = 0, brief = 0;
  const int all = 120*600;
  for (int r = 0; r < all; ++r) {
    brief = queue.size() > 1 ? 0 : brief+1;
    const bool hitch = roll(0, 1) < hitches || (holds && brief > holds); // The second: it does not stay so short here.
    if (!hitch && !queue.empty()) s.seen(r - queue.front()), queue.pop_front();
    const bool leave = r % 2 && s.leaveOut(r/120., calm);
    if (leave) ++out; else if (queue.size() < 3) queue.push_back(r); // There are three drawables.
    high += queue.size() > 1, most = std::max(most, int(queue.size()));
    if (r > all/2) late += leave;
  }
  printf("stairs %s: too long in %d%% of the time, at most %d, left out %d, of them late %d\n", name, 100*high/all, most, out, late);
}
// A GPU that is busy with a game: the work takes `usual` ms, one time in thirty 1.5 more. In time is 3 ms after the refresh.
static void lead(const char *name, double usual) {
  Stairs s;
  Lead l;
  std::deque<int> queue;
  int slips = 0, high = 0;
  double sum = 0;
  const int all = 120*300, half = all/2;
  for (int r = 0; r < all; ++r) {
    const double begins = l.at(r/120.), takes = usual + roll(-.3, .3) + (roll(0, 1) < 1/30. ? 1.5 : 0);
    const bool slip = queue.size() < 2 && takes > 3 + begins*1000;
    if (!slip && !queue.empty()) s.seen(r - queue.front()), queue.pop_front();
    if (r % 2 && s.leaveOut(r/120., true)) l.slipped(r/120.); else if (queue.size() < 3) queue.push_back(r);
    if (r >= half) slips += slip, high += queue.size() > 1, sum += begins*1000;
  }
  printf("lead %s: begins %.1f ms before, %.1f slips a minute, too long in %d%%\n", name, sum/half, slips/2.5, 100*high/half);
}
static void twice() { // Chosen, but there was no drawable, and meanwhile another frame is done.
  Ring r;
  bool first;
  const int a = r.take();
  r.draw(a, 1/60.);
  const int b = r.take();
  r.draw(b, 1/60.), r.finish(a), r.finish(b);
  std::string seen;
  int last = -1;
  for (int t = 0; t < 8; ++t) {
    const int i = r.choose(t/120., 1/120., first);
    const bool lost = t == 0 || t == 3; // No drawable at these.
    seen += i < 0 ? '-' : char((r.number(i) == 1 ? 'a' : 'b') - (first ? 32 : 0));
    if (i >= 0) { if (!lost) r.shown(i, t/120.), last = i; r.release(i); }
  }
  const int c = r.take();
  r.draw(c, 0), r.finish(c, false);
  const int left = r.choose(1, 1/120., first);
  printf("twice: %s, after an error still the last one %d\n", seen.c_str(), left == last && !first);
}
static void ring(bool waits) {
  Ring r;
  std::vector<int> drawing;           // On the GPU, in order.
  std::set<int> reading, bad;
  std::vector<int> reads;
  uint64_t last = 0, skipped = 0, given = 0, shown = 0, full = 0, count = 0, failed = 0;
  for (int step = 0; step < 200000; ++step) {
    const int what = int(roll(0, 4)), rest = step/2000 % 5;  // The display sleeps every fifth stretch.
    if (what == 0 && drawing.size() < 3 && (!waits || r.waiting() < 2)) {
      const int i = r.take();
      if (i < 0) { ++full; continue; }
      if (reading.count(i) || std::count(drawing.begin(), drawing.end(), i)) { puts("ring: a frame in use was given away"); return; }
      if (roll(0, 1) < .1) { r.drop(i); continue; }
      r.draw(i, waits ? 1. : 0.), drawing.push_back(i), ++given, ++count;
      if (r.number(i) != count) { puts("ring: wrong number"); return; }
    } else if (what == 1 && !drawing.empty()) {
      const bool good = roll(0, 1) > .02;
      if (!good) bad.insert(int(r.number(drawing.front()))), ++failed;
      r.finish(drawing.front(), good), drawing.erase(drawing.begin());
    } else if (what == 2 && rest != 4 && reads.size() < 2) {
      bool first;
      const int i = r.choose(step, .5, first);
      if (i < 0) continue;
      if (std::count(drawing.begin(), drawing.end(), i) || bad.count(int(r.number(i)))) { puts("ring: an unfinished frame was shown"); return; }
      if (r.number(i) < last || first != (r.number(i) > last) || (!waits && r.newer(i))) { puts("ring: an old frame was shown"); return; }
      if (roll(0, 1) < .2) { r.release(i); continue; } // No drawable. Its turn is not over.
      for (uint64_t n = last+1; n < r.number(i); ++n) skipped += !bad.count(int(n));
      shown += first, r.shown(i, step);
      last = r.number(i), reading.insert(i), reads.push_back(i);
    } else if (what == 3 && !reads.empty()) { const int i = reads.front(); reads.erase(reads.begin()); r.release(i); if (!std::count(reads.begin(), reads.end(), i)) reading.erase(i); }
    if (roll(0, 1) < .0002) { r.forget(); bool first; if (r.choose(step, .5, first) >= 0) { puts("ring: something was left"); return; } last = count; }
  }
  printf("ring %s: given %d shown %d failed %d, skipped %s, full %.2f%%\n", waits ? "waits" : "free", int(given > 2000), int(shown > 1000), int(failed > 100), skipped ? "some" : "none", 100.*full/(given+full));
}
// A program at 60 on a display of 120 that stops in the middle of a turn, and one that only has a frame of 60 ms.
static void stops() {
  Clock c;
  Ring r;
  bool first;
  int current = -1, drawn = 0, last = -1;
  double turned = 0, step = 0, start = 0;
  bool moved = false;
  std::string late;
  for (int t = 0; t < 400; ++t) {
    const double at = 1 + t/120.;
    if (t % 2 == 0 && t < 200 && !(t > 100 && t < 107)) {
      const int i = r.take();
      start = c.frame(at-.02), r.draw(i, 0), r.finish(i);
    }
    const int i = r.choose(at, 1/120., first);
    if (i < 0) continue;
    if (first) c.shown(start, at), current = i;
    const double k = c.goes(start, at)*c.ahead(start, at); // Frames ahead: with even motion also how far it is turned.
    if (t > 60) step = std::max(step, turned > k ? turned-k-(first ? 1 : 0) : 0);
    if (first || moved || k > 0) { r.shown(i, at), moved = k > 0, ++drawn; if (t >= 200) last = t; }
    if (t == 98 || t == 99 || t == 104 || t == 106) late += std::to_string(std::lround(k*100)) + ' ';
    if (t == 203 || t == 208) late += std::to_string(std::lround(k*100)) + ' ';
    turned = k;
    r.release(i);
  }
  printf("stops: ahead %s%%, the last picture at refresh %d of the rest, back by %.2f frames at most in one, still there %d\n", late.c_str(), last-199, step, current == r.showing());
}
static void odd() { // Now and then one picture comes late, and the next one does not: nothing has piled up.
  Stairs s;
  int out = 0;
  for (int r = 0; r < 7200; ++r) s.seen(r % 5 ? 1 : 2), out += s.leaveOut(r/120., true);
  printf("odd: left out %d\n", out);
}
int main(int, char **a) {
  const std::string what = a[1];
  if (what == "clock") clock(1000/60., 1000/120., 0, 20), clock(1000/60., 1000/120., .8, 20), clock(1000/60.01, 1000/119.9, .4, 22), clock(1000/50., 1000/120., .4, 22), clock(1000/60., 1000/60., .3, 20), clock(1000/30., 1000/120., .4, 30), way(), rate();
  if (what == "ring") ring(false), ring(true), twice(), stops();
  if (what == "stairs") odd(), stairs("quiet", 0, 0, true), stairs("hitches", .002, 0, true), stairs("turning", .002, 0, false), stairs("steep", 0, 5, true), lead("easy", 1.2), lead("usual", 1.7), lead("busy", 3.4), lead("heavy", 5);
}
"""


class LateDisplay(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        folder = Path(cls.folder.name)
        (folder / "late.cpp").write_text(PROBE)
        subprocess.run([shutil.which("xcrun"), "clang++", "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-I", str(RENDERER), str(folder / "late.cpp"), "-o", str(folder / "late")], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def run_tool(self, what):
        return subprocess.run([Path(self.folder.name) / "late", what], check=True, capture_output=True, text=True).stdout.splitlines()

    def test_the_time_of_a_picture(self):
        """The motion on the display is as even as the refreshes, for frames that come early and late, and at other rates."""
        *lines, way, rate = self.run_tool("clock")
        self.assertEqual(way, "timed 0011100")
        self.assertEqual(rate, "rate changes 01010, 16.67 ms")  # Not by hitches, nor by a little.
        for line, most in zip(lines, (.05, 1.2, 2.5, 2, .05, 1)):
            mean, worst, period, found = map(float, re.search(r"^clock ([\d.]+) .* by ([\d.]+) ms, at most ([\d.]+), .* period ([\d.]+)$", line).group(2, 3, 1, 4))
            self.assertLess(mean, .5, line)
            self.assertLess(worst, most, line)
            self.assertAlmostEqual(period, found, delta=.1)

    def test_frames_in_use(self):
        free, waits, twice, stops = self.run_tool("ring")
        self.assertRegex(free, r"^ring free: given 1 shown 1 failed 1, skipped some, ")
        self.assertRegex(waits, r"^ring waits: given 1 shown 1 failed 1, skipped none, full 0\.00%$")
        # A frame that found no drawable has its turn at the next refresh, and all of its time then.
        self.assertEqual(twice, "twice: AAaBBbbb, after an error still the last one 1")

    def test_a_program_that_stops(self):
        """Two frames' time without a new frame, then back to the last one within a few refreshes, and nothing is drawn any more."""
        line = self.run_tool("ring")[3]
        ahead, last, step, there = re.match(r"stops: ahead ([-\d ]+)%, the last picture at refresh (\d+) .* by ([\d.]+) frames .* there (\d)", line).groups()
        self.assertEqual(ahead.split()[:2], ["0", "50"])  # As long as it goes on: a frame, and half a frame later.
        self.assertEqual(ahead.split()[-1], "0")
        self.assertLessEqual(int(last), 9)
        self.assertLess(float(step), .5)
        self.assertEqual(there, "1")

    def test_a_queue_that_got_longer(self):
        """A refresh is left out to make it short again, and not for ever where it does not stay short."""
        quiet, hitches, turning, steep = [tuple(map(int, re.search(r"in (\d+)% .* most (\d+), left out (\d+), .* late (\d+)$", line).groups())) for line in self.run_tool("stairs")[1:5]]
        self.assertEqual(self.run_tool("stairs")[0], "odd: left out 0")
        self.assertEqual(quiet, (0, 1, 0, 0))
        self.assertLess(hitches[0], 25)       # 14 hitches a minute for ten minutes, each for good without this.
        self.assertLess(hitches[2], 160)
        self.assertLess(turning[0], 45)
        self.assertGreater(steep[0], 90)      # A system that never stays quick: one try in twenty seconds.
        self.assertLess(steep[2], 40)

    def test_when_the_work_for_a_refresh_begins(self):
        """At once, as long as that is in time, and as early as the GPU needs beside a game, but not earlier."""
        easy, usual, busy, heavy = [tuple(map(float, re.search(r"begins ([\d.]+) .* ([\d.]+) slips a minute, too long in (\d+)%", line).groups())) for line in self.run_tool("stairs")[5:]]
        self.assertEqual(easy, (0, 0, 0))
        self.assertLess(usual[0], 1.5)  # One in thirty takes 3.2 ms there.
        self.assertLess(usual[2], 2)
        for begins, slips, long in (busy, heavy):
            self.assertLess(slips, 8)
            self.assertLess(long, 8)
        self.assertLess(busy[0], 2.8)
        self.assertLess(heavy[0], 4.8)


if __name__ == "__main__":
    unittest.main()
