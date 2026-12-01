# C++ Mixing and Casting Workbench Design

**Engineering design and implemented model scope**

This personal C++ simulation project is intended for a résumé entry. Its engineering contribution is a reproducible, instrumented comparison of virtual materials at industrial visual scale. A run starts with material selection and component weights, continues through mixing and transfer into a mold, and ends with measurements on the cast. Synchronized 3D views, instruments, and plots are the main interface. The mill workshop is a separate project.

The material library represents fictional, nonreactive casting media. The quantitative claims concern component inventory, the motion of a nonreactive reference liquid, tracer distribution, occupied volume, optical transmission, and the elastic response of a virtual specimen. The application has no model for energetic reactions or propulsion performance. Vessel dimensions have physical units. Agreement with a small reference experiment establishes accuracy only for the quantity and conditions actually measured.

## What each implemented property changes

| Property | Where it enters the calculation | What a user can measure |
|---|---|---|
| Density | The optical inventory converts component mass to occupied volume. The fixed reference pair has equal densities. The Newtonian water fixture uses density when converting dynamic to kinematic viscosity. | The optical pair isolates composition at constant total mass and volume. The equipment view and saved samples identify the mass and occupied volume backing each reading. [Inventory checks](../planning/evidence/N03.md) |
| Diffusivity | The optical transport operator advances a passive concentration field on the recorded grid under prescribed circulation. | The field, its spread and local samples evolve with time. Dedicated numerical cases check mixing and transport independently of the rendering. [Tracer checks](../planning/evidence/N02.md) |
| Dynamic viscosity | The separate water fixture uses the assigned constant viscosity in its liquid-flow calculation. | Compare front histories and station arrivals. The numerical shear case passed its analytical check. The held-out release missed the agreed empirical limits. [Shear test](../planning/evidence/N04.md) · [Water measurement comparison](../planning/evidence/L06.md) |
| Young’s modulus and Poisson ratio | The MFEM backend solves the specified small-strain boundary-value problem on the occupied specimen. It records the material revision, support, displacement and source step. | Signed reaction, axial stiffness, strain energy and the displayed deformation. Rigid translation and detached components have separate checks. [Mechanics cases](../planning/evidence/E03.md) · [Desktop load frame](../planning/evidence/U06.md) |

The remaining sections preserve the design rationale. Measured capability and its limits are recorded per check on the [development board](development_board.md) and in the [integrated verification results](../planning/evidence/Q04.md).

## Comparing a production baseline with a development run

Open a completed production baseline. Its manifest lists the material revision, total mass, specimen geometry, and numerical resolution. Select **Fork development run**, keep the total mass fixed, and change the proportion of the tagged material. A change summary shows exactly which component masses follow from that edit. Both runs use the same geometry, initial placement rule, transport field, sampling times, and camera.

Start the run. The left viewport holds the baseline and the right follows the development batch. A shared playhead moves through mixing, transfer, and inspection. Switch from the exterior to a cutting plane, pin a probe in the cast, then click a point on its concentration plot. Both views return to the same physical time, camera pose, section depth, and color range. Each probe reading identifies its sample volume and units.

The experiment has a falsifiable outcome. With two equal-density virtual media and a passive tag, increasing the tag fraction changes the component inventory and concentration readings. At fixed total mass it leaves the ideal filled volume unchanged. A program that produces a larger cast or extra cavities merely because the tag changed has failed this experiment. A second comparison can deliberately introduce a known internal cavity and test its geometric and mechanical effects.

### What a run can establish

The verification cases cover component inventory, the evolving distribution of a tracer in a prescribed flow, settled fill volume, optical transmission along a selected ray, and small-deformation elastic response for a specified specimen. The liquid-flow experiment also computes how the free surface advances through a transparent test cell as a function of viscosity. Computed values describe the declared materials and assumptions. A prescribed cavity is an input whose volume and influence on stiffness can be measured.

