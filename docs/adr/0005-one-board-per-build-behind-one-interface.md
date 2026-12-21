# One Board per build, behind one interface, under `src/boards/`

Each Board is one directory, `src/boards/<id>/`, holding its `board.cmake`, `board_config.h` (the constexpr `BoardInfo`), the `canary_board_*` implementation and its linker and boot-trace lists. One build is for one Board (`-DCANARY_BOARD=<id>`, default in `src/boards/default_board.txt`), shared code reaches hardware only through the Board interface in `src/board/`, and Board and chip names appear only in `src/boards/` and `src/drivers/`. The firmware is one source tree, so adding a Board means adding a directory (`src/boards/_template/` and `docs/internals/adding-a-board.md`), not forking or branching.

The AMOLED164 is the only supported Board. The goal is a clear path to more Boards in the future. LCD147, the first Board used to prove the concept, is now a Reference board: no plans to support it, but it still builds in CI so that a second Board keeps the seam honest. It is removed when a real second Board takes over that role.

`src/boards/` sits inside `src/` because the Boards are part of the firmware, which is the point of the repo; `site/` and `tools/` stay apart because they only support it.
