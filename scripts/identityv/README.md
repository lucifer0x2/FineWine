# Identity V ARM64 runtime

The Identity V launcher starts Wine directly. Its dedicated profile builds an isolated runtime candidate and leaves any installed application, prefixes and client data untouched. Treat this profile as experimental until the client and launcher pass live checks.

## Entry points

Run from the root of the local FineWine fork.

```sh
python3 -I -B tests/check-local-fork.py
python3 -I -B tests/check-identityv-build.py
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
