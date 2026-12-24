# Proposals after task 005

Written and tested on 2026-12-24, on top of `perf/120-fps`. **Not in any runtime.** They lie outside of `patches/` and `scripts/identityv/render/` on purpose, because the build scripts apply everything they find there. Background: [note 62](../docs/project-information/62-direct3d-11-against-native-metal.md), "Proposals".

| Patches | What they do | Result on an M3 Pro | Open |
| --- | --- | --- | --- |
| `fex/0050` with `runtime/0178` | FEX writes translated code through a second mapping, so macOS no longer switches pages between writable and executable. Off unless `FEX_CODEALIAS=1` | First run of 40,000 functions 1460 → 376 ms. Loading frame of Identity V 4.5 → 3.8 s | Not tried in a match. macOS counts the code buffer twice in the size of the process |
| `render/missing-functions` | A draw or dispatch whose shader could not be translated is left out. It wrote depth, or Metal ended the program | Test fails before, passes after | No real shader is known that DXMT refuses |
| `render/stream-targets` | Stream output goes to the targets that are bound, also after a command list | The same | Appending and a second target do not work in DXMT, before or after |
| `render/unbound-uavs` | A shader does not write through a UAV that is no longer bound | The same | |
| `render/own-passes` | DXMT's own uploads and clears do not inherit scissor, cull and fill mode | The same | |
| `dxmt/0023` | Stream output without a target stores nothing. Before, a large draw wrote into another buffer and ended in a GPU page fault | The same, also with Metal's shader validation | Every shader is translated once more |
| `runtime/0176` | The last thread of a process does not wait for a lock of ntdll that an ended thread holds | Of 5,760 processes 46 never ended before, 0 after. Waits cost the same | A thread that is ended alone can still leave the lock |
| `runtime/0177` | The first request of the Mac's main thread does not end a process that still runs its exit code | With a delay built in 40 of 40 cut off before, 0 of 40 after | Never seen without the delay, not urgent |

With the five DXMT patches 400 pipelines and all texture views are drawn exactly as before. Not tested: the 32-bit renderer, a full official build with these patches, the game (only `fex/0050` with `runtime/0178` ran in it, up to the log-in).

## To take them over

1. Move `runtime/*`, `fex/*` and `dxmt/*` to the folders of the same name in `patches/`, with their entries in `patches/README.md`. `runtime/0178` can go without the other two, but `fex/0050` needs it. If the number changes, change it in `fex/0050` too (header and a comment in `Allocator.cpp`).
2. Move `render/*.patch` to `scripts/identityv/render/` and add `missing-functions stream-targets unbound-uavs own-passes` to the end of the list `patches` in `build.sh`, in this order.
3. Move `tests/runtime/*` and `tests/perf/*` to `tests/`. `exit-while-starting.c` and `code-alias.c` replace files of the same name.
4. Full build (`scripts/build-finewine.sh identityv build`, about 35 minutes), then the renderer, then the tests named in the patch headers.

`render/optional/` lets stream output run without a render target. Do not take it yet: draws would run that did nothing before, with the gaps named above.
