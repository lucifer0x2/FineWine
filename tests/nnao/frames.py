"""frames.py IN.f32 OUT.depth: pack a depth.f32 of `idvbench capture N` without loss at 24 bits.

Each value is stored as its difference from left + up - upper left, which is zero on a plane,
split into three byte planes and deflated.
"""
import array
import sys
import zlib

W, H, NEAR, FAR = 1663, 1043, .3, 120.
z = array.array("f", open(sys.argv[1], "rb").read())
if len(z) != W*H:
    raise SystemExit("Expected a 1663x1043 depth file")
d = [0xffffff if v >= FAR*.999 else round(FAR/(FAR-NEAR)*(1-NEAR/v)*0xffffff) for v in z]
planes = [bytearray(W*H) for _ in range(3)]
for i, v in enumerate(d):
    left, up = d[i-1] if i % W else 0, d[i-W] if i >= W else 0
    guess = left+up-d[i-W-1] if i % W and i >= W else left if i % W else up
    e = (v-guess+0x800000 & 0xffffff)-0x800000 # the reader works modulo 2^24 too
    e = e << 1 ^ e >> 63
    for k in range(3):
        planes[k][i] = e >> 8*k & 255
squeeze = zlib.compressobj(9, zlib.DEFLATED, -15)
open(sys.argv[2], "wb").write(squeeze.compress(b"".join(planes)) + squeeze.flush())
