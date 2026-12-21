// Deploys the staged site (dist/) to Cloudflare with a pinned wrangler. The owner runs this by hand:
// nothing in CI calls it. Usage: npm run deploy [-- --dry-run]. Extra arguments go to `wrangler deploy`.
// Wrangler is deliberately not a package dependency; it is fetched at this exact version by npx.
import { spawnSync } from "node:child_process";
import { join } from "node:path";
import { fileURLToPath } from "node:url";
import { verifyStagedSite } from "./stage-site.ts";

export const WRANGLER_VERSION = "4.141.0";
const siteRoot = fileURLToPath(new URL("..", import.meta.url));

// Throws unless `out` is a staged site whose release verifies against its own release-config.json.
export async function deployGuard(out: string): Promise<void> {
  await verifyStagedSite(out);
}

export function wranglerArgs(extra: string[]): string[] {
  return ["--yes", `wrangler@${WRANGLER_VERSION}`, "deploy", ...extra];
}

if (process.argv[1] && fileURLToPath(import.meta.url) === process.argv[1]) {
  deployGuard(join(siteRoot, "dist")).then(
    () => {
      const r = spawnSync("npx", wranglerArgs(process.argv.slice(2)), { cwd: siteRoot, stdio: "inherit", shell: process.platform === "win32" });
      process.exit(r.status ?? 1);
    },
    (e) => { console.error(`REFUSED: ${(e as Error).message}`); process.exit(1); });
}
