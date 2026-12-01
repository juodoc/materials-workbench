# Materials Workbench

Materials Workbench is a C++20 desktop simulator for comparing two nonreactive casting experiments. Change the mass or ratio of two fictional optical media, inspect the cast at an accepted simulation step, and save a local observation with the exact pair of 3D views and plot points behind it. A separate water channel computes a moving free surface. A finite-element load frame solves small-strain elasticity on a reference bar or the occupied cells of a saved cast.

The Windows x64 release includes both applications, fixed reference cases, dependency notices and a checksum. [Download v0.1.0](https://github.com/juodoc/materials-workbench/releases/tag/v0.1.0) · [Clean installation results](planning/evidence/Z01.md)

## One experiment I ran

**What I changed.** I kept the charge at 4 kg and changed the ratio of clear to tagged optical medium from 3:1 to 2:3. That raised the tagged mass from 1.0 to 2.4 kg. Both runs used the same mold, mixing time and initial placement rule.

**What I expected.** The two virtual media have equal density. I expected both casts to fill 4 L, with the tagged material making up 25% of the baseline cast and 60% of the development cast.

**What I measured.** At the end of the one-second run, both molds held 4.00 kg and both casts occupied 4.00 L. The whole-cast tagged fractions were 25.0% and 60.0%.

**What surprised me.** In the 60% cast, a 1 cm³ sample in the top layer measured **55.6%** tagged material. A sample of the same size from the same horizontal position near mid-height measured **64.2%**. Either sample alone could have made the batch look too lean or too rich. Recording where I sampled let me distinguish local variation from a change in the batch as a whole. [Paired measurements, coordinates and simulation times](planning/evidence/optical-ratio-comparison.csv)

## Open the Windows workbench

Extract the Windows x64 archive into a writable folder. Open **bin/workbench.exe**. A first launch starts the optical baseline and development pair. Use **File → New study** to choose a new study location and **File → Open study** to revisit an existing one. The desktop requires a Windows graphics driver that supports the bundled VTK OpenGL renderer.

1. In **Composition**, change the component masses or switch to ratios and apply the development revision. A new revision starts paused at step 0. Use **Resume solver** when ready. The two viewports share a camera and section plane. Scrub the timeline or select a plot point to inspect its accepted step.
2. In **Instruments**, choose a side and double-click a region of the cast. Use **Save region sample** to record its location, occupied volume, material revisions and full-precision reading. Pick another region to compare it with the batch mean. **Equipment inventory** follows each component through the vessel, transfer and mold. To diagnose a frozen reading, select **Development → Freeze** on a newly paused revision, resume the solver, and scrub to the end. Compare the physical mass and acquisition time with the displayed value.
3. From the latest accepted step, use the scale controls to tare, freeze, check a reference mass and recover. The scale records the time of acquisition separately from the observation time. Leave it frozen through a transfer to compare its reading with the actual model inventory.
4. In **Elasticity**, run the uniform reference bar, a rigid translation, a detached-component diagnostic or a selected cast. Adjust the display magnification and export the signed force–extension curve as CSV.
5. In **Report**, write an observation, a possible explanation and the next check. Save the report and reopen its observation to restore the camera, section, colors, physical-time cursors, plot sources and selected sample. A missing source is identified by its report, run and accepted step.

![Saved optical comparison. Two synchronized sections, a sampled observation, and the paired tracer curves.](docs/images/optical-comparison.png)

## Reproduce a paired study from the archive

Run these commands from the extracted folder in PowerShell. A new study needs an unused destination filename.

~~~powershell
.\bin\workbench_runner.exe run optical.wbstudy .\cases\comparison_study.json
.\bin\workbench_runner.exe replay optical.wbstudy optical-pair-v1 changed-band
.\bin\workbench.exe --study optical.wbstudy --report optical-pair-v1 --observation changed-band
.\bin\workbench_runner.exe water channel.wbstudy
.\bin\workbench_runner.exe verify .\cases\reference_cases.json affine-elastic-bar
.\bin\workbench.exe --verify-elastic desktop-reference.json
~~~

The optical scene contains a 4 kg baseline and a 4 kg development batch. At the fixed 1 cm³ comparison region, initial tagged fraction changes from 0 to 1. Across five independently created studies, the actual GUI and command-line outputs agreed in the full plot, views and sampled evidence. The desktop load frame measured +1 N at the right support of the reference bar for 0.1 mm of imposed extension. [Optical scene](cases/comparison_study.json) · [Independent process comparisons](tests/repeatability.mjs) · [Desktop load frame](planning/evidence/U06.md)

## Interpreting results

- The optical experiment uses prescribed circulation and passive transport. The cast supports occupied-volume, tracer, transmission and cavity measurements. The elastic solver uses explicitly assigned small-strain stiffness and boundary conditions. [Model and assumptions](docs/product_design.md) · [Integrated scientific checks](planning/evidence/Q04.md)
- The water model has a measured empirical limit. Its nominal front reached 3 m in 1.087 s, versus approximately 1.266 s derived from the study’s reported pooled interval speeds. The model missed the preregistered error limits. Individual-release timing remained inconclusive. [Held-out water comparison](planning/evidence/L06.md)
- In the NIST synthetic XCT phantom, the fixed pore rule reached Dice 0.760 and missed all 60 pores in the smallest diameter group. That result applies to this reconstruction and threshold. [Full-volume NIST comparison](planning/evidence/L05.md)

## Interactive performance

On the RTX 4060 Ti / Ryzen 7 5700X reference desktop, three 64³ trials at 1920 × 1080 measured paired native rendering at 1.60–2.17 ms p95 and cached seeking at 191–209 ms p95. Fresh packaged runs of the 20 × 20 × 10 optical pair, including execution and saving both histories, reached 2.27–2.60 simulated seconds per wall second. The separate fixed-section 256³ display run peaked at 9.42 GB working set. [Protocol, timings and memory](planning/evidence/Q03.md)

## Build and inspect the engineering work

The core and all headless tests build without Qt or VTK. Both applications require the pinned serial, double-precision MFEM backend. The Windows desktop uses Qt Widgets and VTK OpenGL. The CI workflow gives the dependency installation commands and compiler versions. Configure with the dependencies on CMake’s search path and the native DLL/plugin locations available at test time. [Pinned Windows dependencies](cmake/locks/win-64.explicit.txt) · [CI environment and checks](.github/workflows/ci.yml)

~~~sh
cmake --preset headless
cmake --build --preset headless
ctest --preset headless --output-on-failure
cmake --preset package
cmake --build --preset package
ctest --preset package --output-on-failure
~~~

The design includes the physics assumptions and verification cases. The architecture maps source files to symbols, callers and tests. The board contains the ordered prompts, concurrency constraints, acceptance criteria and per-check evidence. [Product design](docs/product_design.md) · [Architecture and file map](docs/architecture.md) · [Development board](docs/development_board.md)

## Résumé entry

**Materials Workbench — C++20, Qt, VTK, MFEM, SQLite.** Built a desktop simulator for paired materials experiments with synchronized 3D inspection, traceable virtual samples and finite-element elasticity. Implemented checkpoint recovery and report replay, then verified numerical results across the GUI and CLI and measured model error against independent reference data.
