# Terrain rendering experiment

Run from the fork root on Apple Silicon with macOS 13+, local Apple Swift tools and a Metal device. The window needs a logged-in desktop. Shaders compile locally. All products, captures and disposable guest directories stay under ignored `build/terrain/`.

```sh
tests/terrain/run.sh             # build and open
tests/terrain/run.sh cpu         # mesh only, no GPU required
tests/terrain/run.sh test        # deterministic offscreen checks
tests/terrain/run.sh export      # checks, stills, orbit, cut and comparison
tests/terrain/run.sh frame 55    # replay 0...55 and save only 55
tests/terrain/run.sh pair        # matched OFF, ON and SUPER stills plus Compare.html
tests/terrain/run.sh bench       # three runs per available mode
tests/terrain/run.sh bench-super # three SUPER runs per available mode
tests/terrain/run.sh smoke       # show five modes and quit
tests/terrain/run.sh drag        # measure presentation and camera updates during synthetic drags
tests/terrain/run.sh breeze      # export a 4 s stationary-camera Cinematic MP4
```

### Interactive viewer

The viewer starts in native mode with **Graphics Enhancement ON**, a stationary camera and animated wind. The controls sit above the Metal drawable and stay out of captures.

| Control | Action |
|---|---|
| Drag | Rotate the view around the clod. Manual rotation stops auto-orbit. |
| Shift-drag or right-drag | Move the terrain in the frame. |
| Wheel, two-finger scroll or pinch | Zoom with focus tracking the orbit target. |
| Reset view, R or double-click | Restore the initial pose. |
| Pause or Space | Freeze wind and orbit. Camera controls still work. |
| Graphics | Choose OFF, ON or SUPER. Changes hold the current instant. Pause for extended inspection. |
| G | Switch between ON and OFF. From SUPER, switch to OFF. |
| S | Switch between ON and SUPER. From OFF, switch to SUPER. |
| W | Start or stop a continuous horizontal orbit. |
| 1–5 | Select native, bilinear, MetalFX Spatial, MetalFX Temporal or Cinematic. |
| Q, Escape or close | Exit. |

All three levels share the same mesh, camera, wind, lighting direction and selected scaler. ON adds leaf veins and translucency, canopy lighting, moss, depth-based contact occlusion and local color bounce, short screen-space reflections on wet soil, shadowed mist and an ACES-style filmic fit. Screen-space samples cannot see hidden or offscreen surfaces. The sky and leaf scattering are procedural approximations. All effects run as local Metal shaders before scaling. No AI model is involved. These controls and enhancements are confined to this viewer. No runtime hook or game modification is installed.

SUPER uses a separately compiled material and lens variant. It adds distance-dependent shadow softness, canopy-filtered mist, leaf transmission based on estimated thickness, procedural dew, finer petal and moss shading, GGX highlights on damp soil and an 80-tap lens with a wider foreground focus band. Dew and distant trees are shading effects and do not change geometry. OFF and ON keep their original shader path. Both variants compile before rendering.

The bottom-right counter shows displayed FPS and mean presentation interval in milliseconds. It uses the last second of distinct, nonzero Metal drawable presentation times, updates at most four times a second and resets when switching graphics or render mode. Pausing displays “Paused”. The viewer requests 60 Hz. It writes the final pass directly to the drawable, submits at most two GPU frames at once and leaves AppKit free to process mouse input. If both slots are busy the next draw uses the latest pose. Offscreen tests still wait for completion and use a separate output texture.

The title identifies the active mode. Unsupported modes report unavailability. The drawable stays at 1920×1080. Resizing, switching graphics or changing modes resets temporal history. During live drags the previous camera matrix drives reprojection. The `pair` command saves fixed 4-sample comparisons at frame 30 in `build/terrain/`. Open `build/terrain/Compare.html` locally and drag the divider for a matched ON versus SUPER comparison. Keep the PNGs beside the page.

## Reproduction

The seed is 0x5eed. In the scripted offscreen sequence at 60 simulation steps/s, 0–23 are still, 24–239 orbit with a moving sun, and 120 cuts to another angle. Two traveling waves bend grass, seed heads, wood sorrel, ferns and wildflowers with fixed roots. The same deformation drives shadows and motion vectors. The depth-tested mesh includes 24,500 soil grains, roots and a damp patch. Metal uses a 4096² directional shadow map, two-sided leaf shading, screen-space contact shading and a depth-aware 48-tap lens filter before scaling in ON. Each input uses the same unjittered perspective camera and unit exposure. Scaled modes render 1280×720. Native and Cinematic render 1920×1080. Cinematic averages four rotated subpixel samples at the same instant and reuses the shadow pass. All return 1920×1080 sRGB PNGs before UI.

