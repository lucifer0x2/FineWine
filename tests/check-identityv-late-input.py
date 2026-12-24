"""The ring that Wine keeps for the late camera (finewine_mouse.h, a new file in patch 0177), compiled as it is: two threads
that note at once, one that stops in the middle, more movement than it holds, and noting that begins and ends by itself.
Host only, no Wine, no GPU."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

PATCH = next((Path(__file__).resolve().parents[1] / "patches/runtime").glob("0177-*.patch"))
PROBE = r"""
#include "finewine_mouse.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>
static finewine_mouse mouse;
static finewine_movement got[4096];

static void threads() { // Each writer counts in its own axis. The sums come out if nothing is lost, doubled or mixed.
  finewine_look look{};
  finewine_mouse_take(&mouse, &look, got, 64, 1);
  std::atomic<int> done{0};
  const int each = 400000;
  std::atomic<uint64_t> taken{0};
  auto write = [&](int axis) {
    for (int i = 1; i <= each; ++i) {
      while (__atomic_load_n(&mouse.count, __ATOMIC_ACQUIRE) - taken > 900) std::this_thread::yield(); // A mouse is slower than this loop.
      finewine_mouse_note(&mouse, 10000ull*i + axis, i, axis ? 0 : 1 + i % 7, axis ? 1 + i % 5 : 0);
    }
    ++done;
  };
  std::thread a(write, 0), b(write, 1);
  long x = 0, y = 0, wrong = 0, wantX = 0, wantY = 0;
  auto drain = [&] {
    for (unsigned n; (n = finewine_mouse_take(&mouse, &look, got, 64, 1)); taken = look.taken) for (unsigned i = 0; i < n; ++i) {
      const auto &m = got[i];
      x += m.dx, y += m.dy;
      wrong += m.came != 10000ull*m.time + !m.dx || (m.dx ? m.dy != 0 || m.dx != 1 + int(m.time % 7) : m.dy != 1 + int(m.time % 5));
    }
    taken = look.taken;
  };
  while (done < 2) drain();
  a.join(), b.join(), drain(), drain();
  for (int i = 1; i <= each; ++i) wantX += 1 + i % 7, wantY += 1 + i % 5;
  printf("threads: %ld %ld off, %ld mixed, %u lost\n", x-wantX, y-wantY, wrong, look.lost);
}
static void stopped() { // A thread is killed between taking its number and writing.
  finewine_look look{};
  finewine_mouse_take(&mouse, &look, got, 64, 1);
  finewine_mouse_note(&mouse, 1, 1, 1, 0);
  ++mouse.count;
  finewine_mouse_note(&mouse, 3, 3, 3, 0);
  const unsigned first = finewine_mouse_take(&mouse, &look, got, 64, 1), soon = finewine_mouse_take(&mouse, &look, got, 64, 2), then = finewine_mouse_take(&mouse, &look, got, 64, 3);
  printf("stopped: %u, at once %u, then %u (%d), %u lost\n", first, soon, then, got[0].dx, look.lost);
}
static void late() { // One that wakes up after the ring has gone round writes its old movement over a newer one.
  finewine_look look{};
  finewine_mouse_take(&mouse, &look, got, 64, 1);
  const uint64_t old = ++mouse.count;
  for (int i = 0; i < FINEWINE_MOVEMENTS; ++i) finewine_mouse_note(&mouse, 7, 7, 7, 7);
  mouse.last[old % FINEWINE_MOVEMENTS].moved = 9ull << 32 | 9 << 16 | 9; // Half of it.
  unsigned all = 0, strange = 0;
  for (int k = 0; k < 4; ++k) for (unsigned n = finewine_mouse_take(&mouse, &look, got, 4096, 1 + 3*k), i = 0; i < n; ++i, ++all) strange += got[i].dx != 7;
  printf("late: %u of %d, %u strange, %u lost\n", all, FINEWINE_MOVEMENTS, strange, look.lost);
}
static void round() {
  finewine_look look{};
  finewine_mouse_take(&mouse, &look, got, 64, 1);
  for (int i = 0; i < 3000; ++i) finewine_mouse_note(&mouse, i, i, i % 100 + 1, -40000);
  const unsigned n = finewine_mouse_take(&mouse, &look, got, 4096, 1);
  printf("round: %u, first %u, last %u %d %d, %u lost\n", n, got[0].time, got[n-1].time, got[n-1].dx, got[n-1].dy, look.lost);
}
static void behind() { // Three hours at 1000 Hz while one that reads was asleep. It does not count them one by one.
  finewine_look look{};
  finewine_mouse_take(&mouse, &look, got, 64, 1);
  mouse.count += 3ull*3600*1000;
  for (int i = 0; i < 1100; ++i) finewine_mouse_note(&mouse, i, i, 1, 0);
  const auto t = std::chrono::steady_clock::now();
  unsigned all = 0;
  for (unsigned n; (n = finewine_mouse_take(&mouse, &look, got, 64, 1));) all += n;
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
  printf("behind: %u, %u lost, quick %d\n", all, look.lost, ms < 5);
}
static void begins() {
  const int before = finewine_mouse_wanted(&mouse, 5000);
  finewine_look a{}, b{};
  finewine_mouse_take(&mouse, &a, got, 64, 5000);
  const int asked = finewine_mouse_wanted(&mouse, 6000), late = finewine_mouse_wanted(&mouse, 6001), ended = mouse.looked;
  finewine_mouse_note(&mouse, 6500, 6500, 5, 5); // One that had asked just before the end.
  const unsigned n = finewine_mouse_take(&mouse, &a, got, 64, 9000), m = finewine_mouse_take(&mouse, &b, got, 64, 9000);
  printf("begins: %d %d %d %d, old %u %u, marks %u %u\n", before, asked, late, ended, n, m, a.read_message, b.read_position);
}
static void marks() {
  uint32_t mark = 0xfffffff0u;
  finewine_mouse_reached(&mark, 0xffffffe0u);
  const uint32_t back = mark;
  finewine_mouse_reached(&mark, 16); // The clock has gone round.
  finewine_mouse_reached(&mark, 0xfffffff8u);
  std::atomic<bool> stop{false};
  uint32_t shared = 0;
  long fell = 0;
  std::thread look([&] { for (uint32_t was = 0; !stop;) { const uint32_t now = __atomic_load_n(&shared, __ATOMIC_ACQUIRE); fell += now < was; was = now; } });
  auto push = [&](uint32_t first) { for (uint32_t t = first; t < 300000; t += 2) finewine_mouse_reached(&shared, t); };
  std::thread a(push, 1), b(push, 2);
  a.join(), b.join(), stop = true, look.join();
  printf("marks: %x %u, %ld fell, %u\n", back, mark, fell, shared);
}
int main(int, char **a) {
  if (!strcmp(a[1], "threads")) threads();
  if (!strcmp(a[1], "stopped")) stopped();
  if (!strcmp(a[1], "late")) late();
  if (!strcmp(a[1], "round")) round();
  if (!strcmp(a[1], "begins")) begins();
  if (!strcmp(a[1], "behind")) behind();
  if (!strcmp(a[1], "marks")) marks();
}
"""


def added(patch, name):
    """The text of a file that a patch makes."""
    part = next(p for p in patch.split("\ndiff --git ") if f"+++ b/{name}\n" in p)
    return "\n".join(line[1:] for line in part.split("\n") if line.startswith("+") and not line.startswith("+++")) + "\n"


class LateInput(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        folder = Path(cls.folder.name)
        (folder / "finewine_mouse.h").write_text(added(PATCH.read_text(), "dlls/win32u/finewine_mouse.h"))
        (folder / "ring.cpp").write_text(PROBE)
        for name, how in (("ring", "address,undefined"), ("race", "thread")):
            subprocess.run([shutil.which("xcrun"), "clang++", "-std=c++20", "-O1", "-Wall", "-Wextra", "-Werror", f"-fsanitize={how}", "-fno-sanitize-recover=all",
                            str(folder / "ring.cpp"), "-o", str(folder / name)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def says(self, kind, expected, tool="ring"):
        out = subprocess.run([Path(self.folder.name) / tool, kind], capture_output=True, text=True, timeout=120)
        self.assertEqual(out.returncode, 0, out.stderr[-2000:])
        self.assertEqual(out.stdout.strip(), expected)

    def test_two_threads(self):
        for tool in ("ring", "race"):
            self.says("threads", "threads: 0 0 off, 0 mixed, 0 lost", tool)

    def test_a_thread_that_stops_in_the_middle(self):
        """Its own movement is lost, the next look goes on behind it."""
        self.says("stopped", "stopped: 1, at once 0, then 1 (3), 1 lost")

    def test_a_thread_that_wakes_up_a_round_later(self):
        self.says("late", "late: 1023 of 1024, 0 strange, 2 lost")

    def test_more_than_the_ring_holds(self):
        self.says("round", "round: 1024, first 1976, last 2999 100 -32768, 1976 lost")

    def test_one_that_has_not_asked_for_hours(self):
        self.says("behind", "behind: 1024, 10800076 lost, quick 1")

    def test_noting_begins_with_a_look_and_ends_by_itself(self):
        self.says("begins", "begins: 0 1 0 0, old 0 0, marks 9000 9000")

    def test_the_marks_never_go_back(self):
        for tool in ("ring", "race"):
            self.says("marks", "marks: fffffff0 16, 0 fell, 299999", tool)

    def test_nothing_leaves_the_process(self):
        text = "\n".join(line for line in PATCH.read_text().split("\n") if line.startswith("+"))
        for word in ("shm_open", "mmap", "pthread_mutex", "open(", "socket"):
            self.assertNotIn(word, text)


if __name__ == "__main__":
    unittest.main()
