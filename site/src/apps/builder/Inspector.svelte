<script lang="ts">
  // The forms: page settings, the list of widgets, and the selected widget's fields. Which fields a widget
  // shows comes from the firmware parser's own table (KindInfo.use), so a kind never offers a field the
  // board would reject. Edits go through the same actions as dragging.
  import type { AlignMode } from "../../lib/builder/model.ts";
  import { ORDER_FIRST, ORDER_LAST } from "../../lib/builder/project.ts";
  import Counter from "./Counter.svelte";
  import Field from "./Field.svelte";
  import { bound, numberOf } from "./fields.ts";
  import type { BuilderStore } from "./store.svelte.ts";
  import WidgetForm from "./WidgetForm.svelte";

  let { store }: { store: BuilderStore } = $props();
  // svelte-ignore state_referenced_locally
  const L = store.limits;

  const badIndex = $derived(store.verdict.ok ? -1 : /^widgets\[(\d+)\]/.exec(store.verdict.path)?.[1] ?? "-1");
  const selectedWidget = $derived(store.page.widgets.find((x) => x.id === store.selected) ?? null);
  const many = $derived(store.multi.length > 1);
  // The form is rebuilt when a different widget (or kind, or hold) is selected, and kept while one is edited.
  const signature = $derived(many ? `many:${store.multi.join(",")}:${store.layout}` : selectedWidget ? `${selectedWidget.id}:${selectedWidget.kind}:${store.layout}` : "none");

  const pageKeyError = $derived(store.keyProblem ?? "");
  const orderError = $derived(
    (!store.verdict.ok && (store.verdict.path === "order" || store.verdict.path.startsWith("order.")) ? store.verdict.detail : "") || (store.orderProblem ?? ""),
  );
  const hiddenError = $derived(!store.verdict.ok && store.verdict.path === "hidden" ? store.verdict.detail : "");

  const modes: Array<[AlignMode, string]> = [["left", "Left edges"], ["hcenter", "Centers, across"], ["right", "Right edges"], ["top", "Top edges"], ["vcenter", "Centers, down"], ["bottom", "Bottom edges"]];
</script>

<section id="inspector" class="pane" aria-labelledby="inspector-title">
  <h2 id="inspector-title">Page</h2>
  <div id="page-form">
    <Field label="Page key (file name, and the /Canary/Pages/ topic)" error={pageKeyError}>
      {#snippet control()}
        <input type="text" autocomplete="off" spellcheck="false" class:invalid={pageKeyError !== ""} aria-invalid={pageKeyError !== "" ? "true" : undefined}
          {@attach bound(() => store.page.key)} oninput={(e) => store.actions.patchPage({ key: e.currentTarget.value })} />
      {/snippet}
      {#snippet hint()}<Counter value={store.page.key} max={L.keyMax} />{/snippet}
    </Field>
    <Field label="Order (where it sits among custom pages; each visible page needs its own)" error={orderError}>
      {#snippet control()}
        <input type="number" min={ORDER_FIRST} max={ORDER_LAST} step="1" inputmode="numeric" class:invalid={orderError !== ""}
          disabled={store.page.hidden} title={store.page.hidden ? "Ignored while the page is hidden" : ""}
          {@attach bound(() => String(store.page.order))}
          oninput={(e) => { const v = numberOf(e.currentTarget); if (v !== null) store.actions.patchPage({ order: v }); }} />
      {/snippet}
    </Field>
    <Field label="Hidden (not a swipe target, so its order is ignored; select it by key)" check error={hiddenError}>
      {#snippet control()}
        <input type="checkbox" {@attach bound(() => store.page.hidden)} onchange={(e) => store.actions.patchPage({ hidden: e.currentTarget.checked })} />
      {/snippet}
    </Field>
  </div>

  <h2>On this page</h2>
  <div id="widget-list">
    <ol class="wlist">
      {#each store.page.widgets as w, i (w.id)}
        <li>
          <button type="button" class="wlist-item" class:selected={w.id === store.selected} class:invalid={String(i) === badIndex} data-id={w.id} onclick={() => store.actions.select(w.id)}>
            <span class="wlist-n">{i + 1}</span><span class="wlist-label">{w.label || "(no label)"}</span><span class="wlist-kind">{w.kind}</span>
          </button>
        </li>
      {:else}
        <li class="empty">Nothing yet: drag a widget onto the board, or tap one in the list.</li>
      {/each}
    </ol>
  </div>

  <h2>Widget</h2>
  <div id="widget-form">
    {#key signature}
      {#if many}
        <p class="hint">{store.multi.length} widgets selected. Drag any of them to move the group; hold Shift or Ctrl and click to add or remove one.</p>
        <h3>Align</h3>
        <div class="align-row">
          {#each modes as [mode, label] (mode)}
            <button type="button" class="btn secondary small" onclick={() => store.say(store.actions.align(mode))}>{label}</button>
          {/each}
        </div>
        <div class="align-row edit-row">
          <button type="button" class="btn secondary small" onclick={() => store.actions.copy(store.multi.slice())}>Copy</button>
          <button type="button" class="btn secondary small" onclick={() => store.actions.cut(store.multi.slice())}>Cut</button>
          <button type="button" class="btn secondary small" onclick={() => store.say(store.actions.duplicate(store.multi.slice()))}>Duplicate</button>
          <button type="button" class="btn secondary small" onclick={() => store.say(store.actions.paste(null))}>Paste</button>
          <button type="button" class="btn danger small" onclick={() => store.actions.removeWidgets(store.multi.slice())}>Delete {store.multi.length} widgets</button>
        </div>
      {:else if selectedWidget}
        <WidgetForm {store} id={selectedWidget.id} />
      {:else}
        <p class="empty">Select a widget to edit it.</p>
        <button type="button" class="btn secondary small" onclick={() => store.say(store.actions.paste(null))}>Paste</button>
      {/if}
    {/key}
  </div>
</section>
