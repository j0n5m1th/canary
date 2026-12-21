// Which build this is. The hosted site is the default; `node build.mjs --systemcore` builds the page builder
// alone as the root page, for the package that runs on a Systemcore (scripts/build-ipk.py).
export const SYSTEMCORE = import.meta.env.PUBLIC_SITE_TARGET === "systemcore";

// Where the source lives; both builds link to it.
export const REPO_URL = "https://github.com/j0n5m1th/canary";
