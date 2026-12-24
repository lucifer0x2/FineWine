# Identity V-like render benchmark

A Windows x64 D3D11 program that draws the clod from `tests/terrain` inside a small game-like scene, in the frame layout measured from Identity V on the PC client. It runs through FineWine's own Wine, FEX and DXMT, so an effect sees only what it would see in the game: D3D11 calls. The app exposes no motion vectors, material IDs or other private data. It contains no NetEase code or assets. All geometry, textures and shaders are generated here.

## Run

Needs Apple Silicon, an approved local Zig with MinGW, Xcode's clang for the matcher and an ARM64 FineWine Runtime. Nothing is downloaded. Products stay under ignored `build/idvbench/`.

```sh
tests/idvbench/build.sh
tests/idvbench/run.sh /absolute/path/to/Runtime -- bench --monitor 1
tests/idvbench/run.sh /absolute/path/to/Runtime -- view
tests/idvbench/run.sh /absolute/path/to/Runtime --effects nnao,anime3d --split -- bench
python3 -I -B tests/check-idvbench.py   # host only, no Wine
```

| Mode | Result |
|---|---|
| `bench` | Fixed 600-frame timeline, three runs. Writes `results.json` and `frames.csv`. |
| `view` | Same scene, live. Drag to orbit, wheel to zoom, Space pauses, H toggles the HUD, R resets, Escape quits. |
| `capture N` | Frame N as `frame.png` with linear depth in `depth.f32`. `N.5` renders the true in-between frame for Frame Generation. `--lead K` shows the K frames before it first, so that whatever follows the camera or the figures has seen them move. |
| `hold N` | Plays the timeline up to frame N at 60 FPS and rests on it. `--last F` shows F in its place, `--hud-at F` draws the interface of F, `--no-figures` leaves out the characters, but not their shadows. |

`--monitor N` puts the window on another display (0 is the primary). `bench` and `capture` never take the keyboard focus, and prefix setup opens no window. `--pace 60` (default) uses vsync on a 60 Hz display and a timer elsewhere. `--pace free` removes the limit. Other options: `--clod full`, `--size WxH`, `--runs N`, `--no-hud`, `--passes`.