Air-pocket formation and fracture of benign specimens remain separate research questions requiring additional models, material measurements, and independent validation. A true information limit appears when several internal arrangements have identical inputs to a measurement. Total weight, even if exact, cannot uniquely recover the internal distribution. A single optical reading cannot recover the order of two purely absorbing layers along the beam. A different observation is needed to distinguish them.

## Workbench and run record

**Compose.** Enter masses or a total mass and component ratios. The edited representation is authoritative, and the other updates from it. Changing input mode preserves the underlying values. A baseline is immutable. A fork records its parent and every changed input, including changes such as solver resolution that can confound comparison.

**Run.** A worker advances simulation time independently of the viewer. Pause, inspect, resume, or cancel at a completed step. The operator can keep inspecting an earlier snapshot while the worker computes ahead. A rejected input, interrupted write, or failed solve produces an explicit status and retains the last complete checkpoint.

**Compare.** The default clock is elapsed simulation time. A second control aligns events such as the end of transfer and labels each run’s actual timestamp. Difference maps require compatible coordinate systems, fields, units, and spatial support. A probe outside one run’s material shows “no sample.” Paired color scales and plots stay fixed while scrubbing.

### Repeating a cast and varying a batch

The reference run is deterministic. Reusing the saved inputs, initial material placement, solver settings, and pinned build reproduces the same numerical result. Replaying recorded fields displays the original run. Comparing two batches A and B can produce two different casts, and rerunning the pair can reproduce those same two distinct results.

An optional variation study changes one named input within a declared range, such as the initial position of a tagged region at fixed component masses. It records the sampled value, seed, and generator version. Use the same sampled placement in both branches for a paired comparison. Use multiple recorded placements to study sensitivity. The resulting spread measures variation assumed in the study. Predicting real production scatter would require measured input variation.

**Report.** Save two manifests, the changed inputs, selected section and probe, numerical diagnostics, and a comparison plot. Reopening a saved study restores the exact view. Each result identifies its origin as a computed field, a prescribed scenario input, a reference measurement, or a display interpolation.

## Mathematical model

### Mass and ratios

Store component mass in kilograms. For nonnegative masses with a positive total, the mass fractions below sum to one. A ratio entry is dimensionless and needs a target mass. Reject an empty or all-zero batch, negative or nonfinite values, incompatible units, and an over-capacity charge before running. Keep display rounding out of the stored state.

```math
M=\sum_i m_i,\qquad w_i=\frac{m_i}{M},\qquad m_i=M\frac{r_i}{\sum_j r_j}.
```

The first catalog contains optically distinct media of the same constant density. Under the assumed additive-volume model, volume is total mass divided by that density. Maintain an inventory of each component in the vessel, in transit, in the mold, and in any explicitly collected remainder. Check the sum at every committed transfer. A balanced total can hide errors of opposite sign in different components.

### Physical properties and their observable effects

A material record carries units, the applicable physical state, and the origin of each value. Fictional properties are labeled as assigned. For a measured nonreactive material, record the source, measurement conditions, and uncertainty. A material comparison identifies which properties were held fixed and which can affect its selected observable.

| Property | Design status and effect | Verification case |
|---|---|---|
| Density (kg/m³) | Reference model. Density converts mass to occupied volume. Both reference media have the same density. Mixed media with unequal densities need a separate volume model. | In two single-material runs with sufficient mold capacity, double density at fixed mass. Occupied volume must halve. |
| Tracer diffusivity (m²/s) | Reference model. This tracer–carrier property controls the smoothing of concentration gradients within the moving liquid. | In the zero-flow cosine benchmark, doubling diffusivity must halve the time for the concentration contrast to decay to half its initial value, within measured numerical error. |
| Optical attenuation (1/m) | Reference model. Local composition sets the attenuation along a selected ray. | A uniform slab one attenuation length thick transmits about 36.79% of incident light. |
| Young’s modulus (Pa) | Virtual solid-test module. An assigned modulus governs small-strain elastic response. A mixture’s modulus requires its own measurement or justified material law. | For the uniform bar with free lateral contraction, doubling modulus at the same imposed extension must change the reaction from 1 N to 2 N. |
| Dynamic viscosity (Pa·s) | Approved physics feature. A single-phase Newtonian reference liquid has a specified dynamic viscosity at fixed temperature. The flow solver supplies the liquid velocities used for tracer transport and free-surface motion. | For a benign reference liquid-flow fixture, compare the liquid front’s arrival times at marked positions with independent observations for liquids of known viscosity under matched conditions. Record density and temperature alongside viscosity. |

