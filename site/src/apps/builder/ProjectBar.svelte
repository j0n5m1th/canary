<script lang="ts">
  // The project: page tabs, undo and redo, and every way in and out of a file.
  import type { BuilderStore } from "./store.svelte.ts";

  let { store }: { store: BuilderStore } = $props();

  let openFile: HTMLInputElement;
  let openFolder: HTMLInputElement;
  let pasteText = $state("");
  const issues = $derived(store.projectIssues);

  async function onOpenFiles(e: Event & { currentTarget: HTMLInputElement }) {
    const input = e.currentTarget;
    for (const f of Array.from(input.files ?? [])) await store.openFile(f);
    input.value = "";
  }
  async function onFolderFiles(e: Event & { currentTarget: HTMLInputElement }) {
    const input = e.currentTarget;
    const files = Array.from(input.files ?? []);
    input.value = "";
    await store.openPageFiles(files);
  }
  function openPasted() {
    if (pasteText.trim() !== "" && store.openText(pasteText, undefined)) pasteText = "";
  }
  function onExample(e: Event & { currentTarget: HTMLSelectElement }) {
    const name = e.currentTarget.value;
    e.currentTarget.value = "";
    if (name) void store.loadExample(name);
  }
</script>

<section id="project-bar" class="pane project-bar" aria-label="Project">
  <div class="bar-row">
    <div id="page-tabs" class="page-tabs" role="tablist" aria-label="Pages">
      {#each store.project.pages as p, i (i)}
        {@const bad = store.pageIsBad(i)}
        <button type="button" class="page-tab" class:bad role="tab" aria-selected={i === store.active} title={bad ? "This page has a problem" : p.key} onclick={() => store.switchPage(i)}>{p.key || "(no key)"}</button>
      {/each}
    </div>
    <button id="add-page-btn" type="button" class="btn small" title="Add a blank page" onclick={() => store.addBlankPage()}>+ Page</button>
    <button id="dup-page-btn" type="button" class="btn secondary small" title="Copy this page" onclick={() => store.duplicatePage()}>Duplicate page</button>
    <button id="delete-page-btn" type="button" class="btn secondary small" title="Delete this page" disabled={store.project.pages.length <= 1} onclick={() => store.deletePage()}>Delete page</button>
  </div>
  <div class="bar-row">
    <button id="undo-btn" type="button" class="btn secondary small" title="Undo (Ctrl+Z)" disabled={!store.canUndo} onclick={store.undo}>Undo</button>
    <button id="redo-btn" type="button" class="btn secondary small" title="Redo (Ctrl+Shift+Z or Ctrl+Y)" disabled={!store.canRedo} onclick={store.redo}>Redo</button>
    <span class="bar-gap"></span>
    <button id="open-btn" type="button" class="btn secondary small" title="Open page JSON files or a saved project (or drop files on this page)" onclick={() => openFile.click()}>Open…</button>
    <input id="open-file" type="file" accept=".json,application/json" multiple hidden bind:this={openFile} onchange={onOpenFiles} />
    <button id="open-folder-btn" type="button" class="btn secondary small" title="Open every page in a folder, such as a robot project's src/main/deploy/pages" onclick={() => store.openFolder(() => openFolder.click())}>Open folder…</button>
    <input id="open-folder" type="file" webkitdirectory hidden bind:this={openFolder} onchange={onFolderFiles} />
    {#if store.examples.length > 0}
      <select id="example-select" class="small" aria-label="Load an example page" onchange={onExample}>
        <option value="">Load an example…</option>
        {#each store.examples as n (n)}<option value={n}>{n}</option>{/each}
      </select>
    {/if}
    <button id="save-pages-btn" type="button" class="btn small" title="Write every page as its own <key>.json: back into the folder you opened (Chrome, Edge), or as one download per page" onclick={() => store.savePages()}>Save all pages</button>
    <button id="save-btn" type="button" class="btn secondary small" title="Save every page in one file you can open again later" onclick={() => store.saveProject()}>Save project</button>
    {#if !store.systemcoreTarget}
      <button id="share-btn" type="button" class="btn secondary small" title="Copy a link that opens a copy of this project" onclick={() => store.share()}>Copy share link</button>
    {/if}
  </div>
  <details class="paste">
    <summary>Paste page JSON</summary>
    <textarea id="paste-text" spellcheck="false" aria-label="Page JSON to open" rows="5" placeholder="Paste a page's JSON here" bind:value={pasteText}></textarea>
    <button id="paste-open" type="button" class="btn secondary small" onclick={openPasted}>Open pasted JSON</button>
  </details>
  <p id="project-note" class="project-note" role="status" hidden={issues.length === 0}>{issues.join("  ")}</p>
</section>
