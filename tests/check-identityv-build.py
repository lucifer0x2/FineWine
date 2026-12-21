"""Offline build-policy checks. All writes stay inside temporary fixtures."""
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
HERE = ROOT / "scripts/identityv"
LOCK = ROOT / "finewine-sources.lock"
PINS = dict(line.split("=", 1) for line in LOCK.read_text().splitlines() if line and not line.startswith("#"))


def module(name):
    spec = importlib.util.spec_from_file_location(name, HERE / f"{name}.py")
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


inputs = module("inputs")
verify = module("verify")


def shell(command=":", repo=ROOT, **kwargs):
    result = subprocess.run(
        ["/bin/bash", "-euc", '. "$REPO/scripts/lib/sources-lock.sh"; lock_load; ' + command],
        capture_output=True, text=True, env={"REPO": str(repo), "PATH": "/usr/bin:/bin", **kwargs})
    return result.returncode, result.stderr


class BuildPolicy(unittest.TestCase):
    def test_pins(self):
        self.assertEqual(shell(), (0, ""))
        for key, value in PINS.items():
            if key.endswith("_COMMIT"):
                self.assertRegex(value, "^[0-9a-f]{40}$")
            if key.endswith(("_SHA256", "_DIGEST")):
                self.assertRegex(value, "^[0-9a-f]{64}$")

    def test_override(self):
        for key in ("FINEWINE_UNLOCKED", "FINEWINE_LOCK_FILE", "WINE_SRC_DIR", "WINE_COMMIT",
                    "MESA_PYTHON_PACKAGES", "IDV_GNUTLS_VERSION", "MINGW_SHA256", "BREW_LLVM_VERSION"):
            with self.subTest(key=key):
                self.assertNotEqual(shell(**{key: "1"})[0], 0)
        self.assertEqual(shell(WINE_TAG=PINS["WINE_TAG"])[0], 0)

    def test_no_short_or_missing_digest(self):
        for mismatch in ('abc', '""', 'abcdef1'):
            self.assertNotEqual(shell(f"lock_check fixture abcdef {mismatch}")[0], 0)
        self.assertEqual(shell("lock_check fixture abcdef abcdef")[0], 0)

    def test_tamper(self):
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder)
            for file in (LOCK, HERE / "mesa-requirements.txt", HERE / "host.lock",
                         ROOT / "scripts/lib/sources-lock.sh"):
                target = base / file.relative_to(ROOT)
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(file, target)
            self.assertEqual(shell(repo=base)[0], 0)
            for file in (LOCK, HERE / "mesa-requirements.txt", HERE / "host.lock"):
                target = base / file.relative_to(ROOT)
                target.write_bytes(file.read_bytes() + b"# edited\n")
                self.assertNotEqual(shell(repo=base)[0], 0)
                shutil.copyfile(file, target)

    def test_wheels(self):
        rows = [s for s in (HERE / "mesa-requirements.txt").read_text().splitlines() if not s.startswith("#")]
        self.assertEqual([s.split()[0] for s in rows], PINS["MESA_PYTHON_PACKAGES"].split())
        for row in rows:
            self.assertRegex(row, r"^\w+==[\d.]+ --hash=sha256:[0-9a-f]{64}$")

    def test_exact_keg(self):
        with tempfile.TemporaryDirectory() as folder:
            brew = Path(folder) / "brew"
            brew.write_text('#!/bin/bash\necho "$(dirname "$0")/23.1.7_1"\n')
            brew.chmod(0o700)
            (brew.parent / "23.1.7_1").mkdir()
            for version in ("23", "23.1.7", "23.1.8"):
                self.assertNotEqual(shell("lock_check_brew llvm " + version, BREW=str(brew))[0], 0)
            self.assertEqual(shell("lock_check_brew llvm 23.1.7_1", BREW=str(brew))[0], 0)

    def test_apple_versions(self):
        self.assertEqual((PINS["IDV_XCODE_VERSION"], PINS["IDV_XCODE_BUILD"]), ("26.6", "17F113"))
        self.assertEqual((PINS["IDV_METAL_ASSET"], PINS["IDV_METAL_VERSION"]), ("17.6.109.0", "32023.883"))
        self.assertEqual((PINS["IDV_SDK_VERSION"], PINS["IDV_SDK_BUILD"]), ("26.5", "25F70"))

    def test_host_versions(self):
        rows = [s.split() for s in (HERE / "host.lock").read_text().splitlines() if not s.startswith("#")]
        kegs = {name: version for name, version, digest in rows}
        self.assertEqual(len(kegs), len(rows))
        for name, version, digest in rows:
            self.assertRegex(version, r"^[0-9.]+(?:_\d+)?$|^\d{4}-\d\d-\d\d$")
            self.assertRegex(digest, "^[a-f0-9]{64}$")
        for key in ("llvm", "lld", "bison"):
            self.assertEqual(kegs[key], PINS["BREW_" + key.upper() + "_VERSION"])

    def test_selected_inputs(self):
        self.assertEqual(set(inputs.archives(PINS)),
                         {"MINGW", "SDL2", "IDV_GMP", "IDV_TASN1", "IDV_NETTLE", "IDV_GNUTLS", "IDV_FREETYPE"})
        self.assertEqual({key for url, key in inputs.sources(PINS).values()},
                         {"WINE", "FEX", "DXMT", "DXMT_LLVM", "MESA", "MESA_SPIRV_HEADERS",
                          "MESA_SPIRV_TOOLS", "MESA_SPIRV_LLVM_TRANSLATOR"})
        for key in inputs.archives(PINS):
            self.assertIn(key + "_SHA256", PINS)
        for url, key in inputs.sources(PINS).values():
            self.assertTrue(url.startswith("https://"))
            self.assertIn(key + "_COMMIT", PINS)

    def test_offline_phase(self):
        compile_script = (HERE / "compile.sh").read_text()
        self.assertNotRegex(compile_script, r"\b(fetch|curl|brew|git clone|all)\b")
        self.assertIn("(deny network*)", (HERE / "build.sb").read_text())
        self.assertIn("profile[@]", (HERE / "stage.sh").read_text())
        self.assertIn("--require-hashes", (ROOT / "scripts/build-kosmickrisp.sh").read_text())

    def test_git_scope(self):
        expected = {"fmtlib/fmt.git", "Cyan4973/xxHash.git", "ericniebler/range-v3.git",
                    "FEX-Emu/rpmalloc.git", "martinus/unordered_dense.git", "Sonicadvance1/cpp-optparse",
                    "misyltoad/mingw-directx-headers"}
        self.assertEqual(set(inputs.SUBMODULES), {"FEX", "DXMT"})
        self.assertEqual({url for tree in inputs.SUBMODULES.values() for url in tree.values()}, expected)
        self.assertEqual(list(inputs.gitlinks(None, "WINE")), [])
        self.assertNotIn('"fetch"', (HERE / "inputs.py").read_text())

    def test_missing_git_cache_fails_closed(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)
            with self.assertRaisesRegex(ValueError, "Missing local Git pack"):
                inputs.checkout(path / "tree", "https://example.invalid/repo", "a" * 40, path)
            with self.assertRaisesRegex(ValueError, "Unpinned input"):
                inputs.checkout(path / "other", "https://example.invalid/repo", "HEAD", path)

    def test_archive_integrity(self):
        with tempfile.TemporaryDirectory() as folder:
            item = Path(folder) / "input"
            item.write_bytes(b"fixture")
            pin = hashlib.sha256(item.read_bytes()).hexdigest()
            inputs.check_file(item, pin)
            item.write_bytes(b"tampered")
            with self.assertRaises(ValueError):
                inputs.check_file(item, pin)

    def test_load_paths(self):
        verify.check_load_commands("    name /usr/lib/libSystem.B.dylib (offset 24)\n  path @loader_path/.. (offset 12)")
        for path in ("/opt/homebrew/lib/libfoo.dylib", "/tmp/build/lib", "@rpath/libavcodec.61.dylib",
                     "/Volumes/External Folder/pkg", "@loader_path/libgstbase.dylib"):
            with self.assertRaises(ValueError):
                verify.check_load_commands("    path " + path + " (offset 12)")

    def test_candidate(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder) / "runtime"
            for path in (*verify.REQUIRED, "lib/libnettle.9.dylib", "lib/libgmp.10.dylib", "lib/libtasn1.6.dylib"):
                item = root / path
                item.parent.mkdir(parents=True, exist_ok=True)
                item.write_bytes(b"fixture")
            manifest = root / "runtime.json"
            manifest.write_text(json.dumps({"architecture": "arm64", "graphics": {
                "dxmt": {"dllPath": "lib/dxmt"}, "vulkan-kosmickrisp": {"dllPath": "lib/kosmickrisp"}}}))
            subprocess.run(["/bin/bash", ROOT / "scripts/lib/runtime-components.sh", root],
                           env={"PATH": os.environ["PATH"], "IDV_PROFILE": "minimal", "BUILD_DIR": folder},
                           check=True, capture_output=True)
            verify.layout(root, PINS)
            self.assertEqual(json.loads(manifest.read_text())["sourceLockSHA256"],
                             hashlib.sha256(LOCK.read_bytes()).hexdigest())
            for name in ("lib/steam-bridge", "lib/libgstogg.dylib", "lib/mtld3d", "lib/gldirect"):
                entry = root / name
                entry.touch()
                with self.assertRaises(ValueError):
                    verify.layout(root, PINS)
                entry.unlink()
            file = root / "bin/wine"
            file.unlink()
            with self.assertRaises(ValueError):
                verify.layout(root, PINS)
            file.symlink_to(Path(folder))
            with self.assertRaises(ValueError):
                verify.layout(root, PINS)


if __name__ == "__main__":
    unittest.main()
