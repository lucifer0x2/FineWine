# Task 004 · FEX disk cache and CPU hot paths

State on 2026-12-22: not started. This file is the plan. Read [AGENTS.md](../AGENTS.md) first. Reply in Vietnamese, write files in English.

## Goal

Get the useful part of static recompilation inside FineWine: translate a game's x86 code once, reuse it on later runs, and speed up only the CPU code that measurements show to be slow.

The owner wants native arm64 execution with Metal and no Rosetta. A separate static recompiler was considered and rejected as the main route, because it needs one port per game and cannot handle protected games.

**Out of scope:** Rosetta, full static ports, anti-cheat or DRM changes, and GPU effects (tasks 001 and 002).

## What is known

Measured on an M3 in November 2026, before several later FEX patches. Repeat on the M5 before relying on them. Sources: [doc 22](../docs/project-information/22-performance.md), [doc 29](../docs/project-information/29-performance-analysis.md).

| Finding | Value | Meaning |
|---|---|---|
| Genshin GPU use | 99 to 100%, no CPU thread near its limit | Faster CPU code will not raise its frame rate |
| FEX translating and dispatching, Genshin | 2 to 3% of CPU time | Little to gain in steady play |
| Translated game code, Genshin | 74 to 76% of CPU time | Its quality matters only when the CPU is the limit |
| Calls through pointers | 446 ms under FEX, 166 ms native | Main FEX weak spot |
| Critical section, 20M | 256 ms x64, 77 ms ARM64 | Weak spot |
| D3D11, 10k draws with new constants | 8.3 ms x64, 6.0 ms ARM64 | Weak spot |
| Maths (`sqrt`, `sin`, `cos`) | 495 ms x64, 336 ms Wine ARM64, 92 ms native | Mostly Wine's own library, not FEX |

FEX's disk cache (`FEX_DISKCACHE`) exists and is off. [Doc 53](../docs/project-information/53-fex-2612-update.md) records why.

