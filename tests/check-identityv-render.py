"""No network access, system installs or downloaded code in import tests. What tests/idvbench/run.sh accepts, with a made-up runtime.
Host only, no Wine, no GPU."""
import hashlib
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest import mock

TESTS = Path(__file__).resolve().parent
RENDERER = TESTS.parent / "scripts/identityv/render"
spec = importlib.util.spec_from_file_location("graphics", RENDERER / "prepare.py")
graphics = importlib.util.module_from_spec(spec)
spec.loader.exec_module(graphics)

# The few Windows calls that Comparison.hpp needs, on the C library. Drive C is that of the prefix.
WINDOWS = r"""
#pragma once
#include <cstdint>
#include <cstdlib>
#include <fcntl.h>
#include <sstream>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
using HANDLE = long;
union LARGE_INTEGER { long long QuadPart; };
struct FILETIME { uint32_t dwLowDateTime, dwHighDateTime; };
enum { GENERIC_READ = 1, GENERIC_WRITE = 2, FILE_SHARE_READ = 1, FILE_SHARE_WRITE = 2, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, PAGE_READONLY, PAGE_READWRITE, FILE_MAP_READ, FILE_MAP_WRITE };
constexpr HANDLE INVALID_HANDLE_VALUE = -1;
inline HANDLE CreateFileW(const wchar_t *path, int, int, void *, int, int, void *) {
  std::string s = std::string(getenv("WINEPREFIX")) + "/drive_c/";
  for (path += 3; *path; ++path) s += char(*path);
  return open(s.c_str(), O_RDWR);
}
inline bool GetFileSizeEx(HANDLE f, LARGE_INTEGER *n) { struct stat s; fstat(int(f), &s); n->QuadPart = s.st_size; return true; }
inline HANDLE CreateFileMappingW(HANDLE f, void *, int, int, int, void *) { return f; }
inline void *MapViewOfFile(HANDLE f, int, int, int, size_t n) { return mmap(nullptr, n, PROT_READ | PROT_WRITE, MAP_SHARED, int(f), 0); }
inline void UnmapViewOfFile(const void *) {}
inline void CloseHandle(HANDLE) {}
inline unsigned GetEnvironmentVariableW(const wchar_t *, void *, unsigned) { return 0; }
inline void GetSystemTimeAsFileTime(FILETIME *t) { *t = {}; }
namespace str { template<class... A> std::string format(const A &...a) { std::ostringstream o; (o << ... << a); return o.str(); } }
"""
# Twenty frames of the renderer as the swap chain reports them to the real ComparisonControl, so its lines are the real ones.
# FAULT names what does not work. As in a game, the first frame has no depth yet.
RENDER = r"""
#include "Comparison.hpp"
int main() {
  const std::string fault = getenv("FAULT");
  const bool spatial = env::getEnvVar("DXMT_METALFX_SPATIAL_SWAPCHAIN") == "1" && fault != "scale";
  if (spatial) Logger::info("MetalFX spatial upscaling 1512x949 -> 3024x1898");
  dxmt::ComparisonControl control;
  for (int i = 0; i < 20; ++i) {
    const uint32_t request = control.graphicsRequest() & ~255u;
    uint32_t surface = request | (spatial ? 128 : 0);
    if ((request >> 16 & 2) && i && fault != "shade" && (fault != "end" || i < 15)) surface |= 1u << 20;
    if ((request >> 16 & 12) && spatial && fault != "anime") surface |= 1u << 21;
    control.level(surface, fault != "size", true, 3024, 1898);
  }
}
"""
WINE = """#!/bin/bash
fex=$(dirname "$0")/../lib/wine/aarch64-windows
if [[ $1 = wineboot ]]; then mkdir -p "$WINEPREFIX/drive_c"; cp "$fex"/xtajit*.dll "$WINEPREFIX/drive_c/"; exit; fi
for file in "$fex"/xtajit*.dll; do cmp "$file" "$WINEPREFIX/drive_c/${file##*/}" || exit 1; done
control=$WINEPREFIX/drive_c/idv-render-v4.bin
[[ $FAULT != control ]] || rm "$control"
[[ $FAULT != stuck ]] || printf '\\002\\144\\100\\004' | dd of="$control" conv=notrunc 2>/dev/null
"$(dirname "$0")/render" > "$DXMT_LOG_PATH/idvbench_d3d11.log"
echo "idvbench OK"
"""


