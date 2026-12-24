"""The search for the camera on made-up constant buffers, the sums of its check, the rule that says when a package may use it,
the contents of changed buffers and the numbers a package gets. Host only, no Wine, no GPU."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

RENDERER = Path(__file__).resolve().parents[1] / "scripts/identityv/render"
STAND_INS = Path(__file__).resolve().parent / "idvbench/match"
# find KIND OPTIONS...: 40 frames of a turning camera with 60 draws each. Prints the search and the worst errors. With `resting`
# the camera never moves, and `blind` keeps from the search which way depth runs.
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
    const int f = has("resting") ? 5 : frame;
    const double yaw = f*.013, pitch = -.3+.002*f, far = has("endless") ? 0 : 800;
    const double jx = has("jitter") ? roll(-.0009, .0009) : 0, jy = has("jitter") ? roll(-.0009, .0009) : 0;
    const Matrix place = shift(120+f*.07, 6.5, -340+f*.02)*turn(yaw, pitch), projection = lens(52, 1.6, .2, far, reversed, left, jx, jy);
    Matrix view;
    invert(place, view);
    if (left) { Matrix flip = unit(); flip.m[2][2] = -1; view = flip*view; }
    const Matrix whole = projection*view;
    Matrix wholeBack, viewBack;
    invert(whole, wholeBack), invert(view, viewBack);
    const bool moved = has("moves") && frame >= 20;
    finder.begin(1.594, false, has("blind") ? 0 : reversed ? -1 : 1);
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
    if (kind == "combined") shared.put(at, has("emptied") && frame >= 20 ? projection : whole, columns);
    if (kind == "inverse") shared.put(at, wholeBack, columns);
    if (kind == "separate") shared.put(at, projection, columns), shared.put(at+64, has("back") ? viewBack : view, columns, has("three"));
    // As seen in a waiting room: the last column of a plain matrix and three of the projection look like a camera of their own.
    if (kind == "crooked") shared.put(at-64, unit(), columns), shared.put(at, lens(52, 1.6, .2, 0, false, left, 0, 0), columns), shared.put(at+112, view, false, true);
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
#include <cstring>
#include <random>
using namespace dxmt::camera;
static std::mt19937 dice(3);
static std::vector<Point> r(cases*gridPoints);
static void fill(unsigned c, float error, float shift) {
  std::lognormal_distribution<float> spread(std::log(error), 1);
  for (unsigned i = 0; i < gridPoints; ++i) r[c*gridPoints+i] = {i%50 == 0 ? Hidden : i%25 == 0 ? OffScreen : i%10 == 0 ? NoSurface : spread(dice), shift};
}
static constexpr unsigned none = Finder::choices, late = none+1, beside = none+2;
static float roll(float a, float b) { return std::uniform_real_distribution<float>(a, b)(dice); }
// A camera that moves the picture by `speed` pixels in every frame, checked in rounds like the renderer does it. The right
// matrix is off by the noise alone, the one of the frame before by the difference between two motions.
struct Shot {
  Check check;
  std::vector<double> way = std::vector<double>(20, 0.); // Where the picture is, frame by frame.
  size_t kept = 0;
  int checks = 0;
  void frame(double speed, bool impostor = false, bool frozen = false, bool cut = false) {
    way.push_back(way.back()+speed);
    const size_t n = way.size()-1, age = kept ? n-kept : 99;
    if (cut) broken = n;
    if (check.closely() ? age <= Trust::round : age == Trust::round) {
      auto moved = [&](size_t late) { return way[n-late]-way[kept-late]; };
      auto error = [&](double pixels) { return float(broken > kept ? .3 : 7e-6 + 1e-3*std::min(std::abs(pixels), 30.)); };
      const double own = frozen ? 0 : moved(impostor), before = frozen ? 0 : moved(impostor+1);
      fill(0, error(own-moved(0)), float(std::abs(own))), fill(none, error(moved(0)), 0), fill(late, error(before-moved(0)), 1), fill(beside, error(1), 1);
      check.add(r.data(), 0, 1, age == Trust::round);
      ++checks;
    }
    if (age >= (check.closely() ? Trust::round : check.period())) kept = n;
  }
  int until(bool usable, int most, auto step) {
    int n = 0;
    while (check.usable() != usable && n < most) step(n++);
    return n;
  }
private:
  size_t broken = 0;
};
static double smooth(int f) { return 12*std::sin(f/40.); }  // Slow as an orbit, its speed changes by a third of a pixel a frame.
static double hand(int) { return roll(2, 14); }
static void rule() {
  Shot shot;
  for (int f = 0; f < 600; ++f) shot.frame(0);
  printf("standing: usable %d, checks in 600 frames %d\n", shot.check.usable(), shot.checks);
  int n = shot.until(true, 200, [&](int f) { shot.frame(hand(f)); });
  printf("moving: usable after %d", n);
  for (n = 0; !shot.check.settled() && n < 200; ++n) shot.frame(hand(n));
  shot.checks = 0;
  for (int f = 0; f < 320; ++f) shot.frame(hand(f));
  printf(", certain after %d more, then checks in 320 frames %d\n", n, shot.checks);
  shot.frame(hand(0), false, false, true);
  bool held = true;
  for (int f = 0; f < 100; ++f) shot.frame(hand(f)), held &= shot.check.usable();
  printf("cut: usable all the time %d\n", held);
  n = shot.until(false, 200, [&](int) { shot.frame(.7, false, true); }); // The matrix has frozen, the picture goes on slowly.
  printf("frozen: over within half a second %d", n <= 32);
  for (int f = 0; f < 100; ++f) shot.frame(0);
  printf(", at rest %d", shot.check.usable());
  for (n = 0; !shot.check.failed() && n < 1000; ++n) shot.frame(3, false, true);
  printf(", failed after %d\n", n);
  shot.check.restart();
  printf("another choice: usable %d failed %d\n", shot.check.usable(), shot.check.failed());
}
static void impostor() {
  for (auto [name, speed] : {std::pair{"smooth", smooth}, {"by hand", hand}}) {
    unsigned used = 0, certain = 0, right = 0;
    int last = 0, first = -1;
    Shot wrong, good;
    for (int f = 0; f < 6000; ++f) {
      wrong.frame(speed(f), true), good.frame(speed(f));
      if (wrong.check.usable()) ++used, last = f;
      certain += wrong.check.settled(), right += good.check.usable();
      if (first < 0 && good.check.settled()) first = f;
    }
    printf("%s: the wrong one used on %u frames, the last %d, certain %u, failed %d. The right one used on %u, certain from %d\n", name, used, last, certain, wrong.check.failed(), right, first);
  }
  Shot steady;
  for (int f = 0; f < 600; ++f) steady.frame(7);
  printf("steady: the right one usable %d, certain %d\n", steady.check.usable(), steady.check.settled());
  Check check; // The right one next to it, and the present one is choice 0.
  int n = 0;
  for (; check.best(0, 2) == 0 && n < 100; ++n) fill(0, roll(2e-4f, 9e-4f), 7), fill(1, 6e-6f, 7), fill(none, 8e-4f, 0), fill(late, roll(2e-4f, 9e-4f), 7), fill(beside, 5e-4f, 7), check.add(r.data(), 0, 2, false);
  printf("right one beside: chosen after %d\n", n);
}
int main(int count, char **a) {
  if (count > 1) return a[1][0] == 'r' ? rule() : impostor(), 0;
  Check check;
  double now = 100;
  for (int f = 0; f < 700; ++f, now += .0333) {
    const bool moves = f%2;
    const float shift = moves ? 6.f : .01f;
    fill(0, .05f, shift), fill(1, .0004f, shift), fill(2, .3f, shift), fill(3, .3f, shift), fill(none, moves ? .02f : .0001f, 0), fill(late, .003f, shift), fill(beside, .05f, shift);
    check.add(r.data(), 0, 2, true);
    if (f == 4) printf("early %u\n", check.best(0, 2));
    for (auto &l : check.lines(now)) printf("%s\n", l.c_str());
  }
  printf("late %u stays %u usable %d failed %d\n", check.best(0, 2), check.best(1, 2), check.usable(), check.failed());
  check.restart();
  fill(0, .02f, 0), fill(none, .02f, 0);
  int until = 0;
  while (!check.failed()) check.add(r.data(), 0, 2, true), ++until;
  check.restart();
  printf("fails after %d, then %d\n", until, check.failed());
  // Choice 0 is a matrix that never changes, choice 1 the camera. First the camera moves, then only a wrong choice does.
  for (int f = 0; f < 20; ++f) fill(0, .02f, 0), fill(1, .0004f, 6), fill(none, .02f, 0), check.add(r.data(), 0, 2, true);
  printf("fixed %u usable %d\n", check.best(0, 2), check.usable());
  check.restart();
  for (int f = 0; f < 200; ++f) fill(0, .0001f, 0), fill(1, .3f, 6), fill(none, .0001f, 0), check.add(r.data(), 0, 2, true);
  printf("rest %u usable %d\n", check.best(0, 2), check.usable());
}
"""
# view NEAR FAR REVERSED LEFT JITTER: the 16 numbers a package gets, then points of the world with their place in the picture.
VIEW = r"""
#include "CameraFinder.hpp"
#include <cstdlib>
using namespace dxmt::camera;
int main(int, char **a) {
  const double n = atof(a[1]), f = atof(a[2]), jx = atof(a[5]), jy = -jx/2, w = atoi(a[4]) ? 1 : -1, t = 1.7, yaw = .7, s = std::sin(yaw), c = std::cos(yaw);
  const double k = atoi(a[3]) ? n/(n-f) : f/(f-n), b = atoi(a[3]) ? -n*f/(n-f) : -n*f/(f-n);
  Matrix p{{{t/1.6, 0, jx*w, 0}, {0, t, jy*w, 0}, {0, 0, k*w, b}, {0, 0, w, 0}}}, v{{{c, 0, s, -31}, {0, 1, 0, -6.5}, {-s, 0, c, 220}, {0, 0, 0, 1}}};
  const Matrix m = p*v;
  Lens lens;
  if (!perspective(m, lens)) return 1;
  const auto view = sight(m, lens, 12.5);
  static_assert(offsetof(dxmt::SceneView, metre) == 12 && offsetof(dxmt::SceneView, forward) == 16 && offsetof(dxmt::SceneView, a) == 28 &&
                offsetof(dxmt::SceneView, right) == 32 && offsetof(dxmt::SceneView, b) == 44 && offsetof(dxmt::SceneView, up) == 48 && offsetof(dxmt::SceneView, valid) == 60);
  for (int i = 0; i < 16; ++i) printf("%.9g ", reinterpret_cast<const float *>(&view)[i]);
  puts("");
  Matrix back;
  invert(v, back);
  for (double d : {1.5, 20., 300.}) for (double x : {-.9, .2}) for (double y : {-.5, .8}) { // Points in front of the camera, in its own axes.
    const double e[4] = {x*d*1.6/t, y*d/t, w*d, 1};
    double q[4], o[4];
    for (int r = 0; r < 4; ++r) q[r] = 0, o[r] = 0;
    for (int r = 0; r < 4; ++r) for (int j = 0; j < 4; ++j) q[r] += back.m[r][j]*e[j];
    for (int r = 0; r < 4; ++r) for (int j = 0; j < 4; ++j) o[r] += m.m[r][j]*q[j];
    printf("%.9g %.9g %.9g %.9g %.9g %.9g\n", q[0], q[1], q[2], o[0]/o[3], o[1]/o[3], o[2]/o[3]);
  }
  // The others have lost while the draws of a frame are counted already. The camera of that frame has to be the chosen one.
  Finder finder;
  Matrix other = v;
  other.m[0][3] += 50;
  float both[32];
  for (int g = 0; g < 2; ++g) {
    finder.begin(1.6, false);
    for (int i = 0; i < 2; ++i) { const Matrix one = p*(i ? v : other); for (int e = 0; e < 16; ++e) both[i*16+e] = float(one.m[e/4][e%4]); }
    const Bound bound[] = {{0, sizeof(both), both}};
    for (int i = 0; i < 30; ++i) finder.draw(bound);
    if (g) finder.prefer(1), finder.settle();
    bool fresh;
    auto cameras = finder.end(fresh);
    if (g) printf("%zu %u %d\n", finder.known(), finder.main(), cameras[0].valid && same(cameras[0].matrix, m));
  }
}
"""

