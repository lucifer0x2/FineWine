# Local fork policy

- Reply in Vietnamese. Write project files and technical notes in English.
- Use only this fork by default. Do not fetch, merge, cherry-pick, synchronize or otherwise import changes from the original FineWine project unless the user explicitly requests the specific update.
- When an import is requested, review the requested diff and dependencies first. Preserve local-only updates, separate app identifiers and the absence of reporting endpoints. Run the local policy checks after the import.
- Before selecting or using a third-party source whose safety is uncertain, ask the user for explicit approval and wait for their answer. Identify the source, why it is needed, and what remains unverified. This includes dependencies, repositories, downloads, binaries, scripts and services.
- Preserve the original license, attribution and historical records. Keep user data, keys and private build products out of source control.
- Identity V uses `scripts/build-finewine.sh identityv` with the selected pins in `finewine-sources.lock`. Read `scripts/identityv/README.md` and run `python3 -I -B tests/check-identityv-build.py` before changing this profile. Keep the live runtime unchanged until separately verified.
- Run `python3 -I tests/check-local-fork.py` before delivery. Use isolated test directories and local Swift tools. Never start Wine, run guest programs or publish a release as part of the policy check.