class Benchmark(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        cls.root = root = Path(folder.name).resolve()
        cls.runtime = root / "Runtime"
        cls.fex = cls.runtime / "lib/wine/aarch64-windows"
        package = root / "build/idvbench/package"
        for path, text in ((root / "tests/idvbench/match.sh", "#!/bin/bash\n"), (cls.runtime / "bin/wine", WINE), (cls.runtime / "bin/wineserver", "#!/bin/bash\n"),
                           (cls.fex / "xtajit64.dll", "FEX"), (cls.fex / "xtajit.dll", "FEX for 32 bits"), (cls.fex / "xtajit64.dll.winestub", ""),
                           (cls.runtime / "lib/dxmt/aarch64-windows/d3d11.dll", "IDV Comparison"), (cls.runtime / "runtime.json", "{}"),
                           (cls.runtime / "share/wine/wine.inf", ""), (package / "idvbench.exe", ""), (root / "windows.h", WINDOWS), (root / "render.cpp", RENDER)):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
            path.chmod(0o700)
        (package / "SHA256SUMS").write_text(hashlib.sha256(b"").hexdigest() + "  idvbench.exe\n")
        for name in ("run.sh", "control.py"):
            shutil.copy(TESTS / "idvbench" / name, root / "tests/idvbench")
        subprocess.run(["/usr/bin/xcrun", "clang++", "-std=c++20", "-Wall", "-Werror", "-I", root, "-I", RENDERER, "-I", TESTS / "idvbench/match",
                        root / "render.cpp", "-o", cls.runtime / "bin/render"], check=True)

    def run_bench(self, *options, fault=""):
        done = subprocess.run([self.root / "tests/idvbench/run.sh", self.runtime, *options, "--", "bench"], capture_output=True, text=True, env={**os.environ, "FAULT": fault})
        self.assertIn("idvbench OK", done.stdout, done.stderr)
        return done

    def test_every_effect_is_proven(self):
        for effects in ("off", "super", "detail", "nnao", "ssao", "anime3d", "animeaa", "nnao,anime3d,detail", "ssao,animeaa"):
            for options in ((), ("--split", "--strength", "60")):
                with self.subTest(effects=effects, options=options):
                    done = self.run_bench("--effects", effects, *options)
                    self.assertEqual(done.returncode, 0, done.stderr)

    def test_an_effect_that_never_ran_is_an_error(self):
        for fault, all_effects in (("size", ("super", "detail", "nnao", "ssao", "anime3d", "animeaa")), ("control", ("off", "super", "detail", "anime3d")), ("stuck", ("off", "super", "nnao")),
                                   ("anime", ("anime3d", "animeaa", "nnao,animeaa")), ("shade", ("nnao", "ssao", "ssao,detail", "nnao,anime3d")), ("end", ("nnao",))):
            for effects in all_effects:
                with self.subTest(fault=fault, effects=effects):
                    done = self.run_bench("--effects", effects, fault=fault)
                    self.assertEqual(done.returncode, 1, done.stdout)
                    self.assertIn("not as requested", done.stderr)
        self.assertEqual(self.run_bench("--effects", "anime3d", "--scale", "off").returncode, 1)  # It only runs with the scaler.

    def test_scaling_is_proven(self):
        self.assertEqual(self.run_bench().returncode, 0)
        self.assertEqual(self.run_bench("--scale", "off").returncode, 0)
        done = self.run_bench(fault="scale")
        self.assertEqual(done.returncode, 1, done.stdout)
        self.assertIn("MetalFX", done.stderr)

    def test_rebuilt_files_get_a_new_prefix(self):
        """The made-up Wine fails if the prefix has another FEX than the runtime."""
        def prefixes():
            return len(list((self.root / "build/idvbench").glob("prefix.*")))
        self.run_bench()
        count = prefixes()
        self.run_bench()
        self.assertEqual(prefixes(), count)
        for path in (self.fex / "xtajit64.dll", self.fex / "xtajit.dll", self.runtime / "bin/wineserver"):
            with self.subTest(path.name):
                path.write_text(path.read_text() + "# new\n")
                count = prefixes()
                self.run_bench()
                self.assertEqual(prefixes(), count+1)
        (self.fex / "xtajit.dll").unlink()  # A runtime without 32-bit programs.
        self.run_bench()


class GraphicsImport(unittest.TestCase):
    def test_notice_from_verified_bytes(self):
        notice = b"// notice\n" * 22
        with tempfile.TemporaryDirectory() as work, \
                mock.patch.object(graphics, "checked", return_value=notice + b"shader"), \
                mock.patch.object(graphics, "anime", return_value=[0.] * 588), \
                mock.patch.object(graphics, "occlusion", return_value=[0.] * 5256):
            path = Path(work)
            graphics.prepare(path, path, False)
            self.assertEqual((path / "Anime4K.txt").read_bytes(), notice)
            for key, count in (("standard", 588), ("aa", 588), ("ao", 5256)):
                self.assertEqual((path / (key + ".bin")).stat().st_size, count * 4)

    def test_modified_standard_never_supplies_a_notice(self):
        with tempfile.TemporaryDirectory() as work:
            path = Path(work)
            (path / graphics.FILES["standard"][0].split("/")[-1]).write_bytes(b"changed")
            with self.assertRaises(SystemExit):
                graphics.prepare(path, path, False)
            self.assertFalse((path / "Anime4K.txt").exists())

    def test_no_automatic_download_or_repair(self):
        with tempfile.TemporaryDirectory() as work, mock.patch.object(graphics.subprocess, "check_output") as fetch:
            path = Path(work)
            with self.assertRaises(SystemExit):
                graphics.checked(path, "ao", False)
            model = path / "nnao_extras.zip"
            model.write_bytes(b"modified")
            for download in (False, True):
                with self.assertRaises(SystemExit):
                    graphics.checked(path, "ao", download)
            self.assertEqual(model.read_bytes(), b"modified")
            fetch.assert_not_called()

    def test_reject_bad_download_before_storage(self):
        with tempfile.TemporaryDirectory() as work, mock.patch.object(graphics.subprocess, "check_output",
                                                                      return_value=b"wrong"):
            path = Path(work)
            with self.assertRaises(SystemExit):
                graphics.checked(path, "aa", True)
            self.assertEqual(list(path.iterdir()), [])

    def test_filter_order_and_coordinates(self):
        header = bytes.fromhex("000002000000000000000000200020002008")
        image = header + b"".join(bytes((0, y, x, 255)) for y in range(32) for x in range(32))
        self.assertEqual(graphics.filter_sample(image, -1, 1), [0, 30/255, 0, 1])
        self.assertEqual(graphics.filter_sample(image, .5, -.5), [22.5/255, 7.5/255, 0, 1])
        with self.assertRaises(ValueError):
            graphics.filter_sample(image[:-1], 0, 0)

    def test_malformed_convolutions(self):
        with self.assertRaises(ValueError):
            graphics.anime(b"mat4(0.1) * go_1(2, 3)")


if __name__ == "__main__":
    unittest.main()
