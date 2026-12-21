"""Offline regression checks for the local fork. Run from any directory with Python 3."""
import hashlib
import json
import re
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
GUI = ROOT / "finewine-app"
PATCHER = ROOT / "patcher-app"


class LocalForkTests(unittest.TestCase):
    def test_app_sources(self):
        forbidden = (
            "api.github.com/repos/", "UpdateChecker", "UpdateInstaller", "UpdateModel",
            "RuntimeDownloadsSection", "UsageTelemetry", "lovable.app/api/",
            "github.com/stoicswe/", "io.github.stoicswe.",
        )
        for app in (GUI, PATCHER):
            files = list((app / "Sources").rglob("*.swift"))
            self.assertTrue(files)
            for path in files:
                text = path.read_text()
                if app == GUI:
                    self.assertNotIn("com.apple.quarantine", text, path.name)
                for token in forbidden:
                    with self.subTest(file=path.name, token=token):
                        self.assertFalse(token in text, f"{path.name}: {token}")

    def test_local_only_patcher(self):
        script = (PATCHER / "scripts/build-app.sh").read_text()
        self.assertNotRegex(script, r"\b(?:curl|wget)\b|gh release download")
        self.assertIn("payload modules not found", script)

    def test_release_jobs_are_manual(self):
        for name in ("release", "beta", "nightly", "support"):
            text = (ROOT / f".github/workflows/{name}.yml").read_text()
            trigger = text.split("\non:\n", 1)[1].split("\n\n", 1)[0]
            self.assertEqual(re.findall(r"^  ([a-z_]+):", trigger, re.M), ["workflow_dispatch"])

    def test_bundle_and_shortcuts(self):
        build = (GUI / "scripts/build-app.sh").read_text()
        self.assertIn('BUNDLE_ID="io.github.lucifer0x2.FineWine"', build)
        self.assertIn("<string>finewine-local</string>", build)
        core = GUI / "Sources/FineWineCore"
        self.assertIn('scheme = "finewine-local"', (core / "Launch/LaunchURL.swift").read_text())
        self.assertNotIn("/Applications/FineWine.app", (core / "Steam/SteamPlay.swift").read_text())

    def test_license_catalog(self):
        lock = (ROOT / "finewine-sources.lock").read_bytes()
        catalog = json.loads((GUI / "Sources/FineWineCore/Licenses/licenses.json").read_text())
        self.assertEqual(catalog["lockSHA256"], hashlib.sha256(lock).hexdigest())
        self.assertEqual(catalog["projects"][0]["homepage"], "https://github.com/lucifer0x2/FineWine")


if __name__ == "__main__":
    unittest.main()
