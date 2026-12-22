<script lang="ts">
  // The flasher's UI. All decisions live in lib/flasher (flash_flow.ts, manifest.ts); this file only shows state.
  import { onMount } from "svelte";
  import { flash, FlashError, type Progress } from "../../lib/flasher/flash_flow.ts";
  import { fromHex, loadManifest, type Manifest } from "../../lib/flasher/manifest.ts";
  import { Picoboot } from "../../lib/flasher/picoboot.ts";
  import { BOOTSEL_FILTER, WebUsbTransport } from "../../lib/flasher/transport_webusb.ts";
  import { send, telemetryEnabled } from "../../lib/telemetry/client.ts";
  import { parseTeam, type FlashOutcome } from "../../lib/telemetry/events.ts";

  interface Config { publicKey: string; releaseBase: string; /** Optional: refuse signed releases older than this epoch. */ minReleaseEpoch?: number }

  type Mode = "loading" | "unsupported" | "nokey" | "ready";
  type Kind = "info" | "ok" | "error";

  let mode = $state<Mode>("loading");
  let unsupportedReason = $state("Use Chrome or Edge (desktop, or Chrome on Android) over HTTPS. Firefox, Safari and iOS browsers don't support WebUSB.");
  let diag = $state("");
  let config: Config | undefined;

  let running = $state(false);
  let started = $state(false); // a flash was attempted at least once: the button reads "Flash again"
  let deleteLogs = $state(false);
  let version = $state("…");
  let status = $state("");
  let statusKind = $state<Kind>("info");
  let flashError = $state("");
  let logsNote = $state("");
  let progress = $state({ done: 0, total: 0 });
  let showProgress = $state(false);
  let trace = $state("");
  let traceEl: HTMLPreElement | undefined = $state();

  // Optional: which team this board is for. Sent with the flash result, or on its own with Share.
  const canShare = telemetryEnabled();
  let teamText = $state("");
  let teamNote = $state("");
  let sharing = $state(false);
  const team = $derived(parseTeam(teamText));
  const teamInvalid = $derived(teamText.trim() !== "" && team === null);

  const thank = (n: number) => { teamNote = `Thanks, team ${n}!`; };

  async function shareTeam() {
    if (team === null) return;
    const n = team;
    sharing = true;
    if (await send({ type: "team", team: n })) thank(n);
    else teamNote = "Could not send it. Try again later.";
    sharing = false;
  }

  /** Counts the flash. Not awaited, and never fails: nothing about the flash depends on it. */
  function reportFlash(outcome: FlashOutcome, flashed: string | null, n: number | null) {
    void send({ type: "flash", outcome, version: flashed, team: n }).then((ok) => { if (ok && n !== null) thank(n); });
  }

  const setStatus = (text: string, kind: Kind = "info") => { status = text; statusKind = kind; };

  async function getBytes(url: string): Promise<Uint8Array> {
    const r = await fetch(url, { cache: "no-store" });
    if (!r.ok) throw new Error(`could not download ${url} (${r.status})`);
    return new Uint8Array(await r.arrayBuffer());
  }

  /** Downloads and signature-checks the release. Called only once a board in flash mode is open, so
   * the page never fetches the manifest or the image for a visitor without a board attached. */
  async function prepareRelease(): Promise<{ manifest: Manifest; image: Uint8Array }> {
    // Relative to the site root, not the page: the flasher page lives in flash/.
    const base = new URL(config!.releaseBase, location.origin + "/").href;
    const [mBytes, sig] = await Promise.all([getBytes(base + "manifest.json"), getBytes(base + "manifest.sig")]);
    const manifest = await loadManifest(mBytes, sig, fromHex(config!.publicKey), undefined, config!.minReleaseEpoch);
    const image = await getBytes(base + manifest.file);
    version = manifest.version;
    return { manifest, image };
  }

  // The technical log keeps every diagnostic line, but only the start and the end of the USB transfer
  // chatter: reading the saved-logs range is thousands of transfers, and appending each one to the page
  // (re-laying it out every time) froze the tab, while dropping the middle hid the lines that matter.
  const CHATTER_HEAD = 150;
  const CHATTER_TAIL = 400;
  const traceLines: { text: string; chatter: boolean }[] = [];
  let chatterCount = 0;
  let traceTimer: ReturnType<typeof setTimeout> | undefined;

  function renderTrace() {
    traceTimer = undefined;
    const out: string[] = [];
    let seen = 0, skipped = 0;
    const flushSkipped = () => { if (skipped) { out.push(`... ${skipped} transfer lines omitted ...`); skipped = 0; } };
    for (const l of traceLines) {
      if (l.chatter) {
        seen++;
        if (seen > CHATTER_HEAD && seen <= chatterCount - CHATTER_TAIL) { skipped++; continue; }
      }
      flushSkipped();
      out.push(l.text);
    }
    flushSkipped();
    trace = out.join("\n") + "\n";
    queueMicrotask(() => { if (traceEl) traceEl.scrollTop = traceEl.scrollHeight; });
  }

  function addTrace(line: string) {
    const chatter = /^(bulk|control) /.test(line);
    if (chatter) chatterCount++;
    traceLines.push({ text: line, chatter });
    traceTimer ??= setTimeout(renderTrace, 200);
  }

  const labels: Record<Progress["phase"], string> = {
    checking: "Checking the download", preparing: "Reading the board", scanning: "Looking for saved logs", erasing: "Erasing",
    writing: "Writing", verifying: "Verifying by reading back", clearing: "Deleting saved logs", rebooting: "Restarting the board", done: "Done",
  };

  function onProgress(p: Progress) {
    setStatus(p.message ? `${labels[p.phase]}: ${p.message}` : labels[p.phase]);
    progress = { done: p.done, total: p.total || 1 };
    showProgress = p.total !== 0;
  }

  async function run(device: USBDevice) {
    // The choice is made on the page before connecting; read it once, and lock it for the run.
    const wantDelete = deleteLogs;
    const forTeam = team;
    let release: string | null = null;
    teamNote = "";
    running = true;
    started = true;
    logsNote = "";
    flashError = "";
    let transport: WebUsbTransport | null = null;
    let wakeLock: WakeLockSentinel | null = null;
    try {
      try { wakeLock = (await navigator.wakeLock?.request("screen")) ?? null; } catch { /* optional */ }
      transport = await WebUsbTransport.open(device);
      transport.onTrace = addTrace;
      addTrace(`opened ${device.productName ?? "device"} (${device.vendorId.toString(16)}:${device.productId.toString(16)})`);
      setStatus("Board connected. Downloading and checking the release…");
      const { manifest, image } = await prepareRelease();
      release = manifest.version;
      const result = await flash({ picoboot: new Picoboot(transport), manifest, image, deleteLogs: wantDelete, onProgress, onLog: addTrace, onNotice: (t) => { logsNote = t; } });
      const deleted = result.logBytesDeleted > 0 ? ` Deleted ${result.logBundlesDeleted} saved log${result.logBundlesDeleted === 1 ? "" : "s"}.` : "";
      setStatus(`Flashed version ${result.version} and verified it by reading it back.${deleted} The board is restarting; check its screen. Do not unplug it until the screen comes up.`, "ok");
      reportFlash("ok", release, forTeam);
    } catch (e) {
      const kind = e instanceof FlashError ? e.kind : "error";
      setStatus(kind === "verify" ? "Verification failed" : kind === "logs" ? "Flashed, but the saved logs were not deleted" : "Flashing did not complete", "error");
      flashError = (e as Error).message;
      reportFlash(kind, release, forTeam);
    } finally {
      await wakeLock?.release().catch(() => {});
      await transport?.close();
      if (traceTimer !== undefined) { clearTimeout(traceTimer); renderTrace(); }
      // A delete request never carries over to the next flash: it has to be chosen again.
      deleteLogs = false;
      running = false;
    }
  }

  async function connect() {
    try {
      const device = await navigator.usb.requestDevice({ filters: [BOOTSEL_FILTER] });
      await run(device);
    } catch (e) {
      if ((e as Error).name !== "NotFoundError") { setStatus("Could not connect", "error"); flashError = (e as Error).message; }
    }
  }

  onMount(() => {
    (async () => {
      const supported = "usb" in navigator && window.isSecureContext;
      if (!window.isSecureContext) {
        unsupportedReason = `This page was loaded from ${location.origin}, which the browser does not treat as secure, and WebUSB only works on HTTPS pages or on localhost. Open it over https://.`;
      } else if (!("usb" in navigator)) {
        unsupportedReason = "This browser has no WebUSB support. Use Chrome or Edge (desktop, or Chrome on Android); Firefox, Safari and iOS browsers cannot do it.";
      }
      diag = `isSecureContext=${window.isSecureContext}, navigator.usb=${"usb" in navigator}, origin=${location.origin}, ${navigator.userAgent}`;
      if (!supported) { mode = "unsupported"; return; }
      config = await (await fetch("/release-config.json", { cache: "no-store" })).json() as Config;
      if (!/^[0-9a-f]{64}$/i.test(config.publicKey)) { mode = "nokey"; return; }
      mode = "ready";
      setStatus("Put the board in flash mode, then press the button. The firmware is downloaded only after the board is connected.");
      // Boards already granted on this site connect without a prompt.
      navigator.usb.addEventListener("connect", () => setStatus("A board in flash mode was detected. Press Connect."));
    })().catch((e) => setStatus(`Startup failed: ${e.message}`, "error"));
  });
