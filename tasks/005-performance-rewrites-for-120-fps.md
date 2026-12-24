# Task 005 · Rewrites for 120 FPS

State on 2026-12-23, branch `perf/120-fps`, cut from `feat/idv-occlusion-package` at 5598a0e. To be continued on the MacBook Pro. Read [AGENTS.md](../AGENTS.md) first. Reply in Vietnamese, write files in English.

**Goal.** The owner wants to run games at 120 FPS, so a frame has 8.33 ms. Remove what makes single frames miss that. Do not assume a 60 FPS cap.

**Status on 2026-12-24.** The small steps of A, B and C are done, and so is the gap to native Metal, which was GPU time and not part of this plan: [note 62](../docs/project-information/62-direct3d-11-against-native-metal.md), history in the [log](../docs/agents/LOG.md). The rewrites A3 and B3 are not started, because the counters of the game give no reason. Open: play in a real match, A4.

**Result.** Three modules are worth writing anew. Each also has small steps that help at once.

| Package | What is wrong | Worst case measured |
|---|---|---|
| **A** · FEX code cache | When it is full, all translations are thrown away at once | One frame of 250 to 270 ms |
| **B** · DXMT pipelines | A pipeline is first built when something is drawn with it, and the frame waits | 15 to 19 ms for each new one |
| **C** · Wine timed waits | macOS ends them late | 1.7 ms, and 24 ms on below-normal threads |

