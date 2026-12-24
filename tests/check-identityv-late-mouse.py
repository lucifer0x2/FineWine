"""The late camera's view of the mouse: which movement a frame knows, how the camera answers it, where the camera hangs, and
when to let go. A made-up program with a made-up hand. Host only, no Wine, no GPU."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

RENDERER = Path(__file__).resolve().parents[1] / "scripts/identityv/render"
# hand KIND RATE: ten seconds of a third-person program at 60 FPS. A hand moves a mouse of RATE Hz, the character runs in
# bows. At every refresh of 120 Hz: the late camera against the one the program would have with this moment's hand, and
# the character's place on the picture. One line for each second.
PROBE = r"""
#include "LateAim.hpp"
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
using namespace dxmt::late;
static double slowly = 1, crawl = 1; // How fast the hand is in the sixth and in the seventh second.
static bool even = false;
static double hand(double t, int axis) { // Counts since the start, in seconds.
  if (t > 5) t = t < 6 ? 5 + (t-5)*slowly : t < 7 ? 5 + slowly + (t-6)*crawl : t - 2 + slowly + crawl;
  if (even) return axis ? 0 : 900*t;
  return axis ? 120*std::sin(t*1.9) + 40*std::sin(t*5.3+1) : 900*std::sin(t*1.3) + 260*std::sin(t*3.7+.5) + 500*t;
}
// A mouse of 125 Hz on a display of 120: whole movements would come 1, 1, 1, 0 or 2 to a refresh.
static void steps() {
  double worst = 0, most = 0;
  for (double from : {1003., 1040., 1100.}) {
    Movements all;
    double last = 0;
    for (int n = 1; n < 220; ++n) all.add({n*8., 5, -3, n*8.});
    for (int r = 0; r < 80; ++r) {
      const double now = 1050 + r*1000/120., to = now - all.delay();
      const auto m = all.smooth(from, to);
      const double known = 5*std::floor(std::max(from, 0.)/8); // What a program has got by then.
      worst = std::max({worst, std::fabs(known + m.x - 5*to/8), std::fabs(known*-.6 + m.y + 3*to/8)});
      if (r) most = std::max(most, std::fabs(m.x - last - 5*1000/120./8));
      last = m.x;
    }
  }
  Movements whole;
  for (int n = 1; n < 220; ++n) whole.add({n*8., 5, -3, n*8.});
  printf("steps: %.4f counts beside the hand, %.4f uneven, delay %.1f, a frame gets %.0f\n", worst, most, whole.delay(), whole.sum(800, 816).x);
}
// Two sources of movement whose times cross: a driver's event has its own, a program's own comes with the clock.
static void order() {
  Movements all;
  for (double t : {90., 110., 100., 112., 105.}) all.add({t, t, 1, t});
  Movements far; // 50 ms late: an order by arrival would end a sum before it.
  for (double t : {100., 200., 150., 210.}) far.add({t, t, 1, t});
  printf("order: %.0f %.0f %.0f %.0f, %.0f\n", all.sum(105, 112).x, all.sum(95, 105).x, all.sum(0, 200).y, all.smooth(0, 200).x, far.sum(195, 205).x + far.sum(140, 160).x);
}
// A camera that keeps .4 of its last turn, 13 ms after a frame, without new movement: one frame ahead.
static void frames() {
  double out[2];
  for (int e = 0; e < 2; ++e) {
    const double early = e ? 10 : 0;
    Movements all;
    Mouse m;
    double turn = 0, t = 1000;
    std::mt19937 dice(5);
    for (int f = 0; f < 200; ++f, t += 1000/60.) {
      const double counts = f < 199 ? std::round(std::uniform_real_distribution<double>(-40, 40)(dice)) : 0;
      if (counts != 0) all.add({t-2, counts, 0, t-2-early});
      turn = .4*turn + .001*counts;
      m.frame(turn, 0, true, {t-1-early, 0, 0, 0}, 1000/60., all);
    }
    out[e] = m.ahead(t - 1000/60. + 13, all).yaw/turn;
  }
  printf("frames: %.2f of the last turn, %.2f with early messages\n", out[0], out[1]);
}
int main(int, char **a) {
  const std::string kind = a[1];
  if (kind == "frames") { frames(); return 0; }
  if (kind == "steps") { steps(); return 0; }
  if (kind == "order") { order(); return 0; }
  const double step = 1/std::atof(a[2]), period = 1/60., gain = -.0011, tilt = -.0008, start = 5;
  auto is = [&](const char *k) { return kind == k; };
  even = is("even");
  const double early = is("early") ? 10 : 0; // The messages' times against the clock, for the whole session.
  slowly = is("rests") || is("away") ? 0 : is("quiet") ? .15 : 1;
  crawl = is("away") ? .1 : 1;
  Movements moved;
  Aim aim;
  double yaw = .4, pitch = -.25, fromYaw = 0, fromPitch = 0, knownX = 0, knownY = 0, lateX = 0, lateY = 0, olderX = 0, olderY = 0, bow = 0;
  double sums[3]{}, farthest = 0;
  long sent = 0; // Movements. Wine's clock has whole milliseconds.
  auto when = [&](long n) { return std::floor(n*step*1000 + .5); };
  int count = 0, used = 0, refresh = 0, beyond = 0, wrong = 0;
  V3 place{30, 0, -12};
  View before, now;
  auto camera = [&](double y, double p, V3 at) {
    const double metre = 10, reach = is("first") ? 0 : 4.4;
    View v;
    v.forward = {std::sin(y)*std::cos(p), std::sin(p), std::cos(y)*std::cos(p)};
    const V3 r = unit(cross({0,1,0}, v.forward)), u = cross(v.forward, r);
    v.eye = at + V3{0, 15, 0} - v.forward*(reach*metre) + r*(is("first") ? 0 : 6);
    v.right = r*.83, v.up = u*.52, v.a = 1, v.b = -3, v.metre = metre, v.valid = true;
    return v;
  };
  auto pixel = [](const View &v, V3 p) { // Of a picture 3024 wide.
    const V3 d = p - v.eye; const double w = dot(d, v.forward);
    return V3{dot(d, v.right)/dot(v.right, v.right)/w*1512, dot(d, v.up)/dot(v.up, v.up)/w*949, 0};
  };
  for (int f = 0; f < 600; ++f) {
    const double t = f*period;
    while ((sent+1)*step <= t) { // Whole counts, as a mouse has them.
      ++sent;
      const double x = std::round(hand(sent*step, 0)) - knownX, y = std::round(hand(sent*step, 1)) - knownY;
      knownX += x, knownY += y;
      if (x || y) moved.add({when(sent), x, y, when(sent)-early});
    }
    const double x = is("behind") ? olderX : knownX, y = is("behind") ? olderY : knownY; // The second works a frame ahead.
    olderX = knownX, olderY = knownY;
    const bool shut = kind.starts_with("unread") && t > start && t < start+2; // The program does not ask.
    const bool skipped = is("skips") && f % 20 == 7; // One frame without a look at the mouse, the next one gets it all.
    const bool deaf = shut || ((is("menu") || is("quiet")) && t > start && t < start+1) || (is("away") && t > start+.5 && t < start+2);
    const double g = is("changed") && t > start ? 1.6*gain : gain;
    double dy = deaf ? 0 : g*(x-lateX), dp = deaf ? 0 : tilt*(y-lateY);
    if (skipped) dy = dp = 0; else lateX = x, lateY = y;
    if (is("smooth")) fromYaw = dy = .4*fromYaw + .6*dy, fromPitch = dp = .4*fromPitch + .6*dp;
    if (is("alone")) dy = .012*std::sin(t*2), dp = 0;                 // The camera moves, but not by the mouse.
    yaw += dy;
    if (is("ends")) pitch = std::clamp(pitch + dp, -.29, -.21); else pitch += dp;
    if (is("cut") && f == 300) yaw += 2, place = place + V3{300, 0, 40};
    bow += .02*std::sin(t*.9);
    const V3 way = V3{std::sin(bow), 0, std::cos(bow)}*((t > 1 ? .7 : .7*t)*(even ? 1 + .15*std::sin(t*9) : 1));
    const V3 way2 = is("jolts") ? V3{3*std::sin(f*1.9), 0, 3*std::sin(f*2.3+1)} : V3{};
    place = place + way + way2;
    before = now, now = camera(yaw, pitch, place);
    static double read = 0, got = 0;
    if (!shut && !skipped) read = when(sent)-early, got = when(sent);
    if (is("cut") && f == 300) before.valid = false;
    aim.frame(now, before, {&moved, {kind == "unread-poll" ? 0 : read, kind == "unread-poll" ? got : t*1000, kind == "unread-poll" ? t*1000 : got, t*1000+3}, period*1000});
    for (int half = 0; half < 2; ++half, ++refresh) {
      const double seen = t + half*period/2 + .025; // The hand goes on while the frame is drawn.
      Movements all = moved;
      double kx = knownX, ky = knownY;
      for (long s = sent; (s+1)*step <= seen;) {
        ++s;
        const double nx = std::round(hand(s*step, 0)) - kx, ny = std::round(hand(s*step, 1)) - ky;
        kx += nx, ky += ny;
        if (nx || ny) all.add({when(s), nx, ny, when(s)-early});
      }
      const auto s = aim.at(half*.5, &all, seen*1000);
      const auto less = aim.at(half*.5, &all, seen*1000, .5), none = aim.at(half*.5, &all, seen*1000, 0); // The program has stopped.
      if (none.moved || (s.late && s.turned < 4.9 && std::fabs(less.turned - .5*s.turned) > .02)) ++wrong;
      const double then = seen - all.delay()/1000;
      const double wantYaw = yaw + (deaf || is("alone") ? 0 : g*(hand(then, 0) - lateX));
      double wantPitch = pitch + (deaf || is("alone") ? 0 : tilt*(hand(then, 1) - lateY));
      if (is("ends")) wantPitch = std::clamp(wantPitch, -.29, -.21);
      const double past = std::asin(s.camera.forward.y) - std::clamp(std::asin(s.camera.forward.y), -.29, -.21);
      if (is("ends") && std::fabs(past) > 2e-4) ++beyond;
      const V3 there = place + way*(half*.5);
      const View want = camera(wantYaw, wantPitch, there), hold = now;
      const double error = degrees(length(turnBetween(s.camera, want))), plain = degrees(length(turnBetween(hold, want)));
      farthest = std::max(farthest, s.turned);
      sums[0] += error*error, sums[1] += plain*plain;
      const V3 body = pixel(s.camera, there + V3{0, 10, 0}) - pixel(want, there + V3{0, 10, 0});
      if (!is("first")) sums[2] += dot(body, body);
      used += s.late;
      ++count;
    }
    if (f % 60 == 59) {
      printf("%d late %.2f plain %.2f degrees, character off %.1f px, used %d%%, way %d, arm %.2f %.2f %.2f\n", f/60, std::sqrt(sums[0]/count), std::sqrt(sums[1]/count), std::sqrt(sums[2]/count), 100*used/count,
             aim.hand().way(), aim.hangs().inCamera().x/10, aim.hangs().inCamera().y/10, aim.hangs().inCamera().z/10);
      sums[0] = sums[1] = sums[2] = count = used = 0;
    }
  }
  printf("farthest %.2f %d %d\n", farthest, beyond, wrong);
}
"""


class LateMouse(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        folder = Path(cls.folder.name)
        (folder / "hand.cpp").write_text(PROBE)
        subprocess.run([shutil.which("xcrun"), "clang++", "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-I", str(RENDERER), str(folder / "hand.cpp"), "-o", str(folder / "hand")], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def seconds(self, kind, rate=1000):
        out = subprocess.run([Path(self.folder.name) / "hand", kind, str(rate)], check=True, capture_output=True, text=True).stdout
        rows = []
        *lines, last = out.splitlines()
        self.beyond = int(last.split()[2])
        if kind != "ends":  # There the end of the way is not halved.
            self.assertEqual(last.split()[3], "0", "the way back to a frame that stays")
        self.assertLessEqual(float(last.split()[1]), 5)
        for line in lines:
            w = line.replace("%", "").replace(",", "").split()
            rows.append({"late": float(w[2]), "plain": float(w[4]), "character": float(w[8]), "used": int(w[11]), "way": int(w[13]), "arm": tuple(map(float, w[15:18]))})
        self.assertEqual(len(rows), 10)
        return rows

    def follows(self, rows, share, pixels=5):
        """The late camera is at the hand. A turn of more than 5 degrees is cut there, so the fastest seconds may miss some."""
        for r in rows:
            self.assertGreater(r["used"], 85, r)
            self.assertLess(r["late"], share*r["plain"] + max(0, r["plain"]-2.5)*.6, r)
            self.assertLess(r["character"], pixels, r)

    def test_a_program_that_reads_its_messages(self):
        for rate in (1000, 250, 125):
            rows = self.seconds("message", rate)
            self.follows(rows[2:], .07)
            self.assertAlmostEqual(rows[-1]["arm"][2], 4.4, delta=.2)  # Metres behind the character, and beside it.
            self.assertAlmostEqual(rows[-1]["arm"][0], -.6, delta=.25)
        self.follows(self.seconds("message", 60)[3:], .25)

    def test_messages_whose_times_are_early(self):
        """The Mac driver's clock may be up to 16 ms behind Wine's for a whole session. As good as with exact times."""
        for rate in (1000, 125):
            for early, exact in zip(self.seconds("early", rate)[2:], self.seconds("message", rate)[2:]):
                self.assertLess(early["late"], exact["late"] + .01, early)
                self.assertEqual(early["way"] % 4, 0)

    def test_a_program_that_works_a_frame_ahead(self):
        rows = self.seconds("behind")
        self.follows(rows[2:], .07)
        self.assertEqual({r["way"] for r in rows[2:]}, {4})  # The last message, one frame before.

    def test_a_program_that_smooths(self):
        self.follows(self.seconds("smooth")[2:], .15)

    def test_a_camera_without_an_arm(self):
        rows = self.seconds("first")
        self.follows(rows[2:], .07)
        self.assertLess(max(map(abs, rows[7]["arm"])), .2)

    def test_a_hand_that_rests(self):
        self.follows(self.seconds("rests")[2:5] + self.seconds("rests")[6:], .07)

    def test_a_menu(self):
        """The program does not listen for a second. The mouse is let go within two frames, and taken again soon after."""
        rows = self.seconds("menu")
        self.assertLess(rows[5]["used"], 4)
        self.assertLess(rows[5]["late"], .1)
        self.follows(rows[7:], .07)

    def test_a_menu_while_the_hand_is_slow(self):
        """Little is missed then, against the fast turns before. It is let go all the same."""
        rows = self.seconds("quiet")
        self.assertLess(rows[5]["used"], 8)
        self.follows(rows[7:], .07)

    def test_a_menu_that_opens_while_the_hand_rests(self):
        """What was learned before the rest says nothing about a camera that does not answer after it: two frames of 60."""
        rows = self.seconds("away")
        self.assertLessEqual(rows[6]["used"], 4)
        self.follows(rows[8:], .07)

    def test_a_menu_that_does_not_read_the_mouse(self):
        """The hand goes on, the camera stands and the program does not ask. Nothing is missed then, so nothing says that it is
        wrong, but nothing will come of it either: two frames of 60 may be turned."""
        for kind in ("unread", "unread-poll"):
            rows = self.seconds(kind)
            self.assertLessEqual(rows[5]["used"], 4, kind)
            self.assertLessEqual(rows[6]["used"], 4, kind)
            self.follows(rows[8:], .07)

    def test_a_frame_without_a_look_at_the_mouse(self):
        for r in self.seconds("skips")[2:]:
            self.assertGreater(r["used"], 97, r)  # Not let go, not even for that frame.

    def test_how_many_frames_a_hand_is_ahead(self):
        """Counted by the clock. A message that says it is 10 ms older than it is does not make one more."""
        line = subprocess.run([Path(self.folder.name) / "hand", "frames"], check=True, capture_output=True, text=True).stdout.strip()
        self.assertEqual(line, "frames: 0.40 of the last turn, 0.40 with early messages")

    def test_movements_whose_times_cross(self):
        line = subprocess.run([Path(self.folder.name) / "hand", "order"], check=True, capture_output=True, text=True).stdout.strip()
        self.assertEqual(line, "order: 222 205 5 517, 350")

    def test_a_character_that_is_thrown_about(self):
        """Then nobody knows how long the camera's arm is, and the mouse must not turn it about a wrong point."""
        for r in self.seconds("jolts")[1:]:
            self.assertEqual(r["used"], 0, r)

    def test_a_turn_so_even_that_it_says_nothing_about_the_arm(self):
        """A character that runs faster and slower meanwhile is not taken for a short or a long arm."""
        for r in self.seconds("even")[1:]:
            self.assertLess(r["character"], 6, r)

    def test_the_steps_of_a_mouse(self):
        line = subprocess.run([Path(self.folder.name) / "hand", "steps"], check=True, capture_output=True, text=True).stdout.strip()
        self.assertEqual(line, "steps: 0.0000 counts beside the hand, 0.0000 uneven, delay 8.0, a frame gets 10")

    def test_another_speed_of_the_mouse(self):
        rows = self.seconds("changed")
        self.assertLess(rows[5]["used"], 80)
        for r in rows[5:7]:  # Never worse than no late camera while it learns.
            self.assertLess(r["late"], r["plain"])
        self.follows(rows[8:], .07)

    def test_a_camera_that_moves_by_itself(self):
        self.assertEqual({r["used"] for r in self.seconds("alone")}, {0})

    def test_the_end_of_the_way_up_and_down(self):
        """The camera stops there and the mouse goes on. Only the first time, when nobody knows the end, a picture passes it."""
        rows = self.seconds("ends")
        self.assertLessEqual(self.beyond, 4)
        self.follows(rows[3:], .2)

    def test_a_cut(self):
        self.follows(self.seconds("cut")[6:], .07)


if __name__ == "__main__":
    unittest.main()
