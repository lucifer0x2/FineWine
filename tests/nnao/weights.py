"""weights.py FOLDER: FOLDER/ao.bin, made by prepare.py, as half4 constants in FOLDER/HalfWeights.metal.

The weights have no confirmed right to be redistributed. Keep the output under the ignored build/.
"""
from pathlib import Path
import struct
import sys

folder = Path(sys.argv[1])
raw = (folder / "ao.bin").read_bytes()
rows = list(struct.iter_unpack("<4f", raw))
if len(rows) != 1314:
    raise SystemExit("Bad parameter count")
with (folder / "HalfWeights.metal").open("w", encoding="ascii") as out:
    print(f"constant half4 idv_ao_half[{len(rows)}] = {{", file=out)
    for row in rows:
        print("half4(" + ",".join(f"{x:.6e}h" for x in row) + "),", file=out)
    print("};", file=out)
