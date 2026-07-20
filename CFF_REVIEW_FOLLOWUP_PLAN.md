# CFF/Orion review follow-up — action plan

**Read this whole file before doing anything.** Same convention as
`CFF_EXTERNAL_SLICER_PLAN.md` / `CFF_ORION_TAB_PLAN.md` / `CFF_REMOVAL_REBASE_PLAN.md`
in this same directory: a fresh session with zero prior context should be able to
read only this file and know what's decided, what's done, and what to do next.

This plan answers nine review items raised against the current state of the
integration (branch `2026-07-14_main-296-custom_slicer`, PrusaSlicer forked from
`version_2.9.6`, external tool at `/home/ramiro/code/cff_slicer`), split into ten
sections — the original "misleading temporary preview" item was split into two
(mitigating the misleading display vs. the separate, harder problem of the
wasted computation underneath it), and the Windows CI item was deliberately
moved to last regardless of its raw effort ranking, per explicit user instruction
(it needs real GitHub-hosted trial-and-error to validate, unlike everything else
here which was root-caused by reading code). Each item below was independently
investigated (root-caused with file:line citations, not guessed) before being
ranked. **Ordered easiest → hardest, with Windows CI pinned last.** Nothing has
been implemented yet — this is the plan only.

## Repo map

- PrusaSlicer: `/home/ramiro/code/PrusaSlicer/src` (git root; source under
  `src/src/...`). Build: `cd /home/ramiro/code/PrusaSlicer/build && make -j30 PrusaSlicer`.
- cff_slicer: `/home/ramiro/code/cff_slicer` (separate git repo, Streamlit app +
  CLI, embedded via a long-lived `streamlit run` server + subprocess CLI calls).
- Prior plans to read if you need more background on *how* the integration got
  here (do not re-litigate their decisions): `CFF_EXTERNAL_SLICER_PLAN.md` (subprocess
  handoff, 3MF transport, progress protocol), `CFF_ORION_TAB_PLAN.md` (embed mode,
  cancellation, Streamlit lifecycle, diagnostics-DB discovery), `CFF_REMOVAL_REBASE_PLAN.md`
  (removal of native CFF generation from PrusaSlicer, what got dropped/kept).

---

## 1. CFF lines in the G-code viewer — real bug found: never labeled as CFF (Effort: small)

**Corrected finding** (an earlier pass here wrongly called this "done" — confirmed
by re-checking the actual producer side that CFF lines are *not* currently shown
as CFF at all). The PrusaSlicer-side plumbing genuinely is fine:
`GCodeExtrusionRole::CFFPerimeter`/`CFFInfill` exist
(`src/libslic3r/ExtrusionRole.hpp:120-121`), string round-trip is correct
(`ExtrusionRole.cpp:46-47,73,75`), libvgcode enum/color plumbing is wired
(`libvgcode/include/Types.hpp:133-134`, `libvgcode/src/ViewerImpl.cpp:288-289`),
and `GCodeProcessor::process_tags()` correctly parses any `;TYPE:<string>` comment
via `string_to_gcode_extrusion_role()` regardless of producer
(`GCodeProcessor.cpp:1930-1935` — not gated by the `producers_enabled`/`m_producer`
check that only applies to Height/Width tags).

**Root cause is entirely on the cff_slicer side**: `_prusa_feature_type()`
(`cff_slicer/cff_slicer/prusa_flavor/translator.py:68-91`), the function that
decides what string to put in the `;TYPE:` comment, **has no branch for CFF line
types at all**. CFF geometry uses `line_type` values like `cff_perimeter`,
`cff_perimeter_hole_internal_<n>`/`cff_perimeter_hole_offset_<n>_<m>`
(`cff_slicer/cff/perimeters.py:85-89`), `cff_perimeter_transition`
(`cff/perimeter_transition_emit.py:62`), and `cff_infill_monotone`/
`cff_infill_zigzag`/`cff_infill_rounded_zigzag`
(`cff/infill_patterns.py:71,127,289`, `cff/infill_selection.py:287`). But the
function's checks run in this order: skirt/brim → support-interface → support →
bridge → solid-infill → pothole → **`"infill" in lt`** (translator.py:85-87) →
**`"perimeter" in lt or lt == "polymer_thin_wall"`** (translator.py:88-90). Since
`"cff_infill_monotone"` contains the substring `"infill"` and `"cff_perimeter"`
contains the substring `"perimeter"`, every CFF line matches one of the *generic*
native-role branches before ever getting a chance at a CFF-specific one — so CFF
infill is emitted as `;TYPE:Internal infill` and CFF perimeters as
`;TYPE:Perimeter`/`;TYPE:External perimeter`, indistinguishable from ordinary
polymer extrusion. This is a real, confirmed logic bug, not a wiring gap: add
`cff_` branches checked *before* the generic `"infill"`/`"perimeter"` substring
checks, e.g. `if lt.startswith("cff_infill"): return "CFF infill"` and
`if lt.startswith("cff_perimeter"): return "CFF perimeter"` (covers the
transition/hole variants too, since they all share the `cff_perimeter` prefix).

