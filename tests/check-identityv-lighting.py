"""Reflections, lamp light and light shafts on a made-up yard whose truth is known: draws offscreen with Metal, no window, no
Wine. Left out where the GPU cannot trace rays, and unless DXMT_IDV_SCENE_UNSAFE opens the lock: then it only compiles. What needs no GPU is in check-identityv-scenery.py."""
from pathlib import Path
import os
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent / "lighting"))
from made import FLAGS, PROBES, RENDERER, Made, run

SOURCES = ("scene_tracer", "scene_bodies", "shadow_tracer", "light_tracer", "light_part", "lamp_finder", "scenery", "scenery_chunks", "scenery_store")
SHADERS = ("Tracer", "Shadows", "Lighting", "LampLight", "LightShafts", "Scenery")


class Light(Made):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        for name in SOURCES:
            run("clang", "-x", "objective-c", *FLAGS, "-c", cls.work / f"unix/{name}.c", "-o", cls.work / f"{name}.o")
        run("clang++", "-std=c++20", *FLAGS, "-fno-objc-arc", "-I", cls.work, PROBES / "probe.mm", *(cls.work / f"{name}.o" for name in SOURCES),
            "-o", cls.work / "probe", "-framework", "Metal", "-framework", "Foundation")
        cls.source = "".join((RENDERER / f"{name}.metal").read_text() for name in SHADERS)
        (cls.work / "all.metal").write_text(cls.source)
        if os.environ.get("DXMT_IDV_SCENE_UNSAFE") != "freezes-the-mac":
            raise unittest.SkipTest("Compiled only. Rays are locked, they can freeze the whole Mac: scripts/identityv/README.md")
        if run(cls.work / "probe", cls.work / "all.metal", "frames=1").startswith("no rays"):
            raise unittest.SkipTest("This GPU cannot trace rays")

    def draw(self, **scene):
        text = self.probe(self.work / "all.metal", *(f"{k}={v}" for k, v in scene.items()), env=dict(os.environ, PROBE_PICTURE=str(self.work / "picture")))
        got = {k: float(v) for k, v in (part.split("=") for part in text.split())}
        self.assertEqual((got["error"], got["alpha"], got["open"]), (0, 0, 0), text)  # open: a call that did half of its work
        return got

    ALL = {"wet": .5, "glow": .5, "haze": .5}

    def picture(self, got):
        return got["sum"]

    def pixels(self, **scene):
        got = self.draw(**scene)
        return got, (self.work / "picture").read_bytes()

    def furthest(self, a, b):  # The largest difference in levels, and how many pixels differ.
        channels = [abs(x - y) for x, y in zip(a, b) if x != y]
        return max(channels, default=0), len(channels)

    def test_a_figure_in_full_fog_leaves_no_trace(self):
        # It has exactly the colors of what is behind it, but its own depth, beside a lamp and before a wall. As large as in the game.
        for away in (5, 10, 15, 30, 40):
            with self.subTest(away=away):
                scene = dict(self.ALL, shadow=.5, away=away, frames=120)
                (without, a), (_, b) = self.pixels(**scene, figure=0), self.pixels(**scene, fog=1)
                most, many = self.furthest(a, b)
                self.assertLessEqual(most, 1)
                self.assertLess(many, 1000)
                if away <= 15:
                    self.assertGreater(without["near"], 5)  # there is light that could show it
                    self.assertGreater(self.furthest(a, self.pixels(**scene)[1])[0], 20)

    def test_a_figure_in_full_fog_before_something_unknown(self):
        for away in (5, 10, 15):  # the wall behind it is not among the scenery, the floor behind the wall is
            with self.subTest(away=away):
                scene = dict(self.ALL, away=away, frames=120, blind=1)
                self.assertLessEqual(self.furthest(self.pixels(**scene, figure=0)[1], self.pixels(**scene, fog=1)[1])[0], 1)

    def test_no_rays_in_fragment_shaders(self):
        # The first one of a process makes Metal reserve 500 MB on top of the 230 for kernels, and it keeps them.
        for part in self.source.split("[[fragment]]")[1:]:
            self.assertNotIn("acceleration_structure", part[:part.index("{")])

    def test_switches_off(self):
        got = self.draw()
        self.assertEqual((got["done"], got["encoders"], got["floor"], got["wall"], got["figure"]), (0, 0, 0, 0, 0))

    def test_only_floors_reflect(self):
        got = self.draw(wet=.5)
        self.assertGreater(got["floor"], 20000)
        self.assertLess(got["wall"] + got["lamp"] + got["figure"], 60)  # pixels at the foot that are partly floor
        self.assertTrue(0 < got["floormean"] < 10, got)
        self.assertNotEqual(self.picture(got), self.picture(self.draw(wet=.5, figure=0)))

    def test_lamp_light_stops_at_walls(self):
        got, blind = self.draw(glow=.5, fence=1), self.draw(glow=.5, fence=1, blind=1)
        self.assertGreater(got["dark"], 10000)
        self.assertEqual(got["leaks"], 0)
        self.assertGreater(got["near"], 4)
        self.assertGreater(blind["leaks"], 1000)  # without the wall among the scenery it goes through, so this test can notice it

    def test_less_time(self):
        # With fewer rays the picture stays about the same, and no rule is dropped.
        best = self.draw(**self.ALL, back=1)
        for ease in (1, 2, 3):
            with self.subTest(ease=ease):
                got = self.draw(**self.ALL, back=1, ease=ease)
                self.assertEqual(self.picture(got), self.picture(self.draw(**self.ALL, back=1, ease=ease, hidden=1)))
                self.assertLess(abs(got["floormean"] - best["floormean"]), .3)
                self.assertLessEqual(got["restless"], 3)
                self.assertEqual(self.draw(glow=.5, fence=1, ease=ease)["leaks"], 0)

    def test_red_light_is_no_lamp(self):
        got = self.draw(glow=.5, haze=.5, sunshine=0, red=1)
        self.assertEqual((got["floor"], got["figure"], got["halo"]), (0, 0, 0))

    def test_shafts_leave_the_brightness(self):
        got = self.draw(haze=1)
        self.assertGreater(got["figure"] + got["wall"], 1000)
        self.assertLess(abs(got["floormean"]), .5)

    def test_haze_scales_the_glow_without_the_lamps(self):
        faint, strong = (self.draw(haze=haze, sunshine=0)["halo"] for haze in (.2, 1))
        self.assertGreater(faint, .5)
        self.assertGreater(strong, 3*faint)

    def test_hidden_figure_changes_nothing(self):
        # Known as a character or not: it stands still behind the wall, in the way of light that falls onto the floor beside it.
        alone = self.draw(**self.ALL, back=1)
        for unknown in (0, 1):
            with self.subTest(unknown=unknown):
                got = self.draw(**self.ALL, back=1, hidden=1, unknown=unknown)
                self.assertEqual((self.picture(got), got["solid"]), (self.picture(alone), alone["solid"]))

    def test_a_hair_behind_a_wall(self):
        # A flat face 0.3 mm behind another one, 8 m away: no pixel shows it, so it never becomes scenery.
        alone = self.draw(**self.ALL)
        for gap in (.0003, .002, .004):
            with self.subTest(gap=gap):
                got = self.draw(**self.ALL, hidden=1, unknown=1, behind=gap)
                self.assertEqual((got["solid"], self.picture(got)), (alone["solid"], self.picture(alone)))

    def test_a_part_that_looks_out_shades_in_part(self):
        # A third of the figure is seen beside the wall. Its whole shade would leave the floor darker than without any lamp.
        alone, got = (self.draw(glow=.5, back=1, peek=1, hidden=hidden)["shade1"] for hidden in (0, 1))
        self.assertGreater(alone, .8)
        self.assertTrue(.1*alone < got < .6*alone, (alone, got))
        # The glow of the lamp in the haze: as many pixels change as without it, but for a few.
        alone, got = (self.draw(haze=1, back=1, peek=1, hidden=hidden)["floor"] for hidden in (0, 1))
        self.assertNotEqual(alone, got)
        self.assertLess(abs(got - alone), 250)

    def test_still_picture(self):
        self.assertLessEqual(self.draw(**self.ALL)["restless"], 3)

    def test_withdrawn_in_the_same_frame(self):
        # A post between lamp and floor, in a chunk that has to wait for its turn, because two others are built again as well.
        # The probe stops right after the frame that names it, so shade0 is the last picture with it and shade1 this one.
        with_it, got = self.draw(glow=.5, tiles=1), self.draw(glow=.5, tiles=1, forget=259)
        self.assertEqual((with_it["solid"], got["solid"]), (13, 10))
        self.assertGreater(got["shaded"], 100)
        self.assertAlmostEqual(got["shade0"], with_it["shade1"], delta=.1)
        self.assertGreater(got["shade1"], 2.5*got["shade0"])

    def test_no_scenery_of_older_frames(self):
        # The step of the scenery is left out, or has no camera: then nobody has any, also not the shadows of this very frame.
        got = self.draw(**self.ALL, shadow=.5, drop=259)
        self.assertEqual((got["structures"], got["done"]), (0, 0))
        got = self.draw(**self.ALL, shadow=.5, nocamera=259)
        self.assertEqual((got["structures"], got["now"]), (0, 1))  # only the comparison and the search

    def test_pipelines_that_cannot_be_made(self):
        self.assertEqual(self.draw(**self.ALL, nofunc=1, frames=100)["refused"], 1)
        self.assertEqual(self.draw(**self.ALL, frames=100)["refused"], 0)

    def test_nothing_is_read_before_it_is_done(self):
        # Whether something has failed is known only when DXMT says that the command buffer has ended.
        self.assertEqual(self.draw(**self.ALL, frames=40)["solid"], 2)
        self.assertEqual(self.draw(**self.ALL, frames=40, lag=60)["solid"], 0)

    def test_results_that_come_late(self):
        plain, late = self.draw(**self.ALL), self.draw(**self.ALL, lag=2)
        self.assertEqual(late["solid"], plain["solid"])
        for what in ("floormean", "near", "halo"):
            self.assertAlmostEqual(plain[what], late[what], delta=.02*abs(plain[what]), msg=what)

    def test_changed_index(self):
        # What the game writes into its index buffer after the capture leads nowhere, and the draw is not taken.
        plain = self.draw(**self.ALL)
        self.assertEqual(self.picture(self.draw(**self.ALL, index=1)), self.picture(plain))
        for index in (2, 3):  # above and below the captured range
            self.assertEqual(self.draw(**self.ALL, index=index)["solid"], plain["solid"] - 1)

    def test_no_numbers(self):
        self.assertEqual(self.draw(**self.ALL, nan=1)["solid"], self.draw(**self.ALL)["solid"])

    def test_nothing_known_costs_nothing(self):
        got = self.draw(**self.ALL, nothing=1)
        self.assertEqual((got["done"], got["encoders"], got["floor"], got["wall"]), (1, 1, 0, 0))

    def test_small_target(self):
        for small in (1, 2):  # 96x54 all of it, and only the picture
            with self.subTest(small=small):
                got = self.draw(**self.ALL, small=small)
                self.assertEqual((got["done"], got["encoders"], got["floor"], got["wall"]), (0, 0, 0, 0))

    def test_linear_view(self):
        plain, linear = self.draw(**self.ALL), self.draw(**self.ALL, srgb=1)
        for what in ("floormean", "near", "halo"):
            self.assertAlmostEqual(plain[what], linear[what], delta=.12*abs(plain[what]), msg=what)

    def test_another_place(self):
        got = self.draw(**self.ALL, cut=259)
        self.assertEqual((got["cut"], got["floor"], got["wall"], got["solid"]), (0, 0, 0, 0))
        self.assertGreater(self.draw(**self.ALL, cut=100)["floor"], 20000)  # and learned again

    def test_the_lamps_go_with_the_scenery(self):
        # After a cut the same thing is no lamp. By the time that enough scenery is known again, half a second later, a lamp that
        # had stayed would still shine.
        same, other = (self.draw(glow=.5, cut=100, frames=140, dark=dark) for dark in (0, 1))
        self.assertGreater(other["agree"], .4)
        self.assertEqual((other["near"], other["floor"]), (0, 0))
        self.assertGreaterEqual(same["solid"], 2)

    def test_failed_commands(self):
        self.assertEqual(self.draw(**self.ALL, broken=200)["least"], 0)  # nobody knows what the memory holds
        self.assertGreater(self.draw(**self.ALL, broken=100)["floor"], 20000)

    def test_memory_runs_out(self):
        plain = self.draw(**self.ALL, tiles=1)
        self.assertGreater(plain["allocations"], 10)
        for fail in range(1, int(plain["allocations"])+1):
            with self.subTest(fail=fail):  # one allocation fails, later there is memory again
                got = self.draw(**self.ALL, tiles=1, fail=fail)
                self.assertEqual(got["solid"], plain["solid"])
                for what in ("floormean", "near", "halo"):
                    self.assertAlmostEqual(got[what], plain[what], delta=.03*abs(plain[what]), msg=what)
        for fail in (1, 5, 9, 13, 17, 21):
            with self.subTest(always=fail):  # from here on all of them fail
                self.assertEqual(self.draw(**self.ALL, tiles=1, fail=fail, fails=100000)["error"], 0)

    def test_off_gives_back(self):
        got = self.draw(**self.ALL, off=1)
        self.assertGreater(got["gave"], 10000)  # KB
        self.assertLess(got["held"], got["gave"])
        # Without the tracer as well only what Metal keeps for itself is left, about 8 MB, however long it ran. (It also keeps some
        # 230 MB after the first ray, as long as the queue has work, which it does not count.) A larger scenery costs its pools a
        # megabyte more. The smallest thing of ours that could be left of it, one chunk, has 1.2.
        few, many, large, longer = (self.draw(**self.ALL, off=2, **more)["held"] for more in ({"frames": 60}, {"frames": 500}, {"tiles": 1, "frames": 120}, {"tiles": 1, "frames": 500}))
        self.assertLess(few, 12000)
        self.assertLess(max(abs(many - few), abs(longer - large)), 100)
        self.assertLess(large - few, 1150)


if __name__ == "__main__":
    unittest.main()
