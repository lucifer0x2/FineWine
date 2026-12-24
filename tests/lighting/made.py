"""What check-identityv-lighting.py and check-identityv-scenery.py share: the files as they lie in the tree of DXMT."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
RENDERER = ROOT / "scripts/identityv/render"
PROBES = ROOT / "tests/lighting"
FLAGS = ["-O1", "-Wall", "-Wextra", "-Werror"]


def run(*command, **more):
    done = subprocess.run([str(c) for c in command], capture_output=True, text=True, **more)
    assert not done.returncode, f"{command}: {done.stderr}"
    return done.stdout


class Made(unittest.TestCase):
    """Headers above, sources in unix/."""

    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        cls.work = Path(folder.name)
        (cls.work / "unix").mkdir()
        for source in RENDERER.glob("*.c"):
            (cls.work / "unix" / source.name).write_bytes(source.read_bytes())
        for header in RENDERER.glob("*.h"):
            for place in (cls.work, cls.work / "unix") if "private" in header.name else (cls.work,):
                (place / header.name).write_bytes(header.read_bytes())

    def probe(self, *arguments, **more):
        return run(self.work / "probe", *arguments, **more)