The reference simulation treats the fluid and virtual solid as two material states. Transition to the solid is prescribed. [OpenStax on viscosity](https://openstax.org/books/university-physics-volume-1/pages/14-7-viscosity-and-turbulence) · [MIT on elastic response](https://ocw.mit.edu/courses/3-11-mechanics-of-materials-fall-1999/e8b60e8a1efb6e7275372cc77f23ae9b_MIT3_11F99_elas_1.pdf)

### Mixing and sampling

The tracer verification case transports a passive concentration through a closed vessel using a prescribed, divergence-free circulation field tangent to its walls and constant diffusivity. A bounded conservative finite-volume update transports component mass across shared cell faces. Use a timestep selected from numerical stability constraints. Record the field revision and accepted steps. The moving equipment and full-size scene describe the virtual apparatus. The prescribed velocity field carries no prediction of industrial impeller torque or flow.

```math
\frac{\partial c}{\partial t}+\nabla\!\cdot(\mathbf u c)=D\nabla^2c,\qquad 0\le c\le1.
```

Here c is the tagged mass fraction, u is velocity in metres per second, and D is diffusivity in square metres per second. The reference walls admit zero material flux. At constant density, average over occupied volume. Track the weighted mean and standard deviation, local probe values, component inventory, and any out-of-range cells. Spatial spread distinguishes casts with identical mean concentration. Numerical diffusion can also smooth the field, so a decrease in spread needs a refinement check.

```math
\bar c=\frac{\sum_j V_jc_j}{\sum_j V_j},\qquad s_c=\sqrt{\frac{\sum_j V_j(c_j-\bar c)^2}{\sum_j V_j}}.
```

**Worked example.** Two equal occupied volumes with fractions 0.10 and 0.40 have mean 0.25 and standard deviation 0.15. Two volumes each at 0.25 have the same mean and zero spread. These are population statistics of the sampled field. Comparing runs with different means also changes the available range of the standard deviation. Compare their absolute fractions and spread explicitly.

### Transfer and casting

The settled-volume verification case fills a simple connected mold from the bottom in height order. Each incoming volume carries the source component masses sampled during virtual transfer. Assign partial occupancy to the advancing layer. Record its contributing transfer intervals so that selecting a region of the cast can highlight when its material arrived. This deliberately simplified fill rule makes the handoff between two grids testable. It represents settled fill geometry. It cannot determine air entrainment, jets, or the origin of a pore.

Track free space above the fill separately from a fully enclosed cavity. For an inspection experiment with a prescribed cavity, declare its geometry before filling, exclude its volume, and return surplus material to the inventory. Label the cavity as a scenario input in both views. Solid inspection begins by freezing the last occupied geometry as a virtual cast. There is no inferred time-to-cure.

**Viscosity experiment.** Release a virtual nonreactive liquid into a transparent test cell under gravity. Pair two runs with identical geometry, starting volume, density, temperature, tracer placement, and boundary conditions. Change only dynamic viscosity. Use a constant viscosity for each run, assigned directly or taken from measurements at the stated temperature. Transport the tracer with the computed liquid velocity. Draw the moving free surface and record its position over time and first arrival at marked locations. Store the model name and property values with each observation. The direction and size of differences in arrival time are outputs of the experiment.

### A performance measurement that responds to composition

Give each fictional medium a documented optical attenuation coefficient in inverse metres. In the equal-density, purely absorbing model, the local coefficient is a linear blend of the two endpoint coefficients by tag fraction. A virtual narrow-beam instrument measures transmitted intensity along a chosen line through the cast. A user who changes mass ratio can therefore observe a quantitative change in the finished specimen. The same concentration data drive the section colors and the virtual instrument.

```math
\mu(c)=(1-c)\mu_A+c\mu_B,\qquad I/I_0=\exp\!\left(-\int_{\text{ray}}\mu(c)\,ds\right).
```

A uniform slab one attenuation length thick transmits about 36.79% of the incident intensity. Two layers swapped along the same ray give the same transmission when their integrated attenuation is unchanged. A cutting plane can still distinguish their order. Even a perfectly precise reading along this ray leaves the layer order ambiguous. A spatially resolved measurement can distinguish the two casts. Scattering and reflections lie outside this optical model.

### Cast inspection and mechanical response

The inspection tool reports filled volume, enclosed cavity volume divided by specimen envelope volume, and local tracer statistics. Show voxel spacing and the effect of moving the segmentation threshold. The sample boundary and the external air need distinct labels. A specimen with a partly empty mold should not acquire that headspace as internal porosity.

The virtual load frame takes the cast geometry, assigned elastic properties, and a prescribed small displacement. A linear-elastic solve returns displacement, support reaction, and stiffness in the tested direction. Display deformation magnification beside the view. Tracer color has no assigned effect on modulus. A geometry or material-stiffness experiment changes one of those inputs explicitly. Breaking load and failure strain require additional constitutive data. [MFEM linear elasticity example](https://docs.mfem.org/html/ex2_8cpp_source.html)

**Reference specimen.** For a uniform prismatic bar in uniaxial tension with free lateral contraction, the expected reaction magnitude is EAδ/L. A 100 mm bar, 100 mm² cross-section, 10 MPa modulus, and 0.1 mm extension give 1 N. The force plot must reproduce that result and double the reaction when the small extension doubles. A disconnected specimen gets an explicit diagnostic if its free components make the solve singular.

## Evidence required before making claims

Verification asks whether the implementation solves the stated model. Physical validation compares a specified observable with an independent measurement and its uncertainty. Keep the test inputs, reference answers, raw errors, and solver revisions with each report. The following are proposed acceptance tests. [NASA verification guidance](https://www.grc.nasa.gov/www/wind/valid/tutorial/verassess.html) · [NASA validation guidance](https://www.grc.nasa.gov/www/wind/valid/tutorial/valassess.html)

1. **Accounting.** A 3 kg and 1 kg batch and a 3-to-1 ratio at 4 kg must agree component by component. Change the display units and reload the manifest. Check individual inventory through a partial fill, a full mold with surplus, and a cancelled transfer. For the small double-precision accounting fixtures, start with a mass tolerance of 10⁻¹² kg plus 10⁻¹⁰ times the initial component mass. This is a software arithmetic tolerance.

2. **Transport.** Preserve a uniform field under circulation. For a separate one-dimensional diffusion case on 0 ≤ x ≤ L, use insulated ends, zero velocity, and initial concentration 0.5 + 0.25 cos(πx/L). The exact amplitude at time t is 0.25 exp(−Dπ²t/L²). Compare cell averages with analytic cell averages. Refine space and time independently over at least three levels. Publish the error, observed order where it converges consistently, and the conservation residual. Repeat with pure transport to quantify artificial smoothing.

3. **Geometry.** A 50 mm cube with a prescribed, fully enclosed 5 mm radius sphere has a cavity fraction of approximately 0.41888%. Refine the grid and move the sphere by half a cell to expose alignment sensitivity. Compare the estimated volume with the analytic value. Separately test a cavity connected to the surface and an underfilled mold.

4. **Independent inspection benchmark.** NIST provides simulated X-ray CT reconstructions and ground-truth pore masks for a cylindrical specimen at three noise levels. Compare measured and reference pore volume, overlap, and missed pores by size. Lock the threshold-selection rule before evaluating the held-out reconstruction. Because the reconstructions share an underlying specimen, this comparison measures noise sensitivity on that specimen. [NIST dataset and ground truth](https://data.nist.gov/od/id/mds2-2846)

5. **Mechanics and replay.** Recover the 1 N reference, equal and opposite end reactions, and zero strain for an imposed rigid translation with compatible constraints. Replay the same manifest and checkpoint. Require identical reference outputs on the pinned deterministic build, and documented numerical agreement on other supported builds. Camera motion, display frame rate, and export resolution must leave scientific results invariant.

6. **Viscosity verification and physical validation.** Check the viscous response against steady laminar flow between parallel plates with a fixed gap and fixed relative speed. Doubling dynamic viscosity must double the wall shear stress. For the free-surface experiment, compare the front trajectory and arrival times with independently recorded benign liquid tests. Record geometry, density, temperature, initial volume, camera scale, and uncertainties. Document any other differing fluid properties that can affect the measurements. Refine the grid and timestep, set the accuracy target before examining the held-out runs, and report discrepancies. The plate test alone establishes no accuracy claim for the pour.

## C++ architecture and ownership

The proposed desktop stack uses C++20 and CMake, with Qt 6 for the workbench and VTK for volume rendering, sections, probes, and synchronized views. Use a headless executable for verification and unattended replay. Use MFEM behind a narrow adapter for the required small-strain structural solve in both the desktop and headless releases. Choose exact package and toolchain versions after a build and license review on the target machine. [VTK](https://vtk.org/) · [Qt and VTK C++ integration example](https://examples.vtk.org/site/Cxx/Qt/RenderWindowUISingleInheritance/)

| Target | Owns | Boundary |
|---|---|---|
| `model` | Units, material definitions, batch revisions, geometry IDs | Plain value types used by all targets |
| `simulation` | Inventory, viscous liquid flow, tracer transport, transfer, accepted steps | Depends on `model`. Publishes immutable field snapshots |
| `analysis` | Probes, cavity measurements, mechanical results | Reads snapshots. Returns named quantities and units |
| `storage` | Versioned manifests, field chunks, checkpoint integrity | Loads and saves explicit schemas |
| `session` | Shared run lifecycle, sampling commands, pinned evidence, and replay | Coordinates model, simulation, analysis, and storage for both applications |
| `workbench` | Qt interaction, VTK scene, camera and plot synchronization | Submits commands and consumes snapshots |
| `runner` | Headless execution, benchmarks, replay | Uses the same simulation and analysis targets as the workbench |

The companion specification maps these boundaries to targets, individual files, and tests. [C++ Workbench Architecture and File Map](https://chatgpt.com/space/page_15b61d90659c8191a780e34396c85897)

Organize each target by responsibility. Give transport, mold occupancy, and checkpoint encoding their own source files and focused tests. Keep ownership visible in types, use RAII for files and worker lifetimes, use contiguous storage for grid fields, and profile hot loops before changing representation. A change to a color map should compile and test independently of the numerical model. Review changes to units, conservation, and stored schemas as public interface changes. [C++ Core Guidelines](https://isocpp.github.io/CppCoreGuidelines/CppCoreGuidelines)

Version shared build and test presets. CI builds a Windows configuration and a second compiler configuration, runs headless reference cases, checks formatting and static analysis, and exercises sanitizer-supported tests. A pull request that changes a benchmark includes the error comparison and the reason the expectation changed. [CMake presets](https://cmake.org/cmake/help/latest/manual/cmake-presets.7.html)

## Replay and interactive performance

A run manifest records its parent revision, SI inputs, units at import, model and geometry hashes, mesh resolution, initial placement, sampled inputs and seed when applicable, time integration settings, and build identifier. Each checkpoint includes worker state required for restart, completed simulation time, and checksums. Publish data chunks before atomically publishing their index. A reader sees only completed steps. Retrying a save or opening a partly written run preserves the last valid index.

Decouple simulation resolution, checkpoint cadence, and display frame rate. At 256³ cells, four 32-bit display fields alone consume 256 MiB per frame. Saving 240 such frames for each of two runs would require 120 GiB uncompressed. Keep sparse restart checkpoints, separate multiresolution display caches, and an explicit memory budget. Full-precision values feed probes and exports. When scrubbing a coarse preview, display the source resolution until the requested data arrive.

### Watching a run live

Live mode shows the newest completed simulation state while the worker advances. Display simulation time and compute speed, measured as simulated seconds advanced per wall-clock second while running. A reading of 1× means one simulated minute takes one actual minute. At 0.25× the same simulated minute takes four actual minutes. Scrubbing a saved run uses a separately labeled playback speed.

Target 1× for a reference-size live scene on a documented desktop. Benchmark solver throughput, viewport frame time, and the lag between a completed step and its display separately. On a demanding run, let simulation time advance more slowly while the view remains interactive. Resolution changes require an explicit run setting so a slower machine cannot silently change a scientific result.

Provisional performance targets for design review are a 95th-percentile frame time below 33 ms during paired 1080p inspection and a cached seek below 250 ms. Measure with both views, clipping planes, and a live plot enabled. Record the reference desktop, data size, memory peak, and cold-cache timing before adopting a budget. Expensive solves can run asynchronously while completed runs remain available to inspect.

## Approved technician features

Ursa Major describes closely connected design, test, and production teams. Its technician posting calls for verifying weights, preparing development samples, troubleshooting control software with engineering assistance, and communicating process improvements. The three features below are part of the planned workbench and exercise those skills on virtual, nonreactive batches. [Ursa Major operations](https://ursamajor.com/operations/) · [Development technician posting](https://ursamajor.com/careers/development-technician-energetics-second-shift/)

**First priority — traceable virtual samples.** Select a bounded volume on the 3D slice and give the sample an ID. Save the run and material revisions, model time, spatial coordinates, sampling volume, units, and concentration reading. Overlay the sampled regions on the cast and compare their readings with the volume-weighted batch mean. Reopening the sample should restore the same location and value. In a uniform reference field all samples should agree. In a layered reference field two locations can differ even while the batch mean stays constant.

**Second priority — virtual scale and instrument history.** Show the simulated physical mass and the displayed scale reading as separate quantities in a diagnostic view. Record tare, gross reading, units, display resolution, instrument ID, and reading time. A frozen-reading test should leave the last reading visible with its timestamp while the record flags it as stale. Confirm with a known reference mass. This demonstrates weight verification and control-software troubleshooting without confusing a sensor fault with material disappearing from the model.

**Third priority — development report linked to the run.** Extend the existing comparison report with sampled locations, input changes, reference results, and an observation for engineering. Include separately what was observed, a possible explanation, and the next check. For repeated runs, show the measured spread and the inputs deliberately varied. A saved report should restore the exact 3D sections and plots that support its conclusion.

## Design decisions before implementation

**Opening experience.** The experiment workbench leads. Use synchronized 3D views, instruments, and plots. Keep a full-scale equipment view accessible from the experiment.

**First comparison to settle together.** One candidate uses two batches of the same average composition with different initial tag placement. It asks whether a single optical reading can distinguish their interiors. Another asks whether two externally identical specimens with different known internal geometries give different elastic responses. The first foregrounds mixing. The second foregrounds cast inspection and the load frame. Each can share the same data model.

**Evidence and repository sequence.** Agree on the reference experiment, intended performance claim, and target desktop. Then set up the private GitHub repository with the reviewed design, module boundaries, CMake presets, and reference-case specifications. Implement the headless benchmarks before connecting their fields to the 3D workbench. Add the physical validation experiment when its independent data and error budget are defined.
