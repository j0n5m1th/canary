<script lang="ts">
  // The page builder: lay out custom pages for the board, then copy or download the JSON or robot code.
  import { onMount } from "svelte";
  import { levelName } from "../../lib/builder/hub_alerts.ts";
  import Board from "./Board.svelte";
  import Inspector from "./Inspector.svelte";
  import Output from "./Output.svelte";
  import Palette from "./Palette.svelte";
  import ProjectBar from "./ProjectBar.svelte";
  import { BuilderStore, loadEngine } from "./store.svelte.ts";

  let store = $state.raw<BuilderStore | null>(null);
  let failure = $state<string | null>(null);

  onMount(() => {
    let detach: (() => void) | undefined;
    let gone = false;
    loadEngine().then(
      (engine) => {
        if (gone) return;
        const s = new BuilderStore(engine);
        store = s;
        s.startup();
        detach = s.attachGlobalHandlers();
      },
      (e: unknown) => { failure = e instanceof Error ? e.message : String(e); },
    );
    return () => {
      gone = true;
      detach?.();
    };
  });
</script>

<div class="builder-app">
  <p class="eyebrow">Tools</p>
  <h1>Builder</h1>
  <p class="lede">Lay out custom pages for the board, then copy or download the JSON, or copy robot code that publishes it. The preview is the board's own page code, running in your browser. Everything stays in this browser until you share it.</p>

  {#if store?.pkg}
    <p id="systemcore-pkg" class="hint">
      <a id="systemcore-pkg-link" href={store.pkg.link} download>Install the page builder on a Systemcore</a> <span id="systemcore-pkg-version">{store.pkg.version}</span>: download the package, then drag it onto the Systemcore's web page. It then opens from the Systemcore's own address.<br />
      SHA-256 <code id="systemcore-pkg-sha">{store.pkg.sha}</code> (<a id="systemcore-pkg-sums" href={store.pkg.sums}>checksum file</a>, <a id="systemcore-pkg-sig" href={store.pkg.sig}>signature</a> by the release key in <a href="/release-config.json">release-config.json</a>)
    </p>
  {/if}

  {#if store && store.alerts.length > 0}
    <div id="version-alert" class="version-alert" data-level={levelName(store.alerts[0].level)} role="status" aria-live="polite">
      <ul id="version-alert-list">
        {#each store.alerts as alert (alert.text)}
          <li><strong>{`Version mismatch (${levelName(alert.level)}): `}</strong>{alert.text}</li>
        {/each}
      </ul>
      <p>Install the matching page builder package, or update the board's firmware, so both are the same version.</p>
    </div>
  {/if}

  {#if failure !== null}
    <section id="fail" class="pane">
      <p><strong>The page builder could not start.</strong> It needs a browser with WebAssembly (any current Chrome, Edge, Firefox or Safari).</p>
      <p><small><code id="fail-detail">{failure}</code></small></p>
    </section>
  {:else if store === null}
    <p id="loading" role="status">Loading the board's page code…</p>
  {:else}
    <ProjectBar {store} />
    <div id="workspace" class="workspace">
      <Palette {store} />
      <Board {store} />
      <Inspector {store} />
    </div>
    <Output {store} />
  {/if}
</div>
