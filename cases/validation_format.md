# Reference data and physical measurements

`reference_cases.json` holds analytic expectations for small independent fixtures. `comparison_study.json` is the paired fictional optical experiment. Its sample order matches the order of the two run records, baseline first. `external_data.json` holds source identity and scoring protocols. A project case ID is distinct from a dataset ID, source file ID and experimental release number.

## File contract

All tracked JSON objects use integer `schema_version: 1`. A loader checks the version, required fields, finite values, units and dimensional consistency before reporting success. Physical inputs use SI where indicated. A field ending in `_mm` in the analytic sphere fixture is explicitly in millimetres. Local sample coordinates use the half-open grid frame. Grid fields use x-fastest row-major layout. The producers and consumers retain stored units, model and parser revisions. Never treat a missing value, blank cell or unrecognized unit as zero.

Download external bytes from each manifest entry's `url`. Verify `bytes` and SHA-256 over original file bytes before extraction. Run-time retrieval stays optional for local software verification. An unavailable, changed or incomplete external input produces an explicit missing/invalid status and cannot pass its benchmark. Preserve the last validated local copy and acquire replacements to a temporary path. Do not select an alternate download because the frozen threshold failed.

## Tabular physical data

A derived series belongs to exactly one release, observable, frame and set of units. Use UTF-8 comma-separated files, decimal points and finite decimal numbers. Order rows by increasing independent variable, reject duplicate keys and retain the immutable raw source alongside any derived version.

| Observable | Header | Meaning |
| --- | --- | --- |
| Front position | `time_s,value,lower,upper` | Elapsed seconds since first visible gate motion. Position and its enclosing bounds are in metres downstream of the gate. |
| Arrival time | `station_m,value,lower,upper` | Station position in metres downstream of the gate. Arrival and its enclosing bounds are elapsed seconds. |

Require `lower <= value <= upper`. For a measured bracket without a point estimate store the midpoint as `value` and declare `value_method: interval_midpoint`. Score against the full interval. Bounds represent documented measurement support. They have no implied standard deviation or confidence level. Retain an independently reported standard uncertainty as an optional quantity with its definition. A storage API that carries only standard uncertainty must preserve asymmetric limits in companion records. Do not replace the limits with a fabricated standard deviation.

The companion JSON supplies `schema_version`, `dataset_id`, `release_id`, `observable`, `frame_id`, `independent_unit`, `value_unit`, `value_method`, `source_files`, `csv_sha256`, `extractor_revision`, `time_zero`, `spatial_calibration`, `uncertainty_method` and `conditions`. Source files retain manifest IDs, hashes and camera/frame or table/row identifiers. The spatial calibration records surveyed marks, coordinate transform and residuals at unused marks. Record time-base verification, camera offsets, gate clearance, observer disagreement, interval construction and censoring before scoring. List unusable frames explicitly.

Conditions include geometry, initial level, density, dynamic viscosity, temperature, bed/wall condition and gate opening. Record units, source, known uncertainty and whether each value was measured, nominal, assumed or missing. An unknown value remains null with its reason. Apply the R03 qualification rule when a missing bound could affect the conclusion. [Water-release selection and frozen gates](../planning/evidence/R03.md)

## Comparing measurements

### Recorded clear-water result

The frozen model reached 1, 2 and 3 m at 0.364, 0.726 and 1.087 s. For comparison, the three independently published interval speeds in Table 2 imply cumulative times of 0.424, 0.827 and 1.266 s. These are aggregate comparisons. The reference station spacing and time sampling prevent a qualified front-position accuracy claim. The edited clips also lack a recoverable physical clock for every original release. Record the empirical qualification as **inconclusive for the three-release cohort** and the pooled target checks as **failed**. The water model remains a depth-averaged educational calculation with measured numerical verification. [Frozen protocol](../planning/evidence/L06-freeze.md) · [Measured comparison](../planning/evidence/L06.md) · [Camera review](../planning/evidence/L06.reader2.md)

Build the `liquid_holdout` target in the Release headless preset, then run it with front and station output CSV paths. Run `planning/evidence/tools/score_water.py` with the original Dataset.docx, both output paths and a JSON destination. The scorer verifies the input hash and records the original observed intervals for every evaluated quantity.

Freeze model/build hashes, numerical inputs, registrations, scoring rule and data manifest before opening reserved observations. For a prediction below the observed interval use prediction minus lower bound. For a prediction above it use prediction minus upper bound. Within the interval the residual is zero. Report signed residual, absolute residual, RMS, maximum, support width, sample count and failures for every release. Calculate RMS across samples within each release. Capture mesh/time error separately. For refinement, hold the other discretization fixed, report two successive ratios only for resolved, decreasing errors and check cross-contamination with a further halving. [Independent references and refinement criteria](../planning/evidence/R04.md)

For the NIST synthetic inspection case preserve native uint16 reconstruction values, uint8 size labels, uint8 binary pore truth, sample mask and native slice numbers. Use index volumes unless physical pitch is independently established. Ground-truth labels 1–21 identify prescribed pore diameters of 1, 3, …, 41 voxels, each represented by twenty separate pores. Compare connected objects in 3D and account for components across slice boundaries. Empty denominators must carry an explicit undefined status. Preserve a checksum of the segmentation output and all counts. A selected slice or crop can test the reader. The held-out benchmark uses the full reconstruction. Attribute NIST and cite the dataset and paper. A derivative label records its changed bounds, representation and date. [NIST dataset](https://doi.org/10.18434/mds2-2846) · [Original evaluation paper](https://doi.org/10.1115/1.4063170)