Contents: [Start here](#start-here) · [Measurements](#measurements) · [A](#package-a--fex-code-cache) · [B](#package-b--dxmt-pipelines) · [C](#package-c--wine-timed-waits-and-priorities) · [Building on the Pro](#building-on-the-pro) · [Working as a team](#working-as-a-team) · [Leave alone](#leave-alone) · [Open questions](#open-questions) · [Rules](#rules) · [Checklist](#checklist)

## Start here

```sh
git fetch origin && git switch perf/120-fps && git pull --ff-only
python3 -I -B tests/check-local-fork.py
tests/perf/run.sh "$PWD/build/idv-render.srcKmmrx/Runtime"
```

The last command measures the Pro before any change. It takes about 90 seconds, needs a quiet machine on AC power and shows nothing on the screen. Save the output. All numbers below are from an M5, and the Pro is an M3 Pro, so compare later builds with the Pro's own baseline.

Then do the small steps of all three packages, measure again, and only then start the rewrites.

## Measurements

Apple M5, macOS 27.3, AC power, `graphics-detail-v2` runtime with FEX patches up to 0023. Every row was measured in at least two rounds. No game was run.

| Test | Result | Compared with |
|---|---|---|
| `fill`, 1,500 hot functions | 63 to 66 ms in 4 of 700 frames | 0.17 ms in the others |
| `fill`, 6,000 hot functions | 251 to 265 ms in 4 of 700 frames | 0.72 ms in the others |
| `reads`, first calls while a thread translates and another reads a file | 249 and 277 ms for 3,000 calls | 60 to 68 ms with only one of the two |
| `draws`, 10,000 draws with new constants, x64 | 5.8 to 6.3 ms | 3.1 to 3.4 ms without write-combined memory |
| `waits`, 7 ms on a normal thread | `Sleep` 1.7 ms late, other waits 0.9 ms | |
| `waits`, `Sleep(7)` on a below-normal thread | 24 ms late | |
| `pipelines.swift`, 24 new pipelines | 376 to 430 ms on 1 thread | 77 to 88 ms on 8 threads |
| `code-alias.c`, change code and run it | 3.5 µs with `mprotect` | 0.08 µs through an alias |
| `d3d11-pipelines.c`, 150 new pipelines | longest frame of the program's thread 32 ms | 4 to 5 ms on the second start |
| `tests/idvbench`, no limit, 144 Hz display | 5.3 ms median, 9.8 ms p99 | 8.33 ms budget |

What this does not show:

- **How often a real game meets these cases.** The only confirmed one is the chat stall in Identity V, which patches 0024 and 0025 reduced. Steps A0 and B0 add the counters that will tell.
- **That Identity V will run at 120.** It submitted 60 frames a second although the runtime asked for no limit (`docs/pc-fps-input.md` in the IdentityV project). This work makes frames even and leaves headroom. It does not lift that limit.

## Package A · FEX code cache

Line numbers are those of FEX-2612 with patches 0001 to 0025, as in `build/idv-fex/fex-src` on the Pro. `Core/` is `FEXCore/Source/Interface/Core/`.

### What happens today

- All threads translate into one shared buffer. It starts at 16 MB and doubles to 128 MB (`Core/SharedCodeBufferManager.cpp:15-17`). **Every step starts empty**, and so does each new buffer after that (`StartLargerCodeBuffer`, line 98). The `fill` test shows it at about 1.6, 5, 12 and 27 million new instructions, then again and again.
- The other threads keep the old buffer until they translate something. Then they lose their L1 table and call-return stack (`Core/JIT/JIT.cpp:839-843`).
- After every successful file read FEX takes `ThreadCreationMutex` and then `CodeInvalidationMutex` for itself alone, even if the memory never held code (`Source/Windows/ARM64EC/Module.cpp:1358`, `Source/Windows/Common/InvalidationTracker.cpp:254-267`). Translation holds the second one shared (`Core/Core.cpp:897`). One read therefore waits for the translation that is running, and everyone else waits for the read.

### Steps

- **A0 · Count.** One log line, opt-in, each time a buffer is replaced: time, old size, number of blocks. FEX's own statistics need its Unix library, which FineWine does not build.
- **A1 · Small: reads that hit no code.** Before either lock, ask whether the range holds code, with the test of the protect path (`InvalidationTracker.cpp:102-105`). Do it after the read has finished.
  - Without DEP all memory counts as executable. Then nothing can be skipped.
  - Change the 32-bit side too (`Source/Windows/WOW64/Module.cpp:1095`).
  - Accept when `both` in the `reads` test is within 20% of `a thread translates`.
- **A2 · Small: start at the full size.** `ContextImpl::InitCore()` (`Core/Core.cpp:356`) already calls `StartMaximalCodeBuffer()` when FEX's code cache is on. Do it always. The first three losses go away.
  - Memory is committed as it is used (patch 0007), but a program that reads all its own memory can still make it real. Run `tests/runtime/scan-memory.c` and compare with [doc 30](../docs/project-information/30-emulator-memory-on-macos.md).
- **A3 · Rewrite: a cache in segments.** Details below.
- **A4 · Then: write code through an alias.** Today every write to translated code switches a 16 KB page to writable, and the next run switches it back, each on a fault and under Wine's `virtual_mutex` (`dlls/ntdll/unix/virtual.c`, `is_exec_write_toggle_page`). Map the buffer a second time as writable with `mach_vm_remap` and write only there.
  - Needs a private call from FEX to Wine for the alias, as patches 0158 and 0160 did for mixed pages.
  - Every write has to use it: the copy of a new block (`JIT.cpp:1149`), linking and unlinking (`JIT.cpp:595-620`), and the repair of unaligned accesses (`Arm64.cpp`).
  - The test ran with an ad-hoc signature. Try `code-alias` under the hardened runtime and entitlements of a release build first ([doc 59](../docs/project-information/59-signing-and-notarization.md)).

### Design of A3

1. **One range of 128 MB, divided into 8 segments of 16 MB.** Direct branches reach 128 MB, so all segments stay in reach of each other.
2. **Fill one segment after the other.** When the last but one is full, choose the next to empty.
3. **Do not simply empty the oldest one.** The hot code was translated first, so it lies there. The `fill` test would then fail as it does now.
4. **Empty in two phases.** First stop finding blocks of that segment for new links, but let its code go on running. Translate those of its blocks that are still used again in the background, a few at a time. Then remove what is left.
5. **Free memory late.** A thread may be inside the old code, suspended in it, or return into it through its call-return stack. Reuse a segment only when every thread has passed a point where it holds no address in it. `CPUBackend::RegisterForSignalHandler` already delays this for signal handlers.
6. **Links have two ends.** The record of a link lies in the code of the block that jumps. When its segment goes, remove the record from the lookup tables too, or a later unlink writes into new code.

Keep the interface of the lookup cache: `FindBlock`, `AddBlockMapping`, `AddBlockLink`, `InvalidateCacheRange`. Expect 1,500 to 2,000 lines, most of them replacing `SharedCodeBufferManager.*` and `LookupCache.*`. Put the segments, the choice of the next one and the safe points into separate files.

**Accept when**

- No frame of the `fill` test takes over 4 ms, with 1,500 and with 6,000 functions.
- These pass, also with a limit of 2 segments of 1 MB, so that segments are reused all the time: `code-large.c`, `code-rewrite.c`, `code-rewrite-silent.c` (x64 and 32-bit), `code-remap.c`, `code-map-race.c`, `jit.c`, `threads.c` in `tests/runtime`.
- `reads` and the x64 column of `tests/runtime/bench.c` are no slower than before.

**Main risk:** a thread runs code that was already replaced. It shows as rare crashes far from the cause, so build the stress limit first.

## Package B · DXMT pipelines

Line numbers are those of the pinned DXMT with `patches/dxmt` applied, as in `build/idv.EEWEZVft/dxmt-src`, below `src/`.

### What happens today

1. `CreateVertexShader` and the like only read the shader. Binding only marks the state.
2. At the first draw the game's thread describes the pipeline and queues its shaders and the pipeline (`d3d11/d3d11_pipeline_cache.cpp:115-125, 380-395`).
3. Workers translate the shaders, or read them from the database, and ask Metal for the pipeline.
4. The encoding thread waits for it without a limit (`d3d11/d3d11_context_impl.cpp:4860`, "may block"). The commands of the frame go to the GPU after that, so the whole frame is late.

Translated shaders are kept on disk (`shaders_*.db`), and Metal has a cache of its own. **Which pipelines a game used is not kept**, so nothing can be built early.

### Steps

- **B0 · Count.** `DXMT_IDV_PIPELINES=trace` exists. Lower `longWait` in [PipelineTally.hpp](../scripts/identityv/render/PipelineTally.hpp) from 8 to 4 ms, and add the time a task spent in the queue.
- **B1 · Small: no write-combined memory for dynamic resources.** `d3d11/d3d11_buffer.cpp:88-89`, then `d3d11/d3d11_texture_linear.cpp:51` and `d3d11/d3d11_texture_dynamic.cpp:132`. FEX makes every store of an x64 program an ordered one, and ordered stores are slow in this memory.
  - The `draws` test covers buffers with 32 bytes. Test 256 bytes and 4 KB too, and dynamic textures on their own.
  - Check that the GPU does not get slower: `tests/idvbench/run.sh RUNTIME -- bench --pace free --passes`.
  - For Identity V's roughly 550 draws a frame this is about 0.1 to 0.2 ms.
- **B2 · Small: more workers, fewer duplicates.**
  - The pool starts with 2 threads. It adds one only if all are busy at the moment of a submit (`dxmt/dxmt_tasks.hpp:142`). Grow it by the length of the queue.
  - `IndexBufferFormat` is part of every pipeline's key, but only geometry and tessellation pipelines use it. Set it to `SM50_INDEX_BUFFER_FORMAT_NONE` for the others (`d3d11/d3d11_context_impl.cpp:4697`), or the same pipeline is built up to three times.
  - All workers run as `THREAD_PRIORITY_TIME_CRITICAL`. Keep that only for what a frame waits for.
- **B3 · Rewrite: build before the first draw.** Details below.
- **B4 · After a stress test: remove `ts_global_mutex`** (`d3d11/d3d11_pipeline_ts.cpp:30, 175`). It lets only one tessellation pipeline be built at a time. Metal built pipelines with mesh functions on 8 threads here without an error. Nobody wrote down why the lock exists, so build several hundred at once, many times, on both Macs.
- **B5 · Only as an option: draw without what is not ready.** Wait up to 2 ms, then leave the draw out. It is the only help for content never seen before. It can also leave wrong pictures, for example in a shadow map that is drawn once.

### Design of B3

1. **Record.** For each new pipeline write one entry: format, blend and sample state, and for each stage the shader's SHA-1 and variant digest, which are the keys of the shader database. No pointers.
2. **Where.** A database of its own beside `shaders_*.db`. Its version has to change with `kDXMTShaderCacheVersion` (`dxmt/dxmt_shader_cache.hpp:10`), the Metal version and the format of the entry. Limit the number of entries and drop the ones not used for longest.
3. **Replay.** When the device is made, build the recorded pipelines on low-priority workers, most recently used first. This needs no Direct3D objects, because the translated shader is in the database under the same key.
4. **Hand over.** A first version can throw the results away. Metal then answers the real request from its own cache in 2 ms at most. Keep the finished pipelines in a second step.
5. **Priority.** Two queues. What a frame waits for goes first and may interrupt the replay between two pipelines.
6. **Broken entries cost only the work.** A failed one is skipped and removed, and it must never reach a draw.

[KosmicKrisp 0036 and 0038](../patches/kosmickrisp) solve the same problem for Vulkan. Read the note in 0038 on what has to be identical for Metal's cache to answer.

Replace `dxmt_tasks.hpp`, the pipeline half of `d3d11_pipeline_cache.cpp`, and `d3d11_pipeline{,_gs,_ts}.cpp`. About 900 to 1,100 lines in small files. Keep airconv, the shader database and the `Get*Pipeline` interface.

**Accept when**

- `tests/runtime/d3d11-pipelines.c` runs with `count=150 seed=N before=5`, then again after Metal's own cache for the program was emptied, and the second run has no wait over 4 ms in the trace. The cache is `$(getconf DARWIN_USER_CACHE_DIR)dxmt/PROGRAM.exe/com.apple.metal`. Leave the databases beside it. Look at the path before removing anything.
- `pipelines.raw` of both runs is identical.
- `python3 -I -B tests/check-identityv-pipelines.py` and `tests/check-identityv-render.py` pass, and frame 240 of `tests/idvbench` looks as before.

## Package C · Wine timed waits and priorities

### What happens today

- `NtDelayExecution` is one `nanosleep` (`dlls/ntdll/unix/sync.c:2528`). Waits with a timeout use `ulock_wait` (`unix/msync.c`, `unix/sync.c`). Waitable timers live in the server and depend on the timeout of its `kevent` (`server/fd.c:654`).
- macOS may delay a wait to save power. How much depends on a latency tier that Wine sets from the Windows priority (`server/thread.c:260-286`). Below-normal, lowest and idle threads get tier 3, for which macOS allows up to 75 ms.

### Steps

- **C1 · New module `dlls/ntdll/unix/deadline.c`, about 150 lines.** Wait for most of the time that is left, look at the clock, and repeat. In a test outside Wine, sleeping 4/5 of the rest each time ended 0.04 to 0.05 ms late, 0.12 ms at worst.
  - Use it in `NtDelayExecution`, `NtWaitForAlertByThreadId` and both waits of MSync. After a wake-up those have to check the value again before they go on.
  - **Never return early.** That test stopped 0.02 ms before the end. The module must not.
  - Very long waits need this only at their end.
- **C2 · Server timers.** Use a `kevent` timer with `NOTE_CRITICAL` for the next deadline. Outside Wine it was 0.05 ms late, 0.46 ms at worst.
- **C3 · Below-normal threads get latency tier 1.** C1 alone cannot help them, because even the first of its shorter waits may be delayed by many milliseconds. Leave lowest and idle as they are.
- **C4 · Priorities, only with a measurement.** Among 12 busy threads a normal thread woke up to 1.9 ms late, one with a slightly higher priority 0.05 ms. Try wineserver's main thread first, then the thread that presents. Watch that the game's own workers do not starve.

**Accept when**

- Every line of the `waits` test is under 0.2 ms at p99, with no early end.
- An idle prefix with Identity V's launcher uses no more CPU time than before, measured over a minute.
- `tests/test-msync-waitall.py` and the MSync tests of `scripts/test-finewine-runtime.sh` pass.

## Building on the Pro

The Pro is the only Mac that can build. These folders exist there under `build/`. **Do not change them.** Copy with `cp -cR`, which takes no space.

| Folder | Content |
|---|---|
| `idv.EEWEZVft` | The complete base: sources, tools, LLVM and a verified runtime, with all patches of task 005 |
| `idv-fex` | FEX source and build with patches to 0025 |
| `idv-render.srcKmmrx` | Newest renderer build with the pipeline trace. Its `Runtime` has the FEX of the base |

**FEX, about a minute.** The configuration holds absolute paths, so copy only the source.

```sh
mkdir -p build/perf-fex
cp -cR build/idv-fex/fex-src build/perf-fex/fex-src
ln -s "$PWD/build/idv.EEWEZVft/llvm-mingw" build/perf-fex/llvm-mingw
cp -cR build/idv-render.srcKmmrx/Runtime build/perf-fex/finewine-runtime
export BUILD_DIR="$PWD/build/perf-fex"
scripts/build-fex.sh build && scripts/build-fex.sh install
tests/perf/run.sh "$BUILD_DIR/finewine-runtime" reads fill
```

**DXMT, about a minute.** Prints the path of the new runtime.

```sh
bash scripts/identityv/render/build.sh "$PWD/build/idv.EEWEZVft" --graphics
```

**Wine.** The build tree of the base has absolute paths to itself. Running `make` in it would change the base, and a copy would still point there. The safe way is a new private build, which works offline from `build/identityv-inputs`. The last one took about 40 minutes, 7 of them for Wine.

```sh
bash scripts/build-finewine.sh identityv build
```

A shorter loop for `ntdll.so` and `wineserver` alone would help package C. Nobody has set one up yet.

### Traps

- **A prefix has its own copy of FEX** in `system32`. A new FEX in a Runtime does nothing for an old prefix. `tests/perf/run.sh` and `tests/idvbench/run.sh` make a new prefix for it.
- **`render/build.sh` does not apply new files in `patches/dxmt`.** It copies the base, whose DXMT was patched when the base was built. During development add changes the way `pipelines.patch` is added: a patch and headers in `scripts/identityv/render/`, applied in `build.sh` after `pipelines.patch`, which touches the same files. Move them to `patches/dxmt/0022` and up when they are done, for the general runtime.
- **A Git worktree has no `build/`**, and the renderer build refuses a linked one. FEX can be built from a worktree with `BUILD_DIR` in the main checkout. Build DXMT in the main checkout.
- **`scripts/test-finewine-runtime.sh` expects `build/llvm-mingw` and the Wine trees directly in `build/`**, which the Pro does not have. Build single tests by hand: `build/idv.EEWEZVft/llvm-mingw/bin/x86_64-w64-mingw32-clang -O1 -o NAME.exe tests/runtime/NAME.c`.
- **The built-in 120 Hz display caps the benchmark at 120** even without a limit. Judge by `--passes` and by frames over 8.33 ms, not by the average.
- **The checks fix the hash of `finewine-sources.lock`.** This task needs no change there.

## Working as a team

- One writer per package, each on its own branch from `perf/120-fps`: `perf/fex-code-cache`, `perf/dxmt-pipelines`, `perf/wine-waits`. The packages share no files, except that A4 needs Wine. A4 belongs to A and starts after C is merged.
- **Order.** First A1, A2, B1, B2, C1 to C3, together with A0 and B0. Merge, build one candidate and compare it with the baseline. If the owner agrees, play it and read the counters. Then A3 and B3. Then A4, B4 and C4.
- If the counters show that a game never fills the cache after A2, A3 loses its first place. Tell the owner before starting it. The same goes for B3 if waits are rare on a second start.
- Have someone who did not write A3 review its safe points and links.
- One patch, one purpose. Give each new one an entry in [patches/README.md](../patches/README.md) and, where it can be tested, a program in `tests/runtime`.
- FEX does not accept AI-written code. Do not send these patches upstream, and say so in their header as 0024 and 0025 do.

## Leave alone

Checked and not worth the work now:

- **Presentation.** DXMT asks for the drawable before it commits the frame. That looked like a loss, but the other order gave the same frame rate and the same latency, at 120 a second and without a limit (`tests/perf/native/present.swift`).
- **DXMT's recording and encoding of commands.** At about 550 draws the program's thread spends 0.3 ms a frame.
- **The copy after MetalFX.** Scaling 1512x949 to 3024x1898 took 0.90 ms on the GPU, with the copy 1.07 ms. SUPER needs that pass anyway.
- **MSync.** An uncontended wait takes 0.03 to 0.04 µs.
- **FEX's disk cache.** Not sound yet, see task 004. Two more reasons were found by reading: it reads addresses of 32-bit programs without their memory window, and it turns off patches 0022 and 0023.

## Open questions

Found by reading, not measured:

- Every scalar SSE operation costs one extra instruction, because FEAT_AFP is hidden. Matrix multiply takes 46 ms, native 31 ms. A pass that knows which upper halves are zero could remove most of them.
- Code in writable memory gets a check for every instruction (0020). One for every basic block may be enough.
- `Threads` is walked (`InvalidationTracker.cpp:437`) without `ThreadCreationMutex` when the JIT itself invalidates code (`ARM64EC/Module.cpp:709`). This could crash when a thread starts at that moment. Check it early in package A.
- If pipeline creation fails, DXMT keeps the previous pipeline and still draws (`d3d11_context_impl.cpp:4863`).
- Overlapped file reads block the caller (`dlls/ntdll/unix/file.c`). It matters only if the game streams that way.

## Rules

- **Ask the owner before the first build on the Pro**, before starting a game, before fetching anything and before replacing the installed app or a live runtime. The research session asked about the builds and got no explicit answer.
- Use disposable prefixes. Leave the installed IdentityV app, its prefix and its processes alone.
- Never use `pkill` or `killall`. Find a PID, check that it is yours, and stop only that one.
- Commit and push only when asked, as `Lucifer Dev`, without AI attribution. This repository is public: no private weights, logs, account data or machine paths.
- No pictures in the chat. Give a file link.

## Checklist

- [x] Baseline of the Pro saved
- [x] Owner agreed to build on the Pro
- [x] A0, A1, A2 with numbers
- [x] B0, B1, B2 with numbers
- [x] C1, C2, C3 with numbers
- [x] One candidate runtime, compared with the baseline
- [ ] Counters from a real game: title screen done, play is open
- [ ] A3 reviewed and under stress
- [ ] B3 with a cold Metal cache
- [ ] A4, B4, C4 decided
- [x] Results in a new numbered note in `docs/project-information`, this file updated
