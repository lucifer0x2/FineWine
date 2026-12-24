# Direct3D 11 against native Metal: where frames lose time

Measured on an M3 Pro (18 GB, macOS 26.7.3) in December 2026 for [task 005](../../tasks/005-performance-rewrites-for-120-fps.md). The history with all intermediate numbers is in the [log](../agents/LOG.md).

## Result

CrossBench3D, Pagoda Garden, 2560x1440, VSync off, offline, the Windows build through the runtime against the vendor's macOS build:

| Display state "grid", runs alternating on 2026-12-24 | Average per frame | FPS | p99 | Frames over 8.33 ms |
| --- | --- | --- | --- | --- |
| Native Metal, 2 runs | 9.68, 9.57 ms | 103.9 | 16.7 ms | 16% |
| Runtime with this work, 3 runs | 9.32, 9.32, 9.32 ms | 107.3 | 16.7 ms | 12% |
| Runtime before task 005, 1 run | 11.70 ms | 85.5 | 20.8 ms | 44% |

- An hour later both sides were slower on the same Mac: native 10.17, runtime 10.03 ms (one run each, one after the other, GPU at 1380 MHz). A system dialog lay on the screen then, which may be the reason. So the runtime is level with native Metal or slightly ahead, and the FPS of one day do not compare with those of another.
- With free frame delivery only parts of the work were measured: native 9.31 ms, before 11.42 ms, the divisions alone 10.0 ms. The complete runtime was not measured there, because macOS stayed in the grid.

- macOS switches by itself between free frame delivery and a 120 Hz grid ("display state"). Compare only runs of the same state. In the grid most frames take exactly 8.33 ms, so averages near 9.3 ms leave little to gain there.
- The GPU is busy 99% of the time on both sides. Faster emulation, a faster server or more frames in flight cannot raise this average. They matter for scenes that the CPU limits, for loading and for single long frames.

## What cost the GPU time

| Cause | ms per frame | Patch |
| --- | --- | --- |
| Divisions rounded correctly. Unity's shader model 4.0 output never declares `refactoringAllowed`, so airconv marked nothing as fast, and Metal adds 20 to 30 instructions to each division | 1.4 | `patches/dxmt/0022` |
| Typeless render targets without Metal's lossless compression, because `MTLTextureUsagePixelFormatView` switches it off | 0.9 | `typeless-compression` |
| Passes split by a depth clear and by a read-only depth view | 0.3 | `pass-merge` |
| DXMT's copy into the drawable | 0.13 to 0.2 | open; the program flushes before `Present`, and back buffer and drawable differ in format |

- **Do not compress R32F.** SSAO reads a copy of the depth at points far apart. From compressed memory that took 2.97 ms instead of 1.76 ms, and native Metal pays the same. Compressing everything but R32F gained 0.89 ms, compressing everything 0.38 ms.
- Direct3D 11 allows a division by a reciprocal: the reciprocal within 1 ULP, the product within 0.5. In a sample of 16.7 million pairs on an M3 Pro the largest error was 1.74 ULP. That is what was seen, not a proven limit for all inputs or other GPUs. Stages before the rasterizer and pixel shaders that write depth stay exact, because later passes compare those results for equality.

