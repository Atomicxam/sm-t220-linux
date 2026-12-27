# GE8320 empty-tile optimization audit (03:00 Chile)
Scope: img-pvr HEAD c1965639bb2c6f32ec64f02b2d6003926da08206, change 7f520dd. Source review and host tests only. No driver changes or hardware runs.

## Findings, ordered by diagnostic value

1. **The optimization is two changes, not one.** `pvr_arch_cmd_buffer.c:2625` computes eligibility and then `pvr_insert_invisible_obj` clips the synthetic primitive at :3964. Separately :1819 disables the render flag. Later :2034-2036 can turn `job->process_empty_tiles` back on when depth/stencil ZLS is used (including load-only) or when its store was optimized out. Hence a transient-depth render with a depth LOAD can have a *clipped* sentinel but *enabled* empty-tile processing. This is a reachable combination in the source's state model, not necessarily a hardware defect. It is an excellent discriminating A/B case. Capture actual final flag, not merely eligibility. This also means measuring the speedup from eligibility alone is invalid.
2. **Sentinel clip granularity is not proven to be a single GE8320 tile.** The GE8320 feature table (`common/device_info/ge8320.h`) says 16×16 tiles, but the XML (`csbgen/rogue/ppp.xml:295-312`) documents the region clip coordinates in 32-pixel units. The new clip sets right and bottom to zero, which *may* mean an inclusive 32×32 region (four 16×16 tiles), not one. The exact inclusive/exclusive firmware semantics are unverified. The original full-screen dummy uses depth compare NEVER, tag writes disabled, depth writes disabled, stencil KEEP (`rogue/pvr_clear.c:105-143`). The zero-bound clip's effectiveness at ensuring at least one binned primitive should be verified especially when all real draws are culled, framebuffer is tiny, or render area starts away from the origin. PBE min/max clipping uses the render area (:1246-1253); this is distinct from TA primitive clipping. Do not conflate them.
3. **Color LOAD list is not identical to all attachments.** The predicate only examines the entries in `color_init`, not the attachment IDs of EOT stores. `pvr_arch_hw_pass.c:430-479` omits DONT_CARE and reused storage; later subpass loads/clears can be separate geometry (:500-565; `pvr_arch_cmd_buffer.c:3982-4072` emits a full-screen load op). Dynamic rendering likewise counts only LOAD/CLEAR, but counts STORE separately (:4579-4587, :4689-4744). The host predicate accepts a synthetic STORE with no matching LOAD when another attachment LOADs. DONT_CARE content is undefined, and later clears may create geometry, so this is **not a proven correctness bug**. Include mixed MRT and merged subpass coverage; check defined outputs only.
4. Existing guards are conservative for regular single-sampled loads: exclude scratch partial renders, barriers, suspend/resume, multilayer, view masks !=1, MSAA, CLEAR in the initial list, color resolves, and persistent depth/stencil. In legacy renderpass setup, `requires_frag_pr` is partly based on `stencil_store_op` of color attachments (:2628-2631 includes a TODO); for dynamic rendering it is set by stores/resolves directly (:4548 and :4587). Test both paths independently. No paired-tile feature is set in GE8320 table; do not generalize this optimization to GPUs that have paired tiles (FW header says empty tiles must always be processed for paired-tile rendering).
5. No evidence that 7f520dd causes those 29 HWRs. README reports 400 random partial redraws matched previous images; preserve this progress. 8340c9d is a distinct ZLS bounds fix and must remain enabled throughout the A/B.

