"""How the external packages behave over time, with made-up times and frames. Host only, no Wine, no GPU, no clock."""
from pathlib import Path
import subprocess
import tempfile
import unittest

RENDERER = Path(__file__).resolve().parents[1] / "scripts/identityv/render"
# time TIME...: strength and history at each time, `rest` for a frame that was left out on purpose. match PATTERN...: SECONDS:LETTERS, one frame a letter, m is matched,
# any other letter the number of a reason from a.
PROBE = """
#include "EffectTime.hpp"
#include "MatchLog.hpp"
#include <cstdlib>
#include <cstring>
int main(int count, char **a) {
  if (!strcmp(a[1], "time")) {
    dxmt::EffectTime t;
    for (int i = 2; i < count; ++i) if (!strcmp(a[i], "rest")) t.rest(); else { auto s = t.step(atof(a[i]), 60); printf("%.3f %.4f %.4f\\n", s.share, s.hold, s.blend); }
    return 0;
  }
  dxmt::MatchLog log;
  double now = 1000;
  for (int i = 2; i < count; ++i) {
    char *letters;
    double step = strtod(a[i], &letters);
    for (++letters; *letters; ++letters) {
      now += step;
      auto line = log.frame(now, *letters == 'm', *letters == 'm' ? dxmt::Miss::None : dxmt::Miss(*letters-'a'));
      if (!line.empty()) printf("%.1f %s\\n", now-1000, line.c_str());
    }
  }
}
"""


class Timing(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tools = tempfile.TemporaryDirectory()
        work = Path(cls.tools.name)
        (work / "probe.cpp").write_text(PROBE)
        subprocess.run(["/usr/bin/xcrun", "clang++", "-std=c++20", "-Wall", "-Werror", "-fsanitize=address,undefined", "-I", RENDERER, work / "probe.cpp", "-o", work / "probe"], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tools.cleanup()

    def probe(self, *arguments):
        return subprocess.run([Path(self.tools.name) / "probe", *map(str, arguments)], capture_output=True, text=True, check=True).stdout.splitlines()

    def shares(self, times):
        return [float(line.split()[0]) for line in self.probe("time", *times)]

    def test_rises_in_a_third_of_a_second_at_any_rate(self):
        for rate in (30, 60, 120, 144):
            start = 12345.6
            times = [start + i/rate for i in range(rate)]
            got = self.shares([f"{t:.9f}" for t in times])
            self.assertEqual(got[0], 0)
            for t, share in zip(times, got):
                self.assertAlmostEqual(share, min((t-start)/.3, 1), delta=.002)

    def test_one_missed_frame_changes_nothing(self):
        self.assertEqual(self.shares([0, 1, 1.2, 1.4, 1.4333, 1.9, 2.39]), [0, 0, .667, 1, 1, 1, 1])

    def test_a_longer_gap_starts_again(self):
        self.assertEqual(self.shares([1, 1.4, 1.901, 2.051, 2.3]), [0, 1, 0, .5, 1])
        self.assertEqual(self.shares([1, 1.1, 1.5]), [0, .333, 1])  # A short gap while it rises: time goes on.

    def test_comes_in_again_after_a_rest(self):
        """A material package without a camera, or switched off, for a single frame or for long."""
        self.assertEqual(self.shares([1, 1.4, "rest", 1.45, 1.6, 1.75]), [0, 1, 0, .5, 1])
        self.assertEqual(self.shares([1, 1.1, "rest", "rest", 1.2, 1.35, 9]), [0, .333, 0, .5, 0])

    def test_history_follows_time(self):
        first, *rest = (tuple(map(float, line.split()[1:])) for line in self.probe("time", 5, 5+1/60, 5+3/60, 6))
        self.assertEqual(first, (0, 1))
        self.assertAlmostEqual(rest[0][0], .5, delta=.001)
        self.assertAlmostEqual(rest[1][0], .25, delta=.001)
        self.assertAlmostEqual(rest[0][1], .0328, delta=.0002)
        self.assertEqual(rest[2], (0, 1))

    def test_clean_match_is_said_once(self):
        lines = self.probe("match", "0.125:" + "m"*450)
        self.assertEqual(lines, ["10.1 IDV match: 81 frames in 10.0 s, 81 with depth, longest gap 0"])

    def test_missed_frames(self):
        clean, gap = "m"*80, "m"*30 + "gg" + "m"*10 + "jjj" + "m"*35
        lines = self.probe("match", "0.125:" + clean + "m" + gap + clean*3)
        self.assertEqual(lines[1], "20.1 IDV match: 80 frames in 10.0 s, 75 with depth, longest gap 3, first reason: scissor smaller than the picture")
        self.assertEqual([line.split(" IDV")[0] for line in lines], ["10.1", "20.1", "30.1"])  # Once more when it is clean again.
        self.assertIn("80 with depth, longest gap 0", lines[2])

    def test_no_match_at_all(self):
        lines = self.probe("match", "0.125:" + "a"*300)
        self.assertEqual(len(lines), 3)  # Never more often than every ten seconds.
        self.assertIn("0 with depth, longest gap 81, first reason: nothing drawn into the back buffer with inputs", lines[0])
        self.assertIn("longest gap 161", lines[1])

    def test_slow_frames_and_every_reason(self):
        self.assertEqual(len(self.probe("match", "12:mmmm")), 1)
        for letter in "bcdefghijklmno".replace("m", ""):
            self.assertIn("first reason: ", self.probe("match", "11:" + letter*2)[0])


if __name__ == "__main__":
    unittest.main()
