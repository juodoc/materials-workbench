# Design and board verification

Planning evidence for A01–A03, November 30, 2026 in America/Denver. These are design and tooling observations. Product runtime tests are scheduled on their own open cards.

| Card and check | Method | Observed result |
|---|---|---|
| A01.1 | Read back the reviewed product Page and compare its Markdown with the local copy after adapting heading depth. | The local product specification mirrors the accepted Page content. |
| A01.2 | Inspect the capability and verification sections. | Nonreactive material assumptions, the viscosity experiment, elasticity, bounded samples, scale history and report restoration all have defined scope. Independent measurements remain a development dependency. |
| A02.1 | Extract the product tree and catalog entries from the architecture and cross-check planned ownership with the board. | All 105 planned product files have a catalog entry and at least one work card. |
| A02.2 | Review the build graph, backend adapter, release configuration and mechanics tests. | MFEM is the required small-strain elasticity backend for desktop and headless releases. The exact version is an open compatibility investigation. |
| A03.1 | Run `node planning/board.mjs check` and simulate a release through successive ready groups on a disposable board. | The graph has no cycle or uncovered product file. The real card graph can reach its terminal audit without a simultaneous write collision. |
| A03.2 | Run `node --test planning/board.test.mjs`. | Seven behavioral tests passed, including partial check evidence, prerequisites, conflicts, rollback to rework, downstream invalidation and CLI persistence. Disposable test runs did not change product progress. |

Reproduce the inventory and progress after changes with `node planning/board.mjs check`. Inspect individual test names with `node --test planning/board.test.mjs`.
