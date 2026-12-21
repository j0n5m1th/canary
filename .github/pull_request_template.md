## What and why

<!-- What this changes and why, in a few sentences. One change per pull request. Link the issue: "Fixes #123". -->

## Checklist

<!-- The steps are explained in docs/developing.md, "Before you open a pull request". Tick a box when
it is done or does not apply. Docs only: run `python scripts/check-docs.py` for 1 and 2, skip 3-6 and 10.
Python scripts only: run `python scripts/run-tests.py --python-only` for 2, skip 3-5. -->

- [ ] 1. `python scripts/format.py --check` passes
- [ ] 2. `python scripts/run-tests.py --golden` passes
- [ ] 3. A visual change updates the golden images, and I reviewed every difference picture
- [ ] 4. A change under `src/` builds with `--werror`, debug and release
- [ ] 5. SRAM headroom (`python scripts/report-memory.py`), before → after:
- [ ] 6. New logic has a host test; a changed behavior updates `docs/internals/behavior.md`
- [ ] 7. The docs are updated, in the words of `CONTEXT.md`
- [ ] 8. A hard-to-reverse decision has a record in `docs/adr/`
- [ ] 9. No setting is stored on the Board
- [ ] 10. Tested on a Board (say what below), or not tested on hardware

## Tested on a Board

<!-- What you checked on real hardware, or "not tested on hardware". -->
