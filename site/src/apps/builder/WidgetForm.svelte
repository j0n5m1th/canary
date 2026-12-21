<script lang="ts">
  // The selected widget's fields. Built for one widget id and kind (the inspector re-creates it when either
  // changes), and kept in step with the model by `bound`.
  import { PALETTE, paletteEntry } from "../../lib/builder/catalog.ts";
  import type { KindInfo, Limits } from "../../lib/builder/engine.ts";
  import { cellOf, type Cell } from "../../lib/builder/model.ts";
  import { minimumText } from "../../lib/builder/sizing.ts";
  import Counter from "./Counter.svelte";
  import Field from "./Field.svelte";
  import { bound, numberOf } from "./fields.ts";
  import type { BuilderStore } from "./store.svelte.ts";

  let { store, id }: { store: BuilderStore; id: number } = $props();

  /** What the preview-value field takes per widget kind, and ideas for stress cases (long text, big numbers, ...). */
  const PREVIEW_HINTS: Record<string, { what: string; placeholder: string; values: string[] }> = {
    numeric: { what: "a number", placeholder: "123", values: ["123", "-1234.5", "123456.789", "0.0004", "0"] },
    string: { what: "text; (empty) for none", placeholder: "Sample text", values: ["Sample text", "This is an unreasonably long auto routine name, 12345 characters", "(empty)"] },
    boolean: { what: "true or false", placeholder: "true", values: ["true", "false"] },
    number_bar: { what: "a number", placeholder: "62% of the range", values: ["0", "50", "100", "-5"] },
    radial_gauge: { what: "a number", placeholder: "62% of the range", values: ["0", "50", "100", "-5"] },
    number_slider: { what: "a number", placeholder: "62% of the range", values: ["0", "50", "100", "-5"] },
    voltage_view: { what: "volts", placeholder: "12.4", values: ["12.4", "7.5", "6.0", "13.8"] },
    match_time: { what: "seconds", placeholder: "83", values: ["83", "15", "3", "0"] },
    color_view: { what: "a color such as #ff8800; (empty) for none", placeholder: "#2f9cff", values: ["#2f9cff", "#ff3b30", "#34c759", "(empty)"] },
    pose2d: { what: "x, y, degrees", placeholder: "3.46, 7.89, 90", values: ["3.46, 7.89, 90", "-12.5, 0.3, -179"] },
    toggle_switch: { what: "true or false", placeholder: "true", values: ["true", "false"] },
    selectable: { what: "the options, comma separated; the second is selected", placeholder: "Option A, Option B, Option C", values: ["Option A, Option B, Option C", "Red, Green, Blue, Yellow"] },
    button_group: { what: "the options, comma separated; the second is selected", placeholder: "Option A, Option B, Option C", values: ["Option A, Option B, Option C", "Red, Green"] },
  };

  // svelte-ignore state_referenced_locally
  const L: Limits = store.limits;
  const w = $derived(store.page.widgets.find((x) => x.id === id));
  const index = $derived(store.page.widgets.findIndex((x) => x.id === id));
  const kind = $derived(w?.kind ?? "");
  const info = $derived(L.kinds.find((k) => k.name === kind) as KindInfo | undefined);
  const entry = $derived(paletteEntry(kind));
  const hints = $derived(PREVIEW_HINTS[kind]);

  const topicMax = $derived(kind === "command_button" ? L.commandBaseMax : kind === "selectable" || kind === "button_group" ? L.selectableBaseMax : L.topicMax);
  const topicBase = $derived(
    kind === "command_button" ? "path of the command you published, such as /Tunables/Home"
      : kind === "selectable" || kind === "button_group" ? "base path: the board reads <topic>/options and <topic>/selected"
        : "NetworkTables topic",
  );

  /** The parser's complaint for the member at `member` (or below it), else "". */
  function complaint(member: string): string {
    const v = store.verdict;
    if (v.ok) return "";
    const here = `widgets[${index}].${member}`;
    return v.path === here || v.path.startsWith(`${here}.`) || v.path.startsWith(`${here}[`) ? v.detail : "";
  }
  const topicError = $derived.by(() => {
    const m = complaint("topic");
    return m !== "" && w?.topic === "" ? "Enter the NetworkTables topic this widget reads." : m;
  });
  const cellError = $derived.by(() => {
    const v = store.verdict;
    const here = `widgets[${index}].${store.layout}`;
    return !v.ok && (v.path === here || v.path.startsWith(`${here}.`) || v.path.startsWith(`${here}[`)) ? v.detail : "";
  });

  const cell = $derived(w ? cellOf(store.page, w, store.layout) : null);
  const rect = $derived(store.picture && store.picture.layout === store.layout ? store.picture.image.widgets[index] : undefined);
  const sizeText = $derived.by(() => {
    if (!rect || !info) return "";
    return rect.tooSmall
      ? `This widget is ${rect.w} x ${rect.h} px: too small. The board draws a "too small" placeholder below ${minimumText(info.min)}.`
      : `This widget is ${rect.w} x ${rect.h} px (this kind needs at least ${minimumText(info.min)}).`;
  });

  const cellFields: Array<[string, keyof Cell, number]> = [["Column", "col", 1], ["Row", "row", 1], ["Width", "cols", 1], ["Height", "rows", 1]];

  function setCellField(pick: keyof Cell, input: HTMLInputElement) {
    const v = numberOf(input);
    if (v === null || !w) return;
    const c = cellOf(store.page, w, store.layout);
    // Fields count from 1 for people; the document counts from 0.
    store.say(store.actions.setCell(id, store.layout, { ...c, [pick]: pick === "col" || pick === "row" ? v - 1 : v }));
  }
  const editIds = () => [id];
</script>