For the [effects for the scene](../../scripts/identityv/README.md#effects-for-the-scene-of-a-game) of the renderer. They are locked, see there: these options change what the benchmark draws, not what the renderer adds. Whoever opens the lock for a run has to know that it can freeze the whole Mac.

| Option | |
|---|---|
| `--no-figures` | Leaves the five figures out of the picture, their shadows stay |
| `--figure-shadows off` | Leaves the figures out of the benchmark's own shadow map, so that those of the renderer can be seen alone |
| `--without N` | Figure N, 0 to 4, is not in the scene at all |
| `--place N X Z` | Figure N stands there instead. May be given for several |
| `--props plain` | What stands still is drawn with a vertex shader that knows no bones, as most games do. The picture is the same. Without it almost nothing can be proven to be scenery |

### Late camera

**These tests can freeze the whole Mac.** They need a runtime built with `--scene`, and end at once unless the caller has opened the lock, see "Locked" in [scripts/identityv/README.md](../../scripts/identityv/README.md#locked). `python3 tests/idvbench/late/late.py RUNTIME off REFERENCE | interface REFERENCE | light | picture | pace | mouse raw | mouse poll | mouse other | mouse off | stops | switch | whole | trouble` tries the renderer's late camera ([scripts/identityv/README.md](../../scripts/identityv/README.md)) and says for each demand whether it is met.

- **picture**: the late picture half a frame after frame N against the true one, at the size of the display. The characters are told from the background by the depth with and without them.
- **off** compares `frame.rgba`, all four channels. `frame.bmp` is for people and says 255 for every alpha.
- **interface**: `--interface light|alpha|read|part|depth|view|window` adds what a program may do with its back buffer ([hud_extra.cpp](src/hud_extra.cpp)), `--interface-from N` only later. The colors have to be those of the reference, and the log has to give the reason why there is no late camera.
- **stops**: the benchmark rests on a frame in the middle of a fast turn. The picture has to go back to that frame within a few refreshes, and then nothing may be drawn.
- **switch** runs a second time with a thread that needs 80 ms for every 20th picture (`DXMT_IDV_LATE_SLOW`), so that frames of the program have to be left out while the layer goes back.
- **light**: a cross that only adds light has to stand still while the scene turns behind it.
- **mouse**: `bench --mouse raw|poll` starts a thread that moves a scripted hand with `SendInput`, 250 times a second. Its place is a function of time ([hand.hpp](src/hand.hpp)), so the camera a picture should show is known. The benchmark reads it once a frame as raw input or as the pointer's place. An unseen window is in front inside Wine, because Wine gives raw input only while some window is.
- **trouble**: `bench --trouble` resizes, drags, minimises, hides and covers its window, and makes another swap chain. `--whole` puts it over the whole display.

The first run of a runtime prepares a clean prefix in `build/idvbench/prefix.*` (about 20 s, 1 GB). A runtime that was built again in the same place gets a new one, because a prefix has its own copy of FEX. Each run works in its own APFS clone under `build/idvbench/run.*`, which is kept. Remove old ones of both by hand.

`--effects` needs the v4 graphics runtime (`scripts/identityv/render/build.sh BASE --graphics`, staged as `build/identityv-graphics/Runtime`) and stops on any other runtime. A run fails unless the renderer's last `IDV Comparison` line reports every effect as requested, `off` included: SUPER with its strength and split, `NNAO=active` or `SSAO=active`, `Anime4K=3d` or `aa`, `Detail=active`, and nothing else on. Anime4K needs `--scale 2x`. External packages are left out, because one in place of NNAO also reports `NNAO=active`. A run at 2x fails too when DXMT made no MetalFX scaler.

## What matches the game, and what is assumed

| Measured from the client | Assumed here |
|---|---|
| D3D11, feature level 11.1 | Forward shading. The client may be deferred. |
| Scene 1663×1043, back buffer 1512×949, output 3024×1898 through MetalFX Spatial 2× | RGBA16F scene color |
| D24_UNORM_S8_UINT, clear 1, LESS_EQUAL, one sample | Pass order, 417–588 draws, about 370,000 triangles |
| About 60 FPS | 55° vertical field of view, taken from the focal factor in `Live.metal` |
| Separate scene texture and depth, composited before the HUD | HUD layout, lighting, fog and depth of field |
| | 1024² D16 shadow map (reported, unconfirmed) |

Frame order: shadow, forward opaque with outlines and sky, SSAO, mist, bloom, depth of field, antialiasing, composite into the back buffer, HUD. The timeline has four shots: idle (0–119), chase (120–359), decode (360–479) and spin (480–599), with cuts at 360 and 480.

The game's CPU load, streaming, network and anti-cheat are not simulated. Use this to compare effects and builds with each other. It does not predict the game's own frame rate.

## Checks

Each run records its real D3D11 state and replays it on the host through the unmodified `SsaoMatch.hpp` and `DepthTrace.hpp` (profile name v3 changed to v4, as `live.patch` does). The replay uses stand-ins for DXMT's types, so it proves the matching rules accept this frame, not that an effect draws correctly. `tests/check-identityv-render.py` checks on the host what `run.sh` accepts as proof of an effect.

## Measurements on 2026-12-22

Apple M5, macOS 27.3, standard ARM64 runtime without the v4 renderer, window on a 144 Hz virtual display, three runs of 600 frames. Median values. The machine was in normal use during the runs, which mostly affects the averages and 1% lows.

| Configuration | Interval ms | Average FPS | 1% low FPS |
|---|---:|---:|---:|
| Uncapped, first | 5.31 | 184.4 | 69.3 |
| Uncapped, last | 5.43 | 170.2 | 51.4 |
| Uncapped, full clod (1,160,339 triangles) | 6.05 | 153.3 | 51.2 |
| Uncapped, MetalFX off (1512×949 output) | 3.55 | 240.0 | 62.7 |
| 60 FPS | 16.67 | 59.95 | 51.0 |

- Compare medians. The same uncapped configuration moved 2% in median and 8% in average FPS between the first and last run, so smaller differences are noise.
- The GPU time at 60 FPS (14.6 ms) is not comparable with the uncapped time (5.3 ms). A likely cause is a lower GPU clock when capped, which was not measured. Compare effect costs with `--pace free`, then confirm the pacing at 60.
- `--passes` reports encoder boundaries on a tile-based GPU. Passes overlap (the shadow pass reads 0.000 ms), so treat it as a rough guide.
- Frame 240 rendered twice in separate prefixes gave identical color and depth files.
- Not measured: Frame Generation, and the same runs on a physical display.

### Effects

Same machine and day, `graphics-detail-v2` runtime, uncapped, virtual display at 60 Hz. One 600-frame run per effect in each of two passes, the second in reverse order. The table averages the two medians, which differed by less than 3%. SUPER at 100% is on in every row but the first. Compare these rows only with each other: the table above used another DXMT build and another refresh rate.

| `--effects` | Interval ms | Cost ms | Average FPS |
|---|---:|---:|---:|
| `off` | 5.56 | | 175 |
| `super` | 5.94 | 0.38 | 168 |
| `detail` | 6.08 | 0.52 | 160 |
| `anime3d` | 6.30 | 0.74 | 147 |
| `nnao` | 7.28 | 1.72 | 132 |
| `nnao,anime3d` | 8.00 | 2.44 | 124 |
| `nnao,anime3d,detail` | 8.06 | 2.50 | 122 |

NNAO was checked on frame 240 against `off`: it darkens 11% of the pixels, in the clod's crevices, at contacts and on the characters, and brightens none. `capture` reads the back buffer before presentation, so SUPER, Detail and Anime4K never appear in `frame.png`. Photograph the window to see them.

### Faster NNAO on the M3 Pro

2026-12-22, Apple M3 Pro, built-in 120 Hz display (`--monitor 0`), the `graphics-detail-v2` runtime before and after [task 002](../../tasks/002-neural-occlusion-handoff.md). On this display `--pace free` still stops at 120 FPS in every configuration, so the interval cannot show an effect's cost. `--passes` can: NNAO is drawn right after the composite and lands in the `post` pass. Medians of three 600-frame runs, in two rounds, the second in reverse order. The rounds differed by at most 0.006 ms.

| Runtime | `off` post ms | `nnao` post ms | NNAO cost ms |
|---|---:|---:|---:|
| Before: three passes | 1.25 | 2.61 | 1.36 |
| After: four passes, `tests/nnao` | 1.25 | 2.16 | 0.91 |

Frame 240 with NNAO, after against before: a mean difference of 0.13 on a 0–255 scale. 0.6% of the pixels differ by more than 2 and 185 pixels by more than 8, mostly at depth edges. The difference has no 4x4 pattern. Both versions darken about 15% of the pixels against `off` and brighten none.