**Secondary, lower-priority factor to check while in this code**: the whole
`;TYPE:` emission is gated on `prusa_annotation_enabled`
(`translator.py:335,620`), whose schema/checkbox default is `False`
(`print_settings_advanced_section.py:279`, `translator.py:335`) — so on a fresh
install with no saved settings, *no* TYPE tags are emitted at all (not just
mislabeled ones), and the viewer shows no role coloring whatsoever, CFF or
otherwise. (On this dev machine specifically, `cff_slicer/settings/print.json:20`
already has it set `true`, which is why the mislabeling above is visible rather
than a total absence of tags — don't let that mask the default-off case.) Confirm
with the user whether this should default to `true` now that PrusaSlicer's own
viewer is the primary consumer of these tags, rather than an opt-in "advanced"
toggle.

**Also, still worth doing in the same pass**: `src/slic3r/GUI/GCodeViewer.cpp:1140`'s
extrusion-role bounding-box list includes `CFFInfill` but not `CFFPerimeter` — a
pre-existing inconsistency (see `CFF_REMOVAL_REBASE_PLAN.md` row `V`). Add
`CFFPerimeter` to that list to match.

**Files**: `cff_slicer/cff_slicer/prusa_flavor/translator.py` (the real fix),
`src/slic3r/GUI/GCodeViewer.cpp` (the bounding-box consistency fix).
**Verification**: re-slice any CFF-enabled model through the Orion tab and confirm
the G-code viewer's legend now shows separate "CFF perimeter"/"CFF infill"
entries with the grey placeholder colors, not folded into the generic
Perimeter/Infill entries.

---

## 2. Verbose logging for the custom-slicer interaction (Effort: small)

**Current state, confirmed by direct investigation**:
- PrusaSlicer already has a complete, off-by-default, env-var-driven log-level
  mechanism: `SLIC3R_LOGLEVEL` env var (`src/CLI/Setup.cpp:244-252`) or `--loglevel`
  CLI flag (`PrintConfig.cpp:6275-6278`) → `Slic3r::set_logging_level()`
  (`src/libslic3r/utils.cpp:104-111`) → `boost::log::core` severity filter, default
  `error`. `BOOST_LOG_TRIVIAL` output goes to stderr via boost::log's implicit
  default sink. No persistent GUI log/console panel exists anywhere in the codebase
  (grepped — nothing to extend; building one would be new GUI surface, not a small
  change).
- `CffExternalSlicer.cpp`'s `stderr_reader` thread already captures full child
  stderr into `stderr_text` (lines 154-161) but **only uses it on the error path**
  (`if (exit_code != 0)`, lines 206-211) — on a successful run it's silently
  discarded at function return. stdout is parsed for `PROGRESS `/`STEP ` prefixes
  only (`ProgressParser::feed_line()`, lines 44-57, 181-186); every other stdout
  line (e.g. `cli.py`'s final summary, `slicing_runner_impl.py`'s
  `[hole-aware] ...` prints) is silently dropped, success or failure.
  `BOOST_LOG_TRIVIAL(info)` already logs the launch command (lines 135-137) — a
  ready-made tap point.
- `CffStreamlitServer.cpp`'s child process (the long-lived Streamlit server) has
  **no stdout/stderr redirection at all** — it inherits PrusaSlicer's own stdio via
  `boost::process` defaults, so its output is currently unlabeled and
  uncapturable from code.
- On the Python side, `cff_slicer` has **zero existing `logging` usage** and no
  `-v`/`--verbose` flag in `cli.py` — any verbosity there is net-new
  instrumentation, not a suppressed-output toggle to flip.

**Recommended approach** (least new surface, reuses existing plumbing on both
sides): the env-var-to-stderr mechanism the user explicitly suggested, wired
through PrusaSlicer's *existing* `SLIC3R_LOGLEVEL` infrastructure rather than
inventing a second one.
1. In `CffExternalSlicer.cpp`: always log the full captured `stderr_text` (not
   just on failure) via `BOOST_LOG_TRIVIAL(debug)` after the child exits
   successfully; log each parsed stdout line that *isn't* a PROGRESS/STEP line
   the same way, instead of dropping it.
2. In `CffStreamlitServer.cpp`: add `process::std_out > ...` / `process::std_err >
   ...` redirection into a small ring buffer or straight to `BOOST_LOG_TRIVIAL(debug)`
   line-by-line (same reader-thread pattern `CffExternalSlicer.cpp` already uses —
   model on it, don't reinvent).
3. Run PrusaSlicer with `SLIC3R_LOGLEVEL=5` (or whatever numeric level maps to
   `debug`) and both subprocess's full chatter shows up on stderr, off by default,
   zero new GUI/CLI surface.
4. Leave building a dedicated log tab out of scope for this pass — it's real new
   GUI work (no precedent in the codebase) and the env-var route satisfies the
   user's stated requirement ("any other option") for materially less effort.

**Files**: `src/libslic3r/GCode/CffExternalSlicer.cpp`,
`src/slic3r/GUI/CffStreamlitServer.cpp`.

---

## 3. Orion tab 2D/3D visualization not updating on layer change (Effort: medium, root-caused precisely)

**Root cause, confirmed by direct reproduction** (not just code reading): every
per-layer data loader in `cff_slicer/ui/visualization_data.py` —
`load_layer_polygons` (:104-105), `load_layer_moves` (:155-156),
`load_support_regions` (:260-261), `get_available_layers` (:94-95),
`load_footprint_union` (:207-208) — is wrapped in a plain `functools.lru_cache`
keyed only on `(db_path, run_id, layer_idx)`. This is a **process-global** cache,
and the Orion tab runs inside a long-lived `streamlit run` server process that
survives across re-slices (`CffStreamlitServer.cpp` starts it once at PrusaSlicer
startup, not per-slice). So: re-slicing into the same `db_path`/`run_id` — the
normal "tweak settings, slice again" flow, since `run_cff_external_slicer()`
always writes to the same fixed `output/runs/prusa/slicing.sqlite` path (see
item 6 below, and `CFF_ORION_TAB_PLAN.md` decision 5) — and then revisiting a
layer index that was already viewed *before* that re-slice returns the stale,
pre-slice geometry forever, because the cache key has no signal that the DB's
contents changed. Freshly-visited layer indices are cache misses and render
correctly, which is exactly the reported "not updating correctly... for example
when changing layers" (intermittent, not universal) symptom. Reproduced
directly: overwriting the same `db_path`/`run_id`/`layer_index` with different
move rows and re-calling `load_layer_moves()` returns the old rows.

The layer-index widget flow itself (`sliced_view.py:1015-1039`, `st.session_state.setdefault`
→ slider → loader call) is correct, ordinary Streamlit — not the bug.

**3D view secondary bug, same family, rarer in practice**:
`gcode_3d.py:316-330` already tries to guard against this — it computes a
`_db_stamp(db_path)` (mtime_ns + size) and folds it into a session-level cache key
before calling `load_moves_3d()`. But `load_moves_3d()` itself
(`cff_slicer/ui/gcode_3d_data.py:90-96`) is *independently* `lru_cache`-wrapped on
`(db_path, run_id, max_layer, line_types)` with no stamp — so the outer guard
correctly detects staleness and calls it again, but the inner cache silently hands
back the pre-slice data anyway. Rarer than the 2D bug because it needs an exact
`(db_path, run_id, max_layer)` repeat (a coarse "max layer" number, not a per-layer
slider) and is gated behind an explicit "Render 3D" button.

**No existing test coverage catches this** — `test_sliced_view_render_modes.py`,
`test_gcode_3d_render_modes.py`, `test_sliced_view_transition_stats.py` all
monkeypatch/bypass the loader functions rather than exercising the cache; this is
a real gap, not a caught-and-ignored regression.

**Fix**: thread a `(mtime_ns, size)` DB-freshness stamp (reuse `gcode_3d.py`'s
existing `_db_stamp()` helper, promote it to a shared module e.g.
`visualization_data.py` or a small `db_utils.py`) into the cache key of every
`lru_cache`-decorated loader in both `visualization_data.py` and
`gcode_3d_data.py`. Simplest form: add `stamp: tuple` as an explicit parameter to
each function and have every call site pass `_db_stamp(db_path)` — `lru_cache`
then naturally invalidates on re-slice since the key changes, no manual cache
clearing needed. Add a regression test that writes two different DB states to the
same path/run_id/layer and asserts the loader returns the second state (mirroring
the reproduction already done during investigation).

**Files**: `cff_slicer/cff_slicer/ui/visualization_data.py`,
`cff_slicer/cff_slicer/ui/gcode_3d_data.py` (or wherever `gcode_3d_data.py`
actually lives under `ui/` — confirm exact path when implementing),
new/extended tests in `tests/test_sliced_view_*.py` / `test_gcode_3d_*.py`.

---

## 4. CFF line width discrepancy in the G-code viewer (Effort: medium)

**Root cause, confirmed by reading both sides of the protocol**:
- PrusaSlicer's `GCodeProcessor::process_tags()` parses a `;WIDTH:<value>` comment
  into `m_forced_width` (`GCodeProcessor.cpp:1980-1985`), which then overrides the
  auto-computed width for **every subsequent extrusion move** until a *new*
  `;WIDTH:` tag appears (`m_forced_width > 0.0f` check at `GCodeProcessor.cpp:2738-2740`
  — there is no per-move reset; it's sticky by design, meant for producers that emit
  a new tag whenever the width actually changes).
- `cff_slicer`'s G-code exporter (`translator.py`) emits `;WIDTH:{width_here:.2f}`
  **exactly once, only right after a tool change** (`translator.py:567-572`) — never
  again for the rest of that tool's extrusion span, even though individual moves
  carry their own `move.line_width_mm` per row (`gcode_helpers.py:23,61`) which can
  and does vary within a single tool span (confirmed by the existence of
  `test_adjustable_wall_width.py`, `test_line_width_split.py`, `test_cff_line_width_mode.py`,
  `test_cff_rounded_meander_no_jog.py` — all exercise per-move width variation
  within CFF perimeters/infill).
- Net effect: the G-code viewer displays every CFF line in a tool-change span at
  the width of the *first* move after that tool change, regardless of what the
  actual per-move width was for the rest of the span. If that first move happens
  to be a narrower transition/anchor segment while the bulk of the block is wider
  (a plausible and likely-common ordering given anchors/transitions are frequently
  emitted right after a jog/tool-change), the viewer under-represents the true
  width for most of the block — matching the reported "should be wider" complaint.
  This is a **visualization-accuracy bug, not a G-code correctness bug**: the
  actual extrusion (E value, computed in `_extrusion_delta()`,
  `translator.py:290-297`, from the correct per-move `move.line_width_mm` or its
  fallback) already uses the right width — only the `;WIDTH:` comment feeding the
  viewer is stale.

**Fix**: emit `;WIDTH:{width:.2f}` whenever the *effective* line width for the
upcoming move differs from the last-emitted value — not only at tool changes.
Track `last_emitted_width` alongside the existing `prev_feature_type` tracking
(`translator.py:552,573` initialize/reset points), and check it right before the
existing `;TYPE:` emission block (`translator.py:620-624`), computing the width
the same way `width_here`/`_extrusion_delta()` already do
(`move.line_width_mm if not None else _fallback_line_width(cfg, move)`) so the
comment and the actual extruded width never diverge. Reset `last_emitted_width`
at the same points `prev_feature_type` is reset (layer change, tool change) so a
tag is always re-emitted after those transitions too, matching today's behavior
in the cases it already handles correctly.

**Verification**: cff_slicer already has fixture-based tests that specifically
exercise variable-width CFF geometry (`test_line_width_split.py`,
`test_adjustable_wall_width.py`, `test_cff_line_width_mode.py`) — extend one of
these (or add a new `test_prusa_export_width_tags.py`) to assert the number of
`;WIDTH:` comments emitted for a known variable-width fixture matches the number
of distinct widths actually present in the move list, not just 1-per-tool-change.
Also re-run PrusaSlicer's own `orionam_tests` (`tests/orionam`, see
`REBASE_296_PROGRESS.md`/`CFF_REMOVAL_REBASE_PLAN.md` for the invocation) since
this changes G-code text output — expect fixture diffs (more `;WIDTH:` lines),
regenerate and review a couple of diff chunks per this repo's established
convention (see feedback memory on rebase fixture handling) rather than
rubber-stamping.

**Files**: `cff_slicer/cff_slicer/prusa_flavor/translator.py`. Ties into item 1's
`CFFPerimeter` bounding-box fix — do both in the same pass since they're both
"the CFF viewer isn't showing quite the right picture" fixes touching adjacent code.

---

## 5. Reshuffled options: embed-mode audit + "options with no effect" warning log (Effort: medium–large)

Two related review items (hiding Prusa-duplicated options from the Orion tab, and
warning about PrusaSlicer options the external slicer silently ignores) turned out
to share one investigation, since both hinge on the same question: *which
PrusaSlicer option maps to which cff_slicer option, if any.* Full audit performed
against **current** code (not the original `CFF_ORION_TAB_PLAN.md` categorization,
which predates the native-CFF-options removal and the 2.9.6 rebase).

### 5a. What's still correct (no action needed)

Every cff_slicer option currently hidden in embed mode that has a genuine,
still-working Prusa analog remains correctly hidden — the 3MF-embedded-config
import path (`cff_slicer/importers/three_mf.py`'s `apply_imported_settings()`,
`DIRECT_SETTING_MAPPINGS` at `three_mf.py:481-532`) still round-trips all of:
layer height, perimeters, top/bottom solid layers, extrusion width, infill
density/pattern/angle, skirt/brim, support enable + interface layers + contact
distance + spacing, perimeter/infill/travel speed, filament diameter, extrusion
multiplier, temperatures, chamber temp, bed shape, nozzle diameters (polymer +
CFF), start/end/before-layer/toolchange G-code. No PrusaSlicer option that
survived the 2.9.6 rebase and native-CFF removal broke this mapping.

### 5b. Real gap: CFF speeds are hidden with no analog on either side (fix — small)

`cff_slicer/ui/pages/print_settings_machine_section.py:692-717` hides
`cff_perim_speed`/`cff_infill_speed`/`cff_travel_speed` inside the same
`if not embed:` block as genuinely Prusa-duplicated fields (poly speeds). But
their supposed Prusa analogs (`cff_perimeter_speed` etc.) were **removed** from
PrusaSlicer entirely during the CFF-removal rebase (`CFF_REMOVAL_REBASE_PLAN.md:121-124`).
Result: these three settings are currently unreachable from either app — a real,
user-visible functional gap (not cosmetic), and the first thing to fix here since
it's the one true "both sides gone" case. **Fix**: move these three fields out of
the `if not embed:` block, always shown (same treatment already given to
`cff_line_width`/`cff_line_width_mode_choice` a few lines above at
`print_settings_machine_section.py:294-310`, which is the existing precedent for
"CFF-flavored field living inside an otherwise-Prusa-duplicated section").

### 5c. Over-broad `if not embed:` blocks hiding CFF-only fields (fix — medium)

The largest class of drift: several `if not embed:` blocks bundle a few genuinely
Prusa-duplicated fields together with CFF-only fields that have never had a Prusa
equivalent, hiding both. Effect is identical to 5b (settings become unreachable
in embed mode) even though these were never broken by the rebase — pre-existing
scoping mistakes surfaced by this audit. Split each block so only the
genuinely-duplicated fields stay gated:

| Block | File:lines | CFF-only fields wrongly bundled in |
|---|---|---|
| "Layers & perimeters" | `print_settings_machine_section.py:163-259` | Adjustable-wall-width preview (5 fields, :208-259) — a cff_slicer-only geometry-preview feature |
| "Supports" | `print_settings_machine_section.py:363-663` | ~25 of ~30 fields are cff_slicer-engine-internal knobs Prusa's support generator has no concept of (`support_angle`, `support_min_area`, `support_xy_margin`, `support_demand_min_area`, `support_contact_overlap`, `support_bed_connected_only`, `support_body_merge_gap`, `support_bed_connection_margin`, `support_density_pct`, `support_line_angle`, `support_perims`, `support_area_buffer`, most `support_iface_*`) — only `support_material`/`support_material_interface_layers`/`support_material_contact_distance`/`support_material_xy_spacing`/`support_material_spacing` truly map |
| "Machine limits" | `printer_settings.py:436-484` | `cff_accel_print`/`cff_accel_travel`/`cff_jerk` — Prusa has no per-material accel/jerk split |
| "Fan control" | `printer_settings.py:571-631` | `fan_cff` (Prusa has no per-role fan speed at all; arguably the whole per-role fan model, not just the CFF entry, has no Prusa analog — worth a closer look during implementation rather than assuming only `fan_cff` needs unhiding) |
| Filament "Polymer material" | `filament_settings.py:33-159` | `poly_name`/`poly_density`/`poly_tg`/`poly_melt` — Prusa's filament preset has no name/density/glass-transition/melt-temp fields |
| Printer "Custom G-code" | `printer_settings.py:642-694` | `after_tool_gcode` — Prusa's `toolchange_gcode` is one unified script, no distinct "after tool change" hook exists to map to |

**Ambiguous, flag but don't silently override**: `filament_settings.py:198-215`
hides CFF fiber diameter/flow multiplier despite arguably having no Prusa
equivalent — already flagged as a deliberate, conservative literal-reading call in
`CFF_ORION_TAB_PLAN.md`'s Phase 2 section. Revisit only if the user wants it
changed; not a rebase-drift bug, a standing design call.

### 5d. Dead import-mapping entries (cleanup — trivial, do alongside 5c)

`three_mf.py:512-518`'s `DIRECT_SETTING_MAPPINGS` still lists `cff_infill`,
`cff_perimeters`, `cff_extruder`, `cff_infill_speed`, `cff_perimeter_speed`,
`cff_infill_extrusion_width`, `cff_perimeter_extrusion_width` — PrusaSlicer never
writes these keys into a 3MF anymore (removed in the rebase), so these entries can
never fire. Harmless but misleading to a future reader; delete them in the same
pass as 5c.

### 5e. "Options with no effect" verbose-log feature (medium, new logic)

PrusaSlicer options that are set in the UI/3MF but **never consumed** by
`apply_imported_settings()` at all — not a rebase regression, these were never
wired up, but exactly what this review item asks to surface: retraction
(`retract_length`/`retract_speed`/`retract_before_travel`), all acceleration/jerk
options (`default_acceleration`, `perimeter_acceleration`, `infill_acceleration`,
`travel_acceleration`, `machine_max_jerk_*`, `machine_max_acceleration_*`),
`use_relative_e_distances`, the whole fan-speed family (`min_fan_speed`,
`max_fan_speed`, `bridge_fan_speed`, `disable_fan_first_layers`,
`fan_below_layer_time`), `support_material_threshold`/`support_material_angle`/
`support_material_buildplate_only` (semantic analogs exist in cff_slicer's own UI
but aren't fed by the importer), `layer_gcode` ("after layer change" — real
analog exists in cff_slicer, just not import-wired), `max_print_height`.

**Design**: build a static list (or derive it at build/runtime by diffing
`PrintConfigDef`'s full FFF key set against `DIRECT_SETTING_MAPPINGS`'s key set —
prefer this over a hand-maintained list so it can't silently drift out of sync
again) of "PrusaSlicer keys with no cff_slicer consumer." When
`run_cff_external_slicer()` runs, log (via item 2's new verbose-mode plumbing,
`BOOST_LOG_TRIVIAL(warning)` or `debug` — pick one consistent with item 2's
chosen level) which of those keys the user has actually set to a non-default
value in the current print config, so the message is only noisy about options
the user actually touched, not every unmapped key unconditionally. Since the
"ground truth" list (`DIRECT_SETTING_MAPPINGS`) lives in the Python repo but the
config values live in the C++ repo, either (a) hardcode the known-unmapped-key
list in `CffExternalSlicer.cpp` (simplest, drifts if `three_mf.py` changes without
a matching C++ update — acceptable given how rarely this mapping changes), or (b)
have `cli.py` itself report back (e.g. one more `STEP`/new prefix on stdout) which
config keys it received but didn't map, letting PrusaSlicer just relay whatever
cff_slicer says — more robust to drift, more plumbing. Recommend (a) for a first
pass given the low churn rate of this mapping; note (b) as the more maintenance-proof
follow-up if the list turns out to drift often in practice.

**Files**: `cff_slicer/cff_slicer/ui/pages/print_settings_machine_section.py`,
`printer_settings.py`, `filament_settings.py`, `cff_slicer/importers/three_mf.py`
(5b-5d); `src/libslic3r/GCode/CffExternalSlicer.cpp` (5e, depends on item 2 landing
first for the logging hook to attach to).

---

## 6. "Slice now" should re-enable on Orion-tab config changes (Effort: medium–large, new mechanism) — DONE (superseded, see 8i)

**Implemented first as option 2 below (poll-based), then replaced by option 1 (JS bridge) --
see item 8i for why and what shipped.** The poll turned out to be the root cause of a
multi-session "gcode sometimes doesn't show / needs a second slice" bug (item 8h/8i): it
couldn't distinguish a deliberate Orion-tab Save from `cff_slicer`'s own 3MF-import flow
touching the same settings files as a side effect. Kept the analysis below for the historical
record of why option 2 was picked first; it no longer reflects the current implementation.

**Current mechanism, confirmed**: PrusaSlicer's dirty-tracking is not a simple
flag — it's the return value of `Print::apply()`
(`src/libslic3r/PrintApply.cpp:1166`, declared `PrintBase.hpp:427-436`) diffing
PrusaSlicer's own `DynamicPrintConfig`, reached via `Plater::on_config_change()`
(`Plater.cpp:7008`) → `schedule_background_process()` (`Plater.cpp:2267-2274`,
a one-shot 100ms timer) → `update_background_process()` (`Plater.cpp:2419-2659`)
→ `show_action_buttons(true)`/`sidebar->show_reslice(...)` (`Plater.cpp:2647-2654,4154,4178`)
which is what actually re-enables the "Slice now" button. Orion-tab settings are
**entirely outside this system** — they live in cff_slicer's own
`st.session_state` and, on explicit Save, get written to
`cff_slicer/settings/{print,filament,printer}.json`
(`cff_slicer/config/exporter.py:8-14`, called from each settings page's Save
button handler — confirmed writes are **save-triggered, not per-keystroke**:
`print_settings_sections.py:119,318`, `filament_settings.py:318-319`,
`printer_settings.py:774-775`). So a change inside the Orion tab currently has
zero path back into PrusaSlicer's dirty-tracking. (This is also where
`run_cff_external_slicer()`'s fixed `output/runs/prusa/slicing.sqlite` output
path — relevant to item 3 above — is confirmed to always be reused across
re-slices, per `CFF_ORION_TAB_PLAN.md` decision 5.)

