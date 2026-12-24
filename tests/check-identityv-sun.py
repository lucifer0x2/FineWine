"""Shadows of characters, what the processor decides: the search for the sun, the game's own shadows and the choice of parts on
made-up frames, and the switches with an invented clock. check-identityv-shadows.py has the rays. Host only, no Metal, no Wine."""
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
RENDERER = ROOT / "scripts/identityv/render"
PROBES = ROOT / "tests/shadows"
FLAGS = ["-O1", "-Wall", "-Wextra", "-Werror"]


def run(*command):
    done = subprocess.run([str(c) for c in command], capture_output=True, text=True)
    assert not done.returncode, f"{command}: {done.stderr}"
    return done.stdout


class Sun(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.work.cleanup)
        cls.probe = Path(cls.work.name) / "sun"
        run("clang++", "-std=c++20", *FLAGS, "-I", RENDERER, PROBES / "sun.cpp", "-o", cls.probe)

    def find(self, kind):
        text = run(self.probe, kind)
        known, since, lost, *towards = re.fullmatch(r"known=(\d) since=(-?\d+) lost=(-?\d+) (\S+) (\S+) (\S+)\n", text).groups()
        return bool(int(known)), int(since), int(lost), tuple(map(float, towards))

    def test_found_while_the_camera_turns(self):
        for kind in ("plain", "some", "numbers", "upside"):
            with self.subTest(kind):
                known, since, lost, towards = self.find(kind)
                self.assertTrue(known)
                self.assertTrue(29 <= since <= 40, since)
                self.assertEqual(lost, -1)
                self.assertEqual(towards, (-0.480, 0.720, 0.500))

    def test_not_taken_for_the_sun(self):
        # A resting or unknown camera proves nothing, a vector in the camera's own directions turns with it.
        for kind in ("resting", "blind", "view", "long", "split", "few"):
            with self.subTest(kind):
                self.assertEqual(self.find(kind)[1], -1)

    def test_forgotten_and_replaced(self):
        self.assertEqual(self.find("stops")[2], 300 + 601)
        known, _, lost, towards = self.find("other")
        self.assertEqual((known, lost, towards), (True, 301, (0.651, 0.759, 0.000)))

    def test_another_map(self):
        first, kept, resting, other, again, back, fresh = map(int, run(self.probe, "map").split())
        self.assertTrue(first >= 0)
        self.assertEqual(kept, 0)          # ten turns of the camera do not make it blind for another sun
        self.assertEqual(resting, -1)      # which needs a proof of its own,
        self.assertGreater(other, 0)
        self.assertTrue(0 <= again < 10)   # but not a second one after a cut,
        self.assertEqual(back, -1)         # and only the last one is known so well,
        self.assertEqual(fresh, -1)        # until the switch goes off.

    def test_up(self):
        self.assertEqual(run(self.probe, "up").splitlines(), [f"{axis} 0.574 1.000" for axis in (1, 2, 0)])

    def test_shadows_of_the_game(self):
        # Only those that go into a map, of three parts at least, that the scene reads while it is drawn.
        shapes, prepass, late, one, second, last, _ = run(self.probe, "own").split("\n")
        self.assertEqual((shapes.split(), prepass, late, one, second.split()), (["1", "2", "3"], "", "", "", ["1", "2", "3"]))
        self.assertEqual(last.split(), ["9", "0"])  # frames that they last, and what is left in another scene

    def test_shadows_of_the_game_among_many_draws(self):
        first, missing, looks = map(int, run(self.probe, "many").split())
        self.assertEqual((first, missing), (13, 0))  # 20,000 draws and the last ones matter: found once all had their turn, and kept
        self.assertLessEqual(looks, 1500)

    def test_who_is_traced(self):
        # Seen before hidden, bodies before outlines. What is too large or has a depth bias is left out alone.
        self.assertEqual(run(self.probe, "pick").splitlines(), ["2 1 0 4 ", "200 201 0 ", "1 2 ", "0 2 ", "0 ", "1 "])

    def test_instances_are_known_again(self):
        first, second, third, names = run(self.probe, "instances").splitlines()
        self.assertNotIn("9", first.split())  # nobody knows yet that the last one is the only one in the picture
        self.assertEqual((second.split()[0], third.split()[0]), ("9", "9"))
        self.assertEqual(names, "1 0")        # a part that is followed keeps its number, an instance is called by its mesh

    def test_choice(self):
        lines = [tuple(map(float, line.split())) for line in run(self.probe, "choose").splitlines()]
        self.assertEqual(lines[0], (0, 1, 0, .5))
        self.assertEqual(lines[1], (.707, .707, 0, .035))
        self.assertEqual(lines[2], (0, .574, .819, .035))  # 5 degrees become 35
        self.assertEqual(lines[3], (.819, .574, 0, .035))
        self.assertEqual(lines[4], (0, .8, .6, .035))
        self.assertEqual(lines[5][1], 1)

    def test_another_light_comes_in_softly(self):
        begin, stands, whole, first, last, dark, there, still, later = map(float, run(self.probe, "follow").split())
        self.assertEqual((begin, stands, whole), (0, 0, 1))  # the first one comes in where it stands
        self.assertTrue(0 < first < 5, first)
        self.assertLess(last, .1)
        self.assertEqual((dark, there), (0, 0))  # after a cut there is none until the sun is proven, and nothing of the old one
        self.assertEqual((still, later), (0, 1))  # and without a sun the wide cone after ten frames


