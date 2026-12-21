// Pictures of the board's own pages. Two sources:
//  - src/assets/shots/<name>.png: stills of the promo render (tools/promo), where the simulated robot is
//    publishing data (a pose, drive speeds, alerts), for pages whose golden image is an empty state.
//    Regenerate with `py -3 tools/promo/site_stills.py` after a firmware UI change.
//  - tests/golden/<name>_landscape.png: the firmware's golden-image tests (renders of the real page code).
import type { ImageMetadata } from "astro";

const stills = import.meta.glob<{ default: ImageMetadata }>("../assets/shots/*.png", { eager: true });
const golden = import.meta.glob<{ default: ImageMetadata }>("../../../tests/golden/*_landscape.png", { eager: true });

export function shot(name: string): ImageMetadata {
  const hit = stills[`../assets/shots/${name}.png`] ?? golden[`../../../tests/golden/${name}_landscape.png`];
  if (!hit) throw new Error(`no picture for "${name}" (site/src/assets/shots/${name}.png or tests/golden/${name}_landscape.png)`);
  return hit.default;
}
