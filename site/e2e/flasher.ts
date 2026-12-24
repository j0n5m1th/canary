// Shared by the flasher's end-to-end tests. The page, its signature check and its flash flow are the shipped
// ones; the only stand-ins are the USB device (the flasher's own MockDevice behind the WebUSB API, preloaded
// with old firmware and, on request, three saved bundles) and a release signed with a key made here and served
// in place of the real one.
import { createHash, generateKeyPairSync, sign } from "node:crypto";
import type { Page } from "@playwright/test";
import { build } from "esbuild";

// The flasher's own MockDevice, bundled once and served as /transport_mock.js (the page is a bundle now,
// so the stand-in USB device imports it from here rather than from a compiled module in the site).
const mockModule = (await build({ entryPoints: ["src/lib/flasher/transport_mock.ts"], bundle: true, format: "esm", write: false })).outputFiles[0].text;

const MIB = 1024 * 1024;

function fakeUsb(withLogs: boolean): string {
  return `(() => {
    const MIB = ${MIB};
    let mock = null;
    window.__ready = (async () => {
      const m = await import("/transport_mock.js");
      mock = new m.MockDevice({ flashBytes: 16 * MIB });
      for (let i = 0; i < 6000; i++) mock.flash[i] = (i * 7) & 0x7f;
      mock.flash.fill(0xa5, 4 * MIB - 4096, 4 * MIB);
      if (${withLogs}) {
        let sector = 0;
        for (const n of [3, 5, 2]) {
          for (let i = 0; i <= n; i++) {
            const off = 4 * MIB + (sector + i) * 4096;
            mock.flash.fill(0x22, off, off + 4000);
            if (i === 0) mock.flash.set([0x4c, 0x4c, 0x4f, 0x47], off);
          }
          sector += n + 2;
        }
      }
      window.__mock = mock;
    })();
    const view = (u8) => new DataView(u8.buffer, u8.byteOffset, u8.byteLength);
    const config = { interfaces: [{ interfaceNumber: 1, alternates: [{ interfaceClass: 0xff, interfaceSubclass: 0, interfaceProtocol: 0,
      endpoints: [{ direction: "out", type: "bulk", endpointNumber: 2 }, { direction: "in", type: "bulk", endpointNumber: 1 }] }] }] };
    const device = {
      vendorId: 0x2e8a, productId: 0x000f, productName: "RP2350 Boot", configuration: null,
      async open() {}, async selectConfiguration() { this.configuration = config; }, async claimInterface() {}, async releaseInterface() {}, async close() {},
      async controlTransferIn(s, l) { await window.__ready; return { status: "ok", data: view(await mock.controlIn(s.request, l)) }; },
      async controlTransferOut(s) { await window.__ready; await mock.controlOut(s.request); return { status: "ok", bytesWritten: 0 }; },
      async transferOut(_e, d) { await window.__ready; const b = new Uint8Array(d.buffer ? d.buffer : d, d.byteOffset || 0, d.byteLength); await mock.bulkOut(b.slice()); return { status: "ok", bytesWritten: b.length }; },
      async transferIn(_e, l) { await window.__ready; return { status: "ok", data: view(await mock.bulkIn(l)) }; },
    };
    Object.defineProperty(navigator, "usb", { configurable: true, value: { async requestDevice() { return device; }, async getDevices() { return []; }, addEventListener() {}, removeEventListener() {} } });
  })();`;
}

/** Serves a release signed with a throwaway key (the page's own key is the real one and is not available here). */
async function serveRelease(page: Page) {
  const { publicKey, privateKey } = generateKeyPairSync("ed25519");
  const image = Buffer.alloc(20000);
  for (let i = 0; i < image.length; i++) image[i] = (i * 31 + 7) & 0xff;
  image[0] = 0;
  const manifest = Buffer.from(JSON.stringify({
    board_target: "amoled164", build_id: null, erasable: [{ length: 12 * MIB, name: "saved-logs", offset: 4 * MIB }],
    file: "canary-1.2.3.bin", flash_offset: 0, git_sha: "abc", min_flash_bytes: 4 * MIB,
    preserve: [{ length: 4096, name: "license", offset: 4 * MIB - 4096 }], product: "display", release_epoch: 1, schema: 1,
    sha256: createHash("sha256").update(image).digest("hex"), size: image.length, uf2_family: "RP2350_ARM_S", version: "1.2.3",
  }));
  const key = publicKey.export({ format: "der", type: "spki" }).subarray(-32).toString("hex");
  await page.route("**/release-config.json", (r) => r.fulfill({ json: { publicKey: key, releaseBase: "releases/latest/" } }));
  await page.route("**/releases/latest/manifest.json", (r) => r.fulfill({ body: manifest }));
  await page.route("**/releases/latest/manifest.sig", (r) => r.fulfill({ body: sign(null, manifest, privateKey) }));
  await page.route("**/releases/latest/canary-1.2.3.bin", (r) => r.fulfill({ body: image }));
}

/** Opens the flasher with the stand-in board and release, ready to connect. */
export async function load(page: Page, withLogs: boolean, url = "/flash/") {
  await page.addInitScript(fakeUsb(withLogs));
  await page.route("**/transport_mock.js", (r) => r.fulfill({ contentType: "text/javascript", body: mockModule }));
  await serveRelease(page);
  await page.goto(url);
  await page.locator("#connect-btn:not([disabled])").waitFor();
}

export async function flashWith(page: Page, withLogs: boolean, deleteLogs: boolean) {
  await load(page, withLogs);
  if (deleteLogs) await page.check("#logs-delete");
  await page.click("#connect-btn");
}