# The contents of constant buffers that CameraTrace.hpp reads, on stand-ins for DXMT's types. Like DXMT, `Pool` hands the same memory out
# again after some renames, and a new buffer can stand where a released one stood.
TRACE_TYPES = {"CameraPass.hpp": r"""
#pragma once
#include "CameraCheck.hpp"
#include "log/log.hpp"
#include <atomic>
#include <format>
#include <memory>
#include <utility>
namespace dxmt::camera {
struct Probe { static constexpr unsigned slots = 8; std::array<std::atomic<const Point *>, slots> memory{}; };
struct Job {
  std::shared_ptr<Probe> probe;
  struct { uint32_t size[2], grid[2]; } frame{};
  int slot = -1;
  bool keep = false;
  void fill(unsigned, const Matrix &, const Matrix &, const Lens &) {}
};
}
""", "dxmt_dynamic.hpp": r"""
#pragma once
#include <cstdint>
typedef unsigned int UINT;
namespace dxmt {
template<class T> struct Rc {
  T *value;
  Rc(T *value = nullptr) : value(value) {}
  T *ptr() const { return value; }
  T *operator->() const { return value; }
  explicit operator bool() const { return value; }
  bool operator!() const { return !value; }
};
struct Texture { unsigned width() const { return 1; } unsigned height() const { return 1; } };
struct Pool { char memory[2][64]; void *mappedMemory(unsigned part) { return memory[part]; } };
struct DynamicBuffer {
  static inline uint64_t made = 0;
  Pool *pool;
  const uint64_t serial = ++made;
  uint64_t count = 0;
  unsigned part = 0;
  uint64_t renames() const { return count; }
  Rc<Pool> immediateName() { return {pool}; }
  void *immediateMappedMemory() { return pool->mappedMemory(part); }
  char *discard() { ++count; part = !part; return static_cast<char *>(immediateMappedMemory()); }
};
}
"""}
TRACE = r"""
#include "CameraTrace.hpp"
#include <cstdio>
#include <new>
using namespace dxmt;
int main(int, char **a) {
  const std::string kind = a[1];
  CameraTrace trace;
  auto show = [&](Rc<DynamicBuffer> b) { printf("%.8s\n", trace.contents(b)); };
  Pool pool{};
  auto fill = [](char *memory, char c) { std::memset(memory, c, 64); };
  fill(pool.memory[0], 'a');
  if (kind == "many") { // The entry that is changed again is the one that makes them too many.
    std::vector<std::unique_ptr<DynamicBuffer>> all;
    for (int i = 0; i < 257; ++i) {
      all.emplace_back(new DynamicBuffer{&pool});
      Rc<DynamicBuffer> b{all.back().get()};
      trace.patch(b, 64, 0, "1", 1);
    }
    Rc<DynamicBuffer> last{all.back().get()};
    trace.patch(last, 64, 2, "2", 1);
    show(last);
    trace.patch(last, 64, 4, "3", 1);
    show(last);
    return 0;
  }
  alignas(DynamicBuffer) char place[sizeof(DynamicBuffer)];
  auto buffer = new (place) DynamicBuffer{&pool};
  Rc<DynamicBuffer> b{buffer};
  trace.patch(b, 64, 0, "1", 1);
  show(b);
  if (kind == "renamed") {
    fill(buffer->discard(), 'b');
    show(b);
    fill(buffer->discard(), 'c'); // The first memory again.
    show(b);
    trace.patch(b, 64, 1, "2", 1);
    show(b);
  } else {
    buffer->~DynamicBuffer();
    new (place) DynamicBuffer{&pool};
    fill(pool.memory[0], 'd');
    show(b);
  }
}
"""


