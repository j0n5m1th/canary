<script lang="ts">
  // The simulated board display: the firmware's own rendering on a canvas, with an overlay above it that
  // draws the grid and one box per widget and turns pointer and keyboard input into selecting, moving and
  // resizing. All overlay coordinates are panel pixels (the overlay is a panel-sized element scaled to
  // fit), so the geometry in geometry.ts applies unchanged at any zoom.
  import { onMount, untrack } from "svelte";
  import { cellRect, pointToCell, stride, type Rect, type Size } from "../../lib/builder/geometry.ts";
  import { canPlace, cellOf, gridOf, setCells, type Cell, type Layout } from "../../lib/builder/model.ts";
  import { MOD, type BuilderStore, type CellPos } from "./store.svelte.ts";

  let { store }: { store: BuilderStore } = $props();

  type Edges = { l: boolean; r: boolean; t: boolean; b: boolean };
  type Drag =
    | { kind: "move"; ids: number[]; startX: number; startY: number; origins: Map<number, Cell>; candidate: Map<number, Cell>; moved: boolean }
    | { kind: "resize"; id: number; edges: Edges; startX: number; startY: number; origin: Cell; candidate: Cell; moved: boolean }
    | { kind: "marquee"; startX: number; startY: number; additive: boolean; base: number[]; rect: Rect };
  interface MenuItem { label: string; run: () => void; hint?: string; danger?: boolean; disabled?: boolean }

  const HANDLES = ["n", "s", "e", "w", "ne", "nw", "se", "sw"] as const;
  /** The board's border (builder.css), per side. */
  const BOARD_BORDER_PX = 6;
  /** What the stage holds above and below the board (heading, tabs, toggles, hints, status line), so a portrait board fits the window. */
  const BOARD_CHROME_PX = 224;
  const MIN_ZOOM = 0.6;
  const MAX_ZOOM = 2;
  /** A held finger or pen this long, without moving, opens the menu (touch has no right button). */
  const LONG_PRESS_MS = 500;
  const LONG_PRESS_SLOP_PX = 10;

  // svelte-ignore state_referenced_locally
  const [LW, LH] = store.limits.landscape;
  // svelte-ignore state_referenced_locally
  const inset = store.limits.safeAreaInset;
  const panelOf = (layout: Layout): Size => (layout === "portrait" ? { w: LH, h: LW } : { w: LW, h: LH });

  let stage: HTMLElement;
  let boardEl: HTMLElement;
  let canvas: HTMLCanvasElement;
  let overlay: HTMLElement;
  let draws = $state(0);
  let boardWidth = $state(Math.round(LW));
  let marquee = $state<Rect | null>(null);
  let menu = $state<{ x: number; y: number; items: MenuItem[]; rev: number } | null>(null);
  let menuEl: HTMLElement | undefined = $state();

  let drag: Drag | null = null;
  let press: { timer: number; x: number; y: number } | null = null;
  /** Where the pointer is over the board (client pixels), or null when it is elsewhere. */
  let hoverAt: { x: number; y: number } | null = null;

  const panel = $derived(panelOf(store.layout));
  const grid = $derived(gridOf(store.page, store.layout));
  const scale = $derived(boardWidth / panel.w || 1);
  const stale = $derived(store.picture !== null && store.picture.layout !== store.layout);
  const flagged = $derived(store.picture?.layout === store.layout ? store.picture.image.widgets : []);
  const badIndex = $derived(store.verdict.ok ? -1 : widgetIndexOf(store.verdict.path));
  const cells = $derived(
    Array.from({ length: grid.rows * grid.cols }, (_, n) => cellRect(panel, inset, grid, { col: n % grid.cols, row: Math.floor(n / grid.cols), cols: 1, rows: 1 })),
  );
  const boxes = $derived(store.page.widgets.map((w) => ({ w, rect: cellRect(panel, inset, grid, cellOf(store.page, w, store.layout)) })));

  /** `widgets[3].label` -> 3, else -1. */
  function widgetIndexOf(path: string): number {
    const m = /^widgets\[(\d+)\]/.exec(path);
    return m ? Number(m[1]) : -1;
  }

  // ---- geometry ----

  /**
   * The one zoom both orientations are drawn at, so a portrait board is the landscape board turned, not a bigger one:
   * the panel's long side must fit the room beside the widget list and the forms (width) and the window (height,
   * less what sits above and below the board), up to twice the panel's pixels.
   */
  function fit(): void {
    if (!stage) return;
    const style = getComputedStyle(stage);
    const room = stage.clientWidth - parseFloat(style.paddingLeft) - parseFloat(style.paddingRight) - 2 * BOARD_BORDER_PX;
    const tall = window.innerHeight - BOARD_CHROME_PX - 2 * BOARD_BORDER_PX;
    const zoom = Math.min(MAX_ZOOM, Math.max(MIN_ZOOM, Math.min(room, tall) / LW));
    boardWidth = Math.round(panel.w * zoom);
  }

  function cellAtClient(clientX: number, clientY: number): CellPos | null {
    const r = boardEl.getBoundingClientRect();
    if (clientX < r.left || clientX > r.right || clientY < r.top || clientY > r.bottom) return null;
    return pointToCell(panel, inset, grid, (clientX - r.left - BOARD_BORDER_PX) / scale, (clientY - r.top - BOARD_BORDER_PX) / scale);
  }

  // ---- the picture ----

  $effect(() => {
    const pic = store.picture;
    untrack(() => {
      const ctx = canvas.getContext("2d")!;
      if (!pic) {
        // The picture belongs to a page that is no longer shown: blank the canvas.
        ctx.fillStyle = "#000";
        ctx.fillRect(0, 0, canvas.width, canvas.height);
        return;
      }
      const { image } = pic;
      if (canvas.width !== image.width || canvas.height !== image.height) {
        canvas.width = image.width;
        canvas.height = image.height;
      }
      ctx.putImageData(new ImageData(image.rgba as Uint8ClampedArray<ArrayBuffer>, image.width, image.height), 0, 0);
      draws++; // end-to-end tests wait on this
    });
  });

  // The layout decides the aspect ratio: refit when it changes.
  $effect(() => {
    void store.layout;
    untrack(fit);
  });

  onMount(() => {
    fit();
    const ro = new ResizeObserver(() => fit());
    ro.observe(stage);
    window.addEventListener("resize", fit);
    store.board = {
      hoverCell: () => (hoverAt ? cellAtClient(hoverAt.x, hoverAt.y) : null),
      cancelDrag: () => {
        if (!drag) return false;
        cancel();
        return true;
      },
      cellAtClient,
    };
    return () => {
      ro.disconnect();
      window.removeEventListener("resize", fit);
      store.board = null;
    };
  });

  // ---- context menu (right click, or a long press on touch) ----

  // The widgets the menu was for may have changed.
  $effect(() => {
    const rev = store.rev;
    untrack(() => {
      if (menu && menu.rev !== rev) closeMenu();
    });
  });

  function menuAt(x: number, y: number, box: HTMLElement | null): void {
    if (box) {
      const id = Number(box.dataset.id);
      if (!store.multi.includes(id)) store.actions.select(id);
    }
    openMenu(x, y, cellAtClient(x, y), box !== null);
  }

  function openMenu(x: number, y: number, cell: CellPos | null, onWidget: boolean): void {
    closeMenu();
    const a = store.actions;
    const ids = onWidget ? store.multi.slice() : [];
    const items: MenuItem[] = [];
    const pasteHere: MenuItem = { label: "Paste here", hint: `${MOD}V`, run: () => store.say(a.paste(cell)), disabled: !a.canPaste() };
    if (ids.length > 0) {
      const what = ids.length === 1 ? (store.page.widgets.find((w) => w.id === ids[0])?.label || "widget") : `${ids.length} widgets`;
      items.push(
        { label: "Copy", hint: `${MOD}C`, run: () => a.copy(ids) },
        { label: "Cut", hint: `${MOD}X`, run: () => a.cut(ids) },
        { label: ids.length === 1 ? "Duplicate" : `Duplicate ${ids.length} widgets`, hint: `${MOD}D`, run: () => store.say(a.duplicate(ids)) },
        pasteHere,
        { label: `Delete ${what}`, hint: "Del", run: () => a.removeWidgets(ids), danger: true },
      );
    } else {
      items.push(pasteHere);
      if (store.page.widgets.length > 0) items.push({ label: "Select all", hint: `${MOD}A`, run: () => a.selectAll() });
    }
    menu = { x, y, items, rev: store.rev };
  }

  function closeMenu(): void {
    menu = null;
  }

  // Keep it on screen, and put the focus in it.
  $effect(() => {
    if (!menu || !menuEl) return;
    const el = menuEl;
    const r = el.getBoundingClientRect();
    const x = Math.max(4, Math.min(menu.x, window.innerWidth - r.width - 4));
    const y = Math.max(4, Math.min(menu.y, window.innerHeight - r.height - 4));
    el.style.left = `${x}px`;
    el.style.top = `${y}px`;
    el.querySelector<HTMLElement>("button:not(:disabled)")?.focus({ preventScroll: true }); // a scroll would dismiss the menu
  });

  // Clicking anywhere else (or Escape, scrolling, resizing, leaving the window) dismisses it.
  $effect(() => {
    if (!menu) return;
    // A scroll event is delivered a frame after the scroll happened, so one caused by what the user did just before
    // opening the menu (focusing the board scrolls it into view) arrives after it opens: only a page that has moved
    // since then dismisses it.
    const { scrollX, scrollY } = window;
    const dismiss = (e: Event) => {
      if (e.type === "scroll" && e.target === document && window.scrollX === scrollX && window.scrollY === scrollY) return;
      if (e.type === "pointerdown" && menuEl?.contains(e.target as Node)) return;
      if (e.type === "keydown" && (e as KeyboardEvent).key !== "Escape") return;
      closeMenu();
    };
    document.addEventListener("pointerdown", dismiss, true);
    document.addEventListener("keydown", dismiss, true);
    document.addEventListener("scroll", dismiss, true);
    window.addEventListener("resize", dismiss);
    window.addEventListener("blur", dismiss);
    return () => {
      document.removeEventListener("pointerdown", dismiss, true);
      document.removeEventListener("keydown", dismiss, true);
      document.removeEventListener("scroll", dismiss, true);
      window.removeEventListener("resize", dismiss);
      window.removeEventListener("blur", dismiss);
    };
  });

  function menuKey(e: KeyboardEvent): void {
    const buttons = [...(menuEl?.querySelectorAll("button:not(:disabled)") ?? [])] as HTMLButtonElement[];
    const i = buttons.indexOf(document.activeElement as HTMLButtonElement);
    if (e.key === "ArrowDown") buttons[(i + 1) % buttons.length].focus({ preventScroll: true });
    else if (e.key === "ArrowUp") buttons[(i - 1 + buttons.length) % buttons.length].focus({ preventScroll: true });
    else return;
    e.preventDefault();
  }

  // ---- pointer ----

  const edgesOf = (handle: string): Edges => ({ l: handle.includes("w"), r: handle.includes("e"), t: handle.includes("n"), b: handle.includes("s") });
  const panelPoint = (e: PointerEvent) => ({ x: e.clientX / scale, y: e.clientY / scale });
  const boardPoint = (e: PointerEvent) => {
    const r = overlay.getBoundingClientRect();
    return { x: (e.clientX - r.left) / scale, y: (e.clientY - r.top) / scale };
  };

  function showGhosts(list: Cell[], ok: boolean): void {
    store.ghosts = list.map((cell) => ({ cell, ok }));
  }
  const hideGhost = () => { if (store.ghosts.length > 0) store.ghosts = []; };

  function down(e: PointerEvent): void {
    if (e.button !== 0) return;
    const target = e.target as HTMLElement;
    const additive = e.shiftKey || e.ctrlKey || e.metaKey;
    const box = target.closest<HTMLElement>(".wbox");
    // The keyboard shortcuts work from anywhere on the page, but the arrow keys act on the board only
    // while it has the focus: clicking it gives it the focus (the pointer events are default-prevented).
    overlay.focus({ preventScroll: true });
    if (e.pointerType !== "mouse") startPress(e, box);
    if (!box) {
      // Empty board: a rubber band selects what it touches; a plain click clears the selection.
      if (!additive) store.actions.select(null);
      const p = boardPoint(e);
      drag = { kind: "marquee", startX: p.x, startY: p.y, additive, base: additive ? store.multi.slice() : [], rect: { x: p.x, y: p.y, w: 0, h: 0 } };
      overlay.setPointerCapture(e.pointerId);
      e.preventDefault();
      return;
    }
    const id = Number(box.dataset.id);
    if (additive) {
      store.actions.select(id, true);
      return;
    }
    const inGroup = store.multi.includes(id) && store.multi.length > 1;
    if (!inGroup) store.actions.select(id);
    const handle = target.dataset.handle;
    const p = panelPoint(e);
    if (handle) {
      const w = store.page.widgets.find((x) => x.id === id);
      if (!w) return;
      const origin = cellOf(store.page, w, store.layout);
      drag = { kind: "resize", id, edges: edgesOf(handle), startX: p.x, startY: p.y, origin, candidate: origin, moved: false };
    } else {
      const ids = inGroup ? store.multi.slice() : [id];
      const origins = new Map<number, Cell>();
      for (const w of store.page.widgets) if (ids.includes(w.id)) origins.set(w.id, cellOf(store.page, w, store.layout));
      drag = { kind: "move", ids, startX: p.x, startY: p.y, origins, candidate: origins, moved: false };
    }
    overlay.setPointerCapture(e.pointerId);
    e.preventDefault();
  }

  function deltaCells(d: { startX: number; startY: number }, p: { x: number; y: number }): { dc: number; dr: number } {
    const st = stride(panel, inset, grid);
    return { dc: Math.round((p.x - d.startX) / st.x), dr: Math.round((p.y - d.startY) / st.y) };
  }

  function resized(d: Extract<Drag, { kind: "resize" }>, dc: number, dr: number): Cell {
    const o = d.origin;
    let { col, row, cols, rows } = o;
    if (d.edges.r) cols = Math.max(1, o.cols + dc);
    if (d.edges.b) rows = Math.max(1, o.rows + dr);
    if (d.edges.l) {
      const shift = Math.min(dc, o.cols - 1); // the left edge cannot pass the right one
      col = o.col + shift;
      cols = o.cols - shift;
    }
    if (d.edges.t) {
      const shift = Math.min(dr, o.rows - 1);
      row = o.row + shift;
      rows = o.rows - shift;
    }
    return { col, row, cols, rows };
  }

  /** Starts timing a long press (touch and pen); moving off or lifting before it fires cancels it. */
  function startPress(e: PointerEvent, box: HTMLElement | null): void {
    endPress();
    const x = e.clientX;
    const y = e.clientY;
    const timer = window.setTimeout(() => {
      press = null;
      cancel();
      menuAt(x, y, box);
    }, LONG_PRESS_MS);
    press = { timer, x, y };
  }

  function endPress(): void {
    if (press) window.clearTimeout(press.timer);
    press = null;
  }

  function move(e: PointerEvent): void {
    if (e.pointerType === "mouse") hoverAt = { x: e.clientX, y: e.clientY };
    if (press && Math.hypot(e.clientX - press.x, e.clientY - press.y) > LONG_PRESS_SLOP_PX) endPress();
    const d = drag;
    if (!d) return;
    if (d.kind === "marquee") {
      const p = boardPoint(e);
      d.rect = { x: Math.min(d.startX, p.x), y: Math.min(d.startY, p.y), w: Math.abs(p.x - d.startX), h: Math.abs(p.y - d.startY) };
      marquee = d.rect;
      return;
    }
    const { dc, dr } = deltaCells(d, panelPoint(e));
    if (d.kind === "resize") {
      d.candidate = resized(d, dc, dr);
      d.moved = (["col", "row", "cols", "rows"] as const).some((k) => d.candidate[k] !== d.origin[k]);
      if (!d.moved) hideGhost();
      else showGhosts([d.candidate], canPlace(store.page, store.layout, d.candidate, d.id));
      return;
    }
    const next = new Map<number, Cell>();
    for (const [id, o] of d.origins) next.set(id, { ...o, col: o.col + dc, row: o.row + dr });
    d.candidate = next;
    d.moved = dc !== 0 || dr !== 0;
    if (!d.moved) hideGhost();
    else showGhosts([...next.values()], setCells(store.page, store.layout, next) !== null);
  }

  function up(e: PointerEvent): void {
    endPress();
    const d = drag;
    if (!d) return;
    drag = null;
    hideGhost();
    if (overlay.hasPointerCapture(e.pointerId)) overlay.releasePointerCapture(e.pointerId);
    if (d.kind === "marquee") {
      marquee = null;
      if (d.rect.w < 3 && d.rect.h < 3) return; // a click, not a drag
      const hit = store.page.widgets
        .filter((w) => {
          const r = cellRect(panel, inset, grid, cellOf(store.page, w, store.layout));
          return r.x < d.rect.x + d.rect.w && d.rect.x < r.x + r.w && r.y < d.rect.y + d.rect.h && d.rect.y < r.y + r.h;
        })
        .map((w) => w.id);
      store.actions.selectMany(d.additive ? [...new Set([...d.base, ...hit])] : hit);
      return;
    }
    if (!d.moved) return;
    store.say(d.kind === "resize" ? store.actions.setCell(d.id, store.layout, d.candidate) : store.actions.setCells(store.layout, d.candidate));
  }

  function cancel(): void {
    endPress();
    drag = null;
    hideGhost();
    marquee = null;
  }

  // ---- keyboard (the arrow keys and the menu key, while the board has the focus; the rest is in the store) ----

  function key(e: KeyboardEvent): void {
    if (store.multi.length === 0 || e.ctrlKey || e.metaKey || e.altKey) return;
    if (e.key === "ContextMenu" || (e.key === "F10" && e.shiftKey)) {
      const box = overlay.querySelector<HTMLElement>(".wbox.selected");
      if (box) {
        const r = box.getBoundingClientRect();
        openMenu(r.left + 8, r.top + 8, cellAtClient(r.left + 8, r.top + 8), true);
        e.preventDefault();
      }
      return;
    }
    const step: Record<string, [number, number]> = { ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1] };
    const delta = step[e.key];
    if (!delta) return;
    e.preventDefault();
    const next = new Map<number, Cell>();
    for (const w of store.page.widgets) {
      if (!store.multi.includes(w.id)) continue;
      const c = cellOf(store.page, w, store.layout);
      // Shift+arrow resizes a single widget; with several selected the arrows move them together.
      next.set(w.id, e.shiftKey && store.multi.length === 1
        ? { ...c, cols: Math.max(1, c.cols + delta[0]), rows: Math.max(1, c.rows + delta[1]) }
        : { ...c, col: c.col + delta[0], row: c.row + delta[1] });
    }
    store.say(store.actions.setCells(store.layout, next));
  }

  function contextmenu(e: MouseEvent): void {
    e.preventDefault();
    menuAt(e.clientX, e.clientY, (e.target as HTMLElement).closest<HTMLElement>(".wbox"));
  }