**Two viable mechanisms investigated, recommend the second**:

1. **JS↔native bridge (event-driven, more precise, more new work)**: a
   `wxWebView` script-message-handler bridge already exists and is already wired
   for the Orion tab specifically — `OrionWebViewPanel` registers an
   `"ExternalApp"` handler (`WebViewPanel.cpp:1839-1859`), `AddScriptMessageHandler`
   is confirmed supported by the backend in use (`WebView.cpp:52`), and
   `wxEVT_WEBVIEW_SCRIPT_MESSAGE_RECEIVED` is bound
   (`WebViewPanel.cpp:196,1844-1849`) — currently only handling one message type
   (`"reloadHomePage"`). The gap is entirely on the Streamlit side: **zero**
   `postMessage`/`window.parent` JS exists anywhere in cff_slicer today; Streamlit
   is server-rendered Python, so firing `window.ExternalApp.postMessage(...)` on a
   setting change would need a custom component or an injected
   `st.components.v1.html()` `<script>` snippet on every settings-changing rerun —
   genuinely new Python-side work, not just a C++ handler addition.
2. **Poll-based mtime watch (coarser, far less new work) — recommended**: the
   three settings JSON files are written only at deliberate Save-button clicks
   (confirmed above), which is actually a *clean, discrete* signal — not noisy
   per-keystroke churn. A small new `wxTimer` (no existing file-watch
   infrastructure in `CffStreamlitServer.hpp`/`.cpp` — this would be new but
   small) polling `stat()` on `cff_slicer_repo_path` + `/settings/{print,filament,printer}.json`,
   comparing against last-seen mtimes, and calling the existing
   `Plater::schedule_background_process()` (or directly `show_action_buttons(true)`)
   on a change. Requires **zero changes to cff_slicer** and reuses PrusaSlicer's
   existing re-slice-trigger path exactly as a native config change would.

