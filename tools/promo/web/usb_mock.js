// Injected into the web flasher page by record.mjs before the page's own scripts run.
//
// A headless browser cannot see a board, so this gives the page a `navigator.usb` whose one device is the
// flasher's own tested PICOBOOT simulator (site/src/lib/flasher/transport_mock.ts, bundled to /transport_mock.js
// with the site) behind the WebUSB API the page really calls. Everything above it is the real page:
// the real WebUsbTransport, the real signature check, the real flash flow. Transfers are slowed to roughly
// USB speed so the progress bar moves at a believable pace instead of finishing in a blink.
(() => {
  const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
  const BYTES_PER_SECOND = 720 * 1024;
  // Browser timers cannot sleep less than a few ms, so the time owed for small transfers is banked and
  // paid in one sleep once it is worth sleeping.
  let owed = 0;
  const pace = async (bytes) => {
    owed += (bytes / BYTES_PER_SECOND) * 1000;
    if (owed >= 12) {
      const ms = owed;
      owed = 0;
      await sleep(ms);
    }
  };
  let mock = null;
  const device = async () => {
    if (!mock) {
      const m = await import("/transport_mock.js");
      mock = new m.MockDevice({ flashBytes: 16 * 1024 * 1024, chip: [0, 0x0002, 0x1234] });
    }
    return mock;
  };
  const view = (u8) => new DataView(u8.buffer, u8.byteOffset, u8.byteLength);

  const configuration = {
    interfaces: [
      {
        interfaceNumber: 1,
        alternates: [
          {
            interfaceClass: 0xff,
            interfaceSubclass: 0,
            interfaceProtocol: 0,
            endpoints: [
              { direction: "out", type: "bulk", endpointNumber: 2 },
              { direction: "in", type: "bulk", endpointNumber: 1 },
            ],
          },
        ],
      },
    ],
  };

  const fake = {
    vendorId: 0x2e8a,
    productId: 0x000f,
    productName: "RP2350 Boot",
    configuration: null,
    async open() {},
    async selectConfiguration() {
      this.configuration = configuration;
    },
    async claimInterface() {},
    async releaseInterface() {},
    async close() {},
    async controlTransferIn(setup, length) {
      const d = await (await device()).controlIn(setup.request, length);
      return { status: "ok", data: view(d) };
    },
    async controlTransferOut(setup) {
      await (await device()).controlOut(setup.request);
      return { status: "ok", bytesWritten: 0 };
    },
    async transferOut(_ep, data) {
      const bytes = new Uint8Array(data.buffer ? data.buffer : data, data.byteOffset || 0, data.byteLength);
      if (bytes.length !== 32) await pace(bytes.length);
      await (await device()).bulkOut(bytes.slice());
      return { status: "ok", bytesWritten: bytes.length };
    },
    async transferIn(_ep, length) {
      const d = await (await device()).bulkIn(length);
      await pace(d.length);
      return { status: "ok", data: view(d) };
    },
  };

  Object.defineProperty(navigator, "usb", {
    configurable: true,
    value: {
      // The browser's own device chooser cannot be recorded; the pick takes a moment, as a person's does.
      async requestDevice() {
        await sleep(1100);
        return fake;
      },
      async getDevices() {
        return [];
      },
      addEventListener() {},
      removeEventListener() {},
    },
  });

  // A visible pointer, since a recorded page has none: follows the real (scripted) mouse.
  const dot = () => {
    const d = document.createElement("div");
    d.id = "promo-pointer";
    d.style.cssText =
      "position:fixed;left:0;top:0;width:26px;height:26px;margin:-5px 0 0 -5px;z-index:2147483647;pointer-events:none;" +
      "transition:transform .04s linear;transform:translate(-100px,-100px)";
    d.innerHTML =
      '<svg width="26" height="26" viewBox="0 0 26 26"><path d="M3 2 L3 20 L8 15.5 L11.5 23 L15 21.5 L11.6 14.2 L18 14 Z" ' +
      'fill="#fff" stroke="#111" stroke-width="1.6" stroke-linejoin="round"/></svg>';
    document.documentElement.appendChild(d);
    window.addEventListener(
      "mousemove",
      (e) => {
        d.style.transform = `translate(${e.clientX}px,${e.clientY}px)`;
      },
      true,
    );
    window.addEventListener(
      "mousedown",
      () => {
        d.firstChild.style.transform = "scale(.86)";
      },
      true,
    );
    window.addEventListener(
      "mouseup",
      () => {
        d.firstChild.style.transform = "";
      },
      true,
    );
  };
  if (document.documentElement) dot();
  else document.addEventListener("DOMContentLoaded", dot);
})();
