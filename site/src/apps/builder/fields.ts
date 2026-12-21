// Small helpers for the inspector's form fields.
import type { Attachment } from "svelte/attachments";

type Input = HTMLInputElement | HTMLSelectElement;

/**
 * Keeps a field showing what the model holds: `read` is re-run (so this follows the store) whenever its
 * state changes, except while the field has the focus, so typing is never overwritten. When the user leaves
 * the field it is set again, so an edit the model refused snaps back.
 */
export function bound(read: () => string | boolean): Attachment<Input> {
  return (el) => {
    const apply = (value: string | boolean) => {
      if (el instanceof HTMLInputElement && el.type === "checkbox") el.checked = value as boolean;
      else if (el.value !== value) el.value = value as string;
    };
    const v = read();
    if (document.activeElement !== el) apply(v);
    // After the other change handlers have run (they read the control and edit the model), show what the model holds.
    const onChange = () => { window.setTimeout(() => apply(read()), 0); };
    el.addEventListener("change", onChange);
    return () => el.removeEventListener("change", onChange);
  };
}

/** A number field's value, or null when it is empty or not a number. */
export function numberOf(i: HTMLInputElement): number | null {
  if (i.value.trim() === "") return null;
  const v = Number(i.value);
  return Number.isFinite(v) ? v : null;
}

export const byteLength = (s: string): number => new TextEncoder().encode(s).length;
