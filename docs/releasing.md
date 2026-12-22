# Releasing Canary

How a firmware release is made, checked, published and, if needed, rolled back. Order: the
checklist, the reference (release model, setup, hosting, rollback, key rotation), then
troubleshooting.

The tooling is `scripts/release.py` (run `python scripts/release.py <command> --help`),
`scripts/release_manifest.py`, `scripts/release-sign.py`, `scripts/check-release-image.py` and the
workflows in `.github/workflows/`: `ci.yml`, `release.yml`, and the optional checks `extended.yml`
and `fuzz.yml`. Automation publishes only the site (see [What is published](#what-is-published)).
Before the first release from a fresh repository, read
[The first release in a repository](#the-first-release-in-a-repository).

Only the default board, `amoled164` (Waveshare RP2350-Touch-AMOLED-1.64), is released. The LCD147
Reference board is built by the Extended checks workflow (build only, allowed to fail), not by the
release tooling. The Board keeps no persisted settings (configuration comes from the Robot
program over NT4), so a firmware update never has settings to migrate or lose.

## Contents

- [Release checklist](#release-checklist)
  - [Before](#before-a-release-candidate-on-master)
  - [Cutting](#cutting)
  - [After](#after)
  - [Getting a release candidate image onto a board](#getting-a-release-candidate-image-onto-a-board)
- [Reference](#reference)
  - [The model](#the-model)
  - [What is published](#what-is-published)
  - [Repository configuration](#repository-configuration)
  - [The first release in a repository](#the-first-release-in-a-repository)
  - [Hosting the site (Cloudflare Workers static assets)](#hosting-the-site-cloudflare-workers-static-assets)
  - [Telemetry](#telemetry)
  - [Hotfix, rollback, release candidates](#hotfix-rollback-release-candidates)
  - [Key compromise and rotation](#key-compromise-and-rotation)
  - [What CI cannot do](#what-ci-cannot-do)
- [Troubleshooting](#troubleshooting)

## Release checklist

Copy this list into the release PR or an issue and tick it as you go.

### Before (a release candidate on master)

- [ ] `CI passed` is green on the commit that will be tagged, and the **Extended checks** workflow (sanitizers,
  experimental boards; Linux only) is green on it: run it from Actions > Extended checks > Run workflow,
  or label the release pull request `ci:extended`.
- [ ] `CHANGELOG.md` `## [Unreleased]` reads well as user-facing notes (what changed on screen, on
  the wire, in flashing). Those lines are the release notes users see.
- [ ] Decide the version (semver: breaking NT4/wire or behavior change, new feature, fix only).
- [ ] `python scripts/release.py check` passes on a clean tree (it runs the format check and the
  whole test suite with the golden images; `--skip-tests` only for a quick look).
- [ ] **Manual hardware checklist** (cannot run in CI; the owner does it on a real AMOLED164 with
  the release candidate image, see [below](#getting-a-release-candidate-image-onto-a-board)).
  Required unless marked "when relevant":
  - [ ] Flash with the web flasher on **Windows / Chrome**; the board reboots into the new firmware.
  - [ ] Flash with the web flasher on **Android / Chrome** (needs HTTPS; use a tunnel as in [Testing
    from a phone](../site/README.md#testing-from-a-phone), or the live site).
  - [ ] Boot: the `Connecting` splash appears, then the board connects to a real or simulated NT4
    server (a WPILib sim is enough) and shows `Pre-Match`.
  - [ ] Page swipes work in landscape and in portrait (turn the board, or pin
    `/Canary/RenderOrientation`); the page indicator follows.
  - [ ] Long-press the screen (about 0.7 s, a ring fills first) to open the System menu, tap
    Diagnostics: the Firmware row reads `v<version> (<sha>)` and matches the release being cut (no
    `-dev` suffix); the X in the corner (or a swipe right) returns to the page.
  - [ ] In the System menu the last line names the running firmware; press and hold a row and lift
    early: nothing happens; the X closes the menu and the page is unchanged. (Do not hold Update
    firmware to the end unless you mean to flash.)
  - [ ] On a real Systemcore with the robot disabled: hold Restart Robot Code to the end: the robot
    program restarts (console shows `Robot program starting`) and the menu closes. Enable the robot:
    both robot rows are dimmed ("Robot is enabled").
  - [ ] Drop the NT4 server: the splash reads `Reconnecting`; bring it back: the board returns to the pages by itself.
  - [ ] Custom page published over NT4 appears and updates
    (`scripts/publish-page.py --watch examples/pages/<page>.json`), and `--status` shows it `ok` in
    `Pages` and `CurrentPage` once on screen (check this on a release image too).
  - [ ] Camera page with a live MJPEG stream (when relevant: a camera is available).
  - [ ] A run on a real Systemcore: connects, Alerts, Radio and System pages (when relevant: a Systemcore is available).
  - [ ] Unplug and replug USB, and power-cycle: the board comes back to `Connecting` and connects again.

### Cutting

Every release uses `bump`, which moves `VERSION` and `RELEASE_EPOCH` up together.

The steps (`X.Y.Z` explicit, or `major` / `minor` / `patch`):

```bash
git switch -c release-X.Y.Z origin/master
# 1. Write the changes under "## [Unreleased]" in CHANGELOG.md (must not be empty).
python scripts/release.py bump minor            # or patch / major / 1.2.3; --date YYYY-MM-DD optional
#    -> VERSION updated, RELEASE_EPOCH + 1, [Unreleased] stamped as "[X.Y.Z] - date" with a fresh empty one on top.
git diff                                         # review the three files
git commit -am "Release X.Y.Z"                   # open a PR, wait for green CI, merge
git switch master && git pull                    # the merged commit, clean tree
python scripts/release.py check                  # full check; must say: release check ok
python scripts/release.py tag                    # creates annotated tag vX.Y.Z at HEAD (runs check again)
git push origin vX.Y.Z                           # owner's go-ahead; starts release.yml
```

`check` requires, and the workflow enforces: a clean tree, `VERSION` valid and greater than the
latest tag, no existing tag `vVERSION`, a non-empty dated `CHANGELOG.md` section for `VERSION`,
`RELEASE_EPOCH` greater than the latest tag's, `format.py --check` and the full test suite.

Optionally build and verify locally first. The signing key is only needed here, never in the repo,
and the workflow does this again on its own:

```bash
python scripts/release.py build --key /path/outside/the/repo/release.pem --reproducibility-check
python scripts/release.py verify dist/release           # public key from site/public/release-config.json
```

`build` runs a clean release build into `build-release/` (never run two release builds in the same
checkout at once: they share that directory), runs `check` unless `--no-check`, and stages the six
files into `dist/release/` and the symbol archive into `dist/release-private/`. `--allow-unsigned`
makes an UNSIGNED test build that the flasher refuses; never publish one. `dist/` is ignored by git:
never commit it.

On the tag push, `release.yml` runs the job `Build, sign and verify`, then
`Create the draft GitHub Release`. In order, it:

1. Validates the tag name, checks the tag equals `v` + `VERSION` and is reachable from `master`,
   and requires a non-empty `publicKey`.
2. Runs `release.py check --at-tag` (the whole test suite).
3. Writes the secret to a temporary private file and runs
   `release.py build --no-check --reproducibility-check` (two clean builds must be
   byte-identical), then deletes the key.
4. Runs `release.py verify dist/release` and uploads the `release` and `release-private`
   artifacts.
5. On a push only: creates a **draft** Release titled `Canary <version>` with the release files and the
   changelog section as notes. A `-rc` tag also gets the prerelease flag.

A manual run (Actions, Release, Run workflow) is a dry run: everything except creating the
Release. Leave the `tag` field empty to build the commit the run was started on (pick the branch
in the UI; no tag has to exist and none is created), or give an existing tag to dry-run it exactly
as a tag push would. A dry run still signs with the real key (the secret) and uploads the
`release` and `release-private` workflow artifacts.

### After

- [ ] The `Release` workflow is green. Open the **draft** Release and check: the title and notes
  read well, the release files are attached (`canary-<v>.uf2`, `canary-<v>.bin`, `manifest.json`,
  `manifest.sig`, `SHA256SUMS`, `RELEASE_NOTES.md`), no `.elf` or `.map`.
- [ ] Download the draft's files into an empty directory and run
  `python scripts/release.py verify <dir>` and `sha256sum -c SHA256SUMS` there.
- [ ] From the workflow run, download the `release-private` artifact and **archive it** somewhere
  durable (a private drive or release-assets store; Actions keeps it only 90 days). Name it by
  version and build id. Without it a field crash cannot be mapped back to source
  (`scripts/boot-trace-decode.py`, the ELF's addresses).
- [ ] The owner decides whether to publish the Release (publishing makes it public; the prerelease
  box stays as set). Publishing triggers no workflow.
- [ ] A final tag deploys the site from CI (see [Automatic production
  deploy](#automatic-production-deploy)); check the `deploy` job is green. For
  a hand deploy: from the downloaded, verified directory run `npm run stage-site -- <dir>` in
  `site/`, review the staged `dist/`, check it locally with `npm run serve`, then `npm run deploy`
  (owner's say-so).
- [ ] **Flash from the live URL**: confirm it offers the new version, flash a real board on Windows / Chrome, boot it, and
  check the `diagnostics` Firmware row matches the release.
- [ ] Bookkeeping: `VERSION`, `RELEASE_EPOCH` and the tag agree
  (`git show v<version>:RELEASE_EPOCH`); the next `bump` will increase the epoch again. Nothing else
  to commit: `bump` already updated the files before the release.
- [ ] Announce (team channel, release notes link, the site URL).
  Say plainly if a known limitation from the notes still applies.

### Getting a release candidate image onto a board

The flasher only writes signed releases. For testing before a release, either:

1. Build and sign locally with your key: `python scripts/release.py build --key <pem> --skip-tests`,
   then flash `dist/release/canary-<v>.uf2` through BOOTSEL (drag and drop, or
   `python scripts/flash-bootsel.py --release --board amoled164`) and test the flasher itself locally
   (`site/README.md`, "Hosting": `npm run stage-site -- <dir>` then `npm run serve`; the dir
   must verify against the committed public key, so use a throw-away key only on a local copy and
   never deploy it). Windows/Chrome works on `localhost`; Android needs HTTPS (the tunnel recipe is
   in [Testing from a phone](../site/README.md#testing-from-a-phone)).
2. Or tag an `-rc.N` (below) and download the **draft** prerelease's files (a draft is visible to maintainers only),
   then stage them into a local build of the flasher the same way.

## Reference

### The model

**A release** is one signed firmware image for the AMOLED164, kept as a GitHub Release in this
repository. The site (web flasher and page builder) is hosted on Cloudflare Workers static
assets at https://canary.jon-smith.dev (see [Hosting the site](#hosting-the-site-cloudflare-workers-static-assets));
a final-release tag deploys it (see [Automatic production deploy](#automatic-production-deploy)). The path
is:

```
CHANGELOG + bump  ->  PR to master (CI green)  ->  tag vX.Y.Z on master  ->  release.yml builds, signs,
verifies, creates a DRAFT GitHub Release  ->  (final tags only) the
`deploy` job stages the verified files and runs `npm run deploy`  ->  owner reviews the draft and the site
```

The workflow only ever creates a draft GitHub Release. The one thing it can publish is the site,
and only from a final-release tag push. A manual (dry) run and `-rc` tags never deploy.

**Identity of a release**

| Thing | Where it lives | Meaning |
| --- | --- | --- |
| version | `VERSION` (single source: CMake, the UI, the manifest and the tag all derive from it) | Semantic version `X.Y.Z`, or `X.Y.Z-rc.N` for a release candidate. The tag is `v` + version. |
| release epoch | `RELEASE_EPOCH` (an integer, starts at 1) | Increases by 1 on every `bump`, including release candidates. It is also written into the firmware and the manifest, so a build can be ordered even when two versions look alike. Never reused or decreased: `release.py check` fails if it is not greater than the previous tag's. |
| build id | the GNU build-id (SHA-1 of the linked content) in the ELF, recorded in `manifest.json` | Matches a board in the field to the exact ELF kept in the private symbol archive. A rebuild of identical code has the same id. |
| git sha | `manifest.json` | The commit the image was built from. |

**Artifacts** (`dist/release/`, attached to the GitHub Release; these are the only things users get):

| File | Purpose |
| --- | --- |
| `canary-<version>.uf2` | Drag-and-drop image for the board's BOOTSEL drive. |
| `canary-<version>.bin` | The same flash image as a raw binary: what the web flasher writes. |
| `manifest.json` | Canonical JSON (sorted keys, compact): product, version, file, size, SHA-256 of the `.bin`, git sha, build id, epoch, the preserved license sector, and the `erasable` saved-logs range the flasher may erase when the user asks. |
| `manifest.sig` | 64-byte Ed25519 signature over the exact bytes of `manifest.json`. |
| `SHA256SUMS` | `sha256sum` format; covers every other file in the directory. |
| `RELEASE_NOTES.md` | The version's section of `CHANGELOG.md`. |

**Board names.** One release is one board (`release.py build --board <id>`, default `amoled164`).
The default board builds in `build-release/` and its files are `canary.elf`, `canary.uf2` and
`canary-<version>.uf2`; any other board builds in `build-release-<id>/` and its files are
`canary-<id>.elf`, `canary-<id>-<version>.uf2` and so on. The manifest's `board_target` is the board
id, and `release.py verify --board <id>` refuses a manifest for another board. The deliberate
asymmetry (the default board has no id in its file names) keeps every existing path and hash
unchanged until a second board ships; `release.yml` builds only the default board, and the web
flasher accepts only `amoled164` today.

The ELF, linker map and `canary.bin` that map a field crash back to source go to
`dist/release-private/<version>-<build-id>/`. They are never staged for users and never attached to
the Release; the release workflow uploads them as the `release-private` workflow artifact (90 days).

**Trust chain.** The Ed25519 private key exists only as the repository secret `CANARY_RELEASE_KEY`
(it was generated outside the repo; it is never committed). The public key (64 hex characters) is
committed in `site/public/release-config.json`. The page pins that key: it refuses any manifest
whose signature does not verify, checks the image's size and SHA-256 against the manifest, and
after writing reads the flash back and compares the SHA-256 again. `release-config.json` may also carry
`minReleaseEpoch`: when set, the page and `stage-site` refuse a signed manifest with a lower `release_epoch`, so an old
signed release cannot be replayed from a stale mirror; raise it to a release's `RELEASE_EPOCH` when older releases
must stop being offered (it is not set).

**Verifying a release**

- Maintainers, any downloaded or staged directory: `python scripts/release.py verify <dir>` (public
  key defaults to `site/public/release-config.json`; `--public-key HEX` overrides). It checks the
  checksums, the manifest's canonical form, that the `.bin` is the UF2's flash image, the exact file
  set, and the signature. `release.yml` runs it on every release build.
- Anyone, checksums only: download all the release's files into one directory and run
  `sha256sum -c SHA256SUMS`. This proves the files match each other, not who made them; the
  signature is what proves origin.
- The web flasher does the signature, size and SHA-256 check itself before it writes anything.

### What is published

The GitHub repository is **public** (GPL-3.0). GitHub Pages is not used; the site is hosted on
Cloudflare. What each audience sees:

- **Maintainers only:** draft Releases and the signing key (a repository secret).
- **Anyone:** the source and its history, published Releases, and the workflow artifacts (`release`,
  `release-private`: the ELF and map are not secret, the source is public; they are kept apart only so
  a user is never handed a file they do not need).
- **The site:** the flasher page and the signed release files (`canary-<v>.bin`, `manifest.json`,
  `manifest.sig`) on the Cloudflare hostname. Only those three are staged: no ELF, map, notes, UF2 or
  `SHA256SUMS` (it is checked, not copied). The page serves its own copy so it never fetches from GitHub
  (Release downloads are not CORS-safe).
- **Systemcore package.** The `ipk` job in `release.yml` builds three files:
  - `canary_<version>.ipk`: the page builder and the docs served from the robot, so both
    work with no internet (`scripts/build-ipk.py`);
  - `.ipk.sha256`: its checksum, in sha256sum format;
  - `.ipk.sha256.sig`: an Ed25519 signature over the checksum file by the same release key as the
    firmware manifest. The job refuses to run without the key, and re-verifies both against
    `release-config.json`'s public key.

  The `publish` job attaches all three to the draft Release. The package is part of the release:
  `publish` and `deploy` both `need` the `ipk` job, and `publish` refuses to create the draft
  Release unless all three are there. The package is not in the signed manifest.

  `stage-site` publishes the three files on the hosted site (`releases/latest/` and
  `releases/<version>/`) when `canary_<version>.ipk` is in the release directory (the
  `deploy` job downloads it from the `ipk` artifact), and refuses a package whose checksum or
  signature does not verify. `builder/systemcore-package.json` is then rewritten to
  `{"available": true, "version", "file", "sha256"}`, which makes the page builder show its
  "Install the page builder on a Systemcore" link. Every other copy (the one running on a
  Systemcore, `npm run serve`, an unstaged build) ships `{"available": false}` and shows nothing.
  For a hand deploy, put the three files in the release directory before `npm run stage-site`.
  - **A user verifies a download** with `sha256sum -c canary_<version>.ipk.sha256`. To
    check the signature, make a public key from the hex `publicKey` in `release-config.json` and verify
    the checksum file:
    `(printf '302a300506032b6570032100'; echo <publicKey hex>) | xxd -r -p > pub.der && openssl pkey -pubin -inform DER -in pub.der -out pub.pem && openssl pkeyutl -verify -pubin -inkey pub.pem -rawin -in canary_<version>.ipk.sha256 -sigfile canary_<version>.ipk.sha256.sig`
    (checked with OpenSSL 3).
- **Rule:** never add a workflow that deploys or publishes outside the repository (Pages, a bucket, a
  site, a package registry, a public Release) without the owner's decision. The one such workflow is
  the `deploy` job in `release.yml` (the site to Cloudflare), and it deploys only final-release tags.

### Repository configuration

The owner sets these once, in the repository's settings on GitHub:

| Setting | Kind | What it is |
| --- | --- | --- |
| `CANARY_RELEASE_KEY` | Repository secret | The release signing key: the full text of its PEM file. `release.yml` refuses to build without it. |
| `CLOUDFLARE_API_TOKEN`, `CLOUDFLARE_ACCOUNT_ID` | Secrets of the `production` environment | Used only by the `deploy` job. The token needs Workers Scripts: Edit for the account, plus Workers Routes edit on the zone for the custom domain. |
| `CLOUDFLARE_DEPLOY` | Repository variable | `true` turns the `deploy` job on. Unset, the job is skipped and releases work as before. |
| `SITE_URL` | Repository variable | `https://canary.jon-smith.dev` (no trailing slash). Optional: after a deploy the job checks that the live `releases/latest/manifest.json` is the one it staged. |
| Workflow permissions | Settings > Actions > General | Leave the default at read-only. Every workflow sets its own `permissions`, and the `publish` job asks for `contents: write` itself. |

- The signing key is generated outside the repo
  (`python scripts/release-sign.py --generate-key <path>`) and kept as an offline backup. Its public
  half is `publicKey` in `site/public/release-config.json`; `release.yml` refuses to run with an
  empty one. Losing the key means rotating it (below). Never paste it into chat, an issue, or the
  repo.
- A developer machine needs `python scripts/setup-dev.py` and
  `pip install -r scripts/requirements.txt` (the release scripts need `cryptography`).
- How CI is laid out: [testing.md](internals/testing.md#ci).

### The first release in a repository

A repository with no `v*` tag yet (a new one, or a project moved to a new one) needs three things
kept straight before its first release:

1. **Continue the numbers.** Cut the release with `bump` from the committed `VERSION` and
   `RELEASE_EPOCH`, like any other. Never reset them. `release.py check` compares both with the
   latest tag, so with no tag it cannot catch a reused version or epoch: check by hand that the new
   `VERSION` is above the one the hosted site offers (`releases/latest/manifest.json`). Boards in
   the field report their version, and `minReleaseEpoch` works only while epochs keep rising.
2. **Keep the signing key.** Store the existing private key as `CANARY_RELEASE_KEY` and leave
   `publicKey` in `site/public/release-config.json` as it is. The hosted flasher pins that public
   key, so it keeps accepting the new releases. A new key is a
   [key rotation](#key-compromise-and-rotation).
3. **Dry-run the workflow.** Run Actions > Release > Run workflow with the `tag` field empty. It
   signs with the real secret and verifies the result, so a missing or wrong key shows up before a
   tag is pushed.

A version released from another repository has no GitHub Release in this one, so re-offering it
([below](#hotfix-rollback-release-candidates)) needs a copy of its release files kept elsewhere.

### Hosting the site (Cloudflare Workers static assets)

**The site is hosted on Cloudflare Workers static assets**, not Cloudflare Pages and not GitHub
Pages: a static-only Worker (no Worker script) named `canary`, served **only** from
https://canary.jon-smith.dev (`workers_dev` and preview URLs are off; the route is in
`site/wrangler.toml`). A final-release tag deploys it from the `release.yml` `deploy` job (below);
by hand, `npm run deploy` from the owner's machine does the same.

#### Per release

1. `python scripts/release.py build --key <pem outside the repo>` locally, or download the tag's
   files from the draft Release / `release` artifact into an empty directory.
   Check them with `python scripts/release.py verify <dir>` and `sha256sum -c SHA256SUMS`.
2. `cd site; npm ci; npm run stage-site -- <dir>` (`--out dist` is the default). It builds the page,
   verifies the release files, including `SHA256SUMS`, against the public key in
   `site/public/release-config.json`, **refuses on any failure**, and stages `dist/releases/latest/`
   and `dist/releases/<version>/`.
3. Review before publishing: `ls -R dist`, that `latest/manifest.json` names the version you mean,
   and a look at `npm run serve` (`http://localhost:8080`) with a real board if you can.
4. `npm run deploy -- --dry-run`, then, with your say-so, `npm run deploy`. It verifies the staged
   tree again and runs `npx --yes wrangler@4.141.0 deploy` against `wrangler.toml`. Wrangler is
   pinned and is not a package dependency. Authenticate with `npx wrangler@4.141.0 login`.
5. Verify the live site: load the URL, confirm it offers the new version, flash a real board from it
   (Windows / Chrome at least) and check the `diagnostics` Firmware row. If anything is off, roll
   back (re-stage the previous release, above).

A rollback is step 2 to 4 with the older release's directory (see [Hotfix,
rollback](#hotfix-rollback-release-candidates)). Agents never run `npm run deploy` or
`wrangler deploy` themselves, and never create or handle Cloudflare tokens (the `canary-release`
skill says so too).

#### Automatic production deploy

The `deploy` job in `.github/workflows/release.yml` runs after `build` on a push of a final-release
tag (`vX.Y.Z`; **not** `-rc` tags, **not** manual runs, which stay dry). It:

1. Downloads the `release` artifact that `build` already signed and verified.
2. Runs `npm ci`, the typecheck and the tests in `site/`.
3. Runs `npm run stage-site`, which verifies the signature, size, SHA-256 and `SHA256SUMS` again
   and refuses otherwise.
4. Runs `npm run deploy` (pinned wrangler).
5. Fetches `releases/latest/manifest.json` from `SITE_URL` and fails if it is not the release just
   deployed.

The settings it needs are in [Repository configuration](#repository-configuration). The
Cloudflare token is visible only to the job's credential check and the deploy step. With
`CLOUDFLARE_DEPLOY` unset the job is skipped, and with a secret missing it logs a notice and does
nothing, so tag releases work either way. A failed deploy leaves the previous site in place, and
the build and the draft Release are unaffected.

The CI job has no earlier versions' folders, so each automatic deploy leaves only `latest/` and the new
`releases/<version>/` on the site. Rolling back is a hand re-stage and `npm run deploy` (see Hotfix, rollback).
Not built: a master pre-release build to a separate staging Worker with its own signing key.

#### Cache model

The signed `manifest.json`, `manifest.sig` and `.bin` under `releases/latest/` form one set and must never
be served stale or mismatched (a new manifest with the old signature or image). `site/public/_headers`
marks `releases/latest/*` `no-store` (and the page `no-cache`); `releases/<version>/*` never changes once staged. The
flasher also checks the signature, size and SHA-256 before it writes anything, so a mismatch fails
closed, but it is still a broken update for the user.

#### Security considerations

1. **The Cloudflare account is the attack surface.** Whoever can deploy can replace the page. Protect
   the account, prefer interactive `wrangler login` on the owner's machine, keep any token narrowly
   scoped, and never store one in the repository.
2. **The trust root is the page, not the signature.** The signature protects the release files, but the
   flasher verifies `manifest.sig` against a public key that ships in the same hosted page
   (`site/public/release-config.json`). An attacker who controls the hosting could replace the page and
   the key and have a user flash their firmware; that is true of any host, GitHub Pages included, and the
   Board has no secure boot so it cannot enforce the signature itself. Mitigations in place: every
   deploy, by hand or from the `deploy` job, stages only files `stage-site` has verified; the
   signing private key is never on the host (it exists only as the GitHub secret `CANARY_RELEASE_KEY`
   and the owner's offline copy); a strict CSP and no third-party scripts. Not built: publishing the
   public key's fingerprint somewhere independent of the host (the repository README, the release
   notes) so a careful user can compare it.
3. **DNS and the registrar are part of the trust base.** Whoever controls the domain's DNS or registrar
   account can point the hostname elsewhere; protect them as you protect the Cloudflare account.
4. **Hosting is a third party** (it sees visitor IP addresses and request logs). The site is plain
   static files with no runtime dependencies and a pinned wrangler, so moving it is easy. Keep the
   revalidation headers in `_headers` (see "Cache model"). A Worker script goes
   in its own Worker and is reviewed separately, as [telemetry](#telemetry) is; this site stays script-free.

### Telemetry

The hosted site counts page views, firmware flashes and the team numbers people choose to give. A
separate Worker, `canary-telemetry` (`site/telemetry/`), records them in a Cloudflare D1 database. It
owns only `canary.jon-smith.dev/api/*`; every other address stays with the site's script-free Worker.
What is recorded, for visitors: [the privacy page](../site/src/content/docs/privacy.md).

The owner sets it up once, from `site/`, after `npx wrangler@4.141.0 login`:

1. `npm run telemetry -- create` makes the database and prints its `database_id`. Put that in
   `site/telemetry/wrangler.toml` and commit it (it is not a secret).
2. `npm run telemetry -- migrate` creates the table.
3. `npm run telemetry -- deploy` deploys the Worker. Do this before the site release that sends events.

The release workflow does not deploy this Worker. After a change to `site/telemetry/` or
`site/src/lib/telemetry/events.ts`, run `migrate` (if there is a new migration) and `deploy` again.
Agents run neither, nor `create`.

Reports are read with the same login; no web address serves them:

```bash
npm run telemetry -- teams                                      # every team that gave its number
npm run telemetry -- teams --from 2027-01-01 --to 2027-04-30    # dates are local, and --to includes the day
npm run telemetry -- flashes --from 2027-03-05T08:00 --csv flashes.csv
npm run telemetry                                               # lists every report
```

- **Flashes are counted, not boards.** Flashing one board twice counts twice. Only flashes from the
  hosted flasher count: not `flash-bootsel.py`, a UF2 copy, or a local preview of the site.
- **Team numbers are self-reported.** Anyone can type any number, so read the list as claims.
- **To remove a team:** `npx wrangler@4.141.0 d1 execute DB --remote --command "UPDATE events SET team = NULL WHERE team = 1234"`
  in `site/telemetry/`, and `DELETE FROM events WHERE type = 'team' AND team IS NULL` after it.

### Hotfix, rollback, release candidates

**Hotfix.** Branch from master, fix, write the entry under `[Unreleased]`, `bump patch`, PR, merge,
tag; same as any release. A hotfix to an older line has no special path: versions are linear, so it
goes out as the next version on master.

**Re-offering an older version** (a bad release is on the hosted site and you want the previous one
back). The `deploy` job only deploys new tags, so re-stage by hand:

1. Download the older Release's `canary-<v>.bin`, `manifest.json`, `manifest.sig` and `SHA256SUMS`
   into an empty directory and run `sha256sum -c SHA256SUMS`.
2. Run `npm run stage-site -- <dir>` in `site/`. It verifies the files against the committed
   public key and refuses otherwise, so an older release signed with a rotated-out key cannot be
   re-staged.
3. Check that `dist/releases/latest/manifest.json` names the version you meant, then run
   `npm run deploy`.

`stage-site` leaves the other versions' `dist/releases/<version>/` folders alone, and
`wrangler deploy` uploads the whole of `dist/`. So `latest/` becomes the old version, and every
folder still in your local `dist/` (the bad version's too) stays on the site. Delete a folder from
`dist/releases/` before deploying to take it down. A fresh clone or a wiped `dist/` starts with
only what you stage. This only works while that Release's files still exist.

**A bad release.**

1. Stop new flashes: re-stage the last good version on the host by hand (above) or take the Worker
   down, and edit the bad GitHub Release back to a draft (unpublish) so nobody picks it from the
   Releases page.
2. Fix forward: new patch version through the normal flow. **Never reuse or move a tag, and never
   reuse an epoch**: boards in the field report their version, and `check` rejects an epoch that is
   not greater. Do not delete the bad tag unless nothing was ever published from it.
3. Say what was wrong in the next release's `### Fixed` or `### Notes` entry.

**Release candidates.** Versions `X.Y.Z-rc.N` are accepted by `bump`, `check` and `tag` and sort
below `X.Y.Z`. `release.yml` marks an `-rc` tag's Release as a prerelease. Each `bump` (rc or final)
increments `RELEASE_EPOCH` and needs a non-empty `[Unreleased]`, and the notes of a final release are
only its own section: copy the rc's entries into `[Unreleased]` again before `bump patch` finalizes
the rc (`bump patch` on `X.Y.Z-rc.N` gives `X.Y.Z`). An `-rc` tag never deploys the site, so a
candidate never changes what the hosted site offers; stage one into a local or hosted site by hand
only if you want the site to serve it.
Tags must be exactly `vX.Y.Z` or `vX.Y.Z-rc.N`: `release.yml` rejects any other tag name.

### Key compromise and rotation

Scope: the flasher pins the public key in the hosted site's copy of
`site/public/release-config.json`. A rotation therefore takes effect for users only when the site is
re-staged and deployed, and any board already flashed keeps working (the firmware does not check
signatures; the signature protects the flashing step).

If the private key is lost or exposed:

1. Treat anything signed since the exposure as untrusted. Unpublish any suspect Release, and
   re-stage a known-good version on any hosted site only after step 3, since `stage-site` uses
   whichever public key is committed.
2. Generate a new key outside the repo (`release-sign.py --generate-key`), replace the repository
   secret `CANARY_RELEASE_KEY`, and delete the old PEM everywhere.
3. Commit the new public key in `site/public/release-config.json` through a PR.
4. Release a new version (it is signed with the new key). Old releases' signatures no longer verify
   against the new key, so re-staging an old release fails `stage-site`; ship a new version
   instead.
5. Tell users to use only the version published after the rotation date.

### What CI cannot do

There is no hardware in CI. It builds the firmware, runs host tests and the golden images, checks
SRAM headroom and the release image, and verifies the signed files, but it never flashes a board,
never drives the screen or touch, never meets a real robot, Systemcore, radio or camera, and never
exercises WebUSB. Everything on the manual hardware checklist above is the owner's, and a green
`Release` workflow means "built, signed and verified", not "works on a board".

## Troubleshooting

`release.py check` prints every reason at once; fix them all, then rerun.

| Symptom | Cause and fix |
| --- | --- |
| `release.yml`: "Tag vX does not equal v + VERSION" | The tag was made from a commit whose `VERSION` differs. Delete the unpublished tag (`git push --delete origin vX`, `git tag -d vX`), put the right commit on master, and tag that. Never reuse a tag that was ever published. |
| "is not reachable from master" | The tag points at a commit not merged to master. Merge the PR first, tag the merge commit. |
| "has an empty publicKey" | `site/public/release-config.json` has no key. Commit the public key. |
| "Repository secret CANARY_RELEASE_KEY is empty or missing" | Add the secret (full PEM). A release is never built unsigned. |
| "two clean builds produced different UF2s" (reproducibility) | The build is not deterministic (a new embedded date, path or toolchain drift). Nothing is published. Find what changed; `scripts/check-release-image.py` and [architecture.md](architecture.md#builds-releases-and-the-web-site) explain what is kept out of the image. |
| `check`: "VERSION is not greater than the latest tag" / "tag already exists" / "RELEASE_EPOCH ... not greater" | Something was already tagged at or above this version, or the epoch was reused. Use `bump` to move both forward. |
| `check`: "no '## [X] - YYYY-MM-DD' section" or "section is empty" | The changelog section is missing, has no date in `YYYY-MM-DD`, or is empty. Use `bump`, or (first release only) write the dated section by hand. |
| `bump refused: ... [Unreleased] ... is empty` | Write the changes first. |
| `bump refused: ... is not greater than the current version` | Pick a higher version, or `major`/`minor`/`patch`. |
| `check --at-tag`: "tag ... does not point at HEAD" | The workflow checks out the tag itself; this only appears when run by hand on another commit. |
| `release.yml` finished but there is no draft | The `publish` job did not run (a manual `workflow_dispatch` is a dry run) or was refused `contents: write`: check that an organization or enterprise policy does not cap workflow permissions at read-only. |
| `stage-site` refuses: "publicKey" empty or wrong / signature does not verify | `site/public/release-config.json` has no key, or not the one that signed this release. Commit the right public key; compare with `python scripts/release.py verify <dir> --public-key <hex>`. |
| `stage-site` refuses: checksum mismatch, a missing file, or a size / SHA-256 mismatch | The directory is incomplete or was altered (a partial download, a file from another release). Download the Release's files again into an empty directory and run `sha256sum -c SHA256SUMS`. Never edit the files to make it pass. |
| `npm run deploy`: wrangler asks to log in, or "Authentication error" / "not authorized" | Run `npx wrangler@4.141.0 login` on your machine and approve in the browser; with a token the permission needed is Workers Scripts: Edit for that account (and the zone's Workers Routes edit if a custom domain is used); the account must be the one that owns the Worker. Never put a token in the repo. |
| `deploy`: "hostname ... already has a CNAME" (custom domain) | A Worker custom domain needs a hostname with no existing DNS record. Delete or rename the record, or pick another subdomain. |
| `deploy`: `_headers` warning about rules or line length | The host limits the number of rules and the line length in `_headers`. Shorten or merge rules in `site/public/_headers`. |
| The page offers an old version, or a flash fails with a manifest / signature / size error right after a deploy | A stale cache served a mismatched set. `releases/latest/*` must be revalidated on every load (see `public/_headers`); hard-reload, and check the headers of `manifest.json`. The flasher refuses a mismatched set rather than writing it. |
| Flasher says the release is not signed correctly | The page's `publicKey` is not the one that signed. Compare `python scripts/release.py verify <dir> --public-key <hex>` with the committed key. |
