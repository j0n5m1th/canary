<script lang="ts">
  import { byteLength } from "./fields.ts";
  let { value, max }: { value: string; max: number } = $props();
  const n = $derived(byteLength(value));
</script>

<span class="counter" class:over={n > max}>{n} / {max} bytes</span>
