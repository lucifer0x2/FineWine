"""Emit private Metal constants from this build's already verified data."""
from pathlib import Path
import struct
import sys

root = Path(sys.argv[1])
with (root / "LiveWeights.metal").open("x", encoding="ascii") as out:
    for key, rows in [("standard", 147), ("aa", 147), ("ao", 1314)]:
        raw = (root / f"{key}.bin").read_bytes()
        if len(raw) != rows*16:
            raise ValueError("Bad parameter count")
        print(f"constant float4 idv_{key}_params[{rows}] = {{", file=out)
        for row in struct.iter_unpack("<4f", raw):
            print("float4(" + ",".join(f"{x:.9e}f" for x in row) + "),", file=out)
        print("};", file=out)
