"""Host checks for the render benchmark: control encoding and depth matching. No Wine, no network."""
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BENCH = ROOT / "tests/idvbench"
REPLAY = ROOT / "build/idvbench/match/replay"
spec = importlib.util.spec_from_file_location("control", BENCH / "control.py")
control = importlib.util.module_from_spec(spec)
spec.loader.exec_module(control)

SCENE = "ports=1 vp=0,0,1663,1043,0,1 scissor=0"
BACK = "ports=1 vp=0,0,1512,949,0,1 scissor=0"
CLEAR = "clear z=3 view=2 zformat=45 readonly=0 value=1 n=1"
OPAQUE = f"draw z=3 view=2 zformat=45 readonly=0 rt=2 targets=1 enable=1 func=4 mask=1 {SCENE} reads= n=4"
COMPOSITE = f"draw z=0 rt=4 targets=1 enable=0 func=4 mask=0 {BACK} reads=0:2:10,1:3:46, n=1"
HUD = f"draw z=0 rt=4 targets=1 enable=0 func=4 mask=0 {BACK} reads= n=3"
# The benchmark's frame reduced to what the matcher looks at.
FRAME = [
    "texture id=2 w=1663 h=1043 format=10 samples=1 mips=1 layers=1 srv=1",
    "texture id=3 w=1663 h=1043 format=44 samples=1 mips=1 layers=1 srv=1",
    "texture id=4 w=1512 h=949 format=28 samples=1 mips=1 layers=1 srv=0",
    CLEAR, OPAQUE, COMPOSITE, HUD, "present rt=4",
]


def swap(old, new):
    assert old in FRAME
    return [new if line == old else line for line in FRAME]


class Control(unittest.TestCase):
    def test_encoding(self):
        self.assertEqual(control.request("off", 100, False), 4 << 24)
        self.assertEqual(control.request("super", 100, False), 4 << 24 | 100 << 8 | 2)
        self.assertEqual(control.request("nnao,anime3d", 60, True), 4 << 24 | 7 << 16 | 60 << 8 | 2)

    def test_rejects_conflicts_and_unknown_names(self):
        for names, strength in (("nnao,ssao", 50), ("anime3d,animeaa", 50), ("dlss", 50), ("nnao", 0), ("nnao", 101)):
            with self.subTest(names=names, strength=strength), self.assertRaises(ValueError):
                control.request(names, strength, False)


class DepthMatch(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as work:
            path = Path(work) / "frame.trace"
            path.write_text("\n".join(FRAME) + "\n")
            cls.first = subprocess.run([BENCH / "match.sh", path], capture_output=True, text=True)

    def replay(self, lines):
        with tempfile.TemporaryDirectory() as work:
            path = Path(work) / "frame.trace"
            path.write_text("\n".join(lines) + "\n")
            return subprocess.run([REPLAY, path], capture_output=True, text=True,
                                  env={**os.environ, "IDV_NATIVE_RENDER": "v4", "DXMT_IDV_DEPTH": "flow"})

    def test_benchmark_frame_matches(self):
        self.assertEqual(self.first.returncode, 0, self.first.stdout + self.first.stderr)
        self.assertIn("matched 1663x1043 depth to 1512x949, 8 draws, 3 HUD draws after it", self.first.stdout)

    def test_unusable_frames_never_match(self):
        cases = {
            "HUD before the composite": [*FRAME[:5], HUD, COMPOSITE, FRAME[-1]],
            "composite without depth": swap(COMPOSITE, COMPOSITE.replace(",1:3:46,", ",")),
            "composite without color": swap(COMPOSITE, COMPOSITE.replace("0:2:10,", "")),
            "reversed depth": swap(OPAQUE, OPAQUE.replace("func=4", "func=7")),
            "depth cleared to zero": swap(CLEAR, CLEAR.replace("value=1", "value=0")),
            "two color targets": swap(OPAQUE, OPAQUE.replace("targets=1", "targets=2")),
            "no depth writes": swap(OPAQUE, OPAQUE.replace("mask=1", "mask=0")),
            "partial viewport": swap(OPAQUE, OPAQUE.replace("1663,1043,0,1", "800,600,0,1")),
        }
        for name, lines in cases.items():
            with self.subTest(name):
                result = self.replay(lines)
                self.assertEqual(result.returncode, 1, result.stdout)
                self.assertIn("NO MATCH", result.stdout)

    def test_truncated_trace_is_an_error(self):
        result = self.replay(FRAME[:-1])
        self.assertEqual(result.returncode, 1)
        self.assertIn("Incomplete trace", result.stdout)


if __name__ == "__main__":
    unittest.main()
