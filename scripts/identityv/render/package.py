"""Stage optional external packages into one private runtime, or take them out again.

package.py PACKAGE RUNTIME [--private]          check the folder and copy it with a flat index
package.py --remove RUNTIME [occlusion|picture|material]    without a name all

An occlusion package replaces NNAO, a picture package changes the picture before the interface is drawn. A material
package changes it before the shadows, with the camera of the frame.

Reads local files only. Nothing here belongs in source control.
"""
import hashlib
import json
import math
from pathlib import Path
import platform
import re
import shutil
import struct
import sys
import tempfile

KINDS = ("occlusion", "picture", "material")  # The index has the place in this list.
SHARE = Path("share/finewine")
# The launcher passes DXMT_ entries on and fills in the root and the prefix. The settings file lies in the prefix,
# because a file that changes inside the signed application would keep Wine from starting.
CONTROL = "${prefix}/drive_c/idv-effects.txt"
FILES = ("passes.metallib", "weights.bin")
FORMATS = {"R16Float"}


def refuse(reason):
    raise ValueError(reason)


def place(kind):
    return SHARE / f"idv-{kind}"


def variable(kind):
    return f"DXMT_IDV_{kind.upper()}"


def number(value, low, high, what):
    if type(value) is not int or not low <= value <= high:
        refuse(f"{what} is out of range")
    return value


def rising(value, top, what):
    if not isinstance(value, list) or len(value) != 2 or any(type(x) not in (int, float) or not math.isfinite(x) for x in value) or \
            not 0 <= value[0] < value[1] <= top:
        refuse(f"{what} is out of range")
    return value


def checksum(data):
    """FNV-1a, as PackageIndex.hpp calculates it."""
    h = 0xcbf29ce484222325
    for byte in data:
        h = (h ^ byte)*0x100000001b3 & 0xffffffffffffffff
    return h


def slots(entries, names, limit, low, what):
    if not isinstance(entries, list) or len(entries) > limit:
        refuse(f"{what} are too many")
    out = []
    for e in entries:
        if e["name"] not in names:
            refuse(f"{what} name something unknown")
        out += [number(e["index"], low, 30, what), names[e["name"]]]
    return struct.pack("<I", len(entries)) + struct.pack(f"<{2*limit}I", *out, *[0]*(2*limit-len(out)))


def pack_buffer(b):
    if b.get("bytes") is not None:
        return struct.pack("<4I", number(b["bytes"], 1, 1 << 20, "A buffer"), 0, 0, 0)
    return struct.pack("<4I", 0, number(b["scale"], 0, 5, "A scale"), number(b["border"], 0, 16, "A border"), number(b["stride"], 1, 1024, "A stride"))


def real(value, low, high, what):
    if type(value) not in (int, float) or not math.isfinite(value) or not low <= value <= high:
        refuse(f"{what} is out of range")
    return value


def pack_pass(p, buffers, textures):
    if not re.fullmatch(r"[A-Za-z0-9_]{1,31}", p["function"]):
        refuse("A function has an odd name")
    constants = [number(c, -1 << 31, (1 << 31)-1, "A constant") for c in p.get("constants") or []]
    if len(constants) > 8 or len(p["block"]) != 2 or len(p["threads"]) != 3:
        refuse("A pass has a wrong shape")
    block = [number(b, 1, 64, "A block") for b in p["block"]]
    threads = [number(t, 1, 1024, "A thread count") for t in p["threads"]]
    if math.prod(threads) > 1024:
        refuse("A thread count is out of range")
    if p["size"] not in ("one", "grid", "back"):
        refuse("A pass has an unknown size")
    return struct.pack("<32s8I", p["function"].encode(), ("one", "grid", "back").index(p["size"]), number(p["scale"], 0, 5, "A scale"), *block,
                       number(p["layers"], 1, 256, "A layer count"), *threads) + \
        struct.pack("<I8i", len(constants), *constants, *[0]*(8-len(constants))) + \
        slots(p["buffers"], buffers, 6, 2 if constants else 1, "Buffers") + slots(p["textures"], textures, 2, 0, "Textures")