</script>

{#if mode === "unsupported"}
  <section id="unsupported" class="notice danger">
    <p><strong>This browser can't flash the board.</strong> <span id="unsupported-reason">{unsupportedReason}</span></p>
    <p><small>Browser report: <code id="diag">{diag}</code></small></p>
  </section>
{:else if mode === "nokey"}
  <section id="nokey" class="notice warn">
    <p><strong>This copy of the flasher has no release key configured</strong>, so it refuses to flash anything. Set <code>publicKey</code> in <code>release-config.json</code>.</p>
  </section>
{/if}

{#if mode === "ready"}
  <div id="app" class="flasher">
    <ol class="steps">
      <li>
        <h2>Put the board in flash mode</h2>
        <ul>
          <li><strong>Already running Canary:</strong> press and hold the screen until the <em>System</em> menu pops up, then hold <em>Update firmware</em> until the bar fills. The screen goes dark. That's flash mode!</li>
          <li><strong>New or stuck board:</strong> unplug it, hold the <em>BOOT</em> button, plug it back in, then let go.</li>
        </ul>
        <details class="where">
          <summary>Where is the BOOT button?</summary>
          <p>On the back of the board, right of the USB-C connector. <em>RST</em> (reset), on the left, also works: hold BOOT, press and release RST, then let go of BOOT.</p>
          <img src="/media/images/board-buttons.png" width="284" height="436" alt="The back of the board, with arrows to the RST button left of the USB-C connector and the BOOT button right of it" />
        </details>
      </li>
      <li>
        <h2>Connect</h2>
        <p>Press the button below and pick the RP2350 boot device.</p>
      </li>
      <li>
        <h2>Wait for it</h2>
        <p>Keep the cable in and this tab open. When it says done, the board restarts on its own.</p>
      </li>
    </ol>

    <div class="panel card">
      <div id="connect" hidden={running}>
          <div id="logs">
            <label><input type="checkbox" id="logs-delete" bind:checked={deleteLogs} disabled={running}> Also delete the saved logs</label>
            <p class="hint">Optional. Permanently deletes the support bundles saved on the board, after the new firmware has been written and verified; it adds about a minute to look for them. Leave it unchecked to keep them. Export them from the board's menu first if you want a copy.</p>
          </div>
          {#if canShare}
            <div id="team">
              <label for="team-number">FRC team number (optional)</label>
              <div class="team-row">
                <input id="team-number" type="text" inputmode="numeric" maxlength="5" autocomplete="off" placeholder="1234" bind:value={teamText} oninput={() => { teamNote = ""; }} aria-describedby="team-hint" aria-invalid={teamInvalid}>
                <button id="team-share" class="btn secondary" type="button" onclick={shareTeam} disabled={team === null || sharing}>Share without flashing</button>
              </div>
              <p id="team-hint" class="hint">Tells the Canary project which teams it is helping. It is sent with the result when you flash. <a href="/docs/privacy/">What this site records</a>.</p>
              <p id="team-note" class="hint" role="status">{teamInvalid ? "That is not a team number (1 to 99999), so it will not be sent." : teamNote}</p>
            </div>
          {/if}
          <button id="connect-btn" class="btn" type="button" onclick={connect} disabled={mode !== "ready"}>{started ? "Flash again" : "Connect and flash"}</button>
      </div>

      {#if running || started}
        <div id="progress">
          <p>Release <span id="version">{version}</span></p>
          {#if showProgress}<progress id="bar" value={progress.done} max={progress.total}></progress>{/if}
        </div>
      {/if}
      {#if logsNote}<p id="logs-note" class="hint">{logsNote}</p>{/if}
      <p id="status" role="status" aria-live="polite" data-kind={statusKind}>{status}</p>
      <p id="flash-error" role="alert">{flashError}</p>
    </div>

    <details class="card">
      <summary>Technical log</summary>
      <pre id="trace" bind:this={traceEl}>{trace}</pre>
    </details>

    <details class="card">
      <summary>Troubleshooting</summary>
      <ul>
        <li><strong>Windows:</strong> if the board doesn't appear in the list, the boot-ROM interface may need a WinUSB driver (Zadig, on the interface named <em>RP2 Boot (Interface 1)</em> only, never interface 0).</li>
        <li><strong>Linux:</strong> install <a href="/70-rp2350-bootsel.rules">70-rp2350-bootsel.rules</a> into <code>/etc/udev/rules.d/</code>, run <code>sudo udevadm control --reload-rules</code>, replug. Snap/Flatpak browsers may block USB.</li>
        <li><strong>Android:</strong> a typical USB-C cable should be sufficient. A low-power phone may not be able to power the board.</li>
        <li>If a flash fails or is interrupted, the board has no valid firmware and starts in BOOTSEL mode by itself, so you can try again. If it doesn't, unplug it, hold the BOOT button, and plug it back in.</li>
      </ul>
      <p>More help: <a href="/docs/troubleshooting/">Troubleshooting</a>.</p>
    </details>
  </div>
{/if}

<style>
  .flasher { display: grid; gap: 1rem; }
  .steps { margin: 0; padding: 0; list-style: none; counter-reset: step; display: grid; gap: 0.75rem; }
  .steps > li { position: relative; padding: 1rem 1.25rem 1rem 3.75rem; border: 1px solid var(--glass-border); border-radius: var(--radius); background: var(--glass); counter-increment: step; }
  .steps > li::before { content: counter(step); position: absolute; left: 1.1rem; top: 1rem; width: 1.75rem; height: 1.75rem; border-radius: 50%; background: var(--accent); color: var(--on-accent); font-weight: 700; text-align: center; line-height: 1.75rem; }
  h2 { margin: 0 0 0.35rem; font-size: 1.05rem; }
  .steps p { margin: 0; }
  .where { margin-top: 0.25rem; }
  .where summary { cursor: pointer; color: var(--link); }
  .where p { margin: 0.5rem 0; }
  .where img { display: block; max-width: 100%; height: auto; border-radius: var(--radius); }
  ul { margin: 0.4rem 0 0; padding-left: 1.1rem; }
  li { margin-bottom: 0.4rem; }
  .panel { display: grid; gap: 0.75rem; }
  .panel p { margin: 0; }
  #logs label { display: block; margin: 0 0 0.35rem; color: var(--text-primary); }
  #logs input[type="checkbox"] { width: 1.1rem; height: 1.1rem; margin-right: 0.5rem; vertical-align: -0.15rem; accent-color: var(--accent); }
  .hint { font-size: 0.9rem; }
  #logs { margin: 0 0 1rem; }
  #team { margin: 0 0 1rem; }
  #team label { display: block; margin: 0 0 0.35rem; color: var(--text-primary); }
  .team-row { display: flex; flex-wrap: wrap; gap: 0.5rem; margin-bottom: 0.35rem; }
  #team-number { width: 7rem; padding: 0.4rem 0.55rem; border: 1px solid var(--glass-border); border-radius: var(--radius-sm); background: var(--glass); color: var(--text-primary); font: inherit; }
  #team-number:focus-visible { outline: 2px solid var(--text-primary); outline-offset: 1px; }
  #team-number[aria-invalid="true"] { border-color: var(--danger); }
  #team-note:empty { display: none; }
  progress { width: 100%; height: 0.9rem; border: 0; border-radius: 0.45rem; overflow: hidden; background: var(--divider); accent-color: var(--accent); }
  progress::-webkit-progress-bar { background: var(--divider); }
  progress::-webkit-progress-value { background: var(--accent); }
  progress::-moz-progress-bar { background: var(--accent); }
  #status { color: var(--text-secondary); }
  #status[data-kind="ok"] { color: var(--link); font-weight: 600; }
  #status[data-kind="error"], #flash-error { color: var(--danger); }
  #flash-error:empty { display: none; }
  #status:empty { display: none; }
  summary { cursor: pointer; color: var(--text-primary); font-weight: 600; }
  pre { max-height: 14rem; margin: 0.75rem 0 0; padding: 0.75rem; background: var(--background); font-size: 0.8rem; white-space: pre-wrap; }
  .notice { padding: 1rem 1.25rem; border: 1px solid var(--divider); border-radius: var(--radius); background: var(--surface); }
  .notice p { margin: 0 0 0.5rem; }
  .notice.danger { border-color: var(--danger); }
  .notice.warn { border-color: var(--warning); }
</style>