</script>

<section id="stage" class="pane stage" aria-labelledby="stage-title" bind:this={stage}>
  <h2 id="stage-title">Board</h2>
  <div class="tabs" role="tablist" aria-label="Orientation">
    <button id="tab-landscape" type="button" role="tab" aria-selected={store.layout === "landscape"} onclick={() => store.actions.setLayout("landscape")}>Landscape</button>
    <button id="tab-portrait" type="button" role="tab" aria-selected={store.layout === "portrait"} onclick={() => store.actions.setLayout("portrait")}>Portrait</button>
  </div>
  <label class="sample-toggle">
    <input id="sample-data" type="checkbox" checked={store.sample} onchange={(e) => store.setSample(e.currentTarget.checked)} />
    Show sample data (the board shows <code>--</code> until the robot publishes a value)
  </label>
  <p class="hint">The grids are fixed: 8 columns x 4 rows in landscape, 4 x 8 in portrait, so a cell is about the same shape either way. Each hold has its own layout.</p>
  <div id="board" class="board" class:stale data-draws={draws} bind:this={boardEl} style:--panel-w={panel.w} style:--panel-h={panel.h} style:width="{boardWidth}px">
    <canvas id="screen" width="456" height="280" aria-label="The board's display" bind:this={canvas}></canvas>
    <!-- svelte-ignore a11y_no_noninteractive_tabindex, a11y_no_noninteractive_element_interactions -->
    <div
      id="overlay"
      class="overlay"
      role="application"
      aria-label="Board editor: arrow keys move the selected widgets"
      tabindex="0"
      bind:this={overlay}
      style:width="{panel.w}px"
      style:height="{panel.h}px"
      style:transform="scale({scale})"
      onpointerdown={down}
      onpointermove={move}
      onpointerup={up}
      onpointercancel={cancel}
      onpointerleave={() => { hoverAt = null; }}
      onkeydown={key}
      oncontextmenu={contextmenu}
    >
      {#each cells as r, n (n)}
        <div class="gcell" style:left="{r.x}px" style:top="{r.y}px" style:width="{r.w}px" style:height="{r.h}px"></div>
      {/each}
      {#each boxes as { w, rect }, i (w.id)}
        {@const selected = store.multi.includes(w.id)}
        <div
          class="wbox"
          class:selected
          class:invalid={i === badIndex}
          class:small={flagged[i]?.tooSmall === true}
          data-id={w.id}
          style:left="{rect.x}px"
          style:top="{rect.y}px"
          style:width="{rect.w}px"
          style:height="{rect.h}px"
        >
          <div class="wtag">{i + 1} {w.label}</div>
          {#if selected && store.multi.length === 1}
            {#each HANDLES as h (h)}
              <div class="handle handle-{h}" data-handle={h}></div>
            {/each}
          {/if}
        </div>
      {/each}
      {#each store.ghosts as g, i (i)}
        {@const r = cellRect(panel, inset, grid, g.cell)}
        <div class="ghost {g.ok ? 'ok' : 'bad'}" style:left="{r.x}px" style:top="{r.y}px" style:width="{r.w}px" style:height="{r.h}px"></div>
      {/each}
      {#if marquee}
        <div class="marquee" style:left="{marquee.x}px" style:top="{marquee.y}px" style:width="{marquee.w}px" style:height="{marquee.h}px"></div>
      {/if}
    </div>
  </div>
  <p id="empty-hint" class="hint" hidden={store.page.widgets.length > 0}>An empty page is not valid yet: add at least one widget.</p>
  <p id="note" role="status" aria-live="polite" class="note">{store.noteText}</p>
  <details class="shortcuts">
    <summary>Mouse and keyboard</summary>
    <ul>
      <li>Click a widget to select it; Shift or Ctrl + click adds to the selection; drag on empty board to select several.</li>
      <li>Drag a widget to move it (a selected group moves together); drag its handles to resize.</li>
      <li>Arrow keys move the selection; Shift + arrows resize one widget.</li>
      <li>Ctrl (⌘ on a Mac) + C, X and V copy, cut and paste: a paste lands under the pointer when it is over the board, else in the first free spot, and works on another page or another tab. Ctrl+D duplicates; Delete removes; Ctrl+A selects all.</li>
      <li>Right-click a widget, or an empty cell, for the menu (Copy, Cut, Duplicate, Paste here, Delete); on a touch screen, press and hold. Ctrl+Z undoes, Ctrl+Shift+Z or Ctrl+Y redoes.</li>
    </ul>
  </details>
</section>

{#if menu}
  <!-- svelte-ignore a11y_interactive_supports_focus, a11y_no_noninteractive_element_interactions -->
  <div class="ctx-menu" role="menu" bind:this={menuEl} style:left="{menu.x}px" style:top="{menu.y}px" onkeydown={menuKey}>
    {#each menu.items as it (it.label)}
      <button type="button" role="menuitem" class:danger={it.danger} disabled={it.disabled === true} onclick={() => { closeMenu(); it.run(); }}>
        {it.label}
        {#if it.hint}<div class="ctx-hint">{it.hint}</div>{/if}
      </button>
    {/each}
  </div>
{/if}