def index(manifest, files):
    """The flat form of a checked manifest and its kind. PackageIndex.hpp has the layout."""
    picture = manifest["format"] == 2  # It changes the picture. Else it makes a factor.
    if manifest["format"] != 1 and not (picture and manifest.get("kind") in KINDS[1:]):
        refuse("Unknown package format")
    kind = manifest["kind"] if picture else KINDS[0]
    names = [b["name"] for b in manifest["buffers"]]
    if not 1 <= len(names) <= 32 or len(set(names)) != len(names) or {"weights", "numbers"} & set(names):
        refuse("The buffer list is odd")
    maps = [(t["name"], t["format"] in FORMATS) for t in manifest["textures"]]
    if maps != ([] if picture else [("factor", True)]):
        refuse("Expected one factor map in a known format, or none for a picture")
    if not 1 <= len(manifest["passes"]) <= 64:
        refuse("The pass list is odd")
    version = manifest["version"]
    if not re.fullmatch(r"[0-9]+(\.[0-9]+)*", version) or len(version) > 15:
        refuse("The version is odd")
    buffers = {n: i for i, n in enumerate([*names, "weights", "numbers"])}
    textures = {"depth": 0, "color": 2} if picture else {"depth": 0, "factor": 1}
    grid = manifest["grid"]
    if picture:
        numbers = [real(n["value"], -1e6, 1e6, "A number") for n in manifest["numbers"]]
        extra = [real(manifest["halvings"], 0, 1e4, "The history"), *(real(manifest["strength"][k], 0, 1, "A strength") for k in ("light", "color"))]
        draw, glow = manifest["draw"], [0, 1]
    else:
        numbers, extra, draw, glow = [], [0, 0, 0], {"buffers": [], "textures": [{"index": 0, "name": "factor"}]}, manifest["glow"]
    if len(numbers) > 64:
        refuse("The numbers are too many")
    raw = struct.pack("<4sI16s6I", b"IDVO", 2, version.encode(), KINDS.index(kind), len(manifest["passes"]), len(names), len(numbers), *(len(files[f]) for f in FILES))
    raw += struct.pack("<2Q", *(checksum(files[f]) for f in FILES))
    raw += struct.pack("<4I", number(grid["cellNumerator"], 1, 1 << 16, "The cell"), number(grid["cellDenominator"], 1, 1 << 16, "The cell"),
                       number(grid["multiple"], 1, 64, "The grid"), number(grid["minimum"], 32, 4096, "The grid"))
    raw += struct.pack("<4f", *rising(manifest["fade"], 1e6, "The fade"), *rising(glow, 1, "The glow")) + struct.pack("<3f", *extra)
    raw += slots(draw["buffers"], buffers, 4, 1, "Buffers") + slots(draw["textures"], {"depth": 0} if picture else textures, 2, 0, "Textures") + bytes(4)
    raw += b"".join(map(pack_buffer, manifest["buffers"])) + b"".join(pack_pass(p, buffers, textures) for p in manifest["passes"])
    raw += struct.pack(f"<{len(numbers)}f", *numbers)
    return raw + struct.pack("<Q", checksum(raw)), kind


