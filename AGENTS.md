# Workbench engineering instructions

This is a private C++20 résumé project for a repeatable nonreactive mixing and casting workbench. The separate mill project has its own scope. Implementation is underway under the user's instruction to work through the full board with subagents and keep the board current. Use the recorded design and per-card checks for development, integration and delivery.

Read [the product design](docs/product_design.md), [the architecture](docs/architecture.md), [the role instructions](planning/AGENTS.md), and [the board](docs/development_board.md). `planning/board.json` is the authoritative work register. The Markdown board is generated. The reviewed product and architecture Pages are linked from the board.

The MVP label carries no automatic scope reduction. The completed product includes traceable bounded samples, a scale with diagnostic history, a report that restores its scientific evidence, the nonreactive viscosity fixture, and a required MFEM elasticity backend in the desktop and headless releases. Use independent measured data for physical-validation claims and mark missing inputs on their own cards.

Integration owns board writes. For an authorized assignment, read its prompt, prerequisites and file ownership. Preserve uncommitted user work. Provide linkable evidence for each check and retain the last valid checkpoint on failure. A private repo setup, remote push, or release should use the account and visibility authorized for that assignment. Keep generated datasets and local studies distinct from tracked sources.
