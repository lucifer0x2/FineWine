"""What the pipeline trace says, with made-up times. Host only, no Wine, no GPU, no clock."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

RENDERER = Path(__file__).resolve().parents[1] / "scripts/identityv/render"
# Each argument is one event: s=need shader, S=shader done, p=need pipeline, P=pipeline done, w=wait begins, W=wait ends, f=frame,
# q=task goes into the queue, Q=a worker takes it.
# q:ID:TIME  Q:ID:TIME  s:ID:TIME  S:ID:stored|new:READ:TRANSLATE:LIBRARY:FUNCTION  p:ID:TIME  P:ID:STATE:TIME:SHADER+SHADER  w:TIME  W:ID:TIME  f:TIME
# w:TIME:THREAD and W:ID:TIME:THREAD tell the waits of two encoding threads apart.
PROBE = r"""
#include "PipelineTally.hpp"
#include <cstdlib>
#include <map>
#include <sstream>
static const void *id(const std::string &s) { return reinterpret_cast<const void *>(size_t(std::atoi(s.c_str()))); }
int main(int count, char **a) {
  dxmt::PipelineTally t;
  std::map<std::string, double> begun;
  auto say = [](const std::string &s) { if (!s.empty()) puts(s.c_str()); };
  for (int i = 1; i < count; ++i) {
    std::vector<std::string> v;
    std::stringstream in(a[i]);
    for (std::string part; std::getline(in, part, ':');) v.push_back(part);
    auto n = [&](size_t k) { return std::atof(v.at(k).c_str()); };
    switch (v[0][0]) {
    case 's': t.needShader(id(v[1]), n(2)); break;
    case 'S': { dxmt::ShaderCost c; c.name = "x" + v[1]; c.stored = v[2] == "stored"; c.read = n(3); c.translate = n(4); c.library = n(5); c.function = n(6); t.gotShader(id(v[1]), c); break; }
    case 'q': t.queued(id(v[1]), n(2)); break;
    case 'Q': t.started(id(v[1]), n(2)); break;
    case 'p': t.needPipeline(id(v[1]), "render", n(2)); break;
    case 'P': { std::vector<const void *> uses; std::stringstream list(v[4]); for (std::string s; std::getline(list, s, '+');) uses.push_back(id(s)); t.gotPipeline(id(v[1]), uses, n(2), true, n(3)); break; }
    case 'w': v.resize(3); t.beginWait(begun[v[2]] = n(1)); break;
    case 'W': v.resize(4); say(t.endWait(id(v[1]), begun[v[3]], n(2))); break;
    case 'f': say(t.frame(n(1))); say(t.summary(n(1))); break;
    }
  }
  puts(t.sum().c_str());
}
"""


class Pipelines(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tools = tempfile.TemporaryDirectory()
        work = Path(cls.tools.name)
        (work / "probe.cpp").write_text(PROBE)
        subprocess.run(["/usr/bin/xcrun", "clang++", "-std=c++20", "-Wall", "-Werror", "-fsanitize=address,undefined", "-I", RENDERER, work / "probe.cpp", "-o", work / "probe"], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tools.cleanup()

    def probe(self, *events):
        return subprocess.run([Path(self.tools.name) / "probe", *events], capture_output=True, text=True, check=True).stdout.splitlines()

    def numbers(self, line, pattern):
        found = re.search(pattern, line)
        self.assertTrue(found, (pattern, line))
        return tuple(map(float, found.groups()))

    def test_long_wait_names_its_parts(self):
        lines = self.probe("p:9:100", "s:1:100", "s:2:100", "S:1:stored:.2:0:.1:.1", "S:2:new:.2:3:.1:.1", "w:102", "P:9:30:135:1+2", "W:9:136")
        self.assertEqual(lines[0], "waited 34.0 ms for render x1+x2, needed 2.0 ms before: 2 new shaders, 1 from the database, read 0.4, translate 3.0, library 0.2, function 0.2, state 30.0, in the queue 0.0 for shaders, 0.0 for the pipeline")

    def test_time_in_the_queue(self):
        """The pipeline goes in twice, because its shaders are not ready the first time. A known shader's time does not count again."""
        lines = self.probe("s:3:0", "q:3:0", "Q:3:50", "S:3:new:0:1:0:0", "s:1:100", "q:1:100", "p:9:100", "q:9:100", "Q:1:101.5", "Q:9:100.5",
                           "w:101", "S:1:new:0:3:0:0", "q:9:105", "Q:9:107", "P:9:20:127:1+3", "W:9:127")
        self.assertIn("needed 1.0 ms before: 1 new shaders", lines[0])
        self.assertIn("state 20.0, in the queue 1.5 for shaders, 2.5 for the pipeline", lines[0])
        self.assertEqual(self.numbers(lines[1], r"(\d+) tasks, in the queue ([\d.]+) ms, longest ([\d.]+)$"), (4, 54, 50))

    def test_a_new_object_at_an_old_address_starts_from_zero(self):
        """The device went away and another one put its shader and its pipeline where the first had them."""
        first = ["s:1:0", "q:1:0", "Q:1:70", "S:1:stored:0:0:0:0", "p:9:0", "q:9:0", "Q:9:80", "P:9:1:81:1"]
        second = ["s:1:500", "q:1:500", "Q:1:501", "p:9:500", "q:9:500", "Q:9:502", "w:502", "P:9:20:522:1", "W:9:522"]
        lines = self.probe(*first, *second)
        self.assertIn(": 0 new shaders", lines[0])  # The second shader is not done, whatever the first one was.
        self.assertIn("in the queue 0.0 for shaders, 2.0 for the pipeline", lines[0])
        lines = self.probe(*first, *second[:3], "S:1:new:0:1:0:0", *second[3:])
        self.assertIn("in the queue 1.0 for shaders, 2.0 for the pipeline", lines[0])

    def test_ten_seconds_with_only_tasks_are_reported(self):
        """The tasks are taken in one window and finished in the next. The lines together have to give the sum."""
        frames = [f"f:{t}" for t in range(0, 20001, 40)]
        lines = self.probe(*frames[:240], "s:1:9000", "q:1:9000", "Q:1:9400", *frames[240:260], "S:1:new:0:1:0:0", *frames[260:])
        tasks = [self.numbers(line, r"(\d+) tasks, in the queue ([\d.]+) ms") for line in lines]
        self.assertEqual(tasks, [(1, 400), (0, 0), (1, 400)])

    def test_shaders_of_an_earlier_pipeline_are_not_counted_again(self):
        lines = self.probe("s:1:100", "S:1:new:0:5:0:0", "p:9:500", "w:500", "P:9:20:520:1", "W:9:520")
        self.assertIn("for render x1, needed 0.0 ms before: 0 new shaders, 0 from the database, read 0.0, translate 0.0", lines[0])

    def test_short_waits_only_in_the_sum(self):
        lines = self.probe("p:9:0", "s:1:0", "S:1:stored:0:0:0:0", "w:0", "P:9:1:1:1", "W:9:1.5", "w:10", "W:9:14")
        self.assertEqual(len(lines), 1)
        self.assertEqual(self.numbers(lines[0], r"(\d+) waits, ([\d.]+) ms, longest ([\d.]+), (\d+) over 4 ms"), (2, 5.5, 4, 0))

    def test_compiled_again_with_known_shaders(self):
        """Metal lost it (all shaders from the database), a new shader, and one from Metal's cache."""
        lines = self.probe("s:1:0", "S:1:stored:0:0:0:0", "s:2:0", "S:2:new:0:0:0:0", "p:7:0", "P:7:20:20:1", "p:8:0", "P:8:20:20:1+2", "p:9:0", "P:9:.3:1:1",
                           "w:0", "W:7:6", "w:10", "W:8:14", "w:20", "W:9:21")
        self.assertEqual(self.numbers(lines[-1], r"(\d+) compiled by Metal, (\d+) of them with known shaders, waits for those ([\d.]+) ms"), (2, 1, 6))

    def test_long_frames_know_their_waits(self):
        lines = self.probe("f:1000", "f:1016", "w:1020", "W:9:1120", "f:1130", "f:1230")
        self.assertIn("frame of 114 ms, waits in it 100", lines)
        self.assertEqual(sum("frame of" in line for line in lines), 1)  # The last one was long without a wait.
        self.assertEqual(self.numbers(lines[-1], r"(\d+) of (\d+) frames over 50 ms, (\d+) ms, waits in them (\d+)"), (2, 3, 214, 100))

    def test_a_wait_over_two_frames_is_split(self):
        lines = self.probe("f:0", "w:10", "f:100", "W:9:160", "f:200")
        self.assertEqual([line for line in lines if line.startswith("frame")], ["frame of 100 ms, waits in it 90", "frame of 100 ms, waits in it 60"])

    def test_two_devices_wait_at_once(self):
        """Each wait has its own length. A frame counts the time in which any thread waited, so never more than it took itself."""
        lines = self.probe("f:0", "w:10:a", "w:111:b", "W:8:134:b", "f:140", "W:9:150:a", "f:200")
        self.assertEqual([self.numbers(line, r"^waited ([\d.]+) ms")[0] for line in lines if line.startswith("waited")], [23, 140])
        self.assertEqual([line for line in lines if line.startswith("frame")], ["frame of 140 ms, waits in it 130", "frame of 60 ms, waits in it 10"])
        self.assertEqual(self.numbers(lines[-1], r"(\d+) waits, ([\d.]+) ms, longest ([\d.]+)"), (2, 163, 140))
        lines = self.probe("f:0", "w:10:a", "w:20:b", "W:8:50:a", "W:9:90:b", "f:100")
        self.assertIn("frame of 100 ms, waits in it 80", lines)

    def test_one_line_in_ten_seconds_and_none_for_nothing(self):
        frames = [f"f:{t}" for t in range(0, 45000, 20)]
        self.assertEqual(len(self.probe(*frames)), 1)
        lines = self.probe(*frames[:600], "p:9:12000", "P:9:1:12001:", *frames[600:])
        self.assertEqual([line[:9] for line in lines], ["in 10.0 s", "since the"])
        self.assertIn("1 built, 0 failed", lines[0])


if __name__ == "__main__":
    unittest.main()
