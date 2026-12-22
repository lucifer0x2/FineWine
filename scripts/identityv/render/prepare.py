"""Import fixed numerical parameters only. Never execute downloaded code."""
import argparse
import hashlib
import io
import math
from pathlib import Path
import re
import struct
import subprocess
import zipfile

REV = "7684e9586f8dcc738af08a1cdceb024cc184f426"
ANIME = f"https://raw.githubusercontent.com/bloc97/Anime4K/{REV}/glsl/Upscale/"
NNAO = "https://theorangeduck.com/media/uploads/other_stuff/nnao_extras.zip"
FILES = {
    "standard": (ANIME + "Anime4K_3DGraphics_Upscale_x2_US.glsl",
                 "ccfd16fa65908fbafe27114cf65ddc043bc746d4086716c2a85e97a283d9fe5e"),
    "aa": (ANIME + "Anime4K_3DGraphics_AA_Upscale_x2_US.glsl",
           "e2de24efdb7dc75e1f48d3fd62c50d24a434b129857237c8d3bd24eba1665d75"),
    "ao": (NNAO, "d6f5892b17ffc30e45b1891a729b319612bba37bb6603db28f5620456c70c6cc"),
}


def checked(root, name, download):
    url, digest = FILES[name]
    path = root / url.split("/")[-1]
    if download and not path.exists():
        data = subprocess.check_output(["/usr/bin/curl", "-q", "-fsS", "--proto", "=https",
                                        "--max-filesize", "65536", "--max-time", "30", url])
    elif path.is_file() and not path.is_symlink() and path.stat().st_size <= 65536:
        data = path.read_bytes()
    else:
        raise SystemExit("Missing local weights. Stage the pinned graphics inputs before building.")
    if hashlib.sha256(data).hexdigest() != digest:
        raise SystemExit(f"Rejected modified {name} data")
    if download and not path.exists():
        with path.open("xb") as out:
            out.write(data)
    return data


def anime(data):
    source = data.decode("ascii")
    rows = re.findall(r"mat4\(([^)]+)\) \* go_(\d)\(([^)]+)\)", source)
    biases = re.findall(r"result \+= vec4\(([^)]+)\)", source)
    expected = [(str(s), (x, y)) for s in (0, 0, 1, 0) for x in (-1, 0, 1) for y in (-1, 0, 1)]
    if [(s, tuple(map(float, xy.split(",")))) for _, s, xy in rows] != expected or len(biases) != 3:
        raise ValueError("Unexpected convolution layout")
    return [float(n) for row in [r[0] for r in rows] + biases for n in row.split(",")]


def filter_sample(image, u, v):
    if len(image) != 4114 or image[:18] != bytes.fromhex("000002000000000000000000200020002008"):
        raise ValueError("Expected 32x32 bottom-up BGRA8 filters")
    x, y = 15*(1+u), 15*(1+v)
    i, j = int(x), int(y)
    def channel(c):
        return sum(image[18 + ((j+b)*32+i+a)*4+c] * (1-abs(x-i-a)) * (1-abs(y-j-b))
                   for a in (0, 1) for b in (0, 1)) / 255
    return [channel(c) for c in (2, 1, 0, 3)]


def occlusion(data):
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        source = archive.read("extras/nnao.fs").decode("ascii")
        images = [archive.read(f"extras/nnao_f{k}.tga") for k in range(4)]
    values = {k: list(map(float, v.split(","))) for k, v in re.findall(
        r"uniform\s+\w+\s+(\w+)\s*=\s*(?:vec4|mat4)\(([^)]+)\);", source)}
    def scalar(key):
        return float(re.search(rf"uniform float\s+{key}\s*=\s*([^;]+);", source)[1])
    # Sixteen deterministic spiral rotations. Fold normalization into each
    # filter and its bias, eliminating four texture fetches per sample.
    packed = []
    for phase in range(16):
        bias = values["b0"].copy()
        for i in range(1, 17):
            t = i / 17
            angle = math.tau * (2.5*t + phase/16)
            u, v = t*math.cos(angle), t*math.sin(angle)
            packed.extend([u, v, 0, 0])
            scale = math.pi * 31**2 * t / 32
            for k, image in enumerate(images):
                for c, weight in enumerate(filter_sample(image, u, v)):
                    value = weight * values[f"F{k}a"][c] + values[f"F{k}b"][c]
                    value *= scale / values["Xstd"][c]
                    bias[k] -= value * values["Xmean"][c]
                    packed.append(value)
        packed.extend(bias)
    for key in ("W1", "W2", "W3", "b1", "b2", "alpha0", "beta0", "alpha1", "beta1", "alpha2", "beta2"):
        packed.extend(values[key])
    packed.extend(scalar(k) for k in ("b3", "alpha3", "beta3", "Ystd"))
    return packed


def prepare(root, destination, download):
    for key in FILES:
        data = checked(root, key, download)
        weights = occlusion(data) if key == "ao" else anime(data)
        size = (16*81 + 18)*4 if key == "ao" else 588
        if len(weights) != size or not all(map(math.isfinite, weights)):
            raise ValueError("Invalid weights")
        if key == "standard":
            (destination / "Anime4K.txt").write_bytes(b"".join(data.splitlines(keepends=True)[:22]))
        (destination / (key + ".bin")).write_bytes(struct.pack(f"<{size}f", *weights))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--prepare", action="store_true")
    args = parser.parse_args()
    prepare(args.source, args.destination, args.prepare)
