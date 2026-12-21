// Static site for Cloudflare Workers assets. The CSP forbids inline scripts and styles, so nothing is
// inlined: every script and stylesheet is an external, fingerprinted file under /_astro/.
import { defineConfig } from "astro/config";
import svelte from "@astrojs/svelte";

export default defineConfig({
  output: "static",
  trailingSlash: "always",
  build: { format: "directory", inlineStylesheets: "never" },
  // Prism, not Shiki: Shiki colors code with inline style="" attributes, which the CSP forbids; Prism uses classes (styles/prose.css).
  markdown: { syntaxHighlight: "prism" },
  integrations: [svelte()],
  vite: { build: { assetsInlineLimit: 0 }, server: { fs: { allow: [".."] } } },
});