class Camera(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tools = tempfile.TemporaryDirectory()
        work = Path(cls.tools.name)
        jobs = []
        for name, text in TRACE_TYPES.items():
            (work / name).write_text(text)
        shutil.copy(RENDERER / "CameraTrace.hpp", work)  # Beside the stand-in for CameraPass.hpp, which it would not find elsewhere.
        for name, text in (("probe", PROBE), ("judge", JUDGE), ("view", VIEW), ("trace", TRACE)):
            (work / f"{name}.cpp").write_text(text)
            jobs.append(subprocess.Popen(["/usr/bin/xcrun", "clang++", "-std=c++20", "-O1", "-Wall", "-Werror", "-fsanitize=address,undefined", "-fno-access-control",
                                          "-I", RENDERER, "-I", STAND_INS, work / f"{name}.cpp", "-o", work / name]))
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

    def test_projection_where_the_camera_was(self):
        """Another scene with the same buffer in which the place means something else."""
        valid, *_ = self.run_tool("probe", "find", "combined", "emptied")[2].split()
        self.assertEqual(valid, "20")

    def test_objects_alone_are_no_camera(self):
        text = self.run_tool("probe", "find", "alone")
        self.assertTrue(text[2].startswith("0 40 "), text)
        self.assertIn("perspective matrices in 60 draws, 60 different, 60 of them with near 0.2 far 800 FOV 52.00; buffers 2:512x60", text[0])

    def test_matrix_read_at_a_wrong_offset(self):
        """It stands in front of the right one and never changes, so it would be the first choice."""
        for hand in ("right", "left"):
            for eyes in ("seeing", "blind"):
                first, _ = self.found("crooked", "columns", "endless", hand, eyes)
                self.assertIn("projection and view at b2+272 of 512 columns with b2+384 of 512 rows 3x4", first)
        self.assertIn("projection and view", self.found("crooked", "columns", "endless", "resting")[0])

    def test_depth_that_runs_the_wrong_way(self):
        first, _, numbers = self.run_tool("probe", "find", "crooked", "columns", "endless", "reversed")
        self.assertTrue(numbers.startswith("0 40 "), numbers)  # The lens is an ordinary one, the scene's depth is not.

    def test_rule(self):
        standing, moving, cut, frozen, other = self.run_tool("judge", "rule")
        self.assertRegex(standing, r"^standing: usable 0, checks in 600 frames 1?\d\d$")
        first, more, checks = map(int, re.fullmatch(r"moving: usable after (\d+), certain after (\d+) more, then checks in 320 frames (\d+)", moving).groups())
        self.assertLessEqual(16, first)
        self.assertLessEqual(first, 40)
        self.assertLessEqual(more, 40)
        self.assertLessEqual(checks, 24)  # One in sixteen, and the rest of a round at the beginning.
        self.assertEqual(cut, "cut: usable all the time 1")
        self.assertRegex(frozen, r"^frozen: over within half a second 1, at rest 0, failed after 1\d\d$")
        self.assertEqual(other, "another choice: usable 0 failed 0")

    def test_matrix_of_the_frame_before(self):
        *moving, steady, beside = self.run_tool("judge", "impostor")
        self.assertEqual(len(moving), 2)
        for line in moving:
            used, last, certain, failed, right, start = map(int, re.search(r"used on (\d+) frames, the last (\d+), certain (\d+), failed (\d).*used on (\d+), certain from (\d+)$", line).groups())
            self.assertLess(used, 60, line)
            self.assertLess(last, 200, line)  # It never comes back.
            self.assertEqual((certain, failed), (0, 0), line)
            self.assertGreater(right, 5950, line)
            self.assertLess(start, 100, line)
        self.assertEqual(steady, "steady: the right one usable 1, certain 0")  # Nothing has told the two apart yet.
        self.assertRegex(beside, r"^right one beside: chosen after ([6-9]|1\d)$")

    def test_a_part_changed_when_there_are_too_many_buffers(self):
        """The copy that a change starts from must not go away before it is made. The sanitizer sees it."""
        self.assertEqual(self.run_tool("trace", "many"), ["1a2aaaaa", "1a2a3aaa"])

    def test_contents_after_a_rename(self):
        """The game has written all of the buffer again, and DXMT gave it the memory of the changed one."""
        self.assertEqual(self.run_tool("trace", "renamed"), ["1aaaaaaa", "bbbbbbbb", "cccccccc", "c2cccccc"])

    def test_contents_of_a_new_buffer_at_an_old_address(self):
        self.assertEqual(self.run_tool("trace", "replaced"), ["1aaaaaaa", "dddddddd"])

    def test_every_rename_counts(self):
        """The part of it in DXMT: one count where a buffer moves on in its memory, one where it gets other memory."""
        lines = (RENDERER / "camera.patch").read_text().splitlines()
        self.assertEqual(lines.count("+  ++renames_;") + lines.count("+    ++renames_;"), 2)

    def test_what_a_package_gets(self):
        for reverse in (0, 1):
            for left in (0, 1):
                for jitter in (0, .0011):
                    numbers, *points, settled = self.run_tool("view", ".3", "5000", str(reverse), str(left), str(jitter))
                    v = list(map(float, numbers.split()))
                    eye, metre, forward, a, right, b, up, valid = v[:3], v[3], v[4:7], v[7], v[8:11], v[11], v[12:15], v[15]
                    self.assertEqual((metre, valid, len(points)), (12.5, 1, 12))
                    self.assertAlmostEqual(sum(x*x for x in forward), 1, delta=1e-5)
                    for point in points:
                        *place, x, y, z = map(float, point.split())
                        distance = b/(z-a)
                        got = [e + distance*(f + x*r + y*u) for e, f, r, u in zip(eye, forward, right, up)]
                        for one, other in zip(got, place):
                            self.assertAlmostEqual(one, other, delta=2e-3*distance+1e-3, msg=(reverse, left, jitter, point))
                    self.assertEqual(settled, "1 0 1")

    def test_check(self):
        early, moving, standing, *rest, late, wrong, fixed, still = self.run_tool("judge")
        self.assertEqual((early, late), ("early 0", "late 1 stays 1 usable 0 failed 1"))  # Five frames are not enough.
        self.assertRegex(moving, r"^moving, 15\d frames, points move 6.00 px, at most 6.0. Median error and share within 1%: found (4|5)\.\d+% .*no motion (1\.[89]|2\.[01])\d+% .*one frame late 0\.(2[89]|3[01])\d*% .*a pixel off (4|5)\.\d+% .*off screen 2.0%")
        self.assertRegex(standing, r"^standing, 15\d frames, points move 0.01 px")
        self.assertEqual(len(rest), 2)
        self.assertEqual(wrong, "fails after 15, then 0")  # As bad as no motion at all.
        self.assertEqual(fixed, "fixed 1 usable 0")  # A matrix that never changes loses to the camera.
        self.assertEqual(still, "rest 0 usable 0")  # A wrong one that moves does not win, and nothing is final yet.


if __name__ == "__main__":
    unittest.main()