Before Stage A or B, read [Aurora's FEX fork](#reference--auroras-fex-fork) for fixes others already made.

## Machines and approvals

- The M5 has no built runtime and no FEX source. The M3 Pro is the build machine (see [task 002](002-neural-occlusion-handoff.md)).
- **Ask the owner before** building on the M3 Pro, fetching any source, or starting a game.
- Work on a new branch and ask which base to use. `research/dlss5-terrain` has uncommitted work from tasks 002 and 003. Leave those files alone.
- Use disposable prefixes and a separate runtime folder. Do not change the live runtime, the locked Identity V profile or existing prefixes.

## Stage 0 · Find the limit

Do this first. It decides which later stages are worth doing.

1. Ask the owner for two games: the one they play most, and one that feels slow on the CPU.
2. On the M5, record chip, OS, runtime version, resolution, settings and scene.
3. Measure the same scene at normal resolution and at about half the pixels, three runs each.
   - Frame rate rises clearly: the GPU is the limit.
   - Frame rate barely moves: the CPU is the limit, or a frame cap is active. Rule out the cap.
4. Record GPU use, CPU time per thread and the share per layer with the method in doc 29. For protected games, observe from outside only: no debugger and no injected code.
5. Measure start-up separately: time to the main menu, and stalls over 33.3 ms in the first three minutes.

**Output:** one table per game and a verdict: GPU, CPU, start-up stutter, or none.

| Verdict | Continue with |
|---|---|
| Long loading or early stutter, with FEX translating at that time | Stage A |
| CPU limit | Stage B, then Stage C |
| GPU limit | Stop here. Return to tasks 001 and 002 |

## Stage A · Make the FEX disk cache safe

Doc 53 lists five gaps. Close the first three before any game uses the cache.

1. **Add FineWine's switches to the key.** `FEX_NOLOOPSUSPENDCHECK` changes generated code but is only an environment variable. Check `FEX_EAGERCOMMIT` and `FEX_SMCGRANULE` too. Reusing code across that first switch could bring back the Genshin suspend hang fixed by patch 0004.
2. **Add a FineWine salt to the key**, such as a hash of `patches/fex` computed at build time, so a changed patch never reuses old code.
3. **Audit relocations.** Find any absolute host address placed in a block without a relocation record. These patches touch code generation or the dispatcher:

   | Patch | Check |
   |---|---|
   | 0001 | TEB read from thread-specific data |
   | 0004, 0010 | Loop suspend check and its switch |
   | 0011 | Guest memory base of 32-bit programs, which may differ per run |
   | 0013 | Marking "inside the emulator" from generated code |
   | 0020 | Reused code mappings; also changes the offline compiler |
   | 0022, 0023 | Mixed-page checks. Both already branch on the disk cache, so test the cached path as its own configuration |

4. **Leave file mapping out.** FEX's Unix library is not built, so cached blocks are read with file reads. Revisit only if those reads show up in a profile.

**Setting:** per prefix, off by default. Keep it off for protected games until the owner approves a test with each one.

**Accept when:**

- The x64 part of `scripts/test-finewine-runtime.sh` passes with the cache off, cold and warm.
- `code-rewrite.c`, `code-rewrite-silent.c`, `code-remap.c`, `code-map-race.c` and `jit.c` in `tests/runtime` never run stale code with a warm cache.
- A new test shows that changing a switch or the salt causes a miss, and that a truncated or corrupt cache file is ignored without a crash.
- x64 and 32-bit programs both pass. If 32-bit fails the audit, ship x64 only and say so.
- Three cold and three warm starts of one game show a gain larger than the spread between runs. Report cache size on disk.

If there is no clear gain, keep the setting off, record the numbers and stop.

## Stage B · Known slow paths

Only for a CPU-limited game, and only for paths that appear in its Stage 0 profile.

1. Run `scripts/bench-finewine-runtime.sh` on the M5 for a new baseline. Its Rosetta column needs Rosetta, which appears not to be installed there. Make that column optional instead of installing it.
2. **Maths library.** It helps only games that link the Windows C runtime dynamically. Compare results with Wine's current ones over normal, very large, denormal, infinite and NaN inputs. Small differences can change physics or multiplayer sync, so set the allowed error before writing code.
3. **Critical sections and D3D11 submission.** The likely cause is the switch between x64 and ARM64EC code. That is a hypothesis: confirm it with a profile first.
4. **Calls through pointers.** Study FEX's lookup path. Any JIT change also changes the Stage A salt.

**Accept when** the benchmark improves by more than its run-to-run spread, the runtime tests pass, and the chosen game's CPU time per frame falls. A faster benchmark alone is not enough.

## Stage C · Recompile only hot functions (experiment)

ARM64EC lets arm64 and x64 code share a process. In principle a few hot game functions could be arm64 while FEX runs the rest. Nobody has tested this in FineWine.

1. Prove it on our own x64 test program: replace one function with an ARM64EC version and compare results and speed with FEX.
2. Include the cost of crossing between x64 and ARM64EC. Small functions called often may get slower.
3. Preserve x86 memory order wherever threads share data.
4. Check results against the original function on the same inputs, using random and recorded data.
5. Only then try one offline, DRM-free game the owner has bought. Never do this with a protected or online game.

**Continue only if** the test function is clearly faster including the crossing cost, and Stage 0 shows a few functions dominating the game's CPU time. Keep generated game code out of Git.

## Reference · Aurora's FEX fork

Noted 2026-12-22 at the owner's request. [aurora-silicon/fex](https://github.com/aurora-silicon/fex) is an MIT fork of FEX that also runs x64 games through ARM64EC. Only pull request titles and descriptions were read. No code was fetched, reviewed or tested.

**Rules for using it**

- Ask the owner before fetching this source ([AGENTS.md](../AGENTS.md)). Prefer taking the idea and writing our own patch.
- Its results come mostly from Linux on Apple silicon, often with 4 KB pages. FineWine runs on macOS with 16 KB pages, so measure everything again.
- Check whether the pinned FEX-2612 already has a change before porting it. Several depend on earlier changes in the fork.

| Stage | Pull requests | Why it matters here |
|---|---|---|
| A · disk cache bugs | [#202](https://github.com/aurora-silicon/fex/pull/202) ARM64EC start-up crash, a regression from their #177 · [#32](https://github.com/aurora-silicon/fex/pull/32) fault that hung Diablo IV at start-up with the cache on · [#177](https://github.com/aurora-silicon/fex/pull/177) bounds and corrupt entries · [#174](https://github.com/aurora-silicon/fex/pull/174) relocation offsets and host-page alignment | Read before the relocation audit. #174 fixes FEX's separate code cache, so check if the same fault applies |
| A · stale code | [#173](https://github.com/aurora-silicon/fex/pull/173) Windows invalidation tracker · [#178](https://github.com/aurora-silicon/fex/pull/178) image tracker, **still open** | Overlaps our patches 0014, 0020 and 0021 |
| B · critical sections and locks | [#85](https://github.com/aurora-silicon/fex/pull/85), [#122](https://github.com/aurora-silicon/fex/pull/122), [#127](https://github.com/aurora-silicon/fex/pull/127), [#97](https://github.com/aurora-silicon/fex/pull/97) | Uncontended locks and `QueryPerformanceCounter` stay in translated code. #85 skips the disk cache for such blocks, which matters to Stage A |
| B · x64 to ARM64EC switches | [#79](https://github.com/aurora-silicon/fex/pull/79), [#56](https://github.com/aurora-silicon/fex/pull/56) | Avoid needless FPCR writes. #56 reports 6.5 to 10.3% of main-thread cycles lost there on an M4 Max. Supports the Stage B hypothesis |
| B · calls through pointers | [#38](https://github.com/aurora-silicon/fex/pull/38) | Better use of the L1 lookup cache for 16-byte aligned functions |
| B · more registers | [#22](https://github.com/aurora-silicon/fex/pull/22) | Uses Apple's flag feature; +1.02% in one Cyberpunk 2077 test. Its detection is for Linux, so macOS needs another way |
| Hardware x86 memory order | [#94](https://github.com/aurora-silicon/fex/pull/94), **still open** | Written for macOS, but needs Apple's cross-architecture entitlement. Without it FEX falls back to software ordering. See [doc 20](../docs/project-information/20-finewine-runtime-spike.md) |

**Expected gain:** small per patch. Their [Cyberpunk 2077 log](https://weirdware.io/aurora/cyberpunk-performance.html) on an M5 Max gives +0.18 FPS for spill-slot reuse and +0.95 FPS for a fixed 128 KB L1 lookup cache, both near 47 FPS. Do not port spill-slot reuse (#21): it was closed, and an earlier version lost 4.6%.

## Delivery

- New FEX patches go in `patches/fex`, one purpose each, with an entry in [patches/README.md](../patches/README.md).
- Write results, including failures, as a new numbered doc in `docs/project-information`. Update the disk cache section of doc 53.
- State commands, hardware, OS, run count, median and spread. Keep raw logs, prefixes, caches and machine paths out of Git.
- Run `python3 -I tests/check-local-fork.py` and `git diff --check`. If the Identity V profile is affected, also run `python3 -I -B tests/check-identityv-build.py`.
- Do not commit, push or replace the live runtime without the owner's approval.

## Checklist

- [ ] Owner chose two games and approved starting them
- [ ] Stage 0 table and verdict
- [ ] Stage A key and salt, relocation audit, tests, cold and warm numbers
- [ ] Stage B, only if a CPU limit was found
- [ ] Stage C test program, then go or no-go
- [ ] Results doc written, doc 53 updated
