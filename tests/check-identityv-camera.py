"""The search for the camera on made-up constant buffers, and the sums of its check. Host only, no Wine, no GPU."""
from pathlib import Path
import subprocess
import tempfile
import unittest

RENDERER = Path(__file__).resolve().parents[1] / "scripts/identityv/render"
# find KIND OPTIONS...: 40 frames of a turning camera with 60 draws each. Prints the search and the worst errors.
PROBE = r"""
#include "CameraCheck.hpp"
#include <cstdlib>
#include <random>
#include <set>
using namespace dxmt::camera;
static std::mt19937 dice(7);
static double roll(double a, double b) { return std::uniform_real_distribution<double>(a, b)(dice); }
static Matrix unit() { Matrix m{}; for (int i = 0; i < 4; ++i) m.m[i][i] = 1; return m; }
static Matrix turn(double yaw, double pitch) {
  double c = std::cos(yaw), s = std::sin(yaw), d = std::cos(pitch), t = std::sin(pitch);
  Matrix a = unit(), b = unit();
  a.m[0][0] = c, a.m[0][2] = s, a.m[2][0] = -s, a.m[2][2] = c;
  b.m[1][1] = d, b.m[1][2] = -t, b.m[2][1] = t, b.m[2][2] = d;
  return a*b;
}
static Matrix shift(double x, double y, double z) { Matrix m = unit(); m.m[0][3] = x, m.m[1][3] = y, m.m[2][3] = z; return m; }
static Matrix sized(double s) { Matrix m = unit(); for (int i = 0; i < 3; ++i) m.m[i][i] = s; return m; }
static Matrix lens(double degrees, double ratio, double n, double f, bool reversed, bool left, double jx, double jy) {
  Matrix p{};
  double t = 1/std::tan(degrees*3.14159265358979/360), w = left ? 1 : -1;
  p.m[0][0] = t/ratio, p.m[1][1] = t, p.m[3][2] = w, p.m[0][2] = jx*w, p.m[1][2] = jy*w;
  double a = reversed ? (f ? n/(n-f) : 0) : (f ? f/(f-n) : 1), b = reversed ? (f ? -n*f/(n-f) : n) : -n*(f ? f/(f-n) : 1);
  p.m[2][2] = a*w, p.m[2][3] = b;
  return p;
}
struct Buffer {
  std::vector<float> v;
  Buffer(unsigned bytes) : v(bytes/4) {}
  void put(unsigned at, const Matrix &m, bool columns, bool three = false) {
    for (int r = 0; r < (three ? 3 : 4); ++r) for (int c = 0; c < 4; ++c) v[at/4 + (columns ? c*4+r : r*4+c)] = float(m.m[r][c]);
  }
};
int main(int count, char **a) {
  std::string kind = a[2];
  std::set<std::string> on(a+3, a+count);
  auto has = [&](const char *n) { return on.count(n) != 0; };
  const bool columns = has("columns"), left = has("left"), reversed = has("reversed");
  Finder finder;
  double worstEye = 0, worstLook = 0, worstLens = 0, worstShare = 1;
  unsigned searches = 0, valid = 0, choices = 0;
  std::string first, last;
  for (int frame = 0; frame < 40; ++frame) {
    const double yaw = frame*.013, pitch = -.3+.002*frame, far = has("endless") ? 0 : 800;
    const double jx = has("jitter") ? roll(-.0009, .0009) : 0, jy = has("jitter") ? roll(-.0009, .0009) : 0;
    const Matrix place = shift(120+frame*.07, 6.5, -340+frame*.02)*turn(yaw, pitch), projection = lens(52, 1.6, .2, far, reversed, left, jx, jy);
    Matrix view;
    invert(place, view);
    if (left) { Matrix flip = unit(); flip.m[2][2] = -1; view = flip*view; }
    const Matrix whole = projection*view;
    Matrix wholeBack, viewBack;
    invert(whole, wholeBack), invert(view, viewBack);
    const bool moved = has("moves") && frame >= 20;
    finder.begin(1.594, false);
    std::vector<Buffer> keep;
    keep.reserve(400);
    Buffer &shared = keep.emplace_back(512);
    Matrix shadow = unit(), flat = unit();
    shadow.m[0][0] = shadow.m[1][1] = .02, shadow.m[2][2] = .01, shadow.m[2][3] = .4;
    flat.m[0][0] = 2./1600, flat.m[1][1] = -2./1000, flat.m[0][3] = -1, flat.m[1][3] = 1;
    shared.put(0, unit(), columns);
    shared.put(64, shadow*turn(.4, .9), columns);
    shared.put(128, flat, columns);
    shared.put(192, lens(90, 1, .1, 50, false, left, 0, 0)*view, columns); // A cube map's side.
    const unsigned at = moved ? 336 : 272;
    if (kind == "combined") shared.put(at, whole, columns);
    if (kind == "inverse") shared.put(at, wholeBack, columns);
    if (kind == "separate") shared.put(at, projection, columns), shared.put(at+64, has("back") ? viewBack : view, columns, has("three"));
    if (kind == "backwards") { Matrix p; invert(projection, p); shared.put(at, p, columns); shared.put(at+64, view, columns); }
    for (int i = 0; i < 60; ++i) {
      const Matrix world = shift(roll(80, 160), roll(0, 9), roll(-380, -300))*turn(roll(0, 6), 0)*sized(has("sizes") ? roll(.5, 2) : 1);
      Buffer &own = keep.emplace_back(i%3 ? 256 : 320), &bones = keep.emplace_back(48*40);
      const unsigned head = i%3 ? 0 : 80; // Shaders do not agree on the offset.
      if (kind == "object" || kind == "alone") own.put(head, whole*world, columns);
      if (kind != "alone") own.put(head+64, world, columns);
      if (i%7 == 0) for (int b = 0; b < 40; ++b) bones.put(b*48, world*shift(0, b*.05, 0)*turn(roll(-1, 1), roll(-1, 1)), false, true);
      const bool other = has("weapon") && i%5 == 0; // Some draws have another camera.
      Buffer &mine = keep.emplace_back(shared);
      if (other) mine.put(at, lens(35, 1.6, .05, 20, reversed, left, 0, 0)*view, columns);
      const Bound bound[] = {{unsigned(moved ? 5 : 2), 512, other ? mine.v.data() : shared.v.data()}, {4, i%3 ? 256u : 320u, own.v.data()}, {7, 48*40, bones.v.data()}};
      finder.draw(bound);
    }
    const bool looking = finder.searching();
    bool fresh;
    auto cameras = finder.end(fresh);
    searches += looking;
    if (fresh) {
      choices = finder.known();
      last = finder.describe(0);
      if (first.empty()) first = last;
    }
    // The right one among the choices, as the check on real frames would pick it.
    double eye = 1e9, look = 1e9, glass = 1e9, share = 0;
    for (unsigned k = 0; k < finder.known(); ++k) {
      auto &c = cameras[k];
      if (!c.valid) continue;
      auto p = pose(c.matrix, c.lens);
      double e = 0, l = 0;
      for (int i = 0; i < 3; ++i) e = std::max(e, std::abs(p.eye[i]-place.m[i][3])), l = std::max(l, std::abs(p.forward[i]+place.m[i][2]));
      if (e+l > eye+look) continue;
      eye = e, look = l, share = c.votes/60.;
      glass = std::max({std::abs(c.lens.nearest()/.2-1), far ? std::abs(c.lens.farthest()/far-1) : c.lens.farthest() > 1e5 || !c.lens.farthest() ? 0. : 1., std::abs(c.lens.degrees()/52-1),
          std::abs(c.lens.jitterX-jx)*1e3, std::abs(c.lens.jitterY-jy)*1e3});
      finder.prefer(k);
    }
    if (eye > 1e8) continue;
    ++valid;
    worstEye = std::max(worstEye, eye), worstLook = std::max(worstLook, look), worstLens = std::max(worstLens, glass), worstShare = std::min(worstShare, share);
  }
  if (first.empty()) first = finder.failure();
  printf("%s\n%s\n%u %u %.6f %.6f %.6f %.3f %u\n", first.c_str(), last.c_str(), valid, searches, worstEye, worstLook, worstLens, worstShare, choices);
}
"""
JUDGE = r"""
#include "CameraCheck.hpp"
#include <random>
using namespace dxmt::camera;
int main() {
  std::mt19937 dice(3);
  std::vector<Point> r(cases*gridPoints);
  Check check;
  auto fill = [&](unsigned c, float error, float shift) {
    std::lognormal_distribution<float> spread(std::log(error), 1);
    for (unsigned i = 0; i < gridPoints; ++i) r[c*gridPoints+i] = {i%50 == 0 ? Hidden : i%25 == 0 ? OffScreen : i%10 == 0 ? NoSurface : spread(dice), shift};
  };
  double now = 100;
  for (int f = 0; f < 700; ++f, now += .0333) {
    const bool moves = f%2;
    const float shift = moves ? 6.f : .01f;
    fill(0, .05f, shift), fill(1, .0004f, shift), fill(2, .3f, shift), fill(3, .3f, shift), fill(4, moves ? .02f : .0001f, 0), fill(5, .003f, shift), fill(6, .05f, shift);
    check.add(r.data(), 0, 2);
    if (f == 10) printf("early %u\n", check.best(0, 2));
    for (auto &l : check.lines(now)) printf("%s\n", l.c_str());
  }
  printf("late %u stays %u settled %d failed %d\n", check.best(0, 2), check.best(1, 2), check.settled(), check.failed());
  check.restart();
  fill(0, .02f, 0), fill(4, .02f, 0);
  int until = 0;
  while (!check.failed()) check.add(r.data(), 0, 2), ++until;
  check.restart();
  printf("fails after %d, then %d\n", until, check.failed());
}
"""


