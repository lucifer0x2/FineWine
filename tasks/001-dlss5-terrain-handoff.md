# Task 001 — Standalone 3D terrain and DLSS 5 feasibility

Assigned 2026-12-21. This commit delivers the handoff. The demo still needs implementation.

## Start on another Mac

Use the owner's FineWine fork on `research/dlss5-terrain`, based on `feature/identityv-locked-runtime` at `6ddd8fe`. No other checkout, game, private build tree or model is required to start. In a fresh directory with Git, Python 3 and local Apple development tools, run the following.

```sh
git clone --single-branch --branch research/dlss5-terrain https://github.com/lucifer0x2/FineWine.git FineWine-terrain
cd FineWine-terrain
git status --short --branch
cat AGENTS.md tasks/001-dlss5-terrain-handoff.md
uname -m
sw_vers -productVersion
xcrun --find swiftc
xcrun --sdk macosx --show-sdk-version
python3 -I tests/check-local-fork.py
```

Open a fresh coding session in that checkout and ask it to implement this handoff. Work in English and reply to the user in Vietnamese. Record the actual chip, GPU core count, memory, OS and toolchain. Use a logged-in desktop for visible tests. If Metal or a GUI session is unavailable, run the independent checks and record what is blocked.

## Goal and authority

Build a small, repeatable test of how neural rendering changes the lighting and material detail of a moving 3D scene. Use an original procedural clod of soil with irregular edges, surface ridges, pebbles, a damp patch, a ground plane and a directional light. Keep it independent of Identity V and all other games.

Implement and test in this fork only. Use native Apple Silicon tools, ARM64 Wine and FEX for any Windows test. Follow [AGENTS.md](../AGENTS.md). Preserve existing work, live prefixes, runtime selection, app bundles, locked profiles and source pins. No Rosetta, upstream imports, game assets, game launch, system configuration changes, releases or deployment. Publication of this handoff does not authorize publishing binaries or model data.

## What is known

- A prior native M3 Pro smoke test completed six MetalFX Temporal dispatches at 1280×720 → 1920×1080 with flat colors, constant depth and zero motion. Center-pixel readback passed. Real geometry, motion quality, Wine interop, neural inference and sustained frame times remain open.
- [DLSS 5 neural rendering](https://www.nvidia.com/en-gb/geforce/news/dlss-5-3d-guided-neural-rendering/) changes lighting and material appearance. FineWine's DXMT NGX bridge maps D3D11 Super Resolution to MetalFX Temporal. Record these as separate features. Neither successful NGX initialization nor MetalFX output proves that a neural rendering model ran.
- [The existing NGX test](../tests/runtime/dlss-metalfx.c) checks initialization and capabilities only. [The runtime test script](../scripts/test-finewine-runtime.sh) shows the x64 build and opt-in environment. Read the relevant section without running the entire suite. The [minimal profile](../scripts/identityv/README.md) deliberately excludes both `nvngx.dll` and `nvapi64.dll`. Leave the profile and verifier intact.

## Implementation order

1. **Native baseline.** Start under `tests/terrain/` with a standalone Swift/Metal executable and local shaders. Use a fixed seed, indexed mesh, perspective camera, depth testing and material shading. Include a repeatable orbit, a still view, a camera cut and a moving light. A fixed timestep and frame selector must reproduce identical scene states. Generate everything locally. Keep the launcher out of the render loop.
2. **Compare scalers.** At 1920×1080 output, compare native resolution, bilinear, MetalFX Spatial and MetalFX Temporal. Use 1280×720 input for all scaled modes. Keep framing, material, exposure and frame index fixed across modes. Supply depth, motion from current and previous transforms, and subpixel jitter for temporal mode. Document vector direction, units and depth convention. Reset history on cuts, resize and mode changes. Rebuild history before capturing a selected frame. Show labels after processing.
3. **Exercise FineWine.** If a compatible local runtime and Windows compiler are available, build a small x64 D3D11 guest using [window presentation](../tests/runtime/d3d11-window.c) and [shader examples](../tests/runtime/bench-d3d11.c). Share the mesh, camera sequence and scene parameters with the native reference. Use a fresh disposable prefix and explicit runtime path. Run the guest separately from policy checks. Confirm actual DXMT rendering and readback. With a shim-equipped runtime, test `DXMT_ENABLE_NVEXT=1` in the disposable process only. Verify repeated feature evaluation and temporal output before claiming SR success. Check for double scaling. If the runtime lacks shims, retain the D3D11 baseline and report SR unavailable.
4. **Evaluate neural rendering.** Save synchronized scene color before UI, depth, motion and camera metadata for a short deterministic sequence. Start offline with an authorized small NR model. Compare NR off/on at equal resolution before combining it with any scaler. Record model revision, backend, processing size and actual inference evidence. Inspect lighting consistency, rock silhouettes, texture drift and ghosting on disocclusion. Only try live processing if quality and time measurements warrant it.

[MLX-DLSS](https://github.com/iamwavecut/MLX-DLSS/blob/e6e030caabe5f023bf367dd8328718f7ef8fcf3e/docs/embedding.md) is a research lead for offline inference. Its M2 Max timings cannot predict this machine's performance. No external project or weights were approved for installation here. Before using an uncertain source, identify it, explain the need and unresolved risks, then wait for the owner's approval under the fork policy. Use only permitted model data. Keep any weights outside Git. Continue independent stages without them. Report NR as unavailable if it cannot run.

## Outputs and acceptance

- Provide source, tests, a short README and one documented local command to build and open the native scene from a clean checkout. Include a deterministic offscreen test command and a separate optional FineWine command. State prerequisites and show how to exit. Keep all generated output under an ignored `build/terrain/` subdirectory.
- Verify deterministic mesh generation, finite normals, valid indices, nonuniform color and depth, near-zero unjittered motion at rest and correct reprojection during the orbit. Verify history reset after the cut. Check GPU completion and pixel readback. Unsupported modes must be clearly labeled and must never silently substitute another renderer.
- Export matched stills and a short orbit sequence locally. Compare the same frames for fine edges, damp highlights, visible trails and flicker. Record actual input and output sizes and the active backend. Keep native, guest, scaler and NR outcomes separate.
- Exclude shader compilation and warmup. Measure three identical runs per available mode. Report median and p99 frame time, sample count, stalls over 33.3 ms and GPU time where available. Separate offline inference time from displayed FPS. At 60 Hz the total frame budget is 16.67 ms. Do not count repeated frames as new results.
- Run `python3 -I tests/check-local-fork.py` and `git diff --check` before delivery. Record commands, observed results, missing prerequisites and the recommendation in `tests/terrain/README.md`. Keep raw logs, frames, binaries, model data and machine-specific paths private. Mark incomplete stages explicitly. Close the demo and leave the user's normal runtime and prefixes unchanged.