Export writes frame 15, 48–59 and 119–121 in each mode directory. Native also writes tightly packed little-endian linear RGBA16F, forward Depth32F (near 0, far 1) and RG16F motion, top row first. Motion is previous minus current in input pixels, +X right and +Y down, without jitter. MetalFX scales both axes by 1. Temporal sampling uses a 16-step Halton cycle. JSON records sample offsets, opposite projected displacement as Temporal jitter, column-major matrices, eye, wind, light and history state. Cuts, new modes, resizes, loops and discontinuities invalidate history. Selected frames rebuild from zero.

## Measurements on 2026-12-21

Apple M5, 10 GPU cores, 24 GB, macOS 27.3 arm64, Apple Swift 6.4.2 and macOS SDK 27.2. CPU and GPU checks passed with 751,191 vertices and 1,160,341 triangles. Color and depth varied. Sampled rest motion stayed below 0.00004 px and orbit reprojection residual below 0.020 px. Above ground the test removes the projected wind component and checks for nonzero bending separately. Replaying the cut after a different history gave zero mean byte difference. Frame 55 matched the sequence byte for byte in all modes. The visible smoke run closed after 150 submissions. The smoke test exercised window drag events, graphics selections, zoom, pause and reset in all modes. OFF, ON and SUPER had identical depth, camera and wind. Switching back to ON and OFF reproduced the original pixels exactly. The Cinematic mean absolute green-channel difference was 20.46/255 in the wide view and 18.82/255 in the close view.

### Interactive drag measurements

Keep the viewer visible for `tests/terrain/run.sh drag`. A local timer requests 120 mouse events per second at the view's mouse handlers along a sinusoidal orbit. Each trial discards the first second and records three seconds of presentation timestamps. Poses count consecutive changes in the displayed yaw including the initial pose. The last complete run on the M5 gave the following results.

| Mode | Graphics | Presented frames | Poses | FPS | p99 interval (ms) | Intervals over 25 ms |
|---|---|---:|---:|---:|---:|---:|
| Native | ON | 180 | 180 | 60.00 | 16.67 | 0 |
| Native | SUPER | 180 | 180 | 60.00 | 16.67 | 0 |
| MetalFX Temporal | SUPER | 180 | 180 | 60.00 | 16.67 | 0 |
| Cinematic | ON | 106 | 106 | 35.59 | 33.34 | 72 |
| Cinematic | SUPER | 61 | 61 | 20.45 | 66.67 | 60 |

Two earlier runs reproduced the first three rows. An instrumented synchronous baseline showed 180 displayed frames but only 173 camera poses during a native SUPER drag. That baseline later timed out during the mode test. These short synthetic trials measure displayed frames and pose updates. Physical input latency, background load and sustained performance can vary.

### Offscreen measurements

Each cell is median/p99 in ms. Each run measures 216 moving frames (24–239), excluding compilation and 24 warmup frames. Native wall time includes encoding and waiting for GPU completion offscreen. GPU times use command buffer timestamps. In the original OFF/ON benchmark, Cinematic stalled over 33.3 ms on 64, 76 and 66 frames respectively. Every other Metal run had zero stalls. Only Cinematic exceeded the 16.67 ms budget for 60 Hz at the median. These short runs do not measure displayed FPS or sustained thermal performance.

| Mode | Wall 1 | Wall 2 | Wall 3 | GPU 1 | GPU 2 | GPU 3 |
|---|---|---|---|---|---|---|
| Metal native OFF | 5.652/7.469 | 5.647/7.486 | 5.640/6.588 | 5.414/7.024 | 5.407/7.255 | 5.406/6.360 |
| Metal native ON | 8.851/9.912 | 8.138/9.866 | 9.078/12.383 | 8.608/9.695 | 7.903/9.629 | 8.851/12.131 |
| Metal bilinear ON | 6.103/9.538 | 5.755/7.853 | 5.719/7.586 | 5.879/9.262 | 5.532/7.619 | 5.502/7.414 |
| MetalFX Spatial ON | 6.190/8.180 | 6.171/8.131 | 6.258/8.042 | 5.938/7.935 | 5.920/7.920 | 6.020/7.811 |
| MetalFX Temporal ON | 7.500/9.189 | 7.887/11.036 | 7.637/9.119 | 7.252/8.944 | 7.546/10.496 | 7.378/8.827 |
| Cinematic 4× ON | 31.082/36.546 | 31.680/36.714 | 31.983/37.060 | 30.754/36.273 | 31.402/36.421 | 31.681/36.790 |

### SUPER measurements

