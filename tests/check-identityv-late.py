"""The late camera without a GPU: where a pixel lands, how a motion goes on, and when nothing is guessed. Host only, no Wine."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

RENDERER = Path(__file__).resolve().parents[1] / "scripts/identityv/render"
PROBE = r"""
#include "LateAim.hpp"
#include <cstdio>
#include <random>
#include <string>
#include <vector>
using namespace dxmt::late;
static std::mt19937 dice(11);
static double roll(double a, double b) { return std::uniform_real_distribution<double>(a, b)(dice); }
static View camera(double yaw, double pitch, V3 eye) {
  View v;
  v.forward = {std::sin(yaw)*std::cos(pitch), std::sin(pitch), std::cos(yaw)*std::cos(pitch)};
  const V3 r = unit(cross({0,1,0}, v.forward));
  v.eye = eye, v.right = r*.83, v.up = cross(v.forward, r)*.52, v.a = 1.0025, v.b = -3, v.metre = 10, v.valid = true;
  v.forward = v.forward + r*.0004; // The jitter of a picture.
  return v;
}
static V3 seen(const View &v, V3 p, double w, double h) { // Pixel and inverse distance, by the rule of SceneView.hpp.
  const V3 q = M3{v.right, v.up, v.forward}.inverse()*(p - v.eye);
  return {(q.x/q.z+1)*w/2, (1-q.y/q.z)*h/2, 1/q.z};
}
static void lands() {
  double worst = 0, back = 0;
  for (int i = 0; i < 4000; ++i) {
    const View a = camera(roll(-3, 3), roll(-1, 1), {roll(-900, 900), roll(0, 90), roll(-900, 900)});
    const View b = camera(roll(-.05, .05) + std::atan2(a.forward.x, a.forward.z), std::asin(std::clamp(a.forward.y, -1., 1.)) + roll(-.05, .05), a.eye + V3{roll(-5, 5), roll(-5, 5), roll(-5, 5)});
    const double w = 1663, h = 1043, x = roll(0, w), y = roll(0, h), far = roll(20, 5000);
    const V3 p = a.eye + (a.forward + a.right*(2*x/w-1) + a.up*(1-2*y/h))*far, want = seen(b, p, w, h), got = Map::between(a, b, w, h).land(x, y, 1/far);
    worst = std::max({worst, std::fabs(got.x-want.x), std::fabs(got.y-want.y), std::fabs(got.z/want.z-1)*1000});
    const V3 home = Map::between(b, a, w, h).land(got.x, got.y, got.z);
    back = std::max({back, std::fabs(home.x-x), std::fabs(home.y-y)});
  }
  printf("lands %.4f back %.4f\n", worst, back);
}
static void goes_on() {
  double whole = 0, halves = 0, still = 0;
  for (int i = 0; i < 2000; ++i) {
    const V3 body{roll(-90, 90), 15, roll(-90, 90)};
    const double yaw = roll(-3, 3), pitch = roll(-.6, .3), turn = i % 5 ? roll(-.06, .06) : 1e-7;
    auto behind = [&](double y) { const View v = camera(y, pitch, {}); return camera(y, pitch, body - v.forward*44); };
    const View a = behind(yaw), b = behind(yaw+turn), c = behind(yaw+turn*1.5);
    const Motion m = Motion::between(a, b);
    whole = std::max(whole, length(m.carry(a, 1).eye - b.eye) + length(m.carry(a, 1).forward - b.forward));
    halves = std::max(halves, length(m.carry(b, .5).eye - c.eye) + length(m.carry(b, .5).forward - c.forward));
    const V3 was = seen(b, body, 1663, 1043), is = seen(m.carry(b, .5), body, 1663, 1043);
    still = std::max({still, std::fabs(is.x-was.x), std::fabs(is.y-was.y)});
  }
  printf("goes on: whole %.6f half %.6f, the middle of a turn moves %.4f px\n", whole, halves, still);
}
static void aims() {
  auto run = [](const char *name, auto &&yawOf, auto &&placeOf, int cut = -1, bool told = true) {
    Aim aim;
    double held = 0, late = 0, steady = 0; int moved = 0, n = 0;
    auto at = [&](double f) { const double y = yawOf(f); const View v = camera(y, -.2, {}); return camera(y, -.2, placeOf(f) - v.forward*44); };
    for (int f = 0; f < 120; ++f) {
      View before = f && !(told && f == cut) ? at(f-1) : View{};
      aim.frame(at(f), before);
      if (f < 20 || (cut >= 0 && f != cut)) continue;
      const auto s = aim.at(.5);
      const View want = at(f+.5);
      late += std::pow(length(turnBetween(s.camera, want)), 2), held += std::pow(length(turnBetween(at(f), want)), 2), moved += s.moved, steady += aim.steady(), ++n;
    }
    printf("aim %s: %.2f of the error, moved %d%%, steady %.2f\n", name, held > 0 ? std::sqrt(late/held) : std::sqrt(late), 100*moved/n, steady/n);
  };
  auto rest = [](double) { return V3{30, 15, 40}; };
  auto walk = [](double f) { return V3{30 + .7*f, 15, 40}; };
  run("steady", [](double f) { return f*.02; }, rest);
  run("walking", [](double f) { return f*.02; }, walk);
  run("hand", [](double f) { return .5*std::sin(f*.09) + .1*std::sin(f*.31); }, rest);
  run("shake", [](double f) { return .01*std::sin(f*3.0) + .008*std::sin(f*2.2); }, rest);
  run("rest", [](double) { return 1.; }, rest);
  run("cut", [](double f) { return f*.02 + (f >= 60 ? 2 : 0); }, rest, 60);
  run("jump", [](double f) { return f*.02; }, [](double f) { return V3{f >= 60 ? 330. : 30., 15, 40}; }, 60);
  run("turned away", [](double f) { return f*.06 + (f >= 60 ? .4 : 0); }, rest, 60, false);
  run("uneven", [](double f) { const int n = int(f); return .02*(n/2) + (n % 2)*.01818; }, rest);
  Aim fast;
  fast.frame(camera(0, 0, {}), {});
  for (int f = 1; f < 9; ++f) fast.frame(camera(f*.15, 0, {}), camera((f-1)*.15, 0, {}));
  printf("aim fast: %.2f degrees\n", degrees(length(turnBetween(camera(8*.15, 0, {}), fast.at(1).camera))));
  Aim ends; // The program has stopped: all of the motion, half of it, none.
  ends.frame(camera(0, 0, {}), {});
  for (int f = 1; f < 9; ++f) ends.frame(camera(f*.02, 0, {}), camera((f-1)*.02, 0, {}));
  auto turned = [&](double goes) { return degrees(length(turnBetween(camera(8*.02, 0, {}), ends.at(1, nullptr, 0, goes).camera))); };
  printf("aim ends: %.2f %.2f %.2f, moved %d\n", turned(1), turned(.5), turned(0), ends.at(1, nullptr, 0, 0).moved);
}
int main(int, char **a) {
  const std::string what = a[1];
  if (what == "math") lands(), goes_on();
  if (what == "aim") aims();
}
"""


class Late(unittest.TestCase):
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

    def test_where_a_pixel_lands_and_how_a_motion_goes_on(self):
        lands, goes = self.run_tool("math")
        self.assertRegex(lands, r"^lands 0\.00\d+ back 0\.00\d+$")  # Pixels of 1663, for turns of 3 degrees and steps of 0.5 m.
        self.assertRegex(goes, r"^goes on: whole 0\.0000\d\d half 0\.0000\d\d, the middle of a turn moves 0\.00\d+ px$")

    def test_when_a_camera_is_carried_on(self):
        steady, walking, hand, shake, rest, cut, jump, away, uneven, fast, ends = self.run_tool("aim")
        for line in (steady, walking):
            self.assertRegex(line, r": 0\.00 of the error, moved 100%, steady 1\.00$")
        self.assertLess(float(re.search(r": ([\d.]+) of", hand)[1]), .3)
        for line in (shake, cut, jump, away):  # As the frame was: nothing is better known.
            self.assertRegex(line, r": 1\.00 of the error, moved 0%")
        self.assertRegex(rest, r"moved 0%")
        self.assertRegex(uneven, r"moved 0%, steady 0.00$")
        self.assertEqual(fast, "aim fast: 5.00 degrees")
        self.assertEqual(ends, "aim ends: 1.15 0.57 0.00, moved 0")


if __name__ == "__main__":
    unittest.main()