def load(package, private, system):
    """Read the package and check everything that can be checked without a GPU."""
    try:
        manifest = json.loads((package / "manifest.json").read_text())
        if type(manifest["format"]) is not int or manifest["format"] not in (1, 2):
            refuse("Unknown package format")
        need = tuple(int(x) for x in manifest["macos"].split("."))
        if need > system:
            refuse(f"The package needs macOS {manifest['macos']}")
        if manifest["use"] != "release" and not private:
            refuse("The package is for private use. Pass --private and give the runtime to nobody")
        if set(manifest["files"]) != set(FILES):
            refuse("The file list is odd")
        files = {}
        for name in FILES:
            path = package / name
            if path.is_symlink() or not path.is_file():
                refuse(f"{name} is missing")
            files[name] = path.read_bytes()
            if hashlib.sha256(files[name]).hexdigest() != manifest["files"][name]["sha256"]:
                refuse(f"{name} has a wrong SHA-256")
        if not files[FILES[0]] or len(files[FILES[0]]) > 1 << 24 or not files[FILES[1]] or len(files[FILES[1]]) > 1 << 26:
            refuse("A file has an odd size")
        raw, kind = index(manifest, files)
        return raw, files, manifest["version"], kind
    except (OSError, KeyError, TypeError, AttributeError, UnicodeError, json.JSONDecodeError, struct.error) as error:
        raise ValueError(f"The package cannot be read: {error!r}") from error


def runtime_manifest(runtime, kind=None):
    """Only a private copy of a renderer that knows packages may change."""
    path = runtime / "runtime.json"
    if runtime.is_symlink() or path.is_symlink() or not path.is_file():
        refuse("Expected the folder of a FineWine runtime")
    if any(p.suffix == ".app" for p in runtime.resolve().parents):
        refuse("Refusing to change an application. Stage into a runtime below build")
    data = json.loads(path.read_text())
    if data.get("graphics", {}).get("dxmt", {}).get("externalPackages") != "v2":
        refuse("This runtime cannot take a package. Build it with --graphics")
    if kind == "material" and data["graphics"]["dxmt"].get("materialPackages") != "v1":
        refuse("This runtime cannot take a material package. Build it again")
    return path, data


def destination(runtime, kind):
    """The folder for a package. A link on the way leads out of this runtime, in a copied one into the original."""
    for part in (place(kind), *place(kind).parents):
        if (runtime / part).is_symlink():
            refuse(f"{part} is a link")
    return runtime / place(kind)


def save(path, data):
    fresh = path.with_name("runtime.json.new")
    fresh.write_text(json.dumps(data, separators=(",", ":")))
    fresh.replace(path)


def stage(package, runtime, private=False, system=None):
    system = system or tuple(int(x) for x in platform.mac_ver()[0].split("."))
    raw, files, version, kind = load(package, private, system)
    path, data = runtime_manifest(runtime, kind)
    folder = destination(runtime, kind)
    folder.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=folder.parent, prefix=".package.") as work:
        fresh = Path(work) / "new"
        fresh.mkdir()
        for name, content in {"index.bin": raw, **files}.items():
            (fresh / name).write_bytes(content)
        if folder.exists():
            folder.rename(Path(work) / "old")
        fresh.rename(folder)
    environment = data.setdefault("environment", {})
    environment[variable(kind)] = "${root}/" + place(kind).as_posix()
    environment["DXMT_IDV_CONTROL"] = CONTROL
    save(path, data)
    return kind, version


def remove(runtime, kinds=KINDS):
    path, data = runtime_manifest(runtime)
    folders = [destination(runtime, kind) for kind in kinds]
    environment = data.get("environment", {})
    for kind in kinds:
        environment.pop(variable(kind), None)
    if not any(variable(kind) in environment for kind in KINDS):
        environment.pop("DXMT_IDV_CONTROL", None)
    save(path, data)
    for folder in folders:
        if folder.exists():
            shutil.rmtree(folder)


def main(arguments):
    try:
        if len(arguments) in (2, 3) and arguments[0] == "--remove" and set(arguments[2:]) <= set(KINDS):
            remove(Path(arguments[1]), arguments[2:] or KINDS)
            print("Removed.")
        elif len(arguments) == 2 or len(arguments) == 3 and arguments[2] == "--private":
            kind, version = stage(Path(arguments[0]), Path(arguments[1]), len(arguments) == 3)
            print(f"Staged {kind} package {version}. Keep this runtime private.")
        else:
            sys.exit(__doc__)
    except ValueError as error:
        sys.exit(f"Refused: {error}")


if __name__ == "__main__":
    main(sys.argv[1:])
