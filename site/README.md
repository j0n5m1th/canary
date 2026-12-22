# Canary site

The Canary website: a home page, docs, the WebUSB firmware flasher and the page builder. It is a
static site (Astro + Svelte 5 + TypeScript, no runtime dependencies) served by a Cloudflare Worker
with static assets. Repo-level context: the [root README](../README.md) and
[docs/architecture.md](../docs/architecture.md#builds-releases-and-the-web-site).

| Route | What it is | Where it lives |
| --- | --- | --- |
| `/` | Home: what Canary does, pictures of the board's pages | `src/pages/index.astro` |
| `/flash/` | The flasher (Chrome or Edge, WebUSB). `/update-firmware/` redirects here | `src/pages/flash.astro`, `src/apps/flasher/`, `src/lib/flasher/` |
| `/builder/` | The page builder (the firmware's own page code, as WebAssembly) | `src/pages/builder.astro`, `src/apps/builder/`, `src/lib/builder/` |
| `/docs/…` | Getting started, built-in pages, custom pages, widget reference, NT4 API, troubleshooting, release notes | `src/content/docs/`, `src/pages/docs/` |

## Develop

```bash
python ../scripts/build-pagebuilder-wasm.py   # the page builder's WebAssembly module (Docker or a local emcc)
npm ci
npm run dev          # Astro dev server with hot reload (http://localhost:4321)
npm run typecheck    # astro check + svelte-check + tsc
npm test             # node: flasher, saved-logs, builder model + WebAssembly engine, hosting, release tooling
npm run build        # dist/: Astro build, the docs search index, the udev rule, the example pages
npm run serve        # previews dist/ on http://localhost:8080 with the production CSP/headers (LISTEN_HOST=0.0.0.0 for the LAN)
npx playwright install chromium    # once
npm run test:e2e     # Playwright against a fresh build served on port 4173
```

`public/pagebuilder/` (the WebAssembly module) is built, not committed. Without it:

- the builder shows an error;
- `npm run build` warns;
- `node build.mjs --require-pagebuilder` (what CI and `stage-site` pass) fails;
- the WebAssembly tests skip, unless `REQUIRE_PAGEBUILDER_WASM=1`.

`E2E_PORT` and `E2E_DIST` run the end-to-end tests on another port and build folder, so a second
run (another checkout, CI) never collides with a `dist/` that is being served.

## How it is put together

- **Astro** renders every page to static HTML at build time (`astro.config.mjs`). Layouts are in `src/layouts/`
  (`Base` is the page shell, `Docs` adds the sidebar, table of contents, previous/next and search); the header,
  footer and theme toggle are in `src/components/`. Nothing is shared by copy and paste: add a page and it has
  the navigation, the policy and the theme.
- **Svelte 5** runs the two apps and the docs search. They are not Astro "islands": each page's `<script>`
  imports the component and calls `mount()` (see `src/pages/flash.astro`). Islands would put an inline bootstrap
  script in the HTML, which the CSP forbids.
- **Plain logic modules.** Everything that decides something (`src/lib/flasher/*`, `src/lib/builder/*`) is
  framework-free TypeScript and tested with `node --test`; the Svelte files only show state and forward events.
  `tools/stage-site.ts` and `tools/verify-release.ts` import `src/lib/flasher/manifest.ts` directly under Node's
  type stripping, so those modules keep `erasableSyntaxOnly` (no enums, namespaces or parameter properties) and
  `.ts` import extensions.
- **Design tokens** (`src/styles/tokens.css`) carry the board's theme names (`--background`, `--surface`,
  `--accent`, …) for dark (the default, like the board) and light (system, or the header toggle, remembered in
  `localStorage` and applied before first paint by `public/theme-init.js`). Components use tokens, never literal
  colors. `base.css` has the shared element and button styles; `prose.css` styles rendered Markdown.
- **Pictures of the board** on the home page and in the docs are renders of the firmware's page code, so they are
  what the board really draws: the golden images (`tests/golden/*_landscape.png`) and, for pages whose golden is an
  empty state, four stills of the promo render with a simulated robot publishing data (`src/assets/shots/`,
  regenerate with `python tools/promo/site_stills.py`). `src/lib/shots.ts` reads both and Astro optimizes them.
- **Strings.** The site is English only and its text is written in place. Adding a language later means Astro's
  `i18n` routing, a content folder per locale and pulling the shell's strings (header, footer, the apps) into
  dictionaries at that point.

### Content security policy

One policy, `src/csp.mjs`: scripts, styles, fonts, images and fetches from this origin only, plus
`'wasm-unsafe-eval'` so the builder can compile its WebAssembly. No inline scripts, styles or `style=`
attributes: `build.inlineStylesheets: "never"`, `assetsInlineLimit: 0`, Prism (classes) instead of Shiki
(inline colors) for code blocks, and the theme script is a file. Every page carries it as a `<meta>` tag and
`public/_headers` repeats it plus `frame-ancestors`. `test/hosting.test.ts` fails if they differ, if any built page
has inline script/style, an event handler or a resource from another origin. When something needs an external resource, change the design, not the policy.

### Docs

Add a Markdown file to `src/content/docs/` with `title`, `description`, `section` (`Start`, `Pages`, `Reference`,
`Help`) and `order` in its front matter; it appears in the sidebar, the previous/next links and the search.
`NT4 API reference` and `Release notes` are the repository's own `docs/nt4-api.md` and `CHANGELOG.md`, loaded at build
time (`src/content.config.ts`): edit those files, not copies. The loader drops links to other repository files. Pages built from code, such as the
widget reference (generated from the builder's widget catalog) and the built-in pages, are `.astro` files in
`src/pages/docs/` that are listed in `src/lib/docs.ts`.

### Search

`build.mjs` runs Pagefind over the built pages (`/pagefind/`). `src/apps/search/Search.svelte` loads it on first
use. Pagefind's WebAssembly runs under the same policy.

## Hosting (Cloudflare Workers static assets)

The site is plain static files served by a Cloudflare Worker that has assets and no script. It is deployed by the
`release.yml` `deploy` job on a final-release tag, or by hand from the owner's machine; nothing else is published
outside the repository ([docs/releasing.md](../docs/releasing.md#hosting-the-site-cloudflare-workers-static-assets)). The page and the release it flashes are served from one origin over HTTPS
(GitHub Release downloads are not CORS-safe, so the page never fetches from them). URLs are root-absolute (`/_astro/…`), so the site belongs at the root of its domain.

| File | What it does |
| --- | --- |
| `wrangler.toml` | The Worker's name, the assets directory (`dist/`), `not_found_handling = "404-page"` and the custom-domain route. No `main`: there is no Worker script |
| `public/_headers` | Security headers for every path, and the cache rules: `/releases/latest/*` never cached, `/_astro/*` (content-hashed) cached forever, everything else revalidated |
| `public/_redirects` | `/update-firmware/` to `/flash/` |
| `build.mjs` | Astro build + Pagefind + udev rule + example pages. `--out`, `--keep-releases`, `--require-pagebuilder`, `--systemcore` |
| `tools/stage-site.ts` | `npm run stage-site -- <release-dir> [--out dist]`: builds the site, verifies the signed release files, stages them |
| `tools/deploy.ts` | `npm run deploy`: verifies the staged tree, then runs the pinned wrangler |
| `telemetry/`, `tools/telemetry.ts` | The telemetry Worker (its own, on `/api/*`) and `npm run telemetry`: its setup and reports |

Per release (the full procedure is in docs/releasing.md, "Hosting the site"):

```bash
cd site
npm ci
npm run stage-site -- <release-dir>      # the signed release's canary-<v>.bin, manifest.json, manifest.sig, SHA256SUMS
npm run serve                            # check the staged site on http://localhost:8080
npm run deploy -- --dry-run              # then, with the owner's say-so: npm run deploy
```

- `stage-site` builds the site, then verifies the release directory with the page's own
  `src/lib/flasher/manifest.ts` checks against the `publicKey` in `public/release-config.json`: the signature over
  the manifest, the schema, the image's size and SHA-256, and `SHA256SUMS`. It **refuses on any failure** and stages
  nothing unverified. On success it writes `dist/releases/latest/` and `dist/releases/<version>/`.
- A release's manifest may list `erasable` ranges. The one the page understands is `saved-logs`: the flasher then has
  a checkbox, unchecked by default, to delete the board's saved log bundles after the new firmware verifies.
  `src/lib/flasher/saved_logs.ts` has the logic; `test/saved_logs.test.ts` and `e2e/saved_logs.spec.ts` cover it.
- `release-config.json` may carry an optional `minReleaseEpoch`: a signed manifest with a lower `release_epoch` is
  refused, so an old release cannot be replayed from a stale mirror.
- `npm run deploy` runs `npx --yes wrangler@4.141.0 deploy` against `wrangler.toml`. Wrangler is pinned in the
  script and is not a package dependency. Authenticate with `npx wrangler@4.141.0 login` on the owner's machine;
  never put a token in the repository.

### Telemetry

`src/components/Pageview.astro` counts page views and the flasher reports each flash, with a team number if one was
typed. `src/lib/telemetry/events.ts` defines the events and is the one check the page and the Worker share: a new field
goes there, in a migration, and on the privacy page (`src/content/docs/privacy.md`). The page sends only when its host is
`canary.jon-smith.dev`, so previews, forks and the Systemcore package record nothing and do not show the team field.
`e2e/telemetry.spec.ts` opens that host name against the local build. Setup, reports and limits:
[docs/releasing.md](../docs/releasing.md#telemetry).

### Testing from a phone

WebUSB needs HTTPS (or `localhost`), and the `chrome://flags/#unsafe-treat-insecure-origin-as-secure`
flag does not help on Chrome for Android (tested with Chrome 154). So:

1. Serve the page with `LISTEN_HOST=0.0.0.0 npm run serve`.
2. Put an HTTPS tunnel in front of it, for example `cloudflared tunnel --url http://localhost:8080`
   (a public random `trycloudflare.com` address that exposes only `dist/`; stop it afterwards).
3. Use a USB-C OTG cable, and enter BOOTSEL with the screen long-press or by holding BOOTSEL while
   plugging in.

The page's "can't flash" message includes a *Browser report* line (secure context, WebUSB, origin,
user agent) to say why.

## The Systemcore package

`node build.mjs --systemcore` builds the variant for the package that runs on a Systemcore (`scripts/build-ipk.py`):
the page builder as the root page, and the docs under `/docs/` with their Pagefind search, so the references work with
no internet. Its header offers only Builder and Docs and it has no footer; the flasher is left out (WebUSB needs HTTPS or
localhost), and the docs' links to it point at the hosted site while their links to `/builder/` become `/`. There is no
share button (a plain-http page has no clipboard), and the policy also allows `ws://<host>:6810` so the builder can read
the board's version-mismatch alert from the hub. `build-ipk.py` packages that build as it is and refuses the hosted build.

## The flasher's security chain (do not reorder)

Signature, then schema, then `minReleaseEpoch`, then size and SHA-256, then the preserve-range check, then
erase/write/read-back. The release files are fetched only after a board in flash mode is connected. Only the
`amoled164` image is offered.
