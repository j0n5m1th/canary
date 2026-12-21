<script lang="ts">
  // What the page turns into: its JSON, or robot code that publishes every page of the project.
  import { LANGUAGES } from "../../lib/builder/snippets.ts";
  import { copyText, type BuilderStore, type OutputTab } from "./store.svelte.ts";

  let { store }: { store: BuilderStore } = $props();

  let area: HTMLTextAreaElement;
  let confirming = $state(false);
  let confirmTimer: number | undefined;

  const tabs: Array<{ id: OutputTab; dom: string; label: string }> = [
    { id: "json", dom: "out-json", label: "JSON" },
    ...LANGUAGES.map((l, i) => ({ id: l.id as OutputTab, dom: `out-${l.id}`, label: i === 0 ? `Robot code: ${l.label}` : l.label })),
  ];

  const usable = $derived(store.verdict.ok && store.keyProblem === null);
  const isJson = $derived(store.outputTab === "json");
  const bytes = $derived(new TextEncoder().encode(store.json).length);
  const verdict = $derived.by((): { text: string; kind: "ok" | "warn" | "error" } => {
    if (store.verdict.ok && store.keyProblem === null && store.orderProblem !== null) return { text: `Valid, but ${store.orderProblem}`, kind: "warn" };
    if (store.verdict.ok && store.keyProblem === null) return { text: "Valid: the board's own parser accepts this page.", kind: "ok" };
    return { text: store.keyProblem !== null && store.verdict.ok ? `Page key: ${store.keyProblem}` : store.verdict.ok ? "" : store.verdict.text, kind: "error" };
  });
  // The key is the file's stem, so a name that is awkward in a shell is passed with --key instead.
  const publishCmd = $derived.by(() => {
    if (!usable) return "";
    const key = store.page.key;
    const target = /^[A-Za-z0-9._-]+$/.test(key) ? `${key}.json` : `--key '${key.replace(/'/g, "'\\''")}' page.json`;
    return `python scripts/publish-page.py --host <ip> ${target} --activate`;
  });

  async function copy() {
    await copyText(area.value, area);
    store.note("Copied.");
  }
  function reset() {
    if (!confirming) {
      confirming = true;
      confirmTimer = window.setTimeout(() => { confirming = false; }, 4000);
      return;
    }
    window.clearTimeout(confirmTimer);
    confirming = false;
    store.startOver();
  }
</script>

<section id="output" class="pane output" aria-labelledby="output-title">
  <h2 id="output-title">Output</h2>
  <div class="tabs" role="tablist" aria-label="Output">
    {#each tabs as t (t.id)}
      <button id={t.dom} type="button" role="tab" aria-selected={store.outputTab === t.id} onclick={() => { store.outputTab = t.id; }}>{t.label}</button>
    {/each}
  </div>
  <p id="verdict" role="status" aria-live="polite" data-kind={verdict.kind}>{verdict.text}</p>
  <textarea id="json" readonly spellcheck="false" aria-label="Output" rows="14" bind:this={area} value={store.outputText}></textarea>
  <div class="output-bar">
    <span id="size" class="counter" class:over={bytes > store.limits.maxBytes}>{isJson ? `${bytes} / ${store.limits.maxBytes} bytes` : ""}</span>
    <span class="spacer"></span>
    <button id="reset-btn" type="button" class="btn secondary" onclick={reset}>{confirming ? "Click again to clear everything" : "Start over"}</button>
    <button id="copy-btn" type="button" class="btn secondary" onclick={copy}>Copy</button>
    <button id="download-btn" type="button" class="btn" hidden={!isJson} onclick={() => store.downloadCurrent()}>Download {store.page.key || "page"}.json</button>
  </div>
  <p id="code-hint" class="hint" hidden={isJson}>Put each page's downloaded JSON in the robot project at src/main/deploy/pages/&lt;key&gt;.json ({store.project.pages.map((p) => `${p.key}.json`).join(", ")}). The code publishes every page of this project.</p>
  <div id="publish-hint" hidden={!(usable && isJson)}>
    <p class="hint">Publish it to a board on the same NetworkTables server:</p>
    <pre id="publish-cmd">{publishCmd}</pre>
  </div>
</section>
