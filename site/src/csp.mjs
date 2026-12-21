// The site's one Content-Security-Policy. public/_headers carries the same policy (plus
// frame-ancestors, which only works as an HTTP header) and test/hosting.test.ts keeps them equal.
// Nothing inline: scripts, styles, fonts and images come from this origin only. 'wasm-unsafe-eval'
// lets the page builder compile its WebAssembly module (the firmware's page code) and nothing else.
export const CSP = [
  "default-src 'none'",
  "script-src 'self' 'wasm-unsafe-eval'",
  "style-src 'self'",
  "font-src 'self'",
  "connect-src 'self'",
  "img-src 'self'",
  "base-uri 'none'",
  "form-action 'none'",
].join("; ");

// The page builder's Systemcore package (build.mjs --systemcore, packaged by scripts/build-ipk.py) reads the
// board's version-mismatch alert from the Systemcore's hub: NT4 over a WebSocket on port 6810 of the host the
// page came from. connect-src 'self' does not cover another port, so that copy, and only that copy, may also
// open ws://<any host>:6810. Nothing else about the policy changes.
export const CSP_SYSTEMCORE = CSP.replace("connect-src 'self'", "connect-src 'self' ws://*:6810");
