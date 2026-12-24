# Agent log

Dated entries at assignment, result, blocker and stop points. Newest last. Rules: [AGENTS.md](../../AGENTS.md).

### Project rules — 2026-12-23

- Merged the owner's shared rules template into `AGENTS.md`. The fork policy is unchanged. `tasks/` stands in for `PLAN.md`; the owner's stricter file sizes replace those of the template.
- Added this log and [REJECTED-APPROACHES.md](../REJECTED-APPROACHES.md).

### Task 005 — 2026-12-23

- Assigned: [tasks/005](../../tasks/005-performance-rewrites-for-120-fps.md) on the MacBook Pro (M3 Pro). The baseline comes before any change.
- The owner agreed to builds and to installing 3DMark Steel Nomad Light for macOS and Windows as a reference at equal resolution. Builds are listed in `build/CLEANUP.md` and removed at the end.
- Baseline of the M3 Pro (macOS 26.7.3, FEX 60e54e47, d3d11 f4818378), two to three rounds. One foreign process used a full core throughout, but the rounds agree. All three problems show, mostly worse than on the M5:
  - `fill`: longest frame 87 to 89 ms with 1,500 functions, 342 to 369 ms with 6,000.
  - `reads`: 363 to 384 ms with both, 69 to 70 ms with one of the two.
  - `draws`, new constants: 7.2 to 8.3 ms, cached 3.6 to 4.5 ms. Rounds differ by about 9%, so smaller gains do not show.
  - `waits`, p99 of `Sleep(7)`: 1.8 ms late on a normal thread, 28 ms on a below-normal one. Compare p99, the median of the latter varies.
