// Local preview of dist/ on http://localhost:8080 (WebUSB works on localhost without HTTPS).
// Put a signed release in dist/releases/latest/ (manifest.json, manifest.sig, the .bin) to try it.
// It mimics the Worker's static assets: folder URLs serve their index.html, _redirects (exact paths) are
// honored, anything missing serves 404.html with a 404 status, and the CSP/headers come from _headers' "/*" rule.
import { createServer } from "node:http";
import { readFile } from "node:fs/promises";
import { readFileSync } from "node:fs";
import { extname, join, normalize } from "node:path";
import { fileURLToPath } from "node:url";

const root = process.env.SERVE_DIR ?? join(fileURLToPath(new URL(".", import.meta.url)), "dist");
const types = { ".html": "text/html; charset=utf-8", ".js": "text/javascript", ".css": "text/css", ".json": "application/json", ".rules": "text/plain", ".wasm": "application/wasm", ".svg": "image/svg+xml", ".png": "image/png", ".gif": "image/gif", ".webp": "image/webp", ".woff2": "font/woff2", ".txt": "text/plain" };
const port = Number(process.env.PORT ?? 8080);

const redirects = new Map();
try {
  for (const line of readFileSync(join(root, "_redirects"), "utf8").split(/\r?\n/)) {
    const [from, to, status] = line.trim().split(/\s+/);
    if (from && !from.startsWith("#") && to) redirects.set(from, { to, status: Number(status ?? 302) });
  }
} catch { /* no _redirects */ }

// Security headers: the "/*" block of _headers, so a local run enforces the same CSP as production.
const secHeaders = {};
try {
  const block = readFileSync(join(root, "_headers"), "utf8").split(/\r?\n/);
  const at = block.findIndex((l) => l.trim() === "/*");
  for (let i = at + 1; i < block.length && /^\s+\S/.test(block[i]); i++) {
    const m = /^\s+([^:]+):\s*(.*)$/.exec(block[i]);
    if (m) secHeaders[m[1]] = m[2];
  }
} catch { /* no _headers */ }

createServer(async (req, res) => {
  let path;
  try {
    path = normalize(decodeURIComponent(new URL(req.url, "http://x").pathname)).replace(/^[\\/]+/, "").replaceAll("\\", "/");
  } catch { res.writeHead(400).end("bad request"); return; }
  if (path.includes("..")) { res.writeHead(400).end(); return; }
  const redirect = redirects.get("/" + path);
  if (redirect) { res.writeHead(redirect.status, { location: redirect.to }).end(); return; }
  const send = (status, file, data) =>
    res.writeHead(status, { ...secHeaders, "content-type": types[extname(file)] ?? "application/octet-stream", "cache-control": "no-store" }).end(data);
  try {
    const file = path === "" || path.endsWith("/") ? join(path, "index.html") : path;
    send(200, file, await readFile(join(root, file)));
  } catch {
    // /docs (no slash) -> /docs/, like the Worker; otherwise the styled 404 page.
    try { await readFile(join(root, path, "index.html")); res.writeHead(301, { location: "/" + path + "/" }).end(); return; } catch { /* fall through */ }
    try { send(404, "404.html", await readFile(join(root, "404.html"))); } catch { res.writeHead(404).end("not found"); }
  }
}).listen(port, process.env.LISTEN_HOST ?? "127.0.0.1", () => console.log(`http://localhost:${port} (set LISTEN_HOST=0.0.0.0 to serve the LAN, PORT to change the port)`));
