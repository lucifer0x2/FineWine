"""How the scene layer recognises characters: who is refused and who has a turn, equal draws in the next frame, things that move by
themselves, when a history ends, and whose word counts for the switches. Host only, no Wine, no GPU. The picture is tested with tests/idvbench."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
FIXTURE = Path(__file__).resolve().parent / "fixtures/identityv-characters"


class Characters(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tools = tempfile.TemporaryDirectory()
        cls.program, cls.watch, fast = (Path(cls.tools.name) / name for name in ("logic", "watch", "fast"))
        cls.fast = fast
        checks = "-fsanitize=address,undefined", "-fno-sanitize-recover=all"
        for source, program, options in (("logic", cls.program, checks), ("watch", cls.watch, checks), ("watch", fast, ())):
            subprocess.run(["/usr/bin/xcrun", "clang++", "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror", *options, "-I", ROOT / "scripts/identityv/render",
                            FIXTURE / f"{source}.cpp", "-o", program], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tools.cleanup()

    def run_logic(self, *arguments):
        return subprocess.run([self.program, *map(str, arguments)], check=True, capture_output=True, text=True).stdout.strip()

    def run_watch(self, *arguments, program=None):
        return subprocess.run([program or self.watch, *map(str, arguments)], check=True, capture_output=True, text=True).stdout.strip()

    # What is refused, and who has a turn
    def test_refused(self):
        self.assertEqual(self.run_watch("refused"), "10 refused target=1 color=2 blend=1 mask=2 stencil=1 clip=1 uav=1 budget=0 bends=0")

    def test_many_draws(self):
        """At most 0.3 ms of the game's thread for 20,000 draws. The number of close looks decides, the clock is on top."""
        for every, what, most in ((4, "n", 5000), (4, "i", 100), (4, "is", 620), (1, "i", 100), (1, "n", 20000)):
            taken, ms = self.run_watch("budget", 20000, every, what, program=self.fast).split()
            self.assertLessEqual(int(taken), most, what)
            print(f"20,000 draws, one in {every} {'with bones by name' if 'n' in what else 'with an index'}{', scenery too' if 's' in what else ''}: {ms} ms")
            self.assertLess(float(ms), .6, "twice the limit, for a busy machine")

    def test_everybody_has_a_turn(self):
        """The one that matters is the last of 20,000."""
        for what, first, between, name in (("i", 330, 320, "unknown"), ("m", 16, 2, "known, in every frame"), ("r", 40, 40, "scenery"), ("ib", 16, 16, "behind others that are refused"),
                                           ("rb", 0, 1, "scenery behind refused ones")):
            seen, most = map(int, self.run_watch("last", what, program=self.fast).split())
            self.assertTrue(0 <= seen <= first and most <= between, f"{name}: {seen} {most}")

    def test_few_new_pipelines(self):
        self.assertEqual(self.run_watch("pipelines"), "2 2 0 0")

    def test_scenery_goes_to_who_wants_it(self):
        self.assertEqual(self.run_watch("scenery"), "20 1 11")
        self.assertEqual(self.run_watch("bends"), "00 refused target=0 color=0 blend=0 mask=0 stencil=0 clip=0 uav=0 budget=0 bends=1")

    def test_shapes_that_are_gone(self):
        self.assertEqual(self.run_watch("forgets"), "1 1 0")

    def test_another_scene(self):
        self.assertEqual(self.run_watch("other"), "1 0 1 0")

    def test_in_a_shadow_map(self):
        self.assertEqual(self.run_watch("who"), "1 1 1 1")

    # Figures and outlines
    def test_figures(self):
        self.assertEqual(self.run_watch("figures"), "1 1 1 1 1 1", "with a second table that is read by an index there is no name")

    def group(self, *draws):
        return self.run_logic("group", *draws).split()

    def test_names(self):
        self.assertEqual(self.group("1:7:2", "2:7:2", "3:8:2"), ["7", "7", "8"])
        self.assertEqual(self.group("1:7:2", "1:7:2", "2:7:2", "1:8:2"), ["0", "0", "0", "8"], "the same shape twice under one name are two people")
        self.assertEqual(self.group("1:7:2", "1:7:1"), ["7", "o7"], "a body and its outline are one")

    def test_outlines(self):
        self.assertEqual(self.group("1:0:2", "1:0:1"), ["0", "o0"])
        self.assertEqual(self.group("1:0:1"), ["0"], "nothing shows its front")
        body = "1:0:2"
        for others in (["2:0:1"]*9, ["2:0:2"]*9, ["2:0:1", "2:0:2"]*5, ["1:0:1"]*3):
            self.assertEqual(self.group(*others, body)[-1], "0", "nobody else decides about a body")
        self.assertEqual(self.group(*["2:0:2"]*9, "3:0:1")[-1], "0", "a lone draw without its front stays a body")

    # Room
    def test_room(self):
        rooms, sizes = self.run_logic("room", "100x2", f"{2**30}x{2**30}", "1048576x1", "0x1", "62000x1", "100x1").split("|")
        self.assertEqual(rooms.split(), ["65536", "0", "0", "0", "0", str(65536+201*16)], "a draw that does not fit takes nothing from the next")
        self.assertEqual(sizes.split(), ["2", "2", "1", "1", "1", "1", "1"], "larger for the 62,000 vertices, and smaller again")
        self.assertEqual(self.run_logic("room", f"{2**20}x1").split("|")[1].split()[0], "1", "more than a quarter of the largest: no reason to grow")
        self.assertEqual(self.run_logic("room", "1000x4000000").split("|")[1].split()[0], "1", "the same with instances")

    def test_short_of_room(self):
        rooms, sizes = self.run_logic("room", "20000x1o", "20000x1o", "20000x1", "10000x1").split("|")
        self.assertEqual([r != "0" for r in rooms.split()], [True, False, True, True], "scenery gets half and goes without first")
        self.assertEqual(sizes.split()[0], "2", "and more room next time")
        self.assertEqual(self.run_logic("room", "20000x1o", "20000x1o").split("|")[1].split()[0], "2", "also when only its own half was too small")
        self.assertEqual([r != "0" for r in self.run_logic("room", "30000x1", "20000x1o").split("|")[0].split()], [True, True])

    # Generations
    def test_generations(self):
        still = "1/7/0/0/0", "2/7/.02/0.1/4"
        for name, frame, new in (("the next one", "3/7/.04/0.2/8", "0"), ("some frames later", "6/7/.1/0.2/8", "0"), ("a gap", "7/7/.1/0.2/8", "1"), ("a long pause", "3/7/3600/0.2/8", "1*"), ("a menu", "40/7/.7/0.2/8", "1*"),
                                 ("just over half a second", "3/7/.53/0.2/8", "1"), ("a clock that goes back", "3/7/-9/0.2/8", "1*"), ("a cut", "3/7/.04/4/8", "1"), ("a turn", "3/7/.04/0.2/80", "1"),
                                 ("a fast turn", "3/7/.04/0.2/45", "0"), ("another depth", "3/8/.04/0.2/8", "1*"), ("an older frame", "1/7/.04/0.2/8", "1*"),
                                 ("work that failed", "3/7/.04/0.2/8f", "1"), ("a covered window", "3/7/.04/0.2/8t", "1")):
            self.assertEqual(self.run_logic("epoch", *still, frame), f"0* 0 {new}", name)

    def test_a_camera_that_is_gone(self):
        still = "1/7/0/0/0", "2/7/.02/0.1/4"
        self.assertEqual(self.run_logic("epoch", *still, "3/7/.04/9/99x", "4/7/.06/0.2/8"), "0* 0 0 0", "for one frame")
        self.assertEqual(self.run_logic("epoch", *still, "3/7/.04/9/99x", "4/7/.06/4/8"), "0* 0 0 1", "for one frame, and a cut meanwhile")
        gone = [f"{f}/7/{f*.02}/0/0x" for f in range(3, 7)]
        self.assertEqual(self.run_logic("epoch", *still, *gone, "7/7/.14/0.2/8", "8/7/.16/0.2/8"), "0* 0 0 0 0 0 1 1", "for too long")
        self.assertEqual(self.run_logic("epoch", "1/7/0/0/0x", "2/7/.02/0/0"), "0* 0", "the first one ends nothing")

    # Partners
    def test_partners(self):
        self.assertEqual(self.run_logic("cast", 1, 2, 3, "/", 3, 1, 4), "2 0 -1")
        self.assertEqual(self.run_logic("cast", 1, 2, "gap", 1, 2), "-1 -1", "no partner across a frame without a scene")

    def test_twins_that_swap(self):
        # Three frames, because numbers are kept only once there were equal draws.
        self.assertEqual(self.run_logic("cast", "7:1", "7:5", "7:9", "/", "7:1", "7:5", "7:9", "/", "7:9.1", "7:1.1", "7:5.1"), "2 0 1")

    def test_twin_that_leaves_and_comes(self):
        both = "7:1", "7:5", "/", "7:1", "7:5", "/"
        self.assertEqual(self.run_logic("cast", *both, "7:5.1"), "1")
        self.assertEqual(self.run_logic("cast", *both, "7:20", "7:1.1", "7:5.1"), "-1 0 1")

    def test_twins_without_numbers(self):
        self.assertEqual(self.run_logic("cast", 7, 7, "/", 7, 7), "0 1")
        self.assertEqual(self.run_logic("cast", 7, 7, "/", 7, 7, 7), "-1 -1 -1", "nobody knows which one is new")

    def test_a_crowd(self):
        many = ["7:%d" % i for i in range(40)]
        self.assertEqual(self.run_logic("cast", *many, "/", *many, "/", *many), " ".join(map(str, range(40))))

    # Movement
    def verdict(self, kind, frames=240):
        state, first = self.run_logic("verdict", kind, frames).split()
        return state, int(first)

    def test_moving(self):
        for kind, latest in (("runs", 10), ("breathes", 80), ("outlined-runs", 10), ("team", 10)):
            state, first = self.verdict(kind)
            self.assertEqual(state, "moves", kind)
            self.assertLessEqual(first, latest, kind)

    def test_scenery(self):
        for kind in ("stands", "noise", "outlined"):
            self.assertEqual(self.verdict(kind, 2000)[0], "still", kind)
        self.assertNotEqual(self.verdict("culled", 5000)[0], "moves")
        self.assertNotEqual(self.verdict("tour", 60)[0], "moves")
        for kind in ("fence", "far-fence", "hedge", "forest"):
            self.assertEqual(self.verdict(kind, 3000)[1], -1, kind)
        self.assertEqual(self.verdict("hull-first", 30)[0], "unknown", "the body decides as well")

    def test_who_waits_and_then_walks(self):
        for rest in (60, 90, 300):
            for speed in (.3, .9, 1.5, 3, 5.2):
                self.assertIn(int(self.run_logic("walk", rest, speed)), range(1, 46), f"after {rest} frames, {speed} m/s")
        for speed in (.9, 3, 5.2):
            self.assertIn(int(self.run_logic("walk", 1500, speed, 700)), range(1, 80), f"{speed} m/s, beside 700 others that nobody knows")

    def test_something_that_starts(self):
        self.assertEqual(self.verdict("starts", 400)[0], "moves")

    # Switches
    def test_settings(self):
        def said(text):
            return self.run_logic("settings", text)
        self.assertEqual(said(""), "shadows=off 70% late=off reflections=off 50% lamps=off 50% shafts=off 50% late_mouse=off sun=auto")
        self.assertEqual(said("shadows = on # yes\nshadow=35\nsun = 210 40\nlate=on\nlate_mouse = on\nreflections=on\nwet=0\nlamps=on\nglow=100\nshafts=on\nhaze = 7"),
                         "shadows=on 35% late=on reflections=on 0% lamps=on 100% shafts=on 7% late_mouse=on sun=210/40")
        for bad in ("shadow = 101", "wet = -1", "shadows = yes", "sun = 10", "sun = 10 0", "sun = 10 91", "sun = 361 10", "sun = a b", "sun =", "late"):
            self.assertEqual(said(bad), said(""), bad)
        self.assertEqual(said("sun = 10 20\nsun = auto"), said(""))

    def choice(self, *steps):
        return [s.split(":") for s in self.run_logic("choice", *steps).split()]

    @staticmethod
    def said(number, on=(), strengths=(70, 127, 50, 50, 50)):
        """The whole word of the menu, as cocoa_app.m sends it."""
        return number << 54 | sum(1 << 6+i for i in on) | sum(v << 12+7*i for i, v in enumerate(strengths))

    def pick(self, *what, **more):
        return f"menu={self.said(*what, **more)}"

    def test_menu_and_file(self):
        steps = "file=", self.pick(1, [0]), "file=", self.pick(3, [0, 4]), self.pick(4, [4]), "file=shadows=on", self.pick(4, [4]), self.pick(5, [0, 1])
        self.assertEqual([s[0] for s in self.choice(*steps)], ["00000", "10000", "10000", "10001", "00001", "10000", "10000", "11000"])

    def test_strength(self):
        steps = "file=shadow=20", self.pick(1, strengths=(90, 127, 50, 50, 50)), self.pick(2, [0], strengths=(90, 127, 50, 50, 50)), "file=shadow=30"
        self.assertEqual([s[0:2] for s in self.choice(*steps)], [["00000", "20"], ["00000", "90"], ["10000", "90"], ["00000", "30"]])
        self.assertEqual(self.choice(self.pick(1, [0], strengths=(127, 127, 50, 50, 50)))[0][:2], ["10000", "70"], "no strength said")

    def test_what_is_not_there_stays_off(self):
        states = self.choice("able=1", "file=shadows=on;late=on;lamps=on", "able=0", "able=11")
        self.assertEqual([s[0] for s in states], ["00000", "10000", "00000", "11010"])

    def test_what_the_menu_is_told(self):
        said = int(self.choice("able=5", "file=shadows=on;shadow=33;wet=44;late=on")[1][2], 16)
        self.assertEqual(said, 5 | self.said(0, [0, 1], strengths=(33, 127, 44, 50, 50)), "also what is wanted and not there")
        heard = int(self.choice(self.pick(9, [2]))[0][2], 16)
        self.assertEqual(heard >> 54, 9)

    def test_menu_of_the_mac_driver(self):
        """Its patch lists the features in the same order."""
        patch = next((ROOT / "patches/runtime").glob("0176-*.patch")).read_text()
        rows = [line for line in patch.splitlines() if line.startswith('+        {"')]
        self.assertEqual([r.split('"')[1] for r in rows], ["Character Shadows", "Late Camera", "Reflections", "Lamp Light", "Light Shafts"])
        self.assertEqual(["NULL" in r for r in rows], [False, True, False, False, False])

    def test_menu_itself(self):
        """The code of the patch, with this test in the place of DXMT."""
        patch = next((ROOT / "patches/runtime").glob("0176-*.patch")).read_text()
        added = [line[1:] for line in patch.splitlines() if line.startswith("+") and not line.startswith("+++")]
        first = next(i for i, line in enumerate(added) if "static const struct { const char *title" in line)
        work = Path(self.tools.name)
        (work / "scene-menu.inc").write_text("\n".join(added[first:]))
        subprocess.run(["/usr/bin/xcrun", "clang", "-Wall", "-Werror", "-I", work, FIXTURE / "menu.m", "-framework", "Cocoa", "-o", work / "menu"], check=True)
        states = [int(s[2], 16) for s in self.choice("able=0", "able=2", "able=31", "file=shadows=on;shadow=40;late=on")]
        # DXMT does not answer until the last step but one: the game is loading.
        clicks = "do:Character Shadows", "do:Lamp Light", "do:Shadow Strength/90%", "do:Late Camera", "do:Lamp Light", "do:Lamp Light"
        heard = int(self.choice("file=shadows=on;shadow=40;late=on", self.pick(6, [3], strengths=(90, 127, 50, 50, 50)), "file=shadows=on")[2][2], 16)
        steps = [*states, *clicks, heard, states[0]]
        shown = [line.split("|") for line in subprocess.run([work / "menu", *map(str, steps)], check=True, capture_output=True, text=True).stdout.splitlines()]
        self.assertEqual(shown[0][1:], ["hidden"])
        self.assertEqual(shown[1][1:], ["shown", "Late Camera"])
        self.assertEqual(shown[2][1:], ["shown", "Character Shadows", "Late Camera", "Reflections", "Lamp Light", "Light Shafts", "Shadow Strength: 70% (70%)",
                                        "Reflection Strength: 50% (50%)", "Lamp Strength: 50% (50%)", "Haze: 50% (50%)"])
        self.assertEqual(shown[3][2:4] + shown[3][7:8], ["Character Shadows*", "Late Camera*", "Shadow Strength: 40% (40%)"])
        self.assertEqual(shown[9][2:8], ["Character Shadows", "Late Camera", "Reflections", "Lamp Light*", "Light Shafts", "Shadow Strength: 90% (90%)"], "shown before DXMT has heard it")
        self.assertEqual(int(shown[9][0]), self.said(6, [3], strengths=(90, 127, 50, 50, 50)), "the last word says all six")
        self.assertEqual(self.choice("file=shadows=on;shadow=40;late=on", f"menu={shown[9][0]}")[1][:2], ["00010", "90"])
        self.assertEqual(shown[10][2:8], ["Character Shadows*", "Late Camera", "Reflections", "Lamp Light", "Light Shafts", "Shadow Strength: 70% (70%)"], "then the file has changed")
        self.assertEqual(shown[11][1], "hidden")

    # Load
    def load(self, *groups):
        steps, times = self.run_logic("load", *groups).split("|")
        return steps.split(), times.split()

    def test_load(self):
        self.assertEqual(self.load("300x8/16.7"), (["0"], ["8.0", "16.7"]))
        self.assertEqual(self.load("600x16.5/16.7", "600x8.2/8.33")[0], ["0", "0"], "a slow clock is no load")
        self.assertEqual(self.load("600x5/16.7", "20x5/40", "600x5/16.7")[0], ["0", "0", "0"], "the game's own pauses")
        self.assertEqual(self.load("120x15/16.7", "4x24/25", "200x13/16.7", "700x13/16.7")[0], ["0", "1", "1", "0"])
        self.assertEqual(self.load("120x15/16.7", "5x400/420")[0], ["0", "0"], "loading")

    def test_constant_load(self):
        self.assertEqual(self.load("60x20/20.1", "30x20/20.1", "30x20/20.1", "300x20/20.1")[0], ["1", "2", "3", "3"])
        self.assertEqual(self.load("60x17/17.2", "300x17/17.2")[0], ["1", "3"], "58 frames a second are not 60")
        self.assertEqual(self.load("600x12/17.2")[0], ["0"], "the game itself is slow")

    def test_tried_too_early(self):
        fine, slow = "120x15/16.7", "4x24/25"
        self.assertEqual(self.load(fine, slow, "700x13/16.7", slow, "700x13/16.7", "700x13/16.7")[0], ["0", "1", "0", "1", "1", "0"])


if __name__ == "__main__":
    unittest.main()
