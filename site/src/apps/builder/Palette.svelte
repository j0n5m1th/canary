<script lang="ts">
  // The widget list. A click or tap (or Enter) adds the widget at the first free spot; dragging with a mouse
  // or pen carries it onto the board and drops it on a cell. A finger drags from the grip at the item's left
  // edge; anywhere else touch scrolls the list (browsers cancel a touch's pointer events once it scrolls),
  // so tapping is the other touch way to add.
  import { GROUPS, PALETTE, type PaletteEntry } from "../../lib/builder/catalog.ts";
  import { canPlace, gridOf } from "../../lib/builder/model.ts";
  import type { BuilderStore } from "./store.svelte.ts";

  let { store }: { store: BuilderStore } = $props();

  const DRAG_START_PX = 6;
  interface Carry { entry: PaletteEntry; startX: number; startY: number; active: boolean; x: number; y: number }
  let carry = $state<Carry | null>(null);
  let suppressClick = false;

  function spot(entry: PaletteEntry, e: PointerEvent): { col: number; row: number; ok: boolean } | null {
    const at = store.board?.cellAtClient(e.clientX, e.clientY);
    if (!at) return null;
    const grid = gridOf(store.page, store.layout);
    // The cursor is on the widget's top-left cell, pulled in so it still fits the grid.
    const col = Math.min(at.col, Math.max(0, grid.cols - entry.cols));
    const row = Math.min(at.row, Math.max(0, grid.rows - entry.rows));
    return { col, row, ok: canPlace(store.page, store.layout, { col, row, cols: entry.cols, rows: entry.rows }) };
  }

  function down(entry: PaletteEntry, e: PointerEvent) {
    if (e.button !== 0 || (e.pointerType === "touch" && !(e.target as HTMLElement).closest(".pal-grip"))) return;
    carry = { entry, startX: e.clientX, startY: e.clientY, active: false, x: e.clientX, y: e.clientY };
    (e.currentTarget as HTMLElement).setPointerCapture(e.pointerId);
  }

  function move(entry: PaletteEntry, e: PointerEvent) {
    if (!carry) return;
    if (!carry.active) {
      if (Math.hypot(e.clientX - carry.startX, e.clientY - carry.startY) < DRAG_START_PX) return;
      carry.active = true;
    }
    carry.x = e.clientX;
    carry.y = e.clientY;
    const at = spot(entry, e);
    store.ghosts = at ? [{ cell: { col: at.col, row: at.row, cols: entry.cols, rows: entry.rows }, ok: at.ok }] : [];
  }

  function finish(entry: PaletteEntry, e: PointerEvent, drop: boolean) {
    if (!carry) return;
    const c = carry;
    carry = null;
    store.ghosts = [];
    const el = e.currentTarget as HTMLElement;
    if (el.hasPointerCapture(e.pointerId)) el.releasePointerCapture(e.pointerId);
    if (!c.active) return; // a plain click: the click handler adds it
    suppressClick = true;
    if (!drop) return;
    const at = spot(entry, e);
    if (!at) return; // let go outside the board: nothing happens
    if (!at.ok) {
      store.note("There is no room for it there.");
      return;
    }
    store.say(store.actions.addWidget(entry.kind, store.layout, { col: at.col, row: at.row }));
  }

  function click(entry: PaletteEntry) {
    if (suppressClick) {
      suppressClick = false;
      return;
    }
    store.say(store.actions.addWidget(entry.kind, store.layout, null));
  }
</script>

<section id="palette-pane" class="pane" aria-labelledby="palette-title">
  <h2 id="palette-title">Widgets</h2>
  <p class="hint">Drag onto the board, or tap to add. On a touch screen, drag from the grip.</p>
  <ul id="palette" class="palette">
    {#each GROUPS as group (group.title ?? "")}
      {#if group.title !== null}
        <li class="pal-heading"><strong>{group.title}</strong>{group.hint ?? ""}</li>
      {/if}
      {#each PALETTE.filter(group.has) as entry (entry.kind)}
        <li>
          <button
            type="button"
            class="pal"
            data-kind={entry.kind}
            onpointerdown={(e) => down(entry, e)}
            onpointermove={(e) => move(entry, e)}
            onpointerup={(e) => finish(entry, e, true)}
            onpointercancel={(e) => finish(entry, e, false)}
            onclick={() => click(entry)}
          >
            <span class="pal-grip" aria-hidden="true"></span>
            <span class="pal-title">{entry.title}</span>
            <span class="pal-hint">{entry.hint}</span>
          </button>
        </li>
      {/each}
    {/each}
  </ul>
</section>

{#if carry?.active}
  <div class="drag-chip" style:left="{carry.x + 12}px" style:top="{carry.y + 12}px">{carry.entry.title}</div>
{/if}
