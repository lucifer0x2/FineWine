"""Staging of external occlusion, picture and material packages, with made-up data in temporary folders. No Wine, no GPU."""
import copy
import hashlib
import importlib.util
import json
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest

RENDERER = Path(__file__).resolve().parents[1] / "scripts/identityv/render"
spec = importlib.util.spec_from_file_location("package", RENDERER / "package.py")
package = importlib.util.module_from_spec(spec)
spec.loader.exec_module(package)

FILES = {"passes.metallib": b"made-up library"*9, "weights.bin": bytes(range(256))*5}
MANIFEST = {
    "format": 1, "name": "example", "version": "0.0.1", "use": "release", "macos": "26.0",
    "files": {n: {"bytes": len(d), "sha256": hashlib.sha256(d).hexdigest()} for n, d in FILES.items()},
    "grid": {"cellNumerator": 4, "cellDenominator": 949, "multiple": 8, "minimum": 64},
    "fade": [1.5, 4], "glow": [0.5, 0.75],
    "buffers": [{"name": "state", "bytes": 16, "keep": True}, {"name": "x", "scale": 0, "border": 8, "stride": 16}],
    "textures": [{"name": "factor", "format": "R16Float"}],
    "passes": [
        {"function": "first", "size": "one", "scale": 0, "block": [1, 1], "layers": 1, "threads": [1, 1, 1],
         "buffers": [{"index": 1, "name": "state"}], "textures": [{"index": 0, "name": "depth"}]},
        {"function": "second", "size": "grid", "scale": 1, "block": [8, 1], "layers": 4, "threads": [32, 1, 1], "constants": [0, -5, 7],
         "buffers": [{"index": 2, "name": "x"}, {"index": 5, "name": "weights"}], "textures": []},
        {"function": "third", "size": "back", "scale": 0, "block": [8, 8], "layers": 1, "threads": [8, 8, 1],
         "buffers": [{"index": 1, "name": "state"}], "textures": [{"index": 0, "name": "depth"}, {"index": 1, "name": "factor"}]},
    ],
}
PICTURE = {k: v for k, v in MANIFEST.items() if k not in ("glow", "passes", "textures")} | {
    "format": 2, "kind": "picture", "version": "0.2", "textures": [], "halvings": 60, "strength": {"light": 0.75, "color": 0.5},
    "numbers": [{"name": "a", "value": 0.25}, {"name": "b", "value": -3}],
    "draw": {"buffers": [{"index": 1, "name": "x"}, {"index": 3, "name": "numbers"}], "textures": [{"index": 0, "name": "depth"}]},
    "passes": [
        {"function": "colors", "size": "grid", "scale": 0, "block": [8, 8], "layers": 1, "threads": [8, 8, 1],
         "buffers": [{"index": 1, "name": "x"}, {"index": 2, "name": "numbers"}], "textures": [{"index": 0, "name": "color"}]},
        MANIFEST["passes"][1],
    ],
}
MATERIAL = PICTURE | {"kind": "material", "version": "0.3", "halvings": 0, "strength": {"light": 0.7, "color": 0.25}}
SYSTEM = (26, 5)
OCCLUSION = package.place("occlusion")
# Reads an index with the header that the renderer compiles, and prints what it understood.
PROBE = """
#include "EffectControl.hpp"
#include "PackageIndex.hpp"
#include <cstdio>
int main(int count, char **arguments) {
  dxmt::PackageIndex i; std::vector<char> code, weights;
  if (count > 1) { puts(dxmt::EffectSettings::parse(arguments[1]).describe().c_str()); return 0; }
  if (!i.locate(L"DXMT_IDV_OCCLUSION")) { puts("not set"); return 0; }
  auto reason = i.read(atoi(getenv("KIND")), code, weights);
  if (!reason.empty()) { puts(reason.c_str()); return 0; }
  if (i.header.kind) {
    printf("%s %s %zu %u %g %g %g | %zu %g | %u %u %u %u | %u\\n", i.header.kind == 1 ? "picture" : "material", i.header.version, i.passes.size(), i.passes[0].texture[0].id, i.header.halvings, i.header.light, i.header.color,
           i.numbers.size(), i.numbers[1], i.header.drawBuffers, i.header.drawBuffer[1].slot, i.header.drawBuffer[1].id, i.header.drawTextures, i.passes[0].buffer[1].id);
    return 0;
  }
  auto g = i.layout(1512, 949), small = i.layout(100, 100), odd = i.layout(3024, 1898);
  printf("ok %s %zu %zu %u %u %d %d %g | %u | %u %u %g | %s %d %u %llu\\n", i.header.version, i.passes.size(), i.buffers.size(),
         g.columns, g.rows, g.left, g.top, g.cell, small.columns, odd.columns, odd.rows, odd.cell,
         i.passes[1].function, i.passes[1].constant[1], i.passes[1].buffer[1].id, (unsigned long long)i.buffers[1].length(g.columns, g.rows));
}
"""
# The few Windows calls the header needs, on top of the C library.
WINDOWS = """
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
using DWORD = uint32_t; using HANDLE = FILE *;
union LARGE_INTEGER { long long QuadPart; };
#define INVALID_HANDLE_VALUE ((HANDLE)nullptr)
enum { GENERIC_READ, FILE_SHARE_READ, FILE_SHARE_WRITE, FILE_SHARE_DELETE, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL };
inline DWORD GetEnvironmentVariableW(const wchar_t *, wchar_t *out, DWORD size) {
  auto v = getenv("DXMT_IDV_OCCLUSION"); if (!v) return 0;
  std::string s = v; if (s.size() >= size) return DWORD(s.size()+1);
  for (size_t i = 0; i < s.size(); ++i) out[i] = s[i]; return DWORD(s.size());
}
inline HANDLE CreateFileW(const wchar_t *path, int, int, void *, int, int, void *) {
  std::string s; for (; *path; ++path) s += *path == L'\\\\' ? '/' : char(*path);
  return s.rfind("//?/unix/", 0) ? nullptr : fopen(s.c_str()+8, "rb");
}
inline bool GetFileSizeEx(HANDLE f, LARGE_INTEGER *n) { fseek(f, 0, SEEK_END); n->QuadPart = ftell(f); rewind(f); return true; }
inline bool ReadFile(HANDLE f, void *out, DWORD n, DWORD *got, void *) { *got = DWORD(fread(out, 1, n, f)); return true; }
inline void CloseHandle(HANDLE f) { fclose(f); }
"""


