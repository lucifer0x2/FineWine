# Task 002 · Faster NNAO

State at 2026-12-22, branch `research/faster-nnao`. Read [AGENTS.md](../AGENTS.md) and [the benchmark README](../tests/idvbench/README.md) first. Reply in Vietnamese, write files in English.

The other half of this task moved to a separate project.

## Machines

| Mac | Use |
|---|---|
| M5, macOS 27.3, a MacBook Air | Editing, short benchmarks |
| M3 Pro, macOS 26.7.3, a MacBook Pro | The only place that can build DXMT. SSH address is in the project memory. |

The link to the Pro is a VPN with about 100 ms latency. A `wineserver` of the installed IdentityV app runs there. Leave it, the app and all runtimes alone.

The runner's `--monitor 1` selects the user's virtual display. Its size, position and refresh rate changed once during the day, so read the `Display` line of each run.

## Faster NNAO

Measured in an offline Metal lab on the M5, four benchmark frames, median GPU time. Error is the mean difference from the average of all 16 sampling phases, on a 0–255 scale, frame 240.

| Variant | ms | Error |
|---|---:|---:|
| Shipped | 1.52 | 0.41 |
| **I: chosen** | **0.92** | **0.48** |
| Network at half resolution, plane filter (E) | 0.66 | 0.70 |

The cost is scattered texture reads, not arithmetic: 16-bit math alone saved 6%. Variant I runs the network at full resolution, rebuilds the surface from depth, reads its 16 neighbours from a half-size geometry texture, packs normal, distance and occlusion in one RGBA16F target and filters with a 5×5 plane-aware kernel. It also removes most of the horizontal bands on the ground. Computing the foreground reference once in the vertex stage is exact and saves 0.04 ms.

Source: passes `vs_ref`, `a_geometry` (half size), `g_occlusion`, `i_shade` in `build/idvbench/lab/{new,new2,new3}.metal`, driver `lab4.swift`. That folder is ignored by git and exists on the M5 only.

Next:

1. Port it to `scripts/identityv/render/{Live.metal,Live.hpp,Occlusion.metal}`. Keep the split view, strength, classic SSAO flag and fence handling. The weights need a `half4` copy from `embed.py`.
2. Build with `scripts/identityv/render/build.sh BASE --graphics` on the Pro, where `build/idv.DfKBtpQB` is the completed base. Building there was offered, **not yet approved**. Ask first. Leave its installed app and existing runtimes alone.
3. Copy back only the changed files. A full copy is 1.1 GB, but only 3 of 2,330 files differed last time.
4. Measure with `--effects nnao --pace free` against the README table (NNAO row 7.28 ms, 1.72 ms over `off`), then compare pictures.

## Working rules from the user

- Do not put pictures in the chat. Give a file link.
- Never use `pkill` or `killall`. Verify a PID, then stop only that one.
- Commit only when asked, as `Lucifer Dev`, with no AI attribution.
- Ask before using an uncertain third-party source.
- The imported NNAO weights in `build/idvbench/lab` must not be published.
