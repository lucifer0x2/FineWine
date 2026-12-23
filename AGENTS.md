# FineWine local fork — working rules for agents

Loaded into every session (Claude Code, Codex): rules, current status and references only.
Active log: [docs/agents/LOG.md](docs/agents/LOG.md). Rejected approaches: [docs/REJECTED-APPROACHES.md](docs/REJECTED-APPROACHES.md).

## Local fork policy

- Reply in Vietnamese. Write project files and technical notes in English.
- Use only this fork by default. Do not fetch, merge, cherry-pick, synchronize or otherwise import changes from the original FineWine project unless the user explicitly requests the specific update.
- When an import is requested, review the requested diff and dependencies first. Preserve local-only updates, separate app identifiers and the absence of reporting endpoints. Run the local policy checks after the import.
- Before selecting or using a third-party source whose safety is uncertain, ask the user for explicit approval and wait for their answer. Identify the source, why it is needed, and what remains unverified. This includes dependencies, repositories, downloads, binaries, scripts and services.
- Preserve the original license, attribution and historical records. Keep user data, keys and private build products out of source control.
- Identity V uses `scripts/build-finewine.sh identityv` with the selected pins in `finewine-sources.lock`. Read `scripts/identityv/README.md` and run `python3 -I -B tests/check-identityv-build.py` before changing this profile. Keep the live runtime unchanged until separately verified.
- Run `python3 -I tests/check-local-fork.py` before delivery. Use isolated test directories and local Swift tools. Never start Wine, run guest programs or publish a release as part of the policy check.

## Working rules

- `tasks/` holds the plans and takes the place of a `PLAN.md`. Read the task file before implementing or defining new work. Each one is a complete handoff: goal, scope, branch, acceptance, how to verify, authority.
- The main session coordinates and accepts. Give implementation, measurement and research to subagents, one writer per set of files; they do not delegate further. Check their diff and rerun the deciding command before reporting a result.
- Verify exactly the affected area; record the command and the observed result. Never claim a pass you did not run.
- Keep other contributors' changes intact. Commit and push only when asked, as `Lucifer Dev`, without AI attribution in commits, pull requests, tags or release notes.
- Before adding a dependency or a major design, read the rejected approaches. Reviving one needs the owner's approval.
- Never use `pkill` or `killall`. Find a PID, check that you started it, and stop only that one.

## Repository hygiene

- This repository is public: no secrets, account data, private weights, logs or machine-specific paths in tracked files.
- Track sources, tests, conclusions and rerun commands. Keep build products and measurements in the ignored `build/`.
- Tests use synthetic fixtures and disposable prefixes. Leave installed apps, their prefixes and their processes alone.
- Before a build, download or install, add it to `build/CLEANUP.md` (ignored): path, content, needed until. When the task ends, remove only what is listed there as created by the task.

## Architecture

- Survey responsibilities and public interfaces before changing a feature. Keep modules focused, with small, explicit interfaces.
- Handwritten files: aim for 100 to 200 lines, review the split above 250, avoid more than 350. Generated files, configuration, patches and vendored code are exempt.
- One patch, one purpose, with an entry in [patches/README.md](patches/README.md) and, where it can be tested, a program in `tests/runtime`.
- Refactors keep behavior and interfaces, update imports and tests, and avoid dependency cycles.

## Log and memory

- Keep this file under 120 lines and 10 KB (`wc -l -c AGENTS.md`). Replace "Current status", do not append to it.
- Append dated entries to the log (`### <task> — YYYY-MM-DD`) at assignment, result, blocker and stop points. Link reports instead of copying them.
- At about 300 log lines, delete closed entries after moving dropped approaches to the rejected list.

## Current status — 2026-12-23

- Active: [task 005](tasks/005-performance-rewrites-for-120-fps.md), rewrites for 120 FPS, on `perf/120-fps`, uncommitted. The small steps of packages A, B and C are written and measured in one candidate. Numbers and open points are in the log.
- The candidate is `build/idv-render.wKEI5eeH/Runtime` (local). Open for the owner: counters from the real game, the draft against the 50 ms registry stall, commits.
- A3 and B3 are not started, because the counters give no reason so far. Counters from the real game need the owner's agreement.
- Reference benchmark: CrossBench3D, only inside its offline sandbox. Tell the owner before any benchmark or window.

## References

| Path | Read when |
| --- | --- |
| [tasks/](tasks) | Before any implementation. |
| [docs/agents/LOG.md](docs/agents/LOG.md) | At session start (open entries) and at every log write. |
| [docs/REJECTED-APPROACHES.md](docs/REJECTED-APPROACHES.md) | Before adding a dependency or a major design. |
| [docs/project-information/](docs/project-information/README.md) | For how a subsystem works and why. |
| [patches/README.md](patches/README.md) | Before touching a patch. |
| [tests/perf/README.md](tests/perf/README.md) | Before measuring performance. |
