<script lang="ts">
  // Docs search over the Pagefind index that build.mjs writes into /pagefind/ (same origin, so the CSP is untouched).
  import { onMount } from "svelte";

  interface Hit { url: string; title: string; excerpt: string }
  interface PagefindApi {
    search(q: string): Promise<{ results: { data(): Promise<{ url: string; meta: { title?: string }; excerpt: string }> }[] }>;
  }

  let query = $state("");
  let hits = $state<Hit[]>([]);
  let status = $state<"idle" | "loading" | "ready" | "unavailable">("idle");
  let open = $state(false);
  let active = $state(-1);
  let input: HTMLInputElement | undefined = $state();
  let api: PagefindApi | undefined;
  let seq = 0;

  async function load(): Promise<PagefindApi | undefined> {
    if (api) return api;
    status = "loading";
    try {
      // Not bundled: the index is built after the site, so there is nothing to resolve at build time.
      const url = "/pagefind/pagefind.js"; // a variable, so the bundler leaves the import alone
      api = (await import(/* @vite-ignore */ url)) as unknown as PagefindApi;
      status = "ready";
    } catch {
      status = "unavailable";
    }
    return api;
  }

  async function run(q: string) {
    const mine = ++seq;
    if (q.trim().length < 2) { hits = []; return; }
    const p = await load();
    if (!p) return;
    const found = await p.search(q);
    const top = await Promise.all(found.results.slice(0, 8).map(async (r) => {
      const d = await r.data();
      return { url: d.url, title: d.meta.title ?? d.url, excerpt: d.excerpt };
    }));
    if (mine === seq) { hits = top; active = -1; }
  }

  function onKey(e: KeyboardEvent) {
    if (e.key === "ArrowDown") { active = Math.min(hits.length - 1, active + 1); e.preventDefault(); }
    else if (e.key === "ArrowUp") { active = Math.max(-1, active - 1); e.preventDefault(); }
    else if (e.key === "Enter" && active >= 0) { location.href = hits[active].url; }
    else if (e.key === "Escape") { open = false; input?.blur(); }
  }

  onMount(() => {
    const slash = (e: KeyboardEvent) => {
      if (e.key !== "/" || e.ctrlKey || e.metaKey || e.altKey) return;
      const t = e.target as HTMLElement;
      if (t.isContentEditable || /^(INPUT|TEXTAREA|SELECT)$/.test(t.tagName)) return;
      e.preventDefault();
      input?.focus();
    };
    document.addEventListener("keydown", slash);
    return () => document.removeEventListener("keydown", slash);
  });
</script>

<div class="search" role="search">
  <label class="sr-only" for="doc-search">Search the documentation</label>
  <input
    id="doc-search" type="search" placeholder="Search docs   /" autocomplete="off" spellcheck="false"
    bind:this={input} bind:value={query}
    oninput={() => { open = true; run(query); }}
    onfocus={() => { open = true; load(); }}
    onkeydown={onKey}
    role="combobox" aria-expanded={open && hits.length > 0} aria-controls="doc-search-results" aria-autocomplete="list"
  />
  {#if open && query.trim().length >= 2}
    <ul id="doc-search-results" class="results" role="listbox">
      {#each hits as h, i}
        <li role="option" aria-selected={i === active}>
          <a href={h.url} class:active={i === active}>
            <strong>{h.title}</strong>
            <span>{@html h.excerpt}</span>
          </a>
        </li>
      {:else}
        <li class="none" role="presentation">{status === "unavailable" ? "Search is not available in this build." : status === "loading" ? "Loading…" : "No results."}</li>
      {/each}
    </ul>
  {/if}
</div>

<svelte:window onclick={(e) => { if (!(e.target as HTMLElement).closest?.(".search")) open = false; }} />

<style>
  .search { position: relative; margin-bottom: 1rem; }
  input { width: 100%; min-height: 2.5rem; padding: 0.5rem 0.8rem; border: 1px solid var(--divider); border-radius: var(--radius-sm); background: var(--surface); color: var(--text-primary); font: inherit; font-size: 0.9rem; }
  /* The sidebar scrolls, so an outline drawn outside the field is clipped; draw it inside instead. */
  input:focus-visible { outline-offset: -2px; }
  input::placeholder { color: var(--text-secondary); }
  /* 16px stops iOS from zooming the page when the field is focused. */
  @media (max-width: 56rem) { input { min-height: 2.75rem; font-size: 1rem; } }
  .results { position: absolute; z-index: 20; left: 0; right: 0; top: calc(100% + 0.3rem); max-height: 24rem; overflow-y: auto; margin: 0; padding: 0.3rem; list-style: none; border: 1px solid var(--divider); border-radius: var(--radius-sm); background: var(--surface-raised); box-shadow: 0 12px 32px rgb(0 0 0 / 0.35); }
  .results a { display: block; padding: 0.5rem 0.65rem; border-radius: 0.4rem; text-decoration: none; color: var(--text-secondary); font-size: 0.85rem; }
  .results a:hover, .results a.active { background: var(--background); }
  .results strong { display: block; color: var(--text-primary); font-size: 0.92rem; }
  .results span { display: block; margin-top: 0.15rem; line-height: 1.4; }
  .results :global(mark) { background: color-mix(in srgb, var(--accent) 35%, transparent); color: var(--text-primary); border-radius: 0.2rem; }
  .none { padding: 0.6rem 0.65rem; color: var(--text-secondary); font-size: 0.9rem; }
</style>