**Recommendation**: build the poll-based version first — it's self-contained on
the C++ side, needs no Python changes, and fires at exactly the moments that
matter (explicit Orion-tab saves). Revisit the JS-bridge approach only if
poll-interval latency (propose 1-2s, cheap enough not to matter) turns out to be
a real UX problem in practice — the plumbing for it already exists on the
PrusaSlicer side if that day comes, only the Streamlit-side emitter would need
building.

**Design details to settle during implementation**: where the timer lives
(`Plater` itself, or a small new class mirroring `CffStreamlitServer`'s
lifecycle-ownership pattern); what happens if `cff_slicer_repo_path`/the settings
files don't exist yet (first run, no Orion save ever made — must not spuriously
fire); whether to compare all three files' mtimes or just detect "any changed"
(simpler, sufficient — no need to know *which* setting changed, only *that*
something did).

**Files**: new/extended code near `src/slic3r/GUI/CffStreamlitServer.hpp`/`.cpp`
(timer + mtime tracking), a small hook into `src/slic3r/GUI/Plater.cpp`'s existing
`schedule_background_process()`/`show_action_buttons()` path.

---

## 7. Misleading temporary G-code preview after "Slice now" — mitigate the display (Effort: hard) — DONE

**Implemented.** Turned out simpler than the "hard" rating implied once traced
through: `DynamicPrintConfig::normalize_fdm()` (`PrintConfig.cpp:5532-5540`) already
forces `complete_objects` on unconditionally for every FFF print in this fork ("there
is currently no supported way to disable this"), and `GCode.cpp`'s `complete_objects`
loop always calls `run_cff_external_slicer()` for every object with no per-object
gate — meaning **every** FFF print in this fork goes through the external CFF path,
so the "pregcode preview" branch in `Preview::load_print_as_fff()`
(`src/slic3r/GUI/GUI_Preview.cpp`, was lines ~944-988) was unconditionally wrong,
not just wrong sometimes: it always rendered `Print::process()`'s own throwaway
perimeters/infill/supports before the real (external) G-code was ready. No new
"is a CFF slice in flight" detection needed — the existing `gcode_preview_data_valid`
check (`!active_gcode_result()->moves.empty()`) already answers "is the real G-code
ready yet", so the fix folds that into the *existing* `!has_layers` early-return
(same "shells only, hide sliders" treatment already used before any layers exist),
and deletes the now-always-false `is_pregcode_preview` branch and its `load_preview()`
call entirely. Net: no new state, no new UI, one function shrunk.

**Verified with a real GUI run** (Xvfb `:77`, not the user's live `:0` session):
launched the freshly-built `prusa-slicer`, loaded `tests/orionam/stl/benchy.3mf`,
clicked Slice Now, switched to the Preview tab while the status bar still showed
"...rating G-code." (i.e. mid-CFF-subprocess, confirmed via `ps` showing
`python -m cff_slicer.cli` at 400%+ CPU) — Preview showed a plain grey shell outline,
no toolpath colors, for the full ~90s the external process ran. Once it finished, the
Preview correctly swapped to the real toolpaths, with the legend showing "CFF
perimeter"/"CFF infill" as distinct entries (also incidentally re-confirms item 1's
fix is working end-to-end). Screenshots taken during and after; test process and its
spawned Streamlit child cleaned up afterward.

**Files touched**: `src/slic3r/GUI/GUI_Preview.cpp` only.

**Root cause, already diagnosed in a prior session** (see `CFF_ORION_TAB_PLAN.md`'s
2026-07-08 session log, "Observation, not a bug, out of scope for this plan" entry
— re-scoping it into an actual fix is exactly what this item asks for). For a
large model: the status bar shows PrusaSlicer's own native progress messages
("Generating infill" etc.), and the preview briefly shows PrusaSlicer's own
**real, but ultimately discarded** toolpaths, before swapping to cff_slicer's
actual output once the external call returns. This happens because
`GCode.cpp`'s sequential (`complete_objects`) export loop only replaces the final
**G-code text emission** step with `run_cff_external_slicer()`'s output
(`file.writeln(run_cff_external_slicer(print, object))`, around
`GCode.cpp:1354`) — but `Print::process()` (perimeters, infill, supports — the
actual geometry engine, and the stage that produces both the misleading status
messages and the preview's toolpath data) still runs **in full, upstream of that
point**, and its output is simply thrown away when the external G-code gets
spliced in instead. (Item 8 below covers actually eliminating that wasted
computation — deliberately kept as a separate, harder item; this item only covers
fixing what the user *sees*.)

**Why the native pipeline still runs at all**: `GCode.cpp`'s tool-ordering setup
(`_do_export`, ~line 1163) throws `"No extrusions were generated for objects"` if
`ToolOrdering` finds no extruder usage across the print — for an object with
trivial/absent native perimeters, that throw fires *before* the per-object loop
ever reaches the external-G-code splice point. The native pipeline was
deliberately left running (wastefully) specifically to keep `ToolOrdering` fed
with real data and avoid this throw — a scoping decision from the original PoC
plan, not an oversight.

**Fix (display-only, doesn't touch the wasted computation)**: suppress/relabel
the preview during the CFF path instead of showing the soon-to-be-discarded
native toolpaths. E.g. detect (via the existing progress-callback plumbing,
`PrintBase::set_status()`) that a CFF external-slice is in flight and have the
GUI show a neutral "Slicing via external CFF tool..." placeholder/spinner in the
preview pane instead of rendering `Print::process()`'s throwaway geometry. Lower
risk since it doesn't touch the `ToolOrdering`/`Print::process()` call graph at
all — purely a GUI-preview-gating change, likely in
`src/slic3r/GUI/Plater.cpp`/`GUI_Preview.cpp` around wherever the preview
currently decides what data to render mid-slice (exact hook point needs
confirming at implementation time — find where the preview currently pulls
toolpath data during an in-progress background slice).

**Recommendation**: do this item on its own, without item 8. It fixes the
*reported* problem (a misleading UI) directly and safely; item 8 is a separate,
materially larger and riskier change that deserves its own explicit go-ahead, not
something to fold in here silently.

**Files**: likely `src/slic3r/GUI/Plater.cpp` and/or `src/slic3r/GUI/GUI_Preview.cpp`.

---

## 8. Eliminate the wasted native computation behind the CFF splice (Effort: hardest, architecturally sensitive) — DONE (pivoted design)

**Implemented, but not as originally sketched.** The design pass this item called for
surfaced two findings that changed the approach before any code was written:

1. **"First-layer-only" is a much bigger, riskier change than it first looked.**
   `ToolOrdering` isn't the only consumer of `Print::process()`'s real per-layer geometry:
   `Print::_make_skirt()`/`make_brim()` and `finalize_first_layer_convex_hull()` derive the
   object's footprint from real first-layer extrusion data, and
   `ConflictChecker::find_inter_of_lines_in_diff_objs()` (sequential-print collision
   detection, relevant once a wipe tower + multiple objects are involved) walks *every*
   layer's real extrusion paths. Deeper still, `make_perimeters()`/`infill()` themselves
   have real inter-layer dependencies (extra-perimeters comparison against layer+1,
   `bridge_over_infill()`/`combine_infill()` merging data across several adjacent layers,
   overhang calculation looking at the layer below) — restricting real computation to a
   sparse first+last-layer subset would mean rewriting the internals of several
   tightly-coupled algorithms to tolerate gaps, not just narrowing a loop range.
2. **The two computations have no actual data dependency.** `run_cff_external_slicer()`
   (`CffExternalSlicer.cpp:154-168`) only reads `print.config()`, `print.full_print_config()`,
   and `print.model()` (the raw mesh) — never anything `make_perimeters()`/`infill()`/
   `generate_support_material()` produce. They only run sequentially today because of code
   structure (`Print::process()` runs first, `GCode.cpp`'s export loop runs after), not
   because either one needs the other's output.

Given (1), pursuing "skip the native pipeline" (in any form, including full removal, which
would additionally require substitute data sources for all four consumers above) was
confirmed to be the larger, riskier redesign the plan's original effort rating already
warned about. Given (2), a much smaller and strictly safer lever was available instead:
**run the two computations concurrently rather than sequentially.** This doesn't reduce
total CPU work, but for large models should cut wall-clock slicing time substantially (the
two overlap instead of running back-to-back) — the actual user-facing complaint — without
touching one line of the native pipeline's internals.

**What shipped**: `CffExternalSlicingJobs` (new class in `CffExternalSlicer.hpp`/`.cpp`)
starts `run_cff_external_slicer()` for every object in a `std::async` as the very first
thing `Print::process()` does (`Print.cpp`, gated on `config().complete_objects`, which is
always on in this fork), storing each as a `std::shared_future<std::string>`. `GCode.cpp`'s
splice point (`GCode.cpp:1351`, was `file.writeln(run_cff_external_slicer(print, object))`)
now calls the new `Print::cff_external_slicer_result(object)`, which waits on/returns the
already-in-flight (by then likely already-finished) result instead of launching fresh — with
a synchronous fallback if no job was pre-started for that object. Cancellation, progress
reporting, and error propagation are unchanged: each job's own existing cancel-watcher/
progress-parser machinery (`CffExternalSlicer.cpp`) is untouched, just started earlier.

**Verified with a real GUI run** (Xvfb `:77`): rebuilt, launched PrusaSlicer, loaded
`benchy.3mf`, clicked Slice Now, and confirmed via `ps` that the `cff_slicer.cli` subprocess
was already running within ~100ms of the click (concurrently with the native pipeline, not
after it) across two separate runs. The resulting sliced output (feature-type legend,
per-role time/percentage breakdown) was byte-for-byte identical to the pre-change baseline
across three separate slices — no correctness regression, no crashes, no "No extrusions were
generated" errors.

**Files touched**: `src/libslic3r/GCode/CffExternalSlicer.hpp`/`.cpp` (new
`CffExternalSlicingJobs` class), `src/libslic3r/Print.hpp`/`.cpp` (start the jobs at the top
of `process()`, new `cff_external_slicer_result()` accessor), `src/libslic3r/GCode.cpp`
(splice point now calls the accessor instead of `run_cff_external_slicer()` directly).

### 8b. Follow-up bug the concurrency fix exposed: progress bar races and freezes — DONE

**Reported by the user after living with 8's fix**: the progress bar/status text jumps
straight to 90% "Generating G-code.", then appears to fly through the external slicer's own
progress very quickly at the end. Re-investigated rather than guessed:

- `cff_slicer` already reports fine-grained, real per-layer progress throughout its run
  (`slicing_runner_impl.py`'s `_emit_progress`/`_emit_step`, e.g. "Step 3/5 Layer planning |
  102/320 done") — it was never the coarse side of this problem.
- `NotificationManager::SlicingProgressNotification::set_progress_state()`
  (`NotificationManager.cpp:1796-1798`) silently **rejects any percentage update lower than
  the last one shown** — a reasonable anti-regression guard for a single progress source, but
  fatal once two independent ones share the channel: item 8 made the native pipeline (0-90%)
  and `cff_slicer`'s own protocol (0-100%, via the *same* `print.set_status()`) run
  concurrently, so the moment native's climb reaches 90% first (which it does — it's much
  faster than the external process), *every* one of `cff_slicer`'s own updates below 90% gets
  silently dropped until its own progress happens to climb past 90% too — which, since that's
  only the last ~10% of its range, is exactly the "flies through the custom slicer's progress"
  symptom. Confirmed empirically: captured the status-bar region every second through a full
  slice before the fix — it was byte-identical (frozen) for the entire ~2-minute run.
- **Fix**: native per-stage progress (perimeters/infill/supports/skirt-brim/G-code export —
  `PrintObject.cpp`'s and `Print.cpp`'s `set_status()` calls) is no longer user-meaningful once
  every object goes through `cff_slicer` instead (same standing fact item 8 already relies on).
  Added `Print::set_native_status()` (`Print.hpp`), a thin wrapper that no-ops when
  `complete_objects` is on (always, in this fork) instead of calling `set_status()`; swapped
  all 8 native call sites in `PrintObject.cpp`/`Print.cpp` to call it instead. `cff_slicer`'s
  own `print.set_status()` calls (`CffExternalSlicer.cpp`) are untouched and now drive the bar
  exclusively.
- **Verified live**: captured the status-bar region every second through a full slice after
  the fix — showed continuously advancing, real per-layer text ("102/320 done" → "253/320
  done" → completion) for the entire run instead of a frozen 90% followed by a rushed finish.
  Final sliced output (legend/timing breakdown) unchanged from every prior run — no
  correctness regression.

**Files touched**: `src/libslic3r/Print.hpp` (`set_native_status()`), `src/libslic3r/Print.cpp`
(3 call sites), `src/libslic3r/PrintObject.cpp` (7 call sites). A follow-up pass (8c) found one
more native call site this list missed.

### 8c. Follow-up: simplify the now-dominant `cff_slicer` progress text — DONE

With 8b fixed, `cff_slicer`'s own progress became the only thing on the status bar — and its
"Step 3/5 Layer planning" message could grow long enough (up to 6 concurrent-worker names each
with a count, e.g. `| active: Regions x2, CFF perimeters/transitions x3, ...`) to wrap to 2
lines, with the wrap point itself shifting as workers started/stopped. Per user request,
simplified to just the layer-count fraction (`102/320 done`), always one line, and dropped the
`"CFF slicer: "` prefix `CffExternalSlicer.cpp` added in front of every message (including its
own two directly-set ones, now plain `"Starting"`/`"Done"`).

Also found, while testing this, one more native `set_status()` call this plan's 8b pass missed:
`PrintObject::slice()`'s `"Processing triangulated mesh"` in `PrintObjectSlice.cpp:532` (called
from `make_perimeters()`, before the "Generating perimeters" call 8b already covered) — routed
through `set_native_status()` too, same as the other 10.

On the `cff_slicer` side, the per-layer "active worker" tracking (`SliceRunRuntime.
set_parallel_stage()`/`snapshot_parallel_stage_counts()`/`parallel_stage_by_layer`/
`parallel_stage_counts`/`parallel_stage_lock`) existed only to feed the now-removed display
tail, so it was dead weight once `format_parallel_status()` stopped reading it — removed
entirely rather than left as unused plumbing. The *separate* per-stage timing mechanism used
for diagnostics (`parallel_stage_totals_s`, feeding `timing_cb`) is untouched, it's unrelated.
Updated `tests/test_slicing_progress_steps.py` (dropped its now-invalid assertion on the
removed detail); full `cff_slicer` test file plus the two touched modules' related tests still
pass.

**Verified live**: captured the status-bar region through a full slice after this change —
"Step 3/5 Layer planning | N/320 done." on one line throughout, no "CFF slicer:" prefix, no
wrapping. Final sliced output unchanged.

**Files touched**: PrusaSlicer — `src/libslic3r/GCode/CffExternalSlicer.cpp` (prefix removed),
`src/libslic3r/PrintObjectSlice.cpp` (missed call site). cff_slicer —
`cff_slicer/slicing_runner_support.py`, `cff_slicer/slicing_runner_impl.py` (dead
active-worker-tracking removed), `tests/test_slicing_progress_steps.py`.

### 8d. Follow-up: put the fixed counters before the variable stage name — DONE

Per user feedback on 8c's result: even with the "active worker" tail gone, the format was
still `Step {n}/5 {stage name} | {detail with counters}` — the stage name (a different length
each time: "Mesh", "Sections", "Layer planning", "Clipping", "DB write") sits *before* the
counters a viewer is actually tracking, so the counters shift horizontally every time the stage
changes. Reordered `SliceRunRuntime.stage_msg()` (`slicing_runner_support.py`) to
`Step {n}/5 | [{detail} | ]{stage name}` — the counters now always start right after a
constant-width `Step n/5 | ` prefix, with the variable-length stage name pushed to the end
where its length no longer disturbs anything before it.

Updated the one other place that builds one of these strings directly rather than through
`stage_msg()` (`slice_execution.py`'s hardcoded `"Verifying CFF transitions"` message), and
`_normalize_slice_step_label()` (`ui/pages/part_placement.py`, used by the part-placement
timing-breakdown view to recover a bare stage name from a step message for display/aggregation)
to parse the new layout — it now takes the *last* `|`-separated segment as the stage name when
the message doesn't match the older `Step n/5 STAGE_NAME[...]` shape, so it keeps parsing both
old (already-recorded) and new messages correctly. Added new-format cases to
`test_part_placement_timing_breakdown.py` alongside the pre-existing old-format ones (kept, to
verify old recorded runs still parse); updated `test_slicing_progress_steps.py`'s assertions to
match.

**Verified live**: status bar showed `Step 3/5 | 16/320 done | Layer planning.` — counters in
the same place regardless of which stage's name follows them. Final sliced output unchanged.

**Files touched**: cff_slicer — `cff_slicer/slicing_runner_support.py` (`stage_msg()`),
`cff_slicer/slice_execution.py` (one hardcoded message), `cff_slicer/ui/pages/part_placement.py`
(`_normalize_slice_step_label()`), `tests/test_slicing_progress_steps.py`,
`tests/test_part_placement_timing_breakdown.py`.

### 8e. Follow-up: fixed-width counters, no "L" prefix, drop "done" — DONE

Per user feedback on 8d's result: why is the counter sometimes prefixed with `L` and sometimes
not, and could the fraction be zero/space-padded to a constant width (`  1/320`, ` 16/320`) with
"done" dropped as redundant. Root cause of the `L` inconsistency: stage 3 ("Layer planning")
only ever showed one fraction so needed no disambiguating letter, while stage 5 ("DB write")
showed *two* fractions on one line (which layer, and how many moves written so far within it)
and used `L` to tell them apart — that need then leaked into stage 4 ("Clipping") for no reason,
even though it only ever has one fraction too.

Added `SliceRunRuntime.counted_stage_msg()` (`slicing_runner_support.py`): pads the numerator to
`len(str(total))` characters and reuses `stage_msg()`. All three per-layer stages now share the
exact same shape — `Step 3/5 |  16/320 | Layer planning`, `Step 4/5 | 215/320 | Clipping`,
`Step 5/5 | 215/320 | DB write` — since stage 3's `completed_plans/total_plan_count` and stage
4/5's `layer_index+1/total_layers` were confirmed to be the same underlying count (one plan per
layer). Resolved the two-fractions-on-one-line case by dropping DB write's per-move sub-count
entirely (per-layer progress is what matters for a status bar; per-move-within-a-layer was finer
detail than needed) — `_emit_db_step()` in `slicing_runner_impl.py` is now argument-free instead
of taking a `detail` string, in both the parallel and the sequential-fallback code paths
(`_run_slice_impl` has two near-duplicate per-layer implementations, gated on
`parallel_planning_enabled`; both needed the same treatment).

The sequential path's `_emit_layer_step(substep)` had the same dual role stage 5 did: most call
sites just named a routine sub-phase ("Regions", "Supports", "Polymer", ...) now dropped for the
same reason as 8c's parallel-path "active: ..." tail, but two call sites passed a real one-off
warning sentence ("Thin cross-section skipped...", "CFF skipped (insufficient room...)...") that
had to keep being shown. Split it: `_emit_layer_step()` (no argument, routine progress) and a new
`_emit_layer_notice(message)` (keeps the count prefix, puts the warning text where the stage name
normally goes) for the two warnings.

**Verified live**: status bar showed `Step 3/5 |  14/320 | Layer planning.` then
`Step 3/5 |  16/320 | Layer planning.` — no `L`, no "done", numerator right-aligned to `total`'s
width, position stable as the count climbed. Full non-`orionam` `cff_slicer` test suite run
(533 passed, same 9 pre-existing unrelated failures confirmed via `git stash` against `HEAD`).
Final sliced output unchanged.

**Files touched**: cff_slicer — `cff_slicer/slicing_runner_support.py` (`counted_stage_msg()`),
`cff_slicer/slicing_runner_impl.py` (`_emit_db_step()`/`_emit_clipping_step()`/
`_emit_layer_step()`/new `_emit_layer_notice()`, both code paths),
`tests/test_part_placement_timing_breakdown.py` (new-format cases added alongside the old ones).

### 8f. Follow-up: counter before "Step n/total" — DONE

Per user request: put the layer counter *first*, then `Step n/total`, then the stage name —
`stage_msg()` (`slicing_runner_support.py`) reordered from `Step 3/5 |  16/320 | Layer planning`
(8e) to ` 16/320 | Step 3/5 | Layer planning`. Purely a mechanical reorder, no other change to
spacing/padding/wording. Updated `_normalize_slice_step_label()` (`ui/pages/part_placement.py`)
to recognize this new shape too (a `|`-segment matching exactly `Step \d+/\d+` now signals
"current format, take the last segment as the stage name") — added alongside the older
recognized shapes rather than replacing them, so already-recorded runs in any prior format still
parse. Fixed the one test assertion this reorder broke (`test_slicing_progress_steps.py`); added
new-format cases to `test_part_placement_timing_breakdown.py`.

**Files touched**: cff_slicer — `cff_slicer/slicing_runner_support.py` (`stage_msg()`),
`cff_slicer/ui/pages/part_placement.py` (`_normalize_slice_step_label()`),
`tests/test_slicing_progress_steps.py`, `tests/test_part_placement_timing_breakdown.py`.

### 8g. Real bug found and fixed: reslicing restarted the CFF subprocess from scratch every time — DONE

While investigating a related report (Preview stuck showing shells after slicing finished for a
larger project, until switching to the 3D editor tab and back — which itself triggered a visible
reslice), found a genuine defect in item 8's own concurrency mechanism, independent of whether
that exact symptom was reproduced: `Print::process()`'s call to
`m_cff_external_slicing_jobs.start_all(*this)` (added by item 8, `Print.cpp`) had no gate at all
— unlike every other stage in `process()`, which checks `set_started()`/`is_step_done()` before
redoing work. `Plater`'s Preview-tab-entry code calls `reslice()` unconditionally whenever
`is_sliceable()` holds (which is true even for an already-`finished` print — confirmed by reading
`is_sliceable()` in `MultipleBeds.cpp`, it only excludes `empty`/`invalid`/`outside`), and
`BackgroundSlicingProcess::process_fff()` always calls `Print::process()` then
`Print::export_gcode()` unconditionally too. So *any* incidental reslice trigger (a tab switch,
not just a real config change) restarted the entire external-slicer subprocess from scratch,
discarding whatever it had already produced — for a large/slow model this is a long, wasted
re-run, and while it's in flight `gcode_preview_data_valid` is genuinely false again, so item 7's
fix correctly (if confusingly, from the user's perspective) shows shells until it finishes.

**Fix**: gate the call on `! this->is_step_done(psGCodeExport)` (`Print.cpp`), mirroring how
`psWipeTower`/`psSkirtBrim`/etc. already guard themselves. When nothing has actually changed,
`psGCodeExport` is still marked done from the previous successful cycle, so `start_all()` (and
its `m_futures.clear()`) is skipped — the old, already-completed `shared_future`s stay in the
map, and `export_gcode()`'s later `.get()` calls return the cached result instantly instead of
re-running the subprocess. When something real invalidates `psGCodeExport` (a genuine config/
model change, or item 6's Orion-settings-change watcher), the gate opens and a fresh run starts
normally.

**Verified live**: rebuilt, sliced `Shape-Box.3mf` (a much larger/denser project than the
`benchy` used in earlier verification passes) via Xvfb, confirmed the completed Preview showed
real toolpaths, then switched to the 3D editor tab and back to Preview — no `cff_slicer.cli`
process reappeared and the Preview kept showing the already-computed result immediately, with
the final legend/timing unchanged. Not able to reproduce the originally-reported "stuck on
shells" symptom itself in this sandboxed environment despite several attempts matching the
described steps, so this fix addresses a confirmed, real defect in the same area rather than a
verified fix of that exact report — worth the user re-checking on their end.

**Files touched**: `src/libslic3r/Print.cpp` (one added condition).

### 8h. Root-caused via screen recording: two more real, distinct bugs — DONE / IN PROGRESS

User supplied a screen recording of the exact repro. Frame-by-frame review found the sequence
was: slice via **Ctrl+R**, wait on the 3D editor the whole time (never switches away), "Slicing
finished" fires, then a manual click to the Preview toggle icon **restarts the entire CFF
subprocess from scratch** (`Step 2/5 | Sections` onward, not just a display refresh) -- 8g's fix
didn't prevent this specific path. Two separate findings came out of chasing this:

1. **Why the user was still on the 3D editor when slicing finished, unlike normal PrusaSlicer
   behavior — DONE.** Root-caused precisely: the Sidebar's "Slice now" *button*
   (`Sidebar.cpp:707-718`) calls `m_plater->select_view_3D("Preview")` right after starting the
   slice, but `MainFrame::reslice_now()` (bound to **Ctrl+R** and the File menu's "(Re)Slice
   Now" item, `MainFrame.cpp:1914-1918`) never did -- a pre-existing inconsistency in upstream
   PrusaSlicer between its two "start a slice" entry points, not something this fork introduced.
   Using Ctrl+R (a very plausible habit) meant no auto-switch, leaving the user on the 3D editor
   for the entire slice and needing a manual Preview click afterward -- which is exactly the
   click that then hits the reslice-restart bug. Fixed: `reslice_now()` now also calls
   `select_view_3D("Preview")`, matching the button. This doesn't fix the underlying
   reslice-restart bug (below), but removes the main everyday path that reaches it.
   **Files touched**: `src/slic3r/GUI/MainFrame.cpp`.

2. **The actual reslice-restart trigger — IDENTIFIED, fixed via 8i.** Confirmed in a later
   session: item 6's mtime-poll watcher was the trigger. It assumed the only way
   `cff_slicer/settings/*.json` change is a deliberate Orion-tab Save, but `cff_slicer`'s own
   3MF-import flow (`ui/pages/part_placement.py:_apply_3mf_import_to_settings()` →
   `export_modular_config()`) rewrites those same files as a side effect of the Orion tab
   displaying an imported/sliced project -- no user edit involved. The watcher can't tell the
   difference, so it periodically called `invalidate_gcode_export_step()` for reasons unrelated
   to anything the user changed, un-finishing an already-correctly-sliced print; the next
   incidental reslice trigger (entering the Preview tab, which calls `reslice()` unconditionally
   whenever `is_sliceable()` holds) then found a genuinely unfinished print and restarted the
   whole subprocess for real. Fixed by replacing the poll with the explicit signal below (8i) --
   see 8i for what shipped.

3. **Separate, confirmed bug found in the same investigation: GCodeProcessor logs "invalid
   toolchange" for every CFF/polymer tool transition — NOT YET FIXED.** Reproduced live (145
   times in one test run). Root cause: `GCodeProcessor::process_T()`
   (`GCodeProcessor.cpp:3792-3810`) sets `m_result.extruders_count` from the active printer
   preset's `nozzle_diameter` array size; every `T1` (the CFF-fiber tool) is flagged "invalid"
   and **silently dropped** (extruder id/color not updated) whenever that count is smaller than
   the tool index actually used. Not just log noise -- per-tool coloring in the viewer is likely
   wrong across CFF/polymer transitions as a result (feature-type coloring, unaffected, is what's
   been checked in every verification pass so far). Whether the fix belongs in the "Orion A150"
   printer preset (declare a second tool/filament slot) or in code has not been decided.

### 8i. Replace the Orion-settings mtime poll with an explicit signal (per user request) — DONE

User pushed back on item 6's mtime-based watcher as inherently fragile, independent of whether
it's confirmed to be 8h's specific cause: it can't distinguish a real user edit in the Orion tab
from any other reason the file's mtime changed (this session directly observed
`cff_slicer/settings/print.json`'s mtime changing across ordinary test runs with no manual
Orion-tab edit). This was a known tradeoff at the time item 6 was built (see item 6's own
writeup: a JS-bridge alternative was considered and deliberately deferred as "more new work").
The fragility turned out not to be theoretical (see 8h(2) above: it's the actual root cause of
the "gcode sometimes doesn't show / needs a second slice" bug), so the poll was removed and
replaced with the explicit signal sketched here.

**Implemented as sketched**:
- **PrusaSlicer side**: `OrionWebViewPanel::on_script_message()` (`WebViewPanel.cpp`) now
  recognizes a `"settingsChanged"` message alongside the existing `"reloadHomePage"` one, calling
  new `OrionWebViewPanel::on_settings_changed_event()` → `Plater::on_orion_settings_changed()`
  (`Plater.cpp`) → `invalidate_gcode_export_step()` + `schedule_background_process()` -- the same
  two calls item 6's poll callback made, just triggered by a real event instead of an inferred
  one. Item 6's `orion_config_watch_timer`/`orion_config_last_mtimes`/
  `orion_config_watch_initialized` and the tab-leave immediate-check hook in `MainFrame.cpp` are
  gone entirely, replaced by this one small event handler.
- **cff_slicer side**: new `cff_slicer/ui/webview_bridge.py`, `notify_settings_changed(embed)`,
  which (only when `embed` is true, i.e. actually running inside PrusaSlicer's Orion tab) injects
  a `st.components.v1.html()` `<script>` calling `window.ExternalApp.postMessage(JSON.stringify(
  {event: "settingsChanged"}))` -- trying the component iframe's own `window` first, then
  `window.parent` as a fallback in case the embedding wxWebView only injects the script-message
  handler into the main frame. Wired into each settings page's single `_save_config()` call site
  (`print_settings_sections.py`, `filament_settings.py`, `printer_settings.py`), right after the
  file write and before the `st.success(...)` toast -- fires exactly once per deliberate Save
  click, never from the unrelated 3MF-import flow that caused item 6's false positives, since
  that flow never calls these Save handlers.
- Existing `cff_slicer` test suites covering these three settings pages
  (`test_ui_printer_settings.py`, `test_ui_print_settings_transitions.py`, `test_ui_smoke.py`)
  still pass unchanged.

**Files touched**: `src/slic3r/GUI/WebViewPanel.hpp`/`.cpp` (new message handling),
`src/slic3r/GUI/Plater.hpp`/`.cpp` (`on_orion_settings_changed()`, mtime-poll removal),
`src/slic3r/GUI/MainFrame.cpp` (tab-leave hook removal); `cff_slicer/ui/webview_bridge.py` (new),
`cff_slicer/ui/pages/print_settings_sections.py`/`filament_settings.py`/`printer_settings.py`
(call the new bridge after saving).

---

## 9. GitHub Actions Windows build workflows (Effort: small–medium in isolation, moved to last)

**Deliberately last**, per explicit user instruction — unlike every item above,
this one can't be root-caused purely by reading code; it needs real dispatches
on GitHub-hosted Windows runners to shake out, and that trial-and-error is
better spent after the higher-value fixes above are in.

**Current state**: `.github/workflows/build_windows.yml` exists but just delegates
to an external reusable workflow (`Prusa-Development/PrusaSlicer-Actions@legacy`)
that belongs to upstream Prusa's own org and expects their secrets — not usable
as-is on a fork pushed to `myfork` (`git@github.com:ramiropolla/PrusaSlicer.git`).
Needs a self-contained replacement, not a patch to the existing file.

**Existing local building block to reuse**: `build_win.bat` at the repo root
already implements exactly the deps/app split needed:
- `build_win.bat -s deps -d <destdir>` — builds only the deps tree into `<destdir>`.
- `build_win.bat -s app-dirty -d <destdir>` (deps dir supplied, e.g. from a
  restored artifact) — builds only the app against an existing deps destdir.
It auto-detects the Visual Studio installation via `vswhere.exe` (needs VS2019+
on the runner — `windows-latest` GitHub-hosted runners ship VS2022, which
satisfies `PS_VERSION_SUPPORTED=16`..`18`).

**Plan**: two new workflow files, both `workflow_dispatch`-only (no `push`/`pull_request`
triggers — matches the explicit "manually requested, no automatic builds" requirement):

1. `.github/workflows/build_windows_deps.yml` — job runs `build_win.bat -s deps -d
   deps\build\out_deps` on `windows-latest` (or `windows-2022` pinned, since
   `vswhere` version detection is sensitive to exactly what's installed — pin
   explicitly rather than trust `windows-latest`'s rolling image), then
   `actions/upload-artifact@v4` on the resulting destdir (`deps\build\out_deps`).
   Consider a `workflow_dispatch` input for deps cache-busting (e.g. a version tag
   input) since deps builds are slow and should be reusable across many app builds
   without rebuilding — this is the entire reason for the artifact split.
2. `.github/workflows/build_windows_app.yml` — `workflow_dispatch` with an input
   for which deps-artifact run to pull from (`actions/download-artifact@v4` has a
   `run-id`/`github-token` mode for cross-workflow-run artifact fetch — needed since
   this is a separate workflow run, not a matrix job in the same run), restores it
   into the same relative path a local deps build would use, then runs
   `build_win.bat -s app-dirty -d <restored destdir>`, followed by
   `actions/upload-artifact@v4` on `build\src\<Config>\*.exe` (and DLLs — check what
   `build_win.bat`'s app step actually produces at `build\src\<PS_CONFIG>\`; probably
   wants `RelWithDebInfo` unless a `-c` input is exposed).

**Open questions to resolve during implementation** (flagging, not blocking — pick
sane defaults and adjust after a real run, since this can't be validated without
actually dispatching it on GitHub, no local Windows runner available in this
session):
- Exact artifact-fetch mechanism between two independent `workflow_dispatch` runs
  (cross-run artifact download requires either `actions/download-artifact`'s
  `run-id` input, or storing the deps build as a GitHub Release asset instead of
  a plain workflow artifact if cross-run fetch proves awkward).
- Whether the GitHub-hosted Windows runner has enough disk/time for a full deps
  build (`deps/CMakeLists.txt` builds wxWidgets, CGAL, OCCT, Boost, etc. from
  source — this is the slow part `BuildLinux.sh`-equivalent CI elsewhere in the
  ecosystem usually caches aggressively). If it times out or runs out of disk on
  the default runner, a larger runner (`windows-latest-8-cores` / self-hosted) may
  be needed — not decidable without a real attempt.
- Artifact retention/size limits (GitHub's default artifact retention and the
  ~size of a full PrusaSlicer Windows build with PDBs) — set `retention-days`
  explicitly rather than relying on repo defaults.

**Files**: two new files under `.github/workflows/`. Do not touch
`build_windows.yml` (leave the existing upstream-delegating workflow alone, it's
not being replaced, just supplemented) unless the user says otherwise.

---

## Summary ordering

| # | Item | Effort | Status |
|---|---|---|---|
| 1 | CFF lines in G-code viewer | small | real bug found (mislabeled, not just unstyled), fix scoped |
| 2 | Verbose logging | small | not started, clear design |
| 3 | Orion 2D/3D staleness | medium | root-caused precisely, contained fix |
| 4 | CFF line width discrepancy | medium | root-caused precisely, contained fix |
| 5 | Options audit + unused-options log | medium–large | audit complete, multi-file fix + new feature |
| 6 | Slice Now dirty-tracking for Orion changes | medium–large | **done** — shipped as a poll first, then superseded by an explicit JS↔native signal (item 8i) once the poll was found to be the root cause of item 8's bug |
| 7 | Misleading temporary G-code preview (display only) | hard | **done** — turned out to be a small, contained fix once root-caused |
| 8 | Eliminate wasted native computation behind the CFF splice | hardest | **done** — pivoted from "skip layers" to "run concurrently" after the design pass found the former too risky; 8b fixed the progress-bar race the concurrency exposed; 8c-8f simplified/reordered the progress text; 8g-8i root-caused and fixed a real "gcode doesn't show / needs a second slice" bug, traced to item 6's mtime poll and fixed by replacing it with an explicit signal |
| 9 | GitHub Actions Windows build workflows | small–medium | moved to last per explicit instruction; needs live trial-and-error |

Items 6, 7, and 8 (with follow-ups 8b-8i) are implemented, per their writeups above. Items
1-5 and 9 remain as scoped, not yet started. Suggested execution order for the rest matches
the table (top to bottom) — items 1 and 4 touch the same file
(`cff_slicer/prusa_flavor/translator.py`), worth batching; item 5e depends on
item 2's verbose-mode hook landing first.
