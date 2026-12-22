"""Stage an optional external occlusion package into one private runtime, or take it out again.

package.py PACKAGE RUNTIME [--private]   check the folder and copy it with a flat index
package.py --remove RUNTIME              back to NNAO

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

PLACE = Path("share/finewine/idv-occlusion")
VARIABLE = "DXMT_IDV_OCCLUSION"  # The launcher passes DXMT_ entries on and fills in the root.
FILES = ("passes.metallib", "weights.bin")
FORMATS = {"R16Float"}


def refuse(reason):
    raise ValueError(reason)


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
    """The flat form of a checked manifest. PackageIndex.hpp has the layout."""
    if manifest["format"] != 1:
        refuse("Unknown package format")
    names = [b["name"] for b in manifest["buffers"]]
    if not 1 <= len(names) <= 32 or len(set(names)) != len(names) or "weights" in names:
        refuse("The buffer list is odd")
    maps = manifest["textures"]
    if len(maps) != 1 or maps[0]["name"] != "factor" or maps[0]["format"] not in FORMATS:
        refuse("Expected one factor map in a known format")
    if not 1 <= len(manifest["passes"]) <= 64:
        refuse("The pass list is odd")
    version = manifest["version"]
    if not re.fullmatch(r"[0-9]+(\.[0-9]+)*", version) or len(version) > 15:
        refuse("The version is odd")
    buffers = {n: i for i, n in enumerate([*names, "weights"])}
    textures = {"depth": 0, "factor": 1}
    grid = manifest["grid"]
    raw = struct.pack("<4sI16s4I", b"IDVO", 1, version.encode(), len(manifest["passes"]), len(names), len(files[FILES[0]]), len(files[FILES[1]]))
    raw += struct.pack("<2Q", *(checksum(files[f]) for f in FILES))
    raw += struct.pack("<4I", number(grid["cellNumerator"], 1, 1 << 16, "The cell"), number(grid["cellDenominator"], 1, 1 << 16, "The cell"),
                       number(grid["multiple"], 1, 64, "The grid"), number(grid["minimum"], 32, 4096, "The grid"))
    raw += struct.pack("<4f", *rising(manifest["fade"], 1e6, "The fade"), *rising(manifest["glow"], 1, "The glow"))
    raw += b"".join(map(pack_buffer, manifest["buffers"])) + b"".join(pack_pass(p, buffers, textures) for p in manifest["passes"])
    return raw + struct.pack("<Q", checksum(raw))


def load(package, private, system):
    """Read the package and check everything that can be checked without a GPU."""
    try:
        manifest = json.loads((package / "manifest.json").read_text())
        if type(manifest["format"]) is not int or manifest["format"] != 1:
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
        return index(manifest, files), files, manifest["version"]
    except (OSError, KeyError, TypeError, AttributeError, UnicodeError, json.JSONDecodeError, struct.error) as error:
        raise ValueError(f"The package cannot be read: {error!r}") from error


def runtime_manifest(runtime):
    """Only a private copy of a renderer that knows packages may change."""
    path = runtime / "runtime.json"
    if runtime.is_symlink() or path.is_symlink() or not path.is_file():
        refuse("Expected the folder of a FineWine runtime")
    if any(p.suffix == ".app" for p in runtime.resolve().parents):
        refuse("Refusing to change an application. Stage into a runtime below build")
    data = json.loads(path.read_text())
    if data.get("graphics", {}).get("dxmt", {}).get("occlusionPackage") != "v1":
        refuse("This runtime cannot take a package. Build it with --graphics")
    return path, data


def save(path, data):
    fresh = path.with_name("runtime.json.new")
    fresh.write_text(json.dumps(data, separators=(",", ":")))
    fresh.replace(path)


def stage(package, runtime, private=False, system=None):
    system = system or tuple(int(x) for x in platform.mac_ver()[0].split("."))
    raw, files, version = load(package, private, system)
    path, data = runtime_manifest(runtime)
    place = runtime / PLACE
    place.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=place.parent, prefix=".occlusion.") as work:
        fresh = Path(work) / "new"
        fresh.mkdir()
        for name, content in {"index.bin": raw, **files}.items():
            (fresh / name).write_bytes(content)
        if place.exists():
            place.rename(Path(work) / "old")
        fresh.rename(place)
    data.setdefault("environment", {})[VARIABLE] = "${root}/" + PLACE.as_posix()
    save(path, data)
    return version


def remove(runtime):
    path, data = runtime_manifest(runtime)
    data.get("environment", {}).pop(VARIABLE, None)
    save(path, data)
    if (runtime / PLACE).exists():
        shutil.rmtree(runtime / PLACE)


def main(arguments):
    try:
        if len(arguments) == 2 and arguments[0] == "--remove":
            remove(Path(arguments[1]))
            print("Removed. The runtime uses NNAO.")
        elif len(arguments) == 2 or len(arguments) == 3 and arguments[2] == "--private":
            version = stage(Path(arguments[0]), Path(arguments[1]), len(arguments) == 3)
            print(f"Staged occlusion package {version}. Keep this runtime private.")
        else:
            sys.exit(__doc__)
    except ValueError as error:
        sys.exit(f"Refused: {error}")


if __name__ == "__main__":
    main(sys.argv[1:])
