# Roles and integration

Read the section matching the card's owner. The coordinator is the sole writer of board state. Work cards identify exact product files a specialist may change in the assigned checkout. Tests frequently share a filename with other cards; the board checks that path for collisions. Each card additionally owns its own evidence note under `planning/evidence/`. A read-only partner can inspect sources, derive expected answers, or run independent checks while the owner edits.

| Role | Normal ownership | Handoff |
|---|---|---|
| Integration | Repository, dependencies, CMake, CI, CLI, packaging, published acceptance evidence and board transitions | Integrates verified changes and releases the downstream cards. |
| Core | Domain records, storage, session lifecycle and evidence resolution | Gives Numerics and Workbench stable types, acceptance rules and versioned records. |
| Numerics | Nonreactive fixtures, scalar and fluid results, virtual scale, inspection and MFEM adapter | Gives Verification reproducible fixture inputs and raw numerical results. |
| Workbench | Qt/VTK desktop, synchronization, instrumentation, report interaction and target-hardware profiling | Gives Core and Verification exact run, step, sample and view IDs. |
| Verification | Independent oracle research, physical/reference data assessment, numerical and cross-layer tests, final audit | Gives Integration results, commands, observed differences, and limits. |

Use `node planning/board.mjs ready` to find the first eligible assignment for each role and `status` to see active work. Read-only review may be carried out by a separate agent acting in the indicated role when delegation is authorized. Someone who implemented the model should hand an independent verifier the fixture and raw outputs before revealing an inferred explanation.

Keep shared-file work serial even across worktrees until the coordinator integrates the first change and reruns the affected test. For a genuine controlled overlap, the coordinator may divide the card into new nonoverlapping file contracts and update the graph first. Group CI-only registration updates under Integration. At handoff provide the actual checkout/revision, files, exact checks, results, evidence location, and any unresolved issue. No implementation workers have been dispatched by preparing this board.
