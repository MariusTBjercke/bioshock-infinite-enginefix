---
name: bsi-release
description: Use when preparing a BioShock Infinite Engine Fix release - bumping the version in both plugins, writing the changelog and release text, building the two zips, and the GitHub release. Not for deciding whether a change is ready (bsi-review).
---

# Release

Two downloads share one version: the engine fix, and DLSS as an addition of its own.

Read first: `docs/conventions.md` ("Versions and releases"), the previous release's text.

## Method

1. **Is it ready?** `bsi-review` has passed, the owner has played with exactly this code, and what is
   unproven is named in the text.
2. **Version.** `git grep` the old one: the changelog's heading, `src/version.h` and the DLSS plugin's
   version move together, also when only one plugin changed.
3. **Text for players.** What they notice, which file to replace, how to turn it off, the game build
   tested. `README.md`, `dlaa/README.md` and `dlaa/dist-files/README.txt` when behaviour changed.
4. **Build and test both plugins from the commit that will be tagged**, then
   `tools\package-release.ps1`. Compare the packed plugin with the one the owner played.
5. **Look inside the zips.** No NVIDIA file, no log, no personal ini; licences and credits are there.
6. **Publish, on the owner's word each time.** Merge to `main`, tag, push, `gh release create`.
7. **Afterwards.** Download both files from the public page and compare them with the built ones.

## Done when

- `tools\check-repo.ps1` passes on the tagged commit, and the downloads are the files that were built.

## Delegating this pass

Spawn a subagent with: "You are the release checker for BioShock Infinite Engine Fix. Load the
`bsi-release` skill and check that <version> is ready: versions, changelog, texts and the contents of
both zips. Report what is missing. Do not edit, tag, push or publish."
