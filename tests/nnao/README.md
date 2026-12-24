# Faster NNAO

The NNAO in `scripts/identityv/render/Live.metal` against the shipped one it replaced, which `Shipped.metal` keeps as the baseline. The same network and samples in 60 to 70% of the time. How it was ported: [task 002](../../tasks/002-neural-occlusion-handoff.md).

```sh
tests/nnao/run.sh          # accuracy, about 5 seconds
tests/nnao/run.sh --time   # and GPU time, on an idle machine
```

Needs Swift and `build/identityv-graphics/` with `nnao_extras.zip` and the two Anime4K files, as the graphics build does. No Wine, no DXMT build, no network. The weights are made on the spot and stay under ignored `build/`. They have no confirmed right to be redistributed, so never commit `ao.bin` or `LiveWeights.metal`.

## Expected result

Mean difference from the average of all sixteen sampling phases, on a 0–255 scale.

| Frame | Shipped | Faster |
|---|---:|---:|
| 60 | 0.488 | 0.562 |
| 240 | 0.407 | 0.478 |
| 420 | 0.345 | 0.418 |
| 540 | 0.271 | 0.321 |
| **Median GPU time, M5** | **1.52 ms** | **0.93 ms** |
| **Median GPU time, M3 Pro** | **1.34 ms** | **0.93 ms** |

The errors were the same to three digits on both.

## Why it is faster

The cost is scattered texture reads. 16-bit arithmetic alone saved 6%.

1. The foreground reference is found once in a 1x1 pass, not at every pixel.
2. The sixteen neighbours come from a geometry texture of half the size. Each uses its texel's own position, so snapping adds no false slope.
3. No geometry pass at full size: the network rebuilds its own surface from depth.
4. Normal, distance and occlusion share one RGBA16F texture, so the 5x5 filter reads one texture. It follows the plane through the pixel, which also removes most of the horizontal bands on the ground.

A half-size network was faster (0.66 ms) but less accurate (0.70 on frame 240).

## Files

| File | Content |
|---|---|
| `Shipped.metal` | The three passes the faster NNAO replaced, renamed `shipped_*`. The four new ones are in `Live.metal` |
| `Reference.metal` | The slow average the errors are measured against |
| `main.swift`, `Gpu.swift`, `Frames.swift` | The comparison |
| `frames/`, `frames.py` | Depth of benchmark frames 60, 240, 420 and 540, without loss at 24 bits, and how they were packed |
