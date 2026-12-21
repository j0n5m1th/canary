---
name: canary-release
description: Prepare, check, cut or troubleshoot a Canary firmware release (scripts/release.py, VERSION, RELEASE_EPOCH, CHANGELOG.md, the release.yml workflow, the signed web-flasher files, the draft GitHub Release). Use whenever asked to release, ship, tag, bump the version, write release notes, build or verify a signed release, run the release checklist, roll back or hotfix a release, deal with a release rc, or work out why the Release workflow failed. The full procedure is in docs/releasing.md at the repo root.
---

# canary release

The procedure, the checklists and the troubleshooting table are in
[docs/releasing.md](../../../docs/releasing.md): read it first and follow it; do not rediscover the
pipeline from the workflows. This skill is the short version for an agent.

## Facts to keep straight

- Only the default board, `amoled164`, is released. LCD147 is a Reference board: CI builds it, the
  release tooling does not.
- The version is the repo-root `VERSION` (semver, or `X.Y.Z-rc.N`); the tag is `v` + VERSION;
  `RELEASE_EPOCH` goes up by one on every `bump`.
- The signing private key exists only as the GitHub secret `CANARY_RELEASE_KEY` (and the owner's
  offline copy); the public key is in `site/public/release-config.json`.
- A tag push builds, signs and verifies in `release.yml` and creates a DRAFT Release; the owner
  reviews it. The only thing automation publishes is the site: the `deploy` job in `release.yml`
  deploys it to Cloudflare on a final-release tag, and only when the repository variable
  `CLOUDFLARE_DEPLOY` is `true`. By hand: `npm run stage-site -- <release-dir>`, then
  `npm run deploy`, in `site/` (docs/releasing.md, "Hosting the site").
- With no `v*` tag in the repository, `release.py check` has nothing to compare `VERSION` and
  `RELEASE_EPOCH` against. Continue from the committed values with `bump`, never reset them, and
  keep the same signing key (docs/releasing.md, "The first release in a repository").

## Commands, in order

Run from the repo root on a clean tree.

1. `python scripts/release.py check` (add `--skip-tests` only for a quick look): reports every
   reason the tree is not releasable.
2. Pick the version: semver, only upward (`check` refuses a version that is not greater than the
   latest tag).
3. Write entries under `## [Unreleased]` (must not be empty), then
   `python scripts/release.py bump <X.Y.Z|major|minor|patch> [--date YYYY-MM-DD]`, review
   `git diff` (VERSION, RELEASE_EPOCH, CHANGELOG.md), commit, PR, wait for green CI, merge.
4. On master with the merge commit checked out: `python scripts/release.py check`, then
   `python scripts/release.py tag`. (`tag --push` or `git push origin vX.Y.Z` starts the release:
   owner's say-so first.)
5. Optional local trial:
   `python scripts/release.py build --key <pem outside the repo> --reproducibility-check`, then
   `python scripts/release.py verify dist/release`. Without a key use `--allow-unsigned`, and never
   publish that output.
6. Release notes preview: `python scripts/release.py notes [--version X.Y.Z]`.
7. After the workflow: check the draft, `release.py verify <downloaded dir>`, archive the
   `release-private` workflow artifact, and hand the publishing and hosting decisions to the owner.

## Do not

- Never create, print, log, paste or commit the signing key or its PEM, and never put a key path
  inside the repo (`release.py` and `release-sign.py` refuse it). Do not run
  `release-sign.py --generate-key` unless the owner asks, and then never show the private part.
- Never commit `dist/`, `build-release/` or anything from `dist/release-private/` (ELF, map).
- Never reuse, move or delete a published tag, and never reuse or lower a `RELEASE_EPOCH`. A bad
  release is fixed with a new patch version.
- Never run two release builds at once in one checkout (they share `build-release/`), and never
  edit files while `release.py build` runs.
- Never push a tag, publish a Release, change repository secrets or settings, or merge a release
  PR without the owner saying so. Creating the local tag is fine; pushing it starts a signed release.
- Never add a workflow that deploys or publishes outside the repository without the owner's
  decision, and never change the `deploy` job to deploy anything but final-release tags.
- Never run `npm run deploy` or `wrangler deploy` (it fetches wrangler and may need a login), and
  never create, request, print or handle Cloudflare tokens. `npm run stage-site` (local) is fine.
- Never edit workflows, `scripts/release*.py` or `CMakeLists.txt` as part of cutting a release:
  report a pipeline bug instead.
- The manual hardware checklist in docs/releasing.md (web flasher on a real board, boot, swipes,
  System menu, Diagnostics Firmware row, reconnect, camera, Systemcore) belongs to the owner.
  Present it; do not claim it passed. CI has no hardware.
- Do not hand-edit `VERSION` or `RELEASE_EPOCH` to fix a failed check; use `bump`.

## When something fails

Look the symptom up in docs/releasing.md's Troubleshooting table. `release.py check` lists all
problems at once. For a formatting failure use the `canary-format` skill; for builds and tests,
`canary-scripts`.
