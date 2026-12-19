# Conventions

## Commits

Plain, descriptive subject lines in English; no Conventional Commits prefixes. A release commit
starts with the version and lists what it contains. Examples:

- `0.1.0: thread stacks, memory log, crash capture`
- `Thread stacks: honour a named reserve`
- `Research: who owns the empty 8 MB blocks`

One finished fix or plan item is one commit. Work on `main`; use a short-lived branch only for
an experiment that may be thrown away. No AI attribution in commits, tags, PRs or release notes.

## Versions and releases

- Semantic versions. Once the DLL exists the version lives in two places that must match: the
  top `## x.y.z` heading of `CHANGELOG.md` and `ENGINEFIX_VERSION` in `src/version.h`.
- Tag `v<version>`; GitHub release title `BioShock Infinite Engine Fix <version>`. The zip extracts
  straight into the game folder. Releases start as drafts until the owner has tested them.
- Release notes: what the player notices, how to turn each part off, the exact game build tested.

## Fixes and evidence

- Every runtime patch gets a `docs/fixes/` entry: symptom, addresses (as RVAs, the exe has
  ASLR), original bytes, how it was verified, how to turn it off.
- Patches verify the original bytes before writing and skip themselves on a mismatch.
- In-game results and probe output go to `docs/validation/`.
- Plans, status and handoffs live in the Mind Palace (project `bioshock-infinite-enginefix`), not in
  tracked files. `docs/local/` and `docs/plans/` are git-ignored personal notes.

## Language

English in code, comments, docs and commit messages. Chat with the owner in Norwegian.
