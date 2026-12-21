// Real transport: a claimed PICOBOOT interface on a WebUSB device.
import type { Transport } from "./picoboot.ts";

export const BOOTSEL_FILTER = { vendorId: 0x2e8a, productId: 0x000f };

const TIMEOUT_MS = 15000;

function withTimeout<T>(what: string, p: Promise<T>): Promise<T> {
  return new Promise<T>((resolve, reject) => {
    const t = setTimeout(() => reject(new Error(`timed out waiting for ${what}`)), TIMEOUT_MS);
    p.then((v) => { clearTimeout(t); resolve(v); }, (e) => { clearTimeout(t); reject(e); });
  });
}

export class WebUsbTransport implements Transport {
  /** Called with a one-line description of each USB transfer, for the page's trace. */
  onTrace: (line: string) => void = () => {};
  readonly device: USBDevice;
  private readonly iface: number;
  private readonly epOut: number;
  private readonly epIn: number;

  private constructor(device: USBDevice, iface: number, epOut: number, epIn: number) {
    this.device = device; this.iface = iface; this.epOut = epOut; this.epIn = epIn;
  }

  /** Opens the device, finds the vendor-class (0xFF/0/0) PICOBOOT interface by class and claims it. */
  static async open(device: USBDevice): Promise<WebUsbTransport> {
    await device.open();
    if (device.configuration === null) await device.selectConfiguration(1);
    for (const iface of device.configuration?.interfaces ?? []) {
      const alt = iface.alternates.find((a) => a.interfaceClass === 0xff && a.interfaceSubclass === 0 && a.interfaceProtocol === 0);
      if (!alt) continue;
      const out = alt.endpoints.find((e) => e.direction === "out" && e.type === "bulk");
      const inn = alt.endpoints.find((e) => e.direction === "in" && e.type === "bulk");
      if (!out || !inn) continue;
      await device.claimInterface(iface.interfaceNumber);
      const t = new WebUsbTransport(device, iface.interfaceNumber, out.endpointNumber, inn.endpointNumber);
      t.onTrace(`claimed interface ${iface.interfaceNumber}, endpoints out ${out.endpointNumber} in ${inn.endpointNumber}`);
      return t;
    }
    await device.close();
    throw new Error("no PICOBOOT interface found on this device");
  }

  private setup(request: number): USBControlTransferParameters {
    return { requestType: "vendor", recipient: "interface", request, value: 0, index: this.iface };
  }

  async controlIn(request: number, length: number): Promise<Uint8Array> {
    this.onTrace(`control IN request 0x${request.toString(16)} len ${length}`);
    const r = await withTimeout("a control transfer", this.device.controlTransferIn(this.setup(request), length));
    if (r.status !== "ok" || !r.data) throw new Error(`control transfer failed (${r.status})`);
    return new Uint8Array(r.data.buffer, r.data.byteOffset, r.data.byteLength);
  }

  async controlOut(request: number): Promise<void> {
    this.onTrace(`control OUT request 0x${request.toString(16)}`);
    const r = await withTimeout("a control transfer", this.device.controlTransferOut(this.setup(request)));
    if (r.status !== "ok") throw new Error(`control transfer failed (${r.status})`);
  }

  async bulkOut(data: Uint8Array): Promise<void> {
    this.onTrace(`bulk OUT ${data.length} B${data.length === 32 ? " (command 0x" + data[8].toString(16) + ")" : ""}`);
    const r = await withTimeout("a bulk write", this.device.transferOut(this.epOut, data as BufferSource));
    if (r.status !== "ok") throw new Error(`bulk OUT failed (${r.status})`);
  }

  async bulkIn(length: number): Promise<Uint8Array> {
    this.onTrace(`bulk IN up to ${length} B`);
    const r = await withTimeout("a bulk read", this.device.transferIn(this.epIn, length));
    if (r.status !== "ok" || !r.data) throw new Error(`bulk IN failed (${r.status})`);
    return new Uint8Array(r.data.buffer, r.data.byteOffset, r.data.byteLength);
  }

  async close(): Promise<void> {
    try { await this.device.releaseInterface(this.iface); } catch { /* already gone */ }
    try { await this.device.close(); } catch { /* already gone */ }
  }
}