- Steel Nomad Light uses Direct3D 12 or Vulkan and reports an average, so it cannot judge packages A to C. It is only a reference for the GPU path, at 2560x1440 with MetalFX off.
- Assigned the small steps: A0 to A2, B0 to B2 (with the baseline of `d3d11-pipelines.c` and `tests/idvbench`), C1 to C3.
- Steel Nomad Light put on hold by the owner before anything was downloaded. The owner is looking for another reference: a native Metal build and a Windows build with Direct3D 11 (DXMT's path), the same fixed render size, and frame times or a 1% low instead of only an average.
- The owner chose CrossBench3D by Virtex Edge Design as the reference. Bringing Direct3D 12 (vkd3d-proton) into the runtime was raised and withdrawn the same day; nothing was changed for it.
- Package A, small steps, accepted after review and a rerun of all its tests: `patches/fex/0026` to `0029`, tests `code-read.c` and `code-rewrite-churn.c`. `reads` with both 355 to 392 ms before, 69 to 76 ms after. `fill` keeps one long frame of 85 to 90 ms (1,500 functions) and two of about 340 ms (6,000), which is what A3 is for. Open: 0029 and suspended threads; `bench.c` generated code 2 to 3% slower in three rounds, cause unknown.
- Package B, small steps, reviewed: `cached-dynamic`, `index-key`, `worker-growth`, `worker-exit` and `queue-time.patch` in `scripts/identityv/render`. 256 bytes of constants by integer stores 39 ms before, 3.8 ms after for 10,000 draws. Worst first frames with ten new pipelines each 97 to 116 ms before, 57 to 66 ms after. The case with 150 at the default steps did not change (33 to 34 ms), which is what B3 is for.
- Found, not fixed: in DXMT with a geometry shader, `DrawIndexed` right after `Draw` without a state change keeps the pipeline without indices and draws wrongly.
- CrossBench3D 0.3.3 (Windows build 193, macOS build 164) is in `build/perf-crossbench`, no benchmark run yet. The Windows x64 version starts on Direct3D 11 through DXMT at 2560x1440 and stops at its terms of service, which only the owner may accept. The macOS version has an ad-hoc signature and no notarization, so it was not started. Both must run in the offline sandbox there: the program sends analytics at every start and uploads results to a public site. Repeat with `build/perf-crossbench/windows.sh RUNTIME LABEL`.
- 0029 revised: its first version could hang 32-bit programs that suspend threads. The thread list now has its own lock. Open and older than this task: suspending a 32-bit thread during `VirtualProtect` can still hang (old FEX 4 of 6 runs, now 1 of 6). Marking lock holders in WOW64 as ARM64EC does should fix it, as a patch of its own.
- Package A back in work: in the coordinator's rerun `code-rewrite-churn` for 32-bit hung in 1 of 3 runs with the revised 0029. Everything else passed. The earlier entry "accepted" holds for 0026 to 0028 only.
- The terms of CrossBench3D are accepted. Decided: run both sides in the offline sandbox, the macOS app also without access to personal folders. No account, no upload.
- Package C, small steps, reviewed: `patches/runtime/0167` to `0169`, test `timed-waits.c`. Worst p99 of the `waits` test 0.19 ms in five runs, before up to 28 ms, none early. In work: the cost for polling threads (752 to 982 ms CPU), and the build scripts, because `mktemp -d` ignores TMPDIR inside the sandbox and stops the official build. The private build `idv.gt5sxHEA` is incomplete and no candidate.
- For every baseline record `sysctl machdep.user_idle_level`: macOS doubles its delays when nobody uses the Mac.
- Found, not fixed: four programs started at once without a server hung in 4 of 8 tries, old and new runtime alike (`receive_mach_port` in `server/mach.c`).
- Package A: cause of the 32-bit hang found with recorded lock states: a thread suspended or terminated while it held an emulator lock. Fixed in `patches/fex/0030`, which also ends the older `VirtualProtect` hang named above. An independent review of 0029 and 0030 and the coordinator's rerun are running.
- Found by reading, not fixed: suspending an x64 thread while it exits writes to freed memory (`SuspendDoorbell`), older than this task.
- The independent review found that 0030 can leave its marks on the wrong threads when another process changes this one's memory (Pre and Post handled by two threads), confirmed in the source. Package A is back in work on that and on `SuspendAllThreads`. The remaining findings are older and will be listed here with the result.
- Package C, small steps, accepted: `machdep.user_idle_level` is cached, the build scripts keep temporary files and Metal's module cache inside the build (`scripts/identityv/metal.sh` is new). `waits`: 88 of 90 rows under 0.2 ms at p99, two server timers at 0.24 and 0.26 ms, so the acceptance line is missed narrowly; none early. CPU of a prefix with eight polling threads +6.8% over four alternating rounds, about +39% for those threads alone, idle +0.3% (noise). `build/idv.gt5sxHEA` now passes `verify.py`, but was built step by step; the candidate comes from a full official build.
- CrossBench3D measured, Pagoda Garden, 2560x1440 on both sides (proved by the score formula), VSync off, no upscaling, offline. The runtime "now" reaches 81.4% of native Metal by average frame time, the same in both display states. macOS switches by itself between free frame delivery and the 120 Hz grid, so only runs of the same state may be compared. Statistics recomputed from the raw frame times:
  - free: native 107.7 FPS, p99 16.7 ms (2 runs); now 87.7 FPS, p99 20.1 to 20.9 ms (3 runs).
  - grid: native 104.6 FPS, p99 16.7 ms (4 runs); now 85.2 FPS, p99 20.8 ms (3 runs).
  - First start of "now": a compile phase of 13.5 s before the score, longest frame 1187 to 1208 ms (3 runs). Stall fixes should show there.
  - For the candidate: `NATIVE=0 build/perf-crossbench/plan.sh RUNTIME improved`. Start neither version outside the sandbox, unsent analytics wait on the disk.
- The official build for the candidate runs in `build/idv.3ZXqQKQy`.
- Package A: 0030 redesigned after the review, 0031 new (an x64 program that ended a thread of another process crashed). The author reports 0 hangs in 60 runs for 32-bit and 30 for x64 of both stress programs, also with busy cores. The coordinator's rerun and a second review are under way.
- Older and still open in FEX, found by reading: ThreadCreationMutex and CodeInvalidationMutex in opposite order on 32-bit faults; a starting thread that the end of the program kills while it holds the lock; two x64 threads that both call `NtTerminateProcess(0)` directly.
- Second review of 0030 and 0031: no blocking defect, the earlier findings 1, 2, 5 and 6 are solved. Accepted as rare and left open, all in the emulator's handling of memory calls and exits:
  - A late work item of another process can overwrite a newer protection of the same page. Older, 0030 widens it a little. Fix: ask for the current protection under the lock, as `HandleSectionMap` does.
  - A 32-bit thread can be suspended while it still holds unprocessed work items. Fix: a `SuspendBlocker` around the loop.
  - Wine drops work items silently when its 16 KB list is full, without asking for a complete flush.
  - The lock inversion on 32-bit faults and the starting thread at process exit, as above.
- Package A, small steps, accepted: `patches/fex/0026` to `0031`. Coordinator's rerun beside the build: 31 of 31 tests pass, `code-rewrite-churn` and `code-cross-process` 0 hangs in 10 runs each for 32-bit and x64.
- Candidate built: `build/idv-render.wKEI5eeH/Runtime` (FEX dcbe0c60, d3d11 904d8619) on the official full build `build/idv.3ZXqQKQy`, which ran in one sequence and passed `verify.py`. Its sources equal the reviewed ones. Package C's private build was removed.
- Next: function tests without a window, then compare on a quiet machine: `tests/perf/run.sh`, `d3d11-pipelines`, `tests/idvbench`, CrossBench3D with `plan.sh`.
- Candidate: all 21 function tests pass (FEX x64 and 32-bit, timed waits and MSync on three architectures, D3D11 offscreen).
- Candidate against "now", M3 Pro, quiet machine, order old, new, new, old. Raw data in `build/perf/candidate-m3pro-2026-12-23`:

  | Test | Now | Candidate |
  | --- | --- | --- |
  | `reads`, both | 307 to 315 ms | 68 to 70 ms |
  | `fill` 1,500 functions: frames over 8.33 ms, longest | 4, 81 to 83 ms | 1, 78 ms |
  | `fill` 6,000 functions | 4, 319 to 333 ms | 2, 322 to 332 ms |
  | 10,000 draws, new constants (32 bytes, mixed stores) | 6.8 to 7.1 ms | 3.7 to 3.8 ms |
  | 10,000 draws, 256 bytes by integers | 38.5 to 39.3 ms | 3.7 to 3.8 ms |
  | 500 dynamic textures by integers | 126 to 130 ms | 0.7 to 0.8 ms |
  | `Sleep(7)` p99, normal and below normal | 1.8 and 28 ms late | 0.05 and 0.05 to 0.06 ms |
  | ten new pipelines at a time, first start: longest frame | 107 to 112 ms | 58 to 60 ms |
  | the same, second start | 11 to 12 ms | 7 to 12 ms |
  | `idvbench` GPU median, total | 8.21 and 8.25 ms | 8.22 and 8.23 ms |

  Pictures of `d3d11-pipelines` are identical between both runtimes.
- Defect of the candidate: on the first thread one wait of a waitable timer ends 48 to 52 ms late in both rounds, before at most 1.5 ms. 0168 is back in work.
- For B3: on the second start no wait was over 4 ms in any run, because shaders come from the database and pipelines from Metal's cache.
- CrossBench3D for the candidate had to be started again (the window driver's session had ended).
- CrossBench3D, candidate, same display state (grid), averages recomputed from raw frame times: native 104.6 FPS (5 runs), now 85.2 FPS (4 runs, one of them as a control right after the candidate), candidate 85.2 FPS (3 runs). p99 20.83 ms for both runtimes, 16.67 ms native. First start: longest frame 1204 ms against 1208 ms. The test is limited by the GPU and by Metal's compiler, so the candidate changes nothing here, as expected.
- Counters in a first start of CrossBench3D with the candidate (checked that they reach the log): the code buffer was never replaced. 185 pipelines compiled by Metal, 69 waits with 2.3 s together, longest 137 ms, of which Metal's compiler 112 ms.
- Decided for now: A3 and B3 are not started. A3: the one real program measured never fills the buffer. B3: on a second start no wait was over 4 ms, and it cannot help content that was never seen before. Both come back if counters from a real game say otherwise.
- Package C accepted as it was: 0168 is not at fault. The wait of 50 ms is wineserver saving the registry every 30 s, if keys changed, in its only thread (`periodic_save`, `system.reg` of 3.3 MB, 50.5 ms by stopwatch). The runtime before stalls too, 48.3 ms, only outside the `waits` rows. Every server call waits meanwhile. The candidate stays valid.
- A draft that saves on a thread exists (`build/perf/draft-0170`, `server/registry.c` +206/-38): worst server timer 1.15 ms in 8 rounds instead of 22 to 51 ms. Not taken: it touches users' registry files, and a kill during a save, a full disk and a race check are untested. It is a decision for the owner.
- `waits` with maxima: p99 at or over 0.2 ms in 10 of 390 rows, worst 0.42 ms.

### Overnight — 2026-12-23 to 24

- Mandate of the owner: full authority to decide. Two goals: the game has to stay stable, and the gap in average FPS to native Metal has to shrink. Changing how Wine keeps its registry is allowed, and so is opening the game and testing in its training room. After every large piece a subagent reviews it.
- Not covered, so not done: push, account or payment actions, log-in on the owner's behalf, matches against other players, changes to the installed app or its prefix.
- Everything created is in `build/CLEANUP.md`. The owner approves the removal of older folders.
- Plan and state: `build/overnight/PLAN.md`.
- Reviews and research go in parallel to a second assistant (read-only) and to one subagent, and a finding counts once it is confirmed in the source.
- Review of the five commits (code-review skill, and a second reader for the waits and the DXMT patches): no blocking defect, no early end and no lost wake in the waits. Found and in work: the pipeline key ignores the stream output layout (older, made likelier by `index-key`), an allocation in the exit loop of FEX 0030, trace sums, and six points where patches or scripts can be merged or dropped.
- Cause of the gap to native Metal in CrossBench3D, measured with Metal System Traces of both sides: the GPU is busy 99% of the time on both, 11.6 against 10.25 ms per frame, almost all fragment work. The CPU path (FEX, Wine, recording) cannot raise the average FPS of this scene. Both sides run the same passes. On the Direct3D side every typeless colour target has lost its lossless compression (PixelFormatView), all attachments are loaded and stored, and the frame ends with two more full-screen passes. Largest differences: main pass +1.1 ms, uber pass +0.37, end of the frame +0.35, SSAO blurs +0.23, decals +0.23; the SSAO main pass is 0.84 ms faster on our side.
- Refuted: the frame latency. 2.4 frames are in flight on the Direct3D side, 2.5 native, and the GPU has no idle time.
- Main cause of the slower pixel shaders, measured offscreen: divisions. airconv marks an operation as fast only if the shader declares refactoringAllowed, which Unity's shader model 4.0 output never does, so Metal's compiler rounds every division correctly with about 40 more instructions. A native shader compiled in safe mode costs the same as ours (3283 and 3331 instructions, 0.923 and 0.914 ms). In work: allow a reciprocal for divisions only, with a measured error.
- Lost compression is worth about 0.34 ms per frame in CrossBench3D (one run without the unused PixelFormatView). Needless loads are worth nothing (11.37 against 11.35 ms without 102,058 of them). Heat did not falsify the native numbers.
- Identity V with the candidate, in a clone of the app and its profile: starts and draws, five starts, no crash. It stops at the log-in dialog, which nobody but the owner may answer, so there are no numbers from the training room yet. From the title screen:
  - The code buffer fills once in every start, 14 to 19 s after launch, 582,600 blocks, while the game loads (3 of 3). So a real game does fill 128 MB, and A3 is open again until it was measured during play.
  - About 30 s after the start one frame takes 50 to 67 ms (4 of 5 starts), which fits wineserver's registry save. 0170 is worth finishing.
  - The client limits itself to 60 FPS: its main thread waits about 80% of the time, the GPU needs 2.2 ms a frame.
  - After an update of the runtime, the first start of an existing prefix runs with the new `ntdll.dll` and the old `xtajit64.dll` (tested on a copy): Wine cannot replace a DLL that is in use and puts it off to the next start. FineWine's app copies both FEX DLLs before a start (`PrefixService.refreshEmulator`), the separate Identity V launcher does not. It needs the same step before it gets a runtime with a new FEX.
  - Final count: 7 sessions at the title screen (4 candidate, 3 "now"), no crash, 60 FPS median in both, one frame of 48 to 67 ms at 30 to 31 s in all of them (registry save). At most 6 pipelines were built, so nothing speaks for B3 yet. Play in the training room is untested until the owner logs in.
  - The longest frame while loading takes 5.5 to 6.5 s with both runtimes. One sample of it: 24% translated code, 23% FEX translating, 16% signals and `mprotect`, 14% file calls, 16% waiting.
  - Settled: Apple's HUD log stopped in some runs because another app's window covered the game, not because of the candidate. macOS's log (`launchservicesd`, SETFRONT) shows it within 0.5 s of each stop. The two CrossBench3D runs that ended early at 23:10:59 and 23:13:00 have the same cause. Check every window measurement that way.
- Divisions with a reciprocal allowed (one patch in airconv, pixel and compute shaders only, not in the candidate yet), CrossBench3D in the display state "free": 11.42 → 10.0 ms, 87.5 → 99.8 FPS (2 and 3 runs, at most 1% apart), p99 unchanged at 19 to 21 ms. Native reaches 107.7 FPS there, so the runtime goes from 81% to 93% of it.
- Lossless compression kept on typeless color and depth targets (patch written, not in the candidate yet), CrossBench3D in the display state "grid": 11.75 → 11.37 ms, 85.0 → 87.9 FPS (three runs with the patch, 11.365 to 11.380). Test pictures are equal byte for byte. Not measured together with the division patch yet, whose numbers are from the other display state. Scattered reads of a compressed R32F texture were up to 2.5 times slower offscreen, so that format is meant to stay uncompressed; one run in CrossBench3D is to confirm it.
- Found: when a program with the Direct3D renderer is ended in the middle of a Metal pass, Metal aborts the process and macOS writes a crash report ("Command encoder released without endEncoding", four times today, first at 17:30, so older than the night's work). Wine ends the thread with `pthread_exit`, which empties its autorelease pool. It costs a crash report at the end, not a running game. Being fixed; whether a normal quit is affected is being tested.
- Second wave, from 02:10: all patches of the night fixed, tested and integrated by three writers (renderer, FEX, Wine), each group read by a second assistant and by one subagent with the code-review skill. No finding that had to block. Taken up from the reviews: depth that was dropped before a reader, a UAV written by the later of two joined passes, a device that could wait for itself, a jump thunk that changed while others ran it (fex 0043), memory calls that a killed thread did twice (runtime 0174).
- Commits: 4e0a589 Wine 0170 to 0174, 45e5a1d DXMT 0022, 38bd128 renderer and tidy-up of its patches, 602c1f6 FEX 0032 to 0049.
- New candidate: `build/idv-render.8agUCJzH/Runtime` on the official base `build/idv.igPHS9JS`, both made by the official scripts in one sequence (36 + 1 minutes). All programs of `tests/runtime` for FEX, Direct3D and Wine that apply pass on it. 400 pipelines and 2,721 texture views draw as before, idvbench differs by at most one step of 255.
- Result, CrossBench3D in the display state "grid", seven alternating runs: native 9.68 and 9.57 ms, new 9.32, 9.32 and 9.32 ms, before task 005 11.70 ms, last evening's candidate 11.69 ms. So 107.3 FPS against 103.9 native and 85.5 before. No other window came to the front during a run. The state "free" did not occur, so the complete runtime is unmeasured there.
- Result, Identity V clone up to the log-in, three sessions with the new patches: no crash, no pause at the save of the registry (25 ms instead of 48 to 67), loading frame 4.7 to 4.9 s instead of 5.5 to 6.2, code buffer never replaced. Play in the training room is untested, it needs the owner's log-in.
- Reasons, numbers, what brought nothing, known defects: [note 62](../project-information/62-direct3d-11-against-native-metal.md).
- Open: play in the training room; the launcher of Identity V (other repository) has to copy both FEX DLLs into the prefix before a start; two late waits of 13 and 19 ms in the first runs of 0170 were never seen again and are unexplained; A4 (a second mapping of the code buffer) would shorten loading.
- Third wave, 06:08 to 07:20, proposals only, nothing of it is in the candidate: second mapping of the code buffer (A4, it pays), three older mistakes of DXMT, a lock that keeps ended processes alive. Results in note 62; patches, tests and reports in `build/overnight/next/{jit,render,exit}` until the owner has decided.
- From about 06:30 the same runtime needed 10.0 instead of 9.32 ms in CrossBench3D, and native Metal was slower by nearly the same share. Likely reason, not proven: a macOS dialog ("Developer Tools Access"), opened by a debugger that an agent tried, lay on the screen from 06:09:56. Never start `lldb` on a program here, and look at the screen before a measurement.
- Fourth step, 07:26 to 08:45: the proposals were repaired after their review (five patches for DXMT now, the ntdll lock with a flag of its own, five points in the second mapping). On the way `start-together.c` hung with the candidate: a new process sends the server two messages, the queue of that port took five, and the server reads it only when a process asks after both. 4 of 92 runs under load hung, 0 of 92 with runtime 0175 (commit 2c99c4d).
- New candidate: `build/idv-render.zihce4Uf/Runtime` on `build/idv.ovKFXPb9`, official scripts again (31 + 1 minutes). Its sources differ from those of the first official build in `server/mach.c` only, so the measurements above stay valid; they were not repeated. All function tests pass again. The first build is deleted. The game was not started with the new one yet, its clone is prepared.
