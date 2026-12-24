"""Stage reviewed Git packs only. No checkout and no commands from the trees."""
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
CACHE = ROOT / "build/identityv-inputs/git"
inputs = runpy.run_path(str(HERE / "inputs.py"))
git = inputs["git"]


def cache_tree(url, commit, key):
    target = CACHE / f"{commit}.pack"
    if target.is_symlink():
        raise ValueError(f"Unexpected symlink at {target}")
    print(url, commit, flush=True)
    with tempfile.TemporaryDirectory(dir=CACHE) as temp:
        repo = Path(temp)
        git(repo, "init", "--bare", "-q")
        if target.exists():
            (repo / "shallow").write_text(commit + "\n")
            with target.open("rb") as stream:
                subprocess.run(["/usr/bin/git", "-C", repo, "index-pack", "--fsck-objects",
                                "--stdin"], stdin=stream, check=True)
        else:
            git(repo, "-c", "http.followRedirects=false", "-c", "fetch.unpackLimit=1",
                "fetch", "--quiet", "--depth=1", "--no-tags", "--no-recurse-submodules", url, commit)
            if git(repo, "rev-parse", "FETCH_HEAD") != commit:
                raise ValueError(f"Wrong revision for {url}")
        git(repo, "fsck", "--strict", "--no-dangling", commit)
        if not target.exists():
            pack, = (repo / "objects/pack").glob("*.pack")
            os.link(pack, target)
        return list(inputs["gitlinks"](repo, key, commit))


def main():
    if sys.argv[1:] != ["--approved"] or os.getenv("GIT_ALLOW_PROTOCOL") != "https":
        sys.exit("Use the cache-git entry point only after approving the listed repositories.")
    if any(path.is_symlink() for path in (CACHE, CACHE.parent, CACHE.parent.parent)):
        sys.exit("Refusing a symlinked build cache")
    CACHE.mkdir(parents=True, exist_ok=True)
    for url, key in inputs["sources"](os.environ).values():
        for path, sub_url, sub_pin in cache_tree(url, os.environ[key + "_COMMIT"], key):
            cache_tree(sub_url, sub_pin, None)


if __name__ == "__main__":
    main()
