<script lang="ts">
  // One labelled form field: caption, the control, an optional hint (a byte counter, a list) and the
  // parser's complaint under it.
  import type { Snippet } from "svelte";

  let { label, error = "", check = false, control, hint }: { label: string; error?: string; check?: boolean; control: Snippet; hint?: Snippet } = $props();
</script>

<label class="field" class:check>
  {#if check}
    {@render control()}
    <span class="field-label">{label}</span>
  {:else}
    <span class="field-label">{label}</span>
    {@render control()}
  {/if}
  {@render hint?.()}
  <span class="field-error" role="alert">{error}</span>
</label>
