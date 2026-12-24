"""The lock of the effects for the scene: nothing of them comes on and nothing works for them unless one variable has one exact
value. Runs the real SceneSwitch.hpp on stand-ins for Windows and DXMT. Host only, no Wine, no GPU."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

RENDERER = Path(__file__).resolve().parents[1] / "scripts/identityv/render"
LOCK = 'env::getEnvVar("DXMT_IDV_SCENE_UNSAFE") != "freezes-the-mac"'
KEY = "freezes-the-mac"
STANDINS = {"windows.h": r"""
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
using DWORD = uint32_t; using HANDLE = FILE *;
union LARGE_INTEGER { long long QuadPart; };
#define INVALID_HANDLE_VALUE ((HANDLE)nullptr)
enum { GENERIC_READ, FILE_SHARE_READ, FILE_SHARE_WRITE, FILE_SHARE_DELETE, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, FALSE = 0, TRUE = 1, WAIT_TIMEOUT = 258 };
inline int files; // How often a file was opened.
inline DWORD GetEnvironmentVariableW(const wchar_t *name, wchar_t *out, DWORD size) {
  std::string n; for (; *name; ++name) n += char(*name);
  auto v = getenv(n.c_str()); if (!v) return 0;
  std::string s = v; if (s.size() >= size) return DWORD(s.size()+1);
  for (size_t i = 0; i < s.size(); ++i) out[i] = s[i];
  out[s.size()] = 0; return DWORD(s.size());
}
inline HANDLE CreateFileW(const wchar_t *path, int, int, void *, int, int, void *) {
  std::string s; for (; *path; ++path) s += *path == L'\\' ? '/' : char(*path);
  ++files; return fopen(s.rfind("//?/unix/", 0) ? s.c_str() : s.c_str()+8, "rb");
}
inline bool GetFileSizeEx(HANDLE f, LARGE_INTEGER *n) { fseek(f, 0, SEEK_END); n->QuadPart = ftell(f); rewind(f); return true; }
inline bool ReadFile(HANDLE f, void *out, DWORD n, DWORD *got, void *) { *got = DWORD(fread(out, 1, n, f)); return true; }
inline void CloseHandle(HANDLE f) { if (f) fclose(f); }
inline HANDLE CreateEventW(void *, int, int, void *) { return fopen("/dev/null", "r"); }
inline void SetEvent(HANDLE) {}
inline DWORD WaitForSingleObject(HANDLE, DWORD) { return 0; } // The file is read once, then its thread ends.
inline DWORD GetCurrentThreadId() { return 7; }
""", "thread.hpp": r"""
#pragma once
#include <mutex>
namespace dxmt {
using mutex = std::mutex;
struct thread { static inline int made; thread() = default; template<class F> thread(F f) { ++made; f(); } bool joinable() const { return false; } void join() {} };
}
""", "util_env.hpp": r"""
#pragma once
#include <cstdlib>
#include <string>
namespace dxmt::env { inline std::string getEnvVar(const char *name) { auto v = getenv(name); return v ? v : ""; } }
""", "log/log.hpp": r"""
#pragma once
#include <cstdio>
#include <string>
namespace dxmt { struct Logger { static void info(const std::string &text) { printf("log %s\n", text.c_str()); } }; }
""", "winemetal.h": r"""
#pragma once
#include <cstdint>
inline int asked; // How often the menu was asked.
inline uint64_t WMTSceneSwitch(uint64_t) { ++asked; return 0; }
""", "lock.cpp": r"""
#include "SceneSwitch.hpp"
#include <cstdio>
using namespace dxmt;
int main() { // Two devices with all five features, twenty frames each, as d3d11_swapchain.cpp and the encoding thread do it.
  SceneSwitches switches[2];
  for (auto &s : switches) s.device = std::make_shared<SceneAbility>();
  for (int frame = 0; frame < 20; ++frame)
    for (auto &s : switches) {
      SceneSwitches::attach(s.device);
      for (unsigned bit = 1; bit < SceneSwitches::all; bit *= 2) SceneSwitches::offer(SceneSwitches::Feature(bit));
      s.next();
    }
  for (auto &s : switches) printf("on=%d able=%u for-the-gpu=%u\n", s.now.characters(), s.device->able.load(), s.device->on.load());
  printf("threads=%d menu=%d files=%d\n", dxmt::thread::made, asked, files);
}
"""}
LINE = "log IDV Scene: locked, these effects can freeze the Mac (see scripts/identityv/README.md)"
NOTHING = ["on=0 able=0 for-the-gpu=0"]*2


class Lock(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(folder.cleanup)
        cls.work = Path(folder.name)
        cls.wishes = cls.work / "idv-effects.txt"
        cls.wishes.write_text("".join(f"{name} = on\n" for name in ("shadows", "late", "late_mouse", "reflections", "lamps", "shafts")))
        cls.program = cls.build("real")

    @classmethod
    def build(cls, name, *changes):
        """The program with the renderer's own headers, or with changed ones."""
        place = cls.work / name
        place.mkdir()
        for header in RENDERER.glob("*.hpp"):
            shutil.copy(header, place)
        for file, text in STANDINS.items():
            (place / file).parent.mkdir(exist_ok=True)
            (place / file).write_text(text)
        header = place / "SceneSwitch.hpp"
        for old, new in changes:
            text = header.read_text()
            assert text.count(old) == 1, old
            header.write_text(text.replace(old, new))
        subprocess.run(["/usr/bin/xcrun", "clang++", "-std=c++20", "-O1", "-Wall", "-Werror", "-I", place, place / "lock.cpp", "-o", place / "lock"], check=True)
        return place / "lock"

    def run_with(self, program=None, **variables):
        clean = {k: v for k, v in os.environ.items() if not k.startswith("DXMT_")}
        done = subprocess.run([program or self.program], env={**clean, **{f"DXMT_IDV_{k}": str(v) for k, v in variables.items()}}, capture_output=True, text=True, check=True)
        lines = done.stdout.splitlines()
        return [l for l in lines if l.startswith("log")], [l for l in lines if l.startswith("on=")], lines[-1]

    def test_nobody_asks(self):
        self.assertEqual(self.run_with(), ([], NOTHING, "threads=0 menu=0 files=0"))
        (self.work / "quiet.txt").write_text("shadows = off\npicture = on\n")
        self.assertEqual(self.run_with(CONTROL=self.work / "quiet.txt"), ([], NOTHING, "threads=0 menu=0 files=1"))
        self.assertEqual(self.run_with(CONTROL=self.work / "no such file"), ([], NOTHING, "threads=0 menu=0 files=1"))

    def test_the_file_and_the_test_variable_open_nothing(self):
        for asks in ({"CONTROL": self.wishes}, {"SCENE_OFFER": 31}, {"CONTROL": self.wishes, "SCENE_OFFER": 31}):
            with self.subTest(asks):
                log, state, work = self.run_with(**asks)
                self.assertEqual((log, state), ([LINE], NOTHING))  # One line for both devices and all frames.
                self.assertEqual(work, f"threads=0 menu=0 files={int('CONTROL' in asks)}")

    def test_only_the_exact_word_opens_it(self):
        for word in ("", "1", "on", "yes", KEY.upper(), KEY + " ", KEY[:-1]):
            with self.subTest(word):
                self.assertEqual(self.run_with(CONTROL=self.wishes, SCENE_OFFER=31, SCENE_UNSAFE=word)[:2], ([LINE], NOTHING))
        log, state, work = self.run_with(CONTROL=self.wishes, SCENE_UNSAFE=KEY)
        self.assertEqual(state, ["on=1 able=31 for-the-gpu=31"]*2)
        self.assertNotIn(LINE, log)
        self.assertRegex(work, r"^threads=1 menu=[1-9]")

    def test_only_a_build_that_asks_has_the_effects(self):
        text = (RENDERER / "build.sh").read_text()
        start = text.index('  if "$scene"; then\n')
        inside = text[start:text.index("\n  fi\n", start)]
        outside = text.replace(inside, "")
        for patch in ("scene-base", "character-shadows", "realistic-lighting", "late-camera"):
            self.assertIn(f"/{patch}.patch", inside)
            self.assertNotIn(patch, outside)
        for file in RENDERER.glob("*.patch"):  # Nothing that every build applies knows of them.
            if f"/{file.name}" not in inside:
                self.assertNotRegex(file.read_text(), "SceneSwitch|SceneLayer|SceneSettings", file.name)
        self.assertEqual(text.count("scene=true"), 1)
        self.assertIn('elif [[ $# = 2 && "$2" = --scene ]]; then\n  scene=true', text)

    def test_the_native_side_asks_again(self):
        for file, call in (("scene_tracer.c", "FWSceneTracer *fw_tracer_create("), ("LateNative.cpp", "_WMTLate(void *arguments) {")):
            text = (RENDERER / file).read_text()
            body = text[text.index(call):]
            word = re.search(r'getenv\("DXMT_IDV_SCENE_UNSAFE"\);.*\n +if \(!word \|\| strcmp\(word, "([^"]+)"\)\) return ', body)
            self.assertEqual(word[1], KEY)
            self.assertNotRegex(body[:word.start()], "alloc|make_shared|dispatch|switch")

    def test_these_tests_notice_a_lock_that_is_gone(self):
        for name, change in (("whole", (LOCK, "false")), ("frame", ("    if (locked()) return refuse();", "    if (false) return refuse();"))):
            with self.subTest(name):
                log, state, work = self.run_with(self.build(name, change), CONTROL=self.wishes, SCENE_OFFER=31)
                self.assertNotEqual(state, NOTHING)
                self.assertNotIn("threads=0", work)

    def test_what_works_before_a_switch_asks_the_lock(self):
        added = [l for l in (RENDERER / "scene-base.patch").read_text().splitlines() if l.startswith("+") and not l.startswith("+++")]
        self.assertIn("!SceneSwitches::locked()", next(l for l in added if "depthTrace.contact && device->depthTrace.flow &&" in l))
        # The generations only count for an effect that is on, and the camera of a package goes by its own rule as before.
        self.assertTrue(any("const bool wanted = scene.now.characters();" in l for l in added))
        for call in ("epoch.begin(", "epoch.look("):
            self.assertIn("if (wanted) ", next(l for l in added if call in l))
        removed = [l for l in (RENDERER / "scene-base.patch").read_text().splitlines() if l.startswith("-") and not l.startswith("---")]
        for old in ("std::array<uint64_t, 4> scenes", "const bool other = std::exchange(seen, frame)+30 < frame;"):
            self.assertFalse(any(old in l for l in removed), old)


if __name__ == "__main__":
    unittest.main()
