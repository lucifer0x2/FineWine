# Identity V ARM64 runtime

The Identity V launcher starts Wine directly. Its dedicated profile builds an isolated runtime candidate and leaves any installed application, prefixes and client data untouched. Treat this profile as experimental until the client and launcher pass live checks.

## Entry points

Run from the root of the local FineWine fork.

```sh
python3 -I -B tests/check-local-fork.py
python3 -I -B tests/check-identityv-build.py
python3 -I -B tests/check-identityv-render.py
python3 -I -B tests/check-identityv-package.py
python3 -I -B tests/check-identityv-timing.py
python3 -I -B tests/check-identityv-camera.py
python3 -I -B tests/check-identityv-pipelines.py
/bin/bash scripts/build-finewine.sh identityv check
```

These commands work offline. The host check requires [Xcode 26.6](https://developer.apple.com/documentation/xcode-release-notes/xcode-26_6-release-notes) build 17F113, macOS SDK 26.5 build 25F70 and the Apple Metal Toolchain component 17F109. Install the component through Xcode settings. The check looks for the mounted system asset 17.6.109.0 and runs both Metal and AIR-LLD to require version 32023.883. A private xcrun adapter routes DXMT's two Metal commands to those binaries. It leaves the system developer directory unchanged.

Homebrew must have the active arm64_tahoe kegs from [host.lock](host.lock) and matching cached bottles. The check verifies the bottle digests and keg paths. It cannot attest to every file after Homebrew relocates it.

Review the sources in [inputs.py](inputs.py) before granting approval. Only after approval, stage the archives and wheels and use the first command below to cache the Git objects. The second command builds exclusively from local inputs.

```sh
/bin/bash scripts/build-finewine.sh identityv cache-git --approved
/bin/bash scripts/build-finewine.sh identityv build
```

The general-purpose `all` and `runtime` targets use a different dependency set. Keep them separate from Identity V.

## Optional DXMT renderer for Identity V

The [render build](render/build.sh) uses this fork alone. The standard runtime build and the FineWine application stay independent of this profile. Set `base` to a completed, trusted `build/idv.XXXXXXXX` directory with its compile log, DXMT source, private tools and verified runtime. The script copies DXMT to a fresh `build/idv-render.XXXXXXXX` directory, applies the local patches and compiles offline. It replaces only the ARM64X D3D11 DLL in a private copy, updates the manifest and checks the resulting runtime.

For `--graphics` and `--timing`, place the two reviewed Anime4K GLSL files and `nnao_extras.zip` under `build/identityv-graphics/`. The [importer](render/prepare.py) lists the exact filenames and SHA-256 pins. Only an explicit `--prepare` on the importer can acquire missing inputs. Review sources and obtain approval before acquisition. The runtime builder never downloads inputs. It imports numbers from verified data and embeds them in the Metal library. The Anime4K MIT notice is in `Runtime/share/finewine/Anime4K.txt`. The NNAO extras have no confirmed redistribution license. Keep weights, private builds and the packaged app local.

```sh
bash scripts/identityv/render/build.sh "$base" --graphics
# Set runtime to the printed absolute path. Stage a first build without overwriting another one.
staged=build/identityv-graphics/Runtime
test ! -e "$staged" && test ! -L "$staged" && cp -cR "${runtime:?Set the printed Runtime path}" "$staged"
```

The IdentityV launcher packages this staged copy or an explicit `IDV_GRAPHICS_RUNTIME`. It selects `IDV_NATIVE_RENDER=v4` and owns the request in the 16-byte `C:\idv-render-v4.bin` file. [ComparisonControl](render/Comparison.hpp) reads it and reports the effective settings. A missing control leaves the effects off. SUPER and Detail operate on the finished picture. Anime4K requires compatible 2× spatial scaling. SSAO and NNAO share [game-specific depth matching](render/SsaoMatch.hpp) and skip unmatched frames. Test new games separately.

### Optional external packages

A `--graphics` runtime can take three packages from outside this repository. An occlusion package replaces NNAO: depth goes in, a factor for every pixel comes out, and a last step applies it. A picture package reads color and depth and changes the picture after the shadows and before the interface. A material package does the same before the shadows, and gets the camera of the frame too. Each is a folder with a compiled Metal library, a file of 16-bit numbers and a `manifest.json` that lists buffers and passes. They are data. Nothing in this fork contains, builds or downloads one.

```sh
python3 -I -B scripts/identityv/render/package.py /path/to/package "$runtime"          # stage or replace
python3 -I -B scripts/identityv/render/package.py --remove "$runtime" [occlusion|picture|material]
```

[package.py](render/package.py) checks the format, the macOS version, both SHA-256 values and the range of every number. It copies the files into `share/finewine/idv-occlusion`, `idv-picture` or `idv-material` of that private runtime together with a flat index, and names them in `runtime.json`, which the launcher passes on. It refuses applications, other profiles, packages for private use without `--private`, and a runtime in which the way to that folder is a link, because it may lead into the runtime this one was copied from. [PackageIndex.hpp](render/PackageIndex.hpp) checks sizes, ranges and a sum of every file again inside the renderer. [Effects.hpp](render/Effects.hpp) loads in the background and [Package.hpp](render/Package.hpp) runs the passes.

The NNAO switch and its strength control the occlusion package. The other two run whenever SUPER is on and the depth matches, also without a shadow method. Strength scales them too, and the split view leaves the left half alone. The order in a frame is material, occlusion or NNAO, picture, SUPER, and any of them may be missing. Without a package, while it loads, or after any refusal the frame looks as before, and the log receives one line with the reason. The status in the launcher knows only NNAO.

A picture package needs the depth of every frame. After a gap of more than half a second it rises over 0.3 s, after a shorter one it goes on at full strength. While a package runs, the log counts the frames, at most every ten seconds and only when frames were missed or that changed:

```
IDV match: 600 frames in 10.0 s, 596 with depth, longest gap 3, first reason: two depth buffers
```

The reason is that of the first missed frame. Menus and loading screens have no depth. Gaps during play would show as flashes. [MatchLog.hpp](render/MatchLog.hpp) has all reasons.

More settings lie in `idv-effects.txt` on the prefix's C: drive. The renderer reads it again every second while the game runs. Without the file, or for a missing or odd value, the defaults hold:

```
picture = on          # or off
light = 80            # 0 to 100, change of brightness
color = 50            # 0 to 100, change of color
split = off           # on leaves the left half alone
occlusion = package   # or nnao, to compare them
material = on         # or off
relief = 70           # 0 to 100, change of light by the shape of a surface
tone = 60             # 0 to 100, change of its tones
```

The file is not in the runtime on purpose. The launcher verifies the signature of the application before it starts Wine, and a file that changes inside would break it. Keep a runtime with a package private.

### Material packages and the camera

A material package lays its pattern out in the world, so it needs the camera of the very frame it changes. The game's camera is found in the constant buffers and proven on depth, as described below. The package gets it after the 64 bytes that a picture package gets, in the layout of [SceneView.hpp](render/SceneView.hpp). `DXMT_IDV_METRE` in the runtime's `environment` says how many units of the game are one metre, 10 without it.

On a frame without a camera that may be used, the package is left out, and it comes in again over 0.3 s. A cut is no such frame. Without `DXMT_IDV_MATERIAL` and `DXMT_IDV_CAMERA` nothing of the camera code runs. A refused package ends it too.

[CameraFinder.hpp](render/CameraFinder.hpp) looks at the constant buffers that the vertex stage sees in the draws that write the scene's depth, as the CPU wrote them. Where the game replaces a part of one, [CameraTrace.hpp](render/CameraTrace.hpp) keeps a copy with that part, until the buffer gets new contents. It knows matrices by their numbers: rows or columns, one matrix or projection and view, their inverses, or the matrix of an object together with its world matrix. The one that most draws share is the camera. It remembers where that was, reads it again every frame and searches anew when it is gone. Matrices of objects are compared within one frame and then forgotten. What cannot be the scene's camera is not considered:

- another width to height than the picture,
- depth that runs against the depth test of the scene,
- a matrix that shares memory with a plain projection, which means that it was read at a wrong offset.

[CameraCheck.hpp](render/CameraCheck.hpp) then keeps the depth of 96x54 points, moves them by the camera to each of the next eight frames and compares their distance with the depth there. Three controls get the same treatment: no motion, the motion of one frame earlier, and a pixel beside. The result comes back some frames later, no frame waits for it. [CameraTrust.hpp](render/CameraTrust.hpp) has the rule:

- **Usable** after sixteen checked frames in which the camera moved the picture and was four times better than no motion and than a pixel beside. A camera that has not moved since the search is never used, because any constant matrix fits a picture that stands still.
- **Certain** after four rounds of eight frames in favor. Only rounds in which the motion changed have a vote. They tell the camera from the matrix of the frame before, which fits as long as the motion is steady. Two rounds against, and it is out until the rounds in favor outweigh them.
- Another choice that is right on six frames where the present one is off takes its place and starts from nothing.
- Two rounds in a row that end no better than the controls end the trust, fifteen start a new search. So do thirty frames without a scene, because after a loading screen the same place in memory may mean something else.

Every frame is checked until the camera is certain, one in eight while nothing moves, then one in sixteen until the first doubt.

### Camera log

`DXMT_IDV_CAMERA=v1` in the runtime's `environment` writes what the search and the check find into the log, with or without a package. Without a package the picture stays the same. It logs the camera and never the matrix or the place of an object.

```
IDV camera choice 0: combined at b3+320 of 432 columns, in 192 of 192 draws, near 0.1 far 500, FOV 45.00, aspect 1.778
IDV camera usable: combined at b3+320 of 432 columns, in 192 of 192 draws, ...
IDV camera f=1234 eye 40.1 2.2 -70.3 forward 0.1 -0.2 -0.97 up ... FOV 45.000 near 0.1 far 500 jitter 0.00 0.00 px, 127 of 127 draws, certain
IDV camera check, moving, 270 frames, points move 13.4 px, at most 40.0. Median error and share within 1%: found 0.004% 98.8%, no motion 0.53% 74.5%, one frame late 0.056% 96.9%, a pixel off 0.079% 98.4%. Hidden ...
```

- The place reads as slot, offset in bytes, size of the buffer and layout. Several choices mean that several matrices look like the camera. The check picks one and says so.
- Read only the lines with `moving`. A right camera has a far smaller error than all three controls. A camera that is only as good as `one frame late` is that of the frame before.
- `Hidden` is the share of points behind something nearer, for the first three cases. They count in no error.
- `not found` lists the buffers, and how many draws had a perspective matrix of their own. If all are different, there is no shared camera to read.
- Not seen: buffers filled by the GPU or by a copy from another buffer, matrices in other resources than constant buffers, and deferred contexts.
- `DXMT_IDV_CAMERA=every` logs the camera of every frame and every check, for tests with a known camera.

### Patches of the renderer

[build.sh](render/build.sh) applies them in this order. The effects and logs are described in the sections of this file. The others are corrections and savings that do not depend on a game, and each one explains itself in its head. The division patch of the shaders is `0022` in [patches/dxmt](../../patches/README.md) and comes with the base build. Their tests are in [tests/runtime](../../tests/runtime), draw offscreen and print `ok` or `FAILED`.

| Patch | Purpose | Test |
| --- | --- | --- |
| `presenter` | Sharpening of the finished picture | `check-identityv-render.py` |
| `depth`, `flow` | Finds the depth of the scene for the effects, and its log. Not with `--super` | |
| `comparison` | SUPER, and the picture split for comparison. Not with `--depth` | |
| `ssao` | SSAO and NNAO on the depth that was found. From here on only `--ssao`, `--graphics` and `--timing` | |
| `live` | Anime4K, Detail and packages, switched while the game runs. From here on only `--graphics` and `--timing` | `check-identityv-package.py` |
| `camera` | Finds the camera of the game for material packages, and its log | `check-identityv-camera.py` |
| `pipelines` | Pipeline log | `check-identityv-pipelines.py` |
| `cached-dynamic` | Dynamic buffers and textures without write-combined memory, which is slow for the ordered stores of FEX | `tests/perf`, `draws` |
| `index-key` | An ordinary pipeline is not built again for another index format | |
| `worker-growth` | More threads build pipelines when many wait | `d3d11-pipelines.c` |
| `worker-exit` | The end of these threads cannot miss one | |
| `index-draws` | An indexed draw does not use a geometry or tessellation pipeline made without indices | `d3d11-pipeline-cases.c` |
| `output-key` | Two stream output layouts no longer share a pipeline | `d3d11-pipeline-cases.c` |
| `release-order` | A device that goes away waits for the GPU and for the threads that build its pipelines, but never on a thread of a queue or while the process ends | `d3d11-pipeline-cases.c`, `d3d11-last-reference.c` |
| `failed-pipelines` | A draw or dispatch whose pipeline Metal refused is left out, instead of running with the pipeline of another | `d3d11-pipeline-cases.c` |
| `depth-readers` | A shader or copy that reads a depth buffer sees a clear before it, and none after it | `d3d11-depth-passes.c` |
| `pass-merge` | Passes join across a depth clear and a read-only depth view, unless a shader samples the depth buffer | `d3d11-passes.c` |
| `typeless-compression` | Typeless render targets keep Metal's lossless compression until a view needs another format | `d3d11-typeless-views.c` |
| `resolve-order` | A resolve does not overtake a copy into its target | `d3d11-pass-order.c` |
| `uav-order` | The next draw sees what a shader wrote through a UAV or by stream output, and no earlier one does | `d3d11-pass-order.c` |
| `initializer-retry` | The content of new textures is not lost when many are made at once | `d3d11-texture-init.c` |
| `pipeline-inputs` | Depth switched on without a pixel shader, and the sample count of draws without targets, make a new pipeline | `d3d11-pipeline-cases.c`, `d3d11-no-targets.c` |
| `pass-size` | Draws without targets reach to the end of their viewport | `d3d11-no-targets.c` |
| `timing` | Frame times in the log, only with `--timing` | `check-identityv-timing.py` |

Known weaknesses that are older and still there:

- If Metal has no memory left for an upload, the initializer keeps the empty block and the resource stays without its content.
- An indirect draw with a geometry or tessellation shader whose pipeline Metal refused is left out, but its arguments are still converted.
- A program that releases its last reference to a device in the `DllMain` of a library that `FreeLibrary` unloads can hang, because the threads of the device need the loader to end.
- Draws that depend on each other through a UAV that stays bound are ordered within a tile only.

### Pipeline log

`DXMT_IDV_PIPELINES=trace` in the runtime's `environment` says what it costs when something is drawn for the first time. Without it nothing changes. It logs times and the first digits of shader sums. [PipelineTally.hpp](render/PipelineTally.hpp) has the rules.

```
IDV pipelines: waited 38.9 ms for tessellation vshs_c2e7146b+ds_d0568075+ps_7fa0f695, needed 0.1 ms before: 2 new shaders, 0 from the database, ..., state 34.6
IDV pipelines: frame of 64 ms, waits in it 10
IDV pipelines: in 10.0 s 97 built, ... 82 waits, 1290.1 ms, longest 72.0, 58 over 4 ms; 194 shaders, 0 from the database, ...; states 2190.3 ms, 97 compiled by Metal, 0 of them with known shaders, waits for those 0.0 ms; ...
```

- A wait is an encoding thread standing still for a pipeline. Every device has one, and each wait counts with its own length. The waits in a frame are the time in which any of them stood still, counted once. Waits over 4 ms and frames over 50 ms with a wait in them get a line, everything else is in the sums every ten seconds.
- `in the queue` is the time before a worker took a task. A pipeline can queue twice, the second time when its shaders are ready.
- `from the database` are shaders translated in an earlier session. `compiled by Metal` are pipeline states that took over 5 ms. From Metal's own cache one takes 2 ms at most.
- `with known shaders` are those that Metal compiled although every shader was in the database: a known shader in a new state, or a function that Metal's cache has lost. That happens after an update of macOS, and when two processes of one name run at once. The second one writes `functions1.*` beside `functions.*`, and a later start does not read it.

[d3d11-pipelines.c](../../tests/runtime/d3d11-pipelines.c) makes up to 1600 distinct pipelines for such measurements.

Omit the option for the original v1 presenter. The `--depth`, `--super`, `--flow`, `--ssao` and `--timing` builds are separate diagnostic or comparison profiles. Only `--graphics` produces the graphics-detail-v2 runtime for the main launcher. Test with the launcher's disposable graphics guest before deploying a new candidate.

## Input and build boundaries

- [finewine-sources.lock](../../finewine-sources.lock) is checked against the reviewed digest in [sources-lock.sh](../lib/sources-lock.sh). Conflicting environment pins, shortened commits, alternate lock paths, warning-only mode and external Wine trees fail. Tool installation is separate. No automatic dependency upgrade is performed.
- Each build starts in a fresh private directory under `build/idv.XXXXXXXX`. Stage seven archives and four wheels under `build/identityv-inputs`. The build rechecks each SHA-256 before and after copying.
- [cache-git.py](cache-git.py) stages eight Git trees and seven exact gitlinks over HTTPS. FEX uses fmtlib/fmt, ericniebler/range-v3, FEX-Emu/rpmalloc, martinus/unordered_dense, Cyan4973/xxHash and Sonicadvance1/cpp-optparse. DXMT uses misyltoad/mingw-directx-headers. It never follows nested submodules or branches. The offline phase recreates indexes from the local packs, runs strict Git object checks, verifies the selected commits and checks for modified files.
- [mesa-requirements.txt](mesa-requirements.txt) fixes CPython 3.15 ARM64 wheels and pure Python wheels by version and SHA-256. The installer accepts no source distributions or dependency resolution. Staging and offline installation use the same hashed requirements.
- The separate [sandbox profile](build.sb) denies network access during compilation and restricts writes to the private build tree and device sinks. It limits reads from home and mounted volumes outside the checkout. The OS, local build tools and checkout remain trusted. This is a process sandbox with shared host services, not a virtual machine.
- The output includes the source, host and Python lock files under `finewine-runtime/share/finewine`. Keep `inputs.log` and `compile.log` with the build. Local changes to patches or scripts also affect the output. Pin changes require reviewing the source, updating affected inventories and their hashes, refreshing both lock digests in the shell loader and license catalog, then rerunning tests. Never refresh a digest solely to silence a check.

## What to verify before switching

The target retains ARM64 Wine, both FEX translators, both DXMT DLL sets, the Metal bridge, KosmicKrisp, SDL2, FreeType, GnuTLS, libtasn1, GMP and Nettle. It uses direct library archives. Steam integration, GLDirect, mtld3d, DXVK, vkd3d-proton, MoltenVK fallback, Wine Mono payload, NVIDIA shims, GStreamer and host FFmpeg libraries are omitted. Wine's own Windows-side FFmpeg code remains pinned by the Wine commit. The profile is for the launcher that sets `FINEWINE_VULKAN_DRIVER=kosmickrisp`.

Verify [candidate layout](verify.py), selected signatures, x86 and x64 execution and D3D11 using disposable prefixes before changing the live selection. Check Loading Bay login, video, audio, controller input, training and restart on a separate working copy. Wine's built-in D3D9, OpenGL and Media Foundation modules must be present. Their presence cannot establish codec or game compatibility. Keep the previous runtime available for rollback and leave the app-only build separate until the runtime passes.
