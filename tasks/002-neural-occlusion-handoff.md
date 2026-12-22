# Task 002 · Put the faster NNAO into DXMT

State on 2026-12-22, branch `research/faster-nnao`. To be continued on the MacBook Pro. Read [AGENTS.md](../AGENTS.md) first. Reply in Vietnamese, write files in English.

**Goal.** NNAO costs 1.52 ms a frame on the M5 and 1.34 ms on the M3 Pro. A version that takes 0.93 ms on either and looks the same exists and is measured, but only in an offline test. Put it into the game's renderer.

**Status.** Steps 1 to 4 were done on the MacBook Pro on 2026-12-22, with Zig 0.17.1 installed there for the benchmark. NNAO went from 1.36 to 0.91 ms in the benchmark's `post` pass ([measurement](../tests/idvbench/README.md#faster-nnao-on-the-m3-pro)).

**Where it stood.** Steps 1 and 2 need nothing but this repository and `build/identityv-graphics/`, which the Pro already has. Step 3 needs the user's approval. Step 4 needs the other Mac.

| | MacBook Pro, M3 Pro | MacBook Air, M5 |
|---|---|---|
| Can do | Steps 1 to 3. The only Mac that can build DXMT | Step 4. The only Mac with Zig, which the benchmark needs |
| Connection | Cannot reach the Air | Can reach the Pro by SSH |

## Step 1 · Check the starting point

```sh
git fetch origin && git switch research/faster-nnao && git pull --ff-only
ls tests/nnao        # must exist, otherwise the pull did not arrive
tests/nnao/run.sh
```

Four lines must match the table in [tests/nnao/README.md](../tests/nnao/README.md). This was tried on the Pro from a clean copy of the branch and matched to three digits. If they do not, stop and find out why. If it reports a missing file, `build/identityv-graphics/` lacks `nnao_extras.zip`. Ask before downloading anything.

## Step 2 · Port it

The new passes were in `tests/nnao/FastOcclusion.metal` and are now in [Live.metal](../scripts/identityv/render/Live.metal). All under `scripts/identityv/render/`:

1. **`embed.py`**: for `ao`, also write the weights as `constant half4 idv_ao_half[1314]`. `tests/nnao/weights.py` shows the format.
2. **`Live.metal`**: replace `idv_geometry`, `idv_occlusion` and `idv_nnao` with the four new passes and their helpers. Keep `idvPosition`, `idvDerivative` and `idvCamera`. **Name the last pass `idv_nnao`**, not `idv_fast_nnao`: `SsaoMatch.hpp` line 28 builds the blending pipeline by that name and `build.sh` looks for it in the DLL.
3. **`tests/nnao/`**: the comparison takes the old passes from `Live.metal`. Move them to `tests/nnao/Shipped.metal` under new names in the same change, or the test loses its baseline.
4. **`Live.hpp`**, `LiveGraphics::shade`:

| Pass | Target | Fragment textures |
|---|---|---|
| `idv_fast_reference` | 1×1, R32Float | 0 depth |
| `idv_fast_geometry` | (w+1)/2 × (h+1)/2, RGBA16Float | 0 depth, 1 reference |
| `idv_fast_occlusion` | w × h, RGBA16Float | 0 depth, 1 reference, 2 geometry |
| `idv_nnao` | the color target, as today | 0 the packed texture |

   - `w` and `h` are `data.settings[2]` and `[3]`. The last two passes need `settings` as fragment bytes at index 0. Today only the last one gets them.
   - Every pass that reads depth waits for the fences, as `idv_geometry` does today. That is now the first three. The last pass still waits before it touches the color, and it alone updates the fences.
   - Keep the split view, the strength, the fallback when a pipeline or texture is missing, and the classic SSAO path.

DXMT's Metal wrapper has no command to give a texture to the vertex stage. The passes avoid it. Do not move the reference into a vertex shader, though that also works offline.

Then run, and compare the numbers again:

```sh
tests/nnao/run.sh
python3 -I -B tests/check-identityv-render.py
python3 -I -B tests/check-identityv-build.py
python3 -I -B tests/check-local-fork.py
```

## Step 3 · Build DXMT

**Not approved yet. Ask the user first.** On the Pro, `build/idv.DfKBtpQB` is the completed base:

```sh
bash scripts/identityv/render/build.sh "$PWD/build/idv.DfKBtpQB" --graphics
```

It works in a new `build/idv-render.XXXXXXXX`, builds offline and prints the path of the new runtime. It leaves the installed app, its wineserver and the existing runtimes alone. So should you: do not replace `build/identityv-graphics/Runtime` and do not install the result.

Then stop and report the path to the user. The Pro cannot test it.

## Step 4 · Test on the Air

The user starts this on the Air. `PRO` is the address of the Pro, `BUILD` the folder from step 3 with its full path.

```sh
mkdir -p build/nnao && cp -cR build/identityv-graphics/Runtime build/nnao/Runtime
rsync -rlc "PRO:BUILD/Runtime/" build/nnao/Runtime/    # by content: only 3 of 2,330 files differed last time
R=$PWD/build/nnao/Runtime
tests/idvbench/run.sh "$R" --effects nnao -- capture 240 --monitor 1
tests/idvbench/run.sh "$R" --effects off -- bench --pace free --monitor 1
tests/idvbench/run.sh "$R" --effects nnao -- bench --pace free --monitor 1
```

- `run.sh` fails by itself when NNAO never became active.
- Compare the picture with the same frame from the old runtime. Differences should be small and without a pattern.
- Before: `off` 5.56 ms, `nnao` 7.28 ms, so 1.72 ms for NNAO ([benchmark README](../tests/idvbench/README.md#effects)). Expect about 0.6 ms less. Run `off` and `nnao` with both runtimes on the same day, because the machine's speed changes.

Done when the picture holds, the cost is measured, and the README table has the new row.

## Rules from the user

- No pictures in the chat. Give a file link.
- Never use `pkill` or `killall`. Verify a PID, then stop only that one.
- Commit and push only when asked, as `Lucifer Dev`, with no AI attribution. This repository is public.
- Never commit the NNAO weights, in any form.
- Ask before using an uncertain third-party source or downloading anything.