class Staging(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tools = tempfile.TemporaryDirectory()
        work = Path(cls.tools.name)
        (work / "windows.h").write_text(WINDOWS)
        (work / "probe.cpp").write_text(PROBE)
        subprocess.run(["/usr/bin/xcrun", "clang++", "-std=c++20", "-Wall", "-Werror", "-fsanitize=address,undefined", "-I", work, "-I", RENDERER,
                        work / "probe.cpp", "-o", work / "probe"], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tools.cleanup()

    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        root = Path(self.folder.name).resolve()
        self.source, self.runtime = root / "package", root / "Runtime"
        self.source.mkdir()
        self.runtime.mkdir()
        self.original = {"id": "example", "environment": {"DXMT_IDV_DEPTH": "flow"}, "graphics": {"dxmt": {"externalPackages": "v2", "materialPackages": "v1"}}}
        (self.runtime / "runtime.json").write_text(json.dumps(self.original))
        self.write(MANIFEST)

    def write(self, manifest):
        (self.source / "manifest.json").write_text(json.dumps(manifest))
        for name, data in FILES.items():
            (self.source / name).write_bytes(data)

    def data(self):
        return json.loads((self.runtime / "runtime.json").read_text())

    def refused(self, words, **options):
        with self.assertRaisesRegex(ValueError, words):
            package.stage(self.source, self.runtime, system=options.pop("system", SYSTEM), **options)
        self.assertEqual(self.data(), self.original)
        self.assertFalse((self.runtime / OCCLUSION).exists())

    def probe(self, kind="occlusion", wanted=None):
        return subprocess.run([Path(self.tools.name) / "probe"], env={"DXMT_IDV_OCCLUSION": str(self.runtime / package.place(kind)), "KIND": str(package.KINDS.index(wanted or kind))},
                              capture_output=True, text=True, check=True).stdout.strip()

    def test_stage_and_remove(self):
        self.assertEqual(package.stage(self.source, self.runtime, system=SYSTEM), ("occlusion", "0.0.1"))
        place = self.runtime / OCCLUSION
        self.assertEqual({p.name for p in place.iterdir()}, {"index.bin", *FILES})
        self.assertEqual(self.data()["environment"], {"DXMT_IDV_DEPTH": "flow", "DXMT_IDV_OCCLUSION": "${root}/share/finewine/idv-occlusion",
                                                      "DXMT_IDV_CONTROL": "${prefix}/drive_c/idv-effects.txt"})
        self.assertEqual(package.stage(self.source, self.runtime, system=SYSTEM), ("occlusion", "0.0.1"))  # Again over itself.
        self.assertEqual([p.name for p in place.parent.iterdir()], [place.name])
        package.remove(self.runtime)
        self.assertEqual(self.data(), self.original)
        self.assertFalse(place.exists())
        package.remove(self.runtime)

    def test_renderer_reads_the_same_numbers(self):
        package.stage(self.source, self.runtime, system=SYSTEM)
        self.assertEqual(self.probe(), "ok 0.0.1 3 2 376 232 4 10 4 | 0 | 376 232 8 | second -5 2 1555456")

    def test_picture_beside_occlusion(self):
        package.stage(self.source, self.runtime, system=SYSTEM)
        self.write(PICTURE)
        self.assertEqual(package.stage(self.source, self.runtime, system=SYSTEM), ("picture", "0.2"))
        self.assertEqual(self.data()["environment"]["DXMT_IDV_PICTURE"], "${root}/share/finewine/idv-picture")
        self.assertEqual(self.probe("picture"), "picture 0.2 2 2 60 0.75 0.5 | 2 -3 | 2 3 3 1 | 3")
        package.remove(self.runtime, ["occlusion"])
        self.assertEqual(self.probe(), "no index")
        self.assertIn("DXMT_IDV_CONTROL", self.data()["environment"])
        package.remove(self.runtime, ["picture"])
        self.assertEqual(self.data(), self.original)

    def test_material_beside_the_others(self):
        for manifest in (MANIFEST, PICTURE, MATERIAL):
            self.write(manifest)
            kind, version = package.stage(self.source, self.runtime, system=SYSTEM)
        self.assertEqual((kind, version), ("material", "0.3"))
        self.assertEqual(self.data()["environment"], {
            "DXMT_IDV_DEPTH": "flow", "DXMT_IDV_CONTROL": "${prefix}/drive_c/idv-effects.txt", "DXMT_IDV_OCCLUSION": "${root}/share/finewine/idv-occlusion",
            "DXMT_IDV_PICTURE": "${root}/share/finewine/idv-picture", "DXMT_IDV_MATERIAL": "${root}/share/finewine/idv-material"})
        self.assertEqual(self.probe("material"), "material 0.3 2 2 0 0.7 0.25 | 2 -3 | 2 3 3 1 | 3")
        self.assertTrue(self.probe("picture").startswith("picture 0.2 "))
        for kind, wanted in (("material", "picture"), ("picture", "material"), ("occlusion", "material"), ("material", "occlusion")):
            self.assertEqual(self.probe(kind, wanted), "it is a package of another kind")
        package.remove(self.runtime, ["occlusion", "picture"])
        self.assertEqual(self.data()["environment"], {
            "DXMT_IDV_DEPTH": "flow", "DXMT_IDV_CONTROL": "${prefix}/drive_c/idv-effects.txt", "DXMT_IDV_MATERIAL": "${root}/share/finewine/idv-material"})
        package.remove(self.runtime)
        self.assertEqual(self.data(), self.original)

    def test_material_needs_a_newer_renderer(self):
        del self.original["graphics"]["dxmt"]["materialPackages"]
        (self.runtime / "runtime.json").write_text(json.dumps(self.original))
        self.write(MATERIAL)
        self.refused("cannot take a material package")
        self.assertFalse((self.runtime / package.place("material")).exists())
        self.write(PICTURE)
        self.assertEqual(package.stage(self.source, self.runtime, system=SYSTEM)[0], "picture")

    def test_settings_file(self):
        def read(text):
            return subprocess.run([Path(self.tools.name) / "probe", text], capture_output=True, text=True, check=True).stdout.strip()
        default = "picture=on light=default color=default split=off occlusion=package material=on relief=default tone=default"
        for text in ("", "nonsense", "light = 101", "light = -5", "light = 8x", "picture = maybe", "# picture = off", "light =", "= 5", "color == 5", "material = package", "relief = 1000", "tone = on", "Material = off", "\\0\\1"):
            self.assertEqual(read(text), default, text)
        self.assertEqual(read("picture=off\r\n light = 60 # less\n\ncolor=0\nsplit = on\nocclusion = nnao\nlight = 700"),
                         "picture=off light=60% color=0% split=on occlusion=nnao material=on relief=default tone=default")
        self.assertEqual(read("material = off\nrelief = 45\n\ttone=100 \nlight = 5"),
                         "picture=on light=5% color=default split=off occlusion=package material=off relief=45% tone=100%")

    def test_damaged_files_are_refused(self):
        for name in FILES:
            with self.subTest(name):
                self.write(MANIFEST)
                data = bytearray(FILES[name])
                data[7] ^= 1
                (self.source / name).write_bytes(data)
                self.refused("wrong SHA-256")
                (self.source / name).unlink()
                self.refused("missing")
        self.write(MANIFEST)
        (self.source / "manifest.json").write_text("{")
        self.refused("cannot be read")

    def test_odd_manifests_are_refused(self):
        def change(path, value, start=MANIFEST):
            m = copy.deepcopy(start)
            at = m
            for key in path[:-1]:
                at = at[key]
            at[path[-1]] = value
            return m
        for path, value, words in (
                (["format"], 2, "format"), (["format"], True, "format"), (["macos"], "99.0", "needs macOS"), (["use"], "private", "private"),
                (["version"], "1; x", "version"), (["fade"], [4, 1.5], "fade"), (["glow"], [0.5, 2], "glow"),
                (["grid", "cellDenominator"], 0, "cell"), (["grid", "multiple"], 8.5, "grid"), (["grid", "minimum"], 8, "grid"),
                (["buffers", 1, "stride"], 1 << 20, "stride"), (["buffers", 1, "scale"], 9, "scale"), (["buffers", 1, "name"], "weights", "buffer list"),
                (["textures", 0, "format"], "RGBA32Float", "factor map"), (["passes"], [], "pass list"),
                (["passes", 0, "function"], "a b", "odd name"), (["passes", 0, "size"], "huge", "unknown size"),
                (["passes", 1, "threads"], [1024, 2, 1], "thread"), (["passes", 1, "block"], [0, 1], "block"),
                (["passes", 1, "constants"], [1 << 31], "constant"), (["passes", 1, "buffers", 0, "index"], 1, "Buffers"),
                (["passes", 1, "buffers", 0, "name"], "y", "unknown"), (["passes", 2, "textures", 1, "index"], 99, "Textures"),
                (["passes", 1, "layers"], -1, "layer"), (["files"], {}, "file list")):
            with self.subTest(path=path, value=value):
                self.write(change(path, value))
                self.refused(words)
        for path, value, words in (
                (["kind"], "film", "format"), (["halvings"], -1, "history"), (["strength", "light"], 1.5, "strength"), (["numbers", 0, "value"], "1", "number"),
                (["numbers"], [{"name": "a", "value": 0}]*65, "too many"), (["draw", "buffers", 0, "name"], "y", "unknown"), (["draw", "buffers", 0, "index"], 0, "Buffers"),
                (["draw", "textures", 0, "name"], "color", "unknown"), (["passes", 0, "textures", 0, "name"], "factor", "unknown"),
                (["textures"], MANIFEST["textures"], "factor map"), (["buffers", 0, "name"], "numbers", "buffer list")):
            for start in (PICTURE, MATERIAL):
                with self.subTest(kind=start["kind"], path=path, value=value):
                    self.write(change(path, value, start))
                    self.refused(words)

    def test_private_needs_a_word(self):
        self.write({**MANIFEST, "use": "private"})
        self.refused("--private")
        self.assertEqual(package.stage(self.source, self.runtime, private=True, system=SYSTEM), ("occlusion", "0.0.1"))

    def test_only_a_fitting_private_runtime(self):
        self.refused("needs macOS", system=(15, 7))
        app = self.runtime.parent / "Game.app" / "Contents"
        app.mkdir(parents=True)
        shutil.copytree(self.runtime, app / "Runtime")
        with self.assertRaisesRegex(ValueError, "application"):
            package.stage(self.source, app / "Runtime", system=SYSTEM)
        self.original["graphics"]["dxmt"] = {}
        (self.runtime / "runtime.json").write_text(json.dumps(self.original))
        self.refused("cannot take a package")

    def test_links_into_another_runtime_are_refused(self):
        """A copied runtime whose folder is a link to that of the original, which must not change."""
        package.stage(self.source, self.runtime, system=SYSTEM)
        copied = self.runtime.with_name("Copy")
        place = package.place("occlusion")
        kept = {p: p.read_bytes() for p in self.runtime.rglob("*") if p.is_file()}
        for link in (place, *place.parents[:-1]):
            for target in (self.runtime / link, self.runtime / "nothing"):  # A link to nothing is refused too.
                with self.subTest(link=str(link), target=target.name):
                    (copied / link).parent.mkdir(parents=True)
                    shutil.copy(self.runtime / "runtime.json", copied)
                    (copied / link).symlink_to(target)
                    settings = (copied / "runtime.json").read_bytes()
                    for change in (lambda: package.stage(self.source, copied, system=SYSTEM), lambda: package.remove(copied), lambda: package.remove(copied, ["occlusion"])):
                        with self.assertRaisesRegex(ValueError, "is a link"):
                            change()
                    self.assertEqual({p: p.read_bytes() for p in self.runtime.rglob("*") if p.is_file()}, kept)
                    self.assertEqual((copied / "runtime.json").read_bytes(), settings)
                    self.assertTrue((copied / link).is_symlink())
                shutil.rmtree(copied)

    def test_renderer_refuses_damage_after_staging(self):
        place = self.runtime / OCCLUSION
        self.assertEqual(self.probe(), "no index")
        package.stage(self.source, self.runtime, system=SYSTEM)
        good = {p.name: p.read_bytes() for p in place.iterdir()}
        for name, reason in (("index.bin", "damaged|unknown format|wrong size"), ("passes.metallib", "library is missing or damaged"), ("weights.bin", "weights are missing or damaged")):
            for at in (0, 44, 100, len(good[name])-1):
                data = bytearray(good[name])
                data[at] ^= 4
                (place / name).write_bytes(data)
                self.assertRegex(self.probe(), reason)
            (place / name).write_bytes(good[name][:-1])
            self.assertRegex(self.probe(), reason)
            (place / name).write_bytes(good[name])
        self.assertTrue(self.probe().startswith("ok"))

    def test_renderer_checks_numbers_itself(self):
        """An index with a right sum but wrong numbers, as only a broken stager would write it."""
        place = self.runtime / OCCLUSION
        package.stage(self.source, self.runtime, system=SYSTEM)
        good = (place / "index.bin").read_bytes()[:-8]
        first = 168 + 2*16  # Header and two buffers.
        for at, value in ((24, 3), (28, 0), (32, 40), (36, 65), (64, 0), (72, 0), (76, 8), (100, 0x7fc00000), (96, 0xff800000), (108, 5), (144, 3), (152, 2), (168+4, 9), (168+16+12, 0), (168+16+8, 99),
                          (first+32, 3), (first+40, 0), (first+52, 4096), (first+64, 9), (first+100, 7), (first+104, 0), (first+108, 4),
                          (first+152, 3), (first+160, 2)):
            with self.subTest(at=at):
                raw = bytearray(good)
                raw[at:at+4] = struct.pack("<I", value)
                (place / "index.bin").write_bytes(bytes(raw) + struct.pack("<Q", package.checksum(raw)))
                self.assertNotRegex(self.probe(), "^ok")


if __name__ == "__main__":
    unittest.main()
