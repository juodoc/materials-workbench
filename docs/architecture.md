# C++ Workbench Architecture and File Map

**Implementation reference · November 30, 2026**

A developer should be able to trace a plotted value all the way back to a run, a material revision, and a solver step. The workbench accomplishes this with two C++ applications, five shared libraries, and a study format that can restore an observation after the application closes. The file catalog records source ownership. See the development board for implementation progress and measured results. [Workbench product and physics design](https://chatgpt.com/space/page_065aaa2ecc288191ada97f8d54c7a6d7)

## Architecture overview

**Model** defines what a run, a field, a unit, and a sample mean. **Simulation** advances the numerical state of a nonreactive experiment. **Analysis** reads an accepted state and produces a measurement. **Storage** saves the records and the fields behind them. **Session** coordinates the four libraries. The Qt/VTK desktop and the headless runner both use that session.

**Example.** A section pick in `scene_view.cpp` produces a world-space region. `study_session.cpp` resolves the displayed step to its full-precision field. `sampling.cpp` computes the reading, and `study_store.cpp` commits the evidence. `report_panel.cpp` can return to that sample even after the underlying display cache has been discarded.

### Build dependencies

Arrows point from the caller to the library it uses. The session is the common entry point into the numerical work. The table below includes secondary direct dependencies omitted from the diagram for legibility.

```mermaid
flowchart TB
    UI["Desktop workbench"] --> S["Session"]
    CLI["Headless runner"] --> S
    S --> Sim["Simulation"]
    S --> An["Analysis"]
    S --> IO["Storage"]
    Sim --> M["Model values"]
    An --> M
    IO --> M
    UI -.-> V["Qt and VTK"]
    IO -.-> Q["SQLite"]
    An -.-> E["MFEM elasticity backend"]
```

| Build target | Direct project dependencies | Owns |
|---|---|---|
| `wb_model` | None | Scientific quantities, domain records and input rules |
| `wb_simulation` | `wb_model` | Numerical state, accepted steps, virtual instrument model |
| `wb_analysis` | `wb_model` | Measurements, comparisons, reference errors and the required MFEM elasticity backend |
| `wb_storage` | `wb_model` | SQLite transactions, codecs and external reference-data readers |
| `wb_session` | Model, simulation, analysis and storage libraries | Worker lifetime, orchestration, study and evidence operations |
| `workbench_views` | `wb_session`, `wb_model` | Private desktop object library, Qt and VTK integration |
| `workbench` | `workbench_views`, `wb_session`, `wb_model` | Desktop process and composition root |
| `workbench_runner` | `wb_session`, `wb_model`, `wb_storage`, `wb_analysis` | Command-line entry point and reference-case verification |

Public CMake dependencies follow the types a target exposes in its public headers. Backend libraries remain private where the public API hides their types. The target graph is acyclic. A headless configuration excludes desktop targets. Header self-containment and standalone headless builds in CI catch accidental UI dependencies. [CMake target linking](https://cmake.org/cmake/help/latest/command/target_link_libraries.html)

### Scientific data and display data

The same accepted step has two uses. Inspection reads full-precision fields. The display may use a cheaper preview so that rotating the camera does not delay a scientific query.

```mermaid
flowchart TB
    A["Batch revision and run settings"] --> B["RunSession"]
    B --> C["RunStepper"]
    C --> D["Accepted step and full-precision fields"]
    D --> P["Display cache"]
    P --> V["Paired 3D views"]
    D --> S["Sampling and analysis"]
    S --> R["Sample and observation"]
    D --> K["Study store"]
    R --> K
    K --> F["Report and exact view restore"]
```

## Naming and organization

Use lowercase `snake_case` paths, `.hpp` for C++ headers and `.cpp` for definitions. Give paired files the same stem. Use `PascalCase` for types, `snake_case` for functions and variables, and namespaces matching their libraries, such as `wb::analysis`. Preserve conventional build-tool names such as `CMakeLists.txt`. Test names end in `_test.cpp` and describe the behavior under test.

Public library headers go in `lib/<module>/include/wb/<module>/`. A caller includes `<wb/model/run_spec.hpp>`. Implementation files and module-private headers go in the same library’s `src/`. Desktop widget headers stay beside their definitions under `apps/workbench/`. Each translation unit includes its own header first where one exists. A file with value types or short compile-time quantity operations can be header-only.

Choose file boundaries by responsibility. A new instrument belongs with the code that acquires or interprets its measurement. The scene owns display mapping, the solver owns field values, and storage owns encoding. Split a file when two independently testable responsibilities begin changing for different reasons. New libraries need a distinct dependency or ownership boundary.

## Repository tree

The root name `workbench/` is illustrative. The leaves below map the product, build, and test files. The development board inventories the coordination files and evidence records alongside them. Build outputs, downloaded datasets, dependency sources, and user studies are generated or supplied separately. Open `docs/development_board.md` for the ordered prompt library, stage progress, tests and evidence. The command `node planning/board.mjs ready` computes the eligible cards and a file-disjoint assignment group.

```text
workbench/
├── .github/
│   ├── ci/
│   │   ├── probes/
│   │   │   ├── CMakeLists.txt
│   │   │   ├── numerical_probe.cpp
│   │   │   └── widget_probe.cpp
│   │   └── run-tests.ps1
│   └── workflows/
│       └── ci.yml
├── apps/
│   ├── runner/
│   │   ├── CMakeLists.txt
│   │   ├── commands.cpp
│   │   ├── commands.hpp
│   │   └── main.cpp
│   └── workbench/
│       ├── CMakeLists.txt
│       ├── batch_editor.cpp
│       ├── batch_editor.hpp
│       ├── comparison_panel.cpp
│       ├── comparison_panel.hpp
│       ├── display_cache.cpp
│       ├── display_cache.hpp
│       ├── elastic_panel.cpp
│       ├── elastic_panel.hpp
│       ├── instrument_panel.cpp
│       ├── instrument_panel.hpp
│       ├── inventory_view.cpp
│       ├── inventory_view.hpp
│       ├── main.cpp
│       ├── main_window.cpp
│       ├── main_window.hpp
│       ├── observation_export.cpp
│       ├── observation_export.hpp
│       ├── report_panel.cpp
│       ├── report_panel.hpp
│       ├── scene_view.cpp
│       └── scene_view.hpp
├── cases/
│   ├── nist_training/
│   │   ├── NOTICE.md
│   │   ├── crop.json
│   │   ├── training-binary.u8
│   │   ├── training-labels.u8
│   │   └── training-scan.u16le
│   ├── comparison_study.json
│   ├── external_data.json
│   ├── reference_cases.json
│   └── validation_format.md
├── cmake/
│   └── locks/
│       └── win-64.explicit.txt
├── docs/
│   ├── images/
│   │   └── optical-comparison.png
│   ├── architecture.md
│   ├── development_board.md
│   └── product_design.md
├── lib/
│   ├── analysis/
│   │   ├── include/
│   │   │   └── wb/
│   │   │       └── analysis/
│   │   │           ├── comparison.hpp
│   │   │           ├── elastic_test.hpp
│   │   │           ├── inspection.hpp
│   │   │           ├── sampling.hpp
│   │   │           └── verification.hpp
│   │   ├── src/
│   │   │   ├── comparison.cpp
│   │   │   ├── elastic_test.cpp
│   │   │   ├── inspection.cpp
│   │   │   ├── sampling.cpp
│   │   │   └── verification.cpp
│   │   └── CMakeLists.txt
│   ├── model/
│   │   ├── include/
│   │   │   └── wb/
│   │   │       └── model/
│   │   │           ├── batch.hpp
│   │   │           ├── geometry.hpp
│   │   │           ├── identity.hpp
│   │   │           ├── instruments.hpp
│   │   │           ├── material.hpp
│   │   │           ├── reference_case.hpp
│   │   │           ├── run_spec.hpp
│   │   │           ├── snapshot.hpp
│   │   │           ├── study.hpp
│   │   │           └── units.hpp
│   │   ├── src/
│   │   │   ├── batch.cpp
│   │   │   └── run_spec.cpp
│   │   └── CMakeLists.txt
│   ├── session/
│   │   ├── include/
│   │   │   └── wb/
│   │   │       └── session/
│   │   │           ├── run_session.hpp
│   │   │           └── study_session.hpp
│   │   ├── src/
│   │   │   ├── run_session.cpp
│   │   │   ├── snapshot_mailbox.cpp
│   │   │   ├── snapshot_mailbox.hpp
│   │   │   └── study_session.cpp
│   │   └── CMakeLists.txt
│   ├── simulation/
│   │   ├── include/
│   │   │   └── wb/
│   │   │       └── simulation/
│   │   │           ├── run_stepper.hpp
│   │   │           └── virtual_scale.hpp
│   │   ├── src/
│   │   │   ├── liquid_flow.cpp
│   │   │   ├── liquid_flow.hpp
│   │   │   ├── reference_fields.cpp
│   │   │   ├── reference_fields.hpp
│   │   │   ├── restart_codec.cpp
│   │   │   ├── restart_codec.hpp
│   │   │   ├── run_stepper.cpp
│   │   │   ├── stepper_state.hpp
│   │   │   ├── tracer_transport.cpp
│   │   │   ├── tracer_transport.hpp
│   │   │   ├── transfer.cpp
│   │   │   ├── transfer.hpp
│   │   │   └── virtual_scale.cpp
│   │   └── CMakeLists.txt
│   └── storage/
│       ├── include/
│       │   └── wb/
│       │       └── storage/
│       │           ├── reference_io.hpp
│       │           └── study_store.hpp
│       ├── src/
│       │   ├── field_chunks.cpp
│       │   ├── field_chunks.hpp
│       │   ├── record_codec.cpp
│       │   ├── record_codec.hpp
│       │   ├── reference_io.cpp
│       │   ├── schema.cpp
│       │   ├── schema.hpp
│       │   └── study_store.cpp
│       └── CMakeLists.txt
├── packaging/
│   ├── notices/
│   │   ├── FTL.TXT
│   │   ├── GPL-3.0-only.txt
│   │   ├── JSON-LICENSE.MIT
│   │   └── MFEM-LICENSE
│   ├── README.md
│   ├── THIRD-PARTY.txt
│   ├── notices.py
│   ├── runtime.py
│   ├── stage.py
│   ├── verify.py
│   └── windows_probe.py
├── tests/
│   ├── CMakeLists.txt
│   ├── batch_test.cpp
│   ├── cli_smoke.cmake
│   ├── comparison_test.cpp
│   ├── desktop_instrument_test.cpp
│   ├── desktop_report_test.cpp
│   ├── desktop_shell_test.cpp
│   ├── desktop_smoke_test.cpp
│   ├── evidence_replay_test.cpp
│   ├── field_chunks_test.cpp
│   ├── flow_test.cpp
│   ├── geometry_test.cpp
│   ├── liquid_holdout.cpp
│   ├── mechanics_test.cpp
│   ├── performance_test.cpp
│   ├── persistence_test.cpp
│   ├── record_codec_test.cpp
│   ├── records_test.cpp
│   ├── repeatability.mjs
│   ├── sampling_inspection_test.cpp
│   ├── scale_test.cpp
│   ├── schema_test.cpp
│   ├── session_test.cpp
│   ├── tracer_transfer_test.cpp
│   ├── transfer_test.cpp
│   ├── verification_test.cpp
│   └── worker_lifecycle_test.cpp
├── .clang-format
├── .clang-tidy
├── .gitattributes
├── .gitignore
├── AGENTS.md
├── CMakeLists.txt
├── CMakePresets.json
├── README.md
└── vcpkg.json
```

## File catalog

Every leaf in the tree has one entry below. Within a library, a filename in the catalog identifies a unique file under that library’s root. The tree gives its full public or private path. For a header, the symbol column describes the contract. For a source file, it identifies the implementation. For fixtures and configuration, it names the consuming tool or data contract.

### Repository and build files

Repository-wide configuration. The architecture and product design are the two engineering documents intended for version control.

| File | Principal symbols or contents | Responsibility and collaborators |
|---|---|---|
| `README.md` | Project overview | Explains how to build the workbench, open a reference study, run the headless verification cases, and locate the design and numerical evidence. |
| `docs/product_design.md` | Product and physics specification | Versioned copy of the reviewed workbench design. Defines the observable quantities, accepted features, model assumptions, and verification claims used by tests. |
| `docs/architecture.md` | Architecture and file reference | This engineering map. Update its file inventory, target dependencies, and ownership when an implementation change moves a responsibility. |
| `CMakeLists.txt` | Root CMake project | Selects C++20, configures common project options, finds dependencies, and adds the library, application, and test directories in dependency order. |
| `CMakePresets.json` | Configure, build, and test presets | Defines repeatable developer and CI configurations, including a headless build, a desktop build, and analysis or sanitizer settings on supported compilers. |
| `vcpkg.json` | Dependency manifest | Pins a dependency baseline and declares the core dependencies and the required MFEM structural backend, with Qt and VTK in the desktop build. The precise package set and versions are settled by a compatibility and license check. |
| `.clang-format` | Formatting policy | Keeps declarations, definitions, and tests consistently formatted across editors and CI. |
| `.clang-tidy` | Static analysis policy | Configures project diagnostics for correctness, resource ownership, and suspicious conversions. CI applies the rules to first-party C++. |
| `.gitignore` | Local artifact exclusions | Excludes build directories, downloaded benchmark volumes, generated reports, and local study databases. Small deterministic fixture definitions remain tracked. |
| `.github/workflows/ci.yml` | Build and verification jobs | Runs CMake presets on Windows and a second compiler, headless tests, desktop smoke checks where available, and static analysis. Archives numerical error summaries with each run. |

### Model library

Root `lib/model/`. Shared C++ value types and domain rules. Public headers live under include/wb/model. These types can be read by either application without loading a GUI or a solver.

| File | Principal symbols or contents | Responsibility and collaborators |
|---|---|---|
| `CMakeLists.txt` | wb_model | Declares this library’s sources, header search paths, and direct dependencies from the target map. Only its include directory is exported. |
| `units.hpp` | Mass, Density, Viscosity, Diffusivity, Length, Time | Defines SI-backed quantity types and explicit input/output conversions. Batch editing, solver configuration, and instruments use them at boundaries. |
| `identity.hpp` | RunId, BatchRevisionId, GeometryId, SampleId, StepKey | Names durable entities. A StepKey binds one run ID to one accepted step. Storage, probes, and reports use these IDs to reconnect evidence. |
| `material.hpp` | MaterialRevision, MaterialProperty | Carries assigned or measured values, units, physical state, source, temperature, and uncertainty. RunSpec freezes the selected revision. |
| `geometry.hpp` | GridGeometry, SampleRegion, CellIndex | Defines cell spacing, orientation, origin, and world coordinates for a bounded sample. Simulation writes this geometry, analysis uses it to locate material, and the view displays it. |
| `batch.hpp` | BatchRevision, from_masses, from_ratios, fork_batch | Declares how masses or ratios yield a revision with a parent ID and how new revisions preserve changes. Used by both entry points. |
| `batch.cpp` | from_masses, from_ratios, fork_batch | Validates finite nonnegative inputs, computes component inventories in SI, and keeps rounding out of saved values. Forking preserves the original revision. |
| `run_spec.hpp` | RunSpec, ModelKind, validate_run, diff_runs | Defines a reproducible experiment including material revisions, test fixture, solver settings, seed and realized inputs, and build fingerprint. Both apps submit this value to the session. |
| `run_spec.cpp` | validate_run, diff_runs | Checks capacity, units, physical assumptions, and settings for the chosen model. Produces a field-by-field comparison for the batch editor and report. |
| `snapshot.hpp` | Snapshot, FieldBlock, Inventory, StepDiagnostics, RestartImage | Defines read-only scientific fields with geometry, units, accepted simulation time and precision. RestartImage carries a versioned solver payload for continuation. A rendered frame is insufficient to resume a run. |
| `instruments.hpp` | ScaleReading, ScaleEvent, SampleRecord | Defines raw and displayed readings, tare, validity and timestamp, plus sample IDs, support volume, location, run revision, and statistic. Instruments, analysis, and storage share these records. |
| `study.hpp` | Study, ViewBookmark, Observation, DevelopmentReport | Defines a study’s run references and bookmarks. A bookmark binds the exact steps, fields, probe, coordinate frame, camera, section plane, plot selection, and color limits needed by a report link. |
| `reference_case.hpp` | ReferenceCase, ReferenceSeries, ReferenceVolume | Defines the geometry, case identity, expected quantities, measurement uncertainty, and optional external volume metadata shared by input readers and verification. |

### Simulation library

Root `lib/simulation/`. Owns mutable numerical state. Consumers see a narrow stepping interface. The approved viscosity experiment uses a fixed transparent test cell and one nonreactive Newtonian reference liquid per run.

| File | Principal symbols or contents | Responsibility and collaborators |
|---|---|---|
| `CMakeLists.txt` | wb_simulation | Declares this library’s sources, header search paths, and direct dependencies from the target map. Only its include directory is exported. |
| `run_stepper.hpp` | RunStepper, advance, apply_instrument_command, snapshot, checkpoint, restore | Exposes a synchronous accepted-step interface to the session and tests. Exchanges RunSpec, immutable Snapshot, and RestartImage. Hides private numerical data. |
| `run_stepper.cpp` | RunStepper implementation | Owns working fields and simulation time, chooses the configured reference case, calls flow, tracer and inventory routines, and publishes a consistent step. Passes complete internal state to the restart codec. |
| `liquid_flow.hpp` | LiquidFlowState, advance_flow | Declares the private state and update for the benign free-surface fixture and plate verification case. The stepper reads velocity, occupied fraction, and diagnostics. |
| `liquid_flow.cpp` | advance_flow, measure_front | Advances liquid motion using the assigned viscosity and fixture conditions. Supplies velocity to tracer transport and exports the front and wall-arrival measurements for validation. |
| `tracer_transport.hpp` | advance_tracer, tracer_budget | Declares transport of a tagged component over the occupied cells. The stepper provides velocity, time increment, and the previous field. |
| `tracer_transport.cpp` | advance_tracer, tracer_budget | Updates the tag, tracks component balance and bounds, and returns diagnostics. Can use a computed liquid velocity or the prescribed verification field. |
| `reference_fields.hpp` | make_reference_field, make_initial_tracer | Declares synthetic initial conditions and prescribed test flows shared by numerical verification and the reference mixing scene. |
| `reference_fields.cpp` | make_reference_field, make_initial_tracer | Builds deterministic test fields from the frozen run specification. Uses the saved initial placement for reproducibility. |
| `transfer.hpp` | TransferState, record_transfer, fill_reference_mold | Declares an inventory ledger and the settled-fill verification case. The ledger tracks the vessel, in-transit material, occupied mold, and remainder. |
| `transfer.cpp` | record_transfer, fill_reference_mold | Debits and credits the same component mass, records source-step provenance, and handles partial occupancy and surplus. The simple fill rule belongs to the settled-volume case. |
| `virtual_scale.hpp` | VirtualScale, tare, observe, freeze_reading | Declares the simulated instrument and its saved state. The session requests tare or a test fault and reads an instrument record. |
| `virtual_scale.cpp` | VirtualScale implementation | Reads true inventory, applies tare and display resolution, and records a new timestamp only on acquisition. A frozen sensor retains its last reading while the material ledger can continue to change. |
| `restart_codec.hpp` | encode_restart, decode_restart | Declares the numerical payload used by RunStepper. Storage treats the payload as opaque and checks its envelope. |
| `restart_codec.cpp` | encode_restart, decode_restart | Captures working fields, current accepted time, integrator history, instrument state, inventory, and randomness state where used. Checks compatibility before restoring a worker. |

### Analysis library

Root `lib/analysis/`. Consumes immutable full-precision records. Analysis returns numerical results with units, spatial support, and run identity. Its library has no UI or database dependencies.

| File | Principal symbols or contents | Responsibility and collaborators |
|---|---|---|
| `CMakeLists.txt` | wb_analysis | Declares this library’s sources, header search paths, and direct dependencies from the target map. Only its include directory is exported. |
| `sampling.hpp` | sample_region, summarize_batch | Defines a bounded sample and whole-batch statistics query over a Snapshot. The result includes position, occupied sample volume, and source step. |
| `sampling.cpp` | sample_region, summarize_batch | Weights intersected cells by occupied volume, handles an empty selection explicitly, and computes the sample reading and batch mean for StudySession. |
| `inspection.hpp` | measure_cavities, optical_transmission | Declares two inspection instruments for a cast snapshot. Accepts an envelope or ray in world coordinates and returns a typed result. |
| `inspection.cpp` | measure_cavities, optical_transmission | Separates exterior air from enclosed cavities and integrates attenuation along the selected path. Sample spacing, material mask, and units accompany the results. |
| `elastic_test.hpp` | ElasticTestSpec, ElasticResult, evaluate_elasticity | Defines inputs and outputs for a small-strain specimen test including assigned modulus, constraints, reaction, and displacement. |
| `elastic_test.cpp` | evaluate_elasticity | Adapts MFEM to the virtual specimen geometry. Returns displacements, support reactions and solver diagnostics, including singular configurations. Both release entry points require this backend. |
| `comparison.hpp` | compare_fields, compare_series, summarize_repeats | Declares how to compare two runs or summarize repeated runs. Makes units, coordinate frames, common time, and sample support explicit. |
| `comparison.cpp` | compare_fields, compare_series, summarize_repeats | Checks compatibility, aligns by time or named event, and computes differences and spread over valid regions. Carries missing values into plots and reports. |
| `verification.hpp` | ErrorSummary, compare_reference | Defines the reference-versus-computed comparison for the runner and tests. Accepts a model ReferenceSeries and preserves units, uncertainty, case identity, and resolution. |
| `verification.cpp` | compare_reference, summarize_refinement | Computes and reports errors at matched positions or times and checks the supplied acceptance criteria. Keeps numerical discretization errors separate from measurement uncertainty. |

### Storage library

Root `lib/storage/`. Owns local persistence and version migration. The proposed study format is a SQLite database with chunked field data. SQLite types stay inside this library.

| File | Principal symbols or contents | Responsibility and collaborators |
|---|---|---|
| `CMakeLists.txt` | wb_storage | Declares this library’s sources, header search paths, and direct dependencies from the target map. Only its include directory is exported. |
| `study_store.hpp` | StudyStore, put_run, commit_step, pin_evidence, save_report, open_report | Declares transactions for runs, fields, restart images, samples, and reports. Callers use model records and stable IDs. Full-precision field reads and exports use the same store. |
| `study_store.cpp` | StudyStore implementation | Commits the step index and field chunks together, checks existing content on a retried write, and atomically pins evidence with its references. Uses schema, record, and field codecs. |
| `schema.hpp` | open_schema, migrate_schema | Declares the supported study format versions and migrations. StudyStore checks them on open before enabling writes. |
| `schema.cpp` | open_schema, migrate_schema | Creates or migrates tables for runs, accepted steps, chunks, restart images, readings, samples, reports, and retention pins. Runs migrations transactionally and preserves the original on failure. |
| `record_codec.hpp` | encode_record, decode_record | Declares versioned representations for manifests and small evidence records. Accepts model value types, including paired bookmarks. |
| `record_codec.cpp` | encode_record, decode_record | Checks required fields and units, decodes supported older records, and flags incompatible inputs with a useful version error. Round-trip tests compare the semantic values. |
| `field_chunks.hpp` | pack_chunks, unpack_chunks, verify_chunks | Declares bounded binary chunks for large fields and restart envelopes, with element type, dimensions, encoding version, and content checksum. |
| `field_chunks.cpp` | pack_chunks, unpack_chunks, verify_chunks | Preserves reference precision, checks lengths before allocation, verifies integrity on load, and identifies missing chunks. Display caches are disposable. |
| `reference_io.hpp` | load_case, read_measurements, read_reference_volume | Declares import of tracked fixture definitions, measured time series, and external inspection volumes into model value types. Used by the CLI and numerical tests. |
| `reference_io.cpp` | Reference data readers | Parses units and measurement metadata, computes or verifies file checksums, validates dimensions and sample alignment, and returns an explicit skip reason when an optional dataset is absent. |

### Session library

Root `lib/session/`. The application layer shared by the GUI and CLI. It coordinates the other four libraries and owns the worker lifecycle. This additional target gives start, cancel, sample, and reopen exactly one implementation.

| File | Principal symbols or contents | Responsibility and collaborators |
|---|---|---|
| `CMakeLists.txt` | wb_session | Declares this library’s sources, header search paths, and direct dependencies from the target map. Only its include directory is exported. |
| `run_session.hpp` | RunSession, start, pause, resume, cancel, latest_step | Defines the execution lifecycle and accepted-step event stream. Commands identify their run so concurrent comparisons cannot target the wrong worker. |
| `run_session.cpp` | RunSession implementation | Owns a worker per active run within a configured budget. Advances RunStepper, timestamps instrument events, checkpoints through StudyStore, and publishes immutable snapshots. A failed persistence operation is surfaced before announcing a durable step. |
| `study_session.hpp` | StudySession, fork_run, take_sample, measure_cast, compare_runs, save_report, reopen_observation | Coordinates experiments and evidence. Resolves persisted or live steps, requests analysis results, persists study edits, and returns concrete view bookmarks to either application. |
| `study_session.cpp` | StudySession implementation | Validates run specifications, freezes the exact sampled step, persists full-resolution evidence, and saves the observation with its report. Restores exact source fields on reopen and explains any unavailable evidence. |
| `snapshot_mailbox.hpp` | SnapshotMailbox, publish_latest, take_latest | Defines the bounded worker-to-consumer handoff. The scientific history is independent of the latest display notification. |
| `snapshot_mailbox.cpp` | publish_latest, take_latest | Coalesces obsolete preview notifications per run, preserves immutable ownership, and wakes a waiting consumer on shutdown. Durable checkpoints and instrument events follow their own lossless path. |

### Desktop application

Root `apps/workbench/`. Qt and VTK stay on the presentation side of the boundary. These headers are private to the executable. The UI submits commands and renders read-only scientific results.

| File | Principal symbols or contents | Responsibility and collaborators |
|---|---|---|
| `CMakeLists.txt` | workbench, workbench_views | Compiles shared desktop source once as an internal object library for the executable and GUI tests. Links wb_session, wb_model, Qt and VTK and handles Qt code generation. |
| `main.cpp` | main | Starts Qt, chooses or creates a study, wires the session and MainWindow, and enters the event loop. Shutdown joins workers through the session. |
| `main_window.hpp` | MainWindow | Declares the window and the connections between the experiment editor, comparison view, instruments, and report. |
| `main_window.cpp` | MainWindow event handlers | Routes actions to the session on the proper thread, dispatches completed results, displays recoverable errors, and keeps controls in sync with run state. |
| `batch_editor.hpp` | BatchEditor | Declares inputs for material revisions, masses or ratios, model choice, and forked development runs. |
| `batch_editor.cpp` | BatchEditor input handlers | Converts display units, previews inferred masses, and shows validation and revision differences from the model. Sends the accepted RunSpec to MainWindow. |
| `scene_view.hpp` | SceneView, apply_snapshot, restore_view | Declares a single 3D viewport, section-plane controls, bounded region selection, and world-space pick events. |
| `scene_view.cpp` | SceneView VTK adapter | Builds VTK data from snapshots or display previews, maps picks to model coordinates, applies the common color range, and restores the saved camera and clipping plane. |
| `comparison_panel.hpp` | ComparisonPanel, set_playhead, apply_bookmark | Declares the paired scene views, timeline, chart, current source resolution, and field comparison controls. |
| `comparison_panel.cpp` | ComparisonPanel synchronization | Maps times to step IDs through StudySession, synchronizes camera and plot selection, and guards against recursive camera notifications. Exposes simulation speed separately from playback speed. |
| `display_cache.hpp` | DisplayCache, request_preview | Declares bounded lower-resolution views of completed fields. Keys include run, step, field, and display resolution. |
| `display_cache.cpp` | DisplayCache implementation | Builds or reuses preview buffers under a memory budget and evicts old views. Probes and reports request full scientific fields through the session. |
| `instrument_panel.hpp` | InstrumentPanel | Declares virtual scale, sample probe, optical instrument, and elastic-test controls with visible units, timestamps, and validity. |
| `instrument_panel.cpp` | InstrumentPanel handlers | Issues tare and fault-test commands, requests sample or cast measurements, and shows stale readings, empty regions, or unavailable capabilities. |
| `report_panel.hpp` | ReportPanel, select_observation | Declares report authoring and the action that reopens one saved observation with its evidence. |
| `report_panel.cpp` | ReportPanel handlers | Collects observations, explanations, and next checks, requests a transactional save, then restores the paired scene and plot using the returned bookmark. |

### Headless application

Root `apps/runner/`. The command-line executable supports unattended experiments, verification, and replay without linking Qt or VTK.

| File | Principal symbols or contents | Responsibility and collaborators |
|---|---|---|
| `CMakeLists.txt` | workbench_runner | Builds the console executable against the shared session, model, storage and verification APIs it calls. Used in CI and benchmark runs. |
| `main.cpp` | main | Parses arguments, selects run, replay or verify, and maps completion, invalid input, and benchmark failure to documented exit codes. |
| `commands.hpp` | run_study, run_water, replay_study, verify_case | Declares the four CLI entry points and their input/output contracts. |
| `commands.cpp` | run_study, run_water, replay_study, verify_case | Loads a frozen run or reference fixture, invokes the same session as the GUI, and writes numerical summaries plus run IDs. Verification uses the analysis comparison functions. |

### Reference cases and external data

Root `cases/`. Versioned small fixtures are ordinary data. The runner materializes the declared cases using the built-in test geometry. Large third-party volumes and future physical measurements stay outside source control.

| File | Principal symbols or contents | Responsibility and collaborators |
|---|---|---|
| `reference_cases.json` | Named verification cases | Defines cases for conservation, scalar decay, steady plate shear, known cavity geometry, optical slabs, and the elastic bar. Records expected quantities, units, and accepted error criteria per case. |
| `comparison_study.json` | Paired study fixture | Defines two nonreactive virtual runs, the deliberately varied input, reproducible starting conditions, sample regions, and observations expected to reopen. |
| `external_data.json` | External dataset registry | Records the NIST inspection dataset identifier, expected checksums and roles of reconstructions and truth masks. The optional benchmark reports explicitly when local data are missing. |
| `validation_format.md` | Physical measurement contract | Specifies CSV columns for time, length, units and uncertainty, plus metadata for geometry, density, viscosity and temperature. Identifies held-out measurements and their provenance. Actual observed values arrive with a real dataset. |

### Tests and acceptance evidence

Root `tests/`. Each test file names the behavior it protects. Unit tests cover boundaries and invariants. Integration tests cover complete user actions. Benchmarks include accuracy and performance results alongside pass or fail.

| File | Principal symbols or contents | Responsibility and collaborators |
|---|---|---|
| `CMakeLists.txt` | CTest registrations | Builds headless tests by default and Qt desktop tests when enabled. Labels fast, numerical, integration, performance, and optional external-data runs. |
| `batch_test.cpp` | Batch and run specification tests | Checks mass/ratio equivalence, zero and nonfinite inputs, unit changes, capacity, immutable forks, stable difference reports, and repeatable seeds. |
| `geometry_test.cpp` | geometry test | Grid boundaries, spatial mappings and property provenance. |
| `records_test.cpp` | records test | Paired bookmarks, restart envelopes and stale-reading timestamps. |
| `schema_test.cpp` | schema test | Initial creation, historical migration, future formats and rollback. |
| `record_codec_test.cpp` | record codec test | Manifest and bookmark round trips, missing metadata and incompatible versions. |
| `field_chunks_test.cpp` | field chunks test | Shape, length, precision, endianness and corruption detection. |
| `desktop_shell_test.cpp` | Desktop entry point | Checks initial composition and editing without mutating the baseline. |
| `transfer_test.cpp` | Settled optical reference cast | Checks component closure, partial occupancy, surplus, cavities and source times. |
| `verification_test.cpp` | Reference uncertainty | Compares predictions to independent data and tests refinement estimates. |
| `worker_lifecycle_test.cpp` | Worker boundaries | Pauses, cancels, isolates commands across runs and recovers from failed persistence. |
| `liquid_holdout.cpp` | Clear-water evaluation | Generates the frozen space and time refinement trajectories and station arrival CSVs. |
| `flow_test.cpp` | Liquid-flow verification | Checks shear response for two viscosities, time and mesh refinement, liquid-volume balance, and reproducibility. Compares held-out front measurements only when an identified dataset is supplied. |
| `tracer_transfer_test.cpp` | Transport and inventory tests | Checks uniform fields, analytic scalar decay and pure transport, and per-component conservation through interrupted transfer, partial fills, and surplus. |
| `scale_test.cpp` | Scale acquisition and fault tests | Exercises tare, rounding, reference masses, frozen timestamps and recovery. Verifies that instrument faults leave physical inventory intact. |
| `sampling_inspection_test.cpp` | Sample, optical and cavity tests | Tests volume weighting at boundaries, empty regions, known layered fields, analytic optics, and enclosed versus open cavities. Uses the optional NIST fixture to quantify segmentation errors. |
| `mechanics_test.cpp` | Virtual specimen tests | Checks the 1 N analytical bar, stiffness doubling, equilibrium, rigid translation, singular setups, and successful execution of the packaged MFEM backend. |
| `comparison_test.cpp` | Alignment and spread tests | Checks event/time alignment, mismatched units and grids, missing samples, difference signs and repeat statistics against hand-calculated arrays. |
| `persistence_test.cpp` | Store and codec tests | Exercises old supported schemas, unknown versions, corrupt or missing chunks, concurrent readers, duplicate and conflicting writes, rollback after interrupted saves, and preservation of pinned evidence. |
| `session_test.cpp` | Worker and restart tests | Exercises pause, cancellation, shutdown, two active runs, a slow consumer, and restart equivalence to an uninterrupted reference. Confirms that failures retain the last committed step. |
| `evidence_replay_test.cpp` | End-to-end study test | Runs a paired study through StudySession, samples a bounded region, records a fault and observation, closes the study, reopens the report, and compares IDs, values and bookmarks. |
| `desktop_smoke_test.cpp` | Desktop interaction test | Starts the desktop composition in a supported test display, changes a shared timeline, selects a sample, and follows a report observation back to the correct two views. |
| `cli_smoke.cmake` | Command-line integration check | Runs the built runner as a separate process and verifies its output, named run IDs, and exit codes for valid, invalid, and failed-verification inputs. |
| `performance_test.cpp` | Throughput and latency measurements | Records the target desktop, model resolution, two-view frame time, solver speed, display lag, seek latency and peak memory. Reports warm and cold cases separately. |

## Feature to file map

Read each row from left to right. The names below are exact file stems from the tree. The third column names the test that proves the feature works across its boundaries.

| User action | Main collaborating source files | Acceptance evidence |
|---|---|---|
| Enter weights or ratios and fork a run | `batch_editor.cpp` → `batch.cpp` and `run_spec.cpp` → `study_session.cpp` → `study_store.cpp` | `batch_test.cpp` checks the original revision and all resulting masses. |
| Watch the viscosity comparison | `run_session.cpp` → `run_stepper.cpp` → `liquid_flow.cpp` and `tracer_transport.cpp` → `comparison_panel.cpp` via the immutable snapshot and display cache | `flow_test.cpp` checks plate shear and volume. Independent measured front trajectories support real-liquid accuracy claims. |
| Trace transferred material into a cast | `transfer.cpp` → `run_stepper.cpp` → `sampling.cpp` → `instrument_panel.cpp` | `tracer_transfer_test.cpp` and `sampling_inspection_test.cpp` check conservation and spatial attribution. |
| Take a virtual sample | `scene_view.cpp` → `study_session.cpp` → `sampling.cpp` → `study_store.cpp` | `evidence_replay_test.cpp` reopens the original region and value. |
| Troubleshoot a frozen scale | `instrument_panel.cpp` → `run_session.cpp` → `virtual_scale.cpp` → `study_store.cpp` | `scale_test.cpp` checks the stale timestamp and the independent inventory. |
| Inspect a cavity, optical reading, or specimen | `instrument_panel.cpp` → `study_session.cpp` → `inspection.cpp` or `elastic_test.cpp` | `sampling_inspection_test.cpp` and `mechanics_test.cpp` compare with known answers. |
| Review differences and repeated runs | `comparison_panel.cpp` → `study_session.cpp` → `comparison.cpp` | `comparison_test.cpp` checks pairing, units, support, and spread. |
| Save and reopen a development report | `report_panel.cpp` → `study_session.cpp` → `study_store.cpp` → `comparison_panel.cpp` and `scene_view.cpp` | `evidence_replay_test.cpp` and `desktop_smoke_test.cpp` cover persistence and restoration. |
| Run benchmarks without the desktop | `apps/runner/main.cpp` → `commands.cpp` → `reference_io.cpp`, shared session and `verification.cpp` | `cli_smoke.cmake` checks process behavior. The numerical tests check the results. |

### Sampling and reopening a report

The numerical result, its original fields, and the view used to inspect it travel together. Committing evidence makes it possible to close the application and return to the same observation later.

```mermaid
sequenceDiagram
    participant UI as Workbench
    participant SS as StudySession
    participant A as Analysis
    participant DB as StudyStore
    UI->>SS: Select region at run and step
    SS->>A: Read full-precision snapshot and region
    A-->>SS: Reading, units and occupied volume
    SS->>DB: Pin fields and commit sample
    DB-->>SS: Durable sample ID
    UI->>SS: Save observation and bookmark
    SS->>DB: Commit report and evidence references
    UI->>SS: Reopen observation after restart
    SS->>DB: Resolve run, steps, fields and view
    DB-->>SS: Verified fields and bookmark
    SS-->>UI: Restore both views and plot
```

## Data ownership and failure recovery

**Inputs and revisions.** Editing creates a new batch revision and run specification. Persist material property provenance, sampled variations, actual realized initial conditions, geometry version, solver/build identity, and units. Model validation happens before a worker starts. A completed run cannot be silently reinterpreted by editing the catalog.

**Live and durable state.** The worker alone mutates its solver arrays. After a step is accepted it publishes a read-only handle. The session can publish a preview at a higher cadence than durable checkpoints. The UI marks the latest live time and latest durable time independently. A sample taken from a live state pins its full-precision fields and step metadata in the same logical transaction as the sample. Saving an observation pins the fields needed by both views, the plot series or its reproducible source steps, and the complete bookmark.

**One writer and bounded queues.** A study has one serialized database writer. Independent readers operate on committed snapshots. The preview mailbox can replace an outdated display notification. A full durability queue applies backpressure at an accepted-step boundary. On disk-full, checksum failure or incompatible schema, report the affected run, step, and recovery option. Retrying the same key and contents succeeds idempotently. A conflicting payload for an existing immutable key is an error. [SQLite transaction behavior](https://www.sqlite.org/lang_transaction.html)

**Time and precision.** Scientific scalars and calculations use the reference precision declared in the run. Time comes from accepted integration steps. Display frame rate, playback speed and process wall time use separate clocks. The simulation worker and storage readers can prepare plain-data display buffers off-thread. Qt widgets and VTK rendering objects live on the GUI thread. A display interpolation is labeled. Selecting it snaps the measurement to a real accepted step, which is shown before saving.

**Run files.** The proposed `.wbstudy` is one logical SQLite database per study. Tables group immutable run manifests, accepted step metadata, field chunks, full restart payloads, instrument events, samples, reports, and evidence pins. Foreign keys bind observations to their sources. Unpinned disposable previews may be regenerated. Exporting a portable study takes a consistent database snapshot so every pinned field, plot, and bookmark travels with it.

**Faults and recovery.** Invalid composition or incompatible model inputs return a field-specific validation issue. Missing material in a probe returns an empty measurement with its reason. A failed solver step contributes no published fields. A missing MFEM dependency fails the release build with a diagnostic. A singular specimen returns its own test error. A failed resume leaves the prior checkpoint readable. Corrupt evidence is shown as unavailable with its source ID. Unsupported future schema versions are rejected before any write.

### Run lifecycle

A pause acknowledges an accepted step. A tool command can request cancellation while the worker is busy. The worker finishes or abandons the in-progress step before publishing a terminal state.

```mermaid
stateDiagram-v2
    [*] --> Ready
    Ready --> Running: start
    Running --> Paused: pause acknowledged
    Paused --> Running: resume
    Running --> Completed: final step committed
    Running --> Cancelled: cancel acknowledged
    Paused --> Cancelled: cancel
    Running --> Failed: solver or write error
    Completed --> [*]
    Cancelled --> [*]
    Failed --> [*]
```

## Verification and build sequence

1. **Model and persistence.** Build `wb_model` and `wb_storage` and prove unit conversions, immutable revisions, format round trips, migrations, retry behavior, and rollback. Deliver a headless way to inspect a saved manifest.

2. **Reference solver and verification.** Connect simulation, analysis, session and runner. Verify mass balance, scalar transport, settled fill, optics, and the benign viscosity fixture. Record observed numerical error under refinement. An external dataset can validate only the specified observable in its measured range.

3. **Interactive experiments.** Connect the two views, common timeline, bounded previews, scale history and traceable sample tool. Prove that changing cameras, rendering frequency or playback speed leaves numerical output unchanged.

4. **Evidence and replay.** Close and reopen a paired study with samples and an observation. Verify region, run and step IDs, values, coordinate system, camera, clipping plane, color range and the plot cursor. Exercise both app entry points and recovery after an interrupted save.

5. **Performance and scientific extensions.** Benchmark paired inspection and solver throughput separately on the target machine. Verify the required MFEM backend on analytical specimens and through both packaged entry points. Report accuracy and measured capability with each enabled model.

**Decisions for design review.** This blueprint proposes SQLite for local studies, vcpkg for dependency resolution, and a shared session target for lifecycle and evidence operations. MFEM is the selected elasticity backend. Exact version compatibility, validation data and target-hardware budgets still need verification. These choices can change behind the documented boundaries.

### Native instrument and load-frame integration

| Files | Responsibilities and collaborators |
|---|---|
| `elastic_panel.hpp` and `elastic_panel.cpp` | ElasticPanel obtains a selected specimen from StudySession or builds a fixed mechanics reference. A worker invokes MFEM. The panel projects the solved nodal mesh, plots signed reactions, explains singular constraints and exports a full precision CSV independent of display magnification. |
| `desktop_instrument_test.cpp` | Drives the real instrument and elastic controls against a temporary persisted study. It checks freeze/recovery, region picking, missing values, cast and analytical mechanics, display independence and CSV export. |
| `desktop_report_test.cpp` | Exercises report authoring, reopening the scientific sources and handling damaged evidence through the desktop controls. |

### Delivery, audit, and evidence files

The package uses `.gitattributes` to preserve upstream license bytes and binary training voxels across checkouts. The performance archive records each paired render and seek, the memory samples, fixture hashes and the package identity. [Performance evidence](../planning/evidence/Q03.md) · [Release identity and installation](../planning/evidence/Z01.md)

| Path or files | Contents and consumers |
|---|---|
| `apps/workbench/inventory_view.hpp`, `inventory_view.cpp` | InventoryView displays the vessel, in-transfer, mold and remainder mass of each component in a selected accepted snapshot. InstrumentPanel keeps the docked study and the independent equipment view on the same selected step. |
| `apps/workbench/observation_export.hpp`, `observation_export.cpp` | Serializes the actual camera, section, selected sample and plotted UI series when the desktop is launched with an observation export. The fresh-process test compares them against the separate runner. |
| `lib/simulation/src/stepper_state.hpp` | Internal state shared by the numerical stepper and its lossless restart codec. It stores immutable accepted-step identity, the model state and scale history. |
| `tests/repeatability.mjs` | Starts desktop and CLI processes on five independent studies. Exercises repeated inputs, a changed camera and a controlled change of initial placement. |
| `.github/ci/run-tests.ps1` | Builds the chosen preset, runs CTest with failure and skip classification, and retains JUnit/log artifacts for the private workflow. |
| `.github/ci/probes/CMakeLists.txt`, `numerical_probe.cpp`, `widget_probe.cpp` | Build and execute isolated MFEM/SQLite numerical and Qt widget checks for early foundation qualification. The full product now has dedicated targets and tests. |
| `cmake/locks/win-64.explicit.txt` | Exact URLs and digests for the resolved Windows SDK; used for reproducible builds and package provider attribution. |
| `cases/nist_training/NOTICE.md`, `crop.json`, `training-binary.u8`, `training-labels.u8`, `training-scan.u16le` | Notice and provenance, crop coordinates and voxel encoding, binary support, integer labels and little-endian scan intensities. The reference importer regression uses the small crop, while the full independent volume stays outside Git. |
| `packaging/stage.py`, `runtime.py`, `notices.py` | Stage assembles the product and fixed cases. Runtime resolves transitive PE imports and records providers and digests. Notices collects the licenses for the selected DLLs and static MFEM/JSON, including Qt build information. |
| `packaging/verify.py`, `windows_probe.py` | Launch the installed GUI and runner with a restricted search path. Check numerical/replay evidence, module locations and package identity, and write machine-readable results for the clean Windows job. |
| `packaging/README.md`, `THIRD-PARTY.txt`, `notices/FTL.TXT`, `GPL-3.0-only.txt`, `JSON-LICENSE.MIT`, `MFEM-LICENSE` | Packaging commands, dependency credits and exact source notices included with the private distribution. |
| `AGENTS.md`, `docs/development_board.md` | Define root coordination and present the generated per-card dependency, prompt and acceptance register. The actual evidence is indexed per check under planning/evidence. |
| `docs/images/optical-comparison.png` | Actual product capture archived with the quick start. It shows the two cast sections and the selected saved observation. |