The same 216-frame protocol and units apply. Only Cinematic exceeded 33.3 ms, on all 216 frames in each run. Native medians stayed below 16.67 ms while p99 exceeded that budget. MetalFX Temporal offers more headroom during interaction. Use Cinematic for stills.

| Mode | Wall 1 | Wall 2 | Wall 3 | GPU 1 | GPU 2 | GPU 3 |
|---|---|---|---|---|---|---|
| Metal native | 15.292/19.274 | 15.313/19.333 | 14.589/17.200 | 15.057/19.052 | 15.055/19.072 | 14.308/16.981 |
| Metal bilinear | 8.840/11.625 | 8.929/12.426 | 8.979/10.428 | 8.656/11.369 | 8.696/12.190 | 8.740/10.189 |
| MetalFX Spatial | 8.797/13.016 | 8.101/9.565 | 8.092/9.577 | 8.524/12.784 | 7.825/9.310 | 7.827/9.305 |
| MetalFX Temporal | 9.095/10.657 | 9.926/13.741 | 10.432/13.589 | 8.849/10.393 | 9.688/13.481 | 10.192/13.313 |
| Cinematic 4× | 52.696/64.719 | 45.512/65.180 | 47.789/65.334 | 52.408/64.430 | 45.187/64.920 | 47.446/65.043 |

The mean absolute green-channel difference between ON and SUPER was 16.06/255 in the wide view and 12.42/255 in the close view with Cinematic. This measures image change, not perceived quality. Local WebKit checks verified the divider and decoded both camera pairs at 1920×1080.

### Scaler comparison with Graphics ON

At frame 55, Spatial accentuated ridge outlines and grain. Temporal softened small glints in the damp area and smoothed pebble silhouettes. No long trail was apparent on the sampled edges. Bilinear lost fine detail. Mean absolute luma errors against native (0–255) follow. Edges have a native neighbor difference above 24. Delta compares successive frame differences, a proxy sensitive to both flicker and motion.

| Mode | Still edges | Orbit | Orbit edges | Delta |
|---|---|---|---|---|
| Bilinear | 19.48 | 2.52 | 18.67 | 3.79 |
| Spatial | 21.76 | 3.51 | 21.02 | 5.23 |
| Temporal | 15.79 | 2.70 | 19.26 | 3.90 |
| Cinematic | 12.72 | 1.46 | 12.23 | 2.34 |

## Separate FineWine test

Use an approved local ARM64 Zig with MinGW and an explicit copy of an ARM64 FineWine runtime containing FEX and DXMT. This command opens the x64 D3D11 window in a fresh prefix and stops its server on exit. Keep it separate from policy checks.

```sh
tests/terrain/guest.sh "$PWD/build/terrain/local/FineWine.app/Contents/Resources/Runtime"
```

The guest reads the Swift mesh, camera and lighting constants. Its simpler HLSL shares the wind but omits the shadow map, contact shading and lens pass. It uses a 1920×1080 back buffer with automatic MetalFX scaling disabled. The window compositor can resize the preview. The guest checks a full staging readback at frame 15. Timed frames include a one-pixel synchronization and Present(0). The workloads differ from native.

Local Zig 0.17.1 built the x64 PE. The copied FineWine 12.0-rc1 runtime passed signature verification and a file digest comparison against the owner’s build. The guest presented on Apple M5 through ARM64 Wine, FEX and DXMT. The DXMT D3D11 log reported feature level 11.0 and no automatic spatial upscaling. Readback showed the same planted clod and damp area. DXMT also logged an unknown interface query. Presentation timings varied and all three wall p99s exceeded 16.67 ms.

| Guest | Run 1 | Run 2 | Run 3 |
|---|---|---|---|
| Wall median/p99 ms | 16.547/18.306 | 16.624/17.784 | 1.861/18.484 |
| D3D11 timestamp median/p99 ms | 2.347/7.846 | 1.573/2.587 | 1.479/5.853 |
| Samples / stalls over 33.3 ms | 216 / 0 | 216 / 0 | 216 / 0 |

Guest SR unavailable. This runtime omits both nvngx.dll and nvapi64.dll. No NGX evaluation was attempted. The demo closed and the temporary test prefixes were removed.

## Neural rendering

Unavailable. No authorized model or weights were provided. No revision, backend, inference size, inference timing or NR quality result exists. MetalFX scaling and the DXMT NGX Super Resolution bridge cannot establish DLSS 5 neural rendering. Prefer native for interactive use and Cinematic for offline clips. Use the synchronized native buffers for an equal-resolution offline comparison with an approved model before considering live inference or combining it with scaling.

Offline repository checks passed with `python3 -I tests/check-local-fork.py` and `git diff --check`.