{#if w && info}
  <Field label="Type" error={complaint("type")}>
    {#snippet control()}
      <select {@attach bound(() => w.kind)} onchange={(e) => store.actions.changeKind(id, e.currentTarget.value)}>
        {#each PALETTE as p (p.kind)}<option value={p.kind}>{p.title}</option>{/each}
      </select>
    {/snippet}
  </Field>
  {#if entry?.preset && w.kind !== "can_status"}
    <p class="hint">{entry.hint}. The board reads it itself, so there is no topic to enter.</p>
  {/if}

  <Field label={info.use.label === 1 ? `Label (optional; the board says "${info.defaultLabel}" if you leave it)` : "Label"} error={complaint("label")}>
    {#snippet control()}
      <input type="text" autocomplete="off" spellcheck="false" class:invalid={complaint("label") !== ""}
        {@attach bound(() => w.label)} oninput={(e) => store.actions.patchWidget(id, { label: e.currentTarget.value })} />
    {/snippet}
    {#snippet hint()}<Counter value={w.label} max={L.labelMax} />{/snippet}
  </Field>

  {#if info.use.topic > 0}
    <Field label={`Source (${topicBase})`} error={topicError}>
      {#snippet control()}
        <input type="text" autocomplete="off" spellcheck="false" placeholder={entry?.example ?? ""} class:invalid={topicError !== ""}
          {@attach bound(() => w.topic)} oninput={(e) => store.actions.patchWidget(id, { topic: e.currentTarget.value })} />
      {/snippet}
      {#snippet hint()}<Counter value={w.topic} max={topicMax} />{/snippet}
    </Field>
  {/if}

  {#if info.use.unit > 0}
    <Field label="Unit (optional)" error={complaint("unit")}>
      {#snippet control()}
        <input type="text" autocomplete="off" spellcheck="false" class:invalid={complaint("unit") !== ""}
          {@attach bound(() => w.unit)} oninput={(e) => store.actions.patchWidget(id, { unit: e.currentTarget.value })} />
      {/snippet}
      {#snippet hint()}<Counter value={w.unit} max={L.unitMax} />{/snippet}
    </Field>
  {/if}

  {#if info.use.decimals > 0}
    <Field label="Decimals" error={complaint("decimals")}>
      {#snippet control()}
        <select {@attach bound(() => String(w.decimals))} onchange={(e) => store.actions.patchWidget(id, { decimals: Number(e.currentTarget.value) })}>
          {#each Array.from({ length: L.decimalsMax + 1 }, (_, d) => d) as d (d)}<option value={String(d)}>{d}</option>{/each}
        </select>
      {/snippet}
    </Field>
  {/if}

  {#if info.use.min > 0}
    <div class="grid-row">
      {#each [["Minimum", "min"], ["Maximum", "max"]] as const as [name, member] (member)}
        <Field label={name} error={complaint(member)}>
          {#snippet control()}
            <input type="number" min="-1000000000" max="1000000000" step="0.1" inputmode="decimal" class:invalid={complaint(member) !== ""}
              {@attach bound(() => String(w[member]))}
              oninput={(e) => { const v = numberOf(e.currentTarget); if (v !== null) store.actions.patchWidget(id, { [member]: v }); }} />
          {/snippet}
        </Field>
      {/each}
    </div>
  {/if}

  {#if info.use.invert > 0}
    <Field label="Invert (lit when false)" check error={complaint("invert")}>
      {#snippet control()}
        <input type="checkbox" {@attach bound(() => w.invert)} onchange={(e) => store.actions.patchWidget(id, { invert: e.currentTarget.checked })} />
      {/snippet}
    </Field>
  {/if}

  <!-- What the preview shows this widget with (editor only: never part of the page). -->
  {#if hints}
    <Field label={`Preview value (${hints.what}; only for this preview, never saved in the page)`}>
      {#snippet control()}
        <input type="text" autocomplete="off" spellcheck="false" maxlength="80" list="preview-hints-{kind}" placeholder={hints.placeholder}
          {@attach bound(() => w.sample)} oninput={(e) => store.actions.patchWidget(id, { sample: e.currentTarget.value })} />
      {/snippet}
      {#snippet hint()}
        <datalist id="preview-hints-{kind}">{#each hints.values as h (h)}<option value={h}></option>{/each}</datalist>
      {/snippet}
    </Field>
  {/if}

  <h3>Position and size</h3>
  <p class="hint size-info" class:warn={rect?.tooSmall === true}>{sizeText}</p>
  <button type="button" class="btn secondary small" hidden={rect?.tooSmall !== true} onclick={() => store.say(store.actions.growToFit(id))}>Grow to fit</button>
  <div class="grid-row">
    {#each cellFields as [name, pick, lo] (pick)}
      {@const shift = pick === "col" || pick === "row" ? 1 : 0}
      <Field label={name} error={cellError}>
        {#snippet control()}
          <input type="number" min={lo} max={L.gridMax} step="1" inputmode="numeric" class:invalid={cellError !== ""}
            {@attach bound(() => String(cell ? cell[pick] + shift : ""))} oninput={(e) => setCellField(pick, e.currentTarget)} />
        {/snippet}
      </Field>
    {/each}
  </div>

  <div class="align-row edit-row">
    <button type="button" class="btn secondary small" onclick={() => store.actions.copy(editIds())}>Copy</button>
    <button type="button" class="btn secondary small" onclick={() => store.actions.cut(editIds())}>Cut</button>
    <button type="button" class="btn secondary small" onclick={() => store.say(store.actions.duplicate(editIds()))}>Duplicate</button>
    <button type="button" class="btn secondary small" onclick={() => store.say(store.actions.paste(null))}>Paste</button>
    <button type="button" class="btn danger small" onclick={() => store.actions.removeWidgets(editIds())}>Delete widget</button>
  </div>
{/if}
