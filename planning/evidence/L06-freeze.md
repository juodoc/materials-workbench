# Held-out clear-water comparison freeze

Recorded before extracting front coordinates, reading depth-table values or decoding any reserved frame. Use the geometry, connected wetting front, surveyed stations, per-release scoring and reporting rules in R03 and N05. The fixed geometry is the horizontal unobstructed 6 m × 0.30 m channel with gate at 1.52 m and water depth 0.30 m. Time zero for the observation is the first visible gate motion. The model releases the gate instantaneously. Report the full-clear time and censor the interval before clearance. Keep time offsets fixed by camera evidence.

Use 1200 columns with a maximum time increment of 0.00025 s for the primary trajectory. Record a front every 0.02 s through 3 s and all three station crossings. Use 300/600/1200 columns with the same maximum time step, and 0.001/0.0005/0.00025 s at 1200 columns for the separate time study. Log stability-limited steps. Repeat at 2400 columns and 0.000125 s as cross-check if the change affects the verdict. Primary connected depth threshold is 0.00010 m. Evaluate 0.00005 and 0.00020 m as sensitivity cases. Observational uncertainty and numerical sensitivity are reported separately. Use nominal water properties at 20 °C (998.2 kg/m³ and 0.001002 Pa·s). Test 15 °C (999.1 and 0.001138) and 25 °C (997.0 and 0.000890) as declared sensitivity assumptions, since the trial temperature was not recorded. [IAPWS liquid-water properties](https://iapws.org/technical-guidance/release/LiquidWater)

Raw SHA-256 digests at freeze, in file order:

- `lib/simulation/src/liquid_flow.cpp` A733E169B5483AEE6D9C702C5D0D462CD16326AFFF8CEE8958AB04DE063F0A83
- `lib/simulation/src/liquid_flow.hpp` BC03DF0F431BAB05D228EC89662C72B89056D7611C1E9A95E8E6F2D3CDE88420
- `lib/simulation/src/tracer_transport.cpp` 193AED3CEE19ADB1392666966FD1462C1C5F2EAB4AE4C71D60CAD7D3CCF1B19D
- `cases/external_data.json` 65FCACAC6BAC4A0EA5A3487AEB70A4041DB28E34AE27B92D6DF35A984D22A812

Use the clear-water dry-bed table and nine original videos from three independent releases with the published checksums. A published pooled data result is labelled as pooled. A predeclared per-release criterion with unavailable timing, position or calibration cannot be reported as a validated result. Keep all discrepancies and failure classifications.
