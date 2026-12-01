# Materials Workbench

Materials Workbench is a C++20 desktop and command-line project for reproducible, nonreactive materials experiments. The design covers paired scientific views, a reference-liquid viscosity experiment, traceable samples, instrument diagnostics, a required MFEM elasticity backend, and development reports that reopen the recorded evidence.

## Development

The [development board](docs/development_board.md) records the current implementation state and evidence. Run `node planning/board.mjs status` for a compact summary or `node planning/board.mjs ready` for eligible work. Run `node --test planning/board.test.mjs` to test the tracker.

- [Product and physics design](docs/product_design.md)
- [Architecture and file reference](docs/architecture.md)
- [Engineering instructions](AGENTS.md)

Build, test, and release commands are added as their implementation cards are verified.
