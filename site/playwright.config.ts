// End-to-end tests of the site in a real browser (npm run test:e2e). They build the site (the page
// builder's WebAssembly module must already exist: python scripts/build-pagebuilder-wasm.py) and serve
// it from dist/ on their own port, so a developer's `npm run serve` on 8080 is left alone.
import { defineConfig, devices } from "@playwright/test";

// E2E_PORT / E2E_DIST let a second run (another worktree session, CI) use its own port and build folder.
const PORT = Number(process.env.E2E_PORT ?? 4173);
const DIST = process.env.E2E_DIST;

export default defineConfig({
  testDir: "e2e",
  fullyParallel: true,
  forbidOnly: !!process.env.CI,
  retries: process.env.CI ? 1 : 0,
  reporter: process.env.CI ? [["list"], ["html", { open: "never" }]] : "list",
  use: {
    baseURL: `http://localhost:${PORT}`,
    trace: "retain-on-failure",
    viewport: { width: 1500, height: 1100 },
  },
  projects: [{ name: "chromium", use: { ...devices["Desktop Chrome"], viewport: { width: 1500, height: 1100 } } }],
  webServer: {
    command: `node build.mjs --require-pagebuilder${DIST ? ` --out "${DIST}"` : ""} && node serve.mjs`,
    url: `http://localhost:${PORT}/builder/`,
    env: { PORT: String(PORT), ...(DIST ? { SERVE_DIR: DIST } : {}) },
    reuseExistingServer: false,
    timeout: 120_000,
  },
});
