"""Acquire pinned inputs in a fresh stage. Never invoke code from a checkout."""
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent

# The MinGW and DXMT builds do not need Linux tests, profiler tools or NVAPI.
# Only these exact gitlinks may be populated. Never run submodule update.
SUBMODULES = {
    "FEX": {
        "External/fmt": "fmtlib/fmt.git",
        "External/range-v3": "ericniebler/range-v3.git",
        "External/rpmalloc": "FEX-Emu/rpmalloc.git",
        "External/unordered_dense": "martinus/unordered_dense.git",
        "External/xxhash": "Cyan4973/xxHash.git",
        "Source/Common/cpp-optparse": "Sonicadvance1/cpp-optparse",
    },
    "DXMT": {"include/native/directx": "misyltoad/mingw-directx-headers"},
}


def sources(pins):
    github = "https://github.com/"
    return {
        "finewine-runtime-src": ("https://gitlab.winehq.org/wine/wine.git", "WINE"),
        "fex-src": (github + "FEX-Emu/FEX.git", "FEX"),
        "dxmt-src": (github + "3Shain/dxmt.git", "DXMT"),
        "llvm-input": (github + "llvm/llvm-project.git", "DXMT_LLVM"),
        **{"kosmickrisp-deps-src/" + folder: (pins[key + "_GIT"], key)
           for folder, key in [("mesa", "MESA"), ("spirv-headers", "MESA_SPIRV_HEADERS"),
                               ("spirv-tools", "MESA_SPIRV_TOOLS"),
                               ("spirv-llvm-translator", "MESA_SPIRV_LLVM_TRANSLATOR")]},
    }


def archives(pins):
    release = pins["MINGW_VERSION"]
    ft = pins["IDV_FREETYPE_VERSION"]
    return {
        "MINGW": ("https://github.com/mstorsjo/llvm-mingw/releases/download/"
                  f"{release}/llvm-mingw-{release}-ucrt-macos-universal.tar.xz"),
        "SDL2": f"https://www.libsdl.org/release/SDL2-{pins['SDL2_VERSION']}.tar.gz",
        "IDV_GMP": f"https://ftp.gnu.org/gnu/gmp/gmp-{pins['IDV_GMP_VERSION']}.tar.xz",
        "IDV_NETTLE": f"https://ftp.gnu.org/gnu/nettle/nettle-{pins['IDV_NETTLE_VERSION']}.tar.gz",
        "IDV_GNUTLS": ("https://www.gnupg.org/ftp/gcrypt/gnutls/v3.8/"
                       f"gnutls-{pins['IDV_GNUTLS_VERSION']}.tar.xz"),
        "IDV_TASN1": f"https://ftp.gnu.org/gnu/libtasn1/libtasn1-{pins['IDV_TASN1_VERSION']}.tar.gz",
        "IDV_FREETYPE": f"https://download-mirror.savannah.gnu.org/releases/freetype/freetype-{ft}.tar.xz",
    }


def check_file(path, expected):
    with path.open("rb") as stream:
        actual = hashlib.file_digest(stream, "sha256").hexdigest()
    if path.is_symlink() or actual != expected:
        raise ValueError(f"SHA-256 mismatch for {path.name}")


def git(folder, *arguments):
    return subprocess.check_output(
        ["/usr/bin/git", "-c", "core.hooksPath=/dev/null", "-c", "fetch.fsckObjects=true",
         "-C", folder, *arguments], text=True).strip()


def checkout(folder, url, commit, cache):
    if not re.fullmatch("[0-9a-f]{40}", commit) or not url.startswith("https://"):
        raise ValueError(f"Unpinned input {folder}")
    folder.mkdir(parents=True, exist_ok=True)
    if folder.is_symlink() or any(folder.iterdir()):
        raise ValueError(f"Expected empty directory {folder}")
    git(folder, "init", "-q")
    pack = cache / (commit + ".pack")
    if cache.is_symlink() or pack.is_symlink() or not pack.is_file():
        raise ValueError(f"Missing local Git pack for {url} at {commit}")
    # Never import cached config, hooks, refs, indexes, working files or gitlinks.
    (folder / ".git/shallow").write_text(commit + "\n")
    with pack.open("rb") as stream:
        subprocess.run(["/usr/bin/git", "-C", folder, "index-pack", "--fsck-objects", "--stdin"],
                       stdin=stream, check=True)
    git(folder, "fsck", "--strict", "--no-dangling", commit)
    git(folder, "checkout", "--detach", "-q", commit)
    if git(folder, "rev-parse", "HEAD") != commit:
        raise ValueError(f"Unexpected revision of {folder}")
    if git(folder, "status", "--porcelain", "--ignore-submodules=none"):
        raise ValueError(f"Modified checkout {folder}")


def gitlinks(folder, key, revision="HEAD"):
    for path, repo in SUBMODULES.get(key, {}).items():
        row = git(folder, "ls-tree", revision, "--", path)
        match = re.fullmatch(r"160000 commit ([0-9a-f]{40})\t" + re.escape(path), row)
        if not match:
            raise ValueError(f"Missing gitlink for {path}")
        yield path, "https://github.com/" + repo, match[1]


def stage_cached(work, pins, cache):
    if cache.is_symlink() or not cache.is_dir():
        raise ValueError("Expected the verified build/identityv-inputs cache")
    folder = work / "archives"
    folder.mkdir()
    with (folder / "SOURCES.txt").open("x") as manifest:
        for key, url in archives(pins).items():
            path = folder / url.rsplit("/", 1)[1]
            digest = pins[key + "_SHA256"]
            original = cache / path.name
            check_file(original, digest)
            shutil.copyfile(original, path)
            check_file(path, digest)
            print(digest, url, file=manifest)
            print("Verified", path.name)
    wheels = work / "wheels"
    wheels.mkdir()
    for row in (HERE / "mesa-requirements.txt").read_text().splitlines():
        if row.startswith("#"):
            continue
        spec, digest = row.split(" --hash=sha256:")
        name, version = spec.lower().split("==")
        matches = list(cache.glob(f"{name}-{version}-*.whl"))
        if len(matches) != 1:
            raise ValueError(f"Expected exactly one approved wheel for {spec}")
        src = matches[0]
        check_file(src, digest)
        shutil.copyfile(src, wheels / src.name)
        check_file(wheels / src.name, digest)
        print("Verified", src.name)


def acquire(work, pins):
    stage_cached(work, pins, work.parent / "identityv-inputs")
    for name, (url, key) in sources(pins).items():
        commit = pins[key + "_COMMIT"]
        print(name, url, commit, flush=True)
        cache = work.parent / "identityv-inputs/git"
        checkout(work / name, url, commit, cache)
        for path, source, pin in gitlinks(work / name, key):
            print(path, source, pin, flush=True)
            checkout(work / name / path, source, pin, cache)
        if git(work / name, "status", "--porcelain", "--ignore-submodules=none"):
            raise ValueError(f"Parent tree mismatch for {name}")


if __name__ == "__main__":
    if os.getenv("IDV_PROFILE") != "minimal" or os.getenv("GIT_ALLOW_PROTOCOL") != "none":
        sys.exit("Use scripts/build-finewine.sh identityv build")
    acquire(Path.cwd(), os.environ)
