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

A `--graphics` runtime can take two packages from outside this repository. An occlusion package replaces NNAO: depth goes in, a factor for every pixel comes out, and a last step applies it. A picture package reads color and depth and changes the picture after the shadows and before the interface. Each is a folder with a compiled Metal library, a file of 16-bit numbers and a `manifest.json` that lists buffers and passes. They are data. Nothing in this fork contains, builds or downloads one.

```sh
python3 -I -B scripts/identityv/render/package.py /path/to/package "$runtime"          # stage or replace
python3 -I -B scripts/identityv/render/package.py --remove "$runtime" [occlusion|picture]
```

[package.py](render/package.py) checks the format, the macOS version, both SHA-256 values and the range of every number. It copies the files into `share/finewine/idv-occlusion` or `idv-picture` of that private runtime together with a flat index, and names them in `runtime.json`, which the launcher passes on. It refuses applications, other profiles, and packages for private use without `--private`. [PackageIndex.hpp](render/PackageIndex.hpp) checks sizes, ranges and a sum of every file again inside the renderer. [Effects.hpp](render/Effects.hpp) loads in the background and [Package.hpp](render/Package.hpp) runs the passes.

The NNAO switch and its strength control the occlusion package. The picture package runs whenever SUPER is on and the depth matches, also without a shadow method. Strength scales it too, and the split view leaves the left half alone. Without a package, while it loads, or after any refusal the frame looks as before, and the log receives one line with the reason. The status in the launcher knows only NNAO.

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
```

The file is not in the runtime on purpose. The launcher verifies the signature of the application before it starts Wine, and a file that changes inside would break it. Keep a runtime with a package private.

### Camera trace

`DXMT_IDV_CAMERA=v1` in the runtime's `environment` finds the camera of the scene and checks it, for the log only. The picture stays the same. Without the variable nothing is read and nothing runs. It logs the camera and never the matrix or the place of an object. Matrices of objects are compared within one frame and then forgotten.

[CameraFinder.hpp](render/CameraFinder.hpp) looks at the constant buffers that the vertex stage sees in the draws that write the scene's depth, as the CPU wrote them. It knows matrices by their numbers: rows or columns, one matrix or projection and view, their inverses, or the matrix of an object together with its world matrix. The one that most draws share is the camera. It remembers where that was, reads it again every frame and searches anew when it is gone.

[CameraCheck.hpp](render/CameraCheck.hpp) then takes 96x54 points of the last depth on every second frame, moves them by the camera and compares their distance with the present depth. Three controls get the same treatment. The result comes back some frames later, no frame waits for it.

```
IDV camera choice 0: combined at b3+320 of 432 columns, in 192 of 192 draws, near 0.1 far 500, FOV 45.00, aspect 1.778
IDV camera f=1234 eye 40.1 2.2 -70.3 forward 0.1 -0.2 -0.97 up ... FOV 45.000 near 0.1 far 500 jitter 0.00 0.00 px, 127 of 127 draws
IDV camera check, moving, 270 frames, points move 13.4 px, at most 40.0. Median error and share within 1%: found 0.004% 98.8%, no motion 0.53% 74.5%, one frame late 0.056% 96.9%, a pixel off 0.079% 98.4%. Hidden ...
```

- The place reads as slot, offset in bytes, size of the buffer and layout. Several choices mean that several matrices look like the camera. The check picks one and says so.
- Read only the lines with `moving`. A right camera has a far smaller error than all three controls. A camera that is only as good as `one frame late` is that of the frame before.
- `Hidden` is the share of points behind something nearer, for the first three cases. They count in no error.
- `not found` lists the buffers, and how many draws had a perspective matrix of their own. If all are different, there is no shared camera to read.
- Not seen: buffers filled by the GPU or by a copy from another buffer, matrices in other resources than constant buffers, and deferred contexts.
- `DXMT_IDV_CAMERA=every` logs the camera of every frame, for tests with a known camera.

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
