"""Reflections, lamp light and light shafts, the part that needs no GPU: which lamps are believed and lit, which scenery is kept
and for how long, which draws are looked at, and what DXMT asks the Mac side for when the switches change."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent / "lighting"))
from made import FLAGS, PROBES, RENDERER, Made, run


class Lamps(Made):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        run("clang", *FLAGS, "-I", cls.work, PROBES / "lamps.c", cls.work / "unix/lamp_finder.c", "-o", cls.work / "probe")

    def find(self, *case):
        *lines, last = self.probe(*case).splitlines()
        return [tuple(map(float, line.split())) for line in lines], int(last.removeprefix("lit "))

    def test_street_lamp(self):
        for case in ("lamp", "resting", "behind"):  # behind the camera it goes on shining
            with self.subTest(case):
                [(x, y, z, size, share, red)], lit = self.find(case)
                self.assertLess(max(abs(x-1), abs(y-2.5), abs(z-8)), .03)
                self.assertAlmostEqual(size, .15, delta=.01)
                self.assertGreater(share, .7)
                self.assertEqual((red, lit), (0, 1))
        self.assertEqual(self.find("two")[1], 2)

    def test_no_lamp(self):
        # A spark in front of a far wall, a large white wall, a bright day, something seen for five frames.
        for case in ("spark", "wall", "day", "brief"):
            with self.subTest(case):
                self.assertEqual(self.find(case)[1], 0)

    def test_red_warning_light(self):
        [(*_, share, red)], _ = self.find("red", ".5")
        self.assertGreater(share, .9)  # how sure it is does not hang on a strength: each effect asks its own, once
        self.assertEqual(self.find("red", ".5")[1], 0)
        self.assertEqual(self.find("red", "1")[1], 1)  # only the full strength of the switch allows it

    def test_goes_out(self):
        self.assertLess(self.find("out")[0][0][4], self.find("lamp")[0][0][4] - .3)

    def test_places_are_given_back(self):
        self.assertEqual(self.probe("street"), "40 0\n")  # a walk past 40 lamps, with 24 places
        shone, _ = map(int, self.probe("alley").split())  # so close together that all places are taken by those behind
        self.assertGreaterEqual(shone, 36)
        self.assertEqual(self.probe("places"), "1 0 0 1\n")  # a farther one pushes nobody out, a nearer one does

    def test_nobody_goes_out_at_once(self):
        for glow in (".5", "-.5"):  # the second one with a number that `ease` cuts from 8 to 3 and back
            with self.subTest(glow):
                changes, jump, most, far = map(int, self.probe("square", glow).split())
                self.assertGreater(changes, 50)  # 24 lamps, and the camera looks round
                self.assertLessEqual(jump, 12)   # percent of a lamp in a frame, so 0.15 s at least
                self.assertLessEqual(most, 14)
                self.assertEqual(far, 0)         # beyond 45 m none


class Scenery(Made):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        run("clang", *FLAGS, "-I", cls.work, PROBES / "things.c", cls.work / "unix/scenery_store.c", "-o", cls.work / "probe")

    def test_what_is_kept(self):
        self.assertEqual(self.probe("stays"), "0 0 2 1\n")  # the second look has to be some frames later
        self.assertEqual(self.probe("twins"), "0 0 2 2\n")
        self.assertEqual(self.probe("moves"), "0\n")
        self.assertEqual(self.probe("rests"), "0 2\n")      # a mover is left alone for a while
        self.assertEqual(self.probe("small"), "0\n")

    def test_what_the_picture_never_shows(self):
        self.assertEqual(self.probe("hidden"), "0 2\n")

    def test_what_is_thrown_away(self):
        self.assertEqual(self.probe("gone"), "1 -1\n")
        self.assertEqual(self.probe("there"), "0 0\n")
        self.assertEqual(self.probe("covered"), "0 0\n")  # something stands before it
        self.assertEqual(self.probe("elsewhere"), "0\n")

    def test_characters_are_no_scenery(self):
        self.assertEqual(self.probe("skin"), "1 -1\n")  # a copy lies where the picture shows a character
        self.assertEqual(self.probe("forget"), "100 1 0\n")

    def test_whose_triangle_a_ray_hit(self):
        self.assertEqual(self.probe("find"), "0 225\n")

    def test_a_full_store_goes_on(self):
        full, used, wall, _ = map(int, self.probe("full").split())
        self.assertEqual((full, used, wall), (1, 4096, 2))

    def test_something_solid_far_away_gives_way(self):
        late, near, many = map(int, self.probe("solid").split())
        self.assertLessEqual(late, 40)  # of 3,000 that came when the store was full: these wait for their next look
        self.assertEqual((near, many), (0, 1))
        self.assertEqual(self.probe("near"), "-1 0 -1 1 100\n")  # not what is near, not what was just seen, and one chunk at a time

    def test_sightings_out_of_order(self):
        self.assertEqual(self.probe("late"), "0 0 0 0 2\n")


class Plan(Made):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        run("clang", "-O2", "-I", cls.work, "-c", cls.work / "unix/scenery_store.c", "-o", cls.work / "store.o")
        run("clang++", "-std=c++20", "-O2", *FLAGS[1:], "-I", RENDERER, PROBES / "plan.cpp", cls.work / "store.o", "-o", cls.work / "probe")

    def test_everything_is_looked_at_and_then_little(self):
        first, then, later, known = map(int, self.probe("quiet").split())
        self.assertGreaterEqual(first, 200)
        self.assertLessEqual(then, 250)
        self.assertLessEqual(later, 200)
        self.assertEqual(known, 100)
        self.assertGreater(int(self.probe("hidden").split()[2]), 500)  # what is not proven is asked for again
        self.assertLessEqual(int(self.probe("another")), 3)  # one more of a mesh that is known: not only after five seconds

    def test_a_walk(self):
        for stand in (0, 5, 20):  # however long nothing changed before
            for others in ((0, 0), (10, 0), (40, 0)):  # draws a frame with moving offsets, from a buffer that is filled anew
                with self.subTest(stand=stand, others=others):
                    known, below, wasted, meshes = map(float, self.probe("walk", stand, *others).split())
                    self.assertGreaterEqual(known, 94)
                    self.assertLessEqual(below, 5)     # tenths of a second with less than a quarter
                    self.assertLessEqual(wasted, .5)   # looks a frame at what can never become scenery
                    self.assertLessEqual(meshes, 200)
        known, _, _, meshes = map(float, self.probe("walk", 5, 0, 10).split())  # groups whose number changes all the time
        self.assertGreaterEqual(known, 88)
        self.assertLessEqual(meshes, 8192)

    def test_budget(self):
        self.assertEqual(self.probe("budget"), "54000 6 0\n")
        self.assertEqual(self.probe("lost"), "4\n")

    def test_many_draws(self):
        worst, bounded = map(int, self.probe("many").split())
        self.assertEqual(bounded, 1)
        self.assertLess(worst, 300)  # microseconds on the game's thread

    def test_what_was_taken(self):
        self.assertEqual(self.probe("taken"), "1 1 0 0 1 0 0\n")

    def test_rays_only_when_they_lead_to_something(self):
        first, all_, cut, fits = map(int, self.probe("worth").split())
        self.assertEqual((first, cut, fits), (100, 100, 100))
        self.assertTrue(200 <= all_ <= 210, all_)  # two seconds of patience, then one in eight

    def test_news(self):
        self.assertEqual(self.probe("news"), "1 3 8 4 1\n")

    def test_shaders_that_leave_out_pixels(self):
        self.assertEqual(self.probe("cuts"), "0 1 0 0\n")


class Layer(Made):
    """The real SceneryLayer.hpp and Lighting.hpp. s: a frame of scenery, S: it is given back, b: the tracer makes its structures,
    l and L the same for the lights."""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        for header in RENDERER.glob("*.hpp"):
            (cls.work / header.name).write_bytes(header.read_bytes())
        (cls.work / "SceneTracer.hpp").write_bytes((PROBES / "stub.hpp").read_bytes())
        run("clang++", "-std=c++20", *FLAGS, "-I", cls.work, PROBES / "layer.cpp", "-o", cls.work / "probe")

    def test_off_while_the_shadows_stay(self):
        self.assertEqual(self.probe("off"), "sb Sb sb 0\n")  # before the first frame of the lights, with something to forget
        self.assertEqual(self.probe("older"), "sb Sb \n")

    def test_the_list_of_what_must_go(self):
        self.assertEqual(self.probe("forget"), "b sb sb sb sb 2 2 78 0 0 1\n")
        self.assertEqual(self.probe("camera"), "sb 1 0\n")

    def test_what_cannot_be_built_is_said(self):
        self.assertEqual(self.probe("fails"), "sSb b b 28\n")

    def test_each_switch_for_itself(self):
        self.assertEqual(self.probe("one"), "sbl 1 0 0\n")

    def test_buffers_that_change(self):
        self.assertEqual(self.probe("loose"), "1 12 11 11 23\n")


if __name__ == "__main__":
    unittest.main()
