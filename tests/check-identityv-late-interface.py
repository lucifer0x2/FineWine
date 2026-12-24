"""The late camera and the interface: how much of the scene a draw lets through, in 8 bits too, and when the back buffer's
alpha may be used for it. Host only, no Wine, no GPU."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

RENDERER = Path(__file__).resolve().parents[1] / "scripts/identityv/render"
PROBE = r"""
#include "LateBlend.hpp"
#include "LateProof.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include <string>
using namespace dxmt::late;
static std::mt19937 dice(11);
static double roll(double a, double b) { return std::uniform_real_distribution<double>(a, b)(dice); }
static void blends() {
  // Every state on random pixels: with the scene changed below the interface, finished + share*(difference) is the truth.
  const int factors[] = {1,2,3,4,5,6,7,8,9,10,11,14,15,16,17,18,19};
  int known = 0, even = 0, colored = 0, reads = 0, wrong = 0, missed = 0;
  auto factor = [](int f, int c, const double *s, const double *s1, double d, double da, double g) {
    switch (f) {
    case 1: return 0.; case 2: return 1.; case 3: return s[c]; case 4: return 1-s[c]; case 5: return s[3]; case 6: return 1-s[3]; case 7: return da; case 8: return 1-da;
    case 9: return d; case 10: return 1-d; case 11: return std::min(s[3], 1-da); case 14: return g; case 15: return 1-g; case 16: return s1[c]; case 17: return 1-s1[c]; case 18: return s1[3]; default: return 1-s1[3];
    }
  };
  for (int on = 0; on < 2; ++on) for (int a : factors) for (int b : factors) for (int o = 1; o <= 5; ++o) {
    const Share s = Share::of({bool(on), false, false, a, b, o, 15});
    (s.kind == Share::Known ? known : s.kind == Share::Even ? even : s.kind == Share::Colored ? colored : reads)++;
    bool one = true; // One number for the three colors explains it, whatever the back buffer's alpha is.
    for (int i = 0; i < 30; ++i) {
      double src[4], src1[4], d[2][3], g = roll(0, 1), alpha = roll(0, 1), out[2][3];
      for (auto &v : src) v = roll(0, 1);
      for (auto &v : src1) v = roll(0, 1);
      for (auto &e : d) for (auto &v : e) v = roll(0, 1);
      for (int w = 0; w < 2; ++w) for (int c = 0; c < 3; ++c) {
        const double S = src[c]*factor(a, c, src, src1, d[w][c], alpha, g), D = d[w][c]*factor(b, c, src, src1, d[w][c], alpha, g);
        out[w][c] = !on ? src[c] : o == 1 ? S+D : o == 2 ? S-D : o == 3 ? D-S : o == 4 ? std::min(src[c], d[w][c]) : std::max(src[c], d[w][c]);
      }
      const double share = factor(s.scene, 3, src, src1, 0, 0, g);
      double worst = 0;
      for (int c = 0; c < 3; ++c) worst = std::max(worst, std::fabs(out[0][c] + share*(d[1][c]-d[0][c]) - out[1][c]));
      if (worst > 1e-9) { if (s.kind == Share::Known || s.kind == Share::Even) ++wrong; }
      double each[3]; for (int c = 0; c < 3; ++c) each[c] = (out[1][c]-out[0][c])/(d[1][c]-d[0][c]);
      if (std::fabs(each[0]-each[1]) > 1e-6 || std::fabs(each[0]-each[2]) > 1e-6 || each[0] < -1e-9) one = false;
    }
    if (one && s.kind == Share::Colored) ++missed;
  }
  const float grey[4] = {.5f, .5f, .5f, .5f}, red[4] = {.5f, .2f, .5f, .5f}, thin[4] = {.5f, .5f, .5f, .2f};
  printf("blend known %d even %d colored %d alpha %d, wrong %d, missed %d, factor %d%d%d\n", known, even, colored, reads, wrong, missed, Share::even(grey), Share::even(red), Share::even(thin));
  auto kind = [](Blend b) { return int(Share::of(b).kind); };
  printf("blend masks %d %d %d, logic %d, coverage %d\n", kind({true, false, false, 5, 6, 1, 8}), kind({true, false, false, 5, 6, 1, 7}), kind({true, false, false, 5, 6, 1, 3}), kind({false, true}), kind({true, false, true, 5, 6, 1, 15}));
}
// The rule of idv_late_share: a color that is full in the back buffer and was not in the scene stands still.
static bool full(double seen, double scene) {
  const int code = int(std::round(seen*255)), was = int(std::round(scene*255));
  return (code == 255 && was < 255) || (code == 0 && was > 0);
}
// Every pair of a scene and a light that fills it, or takes all of it, on both sides of the edge, as 8 bits hold them.
// `linear`: the target blends in linear light, and the shader reads codes.
static void edges(bool linear) {
  auto light = [&](double c) { return !linear ? c : c <= .04045 ? c/12.92 : std::pow((c+.055)/1.055, 2.4); };
  auto code = [&](double l) { l = std::clamp(l, 0., 1.); return std::round((!linear ? l : l < .0031308 ? l*12.92 : 1.055*std::pow(l, 1/2.4)-.055)*255)/255; };
  int moved = 0, all = 0, blind = 0;
  double worst = 0;
  for (int s = 0; s < 256; ++s) for (int a : {1, 2, 64, 128, 254, 255}) for (int sign : {1, -1}) {
    const double scene = s/255., now = code(light(scene) + sign*light(a/255.));
    const bool lost = light(scene) + sign*light(a/255.) > 1.000001 || light(scene) + sign*light(a/255.) < -1e-9;
    if (!lost) continue;
    ++all;
    if (s == (sign > 0 ? 255 : 0)) { ++blind; continue; } // Light on white: the picture is the same as without it.
    if (full(now, scene)) continue;
    ++moved; // It is let through although something was lost: then only what 8 bits lose anyway.
    worst = std::max(worst, std::fabs(light(scene) + sign*light(a/255.) - light(now))*255);
  }
  const double one = 254/255., drawn = code(light(one) + light(128/255.)), none = code(light(1/255.) - light(1.));
  printf("edges %s: %d of %d let through, %d blind, off by %.1f; 254 + 128 %d, 1 to 0 %d, 254 alone %d\n", linear ? "linear" : "plain", moved, all, blind, worst, full(drawn, one), full(none, 1/255.), full(one, one));
}
// Up to six draws, one over the other, into 8 bits. The scene below changes afterwards. Where the shader lets the scene
// through, finished + share*(difference) may be off by the rounding of the draws, not more. One case it cannot see: light
// fills a color, and a later draw of the pile darkens it again, or the scene was full already. Those are counted apart.
static void bits() {
  auto round = [](double v) { return std::round(std::clamp(v, 0., 1.)*255)/255; };
  const Blend kinds[] = {{true, false, false, 5, 6, 1, 15}, {true, false, false, 2, 2, 1, 15}, {true, false, false, 2, 6, 1, 15}, {true, false, false, 2, 2, 3, 15}, {true, false, false, 5, 2, 1, 15}};
  double worst = 0, without = 0;
  int still = 0, unseen = 0, all = 200000;
  for (int i = 0; i < all; ++i) {
    const double scene = round(roll(0, 1)), other = round(scene + roll(-.3, .3));
    double now = scene, then = other, share = 1;
    bool clipped = false, hidden = false;
    const int draws = 1 + int(roll(0, 6));
    for (int d = 0; d < draws; ++d) {
      const Blend &b = kinds[int(roll(0, 5))];
      const double alpha = round(roll(0, 1)), color = round(roll(0, .5)), S = color*(b.source == 5 ? alpha : 1);
      auto over = [&](double D) { const double k = b.scene == 6 ? 1-alpha : 1; return round(b.operation == 3 ? D*k - S : S + D*k); };
      const double k = b.scene == 6 ? 1-alpha : 1;
      for (double D : {now, then}) { const double raw = b.operation == 3 ? D*k - S : S + D*k; clipped |= raw > 1 || raw < 0; }
      hidden |= clipped && d+1 < draws; // Something may lie over it.
      now = over(now), then = over(then), share = round(share*(b.scene == 6 ? 1-alpha : 1));
    }
    const double late = round(now + share*(other-scene)), off = std::fabs(late-then)*255;
    without = std::max(without, off);
    if (full(now, scene)) { ++still; continue; }
    if (hidden || (clipped && (scene > .998 || scene < .002))) { unseen += off > 7; continue; }
    worst = std::max(worst, std::fabs(std::clamp(late, 0., 1.)-then)*255); // The display clips too.
  }
  printf("bits: off by %.0f of 255, without the rule by %.0f, stands still in %d%%, wrong and not seen in %d%%\n", worst, without, 100*still/all, 100*unseen/all);
}
static void proof() {
  Proof p;
  std::string given;
  auto frames = [&](int n, bool scene, const char *why = nullptr) { bool told = false; for (int i = 0; i < n; ++i) { if (why) p.broke(why); told |= p.frame(scene); } given += p.given() ? '1' : told ? 'x' : '0'; };
  // While it only watches, a break costs the frames until then: 59 frames, a break, 59, a menu, the 60th, a menu.
  frames(59, true), frames(1, true, "reads it"), frames(59, true), frames(100, false), frames(1, true), frames(500, false);
  // Once it was proven, a break costs 600, and a second one everything.
  frames(1, true, "copies it"), frames(599, true), frames(1, true), frames(1, false, "blends"), frames(5000, true);
  p.broke("first"), p.broke("second"), p.frame(true);
  printf("proof %s, %s %d\n", given.c_str(), p.why(), p.over());
  Proof b;
  for (int i = 0; i < 60; ++i) b.frame(true);
  const bool once = b.given();
  b.bar("a view"), b.broke("something else");
  for (int i = 0; i < 2000; ++i) b.frame(true);
  printf("a view %d%d, %s %d\n", once, b.given(), b.why(), b.over());
  Proof two;
  two.broke("first"), two.broke("second"), two.frame(true);
  printf("of two reasons the %s\n", two.why());
  Proof q;
  for (int i = 0; i < 60; ++i) q.frame(true);
  const bool before = q.given();
  q.broke("now");
  printf("at once %d%d\n", before, q.given());
}
int main(int, char **a) {
  const std::string what = a[1];
  if (what == "blend") blends(), bits(), edges(false), edges(true);
  if (what == "proof") proof();
}
"""


class LateInterface(unittest.TestCase):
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

    def test_the_share_of_the_scene(self):
        """All 2,890 states: where one number is given, it is right, and hardly one that could have it goes without."""
        states, masks, bits, plain, linear = self.run_tool("blend")
        self.assertEqual(states, "blend known 1601 even 48 colored 962 alpha 279, wrong 0, missed 5, factor 100")
        self.assertEqual(masks, "blend masks 3 0 4, logic 4, coverage 4")
        off, without, unseen = map(int, re.match(r"bits: off by (\d+) of 255, without the rule by (\d+), stands still in \d+%, wrong and not seen in (\d+)%$", bits).groups())
        self.assertLessEqual(off, 3)  # What six draws round.
        self.assertGreater(without, 60)
        self.assertLess(unseen, 12)  # Of random piles of draws, half of which only add light.
        for line in (plain, linear):
            self.assertRegex(line, r"254 \+ 128 1, 1 to 0 1, 254 alone 0$")
            self.assertRegex(line, r": 0 of \d{4} let through, 12 blind, ")

    def test_a_program_that_needs_the_alpha(self):
        """Its back buffer is touched only after 60 frames with a scene, one after the other, in which nobody needed it."""
        proof, view, two, at_once = self.run_tool("proof")
        self.assertEqual(proof, "proof 0x0011x01x0, blends 1")
        self.assertEqual(view, "a view 10, a view 1")
        self.assertEqual(two, "of two reasons the first")
        self.assertEqual(at_once, "at once 10")


if __name__ == "__main__":
    unittest.main()