class Switches(unittest.TestCase):
    """The headers as the runtime has them, with an invented clock and nothing behind them."""
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.work.cleanup)
        cls.dir = Path(cls.work.name)
        (cls.dir / "src/dxmt").mkdir(parents=True)
        (cls.dir / "log").mkdir()
        patched = ("SceneSettings.hpp", "SceneFacts.hpp")
        for name in patched:
            (cls.dir / "src/dxmt" / name).write_bytes((RENDERER / name).read_bytes())
        run("git", "-C", cls.dir, "apply", *(f"--include=src/dxmt/{name}" for name in patched), RENDERER / "character-shadows.patch")
        for name in patched:
            (cls.dir / name).write_bytes((cls.dir / "src/dxmt" / name).read_bytes())
        for name in ("SceneTracer.hpp", "Shadows.hpp", "SunTrace.hpp", "SunFinder.hpp", "OwnShadows.hpp", "CasterPick.hpp", "EffectTime.hpp",
                     "SceneView.hpp", "SceneEpoch.hpp", "scene_tracer.h"):
            (cls.dir / name).write_bytes((RENDERER / name).read_bytes())
        for name in ("Metal.hpp", "winemetal.h", "SceneSwitch.hpp", "log/log.hpp", "util_env.hpp"):
            (cls.dir / name).write_text('#include "stand.hpp"\n')

    def play(self, kind, name=None, old=None, new=None):
        if name:
            text = (RENDERER / name).read_text()
            self.assertIn(old, text)
            (self.dir / name).write_text(text.replace(old, new))
        try:
            run("clang++", "-std=c++20", *FLAGS, "-I", self.dir, "-I", PROBES, PROBES / "switch.cpp", "-o", self.dir / "switch")
            return run(self.dir / "switch", kind).split()
        finally:
            if name:
                (self.dir / name).write_text(text)

    def test_only_what_is_on_now_and_was_on_then(self):
        # Asked for: the tracer, the scenery, the shadows. Both are on, then the shadows go: a frame that waited wants them still.
        right = ["111", "1", "110", "000", "101", "000", "1"]
        self.assertEqual(self.play("waiting"), right)
        self.assertNotEqual(self.play("waiting", "Shadows.hpp", "scene.settings.active() & on &", "scene.settings.active() & (on | 31) &"), right)
        self.assertNotEqual(self.play("waiting", "SceneTracer.hpp", "scene.settings.active() & on &", "scene.settings.active() & (on | 31) &"), right)

    def test_everybody_comes_in_from_nothing(self):
        # The first frame of a scene is left out. In the second one nothing is there yet, then a tenth more after each 0.03 s.
        self.assertEqual(self.play("rise"), ["-", "0.0/1", "0.1/0", "-", "0.0/1", "0.1/0"])

    def test_the_start_tells_nothing_of_hidden_people(self):
        alone, hidden = self.play("start")
        self.assertEqual(alone, hidden)
        alone, hidden = self.play("start", "Shadows.hpp", "if (!tracer.ready()) return;", "if (!tracer.ready()) return time.rest();")
        self.assertNotEqual(alone, hidden)

    def test_another_scene_has_no_vote(self):
        # The draws of this frame went into the depth of the last scene, and the picture is made of another one.
        self.assertEqual(self.play("depth"), ["1", "3", "0.36", "0", "0", "0", "0.00"])
        self.assertEqual(self.play("depth", "SunTrace.hpp", "finder.restart(), own.restart();", "{}")[3:5], ["1", "3"])

    def test_a_pause_ends_what_was_known(self):
        # The sun, the shapes in the game's shadow map and the strength before. Then a second passes without a frame missing.
        self.assertEqual(self.play("clock"), ["1", "3", "0.36", "0", "0", "0", "0.00"])
        self.assertEqual(self.play("clock", "SunTrace.hpp", "finder.restart(), own.restart();", "{}")[3:5], ["1", "3"])
        self.assertNotEqual(self.play("clock", "SceneTracer.hpp", "return light.restart(), void(fresh = true);", "return;")[6], "0.00")

if __name__ == "__main__":
    unittest.main()
