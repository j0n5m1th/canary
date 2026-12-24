# Pages are a small grid of widgets with a fixed cap

A Page is a grid (at most 8 by 8 cells) holding at most 9 widgets, with an optional second grid for portrait. The Robot program may publish at most 8 Custom pages, each at most 8,000 bytes, and a Selectable holds at most 16 options of 31 bytes. A page larger than the grid is a registry bug that is asserted, not clamped, and a custom page that does not fit is reported on `/Canary/Status/Pages`, not partly drawn. A widget whose cell is too small shows a placeholder instead of the page being rejected.

The caps follow from the budgets in ADR 0008: only one page is alive, and its widgets' Subscriptions share 23 slots (12 permanent, up to 9 for the page, 2 spare), which is why each Selectable costs exactly one slot. The LVGL pool is the other limit. These numbers are published to tools in `/Canary/Status/Info` under `limits`.

The origin of the specific numbers is not recorded beyond those budgets. Raising a cap means raising the Subscription slots or the pool, with measurements of both, so the limit is a decision about the Board and not a tunable in the page format.
