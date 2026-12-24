"""Validate a candidate without launching Wine or installing the bundle."""
import json
from pathlib import Path
import os
import subprocess
import sys

REQUIRED = (
    "bin/wine", "bin/wineserver", "lib/wine/aarch64-unix/winemetal.so",
    "lib/wine/aarch64-windows/xtajit.dll", "lib/wine/aarch64-windows/xtajit64.dll",
    "lib/kosmickrisp/libvulkan_kosmickrisp.dylib", "lib/libgnutls.30.dylib",
    "lib/libfreetype.6.dylib", "lib/libSDL2-2.0.0.dylib",
    *(f"lib/wine/aarch64-windows/{dll}.dll"
      for dll in ("d3d9", "opengl32", "mf", "mfplat", "evr", "winemetal")),
    *(f"lib/dxmt/{arch}-windows/{module}.dll"
      for arch in ("aarch64", "i386") for module in ("d3d11", "dxgi")),
    *(f"lib/wine/aarch64-unix/{module}.so"
      for module in ("winemac", "winecoreaudio", "winevulkan", "win32u")),
)
EXCLUDED = {"steam-bridge", "vkd3d-proton", "mtld3d", "gldirect", "dxvk", "gstreamer-1.0",
            "nvngx.dll", "nvapi64.dll", "finewine-presence", "libmoltenvk.dylib", "lsteamclient.dll"}


def layout(root, pins):
    root = root.resolve(strict=True)
    for file in root.rglob("*"):
        if file.is_symlink() and not file.resolve(strict=True).is_relative_to(root):
            raise ValueError(f"External runtime symlink: {file}")
        if file.name.lower() in EXCLUDED or file.name.lower().startswith(
                ("libgst", "libavcodec.", "wine-mono-", "libavformat.")):
            raise ValueError(f"Unexpected component: {file}")
    for rel in REQUIRED:
        path = root / rel
        if not path.is_file() or path.stat().st_size == 0:
            raise ValueError(f"Missing {rel}")
    manifest = json.loads((root / "runtime.json").read_text())
    if manifest["architecture"] != "arm64" or set(manifest["graphics"]) != {"dxmt", "vulkan-kosmickrisp"}:
        raise ValueError("Invalid architecture or graphics selection")
    for name, folder in (("dxmt", "lib/dxmt"), ("vulkan-kosmickrisp", "lib/kosmickrisp")):
        if manifest["graphics"][name]["dllPath"] != folder:
            raise ValueError(f"Unexpected path for {name}")
    components = manifest["components"]
    for item, key in (("wine", "WINE"), ("fex", "FEX"), ("dxmt", "DXMT"), ("kosmickrisp", "MESA")):
        if components[item]["commit"] != pins[key + "_COMMIT"]:
            raise ValueError(f"Incorrect commit for {item}")
    for item in ("nettle", "gmp", "tasn1"):
        if not any(p.is_file() and p.stat().st_size for p in root.glob(f"lib/lib{item}.*.dylib")):
            raise ValueError(f"Missing {item}")
    for item in ("gnutls", "freetype", "nettle", "gmp", "tasn1", "sdl2"):
        prefix = "" if item == "sdl2" else "IDV_"
        if components[item]["version"] != pins[prefix + item.upper() + "_VERSION"]:
            raise ValueError(f"Incorrect version for {item}")


def check_load_commands(output):
    """Inspect macOS install names and search paths, including weak links."""
    for line in output.splitlines():
        fields = line.strip().split(" ", 1)
        if fields[0] not in ("name", "path") or len(fields) != 2:
            continue
        path = fields[1].rsplit(" (offset ", 1)[0]
        if path.startswith("/") and not path.startswith(("/usr/lib/", "/System/Library/")):
            raise ValueError(f"Non-system absolute load path: {path}")
        if Path(path).name.lower().startswith(("libavcodec.", "libavformat.", "libavutil.", "libgst")):
            raise ValueError(f"Unexpected host media library: {path}")


def verify(root):
    layout(root, os.environ)
    native = []
    for folder in ("bin", "lib"):
        for path in (root / folder).rglob("*"):
            if path.is_symlink() or not path.is_file():
                continue
            with path.open("rb") as stream:
                if stream.read(4) in (b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe", b"\xca\xfe\xba\xbf"):
                    native.append(path)
    for start in range(0, len(native), 32):
        commands = subprocess.check_output(["/usr/bin/otool", "-l", *native[start:start+32]], text=True)
        check_load_commands(commands)
    print(f"Checked load commands of {len(native)} native files")
    for rel in REQUIRED[:2]:
        if not os.access(root / rel, os.X_OK):
            raise ValueError(f"Not executable: {rel}")
    for rel in (name for name in REQUIRED if name.startswith("bin/") or name.endswith((".so", ".dylib"))):
        binary = (root / rel).resolve(strict=True)
        if subprocess.check_output(["/usr/bin/lipo", "-archs", binary], text=True).strip() != "arm64":
            raise ValueError(f"Expected native ARM64 for {rel}")
        subprocess.run(["/usr/bin/codesign", "--verify", "--strict", binary], check=True)
    print("Verified the Identity V candidate layout, manifest and selected signatures.")


if __name__ == "__main__":
    verify(Path(sys.argv[1]))
