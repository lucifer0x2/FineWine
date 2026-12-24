"""Write the 16-byte request that ComparisonControl maps from the disposable prefix."""
import struct
import sys

FLAGS = {"nnao": 2, "ssao": 2 | 128, "anime3d": 4, "animeaa": 8, "detail": 64}


def request(names, strength, split):
    """Encode version 4, effect flags, strength and mode as in render/Comparison.hpp."""
    if not 1 <= strength <= 100:
        raise ValueError("Strength must be 1 to 100")
    names = [name for name in names.split(",") if name]
    if names == ["off"]:
        return 4 << 24
    if names == ["super"]:
        names = []
    if set(names) - set(FLAGS) or {"nnao", "ssao"} <= set(names) or {"anime3d", "animeaa"} <= set(names):
        raise ValueError("Unknown or conflicting effects")
    flags = int(split)
    for name in names:
        flags |= FLAGS[name]
    return 4 << 24 | flags << 16 | strength << 8 | 2


if __name__ == "__main__":
    with open(sys.argv[1], "xb") as control:
        control.write(struct.pack("<IIQ", request(sys.argv[2], int(sys.argv[3]), sys.argv[4] == "1"), 0, 0))