class Camera(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tools = tempfile.TemporaryDirectory()
        work = Path(cls.tools.name)
        jobs = []
        for name, text in (("probe", PROBE), ("judge", JUDGE)):
            (work / f"{name}.cpp").write_text(text)
            jobs.append(subprocess.Popen(["/usr/bin/xcrun", "clang++", "-std=c++20", "-O1", "-Wall", "-Werror", "-fsanitize=address,undefined", "-I", RENDERER, work / f"{name}.cpp", "-o", work / name]))
        if any([job.wait() for job in jobs]):
            raise RuntimeError("The probe does not compile")

    @classmethod
    def tearDownClass(cls):
        cls.tools.cleanup()

    def run_tool(self, name, *arguments):
        return subprocess.run([Path(self.tools.name) / name, *arguments], capture_output=True, text=True, check=True).stdout.splitlines()

    def found(self, *arguments, frames=39, searches=1, share=1, eye=.003, lens=3e-3):
        first, last, numbers = self.run_tool("probe", "find", *arguments)
        valid, seeks, *errors, least, self.choices = map(float, numbers.split())
        self.assertGreaterEqual(valid, frames, (arguments, first))
        self.assertEqual(seeks, searches, arguments)
        for value, limit in zip(errors, (eye, 1e-5, lens)):
            self.assertLess(value, limit, (arguments, first, numbers))
        self.assertGreaterEqual(least, share, arguments)
        return first, last

    def test_one_matrix_in_every_form(self):
        for layout in ("rows", "columns"):
            for depth in ("normal", "reversed"):
                for hand in ("right", "left"):
                    for shake in ("still", "jitter"):
                        first, _ = self.found("combined", layout, depth, hand, shake)
                        self.assertIn(f"combined at b2+272 of 512 {layout}, in 60 of 60 draws, near 0.2 far 800, FOV 52.00", first)
                        self.assertEqual(self.choices, 1)

    def test_no_far_plane(self):
        for depth in ("normal", "reversed"):
            self.found("combined", "endless", depth)

    def test_inverses(self):
        for layout in ("rows", "columns"):
            for depth in ("normal", "reversed"):
                self.assertIn("inverse", self.found("inverse", layout, depth, eye=.1, lens=.2)[0])  # 32 bits are few for this one.
                self.found("backwards", layout, depth)

    def test_projection_and_view(self):
        for layout in ("rows", "columns"):
            for back in ("", "back"):
                for depth in ("normal", "reversed"):
                    first, _ = self.found("separate", layout, back, depth)
                    self.assertIn("projection and view at b2+272", first)
        self.found("separate", "rows", "three")
        self.found("separate", "columns", "jitter")

    def test_from_object_and_world(self):
        for layout in ("rows", "columns"):
            for depth in ("normal", "reversed"):
                first, _ = self.found("object", layout, depth, "sizes", eye=.01)
                self.assertIn("object and world at b4+0 of 256", first)
                self.assertIn("also b4+80 of 320", first)  # The other shaders put it elsewhere.

    def test_some_draws_have_another_camera(self):
        self.assertIn("48 of 60 draws", self.found("combined", "weapon", share=.8)[0])

    def test_searches_again_when_it_moves(self):
        first, last = self.found("combined", "moves", frames=30, searches=2)
        self.assertIn("b2+272", first)
        self.assertIn("b5+336", last)

    def test_objects_alone_are_no_camera(self):
        text = self.run_tool("probe", "find", "alone")
        self.assertTrue(text[2].startswith("0 40 "), text)
        self.assertIn("perspective matrices in 60 draws, 60 different, 60 of them with near 0.2 far 800 FOV 52.00; buffers 2:512x60", text[0])

    def test_check(self):
        early, moving, standing, *rest, late, wrong = self.run_tool("judge")
        self.assertEqual((early, late), ("early 0", "late 1 stays 1 settled 1 failed 1"))  # Five moving frames are not enough.
        self.assertRegex(moving, r"^moving, 15\d frames, points move 6.00 px, at most 6.0. Median error and share within 1%: found (4|5)\.\d+% .*no motion (1\.[89]|2\.[01])\d+% .*one frame late 0\.(2[89]|3[01])\d*% .*a pixel off (4|5)\.\d+% .*off screen 2.0%")
        self.assertRegex(standing, r"^standing, 15\d frames, points move 0.01 px")
        self.assertEqual(len(rest), 2)
        self.assertEqual(wrong, "fails after 60, then 0")  # As bad as no motion at all.


if __name__ == "__main__":
    unittest.main()
