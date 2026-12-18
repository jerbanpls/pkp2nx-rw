# Contributing to PKP2NX

Bug reports, ideas and pull requests are welcome.

## Reporting a problem

Open an issue with the **Bug report** form. It asks for your PKP2NX version,
your computer and Switch, what happened, and the logs (in the desktop app:
Console, fetch logs, then attach `last.log`).

Never attach or link game files, keys, saves, NSPs or dumps. PKP2NX is only
for games you own and dump yourself; issues that ask how to get games or keys
are closed.

## Pull requests

1. Fork the repository and branch from `main`.
2. Build and check as [docs/building.md](docs/building.md) says, and run
   `./scripts/check-public-tree.sh`.
3. Open the pull request and fill in its checklist.

Every pull request is reviewed and merged by the maintainer; `main` takes
changes only through an approved pull request. CI runs on a fork's pull
request after the maintainer approves it.

### Rules

- No game data of any kind: no ROMs, dumps, saves, keys, extracted assets,
  text or memory dumps, and no code generated from the game, a decompilation
  or a leak. Facts about formats and hardware are fine.
- Third-party code only under a licence compatible with GPL-3.0-or-later,
  with its licence file and notices kept, listed in
  [docs/licences.md](docs/licences.md) and `scripts/collect-licenses.py`.
- Say what you tested and on what. Do not claim a test you did not run.

By contributing you agree that your work is licensed under the project's
licence, GPL-3.0-or-later.
