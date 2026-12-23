# What costs frames at 120 FPS

Small programs that each isolate one cost of the runtime. [Task 005](../../tasks/005-performance-rewrites-for-120-fps.md) has the results and what to do about them. They show what a change gains in its own area. They do not predict a game's frame rate.

## Through the runtime

Needs Apple Silicon, Zig with MinGW and an ARM64 FineWine Runtime with FEX and DXMT. Nothing is downloaded and nothing appears on the screen. Products stay in the ignored `build/perf/`.

```sh
tests/perf/run.sh /absolute/path/to/Runtime                 # all, about 90 s after the first run
tests/perf/run.sh /absolute/path/to/Runtime fill waits      # only these
```

| Test | Program | Question |
|---|---|---|
| `reads` | [code-cache.c](code-cache.c) | Does a file read on one thread hold up the first call of a function on another? |
| `fill` | [code-cache.c](code-cache.c) | How long is the frame in which FEX throws its translations away? |
| `draws` | [draws.c](draws.c) | What does write-combined memory cost an x64 program that draws with Direct3D 11? Also with 256 bytes, 4 KB and dynamic textures, written by integers and by vectors, because FEX orders only integer stores |
| `waits` | [waits.c](waits.c) | How late do `Sleep`, waits and timers end, on threads of different priority? |

- Keep the machine quiet and run one test at a time. Compare rows of the same run, not of different days.
- The first line of the output names the FEX and `d3d11.dll` that were measured. Quote it with the numbers.
- A prefix keeps its own copy of the emulator. `run.sh` makes a new prefix when the Runtime has another `xtajit64.dll`. `tests/idvbench/run.sh` does not: remove its `build/idvbench/prefix.*` after replacing FEX in a Runtime.

## Native

They need neither Wine nor a prefix. Each file has its build command at the top.

| Program | Question |
|---|---|
| [pipelines.swift](native/pipelines.swift) | Does Metal build pipelines in parallel, also those with mesh functions? |
| [code-alias.c](native/code-alias.c) | How fast is changing code through a second, writable mapping, and does macOS allow it? |
| [present.swift](native/present.swift) | Does asking for the drawable before the commit cost frames or latency? Opens a small window on the second display. |
