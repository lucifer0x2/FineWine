"""Emit private Metal constants from this build's already verified data."""
from pathlib import Path
import struct
import sys


def emit(out, name, kind, rows, form):
    print(f"constant {kind}4 {name}[{len(rows)}] = {{", file=out)
    for row in rows:
        print(f"{kind}4(" + ",".join(format(x, form) + kind[0] for x in row) + "),", file=out)
    print("};", file=out)


root = Path(sys.argv[1])
with (root / "LiveWeights.metal").open("x", encoding="ascii") as out:
    for key, count in [("standard", 147), ("aa", 147), ("ao", 1314)]:
        raw = (root / f"{key}.bin").read_bytes()
        if len(raw) != count*16:
            raise ValueError("Bad parameter count")
        rows = list(struct.iter_unpack("<4f", raw))
        emit(out, f"idv_{key}_params", "float", rows, ".9e")
        if key == "ao":  # The faster NNAO in Live.metal reads them as 16-bit.
            emit(out, "idv_ao_half", "half", rows, ".6e")
