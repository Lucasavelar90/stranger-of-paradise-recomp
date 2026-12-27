# Contributing

Welcome! This is an early, unofficial research project. Documentation, independent technical analysis, reproducible tests and original patches are all useful.

## What helps most

Read [STATUS.md](STATUS.md) and [ROADMAP.md](ROADMAP.md) first. At present, graphics correctness and reproducibility matter more than raw FPS.

1. Search existing issues before starting duplicate work.
2. Describe the problem, the exact game version (v1.00 or v1.32), device, Android version, driver and test build.
3. Provide the smallest reproducible test case and expected versus observed behavior.
4. For fixes, keep pull requests focused and explain why the change works. Include test evidence and known regressions.
5. Label speculative findings as hypotheses. A workaround is not a demonstrated root-cause fix.

## Game versions and copyright

Use your own lawful copy of the game. Version research is welcome, including v1.32 compatibility metadata and independently obtained test results. Do **not** upload or link to PKGs, patches/updates distributed without permission, decrypted executables, PRX files, game-derived generated code, ROMs, textures, extracted assets, keys or full game dumps. Do not solicit those files in issues or discussions.

Only submit code or documentation you have the right to contribute. Preserve upstream copyright and license notices. Identify the source, commit and license of any reused patch before submitting it. This repository does not grant a license to proprietary game content.

## Test report checklist

Use [ISSUE_TEMPLATE.md](ISSUE_TEMPLATE.md). Remove account names, device serial numbers, paths revealing personal data, credentials and unrelated log content. Share only the minimal relevant diagnostic lines. A screenshot or short recording may be useful if it contains no identifying information.

## Community conduct

Be respectful. Discuss technical decisions and evidence rather than attacking individuals. Credit contributors and upstream maintainers. Keep issues focused on this project; piracy requests and abusive or unrelated content will be removed.

## Sending a change

Fork the repository, create a focused branch from `main` and open a pull request. For large changes, describe your approach in an issue first. See [BUILD.md](BUILD.md) for toolchains and private dependency boundaries.

- Run `python -m unittest discover -s tests -v`. For player changes, rebuild Controller Lab and report the device, mapping and lifecycle steps tested.
- For performance work, attach small sanitized tables with frame counts, elapsed time and p95. Record scene and output dimensions separately. Include failures and compare matched runs in both orders.
- For renderer changes, verify the arena through a storm and compare both field entry paths. State which checks remain untested.
- For upstream patches, name the base commit, include the applicable notices and run `git apply --check` on a clean base. Review the staged diff for private files before pushing.

A game copy is unnecessary for controller tests, documentation, build tooling and analysis of the published CSV.