No gain, measured: load and store actions (102,058 loads less, nothing), frame latency, constant buffers bound directly, vertex descriptors instead of pulling, all other fast-math flags, half precision (Unity's native shaders use full floats too).

## What the game showed

Identity V, a private clone of the app and its profile, title screen (it limits itself to 60 FPS):

| | Before, 6 sessions | With this work, 3 sessions |
| --- | --- | --- |
| Longest frame around the first save of the registry (30 s) | 48 to 67 ms in 5, one session covered by another window | 25 ms in 2, in the third the save fell into the loading |
| Longest frame while loading | 5.5 to 6.2 s | 4.7 to 4.9 s |
| Code buffer of FEX replaced (128 MB before, 256 MB now) | once in each session with the log switched on | never |
| Average FPS after the start | 60 | 59.7, with one second in which a measuring tool stopped the game |

- The registry was saved on the server's only thread. Every 30 s it answered nobody for about 50 ms, and one frame waited for it (runtime `0170`).
- The code buffer of FEX was full once in each start at 128 MB and is not at 256 MB (fex `0049`). It held 172 MB at the title screen.
- At most six pipelines were built after the start, so package B3 of the task has no reason yet.
- Play in the training room is not measured.

## Proposals, written and tested but not in the runtime

The patches and their tests are on the branch `proposals/after-task-005`, folder `proposals/`.

| What | Effect | State |
| --- | --- | --- |
| Translated code is written through a second mapping of the code buffer (A4 of the task) | macOS no longer flips pages between writable and executable. First run of 40,000 functions 1460 to 376 ms, loading frame of Identity V 4.5 to 3.8 s | Behind `FEX_CODEALIAS=1`, off by default. Not tried in a match. The running mapping has to change from writable to executable after the second one exists, or macOS flips it all the same |
| Five older mistakes of DXMT: shaders that could not be translated, stream output targets after a command list, stream output without a target, UAVs that are no longer bound, state that DXMT's own passes inherit | Wrong pictures, a write into another buffer, a GPU page fault or an end of the program in rare cases | Five small patches with tests, 400 pipelines and all texture views as before. One is in airconv and needs a new base build; every shader is translated once more after it. Not built for 32-bit yet |
| A lock of ntdll that an ended thread still holds | Of 2,880 processes of a test that provokes it, 16 (x64) and 30 (32-bit) never ended | One small patch, 0 of 5,760 after it. Waits and wake-ups cost the same |
| The first request of the Mac's main thread comes after the end of the process | The exit code of the libraries is cut off. Seen only with a delay built in (40 of 40, 0 of 40 after) | One small patch, not urgent |

DXMT's stream output is incomplete beyond that: a second draw overwrites what the first one wrote, and without a render target nothing is drawn.

## Defects found on the way

All are older than task 005 unless noted, and each has a program in `tests/runtime`.

| Where | What happened |
| --- | --- |
| Wine server | Programs that started at the same moment could hang the whole prefix for good, for two reasons: ports of another process were thrown away (`0171`), and a queue of five messages filled up on a busy Mac (`0175`) |
| Wine | A program that ended while it drew was cut off, and macOS wrote a crash report (`0172`) |
| Wine server | Keys created by their full path could be lost at a normal exit (`0173`) |
| Wine server | A registry file that could not be loaded left an empty key behind, also on disk (`0173`) |
| Wine server | A call into another process never came back when its thread was killed (`0174`) |
| FEX | Code that was changed went on running through a link or a return address (`0042`, `0046`) |
| FEX | Code went on running after another process had taken away the whole allocation (`0033`) |
| FEX | A very large translation ended an x64 program (`0044`, `0045`) |
| FEX | 32-bit: a thread that took a code page away hung another that translated it (`0032`) |
| DXMT | A draw could miss what an earlier one wrote through a UAV, new textures could lose their content while many were loaded, two stream output layouts shared a pipeline, and a device that was released while pipelines were built hung or crashed (table in [scripts/identityv/README.md](../../scripts/identityv/README.md)) |

Known and left:

- About 1 in 100 processes of `exit-while-starting.c` (32-bit) that are ended while they start threads never end. The cause is known, see the proposals.
- `RegLoadKey` with an empty name ends the Wine server. It needs the privilege to restore files.
- Code that runs at the end of a process and takes an SRW lock of a thread that was ended waits for good. Critical sections are let through.
- One x64 run of `exit-while-starting.c` ended without output and with exit code 0. 158 runs after that were right.
- fex `0046` makes a change of translated code slower: 112 us instead of 34 with 60 idle threads, 490 in 32-bit.

## How to measure

- One run at a time, nothing else on the machine, fans at full speed. A script started with `&` from zsh gets a lower priority, and the benchmark scripts refuse that.
- A window that another app covers stops Apple's HUD log and can end the benchmark. Check each run in macOS's log: `log show --predicate 'process == "launchservicesd" AND eventMessage CONTAINS "SETFRONT"'`.
- Runs of one display state differ by less than 1%.
- If a game shows wrong pictures or physics after this work, take out fex `0038` first. If memory is short, take out fex `0049`.
