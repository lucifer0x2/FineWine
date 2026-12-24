# Rejected approaches

One line each, with the reason and the source. Reviving one needs the owner's approval.

| Approach | Why not | Source |
| --- | --- | --- |
| Ask for the drawable after the commit in DXMT | Same frame rate and latency at 120 a second and without a limit | [Task 005](../tasks/005-performance-rewrites-for-120-fps.md#leave-alone) |
| Rewrite how DXMT records and encodes commands | At about 550 draws the program's thread spends 0.3 ms a frame | [Task 005](../tasks/005-performance-rewrites-for-120-fps.md#leave-alone) |
| Remove the copy after MetalFX | Costs about 0.17 ms, and SUPER needs that pass | [Task 005](../tasks/005-performance-rewrites-for-120-fps.md#leave-alone) |
| Rewrite MSync | An uncontended wait takes 0.03 to 0.04 µs | [Task 005](../tasks/005-performance-rewrites-for-120-fps.md#leave-alone) |
| Turn on FEX's disk cache as it is | Not sound yet | [Task 004](../tasks/004-fex-cache-and-cpu-hot-paths.md) |
| Normal priority for DXMT's pipeline workers, raised only while the encoder waits | They start late: longest frame 69 to 111 ms against 57 to 66 ms. Every task today comes from a draw. Try again with the second queue of B3 | [Task 005](../tasks/005-performance-rewrites-for-120-fps.md#package-b--dxmt-pipelines), B2 |
