// Loads the page builder WebAssembly module in Node for tests (built by scripts/build-pagebuilder-wasm.py
// into public/pagebuilder/, never committed). Tests skip when it is absent unless REQUIRE_PAGEBUILDER_WASM=1
// (CI sets that, so a missing build there is a failure, not a skip).
import { existsSync, readFileSync } from "node:fs";
import { join } from "node:path";
import { pathToFileURL, fileURLToPath } from "node:url";
import { PageBuilderEngine, type CreateModule } from "../src/lib/builder/engine.ts";

const dir = join(fileURLToPath(new URL("..", import.meta.url)), "public", "pagebuilder");
export const wasmBuilt = existsSync(join(dir, "pagebuilder.wasm")) && existsSync(join(dir, "pagebuilder.js"));
export const skipWasm: string | false =
  !wasmBuilt && process.env.REQUIRE_PAGEBUILDER_WASM !== "1" ? "pagebuilder.wasm not built (python scripts/build-pagebuilder-wasm.py)" : false;

let engine: Promise<PageBuilderEngine> | undefined;
export function loadEngine(): Promise<PageBuilderEngine> {
  engine ??= (async () => {
    const glue = (await import(pathToFileURL(join(dir, "pagebuilder.js")).href)) as { default: CreateModule };
    const compiled = await WebAssembly.compile(readFileSync(join(dir, "pagebuilder.wasm")));
    return PageBuilderEngine.create(glue.default, compiled);
  })();
  return engine;
}