## Isolate factors (owner-authorized controlled test only)
No variant implemented in src/imagination in this checkout. After approval, build all variants from the same HEAD and same compiler/options. Instrument all variants identically; logging must be disabled for timing or collected in matched separate runs.
- A: HEAD as-is.
- B: force eligibility false (equivalent to disabling both effects of 7f520dd; keep the entire 8340c9d depth fix and all later fixes).
- C: keep the eligibility and clipped sentinel but force original process_empty_tiles behavior (no eligibility override); later ZLS override stays untouched. A/C isolates flag where originally true, B/C isolates clipping when otherwise equal.
- D, optional: keep eligibility/flag change but keep full-sized sentinel. This can eliminate the practical skipping benefit while isolating register effects. Never remove the dummy primitive.
- For each pass record render path, dimensions and renderArea, attachment load/store/resolve, scratch/HW partial render flags, barrier/suspend/resume, depth/stencil ZLS load/store, eligibility, effective region clip and final process_empty_tiles, input job ID and HWR counters. Trace overhead excluded from scores.
- B is the reference for correctness; compare defined pixel readback with independently derived expected output as well, since B can also have an unrelated defect. Do not compare undefined attachment content or infer pixel equality from a single score.
- If any HWR occurs, stop that run immediately and preserve logs; do not repeat it unattended. Lower observed HWR counts over a short run do not establish absence of lockups. Use repeated comparable runs, same device/kernel/compositor, stable temperatures, and separate Zink / direct Vulkan results.

## Case matrix
All cases use valid Vulkan state, independent prefilled non-uniform RGBA8 images with exact integer color operations where possible. Compare all defined output pixels, including guard areas outside renderArea; run legacy and dynamic where applicable.
| Priority | Case | Expected defined output / diagnostic |
|---|---|---|
| P0 | no draws / all clipped / all culled, LOAD/STORE | unchanged; dummy must survive binning |
| P0 | no draws, renderArea offset (64,64), 64×64 on larger target | unchanged; distinguish TA clip from PBE clip |
| P0 | tiny targets 1×1, 15×16, 16×16, 17×17, 31×32, 32×32, 33×33 | unchanged or exactly written region; sentinel and tile boundaries |
| P0 | 800×1340, 200×200 draw at (0,0), at (16,16), at far edge | exact rectangular updates, unchanged outside |
| P0 | single LOAD/STORE with D16/D24S8 LOAD, depth/stencil store DONT_CARE, depth test enabled | correct color based on initialized depth; inspect final flag override |
| P0 | tiny depth targets with retained STORE (same dimensions as above) | depth/color valid; preserve 8340c9d on both versions |
| P1 | two LOAD/STORE MRTs, distinct patterns and write masks | update only intended attachment/pixels |
| P1 | MRT0 LOAD/STORE, MRT1 CLEAR/STORE | MRT0 unchanged outside draw, MRT1 clear in renderArea |
| P1 | MRT0 LOAD/STORE, MRT1 DONT_CARE/STORE | only MRT0 and defined MRT1 fragments checked |
| P1 | classic renderpass merged subpasses with late load/clear or reused storage | correct late output; record actual render/subpass mapping |
| P1 | MSAA resolve, retained depth/stencil, barriers, suspend/resume, multiview / layers | compare defined output; optimization should be excluded by relevant guards |
| P2 | existing 400 random partial-redraw reproducible seed | match defined output for both branches |
| P2 | normal GNOME/compositor and Zink glmark2 same workload | timing distributions; image correctness and HWR separately |
| P2 | normal render with enough legal geometry to exercise partial renders | observe actual partial-render counters if available; no forced GPU exhaustion or unsafe tuning |

## Host predicate harness
`python3 run_predicate.py --mesa /path/to/img-pvr-working` extracts the predicate straight from source and compiles minimal stub types with strict warnings and UBSan. 23/23 cases matched expected decision from pinned source, including the two audit cases documenting accepted states; this verifies the **branch predicate only**. It neither demonstrates real renderpass reachability for every fixture nor tests firmware, graphics output, timing or HWR.

## Bottom line
Don't remove the optimization based on suspicion. First disambiguate the two effects and exercise the ZLS-override and zero-draw offset/tiny-target cases. Only then narrow the guard if data warrants it.
