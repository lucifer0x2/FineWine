"""Shadows of characters: the rays on a made-up scene whose shadow is known, and who is seen at all, also in fog and smoke.
check-identityv-sun.py has the light and the switches. Host only: draws offscreen with Metal, no window, no Wine. Left out where
the GPU cannot trace rays, and unless DXMT_IDV_SCENE_UNSAFE opens the lock: then it only compiles."""
import os
from pathlib import Path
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


class Rays(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.work = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.work.cleanup)
        work = Path(cls.work.name)
        (work / "unix").mkdir()
        (work / "scene_tracer.h").write_bytes((RENDERER / "scene_tracer.h").read_bytes())
        parts = ("scene_tracer", "scene_bodies", "shadow_tracer")
        for name in ("scene_tracer_private.h", *(f"{part}.c" for part in parts)):
            (work / "unix" / name).write_bytes((RENDERER / name).read_bytes())
        for part in parts:
            cls.compile(work / f"unix/{part}.c", work / f"{part}.o")
        cls.link("probe", *(work / f"{part}.o" for part in parts))
        cls.shaders = work / "all.metal"
        cls.source = (RENDERER / "Tracer.metal").read_text() + (RENDERER / "Shadows.metal").read_text()
        cls.shaders.write_text(cls.source)
        if os.environ.get("DXMT_IDV_SCENE_UNSAFE") != "freezes-the-mac":
            raise unittest.SkipTest("Compiled only. Rays are locked, they can freeze the whole Mac: scripts/identityv/README.md")
        if run(work / "probe", cls.shaders).startswith("no rays"):
            raise unittest.SkipTest("This GPU cannot trace rays")

    @staticmethod
    def compile(source, out):
        run("clang", "-x", "objective-c", *FLAGS, "-c", source, "-o", out)

    @classmethod
    def link(cls, probe, *objects):
        work = Path(cls.work.name)
        run("clang++", "-std=c++20", *FLAGS, "-Wno-missing-field-initializers", "-fno-objc-arc", "-I", work, PROBES / f"{probe}.mm", *objects,
            "-o", work / probe, "-framework", "Metal", "-framework", "Foundation")

    def broken(self, *rules):
        """The shaders with one rule taken out, or some, to see that a test notices it: old, new, old, new..."""
        text = self.source
        for old, new in zip(rules[::2], rules[1::2]):
            self.assertIn(old, text)
            text = text.replace(old, new)
        path = Path(self.work.name) / f"broken{abs(hash(rules))}.metal"
        path.write_text(text)
        return path

    def draw(self, shaders=None, **scene):
        text = run(Path(self.work.name) / "probe", shaders or self.shaders, *(f"{k}={v}" for k, v in scene.items()))
        got = dict(part.split("=") for part in text.split())
        got = {k: v if k == "sum" else float(v) for k, v in got.items()}
        self.assertEqual((got["error"], got["alpha"]), (0, 0), text)
        return got

    def test_shadow_lies_where_it_belongs(self):
        for scene in ({}, {"short": 1}, {"plain": 1}, {"metre": 1}, {"sunx": .7, "sunz": -.3}):
            with self.subTest(scene=scene):
                got = self.draw(**scene)
                self.assertEqual(got["done"], 1)
                self.assertGreater(got["shaded"], 200)
                self.assertLess(got["wrong"], .0025)
                self.assertTrue(.3 < got["dark"] < .5, got)
                self.assertLess(got["figure"], 60)  # pixels of the figure itself, all on its outline

    def test_hidden_figure_changes_nothing(self):
        got = self.draw(wall=1.5)
        self.assertGreater(got["shaded"], 20)  # its shadow would be in the picture
        self.assertEqual(got["changed"], 0)
        self.assertGreater(self.draw(self.broken("seen > 0 ? seen/(seen + .5f*unseen)*min(1.f, seen/40)*clear : 0.f", "1"), wall=1.5)["changed"], 20)

    def test_hidden_figure_beside_a_visible_one(self):
        # A thin wall between them, an arm of each up to it. The light comes from the hidden side.
        sun = {"sunx": -.35, "sunz": .75, "contact": .5, "own": .5}
        lends = self.broken("if (a == b) return true;", "return true;")
        for gap in (.35, .45):
            for named in (0, 1):
                with self.subTest(gap=gap, named=named):
                    alone, both = (self.draw(beside=gap, named=named, other=other, **sun) for other in (0, 1))
                    self.assertGreater(alone["changed"], 1000)
                    self.assertGreater(both["shaded"], alone["shaded"] + 200)  # the other's shadow would be in the picture
                    self.assertEqual(both["sum"], alone["sum"])
            alone, both = (self.draw(lends, beside=gap, other=other, **sun) for other in (0, 1))
            self.assertNotEqual(both["sum"], alone["sum"])

    def test_two_people_under_one_name(self):
        # Something that both have was taken for their bones. One stands hidden two metres behind the other.
        scene = {"named": 2, "beside": 1, "arms": 0, "sunx": -.35, "sunz": 1.2}
        alone, both = (self.draw(other=other, **scene) for other in (0, 1))
        self.assertGreater(both["shaded"], alone["shaded"] + 200)
        self.assertEqual(both["sum"], alone["sum"])
        self.assertNotEqual(self.draw(self.broken("return length(way) <= 1;", "return true;"), other=1, **scene)["sum"], alone["sum"])

    def test_hidden_right_behind_a_sheet(self):
        # Four millimetres behind it, 6.5 metres away, and at 14 metres with a near plane at one centimetre: three steps of the depth.
        for scene, old in (({}, "2e-5f"), ({"near": .01, "z": 8.8}, "4/16777216.f")):
            with self.subTest(scene=scene):
                self.assertEqual(self.draw(sheet=.004, contact=.5, **scene)["changed"], 0)
                # It has the color of the sheet, so that rule has to go as well to see this one alone.
                blind = "min(1.f, seen/40)*clear", "min(1.f, seen/40)"
                self.assertEqual(self.draw(self.broken(*blind), sheet=.004, contact=.5, **scene)["changed"], 0)
                wide = self.broken(*blind, "constant float traceExact = 1/16777216.f;", f"constant float traceExact = {old};")
                self.assertGreater(self.draw(wide, sheet=.004, contact=.5, **scene)["changed"], 20)

    def test_covered_by_fog(self):
        # Neither fog nor smoke is in the depth. Who has their color leaves nothing, at any distance, also beside a lamp in the fog.
        blind = self.broken("min(1.f, seen/40)*clear", "min(1.f, seen/40)")
        scenes = [{"z": away - 5, "fog": 0} for away in (5, 10, 15, 30, 40)]
        for scene in (*scenes, {"fog": 0, "glow": 1}, {"fog": 0, "grain": 4}, {"fog": .03}, {"smoke": 1.6}):
            with self.subTest(scene=scene):
                self.assertLessEqual(self.draw(contact=.5, own=.5, **scene)["most"], 1)
        for scene in (*scenes[:3], {"smoke": 1.6}):
            self.assertGreater(self.draw(blind, contact=.5, own=.5, **scene)["most"], 5)
        # The edges are where the figure ends, not where something nearer covers it.
        half = {"fog": 0, "wall": .12, "post": 1}
        self.assertEqual(self.draw(**half)["changed"], 0)
        self.assertGreater(self.draw(self.broken("traceDistance(f, z) >= distance - .3f", "true"), **half)["changed"], 20)
        # And neither a lamp's gradient nor the grain of the picture is an edge.
        grain = "if (grain == 24) grain = 0;", "grain = 0;"
        self.assertGreater(self.draw(self.broken(*grain), fog=0, grain=4)["most"], 5)
        self.assertGreater(self.draw(self.broken(*grain, "(in - deep + far - out)/4", "0"), fog=0, glow=1)["most"], 5)

    def test_half_covered_by_fog(self):
        clear, thin, half, thick = (self.draw(fog=fog)["dark"] for fog in (1, .5, .1, .04))
        self.assertAlmostEqual(thin, clear, delta=.002)  # what everybody sees keeps its shadow,
        self.assertTrue(.3*clear < half < .9*clear, half)
        self.assertLess(thick, .2*clear)  # and it goes with the figure

    def test_comes_in_softly_and_goes_at_once(self):
        # A quarter more in each frame. Then the fog closes from one frame to the next.
        whole = self.draw()["dark"]
        for steps in range(4):
            self.assertAlmostEqual(self.draw(steps=steps, rise=.25)["dark"]/whole, (steps+1)/4, delta=.02)
        self.assertEqual(self.draw(steps=9, rise=.25, fog=0)["changed"], 0)

    def test_shadow_that_the_game_draws(self):
        # Of the body and the head. The arm in front of them keeps ours, and so does the contact of all.
        rest = self.draw(arm=.3, drawn=2)
        self.assertGreater(rest["shaded"], 50)
        self.assertLess(rest["wrong"], .001)
        self.assertGreater(rest["dark"], .2)
        self.assertEqual(self.draw(drawn=2)["changed"], 0)
        self.assertGreater(self.draw(drawn=2, contact=.5)["feet"], .04)

    def test_outline_that_is_too_large(self):
        self.assertEqual(self.draw(large=3)["sum"], self.draw()["sum"])  # it alone is left out

    def test_shade_follows_what_is_seen(self):
        whole = self.draw()["dark"]
        for percent in (10, 30, 60):  # of the figure's pixels, the others are left out as while it dissolves
            self.assertAlmostEqual(self.draw(dissolve=percent)["dark"]/whole, percent/100, delta=.06)
        self.assertTrue(.2 < self.draw(wall=.12)["dark"]/whole < .6)  # half behind a post

    def test_index_that_was_changed_after_the_draw(self):
        # It leads to the positions of something else, behind (1) or in front (2) of those of the figure.
        right = self.draw(bad=3)
        for bad in (1, 2):
            self.assertEqual(self.draw(bad=bad)["sum"], right["sum"])
        self.assertNotEqual(self.draw(self.broken("if (index - c.base >= c.vertices) return false;", ""), bad=1)["sum"], right["sum"])

    def test_normal_that_cannot_be_made(self):
        # Posts one pixel wide in front of the sky, and a picture one pixel wide.
        for endless in (0, 1):
            got = self.draw(endless=endless, contact=.5)
            self.assertEqual(got["poor"], 0)
            self.assertGreater(got["none"], 1000)
        shaders = self.broken("if (!(size2 > 1e-24f && size2 < 1e12f)) return float3(0);", "")
        self.assertGreater(self.draw(shaders, endless=1)["poor"], 1000)

    def test_figure_shades_itself(self):
        # A coarse ball alone has no shadow on its lit side, however flat its triangles are. An arm in front of it has.
        alone = self.draw(ball=1, own=.5, sunx=-.3, sunz=-.6)
        self.assertGreater(alone["bright"], 500)
        self.assertEqual((alone["selfshaded"], alone["selfwrong"]), (0, 0))
        for gap in (.15, .3):
            arm = self.draw(ball=1, own=.5, arm=gap, sunx=-.3, sunz=-.6)
            self.assertGreater(arm["selfshaded"], 30)
            self.assertLess(arm["selfwrong"], .03)  # what is left are pixels half on the arm, half on the ball
            self.assertGreater(arm["selfdark"], .4)

    def test_scenery_that_keeps_the_sun_away(self):
        # Behind a wall the picture is dark already. Only the tracer that knows the wall can tell.
        unknown, known = self.draw(block=1, own=.5), self.draw(block=2, own=.5)
        self.assertGreater(unknown["changed"], 300)
        self.assertEqual((known["done"], known["changed"]), (1, 0))
        self.assertGreater(self.draw(block=2, contact=.5)["feet"], .03)  # the contact stays
        self.assertEqual((known["top"], known["kept"]), (1, 0))  # the structure with both goes when nobody asks for it

    def test_outline_keeps_its_color(self):
        unknown, known = self.draw(contact=.5, outline=1), self.draw(contact=.5, outline=2)
        self.assertGreater(unknown["figure"], 2*known["figure"])  # what is left lies beside the shadow
        self.assertLess(known["figure"], 250)
        self.assertLess(known["wrong"], .0035)
        # A hull that lies close around the body must not pass for it.
        arm = self.draw(own=.5, outline=2, hull=.008, arm=.3, sunx=-.3, sunz=-.6)
        self.assertGreater(arm["selfshaded"], 100)
        self.assertLess(arm["selfwrong"], .03)

    def test_nothing_to_draw(self):
        for scene in ({"figure": 0}, {"figure": 0, "wall": 1.5}):
            got = self.draw(**scene)
            self.assertEqual((got["done"], got["changed"]), (0, 0))

    def test_switched_off(self):
        got = self.draw()
        self.assertGreater(got["freed"], 2.5)  # megabytes: two textures of 660x440 pixels with 10 bytes each
        self.assertEqual(got["again"], 1)      # and it comes back

    def test_sizes(self):
        # Below 320x180 there is no scene, above 3840x2400 pixels too much memory would go.
        self.assertEqual([self.draw(width=width)["done"] for width in (264, 330, 1650, 3960)], [0, 1, 1, 0])

    def test_first_rays(self):
        # They take Metal long, so they run on another queue. Until they are done nothing is encoded, and a tracer that is let go lives on.
        work = Path(self.work.name)
        rest = [work / f"{part}.o" for part in ("scene_bodies", "shadow_tracer")]
        self.link("warm", work / "scene_tracer.o", *rest)
        queues, early, alive, ready, gone = map(int, run(work / "warm", self.shaders).split())
        self.assertEqual((queues, early, alive, ready, gone), (2, 0, 1, 1, 1))
        source = (work / "unix/scene_tracer.c").read_text()
        commit = "  [commands commit];\n"
        self.assertIn(commit, source)
        (work / "unix/broken.c").write_text(source.replace(commit, commit + "  atomic_store(&t->state, 1);\n"))
        self.compile(work / "unix/broken.c", work / "broken.o")
        self.link("warm", work / "broken.o", *rest)
        self.assertGreater(int(run(work / "warm", self.shaders).split()[1]), 0)

    def test_missing_shaders(self):
        shaders = Path(self.work.name) / "missing.metal"
        shaders.write_text(self.source.replace("void shadow_trace(", "void something_else("))
        got = self.draw(shaders)
        self.assertEqual((got["state"], got["changed"]), (-1, 0))

    def test_contact(self):
        standing, flying = self.draw(strength=0, contact=.5), self.draw(strength=0, contact=.5, lift=.6)
        self.assertGreater(standing["feet"], .04)
        self.assertEqual(flying["changed"], 0)

    def test_spared(self):
        plain = self.draw()
        self.assertLess(self.draw(red=1)["dark"], .5*plain["dark"])  # the light of a hunter
        self.assertEqual(self.draw(bright=250, darker=0)["changed"], 0)  # lamps
        self.assertLess(self.draw(z=20)["changed"], 20)               # far away, in the fog
        self.assertEqual(self.draw(x=-.9, split=1, sunx=.6)["left"], 0)
        self.assertGreater(self.draw(x=-.9, sunx=.6)["left"], 0)


if __name__ == "__main__":
    unittest.main()
